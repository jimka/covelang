# Typed Object-Like Macros from C Headers — Implementation Plan

## Overview

Phase 3 of [c-header-import.md](plans/implemented/c-header-import.md). Today a macro from an `import c` header has unknown type. It only hides a declaration of the same name ([drop_macros, src/sema/c_headers.cpp:406](src/sema/c_headers.cpp#L406)) and is reachable as `m::name`. This plan gives every object-like macro whose expansion is a valid C expression the C type of that expansion: `INT_MAX` and `EOF` are `int`, `NAN` is `float`, `SIZE_MAX` is `unsigned long`, `#define GREETING "hi"` is `char[]`, `stdout` is `FILE *`, `errno` is `int`, `NULL` is `void *`. Function-like macros, and object-like ones that are not expressions (a type, a keyword, nothing), keep the unknown type. A macro is still printed as written.

**The generated C changes:** `.` now auto-derefs an object-like macro of pointer type, so `stdout.x` lowers to `stdout->x` and `COUNTER.hits` to `COUNTER->hits` (spec 4.1). This reverses the settled rule "`.` on a macro result is plain C" for object-like macros, by the user's decision. Phase 4 ([c-struct-features.md](plans/c-struct-features.md), implemented after this plan) builds on it: with an `impl FILE`, `stdout.m()` will call the method.

The work is in the header reader ([src/sema/c_headers.cpp](src/sema/c_headers.cpp), [src/sema/c_headers.h](src/sema/c_headers.h)), one function of name resolution ([bind_c_name, src/sema/resolve.cpp:362](src/sema/resolve.cpp#L362)), and one rule of the checker's conditional typing ([pointer_branch_type, src/sema/check_expr.cpp:273](src/sema/check_expr.cpp#L273)). The reader parses each in-memory C file a second time with one probe declaration per object-like macro, and records each valid probe's type in `CDeclarations::macros`, which becomes a map from name to `CName`. Visibility needs no change: macros already follow the transitive and strict rules per header line, and the type travels with the name.

**Budget: `src/` grows by at most 65 lines of code and 105 lines in total** (insertions minus deletions; the total counts doc comments and blank lines). About 58 code lines are in `c_headers.cpp`, 3 in `resolve.cpp`, minus 4 in `check_expr.cpp`, and the rest are comment edits. Tests and docs are extra: one new diagnostics test, one new run test, edits to four existing tests, and edits to spec 2.4, `CLAUDE.md`, `docs/tour.md` and `NOTES.md`. Measured cost: reading `std::libc`'s headers goes from about 13 ms to about 28 ms per `cove` run; the user accepted it until the header cache of phase 5.[^cost]

---

## Architecture Decisions

### Decisions made by the user

1. *(2026-11-17, replacing the 2026-11-13 answer to c-header-import.md question 3, which typed only constants)* Every object-like macro whose expansion is a valid expression gets the C type of that expansion: `stdout` is `FILE *`, `errno` is `int`, `NULL` is `void *`, and the constants as before. This reverses the settled rule "`.` on a macro result is plain C" for object-like macros: `.` auto-derefs them (`stdout.x` → `stdout->x`). Function-like macros stay untyped.
2. *(2026-11-17)* The extra parse costs time until the header cache of phase 5, and that cost is accepted.
3. *(2026-11-13, c-header-import.md question 4)* `import c` and `#include` both stay. A later phase reads file-scope `#include`s outside any `#if`, visible in their module only. This plan leaves that out (see `## Non-Goals`).[^include]
4. Typed macros follow the visibility rules already in place for macros (c-header-visibility, c-header-name-list, strict-c-visibility).
5. *(2026-11-17)* Phase 4 (impls on C structs) is implemented after this plan.

### A second parse with one probe per macro gives the types

libclang has no call that types a macro, and the macro names are known only after a parse. So `HeaderReader::parse` keeps its parse of the headers (the first parse). When it succeeds, it parses the same in-memory file again with one probe line per object-like macro appended (the probe parse):

```c
#line 2 "main.cove"
#include "consts.h"
static __auto_type __cove_macro_C_INT = (C_INT);
static __auto_type __cove_macro_C_STR = (C_STR);
static __auto_type __cove_macro_stdout = (stdout);
```

Each probe is a `static` variable named `__cove_macro_` plus the macro's name, initialized with the macro's expansion in parentheses. The probe parse's diagnostics are never read: many probes are errors, such as every macro that is not a constant (a file-scope initializer must be one) or not an expression.[^second-parse]

The precedent is the first parse itself: the same `clang_parseTranslationUnit2` call on the same in-memory file ([HeaderReader::parse, src/sema/c_headers.cpp:526](src/sema/c_headers.cpp#L526)), and the same captureless-callback pattern for visiting cursors ([visit_declaration, line 94](src/sema/c_headers.cpp#L94)). No existing code reads macro bodies, so the probe file is the one new technique.

### A macro is typed when its probe is a valid declaration

`HeaderReader::expansion_type` types a probe only when `clang_isInvalidDeclaration` is false for it. Any error inside the initializer, such as a type name, a keyword or an empty expansion, makes `__auto_type` fail to deduce, and clang marks the declaration invalid. An initializer that is a valid expression but not a constant draws an error of its own while the declaration stays valid, so `stdout` and `errno` are typed.[^valid]

The type is that of the parenthesized initializer, the first `CXCursor_ParenExpr` among the probe's descendants, taken before C's conversions: `"hello"` is `char[6]`, which `convert` turns into Cove's `char[]`, and a function name keeps its function type.

| Macro (glibc, or a test header) | Probe | Cove type |
|---|---|---|
| `#define C_INT 42`, `INT_MAX` → `__INT_MAX__` | valid | `int` |
| `SIZE_MAX` → `(18446744073709551615UL)`, `#define C_ULONG ((unsigned long)7)` | valid | `unsigned long` |
| `NAN` → `(__builtin_nanf (""))` | valid | `float` |
| `#define C_STR "hello"`, `#define C_PAREN_STR ("x")` | valid | `char[]` |
| `#define shadowed 2.5` beside `int shadowed(void);` | valid | `double`: the macro still hides the function |
| `stdout` → `stdout` (a variable) | valid, not a constant | `struct _IO_FILE *` (`FILE *`) |
| `errno` → `(*__errno_location ())` | valid, not a constant | `int` |
| `NULL` → `((void *)0)` | valid | `void *` |
| `#define C_ADDR (&origin)`, `#define C_VAR origin` | valid | `struct Point *`, `struct Point` |
| `#define C_TYPE unsigned long`, `#define C_EMPTY` | invalid | unknown |
| `sa_handler` → `__sigaction_handler.sa_handler` (a member macro) | invalid: undeclared at file scope | unknown |
| `isdigit(c)`, any function-like macro | not probed | unknown |

### `CDeclarations::macros` maps every macro to a `CName`

`CDeclarations::macros` changes from `std::unordered_set<std::string>` to `std::unordered_map<std::string, CName>`. A typed macro gets its type. Every other macro gets `TypeTable::unknown()`, never null, so a `CName` from `macros` is always safe to read. `must_use` stays false: a macro is never must-use (spec 6.1). The map stays plain data like `typedefs` and `values`, so the header cache of phase 5 stores it the same way. Nothing else this plan adds outlives `read_c_headers`.

`HeaderReader::record` gives a macro its type from `_macro_types`, a map from macro name to type that `type_macros` fills for the file being read, before the declarations are visited. The per-line attribution, the strict rule, `drop_unlisted`, `drop_macros` and `merge` keep working as they are, now carrying the type with the name.

### Name resolution binds a value name to the macro it names

`bind_c_name` looks a value name up in the module's visible macros first, then in its values; a type name only in the typedefs. `drop_macros` already removes a macro's name from `typedefs` and `values`, so the macro is found exactly where it hides a declaration today. `NamePath::c_decl` then points at the macro's `CName`, and the checker reads its type through the existing `path.c_decl->type` ([check_expr.cpp:151](src/sema/check_expr.cpp#L151)). Auto-deref, member checks and the emitter's `->` follow from that type with no further change. An unknown-typed macro binds too, which changes nothing: its type is unknown, as when it was unbound.

| Source | `c_decl` | Type | Generated C |
|---|---|---|---|
| `INT_MAX` with `import c "limits.h";` | `limits.h`'s macro | `int` | `INT_MAX` |
| `libc::EOF` with `import std::libc;` | `std::libc`'s exported macro | `int` | `EOF` |
| `stdout.x` with `import c "stdio.h";` | `stdio.h`'s macro | `FILE *` | error: `'struct _IO_FILE' has no member named 'x'` |
| `COUNTER.hits` with `#define COUNTER (counter_get())` | the header's macro | `struct Counter *` | `COUNTER->hits` |
| `INNER_LIMIT` in a strict module whose header reaches `inner.h` through a public include | null: not visible | unknown | `INNER_LIMIT` |

### A conditional between `T *` and `void *` has type `T *`

With `NULL` typed `void *`, `p != NULL ? p : NULL` would get type `void *` by C's rule for two pointers, and `.` on it would become a Cove error. C gives it `p`'s type instead, because `NULL` is a null pointer constant, which the frontend cannot tell from any other `void *`. So `pointer_branch_type` returns the non-`void` pointer when one side is `void *`.[^conditional]

| Expression (`Node *p`, `void *vp`) | C type | Cove type |
|---|---|---|
| `c ? p : NULL` | `Node *` | `Node *` |
| `c ? NULL : p` | `Node *` | `Node *` |
| `c ? p : vp` | `void *` | `Node *`: `.` on it emits `->`, and the C compiler reports the error |
| `c ? vp : vp` | `void *` | `void *` |

---

## Public API

`src/sema/c_headers.h`, `struct CDeclarations`:

```cpp
/**
 * Names these headers define as macros, which `m::name` reaches (spec 2.5). An object-like macro whose expansion is
 * an expression has the type of that expansion (spec 2.4); any other the unknown type.
 */
std::unordered_map<std::string, CName> macros;   // was std::unordered_set<std::string>
```

`src/sema/c_headers.cpp`, class `HeaderReader`, new private members:

```cpp
void type_macros(CXIndex index, CXTranslationUnit unit, const std::string &headers);
const SemType *expansion_type(CXCursor probe);

std::unordered_map<std::string, const SemType *> _macro_types;  // each typed macro of the file being read
```

No other signature changes. `#include <unordered_set>` stays in `c_headers.h`: `Program::c_macros` in `program.h` relies on it.

---

## Internal Structure

New file-local items in `src/sema/c_headers.cpp`, after `LINES_PER_HEADER` and beside the other callbacks (add `#include <string_view>`):

```cpp
/** Prefix of the probe variable type_macros declares for each macro: `__cove_macro_EOF`. */
constexpr std::string_view PROBE_PREFIX = "__cove_macro_";

/** `clang_visitChildren`'s callback: add each object-like macro to the `std::unordered_set<std::string>` in `names`. */
CXChildVisitResult visit_macro_name(CXCursor cursor, CXCursor /*parent*/, CXClientData names) {
    if (clang_getCursorKind(cursor) == CXCursor_MacroDefinition && clang_Cursor_isMacroFunctionLike(cursor) == 0 &&
        clang_Cursor_isMacroBuiltin(cursor) == 0) {
        static_cast<std::unordered_set<std::string> *>(names)->insert(take(clang_getCursorSpelling(cursor)));
    }

    return CXChildVisit_Continue;
}

/** `clang_visitChildren`'s callback: append each probe variable to the `std::vector<CXCursor>` in `probes`. */
CXChildVisitResult visit_probe(CXCursor cursor, CXCursor /*parent*/, CXClientData probes) {
    if (clang_getCursorKind(cursor) == CXCursor_VarDecl &&
        take(clang_getCursorSpelling(cursor)).starts_with(PROBE_PREFIX)) {
        static_cast<std::vector<CXCursor> *>(probes)->push_back(cursor);
    }

    return CXChildVisit_Continue;
}

/** `clang_visitChildren`'s callback: store the type of the first parenthesized expression in the `CXType` in `type`. */
CXChildVisitResult visit_paren(CXCursor cursor, CXCursor /*parent*/, CXClientData type) {
    if (clang_getCursorKind(cursor) != CXCursor_ParenExpr) {
        return CXChildVisit_Recurse;
    }

    *static_cast<CXType *>(type) = clang_getCursorType(cursor);

    return CXChildVisit_Break;
}
```

The two `HeaderReader` members:

```cpp
/**
 * Fill `_macro_types` with the type of each object-like macro of `unit` whose expansion is an expression (spec 2.4).
 * The expansions are read by parsing `headers`, the file `unit` was parsed from, again with a probe per macro after
 * it: `static __auto_type __cove_macro_EOF = (EOF);`.
 */
void HeaderReader::type_macros(CXIndex index, CXTranslationUnit unit, const std::string &headers) {
    std::unordered_set<std::string> macros;
    clang_visitChildren(clang_getTranslationUnitCursor(unit), visit_macro_name, &macros);
    std::string source = headers;

    for (const std::string &name : macros) {
        source += "static __auto_type " + std::string(PROBE_PREFIX) + name + " = (" + name + ");\n";
    }

    // Many probes are errors, such as every macro that is not a constant: none is reported, and none may stop the parse.
    std::vector<const char *> args = _args;
    args.push_back("-ferror-limit=0");
    args.push_back("-Wno-fatal-errors");
    CXUnsavedFile file{_path.c_str(), source.data(), source.size()};
    CXTranslationUnit probes_unit = nullptr;
    _macro_types.clear();

    if (clang_parseTranslationUnit2(index, _path.c_str(), args.data(), static_cast<int>(args.size()), &file, 1,
                                    CXTranslationUnit_SkipFunctionBodies, &probes_unit) != CXError_Success) {
        return;  // every macro keeps the unknown type
    }

    std::vector<CXCursor> probes;
    clang_visitChildren(clang_getTranslationUnitCursor(probes_unit), visit_probe, &probes);

    for (CXCursor probe : probes) {
        if (const SemType *type = expansion_type(probe)) {
            _macro_types[take(clang_getCursorSpelling(probe)).substr(PROBE_PREFIX.size())] = type;
        }
    }

    clang_disposeTranslationUnit(probes_unit);
}

/**
 * The type of the macro expansion in the probe variable `probe`: that of its parenthesized initializer, before C's
 * conversions (`"hello"` is `char[6]`). Null when the probe is invalid, as when the expansion is a type, a keyword or
 * empty.
 */
const SemType *HeaderReader::expansion_type(CXCursor probe) {
    CXType type{};  // CXType_Invalid until visit_paren finds the initializer

    if (clang_isInvalidDeclaration(probe) == 0) {
        clang_visitChildren(probe, visit_paren, &type);
    }

    return type.kind != CXType_Invalid ? convert(type) : nullptr;
}
```

`HeaderReader::record`'s macro branch ([src/sema/c_headers.cpp:198](src/sema/c_headers.cpp#L198)):

```cpp
} else if (kind == CXCursor_MacroDefinition) {
    auto typed = _macro_types.find(name);
    out.macros[name] = CName{typed != _macro_types.end() ? typed->second : _types.unknown()};
}
```

`bind_c_name`'s lookup ([src/sema/resolve.cpp:371](src/sema/resolve.cpp#L371)) becomes:

```cpp
// A macro hides a declaration of its name, so a value name may name one; a type name never does (spec 2.4).
const std::string &name = path.segments[0].name;
const std::unordered_map<std::string, CName> &names = as_type                  ? c->typedefs
                                                      : c->macros.contains(name) ? c->macros
                                                                                 : c->values;
auto found = names.find(name);
path.c_decl = found != names.end() ? &found->second : nullptr;
```

`pointer_branch_type`'s two-pointer case ([src/sema/check_expr.cpp:278](src/sema/check_expr.cpp#L278)) becomes:

```cpp
if (is_pointer(a) && is_pointer(b)) {
    // A `void *` may be NULL, a null pointer constant, which C lets the other pointer's type win over; the frontend
    // cannot tell it from another `void *`, so the other pointer wins, as an integer counts as null below.
    return is_void(a->base) ? b : a;
}
```

---

## Ordered Implementation Steps

1. **Check the base.** `grep -c 'strict_c_visibility' src/program.h` prints at least `1`. `make` and `make test` pass. Record the baseline: `make PROFILE=release`, then `time (for i in $(seq 20); do build/release/cove emit tests/run/std_libc/main.cove -d <scratch dir> >/dev/null; done)`; expect about 0.5 s (25 ms a run).

2. **`src/sema/c_headers.h`: macros carry a `CName`.**
   - Change `macros` ([line 35](src/sema/c_headers.h#L35)) to `std::unordered_map<std::string, CName> macros;` with the doc comment from `## Public API`.
   - `CName`'s doc comment ([line 14](src/sema/c_headers.h#L14)) becomes `A name a C header declares or defines as a macro, as name resolution binds it (NamePath::c_decl).` Its `type` comment ([line 16](src/sema/c_headers.h#L16)) becomes `The type a typedef denotes, the type of a function, variable or enumeration constant, or a macro's (CDeclarations::macros).`
   - In `CDeclarations`' doc comment ([line 24](src/sema/c_headers.h#L24)), replace "a macro," with "a function-like macro, or an object-like one that is not an expression (spec 2.4),".

3. **`src/sema/c_headers.cpp`: use the map, still with unknown types.**
   - `record` ([line 198](src/sema/c_headers.cpp#L198)): the macro branch becomes `out.macros[name] = CName{_types.unknown()};` (step 6 adds the types).
   - `drop_macros` ([line 407](src/sema/c_headers.cpp#L407)): loop `for (const auto &entry : c.macros)` and erase `entry.first` from `typedefs` and `values`.
   - `drop_unlisted` ([line 441](src/sema/c_headers.cpp#L441)): `std::erase_if(d.macros, drop);` becomes `std::erase_if(d.macros, [&](const auto &entry) { return drop(entry.first); });`, like the two lines above it.
   - `read_c_headers` ([line 574](src/sema/c_headers.cpp#L574)): replace the `program.c_macros.insert(…)` line with `for (const auto &entry : module->c_exported.macros) { program.c_macros.insert(entry.first); }`, the body on its own line.
   - Check: `make` succeeds; `make test` passes unchanged.

4. **`src/sema/resolve.cpp`, `src/parse/ast.h`: bind macros.**
   - Replace the three lookup lines of `bind_c_name` ([resolve.cpp:371](src/sema/resolve.cpp#L371)) with the snippet in `## Internal Structure`. In its doc comment, "the C declaration it names" becomes "the C declaration or macro it names", and `@param as_type - look in the typedefs, else in the values.` becomes `@param as_type - look in the typedefs, else in the macros and values.`
   - `src/parse/ast.h` ([line 60](src/parse/ast.h#L60)): `NamePath::c_decl`'s comment becomes `Resolution: the C header declaration or macro this names, if no module or local declares it (spec 2.4, 2.5).`
   - Check: `make` succeeds; `make test` passes unchanged (every macro still has the unknown type).

5. **`src/sema/check_expr.cpp`: the conditional rule.** Replace the two-pointer case of `pointer_branch_type` ([line 278](src/sema/check_expr.cpp#L278)) with the snippet in `## Internal Structure`. Check: `make test` passes unchanged.

6. **`src/sema/c_headers.cpp`: type the macros.**
   - Add `#include <string_view>`, `PROBE_PREFIX`, `visit_macro_name`, `visit_probe` and `visit_paren` as in `## Internal Structure`: the constant after `LINES_PER_HEADER` ([line 20](src/sema/c_headers.cpp#L20)), the callbacks after `visit_attribute` ([line 108](src/sema/c_headers.cpp#L108)).
   - In `HeaderReader` ([line 72](src/sema/c_headers.cpp#L72)), declare `type_macros` and `expansion_type` after `parse`, and add `_macro_types` after `_strict` ([line 89](src/sema/c_headers.cpp#L89)) with the comment from `## Public API`. Add to the class comment: `Each file is parsed a second time with a probe per object-like macro, which types those that are expressions (spec 2.4).`
   - Define `type_macros` and `expansion_type` after `attribute_files_strictly` ([line 236](src/sema/c_headers.cpp#L236)), as in `## Internal Structure`.
   - `record`'s macro branch becomes the snippet in `## Internal Structure`.
   - In `parse`, inside `if (ok)`, call `type_macros(index, unit, source);` directly before `clang_visitChildren(…, visit_declaration, this);` ([line 552](src/sema/c_headers.cpp#L552)), with the comment `// Before the declarations, so record gives each macro its type.` Its doc comment gains: `Its object-like macros are typed first (type_macros).`
   - Check: `make` succeeds with clang-tidy clean. `make test` fails only in `diagnostics/expression_types` and `diagnostics/c_header_name_list`, which step 7 updates.

7. **Tests** (exact files in `## Expected Behaviour`).
   - Create `tests/diagnostics/c_header_macros/` with `flags`, `consts.h`, `more.h`, `low.cove`, `mid.cove`, `main.cove` and `expected.txt`.
   - Create `tests/run/c_header_macros/` with `counter.h`, `main.cove` and `expected.txt`.
   - `tests/diagnostics/c_header_strict/`: add the macros to `outer.h`, `bits/outer_part.h` and `inner.h`, the lines to `mid.cove` and `main.cove`, and the lines to `expected.txt`.
   - `tests/diagnostics/c_header_name_list/`: `mid.cove` line 9 and `lw.h` line 14 change, and `expected.txt` gains a line.
   - `tests/diagnostics/expression_types/`: line 38's comment changes and `expected.txt` gains a line.
   - `tests/run/unknown_types/main.cove`: two comments change.
   - Check: `make test` passes.

8. **Docs and comments.**
   - `docs/spec.md` 2.4, first bullet ([line 58](docs/spec.md#L58)): replace "Macros that expand to constants are imported as constants. Other macros are not imported as Cove declarations, but they work as in C, unqualified or as `m::name` (2.5)." with: "An object-like macro whose expansion is an expression has the C type of that expansion, as it reads at file scope after all the headers of the module's C file: `INT_MAX` and `EOF` are `int`, `NAN` is `float`, `SIZE_MAX` is `unsigned long` on 64-bit Linux, `stdout` is `FILE *`, `errno` is `int`, `NULL` is `void *`, and after `#define GREETING "hi"`, `GREETING` is a `char` array like a string literal. A function-like macro, or an object-like one whose expansion is not an expression (a type, a keyword, nothing), has no Cove type. Every macro hides a declaration of the same name, is visible where the header's other names are, works as in C, unqualified or as `m::name` (2.5), and is printed as written."
   - `docs/spec.md` 2.4, the macros bullet ([line 64](docs/spec.md#L64)) becomes: "Macros are a C feature, not a Cove one, but an object-like macro that is an expression has a type (above), so `.` auto-derefs it like any pointer: `stdout.x` lowers to `stdout->x` (4.1). The result of a function-like macro has no Cove type, so `.` on it is plain C member access with no auto-deref; a pointer result needs `->`." Spec 4.1 does not mention macros and needs no change.
   - `CLAUDE.md`, architecture item 3 ([line 19](CLAUDE.md#L19)): "(a declaration of a C header the module sees, item 6)" becomes "(a declaration or macro of a C header the module sees, item 6)".
   - `CLAUDE.md`, architecture item 6 ([line 22](CLAUDE.md#L22)): replace "Name resolution binds a name that no module or local declares to the declaration a visible header gives it (`NamePath::c_decl`), unless a visible header also defines it as a macro;" with "Name resolution binds a name that no module or local declares to the declaration or macro a visible header gives it (`NamePath::c_decl`); a macro hides a declaration of its name. Each file is parsed a second time with a probe per object-like macro after the headers, `static __auto_type __cove_macro_EOF = (EOF);`, and a macro whose probe is a valid declaration gets the type of its parenthesized initializer (`HeaderReader::type_macros`, spec 2.4); `CDeclarations::macros` gives every macro a `CName`, of unknown type for a function-like macro or one that is not an expression;".
   - `CLAUDE.md`, known gaps ([line 25](CLAUDE.md#L25)): replace "The frontend cannot see the types of macros, of names" with "The frontend cannot see the types of function-like macros, of object-like ones that are not expressions, of macros a `.cove` file defines, of names". After "the planned fix is the header cache of phase 5 of the C header plan;" add "typing object-like macros parses each such file a second time, with a probe per macro (std::libc: about 15 ms more per run), also fixed by that cache; a macro's type is that of its expansion in parentheses, but it is printed bare, so `.` on a pointer macro whose expansion is not parenthesized (`#define CUR base + 1`) prints `CUR->x`, which C reads as `base + 1->x`; a macro with unbalanced brackets can swallow the probes after it, which then stay untyped; a conditional between `T *` and `void *` has type `T *`, since the `void *` may be `NULL`, so `.` on `c ? p : vp` emits `->` and the C compiler reports the error;".
   - `CLAUDE.md`, decisions ([line 37](CLAUDE.md#L37)): replace "Macros are C, not Cove: `.` on a macro result is plain C." with "Object-like macros are typed (spec 2.4, user decision 2026-11-17): one whose expansion is an expression has the C type of that expansion (`stdout` is `FILE *`, `NULL` is `void *`), so `.` auto-derefs it (`stdout.x` → `stdout->x`); function-like macros are C, not Cove: `.` on their result is plain C."
   - `docs/tour.md` ([line 320](docs/tour.md#L320)): after "Its functions, types and constant macros become available, unqualified and unchanged, in the module and in the modules that import it directly." add "A macro that stands for a value has that value's type, so `INT_MAX` is an `int` and `stdout` a `FILE *` to Cove, and `.` auto-derefs it like any pointer."
   - `NOTES.md`, "What is left" item 1 ([line 18](NOTES.md#L18)): "phases 1 and 2 done ([c-header-import.md](…), [c-header-visibility.md](…))" becomes "phases 1 to 3 done ([c-header-import.md](…), [c-header-visibility.md](…), [c-header-macros.md](plans/implemented/c-header-macros.md))", and "later phases add constant macros and C structs in Cove features" becomes "phase 3 typed object-like macros; phase 4 adds C structs in Cove features". Add the sub-bullet "typing object-like macros parses each header file a second time (std::libc: about 15 ms more per run); the header cache would remove that too;".
   - `NOTES.md`, item 2 ([line 24](NOTES.md#L24)): append "File-scope `#include`s in a `.cove` file are not read yet (c-header-import.md question 4); that needs a plan of its own, because the headers are read before parsing and the import pre-pass does not see those lines."
   - `NOTES.md`, settled decisions: line 47 gets the same wording as `CLAUDE.md` line 37.
   - `src/sema/check.h` ([line 13](src/sema/check.h#L13)): "Names from C headers and macros have unknown type" becomes "Names the frontend cannot see, such as function-like macros, have unknown type".
   - Check: `grep -n 'imported as constants' docs/spec.md` prints nothing; `grep -n 'on a macro result is plain C' CLAUDE.md NOTES.md` prints nothing.

9. **Run everything.** `make` (clang-tidy clean), `make test`, `make PROFILE=release`. Repeat step 1's timing loop: expect about 0.8 s for 20 runs (about 15 ms more a run); record both numbers in the plan's Implementation Notes. `git diff --numstat main -- src`: insertions minus deletions at most 105, and at most 65 of them code lines.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/c_headers.h` |
| Modify | `src/sema/c_headers.cpp` |
| Modify | `src/sema/resolve.cpp` |
| Modify | `src/sema/check_expr.cpp` |
| Modify | `src/parse/ast.h` |
| Modify | `src/sema/check.h` |
| Create | `tests/diagnostics/c_header_macros/flags` |
| Create | `tests/diagnostics/c_header_macros/consts.h` |
| Create | `tests/diagnostics/c_header_macros/more.h` |
| Create | `tests/diagnostics/c_header_macros/low.cove` |
| Create | `tests/diagnostics/c_header_macros/mid.cove` |
| Create | `tests/diagnostics/c_header_macros/main.cove` |
| Create | `tests/diagnostics/c_header_macros/expected.txt` |
| Create | `tests/run/c_header_macros/counter.h` |
| Create | `tests/run/c_header_macros/main.cove` |
| Create | `tests/run/c_header_macros/expected.txt` |
| Modify | `tests/diagnostics/c_header_strict/outer.h` |
| Modify | `tests/diagnostics/c_header_strict/bits/outer_part.h` |
| Modify | `tests/diagnostics/c_header_strict/inner.h` |
| Modify | `tests/diagnostics/c_header_strict/mid.cove` |
| Modify | `tests/diagnostics/c_header_strict/main.cove` |
| Modify | `tests/diagnostics/c_header_strict/expected.txt` |
| Modify | `tests/diagnostics/c_header_name_list/mid.cove` |
| Modify | `tests/diagnostics/c_header_name_list/lw.h` |
| Modify | `tests/diagnostics/c_header_name_list/expected.txt` |
| Modify | `tests/diagnostics/expression_types/main.cove` |
| Modify | `tests/diagnostics/expression_types/expected.txt` |
| Modify | `tests/run/unknown_types/main.cove` |
| Modify | `docs/spec.md` |
| Modify | `docs/tour.md` |
| Modify | `CLAUDE.md` |
| Modify | `NOTES.md` |

---

## Expected Behaviour

All cases below are unit-testable through `make test`. Diagnostics tests run `cove emit` and compare the diagnostics; each typed macro is observed through an error for `.`. A macro without a Cove type gives no diagnostic, because `.` on it is left to C. The run test checks the lowering of auto-deref on a macro and compiles it under `-pedantic-errors -Werror`.

### Typing, with transitive visibility: `tests/diagnostics/c_header_macros/`

`flags` (the second option pins `-Wno-fatal-errors`: without it the probe parse stops at the first probe that is an error):

```
--c-visibility transitive --cflag -Wfatal-errors
```

`consts.h`:

```c
// Object-like macros for the c_header_macros test: one that is an expression has the type of its expansion (spec 2.4).
#ifndef CONSTS_H
#define CONSTS_H

#include "more.h"

struct Point {
    int x;
};

extern struct Point origin;
int shadowed(void);

#define C_INT 42
#define C_FLOAT 1.5f
#define C_ULONG ((unsigned long)7)
#define C_STR "hello"
#define C_SUM (C_INT + 1)     // uses another macro
#define shadowed 2.5          // hides the function of the same name
#define C_PAREN_STR ("x")
#define C_VAR origin          // not a constant, typed all the same
#define C_ADDR (&origin)      // a pointer
#define C_NULL ((void *)0)    // NULL's expansion
#define C_TYPE unsigned long  // not an expression: no Cove type
#define C_CALL(x) (x)         // function-like: no Cove type

#endif
```

`more.h`:

```c
// A header consts.h includes, for the c_header_macros test: its macro is visible only with transitive visibility.
#ifndef MORE_H
#define MORE_H

#define MORE_LIMIT 9ul

#endif
```

`low.cove`:

```
// Imports consts.h: its object-like macros are typed here and in the modules that import low directly (spec 2.4).
import c "consts.h";

void in_low() {
    C_INT.nope;          // int
    C_FLOAT.nope;        // float
    C_ULONG.nope;        // unsigned long
    C_STR.nope;          // a char array, like a string literal
    C_SUM.nope;          // int
    shadowed.nope;       // double: the macro hides the function
    MORE_LIMIT.nope;     // unsigned long: transitive visibility brings more.h's names
    C_PAREN_STR.nope;    // a char array too
    C_VAR.nope;          // struct Point, which has no member nope
    C_ADDR.nope;         // a pointer: '.' auto-derefs it
    C_NULL.nope;         // void *
    C_TYPE.nope;         // not an expression: no diagnostic
    C_CALL(1).nope;      // function-like: no diagnostic
}
```

`mid.cove`:

```
// Imports low directly, so it sees the macros low's header brings, unqualified or as low::name (spec 2.5).
import low;

void in_mid() {
    C_INT.nope;          // int
    low::C_STR.nope;     // a char array, through the module
    MORE_LIMIT.nope;     // low exports what consts.h brings, more.h included
}
```

`main.cove`:

```
// Imports mid only: low's macros are not visible two imports away, so they have no Cove type (spec 2.2).
import mid;

int main() {
    C_INT.nope;          // no diagnostic
    return 0;
}
```

`expected.txt`:

```
mid.cove:5:11: error: '.nope' needs a struct or union, but the operand has type 'int' (spec 4.1)
mid.cove:6:16: error: '.nope' needs a struct or union, but the operand has type 'char[]' (spec 4.1)
mid.cove:7:16: error: '.nope' needs a struct or union, but the operand has type 'unsigned long' (spec 4.1)
low.cove:5:11: error: '.nope' needs a struct or union, but the operand has type 'int' (spec 4.1)
low.cove:6:13: error: '.nope' needs a struct or union, but the operand has type 'float' (spec 4.1)
low.cove:7:13: error: '.nope' needs a struct or union, but the operand has type 'unsigned long' (spec 4.1)
low.cove:8:11: error: '.nope' needs a struct or union, but the operand has type 'char[]' (spec 4.1)
low.cove:9:11: error: '.nope' needs a struct or union, but the operand has type 'int' (spec 4.1)
low.cove:10:14: error: '.nope' needs a struct or union, but the operand has type 'double' (spec 4.1)
low.cove:11:16: error: '.nope' needs a struct or union, but the operand has type 'unsigned long' (spec 4.1)
low.cove:12:17: error: '.nope' needs a struct or union, but the operand has type 'char[]' (spec 4.1)
low.cove:13:11: error: 'struct Point' has no member named 'nope'
low.cove:14:12: error: 'struct Point' has no member named 'nope'
low.cove:15:12: error: '.nope' needs a struct or union, but the operand has type 'void *' (spec 4.1)
```

The modules print in the order `cove` checks them, main first, as in `c_header_strict` (main, mid, both). main prints nothing. If the implementer finds a different module order, only the order of the lines changes, never a line.

### Auto-deref on a macro, and `NULL`: `tests/run/c_header_macros/`

`counter.h`:

```c
// A C header for the c_header_macros run test: an object-like macro that expands to a pointer.
#ifndef COUNTER_H
#define COUNTER_H

struct Counter {
    int hits;
};

static inline struct Counter *counter_get(void) {
    static struct Counter counter = { 3 };

    return &counter;
}

#define COUNTER (counter_get())  // a call, not a constant: typed struct Counter *

#endif
```

`main.cove`:

```
// An object-like macro has the type of its expansion (spec 2.4), so '.' auto-derefs a macro that is a pointer.
import c "stdio.h";
import c "stddef.h";
import c "counter.h";

int main() {
    COUNTER.hits = 4;                                         // COUNTER->hits = 4
    printf("%d\n", COUNTER.hits);                             // 4

    // NULL is void *; a conditional with a pointer of another type has that type, as in C.
    printf("%d\n", (COUNTER != NULL ? COUNTER : NULL).hits);  // 4
    return 0;
}
```

`expected.txt`:

```
4
4
```

The generated `main.c` contains `COUNTER->hits = 4` and `(COUNTER != NULL ? COUNTER : NULL)->hits`. `import c "stddef.h";` is needed because a strict `stdio.h` does not make `NULL` visible (spec 2.4).

### Strict visibility: additions to `tests/diagnostics/c_header_strict/`

- `outer.h`: after `int outer_value(void);` add `#define OUTER_LIMIT 7`.
- `bits/outer_part.h`: after `int part_value(void);` add `#define PART_RATE 0.5`.
- `inner.h`: after `int inner_value(void);` add `#define INNER_LIMIT 9u`.
- `mid.cove`: after line 10 (`deep_get().deep_alias;`) add, comments starting at column 29 like the lines above:

  ```
      OUTER_LIMIT.nope;       // a macro of outer.h: typed int (spec 2.4)
      PART_RATE.nope;         // a macro of a private file: typed double
      INNER_LIMIT.nope;       // inner.h is not private: not visible here, no diagnostic
  ```

- `main.cove`: before `return 0;` (line 16) add:

  ```
      INNER_LIMIT.nope;       // its own line makes inner.h's macro visible
      mid::OUTER_LIMIT.nope;  // mid exports outer.h's macro
      EOF.nope;               // glibc's stdio.h defines EOF itself
  ```

- `expected.txt` becomes (new lines marked here with `+`, not in the file):

  ```
  main.cove:9:19: error: '.nope' needs a struct or union, but the operand has type 'int' (spec 4.1)
  main.cove:10:19: error: '.nope' needs a struct or union, but the operand has type 'int' (spec 4.1)
  main.cove:11:21: error: 'struct _IO_FILE' has no member named 'nope'
  main.cove:15:7: error: '.nope' needs a struct or union, but the operand has type 'int' (spec 4.1)
  + main.cove:16:17: error: '.nope' needs a struct or union, but the operand has type 'unsigned int' (spec 4.1)
  + main.cove:17:22: error: '.nope' needs a struct or union, but the operand has type 'int' (spec 4.1)
  + main.cove:18:9: error: '.nope' needs a struct or union, but the operand has type 'int' (spec 4.1)
  mid.cove:5:19: error: '.nope' needs a struct or union, but the operand has type 'int' (spec 4.1)
  mid.cove:6:18: error: '.nope' needs a struct or union, but the operand has type 'int' (spec 4.1)
  mid.cove:7:20: error: '.nope' needs a struct or union, but the operand has type 'int' (spec 4.1)
  + mid.cove:11:17: error: '.nope' needs a struct or union, but the operand has type 'int' (spec 4.1)
  + mid.cove:12:15: error: '.nope' needs a struct or union, but the operand has type 'double' (spec 4.1)
  both.cove:7:19: error: '.nope' needs a struct or union, but the operand has type 'int' (spec 4.1)
  ```

| Module | Macro, where defined | Visible? | Type |
|---|---|---|---|
| mid (strict), `import c "outer.h";` | `OUTER_LIMIT`, `outer.h` | yes: the header's own file | `int` |
| mid (strict) | `PART_RATE`, `bits/outer_part.h` | yes: a private file | `double` |
| mid (strict) | `INNER_LIMIT`, `inner.h`, included by `outer.h` | no: not private | unknown |
| main (strict), `import mid; import c "inner.h";` | `INNER_LIMIT` | yes: its own line | `unsigned int` |
| main (strict) | `mid::OUTER_LIMIT` | yes: mid exports it | `int` |
| main (strict), `import c "stdio.h";` | `EOF`, glibc's `stdio.h` | yes | `int` |
| low (transitive), `import c "consts.h";` | `MORE_LIMIT`, `more.h`, included by `consts.h` | yes | `unsigned long` |

### Edits to other existing tests

- `tests/diagnostics/c_header_name_list/mid.cove` line 9, `    (void)low::__LW_MAX;        // a listed macro, through the module: unknown type, no diagnostic`, becomes `    low::__LW_MAX.nope;         // a listed macro, through the module: typed int`. `lw.h` line 14's comment becomes `// listed: a macro, reachable as low::__LW_MAX`. `expected.txt` gains `mid.cove:9:19: error: '.nope' needs a struct or union, but the operand has type 'int' (spec 4.1)` between the `mid.cove:8:7` and `mid.cove:12:7` lines.
- `tests/diagnostics/expression_types/main.cove` line 38's comment, `// a macro: unknown type, no diagnostic`, becomes `// a pointer macro: auto-derefs, and FILE has no member x`. `expected.txt` gains `main.cove:38:12: error: 'struct _IO_FILE' has no member named 'x'` after the `main.cove:37:20` line.
- `tests/run/unknown_types/main.cove`: line 1 becomes `// Function-like macros have no Cove type (spec 2.4), so '.' on their result is plain C; names from headers are typed.` The comment `// NULL is a macro of unknown type; the known pointer branch decides the conditional's type.` becomes `// stdio.h does not make NULL visible (spec 2.4), so it has unknown type; the known pointer branch decides the type.` The code and `expected.txt` do not change.

### Unchanged behaviour

| Case | Result |
|---|---|
| `deep_get().deep_alias` (a member macro) in `c_header_strict` | still left to C |
| `MAKE_DIV().rem`, `FIRST(nodes)->value` in `run/unknown_types` | function-like: still plain C |
| every other `run` test | the same generated C |
| a program with no `import c` | libclang is never called |
| a header with an error | reported by the first parse as today; the probe parse never runs |

---

## Verification

- `make` builds with clang-tidy clean; `make PROFILE=release` builds.
- `make test` passes, including the two new tests and the edited ones.
- `build/debug_checked/cove emit tests/run/c_header_macros/main.cove -d <scratch dir>` writes a `main.c` containing `COUNTER->hits = 4`.
- Timing (step 9): `build/release/cove emit tests/run/std_libc/main.cove`, 20 runs, about 15 ms more a run than the baseline of step 1. Recorded in the Implementation Notes.
- By hand with `build/debug_checked/cove emit` on a scratch file holding `import c "math.h"; import c "limits.h"; import c "stdint.h"; import c "errno.h";` and `int main() { NAN.x; INT_MAX.x; SIZE_MAX.x; errno.x; return 0; }`: errors name `float`, `int`, `unsigned long` and `int`.
- `git diff --numstat main -- src` within the budget (step 9).

---

## Potential Challenges

- **libclang's enums and `-Werror=switch-enum`**: test cursor kinds with `==` and `!=` as the snippets do, never a `switch`.
- **The error limit**: without `-ferror-limit=0`, clang stops the probe parse after 20 errors, and std::libc's probes give about 480; every probe after that point would stay untyped without a test on a local header failing. Keep both added flags.
- **Probe errors must not be reported**: only the first parse goes through `report_header_errors`. The probe parse's diagnostics are never read, and the index is created with `displayDiagnostics` 0, so nothing is printed.
- **Two translation units at once**: the first parse stays alive during the probe parse, on the same `CXIndex` and in-memory file name. A probe program checked that both units stay readable.
- **Tags across the two parses**: `convert` reaches `tag_of`, which keys tags by USR, the same in both parses, so `stdout`'s `struct _IO_FILE` is the tag the first parse reads.
- **The phase-4 plan** ([c-struct-features.md](plans/c-struct-features.md)) is implemented after this one and edits the same `CLAUDE.md` known-gaps paragraph and `NOTES.md` item 1. It should be rebased on this plan's wording.

---

## Critical Files

- [src/sema/c_headers.cpp](src/sema/c_headers.cpp) — `HeaderReader::parse` (the precedent for the probe parse), `read_declaration`, `record`, `drop_macros`, `drop_unlisted`, `read_c_headers`.
- [src/sema/c_headers.h](src/sema/c_headers.h) — `CName`, `CDeclarations`.
- [src/sema/resolve.cpp:340](src/sema/resolve.cpp#L340) — `c_exports_naming` and `bind_c_name`.
- [src/sema/check_expr.cpp:273](src/sema/check_expr.cpp#L273) — `pointer_branch_type`; [line 118](src/sema/check_expr.cpp#L118) — `name_type`, which reads `c_decl->type`.
- [src/sema/check.cpp:220](src/sema/check.cpp#L220) — `warn_unused_result`, which reads `c_decl->must_use`.
- [src/backend/c_printer.cpp:97](src/backend/c_printer.cpp#L97) — `arrow_object`, how auto-deref prints; it needs no change.
- `/usr/lib/llvm-18/include/clang-c/Index.h` — `clang_isInvalidDeclaration` (line 2317), `clang_Cursor_isMacroFunctionLike` and `clang_Cursor_isMacroBuiltin` (lines 3239, 3245).
- [plans/implemented/strict-c-visibility.md](plans/implemented/strict-c-visibility.md) and [plans/implemented/c-header-name-list.md](plans/implemented/c-header-name-list.md) — Implementation Notes on how per-line attribution and `drop_unlisted` work today.

---

## Non-Goals

- **Reading `#include` lines of `.cove` files** (user decision 3): its own plan.[^include]
- **Types for function-like macros**: the user kept them untyped.
- **Recording function-like macro names** so that a type argument passed to a real function is reported (the second half of phase 3 in c-header-import.md's roadmap): not requested; the C compiler reports it.
- **Macros a `.cove` file defines with `#define`**: not read; they stay unknown.
- **Parenthesizing a macro where it is printed**: an unparenthesized expansion is left as a known gap.[^bare]
- **Telling `NULL` from other `void *` values**: the conditional rule above covers the case that matters.
- **A macro's value**: Cove does not fold constants; array sizes, `case` labels and `static_assert` stay the C compiler's.
- **Caching the probe results**: phase 5. The data is in `CDeclarations::macros` for it.

---

## Addendum: Measurements and Rejected Approaches

All numbers come from a probe program built against `/usr/lib/llvm-18/lib/libclang-18.so.18` with `-std=c2x -w`, warm file cache, on this machine (WSL2), not from `cove`.

| Headers | Object-like macros probed | First parse | Probe parse | Reading the probes | Typed |
|---|---|---|---|---|---|
| std::libc's 15 headers, `signal.h`, a test header | 1249 | 13 ms | 13–15 ms | 0.4 ms | 779 |
| `<Python.h>` | 3193 | 44 ms | 48 ms | about 1 ms | not counted |
| `<gtk/gtk.h>` (GTK 3) | 7435 | 145 ms | 165 ms | 3 ms | 5226 |

`build/release/cove emit tests/run/std_libc/main.cove` takes about 25 ms on main, so it should take about 40 ms with this plan. The probes include the predefined and `__` macros; leaving the `__` ones out halved the probes but not the probe parse time (12.7 ms against 13.4 ms), which the headers dominate. With the parenthesized probes, no probe was lost in `<Python.h>` or GTK.

Rejected approaches, each measured:

- **`clang_Cursor_Evaluate` on each probe** (the plan's first version, which typed only constants, as the user's first decision said): it added 9 ms for std::libc, 8 ms of it on `LDBL_MIN` and `LDBL_TRUE_MIN`, and it never reports pointers. The user's 2026-11-17 decision types every valid expression, which `clang_isInvalidDeclaration` decides with no evaluation.
- **Reading each probe line's errors**: 0.4 ms for std::libc, but 5.4 s for GTK, where `clang_getDiagnostic` itself is slow with 3318 errors.
- **`typeof` probes** (`static typeof((M)) p = (M);`): a macro with an unbalanced `(` swallowed the probes on the following lines (7 lost in a test of 43 macros), where `__auto_type` recovered on the next line.
- **Reusing the first parse**: a precompiled preamble with `clang_reparseTranslationUnit` took 40–44 ms in all, against 28 ms for two plain parses, and works only when the in-memory file also exists on disk; saving the first parse as a PCH and including it in the probe parse took 38 ms.

---

## Notes

[^cost]: Measured with a probe program against libclang 18, see `## Addendum: Measurements and Rejected Approaches`. The probe parse costs about as much as the first parse, because it parses the same headers again; reading the probes adds 0.4–3 ms. Each distinct in-memory file is read once per run, as today, so a program whose modules read several header contexts pays per context.

[^include]: Reading file-scope `#include`s (user decision 3) does not fit this plan cheaply. `read_c_headers` runs before parsing, because the parser's type oracle needs the headers' typedef names in pass 1, while `#include` lines are top-level `GroupKind::Directive` groups that only the parser produces (`hoisted_includes`, [src/backend/emit_c.cpp:310](src/backend/emit_c.cpp#L310)). The import pre-pass reads only the import section. So the pre-pass would have to scan the whole file for `#include`s at brace depth 0 outside any `#if`, the reader would need a kind of header line that a module sees but does not export, and `<h>` would need its own search rule beside `"h"`. That is an estimated 50–70 lines, as much as this plan again, and none of it shares code with macro typing.

[^second-parse]: The names of a file's macros are known only once it is parsed, and a probe must follow every header in the same file to expand the macro as the generated C would. So the probe parse cannot be folded into the first parse. Keeping the first parse for declarations and errors means the probe parse's errors never mix with real header errors.

[^valid]: A probe program checked the split on the test header and glibc: `stdout`, `C_VAR` (a struct variable), `origin.x` and `errno` kept valid declarations, while `unsigned long`, an empty macro and a lone `(` made them invalid, and the probes after the lone `(` were still read. `__auto_type` is a GNU keyword clang accepts in every C mode, also under a `-std=c11` from the user's flags. The parentheses around the expansion keep a top-level comma inside the initializer (`#define M 1, 2` is typed as the comma expression, `int`) and make a brace that opens a statement expression fail on its own line, which is why no probe was lost in `<Python.h>`, whose `Py_BEGIN_ALLOW_THREADS` opens a brace it does not close.

[^conditional]: The checker already treats any integer operand as a null pointer constant in `pointer_branch_type` (`null_like`), although C allows only a constant zero; this extends the same leniency to `void *`. Without it, `cond ? p : NULL` with `NULL` visible (std::libc, or `import c "stddef.h";`) would become a Cove error where C accepts it. The cost is that `.` on `cond ? p : vp`, with a `void *` that is not a null pointer constant, auto-derefs as `p`'s type, and the C compiler reports the error on the generated `->`, as for any C error the frontend cannot see.

[^bare]: A probe types `(M)`, while the emitter prints `M` followed by `->`. C headers parenthesize macros that are expressions by convention (`NULL`, `EOF`, glibc's `errno`), and a macro written without them, such as `#define CUR base + 1`, already broke `.` before this plan (`base + 1.x`). Printing `(M)` would need the emitter to know which names are macros, for a case the convention avoids.

---

## Implementation Notes

- **Timing, measured in `cove` itself** (release build, `cove emit tests/run/std_libc/main.cove`, 20 runs, warm cache, three rounds each on this WSL2 machine): 0.64–0.67 s on the base (about 32 ms a run) against 1.05–1.07 s with this plan (about 53 ms a run), so about 20 ms more a run, not the 15 ms the standalone probe program predicted. `CLAUDE.md` and `NOTES.md` say "about 20 ms more per run" instead of the plan's 15 ms.
- **Comment wording, to stay in the budget**: `CName::type`'s comment reads `The type a typedef denotes, or the type of a function, variable, enumeration constant or macro.`, one line, because the plan's wording passed 120 columns and wrapping it took three more lines; `HeaderReader::parse`'s added sentence is `Its object-like macros are typed first.`, without `(type_macros)`, for the same reason. With those and the dropped flags below, `src/` grows by 103 lines in total, 59 of them code.
- **No extra flags for the probe parse**: the plan called for `-ferror-limit=0` and `-Wno-fatal-errors` on the probe parse, so that the error limit or a user's `-Wfatal-errors` would not leave later probes untyped. Measured in `cove` with libclang 18, they change nothing: `std::libc` types 984 of its 1452 probes with or without them, also under `--cflag -Wfatal-errors`, and `c_header_macros` 351 of 402, because libclang only stops reporting after the limit or a fatal error and still marks each failed probe invalid. The audit found this; the flags and the copy of `_args` are gone (3 lines), the comment says why none is needed, and `c_header_macros/flags` keeps `--cflag -Wfatal-errors`, which now pins that behaviour.
- **Probes in definition order**: `type_macros` collects the macro names in a `std::vector`, in definition order, instead of the plan's `std::unordered_set`, so the probes a macro with unbalanced brackets could swallow are those after it in the headers, not those after it in hash order. A macro defined twice (`#undef`, then `#define`) gets two identical probes, and the second is a redefinition that clang marks invalid. The second audit round suggested it; the size does not change.
- **Additions beyond the plan, from the audit**: `tests/run/c_header_macros/main.cove` also checks `(COUNTER == NULL ? NULL : COUNTER).hits`, the `void *`-first side of the new conditional rule, so `expected.txt` has three lines; `CLAUDE.md`'s known gaps also say that a macro is typed as its expansion reads at file scope, so a local that shadows a name the expansion uses does not change its Cove type; `docs/tour.md` says "macros" where it said "constant macros"; and `CDeclarations`' doc comment says that a macro is present with the unknown type rather than missing, which the plan's step 2 wording got wrong.
- **`tests/diagnostics/c_header_name_list/lw.h`** needed no edit: line 14 already had the comment the plan gives it.
- **Test-first order**: the new and edited tests were written before any source change and failed (5 of 198); steps 3 to 5 left exactly those 5 failing, and step 6 made all 198 pass.
