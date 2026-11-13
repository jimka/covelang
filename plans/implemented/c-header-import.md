---
depends-on: [c-macro-calls]
---

# C Header Import through libclang — Implementation Plan

## Overview

Architecture step 6 in `CLAUDE.md`: `import c "h"` should read the header's declarations through libclang, not only become `#include "h"` while the frontend stays blind to C names. Most known gaps come from that blindness: `.` on C values is emitted as written, auto-deref stops at C pointers, `src/parse/c_type_names.cpp` guesses which names are C typedefs, C struct members are invisible, and header visibility (spec 2.2, 2.4) is not enforced.

This is a roadmap of five phases, and a full plan for phase 1 only. **Phase 1** reads every `import c` header once per program, as one in-memory C file parsed by libclang. It hands the parser the headers' typedef names, which replaces the stopgap list. It hands the type checker the C types of typedefs, functions, variables, enumeration constants and struct and union members. So `localtime(&t).tm_year` and `p.x` with `Vec *p` from a C header auto-deref (spec 4.1). The new code is in `src/sema/c_headers.{h,cpp}`, called from `generate_c` in [src/main.cpp:225](src/main.cpp#L225). It touches the type oracle ([src/sema/collect.cpp:450](src/sema/collect.cpp#L450)), the checker's fallbacks for names it cannot resolve ([src/sema/check_expr.cpp:116](src/sema/check_expr.cpp#L116), [src/sema/check_type.cpp:73](src/sema/check_type.cpp#L73)) and the `Makefile`. The generated C does not change: it still `#include`s each header.

**Budget for phase 1: at most 220 lines of code added in `src/`, about 350 with doc comments and blank lines.** About 165 code lines of that are the libclang reader, `src/sema/c_headers.cpp`. The stopgap list, `src/parse/c_type_names.{h,cpp}` (48 lines), is deleted. Tests and docs are extra: one run test with a small C header, one error test, and edits to two existing tests.

---

## Roadmap

1. **Read declarations (this plan).** One libclang parse per program. Typedef names go to the parser, and C types to the checker. Visibility stays unenforced.
2. **Visibility and must-use.** Enforce spec 2.2/2.4: a C name is visible only in a module that imports its header, or that directly imports a module that does. Make C functions that their header marks `[[nodiscard]]` must-use (spec 6.1). Needs questions 1 and 2 below.
3. **Macros.** Import object-like macros that expand to constants as typed constants (spec 2.4). Record function-like macro names, so that c-macro-calls' type arguments can be rejected when passed to a real function. Needs question 3.
4. **C structs in Cove features.** `compose` of a C struct, brace-list designator tracking for C structs, and impls on C structs if the user allows them. Needs question 5.
5. **Header cache, if measured to matter.** Phase 1 costs about 13 ms for `std::libc`'s 14 headers and 0.3 s for `<gtk/gtk.h>` per `cove` run.[^timing] A cache in the build directory, keyed by header modification times, could be added if big headers make builds slow.

Language-level questions (none blocks phase 1). Answered by the user on 2026-11-13 unless marked open:

1. *(phase 2)* Does an imported header make visible everything it declares in C, including what it includes itself (`stdio.h` brings `size_t`)? **Decided: yes, C's meaning.** Names starting with `__` (reserved for the implementation, C23 7.1.3) are left out of what a header makes visible: library internals such as `__off_t`. Lookup does not find them, so an explicit use passes through to C with an unknown type, like any unresolved name; their types stay available inside the C types that refer to them (`off_t` is `__off_t`). The `_` + uppercase form is not filtered, since `_Exit` and `_IOFBF` are public. A module that wants to expose a `__` name (giving it a type and visibility to importers) needs an escape hatch; the user suggested one, to be designed with the planned `from x import y as z` syntax (say `from c "h" import __foo;`) rather than as a one-off form. The user would like a later opt-in flag for stricter visibility; how to define "declared by the header itself" for system headers that declare standard names through internal sub-headers (glibc's `bits/`) is open.
2. *(phase 2)* Does GNU `__attribute__((warn_unused_result))` count as `[[nodiscard]]` for spec 6.1? **Decided: yes.**
3. *(phase 3)* Which object-like macros are "constants" (spec 2.4), and what type do they get? **Decided: macros whose expansion clang can evaluate as a constant expression, with the C type of that expansion** (`INT_MAX` is `int`, `NAN` is `float`).
4. *(phase 3 or later)* Should `#include "h"` written in a `.cove` file be read like `import c`? **Decided: keep both.** `import c` stays the normal way (it carries `link` and visibility to importers). `#include` stays for what `import c` cannot do: includes inside `#if`, headers configured by a `#define` before them (`STB_IMAGE_IMPLEMENTATION`), and pasted C. A later phase reads `#include`s at file scope outside any `#if`, visible in that module only, the ones `hoisted_includes` already collects; conditional ones stay invisible to the frontend. Phase 1 leaves all `#include`s invisible.
5. *(phase 4)* May an impl block attach to a C struct (`impl FILE { … }`), and may `compose` take a C struct? **Decided: yes to both**; the orphan and mangling rules for impls on C structs are open.
6. *(later)* Once headers are read, should Cove report a name that no module, header or local declares? **Decided: no.** Such a name may come from a `#define` in the `.cove` file, an `#include`d header, a `-D` flag or a compiler built-in (`__builtin_expect`), and the C compiler already reports a real typo at the right `.cove` line through `#line`. At most an optional warning, after `#include`s are read.

---

## Architecture Decisions

### All headers are parsed once per program, as one in-memory C file

`read_c_headers` builds a C file in memory that holds one `#include` per header named by any `import c`, in the order `cove_types.h` includes them. libclang parses it once, with `CXTranslationUnit_SkipFunctionBodies` and `CXTranslationUnit_DetailedPreprocessingRecord`.[^one-unit] The header list is `Program::c_headers()`, which today feeds `cove_types.h` ([src/backend/emit_c.cpp:341](src/backend/emit_c.cpp#L341)). That makes it the precedent: the frontend reads the headers exactly as the generated C includes them. A program with no `import c` never calls libclang.

Every `#include` line follows a `#line` directive that names its `import c`. So libclang reports a missing header at the import, where the user wrote it:

```
#line 2 "source/main.cove"
#include "stdio.h"
#line 4 "source/main.cove"
#include "vec.h"
```

If `vec.h` is missing, this prints `cove: error: source/main.cove:4:10: 'vec.h' file not found`. Column 10 is the header name's quote in both `#include "h"` and `import c "h"`.

To get the import's location, `Program::c_headers()` returns the first `Import` of each header (`std::vector<const Import *>`), not just the header names.

### libclang gets the C compiler's flags, and only its located errors stop the build

`read_c_headers` takes `CcCommand::cflags` unchanged: `-std=c2x`, the `-I` directories, then the project's, the profile's and the command line's flags. So `-D`, `-I` and target flags mean the same to libclang as to the C compiler.[^all-flags] `generate_c` therefore needs the `CcCommand`, so `build` and `build_project` in `main.cpp` make it before calling `generate_c`.

Each libclang diagnostic of severity error or fatal that has a source location is reported with `error_general` as `<file>:<line>:<col>: <message>`, using the location after `#line` (`clang_getPresumedLocation`). `read_c_headers` then returns false and nothing is parsed. Diagnostics without a location are about flags only the C compiler knows (`-fanalyzer` when the C compiler is gcc) and are ignored.

| Situation | Result |
|---|---|
| `import c "missing.h";` on line 1 of `main.cove` | `cove: error: main.cove:1:10: 'missing.h' file not found` |
| `vec.h` line 3 has `struct S { int x }` | `cove: error: ./vec.h:3:19: expected ';' at end of declaration list` |
| `--cflag -fanalyzer` with gcc as the C compiler | no diagnostic from cove; gcc accepts the flag |
| a warning inside a header | ignored; the C compiler reports it if its flags ask for it |

### The C declarations live in `Program::c_declarations`, as semantic types

The reader converts libclang's types into `SemType`s in `Program::types` right away, then frees the libclang translation unit. The result is a `CDeclarations` with two maps, `typedefs` and `values`, from name to type. Struct and union members go into the `TagInfo` of their tag. Nothing outside `c_headers.cpp` includes libclang.

Each libclang type is first made canonical (typedefs resolved, as `SemType` expects). It then maps as follows:

| C type (canonical) | `SemType` |
|---|---|
| `unsigned long` (`size_t` on Linux x86-64), `char`, `_Bool`, `double` … | `SemKind::Builtin` with the matching `BuiltinKind`; `char` is `Char` whether signed or not |
| `const char *` | pointer to `const char` (qualifiers: const, volatile, restrict) |
| `int (*)(const void *, const void *)` | pointer to a function type; parameters as libclang gives them, already adjusted |
| `int[3]`, `char[]`, variable-length arrays | `SemKind::Array` of the element |
| `_Atomic(int)` | `int` with `QUAL_ATOMIC`, as `Checker::lower_base` does |
| `nullptr_t` | `TypeTable::nullptr_type()` |
| `struct tm`, `union U`, `enum E` | the tag's type, see the next decision |
| `__int128`, `_Complex double`, `_BitInt(7)`, vector types | unknown |

Builtins come from a table of `CXTypeKind` to `BuiltinKind` pairs, and everything else from `if` tests. A `switch` over libclang's enums would trip `-Werror=switch-enum`.

### A named C tag is the same `TagInfo` Cove source names; an anonymous one gets its own

Cove source already lowers a C tag it cannot see, such as `struct tm`, to `TypeTable::c_tag(kind, name)` ([src/sema/check_type.cpp:115](src/sema/check_type.cpp#L115)). The reader uses that same tag for a named C tag, so the members it reads reach `struct tm` written in Cove. A tag with no name of its own gets a new tag from `TypeTable::anonymous_c_tag(kind)`. This includes a tag that only a typedef names. The reader keeps one `TagInfo` per libclang declaration, keyed by its USR (libclang's unique name for a declaration), so the same struct always maps to the same tag.

A tag has a name of its own when libclang spells its type as the keyword and the cursor's name.[^tag-name]

| Header declaration | Cursor name / type spelling | `TagInfo` |
|---|---|---|
| `struct tm { … };` | `tm` / `struct tm` | `c_tag(Struct, "tm")`, the same tag as Cove's `struct tm` |
| `typedef struct { int quot; int rem; } div_t;` | `div_t` / `div_t` | `anonymous_c_tag(Struct)`, shown as `struct <anonymous>` |
| `struct _IO_marker;` with no definition | `_IO_marker` / `struct _IO_marker` | `c_tag(Struct, "_IO_marker")`, members unknown |
| `union { int i; float f; };` inside a struct | (an anonymous member) | no tag: `i` and `f` join the enclosing struct's fields |

When the tag has a definition (`clang_getCursorDefinition` is not null), the reader fills `TagInfo::fields` and sets `fields_state` to `Built`. It does this before it returns the tag, but after registering it under its USR, so `struct Node { struct Node *next; }` finds itself instead of looping. C11 anonymous struct and union members are flattened into the enclosing fields, as `Checker::collect_fields` does for Cove structs ([src/sema/check_type.cpp:232](src/sema/check_type.cpp#L232)). `Checker::fields_of` returns a tag's fields once they are `Built`, whether or not the tag has a Cove definition.

C tags keep `def == nullptr`. So `compose` of a C struct ([src/sema/types.cpp:503](src/sema/types.cpp#L503)) and positional brace lists for C structs ([src/sema/check_compose.cpp:232](src/sema/check_compose.cpp#L232)) behave as today (phase 4).

### Unresolved names fall back to the headers' declarations, and a macro hides a declaration

The checker gives a name the type a header declares only when name resolution left it unbound: no Cove symbol and no local declaration. The name must also be unqualified, because C names are never qualified (spec 2.5). `Checker::name_type` looks the name up in `values`, and `Checker::lower_named` in `typedefs`. Anything else stays unknown, as today.

The reader leaves out of `values` every name that a header also defines as a macro. In C the macro wins, and spec 2.4 gives a macro's result no Cove type.[^macro-wins] `typedefs` keeps such names: the parser must still read them as types.

| Name | Cove declares | Header declares | Header macro | Type the checker gives |
|---|---|---|---|---|
| `remove` (`tests/run/std_libc`) | `int remove(int x)` | `int remove(const char *)` | — | `int (int)`, the Cove function |
| `printf` | — | `int printf(const char *, ...)` | — | `int (const char *, ...)` |
| `gmtime` | — | `struct tm *gmtime(const time_t *)` | — | `struct tm *(const long *)`, so `gmtime(&t).tm_year` auto-derefs |
| `isdigit` | — | `int isdigit(int)` | `#define isdigit(c) …` | unknown |
| `stdout` | — | `extern FILE *stdout;` | `#define stdout stdout` | unknown |
| `size_t` in a type | — | `typedef unsigned long size_t;` | — | `unsigned long` |
| `n` with a local `int n` in scope | local | `int n;` | — | the local's `int` |

### The parser's type oracle answers from the headers in both passes

`ModuleTypeOracle` takes the program's `CDeclarations`. For an unqualified name that is neither a Cove symbol nor a module binding, it now answers "is a type" when `typedefs` holds the name, where it used to consult the stopgap list. Pass 1 gets a `ModuleTypeOracle` too. It runs before declaration collection, so the module's scope is still empty and the oracle answers from the headers alone. That is what the stopgap list did in pass 1 ([src/parse/parser.cpp:271](src/parse/parser.cpp#L271)).[^pass1-oracle] `src/parse/c_type_names.{h,cpp}` is deleted.

| Source (with `import c "vec.h";`, which has `typedef struct Vec {…} Vec;`) | Before | After |
|---|---|---|
| `Vec *p = &v;` in a body | `Vec * p = &v` as an expression, then an error | declaration of `p` |
| `(Vec *)&v` | parse error at `)` | cast |
| `static_assert(sizeof(Vec *) == sizeof(void *));` at file scope (pass 1) | parse error at `)` | `sizeof` of a type |
| `va_arg(ap, Vec *)` (c-macro-calls) | `expected an expression, found ')'` | type argument |
| `size_t n;` with no `import c` anywhere | type (stopgap list) | still a declaration: `name name` forces a type ([src/parse/parser.cpp:301](src/parse/parser.cpp#L301)); the C compiler then reports the missing header |

### How this sharpens c-macro-calls

c-macro-calls reads a call argument as a type when `Parser::at_type_name_start` says so. That test now knows every typedef of the imported headers, so `va_arg(ap, my_t *)` parses for a typedef from an `import c` header. Its known-gap sentence about the stopgap list is rewritten in step 9. `ExprKind::TypeArg` and the string-macro rule do not change. The reader collects macro names in phase 1 but keeps them only to filter `values`. Phase 3 keeps the function-like ones, so that a type argument passed to a real function can be reported.

### Visibility stays unenforced in phase 1

All headers are parsed together and every module sees every header's names, as `cove_types.h` already gives every module every header. Enforcing spec 2.2/2.4 needs per-header attribution and an answer to question 1, so it is phase 2. The known-gaps text in `CLAUDE.md` keeps saying so.

### libclang is found through `llvm-config-18` and linked dynamically

The `Makefile` gets `LLVM_CONFIG ?= llvm-config-18`. The libclang headers are added with `-isystem $(LLVM_CONFIG) --includedir` in `INCS`, which the clang-tidy line also uses, so neither the warning flags nor clang-tidy look inside them.[^tidy-checked] Linking adds `-L<libdir> -lclang -Wl,-rpath,<libdir>` through `LDLIBS`, which the link line already names. The C API (`clang-c/Index.h`) is used, not the C++ API, because it is stable across LLVM versions and is a single shared library.

---

## Public API

`src/sema/c_headers.h` (new):

```cpp
#pragma once

#include <string>
#include <unordered_map>
#include <vector>

#include "sema/types.h"

namespace cove {

struct Program;

/**
 * What the frontend knows of the declarations in the program's `import c` headers (spec 2.4), read through libclang.
 * A name missing here has unknown type: a macro, a name from a header reached only through `#include`, or a C type
 * the frontend does not model.
 */
struct CDeclarations {
    /** Typedef names, with the types they denote. The parser reads these names as type names. */
    std::unordered_map<std::string, const SemType *> typedefs;

    /** Functions, variables and enumeration constants, with their types. A name a header also defines as a macro is left out. */
    std::unordered_map<std::string, const SemType *> values;
};

/**
 * Read the declarations of every header named by `import c` into `program.c_declarations`, parsing them once as one
 * C file, in the order `cove_types.h` includes them. Struct and union members go into the tags of `program.types`.
 * Does nothing if no module imports a header.
 *
 * @param cflags - the C compiler's flags, so libclang sees the same include directories and macros.
 * @returns false after reporting libclang's errors, such as a header that is not found.
 */
bool read_c_headers(Program &program, const std::vector<std::string> &cflags);

} // namespace cove
```

Changed signatures:

```cpp
// src/program.h, struct Program
/** Declarations read from the `import c` headers (spec 2.4); filled by read_c_headers before parsing. */
CDeclarations c_declarations;

/** The first `import c` of each header, across all modules, in first-seen order. */
std::vector<const Import *> c_headers() const;   // was std::vector<std::string>

// src/sema/types.h, class TypeTable
/** A new C tag with no name of its own, such as the struct of `typedef struct { … } div_t;`. */
TagInfo &anonymous_c_tag(TagKind kind);

// src/parse/parser.h
bool parse_module_declarations(Module &module, const TypeOracle &oracle);   // gains `oracle`

// src/sema/collect.h
ModuleTypeOracle(const Module &module, const CDeclarations &c_declarations);

// src/sema/check_internal.h
Checker(TypeTable &types, const ImplTable &impls, const CDeclarations &c_declarations);
const SemType *c_name_type(const std::unordered_map<std::string, const SemType *> &names, const NamePath &path);

// src/main.cpp (file-local)
bool generate_c(cove::Program &program, const std::vector<std::string> &cflags, const std::string &c_dir,
                std::vector<std::string> &c_files);
```

---

## Internal Structure

`src/sema/c_headers.cpp`, in an anonymous namespace:

```cpp
/** Name of the in-memory C file that includes every header; it exists only inside libclang. */
constexpr const char *HEADERS_FILE = "cove-c-headers.c";

/** C's builtin types as libclang names them after typedefs are resolved; any kind missing here is unknown. */
constexpr auto BUILTIN_KINDS = std::to_array<std::pair<CXTypeKind, BuiltinKind>>({
    {CXType_Void, BuiltinKind::Void}, {CXType_Bool, BuiltinKind::Bool}, {CXType_Char_S, BuiltinKind::Char},
    {CXType_Char_U, BuiltinKind::Char}, {CXType_SChar, BuiltinKind::SignedChar}, /* … UChar, Short, UShort, Int,
    UInt, Long, ULong, LongLong, ULongLong, Float, Double, LongDouble */
});

/** Copy a libclang string and free it. */
std::string take(CXString text);

/** Converts the declarations of one libclang translation unit into CDeclarations and C tags. */
class HeaderReader {
public:
    HeaderReader(TypeTable &types, CDeclarations &out);

    /** Record one top-level cursor: a typedef, function, variable, tag, enumeration (its constants) or macro. */
    void read_declaration(CXCursor cursor);

    /** Remove from `values` every name a header defines as a macro (spec 2.4). */
    void drop_macros();

private:
    const SemType *convert(CXType type);             // canonical type, its qualifiers, then the table above
    const SemType *convert_function(CXType type);
    TagInfo &tag_of(CXCursor declaration);
    void collect_fields(CXType record, std::vector<Field> &out);

    TypeTable &_types;
    CDeclarations &_out;
    std::unordered_map<std::string, TagInfo *> _tags;  // by USR
    std::vector<std::string> _macros;
};
```

`tag_of`, the step that keeps tag identity and stops recursion:

```cpp
TagInfo &HeaderReader::tag_of(CXCursor declaration) {
    std::string usr = take(clang_getCursorUSR(declaration));

    if (auto found = _tags.find(usr); found != _tags.end()) {
        return *found->second;
    }

    CXCursorKind cursor_kind = clang_getCursorKind(declaration);
    TagKind kind = cursor_kind == CXCursor_UnionDecl ? TagKind::Union
                   : cursor_kind == CXCursor_EnumDecl ? TagKind::Enum
                                                      : TagKind::Struct;
    std::string name = take(clang_getCursorSpelling(declaration));
    std::string spelled = take(clang_getTypeSpelling(clang_getCursorType(declaration)));
    TagInfo &tag = spelled == std::string(tag_keyword(kind)) + " " + name ? _types.c_tag(kind, name)
                                                                          : _types.anonymous_c_tag(kind);
    _tags[usr] = &tag;  // before the fields, so a struct that points to itself finds this tag

    CXCursor definition = clang_getCursorDefinition(declaration);

    if (kind != TagKind::Enum && !clang_Cursor_isNull(definition)) {
        collect_fields(clang_getCursorType(definition), tag.fields);
        tag.fields_state = FieldsState::Built;
    }

    return tag;
}
```

`collect_fields` visits the fields with `clang_Type_visitFields`. A field whose type's declaration is an anonymous record (`clang_Cursor_isAnonymousRecordDecl(clang_getTypeDeclaration(field type))`) is flattened by calling `collect_fields` on that type. Every other field becomes `Field{name, convert(type), false}`.

`read_declaration` dispatches on the cursor kind with `if`s:

- `CXCursor_TypedefDecl`: `typedefs[name] = convert(clang_getTypedefDeclUnderlyingType(cursor))`.
- `CXCursor_FunctionDecl`, `CXCursor_VarDecl`, `CXCursor_EnumConstantDecl`: `values[name] = convert(clang_getCursorType(cursor))`.
- `CXCursor_StructDecl`, `CXCursor_UnionDecl`: `tag_of(cursor)`, so a struct that nothing else names (such as `struct tm` before any function uses it) still gets its members.
- `CXCursor_EnumDecl`: `tag_of(cursor)`, then `clang_visitChildren` calls `read_declaration` on each constant.
- `CXCursor_MacroDefinition`: push the name onto `_macros`.

`read_c_headers`:

```cpp
bool read_c_headers(Program &program, const std::vector<std::string> &cflags) {
    std::vector<const Import *> imports = program.c_headers();

    if (imports.empty()) {
        return true;
    }

    std::string source = headers_source(imports);  // `#line N "file"` + `#include "h"` per import
    std::vector<const char *> args;                 // c_str() of each flag
    CXUnsavedFile file{HEADERS_FILE, source.data(), source.size()};
    CXIndex index = clang_createIndex(0, 0);
    CXTranslationUnit unit = nullptr;
    unsigned options = CXTranslationUnit_SkipFunctionBodies | CXTranslationUnit_DetailedPreprocessingRecord;
    CXErrorCode status = clang_parseTranslationUnit2(index, HEADERS_FILE, args.data(), static_cast<int>(args.size()),
                                                     &file, 1, options, &unit);
    // status != CXError_Success: error_general("libclang cannot read the C headers") and fail.
    // Otherwise report_header_errors(unit); if none, visit the top-level cursors with a HeaderReader, then drop_macros().
    // Dispose the unit (when not null) and the index on every path.
}
```

`clang_visitChildren` needs a plain function pointer: use a captureless lambda that casts `CXClientData` back to `HeaderReader *` and returns `CXChildVisit_Continue`.

The checker's fallback, used at the end of `name_type` (with `_c_declarations.values`) and `lower_named` (with `_c_declarations.typedefs`):

```cpp
/** The type a C header gives the unqualified name `path` in `names` (spec 2.4); unknown if it gives none. */
const SemType *Checker::c_name_type(const std::unordered_map<std::string, const SemType *> &names,
                                    const NamePath &path) {
    auto found = path.is_qualified() ? names.end() : names.find(path.segments[0].name);

    return found != names.end() ? found->second : _types.unknown();
}
```

---

## Ordered Implementation Steps

1. **Check the base.** c-macro-calls must be merged into `main` first. Check: `grep -c 'TypeArg' src/parse/ast.h` prints at least `1`. Check that `llvm-config-18 --includedir` prints a directory holding `clang-c/Index.h`. Run `make` and `make test`; both pass.

2. **`Makefile`: find and link libclang.** After the `PREFIX` line add:

   ```make
   # libclang reads the headers that `import c` names (CLAUDE.md, architecture step 6). Set LLVM_CONFIG for another version.
   LLVM_CONFIG   ?= llvm-config-18
   LLVM_LIBDIR   := $(shell $(LLVM_CONFIG) --libdir)
   ```

   Change `INCS := -I$(SRCDIR)` to `INCS := -I$(SRCDIR) -isystem $(shell $(LLVM_CONFIG) --includedir)`, and add `LDLIBS := -L$(LLVM_LIBDIR) -lclang -Wl,-rpath,$(LLVM_LIBDIR)` after `LDFLAGS`. Check: `make clean && make` succeeds, and `ldd build/debug_checked/cove | grep libclang` shows nothing yet (no code calls it, and `--as-needed` may drop it; either is fine).

3. **`src/sema/types.h`, `src/sema/types.cpp`: anonymous C tags.**
   - Declare `TagInfo &anonymous_c_tag(TagKind kind);` after `c_tag` ([src/sema/types.h:86](src/sema/types.h#L86)), with the doc comment from `## Public API`. Define it after `TypeTable::c_tag` ([src/sema/types.cpp:358](src/sema/types.cpp#L358)) as `return make_tag(kind, "", nullptr);`.
   - Change the `c_tag` doc comment to: `A tag no Cove module declares, shared by kind and name; its members are those its header defines, else unknown.`
   - Change the comment on `TagInfo::def` ([src/sema/types.h:45](src/sema/types.h#L45)) to: `the Cove definition with a body; null for C tags and when the members are unknown`.

4. **`src/sema/c_headers.h`, `src/program.h`, `src/modules/module_graph.cpp`, `src/backend/emit_c.cpp`: the declarations' home.**
   - Create `src/sema/c_headers.h` exactly as in `## Public API`.
   - In `src/program.h`, add `#include "sema/c_headers.h"` with the other `sema/` includes. Add the member `CDeclarations c_declarations;` after `ImplTable impls;`, with its doc comment. Change `c_headers()` ([src/program.h:59](src/program.h#L59)) to return `std::vector<const Import *>`, with the new doc comment.
   - In `Program::c_headers` ([src/modules/module_graph.cpp:308](src/modules/module_graph.cpp#L308)), collect `&import` and compare by `header`: `std::ranges::none_of(headers, [&](const Import *seen) { return seen->header == import.header; })`.
   - In `emit_types_header` ([src/backend/emit_c.cpp:341](src/backend/emit_c.cpp#L341)), loop over `const Import *import` and write `import->header`.
   - Check: `make` succeeds and `make test` passes unchanged.

5. **`src/sema/c_headers.cpp`: the reader.** Write it as in `## Internal Structure`. `headers_source` writes `#line <import->loc.line> "<import->loc.file->path>"\n#include "<import->header>"\n` per import. `report_header_errors` loops over `clang_getNumDiagnostics`. For each diagnostic with `clang_getDiagnosticSeverity >= CXDiagnostic_Error` whose presumed file name (`clang_getPresumedLocation`) is not empty, it calls `error_general(file + ":" + line + ":" + column + ": " + take(clang_getDiagnosticSpelling(d)))`. It disposes each diagnostic and returns true if none was reported. Every function gets a doc comment. Check: `make` succeeds, clang-tidy included.

6. **Parser and oracle: type names from the headers; delete the stopgap list.**
   - `src/parse/parser.h`: `parse_module_declarations(Module &module, const TypeOracle &oracle)`. In its doc comment, replace "At this point only the module's own earlier declarations are known, so" with "At this point only the module's own earlier declarations and, through `oracle`, the C headers' typedef names are known, so", and add `@param oracle - type-name knowledge; before collection it knows only the C headers.`
   - `src/parse/parser.cpp`: in `parse_module_declarations` ([src/parse/parser.cpp:51](src/parse/parser.cpp#L51)), construct `Parser parser(module, &oracle);`. Line 271 becomes `return _oracle != nullptr && _oracle->names_type("", name);`. Remove `#include "parse/c_type_names.h"` (line 4).
   - `src/sema/collect.h`: the constructor `ModuleTypeOracle(const Module &module, const CDeclarations &c_declarations)`, with a member `const CDeclarations &_c_declarations;`. Its class comment gains: `Before declaration collection (pass 1) the module's scope is empty, so it answers from the C headers alone.`
   - `src/sema/collect.cpp`: in `ModuleTypeOracle::names_type` ([src/sema/collect.cpp:459](src/sema/collect.cpp#L459)), replace `is_known_c_type_name(name)` with `_c_declarations.typedefs.contains(name_text)`. Remove `#include "parse/c_type_names.h"` (line 5).
   - Delete `src/parse/c_type_names.cpp` and `src/parse/c_type_names.h`.
   - `src/main.cpp`: `generate_c` gains `const std::vector<std::string> &cflags` (signature in `## Public API`). Its doc comment gets `@param cflags - the C compiler's flags, which libclang uses to read the C headers.` It starts with `if (!cove::read_c_headers(program, cflags)) { return false; }`. Both parse loops construct `cove::ModuleTypeOracle oracle(*module, program.c_declarations);` and pass it. In `build` ([src/main.cpp:248](src/main.cpp#L248)), move the `make_cc_command` line before `generate_c` and pass `cmd.cflags`. In `build_project` ([src/main.cpp:293](src/main.cpp#L293)), move the `profile` and `cmd` lines before `generate_c` and pass `cmd.cflags`. Add `#include "sema/c_headers.h"`.
   - Check: `grep -rn 'c_type_names\|is_known_c_type_name' src` prints nothing; `make` succeeds; `make test` passes.

7. **Checker: C types for unresolved names, and C struct members.**
   - `src/sema/check_internal.h`: the constructor gains `const CDeclarations &c_declarations` ([src/sema/check_internal.h:115](src/sema/check_internal.h#L115)). Add the member `const CDeclarations &_c_declarations;` after `_impls` (line 217), with the comment `/** Types of the names from the C headers (spec 2.4), for names resolution left unbound. */`. Declare `c_name_type` after `lower_named` (line 170).
   - `src/sema/check.cpp`: the constructor ([src/sema/check.cpp:9](src/sema/check.cpp#L9)) stores it, and its doc comment adds "and types names from C headers with `c_declarations`". `check_types` ([src/sema/check.cpp:279](src/sema/check.cpp#L279)) passes `program.c_declarations`.
   - `src/sema/check_expr.cpp`: `name_type`'s final `return _types.unknown();` ([src/sema/check_expr.cpp:148](src/sema/check_expr.cpp#L148)) becomes `return c_name_type(_c_declarations.values, path);`. Its doc comment becomes `The type of a name from its resolved binding, else from the C headers (spec 2.4); unknown for anything else.`
   - `src/sema/check_type.cpp`: `lower_named`'s final `return _types.unknown();` ([src/sema/check_type.cpp:98](src/sema/check_type.cpp#L98)) becomes `return c_name_type(_c_declarations.typedefs, path);`. Its doc comment becomes `… unknown if it names nothing the frontend can see, Cove or C header.` Define `c_name_type` after `lower_named`, as in `## Internal Structure`.
   - `src/sema/check_type.cpp`: in `fields_of` ([src/sema/check_type.cpp:165](src/sema/check_type.cpp#L165)), first add `if (tag.fields_state == FieldsState::Built) { return &tag.fields; }`, with a blank line after it. Change the doc comment to `The named members of a tag: read from its C header, or built from its Cove definition on first use; null when they are unknown or being built.`
   - Check: `make` succeeds; `make test` passes except `diagnostics/expression_types`.

8. **Tests.**
   - Create `tests/run/c_headers/vec.h`, `main.cove` and `expected.txt` exactly as in `## Expected Behaviour`.
   - Create `tests/errors/c_header_missing/main.cove` holding `import c "missing.h";`, a blank line and `int main() { return 0; }`. Create its `expect` holding `main.cove:1:10: 'missing.h' file not found`.
   - `tests/diagnostics/expression_types/main.cove`: line 18 `    FILE *file = stdout;` becomes `    const char *format = "x";`. Line 37 becomes `    printf(format).x;        // int, from printf's declaration in stdio.h`. Line 38 becomes `    stdout.x;                // a macro: unknown type, no diagnostic`. Append `main.cove:37:20: error: '.x' needs a struct or union, but the operand has type 'int' (spec 4.1)` to its `expected.txt`.
   - `tests/run/unknown_types/main.cove`: line 1 becomes `// Names from C macros have no Cove type (spec 2.4), so '.' on them is plain C; names from headers are typed.` Line 13 becomes `    // div_t is a C struct whose members cove reads from stdlib.h; on a macro's result '.' is emitted as written.`
   - Check: `make test` passes.

9. **Docs.**
   - `CLAUDE.md`, Building: after "`make` builds `build/debug_checked/cove` (clang++ C++20, clang-tidy as an error gate, ASan/UBSan)", add "and links libclang 18, found through `llvm-config-18` (`LLVM_CONFIG=…` picks another)".
   - `CLAUDE.md`, architecture item 6 ([CLAUDE.md:22](CLAUDE.md#L22)) becomes: "6. **C headers** (`src/sema/c_headers.cpp`): after the import pre-pass, `read_c_headers` parses every header named by `import c` once, as one in-memory C file of `#include`s in `cove_types.h` order, through libclang with the C compiler's flags, into `Program::c_declarations`. Its typedef names are type names for the parser's `ModuleTypeOracle`, in both passes. The checker gives a name that resolution left unbound the type a header declares for it (`Checker::c_name_type`), unless a header also defines it as a macro. Struct and union members fill `TagInfo::fields` of the tag `TypeTable::c_tag` shares with Cove source, or of an `anonymous_c_tag`. A libclang error with a location stops the build, reported at the `import c` line for a missing header. The generated C still `#include`s each header. `import c "h" link "a";` also names libraries to link (spec 2.4)."
   - `CLAUDE.md`, known gaps:
     - Replace "C header visibility (spec 2.2, 2.4) is not enforced, because every header goes into `cove_types.h`;" with "C header visibility (spec 2.2, 2.4) is not enforced: every header goes into `cove_types.h`, and the frontend reads all of them as one C file;".
     - Replace "The frontend cannot see the types of names from C headers or macros, so their type is unknown:" with "The frontend cannot see the types of macros, of names from headers reached only through `#include`, or of C types it does not model (`_Complex`, `__int128`, `_BitInt`), so their type is unknown:".
     - Replace ", and calls to C functions are never must-use." with ", and calls to C functions are never must-use, even when the header marks them `[[nodiscard]]` (spec 6.1)."
     - In the sentence c-macro-calls added, replace "a C typedef missing from `src/parse/c_type_names.cpp`" with "a C typedef from a header reached only through `#include`".
     - Replace "(a C struct's members are invisible until headers are read)" with "(a C struct's members are read from its header, but `compose` still needs a Cove struct)".
     - Replace "such as a `size_t` member" with "such as a member whose type is a macro".
   - `README.md`: after the code block of `make` commands, add "Building needs clang++ and clang-tidy, and libclang 18 with its headers (Debian and Ubuntu: `libclang-18-dev`). `make LLVM_CONFIG=llvm-config-NN` uses another LLVM version."
   - `docs/build.md`: at the end of the paragraph on the standard library ([docs/build.md:39](docs/build.md#L39)), add "`cove` reads the headers named by `import c` through libclang, with the same flags it gives the C compiler, so a header that is missing or does not parse is reported by `cove` itself."
   - `NOTES.md`, "What is left" item 1: change its title to "**C headers through libclang**: phase 1 done ([c-header-import.md](plans/c-header-import.md))". Delete the sub-bullets "names from C have unknown types…" and "the stopgap list of C type names…". Change "the initializer checker loses its place after a member of a C type such as `size_t`" to "the initializer checker loses its place inside a brace list for a C struct".
   - Check: `grep -rn 'c_type_names' CLAUDE.md NOTES.md docs README.md` prints nothing.

10. **Run everything.** `make` with clang-tidy clean, `make test`, `make PROFILE=release`. Then `git diff --stat main -- src`: the added lines are at most about 350, and `grep -vc '^\s*\(//\|\*\|/\*\*\|$\)' src/sema/c_headers.cpp` is at most about 170.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `Makefile` |
| Create | `src/sema/c_headers.h` |
| Create | `src/sema/c_headers.cpp` |
| Modify | `src/sema/types.h` |
| Modify | `src/sema/types.cpp` |
| Modify | `src/program.h` |
| Modify | `src/modules/module_graph.cpp` |
| Modify | `src/backend/emit_c.cpp` |
| Modify | `src/parse/parser.h` |
| Modify | `src/parse/parser.cpp` |
| Delete | `src/parse/c_type_names.h` |
| Delete | `src/parse/c_type_names.cpp` |
| Modify | `src/sema/collect.h` |
| Modify | `src/sema/collect.cpp` |
| Modify | `src/sema/check_internal.h` |
| Modify | `src/sema/check.cpp` |
| Modify | `src/sema/check_expr.cpp` |
| Modify | `src/sema/check_type.cpp` |
| Modify | `src/main.cpp` |
| Create | `tests/run/c_headers/vec.h` |
| Create | `tests/run/c_headers/main.cove` |
| Create | `tests/run/c_headers/expected.txt` |
| Create | `tests/errors/c_header_missing/main.cove` |
| Create | `tests/errors/c_header_missing/expect` |
| Modify | `tests/diagnostics/expression_types/main.cove` |
| Modify | `tests/diagnostics/expression_types/expected.txt` |
| Modify | `tests/run/unknown_types/main.cove` |
| Modify | `CLAUDE.md` |
| Modify | `README.md` |
| Modify | `docs/build.md` |
| Modify | `NOTES.md` |

---

## Expected Behaviour

The lowering, for `p`, `pp` and `epoch` declared as in the test below:

| Cove | Generated C | Before this plan |
|---|---|---|
| `p.x = 3;` | `p->x = 3;` | parse error at `Vec *p` |
| `p.tag` (a member of `Vec`'s anonymous union) | `p->tag` | as above |
| `pp.y` | `(*pp)->y` | as above |
| `vec_first(p).x` | `vec_first(p)->x` | `vec_first(p).x`, a C compiler error |
| `gmtime(&epoch).tm_year` | `gmtime(&epoch)->tm_year` | `gmtime(&epoch).tm_year`, a C compiler error |

`tests/run/c_headers/vec.h` (part of the run test, unit-testable through `make test`):

```c
// A C header for the c_headers test: a typedef name cove knows only from here, and a struct with an anonymous member.
#ifndef VEC_H
#define VEC_H

typedef struct Vec {
    int x;
    int y;
    union {
        int tag;
        unsigned bits;
    };
} Vec;

static inline Vec *vec_first(Vec *list) {
    return list;
}

#endif
```

`tests/run/c_headers/main.cove`:

```
// Declarations from C headers (spec 2.4): their typedef names parse as types, and their types reach the checker, so
// '.' auto-derefs through C pointers (spec 4.1).
import c "stdio.h";
import c "time.h";
import c "vec.h";

// Pass 1 knows the headers' typedef names too: `(Vec *)` is a type name here, not an expression.
static_assert(sizeof(Vec *) == sizeof(void *));

int main() {
    Vec v = { 1, 2, { 7 } };
    Vec *p = (Vec *)&v;
    Vec **pp = &p;
    p.x = 3;
    printf("%d %d %d\n", p.x, p.y, p.tag);  // 3 2 7: tag is a member of an anonymous union
    printf("%d\n", pp.y);                    // 2: through two pointer levels

    // A C function's result type is known, so '.' on the pointer it returns auto-derefs.
    printf("%d\n", vec_first(p).x);          // 3
    time_t epoch = 0;
    printf("%d\n", gmtime(&epoch).tm_year);  // 70

    return 0;
}
```

`tests/run/c_headers/expected.txt`:

```
3 2 7
2
3
70
```

Other cases (the first two are tests from step 8; the rest are checked by hand with `build/debug_checked/cove emit` on scratch files in a directory holding `vec.h`):

| Program | Result |
|---|---|
| `import c "missing.h";` on line 1 | `cove: error: <path>/main.cove:1:10: 'missing.h' file not found`; nothing is parsed |
| `printf(format).x;` (expression_types, line 37) | `main.cove:37:20: error: '.x' needs a struct or union, but the operand has type 'int' (spec 4.1)` |
| `stdout.x;` | no diagnostic: `stdout` is a macro |
| `isdigit('1').x;` | no diagnostic: `isdigit` is also a macro |
| `Vec *q = nullptr; q.nope;` | `error: 'struct Vec' has no member named 'nope'` |
| `div(7, 2).nope;` with `import c "stdlib.h";` | `error: 'struct <anonymous>' has no member named 'nope'` |
| `struct tm when = { .tm_yeer = 1 };` | `error: 'struct tm' has no member named 'tm_yeer'` (was a C compiler error) |
| a `vec.h` with `struct S { int x }` | `cove: error: ./vec.h:<line>:<col>: expected ';' at end of declaration list` |
| `--cflag -fanalyzer` with `--cc gcc` | builds; cove ignores libclang's complaint about the flag |
| a program with no `import c` | libclang is never called |
| every existing test except `expression_types` | passes unchanged |

---

## Verification

- `make` builds with clang-tidy clean. `make PROFILE=release` builds.
- `make test` passes, including `run/c_headers` and `errors/c_header_missing`.
- `build/debug_checked/cove emit tests/run/c_headers/main.cove -d <scratch dir>` writes a `main.c` containing `gmtime(&epoch)->tm_year`, `(*pp)->y` and `vec_first(p)->x`.
- `grep -rn 'c_type_names\|is_known_c_type_name' src` prints nothing. `grep -rln 'clang-c/Index.h' src` prints only `src/sema/c_headers.cpp`.
- `time build/release/cove emit tests/run/std_libc/main.cove -d <scratch dir>` is at most about 50 ms longer than on `main`.
- The hand checks in `## Expected Behaviour`.
- The budget check in step 10.

---

## Documentation Impact

- `docs/spec.md`: no change. Spec 2.4 already says `import c` reads the header through Clang. The parts phase 1 leaves out (visibility, constant macros, `[[nodiscard]]`) stay listed as known gaps in `CLAUDE.md`.
- `docs/tour.md`: no change. Section 1 already says `import c` reads declarations through Clang, and its examples do not depend on unknown C types.
- `CLAUDE.md`, `README.md`, `docs/build.md`, `NOTES.md`: step 9.

---

## Potential Challenges

- **`-Werror=switch-enum`**: libclang's enums have about a hundred values each, so dispatch on them with `if`s and the `BUILTIN_KINDS` table, never a `switch`.
- **`-Werror=conversion`**: `clang_getNumArgTypes` returns `int` while `clang_getArgType` takes `unsigned`, and `CXUnsavedFile::Length` is `unsigned long`. Cast explicitly.
- **libclang's builtin headers** (`stddef.h`, `stdarg.h`) are found next to the library. This was checked with `/lib/x86_64-linux-gnu/libclang-18.so.18`. If another installation cannot find them, the first missing-header error says so.
- **gcc-only flags with `-Werror`**: libclang's own driver prints `error: unknown warning option …` to stderr even though the diagnostic has no location and cove ignores it. Users who build with gcc-only warning flags see one stray line. Filtering flags is a non-goal.
- **Header errors now stop the build in cove.** A header that gcc accepts and clang rejects used to build with gcc and now fails. glibc, GTK, Python and OpenSSL headers parse cleanly; this is noted, not handled.
- **Pass 1 relies on the empty scope.** `ModuleTypeOracle` answers only from the headers in pass 1 because collection has not run yet. Its class comment says so, so that a later change to the order sees the dependency.
- **A path containing `"` or `\`** would break the generated `#line` directive. Such paths are not escaped (see `## Non-Goals`).
- **ASan and libclang**: libclang is not instrumented and parses on a thread of its own. A probe built with `-fsanitize=address,undefined` ran cleanly, with no leak reports.

---

## Critical Files

- [src/backend/emit_c.cpp:334](src/backend/emit_c.cpp#L334) — `emit_types_header`, the precedent: every header in one place, in `c_headers()` order.
- [src/sema/collect.cpp:450](src/sema/collect.cpp#L450) — `ModuleTypeOracle::names_type`.
- [src/parse/parser.cpp:249](src/parse/parser.cpp#L249) — `path_names_type`, where the parser asks the oracle.
- [src/sema/check_type.cpp:73](src/sema/check_type.cpp#L73) — `lower_named`, `lower_tag` and `fields_of`; [src/sema/check_type.cpp:232](src/sema/check_type.cpp#L232) — `collect_fields`, whose flattening the reader copies.
- [src/sema/check_expr.cpp:116](src/sema/check_expr.cpp#L116) — `name_type`.
- [src/sema/types.h:42](src/sema/types.h#L42) — `TagInfo` and `TypeTable`.
- [src/main.cpp:225](src/main.cpp#L225) — `generate_c`, `build` and `build_project`.
- `/usr/lib/llvm-18/include/clang-c/Index.h` — the libclang C API.
- `/home/jika/cpp/covelang/plans/c-macro-calls.md` — the plan this one builds on.

---

## Non-Goals

- **Visibility per spec 2.2/2.4**: phase 2.
- **Must-use for `[[nodiscard]]` C functions** (spec 6.1): phase 2.
- **Constant macros and function-like macro knowledge**: phase 3. Macro names are only used to leave names out of `values`.
- **`compose`, impls and brace-list tracking for C structs**: phase 4. C tags keep `def == nullptr`.
- **Caching parsed headers**: phase 5, only if measured to matter.
- **`#include` written in a `.cove` file**: not read (question 4). Its names stay unknown, as all C names were before.
- **C types Cove does not model**: `_Complex`, `__int128`, `_Float128`, `_BitInt`, vector types are unknown.
- **Tags and enumeration constants declared inside a struct in a header**: C puts them at file scope. The reader reads only top-level cursors, so such constants stay unknown. Such tags still get their members when a field's type names them.
- **Typedef names in diagnostics**: an anonymous C struct shows as `struct <anonymous>`, not `div_t`.
- **Escaping `#line` paths** that contain `"` or `\`.
- **Reporting names nothing declares**: question 6.
- **Module-name clashes with C names** (an import binding `time` blocks `time()`), and a `from x import y as z` syntax: deferred by the user.

---

## Notes

[^timing]: Measured with a probe program against `/lib/x86_64-linux-gnu/libclang-18.so.18`, with `-std=c2x`, `SkipFunctionBodies` and `DetailedPreprocessingRecord`. The 14 headers of `std::libc` parse in 12–13 ms once the library is loaded (46 ms on the first, cold run). They yield 659 functions, 119 typedefs, 18 structs and 1707 macro definitions. Visiting the top-level cursors takes 0.3 ms. `<gtk/gtk.h>` takes about 0.3 s, `<Python.h>` 0.09 s and `<openssl/ssl.h>` 0.07 s, including process start.

[^one-unit]: One translation unit for the whole program is what the generated C already does: `cove_types.h` includes every header for every module, so the C compiler sees the same declarations in the same order. One unit per header would parse shared headers such as `stddef.h` again for each. It would also give C's include order a meaning it does not have in `cove_types.h`. Per-header attribution, which visibility needs, can come from each declaration's file location in phase 2. `DetailedPreprocessingRecord` is what makes macro definitions visible as cursors; it cost nothing measurable.

[^all-flags]: Passing only `-I`, `-D`, `-U`, `-include` and `-std=` was considered and rejected. It needs a flag parser that knows which flags take a separate argument, and it would drop flags that change declarations, such as `-m32` (the size of `long`) or `--target`. Passing everything and ignoring diagnostics without a location costs two lines.

[^tag-name]: libclang has no direct test for "this tag has a name of its own". `clang_Cursor_isAnonymous` returns false for `typedef struct { … } div_t;`, and its cursor name is `div_t`. The type spelling tells them apart. A probe printed `struct Named`, `enum Color` and `struct tm` for named tags, and `Anon`, `Num` and `div_t` for typedef-named anonymous ones. Truly anonymous tags print as `struct (unnamed at …)`, which never equals `struct ` plus their cursor name. The USR keys came out unique for every anonymous tag a probe tried, such as `c:@SA@Anon` and `c:x.c@S@x.c@106`. Anonymous members never get a tag, because they are flattened.

[^macro-wins]: glibc defines `isdigit`, `tolower` and friends as both functions and macros, and `stdin`, `stdout`, `stderr` as macros that expand to the variables. `<tgmath.h>` makes `sqrt` a type-generic macro whose result is `float` for a `float` argument, while the declared function returns `double`. Typing such a name by its declaration would give the checker the wrong type in exactly the cases where it differs, so a macro name stays unknown, as spec 2.4 says for a macro's result. Typedef names are kept, because a macro with a typedef's name is rare and the parser needs the name.

[^pass1-oracle]: A separate C-only oracle for pass 1 was considered. It would be a second class answering the same question, while `ModuleTypeOracle` already gives the pass-1 answer when the scope is empty: `find_unqualified` finds nothing, no module is bound, and the C typedef test decides. Qualified names (`m::T`) are false in pass 1 both before and after this change.

[^tidy-checked]: Checked with a scratch file that includes `clang-c/Index.h`: clang-tidy 18 with `--warnings-as-errors='*'`, and clang++ with the Makefile's error flags (`-Wundef`, `-Werror=conversion`, `-Werror=switch-enum` and the rest), both pass when the include directory is given with `-isystem`.

---

## Implementation Notes

- **Size.** `src/` gains 439 lines, 274 of them code (budget about 350 and 220), and loses 100, 64 of them code (the stopgap list and the lines changed in place). `src/sema/c_headers.cpp` has 202 lines by step 10's grep, against about 170. The reader came out longer than the sketch: `convert` is split into the qualifier step and `convert_unqualified`, and `headers_source`, `report_header_errors` and the `clang_visitChildren` callback are functions of their own, each with its doc comment. The other files add 72 code lines, mostly lines changed in place.
- **Null oracle checks dropped.** Step 6 kept `_oracle != nullptr &&` in `Parser::path_names_type`. Both parser passes now get an oracle, so the check is dead: both uses were dropped, and the comments that said pass 1 has no oracle (`parser.cpp`, `parser_internal.h`, `parser.h`) were updated.
- **`diagnostics/compose_fields` changed.** The plan expected every existing test except `expression_types` to pass unchanged. `compose FILE` is still rejected, but `FILE` is now `struct _IO_FILE`, which reached the message "has no definition the compiler can see", false for a C struct whose definition cove reads. The message is now `'struct _IO_FILE' is not defined in Cove, and compose needs a struct defined in Cove` (`composed_type_problem`, one line), and the test's two lines for `Fwd` and `FILE` were updated.
- **`run/unknown_types` line numbers.** Step 8's "line 13" is the comment on line 12 (`// Values of unknown type: …`). That comment was replaced, and line 13 (`div_t d = div(7, 2);`) kept.
- **Header syntax error example.** `struct S { int x }` in a header is only a warning in clang's C mode (gcc agrees), so it does not stop the build. The hand check used `struct S { int x; } int;`, which prints `cove: error: ./vec.h:2:20: expected ';' after struct`.
- **Commits.** The `Makefile` change is its own tooling commit before the code commit, and the `CLAUDE.md` edits a tooling commit apart from the documentation commit. The `NOTES.md` link points at `plans/implemented/c-header-import.md`, where the plan ends up.
- **Macro members (audit).** The plan hid only top-level names that a header also defines as macros. POSIX also reaches struct members through macros (`#define sa_handler __sigaction_handler.sa_handler`, `st_mtime`), so with C struct members known, `sa.sa_handler` became a false "no member" error. The reader now keeps the macro names in `CDeclarations::macros`. `Checker::lookup_unpromoted` makes a missing member of a C tag Incomplete when a header defines it as a macro, so it is emitted as written, as before this plan.
- **Where quoted headers are found (audit).** The plan named the in-memory file `cove-c-headers.c`, relative to the current directory, so libclang searched there first for `#include "h"`, while the C compiler searches beside `cove_types.h`. A header of the same name in the directory cove ran from was read instead. `read_c_headers` takes `c_dir` as a third parameter and puts the in-memory file there.
- **Tests beyond the plan (audit).** The plan left these as hand checks, and the harness covers them:
  - `diagnostics/c_header_members`: member and designator errors on C structs, a typedef-named anonymous struct, a member that is a macro, and, through its `flags` file, a libclang diagnostic with no location.
  - `errors/c_header_syntax`: a header that does not parse.
  - `project/test_c_headers.sh`: the header lookup above.
- **Header warnings (audit).** The plan ignored warnings in headers, but flags that make them errors (`-Werror`, `-pedantic-errors`) made libclang report them as located errors, which stopped the build although the generated C compiled. Examples were an unused `static` function under `-Wall -Werror`, and an in-memory file left without a declaration when every header only defines macros (`limits.h`) under `-pedantic-errors`. `read_c_headers` appends `-w` to the flags, so libclang reports only real errors and the C compiler gives the warnings. `run/c_header_macros_only` and the `flags` of `diagnostics/c_header_members` cover it.
