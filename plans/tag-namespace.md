---
depends-on: [c-header-import]
---

# Tag Namespace — Implementation Plan

## Overview

This plan fixes two bugs. Both come from mixing struct, union and enum tags with ordinary names (variables, functions, parameters, typedefs). C keeps tags in a namespace of their own (C23 6.2.3). The two bugs sit in two separate places, the parser and name resolution, so the plan makes one small change in each.

1. **A tag that is only named becomes a type name.** `Parser::parse_tag_specifier` calls `declare(name, true)` for every named tag it parses ([src/parse/parse_decl.cpp:779](src/parse/parse_decl.cpp#L779)). This covers a definition, but also a plain reference: `struct stat st;`, a cast `(struct stat *)p`, `sizeof(struct stat)` or a parameter. After `struct stat st;` in a function, `stat` is a type name in that block, so `stat(".", &st);` fails with `expected a name, found (`. The same happens at file scope in pass 1: after `struct stat *g;`, `int n = sizeof(stat(".", 0));` fails. `ModuleTypeOracle` is not at fault: collection creates a tag symbol only for a definition or `struct S;` ([src/sema/collect.cpp:108](src/sema/collect.cpp#L108)), so pass 2's file-scope answers are already right. A tag named in a parameter list is harmless, because the parameter scope is popped right after.
2. **An ordinary block-scope name captures `struct X`.** `Resolver::resolve_tag_reference` looks up `struct X` with `find_local` ([src/sema/resolve.cpp:253](src/sema/resolve.cpp#L253)). That one map per block scope holds variables, parameters, typedefs, enumerators and tags together. It binds whatever it finds. In a module with `struct Point { int x; }`, a local `int Point = 1;` or a parameter `int Point` captures `struct Point`. `NamePath::sym` stays null, so `name_text` ([src/backend/c_printer.cpp:21](src/backend/c_printer.cpp#L21)) prints `struct Point` instead of `struct main__Point`, and the C compiler then reports an incomplete type. When the program uses `Point` after `sizeof(struct Point)`, bug 1 fires first and reports `'Point' is not a type`.

The parser change narrows the `declare` call to the two forms that declare a tag. The resolver change gives each block scope a second map, holding only tags, which `struct X` searches. Spec 7.1 gets a more precise row. **Budget: at most 22 added lines in `src/` (about 15 lines of code, the rest doc comments and blank lines), plus 2 changed lines in `parse_decl.cpp`.** A trial version of this design came to 2 changed lines in the parser and 17 added lines in the resolver, and passed `make` and the full test suite with the new test.

---

## Architecture Decisions

### A tag specifier makes its name a type name only when it declares the tag

`parse_tag_specifier` calls `declare` only when the specifier has a body, or is followed directly by `;`. In C those are the only two forms that declare a tag (C23 6.7.3.4). Every other form only names a tag that already exists. Collection already follows this rule: `ModuleCollector::collect_tag` ([src/sema/collect.cpp:108](src/sema/collect.cpp#L108)) creates a tag symbol only for a definition or for a bare `struct S;` with no declarators. This plan uses it as the precedent.[^keep-7-1]

| Source | Declares the tag? | Effect on the name in the current scope |
|---|---|---|
| `struct Point { int x; }` | yes, a definition | `Point` is a type name |
| `struct Later;`, `enum E : int;` | yes, a forward declaration | `Later`, `E` are type names |
| `struct stat st;` | no | unchanged: `stat` stays the C function |
| `(struct stat *)p`, `sizeof(struct stat)`, `void f(struct stat *st)` | no | unchanged |
| `struct geo::Point;` | no, it is qualified | unchanged, as today |

The `;` test runs at the end of `parse_tag_specifier`, after the optional name, the enum base and the body. For `struct S;` the next token is that `;`.[^forward-semicolon]

### Each resolver block scope keeps its tags in a second map

`Resolver::_locals` becomes a vector of `BlockScope`. Each `BlockScope` holds `names`, the existing map of ordinary names, and `tags`, a new map from tag name to `TagDecl *`. A block-scope tag definition still goes into `names` as `LocalRef{.tag = tag}`, because spec 7.1 makes it a type name. It also goes into `tags`. `resolve_tag_reference` searches only `tags`, through a new `find_local_tag`. If no block-scope tag matches, it goes on to the file-scope lookup it already does. `find_local` and every other lookup keep searching `names` only. The precedent is the existing `_locals` stack itself ([src/sema/resolve.cpp:666](src/sema/resolve.cpp#L666)). The plan adds a second map beside the first, rather than a new pattern.[^separate-map]

With a module-level `struct Point { int x; }`:

| Code in a function | `struct Point` resolves to | Printed C |
|---|---|---|
| `int Point = 1; struct Point p;` | the module's tag | `struct main__Point p` |
| `void f(int Point) { struct Point p; … }` | the module's tag | `struct main__Point p` |
| `{ struct Point { int y; int z; } int Point = 2; struct Point q; }` | the block's tag | `struct Point q` |
| outer block `struct Point { int y; }`, inner block `int Point;` then `struct Point q;` | the outer block's tag | `struct Point q` |

The parser needs no matching change for bug 2. It reads `struct Point` through the keyword, so its own scope map is never asked about a tag.

---

## Internal Structure

The parser condition in `parse_tag_specifier`, replacing [src/parse/parse_decl.cpp:779-782](src/parse/parse_decl.cpp#L779):

```cpp
    // A tag declaration, a definition or `struct S;`, makes the tag a type name (spec 7.1); a tag only named does not.
    if (tag->has_name() && !tag->name.is_qualified() && (tag->has_body || at(";"))) {
        declare(tag->name.segments[0].name, true);
    }
```

The resolver's scope shape, replacing the `_locals` declaration at [src/sema/resolve.cpp:666](src/sema/resolve.cpp#L666):

```cpp
    /** One block scope: its ordinary names, and its struct, union and enum tags, which C keeps apart (C23 6.2.3). */
    struct BlockScope {
        std::unordered_map<std::string, LocalRef> names;
        std::unordered_map<std::string, TagDecl *> tags;
    };

    std::vector<BlockScope> _locals;
```

`find_local_tag` is a copy of `find_local` ([src/sema/resolve.cpp:564](src/sema/resolve.cpp#L564)) that walks `scope->tags` and returns `TagDecl *` (null if none). Write it out; do not template the two loops together.

---

## Ordered Implementation Steps

1. **Add the regression test** `tests/run/tag_namespace/` with the three files in [Addendum: Test Files](#addendum-test-files). It goes first so it can fail before the fix.
   Check: `make && tests/run.sh build/debug_checked/cove` reports `FAIL run/tag_namespace`, with `expected a name, found (` at `item(&it);`.

2. **Parser: declare a tag name only for a tag declaration.** In `Parser::parse_tag_specifier` ([src/parse/parse_decl.cpp:779-782](src/parse/parse_decl.cpp#L779)), replace the comment and the `if` condition with the snippet in [Internal Structure](#internal-structure). Leave the `declare` call and everything else in the function as it is.
   Check: `build/debug_checked/cove emit tests/run/tag_namespace/main.cove -d /tmp/tn` succeeds, and `grep -n 'struct Point pt' /tmp/tn/main.c` still matches. The second check shows bug 2 is still there: running the test now fails in the C compiler on `struct Point p = {Point};`, an incomplete type.

3. **Resolver: give tags their own map per block scope**, in [src/sema/resolve.cpp](src/sema/resolve.cpp):
   - Replace `std::vector<std::unordered_map<std::string, LocalRef>> _locals;` (line 666) with `BlockScope` and `std::vector<BlockScope> _locals;`, as in the snippet. `push_scope` and `pop_scope` (lines 543–549) stay as they are, since `emplace_back()` builds an empty `BlockScope`.
   - `declare_local` (line 561): `_locals.back()[name.name] = ref;` becomes `_locals.back().names[name.name] = ref;`.
   - `find_local` (line 566): search `scope->names` instead of `*scope`.
   - Add `TagDecl *find_local_tag(const std::string &name) const` right after `find_local`, with the doc comment `/** The innermost block-scope definition of the tag \`name\`, or null. */`.
   - `resolve_tag` (line 234): after `declare_local(name, LocalRef{.tag = tag});`, add `_locals.back().tags[name.name] = tag;`.
   - `resolve_tag_reference` (lines 257–261): replace the `find_local` lookup with `if (TagDecl *local = find_local_tag(path.segments[0].name)) { path.local = LocalRef{.tag = local}; return; }`. Keep the blank line before `return` that the conventions require.

   Check: `make && tests/run.sh build/debug_checked/cove` passes. `build/debug_checked/cove emit tests/run/tag_namespace/main.cove -d /tmp/tn && grep -n 'struct main__Point pt\|struct main__Point p ' /tmp/tn/main.c` shows both lines. `grep -n 'scope->find(\|_locals.back()\[' src/sema/resolve.cpp` finds nothing.

4. **Spec 7.1** ([docs/spec.md:384](docs/spec.md#L384)): replace the first cell of the row `Struct tags are type names (…)` with: ``A struct, union or enum tag declared in Cove, by a definition or by `struct Node;`, is a type name (`Node n;` means `struct Node n;`); naming a tag, as in `struct stat st;`, does not make it one``. The second cell stays.
   Check: `grep -n 'naming a tag' docs/spec.md` shows one match on that row.

5. **NOTES.md**: add a bullet at the end of "Lessons and fixes worth remembering" ([NOTES.md:88](NOTES.md#L88)): `- **A tag that was only named became a type name** (fixed in the tag-namespace branch). The parser made every \`struct X\` a type name, so after \`struct stat st;\` the call \`stat(…)\` no longer parsed. The resolver let a local or parameter named \`Point\` capture \`struct Point\`, which then printed unmangled. Now only a definition or \`struct X;\` makes a type name, and the resolver keeps block-scope tags in a map of their own, as C keeps tags apart.`
   Check: `grep -n 'tag-namespace branch' NOTES.md` shows one match.

6. **Full check**: `make` (the clang-tidy gate) and `make test` both pass. Count the lines added under `src/` with `git diff --stat -- src/`. The total must stay within the budget of 22 added lines.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Create | `tests/run/tag_namespace/main.cove` |
| Create | `tests/run/tag_namespace/item.h` |
| Create | `tests/run/tag_namespace/expected.txt` |
| Modify | `src/parse/parse_decl.cpp` |
| Modify | `src/sema/resolve.cpp` |
| Modify | `docs/spec.md` |
| Modify | `NOTES.md` |

---

## Expected Behaviour

All of these are covered by `tests/run/tag_namespace`, which runs the program and compiles the generated C with `-pedantic-errors -Werror`.

- **Block scope, C tag and C function with the same name** (the POSIX `stat` shape, using a test header): `struct item it = { 21 }; item(&it);` parses, and `item` is called. A cast `(struct item *)&it` and `sizeof(struct item)` earlier in the block do not change that.
- **File scope, pass 1**: `struct item *last;` followed by `static_assert(sizeof(item(last)) == sizeof(int));` parses, with `item` read as the function.
- **File-scope forward declaration**: `struct Later;` makes `Later` a type name before its definition, so `static_assert(sizeof(Later *) == sizeof(void *));` keeps parsing in pass 1.[^forward-semicolon]
- **A local variable named like a module tag**: after `int Point = 1;`, `struct Point pt = { 5 };` prints as `struct main__Point pt`, and `pt.x + Point` is `6`.
- **A parameter named like a module tag**: in `void show(int Point)`, `struct Point p = { Point };` prints as `struct main__Point p`.
- **A block's own tag hidden by a variable of the same name in that block**: after `struct Point { int y; int z; }` and `int Point = 2;`, `struct Point inner = { 3, 4 };` names the block's struct and prints as `struct Point inner`. It compiles because that struct has two members, where the module's `struct Point` has one.

These keep working as before, and existing tests cover them:

- A block-scope definition makes its name a type name: `struct Pair { … }` then `Pair p;`, and the same for an enum (`tests/run/local_types`).
- A definition's name is usable inside its own body, `struct L { struct L *next; L *prev; }`, because member declarations always read their first identifier as a type.
- `int counter; counter value;` still fails with `'counter' is not a type` (`tests/errors/not_a_type`).

---

## Verification

- `make`: builds with the clang-tidy gate.
- `make test`: all tests pass, including `run/tag_namespace`. A trial of this design passed all 167 tests.
- Steps 2 and 3 grep the generated C for `struct main__Point`, which confirms the mangled tag. Without the fix the run test fails in the C compiler, so it also catches a regression.
- A manual check against a real header, which the test suite does not run because it depends on the system headers: a single file with `import c "sys/stat.h"; import c "stdio.h";` and a `main` holding `struct stat st; stat(".", &st); printf("%d\n", (int)sizeof st);` builds with `cove run` and prints a size.

---

## Potential Challenges

- **The `;` test must stay at the end of `parse_tag_specifier`.** Moving it before the enum base or the body would misread `enum E : int;` and definitions. Keep the `declare` block exactly where it is now, at lines 779–782.
- **Do not stop declaring definitions.** Spec 7.1 makes a tag declared in Cove a type name, and `tests/run/local_types` relies on it. Only the "named, not declared" case changes.
- **`resolve_tag` must still call `declare_local` for a block-scope definition.** The `names` entry keeps `Pair p;` and `Pair` as a value ("is a type, not a value") working; the new `tags` entry is in addition to it, not instead of it.

---

## Critical Files

- [src/parse/parse_decl.cpp:749](src/parse/parse_decl.cpp#L749): `Parser::parse_tag_specifier`, the site of bug 1.
- [src/parse/parser.cpp:223](src/parse/parser.cpp#L223) and [src/parse/parser.cpp:248](src/parse/parser.cpp#L248): `Parser::declare` and `Parser::path_names_type`, the parser's scope map and how it is read.
- [src/sema/collect.cpp:108](src/sema/collect.cpp#L108): `ModuleCollector::collect_tag`, the precedent for which tag forms declare a tag.
- [src/sema/resolve.cpp:229](src/sema/resolve.cpp#L229) to [src/sema/resolve.cpp:277](src/sema/resolve.cpp#L277): `resolve_tag` and `resolve_tag_reference`, the site of bug 2.
- [src/sema/resolve.cpp:543](src/sema/resolve.cpp#L543) to [src/sema/resolve.cpp:572](src/sema/resolve.cpp#L572): the resolver's scope functions.
- [src/sema/check_type.cpp:110](src/sema/check_type.cpp#L110) and [src/backend/c_printer.cpp:21](src/backend/c_printer.cpp#L21): `Checker::lower_tag` and `name_text`, which read `NamePath::local.tag` and `NamePath::sym` and need no change.
- [tests/run/c_headers/vec.h](tests/run/c_headers/vec.h): the precedent for a test-local C header.

---

## Non-Goals

- **A block-scope `struct S;` that hides an outer tag.** In C it declares a new, incomplete `struct S` in the block. The resolver still binds it to the outer or module tag, as it does today. This is rare, it is not part of either bug, and the C compiler sees the same spelling for a block tag.
- **Tags from C headers as type names.** `struct tm a; tm b;` was never valid in the generated C, because a C tag prints without its keyword. Only a header's typedef names are type names, as the c-header-import design decided.
- **Redeclaration checks at block scope**, such as a variable and a tag definition with the same name in one block. The resolver does not check block-scope redeclarations today. A tag definition placed after a variable of the same name still hides it, as spec 7.1 implies.
- **CLAUDE.md**: it does not describe how tags become type names, so it does not change.

---

## Addendum: Test Files

`tests/run/tag_namespace/item.h`, a C function sharing its name with a struct tag, as POSIX `stat` does. A local header keeps the test independent of feature-test macros: `struct sigaction`, for one, is hidden under plain `-std=c23`.

```c
// A C header for the tag_namespace test: a function that shares its name with a struct tag, as POSIX `stat` does.
#ifndef ITEM_H
#define ITEM_H

struct item {
    int n;
};

static inline int item(struct item *p) {
    p->n *= 2;

    return p->n;
}

#endif
```

`tests/run/tag_namespace/main.cove`:

```c
// Tags have a namespace of their own (spec 7.1): naming a tag does not make its name a type name, and an ordinary name
// does not hide a tag.
import c "stdio.h";
import c "item.h";

struct Point { int x; }

// Naming the C tag at file scope leaves `item` the function, in pass 1 too.
struct item *last;
static_assert(sizeof(item(last)) == sizeof(int));

// `struct Later;` declares the tag, so `Later` is a type name before its definition.
struct Later;
static_assert(sizeof(Later *) == sizeof(void *));
struct Later { int v; }

void show(int Point) {
    struct Point p = { Point };
    printf("%d\n", p.x);                        // 7: the parameter does not hide the tag
}

int main() {
    struct item it = { 21 };
    item(&it);
    printf("%d\n", it.n);                       // 42: `item` is still the function

    struct item *ip = (struct item *)&it;
    int size = (int)sizeof(struct item);
    item(ip);
    printf("%d %d\n", it.n, size);              // 84 4

    int Point = 1;
    struct Point pt = { 5 };
    printf("%d\n", pt.x + Point);               // 6: `struct Point` is the module's struct

    {
        struct Point { int y; int z; }
        int Point = 2;
        struct Point inner = { 3, 4 };
        printf("%d %d\n", inner.z, Point);      // 4 2: the block's own struct Point
    }

    show(7);

    return 0;
}
```

`tests/run/tag_namespace/expected.txt`:

```
42
84 4
6
4 2
7
```

---

## Notes

[^keep-7-1]: The brief proposed that a tag should never make a name a type name. Spec 7.1 says the opposite for Cove's own tags (`Node n;` means `struct Node n;`). `tests/run/local_types` and much existing Cove code rely on that rule. So this plan narrows the rule to tag declarations instead of removing it. Both bugs come from a tag that is only named, never from one that is declared, so the narrower rule fixes them. It is also what collection already does at file scope, so pass 1, pass 2 and the resolver now agree on which forms declare a tag.

[^forward-semicolon]: Without the `;` form, a file-scope `struct Later;` would no longer make `Later` a type name during pass 1. A trial without it broke `int n = sizeof((Later *)0);`, which works today. Pass 2 would be unaffected, because collection creates a symbol for `struct Later;`. At block scope the resolver treats `struct S;` as a reference, as it does today. So `struct S; S *p;` in a function behaves the same before and after: it parses, and the C compiler rejects the bare `S`.

[^separate-map]: Two smaller options were rejected. (a) Search the existing `names` map for the innermost entry whose `LocalRef::tag` is set. That loses the tag when a variable of the same name is declared later in the same block, because the variable overwrites the tag's entry; `struct Point` would then fall through to the module's tag and print the wrong struct. (b) Store tags in `names` under a prefixed key such as `"struct Point"`. That works but hides the namespace rule in a string convention. A second map is what C specifies, costs about the same number of lines as (a), and has no such failure.
