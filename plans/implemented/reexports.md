---
depends-on: [c-header-macros, c-struct-features, c-header-cache]
---

# Re-exports — Implementation Plan

## Overview

`export import a::b;` lets a module pass another module on to the modules that import it. With `export import a::b;` in module `m`, a file that does `import m;` gets everything a direct import of `a::b` gives, reached through `m`. It gets `a::b`'s exported declarations as `m::name`, it can call the functions of `a::b`'s impls, and it sees the C names of `a::b`'s headers, unqualified and as `m::name`. Re-exports chain: a module that `a::b` re-exports is passed on too. The motivating use is a later `std::io` holding `export import std::libc::io;` and `impl FILE { … }`, so that `import std::io;` gives `io::printf`, unqualified `printf` and `stdout.printf(...)`.

The work touches five places. The import pre-pass reads `export` and records the modules each module passes on ([src/modules/imports.cpp:24](src/modules/imports.cpp#L24), [src/modules/module_graph.cpp:399](src/modules/module_graph.cpp#L399)). One lookup function serves every `m::name` site ([src/sema/lookup.cpp:96](src/sema/lookup.cpp#L96)). C header names are folded into `Module::c_exported` ([src/sema/c_headers.cpp:965](src/sema/c_headers.cpp#L965)). Impl scope is widened in `impl_in_scope` ([src/sema/impls.cpp:10](src/sema/impls.cpp#L10)). An importer's `.c` includes the headers of the modules it reaches ([src/backend/emit_c.cpp:496](src/backend/emit_c.cpp#L496)). Spec 2.1, 2.2, 2.4, 2.5 and 3.5, the tour and CLAUDE.md change with it.

**Budget: 100 lines of source code (no blanks or comments), about 160 with this repo's doc comments and blank lines.** The estimate is 80 code lines: scanner 13 (the `as` check replaces the brace-list check, same size), pre-pass closure 18, C fold 10, lookup 30 net, collection and resolution 3 net, impl scope 3, backend 8, `cove deps` 1. Tests and docs are outside the budget.

---

## Architecture Decisions

### `export` is a contextual word of the import pre-pass

The scanner treats an identifier `export` directly followed by the keyword `import` as the start of an import, and sets `Import::is_export`. Anywhere else `export` stays an ordinary identifier, so C code that uses it keeps working. This is how the scanner already reads the contextual `c` of `import c "h"` ([src/modules/imports.cpp:38](src/modules/imports.cpp#L38), `peek_is_string` at line 52), which is the precedent.[^contextual]

### `export` passes a whole module: a brace list stays local, `as` and `import c` are errors

`export import a::b { n };` re-exports the whole module `a::b`. Its brace list binds the listed names unqualified in the re-exporting file only, exactly as a plain import's list does: `{ n as z }` binds `z`, and the clash rules of spec 2.5 apply. The list needs no code of its own, because `bind_selected_names` already handles every module import. `export import a::b as x;` and `export import c "h";` are errors reported by the scanner. Importers never see the re-exported module's binding name; they reach everything through the re-exporting module's own qualifier (user decisions 3 to 5).[^export-forms]

### The pre-pass stores each module's re-export closure in `Module::reexports`

`load_program` fills `Module::reexports` after the build order. It holds the modules a module re-exports, the modules those re-export, and so on, each once, never the module itself. It follows the precedent of `Import::target`, which the pre-pass also fills for later stages ([src/modules/imports.h:57](src/modules/imports.h#L57)). The C header fold, impl scope and the backend all read it, and it exists before `read_c_headers` runs.[^closure-early]

### `m::name` searches by depth, as `compose` does

`m::name` names `m`'s own declaration `name`, `static` or not, when `m` has one. Otherwise the search goes by depth: depth 1 is the modules `m` re-exports, depth 2 the modules they re-export, and so on. The shallowest depth with a match wins. Two different declarations at that depth are an error, reported where the name is used. A module reached by two paths is visited once, so one declaration reached twice counts once. A `static` declaration in a re-exported module is not exported: it contributes nothing, and that module's own re-exports are not searched for the name.

This is spec 5.2's member lookup ("shallowest wins, same-depth clashes are errors on use"), implemented level by level like `Checker::lookup_member` ([src/sema/check_type.cpp:261](src/sema/check_type.cpp#L261)).[^depth-rule] One divergence: compose treats a diamond as a clash, while a re-export diamond counts once.[^diamond]

Worked example. `mid` holds `export import a; export import b; int n;`. `a` holds `export import c; int x; int y;`. `b` holds `export import c; int x;`. `c` holds `int y; int z; static int s;`. In a file with `import mid;`:

| Use | Names | Why |
|---|---|---|
| `mid::n` | `mid`'s `n` | `mid`'s own declaration (depth 0) |
| `mid::y` | `a`'s `y` | depth 1 (`a`) beats `c`'s `y` at depth 2 |
| `mid::z` | `c`'s `z` | depth 2, reached through `a` and `b`: one declaration |
| `mid::x` | error: ambiguous | `a` and `b` both declare it at depth 1 |
| `mid::s` | error: no declaration | `c`'s `s` is `static`, so nothing is found |

### One lookup function for every `m::name` site

`exported_declarations(target, name)` in [src/sema/lookup.cpp](src/sema/lookup.cpp) returns what `target::name` can name under the depth rule. It returns nothing, one declaration, or several when the name is ambiguous. `lookup_exported(target, name, loc)` wraps it and reports the errors. Every site that today calls `target.scope.find_own(name)` for a qualified name calls one of the two instead:

| Site | Uses |
|---|---|
| `lookup_module_level`, qualified branch ([src/sema/lookup.cpp:110](src/sema/lookup.cpp#L110)) | `lookup_exported` |
| `bind_selected_names` ([src/sema/collect.cpp:361](src/sema/collect.cpp#L361)) | `lookup_exported` |
| `ModuleTypeOracle::names_type` ([src/sema/collect.cpp:469](src/sema/collect.cpp#L469)) | `exported_declarations` |
| `c_typedef_struct` ([src/sema/lookup.cpp:165](src/sema/lookup.cpp#L165)) | `exported_declarations` |
| `Resolver::c_exports_naming` ([src/sema/resolve.cpp:353](src/sema/resolve.cpp#L353)) | `exported_declarations` |

The brace list of a plain import therefore reaches re-exported names too: `import mid { z };` binds `c`'s `z`. That follows from spec 2.5's definition of a brace list ("makes `b::n` usable unqualified"), as the user decided (decision 6). Because `bind_selected_names` now reports through `lookup_exported`, its `static` message loses the words "and cannot be imported". No test expects them.

### C names: a module exports what the modules it re-exports export

After every module's own exports are read, `read_c_headers` merges into each module's `c_exported` the `c_exported` of every module in its `reexports`. The loop that builds `c_visible` from direct imports ([src/sema/c_headers.cpp:977](src/sema/c_headers.cpp#L977)) then needs no change. Neither do `m::name` for C names (`c_exports_naming`, `c_typedef_struct`, `names_type`) or the parser's typedef names. The precedent is that same `c_visible` merge.[^c-fold]

The merge first collects the re-exported names of every module into separate sets, built from the unextended exports, and only then extends each `c_exported`. Without that, the result would depend on module order, and a re-export cycle would pass on only part of its names. A Cove declaration still wins over a C name, at any depth: `m::name` falls through to C names only when `exported_declarations` finds nothing.

### Impl scope: a directly imported module also brings what it re-exports

`impl_in_scope(from, impl_module)` returns true when `impl_module` is `from`, a module `from` imports directly, or a module in the `reexports` of one of those. That one function decides scope for method calls, `T::f`, `T::Tr::f`, `Tr::m` and promoted methods, so nothing else changes.

### Backend: an importer's `.c` includes the headers of the modules it reaches

`emit_module_source` already includes the `.cove.h` of each direct import ([src/backend/emit_c.cpp:496](src/backend/emit_c.cpp#L496)). It now also includes the header of each module in a direct import's `reexports`, and writes each header once. A function, variable or impl function reached through a re-export has its prototype in its own module's header, so the importer needs that header.

Incremental builds need nothing new. The importer's `.c` names the header, so the compiler's `.d` file lists it, and a change to the re-exported module's declarations compiles the importer again ([src/backend/cc.cpp:125](src/backend/cc.cpp#L125)).[^backend-choice]

### `cove deps` prints `export import`

`print_module_graph` prints `export import a::b` for a re-export ([src/modules/module_graph.cpp:412](src/modules/module_graph.cpp#L412)). The build order is unchanged, because a re-export is also an ordinary import edge.

---

## Decisions Made by the User

The user's first two decisions came with the request: the syntax `export import a::b;`, with `export` a keyword in that position only, and the scope (everything, reached through the re-exporting module's qualifier, chaining). The user answered the remaining design questions on 2026-11-18:

1. **`m::name` when `m` and a module it re-exports both declare `name`:** `m`'s own declaration wins, a `static` one included (depth 0 of the depth rule). (Step 4.)
2. **Two re-exported modules both declare `name`:** the shallowest depth wins, two declarations at the same depth are an error where `m::name` is used, and a module reached by two paths counts once. (Step 4.)
3. **`export import a::b { n };`** is allowed. It re-exports the whole module, and the brace list binds the listed names in the re-exporting file only, with `as` inside the braces following the plain import rules (spec 2.5). (No step: existing code.)
4. **`export import a::b as x;`** is an error. (Step 1.)
5. **`export import c "h";`** is an error. (Step 1.)
6. **A plain import's brace list may reach re-exported names** (`import std::io { n };` where `n` is declared in `std::libc::io`). (Step 5.)
7. **A `static` declaration in a re-exported module** is not passed on and hides that name in the modules it re-exports. (Step 4.)

---

## Public API

```cpp
// src/modules/imports.h, struct Import
/** `export import a::b;`: importers of this file's module reach a::b through it (spec 2.2). Never set for a C header. */
bool is_export = false;

// src/program.h, struct Module
/**
 * The modules this module re-exports with `export import`, those they re-export, and so on, each once and never
 * itself (spec 2.2); set by the import pre-pass.
 */
std::vector<Module *> reexports;

// src/sema/lookup.h
/**
 * What `m::name` can name for the module `target` bound as `m` (spec 2.5): target's own declaration, static or not,
 * alone; else the non-static declarations at the shallowest depth of target's re-exports that has any, each once.
 * Empty if there is none; two or more make `m::name` ambiguous.
 */
std::vector<Symbol *> exported_declarations(const Module &target, const std::string &name);

/**
 * The one declaration `m::name` names (spec 2.5), or null after reporting at `loc` that there is none, that two
 * re-exported modules at one depth declare it, or that target's own declaration is static.
 */
Symbol *lookup_exported(const Module &target, const std::string &name, const Loc &loc);
```

---

## Implementation

`exported_declarations`, level by level like `Checker::lookup_member`:

```cpp
std::vector<Symbol *> exported_declarations(const Module &target, const std::string &name) {
    if (Symbol *own = target.scope.find_own(name)) {
        return {own};
    }

    std::vector<Symbol *> found;
    std::vector<const Module *> level{&target};
    std::unordered_set<const Module *> seen{&target};

    while (found.empty() && !level.empty()) {
        std::vector<const Module *> next;

        for (const Module *module : level) {
            for (const Import &import : module->imports.imports) {
                const Module *reexported = import.is_export ? import.target : nullptr;

                if (reexported == nullptr || !seen.insert(reexported).second) {
                    continue;
                }

                Symbol *sym = reexported->scope.find_own(name);

                if (sym == nullptr) {
                    next.push_back(reexported);   // search its own re-exports one depth further
                } else if (!sym->is_static) {
                    found.push_back(sym);
                }
            }
        }

        level = std::move(next);
    }

    return found;
}
```

`lookup_exported` reports, in this order: nothing found gives `module '<target>' has no declaration named '<name>'`, the text used today. Two or more give `'<name>' is ambiguous in module '<target>': modules '<found[0] module>' and '<found[1] module>', which it re-exports, both declare it (spec 2.5)`. One `static` declaration gives `'<name>' is static in module '<target>'`, the text used today, which can only be target's own.

The C fold in `read_c_headers`, between the loop that reads exports and the loop that builds `c_visible`:

```cpp
// A module also exports what the modules it re-exports export (spec 2.2), taken before any is extended.
std::vector<CDeclarations> passed(program.modules.size());

for (const auto &module : program.modules) {
    for (const Module *other : module->reexports) {
        merge(passed[static_cast<size_t>(module->index)], other->c_exported);
    }
}

for (const auto &module : program.modules) {
    merge(module->c_exported, passed[static_cast<size_t>(module->index)]);
    drop_macros(module->c_exported);
}
```

`drop_macros` runs again because a macro from a re-exported module hides a declaration of the same name, as it does in the generated C, where every header is included.

---

## Ordered Implementation Steps

1. **Scanner** — [src/modules/imports.h](src/modules/imports.h), [src/modules/imports.cpp](src/modules/imports.cpp).
   - Add `bool is_export = false;` to `Import`, after `kind`, with the doc comment in Public API.
   - Replace `peek_is_string()` (line 52) with `Token peek()`, which returns the token after the current one from a copy of the lexer, and use `peek().kind == TokenKind::StringLiteral` at line 38.
   - Add `bool at_export_import()`: `_tok.kind == TokenKind::Identifier && _tok.text == "export" && peek().is("import")`. `Token::is` matches only keywords and punctuators, so the identifier `export` needs the explicit kind and text check. In `scan` (line 25), loop while `_tok.is("import") || at_export_import()`.
   - In `parse_import`, after `import.loc = _tok.loc;`, set `import.is_export = !_tok.is("import");` and `advance()` past `export` when it is set; the existing `advance()` then consumes `import`. `import.loc` stays at `export`.
   - In the `is_c_header` branch of `parse_import`, before `parse_c_header(import)`, report `error(import.loc, "'export' applies only to module imports, not to 'import c' (spec 2.2)")` when `import.is_export`. Use `error`, not `fatal`, so scanning goes on.
   - In `parse_module_import`, just before `parse_alias(import.binding, import.binding_loc)` (line 82), report `error(_tok.loc, "'export import' cannot rename the module with 'as'; importers reach it through this module's name (spec 2.2)")` when `import.is_export` and `_tok` is the identifier `as`. The alias is still parsed, so scanning goes on. The `as` of names inside the braces goes through `parse_name_list`, not this call, so it stays allowed.
   - Update the grammar comment (lines 13–15): `[export] import seg (:: seg)* …`, and note that `export` takes no `as` alias and is not allowed before `import c`.
   - Check: `grep -n 'peek_is_string' src/` prints nothing.
2. **Re-export closure** — [src/program.h](src/program.h), [src/modules/module_graph.cpp](src/modules/module_graph.cpp).
   - Add `std::vector<Module *> reexports;` to `Module`, after `imports`, with the doc comment in Public API.
   - Add `void collect_reexports(Program &program)` to the anonymous namespace. For each module, walk the `export import` edges with a stack, starting from the module. Push each `import.target` that is non-null, is not the module itself and is not yet in its `reexports`, both onto the stack and into `reexports`. Call it in `load_program` right after `program.build_order = …` (line 399).
   - In `print_module_graph` (line 412), print `"    export import "` instead of `"    import "` when `import.is_export`.
3. **`exported_declarations` and `lookup_exported`** — [src/sema/lookup.h](src/sema/lookup.h), [src/sema/lookup.cpp](src/sema/lookup.cpp).
   - Declare both functions in `lookup.h` after `find_unqualified`, with the doc comments in Public API. Define them in `lookup.cpp` as shown in Implementation.
4. **Qualified lookups** — [src/sema/lookup.cpp](src/sema/lookup.cpp), [src/sema/resolve.cpp](src/sema/resolve.cpp), [src/sema/collect.cpp](src/sema/collect.cpp).
   - `lookup_module_level` (lines 110–126): after finding the binding, return `lookup_exported(*binding->second, reference[1].name, reference[1].loc)`. Delete the old missing and static checks, which moved into `lookup_exported`. Update the doc comment in `lookup.h` (lines 22–26) to say "the declaration `m::name` names through module m and its re-exports".
   - `c_typedef_struct` (line 165): replace the `cove` pointer with `bool has_cove = qualified ? !exported_declarations(*binding->second, name).empty() : find_unqualified(module.scope, name) != nullptr;` and test `!has_cove` at line 168.
   - `Resolver::c_exports_naming` (line 353): test `exported_declarations(*binding->second, name).empty()` instead of `find_own(name) == nullptr`.
   - `ModuleTypeOracle::names_type` (lines 469–473): take `std::vector<Symbol *> found = exported_declarations(*binding->second, name_text);`, then return `found.empty() ? binding->second->c_exported.typedefs.contains(name_text) : !found.front()->is_static && found.front()->is_type()`.
   - Check: `grep -n 'scope.find_own' src/sema/lookup.cpp src/sema/resolve.cpp src/sema/collect.cpp` shows only `find_unqualified`, `exported_declarations`, the `ModuleCollector` methods and `bind_selected_names`'s `own` lookup.
5. **Selective imports** — [src/sema/collect.cpp](src/sema/collect.cpp) `bind_selected_names` (lines 358–376).
   - Replace `target.scope.find_own(name.name)` with `lookup_exported(target, name.name, name.loc)`. Drop the "has no declaration" and "is static" branches; a null result just continues with the next name. Keep the clash check against `module.scope.find_own(name.binding)` and `bind_name`.
6. **C names** — [src/sema/c_headers.cpp](src/sema/c_headers.cpp) `read_c_headers` (line 961).
   - Insert the fold from Implementation between the first loop (ends at line 975) and the `c_visible` loop (line 977).
   - Update the doc comments of `Module::c_exported` ([src/program.h:39](src/program.h#L39)): "The C names its own `import c` headers bring, and those the modules it re-exports export, which importers see and `m::name` reaches (spec 2.2, 2.5)". In `read_c_headers`'s doc comment ([src/sema/c_headers.h:42](src/sema/c_headers.h#L42)), add that `c_exported` also holds what re-exported modules export.
7. **Impl scope** — [src/sema/impls.cpp](src/sema/impls.cpp) `impl_in_scope` (lines 9–14) and its doc comment ([src/sema/impls.h:79](src/sema/impls.h#L79)).
   - The lambda becomes true when `import.target != nullptr` and either `import.target == &impl_module` or `std::ranges::find(import.target->reexports, &impl_module) != import.target->reexports.end()`. Doc: "the current module, one it imports directly, or one such a module re-exports (spec 3.5)".
8. **Backend includes** — [src/backend/emit_c.cpp](src/backend/emit_c.cpp) `emit_module_source` (lines 494–500).
   - Add `std::vector<const Module *> included{&module};` after the line that includes the module's own header. For each import with a target, include the target, then each module of `import.target->reexports`, in that order, skipping any already in `included`. Write `#include "<prefix>.cove.h"` lines exactly as the existing loop does. A module without re-exports produces the same text as today.
9. **Tests** — the files in the table below, with the content in Expected Behaviour. Move `stamps` and `rebuilt` from the top of [tests/project/test_incremental.sh](tests/project/test_incremental.sh) into [tests/project/lib.sh](tests/project/lib.sh) unchanged, so `test_reexports.sh` can use them too.
10. **Docs** — as in Documentation Impact.
11. Check: `make && make test` passes; the source diff stays within the budget (`git diff --stat -- src` minus comment and blank lines, about 100 code lines).

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/modules/imports.h` |
| Modify | `src/modules/imports.cpp` |
| Modify | `src/program.h` |
| Modify | `src/modules/module_graph.cpp` |
| Modify | `src/sema/lookup.h` |
| Modify | `src/sema/lookup.cpp` |
| Modify | `src/sema/resolve.cpp` |
| Modify | `src/sema/collect.cpp` |
| Modify | `src/sema/c_headers.h` |
| Modify | `src/sema/c_headers.cpp` |
| Modify | `src/sema/impls.h` |
| Modify | `src/sema/impls.cpp` |
| Modify | `src/backend/emit_c.cpp` |
| Create | `tests/run/reexports/main.cove`, `mid.cove`, `base.cove`, `other.cove`, `deep.cove`, `expected.txt` |
| Create | `tests/deps/reexports.expected` |
| Create | `tests/diagnostics/reexport_imports/main.cove`, `lib.cove`, `expected.txt` |
| Create | `tests/diagnostics/reexport_lookup/main.cove`, `mid.cove`, `a.cove`, `b.cove`, `expected.txt` |
| Create | `tests/errors/reexport_impl_scope/main.cove`, `mid.cove`, `ext.cove`, `lib.cove`, `expect` |
| Create | `tests/project/test_reexports.sh` |
| Modify | `tests/project/lib.sh` |
| Modify | `tests/project/test_incremental.sh` |
| Modify | `docs/spec.md` |
| Modify | `docs/tour.md` |
| Modify | `CLAUDE.md` |

---

## Expected Behaviour

All cases are covered by `make test`; none needs manual checking.

**`tests/run/reexports`** reaches names through a chain (`mid` → `base` → `deep`), through two paths (`mid` → `other` → `deep`), and around a re-export cycle (`base` ↔ `deep`):

```
// deep.cove — re-exported by base and by other; re-exports base back, a cycle (spec 2.2).
export import base;
import c "ctype.h";

int deep_value = 3;
int level = 2;
struct Box { int v; }
impl Box {
    static Box of(int v) { return (Box){ v }; }
    int get() { return self.v; }
}
```

```
// base.cove
export import deep;
import c "stdio.h";

struct Pair { int a; int b; }
impl Pair { int sum() { return self.a + self.b; } }
int twice(int v) { return 2 * v; }
int shared = 1;
int level = 1;
```

```
// other.cove — a second path to deep.
export import deep;
```

```
// mid.cove — the brace list binds dbl in this file only (spec 2.2, 2.5).
export import base { twice as dbl };
export import other;

int shared = 2;    // mid's own declaration wins over base's (spec 2.5)

int quad(int v) { return dbl(dbl(v)); }

impl FILE {
    void line(const char *text) { fputs(text, self); fputc('\n', self); }
}
```

```
// main.cove — `import mid;` alone reaches what mid re-exports (spec 2.2, 2.5, 3.5).
import mid { twice as tw };

int main() {
    mid::Pair p = { 3, 4 };
    mid::Box box = mid::Box::of(5);
    printf("%d %d %d %d\n", p.sum(), box.get(), tw(4), mid::quad(1));                // 7 5 8 4
    printf("%d %d %d %d\n", mid::shared, mid::level, mid::deep_value, mid::twice(1));  // 2 1 3 2
    FILE *out = stdout;
    mid::printf("%d\n", mid::isdigit('7') != 0);                                      // 1
    out.line("done");                                                                  // done
    return 0;
}
```

`expected.txt` is `7 5 8 4`, `2 1 3 2`, `1`, `done`, one per line. Each line checks part of the feature:

| Line | Checks |
|---|---|
| `7 5 8 4` | impls of re-exported modules are in scope (`sum`, `of`, `get`); `mid::Box::of` finds `deep` at depth 2; a plain import's brace list reaches a re-exported name (`tw`); an `export import` brace list with `as` binds in the re-exporting file (`dbl` in `quad`) |
| `2 1 3 2` | own beats depth 1 (`shared`); depth 1 beats depth 2 (`level`); `deep_value` reached through two paths counts once |
| `1` | `mid::printf` and `mid::isdigit` reach C names of re-exported headers; `FILE` is a type name in `main` |
| `done` | `stdout`'s type and `mid`'s `impl FILE` work together, the motivating `std::io` pattern |

**`tests/deps/reexports.expected`**:

```
modules:
  main (tests/run/reexports/main.cove)
    import mid
  mid (tests/run/reexports/mid.cove)
    export import base
    export import other
  base (tests/run/reexports/base.cove)
    export import deep
    import c "stdio.h"
  other (tests/run/reexports/other.cove)
    export import deep
  deep (tests/run/reexports/deep.cove)
    export import base
    import c "ctype.h"
build order:
  1. base deep  (import cycle)
  2. other
  3. mid
  4. main
```

**`tests/diagnostics/reexport_imports`**: `lib.cove` is `int x = 1;`; `main.cove` is:

```
// 'export' passes on a whole module under this module's name (spec 2.2): not a C header, and not renamed.
export import c "stdio.h";
export import lib as l;

int main() { return 0; }
```

`expected.txt`:

```
main.cove:2:1: error: 'export' applies only to module imports, not to 'import c' (spec 2.2)
main.cove:3:19: error: 'export import' cannot rename the module with 'as'; importers reach it through this module's name (spec 2.2)
```

**`tests/diagnostics/reexport_lookup`**: `a.cove` is `int clash = 1;` and `static int secret = 2;`; `b.cove` is `int clash = 2;`; `mid.cove` is `export import a;` and `export import b;`; `main.cove` is:

```
// m::name through re-exports (spec 2.5): a same-depth clash, and a static declaration that is not passed on.
import mid;

int main() {
    int x = mid::clash;
    int y = mid::secret;
    return x + y;
}
```

`expected.txt`:

```
main.cove:5:18: error: 'clash' is ambiguous in module 'mid': modules 'a' and 'b', which it re-exports, both declare it (spec 2.5)
main.cove:6:18: error: module 'mid' has no declaration named 'secret'
```

**`tests/errors/reexport_impl_scope`** checks that a plain import does not pass impls on. `lib.cove` is `struct P { int x; }`. `ext.cove` is `import lib { P };` and `impl P { int twice() { return 2 * self.x; } }`. `mid.cove` is `import ext;` and `export import lib;`. `main.cove` is `import mid { P };` and `int main() { P p = { 1 }; return p.twice(); }`. `expect` is `'twice' is defined in an impl in module 'ext', which this file does not import (spec 3.5)`.

**`tests/project/test_reexports.sh`** checks that an importer is compiled again when a module it reaches only through a re-export changes:

```
source "$(dirname "$0")/lib.sh"

# main's C includes base's header because mid re-exports base, so a change to base's declarations compiles main again.
printf 'int value = 1;\n' >source/base.cove
printf 'export import base;\n' >source/mid.cove
printf 'import mid;\nimport c "stdio.h";\n\nint main() { printf("%%d\\n", mid::value); return 0; }\n' >source/main.cove
prints 1 "$COVE" run
echo 'int extra = 2;' >>source/base.cove
test "$(rebuilt "$COVE" build)" = "$(printf 'base.o\nmain.o\nmid.o')"
```

Existing behaviour that must not change: `tests/errors/c_name_not_reexported` (a plain import still passes nothing on), `tests/errors/static_access` and `tests/errors/selective_missing` (messages kept), and every other test.

---

## Verification

- `make` builds with clang-tidy clean.
- `make test` passes, including the five new tests and the moved helpers in `test_incremental.sh`.
- `grep -rn 'peek_is_string' src/` prints nothing.
- `out=$(mktemp -d); build/debug_checked/cove emit tests/run/reexports/main.cove -d "$out"; grep -c '#include "deep.cove.h"' "$out/main.c"` prints `1`: the header is included once although `deep` is reached by two paths.
- Budget: count added and removed code lines under `src/` (excluding comments and blank lines); the net should stay at or under 100.

---

## Documentation Impact

**docs/spec.md**

- Section 2's example block (lines 24–35): add `export import text::format;          // re-export, see 2.2` after the `import io { … }` line.
- 2.1 (line 41): "Only comments, blank lines and `import` statements, `export import` included, may appear in the import section."
- 2.2 (line 49): change "Imports are not transitive. The exception is C headers" to "Imports are not transitive, except through re-exports (below). C headers are a second exception", and change "import it directly, but no further" to "import it directly, or reach it through a re-export, but no further". Then add two bullets:
  - "`export import a::b;` re-exports module `a::b`. A module that imports the re-exporting module `m` gets what a direct import of `a::b` gives, reached through `m`: `a::b`'s exported declarations as `m::name` (2.5), the functions of its impls (3.5), and the C names its headers make visible, unqualified and as `m::name`. Re-exports chain: a module `a::b` re-exports is passed on too. Re-exports may form cycles, and a module reached by two paths counts once."
  - "`export` is a keyword only directly before `import`. It passes on a whole module, under the re-exporting module's name: importers reach everything through `m::`, so `export import a::b as x;` is an error, and so is `export` before `import c`. A brace list is allowed and keeps its meaning in the re-exporting file only: `export import a::b { n, k as z };` re-exports all of `a::b` and binds `n` and `z` unqualified in this file, not in its importers."
  - A short example: `shapes.cove` holding `export import shapes::circle;` and `struct Rect { … }`; then `main.cove` with `import shapes;` using `shapes::Circle c;` and `c.area()`.
- 2.4 first bullet (line 58) and the `{ __a, __b }` bullet (line 62): "the modules that import it directly" becomes "the modules that import it directly or through a re-export (2.2)".
- 2.5: after the bullet at line 93, add the depth rule as a bullet, with the five-row worked example table from Architecture Decisions: "In a module `m` that re-exports others (2.2), `m::name` names `m`'s own declaration `name`, `static` or not. Without one, it searches by depth, as member lookup does (5.2): depth 1 is the modules `m` re-exports, depth 2 the modules they re-export, and so on. The shallowest depth with a declaration wins; two different declarations there make `m::name` an error where it is used, and a module reached by two paths counts once. A `static` declaration is not passed on and hides the name in its module's own re-exports. A brace list `import m { name };` lists whatever `m::name` names."
- 2.5 C-name bullet (line 94): "that module `m`'s own `import c` headers declare or define as a macro" becomes "that module `m`'s own `import c` headers, or those of a module `m` re-exports, declare or define as a macro, when no Cove declaration is found for `m::name` (above)"; "Names that `m` sees only through its own imports are not reached" becomes "only through its plain imports".
- 3.5 Scope bullet (line 190): "the current module or is imported directly" becomes "the current module, is imported directly, or is re-exported (2.2) by a module imported directly".

**docs/tour.md**

- Line 94: "**Imports are not transitive,** unless re-exported. If `main` uses something from `util::mathx`, it imports it directly. A module can pass one on instead: with `export import util::mathx;` in `geo`, a file that imports `geo` reaches mathx's names as `geo::name`, can call its methods, and sees its C names."
- Cheat sheet (section 9): add the row `| a header that `#include`s another to pass it on | `export import geo;` |`.

**CLAUDE.md**

- Item 1: "An `export import` (spec 2.2) sets `Import::is_export`, and `load_program` fills `Module::reexports`, the modules a module passes on, transitively."
- Item 3: "`m::name` names m's own declaration, else searches m's re-exports by depth (`exported_declarations`, `lookup_exported` in `src/sema/lookup.cpp`, spec 2.5); an impl is in scope also when a directly imported module re-exports its module (`impl_in_scope`, spec 3.5)."
- Item 5: "A module's `.c` includes the headers of its direct imports and of the modules they re-export."
- Item 6: "`Module::c_exported` also holds what the modules it re-exports export, so importers see those C names and `m::name` reaches them."
- Decisions: add "Re-exports (spec 2.2, 2.5, 3.5): `export import a::b;` passes the whole module on. Importers of the re-exporting module `m` reach its declarations as `m::name`, can call its impls' functions, and see its C names unqualified and as `m::name`; re-exports chain (user decisions, 2026-11-18). `m::name` searches by depth like `compose`: m's own declaration, then its re-exports, shallowest first, a same-depth clash an error on use, a module reached twice counted once. `export` is a keyword only before `import`; `export import a::b { n };` re-exports the whole module and its list binds names in the re-exporting file only, while `as` on the module and `export import c` are errors (user decisions, 2026-11-18)."

`lib/std/README.md` and `docs/build.md` do not change; the `std::io` plan documents its own module.

---

## Potential Challenges

- **`export` is lexed as an identifier.** `Token::is` ignores identifiers, so check `kind` and `text` as `parse_import` already does for `c`.
- **Fold order.** The C fold must merge from the unextended `c_exported` of each module. Keep the two loops separate; merging in place would make a cycle's result depend on module order.
- **Top-level `static`.** `exported_declarations` returns target's own `static` declaration so `lookup_exported` keeps today's "is static" error. Only deeper levels skip statics.
- **Pass 1 has no module bindings yet.** `names_type` for `m::T` returns false in pass 1 today, because `bind_imports` runs after it; re-exports do not change that known gap.
- **Message order in `reexport_lookup`.** The ambiguity message names modules in the order `mid` imports them, because the search follows import order. Keep `found` in that order rather than sorting.

---

## Critical Files

- [src/modules/imports.cpp](src/modules/imports.cpp): the scanner and the contextual `c` precedent.
- [src/modules/module_graph.cpp](src/modules/module_graph.cpp): `load_program`, `print_module_graph`.
- [src/sema/lookup.cpp](src/sema/lookup.cpp): `lookup_module_level`, `c_typedef_struct`.
- [src/sema/check_type.cpp:261](src/sema/check_type.cpp#L261): `Checker::lookup_member`, the depth-search precedent.
- [src/sema/collect.cpp](src/sema/collect.cpp): `bind_selected_names`, `ModuleTypeOracle::names_type`.
- [src/sema/resolve.cpp:342](src/sema/resolve.cpp#L342): `c_exports_naming`, `bind_c_name`.
- [src/sema/c_headers.cpp:961](src/sema/c_headers.cpp#L961): `read_c_headers`, `merge`, `drop_macros`.
- [src/sema/impls.cpp](src/sema/impls.cpp): `impl_in_scope`.
- [src/backend/emit_c.cpp:491](src/backend/emit_c.cpp#L491): `emit_module_source`.
- [docs/spec.md](docs/spec.md) sections 2, 3.5 and 5.2.

---

## Non-Goals

- **Selective re-exports** (passing on only some names of a module) and re-exporting single declarations. `export import a { n };` passes the whole module on; its list is local (user decision 3).
- **Nested qualification** (`io::libc_io::name`), and binding a re-exported module's own name in importers. Everything is reached through the re-exporting module's qualifier.
- **Re-exported Cove names unqualified in importers.** As with a direct import, Cove names need `m::` or a brace list; only C names are unqualified.
- **Changes to header reading or `cove_types.h`.** Header contexts already cover every module imported directly or not, and a re-exported module is one of those.
- **A warning for an unused re-export.**
- **The `std::io` and `std::libc::<topic>` modules**, which other plans add.

---

## Notes

[^contextual]: Making `export` a full keyword would reject C code with an identifier named `export`, an extra difference from C23 in spec 7.1 for no gain. `import` is the only token that may follow it.

[^export-forms]: An alias on `export import` would only name the module inside the re-exporting file, since importers reach everything through that file's own module name, so the user made it an error rather than let it suggest otherwise. A brace list is useful in the re-exporting file itself (`std::io` can use a few of `std::libc::io`'s names unqualified) and reuses the plain import code unchanged. `export import c "h"` has no meaning to add: a header's names already reach direct importers, and a module whose headers should go further can be re-exported itself.

[^closure-early]: `read_c_headers` runs before parsing, because the parser needs typedef names. So the closure must come from the pre-pass, not from declaration collection. A cycle of re-exports is fine: the walk stops at modules it has already added.

[^depth-rule]: The user asked what `io::name` means when both `std::io` and the re-exported module declare it. The depth rule answers that and the two-modules case with one rule the language already has. "First match in import order" was rejected because it picks silently. An error at the re-exporting module for every shared name was rejected because two libraries that both declare a common name like `init` could then never be re-exported together. Each re-exported module answering by its own rule, recursively, was also considered: it makes `mid::y` in the worked example ambiguous (`a`'s `y` against `c`'s `y` through `b`), which is stricter than spec 5.2 for no benefit.

[^diamond]: In compose, a struct reached twice is two separate copies in memory, so its members really clash. A module reached twice is one module with one set of declarations, so `mid::z` can only mean one thing.

[^c-fold]: The other option was to change each consumer to iterate the closure: the `c_visible` loop, `c_exports_naming`, `c_typedef_struct` and `names_type`, four sites against one. C has one namespace, so a C name reached through two re-exports is the same entity, and the depth rule is not needed for C names. `CDeclarations` read in different header contexts can give one name slightly different types; `merge` keeps the first, which is the module's own.

[^backend-choice]: Including the re-exported headers from the re-exporting module's own `.cove.h` was also possible, as a C header that passes another on would. It was not chosen because the existing precedent puts every include an importer needs in the importer's `.c`. Nested module-header includes would also add include cycles between generated headers, harmless under guards but new.

---

## Implementation Notes

- **`tests/diagnostics/reexport_lookup` tests two more cases than the plan's version.** The plan gave `a.cove` as `int clash = 1;` and `static int secret = 2;` and listed no case for user decision 1's "a static one included". The test instead has `a.cove` also hold `export import c;`, with a new `c.cove` holding `int secret = 3;`, so `mid::secret` reporting no declaration pins user decision 7 (a `static` hides the name in its module's own re-exports), which the plan's files could not tell apart from a search that went deeper. It also gives `mid.cove` a `static int hid` and `b.cove` an `int hid`, so `mid::hid` reporting `'hid' is static in module 'mid'` pins decision 1. Both were added after the audit found the decisions untested; the expected messages are the ones the plan's `lookup_exported` defines.
- **`tests/diagnostics/reexport_boundary` is a test the plan does not list.** It pins what a re-export does not pass on: `mid::bn`, where the re-exported `a` only plainly imports `b`, and `mid::q`, a name `mid`'s `export import a { an as q };` binds in `mid` alone (user decision 3); both report no declaration. `tests/run/reexports/mid.cove` also declares a local named `export`, so `export` stays an ordinary name outside `export import`. Both were added after the audit's third round found these rules untested.
- **Fixes to the audit's advisories, made at the user's request, each simpler than or as large as the plan's version:**
  - **One loop for the C fold.** The plan collected the re-exported names into a separate set per module before extending any `c_exported`, against order dependence. `Module::reexports` is already transitive, so a module extended earlier brings only names the current one gets anyway: `read_c_headers` merges each re-exported module's `c_exported` in place, in one loop.
  - **`add_reexports` instead of `collect_reexports`.** The plan's walk used an explicit stack; the code recurses like `add_imported_modules` in `src/sema/c_headers.cpp`, keeping a vector rather than a set so the order is fixed. `load_program` calls it once per module.
  - **`names_type` treats an ambiguous `m::T` as a type when any of the declarations found is one**, where the plan took the first. Otherwise `(mid::Kind)0`, with a value `Kind` in `a` and a typedef in `b`, failed to parse before resolution could report the ambiguity; `tests/diagnostics/reexport_lookup` now checks it.
  - **A misplaced `export import`** gets spec 2.1's "imports must come before all declarations" from `Parser::reject_unsupported_keyword` in `src/parse/parser.cpp`, a file the plan's table does not list; `tests/errors/export_import_after_decl` checks it.
  - **`tests/project/test_reexports.sh`** reaches `base` through `mid` and through a new `other`, so its rebuilt list includes `other.o`, and checks that `main.c` includes `base.cove.h` once, the plan's manual Verification step.
  - **`tests/run/reexports`** gives `deep` a Cove `getchar`, so `mid::getchar()` checks that a Cove declaration reached through a re-export hides a C name the re-exporting module exports, at any depth (spec 2.5); the audit's fourth round found it untested.
  - The `Import::is_export` doc comment says `export` is an error for a C header, instead of "never set", which the error path did not hold to.
- **Size:** 122 code lines added and 36 removed under `src/`, comments and blank lines excluded: net 86 against the budget of 100.
- The code follows the plan otherwise. Two layout choices the plan left open: `bind_selected_names` now looks up the clashing own declaration after the null check of `lookup_exported`, and `emit_module_source` gathers each import's target and its `reexports` into one list before writing the includes not yet written.
