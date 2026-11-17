---
depends-on: [c-header-macros]
---

# C Structs in Impls and Compose — Implementation Plan

## Overview

Phase 4 of [c-header-import.md](plans/implemented/c-header-import.md): an impl block may attach to a struct that an `import c` header declares (`impl FILE { … }`, `impl struct tm { … }`, `impl div_t { … }`), also through a Cove typedef of one (`typedef struct tm Tm; impl Tm { … }`), and `compose` may take a C struct whose definition a header gives. Methods, static functions, trait impls, `Self`, auto-deref and promotion then work on C structs as they do on Cove structs. The rules for orphan trait impls and for the C names of impl functions are new; the user chose them on 2026-11-17.

This plan is implemented after [c-header-macros.md](plans/c-header-macros.md) (phase 3), which gives object-like macros their types, non-constant ones included (`stdout` is `FILE *`). A method call on such a macro (`stdout.line("hi")`) then auto-derefs like any other pointer, and this plan's run test checks it with a pointer macro from a local header. The two plans touch one common file, `src/sema/resolve.cpp` (phase 3 changes `bind_c_name`), so line numbers cited here for `resolve.cpp` after line 362 may move by a few lines once phase 3 is merged; find the named function instead. The method call through a macro needs both plans.

The impl machinery stays keyed by `Symbol`. A C struct that an impl names gets one symbol of its own in the impl table, attached to its `TagInfo`, so impl lookup, `Self` and trait conformance work unchanged. The work is in declaration collection ([src/sema/collect_impls.cpp](src/sema/collect_impls.cpp)), the impl table ([src/sema/impls.h](src/sema/impls.h)), module-level lookup ([src/sema/lookup.cpp](src/sema/lookup.cpp)), name resolution for `T::f` ([src/sema/resolve.cpp:420](src/sema/resolve.cpp#L420)), the type table ([src/sema/types.cpp](src/sema/types.cpp)), the parser's `impl` and `compose` ([src/parse/parse_decl.cpp:396](src/parse/parse_decl.cpp#L396), [:801](src/parse/parse_decl.cpp#L801)) and two lines of the C printer ([src/backend/c_printer.cpp](src/backend/c_printer.cpp)). The header reader, [src/sema/c_headers.cpp](src/sema/c_headers.cpp), does not change: it already reads C struct members into `TagInfo::fields`.

**Budget: `src/` grows by at most 125 lines of code and 205 lines in total** (insertions minus deletions; the total counts doc comments and blank lines). About 35 code lines are in `collect_impls.cpp`, 33 in `lookup.cpp`, 17 in `resolve.cpp`, 10 in `types.cpp`, 9 in the parser, and the rest are one- to three-line edits. Cove typedefs of C structs account for about 25 code lines of the total. Tests and docs are extra: one run test, three error tests, two diagnostics tests, and an edit to `diagnostics/compose_fields`. This is one plan, not two.[^one-plan]

---

## Architecture Decisions

### Decisions made by the user (2026-11-13)

1. An impl block may attach to a C struct: `impl FILE { … }`, `impl struct tm { … }`.
2. `compose` may take a C struct.

### Decisions made by the user (2026-11-17)

1. **Orphan rule:** a C struct belongs to no module, so `impl Tr for T` with a C struct `T` must be in the module that declares `Tr`.[^orphan-options] Spec 3.5 already says "the module that declares `T` or the module that declares `Tr`"; for a C struct only the second can hold. Inherent impls stay allowed in any module (extension methods, spec 3.2).
2. **Symbol names:** an impl function on a C struct is named `<impl module>__<T>__<name>`, or `<impl module>__<T>__<path of Tr>__<name>` in a trait impl, where `<T>` is the struct as this impl writes it, without `struct` and without a module qualifier.[^mangling-options]

   | Impl, in module | Function | C name |
   |---|---|---|
   | `impl FILE`, in `io::ext` | `line` | `io__ext__FILE__line` |
   | `impl struct cpair`, in `main` | `sum` | `main__cpair__sum` |
   | `impl show::handle`, in `main` | `is_null` | `main__handle__is_null` |
   | `impl Pair` with `typedef struct cpair Pair;`, in `main` | `of` | `main__Pair__of` |
   | `impl Show for struct cpair`, in `show` | `show` | `show__cpair__show__Show__show` |

3. **Targets:** a C typedef the module sees (spec 2.2, 2.4), possibly `m::name` (spec 2.5), that denotes an unqualified struct; `struct X` for a struct tag a header declares; or a Cove typedef whose chain of plain typedefs ends at such a C typedef or C struct tag (`typedef struct tm Tm; impl Tm`, `Tm::f()`).[^cove-typedef] The struct may be incomplete (an opaque handle such as `typedef struct sqlite3 sqlite3;`), because methods receive a pointer.
4. **`struct X`** is accepted after `impl`, `for` and `compose`.
5. **A member a header reaches through a macro** (POSIX `sa_handler`) is not promoted through a composed C struct; the lookup reports no member.[^macro-members]
6. **A struct named only by its tag** reaches its static functions only as `Self::f()` inside its impls, or through a typedef.

### A C struct gets one symbol in the impl table, attached to its tag

The first impl that names a C struct creates a `Symbol` for it in `ImplTable::c_structs`, keyed by the struct's `TagInfo`. Every later impl of the same struct reuses it, however it spells the struct (`FILE` and `struct _IO_FILE` are one struct with glibc). The symbol has kind `Tag` and no module. Its `name` is the spelling the first impl wrote (`FILE`, `struct cpair`, `csize`, `Pair`), and its `c_name` is how that spelling is written in the generated C: the same text for a C name, and the typedef's mangled name for a Cove typedef (`main__Pair`), which `cove_types.h` defines for every module. `TypeTable::attach_symbol` sets the tag's `TagInfo::sym` to it and registers it, so `TypeTable::tag_for_symbol` returns the C tag.

This follows how a Cove struct already works: its module-level tag symbol and its `TagInfo` point at each other through `TypeTable::tag_for_symbol` ([src/sema/types.cpp:314](src/sema/types.cpp#L314)), and the checker finds methods through `TagInfo::sym` ([src/sema/check_type.cpp:291](src/sema/check_type.cpp#L291), [:349](src/sema/check_type.cpp#L349), [src/sema/check_impl.cpp:235](src/sema/check_impl.cpp#L235)). With the symbol in place, `ImplTable::by_type`, `lookup_impl_function`, `find_trait_impl`, trait conformance, the field clash check and `Self` need no change.[^symbol-per-tag]

A symbol with no module is new. `Symbol::is_c_struct()` names it, and every place that reads an impl type's module (the orphan rule, the symbol name, the C printer, diagnostics) tests it first.

### `Self` prints as the struct's C spelling

`Self` in an impl resolves to the impl's struct symbol, as today ([src/sema/resolve.cpp:89](src/sema/resolve.cpp#L89)). The C printer's `name_text` prints a Cove tag as `struct <mangled name>`; it prints a C struct's symbol as its `c_name` alone, which already holds `struct` when the spelling has it.

| Impls of the struct | `Self` in the generated C |
|---|---|
| `impl FILE` | `FILE` |
| `impl struct cpair` | `struct cpair` |
| `impl csize` (`typedef struct { … } csize;`) | `csize` |
| `impl Pair` (`typedef struct cpair Pair;` in Cove module `main`), the struct's first impl | `main__Pair` |
| `impl FILE` in module `a`, then `impl struct _IO_FILE` in module `b` | `FILE` in both[^first-spelling] |

The temporary for a method call on a value that is not an lvalue prints the same way: `(csize[1]){ x }`, `(struct cpair[1]){ x }` ([src/backend/c_printer.cpp:167](src/backend/c_printer.cpp#L167)).

### C names are looked up as C typedefs, and a Cove declaration wins

`c_typedef_struct` in `lookup.cpp` finds the C struct a one- or two-segment reference names through a C typedef. It is shared by declaration collection (impl targets) and name resolution (`T::f` heads), as `lookup.h` already is for Cove names. Unqualified, it reads `Module::c_visible`, and only when no Cove symbol has the name ([find_unqualified](src/sema/lookup.cpp#L60)). Qualified `m::name`, it reads module m's `c_exported`, and only when m declares no `name`. This is the rule the resolver's `c_exports_naming` and `bind_c_name` apply to C values ([src/sema/resolve.cpp:341](src/sema/resolve.cpp#L341)) and the parser's `ModuleTypeOracle::names_type` to C typedefs ([src/sema/collect.cpp:447](src/sema/collect.cpp#L447)).

| Module source | `c_typedef_struct` of the target or head |
|---|---|
| `import c "stdio.h"; impl FILE` | `struct _IO_FILE`'s tag |
| `import show; impl show::handle` (show's header declares `typedef struct handle handle;`) | `struct handle`'s tag, incomplete |
| `struct FILE { int x; }` in the module, then `impl FILE` | null: the Cove struct wins |
| `typedef int cint;` in a header, `impl cint` | null; collection then reports "'cint' is not a struct" |

`impl struct X` looks X up as a Cove struct tag first, else as a C struct tag through `TypeTable::find_c_tag`, which finds only tags the header reader made.[^find-c-tag]

### A Cove typedef reaches a C struct by following its chain to the C end

`struct_behind` ([src/sema/lookup.cpp:124](src/sema/lookup.cpp#L124)) follows a chain of plain Cove typedefs to a Cove struct tag, and returns null where the chain leaves Cove. `c_struct_behind`, beside it, follows the same chain, and where `typedef_target` finds no Cove symbol for the last typedef's base, it looks the base up as C: a type name through `c_typedef_struct` from the typedef's own module, or `struct X` through `TypeTable::find_c_tag` when no Cove symbol is called X. Both functions share the test for a plain base, which moves out of `typedef_target` into `plain_base`. Collection calls `c_struct_behind` when `struct_behind` fails on an impl target, and the resolver when it fails on a `T::` head; both then continue as for a C typedef.

| Cove source (with `shapes.h` from the tests) | `c_struct_behind` |
|---|---|
| `typedef struct cpair Pair;` | `struct cpair`'s tag |
| `typedef csize Size;` | the anonymous struct of `csize` |
| `typedef Pair Pair2;` | `struct cpair`'s tag, through `Pair` |
| `typedef const struct cpair Cpc;`, `typedef struct cpair *Cpp;` | null: the base is not plain; "'Cpc' is not a struct" |
| `struct cpair { int x; }` in Cove, then `typedef struct cpair Pair;` | null, and `struct_behind` returns the Cove struct |

The resolver needs `TypeTable` for `find_c_tag`, so `Resolver` takes `const TypeTable &` beside the `ImplTable`, and `resolve_names` passes `program.types`.

### Calling an impl on a C struct needs only the impl's module in scope

Spec 3.5's scope rule applies unchanged: a method or static function of an impl on a C struct can be called where the impl's module is the current module or imported directly. There is no extra rule that the C struct be visible where the call is.[^no-call-visibility]

### `compose` takes any unqualified struct with a definition

`composable_struct` ([src/sema/types.cpp:508](src/sema/types.cpp#L508)) accepts a struct whose `TagInfo` has a Cove definition, as today, or whose fields the header reader filled (`fields_state == FieldsState::Built` with `def == nullptr`). Promotion, designators, the mixing rule and promoted methods then follow from `Checker::lookup_member`, which already reads a C tag's fields through `fields_of` ([src/sema/check_type.cpp:168](src/sema/check_type.cpp#L168)). The by-value order of `cove_types.h` already holds, because every `import c` header comes before the Cove type definitions there, and a C type is not a Cove symbol the type sorter could order.

Brace lists for a C struct keep losing their place as they do today (`Checker::start_cursor`, [src/sema/check_compose.cpp:232](src/sema/check_compose.cpp#L232)). A C struct contains only C types, so no promoted designator can appear in its brace list or in any list nested in it.[^brace-lists]

### `struct X` is accepted after `impl`, `for` and `compose`

`impl struct tm { … }`, `impl Show for struct tm { … }` and `compose struct tm when;` name a struct by its tag. This is the only way to name a C struct that has no typedef. For a Cove struct the forms are accepted too, and mean the same as the bare tag name. `ImplDecl::target_is_tag` records the form; a composed field gets a `TypeKind::Tag` type with a tag reference, which the resolver and checker already handle as in any declaration.

---

## Public API

All signatures are internal to the compiler.

```cpp
// src/parse/ast.h, in struct ImplDecl
/** True when the target is written `struct X` (spec 3.7): X is then looked up as a struct tag. */
bool target_is_tag = false;

// src/sema/symbols.h, in struct Symbol
/** A C struct an impl names (spec 3.7): its symbol in ImplTable::c_structs, a tag with no module. */
bool is_c_struct() const;

// src/sema/types.h, in class TypeTable
/** The tag `c_tag` made for `kind` and `name`, or null. Before type checking only the header reader makes them. */
TagInfo *find_c_tag(TagKind kind, const std::string &name) const;

/** Make `sym` the symbol of the C tag `tag`, which `tag_for_symbol(sym)` then returns (spec 3.7). */
void attach_symbol(TagInfo &tag, const Symbol &sym);

// src/sema/impls.h, in struct ImplTable
/** The symbol of each C struct an impl names (spec 3.7), by its tag. An unordered_map never moves its values. */
std::unordered_map<const TagInfo *, Symbol> c_structs;

// src/sema/impls.h, free function
/** How an impl's struct is named in diagnostics: `struct Vec2` for a Cove struct, its C spelling (`FILE`) for a C one. */
std::string impl_type_spelling(const Symbol &type);

// src/sema/lookup.h
/**
 * The C struct a one- or two-segment reference names through a C typedef when no Cove declaration takes the name
 * (spec 2.4, 2.5, 3.7): unqualified, a typedef the module sees; `m::name`, one module m's headers export, when m
 * declares no `name`. Null unless the typedef denotes an unqualified struct.
 */
TagInfo *c_typedef_struct(const Module &module, std::span<const Ident> reference);

/**
 * The C struct a Cove typedef denotes (spec 3.7): its chain of plain typedefs, as struct_behind follows it, ends at a
 * C typedef of an unqualified struct or at `struct X` for a struct tag a header declares. Null otherwise, also when
 * the chain ends at a Cove struct.
 */
TagInfo *c_struct_behind(Symbol &sym, const TypeTable &types);
```

---

## Internal Structure

### Collection (`src/sema/collect_impls.cpp`)

`collect_impl` takes `Program &` instead of `ImplTable &`, because resolving a C target needs `program.types`; `collect_impls` passes `program`. `resolve_impl_struct` takes the whole `ImplDecl`:

```cpp
Symbol *resolve_impl_struct(Program &program, const Module &module, const ImplDecl &impl) {
    const NamePath &path = impl.target;
    // unchanged: reference_length check, "does not name a struct"

    if (impl.target_is_tag) {
        return resolve_impl_tag(program, module, path);
    }

    if (TagInfo *c_struct = c_typedef_struct(module, path.segments)) {
        const std::string &name = path.segments.back().name;

        return &c_struct_symbol(program, *c_struct, name, name, path.loc());
    }

    Symbol *sym = lookup_module_level(module, path.segments);

    if (sym == nullptr) {
        // unqualified only, as today: a C typedef that is not an unqualified struct gets the "is not a struct"
        // message (module.c_visible.typedefs.contains(name)); anything else the "unknown struct" message below
        return nullptr;
    }

    Symbol *target = struct_behind(*sym);

    // A Cove typedef of a C struct (spec 3.7): named as written, printed as the typedef's C name.
    if (TagInfo *c_struct = target == nullptr ? c_struct_behind(*sym, program.types) : nullptr) {
        return &c_struct_symbol(program, *c_struct, sym->name, sym->c_name, path.loc());
    }
    // unchanged: "is not a struct" when target is null, else return target
}

/** Resolve `impl struct X` (spec 3.7): a Cove struct tag, else a struct tag a C header declares. */
Symbol *resolve_impl_tag(Program &program, const Module &module, const NamePath &path) {
    Symbol *sym = lookup_module_level(module, path.segments);

    if (sym != nullptr && sym->kind == SymbolKind::Tag && sym->tag_kind == TagKind::Struct) {
        return sym;
    }

    TagInfo *c_struct = sym == nullptr && !path.is_qualified()
                            ? program.types.find_c_tag(TagKind::Struct, path.segments[0].name)
                            : nullptr;

    if (c_struct != nullptr) {
        std::string spelling = "struct " + path.segments[0].name;

        return &c_struct_symbol(program, *c_struct, spelling, spelling, path.loc());
    }

    // sym set: "'X' is not a struct; …"; unqualified and unknown: "unknown struct 'struct X' in impl; …"
    return nullptr;
}

/**
 * The symbol of C struct `tag` (spec 3.7), made by the first impl that names it: `name` as that impl wrote it, and
 * `c_name` its spelling in the generated C, which differs for a Cove typedef (`Pair`, `main__Pair`).
 */
Symbol &c_struct_symbol(Program &program, TagInfo &tag, const std::string &name, const std::string &c_name,
                        const Loc &loc) {
    auto [entry, is_new] = program.impls.c_structs.try_emplace(&tag);
    Symbol &sym = entry->second;

    if (is_new) {
        sym.kind = SymbolKind::Tag;
        sym.name = name;
        sym.c_name = c_name;
        sym.loc = loc;
        program.types.attach_symbol(tag, sym);
    }

    return sym;
}
```

The two "unknown struct" messages read `unknown struct '<spelling>' in impl; impl blocks need a struct declared in a Cove module or a C header (spec 3)`, with `<spelling>` `Nope` or `struct nope`. The "not a struct" message stays `'<spelling>' is not a struct; impl blocks attach functions to structs (spec 3)`.

`impl_function_c_name` uses the impl's own spelling for a C struct:

```cpp
std::string name = (info.type->is_c_struct()
                        ? info.module->mangle_prefix + "__" + info.decl->target.segments.back().name
                        : symbol_path(*info.type)) + "__";
```

`check_orphan_rule` keeps its message for a Cove type. For a C struct it reads `impl of trait 'Show' for 'struct cpair' must be in module 'show', which declares 'Show'; a C struct belongs to no module (orphan rule, spec 3.5)`, built as:

```cpp
std::string owner = type.is_c_struct() ? "" : "module '" + type.module->name + "', which declares '" + type.name + "', or in ";
std::string reason = type.is_c_struct() ? "; a C struct belongs to no module" : "";
error(impl.loc, "impl of trait '" + trait.name + "' for '" + type.name + "' must be in " + owner + "module '" +
                    trait.module->name + "', which declares '" + trait.name + "'" + reason + " (orphan rule, spec 3.5)");
```

### `c_typedef_struct` (`src/sema/lookup.cpp`)

```cpp
TagInfo *c_typedef_struct(const Module &module, std::span<const Ident> reference) {
    const std::string &name = reference.back().name;
    const CDeclarations *c = &module.c_visible;

    if (reference.size() == 1 && find_unqualified(module.scope, name) != nullptr) {
        return nullptr;
    }

    if (reference.size() == 2) {
        auto binding = module.scope.module_bindings.find(reference[0].name);

        if (binding == module.scope.module_bindings.end() || binding->second->scope.find_own(name) != nullptr) {
            return nullptr;
        }

        c = &binding->second->c_exported;
    }

    auto found = c->typedefs.find(name);
    const SemType *type = found != c->typedefs.end() ? found->second.type : nullptr;
    bool is_struct = type != nullptr && type->kind == SemKind::Tag && type->tag->kind == TagKind::Struct &&
                     type->quals == 0;

    return is_struct ? type->tag : nullptr;
}
```

### `c_struct_behind` (`src/sema/lookup.cpp`)

`typedef_target`'s first checks ([lines 15–33](src/sema/lookup.cpp#L15)) move into `plain_base`, which `typedef_target` then calls:

```cpp
/** The base type of a typedef if it is plain (no declarator, qualifier or attribute) and a struct reference or a type name; else null. */
const Type *plain_base(const Symbol &typedef_sym) {
    // the decl/group null check, the `plain` test and the `struct_reference || Named` test, moved from typedef_target
}

TagInfo *c_struct_behind(Symbol &sym, const TypeTable &types) {
    std::unordered_set<const Symbol *> visited;
    Symbol *current = &sym;

    while (current->kind == SymbolKind::Typedef && visited.insert(current).second) {
        if (Symbol *next = typedef_target(*current)) {
            current = next;

            continue;
        }

        const Type *base = plain_base(*current);

        if (base == nullptr || base->kind == TypeKind::Named) {
            return base == nullptr ? nullptr : c_typedef_struct(*current->module, base->name.segments);
        }

        const NamePath &tag = base->tag->name;
        bool names_c = !tag.is_qualified() && find_unqualified(current->module->scope, tag.segments[0].name) == nullptr;

        return names_c ? types.find_c_tag(TagKind::Struct, tag.segments[0].name) : nullptr;
    }

    return nullptr;
}
```

`c_typedef_struct` is defined before `c_struct_behind`, or declared in `lookup.h` first, which it is.

### `T::f` with a C typedef head (`src/sema/resolve.cpp`)

In `Resolver::resolve_impl_path` ([line 420](src/sema/resolve.cpp#L420)), move the `rest` line (430) above the `head` line (429), and test for a C head before `lookup_module_level`, which would report a qualified C name as a missing declaration:

```cpp
std::span<const Ident> rest = segments.subspan(head_length);
const TagInfo *c_struct = is_self ? nullptr : c_typedef_struct(_module, segments.first(head_length));

if (c_struct != nullptr) {
    resolve_c_struct_path(path, segments[head_length - 1], *c_struct, rest);

    return true;
}

Symbol *head = is_self ? _self_sym : lookup_module_level(_module, segments.first(head_length));
```

```cpp
/** `T::f` or `T::Tr::f` with `T` a C typedef of a struct (spec 3.7); a struct no impl names has no functions. */
void resolve_c_struct_path(NamePath &path, const Ident &head, const TagInfo &c_struct, std::span<const Ident> rest) {
    if (c_struct.sym == nullptr) {
        error(path.loc(), "'" + head.name + "' has no static function named '" + rest.back().name + "'");
    } else if (rest.size() == 1) {
        resolve_type_function(path, *c_struct.sym, rest[0].name);
    } else {
        resolve_trait_function_of_type(path, *c_struct.sym, rest);
    }
}
```

A Cove typedef head (`Pair::of(3, 4)`) is found by `lookup_module_level` and fails `struct_behind`. In the branch chain after `head` ([lines 432–446](src/sema/resolve.cpp#L432)), add before the final `else` that reports "is not a struct or trait":

```cpp
} else if (const TagInfo *c_struct = c_struct_behind(*head, _types)) {
    resolve_c_struct_path(path, segments[head_length - 1], *c_struct, rest);
}
```

`Self::f()` inside an impl on a C struct needs nothing new: `_self_sym` is the C struct's symbol, and `struct_behind` returns a struct tag symbol as it is ([src/sema/lookup.cpp:124](src/sema/lookup.cpp#L124)).

### Parser (`src/parse/parse_decl.cpp`)

```cpp
// parse_impl, replacing the first lines after `ImplDecl *impl = …`
impl->target_is_tag = accept("struct");
NamePath first = parse_name_path();

if (!impl->target_is_tag && accept("for")) {
    impl->trait = std::move(first);
    impl->target_is_tag = accept("struct");
    impl->target = parse_name_path();
} else {
    impl->target = std::move(first);
}
```

```cpp
// parse_compose_member, replacing the identifier check and the Type construction
if (!at_identifier() && !at("struct")) {
    fail_here("expected a struct type name after 'compose' (spec 5.1)");
}

Type *type = _ast.make<Type>(TypeKind::Named, peek().loc);

if (accept("struct")) {
    type->kind = TypeKind::Tag;
    type->tag = _ast.make<TagDecl>(TagKind::Struct, type->loc);
    type->tag->name = parse_name_path();
} else {
    type->name = parse_name_path();
}
```

The tag reference has no body and is not followed by `;`, so it does not declare a type name (unlike `parse_tag_specifier`, which is not used here because it would accept a body).

---

## Ordered Implementation Steps

1. **`src/parse/ast.h`**: add `bool target_is_tag = false;` with its doc comment (Public API) after `NamePath target;` in `struct ImplDecl` ([line 335](src/parse/ast.h#L335)). Check: `make` builds.

2. **`src/parse/parse_decl.cpp`**: change `Parser::parse_impl` ([line 396](src/parse/parse_decl.cpp#L396)) and `Parser::parse_compose_member` ([line 801](src/parse/parse_decl.cpp#L801)) as in `### Parser`. Update `parse_impl`'s doc comment to mention `impl struct X`, and `parse_compose_member`'s to mention `compose struct X name;`. Check: `make`, then `make test`; every existing test still passes.

3. **`src/sema/symbols.h`, `src/sema/collect.cpp`**: declare `Symbol::is_c_struct()` after `is_type()` ([symbols.h:56](src/sema/symbols.h#L56)) and define it after `Symbol::is_type` ([collect.cpp:11](src/sema/collect.cpp#L11)) as `return kind == SymbolKind::Tag && module == nullptr;`.

4. **`src/sema/types.h`, `src/sema/types.cpp`**:
   - Declare `find_c_tag` and `attach_symbol` (Public API) after `anonymous_c_tag` ([types.h:91](src/sema/types.h#L91)). Define them after `TypeTable::anonymous_c_tag` ([types.cpp:373](src/sema/types.cpp#L373)): `find_c_tag` looks up `_c_tags` without inserting; `attach_symbol` sets `tag.sym = &sym` and `_symbol_tags[&sym] = &tag`.
   - Reword the comment of `TagInfo::sym` ([types.h:48](src/sema/types.h#L48)) to: `the module-level tag symbol, or a C struct's ImplTable::c_structs symbol once an impl names it; else null`.
   - `composable_struct` ([types.cpp:508](src/sema/types.cpp#L508)): accept `type->tag->def != nullptr || type->tag->fields_state == FieldsState::Built`. Reword its doc comment in `types.h` ([line 132](src/sema/types.h#L132)) to `an unqualified struct with a definition, in Cove or in a C header; else null`.
   - Check: `make`. `diagnostics/compose_fields` now fails on its `FILE` line; step 11 rewrites that test.

5. **`src/sema/impls.h`, `src/sema/impls.cpp`**: forward-declare `struct TagInfo;` beside `struct Module;` ([impls.h:16](src/sema/impls.h#L16)); add `c_structs` to `ImplTable` ([line 45](src/sema/impls.h#L45)); declare `impl_type_spelling` after `impl_function_spelling` ([line 92](src/sema/impls.h#L92)) and define it after its definition ([impls.cpp:112](src/sema/impls.cpp#L112)) as `type.is_c_struct() ? type.name : "struct " + type.name`.

6. **`src/sema/lookup.h`, `src/sema/lookup.cpp`**:
   - Add `c_typedef_struct` (Public API, `### c_typedef_struct`) after `struct_behind` in both files.
   - Move the plain-base checks of `typedef_target` ([line 15](src/sema/lookup.cpp#L15)) into a new `plain_base` in the anonymous namespace, and have `typedef_target` call it; its behaviour does not change.
   - Add `c_struct_behind` (Public API, `### c_struct_behind`) after `c_typedef_struct` in both files. `lookup.cpp` already includes `<unordered_set>`; `lookup.h` gets `TypeTable` through `program.h`.
   - Extend the file comment of `lookup.h` ([line 8](src/sema/lookup.h#L8)) with "and C structs named through C or Cove typedefs (spec 3.7)".
   - Check: `make test` still passes; `struct_behind`'s callers see no change.

7. **`src/sema/collect_impls.cpp`**:
   - Replace `resolve_impl_struct` ([line 17](src/sema/collect_impls.cpp#L17)) and add `resolve_impl_tag` and `c_struct_symbol` before it, as in `### Collection`, including the `c_struct_behind` branch for a Cove typedef. The unknown-struct message gains "or a C header".
   - `check_orphan_rule` ([line 58](src/sema/collect_impls.cpp#L58)): the C struct message.
   - `impl_function_c_name` ([line 90](src/sema/collect_impls.cpp#L90)): the C struct name.
   - `collect_impl` ([line 149](src/sema/collect_impls.cpp#L149)) takes `Program &program` and uses `program.impls` where it used `table`; `collect_impls` ([line 188](src/sema/collect_impls.cpp#L188)) passes `program`.
   - Update the file comment (lines 7–10) to say that an impl may name a C struct (spec 3.7).
   - Check: `grep -n 'module->' src/sema/collect_impls.cpp` shows each impl type's `module` read only on a branch where `is_c_struct()` is false.

8. **`src/sema/resolve.cpp`**: in `resolve_impl_path` ([line 420](src/sema/resolve.cpp#L420)) add the C head test and the `c_struct_behind` branch, and add `resolve_c_struct_path` after `report_unknown_head` ([line 452](src/sema/resolve.cpp#L452)), as in `### T::f with a C typedef head`. `Resolver`'s constructor ([line 21](src/sema/resolve.cpp#L21)) takes `const TypeTable &types` after `impls`, stored as `_types` beside `_impls` ([line 730](src/sema/resolve.cpp#L730)); `resolve_names` ([line 751](src/sema/resolve.cpp#L751)) passes `program.types`. Update `resolve_impl_path`'s doc comment: `T` may also be a C typedef of a struct, or a Cove typedef of one.

9. **Checker messages and compose** (each an edit in place):
   - [src/sema/check_impl.cpp:195](src/sema/check_impl.cpp#L195): `"' is a static function of '" + impl_type_spelling(*function.impl->type) + "'; call it as '"` …, keeping `type_name` for the `T::f()` suggestion.
   - [src/sema/check_expr.cpp:485](src/sema/check_expr.cpp#L485): `owner = promoted ? impl_type_spelling(*found.candidates.front()->impl->type) : record`.
   - [src/sema/check_expr.cpp:541](src/sema/check_expr.cpp#L541) and [src/sema/check_compose.cpp:336](src/sema/check_compose.cpp#L336): replace `'struct " + X->impl->type->name + "'` with `'" + impl_type_spelling(*X->impl->type) + "'`.
   - `composed_type_problem` ([check_compose.cpp:183](src/sema/check_compose.cpp#L183)): the unknown case reads `": its type is unknown, and compose needs a struct whose definition cove can see"`; the last case reads `": '" + shown + "' has no definition cove can see, and compose needs one"`. Update the doc comment of `check_composed_fields` ([line 203](src/sema/check_compose.cpp#L203)) to "an unqualified struct with a definition, in Cove or in a C header".
   - `check_composed_type` ([line 213](src/sema/check_compose.cpp#L213)): the spelling in the message is `"struct " + written.tag->name.spelling()` when `written.kind == TypeKind::Tag`, else `written.name.spelling()`.
   - Check: `grep -n "'struct \" +" src/sema/*.cpp` prints nothing.

10. **`src/backend/c_printer.cpp`**: in `name_text` ([line 26](src/backend/c_printer.cpp#L26)) add `&& !sym->is_c_struct()` to the keyword condition, and say in its doc comment that a C struct an impl names prints as its C spelling. In `receiver_text` ([line 167](src/backend/c_printer.cpp#L167)) print `(` + (`type.is_c_struct()` ? `""` : `"struct "`) + `type.c_name` + `[1]){ …`, with `type` the method's `impl->type`. Check: `make` (the clang-tidy gate passes).

11. **Tests** (contents in `## Expected Behaviour`):
    - `tests/run/c_struct_impls/`: `main.cove`, `show.cove`, `shapes.h`, `expected.txt`.
    - `tests/errors/c_struct_orphan_rule/`: `main.cove`, `show.cove`, `shapes.h`, `expect`.
    - `tests/errors/c_struct_mangled_collision/`: `main.cove`, `shapes.h`, `expect`.
    - `tests/errors/c_struct_static_via_dot/`: `main.cove`, `shapes.h`, `expect`.
    - `tests/diagnostics/c_struct_impl_targets/`: `main.cove`, `targets.h`, `expected.txt`.
    - `tests/diagnostics/c_struct_impl_calls/`: `main.cove`, `shapes.h`, `expected.txt`.
    - `tests/diagnostics/compose_fields/`: edit `main.cove` and `expected.txt`, add `opaque.h`.
    - Check: `make test` passes.

12. **Docs** (text in `## Documentation Impact`): `docs/spec.md` (3.5, 3.6, new 3.7, 5.1), `docs/tour.md` (section 7), `CLAUDE.md`, `NOTES.md`.

13. **Size**: `git diff --numstat main -- src | awk '{a += $1; d += $2} END {print a - d}'` prints at most 205, and the same count over lines that are not blank and not comments (`git diff main -- src | grep '^[+-][^+-]' | grep -vE '^[+-]\s*(//|/\*\*|\*|$)' `, insertions minus deletions) at most 125. Measure against the commit that merged c-header-macros, not an older `main`.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/parse/ast.h` |
| Modify | `src/parse/parse_decl.cpp` |
| Modify | `src/sema/symbols.h` |
| Modify | `src/sema/collect.cpp` |
| Modify | `src/sema/types.h` |
| Modify | `src/sema/types.cpp` |
| Modify | `src/sema/impls.h` |
| Modify | `src/sema/impls.cpp` |
| Modify | `src/sema/lookup.h` |
| Modify | `src/sema/lookup.cpp` |
| Modify | `src/sema/collect_impls.cpp` |
| Modify | `src/sema/resolve.cpp` |
| Modify | `src/sema/check_impl.cpp` |
| Modify | `src/sema/check_expr.cpp` |
| Modify | `src/sema/check_compose.cpp` |
| Modify | `src/backend/c_printer.cpp` |
| Create | `tests/run/c_struct_impls/main.cove` |
| Create | `tests/run/c_struct_impls/show.cove` |
| Create | `tests/run/c_struct_impls/shapes.h` |
| Create | `tests/run/c_struct_impls/expected.txt` |
| Create | `tests/errors/c_struct_orphan_rule/main.cove` |
| Create | `tests/errors/c_struct_orphan_rule/show.cove` |
| Create | `tests/errors/c_struct_orphan_rule/shapes.h` |
| Create | `tests/errors/c_struct_orphan_rule/expect` |
| Create | `tests/errors/c_struct_mangled_collision/main.cove` |
| Create | `tests/errors/c_struct_mangled_collision/shapes.h` |
| Create | `tests/errors/c_struct_mangled_collision/expect` |
| Create | `tests/errors/c_struct_static_via_dot/main.cove` |
| Create | `tests/errors/c_struct_static_via_dot/shapes.h` |
| Create | `tests/errors/c_struct_static_via_dot/expect` |
| Create | `tests/diagnostics/c_struct_impl_targets/main.cove` |
| Create | `tests/diagnostics/c_struct_impl_targets/targets.h` |
| Create | `tests/diagnostics/c_struct_impl_targets/expected.txt` |
| Create | `tests/diagnostics/c_struct_impl_calls/main.cove` |
| Create | `tests/diagnostics/c_struct_impl_calls/shapes.h` |
| Create | `tests/diagnostics/c_struct_impl_calls/expected.txt` |
| Modify | `tests/diagnostics/compose_fields/main.cove` |
| Modify | `tests/diagnostics/compose_fields/expected.txt` |
| Create | `tests/diagnostics/compose_fields/opaque.h` |
| Modify | `docs/spec.md` |
| Modify | `docs/tour.md` |
| Modify | `CLAUDE.md` |
| Modify | `NOTES.md` |

---

## Expected Behaviour

All cases below are covered by `make test`. The test headers are local, so no case depends on glibc.

### `tests/run/c_struct_impls` (run test)

`shapes.h` (the same file is copied into `errors/c_struct_mangled_collision`, `errors/c_struct_static_via_dot` and `diagnostics/c_struct_impl_calls`; `errors/c_struct_orphan_rule` needs only `struct cpair`). The test runs without `-Wall`, so the static variable that `show.c` does not use draws no warning:

```c
// A C header for the c_struct_impls tests: a struct named by its tag, one named only by a typedef, an opaque one that
// the header declares but never defines, and a macro that expands to a pointer to a struct.
#ifndef SHAPES_H
#define SHAPES_H

struct cpair {
    int a;
    int b;
};

typedef struct {
    int w;
    int h;
} csize;

typedef struct handle handle;

static struct cpair first_pair = { 7, 8 };

#define FIRST_PAIR (&first_pair)

#endif
```

`show.cove`:

```
// The trait's module holds its impl for a C struct, which belongs to no module (orphan rule, spec 3.5, 3.7).
import c "stdio.h";
import c "shapes.h";

trait Show {
    void show();
}

impl Show for struct cpair {
    void show() { printf("cpair %d %d\n", self.a, self.b); }
}
```

`main.cove`:

```
// Impl blocks and compose on C structs (spec 3.7, 5.1): a struct named by its tag, one named only by a typedef, one
// named by Cove typedefs, an opaque one named through a module, a trait impl from the trait's module, and methods
// called on a macro that expands to a pointer (spec 2.4).
import c "stdio.h";
import c "shapes.h";
import show { Show };

typedef struct cpair Pair;
typedef csize Size;

impl struct cpair {
    int sum() { return self.a + self.b; }

    void swap() {
        int t = self.a;
        self.a = self.b;
        self.b = t;
    }

    static struct cpair zero() { return (Self){ 0, 0 }; }
    void reset() { *self = Self::zero(); }
}

impl Pair {
    static Self of(int a, int b) { return (Self){ a, b }; }
}

// The first impl of csize, so `Self` prints as `main__Size` in every impl of csize.
impl Size {
    static Self unit() { return (Self){ 1, 1 }; }
}

impl csize {
    static Self square(int n) { return (Self){ n, n }; }
    int area() { return self.w * self.h; }
}

impl show::handle {
    bool is_null() { return self == nullptr; }
}

struct Rect {
    compose struct cpair pos;
    compose csize size;
}

Rect make_rect(int a, int w) {
    return (Rect){ .a = a, .b = a + 1, .w = w, .h = 2 };
}

int main() {
    struct cpair p = { 1, 2 };
    p.swap();
    printf("%d %d %d\n", p.a, p.b, p.sum());
    p.show();
    Show::show(&p);
    p.reset();
    printf("%d %d\n", p.a, csize::square(3).area());

    handle *h = nullptr;
    printf("%d\n", h.is_null());

    Rect r = make_rect(4, 5);
    printf("%d %d %d %d\n", r.a, r.w, r.sum(), r.area());
    printf("%d %d\n", make_rect(1, 3).sum(), make_rect(1, 3).area());
    r.show();

    printf("%d %d\n", Pair::of(3, 4).sum(), Size::unit().area());
    printf("%d\n", FIRST_PAIR.sum());
    FIRST_PAIR.show();
    return 0;
}
```

`expected.txt`:

```
2 1 3
cpair 2 1
cpair 2 1
0 9
1
4 5 9 10
3 6
cpair 4 5
7 1
15
cpair 7 8
```

What each line exercises, and the C it lowers to:

| Cove | Generated C | Rule |
|---|---|---|
| `p.swap()` | `main__cpair__swap(&p)` | inherent impl on a tag-named C struct |
| `p.show()`, `Show::show(&p)` | `show__cpair__show__Show__show(&p)` | trait impl from the trait's module |
| `(Self){ 0, 0 }` in `impl struct cpair` | `(struct cpair){ 0, 0 }` | `Self` prints the C spelling |
| `Self::zero()` | `main__cpair__zero()` | static function through `Self` |
| `csize::square(3).area()` | `main__csize__area((main__Size[1]){ main__csize__square(3) })` | `T::f` through a C typedef; temporary receiver spelled as the struct's first impl (`impl Size`) wrote it |
| `(Self){ n, n }` in `impl csize` | `(main__Size){ n, n }` | `Self` of a struct whose first impl names it through a Cove typedef |
| `h.is_null()` | `main__handle__is_null(h)` | impl on an opaque struct, named `show::handle` |
| `(Rect){ .a = a, …, .w = w, … }` | `{ .pos.a = a, …, .size.w = w, … }` | promoted designators through composed C structs |
| `r.sum()`, `r.area()` | `main__cpair__sum(&r.pos)`, `main__csize__area(&r.size)` | promoted methods |
| `make_rect(1, 3).sum()` | `main__cpair__sum((struct cpair[1]){ main__make_rect(1, 3).pos })` | promoted method on a temporary copies the composed field |
| `r.show()` | `show__cpair__show__Show__show(&r.pos)` | promoted trait method |
| `Pair::of(3, 4)`, `Size::unit()` | `main__Pair__of(3, 4)`, `main__Size__unit()` | `T::f` through a Cove typedef of a C struct (`c_struct_behind`) |
| `FIRST_PAIR.sum()`, `FIRST_PAIR.show()` | `main__cpair__sum(FIRST_PAIR)`, `show__cpair__show__Show__show(FIRST_PAIR)` | a macro typed `struct cpair *` by phase 3 auto-derefs to a method call; the macro prints as written |

The generated C must compile under `-pedantic-errors -Werror`, as `tests/run.sh` requires.

### `tests/errors` (error tests)

| Test | `main.cove` | `expect` |
|---|---|---|
| `c_struct_orphan_rule` | `import c "shapes.h";` `import show { Show };` then `impl Show for struct cpair { void show() { } }` and `int main() { return 0; }`; `show.cove` holds `trait Show { void show(); }` | `impl of trait 'Show' for 'struct cpair' must be in module 'show', which declares 'Show'; a C struct belongs to no module (orphan rule, spec 3.5)` |
| `c_struct_mangled_collision` | `import c "shapes.h";`, `[[export("main__csize__area")]] int area(void) { return 0; }`, `impl csize { int area() { return self.w * self.h; } }`, `int main() { return 0; }` | `the C symbol name 'main__csize__area' of function 'csize::area' collides with function 'area'` |
| `c_struct_static_via_dot` | `import c "shapes.h";`, `impl csize { static Self square(int n) { return (Self){ n, n }; } }`, and in `main`: `csize s = { 1, 2 };` `csize t = s.square(2);` | `'square' is a static function of 'csize'; call it as 'csize::square()' (spec 3.1)` |

`c_struct_mangled_collision` pins the symbol name the user chose (`### Decisions made by the user (2026-11-17)`, decision 2): the `[[export]]` name only collides if the impl function is named `main__csize__area`.

### `tests/diagnostics/c_struct_impl_targets` (collection errors)

`targets.h`:

```c
// A C header for the c_struct_impl_targets test: names that do not denote an unqualified struct.
union cunion {
    int i;
    float f;
};

typedef union cunion cunion;
typedef int cint;

struct cpair {
    int a;
    int b;
};

typedef struct cpair *cpair_ptr;
typedef const struct cpair cpair_const;
```

`main.cove` (line numbers matter):

```
// An impl on a C struct needs a C or Cove typedef that denotes an unqualified struct, or a struct tag a header
// declares (spec 3.7).
import c "targets.h";

impl cunion { void f() { } }
impl cint { void f() { } }
impl cpair_ptr { void f() { } }
impl cpair_const { void f() { } }
impl struct nope { void f() { } }
impl struct cunion { void f() { } }
typedef const struct cpair Cpc;
typedef struct cpair *Cpp;
impl Cpc { void f() { } }
impl Cpp { void f() { } }

int main() { return 0; }
```

`expected.txt`:

```
main.cove:5:6: error: 'cunion' is not a struct; impl blocks attach functions to structs (spec 3)
main.cove:6:6: error: 'cint' is not a struct; impl blocks attach functions to structs (spec 3)
main.cove:7:6: error: 'cpair_ptr' is not a struct; impl blocks attach functions to structs (spec 3)
main.cove:8:6: error: 'cpair_const' is not a struct; impl blocks attach functions to structs (spec 3)
main.cove:9:13: error: unknown struct 'struct nope' in impl; impl blocks need a struct declared in a Cove module or a C header (spec 3)
main.cove:10:13: error: unknown struct 'struct cunion' in impl; impl blocks need a struct declared in a Cove module or a C header (spec 3)
main.cove:13:6: error: 'Cpc' is not a struct; impl blocks attach functions to structs (spec 3)
main.cove:14:6: error: 'Cpp' is not a struct; impl blocks attach functions to structs (spec 3)
```

### `tests/diagnostics/c_struct_impl_calls` (resolution errors)

`main.cove`, with `shapes.h` from the run test:

```
// `T::f` through a C typedef or a Cove typedef of a C struct (spec 3.7) finds the static functions of the struct's
// impls; a struct no impl names has none.
import c "shapes.h";

typedef struct cpair Pair;

impl csize {
    static Self square(int n) { return (Self){ n, n }; }
}

int main() {
    csize s = csize::cube(2);
    handle *h = handle::open();
    struct cpair p = Pair::make();
    return 0;
}
```

`expected.txt`:

```
main.cove:12:15: error: 'csize' has no static function named 'cube'
main.cove:13:17: error: 'handle' has no static function named 'open'
main.cove:14:22: error: 'Pair' has no static function named 'make'
```

The first line comes from the existing `report_no_static_function`, the second from `resolve_c_struct_path` through `c_typedef_struct`, the third from `resolve_c_struct_path` through `c_struct_behind`.

### `tests/diagnostics/compose_fields` (edited)

- Line 1 becomes `// A composed field's type must be an unqualified struct with a definition, in Cove or in a C header (spec 5.1).`
- Line 2, `import c "stdio.h";`, becomes `import c "opaque.h";`. The new `opaque.h` holds a one-line comment and `typedef struct opaque opaque;`.
- Line 15, `compose FILE file;`, becomes `compose opaque o;`, and a new line 16, `compose struct opaque o2;`, follows it, so `compose S ok;` moves to line 17 and the block-scope `struct Local` to line 22.

`expected.txt` becomes:

```
main.cove:11:13: error: cannot compose 'U', which is 'union U': compose needs a struct type (spec 5.1)
main.cove:12:13: error: cannot compose 'I', which is 'int': compose needs a struct type (spec 5.1)
main.cove:13:13: error: cannot compose 'CS', which is 'const struct S': compose needs an unqualified struct type (spec 5.1)
main.cove:14:13: error: cannot compose 'Fwd': 'struct Fwd' has no definition cove can see, and compose needs one (spec 5.1)
main.cove:15:13: error: cannot compose 'opaque': 'struct opaque' has no definition cove can see, and compose needs one (spec 5.1)
main.cove:16:13: error: cannot compose 'struct opaque': 'struct opaque' has no definition cove can see, and compose needs one (spec 5.1)
main.cove:22:28: error: cannot compose 'Mode', which is 'enum Mode': compose needs a struct type (spec 5.1)
```

### Further cases (hand checks, not added as tests)

| Source | Result |
|---|---|
| `impl FILE { … }` and `impl struct _IO_FILE { … }` both defining `size` (glibc) | `'FILE' already has a function named 'size' (spec 3.2)`: one struct, one name set |
| `typedef struct tm Tm;` in Cove, then `impl Tm { int year() { … } }` | accepted; `year` is `main__Tm__year`, and `Tm::f()` works outside the impl |
| `typedef Pair Pair2;` in Cove, then `impl Pair2` | accepted, through `Pair` |
| `struct FILE { int x; }` in Cove, then `typedef struct FILE F; impl F` | the impl attaches to the Cove struct: `struct_behind` wins |
| `typedef struct tm Tm;` in Cove, then `compose Tm when;` | accepted; `w.tm_year` lowers to `w.when.tm_year` |
| `struct S { compose struct sigaction act; }`, then `s.sa_handler` | `'struct S' has no member named 'sa_handler'`: a macro member is not promoted |
| `impl libc::FILE { … }` with `import std::libc;` | accepted; mangled with `FILE` |
| `stdout.line("hi")` with `impl FILE { void line(…) }` (glibc, after phase 3) | `main__FILE__line(stdout, "hi")` |

---

## Verification

- `make` builds `build/debug_checked/cove` with the clang-tidy gate.
- `make test` passes, including the seven new or edited tests above.
- `grep -n "'struct \" +" src/sema/*.cpp` prints nothing (step 9).
- Hand check of the symbol names: `build/debug_checked/cove emit tests/run/c_struct_impls/main.cove -d /tmp/csi && grep -h '__' /tmp/csi/main.cove.h /tmp/csi/show.cove.h` shows `main__cpair__sum(struct cpair *self)`, `main__csize__area(main__Size *self)`, `main__Pair__of(int a, int b)`, `main__handle__is_null(handle *self)` and `show__cpair__show__Show__show(struct cpair *self)`.
- Hand check with glibc: a scratch file with `import c "stdio.h";`, `impl FILE { void line(const char *text) { fputs(text, self); fputc('\n', self); } }` and `stdout.line("hi");` prints `hi` through `cove run` (needs phase 3's typed `stdout`).
- The size check of step 13.

---

## Documentation Impact

### `docs/spec.md`

- **3.5**, the orphan rule bullet: append "A C struct belongs to no module, so for one only `Tr`'s module qualifies (3.7)."
- **3.6**, add a table row: `` `m` in `impl T` or `impl Tr for T`, `T` a C struct (3.7) `` | `` `<impl module>__<T>__m` or `<impl module>__<T>__<path of Tr>__m` ``.
- **New 3.7 "Impls on C structs"**, after 3.6:

  > An impl block may attach to a struct that an `import c` header declares (2.4), and then works as on a Cove struct: methods, static functions, traits, `Self`, auto-deref and promotion through `compose` (5).
  >
  > ```
  > import c "stdio.h";
  > import c "time.h";
  >
  > impl FILE {
  >     void line(const char *text) { fputs(text, self); fputc('\n', self); }
  > }
  >
  > impl struct tm {
  >     int year() { return self.tm_year + 1900; }
  > }
  >
  > stdout.line("hi");       // main__FILE__line(stdout, "hi") in module main
  > ```
  >
  > - The struct is named by a C typedef the module sees (2.2, 2.4), possibly as `m::name` (2.5), that denotes an unqualified struct: `impl FILE`, `impl div_t`. `impl struct tm` names it by its tag, which a header must declare. A Cove declaration of the same name wins, as for any C name. A Cove typedef names the C struct its chain of plain typedefs ends at: with `typedef struct tm Tm;`, `impl Tm` and `Tm::f()` work. The struct may be incomplete, as an opaque handle is (`typedef struct sqlite3 sqlite3;`), because methods receive a pointer.
  > - Static functions are called through a C or Cove typedef of the struct (`csize::square(3)`, `Tm::f()`), or as `Self::f()` inside its impls.
  > - Inherent impls may be in any module, and each function name is defined once per struct program-wide (3.2), however the impls name the struct: with glibc, `FILE` and `struct _IO_FILE` are the same struct. The scope rule of 3.5 applies unchanged.
  > - A C struct belongs to no module, so `impl Tr for T` must be in the module that declares `Tr` (3.5).
  > - Symbol names (3.6) take the impl's module in place of `T`'s path, and `T` as the impl names it, without `struct` or a module: `line` in `impl FILE` in module `io::ext` is `io__ext__FILE__line`, and `show` in `impl Show for struct tm` in module `fmt` is `fmt__tm__fmt__Show__show`.

- **5.1**: the first sentence becomes "`compose T name;` inside a struct body, where `T` is a struct type, possibly qualified (`compose geo::Shape base;`) or named by its tag (`compose struct tm when;`)." The third bullet becomes "`T` is a type name, possibly qualified or a typedef, or `struct` and a tag, that denotes an unqualified struct with a definition in a Cove module or in an `import c` header (2.4). Unions, enums, other types and structs whose members the compiler cannot see, such as an opaque C struct, are rejected." Add a bullet after the `offsetof` one: "A member that a header reaches through a macro, such as POSIX's `sa_handler`, is not promoted, because the macro expands to a path of its own: write `s.act.sa_handler`."

### `docs/tour.md`

In section 7, after the "Calling C from Cove" bullet, add:

> - **Methods on C structs:** an impl block can attach to a struct from a header, named by its typedef or by its tag, and `compose` can take one:
>
> ```
> impl FILE {
>     void line(const char *text) { fputs(text, self); fputc('\n', self); }
> }
>
> stdout.line("hello");    // calls FILE's method: stdout is a FILE *
> ```
>
>   A trait impl for a C struct must live in the trait's module, since a C struct belongs to no module.

### `CLAUDE.md`

- Architecture item 3, after "and assigns mangled names, impl functions included.": "An impl on a C struct names it by a C typedef or `struct tag` (spec 3.7, `c_typedef_struct` in `src/sema/lookup.cpp`, `TypeTable::find_c_tag`); the struct gets one tag symbol with no module in `ImplTable::c_structs` (`Symbol::is_c_struct`), attached to its `TagInfo` by `TypeTable::attach_symbol`, so impl lookup, trait conformance and `Self` work as for a Cove struct, and `Self` prints as the first impl collected spells the struct."
- Architecture item 4, after "`lookup_member` searches composed structs one depth at a time (spec 5.2)": "; a composed struct may be a C struct whose definition a header gave (`composable_struct`)".
- Known gaps: replace "Impl blocks attach only to structs declared in Cove modules (named by tag or by a typedef that denotes exactly that struct)," with "Impl blocks attach to structs declared in Cove modules (named by tag or by a typedef that denotes exactly that struct) and to C structs named by a C typedef, a Cove typedef of one, or `struct tag` (a struct named only by its tag has no `T::f` form outside its impls),". Replace "`compose` needs an unqualified struct defined in Cove, possibly through a typedef (a C struct's members are read from its header, but `compose` still needs a Cove struct)," with "`compose` needs an unqualified struct with a definition, in Cove or in a header, possibly through a typedef, and a member a header reaches through a macro (`sa_handler`) is not promoted,". In the visibility gap, after "C tags and their members (`struct tm`) are known program-wide", add ", so `impl struct tm` and `compose struct tm` work in a module that imports no header declaring it".
- Decisions already made: after "Trait impls follow an orphan rule; inherent impls may live in any module (extension methods).", add "Impls may attach to C structs and `compose` may take one (user decision, 2026-11-13); a C struct belongs to no module, so a trait impl for one lives in the trait's module, and its functions are named `<impl module>__<T>__m`, `T` as the impl writes it (user decisions, 2026-11-17, spec 3.7)."

### `NOTES.md`

- "What is left", item 1: say phase 4 is done ([c-struct-features.md](plans/implemented/c-struct-features.md)); delete the bullets "a C struct cannot be composed or given impls;" and "the initializer checker loses its place inside a brace list for a C struct, so later promoted designators reach the C compiler unresolved;".
- Decisions, "Impl blocks and traits", item 1: append "C structs became impl targets in phase 4 (spec 3.7)."
- Decisions, "Composition", item 8: replace with "A C struct with a definition can be composed (phase 4); an opaque one cannot."
- Add a section "### C structs in impls and compose (decided 2026-11-13 and 2026-11-17)" listing: the user's decisions; the orphan rule; the symbol names; the targets, including Cove typedefs of C structs; `Self` spelled as the first impl names the struct; no visibility rule for calls beyond spec 3.5; macro members not promoted; brace lists of C structs not followed, because they hold no promoted names.

---

## Potential Challenges

- **A symbol with no module.** Code that reads `type.module` of an impl's struct would crash on a C struct. Mitigation: every such read in `collect_impls.cpp` tests `is_c_struct()` first (step 7's grep), and `check_mangled_collisions` ([src/sema/collect.cpp:395](src/sema/collect.cpp#L395)) never sees the symbol, since it is in no module scope.
- **`find_c_tag` after type checking starts.** `Checker::lower_tag` makes C tags for any `struct X` the source names. Mitigation: `find_c_tag` is called only during collection, when only the header reader has made tags; its doc comment says so.
- **A typedef converted before its struct's fields.** `convert` reaches a typedef's tag through `tag_of`, which fills fields when the definition is known; an opaque struct stays `NotBuilt`, which is what `composable_struct` rejects and impls accept.
- **The parallel phase-3 plan** (typed constant macros) edits `c_headers.cpp`, the checker's typing of C names and the same docs. Mitigation: this plan does not touch `c_headers.cpp`; expect conflicts only in `CLAUDE.md`, `NOTES.md` and spec section 2.4's neighbours, resolved by keeping both texts.

---

## Critical Files

- [src/sema/collect_impls.cpp](src/sema/collect_impls.cpp): impl collection, the orphan rule and impl symbol names; most of the change.
- [src/sema/impls.h](src/sema/impls.h), [src/sema/impls.cpp](src/sema/impls.cpp): the impl table and lookup, which stay keyed by `Symbol`.
- [src/sema/types.cpp:314](src/sema/types.cpp#L314) `TypeTable::tag_for_symbol`: the precedent for the symbol–tag link `attach_symbol` adds.
- [src/sema/check_type.cpp:280](src/sema/check_type.cpp#L280) `lookup_own_member` and `lookup_unpromoted`: how methods are found through `TagInfo::sym`.
- [src/sema/resolve.cpp:341](src/sema/resolve.cpp#L341) `c_exports_naming`, `bind_c_name`: the precedent for looking up C names, unqualified and as `m::name`.
- [src/sema/lookup.cpp](src/sema/lookup.cpp): `find_unqualified`, `lookup_module_level`, `struct_behind`.
- [src/sema/c_headers.cpp:302](src/sema/c_headers.cpp#L302) `HeaderReader::tag_of`: how C tags are made and filled (read only).
- [src/sema/check_compose.cpp](src/sema/check_compose.cpp): compose checks and brace lists.
- [src/backend/c_printer.cpp:21](src/backend/c_printer.cpp#L21) `name_text`, and `receiver_text`.
- [plans/implemented/c-header-import.md](plans/implemented/c-header-import.md): the roadmap and question 5.
- [plans/c-header-macros.md](plans/c-header-macros.md): phase 3, merged before this plan; it types `stdout` and other pointer macros, which the run test's `FIRST_PAIR` relies on.

---

## Non-Goals

- **`T::f` for a struct named only by its tag**: `struct tm::f()` is not syntax. Such static functions are reachable as `Self::f()` inside the struct's impls.
- **Impls on C unions, enums, or typedefs of pointers and qualified structs**: rejected, as for Cove types.
- **Promotion through a member a header reaches through a macro** (`sa_handler`): the lookup reports no member.[^macro-members]
- **Following positional items in a C struct's brace list**: not needed for promotion.[^brace-lists]
- **Per-impl spelling of `Self`**: the first impl's spelling serves every impl of the struct.[^first-spelling]
- **A visibility check for calls on a C struct**: spec 3.5 decides.[^no-call-visibility]
- **Spec section 8**: no open question is touched. `const self` (calling a method on a `const FILE *`) stays open.

---

## Notes

[^one-plan]: Splitting compose from impls was considered. The two share little code (compose is about 15 lines: `composable_struct`, the `compose struct X` form, two messages), but promoted methods through a composed C struct need both, and the run test exercises them together. One plan keeps one set of doc edits and one test fixture.

[^orphan-options]: Three rules were weighed. (1) Only the trait's module, chosen by the user: it is spec 3.5 read literally, needs no new check, and still lets any module wrap a C struct in a Cove struct (`struct Tm { compose struct tm t; }`) to implement a foreign trait, which `compose` of C structs makes cheap. (2) Any module, relying on spec 3.3's program-wide "one impl per trait per type": simplest for users, but two independent libraries that both implement `Display for struct tm` could then never be linked into one program, the incoherence the orphan rule exists to prevent. (3) The module whose own `import c` line brings the struct's header, or the trait's module: it treats a binding module as the struct's owner, but several modules may import the same header, so there can be several owners and conflicts return; it also needs the struct's tag attributed to headers, which today it is not (tags are program-wide).

[^mangling-options]: Two shapes were weighed. (1) `<impl module>__<T>__m`, chosen by the user: the impl's module is the only namespace Cove owns for a C struct, so the name cannot clash with the C library's own external symbols, and it never starts with a reserved identifier (`impl struct _IO_FILE` gives `m___IO_FILE__x`, not `_IO_FILE__x`, which C23 7.1.3 reserves). (2) `<T>__m`, reading spec 3.6's `<path of T>` as the C name with no module: closest to the table's letter, and collisions between impls are impossible either way, because spec 3.2 and 3.3 make names unique per struct program-wide; but the names are unprefixed external symbols. For `<T>`, the spelling the impl wrote (`FILE`) was chosen over the struct's canonical tag (`_IO_FILE` with glibc): it is predictable for C callers and does not depend on libc internals. Two spellings of one struct in one module give two prefixes, which cannot collide, since the function names are unique per struct; the whole-program collision check (spec 3.6) catches anything else, such as a Cove struct of the same name in the same module.

[^cove-typedef]: `struct_behind` ([src/sema/lookup.cpp:124](src/sema/lookup.cpp#L124)) follows Cove typedefs syntactically to a Cove tag symbol, and a C struct has none, so a second walk, `c_struct_behind`, continues where the chain leaves Cove. Lowering the typedef with the checker's types was the other way; collection runs before the checker, so it would need the checker's typedef lowering moved earlier. The walk follows only plain typedefs, the same ones `struct_behind` follows, so `typedef const struct tm CTm;` is not a target, as `typedef const struct P CP;` is not for a Cove struct. Its `c_name` is the typedef's mangled name, so `Self` and the temporary receiver print `main__Pair` when such an impl is the struct's first; `cove_types.h` defines every module's typedefs after the C headers, so that name is valid in every module's C. The user chose to support this form on 2026-11-17.

[^symbol-per-tag]: Keying the impl table by `TagInfo *` instead of `Symbol *` was considered, since a tag is the type's identity. It touches about 25 call sites (`by_type`, `lookup_impl_function`, `find_trait_impl`, every `impl.type->name`), and it still leaves `Self` without a carrier for its C spelling: `Self` resolves through `NamePath::sym`, and the printer prints a symbol's `c_name`. One symbol per C struct reuses both paths. One symbol per impl was rejected because impls of one struct must share a key for spec 3.2's and 3.3's program-wide checks.

[^first-spelling]: All impls of one struct share its symbol, so `Self` prints as the first impl collected spells the struct (collection follows `program.modules` order, then source order, so it is deterministic). The spelling is valid C in every module because every header is included in `cove_types.h` (a known gap of C header visibility). If headers are ever included per module, `Self` would need the impl's own spelling, a per-impl field on `ImplInfo` that the printer reads instead.

[^find-c-tag]: `TypeTable::c_tag` creates a tag for any name. Using it for `impl struct X` would turn a typo (`impl struct tmm`) into an impl on a new, empty struct, which compiles in C (`struct tmm *self` is a valid pointer to an incomplete type) and is never callable. `find_c_tag` returns null instead, and collection reports the unknown struct. The header reader registers every struct it sees, including declarations without a body (`typedef struct handle handle;`), so opaque handles are found.

[^no-call-visibility]: A value of a C struct type can reach a module that cannot name the struct, for example as the result of a function from a module it imports, just as a Cove struct value can reach a module that does not import the struct's module; spec 3.5 already lets such a module call the methods of any impl whose module it imports. A rule that the struct be visible would also need visibility for tags, which are program-wide today. The impl's own module must see the target, since the target is looked up there.

[^brace-lists]: `Checker::start_cursor` loses its place at once for a C struct, because `init_members` reads `TagInfo::def`, which a C tag lacks. A promoted designator can only resolve against a Cove struct with composed fields, and a C struct's members, and everything nested in them, are C types, so a list for a C struct can never hold one; its designators name C members and are correct as written. A promoted name can still reach the C compiler unresolved after brace elision in a Cove struct's list, the general gap CLAUDE.md already records, which C structs do not change. The NOTES.md bullet that blamed C struct lists is therefore removed. Following C struct lists would need the positional member order, which `TagInfo::fields` does not keep, because anonymous members are flattened into it.

[^macro-members]: POSIX reaches `sa_handler` through `#define sa_handler __sigaction_handler.sa_handler`. A promoted `s.sa_handler` would have to lower to `s.act.sa_handler`, which the macro then expands correctly, but the frontend does not know which composed struct the macro belongs to (the macro names are program-wide, `Program::c_macros`). Reporting "no member" points the user to the path; on a C struct itself, the existing rule still leaves `p.sa_handler` to C.

## Implementation Notes

- **Built on c-header-macros as merged**: no adaptation was needed. That plan changed `bind_c_name` and `c_exports_naming` in `resolve.cpp` but not `resolve_impl_path`, which moved from line 420 to 424; `c_typedef_struct` applies the same rule as `c_exports_naming` without sharing it, as the plan describes. The CLAUDE.md and NOTES.md edits use the wording c-header-macros left (its known-gaps paragraph, and item 1 of "What is left", now "phases 1 to 4 done").
- **`resolve_impl_struct` is one function**: the plan's `resolve_impl_tag` and its separate branches for a C typedef and a Cove typedef put `src/` at 256 lines in total and 151 of code, over the budget. `resolve_impl_struct` now computes the C struct once (`c_typedef_struct`, `find_c_tag` for `struct X`, or `c_struct_behind`), makes its symbol in one place, and reports the two messages at the end; the messages, the symbol names and spellings are the plan's. `impl struct X` where X is a Cove typedef or union reports "'X' is not a struct", as the plan's comment in `resolve_impl_tag` says.
- **`chain_end` shared by `struct_behind` and `c_struct_behind`**: instead of a second copy of `struct_behind`'s loop, a helper in `lookup.cpp`'s anonymous namespace walks the chain and returns where it stops (the first symbol that is not a typedef, the typedef whose type names nothing in Cove, or the one that closes a cycle). `struct_behind` tests that end for a struct tag; `c_struct_behind` reads the plain base of an ending typedef. `struct_behind`'s behaviour does not change.
- **`collect_impl`** keeps a local `ImplTable &table = program.impls;` rather than renaming each use.
- **`tests/errors/compose_needs_type`**, not in the plan, wrote `compose struct S s;` to draw "expected a struct type name after 'compose'", which this plan makes valid; it now writes `compose int s;`, which still draws that message.
- **Hand checks** (Verification, Further cases): all as the plan predicts with glibc. `struct sigaction` needs `--cflag -D_POSIX_C_SOURCE=200809L`, because under `-std=c23` glibc does not define it; with it, `s.sa_handler` reports "'struct S' has no member named 'sa_handler'" and `s.act.sa_handler` compiles.
- **Audit, round 1**: diagnostics named a C struct by its symbol's name, the spelling of the struct's first impl, so `impl struct cpair` led to hints such as `call it as 'struct cpair::zero()'`, which is not syntax, and `csize::cube()` after `impl Size` reported `'Size'`. The plan's step 9 kept `type_name` for the `T::f()` hint, and its tests only used `impl csize`. The resolver's `T::f` and `T::Tr::f` messages now name T as the path writes it (`Resolver::written_type`), also for a Cove struct reached through a typedef; a static function called through `.` on a struct its first impl names by tag suggests `'Self::f()' in its impls or through a typedef`. New tests: `diagnostics/c_struct_impl_spelling` and `errors/c_struct_tag_static_via_dot`, both failing before the fix; the run test also covers `impl struct` and `compose struct` on a Cove struct and `T::Tr::f` through a C and a Cove typedef. To stay in the budget, `c_typedef_struct` was written more compactly (it also rejects a reference of more than two segments), and `chain_end`'s doc comment is one line.
- **Audit, round 2**: a Cove typedef of a module-qualified C typedef (`typedef show::handle Handle;`) failed with "module 'show' has no declaration named 'handle'", because `typedef_target` looked the base up as a Cove declaration first. It now returns null without a report when `c_typedef_struct` finds a C struct there, as the resolver's `lookup_file_scope` skips a C name a module exports; the run test covers `impl Handle` and `Handle::count()`. With `written_type`, `Self::nope()` inside an impl now names `'Self'` rather than the struct, as the path writes it.
- **Audit, round 3**: no blocking findings. Two advisories were fixed: `typedef_target` skips the C typedef test for a `struct X` base, which names a tag, and `diagnostics/c_struct_impl_one_struct` pins that impls spelling one struct as `Size` and `csize` share its function names (spec 3.2) and trait impls (spec 3.3), a case the plan left to a hand check.
- **Audit, round 4**: four advisories, fixed with fewer lines. Messages outside the resolver named a C struct by its first impl's spelling (`'Size' already has a function named 'f'` for `csize`, `'sum' is a method of 'Pair'`), and a struct only a typedef names as `'struct <anonymous>'`. `TagInfo::name` now holds how messages name a tag (`struct tm`; `div_t`, libclang's spelling of a typedef-named struct; `Self` for a trait's placeholder), which replaces `describe_tag` and `is_trait_self`, and a C struct's symbol takes that name. `T::Tr::f` on a C struct no impl names reported "has no static function"; `resolve_type_path`, shared with Cove structs, now looks such a struct up as an empty symbol, so it reports "does not implement trait". Lines past 120 columns were rewrapped. New test `diagnostics/c_struct_impl_messages`; `c_struct_impl_calls`, `c_struct_impl_one_struct` and `c_header_members` (`'Anon'`) changed.
- **Size**, against 2850d7e: `src/` grows by 193 lines in total and 106 of code (205 and 117 before audit round 4).
- **Test-first order**: the seven new or edited tests were written before any source change and failed (197 passed, 7 failed).
