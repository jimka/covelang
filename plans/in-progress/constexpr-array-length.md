# File-Scope Constants Before Their Use — Implementation Plan

## Overview

A file-scope `constexpr` used as the length of a struct member's array gives C that does not compile. `constexpr size_t N = 4; struct S { int x[N]; }` gives clang's `use of undeclared identifier 'main__N'`. The types header defines `struct main__S`, and the module's `.c` defines `main__N` later ([src/backend/emit_c.cpp:1011](src/backend/emit_c.cpp#L1011)), or the module header does for a static a test names ([:760](src/backend/emit_c.cpp#L760)). The same cause breaks more than struct members: a constant used above its declaration in a function body or in another constant's initializer, and a constant in a typedef, in a generic struct's member or in an exported variable's array length.[^repro] The gap is recorded in [.agents/ssot/generated-c.md:19](.agents/ssot/generated-c.md#L19), and `fmt::BIG_LIMBS` works around it as a public enumerator ([lib/std/fmt.cove:858](lib/std/fmt.cove#L858)).

A constant whose initializer names a variable, `constexpr size_t N = sizeof(table) / sizeof(table[0]);`, also fails today, even in C's own order. The `.c` declares its statics ahead of all its definitions, so `static int counts[NAME_COUNT] = { 1 };` and `static size_t fill(int (*rows)[NAME_COUNT]);` below such a constant print before it.[^c-order] Spec 2.3 promises use before declaration, and the user decided on 2026-12-05 that such a constant keeps working, above its definition too.

The plan sorts file-scope `constexpr` objects into two kinds:

- A **types-header constant** is one whose type and initializer name only types, enum constants, C names and other types-header constants. It is defined in its import cycle's types header, as a node of `TypeOrder` ([src/backend/emit_c.cpp:104](src/backend/emit_c.cpp#L104)), after what it needs and before every definition that needs it. So it may be used anywhere: in a type definition, above its declaration, in a header declaration and in the copies of exported `inline` and generic functions.
- A **constant defined in place** is one whose type or initializer names a Cove function or variable, directly or through another constant. The `.c` defines it among its declarations, after the declarations and definitions it names and before every declaration and function body that names it. So it may be used anywhere in its module but in a type definition, which is an error that says why, as the types header comes before the `.c`.

The `.c`'s declarations become one ordered list. Name resolution records which functions and variables each file-scope declaration names (`Symbol::declaration_uses`). `emit_declarations` prints each entry after the entries it names, as `TypeOrder` orders types. Besides the prototypes and forward declarations it prints today, the list holds the definitions of the constants defined in place and of the variables that cannot be declared ahead: an array of unknown length and a variable whose type defines a tag. The module header orders its own declarations by the same walk. `place_constants` sorts the constants once every module is resolved, before the checker runs ([src/sema/resolve.cpp:1802](src/sema/resolve.cpp#L1802)). `TypeOrder` also reports a function or variable that a type definition names, which clang reports today as an undeclared identifier. The checker stops calling a types-header constant "static in its module" in the two places where the types header makes it visible. The C-name check counts a types-header constant as printed wherever its types header is read. `fmt::BIG_LIMBS` becomes a private constexpr again.

**Budget (hard): `src/` grows by at most 165 code lines and at most 240 lines in all** (insertions minus deletions, counted by the formula in `## Verification`; code lines are lines that are neither blank nor comments, lines holding only a brace included). The estimate is about 138 code lines and 204 in all.

**Budget raised (user decision, 2026-12-05): about 200 code lines and 335 in all**, measured from 4ce082b0 (the tip of `feature/pkg-versions`, which the branch was rebased on), for the full fixes of audit round 3's two regressions (Implementation Notes).


- `resolve.cpp`, about 54 code and 78 in all: the context and the recording about 24; deferring header warnings about 6; `place_constants` about 20; the rest in `printed_place`, `resolve_names` and the constructor.
- `emit_c.cpp`, about 69 code and 98 in all: `defined_constant` and `in_types_header` 7; the cycle message 5; the initializer and designator walk 4; `report_use` and its two calls 16; `defined_with_declarations` 8; the ordered walk in `emit_declarations` 20; its definition branch 5; the rest in `emit_declaration`'s conditions and `emit_top_level_group`.
- `symbols.h`, `collect.cpp`, `program.h`, the checker files and `check_c_names.cpp` together, about 15 code and 28 in all.

The second draft of this plan, about 92 code lines and 137 in all, left a constant defined in place where the `.c` prints it today and C's error for a use above it. The ordered list costs about 46 more code lines: the walk and `defined_with_declarations` (about 33), recording every file-scope declaration's names instead of only a constant's (about 6), and the split of `emit_declarations`' loop body (about 7). It also fixes uses that fail today without any constant: a static array of unknown length or a static without an initializer used above its definition. A Cove error at such a use would cost about 15 lines. It would still need this order for the C-order programs above, or reject them too.[^cost]

---

## Architecture Decisions

### Resolution records what each file-scope declaration names

The resolver's single path for an expression's name ([src/sema/resolve.cpp:1421](src/sema/resolve.cpp#L1421), `resolve_expr`'s `Name` case) is where it learns what a declaration names. That is the precedent: the resolver already tracks where the text it resolves is printed (`_printed`, `printed_place`, [:131](src/sema/resolve.cpp#L131)) for decisions that depend on the place.

While `resolve_definitions` ([:147](src/sema/resolve.cpp#L147)) resolves a file-scope function's or variable's group, not its body, the resolver keeps that symbol in `_declaring`:

- Each name bound to a Cove function or variable, constants included, is appended to `_declaring->declaration_uses`, marked `initializer` when it stands in the initializer.
- When `_declaring` is a constant, the first such name that is no constexpr object also sets `Symbol::object_use`. A call through `.` or `->` sets `object_use` to the member's name, as a method's symbol is known only to the checker. Such a call can only be a method or a function pointer member, and either keeps the constant in place.

After every module is resolved, `place_constants` gives each constant without an `object_use`, and whose named constants are types-header constants too, its group as `Symbol::type_group`. A constant that names an in-place constant takes over that constant's `object_use`, so its messages name the root. A constant met again while placing it counts as placed: a cycle is `TypeOrder`'s error.[^resolution]

### The `.c` and the module header print their declarations in dependency order

`emit_declarations` ([src/backend/emit_c.cpp:720](src/backend/emit_c.cpp#L720)) walks its module's symbols in source order, as it does today. Each symbol is printed once, after the module's symbols that its `declaration_uses` name have been printed, depth first:

- An entry that prints a definition waits for every name it uses.
- Any other entry, a prototype or a variable's declaration, waits only for the names in its type or signature, as its initializer is not printed there.

A definition is one of these:

- In the `.c`, what `defined_with_declarations` gives:
    - a constant defined in place that no test file names;
    - a variable of a type `has_unrepeatable_type` gives ([:691](src/backend/emit_c.cpp#L691)), exported ones too, whose header declaration `extern int main__primes[];` lacks the length.
- In the module header, a reached constant defined in place, as today.

`emit_top_level_group` skips what the `.c`'s declarations define. The code then prints function bodies and the other variable definitions in source order, and every name they use is declared or defined above them.

The `.c` now also declares ahead a static without an initializer, `static int tallies[3];`. C reads the repeat as a second tentative definition, which `-Wredundant-decls` accepts.

This is `TypeOrder`'s model applied to the module's declarations: one depth-first order by what each entry's printed text names, no rule per kind of use. Every place a constant defined in place is printed today keeps its rules and gains the order: the `.c`'s declarations, and the module header for a reached one.[^order]

### A cycle names the declaration met again

When the walk meets a symbol whose entry waits for what it names, the error is `'SPAN' cannot be declared: Cove cannot order it before the declarations its type or initializer names (spec 7.4)`, at its group. `TypeOrder` uses the same message for a constant's group met again. A type group or instance met again keeps `type definitions contain each other by value`. The node met again decides the message, so `constexpr int A = B + 1; constexpr int B = A + 1;` reports at `A`, its first in source order.

The message says that Cove cannot order the declarations, not that they are impossible, as two cases of [^order] are cycles only for Cove's order: the user decided on 2026-12-05 to accept them as reported cycles, with this wording and a known-gap line in `.agents/ssot/generated-c.md`, rather than track each name's operand context.

### A types-header constant is a node of `TypeOrder`

`TypeOrder` already orders type definitions by what each needs complete, enum constants in array sizes included, and reports a cycle ([src/backend/emit_c.cpp:157](src/backend/emit_c.cpp#L157)). A types-header constant joins that order the way an enum group does:

- Its group is visited like a type group.
- Its dependencies are its type, used by value, and the names in its initializer, designators included.
- The cycle's types header prints it with its `#line` and its module's macros (`guarded`), like a type group.
- The module header and the `.c` skip it.

`in_types_header(group)` decides from `Symbol::type_group`, which `place_constants` sets before printing. So the decision is known when modules print, before `TypeOrder` runs.

### A type definition may not name a function, a variable or an in-place constant

`TypeOrder::collect_expr_deps` reports each name, and each method call, in a type definition that is one of these:

- a Cove function, or a variable that is no constexpr object, unless the module's C file declares it (`Symbol::c_declared`).[^c-declared] The message is `'table' is a variable, which a type definition cannot name: the types header defines types before any function or variable is declared (spec 7.4)`, with `function` for a function.
- a constant defined in place. The message is `'SCRATCH' cannot be used in a type definition: it depends on 'scratch', a function or variable, so it is defined in its module's '.c', after the types header (spec 7.4)`.

A types-header constant never names either, as `place_constants` would have kept it in place, so only type definitions reach these errors. The check sits in `TypeOrder` because its walk covers exactly what the types header prints, and `cove check` runs it too.[^object-error]

### Types-header constants are no statics for headers and copies

`Symbol::is_types_header_constant()` is true for a constexpr object with a `type_group`. `Checker::note_static_use` ([src/sema/check_inline.cpp:168](src/sema/check_inline.cpp#L168)) skips such a constant. Two errors then stop firing for it:

- `… the module's header prints it in the declaration of …`;
- `… is copied into the modules that call it, but it uses 'N', which is static in its module`, for exported `inline` and generic functions.

Both reasons are false once the types header defines the constant for every file that reads its module's header.[^copies] The constant stays `static` for naming: `lib::N` is still an error (spec 2.2). A constant defined in place keeps both rules, as only its module's `.c` defines it.

`Checker::header_declaration` ([src/sema/check.cpp:118](src/sema/check.cpp#L118)) returns null for a types-header constant, as no module header prints it. `report_repeated_tag` ([:131](src/sema/check.cpp#L131)) uses `header_declaration` for its variable case, so a reached types-header constant whose type defines a struct, printed once, is not reported.

### The C-name check reads a types-header constant where its types header is read

`prints` ([src/sema/check_c_names.cpp:39](src/sema/check_c_names.cpp#L39)) treats a types-header constant as it treats a type or an enumerator: printed in every module whose types header includes its module's.[^prints] A constant defined in place keeps today's answer, its own module.

### Macro warnings for a constant wait for its place

The resolver warns about a macro whose definition Cove cannot tell where the text is read by other modules (`warn_unknown_definition`, `record_unseen_paste`, [src/sema/resolve.cpp:709](src/sema/resolve.cpp#L709)). While it resolves a constant, `_printed` is the new `Printed::Constant`, and those warnings are kept in `HeaderWarnings`. `place_constants` reports the ones of each types-header constant. A constant defined in place is printed in its `.c`, which no other module reads, so it gets none.[^warnings]

### No `[[maybe_unused]]` on a constant in the types header

The types header prints a constant's group as the `.c` printed it, with no attribute.[^no-attr]

---

## Public API

```cpp
// src/sema/symbols.h, before struct Symbol
/** A function or variable that a file-scope declaration names (Symbol::declaration_uses). */
struct DeclarationUse {
    Symbol *sym = nullptr;
    bool initializer = false;  // named in the initializer, which only a definition prints; else in the type or signature
};

// src/sema/symbols.h, struct Symbol
/**
 * Function, Variable: the functions and variables, constants included, that its type or signature and its initializer
 * name, in order, as name resolution finds them; its module's declarations are printed in their order (spec 2.3, 7.4).
 */
std::vector<DeclarationUse> declaration_uses;

/**
 * Variable, a file-scope `constexpr` object defined in place: the first Cove function or variable its type or
 * initializer names, directly or through another constant, which keeps it out of the types header (spec 7.4).
 */
Ident object_use;

/** A file-scope `constexpr` object: static, as its internal linkage in C makes it (spec 2.2). */
bool is_constexpr_object() const;

/** A file-scope `constexpr` object that its import cycle's types header defines, place_constants says (spec 7.4). */
bool is_types_header_constant() const;
```

```cpp
// src/program.h, enum class Printed, after TypesHeader
Constant,  // a file-scope constexpr object: the types header or its `.c`, as place_constants decides (spec 7.4)
```

No user-facing API changes.

---

## Implementation

### `symbols.h` and `collect.cpp`

`type_group`'s doc comment ([src/sema/symbols.h:66](src/sema/symbols.h#L66)) becomes "Typedef, Tag, EnumConstant, and a types-header constant (place_constants): the top-level group that defines it, which the backend places in the types header". Put `declaration_uses` and `object_use` after `type_group`, and the two methods after `is_exported_inline()`. In `collect.cpp`, after `Symbol::is_exported_inline` ([:59](src/sema/collect.cpp#L59)):

```cpp
bool Symbol::is_constexpr_object() const {
    return kind == SymbolKind::Variable && decl != nullptr && (decl->group->storage & STORAGE_CONSTEXPR) != 0;
}

bool Symbol::is_types_header_constant() const {
    return is_constexpr_object() && type_group != nullptr;
}
```

Delete the free `is_constexpr_object(SymbolKind, uint8_t)` ([:90](src/sema/collect.cpp#L90)) with its doc comment. In `collect_decl`, line 311 becomes `sym->is_static = (group->storage & STORAGE_STATIC) != 0 || sym->is_constexpr_object();`, after `sym->decl` is set. `collect_decl` does not set a constant's `type_group`; `place_constants` does. In [src/sema/lookup.cpp:300](src/sema/lookup.cpp#L300), write `bool constant = found[0]->is_constexpr_object();`.

### `resolve.cpp`

Before `class Resolver`:

```cpp
/** Warnings that hold only where other modules read a constant's text, the types header (Printed::Constant). */
using HeaderWarnings = std::vector<std::tuple<Symbol *, Loc, std::string>>;
```

The constructor takes `HeaderWarnings &header_warnings`, kept as `_header_warnings`. Two members:

```cpp
/** The file-scope function or variable whose group, not its body, is being resolved; null elsewhere (spec 7.4). */
Symbol *_declaring = nullptr;

/** True while an initializer of `_declaring` is resolved. */
bool _initializer = false;
```

`printed_place` returns `Printed::Constant` for a group whose first declarator's symbol `is_constexpr_object()`, before its other tests. `resolve_definitions` sets `_declaring` to the group's first declarator's symbol when it is a function or variable, else null, around `resolve_group(group, false)` ([:156](src/sema/resolve.cpp#L156)), and back to null before the bodies. In `resolve_group` ([:97](src/sema/resolve.cpp#L97)), the initializer keeps `Printed::Constant` and sets `_initializer`:

```cpp
Printed outer = std::exchange(_printed, _printed == Printed::Constant ? Printed::Constant : Printed::InPlace);
bool outer_initializer = std::exchange(_initializer, true);
resolve_initializer(decl->init);
_initializer = outer_initializer;
_printed = outer;
```

`resolve_expr`'s `Name` case calls `note_declaration_use(expr->name)` after `resolve_value_name`. After resolving `lhs`, a call through a member records the member:

```cpp
if (_declaring != nullptr && _declaring->is_constexpr_object() && expr->kind == ExprKind::Call &&
    expr->lhs->kind == ExprKind::Member && _declaring->object_use.name.empty()) {
    _declaring->object_use = expr->lhs->member;  // a method or a function pointer member (spec 7.4)
}
```

```cpp
/** Record the function or variable `path` names in the declaration being resolved, and a constant's first object. */
void note_declaration_use(const NamePath &path) {
    Symbol *sym = path.sym;
    bool object = sym != nullptr && (sym->kind == SymbolKind::Function || sym->kind == SymbolKind::Variable);

    if (_declaring == nullptr || !object) {
        return;
    }

    _declaring->declaration_uses.push_back({sym, _initializer});

    if (_declaring->is_constexpr_object() && !sym->is_constexpr_object() && _declaring->object_use.name.empty()) {
        _declaring->object_use = Ident{path.spelling(), path.loc()};
    }
}
```

`printed_in_header()` ([:737](src/sema/resolve.cpp#L737)) also returns true for `Printed::Constant`. `warn_unknown_definition` and `record_unseen_paste` call `header_warning` in place of `warning`:

```cpp
/** Warn at `loc` now, or, in a constant, once place_constants puts it in the types header (Printed::Constant). */
void header_warning(const Loc &loc, const std::string &text) {
    if (_printed == Printed::Constant) {
        _header_warnings.emplace_back(_declaring, loc, text);
    } else {
        warning(loc, text);
    }
}
```

After the class:

```cpp
/**
 * Place each file-scope constexpr object (spec 7.4): in its import cycle's types header, by giving it its group as
 * `type_group`, when it names no Cove function or variable (`object_use`) and every constant it names is placed so
 * too; else it is defined in place in its module's `.c`, and takes the `object_use` of a constant that keeps it there.
 * A constant met again while it is placed counts as placed, as TypeOrder reports the cycle. Then report the header
 * warnings of each constant in the types header.
 */
void place_constants(Program &program, const HeaderWarnings &header_warnings) {
    std::unordered_set<Symbol *> placed;
    std::function<bool(Symbol &)> place = [&](Symbol &constant) {
        if (!placed.insert(&constant).second) {
            return constant.object_use.name.empty();
        }

        for (const DeclarationUse &use : constant.declaration_uses) {
            if (use.sym->is_constexpr_object() && !place(*use.sym) && constant.object_use.name.empty()) {
                constant.object_use = use.sym->object_use;
            }
        }

        constant.type_group = constant.object_use.name.empty() ? constant.decl->group : nullptr;

        return constant.type_group != nullptr;
    };
    // for each module, for each symbol of module->scope.symbols that is_constexpr_object(): place(*sym);
    // then for each header warning whose constant is_types_header_constant(): warning(loc, text);
}
```

`resolve_names` owns one `HeaderWarnings`, passes it to each `Resolver`, and calls `place_constants` after the loop, before `stop_since`.

### `emit_c.cpp`: `defined_constant` and `in_types_header`, replacing `is_type_group` ([:47](src/backend/emit_c.cpp#L47))

```cpp
/** The file-scope `constexpr` object `group` defines, or null. */
const Symbol *defined_constant(const DeclGroup *group) {
    const Symbol *sym = group->decls.empty() ? nullptr : group->decls.front()->sym;

    return sym != nullptr && sym->is_constexpr_object() ? sym : nullptr;
}

/**
 * True for top-level groups the types header defines: those that only define types, and the constants that need
 * nothing else, which any declaration may then use wherever it stands (spec 2.3, 7.4).
 */
bool in_types_header(const DeclGroup *group) {
    if (group == nullptr || group->kind != GroupKind::Declarations) {
        return false;
    }

    const Symbol *constant = defined_constant(group);

    if ((group->storage & STORAGE_TYPEDEF) != 0 || (constant != nullptr && constant->is_types_header_constant())) {
        return true;
    }

    // A generic struct prints nothing itself; its instances do (spec 8.5).
    return group->decls.empty() && group->defined_tag() != nullptr && group->defined_tag()->type_params.empty();
}

/** The error for `name`, whose declaration is met again while the declarations it names are ordered (spec 7.4). */
std::string cycle_message(const std::string &name) {
    return "'" + name + "' cannot be declared: Cove cannot order it before the declarations its type or initializer "
           "names (spec 7.4)";
}
```

Rename every call of `is_type_group` (lines 122, 177, 990) to `in_types_header`.

### `TypeOrder`

```cpp
void visit(const DeclGroup *group) {
    if (!enter(group, group->loc, defined_constant(group))) {
        return;
    }
    // … unchanged
}

/**
 * Start visiting a group or an instance at `loc`; false if it is done, or being visited, a cycle: of definitions by
 * value, or through `constant`, the file-scope constexpr object the group defines.
 */
bool enter(const void *definition, const Loc &loc, const Symbol *constant = nullptr) {
    State &state = _state[definition];

    if (state == State::Visiting) {
        error(loc, constant == nullptr ? "type definitions contain each other by value" : cycle_message(constant->name));
    }
    // … unchanged
}
```

In `collect_group_deps`, the declarator loop also walks the initializer, which only a constant's group has here:

```cpp
for (const Decl *decl : group->decls) {
    collect_type_deps(decl->type, false, deps);
    collect_expr_deps(decl->bit_width, deps);
    collect_init_deps(decl->init, deps);
}
```

`collect_init_deps` walks each designator's index too, so `{ [LAST] = 7 }` needs `LAST` first:

```cpp
for (const InitItem &item : init->items) {
    for (const Designator &designator : item.designators) {
        collect_expr_deps(designator.index, deps);
    }

    collect_init_deps(item.value, deps);
}
```

`collect_expr_deps` reports what a type definition cannot name:

```cpp
if (expr->name.sym != nullptr) {
    report_use(*expr->name.sym, expr->loc, expr->name.spelling());
    deps.push_back(expr->name.sym);
}

if (expr->method != nullptr) {
    report_use(*expr->method, expr->loc, expr->method->name);
}
```

```cpp
/**
 * Report what a definition of the types header names that the types header comes before: a function, a variable that
 * is no constexpr object, unless its module's C file, which the types header includes, declares it, and a constant
 * defined in place in its module's `.c`. Only a type definition can name one, as place_constants keeps a constant
 * that does out of the types header (spec 7.4).
 */
static void report_use(const Symbol &sym, const Loc &loc, const std::string &spelling) {
    bool function = sym.kind == SymbolKind::Function;
    bool variable = sym.kind == SymbolKind::Variable && !sym.is_constexpr_object();

    if ((function || variable) && !sym.c_declared) {
        error(loc, "'" + spelling + "' is a " + (function ? "function" : "variable") + ", which a type definition "
                   "cannot name: the types header defines types before any function or variable is declared (spec 7.4)");
    } else if (sym.is_constexpr_object() && !sym.is_types_header_constant()) {
        error(loc, "'" + spelling + "' cannot be used in a type definition: it depends on '" + sym.object_use.name +
                   "', a function or variable, so it is defined in its module's '.c', after the types header (spec 7.4)");
    }
}
```

### `emit_declarations` ([src/backend/emit_c.cpp:720](src/backend/emit_c.cpp#L720))

After `has_unrepeatable_type`:

```cpp
/**
 * True for a file-scope declaration that its module's `.c` defines among its declarations, not in its place, as C has
 * no declaration ahead for it (spec 2.3, 7.4): a constant defined in place that no test file names, and a variable of
 * a type has_unrepeatable_type gives, whose header declaration, if it is exported, lacks the length.
 */
bool defined_with_declarations(const Symbol &sym) {
    if (sym.is_constexpr_object()) {
        return !sym.is_types_header_constant() && !sym.is_reached;
    }

    const Decl *decl = sym.kind == SymbolKind::Variable ? primary_decl(sym) : nullptr;

    return decl != nullptr && has_unrepeatable_type(decl->type) &&
           (sym.definition != nullptr || (decl->group->storage & STORAGE_EXTERN) == 0);
}
```

Today's loop body becomes `bool emit_declaration(CWriter &out, const Symbol &sym, bool statics)`, its `continue` a `return false`, returning whether the function needs `<stdarg.h>`. Its doc comment takes the first paragraph of today's `emit_declarations` comment. Its changes:

- A first branch prints a definition of the `.c`:

    ```cpp
    if (statics && defined_with_declarations(sym)) {
        out.sync(primary_decl(sym)->group->loc);
        out.write(group_text(*primary_decl(sym)->group, 0) + "\n");
        out.forget();

        return false;
    }
    ```

- The filter at line 731 skips a missing definition only for a function, so a static without an initializer is declared ahead: `if (internal != statics || (statics && sym.definition == nullptr && sym.kind == SymbolKind::Function) || sym.is_generic())`.
- The constant branch at line 760 prints only a reached constant defined in place, in the header:

    ```cpp
    } else if (sym.is_constexpr_object()) {
        // constexpr gives internal linkage (C23 6.2.2): the header defines a reached one defined in place (spec 7.9).
        bool in_header = sym.is_reached && !sym.is_types_header_constant();
        out.write(in_header ? "[[maybe_unused]] " + group_text(*primary_decl(sym)->group, 0) + "\n" : "");
    } else if (sym.kind == SymbolKind::Variable && !sym.c_declared) {
        // A header declares every one, `extern int lib__table[];` too, as its importers need it.
        out.write(variable_declaration_text(sym, statics ? "static " : "extern ") + "\n");
    }
    ```

  The `constexpr_static` line and the `has_unrepeatable_type` test go: the first branch has already defined such a variable in the `.c`.

`emit_declarations` keeps its doc comment, with "in the order of what each names: a definition after every function and variable it names, any other declaration after those its type names; the `.c` also defines the declarations defined_with_declarations gives (spec 2.3, 7.4)" added, and becomes the walk:

```cpp
bool emit_declarations(CWriter &out, const Module &module, bool statics) {
    bool stdarg = false;
    std::unordered_map<const Symbol *, bool> printed;  // false while the declarations it names are printed
    std::function<void(const Symbol &)> declare = [&](const Symbol &sym) {
        if (auto found = printed.find(&sym); found != printed.end()) {
            if (!found->second) {
                error(primary_decl(sym)->group->loc, cycle_message(sym.name));
            }

            return;
        }

        printed[&sym] = false;
        bool definition = statics ? defined_with_declarations(sym)
                                  : sym.is_reached && sym.is_constexpr_object() && !sym.is_types_header_constant();

        for (const DeclarationUse &use : sym.declaration_uses) {
            if (use.sym->module == &module && (definition || !use.initializer)) {
                declare(*use.sym);
            }
        }

        stdarg = emit_declaration(out, sym, statics) || stdarg;
        printed[&sym] = true;
    };

    for (const Symbol *sym : sorted_symbols(module)) {
        declare(*sym);
    }

    return stdarg;
}
```

A symbol of another module is declared in its own header, which the `.c` includes first, so the walk does not follow it.

### `emit_top_level_group` ([src/backend/emit_c.cpp:964](src/backend/emit_c.cpp#L964))

Its `in_header` test at line 1004 becomes the test for every group printed elsewhere: a constant is in its types header, its module header or the `.c`'s declarations, and so is a variable `defined_with_declarations` gives.

```cpp
bool elsewhere = sym != nullptr && (sym->is_constexpr_object() || defined_with_declarations(*sym));

if (all_prototypes || elsewhere || ((group.storage & STORAGE_EXTERN) != 0 && no_initializers)) {
    return;
}
```

### Checker and C names

```cpp
// check.cpp, header_declaration
return primary && !sym->is_generic() && !sym->is_types_header_constant() && (!sym->is_static || sym->is_reached)
           ? &decl
           : nullptr;

// check.cpp, report_repeated_tag: the variable case is header_declaration's
bool declared = header_declaration(decl) != nullptr && sym->kind == SymbolKind::Variable;

// check_inline.cpp, note_static_use
bool is_static_object = path.sym != nullptr && path.sym->is_static && !path.sym->is_types_header_constant() &&
                        (path.sym->kind == SymbolKind::Function || path.sym->kind == SymbolKind::Variable);

// check_c_names.cpp, prints(): a types-header constant is printed where a type is
if ((sym.kind != SymbolKind::Function && sym.kind != SymbolKind::Variable) || sym.is_types_header_constant()) {
    return program.includes_types_of(module.component, sym.module->component);
}

// check_c_names.cpp, external(): `bool constant = sym.is_constexpr_object();` in place of its storage test
```

`check_group`'s reached-constexpr lines ([src/sema/check.cpp:105](src/sema/check.cpp#L105)) stay as they are: `header_declaration` no longer returns a types-header constant, so they now apply to a reached constant defined in place only, whose initializer the module header prints.

---

## Ordered Implementation Steps

1. **Tests first.** Add `tests/run/file_scope_later_constants/`, `tests/diagnostics/types_header_names/` and `tests/diagnostics/declaration_cycles/`, extend `tests/diagnostics/c_name_clashes/` and change `tests/project/test_mocks.sh`, all as `## Expected Behaviour` gives them. Check: with main's compiler, `cove run main.cove` in the new run test fails with clang's `use of undeclared identifier`, and `cove emit main.cove` in each new diagnostics test prints none of its expected lines.

2. **Symbols.** Make the `symbols.h`, `collect.cpp` and `lookup.cpp` changes of `## Implementation`. Check: `grep -rn 'is_constexpr_object(kind' src` prints nothing; `make`.

3. **Recording and placement.** Add `Printed::Constant` to [src/program.h:43](src/program.h#L43), then make the `resolve.cpp` changes of `## Implementation`. Check: `grep -n '_printed ==\|_printed !=' src/sema/resolve.cpp` shows no test that treats `Printed::Constant` wrongly (lines 738, 1340 and 1347 today: the first gains `Constant`, the other two treat it as printed, which is right); `make`; `make test` through the guard passes except the new tests, as nothing reads `type_group` for constants or `declaration_uses` yet.

4. **Types header.** Make the `emit_c.cpp` changes of `## Implementation` up to and including `TypeOrder`. Update the doc comments of `TypeOrder` (line 97: "Orders the definitions of the types headers, type definitions and the constants that need nothing else, so each one follows every definition it needs complete or defined", adding "a constexpr object in an expression, an initializer's designators included"), of `collect_init_deps` ("each expression of an initializer, its designators' indices included") and of `emit_cycle_types_header` (line 594: "then its type groups, its modules' types-header constants and the instances they spell"). Check: `grep -n 'is_type_group' src/backend/emit_c.cpp` prints nothing; `make`; `cove emit` on `tests/diagnostics/types_header_names/main.cove` prints its four expected lines.

5. **Ordered declarations.** Make the `emit_declarations`, `emit_declaration` and `emit_top_level_group` changes of `## Implementation`. Check: `grep -n 'constexpr_static\|in_header = sym' src/backend/emit_c.cpp` prints nothing; `make`; the new run test prints `expected.txt` with the strict C flags, and `tests/diagnostics/declaration_cycles` prints its line.

6. **Checker and C names.** Make the checker and `check_c_names.cpp` changes of `## Implementation`. Add to `header_declaration`'s doc comment "but a constant its types header defines"; to `note_static_use`'s "… the first `static` function or variable of its module, but a constant its types header defines for every file that reads the module's header (spec 7.4), …"; and to `prints`' "or a types-header constant" after "for a type or enumerator". Check: `grep -rn 'STORAGE_CONSTEXPR' src/sema/check_c_names.cpp src/sema/lookup.cpp` prints nothing; `make`; `make test` through the guard passes, the new tests included.

7. **`fmt::BIG_LIMBS`.** In [lib/std/fmt.cove:858](lib/std/fmt.cove#L858), replace the comment and the four-line enum with:

    ```cove
    /** A Big's limbs, 4,096 bits: exact_bits' largest operand for any text is below 3,750. */
    constexpr size_t BIG_LIMBS = 64;
    ```

    Check: `grep -n 'BIG_LIMBS' lib/std/fmt.cove` shows the constexpr, `limbs[BIG_LIMBS]` and the two asserts; `make test` (tests/std in debug and both release runs, and the doc-comment check of `test_vscode.sh`) passes.

8. **Documents** (`## Documentation Impact`). Check: `grep -n "fix is the user's to plan" .agents/ssot/generated-c.md` and `grep -n "constexpr. defined from another" docs/std/test.md` print nothing; `make docs` passes.

9. **Count.** Run the size formula of `## Verification` against the budget and record it in the plan's Implementation Notes.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/symbols.h` |
| Modify | `src/sema/collect.cpp` |
| Modify | `src/sema/lookup.cpp` |
| Modify | `src/program.h` |
| Modify | `src/sema/resolve.cpp` |
| Modify | `src/sema/check.cpp` |
| Modify | `src/sema/check_inline.cpp` |
| Modify | `src/sema/check_c_names.cpp` |
| Modify | `src/backend/emit_c.cpp` |
| Modify | `lib/std/fmt.cove` |
| Create | `tests/run/file_scope_later_constants/main.cove` |
| Create | `tests/run/file_scope_later_constants/geo.cove` |
| Create | `tests/run/file_scope_later_constants/ring.cove` |
| Create | `tests/run/file_scope_later_constants/expected.txt` |
| Create | `tests/diagnostics/types_header_names/main.cove` |
| Create | `tests/diagnostics/types_header_names/expected.txt` |
| Create | `tests/diagnostics/declaration_cycles/main.cove` |
| Create | `tests/diagnostics/declaration_cycles/expected.txt` |
| Modify | `tests/diagnostics/c_name_clashes/twice.h` |
| Modify | `tests/diagnostics/c_name_clashes/lib.cove` |
| Modify | `tests/diagnostics/c_name_clashes/expected.txt` |
| Modify | `tests/project/test_mocks.sh` |
| Modify | `docs/spec.md` |
| Modify | `docs/std/test.md` |
| Modify | `docs/build.md` |
| Modify | `docs/rationale.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/generated-c.md` |

---

## Expected Behaviour

How constants are placed:

| Cove | Kind | Why |
|---|---|---|
| `constexpr size_t ROWS = 3;` | types header | names nothing |
| `constexpr int SUM = LATER + (int)ROWS;` | types header | names only types-header constants |
| `constexpr Point ORIGIN = { 1, 2 };` | types header | its type is a type |
| `constexpr size_t PRIME_COUNT = sizeof(primes) / sizeof(primes[0]);` | in place | names the variable `primes` |
| `constexpr size_t TWICE = PRIME_COUNT * 2;` | in place | names an in-place constant; its `object_use` is `primes` |

What now compiles, each case in the run test:

| Cove | Result |
|---|---|
| `constexpr size_t ROWS = 3;` below `struct Grid { Row rows[ROWS]; }` | the types header defines `main__ROWS` before `struct main__Grid` (the reported bug) |
| `typedef int Row[ROWS];` | a typedef is ordered after the constant |
| `int first(void) { return LATER; }` above `constexpr int LATER = 5;` | use before declaration (spec 2.3) |
| `constexpr int SUM = LATER + (int)ROWS;` above both | constants ordered among themselves |
| `constexpr Point ORIGIN = { 1, 2 };` above `struct Point` | the constant follows its type |
| `constexpr int MARKS[ROWS] = { [LAST] = 7 };` above `constexpr int LAST = 2;` | a designator's index is a dependency |
| `int table[ROWS];`, exported | was `'ROWS' is static in its module, but the module's header prints it` |
| geo's `inline size_t capacity(void) { return LIMBS; }`, called from main | was `… it uses 'LIMBS', which is static in its module` |
| geo's `size_t bytes<T>(void) { return LIMBS * sizeof(T); }`, `geo::bytes<int>()` in main | was the same error, spec 8.4 |
| geo's `struct Big { uint64_t limbs[LIMBS]; }` and `struct Box<T> { T items[LIMBS]; }` held by main | main's C reads geo's types header |
| ring and main in one import cycle, ring's `struct Ring { main::Grid grids[SLOTS]; }`, main's `struct Holder { ring::Ring r; … }` | one types header orders both modules' constants and types |
| `static const char *NAMES[] = { … }; constexpr size_t NAME_COUNT = sizeof(NAMES) / sizeof(NAMES[0]);` | the `.c`'s declarations define `NAMES`, then `NAME_COUNT` |
| `static int counts[NAME_COUNT] = { 1 };` below `NAME_COUNT` | was clang's `use of undeclared identifier`: its declaration ahead now follows the constant |
| `static size_t fill(int (*rows)[NAME_COUNT])`, defined below main, which calls it | was the same clang error: its prototype now follows the constant |
| exported `int primes[] = { 2, 3, 5, 7 };`, then `PRIME_COUNT` and `TWICE` after it | the `.c`'s declarations define `primes`, `PRIME_COUNT`, `TWICE` |
| `size_t above(void)`, above them, using `COLOR_COUNT`, `sizeof(SHADES)` and `tallies` | was clang's `use of undeclared identifier`: the constant, the array of unknown length and the static without an initializer are declared or defined first |
| `constexpr size_t COLOR_COUNT = sizeof(COLORS) / sizeof(COLORS[0]);` above `static const int COLORS[] = { … };` | the `.c`'s declarations define `COLORS` first |
| `lib::N` from another module | still `'N' is static in module 'lib', as a file-scope 'constexpr' object is in C` (unchanged, `tests/errors/constexpr_static`) |

What is an error, at the name, or at the group for a cycle:

| Cove | Error | Test |
|---|---|---|
| `struct Sized { int x[sizeof(table)]; }` with `int table[4];` | `'table' is a variable, which a type definition cannot name: …` | `types_header_names` |
| `typedef typeof(count) Counter;` with a function `count` | `'count' is a function, which a type definition cannot name: …` | `types_header_names` |
| `struct Counted { int seen[SCRATCH]; }` with `constexpr int SCRATCH = (int)sizeof(scratch);` | `'SCRATCH' cannot be used in a type definition: it depends on 'scratch', …`; `SCRATCH` itself is no error | `types_header_names` |
| `constexpr int A = B + 1;` and `constexpr int B = A + 1;` | `'A' cannot be declared: Cove cannot order it before the declarations its type or initializer names (spec 7.4)`, once | `types_header_names` |
| `constexpr size_t SPAN = sizeof(spans);` and `static size_t spans[] = { SPAN };` | `'SPAN' cannot be declared: …`, once | `declaration_cycles` |

### `tests/run/file_scope_later_constants/`

`geo.cove`:

```cove
// Constants that the module's types need, read by every module that holds the types (spec 7.4).
import std::types;

/** The limbs of a Big. */
constexpr size_t LIMBS = 4;

enum {
    WIDE = LIMBS * 2,
};

struct Big {
    uint64_t limbs[LIMBS];
    size_t len;
}

struct Box<T> {
    T items[LIMBS];
}

inline size_t capacity(void) {
    return LIMBS;
}

size_t bytes<T>(void) {
    return LIMBS * sizeof(T);
}
```

`ring.cove`:

```cove
// ring and main import each other, so their constants and types share one types header (spec 2.3, 7.4).
import main;

constexpr int SLOTS = 2;

struct Ring {
    main::Grid grids[SLOTS];
}
```

`main.cove`:

```cove
// A constant that names only types and constants may stand anywhere in its module, as its import cycle's types header
// defines it after what it needs; one that names a variable is defined among the module's declarations, after what
// it names and before what names it (spec 2.3, 7.4).
import geo;
import ring;
import std::io;
import std::types;

int first(void) {
    return LATER;
}

size_t above(void) {
    tallies[1] = 2;

    return COLOR_COUNT + sizeof(SHADES) / sizeof(SHADES[0]) + (size_t)tallies[1];
}

constexpr int SUM = LATER + (int)ROWS;
constexpr int LATER = 5;
constexpr size_t ROWS = 3;
constexpr Point ORIGIN = { 1, 2 };
constexpr int MARKS[ROWS] = { [LAST] = 7 };
constexpr int LAST = 2;

typedef int Row[ROWS];

struct Grid {
    Row rows[ROWS];
}

struct Holder {
    ring::Ring r;
    geo::Big big;
    geo::Box<char> box;
}

struct Point {
    int x;
    int y;
}

int table[ROWS];

static const char *NAMES[] = { "a", "b", "c" };
constexpr size_t NAME_COUNT = sizeof(NAMES) / sizeof(NAMES[0]);
static int counts[NAME_COUNT] = { 1 };

int primes[] = { 2, 3, 5, 7 };
constexpr size_t PRIME_COUNT = sizeof(primes) / sizeof(primes[0]);
constexpr size_t TWICE = PRIME_COUNT * 2;

constexpr size_t COLOR_COUNT = sizeof(COLORS) / sizeof(COLORS[0]);
static const int COLORS[] = { 1, 2, 3, 4 };
static int SHADES[] = { 5, 6 };
static int tallies[3];

int main(void) {
    Holder h = {};
    int rows[NAME_COUNT] = {};
    io::printf("%d %d %d %d\n", first(), SUM, ORIGIN.x + ORIGIN.y, MARKS[LAST]);
    io::printf("%zu %zu %zu\n", sizeof(table) / sizeof(table[0]), sizeof(h.r.grids) / sizeof(h.r.grids[0]),
               sizeof(h.r.grids[0].rows) / sizeof(Row));
    io::printf("%zu %zu %zu %zu %d\n", geo::capacity(), geo::bytes<int>(), sizeof(h.big.limbs) / sizeof(h.big.limbs[0]),
               sizeof(h.box.items), geo::WIDE);
    io::printf("%zu %zu %s\n", PRIME_COUNT, TWICE, NAMES[NAME_COUNT - 1]);
    io::printf("%zu %d %d %d %zu\n", above(), COLORS[3], SHADES[1], counts[0], fill(&rows));

    return 0;
}

static size_t fill(int (*rows)[NAME_COUNT]) {
    (*rows)[0] = 9;

    return sizeof(*rows) / sizeof((*rows)[0]);
}
```

`COLORS` and `SHADES` are also used outside `sizeof`, as clang's `-Wunneeded-internal-declaration`, part of `-Wall`, rejects a static read only by `sizeof`.

`expected.txt`:

```text
5 8 3 7
3 2 3
4 16 4 4 8
4 8 c
8 4 6 1 3
```

### `tests/diagnostics/types_header_names/`

`main.cove`, whose line numbers the expected lines use:

```cove
// The types header comes before every declaration of a function or variable, so a type definition names none, nor a
// constant that does; and definitions there may not need each other (spec 7.4).
int table[4];
static int scratch[2];

int count(void) {
    return 1;
}

struct Sized {
    int x[sizeof(table)];
}

typedef typeof(count) Counter;

constexpr int SCRATCH = (int)sizeof(scratch);

struct Counted {
    int seen[SCRATCH];
}

constexpr int A = B + 1;
constexpr int B = A + 1;
```

`expected.txt`, exactly these four lines (`TypeOrder` visits the groups in source order):

```text
main.cove:11:18: error: 'table' is a variable, which a type definition cannot name: the types header defines types before any function or variable is declared (spec 7.4)
main.cove:14:16: error: 'count' is a function, which a type definition cannot name: the types header defines types before any function or variable is declared (spec 7.4)
main.cove:19:14: error: 'SCRATCH' cannot be used in a type definition: it depends on 'scratch', a function or variable, so it is defined in its module's '.c', after the types header (spec 7.4)
main.cove:22:1: error: 'A' cannot be declared: Cove cannot order it before the declarations its type or initializer names (spec 7.4)
```

If the checker reports anything else for this file, record it in the Implementation Notes and ask; do not change the test to hide it.

### `tests/diagnostics/declaration_cycles/`

`main.cove`:

```cove
// A constant defined in place comes after what it names, which may not need it first (spec 7.4).
import std::types;

constexpr size_t SPAN = sizeof(spans);
static size_t spans[] = { SPAN };
```

`expected.txt`, exactly this line (the walk starts at `SPAN`, first in source order, and meets it again through `spans`' initializer):

```text
main.cove:4:1: error: 'SPAN' cannot be declared: Cove cannot order it before the declarations its type or initializer names (spec 7.4)
```

### `tests/diagnostics/c_name_clashes/`

Add `#define LIMIT 3` as the second line of `twice.h`, which main imports and lib does not. Append to `lib.cove` a blank line and `[[export("LIMIT")]] constexpr int CAP = 4;` (line 9), a types-header constant. `expected.txt` gains one last line, at `lib.cove:9:35`: CAP cannot have the C name `LIMIT` in module `main`, as `twice.h` defines it as a macro. Copy the exact wording cove prints (`macro_collision_message` with `describe_symbol`); it must name `CAP`, `LIMIT`, `main` and `twice.h`, and module `lib` must get no line.

### `tests/project/test_mocks.sh`

- Delete the `case_fails "'BASE' is static in its module, …"` case (lines 849–851): `BASE` and `CAP` are types-header constants, and it now compiles.
- In the `fixed` project (lines 927–933), say in the comment that a constant that names only constants needs no test to name it, as its types header defines it. Replace the test line `test::equal<int>(lib::BASE + lib::N, 5);` with `test::equal<int>((int)(sizeof(lib::buf) / sizeof(lib::buf[0])), 3);`, so no test names `BASE` or `N` while `CAP`'s initializer and `buf`'s header declaration do. The case `'table' is static in its module, but the module's header prints it in the declaration of 'copy'` stays: `copy` is a variable, not a constant.

---

## Verification

- `make` (clang-tidy gate, ASan and UBSan), `make PROFILE=release`, `make test` through the guard, and `make docs` pass.
- The greps of steps 2 to 8.
- By hand, in a scratch directory:
    - The program of `## Overview`, `import std::io; constexpr size_t N = 4; struct S { int x[N]; } int main(void) { struct S s = {}; io::printf("%zu\n", sizeof(s.x) / sizeof(s.x[0])); return 0; }`, prints `4` with `cove run` and the strict C flags. `cove emit` shows `constexpr size_t main__N = 4;` in `main.types.cove.h` before `struct main__S {`, and no `main__N` in `main.c` or `main.cove.h`.
    - `cove emit` on the run test's `main.cove` shows, in `main.c` before `int main__first(void)`, the definitions of `main__NAMES`, `main__NAME_COUNT`, `main__primes`, `main__PRIME_COUNT`, `main__TWICE`, `main__COLORS`, `main__COLOR_COUNT` and `main__SHADES`, and the declarations of `main__counts`, `main__tallies` and `main__fill` after the constants their types name. None of those definitions appears again further down.
- **Size formula**, against the budget, on the branch's commits:

    ```sh
    git diff --numstat main...feature/constexpr-array-length -- src | awk '{a+=$1; d+=$2} END {print "net", a-d}'
    added=$(git diff -U0 main...feature/constexpr-array-length -- src | grep '^+[^+]' | grep -cvE '^\+\s*($|//|/\*|\*)')
    removed=$(git diff -U0 main...feature/constexpr-array-length -- src | grep '^-[^-]' | grep -cvE '^-\s*($|//|/\*|\*)')
    echo "net code $((added - removed))"
    ```

---

## Documentation Impact

### `docs/spec.md`

- **2.3** ([:112](docs/spec.md#L112)), after the sentence on types declared below: "So may a file-scope `constexpr` object declared below, wherever a constant may stand: in a function body, an array length, another constant's initializer and a type definition, unless, for a type definition, its type or initializer names a function or variable, directly or through another constant, as `sizeof(table)` does (7.4)."
- **3.6** ([:353](docs/spec.md#L353)): "for a type or enumerator" becomes "for a type, an enumerator or a file-scope `constexpr` object its types header defines (7.4)".
- **7.4** ([:820](docs/spec.md#L820)):
    - "one `.c` file when it has a definition" becomes "when it has a definition other than that of a constant its types header defines"; "only imports C headers or declares types" becomes "only imports C headers or declares types and such constants".
    - The types header's contents become "then its type definitions and the file-scope `constexpr` objects of its modules that name no function or variable, directly or through another constant, each after the definitions it needs (`struct Grid { int rows[ROWS]; }` after `ROWS`, `constexpr int SUM = LATER + 1;` after `LATER`)", keeping "so import cycles that use each other's types by value still compile".
    - Add the `.c`'s declarations: "The `.c` first declares its module's other statics and defines its constants that name a function or variable, as `constexpr size_t N = sizeof(table) / sizeof(table[0]);`, and its variables that cannot be declared ahead, an array of unknown length or one whose type defines a struct, union or enum; each comes after the declarations and definitions its type, and a definition's initializer, name. Its code follows, so `int size(void) { return N; }` above `N` and `table` compiles, and so does `static int counts[N];` below `N`."
    - Add the errors of `## Architecture Decisions` with their examples. A type definition may name no function and no variable that is not a `constexpr` object, even under `sizeof` or `typeof` (`struct Sized { int x[sizeof(table)]; }`), nor a constant that names one (`'SCRATCH' cannot be used in a type definition: …`). Definitions or declarations that need each other are an error: `constexpr int A = B + 1;` beside `constexpr int B = A + 1;`, and `constexpr size_t SPAN = sizeof(spans);` beside `static size_t spans[] = { SPAN };`, `'SPAN' cannot be declared: Cove cannot order it before the declarations its type or initializer names`.
- **7.4** ([:821](docs/spec.md#L821)): "A declaration the header prints, and the initializer of a reached `constexpr`, which the header defines (7.9), may not name a static of its module that the header does not declare" becomes "A declaration the header prints, and the initializer of a reached `constexpr` that names a function or variable, which the header defines (7.9), may not name a static of its module that the header does not declare, a constant its types header defines aside; the header prints its declarations in the order the `.c` does". The example stays.
- **7.5** ([:876](docs/spec.md#L876)): after "may not use a `static` function or variable of its module either", add "other than a file-scope `constexpr` object its types header defines (7.4)".
- **7.9** ([:1033](docs/spec.md#L1033)): "a `constexpr` object is defined there" becomes "a `constexpr` object that names a function or variable is defined there, while one its types header defines needs nothing (7.4)".
- **8.1** ([:1264](docs/spec.md#L1264)): "no use of a `static` function or variable of its module" gains "but a file-scope `constexpr` object its types header defines".

### Other documents

- `docs/std/test.md:248`: "or a `constexpr` defined from another" becomes "or a `constexpr` defined from a variable".
- `docs/build.md:801`: "while changing a type recompiles" becomes "while changing a type, or a constant its types header defines, recompiles".
- `docs/rationale.md:53` (Modules, Cost): add "A file-scope `constexpr` object that names only types and constants is defined in its import cycle's types header, so any declaration may use it wherever it stands, and changing one recompiles the modules that include that header. One that names a variable, as `sizeof(table)` does, is defined among its `.c`'s declarations, after the variable, so it too may be used above its definition, but in no type definition." Add to Not chosen: "Every constant in the types header: `sizeof(table) / sizeof(table[0])`, C's way of writing an array's length, needs `table`'s definition first, which the types header comes before. An error for a constant that names a variable used above its definition: the `.c` declares its statics ahead of all its definitions, so even a static sized by such a constant below it would have been an error."
- `ARCHITECTURE.md`:
    - Item 3 (resolution): `_declaring` and `_initializer` record what each file-scope function's or variable's declaration names (`Symbol::declaration_uses`) and a constant's first object (`object_use`); `Printed::Constant` defers a constant's header warnings; `place_constants` gives a constant that names neither a function nor a variable, nor an in-place constant, its `type_group`, and reports its deferred warnings.
    - Item 4 (line 8): `note_static_use`, `header_declaration` and `prints` treat a types-header constant (`Symbol::is_types_header_constant`) as the types header defines it.
    - Item 5 (line 9): the types header "prints its type groups, its types-header constants (`in_types_header`, `defined_constant`) and the instances they spell in `TypeOrder`'s global order". `TypeOrder` "orders the instances, the Cove type definitions and the types-header constants by what each needs complete or defined (an initializer's names and designators, `collect_init_deps`), reports a cycle, through a constant by its name (`cycle_message`), and reports a function, a variable or an in-place constant that a type definition names (`report_use`)". `emit_declarations` prints a module header's and a `.c`'s declarations depth first by `declaration_uses` (`emit_declaration` for each), the `.c` defining there the constants defined in place and the variables that cannot be declared ahead (`defined_with_declarations`), which `emit_top_level_group` then skips, and reports a cycle.
- `.agents/ssot/generated-c.md`:
    - Delete the gap line 19.
    - Add to `## Plan choices`: "From the constexpr-array-length plan (2026-12-05; the user decided the fix that day, that a constant whose initializer names a variable or function keeps working, and that it works above its definition): a file-scope `constexpr` object that names only types and constants is defined in its import cycle's types header, a node of `TypeOrder`, so it may be used anywhere, header declarations and copies included. One that names a function or variable, directly or through another constant, is defined among its `.c`'s declarations. Name resolution records what each file-scope declaration names (`declaration_uses`), and `place_constants` decides a constant's place. The module header and the `.c` print their declarations depth first by what each names, the `.c` defining there its constants defined in place and its variables that cannot be declared ahead. A type definition that names a function, a variable or an in-place constant is an error, and so is a cycle through a declaration."
    - Add to `## Known gaps`: "An operator of `std::ops` on structs (spec 8.8) under `sizeof` or `typeof` in a type definition calls an impl function the types header does not declare, which the C compiler reports (constexpr-array-length plan, 2026-12-05; rare)."
    - Add to `## Known gaps` (user decision, 2026-12-05): "Two cases are reported as cycles though C could print them in some order, as a definition waits for every function and variable its initializer names, address or `typeof` alike: two arrays of unknown length, one exported and one static, that name each other only by address, and a constant that reads `typeof` of an element inside its own array's initializer. The message says that Cove cannot order them (constexpr-array-length plan)."
    - Add to `## Known gaps` (user decision, 2026-12-05): "A constant defined in place that takes `sizeof` of an array of unknown length, which a test file names, is defined in the module header after `extern int main__primes[];`, which lacks the length, so the C compiler reports `sizeof` of an incomplete type, as it did before the constexpr-array-length plan. No order completes the array in a header; a Cove error at the name would need each name's operand context, as `typeof` of an element works there."
- `README.md`, `docs/tour.md` and `docs/from-c.md` need no change: none describes where a constant is printed.

---

## Potential Challenges

- A module whose only definitions are types-header constants now has no `.c`. A project test that lists compiled objects may change; check `make test`'s output and update such lists to the new truth.
- `TypeOrder` runs after every module is printed. The `.c` and module header must decide a constant's place without it, from `Symbol::type_group`; do not make that decision depend on `TypeOrder`'s result.
- `place_constants` runs once every module is resolved. Nothing between resolution and it may read a constant's `type_group`.
- The `.c`'s generated text changes order for every module with a static or a constant defined in place. A project test that compares generated C, such as `tests/deps`, may change; update it to the new truth.
- The `#line` before a definition the `.c`'s declarations print maps the declarations after it to the Cove lines after that definition, until the code's first `#line`. No diagnostic is expected there, as Cove has checked them; if `make test` shows one mapped there, report it rather than adding a mapping per entry.
- An `[[export]]` types-header constant whose C name a macro of an importer's C file defines is now an error in that importer, as a type's is. That is intended.[^prints]
- The diagnostics tests pin columns from the name's position and the group's. If `Expr::loc` of a `Name` is not its first character, fix the report's location, not the test.

---

## Critical Files

- [src/backend/emit_c.cpp:97](src/backend/emit_c.cpp#L97), `TypeOrder`: the precedent for ordering, its walk, `enter`'s cycle error and `report_self_containment`.
- [src/backend/emit_c.cpp:691](src/backend/emit_c.cpp#L691) to [:776](src/backend/emit_c.cpp#L776), `has_unrepeatable_type` and `emit_declarations`; [:964](src/backend/emit_c.cpp#L964), `emit_top_level_group`; [:1025](src/backend/emit_c.cpp#L1025), `emit_module_source`: the `.c`'s layout.
- [src/backend/emit_c.cpp:594](src/backend/emit_c.cpp#L594), `emit_cycle_types_header`, and [:1104](src/backend/emit_c.cpp#L1104), `emit_program`: why printing comes before ordering.
- [src/sema/resolve.cpp:97](src/sema/resolve.cpp#L97) to [:165](src/sema/resolve.cpp#L165), `resolve_group`, `printed_place` and `resolve_definitions`: the precedent for place-dependent resolution; [:709](src/sema/resolve.cpp#L709) to [:740](src/sema/resolve.cpp#L740), the header warnings; [:1416](src/sema/resolve.cpp#L1416), `resolve_expr`; [:1802](src/sema/resolve.cpp#L1802), `resolve_names`.
- [src/program.h:43](src/program.h#L43), `Printed`.
- [src/sema/check_inline.cpp:168](src/sema/check_inline.cpp#L168) and [:36](src/sema/check_inline.cpp#L36), `note_static_use` and `copy_blocker`.
- [src/sema/check.cpp:74](src/sema/check.cpp#L74), `check_group`, `header_declaration`, `report_repeated_tag`.
- [src/sema/check_c_names.cpp:27](src/sema/check_c_names.cpp#L27), `external` and `prints`.
- [tests/run/file_scope_later_types/main.cove](tests/run/file_scope_later_types/main.cove): the precedent test for spec 2.3.
- [tests/project/test_mocks.sh:842](tests/project/test_mocks.sh#L842): the reached-static cases.

---

## Non-Goals

- **Exported constants.** A constant stays `static` (spec 2.2, [.agents/ssot/lowering.md](.agents/ssot/lowering.md)); the types header would now allow `lib::N` for a types-header constant, but that is the user's decision.
- **std's other enumerator workarounds.** `std::hash`'s `FOLD_LOW` and `FOLD_HIGH` and `std::map`'s `NOT_FOUND` and `TAG_SHIFT` are public enumerators only because copies could not use a static; they could become private constants. That changes std's exported names and `docs/std/map.md`, so it is left for the user.
- **`std::ops` operators** under `sizeof` in a type definition: left to the C compiler, as the gap line records.
- **`constexpr int A = A + 1;`**: the initializer names the constant itself, which C reads as a use outside its lifetime; clang reports it, as today.
- **Another module's array of unknown length under `sizeof`**: `sizeof(lib::table)` with `int table[] = { … };` in lib fails in the C compiler wherever it stands, as lib's header declares `extern int lib__table[];`. Ordering a module's own declarations cannot complete another's. This is not new and is outside the constant fix.
- **A reached constant over an array of unknown length.** When a test file names `PRIME_COUNT`, the module header defines it after `extern int main__primes[];`, which has no length, so `sizeof(main__primes)` fails in the C compiler. Today's output fails the same way. No order can complete the array in a header, so the fix would be a Cove error at the name. That error needs the same operand context as the cycles in [^order], since `typeof` of an element works there. The user decided on 2026-12-05 to record it as a known gap in `.agents/ssot/generated-c.md`, not to fix it.

---

## Notes

[^repro]: Reproduced with the stack tip's compiler on single files. The overview's program: the types header defines `struct main__S { int x[main__N]; }` and `main.c` defines `main__N` after its includes. `int f(void) { return N; } constexpr int N = M + 1; constexpr int M = 3;` fails the same way in `main.c`, as constants print in source order. A generic struct of module `a` with `T items[N]` fails in the importer's `.c`, which defines the instance. `int arr[A];` with a constant `A` is the checker's error `'A' is static in its module, but the module's header prints it in the declaration of 'arr'`, and an exported `inline` or generic function using a constant is `… which is static in its module`. `struct S { int x[sizeof(table)]; }` with an exported `int table[4];` fails in clang with `use of undeclared identifier 'main__table'`, as does `sizeof(f())`.

[^c-order]: Reproduced with main's compiler (d3e75ee2). After `static const char *NAMES[] = { "a", "b", "c" }; constexpr size_t NAME_COUNT = sizeof(NAMES) / sizeof(NAMES[0]);`, the `.c` prints `static int main__counts[main__NAME_COUNT];` and `static void main__fill(int (*rows)[main__NAME_COUNT]);` among its declarations, above `main__NAME_COUNT`'s definition, and clang reports `use of undeclared identifier 'main__NAME_COUNT'`. Without any constant, `int f(void) { return t[1]; }` above `static int t[] = { 1, 2 };` fails as `use of undeclared identifier 'main__t'`, as `has_unrepeatable_type` keeps `t` from being declared ahead. So does `static int counts[4];` used above it, as a static without an initializer has no `definition` and line 731 skips it.

[^cost]: The first draft placed every constant in the types header and made a constant whose initializer names a variable or function an error, in about 21 code lines. The user decided on 2026-12-05 that such a constant keeps working. The second draft kept such a constant where the `.c` prints it today, in about 92 code lines, and left a use above its definition to clang. The user then decided that it works above its definition too, or is a Cove error at the use. The error would compare the use's group with the constant's in source order, in about 15 lines with the context it needs. But the `.c`'s declarations ahead name the constant before its definition even in C's order, so the error would also have to reject `static int counts[NAME_COUNT] = { 1 };` below `NAME_COUNT`, or the backend would need this order for those declarations anyway. Ordering the declarations once answers every use, needs no new error but the cycle, and fixes the arrays of unknown length and the statics without an initializer used above their definitions, which fail today.

[^resolution]: Four other ways to sort the constants were weighed. A walk of each constant's type and initializer after resolution would repeat `TypeOrder`'s walk of types and expressions in about 45 lines. It also could not tell which macro warnings to keep, as resolution would already have emitted or dropped them. Running `TypeOrder`'s walk before printing would register instances early and report its errors for constants that may name variables. Checking the constants in a first pass of the checker would know methods exactly, but it changes the order of diagnostics in existing tests and checks groups out of their order. Declaring in the types header the variables and functions a constant names fails for statics, as a header's `static int t[2];` is a tentative definition of another object in every importer, and for arrays of unknown length, whose `sizeof` needs the definition. The resolver already sees every name once, in order, with the place its text is printed in, so recording `declaration_uses` there serves both `place_constants` and the backend's order.

[^order]: The walk's edges come from the printed text, so every cycle it reports is one C cannot print in that order. Two cases are close to that line. A definition waits for every function and variable its initializer names, though an address needs only a declaration. Two arrays of unknown length, one exported and one static, that name each other only by address are then a cycle, while C could define the static one first. A constant names a variable only in `sizeof`, `alignof`, `countof` or `typeof`, as C23 6.7.1 allows a `constexpr` pointer only the null value. Of these, only `typeof` of an element works on an array of unknown length, so a constant that reads only an element's type inside its own array's initializer is reported too. Both need an array of unknown length whose initializer refers back to it; telling them apart would need resolution to track each name's operand context. The user decided on 2026-12-05 to accept both as reported cycles: the message says that Cove cannot order the declarations, and `.agents/ssot/generated-c.md` records them as a known gap.

[^c-declared]: `Symbol::c_declared` means the module's own `import c` headers declare the function or variable compatibly. The cycle's types header includes those headers, so the name is declared where the types header uses it. `place_constants` runs before the checker sets `c_declared`, so a constant that names such a function stays in place. That only keeps the constant where it would be without the C declaration.

[^object-error]: The checker could report the same names, but it would need a context for "inside a types-header definition" that lasts through tag members and generic struct members, beside `_in_header`. `TypeOrder` already walks exactly those definitions, and its "type definitions contain each other by value" error is the precedent for an error found while ordering. `cove check` runs `emit_program` without writing files (`src/main.cpp:730`), so the editor gets the error too. A generic struct that is never instantiated is not walked; it prints nothing, so nothing is wrong.

[^copies]: Both rules exist because a static is defined in its module's `.c` only. A types-header constant is defined in every translation unit that includes its module's header: an exported variable's declaration is in that header, an exported inline copy is in it, and a generic copy's file includes it (`copy_includes`). Keeping the errors would give a reason that is false, which the accuracy rule forbids. One exclusion in `note_static_use` answers both, since `copy_blocker` reads `Decl::static_name`, which `note_static_use` sets.

[^prints]: A type or an enumerator of a module is checked against the C file of every module whose types header includes its module's, as that is where its C is printed. A types-header constant is now printed in the same place, so the same rule applies. A program that compiled before and now fails needs an `[[export]]` name on a static constant that an importer's header defines as a macro.

[^warnings]: Today the resolver treats a constant's type as printed in the module header, unless the group says `static`, and its initializer as printed in place, so a reached constant's initializer in the module header gets no warning and an unreached constant's type gets one it should not. Deferring both until `place_constants` knows the place makes every constant's warnings follow where its text is printed. A reached constant defined in place, whose initializer the module header prints, still gets none, as today; reaching it is a test build's white-box access, and the gap stays as it was.

[^no-attr]: The module header's reached constant carries `[[maybe_unused]]`, and keeps it for a constant defined in place. A hand-written copy of the new types-header output, with `#line` directives defining `static constexpr size_t a__N = 4;` and a `constexpr` array, included by a `.c` that uses neither, compiles with clang 20 under the strict flags of `tests/run.sh` plus `-Wunused -Wunused-const-variable` with no warning: clang reports unused internal declarations of the main file only, and a types header never is one.

---

## Implementation Notes

- **Start point and drift.** Implemented on `feature/constexpr-array-length`, started at 47062433 (the tip of `feature/str-empty-null`). None of the three branches below it touched the files of `src/` the plan names; the line numbers of `src/` held. `lib/std/fmt.cove` had moved: `feature/std-parsing-follow-ups` made `BIG_LIMBS` 41, with a new reason in its comment, so step 7 writes `constexpr size_t BIG_LIMBS = 41;` under that reason, `/** A Big's limbs: exact_bits' operands stay below 2,553 bits, 40 limbs, and a shift writes one more. */`, without the `internal:` an enumerator needed, rather than the plan's 64. `docs/build.md`'s sentence is now at line 835.
- **User decisions added at the start (2026-12-05).** The plan was amended in its in-progress commit with two decisions the user made after it was written: the false cycles of [^order] are reported, with `cycle_message` saying that Cove cannot order the declarations, and both they and the reached constant over an array of unknown length (Non-Goals) are known gaps in `.agents/ssot/generated-c.md`.
- **A declaration that names itself.** The ordered walk of `emit_declarations` does not follow a use of the declaration itself (`use.sym != &sym`), as `TypeOrder::visit_deps` skips its own group: `static void *selfs[] = { &selfs };` is valid C, which the plan's walk would have reported as a cycle.
- **A module whose only code the declarations define.** `emit_module_source` wrote no `.c` when its code and copies were empty. A module whose only definitions are those `defined_with_declarations` gives, such as one with only `int weights[] = { 1, 2 };`, would then lose its definition, so the test also reads `declarations.text()`, which holds nothing else that the code lacks. `ring.cove` of the run test pins it with an exported `weights` that `main` prints, which links only if ring's `.c` is written.
- **Names.** The header's reached constant flag in `emit_declaration` is `header_defines`, not the plan's `in_header`, so the plan's step 5 grep (`in_header = sym`) holds. In `report_repeated_tag` the variable test reads `sym != nullptr && sym->kind == SymbolKind::Variable && header_declaration(decl) != nullptr`, the plan's two tests in the order clang-tidy's null analysis follows.
- **Verification.** `make` (clang-tidy, ASan, UBSan) and `make test` through the guard pass: 529 passed, 0 failed, 1 skipped (simdutf, not installed). The worktree has no docs venv, so `make test` did not run its MkDocs check; `mkdocs build --strict` with the main tree's venv passes. By hand: the overview's program prints `4`, with `main__N` only in `main.types.cove.h`, before `struct main__S`; the run test's `main.c` defines `NAMES`, `NAME_COUNT`, `primes`, `PRIME_COUNT`, `TWICE`, `COLORS`, `COLOR_COUNT` and `SHADES` among its declarations, declares `counts` and `fill` after `NAME_COUNT` and `tallies` ahead, and defines none of them again below. The two false cycles and the reached constant's gap behave as the known-gap lines say: `int *a[] = { &b[0] };` beside `static int *b[] = { &a[0] };` (and beside an exported `b`) and `constexpr size_t W = sizeof(typeof(vals[0]));` beside `size_t vals[] = { W };` report the cycle, and a test naming `PRIME_COUNT` gets clang's `invalid application of 'sizeof' to an incomplete type 'int[]'` in `lib.cove.h`.
- **Audit round 4, on round 3's fixes only.** The reviewer ruled the operator finding closed for the forms cited and the copies finding partial, with two BLOCKING items. First, `note_constant_call` credited an impl call to the constant being checked, not the one whose text holds it: an `auto` constant's initializer is checked when its type is first needed (`decl_type`), so in `constexpr size_t A = B * 2;` above `constexpr auto B = sizeof(((S){ 1 }).get());` the call was A's, B stayed in the types header and clang reported `main__S__get`. The invariant now: a call is recorded on the constant whose initializer holds it, as `decl_type` sets `_constant` to the declaration's own constant, or null, while it checks an inferred initializer, and restores it; `check_constants` sets it for the rest, and no other code checks a constant's initializer. Second, only a definition printed the prototypes of the copies it calls, so any other declaration that calls one, such as `static int t[sizeof(one<long>())];`, which the plan declares ahead now, named an undeclared copy. The rule is now `emit_declarations`' for every entry: it renders the entry, then prints the prototypes of the copies newly registered, then the entry, so `emit_declaration` lost its prototype code and its `Program` and `Instances` parameters. The run test pins both (`DOUBLED` over `METHOD_SIZE`, and `sized`, printing `8 4 0`), and `test_mocks.sh`'s `copied` project pins a reached constant in place whose definition in the module header calls a copy. Left for the user, as FOUND LATER: a struct operator of `std::ops` written directly in a type definition is not reported by Cove (the known gap of `generated-c.md`, origin `original`), and a module header that defines copies for a reached constant drops their includes and prototypes when it has no exported inline copies (`emit_module_header`, origin `base`).
- **Verification after round 3's fixes.** On the rebased branch with `make simdutf SIMDUTF_REPO=~/cpp/external_repos/simdutf` run first, `make` (clang-tidy, ASan, UBSan) and `make test` through the guard pass, after round 4's fixes too: 532 passed, 0 failed, 0 skipped; `mkdocs build --strict` with the main tree's venv passes. By hand: the run test's `main.c` prints the prototypes of `main__one__long` and `main__one__char` just before `main__SIZERS`, and of `main__one__short` before `main__RESULT_SIZE`, which, with `TOTAL_SIZE` and `SCALED_SIZE`, `main.c` defines among its declarations; `main.types.cove.h` defines `main__GOT_SIZE` before `struct main__Uses`.
- **Size.** Against 47062433, `src/` grows by 291 lines in all and 172 code lines, by the formula of `## Verification`. Before audit round 1 the figures were 257 and 152; its fixes (the order-independent placement, `TypeOrder`'s path, the method's place) and round 2's (the trait call) added the rest, after trims that the reviewer suggested (`printed_place` reads `_declaring`). The code passes its budget of 165 by 7 lines and the total its budget of 240 by 51, most of them the doc comments and blank lines the conventions ask of the two functions `emit_declarations` became, of `first_object`, `_path` and the resolver's new members and helpers. After the rebase on `feature/pkg-versions` and round 3's fixes, against 4ce082b0, `src/` grows by 342 lines in all and 198 code lines, round 4's fixes included: within the raised budget's 200 code lines, and 7 lines past its about 335 in all.
- **Audit round 1, cycles through constants.** The reviewer found two cycles reported with the wrong cause. `place_constants` counted a constant met again while placing it as placed, so in `constexpr int B = A; constexpr int A = B + C; constexpr int C = (int)sizeof(t);` the answer depended on the order of `ModuleScope::symbols`, an unordered map: `B` could land in the types header beside an in-place `A`, giving `'A' cannot be used in a type definition`. And `TypeOrder` chose the message by the node met again, so `struct S { int a[SZ]; }` beside `constexpr size_t SZ = sizeof(struct S);` gave `type definitions contain each other by value`. The plan's rules ("a constant met again counts as placed", "the node met again decides the message") caused both. The invariant now: a constant is in place exactly when it or a constant it names, at any depth, names a function or variable, and its `object_use` is the first such one found depth first in the order of `declaration_uses` (`first_object`); every answer is computed before any is set, so it depends on what the constants name alone, the constants of a cycle agree, and the cycle reaches `TypeOrder` (all in the types header) or the `.c`'s walk (all in place), which report it. Its readers, `is_types_header_constant` (the checker, the C-name check, the backend), `in_types_header` and `report_use`'s message, read only the final answers. `TypeOrder` keeps `_path`, exactly the definitions in the visiting state, in order, each with the constant its group defines; a cycle is reported at the first constant on the path from the definition met again, by `cycle_message`, and only a cycle with no constant gets the by-value message. Spec 7.4 now says such declarations are an error "at one of them", as the `.c`'s walk reports the declaration it meets again, which need not be a constant. `tests/diagnostics/declaration_cycles` holds both repros.
- **Audit round 1 and 2, method calls.** `report_use` reports a method called through `.` or `->` at the member's name, rather than the plan's `expr->loc`, which is the call's `(`, and one called through its trait, `Tr::m(p)`, at that name, `'Measured::measure' is a function, …`; the checker sets `Expr::method` for those two calls only (`check_impl.cpp`), and the trait's name is no function, so the name branch reports neither. Round 1's fix had reported only the first kind, on the false ground that `T::m(p)` was a name the name branch reported; round 2 found the trait call silent, so a type definition holding one reached clang's undeclared mangled name. The plan's rule that only a call through `.` or `->` keeps a constant in place missed the trait call too: the resolver then also set `object_use` for a call whose callee is a name bound to a trait, spelled as written (the checker does since round 3's fix, below), so such a constant is defined in place and a type definition naming it gets `'MEASURE' cannot be used in a type definition: it depends on 'Measured::measure', …`. Both keep a constant in place and are reported in a type definition. They are not every call that only the checker resolves to a function: audit round 3 found a third, an operator of `std::ops` on structs (below). `tests/diagnostics/types_header_names` pins both kinds.
- **Audit round 1, tests.** Added for behaviour the plan gave no test: the deferred header warnings (`tests/diagnostics/macro_places`: a types-header constant over `V` warns, an in-place one does not), the module header's order (`test_mocks.sh`'s `fixed` project declares `copy`, sized by `table`, above `table`) and a reached types-header constant of anonymous struct type there, `K`, which the header no longer declares twice, and a method call in a type definition and in a constant (`tests/diagnostics/types_header_names`: `'norm' is a function, …` and `'NORM' cannot be used in a type definition: it depends on 'norm', …`).
- **Audit round 3, resolved by the user (2026-12-05).** The final round found two BLOCKING regressions, both present since round 1's tree. First, what the `.c` defines among its declarations could not name a generic function's copy, as `emit_module_source` printed the declarations before the copies' prototypes, and copies are found only while printing: `static int (*fns[])(void) = { &one<int>, &one<char> };` and `constexpr size_t K = sizeof(one<long>());` failed in clang with `use of undeclared identifier 'main__one__int'`. Second, an operator of `std::ops` on structs in a constant's initializer, `constexpr size_t K = sizeof((V){ 1 } + (V){ 2 });`, left the constant in the types header, where the impl function is undeclared, as the placement was decided in the resolver, before the checker knows which expressions call impl functions; the same root kept a constant over a function-pointer member call in place. The user chose the full fixes and raised the budget (above). Generic copies: `emit_declarations` renders each declaration first, which registers the copies it calls, then prints the prototypes of the copies registered but not yet printed (`copy_prototypes`, counted by `Instances::declared_functions`, reset by `start_module`), then the declaration (round 4 made this every declaration, not only a definition); `emit_generic_copies` prints the prototypes left and the definitions, so each prototype and results struct appears once. Placement: `check_types` checks every module's constants first (`Checker::check_constants`), where `note_constant_call` records the first impl function a constant calls, through `.`, `->`, its trait or an operator, in its `object_use`; `Checker::place_constants` then closes `object_use` over the constants each names until no more change, and only then does `check_module` check every other group. The resolver's member and trait fallback is gone, so a call through a function pointer member names no function and its constant may stand in a type definition. Collection gives every constant its group as `type_group`, and `is_types_header_constant` reads an empty `object_use`. One rule read placement while the constants were checked: `note_static_use`'s error for a static a reached constant names. While a constant is checked, `header_declaration` counts it as printed in its header whatever its place, and for a function or variable it names the constant is in place, so the error stands; for a constant it names it holds only if that constant is in place, which then puts the reached one in place too, so it waits in `Program::placed_diagnostics` beside the resolver's header warnings (renamed from `HeaderWarnings`), and `place_constants` reports each that holds where its constant is. `test_mocks.sh` pins it with a constant in place through a variable and one through a method call, each named by a reached constant. `place_constants` replaced `first_object` by that fixpoint over the constants in source order, which gives the same set in place, each with a function or variable it depends on, and needs no `<functional>`. `defined_with_declarations` took the header's case as `statics`, and `emit_declarations` returns the `<stdarg.h>` include, trims the budget asked for. `tests/run/file_scope_later_constants` pins all four programs: the dispatch table of copies, `sizeof(one<short>())`, the operator and a method call in constants, and `GOT_SIZE`, over a function pointer member, in `struct Uses`, printing `8 1 4 4 4 4`.