# Bound-Decided Impl Parameters — Implementation Plan

## Overview

A generic impl's head lists today exactly its struct's type parameters (spec 8.6, [docs/spec/8-generics.md:306](docs/spec/8-generics.md#L306)). This plan lets parameters follow them that a bound decides: `impl<K: Elem<E>, V, E> Shelf<K, V>`. A *bound-decided parameter* is an impl parameter after the struct's whose type comes from the arguments a bound of an earlier parameter names. A type implements a trait at most once, whatever its arguments (user decision, 2026-12-20, ssot `impls-and-traits.md`), so `E` is a function of `K`: each instance reads it from `K`'s impl of `Elem`, as a generic function's call already reads `T` of `T total<X: Matrix<T>, T>(const X *m)` (spec 8.3, **Bounds**). It is plan 2 of 3 of the lookup series of [research/lookup-form.md](research/lookup-form.md) section 4.3, design C, rule 2. Plan 3 builds `ops::Key<L>` and moves std's collections onto it; this plan adds no trait and changes nothing in `lib/`.

One function answers the impl's arguments for a type, `impl_arguments` in [src/sema/impls.cpp:310](src/sema/impls.cpp#L310). It now takes the impl table, decides the extra parameters by the same code that spec 8.3's bound step runs, and returns nothing when one stays undecided. Every reader, the checker, copy checking, the backend's copy names and the editor index, already calls it, so copies, C names, hover and completion get the extra arguments without code of their own. The checker adds two errors, one at an impl head whose extra parameter no bound decides, and one at a use whose type does not decide it. It changes `src/sema/impls.{h,cpp}`, `src/sema/check_infer.cpp`, `src/sema/check_internal.h`, `src/sema/collect_impls.cpp`, `src/sema/check_impl.cpp`, `src/sema/check_expr.cpp`, `src/sema/check_copies.cpp`, `src/sema/resolve.cpp`, `src/sema/index.cpp` and `src/backend/instances.cpp`. It adds `tests/run/bound_decided_impl_parameters/` and `tests/diagnostics/bound_decided_impl_parameters/`, two columns of `tests/project/test_impl_grid.sh`, and updates spec 3.3, 8.3 and 8.6, the README, the tour, `docs/rationale/generics.md`, `ARCHITECTURE.md` and four ssot files.

**Budget (hard), in `src/`: at most 150 added code lines and a net of at most +105; at most 210 added lines and a net of at most +150 with comments and blank lines. Nothing in `lib/`. A changed line counts as one added and one removed, as the Verification formulas measure.** About 121 added and 41 removed code lines are planned.[^budget] If the implementation passes a limit, stop and report. Do not trim by adding special cases.

---

## Architecture Decisions

### Rules this plan changes

1. **"A generic impl's parameters are its struct's, in order, and nothing else"** (spec 8.6). Read in three places:
    - collection, `generic_impl_type` ([src/sema/collect_impls.cpp:142](src/sema/collect_impls.cpp#L142)), whose `in_order` requires as many impl parameters as the struct has;
    - `owner_instance` ([src/sema/impls.cpp:338](src/sema/impls.cpp#L338)), which makes the instance from all the impl's parameters (`impl_type`, `copied_function`, `copy_spelling` in [src/sema/check_copies.cpp:37](src/sema/check_copies.cpp#L37)), and so would make `Shelf<K, V, E>`;
    - `impl_arguments` ([src/sema/impls.cpp:310](src/sema/impls.cpp#L310)), which returns only the instance's arguments.

    Every other place takes the impl's parameters as a list and splits a copy's arguments at its length (`bind_function_type_args` in [src/sema/types.cpp:1536](src/sema/types.cpp#L1536), `check_function_bounds` in [src/sema/check_type.cpp:316](src/sema/check_type.cpp#L316), `copied_function`, `copy_spelling`), so they keep working once the list holds the extra arguments.
2. **"A type gives an impl its arguments by itself"**: `impl_arguments(impl, type)` reads them from the type alone. Its 8 callers: [src/backend/instances.cpp:188](src/backend/instances.cpp#L188), [src/sema/check_copies.cpp:179](src/sema/check_copies.cpp#L179), [src/sema/check_impl.cpp:181](src/sema/check_impl.cpp#L181), [src/sema/check_impl.cpp:522](src/sema/check_impl.cpp#L522), [src/sema/index.cpp:1120](src/sema/index.cpp#L1120), [src/sema/resolve.cpp:1221](src/sema/resolve.cpp#L1221), and in `impls.cpp` `TraitFunctions::arguments` (:175) and `impl_applies` (:475). `TraitFunctions::arguments` has three callers of its own: `implemented_arguments` ([src/sema/impls.cpp:426](src/sema/impls.cpp#L426)), `check_replaced_arguments` ([src/sema/check_impl.cpp:236](src/sema/check_impl.cpp#L236)) and `trait_call_type` ([src/sema/check_impl.cpp:702](src/sema/check_impl.cpp#L702)). The static path `S<A>::f` builds the same list a third way, in `generic_function_type` ([src/sema/check_expr.cpp:1047](src/sema/check_expr.cpp#L1047)), from the written arguments and their defaults.

The tools outside the checker read the checker's answers. The index's `member`, `static` and completion types come from `function_type` ([src/sema/index.cpp:1119](src/sema/index.cpp#L1119)) and from each call's checked type. The API reference prints impl heads and signatures as written ([tools/docs/gen_api.py:941](tools/docs/gen_api.py#L941)). The names file prints the impl's type through `impl_type` (`cove_function_name` in [src/backend/c_statements.cpp:556](src/backend/c_statements.cpp#L556)). None derives the head rule itself.

### One answer for an impl's arguments

`impl_arguments(table, types, impl, type)` returns `std::optional<std::vector<const SemType *>>`: the struct's arguments as `type` gives them, then each bound-decided parameter's, or `std::nullopt` when one stays undecided. The old function, which reads only the type, is renamed `owner_arguments(impl, type)` and keeps one caller outside `impls.cpp`: name resolution, which runs before trait arguments are lowered and so cannot read bounds (`resolve_type_path`, [src/sema/resolve.cpp:1221](src/sema/resolve.cpp#L1221)). `generic_function_type` completes that list in the checker (step 7). `TraitFunctions::arguments` takes the table and returns an optional too, so `implemented_arguments` says that a type whose generic trait impl cannot decide its parameters does not implement the trait.[^optional]

The precedent is `implemented_arguments` itself ([src/sema/impls.cpp:413](src/sema/impls.cpp#L413)), the one answer for the arguments a type implements a trait with, which plan `traits-with-type-parameters` made every reader call.

### The bound step of spec 8.3 decides both

`Checker::infer_from_bounds` ([src/sema/check_infer.cpp:198](src/sema/check_infer.cpp#L198)) becomes the free function `decide_by_bounds(table, types, params, args, via)`. `impl_arguments` calls it on the impl's parameters with the struct's arguments filled in and the rest null. `infer_type_args` calls it where it called `infer_from_bounds`. One rule then decides a function's own parameters and an impl's: for each decided parameter and each of its bounds `Tr<A…>`, `A…` are matched part by part with the arguments the decided type implements `Tr` with (`implemented_arguments`), until nothing new is decided; a bound fills only what is open. `Checker::undecided_reason` becomes the free function `undecided_by_bounds`, which both errors use for their clause.[^one-rule]

`decide_by_bounds` adds one case: a decided type that is unknown, after an earlier error or one Cove cannot tell, gives its unknown to every parameter its bounds' arguments hold, as `match_type_args` does for an unknown argument. So an impl whose struct argument already failed reports nothing more.

| Impl parameters | Arguments given | Decided |
| --- | --- | --- |
| `<K: Elem<E>, V, E>` | `K = Bag` (`impl Elem<int> for Bag`), `V = long` | `E = int` |
| `<K: Elem<E>, V, E: Unit<U>, U>` | `K = Bag`, `V = long`; `impl Unit<long> for int` | `E = int`, then `U = long` |
| `<K: Elem<E *>, V, E>` | `K = Ptr` (`impl Elem<char *> for Ptr`) | `E = char` |
| `<K: Elem<E *>, V, E>` | `K = Bag` | nothing: `Elem<int>` does not match `Elem<E *>` |
| `<K: Elem<E>, V, E>` | `K = Plain`, no impl of `Elem` | nothing |
| `<K: Elem<E>, V, E>` | `K` = the silent unknown | `E` = the silent unknown |
| `<K: Elem<E>, V, E>` | `K` = a type parameter `X` bounded `X: Elem<Y>` | `E = Y`, from `X`'s bound |

### Generic code reads the arguments through its bounds

In a generic body, `s.head()` on a `Shelf<X, W>` decides `E` from `X`'s bound, as the last row shows; the body is checked with that. Every reader computes the impl's arguments on the type as the checked code has it and only then substitutes the copy's arguments, as `method_copy_name` already does ([src/backend/instances.cpp:188](src/backend/instances.cpp#L188)). No reader may substitute first.[^through-bounds] `copied_by` and `bound_callee` substitute the receiver first, which stays right: they resolve a call through a trait bound, whose impl only the concrete type names.

### Two errors, one per place

- **At the head:** `Checker::check_decided_parameters(impl)` runs `decide_by_bounds` on the impl's own parameters standing for themselves, the struct's filled in. Each extra parameter it leaves open is an error at its name: `type parameter 'E' of the impl is not a parameter of 'Shelf', and no bound decides it from them (spec 8.6)`. A cycle, `<K, V, A: Elem<B>, B: Elem<A>>`, leaves both open, so it is this error at each. The check is skipped when a bound of the impl names no trait, which resolution already reported.
- **At a use:** where `impl_arguments` returns nothing, `generic_call_type` and `generic_function_type` call `Checker::report_undecided_parameter`, which names the first open parameter and gives `undecided_by_bounds`'s clause, then return the unknown type, so no argument or bound error follows: `cannot decide type parameter 'E' of the impl of 'Shelf::head' for 'struct Shelf<struct Plain, int>': 'struct Plain', the type of 'K', does not implement trait 'Elem' (spec 8.6)`. Its form follows 8.3's `cannot infer type parameter …: no argument decides it, and …`.

Two bounds that decide one parameter differently, `<A: Elem<E>, B: Elem<E>, E>`, are no third error: the first decides, and the second is the bound error that `check_function_bounds` already reports, as for a function's `both<X: Matrix<T>, Y: Matrix<T>, T>` (spec 8.3).[^two-bounds]

### Where an impl does not decide its parameters, it does not apply

`impl_applies` returns false when `impl_arguments` returns nothing. So completion does not offer the impl's functions on such a type, a struct operator reports `'+' on 'struct Keyed<struct Plain>' needs an impl of 'Add' from std::ops that applies to it (spec 8.8)`, and a generic trait impl does not satisfy a bound there. `check_impls` skips the hidden-signature check of an instance's own function whose generic impl does not decide the instance's parameters: no generic body can call the generic function on that instance, since the bound that would decide it fails there.

### Copies and C names spell every argument

A copy of a function of such an impl takes the struct's arguments, then the decided ones, then its own, and its C name spells them all: `main__Shelf__head__main__Bag__long__int` for `head` on a `Shelf<Bag, long>`. A generic function's copy already spells a bound-decided parameter (`f__head__f__Bag__double__int` for `E head<K: Elem<E>, V, E>(const Box<K, V> *b)`), and `copy_c_name` mangles whatever list it gets, so nothing changes in the backend. The names file and messages print the type through `owner_instance`, which takes only the struct's arguments: `main::Shelf<main::Bag, long>::head`.

### Trait impls too, families not

A generic trait impl may list bound-decided parameters, and its trait's arguments may name them: `impl<K: Elem<E>, E> Measure<E> for Keyed<K>`. It goes through the same `TraitFunctions::arguments`, so it costs no code of its own. An impl on a family of vector or matrix types keeps its one parameter (spec 8.6's existing error), and an impl on a struct that is not generic still takes none.

### What plan 3 builds on

- Plan 3 makes a type with no impl of `ops::Key` its own key. It puts that default in `implemented_arguments` (and `satisfies`), the function `decide_by_bounds` reads, so `impl_arguments`, inference and the bound checks see it with no other change.
- Under that default every type decides `L`, so `Map`'s one impl, `impl<K: hash::Hash + ops::Eq + ops::Key<L>, V, L: hash::Hash + ops::Eq> Map<K, V>`, applies to every `Map`. Without it, a type that decides no `L` could call none of the impl's functions, `len` included.
- Plan 3's conversion needs to know that a parameter's declared type is a parameter a `Key` bound decides. `decide_by_bounds`' `via` gives, for each parameter it decides, the deciding parameter and the bound's trait; run on the impl's own parameters, as `check_decided_parameters` does, it answers that.
- A type parameter in generic code decides `L` only through a bound naming `ops::Key` (the table's last row). What a type parameter without one gives is plan 3's to decide; see the report's questions.
- `Map`'s copies spell `L`: `std__map__Map__get__std__string__String__int__std__string__Str`.

---

## Public API

In `src/sema/impls.h`:

```cpp
/** The type arguments `type` gives `impl`'s owner's type parameters: an instance's, a family member's lane; else none. */
std::vector<const SemType *> owner_arguments(const ImplInfo &impl, const SemType *type);

/**
 * The type arguments `type` gives `impl`'s type parameters (spec 8.6): owner_arguments, then each parameter a bound
 * decides (decide_by_bounds); nullopt when one stays undecided. Exact only after Checker::lower_trait_arguments.
 */
std::optional<std::vector<const SemType *>> impl_arguments(const ImplTable &table, TypeTable &types,
                                                           const ImplInfo &impl, const SemType *type);

/**
 * Fill each null entry of `args`, the arguments of `params`, that a bound of a decided one names in its arguments,
 * from the arguments the decided type implements the bound's trait with (spec 8.3, 8.6), until nothing new is decided;
 * an unknown decided type gives its unknown. `via`, when given, gets for each parameter so decided the index of the
 * deciding parameter and the bound's trait. Defined in check_infer.cpp, beside spec 8.3's matching.
 */
void decide_by_bounds(const ImplTable &table, TypeTable &types, const std::vector<TypeParam> &params,
                      std::vector<const SemType *> &args,
                      std::vector<std::pair<size_t, const Symbol *>> *via = nullptr);

// TraitFunctions:
std::optional<std::vector<const SemType *>> arguments(const ImplTable &table, TypeTable &types,
                                                      const SemType *type) const;
```

In `src/sema/check_internal.h`, as a free function beside `spelled_args` (line 256):

```cpp
/**
 * Why parameter `open` of `params` stays undecided by the bounds of those `args` decides (spec 8.3, 8.6): the first
 * bound of a decided parameter whose arguments hold it names the decided type and what it implements the trait with,
 * or that it does not implement it; else that the parameter has no default.
 */
std::string undecided_by_bounds(const ImplTable &table, TypeTable &types, const std::vector<TypeParam> &params,
                                const std::vector<const SemType *> &args, size_t open);
```

`Checker` loses `infer_from_bounds` and `undecided_reason` ([src/sema/check_internal.h:554](src/sema/check_internal.h#L554)) and gains, in the `check_impl.cpp` group:

```cpp
void check_decided_parameters(const ImplInfo &impl);
void report_undecided_parameter(const ImplInfo &impl, const SemType *type, const Loc &loc,
                                const std::string &function);
```

---

## Internal Structure

`impl_arguments`, the whole of its logic:

```cpp
std::optional<std::vector<const SemType *>> impl_arguments(const ImplTable &table, TypeTable &types,
                                                           const ImplInfo &impl, const SemType *type) {
    const std::vector<TypeParam> &params = impl.decl->type_params;
    std::vector<const SemType *> args = owner_arguments(impl, type);

    if (args.empty() || args.size() == params.size()) {
        return args;
    }

    args.resize(params.size());
    decide_by_bounds(table, types, params, args);

    return std::ranges::find(args, nullptr) == args.end() ? std::optional(std::move(args)) : std::nullopt;
}
```

`decide_by_bounds` is today's `infer_from_bounds` body with `_impls`, `_types`, `inferred.own` and `inferred.types` replaced by its parameters, the scratch `InferredTypeArgs found` kept for matching, and `implemented` read as:

```cpp
std::optional<std::vector<const SemType *>> implemented =
    bound.sym == nullptr || args[j] == nullptr ? std::nullopt
    : is_unknown(args[j]) ? std::optional(std::vector(bound.type_arg_types.size(), args[j]))
                          : implemented_arguments(table, types, args[j], *bound.sym);
```

`infer_type_args` then sets each `by` the bounds filled, following `via` to an argument:

```cpp
inferred.via.resize(own.size(), {SIZE_MAX, nullptr});
decide_by_bounds(_impls, _types, own, inferred.types, &inferred.via);

for (size_t j = 0; j < own.size(); j++) {
    for (size_t k = j; inferred.by[j] == SIZE_MAX && inferred.via[k].first != SIZE_MAX;) {
        k = inferred.via[k].first;
        inferred.by[j] = inferred.by[k];
    }
}
```

`report_undecided_parameter`:

```cpp
void Checker::report_undecided_parameter(const ImplInfo &impl, const SemType *type, const Loc &loc,
                                         const std::string &function) {
    const std::vector<TypeParam> &params = impl.decl->type_params;
    std::vector<const SemType *> args = owner_arguments(impl, type);
    args.resize(params.size());
    decide_by_bounds(_impls, _types, params, args);
    auto open = static_cast<size_t>(std::ranges::find(args, nullptr) - args.begin());
    error(loc, "cannot decide type parameter '" + params[open].name.name + "' of the impl of '" + function +
                   "' for '" + describe_type(type) + "': " + undecided_by_bounds(_impls, _types, params, args, open) +
                   " (spec 8.6)");
}
```

---

## Ordered Implementation Steps

1. **Tests first.** Add `tests/run/bound_decided_impl_parameters/` and `tests/diagnostics/bound_decided_impl_parameters/` with the files of _Expected Behaviour_, and the two grid columns and the error checks to `tests/project/test_impl_grid.sh`. Check: `make test ONLY='run/bound_decided_impl_parameters diagnostics/bound_decided_impl_parameters project/test_impl_grid'` fails, at the head error of collection.
2. **`src/sema/impls.{h,cpp}`: the answer.**
    - Rename `impl_arguments(impl, type)` to `owner_arguments` (declaration at [src/sema/impls.h:170](src/sema/impls.h#L170), definition at [src/sema/impls.cpp:310](src/sema/impls.cpp#L310)), body unchanged.
    - Add `impl_arguments(table, types, impl, type)` as _Internal Structure_ shows, and the declarations of `decide_by_bounds` (with `#include <utility>` if missing) of _Public API_.
    - `owner_instance` ([src/sema/impls.cpp:338](src/sema/impls.cpp#L338)): make the instance from the first `owner.type_params()->size()` arguments only.
    - `TraitFunctions::arguments` ([src/sema/impls.cpp:175](src/sema/impls.cpp#L175), declared at [src/sema/impls.h:69](src/sema/impls.h#L69)): take the table, return `std::nullopt` when `impl_arguments` does, else the trait's arguments substituted as today.
    - `implemented_arguments` ([src/sema/impls.cpp:426](src/sema/impls.cpp#L426)): `entry != nullptr ? entry->arguments(table, types, unqualified) : std::nullopt`.
    - `impl_applies` ([src/sema/impls.cpp:472](src/sema/impls.cpp#L472)): return false when `impl_arguments` returns nothing; bind the rest as today.
    - Check: `grep -n 'impl_arguments(\*' src/ -r` lists only call sites still to change in the steps below.
3. **`src/sema/check_infer.cpp`: one bound step.** Turn `Checker::infer_from_bounds` into `decide_by_bounds` and `Checker::undecided_reason` into `undecided_by_bounds`, as _Internal Structure_ shows. Call them from `infer_type_args` (line 182) and `settle_type_args` (line 329). In `check_internal.h`, remove the two members (lines 554–555) and declare `undecided_by_bounds` beside `spelled_args`. Check: `grep -rn 'infer_from_bounds\|undecided_reason' src/` finds nothing; `make test ONLY='run/trait_type_parameters run/type_argument_inference*'` passes.
4. **`src/sema/collect_impls.cpp`: accept the head.** In `generic_impl_type` (line 148), `in_order` takes `impl.type_params.size() >= count`; the loop still compares the first `count` names. In `report_generic_impl_head` (line 134), the text "with the struct's type parameters in order, or names one instance" becomes "with the struct's type parameters in order and after them only parameters their bounds decide, or names one instance". Update `tests/errors/generic_impl/expect`, `tests/errors/type_default_impl_head/expect` and `tests/diagnostics/generic_impls/expected.txt` to the new text.
5. **`src/sema/check_impl.cpp`: the head check.** Add `check_decided_parameters` and call it in `check_impls` ([src/sema/check_impl.cpp:146](src/sema/check_impl.cpp#L146)) for every impl, before the trait branch. It returns at once when the impl's owner arguments on `impl_type(_types, *impl.decl)` are empty or as many as its parameters, or when any bound of its parameters has a null `sym`. Otherwise it fills the struct's arguments, runs `decide_by_bounds`, and reports each open extra parameter at `params[i].name.loc` with the head message of _Two errors, one per place_.
6. **`src/sema/check_impl.cpp`: the use check and the callers.**
    - Add `report_undecided_parameter` as _Internal Structure_ shows.
    - `generic_call_type` (line 522): when `impl_arguments(_impls, _types, *function.impl, receiver)` returns nothing, call `report_undecided_parameter(*function.impl, receiver, loc, impl_function_spelling(function))` and return null; else take its value.
    - `trait_call_type` (line 702): compare the written arguments only when `arguments` returns a value, so a type that cannot decide them reaches `generic_call_type`'s error.
    - `check_impls`' hidden-signature loop (line 181): skip the check when `impl_arguments` returns nothing for the hidden function's impl and `head`.
    - `check_replaced_arguments` (line 236): `replaced->arguments(_impls, _types, type).value_or(given)`.
7. **`src/sema/check_expr.cpp`: the static path.** In `generic_function_type` ([src/sema/check_expr.cpp:1047](src/sema/check_expr.cpp#L1047)), after `heads_usable` and before inference: when `head` is a generic struct and `path.head_type_arg_types` holds exactly its parameters' count, compute `impl_arguments` on `owner_instance(_types, *head, path.head_type_arg_types)`. With no value, call `report_undecided_parameter` with `path.loc()` and `impl_function_spelling(*path.sym)`, and return `_types.unknown()`. Otherwise store the full list in `path.head_type_arg_types`, which the backend's copy names and mocks read.[^static-path]
8. **The other callers.**
    - `copied_by` ([src/sema/check_copies.cpp:179](src/sema/check_copies.cpp#L179)): return `std::nullopt` when `impl_arguments` does.
    - `method_copy_name` ([src/backend/instances.cpp:188](src/backend/instances.cpp#L188)): `impl_arguments(_impls, _types, *method.impl, receiver).value()`, since checking reported every undecided use.
    - `function_type` ([src/sema/index.cpp:1120](src/sema/index.cpp#L1120)): `.value_or({})`, which only a type the impl does not apply to reaches.
    - `resolve_type_path` ([src/sema/resolve.cpp:1221](src/sema/resolve.cpp#L1221)): `owner_arguments`.
    - Check: `make` builds; `grep -rn 'owner_arguments(' src/` finds its definition, its declaration, `impl_arguments`, `report_undecided_parameter`, `check_decided_parameters` and `resolve.cpp`.
9. **Targeted tests.** `make test ONLY='run/* errors/* diagnostics/* project/test_impl_grid project/test_generic_impls project/test_generic_bounds project/test_generics project/test_index project/test_vscode'` passes, the step 1 tests included.
10. **Documents**, as _Documentation Impact_ lists, then `ARCHITECTURE.md` and the ssot files.
11. **Full run.** One `make test` at the end, through the memory guard.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `src/sema/impls.h` |
| Modify | `src/sema/impls.cpp` |
| Modify | `src/sema/check_infer.cpp` |
| Modify | `src/sema/check_internal.h` |
| Modify | `src/sema/collect_impls.cpp` |
| Modify | `src/sema/check_impl.cpp` |
| Modify | `src/sema/check_expr.cpp` |
| Modify | `src/sema/check_copies.cpp` |
| Modify | `src/sema/resolve.cpp` |
| Modify | `src/sema/index.cpp` |
| Modify | `src/backend/instances.cpp` |
| Create | `tests/run/bound_decided_impl_parameters/main.cove` |
| Create | `tests/run/bound_decided_impl_parameters/expected.txt` |
| Create | `tests/diagnostics/bound_decided_impl_parameters/main.cove` |
| Create | `tests/diagnostics/bound_decided_impl_parameters/expected.txt` |
| Modify | `tests/project/test_impl_grid.sh` |
| Modify | `tests/errors/generic_impl/expect` |
| Modify | `tests/errors/type_default_impl_head/expect` |
| Modify | `tests/diagnostics/generic_impls/expected.txt` |
| Modify | `docs/spec/8-generics.md` |
| Modify | `docs/spec/3-impl-blocks-and-traits.md` |
| Modify | `docs/rationale/generics.md` |
| Modify | `docs/tour.md` |
| Modify | `README.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/generic-impls.md` |
| Modify | `.agents/ssot/generics.md` |
| Modify | `.agents/ssot/impls-and-traits.md` |
| Modify | `.agents/ssot/README.md` |

---

## Expected Behaviour

### Heads

| Head (with `struct Shelf<K, V>`) | Result |
| --- | --- |
| `impl<K: Elem<E>, V, E> Shelf<K, V>` | accepted |
| `impl<K: Elem<E>, V, E: Unit<U>, U> Shelf<K, V>` | accepted: `U` through `E` |
| `impl<K: Elem<E *>, V, E> Shelf<K, V>` | accepted |
| `impl<K: Elem<E>, V, E> Measure<E> for Shelf<K, V>` | accepted |
| `impl<K, V, E> Shelf<K, V>` | `type parameter 'E' of the impl is not a parameter of 'Shelf', and no bound decides it from them (spec 8.6)` at `E` |
| `impl<K: Elem<E>, V, E, F> Shelf<K, V>` | the same error at `F` |
| `impl<K, V, A: Elem<B>, B: Elem<A>> Shelf<K, V>` | the same error at `A` and at `B` |
| `impl<E, K: Elem<E>, V> Shelf<K, V>` | the head error of step 4: the struct's parameters come first |
| `impl<K, V, K> Shelf<K, V>` | resolution's `duplicate type parameter 'K'` |
| `impl<T: ops::Float, U> T<3>` | the family error of spec 8.6, unchanged |
| `impl<E> Bag` | `'Bag' is not generic, so its impl takes no type parameters (spec 8.6)`, unchanged |

### Uses

With `impl Elem<int> for Bag`, `impl Elem<char> for Word`, `struct Plain` with no impl, `struct Pair<A, B>`:

| Use | Result |
| --- | --- |
| `b.head()`, `Shelf<Bag, long> b` | `E = int`; the copy `main__Shelf__head__main__Bag__long__int` |
| `Shelf<Word, int>::of(&w.key)` | `E = char` |
| `typedef Shelf<Bag, long> BagShelf;` then `BagShelf::of(&b.key)` | `E = int`, through resolution's owner arguments, completed by step 7 |
| `head_of(&b)`, `E head_of<K: Elem<E>, V, E: ops::Eq + Unit<U>, U>(const Shelf<K, V> *s) { return s.head(); }` | `s.head()` in the body takes `head_of`'s `E` and `U` from its bounds; the copy for `Bag` calls `main__Shelf__head__main__Bag__long__int` |
| `p.head()`, `Shelf<Plain, int> p` | one error: `cannot decide type parameter 'E' of the impl of 'Shelf::head' for 'struct Shelf<struct Plain, int>': 'struct Plain', the type of 'K', does not implement trait 'Elem' (spec 8.6)` |
| `Shelf<Plain, int>::of(&q)` | the same error, naming `Shelf::of` |
| `k.f()` on `Keyed<Bag>` with `impl<K: Elem<E *>, E> Keyed<K>` | `cannot decide type parameter 'E' of the impl of 'Keyed::f' for 'struct Keyed<struct Bag>': 'struct Bag', the type of 'K', implements 'Elem<int>', which does not match 'Elem<E *>' (spec 8.6)` |
| `x.f()` on `Pair<Bag, Word>` with `impl<A: Elem<E>, B: Elem<E>, E> Pair<A, B>` | `'struct Word' does not satisfy the bound 'Elem<int>' of type parameter 'B' of 'Pair::f': it implements 'Elem<char>' (spec 8.7)` |
| `x.f()` on `Keyed<Pt>`, `impl Elem<Point> for Pt`, with `impl<K: Elem<E>, E: ops::Ord> Keyed<K>` | `'struct Point' does not satisfy the bound 'Ord' of type parameter 'E' of 'Keyed::f' (spec 8.7)` |
| `a + b` on `Keyed<Plain>` with `impl<K: Elem<E>, E> ops::Add for Keyed<K>` | `'+' on 'struct Keyed<struct Plain>' needs an impl of 'Add' from std::ops that applies to it (spec 8.8)` |
| `impl Keyed<Plain> { int f() const { return 9; } }` beside `impl<K: Elem<E>, E> Keyed<K> { E f() const … }`, then `k.f()` | accepted, prints 9: the generic impl does not decide `E` for `Keyed<Plain>`, so its signature is not required |
| `impl Keyed<Bag> { long f() const … }` beside the same generic impl | `'f' for 'struct Keyed<struct Bag>' must have the signature of the generic impl's 'f': 'int (const struct Keyed<struct Bag> *)' (spec 8.6)` |
| completion after `p.` on a `Shelf<Plain, int>` | no `head`: the impl does not apply |
| hover of `head` in `b.head()` | `int head() const`, its type `int (const struct Shelf<struct Bag, long> *)` |

### `tests/run/bound_decided_impl_parameters/main.cove`

```cove
import std::io;
import std::ops;

trait Elem<E> {
    E first() const;
}

trait Unit<U> {
    U unit() const;
}

struct Bag {
    int items[2];
}

struct Word {
    char text[4];
}

impl Elem<int> for Bag {
    int first() const {
        return self.items[0];
    }
}

impl Elem<char> for Word {
    char first() const {
        return self.text[0];
    }
}

impl Unit<long> for int {
    long unit() const {
        return (long)*self * 10;
    }
}

impl Unit<short> for char {
    short unit() const {
        return (short)(*self * 10);
    }
}

struct Shelf<K, V> {
    K key;
    V count;
}

impl<K: Elem<E>, V, E: ops::Eq + Unit<U>, U> Shelf<K, V> {
    E head() const {
        return self.key.first();
    }

    bool starts_with(E e) const {
        return self.key.first() == e;
    }

    U scaled() const {
        E e = self.head();

        return e.unit();
    }

    static E of(const K *k) {
        return k.first();
    }
}

typedef Shelf<Bag, long> BagShelf;

E head_of<K: Elem<E>, V, E: ops::Eq + Unit<U>, U>(const Shelf<K, V> *s) {
    return s.head();
}

int main() {
    Shelf<Bag, long> b = {.key = {.items = {7, 8}}, .count = 2};
    Shelf<Word, int> w = {.key = {.text = "abc"}, .count = 1};
    io::printf("%d %c\n", b.head(), w.head());
    io::printf("%d %d\n", b.starts_with(7), w.starts_with('b'));
    io::printf("%ld %d\n", b.scaled(), (int)w.scaled());
    io::printf("%d %c\n", Shelf<Bag, long>::of(&b.key), Shelf<Word, int>::of(&w.key));
    io::printf("%d\n", BagShelf::of(&b.key));
    io::printf("%d %c\n", head_of(&b), head_of(&w));

    return 0;
}
```

`expected.txt`:

```text
7 a
1 0
70 970
7 a
7
7 a
```

### `tests/diagnostics/bound_decided_impl_parameters/main.cove`

```cove
trait Elem<E> {
    E first() const;
}

struct Plain {
    int x;
}

struct Shelf<K, V> {
    K key;
    V count;
}

impl<K: Elem<E>, V, E> Shelf<K, V> {
    E head() const {
        return self.key.first();
    }
}

int main() {
    Shelf<Plain, int> p = {};

    return p.head();
}
```

`expected.txt`, exactly one line, at the `h` of `head`:

```text
main.cove:23:14: error: cannot decide type parameter 'E' of the impl of 'Shelf::head' for 'struct Shelf<struct Plain, int>': 'struct Plain', the type of 'K', does not implement trait 'Elem' (spec 8.6)
```

### The grid, `tests/project/test_impl_grid.sh`

Two columns join the grid: **C17** an inherent generic impl with a bound-decided parameter, **C18** a generic trait impl with one, whose trait argument is that parameter. `grid.cove` gains, each with a doc comment in the layout the file already uses:

```cove
trait Elem<E> {
    E first() const;
}

struct Bag {
    int n;
}

impl Elem<int> for Bag {
    int first() const { return self.n; }
}

struct Keyed<K> {
    K key;
}

typedef Keyed<Bag> BagKeyed;

impl<K: Elem<E>, E> Keyed<K> {
    E f() const { return self.key.first() + 1; }
    static E s(const K *k) { return k.first() + 2; }
    E calls() const { return self.f(); }
    E calls_size() const { return self.size(); }
}

impl<K: Elem<E>, E> Measure<E> for Keyed<K> {
    E size() const { return self.key.first() + 6; }
    static int unit() { return 177; }
}

E keyed_f<K: Elem<E>, E>(const Keyed<K> *k) { return k.f(); }

E keyed_size<K: Elem<E>, E>(const Keyed<K> *k) { return k.size(); }
```

`main.cove` holds `grid::Keyed<grid::Bag> bk = {.key = {.n = 170}};`. R11's legend becomes "R11 calls a family's function, or a bound-decided impl's, from a generic function". The cells (one table-driven test, as the file's loop reads them):

| Row | C17 | C18 |
| --- | --- | --- |
| R1 `bk.f()` / `bk.size()` | `run R1 C17 171` | `run R1 C18 176` |
| R2 `grid::Measure::size(&bk)` | `none an inherent impl has no trait` | `run R2 C18 176` |
| R2a `grid::Measure<int>::size(&bk)` | `none an inherent impl has no trait` | `run R2a C18 176` |
| R3 `grid::Keyed<grid::Bag>::s(&bk.key)`, `grid::BagKeyed::s(&bk.key)` / `grid::Keyed<grid::Bag>::unit()` | `run R3 C17 172`, twice | `run R3 C18 177` |
| R4 `grid::Keyed<grid::Bag>::grid::Measure::unit()` | `none an inherent impl has no trait` | `run R4 C18 177` |
| R5 `grid::measure_of(&bk)` | `none an inherent impl has no trait` | `run R5 C18 176` |
| R6 | `none no operator trait` | `none std::ops' traits take no type arguments` |
| R7 `bk.calls()` / `bk.calls_size()` | `run R7 C17 171` | `run R7 C18 176` |
| R8 a mock of `grid::Keyed<grid::Bag>::f` / `grid::Keyed<grid::Bag>::grid::Measure::size`, returning 99, then `bk.calls()` / `bk.calls_size()` | `test main_test::r8_c17` | `test main_test::r8_c18` |
| R9 | `index member` of `bk.f`, type `int (const struct Keyed<struct Bag> *)`; `index static` of `Keyed<Bag>::s`, type `int (const struct Bag *)` | `index member` of `bk.size`, type `int (const struct Keyed<struct Bag> *)` |
| R10 | `api Impls:` line of `Keyed`, listing `impl<K: Elem<E>, E> Keyed<K>` and `impl<K: Elem<E>, E> Measure<E> for Keyed<K>` with the anchors `gen_api.py` writes | `none the same line as C17's` |
| R11 `grid::keyed_f(&bk)` / `grid::keyed_size(&bk)` | `run R11 C17 171` | `run R11 C18 176` |
| R12 | `names function\|grid__Keyed__f__grid__Bag__int\|grid::Keyed<grid::Bag>::f` | `names function\|grid__Keyed__grid__Measure__size__grid__Bag__int\|grid::Keyed<grid::Bag>::Measure::size` |

The R9 lines take their line, column and `dot` place from the files as written, as the other R9 cells do. The error section gains a helper `decided`, like `family`, that writes `other/main.cove` with `Elem`, `Bag`, `Word`, `Plain`, `Keyed` and `Pair`, and checks with `fails` and `prints`, each alone, the head rows above from `impl<K, V, E>` to `impl<E, K: Elem<E>, V>` and the use rows from `Shelf<Plain, int>::of` to the hidden `long f()`, adapted to `Keyed` and `Pair`.

---

## Verification

- Test first: step 1's tests fail before step 2 and pass after step 8.
- `make` and `make lint` pass.
- `grep -rn 'infer_from_bounds\|undecided_reason' src/` finds nothing. `grep -rn 'impl_arguments(' src/` finds no call with two arguments.
- Zero cost: in a scratch directory, `build/release/cove emit` on the run test writes `main__Shelf__head__main__Bag__long__int` with the body `return main__Bag__main__Elem__first(&self->key);`, the call a hand-written `int head_bag(const Shelf<Bag, long> *s) { return s.key.first(); }` makes.
- The targeted checks of step 9 and one full `make test` pass.
- Size, with `<base>` the commit the branch starts from:
    - added code: `git diff <base> -- src/ | grep '^+[^+]' | grep -cvE '^\+\s*($|//|/\*|\*)'` prints at most 150;
    - removed code: `git diff <base> -- src/ | grep '^-[^-]' | grep -cvE '^-\s*($|//|/\*|\*)'`, subtracted from the added code, gives at most 105;
    - all lines: `git diff <base> -- src/ | grep -c '^+[^+]'` prints at most 210, and `git diff --shortstat <base> -- src/` shows at most 150 more insertions than deletions;
    - `git diff --stat <base> -- lib/` prints nothing.

---

## Documentation Impact

Write every change by `WRITING.md`; the spec states the rule, the others link to it. Nothing under `lib/` changes, so `make api-docs` has nothing to write.

- **Spec 8.6** (`docs/spec/8-generics.md`):
    - Line 306: "**A generic impl** is written `impl<T, U> S<T, U>`, with the struct's type parameters in order, each once and nothing else;" becomes "**A generic impl** is written `impl<T, U> S<T, U>`, with the struct's type parameters in order, each once, then only parameters their bounds decide (**Bound-decided parameters** below);". Its "Any other head with type parameters" sentence stays.
    - After that bullet, a bullet: "**Bound-decided parameters:** after the struct's, an impl may list type parameters that the arguments of a bound name: `impl<K: Elem<E>, V, E> Shelf<K, V>`. A type implements a trait once (3.3), so the struct's arguments decide them: each instance reads them from the arguments its type implements the bound's trait with, matched part by part, until nothing more is decided, as a call's **Bounds** step reads a function's (8.3), the first bound that decides a parameter winning and any other checked as a bound (8.7). A parameter decided so may decide others in turn, `<K: Elem<E>, V, E: Unit<U>, U>`, and a trait impl's arguments may name one, `impl<K: Elem<E>, E> Measure<E> for Keyed<K>`. In a generic body, a type parameter decides them through its own bound naming the trait. An impl on a family takes none." Then the head table and the uses table of _Expected Behaviour_, cut to the rows from `impl<K: Elem<E>, V, E>` to the cycle, and from `b.head()` to `Pair<Bag, Word>`, with both messages. Then: "Where an instance's type does not decide them, the impl does not apply to it (8.7): its functions are not called, its trait is not implemented, and an impl on that instance hides them without their signature."
    - Line 307, after "a method's receiver gives the impl's (`s.push(3)` on a `Stack<int>`)": add ", and the bounds the parameters they decide". After "named after the impl's arguments, then the function's own: `box__Stack__push__int`, `box__Stack__map__int__double`" add ", the decided ones among the impl's: `main__Shelf__head__main__Bag__long__int`".
- **Spec 8.3** (line 94): "A generic impl's parameters still come from the receiver, from the struct's arguments before `::` or from `Self` (8.6)" becomes "A generic impl's parameters still come from the receiver, from the struct's arguments before `::` or from `Self`, and from their bounds (8.6)".
- **Spec 3.3** (`docs/spec/3-impl-blocks-and-traits.md`, line 90): after "a generic impl's own parameters included: `impl<T> Holder<T> for Stack<T>`" add ", the parameters its bounds decide too: `impl<K: Elem<E>, E> Measure<E> for Keyed<K>` (8.6)".
- **README** (line 91): after "`impl<T: ops::Float> T<3>`, which an impl on one of them overrides function by function," add "impl parameters a bound decides, `impl<K: Elem<E>, V, E> Shelf<K, V>`,".
- **Tour** (`docs/tour.md`), after the code block ending at line 1045 and before line 1047: "An impl reads such a parameter the same way. After the struct's parameters, its head may list one that a bound names, and each instance takes it from its type's impl: with `impl<K: Measure<T>, T> Crate<K>`, a `Crate<Cup>` has `T = float`, so its `T total() const` returns a `float`."
- **`docs/rationale/generics.md`**, after the paragraph of line 51: "An impl's head may also list, after the struct's parameters, a parameter that a bound decides: `impl<K: Elem<E>, V, E> Shelf<K, V>` gives `Shelf<Bag, long>` the `E` that `Bag`'s impl of `Elem` names. A type implements a trait once, so the struct's arguments decide `E`, as they decide `T` of `total<X: Matrix<T>, T>` at a call. A lookup by a key's own form needs it: a map's `get` can take the form its key type names, with no second function for strings ([spec 8.6](../spec/8-generics.md#86-generic-impls)). Each copy spells the decided argument in its C name, `main__Shelf__head__main__Bag__long__int`, and costs what the same function written for `Bag` costs." Under **Not chosen**, add:
    - "- Rust's associated types, `K::Elem` (the user's choice, 2026-12-20): a trait's type parameter already acts as one, since a type implements a trait once."
    - "- Inferring a decided parameter from a call's arguments: the struct's arguments choose the impls searched, so the impl's parameters come from the receiver, as `Stack::from(a, 3, f)` stays an error."
    - "- Leaving out a decided parameter from the copy's C name: a generic function's copy spells its decided parameters, and the C name would no longer list the copy's arguments."
- **`ARCHITECTURE.md`**: in item 3's paragraph (line 7), where `generic_impl_type` and the head form are described, add that it accepts, after the struct's parameters in order, further parameters, which the checker checks; replace "`impl_arguments` the type arguments a type gives a generic impl's parameters" by "`owner_arguments` the type arguments a type gives the impl's struct or family, which name resolution reads, and `impl_arguments` those and the parameters bounds decide (`decide_by_bounds`), or none when one stays undecided"; say that `owner_instance` takes only the struct's arguments. In item 4's paragraph (line 8): `infer_from_bounds` becomes `decide_by_bounds`, shared with `impl_arguments`, an unknown deciding type giving its unknown; `undecided_reason` becomes `undecided_by_bounds`; `check_impls` runs `check_decided_parameters`; `generic_call_type` and `generic_function_type` report an undecided parameter through `report_undecided_parameter`, the latter storing the full list in `NamePath::head_type_arg_types`; `impl_applies` is false where the impl's parameters are not decided.
- **ssot `generic-impls.md`**: a section "Bound-decided parameters". User decisions (2026-12-23, adopting design C of `research/lookup-form.md`): an impl head lists, after its struct's parameters, parameters a bound decides, read per instance from its type's impl, since a type implements a trait once (2026-12-20). Plan choices, not the user's and open to change: one answer, `impl_arguments`, returning none when a parameter stays undecided, `owner_arguments` for name resolution; one bound step, `decide_by_bounds`, shared with spec 8.3's inference; the head error and the use error with their texts; two bounds deciding differently is the existing bound error; an impl that does not decide its parameters for a type does not apply to it, and an own impl on that instance hides its functions without their signature; copies spell the decided arguments; trait impls take them, families do not. The index line in `.agents/ssot/README.md` (line 74) adds "impl parameters a bound decides".
- **ssot `generics.md`**, under Plan choices: a paragraph for this plan's `decide_by_bounds`, an unknown decided type giving its unknown to the parameters its bounds name.
- **ssot `impls-and-traits.md`**, under _Traits with type parameters_: a generic trait impl's arguments may name a parameter its bounds decide, `TraitFunctions::arguments` returning none where the type does not decide it, so the type does not implement the trait.
- `docs/from-c.md` and `docs/conventions.md` need nothing: no C pattern maps to the rule, and it changes no convention.

---

## Potential Challenges

- **Bounds are lowered only once checking starts.** `impl_arguments` reads `NamePath::type_arg_types`, which `Checker::lower_trait_arguments` fills, so name resolution calls `owner_arguments`, and `generic_function_type` completes the list.
- **`fill_type_defaults` rejects a list longer than the struct's parameters.** Step 7 runs after it and only when the list holds exactly the struct's count; `check_expr` checks each `NamePath` once, as its cache on `Expr::sem` ensures.
- **Recursion through trait impls.** `implemented_arguments` → `TraitFunctions::arguments` → `impl_arguments` → `decide_by_bounds` → `implemented_arguments` on the type's own arguments, which are strictly smaller types, or on a type parameter, which reads its bounds; it ends.
- **The fast path.** An impl without bound-decided parameters returns `owner_arguments` at once, so every existing call costs what it costs today.
- **Duplicate errors on a broken head.** `check_decided_parameters` skips an impl whose bound names no trait; `decide_by_bounds`' unknown case keeps a failed struct argument from causing a use error.

---

## Critical Files

- [src/sema/impls.cpp](src/sema/impls.cpp): `impl_arguments`, `owner_instance`, `implemented_arguments`, `TraitFunctions::arguments`, `impl_applies`; `implemented_arguments` is the precedent.
- [src/sema/check_infer.cpp](src/sema/check_infer.cpp): `match_type_args`, `infer_from_bounds`, `undecided_reason`, `settle_type_args`.
- [src/sema/collect_impls.cpp:142](src/sema/collect_impls.cpp#L142): `generic_impl_type`.
- [src/sema/check_impl.cpp](src/sema/check_impl.cpp): `check_impls`, `check_replaced_arguments`, `generic_call_type`, `trait_call_type`.
- [src/sema/check_expr.cpp:1047](src/sema/check_expr.cpp#L1047): `generic_function_type`.
- [src/sema/check_type.cpp:260](src/sema/check_type.cpp#L260): `check_bounds` and `check_function_bounds`, unchanged, which report the two-bounds case.
- [src/backend/instances.cpp:185](src/backend/instances.cpp#L185): `method_copy_name` and `bound_callee`.
- [tests/project/test_impl_grid.sh](tests/project/test_impl_grid.sh): the grid and its error section.
- [docs/spec/8-generics.md](docs/spec/8-generics.md), sections 8.3 and 8.6; [research/lookup-form.md](research/lookup-form.md) section 4.3.

---

## Non-Goals

- `ops::Key`, its default, its conversion and std's collections: plan 3.
- Parameters decided by anything but a bound's trait arguments, such as by a field's type: no use needs them.
- Bound-decided parameters on a family impl or on an impl of a struct that is not generic: no use needs them, and spec 8.6's errors stay.
- A bound-decided parameter on a generic function, which spec 8.3 already gives.
- Defaults on impl parameters: spec 8.2 keeps them out, and a decided parameter needs none.

---

## Notes

[^budget]: `src/` code lines, added and removed. `impls.h`: about 9 added, 3 removed (two new declarations, the renamed one, `TraitFunctions::arguments`). `impls.cpp`: about 23 and 6 (`impl_arguments` 10, `owner_instance` 2, `TraitFunctions::arguments` 5, `impl_applies` 4, a rename and `implemented_arguments`). `check_infer.cpp`: about 25 and 15 (the two functions' signatures and renamed bodies, the unknown case, the `by` loop). `check_internal.h`: 4 and 2. `collect_impls.cpp`: 4 and 3. `check_impl.cpp`: about 39 and 6 (`check_decided_parameters` 15, `report_undecided_parameter` 12, the callers). `check_expr.cpp`: about 9. `check_copies.cpp`: 4 and 1. `instances.cpp`, `index.cpp`, `resolve.cpp`: 1 and 1 each. About 121 added and 41 removed, a net of +80. With doc comments and blank lines, about 170 added and 55 removed. The research report estimated 50 to 100 lines for this plan.

[^optional]: An empty vector cannot mean "undecided", since an impl without type parameters already returns one, and a silent unknown in the place of `E` would let `same_arguments` match anything, so a generic trait impl `impl<K: Elem<E *>, E> Show for Keyed<K>` would apply to a `Keyed<Bag>` whose `Bag` implements `Elem<int>`, and the backend would print a copy with `E` unknown. The optional makes each caller decide, which the steps do one by one: the checker reports, `impl_applies` says the impl does not apply, the backend may rely on the check.

[^one-rule]: Two copies of the bound step would drift: a later change to how bounds match, such as plan 3's default, would reach one and not the other. Moving the step out of `Checker` is possible because it reads only `_impls` and `_types`. `match_type_args` and `InferredTypeArgs` stay in `check_infer.cpp`; `decide_by_bounds` is defined there and declared in `impls.h` for `impl_arguments`, as `check_internal.h` already notes the defining file of `value_snippet`.

[^through-bounds]: The checked body passes its arguments as the types its own bounds give. With `has<K: … + ops::Key<L>, V, L>` calling `m.get(k)` on a `Map<K, V>`, the body passes a `K` where `get`'s parameter is `L`, which `K`'s bound makes `L` of `has`. Reading the impl's arguments after substituting `K = String` would give `get`'s parameter `Str` while the copy of `has` still passes the value the check saw. Reading them through the bound first, then substituting, keeps the copy of `get` the one the body was checked against; the bound check at `has`'s call makes the two agree for a type with an impl.

[^two-bounds]: Spec 8.3 already answers this for functions: "A bound fills only the parameters still open: it never changes one decided already, nor clashes with it, and a bound the decided types then fail is reported as such (8.7), once." The impl's bounds are checked at every use by `check_function_bounds`, so a third message would say the same thing twice. At the head nothing can be wrong: `<A: Elem<E>, B: Elem<E>, E>` is fine for every `Pair` whose two types agree.

[^static-path]: `S<A>::f`, `Self::f` and a typedef's `T::f` carry their struct's arguments in `NamePath::head_type_arg_types`, which `Instances::name_text` ([src/backend/instances.cpp:178](src/backend/instances.cpp#L178)) and `adapter` in `src/backend/mocks.cpp` read as the copy's impl arguments. Storing the full list there keeps one list for checker, backend and mocks. Computing it from the instance through `impl_arguments` keeps the one answer; the written arguments only make the instance.

**Coordinator's note (2026-12-23):** questions 2 to 5 are decided as recommended, accepted by the user (2026-12-23) (copy names spell the decided arguments; trait impls may take bound-decided parameters; an instance that cannot decide an impl's extra parameter cannot call any of its functions; families keep one parameter). Question 1 is plan 3's to answer and is put to the user; it does not change this plan, whose rule for a type parameter without such a bound is the use error.

## Implementation Notes

- **The grid's `Elem` takes an offset.** The plan's `grid.cove` returned `self.key.first() + 1` from `E f()`, but `+` on an unbounded `E` is an error in a generic body (spec 8.8). `Elem::first(int x)` adds `x` in `Bag`'s impl instead, so `f`, `s` and `size` still give 171, 172 and 176. The static `s`, `keyed_f` and `keyed_size` name their parameter `x`, which the grid's doc-comment layout (`DOC x`) needs.
- **R12's names spell `struct Bag`.** The names file prints an instance's arguments as `describe_type` does, `grid::Keyed<struct Bag>::f`, as it already prints `grid::measure_of<struct Keyed<struct Bag>, int>`; the plan's `grid::Keyed<grid::Bag>::f` was a guess. The C names are the plan's.
- **The run test's copy name ends in `__long`.** Its impl also has `U`, so `head` on a `Shelf<Bag, long>` is `main__Shelf__head__main__Bag__long__int__long`; its body is `return main__Bag__main__Elem__first(&self->key);`, as Verification asks.
- **One more check in the grid:** completion's `member` lines for a `Keyed<Plain>` hold `key` and no `f`, the Uses row the plan's grid list left out.
- **`owner_instance` takes the struct's count of arguments** with no guard for fewer: every caller passes at least that many (`impl_type`, `copied_function`, `copy_spelling`, `generic_function_type`, the index's family member).
- **Audit round 1: the bound step ends (deviation, root fix).** The plan's Potential Challenges held that the recursion through `implemented_arguments`, `impl_arguments` and `decide_by_bounds` ends on ever smaller types; a decided parameter's type comes from another impl's trait arguments, so it may be the type itself or a larger one, and the compiler recursed until it crashed. Invariant restored: answering whether a type implements a trait, or applies an impl's bounds for it, ends. `implemented_arguments` and `satisfies`, the two entries every reader goes through (`impl_arguments`, `impl_applies`, the checker's bounds, `applicable_functions`), keep the (type, trait) questions in progress in `ImplTable::answering`; a question met again answers not implemented, as no finite answer exists. A question can only meet itself through a decided parameter, since a struct's arguments are smaller than the struct, so no existing answer changes. Growth can only come from deciding, so the bound step decides no type nesting past `MAX_TYPE_ARGUMENT_DEPTH`, the limit spec 8.5 sets on type arguments (audit round 2 moved the first cut out of `implemented_arguments`, where it also cut impls without decided parameters and replaced spec 8.5's error with a wrong bound error; the B2 root fix below moved it into the bound step). `decide_by_bounds` no longer asks an impl once every parameter is decided, which also kept a growing chain from asking each type twice per level. The use error's clause now says that a decided type "has an impl of trait '…' that does not apply to it" where it has one, and that a type parameter "has no bound naming trait '…'", rather than "does not implement trait". Spec 8.6 states the rule. The grid's `decided` section tests both cycles, the growth and the type parameter; the reviewer's probes reproduced the crash on the round-1 tip.
- **`function_type` in the index takes `.value()`,** as `method_copy_name` does: both of its callers pass only functions of `applicable_functions`, whose impl decides its parameters.
- **`decided_arguments`** returns the partial list (the struct's arguments, then the decided ones, null where none decides) that `impl_arguments`, `check_decided_parameters` and `report_undecided_parameter` each built by the same three steps (audit round 1, advisory folded with the fix as it shortens the code).
- **Size, over the budget; accepted by the user (2026-12-23).** User decision: the overrun is accepted, the crash fix's and about 15 lines more for the B2 root fix. Before the round-1 fix the branch added 147 code lines and removed 54 (net +93), 187 lines in all, shortstat net +145. The termination fix brought it to 169 added and 56 removed (net +113), 219 in all, shortstat net +184. With the B2 root fix and the fresh audit's fixes it adds 226 code lines and removes 72: net +154 against the budget's +105, 301 lines in all against 210, and a shortstat net of +265 against +150. The root fix and its audit fixes come to a net of 41 code lines rather than about 15: the bound step became a function of its own, `decide_by_bound`, which keeps each open parameter's reason, `start_answering` records the cycle's reason in one place for both questions, and the bound step asks each decided parameter's bounds once, and `start_answering` caps the questions in progress.
- **B2 root fix: a cut-off records its reason where it happens (user decision, 2026-12-23, after audit round 3).** Round 3 found that an instance nesting past 32 levels lost its decided parameters even where deciding was finite, and that the use error then worked out its reason again through `implemented_arguments`, which has no cut, so it read "implements 'Elem<int>', which does not match 'Elem<E>'", which is false. Invariant restored: an error's reason for a cut-off "no" is the cut-off's own. `ImplTable::cut_off` holds the reason, written where a cut-off answers no: `start_answering`, which `implemented_arguments` and `satisfies` share, for a question met again ("whether 'X' implements trait 'Tr' depends on itself"), and `decide_by_bound` for a decided type too deep ("an impl's parameter 'E', which trait 'Elem' decides, would nest more than 32 levels deep"). `decide_by_bounds` gives back the reason it found when its bounds leave nothing open, so a cut-off that another bound made up for is no reason; this is the one place where a "no" can turn into a "yes", as every other answer needs all of its parts. `check_bounds` clears it before `satisfies` and appends it to the spec 8.7 error; `undecided_by_bounds` clears it, runs the bound's step again and gives it as the clause. The depth cut moved from `decided_arguments`, where it cut a whole instance, to the bound step's fill, where it cuts only a type that would itself nest too deep, so a deep instance with a finite decided type decides and gets spec 8.5's error from the backend, as an impl without decided parameters does. One check of a type argument's nesting, `nests_too_deep` beside `MAX_TYPE_ARGUMENT_DEPTH`, serves `Instances::fits`, `check_copies_of` and the bound step; `type_nesting` became local to `types.cpp`. The grid checks the cycle in a use error and in a bound error, growth past the limit in a bound error, a decided type too deep in a use error, and spec 8.5's error for a 34-level instance with a decided impl, called directly and through a bounded generic. The type_nesting memoization issue on main stays out of scope; it gets its own plan.
- **Fresh audit round 1 after the B2 root fix.** Four fixes, each restoring an invariant. (1) A decided parameter's bounds are asked once per decision (`decide_by_bounds`' `asked`), since a bound's answer depends on the decided type alone; asking every bound again on each pass made a chain that fails at its end take time doubling per level (24 levels: minutes, now 0.04 s; the grid times it). Every caller reads only the filled `args`, `via` and the reasons, which asking once leaves the same. (2) Only an impl's parameters take the depth cut (`why` given, by `decided_arguments`): a function's own parameters (spec 8.3) never form a chain, and their type too deep is spec 8.5's error again, as on main. (3) The reason of a cut-off belongs to the parameter it left open, not to the table: `decide_by_bound` saves `ImplTable::cut_off`, clears it for its question and puts it back, so a question's cut-off reaches only the parameters that bound's arguments name, and records a depth cut for the one parameter it leaves open; `decided_arguments` leaves the first open parameter's reason in `cut_off`, empty where that one was left open otherwise, which `report_undecided_parameter` reads, so the use error no longer runs the bound's step again. Invariant: a cut-off sets `cut_off`, `decided_arguments` sets it to the first open parameter's reason, empty for one left open otherwise, and anything else leaves it as it was, so a reader that clears it before asking (`check_bounds`), or reads it right after `decided_arguments` (`report_undecided_parameter`), reads exactly why its question failed; the grid checks a cut-off on one parameter beside another parameter open for another reason, in a bound error and in a use error. (4) The query's notes said every impl that does not apply fails the type's bounds; an impl that does not decide its parameters does not apply for another reason, so `cove query def` and `impls` now say only that the impl does not apply and point to spec 8.6 and 8.7, where a call reports why (`src/sema/query.cpp`, `tests/project/test_query.sh`, `docs/build/queries.md`). Also: ARCHITECTURE's account of `cut_off`, the doc comments of `decide_by_bounds` and `undecided_by_bounds`, a grid check of the "has an impl of trait '…' that does not apply to it" clause, and spec 8.6's sentence on what gives a function's type parameters. Skipped advisories: limiting the `answering` bookkeeping to impls with decided parameters (not measured; a set insertion per trait question); the depth reason names the parameter and trait but not the impl.
- **Fresh audit round 2: a chain too long to follow ends (my choice, accepted by the user (2026-12-24): the limit, 256).** With each parameter asked once, a chain of decided types that stays within spec 8.5's nesting but has very many links, as a type-level counter's 2^n types, recursed until the stack overflowed (13 bits: SIGSEGV). Invariant restored: answering whether a type implements a trait ends without exhausting the stack. `start_answering`, the one entry of both questions, answers no once `MAX_OPEN_QUESTIONS` (256) are in progress, recording "answering whether 'X' implements trait 'Tr' needs more than 256 such questions at once" as the cut-off, which the per-parameter reasons carry to the error as they carry the others. Every reader of `answering` goes through `start_answering`, and a question that is not answered is a "no", as for a cycle, so no answer within the limit changes. 256 questions take under 512 KB of stack in the release build (checked with `ulimit -s 512`), leaving room for ASan's larger frames; a chain written by hand takes a few, and a type nesting 32 levels about 64. Spec 8.6 states the limit; the grid checks a 13-bit counter. The round also corrected the account of `cut_off`'s contract in `impls.h`, ARCHITECTURE and the note above, which said a "no" of another cause empties it; only `decided_arguments` does. Found later, not fixed (round 2's F1, for the user): the use error names the first open parameter by position, so where it is open only because a parameter after it is, it reads "it has no default", which is never true of an impl's parameter, instead of the reason of the parameter where the chain broke.
- **After the audit: the size accepted and the use error's parameter fixed (user decisions, 2026-12-23).** The user accepted the branch at a net of +154 code lines against the budget's +105, and asked that round 2's found-later F1 be fixed, and that the exponential time of two recursive questions per link (round 3's found later) stay out, as a known gap in `.agents/ssot/generic-impls.md`, for a later plan with remembering finished answers and memoizing `type_nesting`. F1: the use error named the first open parameter by position, so for `impl<K: Elem<E>, F, E: Alt<F>> Keyed<K>` it named `F`, open only because `E` is, and said "it has no default", never true of an impl's parameter. Invariant restored: the error names the parameter where deciding stopped, the first open one that a decided parameter's bound names, whose reason the bound step kept. One function, `undecided_parameter`, answers which one, for `decided_arguments`, which publishes that parameter's reason in `ImplTable::cut_off`, and for `report_undecided_parameter`, which names it, so the name and the reason cannot disagree; `undecided_by_bounds` already reads only bounds of decided parameters, so its clause fits the parameter so chosen. Where no open parameter is named by a decided one's bound, which the head check rules out, the first open one is named as before. Spec 8.6 states the rule; the grid checks it with a depth reason and with a mismatch. The fix adds 14 code lines rather than the 3 estimated, as both readers need the one function: the branch now adds 239 code lines and removes 71, a net of +168 against the accepted +154, 319 lines in all, and a shortstat of +376/−88.
