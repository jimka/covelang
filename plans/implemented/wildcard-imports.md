# Wildcard Imports — Implementation Plan

## Overview

`import a::b { * };` makes every name that `a::b` exports usable unqualified in the importing file, as if each had been listed; `b::name` still works. Today the import pre-pass rejects `*` with `expected name in import` ([src/modules/imports.cpp:134](src/modules/imports.cpp#L134)).

The pre-pass records `*` as `Import::is_wildcard`. `bind_imports` in [src/sema/collect.cpp:432](src/sema/collect.cpp#L432) then binds, after every list, what `b::name` names for each name of `a::b` and of the modules it re-exports. It puts each one in `ModuleScope::imported`, the map that listed names already use, so the parser's type oracle, name resolution, impls, traits, `compose` and the backend need no change.[^precedent] A name that two `*` imports give different declarations for goes into a new map, `ModuleScope::ambiguous_imports`, and `lookup_module_level` in [src/sema/lookup.cpp:262](src/sema/lookup.cpp#L262) reports it where it is used. Spec 2.2 and 2.5, the tour, the rationale's Modules section, the C-patterns table of `docs/from-c.md`, CLAUDE.md and NOTES.md are updated.

**User decisions (2026-11-27):** the feature and its syntax `import a::b { * };`; the soft clash rule below, over the strict one; the plan's other choices approved as written; after the audit, that a C name another import lists hides a `*` name too, as a listed Cove name does (Implementation Notes).

**Budget: at most 115 added lines in `src/` (code, comments and blank lines), at most 70 of them code, and `src/` grows by at most 110 lines overall.** Only `src/modules/imports.h`, `src/modules/imports.cpp`, `src/sema/symbols.h`, `src/sema/collect.cpp` and `src/sema/lookup.cpp` change. The snippets below come to about 107 lines, 65 of them code.

---

## Architecture Decisions

### `*` binds what a list naming every name would bind

A `*` import binds, for each name, the declaration `b::name` names (spec 2.5), so it brings the module's own exported declarations and what it re-exports (spec 2.2), with the depth rule and re-export lists applied as for `b::name`. A `static` declaration is not brought, also in a test file.[^no-statics]

The names come from `add_wildcard_names`, a new helper in `src/sema/collect.cpp`. It walks `a::b` and every module it re-exports, transitively, and asks `exported_declarations(target, name)` ([src/sema/lookup.cpp:196](src/sema/lookup.cpp#L196)) about each name it finds there. `exported_declarations` already applies the depth search, the lists of listed re-exports and the hiding by a `static` declaration, so the walk may visit more names than the module exports; those get nothing back.[^candidate-walk]

C names need nothing: a direct importer sees every C name `a::b` makes visible unqualified already (spec 2.2, 2.4). A Cove name `*` brings hides a C name of the same name, as a listed name does.[^c-hide]

### Clashes: the file's own names win, and two `*` names clash only where used

`*` follows a softer rule than a list. After every list of the file is bound, `bind_wildcard_names` binds each name `*` brought:

- A declaration of the module hides it, without an error.
- A name any list of the file binds hides it, without an error.
- A name for which two `*` imports give the same declaration (reached through two re-exports, say) is bound once.
- A name for which two different declarations are found, from two `*` imports or from two modules `a::b` re-exports at the same depth, goes to `ModuleScope::ambiguous_imports`. Using it unqualified is an error at the use; a name never used unqualified is no error.[^clash-rule]

With `a` holding `int n; int k; int x;`, `b` holding `int n; int k;` and `c` holding `int k;`, a file with `import a { * }; import b { * }; import c { k };` and its own `int x;` sees:

| Use | Names | Why |
|---|---|---|
| `n` | error: ambiguous | `a` and `b` both give it through `*` |
| `a::n` | `a`'s `n` | a qualified name is unaffected |
| `k` | `c`'s `k` | a listed name hides what `*` brings |
| `x` | the file's own `x` | a declaration of the module hides what `*` brings |

The error reads `'n' is ambiguous: modules 'a' and 'b', which this file reaches through imports with '*', both declare it (spec 2.5)`, worded like the existing `m::name` ambiguity of [src/sema/lookup.cpp:241](src/sema/lookup.cpp#L241). The modules are named in the order the file's imports reach them.

### The type oracle reads an ambiguous name as a type when any candidate is one

In pass 2, `ModuleTypeOracle::names_type` answers true for an ambiguous `*` name when any of its declarations is a type. The body then parses as a declaration, and name resolution reports the ambiguity instead of the parser reporting a syntax error. This copies the rule `names_type` already has for an ambiguous `m::name` ([src/sema/collect.cpp:526](src/sema/collect.cpp#L526)). `names_generic_function` is left alone.[^generic-gap]

### `*` stands alone in a module import's list

`*` must be the only entry of its list: `{ *, n }` and `{ n, * }` are errors, while `{ *, }` takes a trailing comma as any list does. `*` after `import c "h"` is an error too, since a C header's list names `__` names only (spec 2.4).[^star-alone]

| Import | Result |
|---|---|
| `import geo { * };` | every name `geo::name` names, unqualified |
| `import geo as g { * };` | the same, with the module bound as `g` |
| `import lib { yes, * };` | error at `*`: `'*' must be the only name in an import list (spec 2.5)` |
| `import lib { *, yes };` | the same error |
| `import c "stdio.h" { * };` | error at `*`: `'*' cannot be listed after 'import c'; list the names starting with '__' (spec 2.4)` |

### `export import a::b { * };` is a whole re-export that also binds `*`

`export import a::b { * };` passes on everything, as `export import a::b;` does, and binds in the re-exporting file what `import a::b { * };` binds. It costs no code: `Import::passes_on` already passes every name on when the list is empty ([src/modules/imports.cpp:240](src/modules/imports.cpp#L240)), and `*` leaves `Import::names` empty.[^export-star]

---

## Implementation

`src/modules/imports.h`, the new field, directly after `names` ([src/modules/imports.h:58](src/modules/imports.h#L58)):

```cpp
    /** `import a::b { * };`: every name `b::name` names a Cove declaration by is usable unqualified (spec 2.5). */
    bool is_wildcard = false;
```

`src/modules/imports.cpp`, the new helper, placed just before `parse_alias` ([src/modules/imports.cpp:169](src/modules/imports.cpp#L169)). `peek()` is the token after `*`.

```cpp
    /** Parse `*`, the only entry of a module import's list (spec 2.5); a C header's list cannot hold it (spec 2.4). */
    void parse_wildcard(Import &import) {
        if (import.kind == ImportKind::CHeader) {
            fatal(_tok.loc, "'*' cannot be listed after 'import c'; list the names starting with '__' (spec 2.4)");
        }

        if (!import.names.empty() || !peek().is("}")) {
            fatal(_tok.loc, "'*' must be the only name in an import list (spec 2.5)");
        }

        import.is_wildcard = true;
        advance();
    }
```

The start of the loop in `parse_name_list` after the change ([src/modules/imports.cpp:133](src/modules/imports.cpp#L133)):

```cpp
        while (!_tok.is("}")) {
            if (_tok.is("*")) {
                parse_wildcard(import);

                break;
            }

            Loc loc = _tok.loc;
```

`src/sema/symbols.h`, in `ModuleScope`, directly after `imported` ([src/sema/symbols.h:102](src/sema/symbols.h#L102)). Change `imported`'s doc comment to `/** Names bound unqualified by selective imports, `*` included (spec 2.5). */`.

```cpp
    /**
     * Names that the file's `*` imports give two or more declarations for, with those declarations; using one
     * unqualified is an error (spec 2.5).
     */
    std::unordered_map<std::string, std::vector<Symbol *>> ambiguous_imports;
```

`src/sema/collect.cpp`, two new functions placed between `bind_selected_names` and `bind_imports` ([src/sema/collect.cpp:430](src/sema/collect.cpp#L430)). Add `#include <unordered_set>` after `#include <algorithm>`.

```cpp
/**
 * Add to `names` what `import target { * };` brings (spec 2.5): for each name declared in `target` or in a module it
 * re-exports, transitively, the non-static declarations `target::name` names, each once. exported_declarations applies
 * the depth rule, re-export lists and hiding by `static`, so a name it finds nothing for keeps an empty entry.
 */
void add_wildcard_names(const Module &target, std::unordered_map<std::string, std::vector<Symbol *>> &names) {
    std::vector<const Module *> pending{&target};
    std::unordered_set<const Module *> seen{&target};

    while (!pending.empty()) {
        const Module *module = pending.back();
        pending.pop_back();

        for (const auto &[name, declared] : module->scope.symbols) {
            for (Symbol *found : exported_declarations(target, name)) {
                std::vector<Symbol *> &candidates = names[name];

                if (!found->is_static && std::ranges::find(candidates, found) == candidates.end()) {
                    candidates.push_back(found);
                }
            }
        }

        for (const Import &import : module->imports.imports) {
            if (import.is_export && import.target != nullptr && seen.insert(import.target).second) {
                pending.push_back(import.target);
            }
        }
    }
}

/**
 * Bind what the file's `*` imports bring (spec 2.5), after every list: a declaration of the module or a name a list
 * binds hides one without an error, and a name two declarations give goes to `ambiguous_imports`, an error only where
 * it is used (lookup_module_level).
 */
void bind_wildcard_names(ModuleScope &scope, std::unordered_map<std::string, std::vector<Symbol *>> &names) {
    for (auto &[name, found] : names) {
        if (found.empty() || scope.find_own(name) != nullptr || scope.imported.contains(name)) {
            continue;
        }

        if (found.size() == 1) {
            scope.imported[name] = found[0];
        } else {
            scope.ambiguous_imports[name] = std::move(found);
        }
    }
}
```

`bind_imports` after the change. The new lines are the third declaration, the `if` after `bind_selected_names` and the call after the loop.

```cpp
void bind_imports(Module &module) {
    std::unordered_map<std::string, Loc> module_names;   // where each module name was bound
    std::unordered_map<std::string, Loc> imported_names; // where each selectively imported name was bound
    std::unordered_map<std::string, std::vector<Symbol *>> wildcard_names; // what `*` imports bring, by name

    for (const Import &import : module.imports.imports) {
        if (import.target == nullptr) {
            continue;
        }

        if (bind_name(module_names, import.binding, import.binding_loc)) {
            module.scope.module_bindings[import.binding] = import.target;
        }

        bind_selected_names(module, imported_names, import, *import.target);

        if (import.is_wildcard) {
            add_wildcard_names(*import.target, wildcard_names);
        }
    }

    bind_wildcard_names(module.scope, wildcard_names);
}
```

`ModuleTypeOracle::names_type`, the unqualified branch after the change ([src/sema/collect.cpp:509](src/sema/collect.cpp#L509)):

```cpp
    if (module.empty()) {
        if (const Symbol *sym = find_unqualified(scope, name_text)) {
            return sym->is_type();
        }

        // A name `*` imports make ambiguous that may be a type parses as one, so name resolution reports it (spec 2.5).
        if (auto ambiguous = scope.ambiguous_imports.find(name_text); ambiguous != scope.ambiguous_imports.end()) {
            return std::ranges::any_of(ambiguous->second, [](const Symbol *sym) { return sym->is_type(); });
        }

        return _module.c_visible.typedefs.contains(name_text);
    }
```

`src/sema/lookup.cpp`, a new helper at the end of the anonymous namespace, just before `} // namespace` ([src/sema/lookup.cpp:178](src/sema/lookup.cpp#L178)):

```cpp
/** Report a use of a name that the file's `*` imports give two declarations for (spec 2.5). */
void report_ambiguous_import(const Ident &name, const std::vector<Symbol *> &found) {
    error(name.loc, "'" + name.name + "' is ambiguous: modules '" + found[0]->module->name + "' and '" +
                        found[1]->module->name + "', which this file reaches through imports with '*', both declare "
                                                 "it (spec 2.5)");
}
```

The unqualified branch of `lookup_module_level` after the change ([src/sema/lookup.cpp:266](src/sema/lookup.cpp#L266)). Every unqualified file-scope lookup of the resolver, of impl heads and of typedef chains goes through it, and the diagnostics layer prints an error with the same place and message once, so a use several lookups reach is reported once.[^one-report]

```cpp
    if (reference.size() == 1) {
        Symbol *sym = find_unqualified(scope, first);
        auto ambiguous = scope.ambiguous_imports.find(first);

        if (sym == nullptr && ambiguous != scope.ambiguous_imports.end()) {
            report_ambiguous_import(reference[0], ambiguous->second);
        }

        return sym;
    }
```

---

## Ordered Implementation Steps

1. **`src/modules/imports.h` — record `*`.** Add `is_wildcard` from `## Implementation` after `names`, with a blank line before it. Check: `grep -n "is_wildcard" src/modules/imports.h` prints one line.
2. **`src/modules/imports.cpp` — parse `*`.**
   - Add `parse_wildcard` from `## Implementation` just before `parse_alias`.
   - At the top of the `while` loop in `parse_name_list`, before `Loc loc = _tok.loc;`, add the `if (_tok.is("*"))` block shown, followed by a blank line.
   - In the grammar comment ([src/modules/imports.cpp:21](src/modules/imports.cpp#L21)), change `[{ name [as alias] (, name [as alias])* [,] }]` to `[{ (name [as alias] (, name [as alias])* [,] | *) }]`.
   - Check: `grep -c 'is_wildcard' src/modules/imports.cpp` prints `1`.
3. **`src/sema/symbols.h` — the ambiguous names.** Add `ambiguous_imports` after `imported`, and change `imported`'s doc comment, as `## Implementation` shows. Check: `grep -n "ambiguous_imports" src/sema/symbols.h` prints one line.
4. **`src/sema/collect.cpp` — bind `*`.** Add `#include <unordered_set>`, the two functions `add_wildcard_names` and `bind_wildcard_names` before `bind_imports`, the three changes to `bind_imports`, and the `ambiguous_imports` branch of `names_type`, all from `## Implementation`. Check: `grep -n "wildcard_names\|ambiguous_imports" src/sema/collect.cpp` shows the two definitions, three uses in `bind_imports` and two lines in `names_type`.
5. **`src/sema/lookup.cpp` — report a use.** Add `report_ambiguous_import` and change `lookup_module_level` as `## Implementation` shows. Check: `grep -n "report_ambiguous_import" src/sema/lookup.cpp` prints two lines.
6. **Build.** Run `make`. It must pass the clang-tidy gate.
7. **Tests — add `tests/run/wildcard_imports/`** with the files below. Check: `build/debug_checked/cove run tests/run/wildcard_imports/main.cove --cflag -pedantic-errors --cflag -Werror` prints `expected.txt`.

   `geo.cove`:

   ```cove
   // Declarations of each kind that `import geo { * };` binds unqualified, and a module geo re-exports with `*`, which
   // passes it on whole and binds its names here (spec 2.2, 2.5).
   export import extra { * };

   struct Point { int x; int y; }

   typedef struct Point Pt;

   enum Color { RED, GREEN }

   int counter = 5;

   static int hidden = 7;

   trait Area {
       int area();
   }

   impl Point {
       static Point new(int x, int y) { return (Point){ x, y }; }
       int sum() { return self.x + self.y; }
   }

   int twice(int v) { return 2 * v + hidden - hidden; }

   int with_bonus() { return bonus + 2; }
   ```

   `extra.cove`:

   ```cove
   // Passed on by geo, so `import geo { * };` binds its names too (spec 2.2, 2.5).
   int bonus = 40;
   ```

   `left.cove`:

   ```cove
   int shared = 1;

   int only_left = 3;
   ```

   `right.cove`:

   ```cove
   int shared = 2;
   ```

   `main.cove`:

   ```cove
   // `import m { * };` makes every name m exports usable unqualified, also those it re-exports; a declaration of this
   // module and a name another import lists hide one, and `m::name` still works (spec 2.5).
   import std::io { * };
   import geo { * };
   import left { * };
   import right { shared };

   int counter = 100;

   struct Square { int s; }

   impl Area for Square {
       int area() { return self.s * self.s; }
   }

   impl Point {
       int product() { return self.x * self.y; }
   }

   struct Labelled { compose Point base; int id; }

   int main() {
       Point p = Point::new(3, 4);
       Pt *t = &p;
       printf("%d %d %d\n", p.sum(), p.product(), t->y);                     // 7 12 4: a struct, impls, a typedef
       struct Labelled l = { .x = 7, .y = 8, .id = 1 };
       enum Color c = GREEN;
       printf("%d %d %d %d\n", l.x, RED, c, twice(c));                        // 7 0 1 2: enumerators, a function
       struct Square s = { 4 };
       printf("%d %d %d %d\n", s.area(), Area::area(&s), bonus, with_bonus()); // 16 16 40 42: a trait, a re-export
       printf("%d %d\n", counter, geo::counter);                              // 100 5: this module's counter wins
       printf("%d %d %d\n", shared, left::shared, only_left);                 // 2 1 3: right's listed shared wins
       Error e = {};
       write_line(e.failed() ? "failed" : "ok");                              // ok: std::io's names and its Error
       return 0;
   }
   ```

   `expected.txt`:

   ```text
   7 12 4
   7 0 1 2
   16 16 40 42
   100 5
   2 1 3
   ok
   ```

8. **Tests — add `tests/diagnostics/wildcard_imports/`** with the files below. Check: `cd tests/diagnostics/wildcard_imports && ../../../build/debug_checked/cove emit main.cove` prints exactly `expected.txt` and fails.
   - `a.cove`: `struct Item { int v; }`, `int shared;` and `int unused;`, each followed by a blank line except the last.
   - `b.cove`: `struct Item { int w; }`, `int shared;` and `int unused;`, laid out the same way.
   - `mid.cove`: `export import p;` and `export import q;` on two lines.
   - `p.cove` and `q.cove`: `int deep;` each.
   - `main.cove`:

     ```cove
     // A name that two declarations give through '*' imports is ambiguous where it is used, and only there, also when
     // one module re-exports both (spec 2.5); a qualified name still works.
     import a { * };
     import b { * };
     import mid { * };

     int value() { return shared; }

     int size() { Item i = {}; return (int)sizeof i; }

     int depth() { return deep; }

     int fine() { return a::shared + b::shared; }
     ```

   - `expected.txt`:

     ```text
     main.cove:7:22: error: 'shared' is ambiguous: modules 'a' and 'b', which this file reaches through imports with '*', both declare it (spec 2.5)
     main.cove:9:14: error: 'Item' is ambiguous: modules 'a' and 'b', which this file reaches through imports with '*', both declare it (spec 2.5)
     main.cove:11:22: error: 'deep' is ambiguous: modules 'p' and 'q', which this file reaches through imports with '*', both declare it (spec 2.5)
     ```

9. **Tests — add two error tests.**
   - `tests/errors/wildcard_import_mixed/`: `lib.cove` holds `int yes;`; `main.cove` is `import lib { yes, * };`; `expect` is `'*' must be the only name in an import list (spec 2.5)`.
   - `tests/errors/wildcard_import_c_header/`: `main.cove` is `import c "stdio.h" { * };`; `expect` is `'*' cannot be listed after 'import c'`.
10. **`docs/spec.md` — sections 2, 2.2 and 2.5.**
    - In the example at the top of section 2, after `import io { print, Writer as W };   // selective import, Writer renamed W` ([docs/spec.md:32](docs/spec.md#L32)), add `import shapes { * };` with its comment `// every name shapes exports, unqualified, see 2.5` aligned with the others.
    - At the end of the bullet `` `export import a::b { n, k };` re-exports only the listed names. … `` ([docs/spec.md:58](docs/spec.md#L58)), append: `` `export import a::b { * };` passes on everything, as `export import a::b;` does, and binds in the re-exporting file what `import a::b { * };` binds (2.5). ``
    - After the bullet `A listed name may also be a C name or macro …` ([docs/spec.md:126](docs/spec.md#L126)), insert this bullet, then a blank line and the table from `### Clashes: the file's own names win, and two `*` names clash only where used` at column 0, as the re-export tables of 2.5 are placed:

      ```text
      - `import a::b { * };` makes usable unqualified every name for which `b::name` names a Cove declaration: the exported declarations of `a::b` and what it re-exports (2.2), as if each were listed, and `b::name` still works. `*` is the only entry of its list, and a C header's list cannot hold it (2.4). The C names `a::b` makes visible need nothing, since the file sees them unqualified already (2.4); a Cove name `*` brings hides a C name, as a listed one does. A `static` declaration is not brought, also in a test file (7.9). A declaration of the module, or a name another import lists, hides a name `*` brings, without an error. A name for which two different declarations are found through `*`, from two imports or from two modules `a::b` re-exports at the same depth, is an error where it is used unqualified, and only there; a declaration reached twice counts once. With `a` holding `int n; int k; int x;`, `b` holding `int n; int k;` and `c` holding `int k;`, a file with `import a { * }; import b { * }; import c { k };` and its own `int x;` sees:
      ```

    - At the end of the bullet `A name made usable unqualified by \`import a::b { n };\` shares the file's namespace …` ([docs/spec.md:131](docs/spec.md#L131)), append: `` Names that `*` brings follow the softer rule above. ``
    - Check: `grep -c '{ \* }' docs/spec.md` prints at least 3.
11. **`docs/tour.md` — section 2.** After the paragraph `` `as` inside the braces renames one name: … `` ([docs/tour.md:87](docs/tour.md#L87)), add the paragraph: `` `import geo { * };` makes every name geo exports usable unqualified, as if you had listed them all. Your own declarations and names another import lists win over it without complaint; if two `*` imports bring the same name, using it unqualified is an error, so write `geo::name` there. ``
12. **`docs/rationale.md` — Modules.**
    - At the end of the **Why.** paragraph ([docs/rationale.md:37](docs/rationale.md#L37)), append: `` `import m { * };` makes a module's names unqualified for a file that uses it throughout. Its names yield to the file's own declarations and listed names, and two that collide are an error only where used, so a module that adds an export does not break the files that import it with `*`. ``
    - At the end of the **Cost.** paragraph, append: `` `*` is resolved by the compiler and changes no generated C. ``
    - Add two bullets to **Not chosen.**: `` - Holding `*` to a list's rules, where every clash is an error at the import: a new export in a module would break every file that imports it with `*` and declares or imports that name, used or not. `` and `` - The later import winning, as in Python: which declaration a name reaches would depend on the order of the imports. ``
13. **`docs/from-c.md` — C-patterns table.** After the row `` | `#include "geo.h"` | `import geo;` | [Modules](rationale.md#modules) | `` ([docs/from-c.md:137](docs/from-c.md#L137)), add `` | `#include "geo.h"` and geo's names used without a prefix | `import geo { * };` | [Modules](rationale.md#modules) | ``.
14. **`CLAUDE.md` and `NOTES.md`.**
    - Add one bullet to CLAUDE.md's "Decisions already made", directly after the bullet starting "Renaming an imported name uses the brace list" ([CLAUDE.md:50](CLAUDE.md#L50)), and the same bullet to NOTES.md's "Settled" list after its bullet of that start ([NOTES.md:89](NOTES.md#L89)): `` - Wildcard imports (user decision, 2026-11-27: the feature and its syntax): `import a::b { * };` binds unqualified what `b::name` names for every name of `a::b` and its re-exports, statics excluded, as if each were listed (spec 2.5). Plan choices, not the user's and open to change (`plans/implemented/wildcard-imports.md`): a declaration of the module or a listed name hides a `*` name silently, and two `*` names clash only where used; `*` alone in its list and not after `import c`; `export import a::b { * };` a whole re-export that also binds `*`. ``
    - In CLAUDE.md's architecture item 3, after the sentence ending "`impl_in_scope`, spec 3.5)." add: `` `import m { * };` (`Import::is_wildcard`) binds, after every list, what `m::name` names for each name of m and the modules it re-exports (`add_wildcard_names`, `bind_wildcard_names` in `src/sema/collect.cpp`); a declaration of the module or a listed name hides one, and a name two declarations give goes to `ModuleScope::ambiguous_imports`, which `lookup_module_level` reports where it is used and `ModuleTypeOracle::names_type` reads as a type when any of them is one (spec 2.5). ``
    - In CLAUDE.md's known gaps, after "Importing the same module twice in one file is an error, a scaffold choice the spec does not cover.", add: `` A name that `*` imports make ambiguous, called as a generic function with type arguments (`f<int>(x)`), gets the parser's error rather than the ambiguity. ``
15. **Build and test.** Run `make` and `make test`. Check the budget: `git diff --stat main -- src/` lists only the five files of the Overview, with at most 115 insertions and at most 110 more insertions than deletions; count the code lines of the diff by hand against the cap of 70.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/modules/imports.h` |
| Modify | `src/modules/imports.cpp` |
| Modify | `src/sema/symbols.h` |
| Modify | `src/sema/collect.cpp` |
| Modify | `src/sema/lookup.cpp` |
| Create | `tests/run/wildcard_imports/geo.cove` |
| Create | `tests/run/wildcard_imports/extra.cove` |
| Create | `tests/run/wildcard_imports/left.cove` |
| Create | `tests/run/wildcard_imports/right.cove` |
| Create | `tests/run/wildcard_imports/main.cove` |
| Create | `tests/run/wildcard_imports/expected.txt` |
| Create | `tests/diagnostics/wildcard_imports/a.cove` |
| Create | `tests/diagnostics/wildcard_imports/b.cove` |
| Create | `tests/diagnostics/wildcard_imports/mid.cove` |
| Create | `tests/diagnostics/wildcard_imports/p.cove` |
| Create | `tests/diagnostics/wildcard_imports/q.cove` |
| Create | `tests/diagnostics/wildcard_imports/main.cove` |
| Create | `tests/diagnostics/wildcard_imports/expected.txt` |
| Create | `tests/errors/wildcard_import_mixed/lib.cove` |
| Create | `tests/errors/wildcard_import_mixed/main.cove` |
| Create | `tests/errors/wildcard_import_mixed/expect` |
| Create | `tests/errors/wildcard_import_c_header/main.cove` |
| Create | `tests/errors/wildcard_import_c_header/expect` |
| Modify | `docs/spec.md` |
| Modify | `docs/tour.md` |
| Modify | `docs/rationale.md` |
| Modify | `docs/from-c.md` |
| Modify | `CLAUDE.md` |
| Modify | `NOTES.md` |

---

## Expected Behaviour

Cases 1–9 are in `tests/run/wildcard_imports`, 10–12 in `tests/diagnostics/wildcard_imports`, 13–14 in `tests/errors`. Cases 15–18 are manual checks with `build/debug_checked/cove emit` in a scratch directory.

1. `import geo { * };` binds a struct (`Point p;`, `Point::new(3, 4)`, `p.sum()`), a typedef (`Pt *t`), an enum tag (`enum Color c`), enumerators (`RED`, `GREEN`), a function (`twice`) and a trait (`impl Area for Square`, `Area::area(&s)`).
2. At file scope, `impl Point { … }` extends geo's struct and `compose Point base;` composes it, with promoted designators `.x` and `.y`.
3. `bonus`, declared in `extra`, which geo re-exports, is bound in main.
4. `export import extra { * };` in geo binds `bonus` unqualified in geo (`with_bonus()` returns 42) and passes `extra` on whole.
5. main's own `int counter = 100;` hides geo's `counter` without an error; `geo::counter` is still 5.
6. `import right { shared };` hides `left`'s `shared`, which `import left { * };` also gives, without an error; `left::shared` is still 1, and `only_left` is bound.
7. `import std::io { * };`, the user's example: `printf` and `write_line` are std::io's functions, and `Error`, which std::io passes on from std::error with a list, is bound.
8. `static int hidden` in geo is not brought; geo's own body still uses it.
9. The generated C compiles with the strict flags of `tests/run.sh`.
10. `shared`, which `import a { * };` and `import b { * };` both give, is an error where it is used as a value, and `Item` where it is used as a type, each reported by name resolution at the use.
11. `deep`, which `mid` re-exports from `p` and `q` at the same depth, is an error at its use, naming `p` and `q`.
12. `unused`, which `a` and `b` both declare, is never used unqualified and is no error; `a::shared + b::shared` is no error.
13. `import lib { yes, * };` fails with `'*' must be the only name in an import list (spec 2.5)`.
14. `import c "stdio.h" { * };` fails with `'*' cannot be listed after 'import c'; list the names starting with '__' (spec 2.4)`.
15. `import lib { *, yes };` fails with the message of case 13, and `import lib { *, };` is accepted.
16. `import lib as l { * };` binds `l` as the module name and every name of `lib` unqualified.
17. `import a { * }; import b { * };` where both re-export the same module `c` that declares `z`: `z` is `c`'s `z`, with no error, since the declaration reached twice counts once.
18. `import geo { * };` in a test file `geo_test.cove` does not bind `hidden`; `geo::hidden` still works there (spec 7.9).

---

## Verification

- `make` builds with no clang-tidy errors.
- `make test` passes, including `run/wildcard_imports`, `diagnostics/wildcard_imports`, `errors/wildcard_import_mixed` and `errors/wildcard_import_c_header`, and the website build of `docs/`.
- The existing import tests still pass, since an import without `*` leaves `is_wildcard` false: `run/import_aliases`, `run/reexports`, `run/selective_reexports`, `diagnostics/import_aliases`, `diagnostics/reexport_lookup`, `errors/binding_clash`, `errors/selective_missing`.
- Cases 15–18 by hand.
- `git diff --stat main -- src/` touches only the five files named in step 15, within the budget.

---

## Documentation Impact

- `docs/spec.md`: one line in the example of section 2, one sentence in 2.2, one bullet with a table and one sentence in 2.5 (step 10). No open question of section 9 is touched.
- `docs/tour.md` section 2: one paragraph (step 11).
- `docs/rationale.md` Modules: one sentence each in Why and Cost, two Not-chosen bullets (step 12). The feature has no lowering, so no generated-C pair is added.
- `docs/from-c.md` C-patterns table: one row (step 13).
- `README.md`: no change. Its feature list does not cover import lists.
- `docs/std/`: no change. No standard library module changes.
- `CLAUDE.md` and `NOTES.md`: a decisions bullet each, an architecture sentence and a known gap in CLAUDE.md (step 14).

---

## Potential Challenges

- **A type name at file scope outside a declaration's start**, such as `int n = sizeof(Point);`, fails to parse, because pass 1 runs before imports are bound. Listed names have the same limitation, which CLAUDE.md's known gaps list ("At file scope, where pass 1 knows only the module's earlier declarations …"), so the run test keeps such uses inside function bodies.
- **A new export can change a call.** A Cove name `*` brings hides a C name of the same name, as a listed name does, so a module that adds `remove` changes what `remove(path)` calls in a file that imports it with `*` and sees C's `remove`. This follows from "as if each were listed"; the rationale and spec state it.
- **The order of the modules in the ambiguity message** follows the order in which `add_wildcard_names` adds candidates, which is the file's import order and, inside one module, its re-export order. Do not sort `found`; `expected.txt` relies on that order.

---

## Critical Files

- [src/sema/collect.cpp](src/sema/collect.cpp): `bind_selected_names` and `bind_imports`, the precedent this plan follows, and `ModuleTypeOracle::names_type`.
- [src/sema/lookup.cpp](src/sema/lookup.cpp): `exported_declarations`, whose answer `*` binds; `lookup_exported`, whose ambiguity message the new one copies; `find_unqualified` and `lookup_module_level`.
- [src/modules/imports.cpp](src/modules/imports.cpp): `parse_name_list` and `Import::passes_on`.
- [src/sema/symbols.h](src/sema/symbols.h): `ModuleScope`.
- [tests/run/import_aliases/](tests/run/import_aliases/), [tests/diagnostics/reexport_lookup/](tests/diagnostics/reexport_lookup/) and [tests/errors/binding_clash/](tests/errors/binding_clash/): the import tests whose layout the new tests follow.
- [plans/implemented/import-aliases.md](plans/implemented/import-aliases.md): the last change to the brace list.

---

## Non-Goals

- **Mixing `*` with listed names or aliases** (`{ *, n as z }`): rejected (see the decision); qualification covers the need.
- **`*` after `import c "h"`**: rejected; a C header's list makes `__` names visible one by one.
- **Statics in test files through `*`**: test files reach them as `m::name` or by listing them.
- **A warning for a `*` name hidden by the file's own declaration**: the silent rule is the point of `*`; a warning would bring back the brittleness the rule avoids.
- **The ambiguity for a generic function called with type arguments**: such a call gets the parser's error; CLAUDE.md lists it as a known gap.

---

## Notes

[^precedent]: Every stage after collection reaches an unqualified imported name through `find_unqualified` ([src/sema/lookup.cpp:186](src/sema/lookup.cpp#L186)), which reads `ModuleScope::imported`. `bind_selected_names` ([src/sema/collect.cpp:402](src/sema/collect.cpp#L402)) fills that map for lists, and the import-aliases plan relied on the same fact to add `as` without touching any later stage. `*` is a list that `bind_imports` computes, so it follows the same path. No new pattern is introduced.

[^no-statics]: `lookup_exported` lets a test file reach a static as `m::name` and marks it reached for external linkage (spec 7.9). Bringing statics through `*` in test files would mark every static of the module reached and bind names the file did not ask for. A test file can still list a static, `import geo { hidden };`, or write `geo::hidden`.

[^candidate-walk]: The walk collects names from every module that a re-export reaches, also through a re-export with a list, and lets `exported_declarations` decide what each name means. That keeps one implementation of the depth rule, of `Import::passes_on` and of hiding by `static`. A name a list does not pass on, or one only `static` declarations have, gets an empty candidate vector, which `bind_wildcard_names` skips. The cost is one depth search per name, over the small graphs of real programs.

[^c-hide]: Spec 2.4 and 2.5 say a Cove declaration hides a C name of the same name, and a listed Cove name hides one today, since `find_unqualified` finds it before the resolver falls back to C. The user asked for names "as if each had been listed", so `*` keeps that. Letting visible C names win over `*` names would take one condition in `bind_wildcard_names`, but `import std::io { * };` beside `import std::libc;` would then give C's `printf` and `remove` rather than std::io's, which is not what the import says.

[^clash-rule]: The rule is Rust's for glob imports and Java's for on-demand imports: local names and explicit imports shadow a glob silently, and two globs that give a name are an error only where it is used. Cove already decides same-depth clashes on use for `compose` (spec 5.2) and for `m::name` through re-exports (spec 2.5), and already lets a Cove declaration hide a C name without an error (spec 2.5). The stricter rule, every clash an error at the import as lists have, would make adding an export to a module a breaking change for every file that imports it with `*` and declares or imports the same name, used or not; it is about 25 lines smaller, since it needs no `ambiguous_imports`, no oracle branch and no report at the use. Go's dot imports and Python's star imports were considered: Go errors at the import as the strict rule does, and Python lets the later import win, which ties meaning to import order. The softer rule differs from a list's, where a clash with the module's own declarations is an error; that list rule stays, because a list names each binding on purpose, so a clash there is a mistake, while `*` binds names the author never wrote.

[^generic-gap]: `names_generic_function` decides whether `f<int>(x)` parses as a call with type arguments. For an ambiguous `*` name it answers false, so the call parses as comparisons and the parser reports an error at `int`. The build still fails, with a worse message, for a case that needs two `*` imports that both export a generic function of one name and an unqualified call of it. Covering it would take another branch like the one in `names_type`.

[^star-alone]: Allowing `{ *, n as z }` would need a rule for a name bound by both parts of one import, and `{ *, n }` would add nothing, since `*` already binds `n`. A file that wants one name of a module under another name, beside `*`, writes `b::n`.

[^export-star]: `*` leaves `Import::names` empty, and `Import::passes_on` returns true for every name of an `export import` with an empty list, as does the C-name folding in `src/sema/c_headers.cpp` that uses it, so the re-export is whole with no new code. Rejecting `export import a::b { * };` would take a check, and would leave no way to re-export a module whole and use its names unqualified in the same file, since a file imports a module once.

[^one-report]: `error` in [src/support/diag.cpp:56](src/support/diag.cpp#L56) drops an error whose file, offset and message match an earlier one, so the resolver's lookup and, say, `typedef_target`'s lookup of the same name at the same place print one line. A lookup that finds nothing returns null as before, so the resolver then tries a C name, which the counted error has already made moot.

---

## Implementation Notes

- **The ambiguity is reported once at every use (audit rounds 1 and 2).** The plan's footnote [^one-report] assumed that after `lookup_module_level` reports an ambiguous `*` name, its caller falls back to C. Four places do not: `lookup_trait` (`unknown trait`), `resolve_impl_struct` (`unknown struct … in impl`) and `Resolver::resolve_impl_path` (`unknown module 'Tr' in 'Tr::m'`) each added a second error at the same place, and `Resolver::resolve_type_args` added `'Box' is not generic` after `Box<int>` with an ambiguous generic struct. Invariant: a null symbol for a one-segment name means "not found" unless `ModuleScope::ambiguous_imports` holds the name, in which case `lookup_module_level` has reported it; each of the four skips its own error for such a name, `resolve_type_args` only when `path.local` is empty, since a local is found without that lookup (an empty `LocalRef` compares equal to `LocalRef{}` through a defaulted `operator==` in `src/parse/ast.h`). The other callers of `lookup_module_level` (`c_typedef_struct`, `struct_reference_type`, `impl_head_type`, `Resolver::lookup_file_scope`) add no error of their own after a null. This adds a condition in `src/sema/lookup.cpp`, `src/sema/collect_impls.cpp` and `src/sema/resolve.cpp`, beyond the plan's five files. A generic function called with type arguments (`g<int>(1)`) still gets the parser's error, the plan's Non-Goal and CLAUDE.md's known gap. `tests/diagnostics/wildcard_imports` gains `Tr::m(&s)` and `Box<int>` uses, and a new `tests/diagnostics/wildcard_import_heads` covers `impl Tr for S` and `impl Item`, since collection errors stop the build before name resolution reports the body uses of the first test.
- **`add_wildcard_names` reads `Module::reexports` (audit round 1).** The plan's snippet walked the re-exports with a work list of its own; the import pre-pass already keeps the same set, every module re-exported with or without a list, transitively, each once and never the module itself, in `Module::reexports`, which impl scope and the backend's includes read. The function now scans the target and that list, and `#include <unordered_set>` is not added. The candidates are the same, and their order still comes from `exported_declarations`.
- **A listed name, Cove or C, hides a `*` name (user decision, 2026-11-27, after the audit).** The plan's rule was "a name any list of the file binds", and a listed C name binds nothing (spec 2.5), so a Cove name `*` brought hid it: with `import cl { abs };` (C's `abs`) and `import mylib { * };` (a Cove `abs`), `abs` was mylib's. The user decided that the listed C name wins. Invariant: `bind_wildcard_names` skips a name that a declaration of the module has or that any import's list names as its binding, which covers a listed Cove name (bound in `ModuleScope::imported`) and a listed C name (bound nowhere) alike; it now takes the `Module` to read the import lists. `tests/run/wildcard_imports` lists `std::libc::stdlib { abs }` beside `left`'s Cove `abs` through `*`. Spec 2.5, the tour, the rationale, CLAUDE.md and NOTES.md say so.
- **An ambiguous `*` name has no C stand-in (audit advisory, fixed at the user's request).** An ambiguous name is in neither `ModuleScope::symbols` nor `imported`, so `c_typedef_type`'s test for a Cove name missed it, and `impl div_t` with two `*` modules declaring `div_t` attached to C's `div_t` with no error; `impl struct tm` reported the ambiguity, then attached to C's `struct tm` through `TypeTable::find_c_tag`. Invariant: a name in `ambiguous_imports` counts as a Cove name for `c_typedef_type` (as an ambiguous `m::name` does through `exported_declarations`), which every C-typedef lookup of an impl head, of `T::f` and of a typedef chain goes through, and `resolve_impl_struct` neither looks it up as a C tag nor calls it unknown. `tests/diagnostics/wildcard_import_heads` covers both heads; the `struct tm` binding came after the error, so its test pins one line rather than a change.
- **Smaller shapes than the plan's snippets.** To make room for the two items above within the budget, `lookup_module_level` reports the ambiguity inline, without the plan's `report_ambiguous_import` helper and without the `sym == nullptr` test, since `bind_wildcard_names` never puts a name both in `ambiguous_imports` and in `imported` or the module's own symbols; `ModuleScope::ambiguous_imports` has a one-line doc comment. `Module::reexports`'s doc comment and CLAUDE.md's architecture item 1 name `*` imports among its readers, and `tests/run/wildcard_imports` calls a generic function brought by `*` (`first<int>(9)`).
- **Size:** `src/` adds 114 lines and removes 9 (net 105), about 70 of them code, in nine files (the plan's five, `collect_impls.cpp`, `resolve.cpp`, `ast.h` and `program.h`), within the budget of 115 added, 70 code and 110 net.
- **Code review fixes (2026-11-27).** `/code-review` found five nits, all fixed. `{ *, }` is accepted, since every other list takes a trailing comma (the plan had rejected it). Both `*` misuses are `error`s, not `fatal`s: `parse_wildcard` takes the `*` and a comma after it and hands the rest of the list back to `parse_name_list`'s loop, which parses it as names, so the import section's other errors are reported too, as for the list's other errors. The tour's sentence on ambiguity also names a clash between two modules one `*` import re-exports, the spec's example table is indented into its list item for Python-Markdown, and the ambiguity report in `lookup_module_level` reads `ambiguous->second` directly, so it needs no local and no blank line before it. To stay within the budget (115 added, 106 net), the doc comments of `add_wildcard_names` and `bind_wildcard_names` were shortened by a line each. `tests/diagnostics/wildcard_import_lists` shows both misuses reported from one import section, and `tests/run/wildcard_imports` writes `import geo { *, };`.
