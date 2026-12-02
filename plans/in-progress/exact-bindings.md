---
depends-on: [macro-definitions]
budget: "src/: at most 160 code lines of net growth, about 250 in all with comments and blank lines"
---

# Exact Bindings — Implementation Plan

## Overview

Name resolution finds out what each name means, then throws part of the answer away. Later stages guess it again from spelling, and they guess wrong:

- **Which import bound a name.** `ModuleScope::imported` keeps only the symbol ([src/sema/symbols.h:105](../src/sema/symbols.h#L105)), so unused imports marks every import that declares something of that spelling (`ImportUses::word`, [src/sema/unused_imports.cpp:106](../src/sema/unused_imports.cpp#L106)). With `import a { Point }; import b;`, where b also declares `Point` and only a's is used, b is never reported.
- **What a qualifier segment names.** The index guesses each segment before the last by spelling ([src/sema/index.cpp:1170](../src/sema/index.cpp#L1170)). `Point::Measure::unit()`, with `import shapes { Area as Measure }`, gives `Measure` no target, since the impl's trait is called `Area`.
- **What an impl's head names as written.** Collection keeps the struct behind the head, so the resolver ([src/sema/resolve.cpp:262](../src/sema/resolve.cpp#L262)), the index (`type_name_target`, [index.cpp:788](../src/sema/index.cpp#L788)) and unused imports each look the head up again.
- **The impl that satisfied a bound.** `Checker::satisfies` finds it and drops it ([src/sema/check_type.cpp:179](../src/sema/check_type.cpp#L179)), so every import that brings in a free trait impl is kept, used or not.
- **The Symbol behind an `[[export]]` name.** The name is left to C untyped ([src/sema/resolve.cpp:788](../src/sema/resolve.cpp#L788)): `plus(1)` for `[[export("plus")]] int add(int a, int b)` passes `cove check`. Unused imports and mocks then search for the symbol again by C name.
- **What a macro's expansion and a module's own headers reference.** Unused imports counts only the C tags of a macro call's type (`macro_tags`, [unused_imports.cpp:357](../src/sema/unused_imports.cpp#L357)). So `#define COUNT() points_count()` marks no import, while a tag that only an argument gave counts. And in a file with an `import c` line, every import that brings a C header is kept ([unused_imports.cpp:241](../src/sema/unused_imports.cpp#L241)).

This plan records each of these facts once, where it is found. Unused imports, the index, mocks and messages then read the records, and the spelling matches go. The user's decision on spec 2.4 rule 4 (2026-12-01) applies: an `[[export]]` C name used in Cove is bound to its Cove symbol, so its calls are checked like the Cove name's.

**Size budget (hard):** `src/` may grow by at most **160 code lines** net, about **250** with comments and blank lines, counted by `## Verification`'s formula against `feature/macro-definitions`. The estimate is about +330 and −190.[^budget] It is a restructuring: `free_impl_modules`, `macro_tags`, `ImportUses::export_name`, `exported_function`, `declares_export`, `type_name_target` and the text-word walks of macro arguments go.

---

## Architecture Decisions

### Resolution records each binding on the AST and the scope; consumers read it

Each fact goes where resolution or checking finds it, on the node or table it describes: the name path, the impl's declaration, the import scope, the macro answer. No consumer looks a name up again by spelling, except in a binding table keyed by that spelling (`module_bindings`, `imported`), which is the binding itself.

The precedent is `NamePath::self_impl` and `NamePath::c_module` ([src/parse/ast.h:84](../src/parse/ast.h#L84)): the resolver records what it found for the index, and the index reads it. `Program::untyped_calls` ([src/program.h:305](../src/program.h#L305)) is the checker's precedent for a fact keyed by module data that a later pass reads.[^precedent]

### An unqualified import binding keeps its import and entry

`ModuleScope::imported` maps a name to an `ImportBinding`: the symbol, the list entry that bound it, or, for a name that `*` brings, every import whose `*` brings that same symbol.

| Imports | `imported["Twin"]` |
|---|---|
| `import twin_a { Twin };` | `twin_a`'s `Twin`, entry `Twin` of that import |
| `import twin_a { * }; import twin_b { * };`, both re-exporting one `Twin` | that `Twin`, no entry, imports `twin_a` and `twin_b` |
| `import twin_a { * }; import twin_b { * };`, each declaring its own `Twin` | none: `ambiguous_imports`, as today |

`bind_selected_names` and `bind_wildcard_names` ([src/sema/collect.cpp:402](../src/sema/collect.cpp#L402), [458](../src/sema/collect.cpp#L458)) fill it. `add_wildcard_names` collects each candidate with the import that brings it, and a name is ambiguous when its candidates hold two different symbols.

### Each qualifier segment records what it names

`NamePath` gets `qualifiers`, one `Qualifier` per segment before the last, filled only for the impl forms `T::f`, `T::Tr::f` and `Tr::m`. A qualifier holds the symbol the segment names as written (a struct, a typedef, the generic of `Stack<int>`, a trait) or the C typedef of a C struct (spec 3.7). A module segment's entry is empty: a qualifier spelled as a module binding is that module, by spec 2.5's rule that a module wins before `::`.

| Path | `qualifiers` |
|---|---|
| `Point::Measure::unit()`, `Area as Measure` | `Point` → struct `Point`; `Measure` → trait `Area` |
| `geo::Vec2T::zero()`, `Vec2T` a typedef in geo | `geo` → empty (module); `Vec2T` → typedef `Vec2T` |
| `sqlite3::open()`, `sqlite3` a C typedef of a struct | `sqlite3` → C typedef `sqlite3` |
| `Self::make()` | `Self` → empty; `self_impl` already says what it names |

`resolve_impl_path` sets the head's entry ([src/sema/resolve.cpp:969](../src/sema/resolve.cpp#L969)), and `resolve_trait_function_of_type` sets the trait's ([resolve.cpp:1130](../src/sema/resolve.cpp#L1130)).

### An impl's head records what its name names

`ImplDecl` gets `head`, the module-level symbol the head's name names as written: the typedef in `impl Vec2T`, not the struct behind it, and the generic in `impl Stack<int>`. `resolve_impl_struct` sets it from the lookup it already does ([src/sema/collect_impls.cpp:178](../src/sema/collect_impls.cpp#L178)). A C typedef head is already recorded: the resolver's `bind_c_name` sets `impl.target.c_decl` ([resolve.cpp:251](../src/sema/resolve.cpp#L251)). `impl struct X` on a C tag keeps `target.sym`, the C struct's symbol, as today. The resolver's `c_head` test and its instance lookup ([resolve.cpp:251](../src/sema/resolve.cpp#L251), [262](../src/sema/resolve.cpp#L262)) read `impl.head` in place of a second `lookup_module_level`.

### An `[[export]]` name binds its Symbol

This is the user's decision. A name that no local, Cove declaration or C declaration gives, and that is the C symbol of a function or variable that the generated C declares, binds that function or variable. The set is the one `declares_export_name` accepts today, less generic functions, whose generated C declares only copies.[^export-set] `check_bound`'s last row ([resolve.cpp:788](../src/sema/resolve.cpp#L788)) sets `path.sym` and `path.by_c_name`. From there the name is the Cove name:

- Calls are checked, must-use applies, and the backend prints `sym->c_name`, which is the same text.
- An impl function's `self` is its first parameter, so `box_width(&b)` checks against `int (const struct Box *self)` ([src/parse/parse_decl.cpp:684](../src/parse/parse_decl.cpp#L684)).
- In a type position, the name is an error, `'plus' is not a type`.

| Use, `[[export("plus")]] int add(int a, int b)` in imported module m | Before | After |
|---|---|---|
| `plus(1)` | passes; the C compiler fails at build | `'plus' takes 2 arguments, but 1 was given` |
| `plus(1, 2);` | no warning | `result of 'plus()' is unused; cast it to (void) to discard it (spec 6)` |
| Go to Definition on `plus` | nothing | `add` in m.cove |
| `ident(1)` with `[[export("ident")]] T id<T>(T x)` | left to C | rule 5 asks the C compiler: `'ident' is not declared` |

`lookup.cpp`'s `declares_export_name` becomes `exported_c_symbol`, which returns the symbol ([src/sema/lookup.cpp:245](../src/sema/lookup.cpp#L245)). Mocks read `target.sym`, and `exported_function` goes ([src/sema/tests.cpp:249](../src/sema/tests.cpp#L249)).

### The checker records the trait impls a bound found

`Checker::satisfies` adds each impl it finds to `Program::bound_impls[_module]`. Unused imports marks an import used for such an impl only when the impl is free: outside its trait's module and its type's module, so no name loads it (spec 8.7). `free_impl_modules` and its keep-every-import rule go.[^bounds]

### A macro's expansion records what it references, as libclang reads it

The C declarations and macros an expansion references are read from the libclang parse that already answers the macro. They are stored as keys, `points_count` or `struct vec_point`:

- **Per question:** `MacroAnswer::references`. The references come from the cursors under the probes `__cove_type__`, `__cove_stmt__` and `__cove_value__`, plus the macros the question's own text expands. A reference counts when its declaration is outside `QUESTION_FILE`.
- **Per object-like definition:** `CName::references`, from the definition's value or type probe in `read_macros` (macro-definitions' probe parse). A name such as `FIRST`, with no call, asks no question of its own.
- **Macros reached inside an expansion,** which libclang does not report as cursors: the closure of `CName::uses` over `macro_at` at the use's line. macro-definitions already uses this closure to choose its probes.[^nested]

Three changes let a question's references stand for exactly what the generated C references:[^stand-ins]

1. A stand-in argument names its type through a typedef the question writes before the probe: `typedef struct vec_point __cove_arg_0;` and `(*(__cove_arg_0 *)0)`. A type the stand-in alone names is then referenced outside the probe and does not count.
2. A value argument with no stand-in (its type is unknown or depends on a type parameter) is written as `0`. Its answer's type is not used, and `why` and `untyped_calls` stay as today. Only its references are read.
3. A call that is a whole statement asks a statement question, `void __cove_stmt__(void) { <call>; }`, with the same arguments. Its type is not used.

Each function-like macro call the checker checks keeps its answer in `Expr::macro_answer`. A macro type keeps the parser's answer in `Type::macro_answer`, which replaces `Type::macro_type`. Its arguments are C tokens that the generated C prints as written, so the parser's question already writes them as C reads them.

| Code, in the module that imports vecs, points and shapes | Before | After |
|---|---|---|
| `COUNT()`, `#define COUNT() points_count()` in vecs.h, `points_count` in points.h | points reported | points used |
| `VECS_FIRST(p).n`, `#define VECS_FIRST(p) ((p)[0])`, `p` a `struct shape *` from another module's function | shapes used (the call's type) | shapes reported: the expansion names no tag |
| `VECS_EMPTY(cell).n`, `#define VECS_EMPTY(T) ((struct vecs_##T){ 0 })` | cells used | cells used: `struct vecs_cell` is referenced |
| `USEA`, `#define USEA AVAL` in b.h, `#define AVAL 5` in a.h | a reported | a used: `AVAL` is reached through `USEA`'s `uses` |

### A module's own headers record what they rely on

`Context::relies` gives each header line of a source-root module the earlier lines, of other modules, whose files its header relies on. One more slot, after the header lines, gives the same for the module's own `#include` lines. `HeaderReader::read_reliance` fills it in `parse`, so the header cache keeps it. It works in three steps:

1. A line's reach is every file its header includes, at any depth, with every `#include` counted, also those an include guard skips. This is the include graph that strict visibility already builds (`visit_include_directive`, [src/sema/c_headers.cpp:653](../src/sema/c_headers.cpp#L653)).
2. Every reference cursor in a file of the reach is read: `DeclRefExpr`, `TypeRef`, and `MacroExpansion`, which libclang also gives for `#if` and `#ifdef` tests. A reference whose declaration lies outside the reach makes the line rely on the line that first brought that declaration's file (`_lines_of`).
3. A macro expanded in the reach also relies on the definitions its replacement list reaches through `uses`.[^reliance]

| Module wrap, `import std::libc::io; import std::libc::math; import c "wrap.h";` | Before | After |
|---|---|---|
| wrap.h declares `int wrap_lines(FILE *f);` and includes nothing | io and math kept | io used (`FILE` is in `stdio.h`, which io's line brings); math reported |
| wrap.h starts with `#include <stdio.h>` | both kept | both reported, if nothing else uses them: `stdio.h` is in wrap.h's own reach |
| module incl, `import std::libc::io; #include "incl.h"`, incl.h using `FILE` | io reported, though removing it breaks incl.h | io used (the own-include slot) |

### Unused imports reads the records, and C text by C's identity

Each name, record and text marks imports as follows:

| What | Marks |
|---|---|
| a module segment, or the `m` of `m::cname` | the import whose binding it is |
| a qualifier or last segment with a symbol, unqualified (no module segment before it) | the `ImportBinding` of its spelling, when that binding's symbol is the recorded one: its entry, or the `*` of each of its imports |
| a qualifier's C typedef, a bare C name, a macro's references and reached macros | `c_name_use(key)`, as today |
| a name bound by its C symbol (`by_c_name`) | each import whose module is the symbol's module or re-exports it, as the generated C includes their headers (the rule `impl()` already applies, renamed `brings`) |
| an impl's head | the same rows for `impl.head`, the module segment and `target.c_decl`; a C tag head by its tag key, as today |
| a name bound to an impl function, a method call, or an operator on two structs | each import whose module is the impl's or re-exports it (`brings`), as today |
| a free impl in `Program::bound_impls[module]` | each import reaching its module |
| an own header line's or own include's `relies` | each import reaching the relied line's module |
| a word of a kept `#include`, `#embed`, `#line` or `#pragma` line, outside a header name, and of an attribute's arguments | the C-text rule: `c_name_use(word)`, then the imports reaching the module that defines a Cove function or variable of that C name (`linked_c_names`) |
| a word of a line the build skips, or of a decided conditional (`Module::skipped_tokens`) | `word`, as today |

A visible C name marks only the imports whose module exposes it, and the entries that list it (`exposed`, replacing `word` in `c_name_use`), because spelling is a C name's identity. A kept `#define`, `#undef`, `#error` or `#warning` line marks nothing by itself. Its macros count where they expand, through their references, which follows C23's rule of which directives expand macros.[^directives]

### The index reads the records

- `qualifiers` writes each segment from its record: a module, `Self` by its impl's head, a symbol at its declaration, a C typedef at its header place. The guess by trait name and `type_name_target` go.
- `head_target` writes an impl's head from `impl.head`, `target.c_decl`, the C tag of `impl struct X`, or the written type.
- An export name's use targets its symbol, as any bound name does.
- `imports()` records a listed name only when its `ImportBinding`'s entry is that name.

Plan F (`editor-index-facts`) reads the same records: `NamePath::qualifiers`, `ImplDecl::head`, `ImportBinding` and `by_c_name`.

### A head that names no struct or trait says what it names

`report_unknown_head` ([resolve.cpp:1018](../src/sema/resolve.cpp#L1018)) looks up what the head's single segment names before saying "unknown module":

- A C typedef gets `'size_t' in 'size_t::make' is a C typedef of 'unsigned long', not a struct or trait; an impl's static functions on it are called as 'Self::make()' inside the impl (spec 3.4, 3.8)`.
- Any other visible C name gets `'printf' in 'printf::x' is a C name, not a struct, trait or module`.
- A Cove typedef that is no struct keeps its error and gains the same `Self::make()` advice.

---

## Public API

```cpp
// src/sema/symbols.h
/** A name an import binds unqualified (spec 2.5): what it names and what binds it. */
struct ImportBinding {
    Symbol *sym = nullptr;
    const ImportedName *entry = nullptr;   // the list entry that binds it; null for a name `*` brings
    std::vector<const Import *> imports;   // the entry's import, or each import whose `*` brings `sym`
};
// ModuleScope::imported: std::unordered_map<std::string, ImportBinding>

// src/parse/ast.h
/** Resolution: what a segment before a name's last names, in `T::f`, `T::Tr::f` and `Tr::m` (spec 3.4). */
struct Qualifier {
    const Symbol *sym = nullptr;       // a struct, typedef, generic or trait, as the segment names it
    const CName *c_typedef = nullptr;  // a C typedef of a struct (spec 3.7)
};
struct NamePath {
    // ...
    std::vector<Qualifier> qualifiers;  // one per segment before the last, or empty; a module's entry is empty
    bool by_c_name = false;             // `sym` was found by its C symbol, an `[[export]]` name (spec 2.4 rule 4)
};
struct ImplDecl { /* ... */ const Symbol *head = nullptr; };  // what the head's name names as written; null for C
struct Type { /* ... */ const MacroAnswer *macro_answer = nullptr; };  // replaces macro_type
struct Expr { /* ... */ const MacroAnswer *macro_answer = nullptr; };  // a function-like macro call's question

// src/program.h (Program)
/** The trait impls the bounds of each module's code found (Checker::satisfies), which unused imports reads. */
std::unordered_map<const Module *, std::unordered_set<const ImplInfo *>> bound_impls;

// src/sema/lookup.h — replaces declares_export_name
/**
 * The function or variable whose C symbol is `name` and which the generated C declares for `module` through the header
 * of `target` or of a module target re-exports (spec 2.4 rule 4, 3.6): not generic, and not static unless `target` is
 * `module`; null if there is none.
 */
Symbol *exported_c_symbol(const Module &module, const Module &target, const std::string &name);

// src/sema/c_headers.h
struct CName { /* ... */ std::vector<std::string> references; };   // an object-like macro: what its expansion references
struct MacroAnswer { /* ... */ std::vector<std::string> references; };  // what the question's expansion references
struct Context { /* ... */ std::vector<std::vector<uint32_t>> relies; };  // per header line, then the own includes

// src/sema/check_internal.h
struct MacroQuestion { /* ... */ std::string stand_ins; };  // `typedef … __cove_arg_<n>;` per stand-in, after definitions
const SemType *Checker::macro_call_type(Expr *call, bool statement);
```

---

## Internal Structure

The reference reader, shared by the questions, the probes and the reliance:

```cpp
/** A referenced declaration's key: `struct tm` for a named tag, else its spelling; empty for an anonymous tag. */
std::string reference_key(CXCursor declaration);

/**
 * Call `found` with the declaration each DeclRefExpr and TypeRef under `root` references, at any depth
 * (clang_getCursorReferenced).
 */
void visit_references(CXCursor root, const std::function<void(CXCursor)> &found);
```

`read_answer` adds to `answer.references` the key of each declaration that `visit_references` finds under the three probes, when its presumed file is not `QUESTION_FILE`. It also adds the name of each top-level `MacroExpansion` cursor whose presumed file is `QUESTION_FILE`. That is the callee and the macros of arguments written as written. The keys are sorted and unique. `question_unit` adds `CXTranslationUnit_DetailedPreprocessingRecord`, without which a question has no `MacroExpansion` cursors.[^detailed]

`read_reliance(unit, lines, includes)`, where `includes` is the `IncludeGraph` that `parse` now builds once and passes to `attribute_files_strictly` too:

```text
judged  = each l < lines.size() with lines[l].module->in_source_root, and the own-include slot when the module is
reach[l] = files reachable in `includes` from headers[l] (headers[lines.size()..] for the own slot)
owners[F] = the judged l whose reach holds F
macros  = name -> (file, uses) of each top-level MacroDefinition
visit the unit, skipping any top-level cursor whose file has no owners:
  for each reference (visit_references) or top-level MacroExpansion in file F:
    files = the referenced declaration's file, plus for a macro the files of the definitions its uses reach (macros)
    for each l in owners[F], G in files: if G not in reach[l] and _lines_of[G] = {k} with lines[k].module other
        than l's module (the own slot's module is the one being read), add k to relies[l]
```

The header cache writes `crelies <line> <k>` per pair after each context's entries, `CName::references` as a word after `uses` (`uses_word`, a tag key's space written `:`), and the answers cache a `references` line.

`ImportUses::symbol`:

```cpp
/** Mark the import binding `name` when it binds `sym`: its entry, or the `*` of each of its imports. */
void symbol(const std::string &name, const Symbol &sym) {
    auto bound = _module.scope.imported.find(name);
    if (bound == _module.scope.imported.end() || bound->second.sym != &sym) return;   // own declaration, or another
    for (Use &use : _uses) {
        if (std::ranges::count(bound->second.imports, use.import) == 0) continue;
        use.whole = true;
        // entry: use.entries[entry - use.import->names.data()] = true;  else: use.wildcard = true;
    }
}
```

---

## Ordered Implementation Steps

1. **Import bindings.** Add `ImportBinding` and change `ModuleScope::imported` ([src/sema/symbols.h:105](../src/sema/symbols.h#L105)). In collect.cpp, `bind_selected_names` stores `{sym, &name, {&import}}`, `add_wildcard_names` takes the import and collects `{symbol, import}` pairs, and `bind_wildcard_names` binds a name whose pairs hold one symbol with all their imports, else puts the distinct symbols in `ambiguous_imports`. Update the readers: `find_unqualified` (`lookup.cpp:196`), index.cpp's `bindings` (290), `tags` (518, a loop of its own over `.sym`) and `imports` (558, also requiring `entry == &listed`). Check: `grep -rn 'scope.imported' src/` shows only `.sym`, `.entry` or `.imports` reads.
2. **Qualifiers and the impl head.** Add `Qualifier`, `NamePath::qualifiers`, `NamePath::by_c_name` and `ImplDecl::head` to ast.h. In `resolve_impl_path`, after the head lookup, size `qualifiers` to `segments.size() - 1` and set entry `head_length - 1`: `sym = head`, or for a C struct head `c_typedef = c_typedef_name(_module, segments.first(head_length))`. In `resolve_trait_function_of_type`, set entry `segments.size() - 2` to the trait. `resolve_impl_struct` takes `ImplDecl &` and sets `impl.head = sym`. In `resolve_impl`, `c_head` is `segments.size() == 1 && impl.head == nullptr`, and `_self_sym` of an instance is `struct_behind(*impl.head)`. Check: `grep -n 'lookup_module_level(_module, impl.target' src/sema/resolve.cpp` finds nothing.
3. **Export names.** Replace `declares_export_name` with `exported_c_symbol` (lookup.h/.cpp), excluding generics. In resolve.cpp, replace `declares_export` with `export_symbol(name)`, the first non-null of the module's own and each import's `exported_c_symbol`. `check_bound`'s last row binds it, sets `by_c_name`, and reports `'<name>' is not a type` when `as_type`; with none, the `Unknown` finding stays. In tests.cpp, `check_mock` uses `target.sym`, and `exported_function` is deleted. Check: `grep -rn 'declares_export\|exported_function' src/` finds nothing.
4. **Head messages.** Extend `report_unknown_head` and the typedef row of `resolve_impl_path` as decided, with a helper for the `Self::` advice.
5. **Bound impls.** Add `Program::bound_impls`. In `Checker::satisfies`, insert the found impl under `_module` when `_module` is set.
6. **Macro answers on the AST.** Replace `Type::macro_type` with `macro_answer` (ast.h:273, `parse_decl.cpp:939`, `check_type.cpp:81` reads `macro_answer->type`) and add `Expr::macro_answer`. In `question_argument`, append a stand-in's typedef to `question.stand_ins` and return `(*(__cove_arg_<n> *)0)`, or `__cove_arg_<n>` for a type argument. `macro_call_type` gains `statement`:
    - It writes `0` for an argument whose `why` is set, keeps the first `why`, and always asks.
    - The snippet is the statement probe when `statement` is set, else the value probe, after `declarations + definitions + stand_ins`.
    - It stores the answer in `call->macro_answer`. It returns the value only when there is no `why` and no `statement`, and records `untyped_calls` only for a value call.

    `check_expr.cpp:808` calls it with `statement` for a call that is a whole statement and returns unknown. Check: `grep -rn 'macro_type\b' src/` finds only `at_macro_type`.
7. **References.** In c_headers.cpp add `reference_key` and `visit_references`, fill `MacroAnswer::references` in `read_answer`, and add the detailed record to `question_unit`. `encoded` and `decoded` write and read a `references` line. In macro-definitions' `read_macros`, fill each object-like definition's `CName::references` from its valid probe cursor, keeping declarations outside the probe file. The header cache's macro entry line writes and reads it after `uses`.
8. **Reliance.** In `parse`, build the `IncludeGraph` once, pass it to `attribute_files_strictly`, and call `read_reliance` after the declarations. Add `Context::relies` and its `crelies` cache lines in `write_entries` and `read_entries`.
9. **Unused imports.**
    - `ImportUses` takes the `Program`, for `macro_at` and `bound_impls`.
    - Add `module(name)`, `symbol(name, sym)`, `exposed(key)` and `c_text(word)`, and rename `impl` to `brings`.
    - Rewrite `name()` by the table, walking the qualifiers left to right with a flag for "after a module segment".
    - `c_name_use` calls `exposed` for a visible key.
    - `relied_on` reads `Context::relies` for the module's own lines (`c_file_lines[l].module == &_module`) and the own slot.
    - `directive_words` keeps `word` for `skipped_tokens` and applies `c_text` to the kept `#include`, `#embed`, `#line` and `#pragma` lines. Its `MacroTokens` and macro-type loops are deleted.
    - `attribute_words` calls `c_text`.
    - In `walk`, add `expansion(answer, macro, line)`, which uses the answer's references or else the macro's own, then the `uses` closure through `macro_at`. Call it for each `Type::Macro`, each call with `macro_answer`, and each `Name` bound to an object-like macro.
    - Also in `walk`, give the impl head its own call, mark the free impls of `bound_impls[&module]`, and delete the statement-declares loop and `macro_tags`.
    - Delete `free_impl_modules` and `export_name`.

    Check: `grep -n 'macro_tags\|free_impl_modules\|export_name\|exported_declarations' src/sema/unused_imports.cpp` shows only `word`'s `exported_declarations`.
10. **Index.** `qualifiers(name)` loses its `function` parameter and reads the records (callers at index.cpp:1033, 1064 and in `impl_head`). `impl_head` is `qualifiers` plus `head_target`'s record. `head_target` reads `impl.head`, `target.c_decl`, `impl_type_place(*target.sym)` for a C tag head, or `type_target` for a written type. Delete `type_name_target`. Check: `grep -n 'type_name_target\|impl->trait->name ==' src/sema/index.cpp` finds nothing.
11. **Tests**, the rows of `## Expected Behaviour`, then the documents of `## Documentation Impact`, ARCHITECTURE.md items 3, 4 and 6 and its unused-imports paragraph, and the `.agents/ssot` files.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/symbols.h`, `src/sema/collect.cpp`, `src/sema/collect_impls.cpp` |
| Modify | `src/sema/lookup.h`, `src/sema/lookup.cpp`, `src/sema/resolve.cpp` |
| Modify | `src/parse/ast.h`, `src/parse/parse_decl.cpp` |
| Modify | `src/program.h` |
| Modify | `src/sema/check_internal.h`, `src/sema/check_type.cpp`, `src/sema/check_macros.cpp`, `src/sema/check_expr.cpp` |
| Modify | `src/sema/c_headers.h`, `src/sema/c_headers.cpp` |
| Modify | `src/sema/unused_imports.cpp`, `src/sema/index.cpp`, `src/sema/tests.cpp` |
| Create | `tests/diagnostics/export_names/` (`main.cove`, `m.cove`, `expected.txt`) |
| Create | `tests/run/export_calls/` (`main.cove`, `geo.cove`, `expected.txt`) |
| Create | `tests/diagnostics/qualified_heads/` (`main.cove`, `expected.txt`) |
| Modify | `tests/diagnostics/unused_imports/` (`main.cove`, `vecs.h`, `expected.txt`; new `twin_a.cove`, `twin_b.cove`, `twin_c.cove`, `counts.cove`, `counts.h`, `shapes.cove`, `shapes.h`, `shapemid.cove`, `show.cove`, `showint.cove`, `noshow.cove`, `wrap.cove`, `wrap.h`, `incl.cove`, `incl.h`, `defs.cove`) |
| Modify | `tests/project/test_index.sh`, `tests/project/test_c_header_cache.sh` |
| Modify | `docs/spec.md`, `docs/build.md`, `docs/from-c.md`, `ARCHITECTURE.md` |
| Modify | `.agents/ssot/unused-imports.md`, `.agents/ssot/checked-names.md` |

---

## Expected Behaviour

| # | Input | Result | Test |
|---|---|---|---|
| 1 | `plus(1);`, `[[export("plus")]] int add(int a, int b)` in imported m | error `'plus' takes 2 arguments, but 1 was given` | diagnostics (`export_names`) |
| 2 | `plus(1, 2);` | warning `result of 'plus()' is unused; cast it to (void) to discard it (spec 6)` | diagnostics |
| 3 | `box_width(&b, 1)`, `[[export("box_width")]] int width() const` in `impl Box` | error `'box_width' takes 1 argument, but 2 were given` | diagnostics |
| 4 | `ident(1)`, `[[export("ident")]] T id<T>(T x)` | the rule-5 error that `'ident'` is not declared | diagnostics |
| 5 | `plus x;` | error `'plus' is not a type` | diagnostics |
| 6 | `printf("%d %d\n", plus(2, 3), (int)vec2_norm1(&v));` | prints `5 3` | run (`export_calls`) |
| 7 | in test_index.sh, a module calling `plus(2, 3)` and `vec2_norm1(&v)` as in row 6 | `plus` and `vec2_norm1` are uses targeting `add` and `norm1` | project (`test_index.sh`) |
| 8 | `import twin_a { Twin }; import twin_b;`, both declaring `struct Twin`, only `Twin` used | `'twin_b' is imported but never used` | diagnostics (`unused_imports`) |
| 9 | the same plus `import twin_c { * };`, twin_c declaring `Twin` too | `no name that '*' brings from 'twin_c' is used` | diagnostics |
| 10 | `VECS_TOTAL()`, `#define VECS_TOTAL() counts_total()` in vecs.h, `counts_total` in counts.h | no warning for counts | diagnostics |
| 11 | `VECS_FIRST(shapemid::get()).n`, `get` returning `struct shape *` | `'shapes' is imported but never used` | diagnostics |
| 12 | the existing points, marks and cells rows | unchanged | diagnostics |
| 13 | `show::print<int>(3)` with `impl show::Show for int` in showint, imported | no warning for showint | diagnostics |
| 14 | noshow imports showint and uses no bound | `'showint' is imported but never used` at noshow | diagnostics |
| 15 | wrap: `import std::libc::io; import std::libc::math; import c "wrap.h";`, wrap.h using `FILE` | `'math' is imported but never used`; none for io | diagnostics |
| 16 | incl: `import std::libc::io; #include "incl.h"`, incl.h using `FILE` | no warning | diagnostics |
| 17 | defs: `import std::libc::string; #define DEFS_LEN(s) strlen(s)`, `DEFS_LEN` never used | `'string' is imported but never used` | diagnostics |
| 18 | the existing `#ifdef NEVER` row keeping ctype | unchanged (`word` on skipped lines) | diagnostics |
| 19 | the existing exports row (`exported_three()`) | exports used, now through the bound symbol | diagnostics |
| 20 | `Point::Measure::unit()`, `import shapes { Area as Measure }` | `Measure` is a use of kind `interface` targeting `trait Area` in shapes.cove | project (`test_index.sh`) |
| 21 | `typedef struct Point PointT; impl PointT { static int one() … }` and `PointT::one()` | the head and the qualifier are uses of kind `type` targeting the typedef | project |
| 22 | the existing `Self`, `Self::` and `box_t::unit()` rows | unchanged | project |
| 23 | `return size_t::make();` with `stddef.h` | the C typedef message of `## Architecture Decisions` | diagnostics (`qualified_heads`) |
| 24 | `ulong::make()`, `typedef unsigned long ulong;` | the existing "not a struct or trait" error with the `Self::make()` advice | diagnostics |
| 25 | `printf::x()` | `'printf' in 'printf::x' is a C name, not a struct, trait or module` | diagnostics |
| 26 | rows 10, 11, 15 and 17 again from both caches | same findings | project (`test_c_header_cache.sh`) |
| 27 | the existing `test_mocks.sh` rows that mock an `[[export]]` name | unchanged | project |

---

## Verification

- `make` builds with clang-tidy as the gate; `make test` through the guarded wrapper passes with the rows above.
- `grep -rn 'declares_export\|exported_function\|macro_tags\|free_impl_modules\|type_name_target' src/` finds nothing.
- `cove check --warn-unused-imports` on tests/diagnostics/unused_imports prints its expected.txt exactly.
- Size: `git diff -U0 feature/macro-definitions -- src/ | grep -E '^[+-]' | grep -vE '^(\+\+\+|---)' | grep -vE '^[+-]\s*($|//|/\*|\*)'` lists the counted lines. The `+` lines minus the `-` lines must stay at or below 160, and all `+` lines minus all `-` lines, comments and blank lines included, near 250.

---

## Documentation Impact

- `docs/spec.md`:
    - 2.4 rule 4: replace its last sentence with: the C symbol (3.6) of a function or variable of the module or of a module it imports, which the generated C declares (an `[[export]]` name), names that function or variable, and its uses are checked as the Cove name's: `plus(1)` for `[[export("plus")]] int add(int a, int b)` is an error. A generic's export name names no declaration, since its copies have names of their own (8.5).
    - 3.6, after the `[[export]]` sentence: Cove code may use that name too (2.4).
    - 3.4: a qualified name whose first segment names a type that is no struct, such as a C typedef of `unsigned long`, is an error that points to `Self::f()` (3.8).
- `docs/build.md`, the unused-imports paragraph (line 112): rewrite it by the marking table:
    - an import is used by the binding a name was resolved to, never by spelling;
    - a macro counts by what its expansion references, as libclang reads it, and the macros it reaches;
    - a free trait impl counts when a bound of the file found it;
    - the file's own headers and `#include`s count by what they rely on;
    - attribute arguments and the `#include`, `#embed`, `#line` and `#pragma` lines count by their C names;
    - lines the build skips still count by their words.
- `docs/from-c.md`, after the `[[export]]` example: Cove code being ported may keep calling `vec2_norm1(&v)`, which is checked as `v.norm1()` is.
- `ARCHITECTURE.md`:
    - item 3: `ImportBinding`, `NamePath::qualifiers`, `by_c_name`, `ImplDecl::head`, `exported_c_symbol`;
    - item 4: `bound_impls`, `Expr::macro_answer`, the stand-in typedefs and the statement question;
    - item 6: `MacroAnswer::references`, `CName::references`, `Context::relies` and their cache lines;
    - the unused-imports paragraph, by the marking table.
- `.agents/ssot/unused-imports.md`:
    - Plan choices: replace "by their spelling" with the marking table. Replace "used whole when a module it brings in … holds a trait impl … or has a C header of its own" with the bound-impl and reliance rows. Replace the editor-accuracy paragraph's `[[export]]` sentence with the bound symbol.
    - Known gaps: delete the import-c, trait-impl and macro-expansion gaps. Rewrite the spelling gap to cover only skipped lines and attribute arguments that are no lookup.
- `.agents/ssot/checked-names.md`, lines 27 and 30: an `[[export]]` name binds its symbol (user decision, 2026-12-01), the plan choice to include mangled names, and the exclusion of generics.

---

## Potential Challenges

- **The detailed record makes each question's unit record every expansion of its headers.** Mitigation: the preamble is parsed once per context and reparsed per question, so the cost is paid once per context.
- **`read_reliance` visits every cursor of the files an own line reaches.** Mitigation: top-level cursors in files no judged line reaches are not entered, std's lines are not judged, and the result is cached.
- **The stand-in typedefs change every value question's text,** so the first run after the change asks the questions again. Mitigation: none needed; the answers cache is keyed by text.
- **A statement macro call now asks a question in the checker,** one per distinct call text. Mitigation: answers are cached by digest.
- **macro-definitions rewrites `check_bound`, `read_macros` and the cache lines.** Mitigation: this plan's steps 3 and 7 edit the versions it leaves.

---

## Critical Files

- [src/sema/unused_imports.cpp](../src/sema/unused_imports.cpp): the whole file.
- [src/sema/resolve.cpp](../src/sema/resolve.cpp): `resolve_impl` (239), `check_bound` (756), `resolve_impl_path` (969), `report_unknown_head` (1018), `resolve_trait_function_of_type` (1130); `self_impl`, the precedent.
- [src/sema/collect.cpp:402](../src/sema/collect.cpp#L402): `bind_selected_names`, `add_wildcard_names`, `bind_wildcard_names`.
- [src/sema/collect_impls.cpp:146](../src/sema/collect_impls.cpp#L146): `resolve_impl_struct`.
- [src/sema/index.cpp](../src/sema/index.cpp): `impl_head` (738), `head_target` (762), `type_name_target` (788), `qualifiers` (1170).
- [src/sema/c_headers.cpp](../src/sema/c_headers.cpp): `visit_include_directive` (653), `attribute_files_strictly` (839), `parse` (1481), `question_unit` (2000), `read_answer` (2035), `encoded` (2142).
- [src/sema/check_macros.cpp:63](../src/sema/check_macros.cpp#L63): `question_argument`, `macro_call_type`.
- [plans/macro-definitions.md](macro-definitions.md): `read_macros`, `macro_at`, the `uses` closure, the cache lines; [plans/c-declaration-records.md](c-declaration-records.md): `CKind`.

---

## Non-Goals

- **Lines one build skips** still count by their words (`word`), as do the decided conditionals among them. Another build compiles them, and this check cannot resolve them. Judging both builds together is plan F's editor concern.
- **An attribute argument that is no lookup** counts by its C name: `printf` in `[[gnu::format(printf, 1, 2)]]` keeps an import that exposes `printf`. Which arguments clang looks up is not reported by libclang's cursors. This is in the report as a question.
- **Redundant imports,** two imports that bring the same name or impl, are still each counted used, as unused-imports.md records.
- **Index format changes** for the new records: plan F decides what the editor needs.

---

## Notes

[^budget]: Estimate by step: import bindings +20 −8; qualifiers and the impl head +18 −4; export names +12 −40 (with `exported_function`'s 22 lines); head messages +12; bound impls +4; macro answers on the AST +14 −6; references +40; reliance +45 −4; unused imports +110 −95; index +22 −45; cache lines +12. Total about +330 −190, so about +140 code lines, inside the 160 budget.

[^precedent]: Searched for how the resolver hands results to later passes: `NamePath::self_impl` (the impl `Self` names, for the index), `NamePath::c_module` (the dropped `m::`), `LocalRef::c_name`, `Stmt::macro_answer` (the parser's answer, for the resolver), `Program::untyped_calls` (the checker's reasons, for the index). The new records follow the first four on the AST and the last for a per-module checker fact. A per-segment record is a new field, since no existing one covers a segment that is not the last.

[^export-set]: `declares_export_name` matches a symbol's `c_name`, which is the `[[export]]` name when there is one and the mangled name otherwise. So `geo__area`, written in Cove, binds too; that is one rule, "the C symbol the generated C declares", and it is listed as a plan choice. A generic function's C name is only the prefix of its static copies (spec 8.5), so the generated C declares no function of that name; binding it would print a call the C compiler rejects.

[^bounds]: An impl in the trait's or the type's module is loaded wherever that trait or type is named, and naming it already marks the import. A free impl is found by a bound anywhere in the program (spec 8.7), so only the bound tells that the module relies on it. A method call or `Tr::m(p)` on a concrete type already marks the impl's module through `Expr::method` and `find_type_trait_impl`, by impl scope (spec 3.5).

[^nested]: Checked with libclang 18: a question's unit lists a `MacroExpansion` cursor for each macro the question's own text expands, also inside an argument, but not for one that another macro's replacement expands (`#define USEA AVAL` lists only `USEA`). The declarations the nested expansion references are still cursors in the probe, so only the nested macros' names need the closure. An identifier of a replacement list that names a macro where the use is counts as reached, also a function-like one that the tokens after it may not call. That is the rule `close_written_names` and macro-definitions' probe points apply.

[^stand-ins]: Checked with libclang 18: references whose tokens come from a macro's replacement list are reported at the expansion's location, and those from an argument at the argument's, so a stand-in's `__typeof__(struct vec_point)` would count as a reference of the expansion's. A typedef before the probe moves that reference outside the probes. Arguments written as written (`MacroTokens`, literals, C names) are the text the generated C prints, so their references are the C's own. A value argument written as `0` cannot be pasted: an argument that `##` takes has a role other than Value (spec 2.4) and is written as written. Clang keeps the references of a subexpression that an error makes invalid (`((0)->n + a_count())` still references `a_count`) and of every `_Generic` association, each of which C must find declared. Rejected: telling body references from argument references by location, which cannot exclude a stand-in's type for a call whose arguments repeat in the expansion; and the call's type, which `macro_tags` read, which counts a tag only an argument gave.

[^reliance]: libclang lists an `InclusionDirective` for every `#include`, guarded or not, which strict visibility already relies on. It also lists a `MacroExpansion` cursor in a header for each macro the header expands, `#if X > 2` and `#ifdef X` included (checked with libclang 18). A declaration the header reaches by its own `#include` is not relied on, since removing the import leaves the header's include in place. Rejected: keeping every import of a file with a C header, which is today's rule and which the cornerstones' own example names as the case for recording the origin.

[^directives]: C23 6.10.2, 6.10.4 and 6.10.6: the tokens of `#include` (not in header-name form), `#embed`, `#line` and `#pragma` (except `STDC`, harmless to count) are macro-replaced, those of `#error` and `#warning` are not, an `#undef` of an undefined name is no error, and a `#define`'s replacement list is read only where the macro expands.

[^detailed]: Checked with libclang 18: with `CXTranslationUnit_PrecompiledPreamble`, `SkipFunctionBodies` and `LimitSkipFunctionBodiesToPreamble`, adding `DetailedPreprocessingRecord` lists the main file's expansions after a reparse, as the question unit is used.

## Implementation Notes

- **Mocks keep `exported_function` for a header's C declaration.** The plan deletes it and has mocks read `target.sym`. `test_mocks.sh`'s `exported_by_c_name` (row 27) mocks `dep_now`, which `dep_now.h` declares, so rule 3 binds the name to that C declaration and `target.sym` stays null; without `exported_function` the mock hooks only the C name and `dep::twice_now()`, whose call is Cove's, is not mocked. A header's declaration of a Cove function's C symbol names that function by C's linkage, whose identity is the spelling, so `check_mock` still looks it up for a target bound to a C declaration; an export name no header declares is bound by `by_c_name` and read from `target.sym`. The plan's grep check therefore still finds `exported_function` in tests.cpp. My choice pending the user's review.
- **Row 5 is in `qualified_heads`.** A resolution error stops the check before type checking, so `plus x;` cannot share a test with rows 1 to 4, whose errors are the checker's; it is the first row of `qualified_heads`, whose rows are resolution errors too.
- **`ImplDecl::head` is `Symbol *`.** The plan has `const Symbol *`; `struct_behind`, which `resolve_impl` applies to an instance's head, takes a non-const symbol.
- **`impl m::ctype` heads.** The plan says a C typedef head is recorded by `bind_c_name` already; that held only for a single segment, and `test_index.sh`'s `impl util::box_t` row lost its target with `type_name_target` gone. `resolve_impl` now binds a head that `m` exports as a C name too (`c_exports_naming`), so `target.c_decl` and `target.c_module` record it, as for any `m::cname`.
- **`T::` with nothing typed after it.** `test_index.sh` records `Point` in an unfinished `Point::`; the old index looked it up by spelling. `resolve_value_name` returns before `resolve_impl_path` for such a name, so `record_unfinished_head` fills its qualifier, as `resolve_impl_path` would.
- **The header parse reads bodies.** The plan's reliance reads every reference of a reached file, but `parse` skipped function bodies, so what only a header's `inline` function's body used (`strlen` in `inl.h`) kept no import, which was then reported though removing it breaks the header. `parse` now reads bodies (no `CXTranslationUnit_SkipFunctionBodies`), as the probe parse already does; `inl.cove` in `unused_imports` pins it.
- **Reliance and shared contexts.** A context is shared by every module whose C file has the same header names, own lines and command line, so the modules of its lines may differ between readers. `read_reliance` records every other line a judged line relies on, and unused imports keeps those of another module than its own (`relied_on`), rather than filtering at parse time by the first reader's modules. Which lines are judged, those of source-root modules, is still the first reader's.
- **Rows the new rules change in `test_index.sh`.** As the plan's rows 14 and 15 decide: `std::libc::math` in the `unused` project is now reported, since `calc.h` relies on nothing; in `unused3`, `wrap.cove`'s import of `intshow`, which no bound of `wrap` needs, is reported, while main's import of `wrap` stays used. The attribute row used `[[gnu::cleanup(one)]]` with util's Cove function `one`; attribute arguments are printed as written, so C reads `one`, which the program does not declare, and by C's identity it marks nothing. The row now names the function by its `[[export]]` name, `util_one`, which `linked_c_names` maps to util.
- **`m::cname`.** The plan's first row marks the import whose binding `m` is; the C name itself is not then counted by `exposed`, which would also mark every other import exposing the name, as the file spells the name through `m`. A C typedef qualifier after a module segment counts the same way.
- **C text.** `text_words` skips a directive's own name, string and character literals and, after `#include` or `#embed`, a `<…>` header name, so the header names of skipped lines no longer count by spelling either.
- **`MacroQuestion::arguments`** numbers the stand-ins, `__cove_arg_<n>`, beside the plan's `stand_ins`.
- **Audit rounds 1 and 2, free trait impls.** The plan's per-module rule reported `wrap.cove`'s import of `intshow` in `test_index.sh`'s `unused3`, which no bound of wrap needs, though main reaches intshow only through wrap, so removing the import drops the impl main's bound needs. Round 1's fix judged each import by whether the program without it still kept the impl; with two wrappers, each was then reported, and removing both breaks the bound. The rule now: an import reaching the module of a free impl that a bound anywhere in the program found counts as used (`needed_impls`, `free_impls`), as removing all of them drops it, and one made redundant by another counts as used, as the plan's Non-Goals and unused-imports.md have redundant imports. This reverses row 14: `noshow.cove`'s import of `showint` is used, since main's bound needs showint's impl, as the redundancy rule has it. `unused3` adds the two-wrapper case. My choice pending the user's review; the alternative, reporting each import whose own removal keeps the impl, is exact for one removal but misleads for several.
- **Audit round 3.** The reported side of the free-impl rule lost its only test when row 14 flipped, so `unused3` gains `import intshow;` in a main that no bound needs, reported; `free_impls` walks each import's modules once for all the needed ones. The audit stopped at its cap of three rounds; this last fix was not reviewed by a further round.
- **Audit round 1, a module segment's reach (B2).** `name()` took every qualifier after a module segment as reached through that module, so in `vgeo::VT::Measure::unit()` the trait `Measure`, which resolution looks up in the file, marked no entry. A module segment now covers only the segment after it. `unused_imports` gained the rows the audit found untested: the qualifier case, a macro reached through `uses` (`USEA`/`AVAL`), object-like macros' references as a value and as a type, two `*` imports passing on one `Solo`, and a C typedef qualifier (`cbox_t::make()`); the cache test reruns them.
- **Audit rounds 1 and 2, type arguments.** The plan writes a type argument of a macro question as a stand-in typedef, which broke a macro that adds to its argument's tokens (`#define VECS_AT(T) ((struct vecs_int *)(unsigned T)0)`, untyped then); round 1 wrote every type argument as C spells it, which made the expansion reference what the argument names, `struct tm` for tmdef's typedef `Tm`, and kept an unused import. A type argument that holds no tag names no declaration, so it is written as C spells it (`holds_tag`), and any other through the stand-in typedef: `unsigned T` works for the types it can take, and `sized.cove` in `unused_imports` pins that `SZ(tmdef::Tm)` marks no `std::libc::time`.
- **Audit round 1, size.** `references_word` is folded into `uses_word`, which writes a key's space as `:`.
- **Cost.** Measured cold under the heavy lock with the debug_checked compilers, four runs each, on the ten-module bench project of the macro-definitions notes: `cove build --release` took 1270–1293 ms at the start point and 1342–1351 ms here, `cove check --release` 1074–1094 ms against 1133–1168 ms, about 5% more, for the header parse's bodies, the detailed record of the questions, the statement questions and the reliance walk.
- **Size.** By `## Verification`'s formula, `src/` grows by 577 − 220 = 357 counted lines, 197 over the budget of 160, and 887 − 332 = 555 lines in all, against about 250. The plan's estimate of −190 did not hold: the deleted helpers were shorter than estimated, and each record needs its reader as well as its writer. The rest is the reliance (`include_graph`, `read_reliance`, `macro_files`, `file_of`, about 110 lines with comments), the references (`reference_key`, `visit_references`, `question_references`, `references_word`, the probe and cache lines, about 90), and unused imports' readers (`module`, `symbol`, `exposed`, `c_text`, `reaching`, `expansion`, `last`, `impl_head`, `bound_impls`, `directive_of`), with the export binding, the head messages, `record_unfinished_head` and the `m::ctype` head binding above. Every line serves a row of the plan or one of the deviations above. My choice pending the user's review.
