# Module Namespace — Implementation Plan

## Overview

Spec 2.5 puts module names, type names and selectively imported names in one namespace per file, and the compiler enforces it in three places. A bare name equal to a module name is rejected (`'time' is a module; …`), so a C function from `import c "time.h"` cannot be called when `util::time` is imported. A local or parameter with a module's name is rejected (`'io' shadows the module name 'io'`). A module-level declaration with a module's name is rejected at the import (`imported name 'io' clashes with variable 'io' …`).

The user decided that module names get a namespace of their own. A module name is looked up only directly before `::`, and a bare name never refers to a module. Before `::`, a module wins over a type or trait of the same name. This plan deletes the three checks, splits the import-binding bookkeeping in [src/sema/collect.cpp:339](src/sema/collect.cpp#L339) into one map for module names and one for selectively imported names, and drops the module test from the parser's type oracle at [src/sema/collect.cpp:458](src/sema/collect.cpp#L458). Selectively imported names still clash with the module's own declarations and with each other, as today. When `m::f` fails because module `m` lacks `f` while a struct, typedef or trait named `m` in the file has `f`, a note explains that the module hid it. Spec 2.5 and 3.4, the tour, CLAUDE.md and NOTES.md are updated.

**Budget: at most 32 added or changed lines in `src/` (code, comments and blank lines together), and a net growth of `src/` of at most 12 lines.** The deletions save about 10 lines and the note adds about 21. Only `src/sema/collect.cpp` and `src/sema/resolve.cpp` change.

---

## Architecture Decisions

### A module name is looked up only before `::`

The rule already exists for qualified names: `reference_length` ([src/sema/lookup.cpp:54](src/sema/lookup.cpp#L54)) treats the first segment as a module whenever a module is bound under that name, and the parser's `Parser::path_names_type` ([src/parse/parser.cpp:248](src/parse/parser.cpp#L248)) asks the oracle about `m :: name` as a module member without looking at local scopes. That `::` path is the precedent. The plan keeps it as it is and deletes every check that consults `ModuleScope::module_bindings` for a bare name.[^parser-already]

| Code (with the imports shown) | Meaning after this plan |
|---|---|
| `import util::time; import c "time.h";` then `time(nullptr)` | C's `time` |
| `import util::io;` then `int io = 3; io + io::answer()` | the local `io`, then module `io`'s `answer` |
| `import util::io;` then module-level `int io = 7;` | allowed; bare `io` is the variable |
| `import lib;` and `struct lib` with `static int f()` in its impl, then `lib::f()` | module `lib`'s `f` |
| same, then `typedef struct lib Lib; Lib::f()`, or `Self::f()` inside `impl lib` | the struct's static function |
| `import util::pick { pick };` then `pick()` and `pick::pick()` | both call module `pick`'s function `pick` |

### Module names and selectively imported names are bound in separate maps

`bind_imports` keeps two maps of where each binding was introduced: `module_names` and `imported_names`. `bind_name` only records a binding and rejects a second one in the same map. The clash with the module's own declarations moves into `bind_selected_names`, so it applies to selectively imported names only. Two imports that bind the same module name, and two selective imports of the same name, stay errors with the existing message.[^extends-to-as]

### No fallback, but a note when the module hid a type's function

`lib::f()` with module `lib` bound always looks in module `lib`, even when a type `lib` in the file has a static `f`. A miss reports the existing `module 'lib' has no declaration named 'f'`. The user decided to add a note to that error when the hidden name would have worked. A new `Resolver::note_hidden_by_module` adds it, using the existing `note()` diagnostic and the lookups the resolver already uses for `T::f` and `Tr::m` (`struct_behind`, `lookup_impl_function`, `find_trait_function`).[^note-scope]

| Code, with `import lib;` (module `lib` has no `f`, `g` or `m`) | Diagnostics |
|---|---|
| `struct lib` whose impl has `static int f()`; `lib::f()` | error `module 'lib' has no declaration named 'f'`, plus the note |
| same struct; `lib::g()` | the error only |
| `trait lib { void m(); }` (no struct `lib`); `lib::m(&x)` | the error, plus the note naming the trait |

### A bare name that is only a module name is left to C

The user decided this. A bare name that is only a module name, with no Cove declaration, is treated like any other unresolved name: it is assumed to come from C, and the C compiler reports it.[^no-hint]

### A module name and a selectively imported name may match

The user decided this. `import util::pick { pick };` binds the module name `pick` and the imported function `pick`, which no longer clash: `pick()` is the function and `pick::pick()` is the module's member. It follows from the separate binding maps.

---

## Implementation

`src/sema/collect.cpp`, the three binding functions after the change. The doc comments shown replace the old ones.

```cpp
/** Record a file-level binding in `bindings`, where each was introduced; binding a name twice is an error. */
bool bind_name(std::unordered_map<std::string, Loc> &bindings, const std::string &name, const Loc &loc) {
    if (auto it = bindings.find(name); it != bindings.end()) {
        error(loc, "'" + name + "' is already bound by another import in this file");
        note(it->second, "previous binding is here");

        return false;
    }

    bindings[name] = loc;

    return true;
}

/**
 * Bind the names a selective import lists (spec 2.5). They share the file's namespace with the module's own
 * declarations, so a clash with one of those is an error; module names are a namespace of their own.
 */
void bind_selected_names(Module &module, std::unordered_map<std::string, Loc> &bindings, const Import &import,
                         Module &target) {
    for (const ImportedName &name : import.names) {
        Symbol *sym = target.scope.find_own(name.name);
        Symbol *own = module.scope.find_own(name.name);

        if (sym == nullptr) {
            error(name.loc, "module '" + target.name + "' has no declaration named '" + name.name + "'");
        } else if (sym->is_static) {
            error(name.loc, "'" + name.name + "' is static in module '" + target.name + "' and cannot be imported");
        } else if (own != nullptr) {
            error(name.loc, "imported name '" + name.name + "' clashes with " + describe_symbol(*own) +
                                " declared in this module");
            note(own->loc, "declared here");
        } else if (bind_name(bindings, name.name, name.loc)) {
            module.scope.imported[name.name] = sym;
        }
    }
}

void bind_imports(Module &module) {
    std::unordered_map<std::string, Loc> module_names;   // where each module name was bound
    std::unordered_map<std::string, Loc> imported_names; // where each selectively imported name was bound

    for (const Import &import : module.imports.imports) {
        if (import.target == nullptr) {
            continue;
        }

        if (bind_name(module_names, import.binding, import.binding_loc)) {
            module.scope.module_bindings[import.binding] = import.target;
        }

        bind_selected_names(module, imported_names, import, *import.target);
    }
}
```

`src/sema/resolve.cpp`, `Resolver::lookup_file_scope` after the change:

```cpp
    /**
     * Look up a name at file scope: the module's own symbols, then selective imports, or `module::name` through a
     * module binding (spec 2.5). A bare name never refers to a module. Returns null for unknown unqualified names
     * (assumed to be from C) and after errors.
     */
    Symbol *lookup_file_scope(const NamePath &path) {
        if (!path.is_qualified()) {
            return lookup_module_level(_module, path.segments);
        }

        const std::string &first = path.segments[0].name;

        if (_scope.module_bindings.count(first) == 0) {
            error(path.loc(), "unknown module '" + first + "' in '" + path.spelling() + "'; is it imported?");

            return nullptr;
        }

        // ... unchanged from here: the `> 2` segment check and the final lookup_module_level call
    }
```

`src/sema/resolve.cpp`, the note. `resolve_value_name` reaches `lookup_file_scope` with a qualified path only for exactly `module::name`: `resolve_impl_path` handles every other qualified shape. A null result there always follows an error from `lookup_module_level`, so the note never stands alone. The call site in `Resolver::resolve_value_name` ([src/sema/resolve.cpp:338-342](src/sema/resolve.cpp#L338)) becomes:

```cpp
        Symbol *sym = lookup_file_scope(path);

        if (sym == nullptr) {
            if (path.is_qualified()) {
                note_hidden_by_module(path);
            }

            return;
        }
```

The new member function, placed after `report_not_module_level`:

```cpp
    /**
     * After `m::name` failed, add a note if a struct, typedef or trait called `m` in this file has `name`: the module
     * hides it before `::` (spec 2.5).
     */
    void note_hidden_by_module(const NamePath &path) const {
        const std::string &name = path.segments[1].name;
        Symbol *head = find_unqualified(_scope, path.segments[0].name);
        Symbol *type = head != nullptr ? struct_behind(*head) : nullptr;
        bool type_has = type != nullptr &&
                        lookup_impl_function(_impls, *type, name, _module, ImplFunctionKind::Static).any() != nullptr;
        bool trait_has = head != nullptr && head->kind == SymbolKind::Trait &&
                         find_trait_function(*head->trait_def, name) != nullptr;

        if (type_has || trait_has) {
            std::string kind = type_has ? "type" : "trait";
            note(path.loc(), "'" + head->name + "' before '::' names the module, not the " + kind + " '" + head->name +
                                 "' (spec 2.5); use 'Self::" + name + "' inside its impls, a typedef, or import the "
                                 "module with 'as'");
        }
    }
```

No include changes: `find_unqualified` and `struct_behind` come from `sema/lookup.h`, and `lookup_impl_function` and `find_trait_function` from `sema/impls.h` through `program.h`, as `resolve_type_function` already uses them. `describe_symbol` is not used, because it is private to collection (`src/sema/collect_internal.h`).

---

## Ordered Implementation Steps

1. **`src/sema/collect.cpp` — split the binding maps.** Replace `bind_name`, `bind_selected_names` and `bind_imports` ([src/sema/collect.cpp:335-391](src/sema/collect.cpp#L335)) with the code in `## Implementation`. `bind_name` loses its `Module &module` parameter and its `find_own` check. Check: `grep -n "bind_name(" src/sema/collect.cpp` shows three lines, the definition and two calls, none passing `module`.
2. **`src/sema/collect.cpp` — oracle.** In `ModuleTypeOracle::names_type` ([src/sema/collect.cpp:458](src/sema/collect.cpp#L458)) change `return scope.module_bindings.count(name_text) == 0 && _c_declarations.typedefs.contains(name_text);` to `return _c_declarations.typedefs.contains(name_text);`. The qualified branch below it stays. Check: `grep -n "module_bindings" src/sema/collect.cpp` shows only the qualified branch's `find` and the `bind_imports` assignment.
3. **`src/sema/resolve.cpp` — bare names.** In `Resolver::lookup_file_scope` ([src/sema/resolve.cpp:282-313](src/sema/resolve.cpp#L282)) delete the `binds_module` local and the `'… is a module; …'` error, and update the doc comment, as `## Implementation` shows. Check: `grep -n "is a module" src/` prints nothing.
4. **`src/sema/resolve.cpp` — locals.** In `Resolver::declare_local` ([src/sema/resolve.cpp:552-563](src/sema/resolve.cpp#L552)) delete the `module_bindings` check and its error, and shorten the doc comment to `/** Declare a block-scope name. */`. Check: `grep -n "shadows the module" src/` prints nothing; `grep -n "module_bindings" src/sema/resolve.cpp` shows only the `count` in `lookup_file_scope`.
5. **`src/sema/resolve.cpp` — the note.** Add `Resolver::note_hidden_by_module` after `report_not_module_level` and call it from `resolve_value_name`, as `## Implementation` shows. Check: `grep -n "note_hidden_by_module" src/sema/resolve.cpp` shows the definition and one call.
6. **Tests — remove and rewrite the clash tests.**
   - Delete `tests/errors/shadow_module/` (`main.cove`, `lib.cove`, `expect`).
   - Rewrite `tests/errors/binding_clash/main.cove` to `import lib { yes };` followed by `int yes;`, and its `expect` to `imported name 'yes' clashes with variable 'yes' declared in this module`. `lib.cove` (`int yes;`) stays.
   - Add `tests/diagnostics/module_hides_type/` (step 7).
   - Add `tests/errors/module_name_twice/`: `a/lib.cove` and `b/lib.cove`, each `int yes;`; `main.cove` is `import a::lib;` then `import b::lib;`; `expect` is `'lib' is already bound by another import in this file`.
7. **Tests — add `tests/diagnostics/module_hides_type/`.** `lib.cove` is `int yes;`. `main.cove`, whose lines 12 and 13 the expected columns depend on:

   ```
   // Before `::` a module wins over a type of the same name (spec 2.5). When the module lacks the name and the type
   // has it, a note says how to reach the type's function; when neither has it, there is no note.
   import lib;

   struct lib { int x; }

   impl lib {
       static int f() { return 1; }
   }

   int main() {
       int a = lib::g();
       return lib::f() + a;
   }
   ```

   `expected.txt` (the error is at the member, the note at the module name):

   ```
   main.cove:12:18: error: module 'lib' has no declaration named 'g'
   main.cove:13:17: error: module 'lib' has no declaration named 'f'
   main.cove:13:12: note: 'lib' before '::' names the module, not the type 'lib' (spec 2.5); use 'Self::f' inside its impls, a typedef, or import the module with 'as'
   ```

   Check: `make test` passes `diagnostics/module_hides_type`.
8. **Tests — add `tests/run/module_namespace/`** with the files below. Check: `build/debug_checked/cove run tests/run/module_namespace/main.cove --cflag -pedantic-errors --cflag -Werror` prints `expected.txt`.

   `util/time.cove`: `int answer() { return 1; }` · `util/io.cove`: `int answer() { return 2; }` · `lib.cove`: `int f() { return 3; }` · `counter.cove`: `int start() { return 4; }` · `util/pick.cove`: `int pick() { return 5; }`

   `counter.h`, a C header with a typedef named like the module `counter` (guards and a leading comment as in [tests/run/tag_namespace/item.h](tests/run/tag_namespace/item.h)):

   ```c
   typedef int counter;
   ```

   `main.cove`:

   ```
   // Module names have a namespace of their own (spec 2.5): a module name is looked up only before `::`, so a bare
   // name never refers to a module, and before `::` a module wins over a type of the same name.
   import c "stdio.h";
   import c "time.h";
   import c "counter.h";
   import util::time;
   import util::io;
   import util::pick { pick };
   import lib;
   import counter;

   int io = 7;

   struct lib { int x; }

   impl lib {
       static int f() { return 30; }
       int g() { return Self::f() + self.x; }
   }

   typedef struct lib Lib;

   int with_param(int io) {
       return io * 10 + io::answer();
   }

   int main() {
       time_t now = time(nullptr);
       printf("%d %d\n", now > 0, time::answer());              // 1 1: bare `time` is C's function
       printf("%d %d\n", io, io::answer());                     // 7 2: bare `io` is this module's variable
       int io = 3;
       printf("%d %d %d\n", io, io::answer(), with_param(4));   // 3 2 42: a local or parameter does not hide the module
       struct lib l = { 1 };
       printf("%d %d %d\n", lib::f(), Lib::f(), l.g());         // 3 30 31: before `::` the module wins over the struct
       counter c = (counter)6;
       printf("%d %d\n", c, counter::start());                  // 6 4: a C typedef named like a module is a type
       printf("%d %d\n", pick(), pick::pick());                 // 5 5: a module name and an imported name may match
       return 0;
   }
   ```

   `expected.txt`:

   ```
   1 1
   7 2
   3 2 42
   3 30 31
   6 4
   5 5
   ```
9. **`docs/spec.md` — section 2.5.** Replace the bullet at [docs/spec.md:85](docs/spec.md#L85) (`A module name, a type name and an unqualified imported name share one namespace per file. …`) with:

   ```
   - Module names have a namespace of their own in each file, and a module name is looked up only directly before `::`. A bare name never refers to a module, so a variable, function, parameter, local, type or C name may have the same name as a module: with `import util::io;`, `int io = 3;` is allowed and `io::answer()` still calls the module's function. Two imports that bind the same module name are an error.
   - Before `::`, a module name wins over a type or trait of the same name: with `import lib;` and a struct `lib` in the file, `lib::f()` names module `lib`'s `f`. The struct's static functions are then reached through a typedef (`typedef struct lib L;`, `L::f()`) or as `Self::f()` inside its impls.
   - A name made usable unqualified by `import a::b { n };` shares the file's namespace with the module's own declarations. A clash between it and a declaration of the module, or another unqualified imported name, is an error.
   ```
10. **`docs/spec.md` — section 3.4.** After the qualified-forms table, at the start of the paragraph at [docs/spec.md:174](docs/spec.md#L174), add the sentence: `When a module is bound as \`T\` or \`Tr\` in the file, the module wins (2.5): \`T::f\` names the module's \`f\`.`
11. **`docs/tour.md`.** After the bullet at [docs/tour.md:89](docs/tour.md#L89) add: `- **A module name only counts before \`::\`.** After \`import util::io;\` you can still have a variable, function or local called \`io\`; \`io::answer()\` always means the module.`
12. **`CLAUDE.md` and `NOTES.md`.** Add one bullet to CLAUDE.md's "Decisions already made", after the module-search bullet ([CLAUDE.md:39](CLAUDE.md#L39)), and the same bullet to NOTES.md's "Settled" list, before the const-by-default bullet ([NOTES.md:49](NOTES.md#L49)): `- Module names have a namespace of their own and are looked up only before \`::\`, where a module wins over a type or trait of the same name; a bare name never refers to a module, and one that only a module has is left to the C compiler (spec 2.5). A module name and a selectively imported name may match (`import a::b { b };`), but selectively imported names still clash with the module's own declarations.`
13. **Build and test.** Run `make` (clang-tidy gate) and `make test`. Check the budget: `git diff --stat main -- src/` shows only the two files, at most 32 insertions, and insertions minus deletions at most 12.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/collect.cpp` |
| Modify | `src/sema/resolve.cpp` |
| Delete | `tests/errors/shadow_module/main.cove` |
| Delete | `tests/errors/shadow_module/lib.cove` |
| Delete | `tests/errors/shadow_module/expect` |
| Modify | `tests/errors/binding_clash/main.cove` |
| Modify | `tests/errors/binding_clash/expect` |
| Create | `tests/diagnostics/module_hides_type/main.cove` |
| Create | `tests/diagnostics/module_hides_type/lib.cove` |
| Create | `tests/diagnostics/module_hides_type/expected.txt` |
| Create | `tests/errors/module_name_twice/main.cove` |
| Create | `tests/errors/module_name_twice/a/lib.cove` |
| Create | `tests/errors/module_name_twice/b/lib.cove` |
| Create | `tests/errors/module_name_twice/expect` |
| Create | `tests/run/module_namespace/main.cove` |
| Create | `tests/run/module_namespace/expected.txt` |
| Create | `tests/run/module_namespace/counter.h` |
| Create | `tests/run/module_namespace/counter.cove` |
| Create | `tests/run/module_namespace/lib.cove` |
| Create | `tests/run/module_namespace/util/time.cove` |
| Create | `tests/run/module_namespace/util/io.cove` |
| Create | `tests/run/module_namespace/util/pick.cove` |
| Modify | `docs/spec.md` |
| Modify | `docs/tour.md` |
| Modify | `CLAUDE.md` |
| Modify | `NOTES.md` |

---

## Expected Behaviour

Cases 1–6 are in `tests/run/module_namespace`, 7–8 in `tests/errors`, 11–12 in `tests/diagnostics/module_hides_type`. Cases 9, 10 and 13 are manual checks.

1. `import util::time; import c "time.h";` then `time(nullptr)` calls C's `time`; `time::answer()` calls the module's function.
2. `import util::io;` then a local `int io = 3;` or a parameter `int io`: bare `io` is the local or parameter, and `io::answer()` in the same scope calls the module's function.
3. `import util::io;` and a module-level `int io = 7;`: no error; bare `io` is the variable.
4. `import lib;` and `struct lib` whose impl has `static int f()`: `lib::f()` calls module `lib`'s `f`; `Lib::f()` through `typedef struct lib Lib;` and `Self::f()` inside `impl lib` call the struct's.
5. A C typedef `counter` from `import c "counter.h"` and `import counter;`: `(counter)6` parses as a cast and `counter c` declares a variable; `counter::start()` calls the module's function.
6. `import util::pick { pick };`: no error; `pick()` and `pick::pick()` both call the module's `pick`.
7. `import a::lib; import b::lib;` fails with `'lib' is already bound by another import in this file`.
8. `import lib { yes };` and a module-level `int yes;` fail with `imported name 'yes' clashes with variable 'yes' declared in this module`.
9. Manual, unchanged: `import a { n }; import b { n };` fails with `'n' is already bound by another import in this file`.
10. Manual: `import lib;` and a bare `lib` with no Cove or C declaration of that name produce no Cove error; the C compiler reports an undeclared identifier.
11. `import lib;` (no `f` in the module) and `struct lib` whose impl has `static int f()`: `lib::f()` gives `error: module 'lib' has no declaration named 'f'` at `f`, then `note: 'lib' before '::' names the module, not the type 'lib' (spec 2.5); use 'Self::f' inside its impls, a typedef, or import the module with 'as'` at `lib`.
12. Same file, `lib::g()` where neither the module nor the struct has `g`: the error only, no note.
13. Manual: `import lib;` and `trait lib { void m(); }` with no struct `lib`: `lib::m(&x)` gives the error plus the note, which says `not the trait 'lib'`.

---

## Verification

- `make` builds with no clang-tidy errors.
- `make test` passes, including `run/module_namespace`, `errors/binding_clash`, `errors/module_name_twice` and `diagnostics/module_hides_type`, with `errors/shadow_module` gone.
- `grep -rn "is a module; name\|shadows the module" src/` prints nothing.
- The three snippets from the request, compiled with `build/debug_checked/cove run`, print their results with no Cove error (cases 1–3).
- Cases 9, 10 and 13 by hand with `build/debug_checked/cove emit` in a scratch directory.
- `git diff --stat main -- src/` touches only `src/sema/collect.cpp` and `src/sema/resolve.cpp`, with at most 32 insertions and insertions minus deletions at most 12.

---

## Potential Challenges

- **`Lib::f()` through a typedef** depends on `struct_behind` following `typedef struct lib Lib;`; the existing test [tests/run/typedef_impl/main.cove](tests/run/typedef_impl/main.cove) already exercises that path, so a failure there points at the new test, not the lookup.
- **Modules named like C headers** (`util::time`): the generated header is `util__time.cove.h` ([src/backend/emit_c.cpp:24](src/backend/emit_c.cpp#L24)), so it cannot shadow `<time.h>`; no change is needed.

---

## Critical Files

- [src/sema/collect.cpp](src/sema/collect.cpp): `bind_name`, `bind_selected_names`, `bind_imports`, `ModuleTypeOracle::names_type`.
- [src/sema/resolve.cpp](src/sema/resolve.cpp): `lookup_file_scope`, `declare_local`, `resolve_value_name`, and `resolve_type_function` (the precedent for the note's `lookup_impl_function` call); `resolve_impl_path` is unchanged and already prefers the module before `::`.
- [src/sema/lookup.cpp](src/sema/lookup.cpp): `reference_length`, the existing module-first rule for qualified names that this plan relies on.
- [src/parse/parser.cpp](src/parse/parser.cpp): `Parser::path_names_type`, unchanged.
- [docs/spec.md](docs/spec.md) sections 2.5 and 3.4.
- [tests/run/tag_namespace/](tests/run/tag_namespace/): the precedent for a test with its own C header.

---

## Non-Goals

- **Renaming in selective imports** (`import a::b { n1, n2 as z };`): a separate plan that builds on this one.
- **Reaching a file's own type through `::` when a module has the same name**, other than through a typedef or `Self`: no new syntax; decision 2 accepts this.
- **A Cove message for a bare module name that nothing declares**: the user decided to leave it to the C compiler.

---

## Notes

[^parser-already]: Nothing in the parser changes. `Parser::path_names_type` sends a three-token path `m :: name` straight to the oracle as a module member and consults the local scopes only for a one-token name, so `int io = 3;` followed by `io::answer()` already parses as a call. In the resolver, `resolve_value_name` checks locals only for unqualified names, and `resolve_impl_path` calls `reference_length`, which returns 2 when the first segment is a bound module, so `lib::f` already resolved to the module before this plan. The oracle's unqualified branch is the one parser-facing change: it used to answer "not a type" for a C typedef that shares a module's name, which made `(counter)6` a syntax error.

[^note-scope]: The note checks only what the hidden name would have meant: a static function for a struct or a typedef of one (`lookup_impl_function` with `ImplFunctionKind::Static`, the same lookup as `T::f`), and any function the trait declares for a trait (`Tr::m` or `Tr::f`). It looks only at file-scope names (`find_unqualified`), because block-scope structs cannot have impls. It is not attached to type positions such as `lib::T x;`, because a type has no members reachable through `::` there.

[^extends-to-as]: Checking the clash with the module's own declarations in `bind_selected_names`, by the name being bound, keeps the follow-up `as` plan small: it only has to bind `z` instead of `n2` in `bind_selected_names`, and both the own-declaration check and the `imported_names` duplicate check then apply to the alias.

[^no-hint]: Keeping the old `'x' is a module` error for a bare name that resolves to nothing was rejected. The frontend does not see every C name: a `#define` in the Cove file itself passes through uninterpreted, and names from headers reached only through `#include` are unknown (CLAUDE.md, known gaps). The error would fire on valid code such as a local macro named like a module. The user chose to leave such a name to the C compiler.

---

## Implementation Notes

- **The trait note names only a trait method, and suggests only `as`.** The plan's note had one text for types and traits, and counted any function a trait declares (`[^note-scope]`). The audit found that for a trait two of its three suggestions fail: inside `impl lib for X`, `Self::m` names `X`, and a trait cannot be typedef'd. A static trait function is also no help, because `Tr::s` is itself an error (`resolve_trait_method_path`). `note_hidden_by_module` now notes a trait only when the function has `self`, and then says only `import the module with 'as'`; the text for a type is the plan's. The trait case, a method and a static function, moved from the manual case 13 into `tests/diagnostics/module_hides_type`.
- **Budget: over on both counts, by blank lines and the audit fix.** The plan allows at most 32 added or changed lines in `src/` and a net growth of at most 12. `git diff --stat` gives 50 insertions and 37 deletions in the two planned files, a net growth of 13. The estimate of 32 left out the lines the plan's own code changes without growing the file: the rewritten doc comments of `bind_name`, `bind_selected_names` and `lookup_file_scope`, the moved `first` declaration, the clash check moved from `bind_name` into `bind_selected_names` (5 lines out, 6 in), and the renamed calls and maps in `bind_imports`. The one line of net growth over budget is the blank line the code conventions require before the note's multi-line `note(...)` call, which the plan's code lacked, kept when the trait fix split the message into a `kind` and a `hint`.
