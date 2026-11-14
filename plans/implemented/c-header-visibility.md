# C Header Visibility, Must-Use and `module::c_name` — Implementation Plan

## Overview

Phase 2 of [c-header-import.md](plans/implemented/c-header-import.md). Today every module sees every header's names: `read_c_headers` ([src/sema/c_headers.cpp:253](src/sema/c_headers.cpp#L253)) parses all headers as one C file into one `Program::c_declarations`. This plan gives each module the C names of its own `import c` headers and of the headers of the modules it imports directly, no further (spec 2.2, 2.4). It makes a C function that its header marks `[[nodiscard]]` or `__attribute__((warn_unused_result))` must-use (spec 6.1). It lets `m::name` reach a C name that module `m`'s own headers declare or define as a macro, printed unqualified, so `libc::remove(path)` reaches C's `remove` past a Cove `int remove(int x)` (spec 2.5). And it lets Cove source use names containing `__`, such as `__builtin_expect` and `__func__`: only declaring such a name in Cove stays an error (spec 3.6).

The work is in the header reader (`src/sema/c_headers.{h,cpp}`), the program model (`src/program.h`, `src/parse/ast.h`), the parser's type oracle (`src/sema/collect.{h,cpp}`), name resolution (`src/sema/resolve.cpp`), the checker (`src/sema/check*.cpp`), and for the `__` rule the lexer, the parser and the import scanner (`src/lex/lexer.{h,cpp}`, `src/parse/`, `src/modules/imports.cpp`). The generated C does not change: `cove_types.h` still includes every header.

**Budget: `src/` grows by at most 115 lines of code and 190 lines in total** (insertions minus deletions, comments and blank lines included in the total). About 57 code lines are in `c_headers.cpp`, 30 in `resolve.cpp`, and the rest are small edits elsewhere. Moving the `__` check adds about as many lines as it deletes (the lexer's list of predefined `__` names goes). Tests and docs are extra: three diagnostics tests, two error tests, and an edit to `run/std_libc`.

---

## Architecture Decisions

### Decisions made by the user (2026-11-13)

1. A module sees the C names of its own `import c` headers and of the headers of the modules it imports directly, no further. A header makes visible what it declares in C's meaning, including what it includes itself (`stdio.h` brings `size_t`).
2. Names starting with `__` are left out of what a header makes visible: lookup does not find them, so a use passes through to C with unknown type, while their types stay available inside the C types that use them. `_` plus an uppercase letter is not filtered.
3. Using a name that contains `__` is allowed; only declaring one in Cove is an error (spec 3.6's exemption for names from C). The check moves from the lexer to where Cove declarations are made.
4. `warn_unused_result` counts as `[[nodiscard]]` (spec 6.1).
5. `m::name` reaches the C names of module m's own `import c` headers only, not those m sees through its imports. It reaches macros of those headers too (`libc::EOF`, `libc::stdout`, `libc::isdigit(c)`), printed bare. When m has a Cove declaration `name`, the Cove declaration wins.
6. Cove does not report names that no module, header or local declares; they go to the C compiler.
7. Out of scope: an escape hatch that gives a `__` name a type and visibility (`import c "h" { __foo };`), and a stricter opt-in visibility flag (wanted later).

### Each distinct set of headers is parsed as its own C file

_Superseded by the user's decision of 2026-11-14 in `## Implementation Notes` (Visibility redesign)._

A module sees exactly what a C file sees that includes the headers of its own `import c` lines and of the modules it imports directly, in `cove_types.h` order. `read_c_headers` computes that set of headers for each module, and parses each distinct set once with libclang, as phase 1 parsed the single set.[^per-set] Modules with the same set share one `CDeclarations`. A program with no `import c` never calls libclang, as before.

| Modules | Sets parsed |
|---|---|
| `main` imports `std::libc`; `std::libc` has 14 `import c` lines | one: libc's 14 headers (both modules see them, and `std::libc`'s own set is the same) |
| `geo` has `import c "math.h"; import c "stdio.h";`, `main` has `import geo; import c "stdio.h";` | two: `{stdio.h, math.h}` (what both see, and `geo`'s own) and `{stdio.h}` (`main`'s own) |
| `b` imports `main`, `main` imports `b` and has `import c "stdio.h";` (a cycle) | one: `{stdio.h}` |

"Imports directly" is any `import` of a module (`Import::target`), with or without a brace list or `as`, the same rule [impl_in_scope](src/sema/impls.cpp#L10) uses for impl functions. That rule is the precedent for the visibility, and phase 1's `read_c_headers` for the reading.

Tag identity stays program-wide: one `HeaderReader` reads every set and keeps its map of tags by USR, so `struct tm` or `div_t`'s anonymous struct is the same `TagInfo` in every set, and its members are read once.[^usr-stable]

### Each module gets two declaration sets: what it sees and what it exports

_The two sets remain, but how they are read changed: see `## Implementation Notes` (Visibility redesign)._

`Module::c_visible` is what the module sees: its own headers and its direct imports' own headers. `Module::c_exported` is the declarations of its own headers only, which `m::name` reaches from an importer. Both point into `Program::c_declarations`, a `std::map` keyed by the header names joined with `\n`. The empty key holds no declarations, so both pointers are never null once `read_c_headers` has run.

`read_c_headers` stops at the first set that has libclang errors, so a missing header is reported once, at its first `import c` line.

### Name resolution binds C names, in the module that writes them

`NamePath` gets a third binding beside `sym` and `local`: `const CName *c_name`, the C declaration it names. The resolver sets it for a name that no module-level symbol or local declares, from the module's `c_visible` (values for value names, typedefs for type names). The checker reads the type from `c_name` instead of looking names up itself.[^bind-in-resolver] `Checker::c_name_type` is deleted.

`CDeclarations::typedefs` and `values` map names to a `CName`: the type, and for a function whether it is must-use.

### Names starting with `__` are left out of every set

The reader does not record a typedef, function, variable, enumeration constant or macro whose name starts with `__` (reserved for the implementation, C23 7.1.3). Their types stay available inside the C types that use them, because the reader converts canonical types. `_` plus an uppercase letter is not filtered (`_Exit`, `_IOFBF`). Tags and enumerations named with `__` are still read, so `enum __socket_type`'s constants (`SOCK_STREAM`) stay visible.

Since only declaring a `__` name is an error (next decision), Cove source may use such a name: `__low_internal()` from a header is unbound, has unknown type, and is emitted as written.

### Only declaring a name with `__` is an error

The check that a name contains no `__` (spec 3.6) moves from the lexer, which rejects every identifier today ([src/lex/lexer.cpp:299](src/lex/lexer.cpp#L299)), to the places where Cove source declares a name. So `__builtin_expect(x, 1)`, `__func__`, `__INT_MAX__` and a header's `__errno_location()` are usable, and `int my__var;` is still an error, with today's message. The lexer's list of predefined `__` names (`PREDEFINED_DOUBLE_UNDERSCORE`) is deleted, since a use never needs the exemption.

The check runs on these declarations:

| Declaration | Site |
|---|---|
| a declarator: variable, function, typedef, parameter, struct or union member, impl function, destructuring element | `Parser::parse_declarator` ([src/parse/parse_decl.cpp:915](src/parse/parse_decl.cpp#L915)) |
| a struct, union or enum tag that is defined or declared (`struct S { … }`, `struct S;`) | the `declare` of the tag name ([src/parse/parse_decl.cpp:781](src/parse/parse_decl.cpp#L781)) |
| an enumerator, a composed field, a trait | [src/parse/parse_decl.cpp:840](src/parse/parse_decl.cpp#L840), [823](src/parse/parse_decl.cpp#L823), [477](src/parse/parse_decl.cpp#L477) |
| a module path segment, a listed name, an `as` alias in an import | the import scanner's `expect_identifier` ([src/modules/imports.cpp:117](src/modules/imports.cpp#L117)) |

Labels are not checked: they are never mangled and live in their own namespace. A tag that is only named (`struct __locale_struct *p;`) is a use of a C tag, not a declaration. Like today's lexer check, the error does not stop its stage.[^dunder-sites]

### `m::name` reaches the C names of module m's own headers, and the Cove declaration wins

After `m::`, where `m` is a module bound in the file, a name resolves to C when module m has no own declaration `name` and m's own headers (`c_exported`) declare it as a typedef, function, variable or enumeration constant, or define it as a macro. The resolver drops the `m::` segment, so the backend prints the name as C spells it, and binds `c_name` from `c_exported`.[^strip]

| Source (importer of `std::libc`, with its own `int remove(int x)`) | Resolves to | Generated C |
|---|---|---|
| `remove(8)` | the module's Cove `remove` | `main__remove(8)` |
| `libc::remove(path)` | C's `remove`, type `int (const char *)` | `remove(path)` |
| `libc::size_t n = (libc::size_t)4;` | C typedef `size_t` | `size_t n = (size_t)4;` |
| `libc::stdout`, `libc::EOF`, `libc::isdigit('7')` | macros: unknown type, never must-use | `stdout`, `EOF`, `isdigit('7')` |
| `libc::nope()` | nothing | error `module 'std::libc' has no declaration named 'nope'` (unchanged) |
| `low::low_shadowed()`, where `low.cove` defines `int low_shadowed()` and `low.h` declares `Pt *low_shadowed(void)` | the Cove function: m's own declaration wins | `low__low_shadowed()` |
| `mid::printf("x")`, where `mid` only has `import std::libc;` | nothing: mid's own headers are none | error `module 'mid' has no declaration named 'printf'` |

The parser's `ModuleTypeOracle` answers `m::name` from `c_exported`'s typedefs when module m has no own symbol `name`, so `(libc::size_t)x` parses as a cast in pass 2. In pass 1, module bindings do not exist yet, so `m::name` is never a type there, as for Cove types.

### A C function is must-use when libclang reports a `WarnUnusedResultAttr` on it

libclang gives `[[nodiscard]]`, `[[gnu::warn_unused_result]]` and `__attribute__((warn_unused_result))` all as a child cursor of kind `CXCursor_WarnUnusedResultAttr`, also on a later redeclaration that inherits it.[^attr-probe] The reader sets `CName::must_use` for such a function. `Checker::warn_unused_result` warns for a call whose callee, without parentheses, is a name with a must-use `c_name`, with the same message as for Cove functions. A function a header also defines as a macro has no `c_name`, so it is never must-use.

### Macros: per set for names, program-wide for struct members

`CDeclarations::macros` holds the macro names of one set. They are removed from that set's `values` (phase 1's rule, per set) and make `m::name` resolve. `Program::c_macros` is the union of every set's macros. `Checker::lookup_unpromoted` uses it for phase 1's rule that a C struct member a header defines as a macro (POSIX `sa_handler`) is left to C, because every header's macros apply in the generated C.[^macro-union]

### The generated C keeps including every header

`cove_types.h` still includes every header, so a C name that a module cannot see passes through to the C compiler with unknown type and compiles, as the user decided. Per-module includes are a non-goal.[^includes]

---

## Public API

`src/sema/c_headers.h`:

```cpp
/** A name a C header declares, as name resolution binds it (NamePath::c_name). */
struct CName {
    /** The type a typedef denotes, or the type of a function, variable or enumeration constant. */
    const SemType *type = nullptr;

    /** A function its header marks `[[nodiscard]]` or `__attribute__((warn_unused_result))` (spec 6.1). */
    bool must_use = false;
};

/**
 * What the frontend knows of one set of `import c` headers (spec 2.4), read through libclang as one C file that
 * includes them. Names starting with `__` are left out (C23 7.1.3). A name missing here has unknown type: a macro, a
 * name from a header reached only through `#include`, or a C type the frontend does not model.
 */
struct CDeclarations {
    /** Typedef names. The parser reads these names as type names. */
    std::unordered_map<std::string, CName> typedefs;

    /** Functions, variables and enumeration constants. A name these headers also define as a macro is left out. */
    std::unordered_map<std::string, CName> values;

    /** Names these headers define as macros: left out of `values`, and reachable as `m::name` (spec 2.5). */
    std::unordered_set<std::string> macros;
};

/**
 * Read the `import c` headers through libclang. Each module gets the declarations of the headers it sees,
 * `Module::c_visible` (its own and its direct imports' own, spec 2.2), and of its own, `Module::c_exported` (spec
 * 2.5). Each distinct set of headers is parsed once, as one C file that includes them in `cove_types.h` order, into
 * `program.c_declarations`; `program.c_macros` collects every set's macro names. Struct and union members go into
 * the tags of `program.types`. A program that imports no header never calls libclang.
 *
 * @param cflags - the C compiler's flags, so libclang sees the same include directories and macros.
 * @param c_dir - the directory of `cove_types.h`, where a quoted header is searched first, as the C compiler does.
 * @returns false after reporting the libclang errors of the first set that has any.
 */
bool read_c_headers(Program &program, const std::vector<std::string> &cflags, const std::string &c_dir);
```

`src/program.h`:

```cpp
// struct Module, after `ModuleScope scope;`
/** The C declarations this module sees: its own `import c` headers and its direct imports' own (spec 2.2). */
const CDeclarations *c_visible = nullptr;

/** The C declarations of its own `import c` headers, which `m::name` reaches from an importer (spec 2.5). */
const CDeclarations *c_exported = nullptr;

// struct Program, replacing `CDeclarations c_declarations;`
/**
 * Declarations of the `import c` headers (spec 2.4), one entry per distinct set of headers that a module sees or
 * exports, keyed by the header names joined with newlines; the empty key has none. Filled by read_c_headers.
 */
std::map<std::string, CDeclarations> c_declarations;

/** Every name a header defines as a macro: a C struct member by such a name is C, as `sa_handler` is in POSIX. */
std::unordered_set<std::string> c_macros;
```

`src/parse/ast.h`, `struct NamePath`, after `LocalRef local;` (with `struct CName;` declared beside `struct Symbol;`):

```cpp
/**
 * Resolution: the C header declaration this names, for a name no module or local declares (spec 2.4, 2.5); null if
 * the headers the module sees do not declare it, or define it only as a macro.
 */
const CName *c_name = nullptr;
```

Changed signatures:

```cpp
// src/lex/lexer.h, a free function replacing the private Lexer::check_identifier
/** Report `name`, declared in Cove at `loc`, if it contains `__`, which mangled names use (spec 3.6). */
void check_declared_name(std::string_view name, const Loc &loc);

// src/parse/parser_internal.h, class Parser, after expect_identifier
/** expect_identifier for a name this declaration declares: one containing `__` is reported (spec 3.6). */
Ident expect_declared_name(std::string_view what);

// src/sema/collect.h
explicit ModuleTypeOracle(const Module &module);   // drops `c_declarations`; reads module.c_visible

// src/sema/check_internal.h
Checker(TypeTable &types, const ImplTable &impls, const std::unordered_set<std::string> &c_macros);
// removed: Checker::c_name_type
```

---

## Internal Structure

`src/sema/c_headers.cpp`, in the anonymous namespace.

`HeaderReader` now reads several translation units into different outputs, keeping `_tags` across them:

```cpp
class HeaderReader {
public:
    explicit HeaderReader(TypeTable &types) : _types(types) {}

    /** Read the top-level declarations of `unit` into `out`, then remove from `values` each name in `out.macros`. */
    void read(CXTranslationUnit unit, CDeclarations &out);

    /** Record one top-level cursor: a typedef, function, variable, tag, enumeration (its constants) or macro. */
    void read_declaration(CXCursor cursor);

private:
    // convert, convert_unqualified, convert_function, tag_of, collect_fields: unchanged
    TypeTable &_types;
    CDeclarations *_out = nullptr;
    std::unordered_map<std::string, TagInfo *> _tags;  // by USR, across every set
};
```

`read_declaration` with the filter and the must-use flag:

```cpp
void HeaderReader::read_declaration(CXCursor cursor) {
    CXCursorKind kind = clang_getCursorKind(cursor);
    std::string name = take(clang_getCursorSpelling(cursor));

    // A name reserved for the implementation (C23 7.1.3), such as `__off_t`, is not made visible (spec 2.4); the
    // types that use it are converted canonical, so they keep its meaning.
    bool visible = !name.starts_with("__");

    if (kind == CXCursor_TypedefDecl && visible) {
        _out->typedefs[name] = CName{convert(clang_getTypedefDeclUnderlyingType(cursor))};
    } else if ((kind == CXCursor_FunctionDecl || kind == CXCursor_VarDecl || kind == CXCursor_EnumConstantDecl) &&
               visible) {
        _out->values[name] = CName{convert(clang_getCursorType(cursor)),
                                   kind == CXCursor_FunctionDecl && is_must_use(cursor)};
    } else if (kind == CXCursor_StructDecl || kind == CXCursor_UnionDecl) {
        tag_of(cursor);  // unchanged, with its comment
    } else if (kind == CXCursor_EnumDecl) {
        tag_of(cursor);
        clang_visitChildren(cursor, visit_declaration, this);
    } else if (kind == CXCursor_MacroDefinition && visible) {
        _out->macros.insert(name);
    }
}
```

`is_must_use` is a free function with a captureless callback, like `visit_field`:

```cpp
/** `clang_visitChildren`'s callback: set the `bool` in `found` when the child is a must-use attribute. */
CXChildVisitResult visit_attribute(CXCursor child, CXCursor /*parent*/, CXClientData found);

/**
 * True for a function its header marks `[[nodiscard]]` or `__attribute__((warn_unused_result))`: libclang reports
 * both spellings, and the attribute a redeclaration inherits, as a WarnUnusedResultAttr child (spec 6.1).
 */
bool is_must_use(CXCursor function);
```

The headers of one module:

```cpp
/**
 * The headers of `module`'s own `import c` lines and, with `with_imports`, of the modules it imports directly
 * (spec 2.2); a header an imported module reaches only through its own imports is not included.
 */
std::unordered_set<std::string> header_names(const Module &module, bool with_imports);
```

It loops over `module.imports.imports`. A `CHeader` import adds `import.header`. A module import with `target != nullptr` adds `header_names(*import.target, false)`, when `with_imports` is set.

The sets, parsed once each:

```cpp
/** Reads each distinct set of `import c` headers once, as one C file that includes them (spec 2.4). */
class HeaderSetReader {
public:
    /** Takes the flags as `const char *`, with `-w` appended, and the in-memory file's path `<c_dir>/cove-c-headers.c`. */
    HeaderSetReader(Program &program, const std::vector<std::string> &cflags, const std::string &c_dir);

    /** The declarations of the headers named in `names`, parsed on first use; null after reporting libclang's errors. */
    const CDeclarations *declarations(const std::unordered_set<std::string> &names);

private:
    /** Parse `imports` as one C file into `out`; false after reporting libclang's errors. */
    bool parse(const std::vector<const Import *> &imports, CDeclarations &out);

    Program &_program;
    std::vector<const Import *> _headers;  // Program::c_headers(): each header's first import, in cove_types.h order
    std::vector<const char *> _args;
    std::string _path;
    HeaderReader _reader;
};

const CDeclarations *HeaderSetReader::declarations(const std::unordered_set<std::string> &names) {
    std::vector<const Import *> imports;
    std::string key;

    for (const Import *import : _headers) {
        if (names.contains(import->header)) {
            imports.push_back(import);
            key += import->header + "\n";
        }
    }

    auto [entry, is_new] = _program.c_declarations.try_emplace(key);

    if (is_new && !imports.empty()) {
        if (!parse(imports, entry->second)) {
            return nullptr;
        }

        _program.c_macros.insert(entry->second.macros.begin(), entry->second.macros.end());
    }

    return &entry->second;
}
```

`parse` is the body of today's `read_c_headers` from `std::string source = headers_source(imports);` to the end, with `_args` and `_path`, and `_reader.read(unit, out)` in place of the visit and `drop_macros()`. `drop_macros` is deleted; its loop moves into `HeaderReader::read`.

```cpp
bool read_c_headers(Program &program, const std::vector<std::string> &cflags, const std::string &c_dir) {
    HeaderSetReader sets(program, cflags, c_dir);

    for (const auto &module : program.modules) {
        module->c_visible = sets.declarations(header_names(*module, true));

        if (module->c_visible == nullptr) {
            return false;
        }

        module->c_exported = sets.declarations(header_names(*module, false));

        if (module->c_exported == nullptr) {
            return false;
        }
    }

    return true;
}
```

`src/sema/resolve.cpp`, in `Resolver`:

```cpp
/**
 * True for `m::name` where `m` is a module bound in this file that declares no `name` of its own, and whose own
 * `import c` headers declare `name` or define it as a macro (spec 2.5).
 */
bool names_c_through_module(const NamePath &path) const;

/**
 * Bind a name that file-scope lookup did not find to the C declaration it names (spec 2.4, 2.5): an unqualified
 * name from the headers this module sees, `m::name` from module m's own headers, with `m::` dropped so it prints as
 * C spells it. `c_name` stays null for a macro or an undeclared name.
 *
 * @param as_type - look in the typedefs, else in the values.
 * @returns false for a qualified name that names no C declaration either; lookup has already reported it.
 */
bool bind_c_name(NamePath &path, bool as_type) {
    const CDeclarations *c = _module.c_visible;

    if (path.is_qualified()) {
        if (!names_c_through_module(path)) {
            return false;
        }

        c = _scope.module_bindings.at(path.segments[0].name)->c_exported;
        path.segments.erase(path.segments.begin());
    }

    const std::unordered_map<std::string, CName> &names = as_type ? c->typedefs : c->values;
    auto found = names.find(path.segments[0].name);
    path.c_name = found != names.end() ? &found->second : nullptr;

    return true;
}
```

`src/sema/check.cpp`, `warn_unused_result` with the C case:

```cpp
void Checker::warn_unused_result(const Expr *call) {
    const Symbol *function = called_function(call);
    const Expr *callee = strip_parens(call->lhs);
    const CName *c_function = callee->kind == ExprKind::Name ? callee->name.c_name : nullptr;

    // A C function is must-use only if its header marks it so (spec 6.1).
    if (function == nullptr && (c_function == nullptr || !c_function->must_use)) {
        return;
    }

    if (function != nullptr) {
        // today's body: type, returns_value, misplaced; return if !returns_value || misplaced || is_discardable
    }

    Ident name = callee_ident(call);
    warning(name.loc, "result of '" + name.name + "()' is unused; cast it to (void) to discard it (spec 6)");
}
```

---

## Ordered Implementation Steps

1. **Check the base.** `make` and `make test` pass on `main`. The build is broken from step 2 until step 5 ends; check it there.

2. **Data model: `src/sema/c_headers.h`, `src/program.h`, `src/parse/ast.h`.**
   - `c_headers.h`: add `CName` before `CDeclarations`; change `typedefs` and `values` to `std::unordered_map<std::string, CName>`; replace the doc comments of `CDeclarations`, its three members and `read_c_headers` with those in `## Public API`.
   - `program.h`: add `#include <map>` and `#include <unordered_set>`. Add `c_visible` and `c_exported` to `Module` after `ModuleScope scope;` ([src/program.h:34](src/program.h#L34)). Replace `CDeclarations c_declarations;` ([src/program.h:60](src/program.h#L60)) and its comment with `c_declarations` and `c_macros` from `## Public API`.
   - `ast.h`: declare `struct CName;` after `struct Symbol;` ([src/parse/ast.h:19](src/parse/ast.h#L19)); add `c_name` to `NamePath` after `LocalRef local;` ([src/parse/ast.h:57](src/parse/ast.h#L57)), with its comment.

3. **The reader: `src/sema/c_headers.cpp`.** Write it as in `## Internal Structure`:
   - `HeaderReader`: constructor takes only `TypeTable &`; `_out` becomes `CDeclarations *`; add `read`; delete `drop_macros`; `read_declaration` as shown. Add `visit_attribute` and `is_must_use` after `visit_field` ([src/sema/c_headers.cpp:74](src/sema/c_headers.cpp#L74)).
   - Add `header_names` and `HeaderSetReader` after `report_header_errors`, and rewrite `read_c_headers` ([src/sema/c_headers.cpp:253](src/sema/c_headers.cpp#L253)). Keep the `-w` comment on the line that appends `-w` in the `HeaderSetReader` constructor.
   - Every new function gets a doc comment. Add `#include <unordered_set>` if clang-tidy asks.

4. **Parser oracle and driver: `src/sema/collect.h`, `src/sema/collect.cpp`, `src/main.cpp`.**
   - `collect.h`: the constructor becomes `explicit ModuleTypeOracle(const Module &module) : _module(module) {}`; delete `_c_declarations`. The class comment's last sentence becomes `Before declaration collection (pass 1) the module's scope is empty, so it answers from the C headers the module sees.`
   - `collect.cpp`, `ModuleTypeOracle::names_type` ([src/sema/collect.cpp:447](src/sema/collect.cpp#L447)): the unqualified fallback becomes `return _module.c_visible->typedefs.contains(name_text);`. In the qualified branch, after `find_own`, add `if (sym == nullptr) { return binding->second->c_exported->typedefs.contains(name_text); }` with the comment `// A C typedef of the module's own headers (spec 2.5).`
   - `main.cpp`: both oracle constructions ([src/main.cpp:243](src/main.cpp#L243), [src/main.cpp:252](src/main.cpp#L252)) become `cove::ModuleTypeOracle oracle(*module);`.

5. **Resolver and checker: C names bound in resolution.**
   - `resolve.cpp`: add `names_c_through_module` and `bind_c_name` (`## Internal Structure`) after `note_hidden_by_module`.
   - `resolve.cpp`, `lookup_file_scope`: before its last line, `return lookup_module_level(_module, path.segments);` ([src/sema/resolve.cpp:306](src/sema/resolve.cpp#L306)), add `if (names_c_through_module(path)) { return nullptr; }` with the comment `// A C name of the module's own headers, which bind_c_name binds (spec 2.5).` Add to its doc comment: `Returns null, without an error, for `m::name` naming a C declaration of m's own headers.`
   - `resolve.cpp`, `resolve_type_name`: the `if (sym == nullptr) { return; }` block ([src/sema/resolve.cpp:216](src/sema/resolve.cpp#L216)) becomes `if (sym == nullptr) { bind_c_name(path, true); return; }`.
   - `resolve.cpp`, `resolve_value_name`: in the `if (sym == nullptr)` block ([src/sema/resolve.cpp:356](src/sema/resolve.cpp#L356)), `if (path.is_qualified()) { note_hidden_by_module(path); }` becomes `if (!bind_c_name(path, false)) { note_hidden_by_module(path); }`.
   - `check_internal.h`: the constructor's third parameter becomes `const std::unordered_set<std::string> &c_macros` ([src/sema/check_internal.h:115](src/sema/check_internal.h#L115)); delete the `c_name_type` declaration (line 171); replace `const CDeclarations &_c_declarations;` (line 221) with `const std::unordered_set<std::string> &_c_macros;` and the comment `/** Every macro name of the C headers: a C struct member by such a name is C (spec 2.4). */`.
   - `check.cpp`: the constructor ([src/sema/check.cpp:12](src/sema/check.cpp#L12)) stores `_c_macros`; its doc comment ends `… and leaves to C the struct members that `c_macros` names.` `check_types` ([src/sema/check.cpp:281](src/sema/check.cpp#L281)) passes `program.c_macros`.
   - `check_expr.cpp`, `name_type`: the last line ([src/sema/check_expr.cpp:151](src/sema/check_expr.cpp#L151)) becomes `return path.c_name != nullptr ? path.c_name->type : _types.unknown();`; the doc comment becomes `The type of a name from its resolved binding: Cove, local or C header (spec 2.4); unknown for anything else.`
   - `check_type.cpp`, `lower_named`: the last line ([src/sema/check_type.cpp:98](src/sema/check_type.cpp#L98)) becomes the same expression. Delete `c_name_type` (lines 101–107). In `lookup_unpromoted` ([src/sema/check_type.cpp:367](src/sema/check_type.cpp#L367)), `_c_declarations.macros` becomes `_c_macros`.
   - Check: `grep -rn 'c_name_type\|_c_declarations\|drop_macros' src` prints nothing; `make` succeeds with clang-tidy; `make test` passes unchanged.

6. **Must-use for C functions: `src/sema/check.cpp`.** Rewrite `warn_unused_result` ([src/sema/check.cpp:220](src/sema/check.cpp#L220)) as in `## Internal Structure`, keeping today's Cove checks inside `if (function != nullptr)`. Its doc comment becomes `Warn if `call` calls a Cove function that returns a value and is not `[[discardable]]`, or a C function its header marks must-use (spec 6.1).` Check: `make`; `make test` passes unchanged.

7. **`__` only in declarations: `src/lex/lexer.{h,cpp}`, `src/parse/parser_internal.h`, `src/parse/parser.cpp`, `src/parse/parse_decl.cpp`, `src/modules/imports.cpp`.**
   - `lexer.h`: delete the private `check_identifier` (line 77) and declare `check_declared_name` (`## Public API`) after the `Lexer` class.
   - `lexer.cpp`: delete `PREDEFINED_DOUBLE_UNDERSCORE` and its comment ([src/lex/lexer.cpp:36](src/lex/lexer.cpp#L36)). In `lex_identifier`, delete the `else { check_identifier(token); }` branch ([src/lex/lexer.cpp:291](src/lex/lexer.cpp#L291)). `Lexer::check_identifier` becomes `check_declared_name(std::string_view name, const Loc &loc)`: report when `name.find("__") != npos`, with today's message `identifier '<name>' contains '__', which Cove reserves for mangled symbol names (spec 3.6)` through `error`, so the stage goes on.
   - `parser_internal.h` and `parser.cpp`: add `expect_declared_name` after `expect_identifier` ([src/parse/parser.cpp:162](src/parse/parser.cpp#L162)): call `expect_identifier(what)`, then `check_declared_name` on the result, and return it.
   - `parse_decl.cpp`: use `expect_declared_name` instead of `expect_identifier` at lines 477 (trait), 823 (composed field), 840 (enumerator) and 915 (declarator). Inside the `if` before `declare(tag->name.segments[0].name, true);` (line 781), add `check_declared_name(tag->name.segments[0].name, tag->name.segments[0].loc);` first.
   - `imports.cpp`: in `expect_identifier` ([src/modules/imports.cpp:117](src/modules/imports.cpp#L117)), call `check_declared_name(_tok.text, _tok.loc);` before `advance()`.
   - Check: `grep -rn 'PREDEFINED_DOUBLE_UNDERSCORE\|check_identifier' src` prints nothing; `make`; `make test` passes unchanged, `errors/double_underscore` included.

8. **Tests.** Create the files in `## Expected Behaviour`:
   - `tests/diagnostics/c_header_visibility/`: `low.h`, `low.cove`, `mid.cove`, `main.cove`, `expected.txt`.
   - `tests/diagnostics/c_header_must_use/`: `checked.h`, `main.cove`, `expected.txt`.
   - `tests/diagnostics/double_underscore_names/`: `main.cove`, `expected.txt`.
   - `tests/errors/c_name_not_reexported/`: `main.cove`, `mid.cove`, `expect`.
   - `tests/run/std_libc/main.cove` and `expected.txt`: the edits shown.
   - Check: `make test` passes.

9. **Docs.**
   - `docs/spec.md` 2.4, first bullet ([docs/spec.md:56](docs/spec.md#L56)): after "…import it directly (2.2).", insert "A header makes visible what a C file that includes it sees: its own declarations and those of the headers it includes (`stdio.h` brings `size_t`). Names that start with `__`, which C reserves for the implementation, are left out, but their types stay available inside the C types that use them. A name that nothing visible declares is passed to the C compiler as written, with no Cove type." Replace the bullet's last sentence, "Macros that expand to constants are imported as constants; other macros are not imported.", with "Macros that expand to constants are imported as constants. Other macros are not imported as Cove declarations, but they work as in C, unqualified or as `m::name` (2.5)."
   - `docs/spec.md` 2.5, last bullet ([docs/spec.md:89](docs/spec.md#L89)) becomes: "- Names from `import c` headers are used unqualified, matching C's single namespace. `m::name` also names a C name that module `m`'s own `import c` headers declare or define as a macro, when `m` has no declaration `name` of its own, and lowers to plain `name`: `libc::printf`, `libc::EOF`, `libc::isdigit(c)`. Names that `m` sees only through its own imports are not reached. It reaches a C name that a Cove declaration hides: with `import std::libc;` and `int remove(int x)` in the file, `remove(8)` calls the Cove function and `libc::remove(path)` the C one."
   - `docs/spec.md` 6.1 ([docs/spec.md:322](docs/spec.md#L322)) becomes: "- Functions from imported C headers keep C semantics: they are must-use only if the header marks them `[[nodiscard]]` or `__attribute__((warn_unused_result))`. A function the header also defines as a macro is never must-use, since the macro is called."
   - `docs/spec.md` 3.6 ([docs/spec.md:197](docs/spec.md#L197)): replace "Cove identifiers may not contain `__`, so mangled symbols cannot collide with user code." with "A name declared in Cove may not contain `__`, so mangled symbols cannot collide with user code." Replace "Identifiers from imported C headers are exempt and never mangled." with "Names from C may contain `__` and are used as written, never mangled: a header's declarations, predefined identifiers such as `__func__`, and compiler built-ins such as `__builtin_expect`."
   - `docs/tour.md` section 7 ([docs/tour.md:320](docs/tour.md#L320)): replace "Its functions, types and constant macros become available, unqualified and unchanged." with "Its functions, types and constant macros become available, unqualified and unchanged, in the module and in the modules that import it directly. Through such a module they can also be qualified: with `import std::libc;`, `libc::remove(path)` reaches C's `remove` even where a Cove function of that name hides it."
   - `lib/std/README.md` ([lib/std/README.md:12](lib/std/README.md#L12)): after "C headers reach only direct importers (spec 2.2).", add "`libc::name` reaches a libc name that a declaration of the importing module hides, such as `libc::remove` (spec 2.5)."
   - `CLAUDE.md`, architecture item 3: replace "binds every name to `NamePath::sym` (a module-level symbol) or `NamePath::local`" with "binds every name to `NamePath::sym` (a module-level symbol), `NamePath::local`, or `NamePath::c_name` (a declaration of a C header the module sees, item 6)".
   - `CLAUDE.md`, architecture item 6 becomes: "6. **C headers** (`src/sema/c_headers.cpp`): after the import pre-pass, `read_c_headers` reads the headers named by `import c` through libclang, with the C compiler's flags. Each module gets the declarations of the headers it sees, its own and its direct imports' own (`Module::c_visible`, spec 2.2), and of its own (`Module::c_exported`, for `m::name`, spec 2.5). Each distinct set of headers is parsed once, as an in-memory C file of `#include`s in `cove_types.h` order, placed beside `cove_types.h` so quoted headers are found where the C compiler finds them, into an entry of `Program::c_declarations`; names starting with `__` are left out. The typedef names a module sees are type names for its `ModuleTypeOracle`, in both passes. Name resolution binds a name that no module or local declares to the declaration a visible header gives it (`NamePath::c_name`), unless a header of the set also defines it as a macro; `m::name` reaches a declaration or macro of module m's own headers when m declares no `name`, and drops `m::`, so it prints as C spells it. The checker types such a name from `CName::type`, and warns about an ignored call of a function the header marks `[[nodiscard]]` or `warn_unused_result` (`CName::must_use`, spec 6.1). A C struct member that any header defines as a macro (POSIX `sa_handler`, `Program::c_macros`) is left to C, like a member of a struct whose members are unknown. Struct and union members fill `TagInfo::fields` of the tag `TypeTable::c_tag` shares with Cove source, or of an `anonymous_c_tag`, once for the program. A libclang error with a location stops the build, reported at the `import c` line for a missing header. The generated C still `#include`s every header in `cove_types.h`. `import c "h" link "a";` also names libraries to link (spec 2.4)."
   - `CLAUDE.md`, known gaps: replace "C header visibility (spec 2.2, 2.4) is not enforced: every header goes into `cove_types.h`, and the frontend reads all of them as one C file;" with "C header visibility (spec 2.2, 2.4) holds in the frontend only: every header still goes into `cove_types.h`, so a C name a module cannot see reaches the C compiler as written and compiles, C tags and their members (`struct tm`) are known program-wide, and a header's macro applies in every module's C; `m::name` for a C name prints as `name`, which a local of that name captures in the generated C;". Replace "auto-deref stops at a pointer to an unknown type, and calls to C functions are never must-use, even when the header marks them `[[nodiscard]]` (spec 6.1)." with "auto-deref stops at a pointer to an unknown type."
   - `CLAUDE.md`, Decisions already made, first bullet: replace "Cove identifiers may not contain `__`." with "a name declared in Cove may not contain `__`, while a name from C may (`__builtin_expect`)." Make the same change in the first bullet of `NOTES.md`'s Settled list ("and Cove identifiers may not contain `__`").
   - `CLAUDE.md`, Decisions already made: after the bullet on renaming with the brace list, add "- C header visibility (spec 2.2, 2.4, 2.5): a module sees the C names of its own `import c` headers and of its direct imports' own, each such set read as its own C file; `m::name` reaches a C name or macro of m's own headers, not of m's imports, when m declares no `name`; names starting with `__` are not made visible, and pass through to C when used."
   - `NOTES.md`, What is left, item 1 ([NOTES.md:18](NOTES.md#L18)): "phase 1 done ([c-header-import.md](plans/implemented/c-header-import.md))" becomes "phases 1 and 2 done ([c-header-import.md](plans/implemented/c-header-import.md), [c-header-visibility.md](plans/implemented/c-header-visibility.md))"; "the plan's later phases add visibility (spec 2.2, 2.4), constant macros and C structs in Cove features" becomes "phase 2 added visibility (spec 2.2, 2.4), must-use (spec 6.1) and `m::name` for C names; later phases add constant macros and C structs in Cove features"; delete the sub-bullet "calls to C functions are never must-use;". Under Decisions, Settled, add the same bullet as in `CLAUDE.md`.
   - Check: `grep -n 'never must-use\|always unqualified\|not enforced' CLAUDE.md NOTES.md docs/spec.md` prints nothing.

10. **Run everything.** `make` with clang-tidy clean, `make test`, `make PROFILE=release`. Then check the budget:
   - `git diff --shortstat main -- src`: insertions minus deletions is at most 190.
   - `git diff main -- src | grep '^[+-][^+-]' | grep -v '^[+-]\s*\(//\|\*\|/\*\*\|$\)' | cut -c1 | sort | uniq -c`: added minus removed code lines is at most 115.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/c_headers.h` |
| Modify | `src/sema/c_headers.cpp` |
| Modify | `src/program.h` |
| Modify | `src/parse/ast.h` |
| Modify | `src/sema/collect.h` |
| Modify | `src/sema/collect.cpp` |
| Modify | `src/main.cpp` |
| Modify | `src/sema/resolve.cpp` |
| Modify | `src/sema/check_internal.h` |
| Modify | `src/sema/check.cpp` |
| Modify | `src/sema/check_expr.cpp` |
| Modify | `src/sema/check_type.cpp` |
| Modify | `src/lex/lexer.h` |
| Modify | `src/lex/lexer.cpp` |
| Modify | `src/parse/parser_internal.h` |
| Modify | `src/parse/parser.cpp` |
| Modify | `src/parse/parse_decl.cpp` |
| Modify | `src/modules/imports.cpp` |
| Create | `tests/diagnostics/c_header_visibility/low.h` |
| Create | `tests/diagnostics/c_header_visibility/low.cove` |
| Create | `tests/diagnostics/c_header_visibility/mid.cove` |
| Create | `tests/diagnostics/c_header_visibility/main.cove` |
| Create | `tests/diagnostics/c_header_visibility/expected.txt` |
| Create | `tests/diagnostics/c_header_must_use/checked.h` |
| Create | `tests/diagnostics/c_header_must_use/main.cove` |
| Create | `tests/diagnostics/c_header_must_use/expected.txt` |
| Create | `tests/errors/c_name_not_reexported/main.cove` |
| Create | `tests/errors/c_name_not_reexported/mid.cove` |
| Create | `tests/errors/c_name_not_reexported/expect` |
| Create | `tests/diagnostics/double_underscore_names/main.cove` |
| Create | `tests/diagnostics/double_underscore_names/expected.txt` |
| Create | `tests/errors/double_underscore_import/lib.cove` |
| Create | `tests/errors/double_underscore_import/main.cove` |
| Create | `tests/errors/double_underscore_import/expect` |
| Modify | `tests/run/std_libc/main.cove` |
| Modify | `tests/run/std_libc/expected.txt` |
| Modify | `docs/spec.md` |
| Modify | `docs/tour.md` |
| Modify | `lib/std/README.md` |
| Modify | `CLAUDE.md` |
| Modify | `NOTES.md` |

---

## Expected Behaviour

All cases below run through `make test`.

**Visibility.** `tests/diagnostics/c_header_visibility/low.h`:

```c
// A C header for the c_header_visibility test, imported by low.cove only.
#ifndef LOW_H
#define LOW_H

typedef int __low_word;  // reserved for the implementation: not visible, but low_word's type is still int
typedef __low_word low_word;

typedef struct Pt {
    int x;
    low_word w;
} Pt;

Pt *low_pt(void);
Pt *low_shadowed(void);
Pt *__low_internal(void);  // reserved: hidden from Cove, passed to C when used

#endif
```

`low.cove`:

```
// Imports low.h, whose names the modules importing this one see too (spec 2.2). Its own low_shadowed hides the
// header's from low::low_shadowed (spec 2.5).
import c "low.h";

int low_shadowed() { return 1; }
```

`mid.cove` (line numbers matter for `expected.txt`):

```
// Imports low directly, so it sees low.h's names, unqualified or as low::name (spec 2.2, 2.5).
import low;

void uses() {
    low_pt().nope;              // low.h's function: struct Pt is known here
    low::low_pt().nope;         // the same function, through the module
    low_pt().w.nope;            // low_word is int, through the reserved __low_word
    low::low_word n = 0;
    n.nope;                     // a C typedef through the module
    low_shadowed().nope;        // the C function: nothing in this module hides it
    low::low_shadowed().nope;   // low's own Cove function wins over its header's (spec 2.5)
    __low_internal().nope;      // a reserved name: hidden, so unknown type and no diagnostic (spec 2.4)
    (void)__builtin_expect(1, 1);  // a compiler built-in: using a '__' name is allowed (spec 3.6)
}
```

`main.cove`:

```
// Imports mid only: low.h is two imports away, so its names are left to the C compiler (spec 2.2).
import mid;

int main() {
    low_pt().nope;              // not visible here: unknown type, no diagnostic
    return 0;
}
```

`expected.txt`:

```
mid.cove:5:14: error: 'struct Pt' has no member named 'nope'
mid.cove:6:19: error: 'struct Pt' has no member named 'nope'
mid.cove:7:16: error: '.nope' needs a struct or union, but the operand has type 'int' (spec 4.1)
mid.cove:9:7: error: '.nope' needs a struct or union, but the operand has type 'int' (spec 4.1)
mid.cove:10:20: error: 'struct Pt' has no member named 'nope'
mid.cove:11:25: error: '.nope' needs a struct or union, but the operand has type 'int' (spec 4.1)
```

Line 5 of `main.cove` gives no diagnostic. Before this plan it gave `main.cove:5:14: error: 'struct Pt' has no member named 'nope'`. Lines 12 and 13 of `mid.cove` give no diagnostic; before this plan both were lexer errors.

**`__` only in declarations.** `tests/diagnostics/double_underscore_names/main.cove`:

```
// Declaring a name that contains '__' is an error (spec 3.6); using one from C is not.
struct S__t { int a; }
enum E { RED__X }
struct H { int f__x; }
struct C { compose H h__x; }
trait T__r { int m(); }
void f(int p__x) { int l__x = p__x; (void)l__x; }
int main() { return (int)__builtin_expect(0, 0); }
```

`expected.txt`:

```
main.cove:2:8: error: identifier 'S__t' contains '__', which Cove reserves for mangled symbol names (spec 3.6)
main.cove:3:10: error: identifier 'RED__X' contains '__', which Cove reserves for mangled symbol names (spec 3.6)
main.cove:4:16: error: identifier 'f__x' contains '__', which Cove reserves for mangled symbol names (spec 3.6)
main.cove:5:22: error: identifier 'h__x' contains '__', which Cove reserves for mangled symbol names (spec 3.6)
main.cove:6:7: error: identifier 'T__r' contains '__', which Cove reserves for mangled symbol names (spec 3.6)
main.cove:7:12: error: identifier 'p__x' contains '__', which Cove reserves for mangled symbol names (spec 3.6)
main.cove:7:24: error: identifier 'l__x' contains '__', which Cove reserves for mangled symbol names (spec 3.6)
```

`tests/errors/double_underscore_import/`: `lib.cove` holds `int one() { return 1; }`; `main.cove` holds `import lib as l__ib;`, a blank line and `int main() { return 0; }`; `expect` holds `identifier 'l__ib' contains '__'`. It is a test of its own because an error in the import section stops the build before parsing. `errors/double_underscore` (`int my__var;`) keeps passing.

**Not re-exported.** `tests/errors/c_name_not_reexported/mid.cove` holds `import std::libc;`. `main.cove` holds `import mid;`, a blank line and `int main() { mid::printf("x\n"); return 0; }`. `expect` holds `module 'mid' has no declaration named 'printf'`.

**Must-use.** `tests/diagnostics/c_header_must_use/checked.h`:

```c
// A C header for the c_header_must_use test: functions it marks must-use in both spellings, and one it does not.
[[nodiscard]] int checked_c23(void);
__attribute__((warn_unused_result)) int checked_gnu(void);
int unchecked(void);
```

`main.cove`:

```
// C functions are must-use when their header marks them so (spec 6.1), called unqualified or through a module (2.5).
import c "checked.h";
import std::libc;

int main() {
    checked_c23();              // warns: [[nodiscard]]
    checked_gnu();              // warns: warn_unused_result
    (void)checked_c23();        // an explicit discard
    unchecked();                // not marked
    void *p = malloc(4);
    realloc(p, 8);              // warns: glibc marks realloc warn_unused_result
    libc::realloc(p, 8);        // warns, through the module
    printf("x\n");              // not marked
    return 0;
}
```

`expected.txt` (warnings only, so the test expects success):

```
main.cove:6:5: warning: result of 'checked_c23()' is unused; cast it to (void) to discard it (spec 6)
main.cove:7:5: warning: result of 'checked_gnu()' is unused; cast it to (void) to discard it (spec 6)
main.cove:11:5: warning: result of 'realloc()' is unused; cast it to (void) to discard it (spec 6)
main.cove:12:5: warning: result of 'realloc()' is unused; cast it to (void) to discard it (spec 6)
```

**`libc::` past a Cove declaration.** `tests/run/std_libc/main.cove`: line 4 becomes `// A Cove function may share a libc name: it is mangled (main__remove), this module's own name wins, and libc::remove`, followed by a new line 5, `// still reaches the C one (spec 2.5).` After the `say(…)` line, add a blank line and:

```
    // libc::name reaches libc's declarations and macros, including the remove this module's own hides (spec 2.5).
    libc::size_t length = (libc::size_t)strlen("cove");
    libc::printf("%zu %d\n", length, libc::remove("/nonexistent/cove-test") == -1);
    libc::printf("%d %d\n", libc::EOF < 0, libc::isdigit('7') != 0);
    libc::fputs("stdout\n", libc::stdout);

    // Names from C may contain '__' (spec 3.6): a reserved libc name, hidden from Cove but passed to C, a predefined
    // identifier and a built-in.
    *__errno_location() = 0;
    printf("%s %d\n", __func__, (int)__builtin_expect(length == 4, 1));
```

`expected.txt` gains four last lines: `4 1`, `1 1`, `stdout`, `main 1`. The generated C holds `size_t length = (size_t)strlen("cove");`, `printf("%zu %d\n", length, remove("/nonexistent/cove-test") == -1);`, `fputs("stdout\n", stdout);` and `*__errno_location() = 0;`, and still `main__remove(8)` in the `say` call.

**Other cases**, covered by the existing suite:

| Program | Result |
|---|---|
| any existing test | passes unchanged: every module that uses a C name imports its header itself or through a direct import[^existing-tests] |
| a program with no `import c` | libclang is never called |
| `import c "missing.h";` (`errors/c_header_missing`) | reported once, as today |

---

## Verification

- `make` builds with clang-tidy clean; `make PROFILE=release` builds.
- `make test` passes, including `diagnostics/c_header_visibility`, `diagnostics/c_header_must_use`, `diagnostics/double_underscore_names`, `errors/c_name_not_reexported`, `errors/double_underscore_import`, the unchanged `errors/double_underscore` and the edited `run/std_libc`.
- `build/debug_checked/cove emit tests/run/std_libc/main.cove -d <scratch dir>` writes a `main.c` with `remove("/nonexistent/cove-test")`, `(size_t)strlen("cove")` and `main__remove(8)`.
- `grep -rn 'c_name_type\|_c_declarations\|drop_macros\|PREDEFINED_DOUBLE_UNDERSCORE' src` prints nothing.
- `time build/release/cove emit tests/run/shapes/main.cove -d <scratch dir>` is at most about 20 ms slower than on `main` (one extra parse of `{stdio.h}`).
- The budget check in step 10.

---

## Documentation Impact

- `docs/spec.md` 2.4, 2.5, 3.6 and 6.1, `docs/tour.md` section 7, `lib/std/README.md`, `CLAUDE.md` (architecture items 3 and 6, known gaps, decisions) and `NOTES.md`: step 8.
- `docs/build.md`: no change; its sentence on libclang still holds.
- Spec section 8's open questions are not touched.

---

## Potential Challenges

- **A header that needs another module's header first** (`jpeglib.h` needs `stdio.h`) keeps working: a module's headers are read after the headers of every module it imports, directly or not, as `cove_types.h` includes them (`## Implementation Notes`, Visibility redesign). A header that needs a header of a module it does not import fails in cove with libclang's error, as it would in C.
- **`_FORTIFY_SOURCE`**: with `--cflag -D_FORTIFY_SOURCE=2 --cflag -O2`, glibc marks many functions `warn_unused_result` (`fread`, `write`, `system`), so cove warns where gcc would. This is spec 6.1's rule, not a bug.
- **Pointer stability**: `NamePath::c_name` points into an `unordered_map` inside a `std::map` node. Neither moves its elements on insertion, and nothing erases entries after `read_c_headers`, so the pointers stay valid.
- **Diagnostics name the bare C name**: after `libc::realloc(p, 8);` the warning says `'realloc()'`, because resolution dropped `libc::`. The column still points at `libc`.
- **A `__` name in an import stops the build early**: the import scanner's errors are counted after loading the program, before parsing, as for any malformed import.
- **`-Werror=switch-enum`**: keep dispatching on libclang's enums with `if`s, as phase 1 does.

---

## Critical Files

- [src/sema/c_headers.cpp:253](src/sema/c_headers.cpp#L253) — phase 1's `read_c_headers`, the precedent for reading a set.
- [src/sema/impls.cpp:10](src/sema/impls.cpp#L10) — `impl_in_scope`, the precedent for "imports directly".
- [src/sema/resolve.cpp:194](src/sema/resolve.cpp#L194) — `resolve_type_name`, `lookup_file_scope` (line 287) and `resolve_value_name` (line 337).
- [src/sema/lookup.cpp:70](src/sema/lookup.cpp#L70) — `lookup_module_level`, whose error `bind_c_name` must not duplicate.
- [src/sema/collect.cpp:447](src/sema/collect.cpp#L447) — `ModuleTypeOracle::names_type`.
- [src/sema/check.cpp:220](src/sema/check.cpp#L220) — `warn_unused_result`.
- [src/sema/check_type.cpp:356](src/sema/check_type.cpp#L356) — `lookup_unpromoted`.
- [plans/implemented/c-header-import.md](plans/implemented/c-header-import.md) — phase 1 and its Implementation Notes.

---

## Non-Goals

- **Exposing `__` names** (an escape hatch such as `import c "h" { __foo };`, giving such a name a type and visibility to importers): out of scope by the user's decision. A `__` name can still be used; it passes through to C with unknown type.
- **Per-module includes in the generated C**: `cove_types.h` holds every module's type definitions, which may use any module's C types, so it keeps including every header. Splitting it would be a backend change, and the user decided that a name a module cannot see still reaches C.
- **Visibility of C tags**: `struct tm` and the members of C structs are known program-wide, because each tag is read once for the program.
- **Qualified C tags and brace lists**: `struct libc::tm` and `import std::libc { printf };` stay errors, as today. A tag reference `struct m::name` whose `name` is also a C typedef, value or macro of m's headers gets no Cove error, since `lookup_file_scope` returns null for it; it reaches the C compiler as written, which reports it.
- **`m::name` for names m sees only through its own imports**: m does not pass them on (spec 2.2), so `m::` does not reach them.
- **A stricter opt-in visibility flag**: wanted later by the user.
- **Attributing declarations to individual headers**: not needed with one parse per set.

---

## Notes

[^per-set]: One C file for the whole program, with each declaration attributed to the header file it comes from and an include graph from libclang's `InclusionDirective` cursors, was considered and rejected. glibc declares shared typedefs in several headers under guards such as `#ifndef __off_t_defined` (`stdio.h`, `unistd.h`, `sys/types.h` all declare `off_t` or `ssize_t` that way). In one file only the first such header declares the name, so whether `unistd.h` makes `ssize_t` visible would depend on which other module's header came first. A C file per set gives C's own answer, needs no attribution code, and costs one libclang parse per distinct set, about 13 ms for `std::libc`'s 14 headers. Most modules share a set.

[^usr-stable]: A probe parsed the same header in two translation units with different main files and different headers before it. libclang gave the same USRs in both, including for anonymous structs (`c:h2.h@S@h2.h@35`, keyed by the header and offset, not the main file) and typedef-named ones (`c:@SA@named_t`).

[^bind-in-resolver]: The checker computes a declaration's type lazily and memoizes it (`Checker::decl_type`), possibly while checking another module: a call in `main` of `geo::f` lowers `f`'s signature with `main` as the current module. Looking up C names in the checker's current module would type `geo`'s `FILE *` by what `main` sees. Binding in the resolver, which walks each module in its own scope, avoids that, and follows CLAUDE.md's rule that resolution binds every name.

[^strip]: The resolver drops `m::` from the `NamePath` rather than adding a flag that the backend would test. The backend already prints an unbound name as written, the checker already treats an unqualified unbound name as C, and the only cost is that a diagnostic about the name spells it without `m::`.

[^attr-probe]: Checked with a libclang 18 probe and `-std=c2x`: `[[nodiscard]] int a(void);`, `__attribute__((warn_unused_result)) int b(void);` and `[[gnu::warn_unused_result]] int d(void);` each have a `CXCursor_WarnUnusedResultAttr` child; a later plain `int b(void);` has it too; `int c(void);` does not. In glibc, `realloc` is marked unconditionally (`__attribute_warn_unused_result__`), while `malloc`'s `__wur` is empty unless `_FORTIFY_SOURCE` is on.

[^macro-union]: The generated C includes every header in `cove_types.h`, so a header's macro applies in every module's C, whether or not the module sees the header. A member check against only the module's own set would report a false "no member named `sa_handler`" in a module that holds a `struct sigaction` without seeing `signal.h`. The per-set macros still filter that set's `values`, as phase 1 filtered its single set.

[^includes]: Per-module includes were proposed to cut compile time, since every module's `.c` pays for every header (about 7 ms per module for `std::libc`). `cove_types.h` is one shared header of every module's type definitions, and a Cove struct may have a member of a C type from any module's header, so it would still need every header unless it were split per module. That is a larger backend change with its own ordering problems, and it would turn "a name the module cannot see passes through to C" into a C compiler error.

[^dunder-sites]: The sites cover every name Cove mangles or prints as a C name: module-level symbols and impl functions (declarators, tags, enumerators), traits (no C name, but a Cove name), and module paths, which form the mangling prefix. Locals, parameters and members are declarators too; a local named `geo__Vec2` would hide the mangled global of that name in the generated C. A check in the resolver or the collector would have to visit the same kinds of declaration in more places; the parser sees each one where its name is read, so five sites there and the import scanner cover them.

[^existing-tests]: Every multi-module test was checked: each module that uses a C name either has the `import c` line itself (`shapes/geo.cove`, `tour/geo.cove`, `methods/geo.cove`, fixture `source/net/greet.cove`) or reaches it through a direct import (`cycle/b.cove` through `main`). The modules without `import c` (`c_macros/geo.cove`, `import_aliases/lib.cove`, `traits/util/mathx.cove` and the rest) use no C name. No `.cove` file in the tests uses a name containing `__`, so neither the `__` filter nor moving the `__` check changes an existing result; `errors/double_underscore` declares `my__var`, which the declarator check still reports.

---

## Implementation Notes

- **Visibility redesign (user decision, 2026-11-14).** The second audit round found that parsing a module's own headers alone, for `c_exported`, broke a header that relies on a header of an imported module (`import std::libc; import c "jpeglib.h";`, where `jpeglib.h` needs `stdio.h` first), which compiled on main. The plan's Potential Challenges #1 had accepted this with the false claim that C requires the include too. The user decided that what a module can use is separate from what it exposes:
  - Each module with headers of its own is read as one C file: first the headers of every module it imports, directly or not (its context), then its own, each group in `cove_types.h` order. Identical files are read once, and a module with no header of its own is not read at all. This replaces the plan's per-set parses (`header_names(module, with_imports)`, `HeaderSetReader::declarations`, the `c_declarations` map); `Program::c_declarations` is gone, and `Module::c_visible` and `c_exported` are held by value.
  - What a module exposes, `Module::c_exported`, is what its own `#include` lines bring in that file: each declaration and macro belongs to the header line whose `#include` first brought in its file, found with `clang_getInclusions` and the bottom of each file's inclusion stack. What a context header already brought belongs to the context, not to the module.
  - What a module sees, `Module::c_visible`, is its own exports and its direct imports' exports, each typed from the exporting module's file. `m::name` reaches m's exports.
  - An own header that the context also includes (`main` has `import c "time.h";` and imports a module that reaches `std::libc`, or two modules import the same header in a cycle) is still the module's own: its line in the file is the context's, and the module exports what that line brings. The third audit round found that skipping it, as the first version of the redesign did, made such a module lose the header's names; `tests/diagnostics/c_header_same_header` pins it, with the cycle.
  - Accepted limit, recorded in CLAUDE.md's known gaps: a name that an own header and a context header both bring through a shared guarded sub-header (glibc's `size_t`, `off_t`) belongs to the context, so neither the module nor its importers see it unless they see the context module's exports. A typedef by that name is then not a type name there, a Cove parse error where it is used as one, and a value has unknown type.
  - `cove_types.h` now includes the headers in build order, imported modules' first (`Program::c_headers()` iterates `build_order` instead of `modules`), so the generated C sees the context first too; with discovery order, a module found before `std::libc` put `jpeglib.h` before `stdio.h`.
  - `tests/run/c_header_context` pins it: `counter.h` uses `FILE` without including `stdio.h`, `counter.cove` imports `std::libc` and `counter.h`, and `main.cove` uses `counter.h`'s names through `counter` without importing `std::libc`. `tests/errors/c_name_from_context` pins that `counter` does not export what its context brings: `counter::fputs` is an error.
  - Cost: each module with a header of its own reads its whole context again, unless an identical file was read already. The third audit measured 0.09 s against 0.02 s on main for six modules that each import `std::libc` and one own header; `shapes` is unchanged at 0.02 s.
- **Macros.** The plan removed from each set's `values` the names the set defines as macros. With values attributed per header, `bind_c_name` instead skips a value or typedef whose name the module's visible `macros` (for `m::name`, m's exported ones) holds: the same rule per module, without a separate pass.
- **Simplifications for the budget.** `HeaderSetReader` is merged into `HeaderReader`, which now holds the libclang flags, the cache of files read and the tags, and `read_exports` builds the file's header list with a local lambda. `headers_source`'s two lines per header are a commented `2` in `visit_inclusion` rather than a named constant. The resolver's `names_c_through_module` became `c_exports_naming`, which returns m's exports or null, so `bind_c_name` does not look the binding up again, and drops `m::` by erasing every segment but the last; `lookup_file_scope` tests it in its last `return`. `NamePath::c_name` is renamed `c_decl`, so it is not confused with `Symbol::c_name`, the mangled spelling.
- **Commit order.** The `__` rule (step 7) is the branch's first code commit, before visibility (steps 2–5) and must-use (step 6): `tests/diagnostics/c_header_visibility/mid.cove` uses `__low_internal` and `__builtin_expect`, which the lexer rejected before step 7. Each functionality is its own code commit with its own tests, and the `run/std_libc` edits, which need both, go with visibility.
- **`ModuleTypeOracle::names_type`.** The qualified branch ends in one expression: m's exported typedefs when m has no symbol by that name, else today's test without its now redundant `sym != nullptr &&`.
- **`warn_unused_result`.** The callee expression is named `callee_expr`, since the function already has the `Ident callee` the plan calls `name`.
- **Tags across files.** The plan keeps `HeaderReader::tag_of` unchanged, reading a tag's members on first sight. With one reader over several files, a file read first that only declares `struct foo;` left the tag without members for a later file that defines it, a regression from phase 1 found by the audit. `tag_of` now reads the members from the first file that defines the tag, marking it built before reading them so a struct that points to itself stops there; `tests/diagnostics/c_header_incomplete_tag` pins it (module `first` reads `a.h` alone before `user` reads `b.h` and `a.h`).
- **Spec 7.1 and the tour's porting note.** Step 9 did not list the spec 7.1 differences row and the tour's "Porting C code" bullet, which still said identifiers may not contain `__`; both now say it of declared names.
- **Step 9's check.** `grep -n 'never must-use' docs/spec.md` prints the new spec 6.1 sentence the plan prescribes ("A function the header also defines as a macro is never must-use"), so the check's only match is intended.
- **Flaky test.** `project/test_incremental` failed twice on timing, at its lines 20 and 67, and passed when rerun with nothing changed; it compares file times.
