---
depends-on: [clang-own-records, self-referential-tagless-types]
---

# Incomplete C Tags and Cove Types by Their C Names — Implementation Plan

## Overview

A C tag that no header and no Cove code declares is a new, incomplete type in C: `struct node *p = get(); p->next;`, or `struct __va_list_tag *q; q.gp_offset;` (case 12 of [plans/implemented/clang-own-records.md](plans/implemented/clang-own-records.md)). Today `cove emit` says nothing there. Member lookup finds no fields, and [`Checker::find_member`](src/sema/check_expr.cpp#L1810) returns the silent unknown, the type that says an error was already reported.[^silent] The C compiler reports `incomplete definition of type 'struct node'` only at build. Cove already reports one kind of incomplete tag: a member, `sizeof` or `alignof` of a tag that the module's C file only declares is the error `incomplete_c_tag_message` ([src/sema/check_expr.cpp:2040](src/sema/check_expr.cpp#L2040)).

This plan makes that rule cover every C struct or union with no definition that the module's C reads (`undefined_c_tag`). It also covers every use for which C needs the tag complete: a member, `sizeof`, `alignof`, an object of it, a pointer step over it, and a value of it. The rule is exact only if Cove knows the definitions the module's C reads. The generated C also defines Cove's structs, unions and enums under their C names. So a written tag, a value's tag and an impl head bind to the Cove type whose own or `[[export]]` C name the tag is, where the module's generated C defines it. One lookup, `printed_c_tag`, serves all three. A tag spelled like a name the generated C makes for an instance, a copy or a results struct is left to the C compiler, with a warning that Cove cannot tell. Everything beyond the user's decisions below is this plan's proposal.

**Budget:** at most 130 added lines of code under `src/`, counted by the formula in `## Verification` (the steps come to about 120: the rule and its uses about 60, the lookup, the bindings and the generated-name test about 60), and at most 240 with comments and blank lines. At most 200 added test lines.

---

## Decisions Made by the User (2026-12-17)

- **Cove reports it.** Cove reports a member access through a C tag that nothing in the program declares or defines, for every such tag, with an exact message at the use.
- **Every use that needs a complete type is in this plan, under the one rule:** a variable or field by value (`struct node n;`), pointer arithmetic (`p + 1`, `p[i]`, `++p`), the value of `*p`, a brace list or compound literal (`(struct node){ 0 }`), and a member, `sizeof` and `alignof`.
- **The impl head is bound too.** `impl struct node { … }` beside `struct [[export("node")]] Node` is an impl of `Node`, by the same lookup as written tags: Cove types by their own or `[[export]]` C name, typedef-named tags included. No known gap is left for it.
- **Generated names are left to the C compiler** (replaces the earlier answer "bind Cove's generated C names", after its cost was shown: about 160 lines, most of them a reader of type arguments from mangled names and backend registration). A written tag, or a value's tag from a C declaration, whose name is a generated name of the program, `main__Box__int` or `main__f__ret`, gets no incomplete error. Cove warns that it cannot tell, with the reason, and the C compiler decides. No Cove or `[[export]]` name can have that shape ([.agents/ssot/mangling.md](.agents/ssot/mangling.md): no `__` in either). Other tags keep the rule: `struct __va_list_tag` and `struct node` with nothing defining them stay errors.

---

## Architecture Decisions

### One rule: a C struct or union with no definition the module's C reads

A tag counts when `undefined_c_tag(tag)` holds: a tag a C file only declares (`c_declared_only`), or a C struct or union with no definition at all, the tag `Checker::lower_tag` makes with `TypeTable::c_tag` when nothing declares it ([src/sema/check_type.cpp:358](src/sema/check_type.cpp#L358)). The test for "no definition" is the one `composable_struct` ([src/sema/types.cpp:978](src/sema/types.cpp#L978)) and `unusable_type_argument` ([src/sema/check_type.cpp:306](src/sema/check_type.cpp#L306)) use: no `def`, fields not `Built`.[^enums] The rule widens the existing one at its two sites ([src/sema/check_expr.cpp:632](src/sema/check_expr.cpp#L632) and [:1913](src/sema/check_expr.cpp#L1913)).

| Written in module `m` | Result of a member access |
|---|---|
| `struct node *p`, nothing declares `node` | the new error |
| `struct opaque *p`, `m`'s header has `struct opaque;` | today's error, unchanged |
| `struct tm *p`, `m`'s header defines it | the field |
| `struct named_s *s`, an imported `struct [[export("named_s")]] Named` | bound to `Named`: the field |
| `struct named__Box__int *b`, an instance's C name | a warning that Cove cannot tell; the C compiler decides |
| `struct Fwd;` in Cove, never defined | the C compiler's error, as today[^cove-forward] |

Each use for which C needs the tag complete goes through one helper, `report_incomplete`:

| Use | Example | Reported at |
|---|---|---|
| member | `p->next`, `p.next`, `p?.next` | the member |
| size | `sizeof(*p)`, `alignof(struct node)` | `sizeof`, `alignof` |
| an object of it, or an array of it | `struct node n;`, `struct node a[2];`, a member `struct node n;`, a parameter `struct node n` of a function definition, its result, `(struct node){}` | the declared name; the result at the function's name; the literal's `(` |
| a pointer step over it | `p + 1`, `p - q`, `p[i]`, `++p`, `p--`, `p += 1` | the operator |
| a value of it | `*p`, a call returning it, an `extern` variable of it | `*`, the call's `(`, the name |

A value is not read, and so not reported, as the operand of `&`, `sizeof`, `alignof` or `typeof`, or as the object of `.`, `->` or `?.`, which have their own rows: `&*p` and `sizeof *q` are reported once or not at all.[^unread] A declaration that is not a definition needs nothing: `extern struct node n;`, a prototype `struct node made(struct node);` and `typedef struct node N;`. An array of it is reported in every declaration, as C rejects it there.

### The message names the reason

`incomplete_c_tag_message` keeps its text for a tag the module's C file only declares. For a tag nothing declares it returns:

```text
'struct node' is incomplete here: neither a header of this module's C file nor a Cove type its C reads declares it, so C reads it as a new, incomplete type (spec 2.4)
```

For a generated name (below), the use is a warning instead, with this text:

```text
Cove cannot tell whether 'struct named__Box__int' is complete here: its name has the form of a C name the generated C makes for an instance, a copy or a results struct (spec 3.6, 8.5), which Cove does not look up, so the C compiler checks it
```

Each stands at the place the table above gives.[^message]

### Cove types bind by their C names

`printed_c_tag(program, module, types, kind, name)` finds the Cove type that `module`'s generated C defines under the C tag `kind name`, and gives its tag and the symbol whose C name it is (`PrintedTag`). It follows `exported_c_symbol` ([src/sema/lookup.cpp:253](src/sema/lookup.cpp#L253)), which binds functions and variables by their C names (spec 2.4 rule 4). A symbol counts when its import cycle's types header is one `module`'s includes (`includes_types_of`), and it is either:[^reach]

- a tag symbol of `kind`, not generic, whose C name is `name`: `struct named_s` for `struct [[export("named_s")]] Named`, `struct ring__Plain` for `ring::Plain`;
- a typedef whose C name is `name` and that names a tag of `kind` without a name (`TagDecl::typedef_sym`): `struct ring__Wide` for `typedef struct { int w; } Wide;` in `ring`, the tag the self-referential-tagless-types plan gives it.

Three places bind by it, each only where the module's C file has no definition of the tag (`c_tag_in` gives null or a declared-only tag), so a header's definition wins:

- **Written tags.** `Resolver::resolve_tag_reference` ([src/sema/resolve.cpp:436](src/sema/resolve.cpp#L436)) sets `NamePath::sym` to the symbol, `NamePath::c_tag` to its tag and `NamePath::by_c_name`, before `check_c_tag` runs, so no `NotVisible` or `NotInCFile` finding follows. `Checker::lower_tag` lowers a `by_c_name` path to its `c_tag`. The import that brings the symbol counts as used (`unused_imports.cpp`'s `last`), and the printer prints the symbol's C name, which is what was written.
- **Values from C declarations.** `Checker::view_in` ([src/sema/check_type.cpp:449](src/sema/check_type.cpp#L449)) maps every `undefined_c_tag` to the module's definition: its C file's (`c_tag_in`), else the tag `printed_c_tag` finds.[^two-places]
- **Impl heads.** `resolve_impl_struct` ([src/sema/collect_impls.cpp:151](src/sema/collect_impls.cpp#L151)) and `struct_reference_type` ([src/sema/lookup.cpp:88](src/sema/lookup.cpp#L88)) take what `printed_c_tag` finds before a C tag of another module's C file: `impl struct ring_node` is an impl of `ring::RingNode`, as `impl ring::RingNode` would be.

| Module `m`'s C reads | `m` writes | Today | After |
|---|---|---|---|
| imported `struct [[export("named_s")]] Named { int value; }` | `struct named_s *s; s.value` | silent; C compiles | `s` is a `Named *`; no diagnostic |
| header `struct handle_s;`, imported `struct [[export("handle_s")]] Handle { int fd; }` | `struct handle_s *h; h.fd`, `open_handle().fd` | false error, twice | no diagnostic; C compiles |
| — | `impl struct ring_node { … }` | `unknown struct 'struct ring_node'` | an impl of `ring::RingNode` |
| header `struct handle_s;`, no Cove type in reach | `h->fd` | today's error | today's error |

### A generated name is left to the C compiler

A tag name is a generated name of the program when it starts with `X__`, where `X` is a module's mangle prefix (`Module::mangle_prefix`, `named` or `net__http`), or the C name of a generic struct or function or of a function with a return type list, and no Cove type of the program has it as its C name.[^generated] Such a tag is an instance's, a copy's or a results struct's, or nothing at all, and the module's generated C may or may not define it.[^not-bound] So:

- `report_incomplete` warns with the second text above instead of the error, at each use the rule lists;
- `check_c_tag` records no `NotVisible` or `NotInCFile` finding for it, as for a name that starts with `__`.

| Tag | Why | Result |
|---|---|---|
| `struct named__Box__int`, `named::Box<int>`'s C name | module prefix `named` | warning |
| `struct named__split__ret`, the results struct of `named::split` | module prefix `named` | warning |
| `struct boxy__int`, with `struct [[export("boxy")]] Pair<T>` | a generic's C name `boxy` | warning |
| `struct ring__Plain` in a module whose C reads `ring`'s types | a Cove type's C name | bound to `ring::Plain` |
| `struct named_s` in module `lone`, whose C does not read `named`'s types | a Cove type's C name, out of reach | the new error |
| `struct __va_list_tag`, `struct node` | neither | the new error |

---

## Public API

Internal to the compiler:

```cpp
// src/sema/types.h, beside is_record
/** A C struct or union with no definition: one a C file only declares, or one nothing declares (spec 2.4). */
bool undefined_c_tag(const TagInfo &tag);

// src/sema/lookup.h, after exported_c_symbol
/** A Cove type the generated C defines under a C tag (spec 2.4): its tag, and the symbol whose C name the tag is. */
struct PrintedTag {
    TagInfo *tag = nullptr;
    Symbol *owner = nullptr;
};

PrintedTag printed_c_tag(const Program &program, const Module &module, TypeTable &types, TagKind kind,
                         std::string_view name);

/**
 * True if `name` is a generated C name of the program (spec 3.6, 8.5): it starts with a module's mangle prefix, or
 * the C name of a generic or of a function with several results, then `__`, and no Cove type has it as its C name.
 */
bool generated_c_name(const Program &program, std::string_view name);

// src/sema/check_internal.h, in Checker
bool report_incomplete(const SemType *type, const Loc &loc, bool whole = true);
const SemType *check_unread(Expr *expr);
void report_pointer_step(const SemType *operand, const Loc &loc);
```

---

## Internal Structure

`undefined_c_tag` in [src/sema/types.cpp](src/sema/types.cpp), after `is_record`:

```cpp
bool undefined_c_tag(const TagInfo &tag) {
    bool c_tag = tag.def == nullptr && (tag.sym == nullptr || tag.sym->is_c_struct());

    return tag.c_declared_only || (c_tag && tag.kind != TagKind::Enum && tag.fields_state != FieldsState::Built);
}
```

In [src/sema/lookup.cpp](src/sema/lookup.cpp), after `exported_c_symbol`, with one helper in the anonymous namespace:

```cpp
/** The tag `sym` gives the C tag `kind name` (spec 2.4): its own, or the tag without a name it names; else null. */
TagInfo *own_c_tag(TypeTable &types, const Symbol &sym, TagKind kind, std::string_view name) {
    const TagDecl *named = sym.kind == SymbolKind::Typedef ? sym.decl->group->defined_tag() : nullptr;
    bool tag = sym.kind == SymbolKind::Tag && !sym.is_generic() && sym.tag_kind == kind;
    bool typedef_tag = named != nullptr && named->typedef_sym == &sym && named->kind == kind;

    return sym.c_name != name ? nullptr
           : tag              ? &types.tag_for_symbol(sym)
           : typedef_tag      ? &types.tag_for_definition(*named)
                              : nullptr;
}

PrintedTag printed_c_tag(const Program &program, const Module &module, TypeTable &types, TagKind kind,
                         std::string_view name) {
    for (const auto &each : program.modules) {
        for (const auto &[spelling, sym] : each->scope.symbols) {
            bool reached = program.includes_types_of(module.component, each->component);
            TagInfo *tag = reached ? own_c_tag(types, *sym, kind, name) : nullptr;

            if (tag != nullptr) {
                return {tag, sym.get()};
            }
        }
    }

    return {};
}

bool generated_c_name(const Program &program, std::string_view name) {
    auto starts = [&](const std::string &prefix) { return name.starts_with(prefix + "__"); };
    bool generated = false;
    bool cove_type = false;

    for (const Symbol *sym : printed_symbols(program)) {
        bool results = sym->kind == SymbolKind::Function && sym->decl->group->base->kind == TypeKind::Results;
        generated = generated || starts(sym->module->mangle_prefix) ||
                    ((sym->is_generic() || results) && starts(sym->c_name));
        cove_type = cove_type || ((sym->kind == SymbolKind::Tag || sym->kind == SymbolKind::Typedef) &&
                                  sym->c_name == name);
    }

    return generated && !cove_type;
}
```

`cove_type` is broader than `own_c_tag` on purpose: any Cove tag or typedef whose C name the tag is makes the name the program's own, bound where in reach and the new error elsewhere.

`Resolver::resolve_tag_reference`, after `lookup_file_scope`:

```cpp
Symbol *sym = lookup_file_scope(path);
const std::string &name = path.segments[0].name;
bool c_tag = sym == nullptr && !path.is_qualified() && !_scope.ambiguous_imports.contains(name);
TagInfo *in_file = c_tag ? c_tag_in(_module, tag->kind, name) : nullptr;
// Where the module's C file does not define the tag, a Cove type its generated C defines under that name does.
PrintedTag printed = c_tag && (in_file == nullptr || in_file->c_declared_only)
                         ? printed_c_tag(_program, _module, _types, tag->kind, name)
                         : PrintedTag{};

if (printed.tag != nullptr) {
    path.sym = printed.owner;
    path.c_tag = printed.tag;
    path.by_c_name = true;

    return;
}
```

Then the existing `sym == nullptr` branch with `check_c_tag`, and the rest, unchanged.

`view_in`, in place of `declared` and `in_file`:

```cpp
bool undefined = tag != nullptr && undefined_c_tag(*tag);
std::string name = undefined ? without_keyword(tag->name) : "";
TagInfo *in_file = undefined ? c_tag_in(*module, tag->kind, name) : nullptr;
TagInfo *cove = undefined && (in_file == nullptr || in_file->c_declared_only)
                    ? printed_c_tag(_program, *module, _types, tag->kind, name).tag
                    : nullptr;
in_file = cove != nullptr ? cove : in_file;
```

`report_incomplete` and its walk, in [src/sema/check_expr.cpp](src/sema/check_expr.cpp) before `incomplete_c_tag_message`:

```cpp
/** The C struct or union with no definition that `type` holds by value: itself when `whole`, else an array's element at
 * any depth (spec 2.4); null if none. */
const TagInfo *incomplete_held(const SemType *type, bool whole) {
    if (type->kind == SemKind::Tag) {
        return whole && undefined_c_tag(*type->tag) ? type->tag : nullptr;
    }

    for (const SemType *part : type_parts(type)) {
        if (const TagInfo *held = incomplete_held(part, type->kind == SemKind::Array)) {
            return held;
        }
    }

    return nullptr;
}

bool Checker::report_incomplete(const SemType *type, const Loc &loc, bool whole) {
    const TagInfo *held = type != nullptr ? incomplete_held(_types.without_quals(type), whole) : nullptr;

    if (held != nullptr && generated_c_name(_program, without_keyword(held->name))) {
        warning(loc, untold_tag_message(*held));
    } else if (held != nullptr) {
        error(loc, incomplete_c_tag_message(*held));
    }

    return held != nullptr;
}
```

`untold_tag_message(tag)`, beside `incomplete_c_tag_message`, gives the warning text of `## Architecture Decisions`.

`check_unread`, which the operand of `&`, `sizeof`, `alignof` and `typeof` and the object of `.`, `->` and `?.` go through in place of `check_expr`:

```cpp
const SemType *Checker::check_unread(Expr *expr) {
    const Expr *outer = std::exchange(_unread, expr != nullptr ? strip_parens(expr) : nullptr);
    const SemType *type = check_expr(expr);
    _unread = outer;

    return type;
}
```

The value rule in `check_expr`, after `expr->sem = compute_type(expr);`:

```cpp
// A value C reads needs its type complete (spec 2.4): `*p`, a call's result, an `extern` variable's.
bool value = (expr->kind == ExprKind::Unary && expr->op == "*") || expr->kind == ExprKind::Call ||
             (expr->kind == ExprKind::Name && declared_only_object(expr->name));

if (value && expr != _unread) {
    report_incomplete(expr->sem, expr->loc);
}
```

`declared_only_object(path)`, a free function in `check_expr.cpp`: a C variable (`path.c_decl` of kind `CKind::Variable`), or a Cove variable whose declaration's group (`path.sym->decl`, or `path.local.decl`) has `STORAGE_EXTERN` and no initializer. A non-`extern` variable's declaration has been reported already.

---

## Ordered Implementation Steps

1. **[src/sema/types.h](src/sema/types.h), [src/sema/types.cpp](src/sema/types.cpp):** declare `undefined_c_tag` after `is_record` (line 284) with the doc comment of `## Public API`, and define it after `is_record` (line 973). Check: `make` compiles.
2. **[src/sema/lookup.h](src/sema/lookup.h), [src/sema/lookup.cpp](src/sema/lookup.cpp):** declare `PrintedTag`, `printed_c_tag` and `generated_c_name` after `exported_c_symbol` (line 40); `printed_c_tag`'s doc comment gives the two kinds of symbol and the reach of `## Architecture Decisions`. Define them after `exported_c_symbol`, with `own_c_tag` in the anonymous namespace, as `## Internal Structure` gives; include `collect.h` for `printed_symbols`. In `struct_reference_type` (line 88): when `name.by_c_name`, return `types.tag_type(*name.c_tag)`; when `in_file` is null or declared-only, take `printed_c_tag(…).tag` before `find_c_tag`.
3. **[src/sema/resolve.cpp](src/sema/resolve.cpp):** in `resolve_tag_reference` (line 436), replace lines 449–457 with the code of `## Internal Structure`, followed by the unchanged `sym == nullptr` branch. Extend its doc comment ("Resolve `struct X`: …") with "or the Cove type the module's generated C defines under its C name (printed_c_tag)". In `check_c_tag` (line 859), record no problem when `generated_c_name(_program, path.segments[0].name)`, beside the `is_reserved_c_name` test, and add "or a generated C name (generated_c_name)" to its doc comment where it names `__`.
4. **[src/sema/collect_impls.cpp](src/sema/collect_impls.cpp):** in `resolve_impl_struct` (line 151), in the branch at line 191, when `in_file` is null or declared-only, call `printed_c_tag(program, module, program.types, TagKind::Struct, name)` first. When it finds one, set `impl.head` to its owner and `impl.target.by_c_name`, and return `struct_behind(*owner)`, as `impl Owner` resolves.
5. **[src/sema/check_type.cpp](src/sema/check_type.cpp):** in `lower_tag` (line 343), first: a `by_c_name` path lowers to `_types.tag_type(*tag->name.c_tag)`. In `view_in` (line 449), replace lines 459–460 with the code of `## Internal Structure`. Rewrite `view_in`'s doc comment ([src/sema/check_internal.h:400](src/sema/check_internal.h#L400)): "each C tag in it with no definition (undefined_c_tag) is the definition `module`'s C reads: its C file's, else the Cove type its generated C defines under the tag's name (printed_c_tag)".
6. **[src/sema/check_expr.cpp](src/sema/check_expr.cpp), [src/sema/check_internal.h](src/sema/check_internal.h), [src/sema/check.cpp](src/sema/check.cpp):** add `incomplete_held`, `report_incomplete`, `untold_tag_message`, `check_unread`, `declared_only_object` and the member `const Expr *_unread = nullptr;` as `## Internal Structure` gives. Then the uses:
    - member and size: at lines 632 and 1913, replace the `c_declared_only` test and its `error` with `report_incomplete` of the measured type, and of `target` at the member's place; `find_member` (line 1811) and `sizeof_type` (line 626) check their operand with `check_unread`, and `unary_type` (line 897) the operand of `&`; `check_base_exprs` in `check.cpp` (line 378) checks `typeof_expr` with it;
    - values: the rule of `## Internal Structure` in `check_expr` (line 136);
    - objects: in `check_group` (`check.cpp` line 117), after `decl->sem = decl_type(decl);`, `report_incomplete(decl->sem, decl->name.loc, object)`, where `object` is a declaration that is no function, no typedef, and no `extern` without initializer; in `check_definitions` (line 77), for a definition, each parameter's `param_type` at its name and the result at the function's name; in `cast_type` (line 2163), a compound literal's type at its `(`;
    - pointer steps: `report_pointer_step(operand, loc)` reports the pointee of an operand that is a pointer after decay; call it in `binary_type` for `+` and `-` on both operands, in `index_type` after the decay (line 1773) on both, in `unary_type` for `++` and `--`, in `operand_type` for `PostIncDec`, and in `assign_type` for `+=` and `-=` on the target;
    - `incomplete_c_tag_message` (line 2040): the new text when `!tag.c_declared_only`; its doc comment in `check_internal.h:228` names both reasons. In `sizeof_type`'s doc comment (line 622), "a C tag the module's C file only declares" becomes "a C tag with no definition the module's C reads".
    Check: `grep -n "c_declared_only" src/sema/check_expr.cpp` finds only the line in `incomplete_c_tag_message`.
7. **Tests:** create the tests of `## Expected Behaviour`. Write each `expected.txt` from the contract there, in the order cove prints, each path relative to the directory, then run cove and compare; a difference is a defect of steps 1–6, not of the expected file.
8. **Documentation:** the edits of `## Documentation Impact`.
9. **Build and test:** `## Verification`.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/types.h` |
| Modify | `src/sema/types.cpp` |
| Modify | `src/sema/lookup.h` |
| Modify | `src/sema/lookup.cpp` |
| Modify | `src/sema/resolve.cpp` |
| Modify | `src/sema/collect_impls.cpp` |
| Modify | `src/sema/check_type.cpp` |
| Modify | `src/sema/check_expr.cpp` |
| Modify | `src/sema/check.cpp` |
| Modify | `src/sema/check_internal.h` |
| Create | `tests/diagnostics/c_tag_undeclared/main.cove` |
| Create | `tests/diagnostics/c_tag_undeclared/lone.cove` |
| Create | `tests/diagnostics/c_tag_undeclared/named.cove` |
| Create | `tests/diagnostics/c_tag_undeclared/handle.h` |
| Create | `tests/diagnostics/c_tag_undeclared/shape.h` |
| Create | `tests/diagnostics/c_tag_undeclared/expected.txt` |
| Create | `tests/run/c_tags_cove_defined/main.cove` |
| Create | `tests/run/c_tags_cove_defined/ring.cove` |
| Create | `tests/run/c_tags_cove_defined/handle.h` |
| Create | `tests/run/c_tags_cove_defined/expected.txt` |
| Modify | `docs/spec/2-modules.md` |
| Modify | `docs/rationale/c-headers.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/c-headers.md` |
| Modify | `.agents/ssot/README.md` |

---

## Expected Behaviour

### Diagnostics: `tests/diagnostics/c_tag_undeclared/`

`handle.h`:

```c
// A C header for the c_tag_undeclared test: it only declares struct handle_s, which module named defines in Cove.
struct handle_s;
```

`shape.h`:

```c
// A C header for the c_tag_undeclared test: it only declares struct shape, and declares a function that returns one
// and a variable of it, which C allows in declarations.
struct shape;
struct shape made(void);
extern struct shape outside;
```

`named.cove`:

```cove
// Defines by their C names struct named_s, which no header declares, and struct handle_s, which handle.h only
// declares; main's C reads both, lone's neither (spec 2.4). Box, Pair and split give main generated C names to write
// (spec 3.6, 8.5).
struct [[export("named_s")]] Named {
    int value;
}

struct [[export("handle_s")]] Handle {
    int fd;
}

struct Box<T> {
    T v;
}

struct [[export("boxy")]] Pair<T> {
    T a;
}

(int, int) split(int v) {
    return v, v;
}
```

`lone.cove`:

```cove
// Its C file only declares struct handle_s, and its generated C reads no Cove type that defines it or struct named_s,
// unlike main's, so both are incomplete here (spec 2.4).
import c "handle.h";

int handle_fd(struct handle_s *h, struct named_s *n) {
    return h->fd + n->value;
}
```

`main.cove`:

```cove
// A C tag that neither a header of the module's C file nor a Cove type of its generated C declares is a new,
// incomplete type, as in C: every use that needs it complete is an error, whatever its name. One that a Cove type
// defines by that C name is that type, also where a header only declares it, and one with the form of a generated
// C name is left to the C compiler (spec 2.4, 3.6).
import c "shape.h";
import lone;
import named;

struct node *first(void) {
    return nullptr;
}

int by_value(struct node n) {
    return 0;
}

int uses(struct node *p, union cell *u, struct __va_list_tag *q, struct named_s *s, struct handle_s *h) {
    struct node *same = p;
    struct node *at = &*p;
    struct node local;
    struct node pair[2];

    (void)p->next;
    (void)p.next;
    (void)p?.next;
    (void)sizeof(*p);
    (void)alignof(struct node);
    (void)u.v;
    (void)q.gp_offset;
    (void)(p + 1);
    (void)p[1];
    ++p;
    p -= 1;
    (void)*p;
    (void)(struct node){};
    (void)made();
    (void)outside;

    return same == at ? s.value + h.fd : 0;
}

int generated(struct named__Box__int *b, struct boxy__int *x) {
    struct named__split__ret both;

    return b.v + x.a;
}

int main(void) {
    return uses(first(), nullptr, nullptr, nullptr, nullptr) + lone::handle_fd(nullptr, nullptr);
}
```

Below, NEW stands for `is incomplete here: neither a header of this module's C file nor a Cove type its C reads declares it, so C reads it as a new, incomplete type (spec 2.4)`, DECLARED for `is incomplete here: this module's C file declares it but does not define it; no header of the program defines it (spec 2.4)`, and UNTOLD for `is complete here: its name has the form of a C name the generated C makes for an instance, a copy or a results struct (spec 3.6, 8.5), which Cove does not look up, so the C compiler checks it`.

| # | Line | Diagnostic | Test |
|---|---|---|---|
| 1 | `int by_value(struct node n)` | `error: 'struct node'` NEW, at `n` | diagnostics |
| 2 | `struct node local;` | the same, at `local` | diagnostics |
| 3 | `struct node pair[2];` | the same, at `pair` | diagnostics |
| 4 | `p->next`, `p.next`, `p?.next` | the same, each at `next` | diagnostics |
| 5 | `sizeof(*p)`, `alignof(struct node)` | the same, at `sizeof`, at `alignof`; none at `*` | diagnostics |
| 6 | `u.v` | `error: 'union cell'` NEW, at `v` | diagnostics |
| 7 | `q.gp_offset`, on every target | `error: 'struct __va_list_tag'` NEW, at `gp_offset` | diagnostics |
| 8 | `p + 1`, `p[1]`, `++p`, `p -= 1` | `error: 'struct node'` NEW, at `+`, `[`, `++`, `-=` | diagnostics |
| 9 | `(void)*p;` | the same, at `*` | diagnostics |
| 10 | `(struct node){}` | the same, at the literal's `(` | diagnostics |
| 11 | `made()` | `error: 'struct shape'` DECLARED, at the call's `(` | diagnostics |
| 12 | `outside` | the same, at `outside` | diagnostics |
| 13 | `struct named__split__ret both;` | `warning: Cove cannot tell whether 'struct named__split__ret'` UNTOLD, at `both` | diagnostics |
| 14 | `b.v` | `warning: Cove cannot tell whether 'struct named__Box__int'` UNTOLD, at `v` | diagnostics |
| 15 | `x.a` | `warning: Cove cannot tell whether 'struct boxy__int'` UNTOLD, at `a`: `boxy` is a generic's C name | diagnostics |
| 16 | `lone.cove` `h->fd` | `error: 'struct handle_s'` DECLARED, at `fd` | diagnostics |
| 17 | `lone.cove` `n->value` | `error: 'struct named_s'` NEW, at `value`: lone's C does not read `named`'s types | diagnostics |
| 18 | `struct node *same = p;`, `&*p`, `same == at` | none: a pointer, and an address, need no members | diagnostics |
| 19 | `s.value`, `h.fd` in `main.cove` | none, and no "not visible" warning: `struct named_s` is `named::Named`, `struct handle_s` is `named::Handle` in main, whose C reads them | diagnostics |
| 20 | `cove check --index main.cove` | `struct named_s` in `uses` is a use of `Named` in `named.cove`; hover on `s` shows `Named *` | manual |

### Run: `tests/run/c_tags_cove_defined/`

`handle.h`:

```c
// A C header for the c_tags_cove_defined test: it only declares struct handle_s, which module ring defines in Cove.
struct handle_s;
struct handle_s *open_handle(void);
```

`ring.cove`:

```cove
// Defines in Cove the C tags main writes: handle_s, which handle.h only declares, ring_node, which no header declares,
// and Plain and Wide by their C names. ring and main import each other, so one types header holds their types (spec
// 2.3, 7.4).
import main;

struct [[export("handle_s")]] Handle {
    int fd;
}

struct [[export("ring_node")]] RingNode {
    int value;
}

struct Plain {
    int v;
}

typedef struct {
    int w;
} Wide;

Handle the_handle = { 7 };

[[export("open_handle")]] Handle *make_handle(void) {
    return &the_handle;
}
```

`main.cove`:

```cove
// A C tag that a header only declares, or that no header declares, is the Cove type that defines it by that C name
// where the module's generated C reads that type, here across an import cycle: a struct by its export name or its
// mangled name, a typedef's struct by the typedef's, also as an impl's head (spec 2.3, 2.4, 7.4).
import c "handle.h";
import ring;
import std::io;

impl struct ring_node {
    int doubled() const {
        return self.value * 2;
    }
}

int main(void) {
    struct handle_s *h = open_handle();
    ring::RingNode node = { 5 };
    struct ring_node *r = &node;
    ring::Plain plain = { 3 };
    struct ring__Plain *p = &plain;
    struct ring__Wide wide = { 2 };

    io::printf("%d %d %d %d %d %d %d\n", h->fd, open_handle().fd, r.value, p.v, (int)sizeof(struct ring_node),
               r.doubled(), wide.w);

    return 0;
}
```

`expected.txt`: `7 7 5 3 4 10 2`.

| # | Case | Today | After | Test |
|---|---|---|---|---|
| 21 | `h->fd`, `struct handle_s` written | false incomplete error | `7` | run |
| 22 | `open_handle().fd`, the header's declared-only type | false incomplete error | `7`, through `view_in` | run |
| 23 | `r.value`, an export name across the cycle | silent | `5`, typed | run |
| 24 | `p.v`, a mangled C name | silent | `3`, typed, no warning | run |
| 25 | `sizeof(struct ring_node)` | silent | `4` | run |
| 26 | `r.doubled()`, `impl struct ring_node` | `unknown struct` error | `10` | run |
| 27 | `wide.w`, the tag the self-referential-tagless-types plan gives `Wide` | silent | `2`, typed | run |
| 28 | `make test` | passes | passes: std's and the tests' opaque handles are used through pointers only | all |

---

## Verification

Run every build and test under the guarded-run rules: one heavy job at a time, each under `flock` on the coordinator's lock.

- `make` builds `build/debug_checked/cove`; `make lint` passes.
- `tests/diagnostics/c_tag_undeclared`, `c_tag_declared_only`, `c_tag_definitions`, `c_header_incomplete_tag`, `c_name_clashes` and `macro_calls` pass as `check_diagnostic` in `tests/run.sh` runs them.
- `tests/run/c_tags_cove_defined` prints `7 7 5 3 4 10 2` with the `STRICT_C` flags of [tests/run.sh:124](tests/run.sh#L124).
- `tests/diagnostics/c_tag_undeclared` prints the same `expected.txt` with `--cflag --target=aarch64-linux-gnu` and with `--cflag --target=riscv64-linux-gnu` (row 7 on every target).
- Case 20 by hand: `cove check --index main.cove` in the diagnostics test directory. With `warn_unused_imports` on, `cove check` of the run test reports no unused import.
- `tests/project/test_vscode.sh` passes, as `check_project` runs it, since `NamePath::sym` now names another module's tag or typedef from a written tag.
- A warm `cove check` of `tests/std` takes no longer than before the change, within noise: `printed_c_tag` runs only for a tag without a definition in its module's C file, and `generated_c_name` only for a use being reported.
- `make test` passes.
- Size, against the commit the branch starts from: `git diff <start> -- src | grep '^+' | grep -v '^+++' | grep -cvE '^\+\s*(//|/\*|\*|$)'` is at most 130, and `git diff <start> -- src | grep '^+' | grep -vc '^+++'` at most 240. With the new test files staged (`git add -N tests/diagnostics/c_tag_undeclared tests/run/c_tags_cove_defined`), `git diff <start> -- tests | grep '^+' | grep -vc '^+++'` is at most 200.

---

## Documentation Impact

Every prose edit follows [WRITING.md](WRITING.md). Fragments only; no new whole-file `cove` block.

- [docs/spec/2-modules.md](docs/spec/2-modules.md), section 2.4, the bullet on `struct X` (line 114). After the `NotInCFile` sentence, add that where no header of the module's C file defines the tag, `struct X` names the Cove struct, union or enum whose C name (3.6), its own or its `[[export]]` name, is `X` and that the module's generated C defines: one of its import cycle or of a module it imports at any depth, also one without a tag that a typedef named `X` declares (7.4). Example: `struct node` for an imported `struct [[export("node")]] Node`. Then "A tag no header of the program declares is a new incomplete type, as in C: `struct node *next;`" becomes "A tag that neither declares …", and continues: every use C needs it complete for is an error at the use: a member, `sizeof`, `alignof`, an object or array of it, a pointer step over it, and a value of it other than the operand of `&`, `sizeof`, `alignof` and `typeof`; with the message of `## Architecture Decisions`. Then: a tag whose name has the form of a C name the generated C makes, a module's prefix or a generic's C name followed by `__` (`struct box__Box__int`, `struct num__parse__ret`), is not looked up; such a use warns that Cove cannot tell, and the C compiler checks it.
- The same section, the next bullet (line 115): after "Where the module's C file only declares the tag, it is incomplete there, as in C, also when a header of another module defines it", add: unless a Cove type that the module's generated C defines has it as its C name (above), which a value of the tag from a header's declaration then is. "a member access, `sizeof` or `alignof` of it is an error" becomes "each use the previous bullet lists is an error".
- [docs/rationale/c-headers.md](docs/rationale/c-headers.md), the paragraph at line 41: add three sentences. A tag that nothing the module's C reads declares is a new, incomplete tag, as in C, so Cove reports each use that needs it complete where C would, rather than at the build. A Cove type that the generated C defines under a tag's name is what C reads, so Cove reads it too. An instance's, a copy's or a results struct's C name is made only while the C is printed, so Cove leaves such a tag to the C compiler and says so.
- [ARCHITECTURE.md](ARCHITECTURE.md), item 3: the sentence ending "one no header declares keeps C's meaning." (`grep -n "one no header declares keeps C's meaning" ARCHITECTURE.md`). Before `check_c_tag`, `resolve_tag_reference` binds a tag whose module's C file has no definition of it to the Cove tag or typedef `printed_c_tag` finds by its C name, in the types headers the module's C reads (`Program::includes_types_of`), setting `NamePath::sym`, `c_tag` and `by_c_name`; `resolve_impl_struct` binds an impl head the same way; `check_c_tag` records no finding for a generated C name (`generated_c_name`).
- The same file, item 4: "maps each C tag another module's C file only declares" becomes "maps each C tag with no definition (`undefined_c_tag`: one a C file only declares, or one nothing declares)", and "to the definition `module`'s C file reads (`c_tag_in`)" becomes "to the definition `module`'s C reads: its C file's (`c_tag_in`), else a Cove type's (`printed_c_tag`)". "a member, `sizeof` or `alignof` of a tag the module's C file only declares is the error `incomplete_c_tag_message`" becomes "each use of a C tag with no definition that needs it complete is the error `incomplete_c_tag_message` (`report_incomplete`: members, sizes, objects, pointer steps and values, a value not read under `check_unread`), or, for a generated C name, a warning that Cove cannot tell".
- [.agents/ssot/c-headers.md](.agents/ssot/c-headers.md):
    - Decisions, a new paragraph: "Undeclared C tags (user decisions, 2026-12-17, case 12 of `plans/implemented/clang-own-records.md`): Cove reports a member access through a C tag that nothing in the program declares or defines, for every such tag, with an exact message at the use; also every other use that needs the tag complete (a variable or field by value, pointer arithmetic, the value of `*p`, a compound literal, `sizeof`, `alignof`). Impl heads bind Cove types by their C names, as written tags do. A tag with a generated C name of the program (a module prefix followed by `__`) is not looked up: Cove warns that it cannot tell and leaves it to the C compiler; this replaced binding instances, copies and results structs by their C names, which would have cost about 160 lines (`plans/implemented/incomplete-tag-access.md`)."
    - Plan choices, line 20: "a tag no header declares keeps C's meaning" becomes "a tag no header of the module's C file defines names the Cove type whose own or `[[export]]` C name it is, where the module's generated C defines one; a tag nothing declares is a new incomplete tag".
    - Plan choices, a new bullet: incomplete C tags and Cove types by C name (`plans/implemented/incomplete-tag-access.md`). One rule for a C struct or union with no definition the module's C reads (`undefined_c_tag`), at each use that needs it complete, a value not read under `&`, `sizeof`, `alignof`, `typeof` or as a member's object. `printed_c_tag` finds Cove tags and typedef-named tagless tags in the types headers the module's C reads. A generated name is one that starts with a module's prefix, or with the C name of a generic or of a function with several results, followed by `__`, and that no Cove type has as its C name; the `[[export]]` names of generics are counted, since their instances and copies start with them.
    - Known gaps: delete the last line, "A member access through a tag no header of the program declares, …", which this plan closes (`grep -n "incomplete-tag-access" .agents/ssot/c-headers.md`). Add one line, from `## Non-Goals`: Cove tags declared and never defined.
- [.agents/ssot/README.md](.agents/ssot/README.md), the C headers line (line 32): add "a C tag with no definition the module's C reads is incomplete, each use needing it complete an error, a generated C name a cannot-tell warning; Cove types bind by their C names".

No other page states the rule: `docs/tour.md`, `docs/from-c.md` and the README describe no incomplete tags.

---

## Potential Challenges

- **A header-defined tag must never count as undefined.** `undefined_c_tag` relies on `fields_state == Built` for every C struct or union a header defines. `HeaderReader::tag_of` sets it before the fields ([src/sema/c_headers.cpp:2240](src/sema/c_headers.cpp#L2240)), and so does the header cache's reader ([:3179](src/sema/c_headers.cpp#L3179)). `make test` and the std runs check it.
- **New errors in existing code.** std and the tests may step a pointer to a declared-only tag or read one by value. `make test` shows each; a hit is a real C error, which the C compiler would also report.
- **`NamePath::sym` set from a written tag to a typedef.** `lower_tag` takes `c_tag` first; the printer prints the typedef's C name, which is the tag's (`struct main__Me`); `TypeOrder::add_named_dep` needs the typedef first, which declares the tag. The index and unused imports read it as a use of the typedef. `test_vscode.sh` and the run test show any reader that expects a tag symbol.
- **A module prefix met by a C header's own tag.** A C name may hold `__`, so a header could declare `struct main__x` without defining it. That tag then also gets the warning, which is true: Cove cannot tell what the generated C makes of it.
- **Order of `expected.txt`.** Modules are checked in build order, so `lone.cove`'s errors may come before `main.cove`'s.

---

## Critical Files

- [src/sema/check_expr.cpp:625](src/sema/check_expr.cpp#L625) (`sizeof_type`), [:1810](src/sema/check_expr.cpp#L1810) (`find_member`), [:2040](src/sema/check_expr.cpp#L2040) (`incomplete_c_tag_message`): the rule this plan widens, the precedent.
- [src/sema/lookup.cpp:253](src/sema/lookup.cpp#L253) (`exported_c_symbol`), and `bind_export_name` in [src/sema/resolve.cpp:832](src/sema/resolve.cpp#L832): the precedent for binding by C name (`NamePath::by_c_name`).
- [src/sema/check_c_names.cpp:39](src/sema/check_c_names.cpp#L39) (`prints`) and [src/program.h:387](src/program.h#L387) (`includes_types_of`): which modules' generated C reads a Cove type.
- [src/sema/collect.cpp:652](src/sema/collect.cpp#L652) (`claim_symbol_names`, `printed_symbols`) and [docs/spec/8-generics.md:128](docs/spec/8-generics.md#L128): the C names the program prints.
- [src/sema/resolve.cpp:436](src/sema/resolve.cpp#L436) (`resolve_tag_reference`), [:859](src/sema/resolve.cpp#L859) (`check_c_tag`); [src/sema/collect_impls.cpp:151](src/sema/collect_impls.cpp#L151) (`resolve_impl_struct`).
- [src/sema/check_type.cpp:343](src/sema/check_type.cpp#L343) (`lower_tag`), [:449](src/sema/check_type.cpp#L449) (`view_in`), [:304](src/sema/check_type.cpp#L304) (`unusable_type_argument`'s completeness test).
- [plans/self-referential-tagless-types.md](plans/self-referential-tagless-types.md): the tag a typedef's tagless struct takes, which `own_c_tag` finds.
- [tests/diagnostics/c_tag_declared_only/](tests/diagnostics/c_tag_declared_only/) and [tests/diagnostics/c_name_clashes/main.cove](tests/diagnostics/c_name_clashes/main.cove) (the `handle_s` pattern).

---

## Non-Goals

- **Binding generated names.** Instances, copies and results structs written by their C names are not bound; each use that needs them complete warns that Cove cannot tell.[^not-bound] An impl head written so keeps today's `unknown struct` error, and a type argument written so keeps `unusable_type_argument`'s, which a copy needs in every module (spec 8.3).
- **A Cove struct declared and never defined** (`struct Fwd;`). It keeps the C compiler's error.[^cove-forward]
- **Enums without a definition** other than declared-only ones keep today's handling.[^enums]
- **A note at the tag's declaration,** as C's `forward declaration of 'struct node'`. The error stands at the use, as the existing rule's does.

---

## Notes

[^silent]: `find_member` returns `MemberLookup::Outcome::Incomplete` when `fields_of` gives no fields, and `member_type` turns it into `_types.unknown()`, which `TypeTable::unknown` documents as the type an error that Cove or the C compiler reports leaves. For a tag nothing declares, no error has been reported, so later checks of that value stay silent too. Probe on `feature/clang-own-records` (1a78c877): `cove emit` of `struct node *p; (void)p->next; (void)sizeof(struct node); struct __va_list_tag *q; (void)q.gp_offset;` prints nothing; `cove build` gives `incomplete definition of type 'struct node'`, `invalid application of 'sizeof' to an incomplete type`, and `incomplete definition of type 'struct __va_list_tag'`.

[^enums]: A C enum's TagInfo never has `fields_state == Built`, as `tag_of` builds fields only for structs and unions, so the fields test cannot tell a defined enum from an undefined one. An enum's completeness is its underlying type (spec 7.4), which `TagInfo::underlying` already reports. Only a declared-only enum keeps today's `sizeof` error, through `c_declared_only`.

[^cove-forward]: A Cove `struct Fwd;` may carry an `[[export("x")]]` name that a header defines as `struct x { int a; }`. C then reads it as complete: a probe of `Fwd *f = (Fwd *)&v; f->a` with such a header prints `4`. Counting Cove's undefined tags would need the reverse mapping, from a Cove tag to a header's definition by its C name, at resolution and in `view_in`, plus a third reason in the message. The user's decisions cover C tags, which this one is not.

[^unread]: clang 20 with `-std=c23` on a `struct node` nothing defines: `(void)*p;` and `*p;` give `incomplete type 'struct node' where a complete type is required`; `&*p` and `extern struct node ext;` with `&ext` compile; `p + 1`, `p - q`, `++p` and `p += 1` give `arithmetic on a pointer to an incomplete type`; `p[1]` and `&p[1]` give `subscript of pointer to incomplete type`. A call of `struct node ret(void);` gives `calling 'ret' with incomplete return type`, `(struct node){ 0 }` gives `variable has incomplete type`, and `struct node (*pa)[2];` gives `array has incomplete element type`; the prototypes `void take(struct node n);` and `struct node ret(void);` compile. A member access and `sizeof` check their operand through `check_unread`, so `sizeof(*p)` and `(*p).next` are reported once each, as clang does, and `tests/diagnostics/c_tag_declared_only` keeps its expected lines.

[^message]: "Neither a header of this module's C file nor a Cove type its C reads" is exact in every case that reaches the error. A Cove type in reach would have been bound, and a header of the module's C file would have given a declared-only or complete tag. It also holds where another module's header declares the tag: that case is already the `NotInCFile` error at the tag's name, and the module's C still reads a new tag. clang's own records (spec 2.4) are not in C's scope under their tag names, so `struct __va_list_tag` written in Cove is a new tag too, as the C compiler's `forward declaration` note at the Cove line shows.

[^reach]: The backend includes into each module's `.c` its import cycle's types header, which includes the types headers of every component it imports, at any depth. A Cove struct, union or enum, and a typedef with its tag, is defined in its cycle's types header (spec 7.4), so its C tag is in scope exactly where `includes_types_of(module.component, sym.module->component)` holds. Probe: module `a` with `struct [[export("node")]] Node { int v; }`, and `main` that imports `a` and writes `struct node *p = (struct node *)&n; printf("%d\n", p->v);`, builds and prints `3`, with no diagnostic. Outside that reach the module's C reads a new, incomplete tag, so the error's text holds there too.

[^two-places]: Written tags and values of C declarations reach a module by two paths. A written tag is bound per spelling module at resolution (`NamePath::c_tag`, now also `NamePath::sym`). A type from a header's declaration, or from another module, is read into the module being checked by `view_in`. `lower_tag` cannot apply `view` itself, because `decl_type` caches the lowered type of a declaration whichever module's check lowers it first. A false error today shows both paths: with a header's `struct handle_s; struct handle_s *mk(void);` and a Cove `struct [[export("handle_s")]] Handle { int fd; }`, `struct handle_s *h = mk(); h->fd` and `mk()->fd` are each reported as incomplete, although the program builds.

[^generated]: The user's form is a module prefix followed by `__`. A generic with an `[[export("boxy")]]` name prefixes its instances and copies with `boxy__` (spec 8.5, generic-c-names in `.agents/ssot/`), and a function exported as `parse` with several results has the results struct `parse__ret`, so those C names are counted too; without them `struct boxy__int` would get the error although the generated C may define it. An `[[export]]` name holds no `__`, so `X__` after one is always a generated form. A Cove type's own C name, such as `ring__Plain`, starts with a module prefix as well; it is the program's own name, bound where the module's C reads its types and the new error elsewhere, which is exact.

[^not-bound]: Instances and copies get their C names while the backend prints them (`Instances::register_instance`, `claim_copy`), after the checker has run, and copies made inside other copies exist only there; an instance is defined only in the files that spell it, a copy's results struct only where the copy is printed. Binding such names meant reading the type arguments back from the name and making the backend define what was bound, about 160 lines. The user chose to leave them to the C compiler, with the warning (2026-12-17).

---

## Implementation Notes

- **`printed_c_tag` walks the imports (deviation).** The plan gives `printed_c_tag(program, module, types, kind, name)` with a reach test of `Program::includes_types_of`. `struct_reference_type`, which step 2 has call it, gets no `Program`: it and the impl-head family above it (`head_type`, `named_head_type`, `typedef_type`, `impl_head_type`, `typedef_head_type`) take a `TypeTable`, and threading a `Program` through all of them and their five callers would cost about 30 lines. So `printed_c_tag(module, types, kind, name)` walks the modules `module`'s imports reach at any depth. That set is exact: an import cycle is strongly connected, so the modules its imports reach are exactly those of the components whose types headers `includes_types_of` gives. Only the three binding sites and `view_in` call it.
- **An impl head naming a typedef's tagless struct.** `impl struct a__Wide`, for `typedef struct { int w; } Wide;` in `a`, finds the typedef, which `struct_behind` does not follow, as `impl Wide` is itself an error (`'Wide' is not a struct`). Returning null without an error left the resolver reading the impl's unset symbol (a UBSan report). It is now the error `'struct a__Wide' is the struct typedef 'Wide' declares without a tag, which an impl cannot name; give the struct a tag (spec 3)`, recorded among the ssot's plan choices.
- **`p - q` and `p[i]` report once.** `binary_type` and `index_type` report the step over the first operand that is a pointer, not over both, so `p - q`, with both pointers to one incomplete tag, gives one diagnostic; errors at one place are deduplicated, but warnings are not.
- **Order of `expected.txt`.** cove checks `main` before `lone`, so lone's two errors come last; the rest is the plan's table as written, on the host and with `--target=aarch64-linux-gnu` and `--target=riscv64-linux-gnu`.
- **`compose_fields` gains two errors.** `compose opaque o;` and `compose struct opaque o2;` hold a tag the module's C file only declares by value, so each member is now also the incomplete-tag error at its name, beside the compose error at its type. Both are true, and C reports the member too; its `expected.txt` takes them.
- **Hover.** Case 20 by hand: `cove check --index main.cove` records `struct named_s` in `uses` as a use of `Named` (`named.cove:4:30`) and `struct handle_s` of `Handle`; the parameter's type shows as `struct Named *`, as `describe_type` spells every Cove struct, not `Named *`. In the run test, `struct ring__Wide` is a use of the typedef `Wide`.
- **Unused imports.** `cove check --warn-unused-imports` of a scratch `main` whose only use of module `a` is `struct node *` for `a`'s `struct [[export("node")]] Node`, and `impl struct node *`, reports nothing: the by-C-name binding marks the import. In the run test, ring's `import main` is reported as unused, which it is: it only closes the cycle the test needs.
- **Size (user decision 2026-12-17: the overrun is accepted).** `src/` adds 231 code lines (budget 130) and 381 in all (budget 240); the tests add 271 (budget 200). The code follows the plan's sketches one to one; the overrun is the plan's estimate, about 120, undercounting its own sketches, whose braces and continuation lines the formula counts (about 178 before the audit), the `struct_reference_type` binding (6), the typedef-head error (5) and the audit's fixes below (about 55, and about 100 test lines). The code was kept as sketched, as no shorter shape keeps one statement per line. User decision 2026-12-17: the overrun is accepted at these counts and those of the round-5 folds, after which `src/` adds 253 code lines and 428 in all, the tests 333 (below).
- **Generated shapes only (user decision 2026-12-17).** This replaces the plan's widening and its module-prefix form: a generated C name starts with the C name, own or `[[export]]`, of a generic or of a function with several results, followed by `__`, and no Cove type has it as its C name. A tag that only starts with a module's prefix, `struct main__node`, which nothing generates, is the exact incomplete error; `c_tag_undeclared` pins it beside `struct named__Box__int` and `struct boxy__int`, which keep the warning.
- **Audit round 1, `typeof` lowered first.** `lower_type` checked a `typeof` operand with `check_expr`, and `check_expr` memoizes, so where a declaration was lowered before `check_group` reached it (a use above it, or another module's check), `typeof(*gp) *alias;` was a false error at `*`. Invariant: a `typeof` operand is never a value C reads, at whichever site types it first; both sites, `check_base_exprs` and `lower_type`, check it with `check_unread`, as the first to type it decides. Only `check_expr`'s value rule reads `_unread`. The test declares `alias` below a use.
- **Audit round 1, results lists.** `(struct node, int) pair(void);` passed silently and failed the build in the generated header, as `type_parts` gives no results list's members. Invariant: `incomplete_held` walks every member a type holds by value, an array's elements and a results list's members, as `view_in` walks a results list. Its readers are `report_incomplete`'s sites, so a call of such a function is reported too, as each translation unit that declares the function holds the struct.
- **Audit round 1, tests.** `c_tag_undeclared` now also pins a definition's result, `p++`, `p += 1`, `1 + p`, a Cove `extern` read and its address, the `typeof` above and the results list; `tests/errors/impl_typedef_tag` pins the impl-head error. The spec names the C names of functions with several results among generated names, and the rationale no longer says a results struct's name exists only once printed.
- **Audit round 2** found no BLOCKING item. Its FOUND LATER item, a call under `typeof`, is the next note.
- **A call under `typeof` (user decision 2026-12-17).** `typeof(made()) *x` is the incomplete error at the call, as clang reports it: both `typeof` sites check their operand with `check_typeof`, which reads a call (`check_expr`) and leaves any other operand unread (`check_unread`). `made().x` and `sizeof(made())` keep one error each, the member's and the size's, as their operand stays unread. A value Cove reports is unknown afterwards, so `typeof(made()) m;` is one error, at the call, not also at `m`, as with clang. Written test first, `c_tag_undeclared` pins all four; the known gap is gone from `.agents/ssot/c-headers.md`.
- **Audit round 3, block-scope forward declarations (regression).** `struct ma;` in a block, then `struct mb { struct ma *pa; }` and `struct ma { int x; }` there, made `two.pa->x` a false error, as the resolver kept only definitions as local tags, so `struct ma *pa` lowered to the shared C tag nothing declares. Invariant: a block-scope `struct X;` without declarators is a tag of its block (`resolve_group` records it in the block's tags), and a later definition in the same block completes it (`TagDecl::completed_by`), which `lower_tag` follows, so every reference in the block is one `TagInfo`, as in C (C23 6.7.2.3). A forward never completed lowers to a tag whose `def` has no body, which `fields_of` gives no fields, as a Cove tag never defined has none; `undefined_c_tag` does not count it, so it is left to the C compiler, as the plan's Non-Goals leave a file-scope `struct Fwd;`. Readers of `completed_by`: `lower_tag` only. `c_tag_undeclared` pins the mutual reference.
- **Audit round 3, imports used by C-name bindings.** `impl struct node` with an import of the module defining `struct [[export("node")]] Node`, and `c_open()->fd` where only `view_in` binds `struct handle_s` to an imported `Handle`, each warned that the import was never used, and a written tag reached through a second import marked only the module's own importers (`brings`). Invariant: a C tag bound to a Cove type by its C name marks each import that reaches the type's module (`defines_c_tag`, by `reaching`, as the types headers are included at any depth), unless the type is the module's own; `last` does so for written tags, `impl_head` for an impl head with `by_c_name`, and `find_unused_imports` for each module `view_in` recorded in `Program::c_tag_owners`, as `bound_impls` records the checker's finds. `tests/diagnostics/c_tag_import_uses` pins all three with `--warn-unused-imports`.
- **Audit round 3, a tag of another kind.** `union shape *u; u->side` beside a header's `struct shape`, or `union named_s` beside a Cove `struct named_s`, said nothing declares the tag, but C rejects it as a tag of another kind (`use of 'shape' with tag type that does not match previous declaration`). Invariant: the "nothing declares it" error is given only where no tag of the name, of any kind, is in the module's C; otherwise the error names the other kind's tag (`other_kind_tag`: the module's C file's, else a Cove type's). Only `report_incomplete` reads it; a declared-only tag is never checked, as its kind is the one declared. `c_tag_undeclared` pins both.
- **Audit cap.** The third round, the last, found the three items above, all present since round 1; they were fixed after it, test-first, so no reviewer has read the fixes: should they get another review round? — chose to fix rather than leave a regression on valid C and two wrong diagnostics open, with the plan's tests, the new cases, the reviewer's probes and the full `make test` passing. User decision 2026-12-17: one more review round, with these fixes as its first subject (round 5 audit, below).
- **Simplification pass (round 5).** `printed_c_tag` gives nothing where the module's C file defines the tag, in place of that test at its four callers; `view_in` records every owner, as `defines_c_tag` alone skips the module's own; `generated_c_name` reads `Symbol::is_type`. A pointer step Cove reports is unknown afterwards, as a reported value is: `report_pointer_step` returns whether it reported an error, and `report_incomplete` returns true for an error only, so a cannot-tell warning keeps the step's type and a member of a generated tag is looked up as before this plan. So `p[1].next`, `(p + 1)->next`, `(++p)->next`, `*p++` and `(p += 1)->next` are one error each, at the step, as clang has them, and `c_tag_undeclared` pins each. Not taken: `program.printed_names` in place of the scans. `printed_c_tag` runs where no `Program` is (`struct_reference_type`, first note), and in `generated_c_name` a lookup by prefix needs a find method and a loop over each `__` of the name, no shorter than the scan, and would see the instances the backend claims later. `p[0].x` reported once needed the error-only return, so the pass is no smaller: `src/` adds 231 code lines and 381 in all before the round, 234 and 392 after decisions 1 and 2, and 234 and 396 after the pass, whose doc comments say why a step is unknown; the tests add 283 lines (271 before).
- **Round 5 audit (user decision 2026-12-17: one more review round, the three post-cap fixes its first subject).** It found two BLOCKING items, fixed test first. A reference `struct X` in a block, used before the block defines X with no `struct X;` first (`struct mb { struct ma *pa; }; struct ma { int x; };`, `struct mc *pc; struct mc { … };`, `typedef struct item Item; struct item { … };`), was a false error on valid C: in C such a reference declares X in the block, which the definition completes. Invariant: a reference in a function that sees no tag X and that the module's C file does not declare is recorded in the innermost block, a member list's in the block around it, or in the block an earlier such reference declared X in (`BlockScope::declared_tags`), and a definition of X of the same kind in that block binds each (`NamePath::local`); with none, it stays the C tag nothing declares, so `struct node *p; p->next` stays the error. Readers: `resolve_tag` only. Second, this round's unknown value made a reported call of a function with several results unknown, so `return pair();` and `_, int k = pair();` gained false arity and destructuring errors; a results list now keeps its type. Advisory taken: a block-scope `struct X;` where the block has a tag X redeclares it, as in C, rather than starting a new tag (`p->nope` after it is reported again). Advisories left: a step over a generated tag warns at the step and again at its member (`b[1].v`), as the warning keeps the step's type; and `view_in` marks an import used where a C declaration's type binds a Cove type even if nothing needs the definition (a missed warning, as the ssot states). After its fixes `src/` adds 253 code lines and 428 in all, the tests 333.
