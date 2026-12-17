---
depends-on: [clang-own-records]
---

# Self-Referential Types Without a Tag — Implementation Plan

## Overview

A name may be used before its declaration (spec 2.3), so these are valid Cove:

```cove
typedef struct { Me *next; int v; } Me;
typedef struct { B *b; } A;
typedef struct { A *a; } B;
```

Cove lowers them wrongly. The first becomes `typedef struct { main__Me *next; int v; } main__Me;`, which C rejects (`unknown type name 'main__Me'`). The pair stops at the backend's cycle check (`TypeOrder::enter`, [src/backend/emit_c.cpp:183](src/backend/emit_c.cpp#L183)) with `type definitions contain each other by value`, though A and B name each other only through pointers. The same false cycle stops a named struct that names a later typedef of itself through a pointer, `struct Item { Alias *me; }` beside `typedef struct Item Alias;`, and a struct that names a typedef of its own typedef through a pointer, `typedef struct { Me2 *next; int v; } Me;` beside `typedef Me Me2;`. And a macro call on such a type, `ID(m).v` with `#define ID(x) (x)` and `Me m`, gives a false error, `'struct <anonymous>' has no member named 'v'`, because the question Cove asks libclang defines `Me` with the same invalid text.[^seen]

The user decided on 2026-12-17 to "lower them correctly", and answered the plan's questions the same day (`## Decisions made by the user (2026-12-17)`). This plan gives every struct, union or enum without a tag that a file-scope typedef declares, as itself or through pointers, the typedef's C name as its tag, in the generated C and in macro questions. Each types header then declares every typedef of a struct or union, as itself or through pointers, and every typedef of such a typedef, right after the struct tags it already declares, each after the typedef it names. A use of such a typedef through a pointer then needs no order, and the cycle check counts only what is held by value. Every choice the user did not make is this plan's proposal.

It touches the AST helpers ([src/parse/ast.h](src/parse/ast.h), [src/parse/ast.cpp](src/parse/ast.cpp)), declaration collection ([src/sema/collect.cpp](src/sema/collect.cpp)), the type table ([src/sema/types.cpp](src/sema/types.cpp), [src/sema/types.h](src/sema/types.h)), the macro question writer ([src/sema/check_macros.cpp](src/sema/check_macros.cpp)), libclang's answer reader ([src/sema/c_headers.cpp](src/sema/c_headers.cpp)) and the backend ([src/backend/c_printer.cpp](src/backend/c_printer.cpp), [src/backend/c_printer.h](src/backend/c_printer.h), [src/backend/emit_c.cpp](src/backend/emit_c.cpp)).

**Budget:** at most 85 added lines of code under `src/` (155 with comments and blank lines), counted by the formula in `## Verification`; at most 195 added test lines. Typedefs of typedefs, which the user added on 2026-12-17, cost 15 of those code lines and 25 of the total: `ahead_depth` follows a typedef chain with a loop guard where the first draft read one typedef (+7), and the types header sorts its ahead declarations by chain length (+8). They add about 35 test lines: the `Ring` types in the run test and the diagnostics test `typedef_chain_cycles`.

---

## Decisions made by the user (2026-12-17)

1. **Every typedef'd tag without a name gets the tag.** Every struct, union or enum without a tag that a file-scope typedef declares, as itself or through pointers, takes the typedef's C name as its tag, with no rule per case. The `aka` change this brings is accepted: line 4 of `tests/diagnostics/c_name_clashes/expected.txt` becomes `… 'main__Cell' (aka 'struct main__Cell') vs 'int'`.[^aka]
2. **Typedefs of typedefs are included.** `typedef struct { Me2 *next; int v; } Me; typedef Me Me2;` compiles, with no false `type definitions contain each other by value`. The ahead declarations also cover typedefs of such typedefs, ordered by what they name, with a guard against typedef loops.
3. **The `shape` collision is Cove's error.** `struct [[export("shape")]] Circle` beside `[[export("shape")]] typedef struct { … } Square;` is reported as a C-name collision naming both places. A C header's tag of the same name stays a recorded known gap.

---

## Architecture Decisions

### A struct without a tag takes its typedef's C name as its tag (user decision 1)

`TagDecl::typedef_sym` ([src/parse/ast.h:412](src/parse/ast.h#L412)), which the stand-ins plan added, records the file-scope typedef that declares a tag without a name as itself. It now also records one that declares it through pointers (`typedef struct { … } *NodePtr;`). Wherever it is set, the tag takes that typedef's C name as its own tag:

| Cove, module `main` | Tag in C | The type as C spells it (`TagInfo::c_spelling`) |
|---|---|---|
| `typedef struct { Me *next; int v; } Me;` | `struct main__Me` | `main__Me`, as today |
| `typedef struct { NodePtr next; int v; } *NodePtr;` | `struct main__NodePtr` | `struct main__NodePtr` (today `__cove_anonymous_<n>`) |
| `typedef enum { RED } Color;` | `enum main__Color` | `main__Color`, as today |
| `struct { int w; } size;` (a member), or a block-scope typedef | none | `__cove_anonymous_<n>`, as today |

This is one rule for every such tag, not only for the ones that name themselves, as the user decided.[^every-tag] It follows how the generated C already declares a named struct, `struct main__Node;` then its definition, and C's own idiom `typedef struct Node Node;`. The tag equals the typedef's C name, so `gdb`, LLDB and the debugger scripts show the same name as before.[^debuggers]

### Each types header declares the typedefs of structs and unions first (proposal; typedefs of typedefs: user decision 2)

Each import cycle's types header already declares its struct and union tags before any definition (`emit_cycle_types_header`, [src/backend/emit_c.cpp:724](src/backend/emit_c.cpp#L724)). After them it now declares each typedef of a struct or union, as itself or through pointers, and each typedef of such a typedef, without the tag's body. This is the precedent's own mechanism, extended from tags to the typedefs that only name a tag. A typedef that defines its tag is printed again in its place with the body, and a typedef of a typedef is printed again in its place as it is, which C11 and later allow.[^repeat]

| Cove | Declared after the tags | Printed in its place, as ordered |
|---|---|---|
| `typedef struct { Me *next; int v; } Me;` | `typedef struct main__Me main__Me;` | `typedef struct main__Me { main__Me *next; int v; } main__Me;` |
| `typedef struct { NodePtr next; int v; } *NodePtr;` | `typedef struct main__NodePtr *main__NodePtr;` | `typedef struct main__NodePtr { main__NodePtr next; int v; } *main__NodePtr;` |
| `struct Item { Alias *me; int v; }` and `typedef struct Item Alias;` | `struct main__Item;`, then `typedef struct main__Item main__Alias;` | `struct main__Item { main__Alias *me; int v; };`, then `typedef struct main__Item main__Alias;` |
| `typedef struct { Me2 *next; int v; } Me;` and `typedef Me Me2;` | `typedef struct main__Me main__Me;`, then `typedef main__Me main__Me2;` | `typedef struct main__Me { main__Me2 *next; int v; } main__Me;`, then `typedef main__Me main__Me2;` |
| `typedef enum { RED } Color;` | nothing: an enum cannot be declared before its body without a fixed type | `typedef enum main__Color { main__RED, } main__Color;` |

`ahead_depth(sym)`, a new function in `emit_c.cpp`, decides which typedefs, and in what order. It follows `sym` through typedefs whose declarator is their name under zero or more `*`, over the name of another typedef, until it reaches a struct or union written `struct X`, `union X`, a bare tag name `X` or a body without a tag. It returns the number of typedef names between `sym` and the struct or union, or -1 where it reaches anything else:

| Typedef | `ahead_depth` |
|---|---|
| `typedef struct { Me2 *next; int v; } Me;`, `typedef struct Item Alias;`, `typedef Item *ItemPtr;` | 0 |
| `typedef Me Me2;` | 1 |
| `typedef Me2 *Me3;` | 2 |
| `typedef enum { RED } Color;`, `typedef Color Color2;`, `typedef int Count;`, `typedef Me MeArray[2];` | -1 |
| `typedef A2 A1;` and `typedef A1 A2;`, a loop | -1 for both |

The loop guard is the chain itself: `ahead_depth` stops at a typedef it has already met, and the loop stays `TypeOrder`'s error, `type definitions contain each other by value`, as today. The types header prints the ahead declarations sorted by `ahead_depth`, a stable sort, so each comes after the one it names, whatever the source order; one that names a typedef of an earlier import cycle finds it in that cycle's types header, which this one includes first.[^chains] All modules of an import cycle share one types header, so A and B in two modules of one cycle are declared before either is defined.

### The cycle check counts only what is held by value (proposal)

`TypeOrder::add_named_dep` ([src/backend/emit_c.cpp:364](src/backend/emit_c.cpp#L364)) makes every use of a typedef name wait for the typedef's definition, even through a pointer. That is the false cycle. With the typedefs that `ahead_depth` gives 0 or more already declared, a use of one of them through a pointer needs nothing. Neither does a use by value of one whose own declarator is a pointer, as `NodePtr`'s is, since its value is a pointer. Any other use stays as it is.

| Use | Needs first |
|---|---|
| `Me *next` inside `Me` or anywhere | nothing (today: `Me`'s definition) |
| `Me2 *next` inside `Me`, with `typedef Me Me2;` | nothing (today: `Me2`'s definition, so the false cycle) |
| `NodePtr next` | nothing (today: `NodePtr`'s definition) |
| `Me m` or `Me2 m` by value in another struct | `Me`'s or `Me2`'s definition, as today |
| `typedef struct { Me m; } Me;` | itself: the error `'Me' contains itself by value` (today the C compiler's `unknown type name`) |
| `typedef struct { Me2 m; } Me;` and `typedef Me Me2;` | each other: `type definitions contain each other by value`, as today |
| `typedef struct { B b; } A;` and `typedef struct { A a; } B;` | each other: `type definitions contain each other by value`, as today |
| `typedef A2 A1;` and `typedef A1 A2;` | each other: `type definitions contain each other by value`, as today |

`report_self_containment` ([src/backend/emit_c.cpp:263](src/backend/emit_c.cpp#L263)) reports a typedef that `ahead_depth` gives 0 or more and that its own group holds by value, as it reports a struct tag, naming the typedef without `struct`. A struct that holds itself by value through a typedef of its typedef involves two groups, so `enter` reports it, as today.

### A question declares the tag and the typedef (user decision 1)

A macro question (`Checker::add_cove_tags`, [src/sema/check_macros.cpp:30](src/sema/check_macros.cpp#L30)) now treats a tag that `typedef_sym` names like a named tag: it declares it, and defines it only where it is held by value. Where the type is spelled by the typedef (`main__Me`, not `struct main__Me`), it also declares the typedef. A question for `ID(m).v` with `Me m` then starts:

```c
struct main__Me;
typedef struct main__Me main__Me;
struct main__Me {
    main__Me *next;
    int v;
};
```

`c_tag_spelling(tag)`, new in `types.cpp`, gives how C spells a Cove tag's own tag: `struct main__Me` for a tag that `typedef_sym` names, else the type's spelling as today. libclang spells a record by its tag, so `HeaderReader::tag_of` ([src/sema/c_headers.cpp:2197](src/sema/c_headers.cpp#L2197)) matches a question's Cove tags by `c_tag_spelling`.[^tag-of] A tag without a name and without a typedef keeps the stand-ins plan's form, `typedef struct { … } __cove_anonymous_<n>;`.

A typedef of a typedef needs nothing in a question: questions spell semantic types, in which typedefs are resolved (`SemType`, [src/sema/types.h:31](src/sema/types.h#L31)), so `Me2 *next` is written `main__Me *next`.

One pinned diagnostic changes text as a result, as the user accepted: the C-name check's question now declares `main__Cell` as a typedef of a tagged struct, so libclang's message in `tests/diagnostics/c_name_clashes` line 4 reads `'main__Cell' (aka 'struct main__Cell') vs 'int'`, as the C compiler would read the generated C.[^aka]

### The new tag is a C name Cove claims (user decision 3)

`claim_symbol_names` ([src/sema/collect.cpp:652](src/sema/collect.cpp#L652)) also claims a typedef's C name as a tag when `typedef_sym` names its tag. So two `[[export]]` names that now print one tag are Cove's error, not the C compiler's:

```cove
struct [[export("shape")]] Circle {
    int r;
}

[[export("shape")]] typedef struct {
    int side;
} Square;
```

is `the C symbol name 'shape' of the tag of typedef 'Square' collides with struct 'Circle' in module 'main'` at `Square`, with the note `other declaration is here` at `Circle`, where today it compiles, as the two names were apart in C. A C header's tag of the same name stays the C compiler's to report, as an instance's name already does.[^c-side]

---

## Public API

No public API changes. One field changes meaning and three functions are new:

```cpp
// src/parse/ast.h, struct TagDecl
/**
 * Collection: for a definition without a tag at file scope, the typedef that declares it as itself or through
 * pointers, as `Pair` of `typedef struct { … } Pair;` or `NodePtr` of `typedef struct { … } *NodePtr;`, whose C name
 * is its tag in the generated C and in questions (spec 7.4); else null.
 */
const Symbol *typedef_sym = nullptr;

// src/parse/ast.h, after `innermost`
/** `type` under its pointer layers: `T` of `T **`. */
const Type *under_pointers(const Type *type);

// src/sema/types.h, after `c_type_spelling`
/**
 * How C spells `tag`'s own tag, a Cove tag a question writes, as libclang spells its record: `struct main__Pair` for a
 * tag without a name that a file-scope typedef declares (TagDecl::typedef_sym), whose type C may spell `main__Pair`;
 * else as C spells its type (spec 7.4).
 */
std::string c_tag_spelling(const TagInfo &tag);

// src/backend/c_printer.h, after `group_text`
/**
 * The declaration of `group`, a typedef its types header declares ahead (spec 7.4), without its tag's body:
 * `typedef struct main__Me main__Me;`, `typedef struct main__Item *main__ItemPtr;`, `typedef main__Me main__Me2;`.
 */
std::string typedef_ahead_text(const DeclGroup &group);
```

---

## Internal Structure

`ahead_depth`, in the anonymous namespace of `emit_c.cpp`, after `in_types_header`:

```cpp
/**
 * The number of typedef names between `sym` and the struct or union it names, as itself or through pointers, if `sym`
 * is a typedef C can declare while that struct is incomplete: 0 for `typedef struct Item Alias;`, `typedef Item
 * *ItemPtr;` and `typedef struct { Me2 *next; } Me;`, 1 for `typedef Me Me2;`, 2 for `typedef Me2 *Me3;`. Its types
 * header declares such a typedef after the tags, before any definition, after the typedef it names, and a use of it
 * through a pointer needs no order (spec 7.4). Else -1: for a tag, an enum, any other type, and a loop of typedefs,
 * which TypeOrder reports.
 */
int ahead_depth(const Symbol &sym) {
    std::vector<const Symbol *> chain;  // the typedefs followed, so a loop of them ends
    const Symbol *at = &sym;

    while (at != nullptr && at->kind == SymbolKind::Typedef && at->decl != nullptr &&
           std::ranges::find(chain, at) == chain.end()) {
        chain.push_back(at);
        const Type *held = under_pointers(at->decl->type);

        if (held->kind == TypeKind::Tag) {
            return held->tag->kind != TagKind::Enum ? static_cast<int>(chain.size()) - 1 : -1;
        }

        at = held->kind == TypeKind::Named && held->name.type_arg_types.empty() ? held->name.sym : nullptr;
    }

    // A struct or union named by its tag; `sym` itself a tag leaves `chain` empty, so -1.
    bool record = at != nullptr && at->kind == SymbolKind::Tag && at->tag_kind != TagKind::Enum;

    return record ? static_cast<int>(chain.size()) - 1 : -1;
}
```

`TypeOrder::add_named_dep`:

```cpp
bool ahead = ahead_depth(*sym) >= 0;
bool by_value = !through_pointer && !(ahead && sym->decl->type->kind == TypeKind::Pointer);
bool needs_complete = by_value || (sym->kind == SymbolKind::Typedef && !ahead) || sym->tag_kind == TagKind::Enum;
```

`emit_cycle_types_header`, a second loop after the tag loop, before `needed` is computed:

```cpp
// Then each typedef of a struct or union, or of such a typedef, after the one it names, so a use of it through a
// pointer needs no order (ahead_depth).
std::vector<std::pair<int, std::string>> ahead;

for (const Module *module : modules) {
    for (const Symbol *sym : sorted_symbols(*module)) {
        int depth = ahead_depth(*sym);

        if (depth >= 0) {
            ahead.emplace_back(depth, guarded(program, *module, nullptr, typedef_ahead_text(*sym->decl->group) + "\n"));
        }
    }
}

std::ranges::stable_sort(ahead, {}, &std::pair<int, std::string>::first);

for (const auto &[depth, line] : ahead) {
    text += line;
}
```

`c_printer.cpp`: `tag_name_text` in the anonymous namespace before `tag_text`, which uses it; `typedef_ahead_text` after `type_text`:

```cpp
/** The name C knows a tag by: its own, else that of the typedef that declares it (TagDecl::typedef_sym, spec 7.4). */
std::string tag_name_text(const TagDecl *tag) {
    return tag->has_name() ? name_text(tag->name, false) : tag->typedef_sym != nullptr ? tag->typedef_sym->c_name : "";
}

std::string typedef_ahead_text(const DeclGroup &group) {
    const TagDecl *tag = group.defined_tag();  // has no name, as Cove takes no typedef of a named definition (7.2)
    std::string type = tag != nullptr ? qualifiers_text(group.base->quals) + std::string(tag_keyword(tag->kind)) + " " +
                                            tag_name_text(tag)
                                      : base_type_text(group.base, 0);

    return storage_text(group, false) + type + " " + named_declarator_text(*group.decls.front()) + ";";
}
```

`types.cpp`: `c_tag_spelling` after `c_type_spelling`, and the spelling in `tag_for_definition`:

```cpp
std::string c_tag_spelling(const TagInfo &tag) {
    const Symbol *named_by = tag.def != nullptr ? tag.def->typedef_sym : nullptr;

    return named_by != nullptr      ? std::string(tag_keyword(tag.kind)) + " " + named_by->c_name
           : !tag.c_spelling.empty() ? tag.c_spelling
                                     : tag_spelling(tag);
}

// in tag_for_definition, replacing the `if (!def.has_name())` block:
// C knows a tag without a name by the file-scope typedef that declares it as itself, and by the tag the generated C
// gives it, that typedef's C name, where the typedef declares it through pointers (spec 7.4); any other only a
// question names, as it names its stand-ins (spec 2.4).
if (!def.has_name()) {
    const Symbol *named_by = def.typedef_sym;
    bool itself = named_by != nullptr && named_by->decl->type == named_by->decl->group->base;
    tag.c_spelling = itself              ? named_by->c_name
                     : named_by != nullptr ? c_tag_spelling(tag)
                                           : "__cove_anonymous_" + std::to_string(_tags.size());
}
```

`Checker::add_cove_tags`, the parts that change:

```cpp
std::string spelling = c_type_spelling(_types.tag_type(*tag));
std::string own = c_tag_spelling(*tag);  // `struct main__Pair` where the type is spelled `main__Pair`
bool unnamed = !tag->def->has_name() && tag->def->typedef_sym == nullptr;  // C has no tag for it, so a question
                                                                            // defines it wherever it is held
// … in the first meeting, after `fixed` and `enumerator`:
std::string typedef_line = own != spelling ? "typedef " + own + " " + spelling + ";\n" : "";
question.declarations += unnamed ? "" : own + (tag->kind == TagKind::Enum ? fixed : "") + ";\n" + typedef_line;
// … the enum definition line for `unnamed` as today …
// … the last statement:
question.definitions += unnamed ? "typedef " + std::string(tag_keyword(tag->kind)) + " {\n" + members + "} " +
                                      spelling + ";\n"
                                : own + " {\n" + members + "};\n";
```

---

## Ordered Implementation Steps

1. **Pointer helper.** Declare `under_pointers` in [src/parse/ast.h](src/parse/ast.h) after `innermost` (line 259), with the doc comment of `## Public API`, and define it in [src/parse/ast.cpp](src/parse/ast.cpp) after `is_derived` (line 109): strip `TypeKind::Pointer` layers, return what is left. Change the doc comment of `TagDecl::typedef_sym` (lines 408–411) to the one in `## Public API`. Check: `grep -n "under_pointers" src/parse/ast.h src/parse/ast.cpp` finds the declaration and the definition.

2. **Record the typedef.** In `collect_decl` ([src/sema/collect.cpp:326](src/sema/collect.cpp#L326)), change `decl->type == group->base` to `under_pointers(decl->type) == group->base`, and the comment above to "A typedef that declares a tag without a name, as itself or through pointers, gives it its C name as its tag (TagDecl::typedef_sym, spec 7.4)." Check: `grep -n "under_pointers" src/sema/collect.cpp` finds one line.

3. **Claim the tag.** In `claim_symbol_names` ([src/sema/collect.cpp:655](src/sema/collect.cpp#L655)), after the first `claim`, claim `sym->c_name` as a tag (`true`), with `name.what` prefixed `the tag of `, as the results struct's is, when `sym` is a typedef whose `decl->group->defined_tag()` has `typedef_sym == sym`, with the comment "The generated C gives a tag without a name the C name of the typedef that declares it (TagDecl::typedef_sym)." Extend the function's doc comment: "…a function's results struct (spec 7.4) a tag of its own, and so is a typedef's C name where the generated C gives it to a tag without a name…".

4. **Spellings.** In [src/sema/types.cpp](src/sema/types.cpp), add `c_tag_spelling` after `c_type_spelling` (line 1315) and declare it in [src/sema/types.h](src/sema/types.h) after `c_type_spelling` (line 420), as `## Public API` and `## Internal Structure` give. In `TypeTable::tag_for_definition` (line 734), replace the comment and the `if (!def.has_name())` block as `## Internal Structure` shows. Change the trailing comment of `TagInfo::c_spelling` ([src/sema/types.h:97](src/sema/types.h#L97)) to start "how C spells a tag it cannot name by a tag: `main__Pair`, or `struct main__NodePtr` for one a pointer typedef names;". Check: `build/debug_checked/cove` builds (step 8).

5. **The question.** In `Checker::add_cove_tags` ([src/sema/check_macros.cpp:30](src/sema/check_macros.cpp#L30)), make the changes `## Internal Structure` shows. Rewrite its doc comment's middle part: "a struct, union or enum without a name that a file-scope typedef declares, as itself or through pointers, by the tag the generated C gives it, the typedef's C name (c_tag_spelling), with that typedef where C spells the type by it; any other without a name, which C cannot declare, defined wherever it is held, under its C spelling (TagInfo::c_spelling), an enum with its underlying type and one enumerator, and not at all where Cove cannot tell that type". In `HeaderReader::tag_of` ([src/sema/c_headers.cpp:2197](src/sema/c_headers.cpp#L2197)), compare `c_tag_spelling(*tag) == spelling`. Check: `grep -n "c_tag_spelling" src/sema/*.cpp` lists `types.cpp`, `check_macros.cpp` and `c_headers.cpp`.

6. **Printer.** In [src/backend/c_printer.cpp](src/backend/c_printer.cpp), add `tag_name_text` before `tag_text` (line 133) and make `tag_text` print `" " + tag_name_text(tag)` when it is not empty, in place of its `has_name()` line. Add `typedef_ahead_text` after `type_text` (line 846) and declare it in [src/backend/c_printer.h](src/backend/c_printer.h) after `group_text` (line 181), as `## Public API` and `## Internal Structure` give.

7. **Types header and order.** In [src/backend/emit_c.cpp](src/backend/emit_c.cpp):
    - Add `ahead_depth` after `in_types_header` (line 64), as `## Internal Structure` gives.
    - In `TypeOrder::add_named_dep` (line 364), compute `needs_complete` as `## Internal Structure` gives, and change its doc comment to "A typedef name needs its typedef first, unless its types header declares it ahead (ahead_depth), when it needs its definition only where it is used by value and its own declarator is not a pointer; a tag needs its definition only when used by value; an enum always."
    - In `report_self_containment` (line 263), report also a dep for which `ahead_depth` gives 0 or more and whose `type_group` is the group, naming it `'Me' contains itself by value`, without a tag keyword; doc comment "…a cycle of one definition, named by its tag or by the typedef that declares it."
    - In `emit_cycle_types_header` (line 697), add the loops and the sort of `## Internal Structure` after the tag loop (line 730), and extend its doc comment: "…its Cove tags declared, then the typedefs of structs and unions and of such typedefs, each after the one it names (ahead_depth), then…".
    - In the class comment of `TypeOrder` (lines 108–117), after "Struct and union tags are all forward-declared first", add ", and so are the typedefs that name a struct or union as itself or through pointers, and the typedefs of such typedefs (ahead_depth)", and end with "A use of such a typedef through a pointer, or by value where its own declarator is a pointer, needs no ordering either."

8. **Build and the reported cases.** In the worktree, `flock /tmp/claude-1000/s/900594461387/scratchpad/heavy.lock make`. Write the four cases of the Overview (`Me`, the pair `A` and `B`, `Item` with `Alias`, `Me` with `Me2`), each with an `int main(void)` that uses them, into a scratch directory; `build/debug_checked/cove run` builds and runs each. `build/debug_checked/cove emit` of each writes the types-header lines of the generated-C table in `## Expected Behaviour`.

9. **Tests.** Create the tests of `## Expected Behaviour`: `tests/run/self_referential_typedefs/` (`main.cove`, `peer.cove`, `expected.txt`), `tests/diagnostics/self_referential_macro_calls/` (`main.cove`, `id.h`, `expected.txt`), `tests/diagnostics/typedef_chain_cycles/` (`main.cove`, `expected.txt`), `tests/errors/typedef_contains_self/` and `tests/errors/typedef_tag_collision/` (`main.cove`, `expect`). Write each `expected.txt` and `expect` from the build's output, then check it against the tables. Update line 4 of `tests/diagnostics/c_name_clashes/expected.txt` to the text in `## Expected Behaviour`, and no other line of it. Check that each new test fails with the build of `feature/clang-own-records`, except `typedef_chain_cycles`, which pins errors that stay as they are and passes with both builds.

10. **Cross-target check.** Run the diagnostics test's command again with `--cflag --target=aarch64-linux-gnu` and with `--cflag --target=riscv64-linux-gnu`; both print its `expected.txt` exactly. `cove emit` of the run test with each of the two flags prints no diagnostic.[^targets]

11. **Documentation.** Make the edits of `## Documentation Impact`.

12. **Lint, tests, size.** `make lint`; `make test` under the guarded-run rules; the size formula of `## Verification` within the budget.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/parse/ast.h` |
| Modify | `src/parse/ast.cpp` |
| Modify | `src/sema/collect.cpp` |
| Modify | `src/sema/types.h` |
| Modify | `src/sema/types.cpp` |
| Modify | `src/sema/check_macros.cpp` |
| Modify | `src/sema/c_headers.cpp` |
| Modify | `src/backend/c_printer.h` |
| Modify | `src/backend/c_printer.cpp` |
| Modify | `src/backend/emit_c.cpp` |
| Create | `tests/run/self_referential_typedefs/main.cove` |
| Create | `tests/run/self_referential_typedefs/peer.cove` |
| Create | `tests/run/self_referential_typedefs/expected.txt` |
| Create | `tests/diagnostics/self_referential_macro_calls/main.cove` |
| Create | `tests/diagnostics/self_referential_macro_calls/id.h` |
| Create | `tests/diagnostics/self_referential_macro_calls/expected.txt` |
| Create | `tests/diagnostics/typedef_chain_cycles/main.cove` |
| Create | `tests/diagnostics/typedef_chain_cycles/expected.txt` |
| Create | `tests/errors/typedef_contains_self/main.cove` |
| Create | `tests/errors/typedef_contains_self/expect` |
| Create | `tests/errors/typedef_tag_collision/main.cove` |
| Create | `tests/errors/typedef_tag_collision/expect` |
| Modify | `tests/diagnostics/c_name_clashes/expected.txt` |
| Modify | `docs/spec/2-modules.md` |
| Modify | `docs/spec/3-impl-blocks-and-traits.md` |
| Modify | `docs/spec/7-4-lowering.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/generated-c.md` |
| Modify | `.agents/ssot/macro-calls.md` |
| Modify | `.agents/ssot/README.md` |

---

## Expected Behaviour

"Before" is the build of `feature/clang-own-records`.

### Generated C

Manual, by `cove emit` and the types header `main.types.cove.h`; the run test compiles every row with the strict C flags of `tests/run.sh`. `#line` lines left out.

| Cove in `main` | Top of the types header, after `struct …;` lines | In its place |
|---|---|---|
| `typedef struct { Me *next; int v; } Me;` | `typedef struct main__Me main__Me;` | `typedef struct main__Me {` … `main__Me *next;` … `} main__Me;` |
| `typedef struct { B *b; int x; } A;` and `typedef struct { A *a; int y; } B;` | `typedef struct main__A main__A;`, `typedef struct main__B main__B;` | each with its tag, `main__A` and `main__B` |
| `typedef union { Cell *link; long n; } Cell;` | `typedef union main__Cell main__Cell;` | `typedef union main__Cell {` … `} main__Cell;` |
| `typedef struct { NodePtr next; int v; } *NodePtr;` | `typedef struct main__NodePtr *main__NodePtr;` | `typedef struct main__NodePtr {` … `} *main__NodePtr;` |
| `struct Item { Alias *me; int v; }` and `typedef struct Item Alias;` | `typedef struct main__Item main__Alias;` | the struct, then the typedef again |
| `struct Slot { SlotAlias *me; int v; }` and `typedef Slot SlotAlias;` | `typedef struct main__Slot main__SlotAlias;` | the struct, then the typedef again |
| `typedef struct { int x; int y; } Point;` (no self-reference) | `typedef struct main__Point main__Point;` | `typedef struct main__Point {` … `} main__Point;` |
| `typedef enum { RED } Color;` | nothing | `typedef enum main__Color {` … `} main__Color;` |
| `typedef struct { Me2 *next; int v; } Me;` and `typedef Me Me2;` | `typedef struct main__Me main__Me;`, then `typedef main__Me main__Me2;` | `typedef struct main__Me {` … `main__Me2 *next;` … `} main__Me;`, then `typedef main__Me main__Me2;` |
| `typedef Ring2 *Ring3;`, then `typedef struct { Ring2 *next; Ring3 back; int v; } Ring;`, then `typedef Ring Ring2;` | `typedef struct main__Ring main__Ring;`, `typedef main__Ring main__Ring2;`, `typedef main__Ring2 *main__Ring3;`, in that order | `Ring`'s definition, then `typedef main__Ring main__Ring2;`, then `typedef main__Ring2 *main__Ring3;` |
| `typedef Color Color2;`, `typedef int Count;` | nothing | as today |
| block-scope `typedef struct { int x; } Local;`, a member `struct { int w; } size;` | nothing | without a tag, as today |

### `tests/run/self_referential_typedefs`

Unit-testable. `peer.cove`:

```cove
import main;

typedef struct {
    main::Host *host;
    int port;
} Peer;
```

`main.cove`, its printf call wrapped as the conventions want:

```cove
// Structs and unions without a tag that name their own typedef, one declared below or in a module of the import cycle,
// or a typedef of their typedef, through pointers, and a typedef of a named struct used through a pointer above it
// (spec 2.3, 7.4).
import peer;
import std::io;

typedef struct {
    Me *next;
    int v;
} Me;

typedef struct {
    B *b;
    int x;
} A;

typedef struct {
    A *a;
    int y;
} B;

typedef union {
    Cell *link;
    long n;
} Cell;

typedef struct {
    NodePtr next;
    int v;
} *NodePtr;

struct Item {
    Alias *me;
    int v;
}

typedef struct Item Alias;

struct Slot {
    SlotAlias *me;
    int v;
}

typedef Slot SlotAlias;

typedef struct {
    peer::Peer *peer;
    int id;
} Host;

typedef Ring2 *Ring3;

typedef struct {
    Ring2 *next;
    Ring3 back;
    int v;
} Ring;

typedef Ring Ring2;

int main(void) {
    Me last = { nullptr, 2 };
    Me first = { &last, 1 };
    A a = { nullptr, 3 };
    B b = { &a, 4 };
    a.b = &b;
    Cell end = { nullptr };
    Cell start = { &end };
    typeof(*(NodePtr)nullptr) nodes[2] = { { nullptr, 5 }, { nullptr, 6 } };
    nodes[0].next = &nodes[1];
    NodePtr node = &nodes[0];
    struct Item item = { nullptr, 7 };
    item.me = &item;
    struct Slot slot = { nullptr, 10 };
    slot.me = &slot;
    Host host = { nullptr, 8 };
    peer::Peer link = { &host, 9 };
    host.peer = &link;
    Ring2 tail = { nullptr, nullptr, 11 };
    Ring head = { &tail, &tail, 12 };
    io::printf("%d %d %d %d %d %d %d %d\n", first.v + first.next.v, a.b.a.x + b.y, start.link == &end,
               node.v + node.next.v, item.me.v, slot.me.v, host.peer.host.id + link.port,
               head.v + head.next.v + head.back.v);

    return 0;
}
```

`expected.txt` is `3 7 1 11 7 10 17 34`. `Ring3` comes first in the source and last in the types header's ahead declarations, so the run also checks their order. Before: `type definitions contain each other by value` at `A`, `Item`, `Slot`, `Host` and the `Ring` typedefs; with those removed, C's `unknown type name 'main__Me'`.

### `tests/diagnostics/self_referential_macro_calls`

Unit-testable through `cove emit`; the same output under the host's flags, `--cflag --target=aarch64-linux-gnu` and `--cflag --target=riscv64-linux-gnu`. `id.h` holds `#define ID(x) (x)` inside an include guard `ID_H`. `main.cove`, 40 lines:

```cove
// Macro calls whose arguments have a struct without a tag that names its own typedef, or one declared below, through
// a pointer have the type C gives them (spec 2.4, 7.4).
import c "id.h";

typedef struct {
    Me *next;
    int v;
} Me;

typedef struct {
    B *b;
    int x;
} A;

typedef struct {
    A *a;
    int y;
} B;

typedef struct {
    NodePtr next;
    int v;
} *NodePtr;

int main(void) {
    Me m = {};
    int v = ID(m).v + ID(m.next).v;
    ID(m).nope;
    A a = {};
    int y = ID(a).b.y;
    ID(a).nope;
    B b = {};
    int x = ID(b.a).x;
    ID(b.a).nope;
    NodePtr p = nullptr;
    int w = ID(*p).v + ID(p).v;
    ID(*p).nope;

    return v + y + x + w;
}
```

| Line | Before | After |
|---|---|---|
| 27, `ID(m).v + ID(m.next).v` | `27:19` and `27:34`: error `'struct <anonymous>' has no member named 'v'` | nothing |
| 28, `ID(m).nope` | `28:11`: error `'struct <anonymous>' has no member named 'nope'` | the same |
| 30, `ID(a).b.y` | nothing | nothing |
| 31, `ID(a).nope` | `31:11`: the same error | the same |
| 33, `ID(b.a).x` | nothing | nothing |
| 34, `ID(b.a).nope` | `34:13`: the same error | the same |
| 36, `ID(*p).v + ID(p).v` | `36:20` and `36:30`: error `… has no member named 'v'` | nothing |
| 37, `ID(*p).nope` | `37:12`: the same error | the same |

So `expected.txt` holds the four `nope` errors, at 28:11, 31:11, 34:13 and 37:12.

### `tests/diagnostics/typedef_chain_cycles`

Unit-testable through `cove emit`. It pins the two cycles of typedef chains that stay errors, so the loop guard of `ahead_depth` ends and leaves them to `TypeOrder`. `main.cove`:

```cove
// Two typedefs that name each other, and a struct that holds itself by value through a typedef of its typedef, cannot
// be ordered (spec 7.4).
typedef A2 A1;
typedef A1 A2;

typedef struct {
    Me2 me;
    int n;
} Me;

typedef Me Me2;

int main(void) {
    return 0;
}
```

`expected.txt`, the same before and after:

```text
main.cove:3:1: error: type definitions contain each other by value
main.cove:6:1: error: type definitions contain each other by value
```

### Errors

Unit-testable. Each `main.cove` follows the conventions' layout.

| Test | `main.cove` | `expect` | Before |
|---|---|---|---|
| `typedef_contains_self` | `typedef struct { Me me; int n; } Me;` and an `int main(void)` returning 0 | `'Me' contains itself by value` | C's `unknown type name 'main__Me'` |
| `typedef_tag_collision` | the `Circle` and `Square` example of `## Architecture Decisions`, and `int main(void)` returning 0 | `the C symbol name 'shape' of the tag of typedef 'Square' collides with struct 'Circle' in module 'main'`; the build also prints the note `other declaration is here` at `Circle` | builds |

### Changed and unchanged diagnostics

- `tests/diagnostics/c_name_clashes/expected.txt` line 4 becomes `main.cove:36:28: error: the C name 'counter' of variable 'counter' clashes with the C of module 'main': libclang reports "redeclaration of 'counter' with a different type: 'main__Cell' (aka 'struct main__Cell') vs 'int'" (spec 3.6)`. Line 3, `('struct main__Pair' vs 'int')`, stays as it is.[^aka]
- Every other `tests/diagnostics/*/expected.txt` and `tests/errors/*/expect` still matches, `tests/diagnostics/anonymous_tag_macro_calls` included.

---

## Verification

Run every build and test under the project's guarded-run rules, heavy ones under `flock /tmp/claude-1000/s/900594461387/scratchpad/heavy.lock`.

- `make` builds `build/debug_checked/cove`; `make lint` passes for the changed sources.
- The run test: `build/debug_checked/cove run <the STRICT_C flags of tests/run.sh> tests/run/self_referential_typedefs/main.cove | diff - tests/run/self_referential_typedefs/expected.txt` prints nothing.
- The diagnostics tests: in `tests/diagnostics/self_referential_macro_calls` and in `tests/diagnostics/typedef_chain_cycles`, `../../../build/debug_checked/cove emit main.cove -d <scratch dir> 2>&1 | grep -E '^[^ ]+:[0-9]+:[0-9]+: (error|warning|note): ' | diff - expected.txt` prints nothing; in the first also with `--cflag --target=aarch64-linux-gnu` and with `--cflag --target=riscv64-linux-gnu` after `main.cove`.
- The generated-C table: `cove emit` of a file holding its rows shows each line in `main.types.cove.h`, the `Ring` row's ahead declarations in its order.
- No other diagnostic changes: `make test` passes with only line 4 of `c_name_clashes/expected.txt` changed; `git diff feature/clang-own-records -- tests/diagnostics tests/errors` shows no other changed line of an existing file.
- Size: `git diff feature/clang-own-records -- src | grep '^+' | grep -v '^+++' | grep -cvE '^\+\s*(//|/\*|\*|$)'` is at most 85, and `git diff feature/clang-own-records -- src | grep '^+' | grep -vc '^+++'` at most 155. `git diff --stat feature/clang-own-records -- tests` adds at most 195 lines.

---

## Documentation Impact

Every prose edit follows [WRITING.md](WRITING.md); the fragments are `cove` or `c` fragments, no whole-file blocks.

- [docs/spec/2-modules.md:103](docs/spec/2-modules.md#L103), section 2.3's second bullet: after "`int sizes[sizeof(geo::Point)];`." add: "A struct or union may name itself, or one declared below, through a pointer, by a typedef too, or by a typedef of its typedef: `typedef struct { Me *next; int v; } Me;`, `typedef struct { B *b; } A;` beside `typedef struct { A *a; } B;`, and `typedef struct { Me2 *next; int v; } Me;` beside `typedef Me Me2;` (7.4)."
- [docs/spec/7-4-lowering.md:20](docs/spec/7-4-lowering.md#L20), the bullet on generated files: after "so import cycles that use each other's types by value still compile." add: "A types header declares its struct and union tags first, then each typedef of a struct or union, as itself or through pointers, and each typedef of such a typedef, after the one it names, and a struct, union or enum without a tag that a file-scope typedef declares that way takes the typedef's C name as its tag, so types that name themselves or each other through pointers compile: `typedef struct { Me *next; int v; } Me;` in module `main` lowers to `typedef struct main__Me main__Me;` among those declarations and `typedef struct main__Me { main__Me *next; int v; } main__Me;` in its place. A struct or union that holds itself by value is an error, `typedef struct { Me m; } Me;` gets `'Me' contains itself by value`, and so are two definitions that hold each other by value, `type definitions contain each other by value`, as are two typedefs that name each other, `typedef A2 A1;` beside `typedef A1 A2;`."
- [docs/spec/3-impl-blocks-and-traits.md:114](docs/spec/3-impl-blocks-and-traits.md#L114), the whole-program check: after "and the copies and instances of generics (8.5)," add "and the tag a struct, union or enum without one takes from its typedef (7.4),", and before "`struct [[export("thing")]] Thing` beside" add: "`struct [[export("shape")]] Circle` beside `[[export("shape")]] typedef struct { int side; } Square;`, which both print the tag `shape`, are an error;".
- [ARCHITECTURE.md](ARCHITECTURE.md):
    - Item 3, after "`claim_symbol_names` records each symbol's C name,": "a typedef's as a tag too where the generated C gives it to a tag without a name (`TagDecl::typedef_sym`, which `collect_decl` sets for a typedef that declares the tag as itself or through pointers),".
    - Item 4, replace "and defines a struct, union or enum without a tag wherever it is held, as `typedef struct { … } main__Pair;`, under its C spelling (`TagInfo::c_spelling`, which `TypeTable::tag_for_definition` sets): the C name of the file-scope typedef that declares it as itself, as the generated C names it (`TagDecl::typedef_sym`, set by `collect_decl`), else `__cove_anonymous_<n>`, a name only questions use;" with "declares a struct, union or enum without a tag that a file-scope typedef declares, as itself or through pointers (`TagDecl::typedef_sym`, set by `collect_decl`), by the tag the generated C gives it, the typedef's C name (`c_tag_spelling`), with `typedef struct main__Pair main__Pair;` where C spells the type by the typedef (`TagInfo::c_spelling`, which `TypeTable::tag_for_definition` sets), and defines any other without a tag wherever it is held, as `typedef struct { … } __cove_anonymous_<n>;`, a name only questions use;".
    - Item 5, after "declares its Cove tags,": "then each typedef of a struct or union, as itself or through pointers, and each typedef of such a typedef, sorted by the length of the typedef chain to the struct (`ahead_depth`, which stops at a loop of typedefs), printed by `typedef_ahead_text` without the tag's body, guarded as a type group is,"; after "(an initializer's names and designators, `collect_init_deps`)": "; a use through a pointer of a typedef `ahead_depth` gives 0 or more needs nothing, nor a use by value of one whose own declarator is a pointer"; and add a sentence after the one on `TypeOrder`: "A struct, union or enum without a tag that a file-scope typedef declares is printed with that typedef's C name as its tag (`tag_name_text`), and `report_self_containment` reports a struct or union that holds itself by value by its tag or by such a typedef."
    - Item 6, "`tag_of` gives each Cove tag of `cove_tags` for its C spelling (`_question_tags`)": "for its C tag spelling (`c_tag_spelling`, `_question_tags`)".
- [.agents/ssot/generated-c.md](.agents/ssot/generated-c.md):
    - Under Decisions: "Self-referential types without a tag (user decision, 2026-12-17, \"Lower them correctly\"): a struct or union without a tag that names its own typedef, one declared below, or a typedef of its typedef, through a pointer, as `typedef struct { Me *next; int v; } Me;`, `typedef struct { B *b; } A;` beside `typedef struct { A *a; } B;`, or `typedef struct { Me2 *next; int v; } Me;` beside `typedef Me Me2;`, compiles." And: "The tag of a typedef'd type without one (user decisions, 2026-12-17, answering the self-referential-tagless-types plan): every struct, union or enum without a tag that a file-scope typedef declares, as itself or through pointers, takes the typedef's C name as its tag, with no rule per case, and messages that libclang words from that C, such as `'main__Cell' (aka 'struct main__Cell') vs 'int'`, say so; typedefs of typedefs are declared ahead too, ordered by what they name, with a guard against typedef loops; two `[[export]]` names that print one tag, `struct [[export(\"shape\")]] Circle` beside `[[export(\"shape\")]] typedef struct { … } Square;`, are a C-name collision reported with both places." The rest of the means are plan choices (`plans/implemented/self-referential-tagless-types.md`).
    - Under Plan choices: "From the self-referential-tagless-types plan (2026-12-17): a struct, union or enum without a tag that a file-scope typedef declares, as itself or through pointers (`TagDecl::typedef_sym`), is printed with the typedef's C name as its tag, in the generated C and in macro questions; each types header declares, after its tags, every typedef of a struct or union, as itself or through pointers, and every typedef of such a typedef, sorted by the length of the typedef chain (`ahead_depth`, whose chain stops at a typedef met twice), so `TypeOrder` orders no use of one through a pointer, and none by value of one whose own declarator is a pointer; a typedef is printed again in its place, which C11 allows; a struct or union that holds itself by value through its typedef is `'Me' contains itself by value`. Not chosen: a suffix such as `main__Me__tag`, which no `[[export]]` name could meet but which debuggers would show."
    - Under Known gaps, delete the line that starts "A type definition without a tag that names its own typedef", which this plan closes; its user decision moves to Decisions as above.
    - Under Known gaps: "The tag the generated C gives a struct, union or enum without one, its typedef's C name, is left to the C compiler against a C file's tag of that name, as a copy's or instance's name is: only an `[[export]]` name can meet a header's tag (self-referential-tagless-types plan; user decision 2026-12-17 to leave it)."
- [.agents/ssot/macro-calls.md](.agents/ssot/macro-calls.md):
    - Under Plan choices, the line that starts "A Cove tag without a name has the C spelling": after its first sentence add: "Since the self-referential-tagless-types plan (2026-12-17), a tag that a file-scope typedef declares, as itself or through pointers, has that typedef's C name as its tag in C, so a question declares it like a named tag, `struct main__Pair;`, with `typedef struct main__Pair main__Pair;` where C spells the type by the typedef, defines it only where it is held by value, and `HeaderReader::tag_of` matches it by `c_tag_spelling`; only a tag with neither a name nor such a typedef is defined wherever it is held, `typedef struct { … } __cove_anonymous_<n>;`."
    - Under Known gaps, delete the line that starts "A macro call whose argument has a type without a tag that names its own typedef through a pointer", which this plan closes.
    - Under Known gaps, the line "An enum without a tag whose underlying type Cove cannot tell …": change its subject to "An enum with neither a tag nor a file-scope typedef that declares it, whose underlying type Cove cannot tell," and add at its end: "One that such a typedef declares is declared like a named one (self-referential-tagless-types plan)."
- [.agents/ssot/README.md](.agents/ssot/README.md), the Generated C line: before "; a file-scope `auto` variable" add "; a struct, union or enum without a tag takes its typedef's C name as its tag, and typedefs of structs and unions, and of such typedefs, are declared after the tags".

The tour, `docs/from-c.md`, `docs/rationale/`, the README's feature list and `docs/conventions.md` describe no lowering of typedefs, so they do not change.

---

## Potential Challenges

- **`sym->decl` of a typedef symbol.** `ahead_depth` stops at a symbol whose `decl` is null, as a C typedef's is; `add_named_dep` reads `sym->decl->type` only when `ahead_depth` gave 0 or more.
- **Macros in the ahead declarations.** They spell C names a C header's macro could replace, as `struct cpair` in `typedef struct cpair Pair;`, so each goes through `guarded` with its module, as a type group does.
- **Instances in the ahead loop.** `typedef_ahead_text` reaches `name_text`, which notes instances; the loop runs before `needed` is computed from `instances.file_structs()`, so nothing it notes is missed. `ahead_depth` stops at a base with type arguments.
- **The answer cache.** Question texts change, so their digests change and old `cove-c-macros.cache` answers are never read again.
- **Circular typedefs.** `typedef A2 A1; typedef A1 A2;` reaches the backend. `ahead_depth` keeps the typedefs it has followed and stops at one it meets again, returning -1, so neither is declared ahead and `TypeOrder` still reports the cycle; `tests/diagnostics/typedef_chain_cycles` pins it.
- **Order of the ahead declarations.** Source order is not enough: `typedef Ring2 *Ring3;` may stand above `Ring`, and a chain may cross the modules of an import cycle. The stable sort by `ahead_depth` puts each after the one it names; one that names a typedef of an earlier import cycle finds it in that cycle's types header, included at the top.

---

## Critical Files

- [src/backend/emit_c.cpp](src/backend/emit_c.cpp) — `TypeOrder` (line 118), `add_named_dep` (line 364), `report_self_containment` (line 263), `emit_cycle_types_header` (line 697): the precedent, tags declared before every definition.
- [src/backend/c_printer.cpp](src/backend/c_printer.cpp) — `tag_text` (line 133), `name_text` (line 689), `base_type_text` (line 798), `group_text` (line 1113).
- [src/sema/check_macros.cpp](src/sema/check_macros.cpp) — `add_cove_tags`.
- [src/sema/c_headers.cpp:2192](src/sema/c_headers.cpp#L2192) — `tag_of`.
- [src/sema/types.cpp:724](src/sema/types.cpp#L724) — `tag_for_definition`; `tag_spelling` (line 1181) and `c_type_spelling` (line 1315).
- [src/sema/collect.cpp:289](src/sema/collect.cpp#L289) — `collect_decl` and `claim_symbol_names` (line 652).
- [src/sema/check_c_names.cpp](src/sema/check_c_names.cpp) — `standing_declaration`, whose question changes through `add_cove_tags`.
- [plans/implemented/anonymous-struct-stand-ins.md](plans/implemented/anonymous-struct-stand-ins.md) — `typedef_sym`, `c_spelling`, and the diagnostics test layout this plan's test follows.
- [tests/diagnostics/anonymous_tag_macro_calls](tests/diagnostics/anonymous_tag_macro_calls) and [tests/run/cycle](tests/run/cycle) — the tests this plan's tests are shaped after.

---

## Non-Goals

- **A C header's tag that meets the new tag** is left to the C compiler, as for instances; recorded as a known gap, as the user decided on 2026-12-17.
- **Messages keep `struct <anonymous>`** for a struct without a tag, as the stand-ins plan left them.
- **Type arguments.** A struct without a tag still cannot be a type argument (spec 8, `unusable_type_argument`), though it now has a tag in C; that is a separate decision.
- **Block-scope typedefs and members** keep no tag: nothing names them before they complete.
- **Typedef loops** (`typedef A2 A1;` beside `typedef A1 A2;`) keep today's error, `type definitions contain each other by value`; the loop guard only keeps `ahead_depth` from following them.

---

## Notes

[^seen]: Checked with the build of `feature/clang-own-records` (1a78c877): `cove run` of the `Me` program prints `main.cove:3:5: error: unknown type name 'main__Me'` from clang; the pair prints `main.cove:3:1: error: type definitions contain each other by value`; `struct Item { Alias *me; int v; }` with `typedef struct Item Alias;` and `struct Slot { SlotAlias *me; int v; }` with `typedef Slot SlotAlias;` print the same cycle error, and so does `typedef struct { Me2 *next; int v; } Me;` with `typedef Me Me2;`, in either order (checked 2026-12-17 with the main checkout's build, whose `emit_c.cpp` is the branch's; it also gives `typedef A2 A1;` beside `typedef A1 A2;` and the chain held by value the two errors of `tests/diagnostics/typedef_chain_cycles`); `typedef struct Node *Link;` beside `struct Node { Link next; int v; }` already works, as a typedef through a pointer needs nothing complete. With `#define ID(x) (x)`, `ID(m).v` on `Me m` gives `'struct <anonymous>' has no member named 'v'`: the question writes `typedef struct { main__Me *next; int v; } main__Me;`, libclang marks the record invalid and spells it `struct (unnamed at …)`, and `tag_of` then makes a C tag without members. A pointer typedef, `typedef struct { NodePtr next; int v; } *NodePtr;`, gives the same false error, also for `ID(p).v` through the pointer, and its generated C fails like `Me`'s. The anonymous-struct-stand-ins plan's implementation notes recorded this false error and recommended handling invalid records; once the question is valid C, that is not needed for these types.

[^every-tag]: The user chose one rule for every such tag on 2026-12-17. A tag only for the types that name themselves or each other would need to know, before printing, which typedefs are used through a pointer before their definition, which depends on the order `TypeOrder` computes, so it would be a rule per case resting on the order it feeds. Giving every such type a tag changes the generated C of every `typedef struct { … } X;`: one more line at the top of the types header and the tag in its place. It changes no Cove message, as messages name the type `struct <anonymous>` from Cove's own type table. A suffix such as `main__Me__tag` would never meet an `[[export]]` name, but debuggers and `ptype` would show it beside the typedef; the typedef's own C name reads as C's `typedef struct Node Node;` does.

[^debuggers]: `editors/vscode/debugger/cove_gdb.py` matches std's printers on `std__string__Str` and the like, named structs that do not change, and `elements_printer` looks up `gdb.types.get_basic_type(value.type).tag`, which for a struct without a tag was empty and is now the typedef's C name, which the names file does not list as an instance, so no printer applies, as before. `cove_lldb.py`'s `is_elements` reads the type name, which is the typedef's either way. The names file (`write_debug_names`) lists functions and instances only. For a pointer typedef, `ptype *p` now shows `struct main__NodePtr {…}` where it showed `struct {…}`.

[^repeat]: C11 6.7p3 allows a typedef name to be declared again with the same type. Checked with clang 20, `-std=c23 -pedantic-errors -Werror -Wall -Wextra` and the rest of `STRICT_C` in `tests/run.sh`, `-Wredundant-decls` included: a file with every row of the generated-C table, attributes such as `[[gnu::aligned(16)]] typedef struct main__X main__X;` and `typedef const struct main__Y main__CY;` before their definitions included, compiles and runs. So does, checked on 2026-12-17, the typedef chain of `## Expected Behaviour`: `typedef main__Me main__Me2;` and `typedef main__Me2 *main__Me3;` among the ahead declarations and again in place, with `typedef main__NodePtr main__NP2;` used by value inside `NodePtr`'s struct. Printing only `struct main__Me { … };` in place would need a second printing path for typedef groups.

[^chains]: Typedef loops reach the backend: `typedef A2 A1; typedef A1 A2;` passes the checker, and only `TypeOrder` reports it, so `ahead_depth` needs its own guard. Keeping the chain followed so far is the simplest exact guard, and chains are a few typedefs long. Sorting by chain length orders the ahead declarations in one pass, with no graph of its own: a typedef of depth n names one of depth n - 1, which the stable sort puts earlier, or one of an earlier import cycle, whose types header comes first. Not chosen: printing each ahead declaration recursively after the one it names, which needs a set of those printed and a check that the named one belongs to this cycle's header.

[^tag-of]: Checked with `c-index-test -test-print-type` of LLVM 20: with `struct main__Me;`, `typedef struct main__Me main__Me;` and `struct main__Me { main__Me *next; int v; };`, the record's type spelling is `struct main__Me`; with `enum main__Color : unsigned int;` and `typedef enum main__Color main__Color;`, the enum's is `enum main__Color`. `clang -std=c23 -fsyntax-only` accepts such a question with `typedef main__Me __cove_arg_1;` and `ID((*(__cove_arg_1 *)0)).v`. `c_tag_spelling` gives the same as `c_type_spelling` for every tag `typedef_sym` does not name, so other questions read their answers as before.

[^aka]: Checked with clang 20: after `extern int counter;`, the question `struct main__Cell; typedef struct main__Cell main__Cell; #undef counter extern main__Cell counter;` gives `redeclaration of 'counter' with a different type: 'main__Cell' (aka 'struct main__Cell') vs 'int'`; with a struct without a tag, clang printed no `aka`. The C compiler gives the same text for the new generated C, so the message stays exact. The `Pair` line, `typedef redefinition with different types ('struct main__Pair' vs 'int')`, is the same text with the tag (checked). Keeping the old text would need questions that write a struct without a tag where it does not name itself, a second form the generated C no longer has.

[^c-side]: The C-name check (`Checker::check_c_name`) would need a second standing declaration per typedef, defining the tag with a probe member as it does for a Cove tag, and for an enum its fixed type, to make a header's definition of the tag conflict. The precedent leaves an instance's tag to the C compiler (`.agents/ssot/generated-c.md`, Known gaps), and only an `[[export]]` name can equal a header's tag, as mangled names hold `__`. The C compiler then reports the redefinition at the Cove line through `#line`.

[^targets]: Questions are parsed by libclang with the build's flags, so the target can change an answer; the generated C of the run test spells no target-dependent type, so its run is host-only, and `cove emit` with each target checks that Cove itself reports nothing there.

---

## Implementation Notes

- **Size.** 107 added code lines under `src/` (budget 85) and 205 added lines in all (budget 155), 35 removed; tests add 204 lines (budget 195). The plan's code came to 81 code lines and 163 in all, the 8 over the total being comment and wrapping lines: the doc comments the plan gives for `add_named_dep` and `report_self_containment` take four and three lines where the old ones took one, and two statements of `## Internal Structure` pass the 120-column limit and are wrapped (`needs_complete`, and the ahead line, which takes a local `line`). The audit's fixes below add 26 code lines and 42 in all, and 24 test lines. User decision 2026-12-17: the overrun is accepted, the code passing its budget by 22 lines (26%), the tests by 9; the implementation chose the exact fix over the auditor's narrower one (about 3 lines, keeping the old rule that a typedef name in an expression always needs its typedef) because the narrower one reports a false cycle for two typedef'd structs that each take `sizeof` of a pointer to the other, and leaves a struct with a tag read through a pointer cast unordered, while design-cornerstones put exactness before the budget.
- **`claim_symbol_names`** prefixes `name.what` with `the tag of ` and claims it, as the results struct's claim does, rather than building a second `PrintedName`.
- **Order in place.** The generated-C table's `Ring` row says `typedef main__Ring2 *main__Ring3;` is printed in its place after `Ring`'s definition; `TypeOrder` prints it in source order, before `Ring`, since a use of `Ring2` through a pointer needs nothing first, which is the point of the ahead declarations. The ahead declarations themselves are in the table's order, which the run test checks; the C compiles with the strict flags.
- **ARCHITECTURE.md item 5.** The clause on uses through a pointer goes inside the parentheses after `collect_init_deps`, so the sentence's list of what `TypeOrder` does stays one list.
- **Before, for `typedef_contains_self`.** `cove emit`, which `tests/run.sh` runs for an error test, succeeded with the build of `feature/clang-own-records` (the C compiler's `unknown type name` comes only at `cove build`), so the test failed before as the plan wants, by succeeding.
- **Audit round 1, finding 1: expressions that read a struct through a pointer.** The plan exempts a use of an ahead-declared typedef through a pointer from ordering, which is right for types but not for an expression that dereferences the pointer: `char copy[sizeof(((Person *)nullptr)->name)];` above `typedef struct { char name[16]; } Person;` lost its order and C reported `incomplete definition of type 'main__Person'`, where the base, which made every typedef name wait for its typedef, compiled it; `sizeof(*(struct Item *)nullptr)` above `struct Item` failed on the base too. Rule changed: what a type definition needs complete now includes, by each expression's checked type (`Expr::sem`, with an instance's arguments put in by `Instances::substituted`), a struct or union the expression reads by value and the one whose member it names through any pointers (`TypeOrder::collect_value_deps`; narrowed in round 2, below), and `add_value_deps` finds a tag without a name by the typedef that declares it (`TagDecl::typedef_sym`). Readers: `visit_deps`, which visits each dep's type group in the types header, `report_self_containment` and `enter`'s cycle report. The run test gains `struct Sizes`, such members above their types, one of a struct with a tag.
- **Audit round 1, finding 2.** `.agents/ssot/macro-calls.md`'s plan-choice line kept the old sentences after the plan's insertion, saying every tag without a name is defined wherever it is held and matched by `c_type_spelling`; they now speak of the `__cove_anonymous_<n>` tags only.
- **Audit round 2, finding 2: edges C does not need.** Round 1's fix took every expression's own type as needed complete, so `typeof(*(struct B *)nullptr) *b;` in `A` beside `struct B { struct A a; }`, which C compiles, became `type definitions contain each other by value`, and the note above claimed otherwise (corrected). Rule changed: an expression needs complete only the struct or union whose member it names through pointers and the one `sizeof` measures (`collect_value_deps`, `add_checked_deps`; completed in round 3, below); `typeof` adds its operand's type only where it is held by value, and passes a pointer on to its type operand, so `typeof(struct B) *b`, which the base also reported as a cycle, needs nothing either (`collect_type_deps`). `&*p` under `sizeof` needs nothing. Readers as above. The run test's `Sizes` now holds `typeof(*(NodePtr)nullptr)` by value, `typeof(*(struct Holder *)nullptr) *` beside a `Holder` that holds `Sizes` by value, and `Box<struct Item>`, whose `sizeof(*(T *)nullptr)` needs the instance's argument (finding 3, made exact in round 3).
- **Audit round 2, finding 1: the words of a cycle through `sizeof` or a member.** A definition that needs itself or another complete through `sizeof` or a member access, invalid C, got `'struct Node' contains itself by value` or `type definitions contain each other by value`, the words the base already gave `sizeof(struct Node)` inside `Node`, though neither holds the other. User decision 2026-12-17: word cycle errors by the kind of dependency. A cycle whose every edge holds the next definition by value, as a member outside any expression, keeps those words; one with an edge that only needs the next complete in an expression (`sizeof`, `alignas`, a member access, a subscript, pointer `+` and `-`, an enum constant in an array size; a cycle through a `constexpr` constant keeps its own message) gets `'struct Node' needs itself complete` or `type definitions need each other complete`, `sizeof(struct Node)` inside `Node` included, which changes main's message there. `TypeOrder` notes each edge held by value (`note_held`, where `add_named_dep` adds a dep it uses by value, and `add_value_deps` and `note_instance` add one, while `_in_expression`, which `collect_expr_deps` and an `alignas(T)` set, is false) in `_held`; `enter` checks every edge of the cycle on `_path`, `report_self_containment` the edge of the group to itself; an edge both held and needed counts as held. The diagnostics test `complete_cycles` pins the words: before the change its four expression cycles got the by-value words, and without the note in `add_named_dep` its held cycle, `U` and `V`, which also takes `sizeof(struct V)`, got `need each other complete`. The gap in `.agents/ssot/generated-c.md` is removed, spec 7.4 and ARCHITECTURE.md item 5 state the words. The fold's one audit round found two BLOCKING items, fixed: `alignas(struct A)` inside `A`, which is `alignas(alignof(struct A))`, got the by-value words, and a pointer to a typedef that is not declared ahead, as `struct Kid { Pair *kids; }` beside `typedef struct Kid Pair[2];`, counted as held; the test gained both, an instance cycle needed in an expression and one held by value, each failing on its mutation (the `alignas` flag removed, `note_held` for every needed typedef, no `note_held` for an instance). Left: a generic instance that holds or needs itself gets the plural words, as on main. The fold adds 29 code lines under `src/` and 43 in all (now 136 and 248 against main), and 49 test lines; the user's budget was 10 to 15 lines; the exact rule was chosen, an edge both held and needed counting as held, which needs the edge set and the expression flag at each of the four places a dep is added, over a set of the needed edges alone, no smaller, which would give a cycle held by value the other words whenever an expression also measures a member's type. User decision 2026-12-17: this overrun is accepted, at 136 code lines and 248 in all against main, and 49 test lines for the fold.
- **Audit round 3 (the last round; these fixes had no further round).** Finding 2: round 2's list of what an expression needs complete left out a subscript and pointer `+` and `-` (C23 6.5.2.1, 6.5.6), so `sizeof((Person *)nullptr + 1)` and `sizeof(&((Person *)nullptr)[1])` above `Person`, which the base compiled, failed in C, and the notes claimed the list complete. Rule changed: `collect_value_deps` also adds the element a subscript reads (its checked type) and the pointee of each pointer operand of `+` or `-`; with member access, `sizeof` and `typeof` held by value these are the operations of C23's constant expressions that need a complete object type (6.5.2.1, 6.5.2.3, 6.5.3.4, 6.5.6; 6.7.2.1 for a member), so the edges order what C needs. Readers as above. Finding 1: `Box<struct Item>` was masked, as `Sizes` also named `struct Item` in a member access, which orders `Item` before the instance is visited; that member now names `struct Slot`, so only the instance's `sizeof(*(T *)nullptr)`, with its argument put in, orders `Item` (checked by building without `Instances::substituted` there, which fails the test). `Sizes` gains `char after[sizeof((Cell *)16 + 1) + sizeof(&((Me *)16)[1])];`, each pointer to a type `Sizes` names nowhere else (a null pointer there is `-Wnull-pointer-arithmetic`). The cycle wording was left a question for the user (round 2, finding 1), which the user decided on 2026-12-17 (above).
