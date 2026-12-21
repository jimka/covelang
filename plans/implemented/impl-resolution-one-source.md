# Impl Resolution From One Source — Implementation Plan

## Overview

This plan restructures how the compiler answers "which function does type `X` use for name `f`", inherent or of trait `Tr`. On `main` that answer is put together at about 40 places in 13 C++ files and in `tools/docs/gen_api.py`. Each place combines a type's own impls with its generic's, or with a C struct's declaration in another C file, by its own rule. After this plan, one table per type answers it: `TypeFunctions` in [src/sema/impls.h](src/sema/impls.h). Declaration collection fills it once, and every reader in the checker, the backend, the editor index and the API reference reads it. Two smaller rules move to one place each as well: the type arguments a type passes to a generic impl's parameters, and the type that `T` names in `T::f`.

The plan adds no language feature. It fixes the wrong answers that the old copies of the rule gave, and the grid under `## Expected Behaviour` lists them. A typedef of an instance becomes a valid impl head (`impl IntBox` with `typedef Box<int> IntBox;`). Static functions written on a C struct's declaration are reached through `T::f` on its definition, as its methods already are. `T::Tr::f` finds a trait impl written on such a declaration. The editor index's `static` lines give an instance's types, and the API reference lists under a typedef every impl that applies to its type. This is plan 0 of the lane-type generics redo ([research/lane-type-generics.md](research/lane-type-generics.md)). Plans 1–4 then change only how the table is filled.

**Budget.** `src/`: at most 360 added code lines, counted by the formula in `## Verification`, and at most 30 more code lines added than removed. The estimate is about 350 added and 343 removed, so close to neutral ([Addendum: Size](#addendum-size)). With comments and blank lines, at most 600 added lines. `tools/docs/gen_api.py`: at most 15 added lines. `tests/`: at most 380 added lines, most of them the grid test.

---

## Architecture Decisions

### Three rules, each answered in one place

The plan changes three rules that existing code relies on. [Addendum: Readers on main](#addendum-readers-on-main) lists every reader with its file and line.

| Rule on `main` | Readers | New single answer |
|---|---|---|
| A. A type has its own impls, then its *shared symbol's* (an instance's generic, or another module's declaration of a C struct's tag) that its own do not hide. Each reader decides that pairing itself. | 40 places: `impls.cpp`, `resolve.cpp`, `lookup.cpp`, `check_type.cpp`, `check_expr.cpp`, `check_impl.cpp`, `check.cpp`, `check_copies.cpp`, `instances.cpp`, `unused_imports.cpp`, `tests.cpp`, `index.cpp`, `gen_api.py` | `functions_of(table, type)` returns the type's `TypeFunctions`, already merged |
| B. The arguments a type passes to a generic impl's type parameters are `type->tag->type_args`. | 7 places: `check_impl.cpp` (2), `check_copies.cpp`, `check_type.cpp`, `index.cpp`, `instances.cpp`, `resolve.cpp` | `impl_arguments(impl, type)` |
| C. An impl head that names a generic struct, typedef or not, is the generic, so `impl IntBox` is rejected. `T::f` carries the symbol `T` names, not the type. | `collect_impls.cpp` (`resolve_impl_struct`), `resolve.cpp` (`resolve_impl`, `resolve_type_path` and its callers), `ast.h` (`Qualifier::impls`) | heads and qualifiers resolve to the type they name |

The precedent is the existing `ImplTable` ([src/sema/impls.h:51](src/sema/impls.h#L51)). Collection already keys it by the symbol impls are on, and `lookup_impl_function` ([src/sema/impls.cpp:122](src/sema/impls.cpp#L122)) already gathers the inherent half of rule A in one function. The plan extends that table to hold both halves already merged, so lookups stop merging. The fill runs once, after every impl is collected, at the end of `collect_impls`, as `claim_symbol_names` runs once after it ([src/sema/collect.cpp:852](src/sema/collect.cpp#L852)).[^precedent]

### `TypeFunctions`: a type's functions after hiding

`ImplTable::by_owner` maps each symbol that impls are on to a `TypeFunctions`. That holds its inherent methods by name, its inherent static functions by name, one `TraitFunctions` per trait it implements, every impl that contributes, and its shared symbol. Collection fills each entry with the symbol's own impls. `add_shared_functions` then adds to each entry the shared symbol's functions that the entry does not hide:

- An inherent function hides the shared symbol's function of the same name **and kind**, method or static. A function of the other kind hides nothing. This is the rule `lookup_impl_function` applies on `main`, and `tests/project/test_query.sh` relies on it for a C struct's `four`.[^kind]
- An own impl of a trait replaces the shared symbol's impl of that trait whole (spec 8.6, today's rule). Plan 3 changes this one line to per function.
- Both kinds of shared symbol give everything they have: a generic gives its functions to its instances, and a C tag's declaration gives its functions to the tag's definitions, static functions included. That last part is the fix for spec 2.4.[^twin]

`functions_of(table, type)` picks the entry: the type's own symbol when it has impls, else its shared symbol, else an empty table. A type and every typedef of it therefore get the same answer.

| Impls | `functions_of(Box<char>)` | `functions_of(Box<long>)` |
|---|---|---|
| `impl<T> Box<T> { f; calls; static s }` and `impl Box<char> { f; static s }` | methods `f` (Box<char>'s) and `calls` (generic's); statics `s` (Box<char>'s) | methods `f`, `calls`; statics `s`, all generic's |
| plus `impl<T> Named for Box<T>` and `impl Named for Box<char>` | trait `Named`: Box<char>'s impl only | trait `Named`: the generic impl |
| C: `opaque` writes `impl struct node { f; static s }`, `main` writes `impl struct node { own }` | — | `functions_of(struct node)` read in `main`: methods `own`, `f`; statics `s` |

### Readers ask the table and nothing else

Every reader of rule A calls one of five functions in `impls.h`: `functions_of`, `trait_function`, `lookup_impl_function` (now taking a `TypeFunctions`), `counterpart` or `hidden_function`. The old entry points are removed, not left beside the new ones: `TypeImpls`, `ImplTable::by_type`, `find_trait_impl`, `find_type_trait_impl`, `find_operator_impl`, `hiding_function`, `typedef_impls`, `Qualifier::impls`, and the public `impl_type_symbol` and `shared_impl_symbol`, which become file-local in `impls.cpp`. `ImplInfo::functions` is renamed `ImplInfo::defined`. After the rename, its readers are only those asking what one impl block defines: trait conformance, the const-twin hint, `std::slice`'s `_m` twin and the fill itself.[^rename]

A reader that checks scope (spec 3.5) checks the module of the function it found (`function->impl->module`), not the module of a trait's impl. On `main` both are the same module. After plan 3 they may differ, and these readers then stay correct without change.

### `impl_arguments`: the arguments a type gives a generic impl

`impl_arguments(impl, type)` returns the type arguments `type` passes to `impl`'s type parameters. For a generic impl that is an instance's `type_args`, and otherwise it is empty. All seven readers of rule B call it instead of reading `type->tag->type_args`. Plan 3 extends this one function so that a vector type gives its lane type.

### `T::f` resolves on the type `T` names

`Qualifier::impls`, a symbol, becomes `Qualifier::type`: the type `T` names in `T::f`. Resolution sets it in one helper, `qualifier_type`, for every kind of head:

| `T` | `Qualifier::type` |
|---|---|
| a C typedef | its type |
| a Cove typedef | `typedef_head_type`, so `IntBox` is `struct Box<int>` |
| `Self` | the type its impl is on: `owner_type` of the impl's `target.sym` |
| a generic struct with arguments, `Box<long>` | the instance, defaults filled in |
| a generic struct whose arguments name no instance (`Box::` while typing, or an error) | the generic's own tag type, which reaches the generic's functions, as on `main` |
| any other struct, C struct, built-in or instance symbol | `owner_type` of the symbol |

`resolve_type_path` then looks up `functions_of(_impls, type)`. The editor index reads `Qualifier::type` for its `static` lines, so a `static` line gives the function's type as that `T` has it. When no arguments are written before `::`, the head's type arguments come from `impl_arguments(*path.sym->impl, type)`. That one line replaces the typedef-only line that set them before lookup.[^head-args]

### A typedef of an instance is an impl head

`resolve_impl_struct` ([src/sema/collect_impls.cpp:153](src/sema/collect_impls.cpp#L153)) takes a Cove typedef whose type is an instance as that instance, through `type_symbol`, exactly as `impl Box<int>` is taken. `impl IntBox` and `impl Box<int>` then share one symbol. A function defined in both is the clash error of spec 3.2, and a trait implemented in both is the error of spec 3.3. Inside such an impl, `Self` is that instance's type symbol, as it is in `impl int`. This closes the known gap "a typedef of an instance is not an impl head" in [.agents/ssot/generic-impls.md](.agents/ssot/generic-impls.md).[^typedef-head]

### The editor index and the API reference read the table

- `own_members` (the `member` lines), `statics_at` (the `static` lines) and the `alias` lines in `Indexer::members` each iterate `functions_of(type)` of the type they describe. Each gives a function's type as `function_type(type, function)`: the declared type, with the generic impl's parameters bound to `impl_arguments`. The index's own hiding rule (`hidden`), its owner lookup (`impl_owner`) and its pairing of symbols (`TypedefNames`) are deleted.
- `tools/docs/gen_api.py` reads the index's `alias` lines. It lists an impl under each documented typedef that has an `alias` line at the impl's head, and makes an impl's function a member of each typedef that has an `alias` line at the function. It no longer decides from the name that the impl head writes. The heading and the doc-comment scope still come from the head's name, as on `main`.[^gen-api]

---

## Public API

All in [src/sema/impls.h](src/sema/impls.h).

```cpp
/** One impl block after collection. */
struct ImplInfo {
    ImplDecl *decl = nullptr;
    Module *module = nullptr;
    Symbol *type = nullptr;
    Symbol *trait = nullptr;

    /**
     * The functions this block defines, by name: what conformance and a block's own twins read. A type's functions
     * are its TypeFunctions, never this.
     */
    std::unordered_map<std::string, Symbol *> defined;   // was `functions`
};

/** The functions of one trait that a type has (spec 3.3, 8.6). */
struct TraitFunctions {
    /** The impl that makes the type implement the trait: its own, else its shared symbol's. */
    const ImplInfo *impl = nullptr;

    /** The trait's functions the type has, by name. */
    std::unordered_map<std::string, Symbol *> functions;
};

/**
 * The impl functions a type has (spec 2.4, 3.4, 8.6): its own impls', then those of its shared symbol, an instance's
 * generic or a C tag's declaration in another C file, that its own do not hide. Read through functions_of.
 */
struct TypeFunctions {
    std::vector<const ImplInfo *> impls;                      // every impl that contributes, own first
    std::unordered_map<std::string, Symbol *> methods;       // inherent methods by name
    std::unordered_map<std::string, Symbol *> statics;       // inherent static functions by name
    std::vector<TraitFunctions> traits;                      // one per trait implemented
    const Symbol *shared = nullptr;                          // whose functions follow the own impls'

    /** The entry of `trait`, or null if the type does not implement it. */
    const TraitFunctions *implemented(const Symbol &trait) const;

    /** Every function: methods, static functions, then each trait's, in no fixed order. */
    std::vector<Symbol *> every_function() const;
};

struct ImplTable {
    std::deque<ImplInfo> all;
    std::unordered_map<const Symbol *, TypeFunctions> by_owner;   // was `by_type` of `TypeImpls`
    std::unordered_map<const TagInfo *, Symbol> c_structs;         // unchanged
    std::unordered_map<std::string, Symbol> type_symbols;          // unchanged
    std::unordered_map<std::string, const Symbol *> declared_c_structs;   // unchanged
};

/** Give each entry of by_owner its shared symbol's functions it does not hide; once, after every impl is collected. */
void add_shared_functions(ImplTable &table, TypeTable &types);

/** The impl functions `type` has, qualifiers ignored; an empty table for null or a type without impls. */
const TypeFunctions &functions_of(const ImplTable &table, const SemType *type);

/** `type`'s function `name` of `trait`, whichever impl gives it (spec 3.3, 8.6); null if none. */
Symbol *trait_function(const ImplTable &table, const SemType *type, const Symbol &trait, const std::string &name);

/** The function `functions` has in the place of `function`: same trait, or inherent, same name and kind; or null. */
Symbol *counterpart(const TypeFunctions &functions, const Symbol &function);

/** The function of its impl's shared symbol that `function` stands in for, of either kind (spec 8.6); or null. */
const Symbol *hidden_function(const ImplTable &table, const Symbol &function);

/** The type arguments `type` gives `impl`'s type parameters (spec 8.6): an instance's for a generic impl, else none. */
std::vector<const SemType *> impl_arguments(const ImplInfo &impl, const SemType *type);

/** The type a symbol impls are on stands for: its `type`, else its tag's (a struct, a C struct, a generic's own). */
const SemType *owner_type(TypeTable &types, const Symbol &owner);

/** The entry of `functions` for the std::ops trait named `trait` (spec 8.8), or null. */
const TraitFunctions *find_operator_functions(const TypeFunctions &functions, std::string_view trait);

/** Spec 3.4 steps 3–4 on `functions`: an inherent function of `kind` in scope, else exactly one trait's. */
ImplLookup lookup_impl_function(const TypeFunctions &functions, const std::string &name, const Module &from,
                                ImplFunctionKind kind);

/** Unchanged signature; now answered by counterpart on the instance's TypeFunctions. */
CopiedFunction copied_function(const ImplTable &table, TypeTable &types, const Symbol &generic,
                               std::vector<const SemType *> args);
```

Removed from `impls.h`: `TypeImpls`, `impl_type_symbol`, `shared_impl_symbol` (both become file-local, named `own_symbol` and `shared_symbol`), `hiding_function`, `find_trait_impl`, `find_type_trait_impl` and `find_operator_impl`. Also removed: `typedef_impls` ([src/sema/lookup.h:171](src/sema/lookup.h#L171)). In [src/parse/ast.h:89](src/parse/ast.h#L89), `Qualifier::impls` becomes `const SemType *type = nullptr; // the type T names in T::f (resolve's qualifier_type)`. In [src/sema/check_internal.h:618](src/sema/check_internal.h#L618), `record_operator`'s last parameter `const ImplInfo *impl` becomes `const Symbol *function`.

---

## Internal Structure

The fill, in `impls.cpp`. `own_symbol` and `shared_symbol` are today's `impl_type_symbol` and `shared_impl_symbol` bodies, unchanged, moved into the anonymous namespace.

```cpp
/** The entry of `owner`, or null. */
const TypeFunctions *owned(const ImplTable &table, const Symbol *owner);

/** Add to `own` the functions of `shared` that `own` does not hide (TypeFunctions). */
void add_unhidden(TypeFunctions &own, const TypeFunctions &shared) {
    own.methods.insert(shared.methods.begin(), shared.methods.end());    // insert keeps an existing name
    own.statics.insert(shared.statics.begin(), shared.statics.end());

    for (const ImplInfo *impl : shared.impls) {
        if (impl->trait == nullptr || own.implemented(*impl->trait) == nullptr) {
            own.impls.push_back(impl);
        }
    }

    for (const TraitFunctions &trait : shared.traits) {
        if (own.implemented(*trait.impl->trait) == nullptr) {
            own.traits.push_back(trait);
        }
    }
}

void add_shared_functions(ImplTable &table, TypeTable &types) {
    for (auto &[owner, functions] : table.by_owner) {
        functions.shared = shared_symbol(table, owner_type(types, *owner));

        if (const TypeFunctions *shared = owned(table, functions.shared)) {
            add_unhidden(functions, *shared);
        }
    }
}

const TypeFunctions &functions_of(const ImplTable &table, const SemType *type) {
    static const TypeFunctions none;
    const TypeFunctions *own = type != nullptr ? owned(table, own_symbol(table, type)) : nullptr;
    const TypeFunctions *shared = type != nullptr && own == nullptr ? owned(table, shared_symbol(table, type)) : nullptr;

    return own != nullptr ? *own : shared != nullptr ? *shared : none;
}
```

A shared symbol (a generic, or a C tag's declaration) never has a shared symbol of its own. So the loop in `add_shared_functions` reads only entries it never changes, and the order of `by_owner` does not matter. `owner_type` of a generic is the generic's own tag (`tag_for_symbol`), which `types.cpp:712` already makes.

The lookup, without the generic merging it does on `main`:

```cpp
ImplLookup lookup_impl_function(const TypeFunctions &functions, const std::string &name, const Module &from,
                                ImplFunctionKind kind) {
    ImplLookup result;
    bool method = kind == ImplFunctionKind::Method;
    Symbol *function = named(method ? functions.methods : functions.statics, name);

    if (function != nullptr && impl_in_scope(from, *function->impl->module)) {
        result.outcome = ImplLookup::Outcome::Found;
        result.function = function;

        return result;
    }

    result.out_of_scope = function;     // an inherent function out of scope still hides the traits' (spec 3.5)

    for (const TraitFunctions &trait : functions.traits) {
        Symbol *candidate = named(trait.functions, name);

        if (candidate == nullptr || candidate->decl->has_self != method) {
            continue;
        }

        if (impl_in_scope(from, *candidate->impl->module)) {
            result.candidates.push_back(candidate);
        } else if (result.out_of_scope == nullptr) {
            result.out_of_scope = candidate;
        }
    }

    // ... Found / Ambiguous from candidates, as today (impls.cpp:166-172)
}
```

Hiding questions, both answered from the table:

```cpp
Symbol *counterpart(const TypeFunctions &functions, const Symbol &function) {
    const Symbol *trait = function.impl->trait;

    if (trait == nullptr) {
        return named(function.decl->has_self ? functions.methods : functions.statics, function.name);
    }

    const TraitFunctions *implemented = functions.implemented(*trait);

    return implemented != nullptr ? named(implemented->functions, function.name) : nullptr;
}

const Symbol *hidden_function(const ImplTable &table, const Symbol &function) {
    const TypeFunctions *own = owned(table, function.impl->type);
    const TypeFunctions *shared = own != nullptr ? owned(table, own->shared) : nullptr;
    // inherent: shared->methods, else shared->statics, by name; trait: shared->implemented(trait)->functions by name
}

CopiedFunction copied_function(const ImplTable &table, TypeTable &types, const Symbol &generic,
                               std::vector<const SemType *> args) {
    const std::vector<TypeParam> *head = generic.impl_type_params();
    auto own = args.begin() + static_cast<std::ptrdiff_t>(head != nullptr ? head->size() : 0);
    const SemType *instance =
        head != nullptr ? types.tag_type(types.instance_tag(*generic.impl->type, {args.begin(), own})) : nullptr;
    const Symbol *hider = instance != nullptr ? counterpart(functions_of(table, instance), generic) : nullptr;

    return hider != nullptr && hider != &generic ? CopiedFunction{hider, {own, args.end()}}
                                                 : CopiedFunction{&generic, std::move(args)};
}
```

`hidden_function` looks the name up in both kinds on purpose. The signature check of spec 8.6 must catch an instance's method `get` that hides a generic static `get` and report it as the wrong static-ness.

Resolution, in `resolve.cpp`:

```cpp
/** Qualifier::type for `T` in `T::f` (the decision's table); null when `T` names none of those. */
const SemType *qualifier_type(const NamePath &path, Symbol *head, const CName *c_typedef) {
    if (c_typedef != nullptr) {
        return c_typedef->type;
    }

    if (path.segments[0].name == "Self" && _self_impl != nullptr) {
        return owner_type(_types, *_self_impl->target.sym);
    }

    if (head != nullptr && head->kind == SymbolKind::Typedef) {
        return typedef_head_type(*head, _types);
    }

    Symbol *type = head != nullptr ? struct_behind(*head) : nullptr;

    return type == nullptr ? nullptr : type->is_generic() ? instance_type(path, *type) : owner_type(_types, *type);
}

void resolve_type_path(NamePath &path, const SemType *type, std::span<const Ident> rest) {
    path.qualifiers[path.segments.size() - rest.size() - 1].type = type;
    const TypeFunctions &functions = functions_of(_impls, type);

    if (rest.size() == 1) {
        resolve_type_function(path, functions, rest[0].name);
    } else {
        resolve_trait_function_of_type(path, functions, rest);
    }

    // `T` names a generic struct or one of its instances (spec 8.6).
    bool generic = type != nullptr && type->kind == SemKind::Tag && type->tag->sym != nullptr &&
                   type->tag->sym->is_generic();

    if (generic && path.sym != nullptr && path.sym->impl_type_params() == nullptr) {
        path.head_type_args.clear();
        path.head_type_arg_types.clear();
    } else if (path.sym != nullptr && path.sym->impl != nullptr && path.head_type_args.empty()) {
        path.head_type_arg_types = impl_arguments(*path.sym->impl, type);   // a typedef's, or `Self` in `impl IntBox`
    }
}
```

`instance_type` is today's `instance_impls` ([src/sema/resolve.cpp:1191](src/sema/resolve.cpp#L1191)). It reads only `path.head_type_args`, since a typedef no longer goes through it. It returns `_types.tag_type(_types.instance_tag(generic, args))` when the arguments name an instance, else `owner_type(_types, generic)`.

The index's `alias` lines, in `Indexer::members`:

```cpp
for (const auto &[type, to, name] : typedef_names()) {      // std::set<std::tuple<const SemType *, std::string, std::string>>
    const TypeFunctions &functions = functions_of(_program.impls, type);

    for (const ImplInfo *impl : functions.impls) {
        _sorted.push_back("alias\t" + head_place(*impl) + '\t' + to + '\t' + name + trait_part(*impl) + '\n');
    }

    for (const Symbol *function : functions.every_function()) {
        _sorted.push_back("alias\t" + target_of(function->loc) + '\t' + to + '\t' + name +
                          trait_part(*function->impl) + '\n');
    }
}
```

`typedef_names()` keeps its three sources: each instance tag (its own spelling at the generic's place), each module's Cove typedefs (`typedef_head_type`) and each module's visible C typedefs (`c.type`). It now gives `(type, place, name)` triples in a `std::set`, which removes duplicates as today's set does. `head_place(impl)` is the place `impl_line` computes today (the head's last name segment, else `impl`), moved into a helper both use. `trait_part(impl)` is `"::" + trait name` or empty.

---

## Ordered Implementation Steps

1. **Write the grid test first.** Create `tests/project/test_impl_grid.sh` as `## Expected Behaviour` specifies. In `tests/project/test_query.sh`, change the twin block's comment (lines 795–797) and its `Bar::one` check (line 836), as `## Expected Behaviour` (Tests that change) says. Against the main tree's existing `build/release/cove` the test fails as a whole, since `impl IntBox` is an error there. With `impl IntBox` and its cells left out, only the cells marked *fixed* fail. Check that once by hand, then keep the full fixture.

2. **The table types** in [src/sema/impls.h](src/sema/impls.h): add `TraitFunctions`, `TypeFunctions` and the functions of `## Public API`. Rename `ImplInfo::functions` to `defined` and `ImplTable::by_type` to `by_owner` of `TypeFunctions`, and delete `TypeImpls`. Keep the old declarations until step 9.

3. **The table functions** in [src/sema/impls.cpp](src/sema/impls.cpp): move `impl_type_symbol` and `shared_impl_symbol` into the anonymous namespace as `own_symbol` and `shared_symbol`. Add `owned`, `named`, `add_unhidden`, `add_shared_functions`, `functions_of`, `TypeFunctions::implemented`, `TypeFunctions::every_function`, `trait_function`, `counterpart`, `hidden_function`, `impl_arguments`, `owner_type` and `find_operator_functions`. Rewrite `lookup_impl_function` and `copied_function` as `## Internal Structure` shows.

4. **Collection** in [src/sema/collect_impls.cpp](src/sema/collect_impls.cpp):
    - `collect_impl` (line 396): fill `table.by_owner[type]`. Push `&info` onto `impls`. Add each inherent function to `methods` or `statics` by `decl.has_self`. After the item loop, push `TraitFunctions{&info, info.defined}` for a trait impl.
    - `clashing_function` (line 313): for an inherent impl, look in both `methods` and `statics`, since spec 3.2 makes a name unique across kinds.
    - `implements_already` (line 264): read `by_owner`'s `implemented(trait)` for `type` and for the twin, in place of `find_trait_impl`.
    - `collect_impls` (line 416): call `add_shared_functions(program.impls, program.types)` after the loop.
    - `resolve_impl_struct` (line 187): after `sym` is looked up, a `sym` of kind `Typedef`, not `is_tag`, with no type arguments written, whose `typedef_head_type` is a `SemKind::Tag` with type arguments, sets `impl.head = sym` and returns `&type_symbol(program, named, path.loc())`.

    Check: `grep -n "inherent_functions\|trait_impls\|by_type" src/sema/collect_impls.cpp` finds nothing.

5. **Resolution** in [src/sema/resolve.cpp](src/sema/resolve.cpp), with [src/parse/ast.h:100](src/parse/ast.h#L100) (`Qualifier::impls` becomes `type`) and [src/sema/lookup.cpp:726](src/sema/lookup.cpp#L726) (delete `typedef_impls` and its declaration in `lookup.h`):
    - `resolve_impl` (line 221): `instance` also requires `!impl.target.type_args.empty()`. An impl headed by a typedef of an instance then gets `_self_sym = impl.target.sym`, the instance's type symbol, as `impl int` does.
    - Add `qualifier_type` and turn `instance_impls` into `instance_type` (`## Internal Structure`).
    - `resolve_impl_path` (line 1053): the C typedef branch calls `resolve_type_path(path, c_typedef->type, rest)`. The typedef branch (line 1098) and the struct branch (line 1105) both call `resolve_type_path(path, qualifier_type(path, head, nullptr), rest)`. Delete the line that set `head_type_arg_types` from the typedef (line 1103); `resolve_type_path` now sets them.
    - `record_unfinished_head` (line 1119): assign `path.qualifiers` for `Self::` too, and set the head segment's `type` by `qualifier_type`.
    - `resolve_type_path` (line 1161) as `## Internal Structure` shows. `resolve_type_function`, `report_no_static_function` and `resolve_trait_function_of_type` take a `const TypeFunctions &` in place of `type` and `generic`.
    - `resolve_trait_function_of_type` (line 1271): take `implemented(*trait)`. Find the function by name in it. Test scope on the function's impl module when it exists, else on the entry's impl module. `bind_trait_function` (line 1308) takes the `TraitFunctions`.
    - `note_hidden_by_module` (line 672): `lookup_impl_function(functions_of(_impls, owner_type(_types, *type)), name, _module, ImplFunctionKind::Static)`.

    Check: `grep -n "generic\b" src/sema/resolve.cpp` shows no `const Symbol *generic` parameter left on these functions.

6. **The checker.** Each change replaces a reader of [Addendum: Readers on main](#addendum-readers-on-main):
    - [src/sema/check_type.cpp](src/sema/check_type.cpp):
        - `satisfies` (line 216) takes `functions_of(_impls, unqualified).implemented(trait)` and binds bounds through `impl_arguments(*impl, unqualified)`.
        - `lookup_own_member` (line 718) and `lookup_unpromoted` (line 781) drop their `tag.sym != nullptr || shared_impl_symbol(...)` gates; an empty table answers NotFound.
        - `lookup_type_impls` (line 838) becomes `lookup_impl_function(functions_of(_impls, type), name, *_module, kind)`.
        - Line 160 uses `owner_type`.
    - [src/sema/check_expr.cpp:2162](src/sema/check_expr.cpp#L2162): `!functions_of(_impls, target).impls.empty()`.
    - [src/sema/check_impl.cpp](src/sema/check_impl.cpp):
        - `check_impls` (line 172): `hidden_function(_impls, *function)`, with the substitution bound through `impl_arguments(*hidden->impl, impl.type->type)`.
        - `check_trait_conformance` (line 259) and `check_const_receiver` (line 358) read `defined`.
        - `generic_call_type` (line 476): `impl_arguments(*function.impl, receiver)`.
        - `trait_call_type` (line 633): take the `TraitFunctions` and the function as `resolve_trait_function_of_type` does, test scope on the function's impl module, and pass `function.impl` to `check_const_receiver` and `report_missing_trait_impl`.
        - `struct_operator_type` (line 706): `find_operator_functions(functions_of(_impls, type), entry.trait)`, then pass the entry's function named `entry.method` to `record_operator`.
        - `record_operator` (line 724) takes `const Symbol *function`; `bounded_operator_type` passes `nullptr`.
    - [src/sema/check.cpp:573](src/sema/check.cpp#L573): `trait_function(_impls, expr->receiver_type, *expr->bound_trait, method)`.
    - [src/sema/check_copies.cpp:178](src/sema/check_copies.cpp#L178): `trait_function`, then `args = impl_arguments(*function->impl, receiver)`.

    Check: `grep -rn "tag->type_args" src/sema/check_impl.cpp src/sema/check_copies.cpp src/sema/check_type.cpp` shows only `check_impl.cpp:150-151` (the head's bounds) and `check_type.cpp:513`.

7. **The backend and the other readers:**
    - [src/backend/instances.cpp](src/backend/instances.cpp): `method_copy_name` (line 188) uses `impl_arguments(*method.impl, receiver)`; `bound_callee` (line 333) uses `trait_function`.
    - [src/backend/c_printer.cpp:100](src/backend/c_printer.cpp#L100): `defined`.
    - [src/sema/unused_imports.cpp:623](src/sema/unused_imports.cpp#L623): take the operator's method from `find_operator(expr.op)`, then `trait_function`, and bring the found function's `impl->module`.
    - [src/sema/tests.cpp:72](src/sema/tests.cpp#L72): `replaced_function` keeps its instance test (`type->kind == SemKind::Tag`) and calls `hidden_function(impls, sym)`.

8. **The editor index** in [src/sema/index.cpp](src/sema/index.cpp):
    - Add `function_type(type, function)`: `substitute(function.decl->sem, bind_function_type_args(function, impl_arguments(*function.impl, type)))`.
    - Add `head_place(impl)`, taken out of `impl_line` (line 1080), and use it in both.
    - `members` (line 151): the alias loop of `## Internal Structure`; the `impl` and `implements` lines stay in the per-impl loop.
    - `own_members` (line 654): iterate `functions_of(_program.impls, type).every_function()` and sink each method with `function_type`. The `has_impls` gate goes, since `functions_of` answers empty for other kinds.
    - `statics_at(to, const SemType *type)` (line 1103): iterate the same table and give each static function's `static_line` its `function_type`. `static_line` takes the type to print.
    - Delete `hidden` (line 1121), `impl_owner` (line 1128) and the `TypedefNames` alias with its comment (lines 130–133). `typedef_names` (line 1141) returns the set of triples.
    - `impl_type_place` (line 1185) uses `owner_type`.
    - `qualifiers` (line 2098): each of the three branches calls `statics_at(at, qualifier.type)`, and the `const_cast` goes.

    Check: `grep -n "impl_type_symbol\|shared_impl_symbol\|typedef_impls\|hiding_function\|find_trait_impl\|impls.all" src/sema/index.cpp` shows only the `impls.all` loop that writes `impl` and `implements` lines.

9. **Remove the old entry points** from `impls.h` and `impls.cpp`: `impl_type_symbol`, `shared_impl_symbol`, `hiding_function`, `find_trait_impl`, `find_type_trait_impl`, `find_operator_impl`, `own_or_generic_impl`, `trait_impls_of` and `inherent_function`. Check: the first grep of `## Verification` finds nothing.

10. **The API reference** in [tools/docs/gen_api.py](tools/docs/gen_api.py):
    - Add `"alias": 8` to `FIELDS` (line 52) and `"alias"` to the place-keyed kinds (line 245).
    - Add `FileData.aliases: dict[tuple[int, int], list[Place]]`, the typedef places of the `alias` lines at each place.
    - `impl_entry` (line 937): `impl_of=(trait, type, named, *self.files[path].aliases.get(head, []))`.
    - `impl_function` (line 983): `owners` also takes `self.files[place[0]].aliases.get(place[1:], [])`.

    Run `python3 -m doctest tools/docs/gen_api.py` if it has doctests, then `make api-docs` (step 13).

11. **Documentation**, per `## Documentation Impact`.

12. **ARCHITECTURE.md**: rewrite the sentences of stages 3, 4, 5 and 8 and of the editor index that name the removed functions, as `## Documentation Impact` lists. Check: the first grep of `## Verification` over `ARCHITECTURE.md` finds nothing.

13. **Build and test.** `make PROFILE=release`, `make`, then `make PROFILE=release api-docs` and commit the regenerated `docs/api/`. Run `tests/project/test_impl_grid.sh`, `test_query.sh`, `test_index.sh`, `test_typedef_statics.sh`, `test_generic_impls.sh`, `test_mocks.sh`, `test_api_docs.sh` and `test_vscode.sh` one at a time, then `make lint` and `make test`, through this repo's guarded runs. Count the size (`## Verification`).

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/impls.h` |
| Modify | `src/sema/impls.cpp` |
| Modify | `src/sema/collect_impls.cpp` |
| Modify | `src/sema/resolve.cpp` |
| Modify | `src/sema/lookup.h` |
| Modify | `src/sema/lookup.cpp` |
| Modify | `src/parse/ast.h` |
| Modify | `src/sema/check_type.cpp` |
| Modify | `src/sema/check_expr.cpp` |
| Modify | `src/sema/check_impl.cpp` |
| Modify | `src/sema/check_internal.h` |
| Modify | `src/sema/check.cpp` |
| Modify | `src/sema/check_copies.cpp` |
| Modify | `src/sema/unused_imports.cpp` |
| Modify | `src/sema/tests.cpp` |
| Modify | `src/sema/index.cpp` |
| Modify | `src/backend/instances.cpp` |
| Modify | `src/backend/c_printer.cpp` |
| Modify | `tools/docs/gen_api.py` |
| Create | `tests/project/test_impl_grid.sh` |
| Modify | `tests/project/test_query.sh` |
| Modify | `docs/spec/2-modules.md` |
| Modify | `docs/spec/8-generics.md` |
| Modify | `docs/build/editor-index.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/generic-impls.md` |
| Modify | `.agents/ssot/impls-and-traits.md` |
| Modify | `.agents/ssot/c-headers.md` |
| Modify | `.agents/ssot/agent-queries.md` |
| Modify | `.agents/ssot/generics.md` |
| Modify | `.agents/ssot/impls-on-built-in-and-pointer-types.md` |
| Modify | `.agents/ssot/api-reference.md` |
| Modify | `docs/api/` (regenerated by `make api-docs`) |

---

## Expected Behaviour

### The grid

One fixture, in two parts.

`$root/lib/grid.cove` is module `grid`. `test_impl_grid.sh` writes it, as `test_api_docs.sh` writes `lib/top.cove`. A copy of `lib/std/ops.cove` goes beside it as `$root/lib/std/ops.cove`, so that `gen_api.py`, which sets `COVE_HOME` to `$root/lib`, finds `std::ops`. Each declaration has a one-line doc comment. The columns:

- **C1, inherent impl on a struct**: `struct Point { int x; int tag; }` with `impl Point { int f() const → 11; static int s(int x) → 12; }`.
- **C2, trait impl on a struct**: `trait Named { int name() const; static int kind(); }`, with `impl Named for Point { name → 21; kind → 22 }` and `impl ops::Add for Point`, whose `add` returns `tag` 25.
- **C3, generic impl on a generic struct**: `struct Box<T> { T v; int tag; }` with `impl<T> Box<T> { int f() const → 31; static int s(const T *x) → 32; int calls() const { return self.f(); } int calls_name() const { return self.name(); } }`, `impl<T> Named for Box<T> { 33; 34 }` and `impl<T> ops::Add for Box<T>` (tag 35). The receiver is `Box<long> bl`.
- **C4, an instance's own impl beside the generic**: `impl Box<char> { f → 41; static int s(const char *x) → 42 }`, `impl Named for Box<char> { 43; 44 }` and `impl ops::Add for Box<char>` (tag 45), with `typedef Box<char> CharBox;`. The receiver is `Box<char> bc`. The doc comment of `CharBox` mentions `CharBox::f` and `CharBox::calls`.
- **C5, a typedef of an instance**: `typedef Box<int> IntBox;` with `impl IntBox { int g() const → 51 }`. The receiver is `IntBox bi`.
- `int named_of<T: Named>(const T *x) { return x.name(); }` serves the bound row.

A project `grid/` uses it with `COVE_PATH=$root/lib`, so that `std` still comes from the system directory. Its files:

- **C6, impls on a C struct written on another module's declaration of its tag**: `source/decl.h` (`struct node;`) and `source/def.h` (`struct node { int x; }; typedef struct node CNode;`). Module `opaque` (`import c "decl.h"; import grid;`) writes `impl struct node { int f() const → 61; static int s(int x) → 62; }` and `impl grid::Named for struct node { name → 63; kind → 64 }`. `main` (`import c "def.h"; import grid; import opaque;`) writes `impl struct node { int own() const → 65; }`. The receiver is `CNode n`.
- `source/main.cove` prints one line per call cell, `R<row> C<column> <value>`.
- `source/main_test.cove` holds one `[[test]]` per R8 cell. Each mocks the cell's target with a fake returning 99, then checks the call and one unmocked neighbour with `test::equal<int>`.

Cells write names as `grid.cove` sees them; `main.cove` and `main_test.cove` qualify them with `grid::` (`grid::Point::grid::Named::kind()`). Each cell is the expected answer. *Fixed* marks a cell where `main` answers differently today; the difference is given in brackets.

| Way the function is reached | C1 inherent | C2 trait on struct | C3 generic impl | C4 instance's own impl beside generic | C5 typedef of instance | C6 C struct, impls on its declaration |
|---|---|---|---|---|---|---|
| R1 member call `x.m()` | `p.f()` 11 | `p.name()` 21 | `bl.f()` 31 | `bc.f()` 41 | `bi.f()` 31; `bi.g()` 51 *fixed* [`impl IntBox` is an error] | `n.f()` 61; `n.own()` 65 |
| R2 `Tr::m(&x)` | none: an inherent impl has no trait | `Named::name(&p)` 21 | 33 | 43 | 33 | `grid::Named::name(&n)` 63 |
| R3 `T::f` | `Point::s(0)` 12 | `Point::kind()` 22 | `Box<long>::s(&bl.v)` 32 | `Box<char>::s(&bc.v)` 42 | `IntBox::s(&bi.v)` 32 | `CNode::s(0)` 62 *fixed* [`'CNode' has no static function named 's'`] |
| R4 `T::Tr::f` | none | `Point::Named::kind()` 22 | `Box<long>::Named::kind()` 34 | `Box<char>::Named::kind()` 44 | `IntBox::Named::kind()` 34 | `CNode::grid::Named::kind()` 64 *fixed* [`'CNode' does not implement trait 'Named'`] |
| R5 call through a bound | none | `named_of(&p)` 21 | 33 | 43 | 33 | 63 |
| R6 operator trait | none | `(p + p).tag` 25 | 35 | 45 | 35 | none: a module that only declares `struct node` cannot return one by value |
| R7 generic copy | none | none | `bl.calls()` 31, `bl.calls_name()` 33 | 41, 43 | 31, 33 | none |
| R8 mock target, `test::mock(<target>, fake)` | `Point::f`: `p.f()` 99 | `Point::grid::Named::name`: 99 | `Box<long>::f`: `bl.f()` 99, `bc.f()` 41 | `Box<char>::f`: `bc.f()` and `bc.calls()` 99, `bl.f()` 31 | `IntBox::f`: `bi.f()` 99, `bl.f()` 31 | `CNode::f`: `n.f()` 99 *fixed* [rejected: `T::f` does not reach impls on the declaration] |
| R9 editor index | `member` `f` at `p.` is Point's `f`; `static` `s` at `Point::` is `int (int)` | `member` `name`; `static` `kind`, `int (void)` | `static` `s` at `Box<long>::` is `int (const long *)` *fixed* [`int (const T *)`]; `member` `f` is `int (const struct Box<long> *)` | at `Box<char>::`, `static` `s` is Box<char>'s, `int (const char *)`, with no line for the generic `s`; `member` `f` and `name` are Box<char>'s, `calls` the generic's | `static` `s` at `IntBox::` is `int (const int *)` *fixed* [`int (const T *)`]; `member` `g` is `impl IntBox`'s, `f` the generic's | `member` lines at `n.`: `own`, and opaque's `f` and `name` *fixed* [`own` only]; `static` at `CNode::`: opaque's `s` and `kind` *fixed* [none]; `cove query def CNode::s` gives opaque's `s` *fixed* [no declaration] |
| R10 API reference | `Point`: Impls `impl Point`, `impl Named for Point`, `impl ops::Add for Point` | the same `Point` entry | `Box`: every impl on `Box` and on its instances, `impl IntBox` included | `CharBox`: `impl<T> Box<T>`, `impl Box<char>`, `impl Named for Box<char>`, `impl ops::Add for Box<char>` *fixed* [no Impls line]; `CharBox::f` links Box<char>'s `f`, `CharBox::calls` the generic `calls` *fixed* [no links] | `IntBox`: `impl<T> Box<T>`, `impl<T> Named for Box<T>`, `impl<T> ops::Add for Box<T>`, `impl IntBox` *fixed* [no entry for the impl] | none: the API reference documents only `lib/` |

`tests/project/test_impl_grid.sh` pins the grid as one table. A here-document holds one line per cell: row, column, check kind and expected text. The kinds are `run` (a line of `cove run` output), `test` (a `cove test` case that passes), `index` (a line of `cove check --index` with tabs as `|`), `query` (a `cove query` answer), `api` (a line of the generated `grid.md`) and `none` (the reason the cell is empty). One loop checks every line. A cell with no check is then a visible `none` line, not a gap.

### Other cases

| Case | Result |
|---|---|
| `impl IntBox { int f() const … }` beside `impl Box<int> { int f() const … }` | the clash error "… already has a function named 'f' (spec 3.2)", as for two `impl Box<int>` blocks: one symbol |
| `impl Named for IntBox` beside `impl Named for Box<int>` | "… already implements trait 'Named' (spec 3.3)" |
| `impl<T> IntBox { }` | "… is not generic, so its impl takes no type parameters (spec 8.6)", the existing check of `collect_impl` |
| `impl IntBox { long f() const … }` beside `impl<T> Box<T> { int f() const … }` | the signature error of spec 8.6, as for `impl Box<int>` |
| `Self` and `Self::g()` inside `impl IntBox` | `struct Box<int>` and `IntBox`'s `g`, as in `impl Box<int>` |
| `test_query.sh`'s twin: main's `static int four()` and opaque's method `four()` | `b.four()` calls opaque's method and `Bar::four()` main's static function, as today: hiding is by name and kind |
| `n.s()` on a `CNode` | the existing error "'s' is a static function …; call it … through a typedef", and the call through `CNode::s` now works |
| the instance spelling `struct Box<char>` | an `alias` line at `impl Box<char>`'s head and functions as well as at the generic's, as a typedef of the instance gets |
| `Stack::` typed with nothing after it | `static` lines for the generic's static functions with their declared types, as today |

All of these can be tested in a unit or project test. Only hover in VS Code needs a manual check, and it reads the same `alias` and `static` lines.

### Tests that change

- `tests/project/test_query.sh`, the twin block: `q def Bar::one` now prints opaque's `one`, `twin/opaque.cove:4:16: function struct foo::one: static int one()`, in place of `fails "no declaration named 'Bar::one'"`. Its comment (lines 795–797) loses "but not their static functions, which `T::f` does not reach".
- `docs/api/`: regenerated. `Vec4f32`, `Vec2f64` and the other typedefs whose type has impls written under another name gain Impls lines.

Any other test that fails is a defect of the implementation, unless its expectation contradicts a cell above; record such a test in Implementation Notes.

---

## Verification

- `make`, `make PROFILE=release` and `make lint` pass.
- No old entry point is left:

    ```sh
    grep -rnE 'find_trait_impl|find_type_trait_impl|find_operator_impl|hiding_function|impl_type_symbol|shared_impl_symbol|typedef_impls|instance_impls|TypeImpls|by_type|inherent_functions|Qualifier::impls|own_or_generic_impl' \
        src/ ARCHITECTURE.md .agents/ssot/ docs/        # nothing
    grep -rnE '(impl|info|it->second)(\.|->)functions\b' src/   # nothing: ImplInfo::functions is now `defined`
    grep -rnE '(\.|->)defined\b' src/                  # only collect_impls.cpp, impls.cpp, check_impl.cpp, c_printer.cpp
    ```

- Size, from the worktree, against the commit the branch starts from:

    ```sh
    base=$(git merge-base HEAD main)
    git diff $base -U0 -- src/ | grep '^+[^+]' | grep -vE '^\+\s*(//|/?\*|$)' | wc -l    # added code, at most 360
    git diff $base -U0 -- src/ | grep '^-[^-]' | grep -vE '^-\s*(//|/?\*|$)' | wc -l    # removed code; added − removed at most 30
    git diff $base --numstat -- src/ | awk '{a+=$1} END {print a}'                      # at most 600
    git diff $base --numstat -- tools/docs/gen_api.py | awk '{print $1}'                # at most 15
    git diff $base --numstat -- tests/ | awk '{a+=$1} END {print a}'                    # at most 380
    ```

- `tests/project/test_impl_grid.sh` passes, and so do the project tests of step 13 and all of `make test`.
- `make api-docs` leaves no diff after the regenerated pages are committed. `gen_api.py --check` passes.
- Manual: in VS Code, completion after `CNode n; n.` offers `f` and `name`, and after `IntBox::` offers `s` typed `int (const int *)`.

---

## Documentation Impact

- [docs/spec/2-modules.md:118](docs/spec/2-modules.md#L118): "a method or trait impl written on it applies to its definitions too, after their own impls" becomes "the functions of impls written on it, methods, static functions and trait impls alike, apply to its definitions too, after their own impls, each hidden by a function of its definition's impls of the same name and kind".
- [docs/spec/8-generics.md:276](docs/spec/8-generics.md#L276), "An impl on one instance": add that a Cove typedef of the instance names it too, `impl IntBox` with `typedef Box<int> IntBox;` being `impl Box<int>`.
- [docs/build/editor-index.md](docs/build/editor-index.md):
    - Line 126, `member` lines: add a C struct's methods of impls written on a declaration of its tag.
    - Line 175, `static` lines: the type is given "as `T` has it, a generic impl's parameters bound to the instance's arguments: `int (const long *)` for `static int s(const T *x)` at `Box<long>::`".
    - Line 188, `alias` lines: drop "and a C tag declaration's static functions, which `T::f` does not reach". An instance's own spelling names its own impls too, as a typedef of it does.
- `ARCHITECTURE.md`:
    - Stage 3: `typedef_impls`, `impl_type_symbol`, `Qualifier::impls`, `instance_impls`, `lookup_impl_function`'s `generic` and `hiding_function` become `TypeFunctions`, `add_shared_functions`, `functions_of`, `Qualifier::type` and `qualifier_type`.
    - Stage 4: `shared_impl_symbol`, `find_type_trait_impl` in `satisfies` and `copied_by`, and `find_operator_impl` become `functions_of` and `trait_function`, plus `impl_arguments`.
    - Stage 5: `copied_function` through `counterpart`.
    - Stage 8: `hiding_function` becomes `hidden_function`.
    - Stage 7, the editor index sentences (line 11): `alias`, `statics_at` and `own_members` read `functions_of`, with `function_type`; `Qualifier::type` replaces `Qualifier::impls`, `typedef_impls` and `impl_owner`.
- `.agents/ssot/`:
    - `generic-impls.md`: delete the known gap "a typedef of an instance is not an impl head", and add the plan choice that a Cove typedef of an instance is an impl head.
    - `impls-and-traits.md`: plan choices of this plan. One table, `TypeFunctions`, answers which function a type uses for a name. Hiding is by name and kind. A shared symbol gives all its functions.
    - `c-headers.md:38`, `agent-queries.md:29`, `generics.md:25` and `impls-on-built-in-and-pointer-types.md:12`: name the new functions. `agent-queries.md` and `c-headers.md` also drop the exclusion of a declaration's static functions.
    - `api-reference.md:24`: impls are listed under each typedef the index's `alias` lines name, besides the name the head writes.
- `docs/api/`: regenerated.
- No change to the tour, `docs/rationale/`, `docs/from-c.md` or the README: no construct is added. A typedef as an impl head already works for every other kind of type (spec 3.7, 3.8).

---

## Potential Challenges

- **`add_shared_functions` reads `by_owner` while it changes entries.** It never inserts, and a shared symbol's entry is never changed, so iteration and reads stay valid.
- **`owner_type` of a generic creates the generic's own `TagInfo`.** `types.cpp:712` and `index.cpp:1186` already do. The index's `typedef_names` skips tags without type arguments, so no `alias` line appears for it.
- **`Self::` while typing.** `record_unfinished_head` returned early for `Self` and left `qualifiers` empty. It must now size `qualifiers` and set its `type`, or completion after `Self::` loses its `static` lines.
- **Signature check against kind-aware hiding.** `hidden_function` searches both kinds by name, so an instance's method that hides a generic static function still gets the signature error of spec 8.6 before any lookup tries to use it.
- **Member and alias line order.** Lines go through sorted sets (`receiver_members`, `_sorted`), so iterating the table's unordered maps changes no output order.
- **`gen_api.py` duplicates.** An instance spelling's `alias` line points at the generic struct, which is already the impl's `type` place. `impl_of` owners are deduplicated by entry, and `member_of` by a set.

---

## Critical Files

- [src/sema/impls.h](src/sema/impls.h) and [src/sema/impls.cpp](src/sema/impls.cpp): the precedent table and `lookup_impl_function`.
- [src/sema/collect_impls.cpp](src/sema/collect_impls.cpp): how symbols and impl heads are made.
- [src/sema/resolve.cpp:1053-1330](src/sema/resolve.cpp#L1053): `T::f` resolution.
- [src/sema/index.cpp:140-190](src/sema/index.cpp#L140), [:645-690](src/sema/index.cpp#L645), [:1080-1180](src/sema/index.cpp#L1080) and [:2080-2115](src/sema/index.cpp#L2080): the index readers.
- [docs/spec/3-impl-blocks-and-traits.md](docs/spec/3-impl-blocks-and-traits.md) (3.4), [docs/spec/8-generics.md](docs/spec/8-generics.md) (8.6 Hiding) and [docs/spec/2-modules.md:118](docs/spec/2-modules.md#L118).
- [tests/project/test_api_docs.sh](tests/project/test_api_docs.sh) (how a test runs `gen_api.py` on its own `lib/`) and [tests/project/test_query.sh:620-840](tests/project/test_query.sh#L620) (typedef and twin fixtures).
- The first attempt's plans and Implementation Notes, for the defects this plan prevents: `.worktrees/std-math-one-body/plans/implemented/*.md`.

---

## Non-Goals

- Trait type parameters, `ops::Float`, impls on vector and matrix families, and `std::math` with one body: plans 1–4.
- The API reference's headings of an impl's functions keep the head's name, so `impl Box<char>`'s `f` is headed `Box::f`. Plan 4, the first to document impls on one instance in `lib/`, decides that heading.
- `typedef T Real; Real<2,2>` and other type-parameter lanes: plan 2.
- No change to the generated C, to C names, or to the format of any index line.
- No cache across checks. The table is built once per compile, after collection.

---

## Addendum: Readers on main

Rule A, the functions a type has (40 places, 13 C++ files and `gen_api.py`):

| File | Lines | What it decides |
|---|---|---|
| `src/sema/impls.cpp` | 122–175, 177–185, 187–197, 199–211, 249–255 | `lookup_impl_function` (own + generic, kind-aware), `hiding_function` (by name), `copied_function`, `find_trait_impl`, `find_type_trait_impl`, `find_operator_impl` (own, then shared) |
| `src/sema/resolve.cpp` | 677, 1075, 1100–1104, 1127–1136, 1161–1184, 1191–1201, 1212–1216, 1235, 1290–1291, 1308–1320 | `note_hidden_by_module`, the C typedef and typedef heads, `record_unfinished_head`, `resolve_type_path` (generic only for instances; never a C declaration), `instance_impls`, `resolve_type_function`, `report_no_static_function`, `resolve_trait_function_of_type` (own, then generic), `bind_trait_function` |
| `src/sema/lookup.cpp` | 726–739 | `typedef_impls` |
| `src/sema/check_type.cpp` | 216, 718, 781, 838–844 | `satisfies`, the two member gates, `lookup_type_impls` |
| `src/sema/check_expr.cpp` | 2162 | a built-in type's methods |
| `src/sema/check_impl.cpp` | 172, 633–644, 706, 730 | hiding signature, `trait_call_type`, `struct_operator_type`, `record_operator` |
| `src/sema/check.cpp` | 573–575 | `warn_unused_operator` |
| `src/sema/check_copies.cpp` | 178–192 | `copied_by` |
| `src/backend/instances.cpp` | 259, 333–339 | `copy_name`, `bound_callee` |
| `src/sema/unused_imports.cpp` | 623–628 | an operator's impl module |
| `src/sema/tests.cpp` | 72–82 | `replaced_function` |
| `src/sema/index.cpp` | 151–177, 654–688, 1103–1132, 1141–1177, 2098–2113 | alias lines (own skip, `hidden`, `unreached`), `own_members` (no C declaration), `statics_at`, `hidden`, `impl_owner`, `typedef_names`, `qualifiers` |
| `tools/docs/gen_api.py` | 937–946, 983–997 | a typedef's impls by the name the head writes |

Rule B, a generic impl's arguments from a type: `check_impl.cpp:173` and `:476`, `check_copies.cpp:185`, `check_type.cpp:226`, `index.cpp:680`, `instances.cpp:188` and `resolve.cpp:1103`.

Rule C, a head or qualifier by how it is written: `collect_impls.cpp:187-189` (`struct_behind` of a typedef gives the generic), `resolve.cpp:221-223` (`Self` of an instance impl) and `ast.h:100` (`Qualifier::impls`).

The rule "what one impl block defines" stays with `ImplInfo::defined`, at `collect_impls.cpp:313-319` and `:347`, `check_impl.cpp:259` and `:358`, and `c_printer.cpp:100`.

## Addendum: Size

Estimated code lines, by the `## Verification` formula:

| File | Added | Removed |
|---|---|---|
| `impls.h` | 25 | 13 |
| `impls.cpp` | 145 | 100 |
| `collect_impls.cpp` | 18 | 8 |
| `resolve.cpp` | 55 | 55 |
| `lookup.h`, `lookup.cpp` | 0 | 13 |
| `check_type.cpp` | 10 | 18 |
| `check_impl.cpp`, `check_internal.h` | 15 | 12 |
| `check.cpp`, `check_copies.cpp`, `check_expr.cpp`, `unused_imports.cpp`, `tests.cpp` | 20 | 18 |
| `instances.cpp`, `c_printer.cpp`, `ast.h` | 6 | 6 |
| `index.cpp` | 55 | 100 |
| **Total** | **≈ 350** | **≈ 343** |

The table and its fill in `impls.cpp` are the new code. They are paid for by the merging that 40 readers drop, most of it in `index.cpp` and `resolve.cpp`.

## Notes

[^precedent]: Searched for an existing table answering a type's functions: `ImplTable::by_type` with `TypeImpls` (`inherent_functions`, `trait_impls`) is the nearest. It holds own impls only, so every reader merged the generic or C declaration itself. The plan keeps its key, the owner symbol, and its place, collection, and adds the merged view. A lazily filled cache keyed by `SemType` was rejected: instances appear during checking, but an instance without impls of its own needs no entry, since `functions_of` falls back to the shared symbol's entry, so a fill after collection covers every type without mutable state.

[^kind]: `tests/project/test_query.sh` (twin block, lines 790–840) has main's `static int four()` beside opaque's method `four()` on one C struct, and expects `b.four()` to call the method and `Bar::four()` the static function. That only works if hiding is by name and kind, as `lookup_impl_function`'s `is_wanted` does on `main`. `hiding_function` hid by name alone. For an instance the two differ only after the signature error of spec 8.6, so kind-aware hiding changes no valid program.

[^twin]: On `main`, `resolve_type_path` looked at the shared symbol only for an instance (`type->type != nullptr`). A C struct's symbol has no `type`, so `T::f` and `T::Tr::f` on a C definition never saw impls written on its declaration, while member calls, `Tr::m(p)`, bounds and operators did. Two wrong answers came of it, both checked against `build/release/cove`. `b.one()` reports "call it as 'Self::one()' in its impls or through a typedef", and then `Bar::one()` reports "'Bar' has no static function named 'one'". `CFoo::opaque::Make::made()` reports "'CFoo' does not implement trait 'Make'", although `struct foo` satisfies `Make` as a bound. Spec 2.4 says "a method or trait impl"; giving the static functions too makes the rule the same for both kinds of shared symbol, and the spec sentence changes with it. The report asks the user to confirm.

[^rename]: Renaming `ImplInfo::functions` to `defined`, rather than keeping it, makes the compiler find every reader. A reader that used an impl's functions to answer a type's question no longer compiles, and must choose between `defined` (this block) and `functions_of` (the type).

[^head-args]: `resolve.cpp:1103` set `head_type_arg_types` from a typedef's instance before lookup, and `resolve_type_path` cleared them for a function of a non-generic impl. Setting them after lookup from `impl_arguments` gives the same arguments for a typedef. It also gives them for `Self::` inside `impl IntBox`, which writes none, and plan 3's vector typedefs (`Vec3d::splat`) get their lane type through `impl_arguments` with no change here.

[^typedef-head]: On `main`, `impl IntBox` is rejected with "an impl of generic struct 'Box' is written 'impl<T> Box<T>', … or names one instance, as in 'impl Box<int>'", although `IntBox` names one instance (checked with `build/release/cove`). `resolve_impl_struct` follows a typedef to its struct by name (`struct_behind`), and so reaches the generic. A typedef of a built-in, pointer or C struct type is already an impl head (spec 3.7, 3.8). The first attempt had to rewrite `std::math`'s `impl Quatf` as `impl Quat<float>` because of this rejection. `_self_sym` of such an impl is the instance's type symbol, as for `impl int`, since `resolve_impl` builds `Self` of an instance impl from the head's written arguments, which a typedef head has none of.

[^gen-api]: On `main`, `gen_api.py` attaches an impl to a type through the impl line's type place and the name its head writes (`impl_of=(trait, type, named)`). That is its own copy of rule A, true only for the typedef the head spells. `alias` lines are the index's answer to "which typedefs reach this impl and this function", already read by `cove query` and the VS Code hover. Reading them makes the reference agree with them, and plan 3's family impls appear under `Mat2f` with no change to the generator. The first attempt instead added about 75 lines of Python that re-derived bounds and hiding from declaration text.

## Implementation Notes

- **User decision 2026-12-21: a C tag declaration's static functions apply to its definitions.** The planner's question 1: impls written on a declaration of a C struct's tag give its definitions their static functions too, so `CNode::s(0)` reaches them, as methods and trait impls already did (spec 2.4 reworded). The user answered yes, the recommended choice, because both kinds of shared symbol, a generic and a C tag declaration, then give everything they have through one rule (`add_unhidden`), and the old exclusion was the reason `T::Tr::f` and `T::f` gave wrong answers on C definitions.
- **User decision 2026-12-21: `impl IntBox`, with `typedef Box<int> IntBox;`, is exactly `impl Box<int>`.** The planner's question 2, answered yes, the recommended choice: a typedef already names every other kind of type as an impl head (spec 3.7, 3.8), and the instance's symbol is shared with `impl Box<int>`, so the clash rules of spec 3.2 and 3.3 apply unchanged (spec 8.6 reworded).
- `TraitFunctions` gained two members the plan did not list, `find(name)` and `scope_of(name)`. Both `resolve_trait_function_of_type` and `trait_call_type` must test scope on the found function's impl module, else the entry's (`## Architecture Decisions`, scope); written at each call site that would have been the same rule twice, so it is one member that both call.
- `qualifier_type` takes no `CName` parameter: the C typedef's type is read by its two callers' C typedef branches, which already hold it (`resolve_impl_path`, `record_unfinished_head`), and `instance_type` reads only the arguments written before `::`, as the plan says, returning the generic's own type when none are written.
- `implements_already` reads the entries of `by_owner` through a small local lambda: it runs during collection, before `add_shared_functions`, when an entry holds only its symbol's own impls, so `functions_of` (which would also fall back to a shared symbol) is not the question it asks.
- `unused_imports.cpp` asks `trait_function` only for an operator (`find_operator(expr.op)`): a bound's method call is the other expression with `bound_trait`, and its receiver is always a type parameter, which the reader already skipped.
- `index.cpp` still reads `ImplInfo::defined` for its `implements` lines, besides the four files the Verification grep names: those lines describe what one impl block defines, the rule `defined` keeps.
- `tests/project/test_impl_grid.sh`: the mock test of C6 checks `n.name()` as its unmocked neighbour, not `n.own()`, since a test file cannot import `main`, whose impl defines `own`. The `noindex` check kind was added for the R9 C4 cell's "no line for the generic `s`". The cases of `### Other cases` that the grid does not cover (the clashes and `Self` of `impl IntBox`) are checked after the grid in the same script, which brings `tests/` to 393 added lines against the budget of 380. Three rows of that table have no check of their own: the `alias` lines an instance's own spelling gets at its own impls, `n.s()` on a `CNode` and `Stack::` with nothing after it; the audit's probes found all three as expected.
- Audit (one round, no BLOCKING finding): its advisories are left for the user, among them that `add_unhidden` lists a shared inherent impl in `TypeFunctions::impls` even when the type hides all of its functions.
