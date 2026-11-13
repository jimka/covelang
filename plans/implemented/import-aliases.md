---
depends-on: [module-namespace]
---

# Import Aliases — Implementation Plan

## Overview

`import a::b { n1, n2 };` makes the listed names usable unqualified (spec 2.5). This plan adds renaming inside the braces: `import a::b { n1, n2 as z };` makes `b::n2` usable as `z`. The brace list is the only renaming syntax; there is no `from … import … as …` form.

An alias is bound exactly like a listed name, under the new name. The import pre-pass in [src/modules/imports.cpp:94](src/modules/imports.cpp#L94) reads `as z` after a listed name, and `bind_selected_names` in `src/sema/collect.cpp` binds `z` instead of `n2`. Every later stage already looks names up through the `Symbol` that `ModuleScope::imported` maps a name to, so the parser's type oracle, name resolution, impls, traits, `compose` and the C printer need no change. Spec 2.5, the tour, CLAUDE.md and NOTES.md are updated.

This plan runs after [plans/module-namespace.md](plans/module-namespace.md), which moves the clash check with the module's own declarations into `bind_selected_names` and gives selectively imported names their own binding map.

**Budget: at most 30 added or changed lines in `src/` (code and comments together), at most 20 of them code, and `src/` grows by at most 15 lines overall.** Only `src/modules/imports.h`, `src/modules/imports.cpp` and `src/sema/collect.cpp` change.

---

## Architecture Decisions

### An alias is a listed name bound under another name

`ImportedName` gains `binding` and `binding_loc`: the name a listed name is bound as, and where that name is written. Without `as` they equal `name` and `loc`. This copies how `Import::binding` and `Import::binding_loc` already record `import a::b as x;` ([src/modules/imports.h:29](src/modules/imports.h#L29), parsed at [src/modules/imports.cpp:81-87](src/modules/imports.cpp#L81)), which is the precedent. Both `as` forms share one new scanner helper, `parse_alias`.

`bind_selected_names` looks the declaration up in the imported module by `name` and binds it by `binding`. Everything else follows from the binding.[^one-symbol]

| Import | Bound unqualified | Still works |
|---|---|---|
| `import geo { Point };` | `Point` | `geo::Point` |
| `import geo { Point as P };` | `P` | `geo::Point`; bare `Point` is not bound |
| `import geo { Point as Point };` | `Point` | same as `{ Point }` |
| `import geo { Point as P, Point };` | `P` and `Point` | both name `geo::Point` |

### The alias works wherever the listed name would

An alias stands for the imported declaration in every place an unqualified listed name can appear today. With `import geo { Point as P, Pt as T, Area as Ar };`, where `Point` is a struct, `Pt` a typedef of it and `Area` a trait:

| Code | Meaning |
|---|---|
| `P p;`, `P *q;`, `(P){ 1, 2 }`, `sizeof(P)` in a body | `struct geo__Point` |
| `struct P r;` | `struct geo__Point`: an alias of a tag names the tag[^struct-alias] |
| `P::new(1, 2)`, `T::new(1, 2)` | `geo::Point`'s static function `new` |
| `impl P { … }` | an extension impl of `geo::Point` |
| `compose P base;` | composes `geo::Point` |
| `impl Ar for Square { … }`, `Ar::area(&s)` | the trait `geo::Area` |
| `enum Col c;` with `Color as Col` | `enum geo__Color` |

Functions, variables and enumerators work the same way: `dbl(2)` calls `geo::twice`, `cnt = 9;` assigns `geo::counter`, `R` is the enumerator `geo::RED`.

### Clashes and repeats reuse the existing checks

No new error is added. After the module-namespace plan, `bind_selected_names` checks the bound name against the module's own declarations, and `bind_name` rejects a name bound twice by selective imports. Passing `binding` to both checks gives the alias these rules:

| Import list | Result |
|---|---|
| `{ yes as no }` and a module-level `int no;` | error at `no`: `imported name 'no' clashes with variable 'no' declared in this module` |
| `{ yes as z, other as z }` | error at the second `z`: `'z' is already bound by another import in this file` |
| `{ yes as other, other }` | error at the second `other`, same message |
| `{ yes as other, other as yes }` | allowed: binds `other` to `lib::yes` and `yes` to `lib::other` |
| `{ yes as lib }` with `import lib;` | allowed: module names are a namespace of their own (module-namespace plan) |
| `{ nope as z }` | error at `nope`: `module 'lib' has no declaration named 'nope'` |
| `{ yes as }` | error: `expected alias in import` |

A bare original name after `{ yes as y }` is an ordinary unknown name. It is assumed to come from C, and the C compiler reports it.

---

## Implementation

`src/modules/imports.h`, the struct after the change:

```cpp
/** A name listed in a selective import, `import io { print, Writer as W };` (spec 2.5). */
struct ImportedName {
    std::string name;
    Loc loc;

    /** The name it is bound as in the importing file: `name`, or the `as` alias. */
    std::string binding;
    Loc binding_loc;
};
```

`src/modules/imports.cpp`, the new helper, placed just before `expect_identifier`:

```cpp
    /** Parse an optional `as alias`, which replaces `binding` and `binding_loc` (spec 2.5). */
    void parse_alias(std::string &binding, Loc &binding_loc) {
        if (_tok.kind == TokenKind::Identifier && _tok.text == "as") {
            advance();
            binding_loc = _tok.loc;
            binding = expect_identifier("alias");
        }
    }
```

The loop body of `parse_name_list` after the change. It fills the element in place, because aggregate initialization that leaves out `binding` fails the clang-tidy gate (`missing-field-initializers`).

```cpp
        while (!_tok.is("}")) {
            ImportedName &name = import.names.emplace_back();
            name.loc = _tok.loc;
            name.name = expect_identifier("name");
            name.binding = name.name;
            name.binding_loc = name.loc;
            parse_alias(name.binding, name.binding_loc);

            if (!_tok.is(",")) {
                break;
            }

            advance();
        }
```

`src/sema/collect.cpp`, `bind_selected_names` as the module-namespace plan leaves it, with the four changed lines marked:

```cpp
/**
 * Bind the names a selective import lists (spec 2.5), each under its `as` alias if it has one. They share the file's
 * namespace with the module's own declarations, so a clash with one of those is an error; module names are a
 * namespace of their own.
 */
void bind_selected_names(Module &module, std::unordered_map<std::string, Loc> &bindings, const Import &import,
                         Module &target) {
    for (const ImportedName &name : import.names) {
        Symbol *sym = target.scope.find_own(name.name);
        Symbol *own = module.scope.find_own(name.binding);                                        // changed

        if (sym == nullptr) {
            error(name.loc, "module '" + target.name + "' has no declaration named '" + name.name + "'");
        } else if (sym->is_static) {
            error(name.loc, "'" + name.name + "' is static in module '" + target.name + "' and cannot be imported");
        } else if (own != nullptr) {
            error(name.binding_loc, "imported name '" + name.binding + "' clashes with " +           // changed
                                        describe_symbol(*own) + " declared in this module");
            note(own->loc, "declared here");
        } else if (bind_name(bindings, name.binding, name.binding_loc)) {                          // changed
            module.scope.imported[name.binding] = sym;                                              // changed
        }
    }
}
```

The `// changed` markers are for this plan only; do not write them into the source.

---

## Ordered Implementation Steps

1. **Check the base.** The module-namespace plan must be merged first. Check: `grep -n "Symbol \*own = module.scope.find_own" src/sema/collect.cpp` prints one line, inside `bind_selected_names`, and `grep -n "bind_name(Module" src/sema/collect.cpp` prints nothing. If either check fails, stop and report.
2. **`src/modules/imports.h` — record the binding.** Replace `ImportedName` ([src/modules/imports.h:13-17](src/modules/imports.h#L13)) and its doc comment with the struct in `## Implementation`. Check: `grep -n "binding" src/modules/imports.h` shows the new field next to `Import::binding`.
3. **`src/modules/imports.cpp` — parse `as`.**
   - Add `parse_alias` from `## Implementation` just before `expect_identifier` ([src/modules/imports.cpp:111](src/modules/imports.cpp#L111)).
   - In `parse_module_import`, replace the `if (… "as") { … }` block and the blank line above it ([src/modules/imports.cpp:82-87](src/modules/imports.cpp#L82)) with one line, `parse_alias(import.binding, import.binding_loc);`, directly after `import.binding = import.path.back();`. Keep the blank line before `if (_tok.is("{"))`.
   - In `parse_name_list`, replace the two lines `Loc loc = _tok.loc;` and `import.names.push_back(…);` ([src/modules/imports.cpp:98-99](src/modules/imports.cpp#L98)) with the six lines in `## Implementation`, ending in `parse_alias(name.binding, name.binding_loc);`.
   - In the grammar comment ([src/modules/imports.cpp:15](src/modules/imports.cpp#L15)), change `[{ name (, name)* [,] }]` to `[{ name [as alias] (, name [as alias])* [,] }]`.
   - Check: `grep -c '"as"' src/modules/imports.cpp` prints `1`.
4. **`src/sema/collect.cpp` — bind the alias.** In `bind_selected_names`, make the four marked changes from `## Implementation` and replace its doc comment with the one shown. Check: `grep -n "name.binding" src/sema/collect.cpp` prints four lines.
5. **Build.** Run `make`. It must pass the clang-tidy gate.
6. **Tests — add `tests/run/import_aliases/`** with `geo.cove`, `main.cove` and `expected.txt` below. Check: `build/debug_checked/cove run tests/run/import_aliases/main.cove --cflag -pedantic-errors --cflag -Werror` prints `expected.txt`.

   `geo.cove`:

   ```
   // One declaration of each kind a selective import can rename (spec 2.5).
   struct Point { int x; int y; }

   typedef struct Point Pt;

   enum Color { RED, GREEN }

   int counter = 5;

   trait Area {
       int area();
   }

   impl Point {
       static Point new(int x, int y) { return (Point){ x, y }; }
       int sum() { return self.x + self.y; }
   }

   int twice(int v) { return 2 * v; }
   ```

   `main.cove`:

   ```
   // `as` renames a name listed in a selective import (spec 2.5). The alias stands for the module's declaration wherever
   // the listed name could appear, and the original name is not bound unqualified.
   import c "stdio.h";
   import geo { Point as P, Pt as T, Color as Col, RED as R, GREEN as GREEN, counter as cnt, twice as dbl, Area as Ar };

   P origin = { 1, 2 };

   struct Square { int s; }

   impl Ar for Square {
       int area() { return self.s * self.s; }
   }

   impl P {
       int product() { return self.x * self.y; }
   }

   struct Labelled { compose P base; int id; }

   int add(P p, T *t) { return p.x + t->y; }

   int main() {
       P p = P::new(3, 4);
       struct P q = T::new(1, 2);
       T *t = &q;
       printf("%d %d %d %d\n", p.sum(), p.product(), add(p, t), origin.x);    // 7 12 5 1: a struct and a typedef
       struct Labelled l = { .x = 7, .y = 8, .id = 1 };
       printf("%d %d %d\n", l.x, (int)sizeof(P), (P){ 5, 6 }.y);              // 7 8 6
       enum Col c = GREEN;
       printf("%d %d %d\n", R, c, dbl(c));                                     // 0 1 2: enumerators and a function
       cnt = 9;
       struct Square s = { 4 };
       printf("%d %d %d\n", geo::counter, s.area(), Ar::area(&s));             // 9 16 16: a variable and a trait
       return 0;
   }
   ```

   `expected.txt`:

   ```
   7 12 5 1
   7 8 6
   0 1 2
   9 16 16
   ```
7. **Tests — add two error tests.** Each has `lib.cove` holding `int yes;` and `int other;` on two lines.
   - `tests/errors/import_alias_clash/`: `main.cove` is `import lib { yes as no };` then `int no;`; `expect` is `imported name 'no' clashes with variable 'no' declared in this module`.
   - `tests/errors/import_alias_twice/`: `main.cove` is `import lib { yes as z, other as z };`; `expect` is `'z' is already bound by another import in this file`.
8. **`docs/spec.md` — section 2.5.**
   - After the bullet `` `import a::b { n1, n2 };` also makes the listed names usable unqualified. `b::n1` still works. `` ([docs/spec.md:82](docs/spec.md#L82)) insert:

     ```
     - `import a::b { n1, n2 as z };` makes `b::n2` usable unqualified as `z` instead of `n2`. `n2` alone is not bound, and `b::n2` still works. The alias stands for `b::n2` wherever an unqualified imported name may appear: with `import geo { Point as P };`, `P p;`, `struct P p;`, `P::new()`, `impl P` and `compose P base;` all refer to `geo::Point`. `n as n` is the same as `n`.
     ```

   - In the bullet the module-namespace plan adds (`A name made usable unqualified by \`import a::b { n };\` shares the file's namespace …`), append the sentence: `` An alias counts under its new name: `{ n as z }` clashes with a declaration named `z`. ``
9. **`docs/tour.md` — section 2.** Change the first line of the import example at [docs/tour.md:81](docs/tour.md#L81) to `import geo { Vec2, distance as dist };  // geo::Vec2 still works too`, and align the comment on the next line with it. After the code block, before "The rules worth remembering:", add the paragraph: `` `as` inside the braces renames one name: `dist(a, b)` calls `geo::distance`, and a plain `distance` is not bound. ``
10. **`CLAUDE.md` and `NOTES.md`.** Add one bullet to CLAUDE.md's "Decisions already made", directly after the module-namespace bullet that follows "Module search: …" ([CLAUDE.md:39](CLAUDE.md#L39)), and the same bullet to NOTES.md's "Settled" list, directly after the module-namespace bullet before "Const by default …" ([NOTES.md:49](NOTES.md#L49)): `` - Renaming an imported name uses the brace list: `import a::b { n as z };` binds `b::n` unqualified as `z` only, and `z` stands for it wherever the listed name could (spec 2.5). There is no `from … import` form. ``
11. **Build and test.** Run `make` and `make test`. Check the budget: `git diff --stat main -- src/` lists only `src/modules/imports.h`, `src/modules/imports.cpp` and `src/sema/collect.cpp`, with at most 30 insertions and at most 15 more insertions than deletions.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/modules/imports.h` |
| Modify | `src/modules/imports.cpp` |
| Modify | `src/sema/collect.cpp` |
| Create | `tests/run/import_aliases/geo.cove` |
| Create | `tests/run/import_aliases/main.cove` |
| Create | `tests/run/import_aliases/expected.txt` |
| Create | `tests/errors/import_alias_clash/main.cove` |
| Create | `tests/errors/import_alias_clash/lib.cove` |
| Create | `tests/errors/import_alias_clash/expect` |
| Create | `tests/errors/import_alias_twice/main.cove` |
| Create | `tests/errors/import_alias_twice/lib.cove` |
| Create | `tests/errors/import_alias_twice/expect` |
| Modify | `docs/spec.md` |
| Modify | `docs/tour.md` |
| Modify | `CLAUDE.md` |
| Modify | `NOTES.md` |

---

## Expected Behaviour

Cases 1–7 are in `tests/run/import_aliases`, cases 8–9 in `tests/errors`. Cases 10–15 are manual checks with `build/debug_checked/cove emit` (or `run` for case 10) in a scratch directory.

1. A struct alias `Point as P`: `P p;` in a body, `P origin = { 1, 2 };` at file scope, a parameter `P p`, `struct P q;`, `(P){ 5, 6 }`, `sizeof(P)`, `P::new(3, 4)`, a method call `p.sum()`, an extension `impl P { int product() … }`, and `compose P base;` with promoted designators `.x`, `.y`.
2. A typedef alias `Pt as T`: `T *t`, `T::new(1, 2)`.
3. An enum tag alias `Color as Col`: `enum Col c`.
4. An enumerator alias `RED as R`, and `GREEN as GREEN`, which behaves like `GREEN`.
5. A variable alias `counter as cnt`: `cnt = 9;` changes `geo::counter`.
6. A function alias `twice as dbl`: `dbl(c)` calls `geo::twice`.
7. A trait alias `Area as Ar`: `impl Ar for Square` and `Ar::area(&s)`.
8. `{ yes as no }` with a module-level `int no;` fails with `imported name 'no' clashes with variable 'no' declared in this module`, pointing at the alias.
9. `{ yes as z, other as z }` fails with `'z' is already bound by another import in this file`.
10. `{ yes as y }` followed by a bare `yes`: no Cove error; the C compiler reports an undeclared identifier.
11. `{ yes as other, other }` fails with `'other' is already bound by another import in this file`.
12. `{ yes as other, other as yes }` and `{ yes as a, yes as b }` are accepted.
13. `{ yes as lib }` together with `import lib;` is accepted: bare `lib` is `lib::yes`, and `lib::other` names the module's `other`.
14. `{ nope as z }` fails with `module 'lib' has no declaration named 'nope'`, pointing at `nope`; `{ yes as }` fails with `expected alias in import`.
15. `{ yes as a__b }` fails with the lexer's `contains '__'` error.

---

## Verification

- `make` builds with no clang-tidy errors.
- `make test` passes, including `run/import_aliases`, `errors/import_alias_clash` and `errors/import_alias_twice`.
- The existing selective-import tests (`run/methods`, `run/traits`, `run/composition`, `errors/selective_missing`) still pass, since an import without `as` binds `binding == name`.
- Cases 10–15 by hand.
- `git diff --stat main -- src/` touches only the three files named in step 11, within the budget.

---

## Documentation Impact

- `docs/spec.md` section 2.5: one new bullet and one sentence (step 8).
- `docs/tour.md` section 2: the import example and one paragraph (step 9). The tour test, [tests/run/tour/](tests/run/tour/), is not affected: it mirrors section 8 of the tour, not this example.
- `CLAUDE.md` "Decisions already made" and `NOTES.md` "Settled": one bullet each (step 10).

---

## Potential Challenges

- **clang-tidy's `missing-field-initializers`** rejects `ImportedName{expect_identifier("name"), loc}` once the struct has four fields; fill the element after `emplace_back`, as `## Implementation` shows.
- **A type name at file scope outside a declaration's start**, such as `int n = sizeof(P);` or `T *p = (T *)0;`, fails to parse, because pass 1 runs before imports are bound. Unaliased listed names have the same limitation today, and CLAUDE.md lists it among the known gaps ("At file scope, where pass 1 knows only the module's earlier declarations …"), so the test keeps such uses inside function bodies.

---

## Critical Files

- [plans/module-namespace.md](plans/module-namespace.md): the shape of `bind_name`, `bind_selected_names` and `bind_imports` this plan edits.
- [src/modules/imports.cpp](src/modules/imports.cpp): `parse_module_import`, whose `as` handling is the precedent, and `parse_name_list`.
- [src/modules/imports.h](src/modules/imports.h): `Import::binding` and `ImportedName`.
- [src/sema/collect.cpp](src/sema/collect.cpp): `bind_selected_names`, and `ModuleTypeOracle::names_type`, which already answers through `ModuleScope::imported`.
- [src/sema/lookup.cpp](src/sema/lookup.cpp): `find_unqualified`, the only reader of `ModuleScope::imported`.
- [tests/run/composition/](tests/run/composition/) and [tests/errors/selective_missing/](tests/errors/selective_missing/): existing selective-import tests whose layout the new tests follow.

---

## Non-Goals

- **`from … import … as …` syntax**: the user chose the brace form.
- **Listing or renaming names from C headers** (`import c "h" { … }`): possible future work. The grammar keeps `{ name [as alias] }` as a unit after an import, so a later plan can accept the same list after `import c "h"`.
- **Distinct messages for a repeat within one import list**: `{ a as z, b as z }` keeps the existing wording "already bound by another import", as `{ n, n }` does today.
- **Parsing imported type names in file-scope casts and `sizeof`** (see Potential Challenges): a known gap of pass 1, unchanged here.

---

## Notes

[^one-symbol]: After collection, every stage reaches an unqualified imported name through `find_unqualified` ([src/sema/lookup.cpp:60](src/sema/lookup.cpp#L60)), which reads `ModuleScope::imported`, keyed by the bound name. The parser's pass 2 oracle (`ModuleTypeOracle::names_type`), the resolver, `resolve_impl_struct` and `lookup_trait` in impl collection, `struct_behind` and the C printer all work on the returned `Symbol`, whose `c_name` and kind do not depend on the name written. Pass 1 does not consult imports at all: an unknown name at the start of a declaration is taken as a type, so `P origin = { 1, 2 };` parses before `P` is bound, just as `Point origin` does. A prototype of exactly this change, on `main` without the module-namespace plan, compiled every line of the run test above with `-pedantic-errors -Werror` and passed the full existing suite.

[^struct-alias]: Cove puts struct, union and enum tags in the module's single namespace (spec 7.1), so a tag is a `Symbol` like any other, and `struct P` resolves `P` through the same lookup as `P`. Rejecting `struct P` for an alias would need a check that knows how the name was bound; allowing it costs nothing and matches `import geo { Point }; struct Point p;`, which works today.

---

## Implementation Notes

- **The module-namespace code matched the plan's assumptions.** `bind_selected_names` and `bind_name` landed in the shape this plan shows, so the four changes went in as written; only the line wrapping of the clash message differs, because the landed code split it at another point.
- **Case 13 was checked as one import statement.** `import lib;` followed by `import lib { yes as lib };` is rejected with `module 'lib' is imported more than once`, the existing rule that the same module is imported once per file. The case was checked as `import lib { yes as lib };` alone, which binds the module name `lib` and the unqualified name `lib`: bare `lib` is `lib::yes`, and `lib::other` names the module's `other`.
- **Most manual cases became tests.** The audit found that only case 10, a C compiler error, is beyond the harness. `tests/diagnostics/import_aliases` pins where cases 8, 9, 11 and the `nope` half of 14 are reported: at the alias for a clash or a repeat, at the listed name for a missing declaration. `tests/run/import_aliases` gained a second module, `lib`, for cases 12 and 13. Case 10, `{ yes as }` and case 15 stay manual, because the last two stop at the first error and would each need a test of their own.
- **`parse_name_list` initializes all four fields at once.** The plan filled the element field by field after `emplace_back()`, six lines, to avoid clang-tidy's `missing-field-initializers`. That put the code one line over its sub-cap of 20. An aggregate that names every field, `ImportedName{text, loc, text, loc}`, avoids the same check in four lines.
- **Budget: within it.** `git diff --stat` gives 27 insertions and 16 deletions in the three planned files, a net growth of 11, against limits of 30 and 15. 18 of the 27 lines are code, against a cap of 20.
