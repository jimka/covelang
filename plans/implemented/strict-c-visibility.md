# Strict C Header Visibility — Implementation Plan

## Overview

Today an `import c` header makes visible everything it declares in C's meaning, including what the headers it includes declare (`stdio.h` brings `size_t`), minus names starting with `__` (spec 2.4). This plan adds **strict visibility**: a header makes visible only its own declarations and those of its *private files*, the internal sub-headers a C library splits a public header into (glibc's `bits/types/FILE.h`). Strict visibility is the default for the modules found in the source root, in a project and for a single file. `c_visibility = "transitive"` under `[build]` in `cove.project`, or `--c-visibility transitive` on the command line (which wins), switches those modules back to today's rule, which this plan calls **transitive visibility**. Modules from `COVE_PATH` and the system directory, `std::libc` among them, always use transitive visibility.

The rule lives in the header reader, [src/sema/c_headers.cpp](src/sema/c_headers.cpp), which already decides for each file of a libclang parse which `import c` line it belongs to ([visit_inclusion, line 119](src/sema/c_headers.cpp#L119)). Strict mode replaces that decision with a walk over the parse's `#include` directives. The setting flows from the driver ([src/main.cpp](src/main.cpp), [src/project/project.cpp](src/project/project.cpp)) through `Program`, and the module loader ([src/modules/module_graph.cpp](src/modules/module_graph.cpp)) records which modules come from the source root. The generated C does not change.

**Budget: `src/` grows by at most 75 lines of code and 125 lines in total** (insertions minus deletions; the total counts comments and blank lines). About 45 code lines are in `c_headers.cpp`, 10 in `main.cpp`, 5 in the project reader, and 5 in `program.h` and the module loader. Tests and docs are extra: one diagnostics test, one project test, two one-line additions to existing project tests, and one added import in `tests/run/c_macros`. A prototype of this plan, built in a scratch copy of the repository, came to about 58 code lines and 74 lines without doc comments, and passed all 183 existing tests with strict visibility as the default.

---

## Architecture Decisions

### Decisions made by the user (2026-11-14)

1. **Strict is the default.** `[build] c_visibility` defaults to `"strict"`; `"transitive"` opts back into C's meaning. Single-file builds follow the same default, and `--c-visibility transitive` overrides it. This reverses phase 1's decision ("a header makes visible what it declares in C's meaning") for the modules of the source root.
2. **Scope: the modules of the source root only.** Modules from `COVE_PATH` and the system directory always use transitive visibility, so `import std::libc;` still gives `size_t` and every other name `std::libc`'s headers bring.
3. **The private-file rule** below, with glibc's `errno.h` gap recorded as a known gap.
4. **Names:** the key `c_visibility`, the values `"strict"` and `"transitive"`, the option `--c-visibility`.

### A strict header owns its own file and the private files it reaches through private files only

With strict visibility, an `import c` line makes visible the declarations of its header's file and of every file that header includes through a chain of private files. A **private file** is one of:

- a file in a directory named `bits` (glibc's and musl's internal headers);
- a file whose name starts with `_` (clang's `__stddef_size_t.h`, macOS's `_stdio.h`);
- a file whose path ends with the header's name as imported, such as `/usr/include/stdint.h` for `import c "stdint.h"`, which clang's wrapper `stdint.h` reaches with `#include_next`.

A chain stops at the first file that is not private, even if private files lie beyond it.[^rule-survey]

| File, as `outer.h` reaches it | Private? | Strict: part of `outer.h`? |
|---|---|---|
| `outer.h` | the header itself | yes |
| `bits/outer_part.h`, included by `outer.h` | `bits` directory | yes |
| `_outer_detail.h`, included by `outer.h` | leading `_` | yes |
| `deep.h`, included by `_outer_detail.h` | no | no: the chain stops at it |
| `inner.h`, included by `outer.h` | no | no |

With glibc, `import c "stdio.h";` in a strict module makes visible `FILE`, `fpos_t`, `EOF`, `BUFSIZ`, `SEEK_SET`, `stdin`, `stdout`, `stderr`, `_IOFBF` and every function `stdio.h` declares (`printf`, `fopen`, `fread`, …), but not `size_t` or `NULL`, which glibc's `stdio.h` takes from `stddef.h`.

### Every `#include` counts, so the result does not depend on read order

The strict rule walks a graph built from every `#include` directive of the parse (libclang's `CXCursor_InclusionDirective` cursors), including a directive whose file an include guard skips. Each file belongs to every header line that reaches it, not only to the line that first brought it in.[^graph]

| Module's own lines, in order | Transitive (first `#include` wins) | Strict |
|---|---|---|
| `import c "outer.h"; import c "inner.h";` | `inner.h`'s names belong to the `outer.h` line; both lines are own, so the module sees them | `inner.h`'s names belong to the `inner.h` line, which reaches `inner.h` through its guarded `#include` |
| `import mid;` (`mid` has `import c "outer.h";`), `import c "inner.h";` | `inner.h`'s names belong to the context's `outer.h` line: not exported | they belong to the `inner.h` line too: exported |
| `std::libc`'s `inttypes.h` before `stdint.h` | `int32_t` belongs to the `inttypes.h` line | `int32_t` belongs to the `stdint.h` line, through clang's wrapper and glibc's `bits/stdint-intn.h` |

This also means a strict module exports a name that a private sub-header shared with its context declares, which the transitive rule gives to the context. CLAUDE.md's known gap on shared guarded sub-headers therefore applies only to transitive visibility.

### The rule is a second way to fill `HeaderReader::_lines_of`

The precedent is the current attribution in `HeaderReader::parse` ([src/sema/c_headers.cpp:398](src/sema/c_headers.cpp#L398)): `visit_inclusion` maps each file of the parse to the header line that first brought it, and `read_declaration` puts each declaration into that line's `CDeclarations`. This plan keeps that shape. `_header_of` (file to one line) becomes `_lines_of` (file to a list of lines). Transitive mode fills it from `clang_getInclusions` as today, with one line per file. Strict mode fills it from the directive graph, with every line that reaches the file. `read_declaration` records a declaration into each listed line. `read_exports` merges the own lines exactly as today. The directive visitor is a captureless callback with a client-data pointer, like `visit_attribute` ([line 99](src/sema/c_headers.cpp#L99)).

A strict parse and a transitive parse of the same headers differ, so the cache key of `_parsed` starts with `"\n"` for a strict parse.[^key-prefix]

### The setting is per project, with a command-line override

`[build] c_visibility` in `cove.project` takes `"strict"` (the default) or `"transitive"`. `--c-visibility strict|transitive` overrides it, and is the only way to set it for a single file, which has no `cove.project` and so is strict unless the option says otherwise. This copies how `--cc` overrides `[build] cc` ([src/main.cpp:198](src/main.cpp#L198)). Profiles cannot set it, so a program compiles the same way in debug and release.[^flag-place]

| `cove.project` `[build] c_visibility` | Command line | Mode |
|---|---|---|
| not set | none | strict |
| `"transitive"` | none | transitive |
| `"transitive"` | `--c-visibility strict` | strict |
| not set | `--c-visibility transitive` | transitive |
| (single file: not read) | none | strict |
| (single file: not read) | `--c-visibility transitive` | transitive |

The driver sets `Program::strict_c_visibility` to true unless the chosen value is `"transitive"`.

### Strict visibility applies only to the modules of the source root

A module found in `COVE_PATH` or the system directory reads its headers transitively, whatever the setting. `Module::in_source_root` records where the loader found a module; `read_exports` uses strict mode when `Program::strict_c_visibility && module.in_source_root`.[^source-root]

### What an importer sees follows the exporting module's mode

Who sees a module's header names does not change (spec 2.2: the module and its direct importers). What changes is which names a header line brings, and that is decided by the module that holds the line. An importer sees exactly the exporting module's exports, whatever its own mode.

| Exporting module | Its `import c` lines | A direct importer (strict or not) sees |
|---|---|---|
| `std::libc` (system directory: transitive) | `stdio.h`, `stddef.h`, `stdint.h`, … | everything those headers bring, as today: `size_t`, `FILE`, `int32_t`, `printf` |
| `zwrap` from `COVE_PATH` (transitive) | `mylib.h`, which includes `<stdio.h>` | `mylib.h`'s names and everything `stdio.h` brings: `printf`, `FILE`, `size_t` |
| `outer` in the source root (strict) | `outer.h`, which includes `inner.h` and `bits/outer_part.h` | `outer.h`'s and `bits/outer_part.h`'s names, not `inner.h`'s; `outer::inner_make` is an error |
| `app` in the source root (strict) | `stdio.h` | `FILE`, `EOF`, `printf`, not `size_t`; an importer that wants `size_t` imports `stddef.h` or `std::libc` |

A strict module that imports `std::libc` sees `size_t` through it, unqualified and as `libc::size_t`, as today.

### Names the escape hatch lists stay visible

A separate plan adds a list of names to `import c` (`import c "h" { __foo };`) that makes listed names visible despite the `__` filter. Listed names stay visible in strict mode: strict visibility narrows only the names a header brings without being listed. Whichever plan is implemented second checks the list in `HeaderReader::read_declaration` before the `_lines_of` lookup, so a listed name reaches its line even from a file the line does not reach through private files.

---

## Public API

`src/program.h`:

```cpp
// struct Module, after `CDeclarations c_exported;`
/** Found in the source root, not in COVE_PATH or the system directory (spec 2.6): strict C visibility applies to it. */
bool in_source_root = false;

// struct Program, after `std::unordered_set<std::string> c_macros;`
/** Read the `import c` headers of the source root's modules with strict visibility (spec 2.4): the default, set by the driver. */
bool strict_c_visibility = false;
```

`src/project/project.h`, `struct Project`, after `std::string cc;` (the struct's comment becomes "`cc` and `c_visibility` are empty when not set; …"):

```cpp
std::string c_visibility;
```

`src/main.cpp`, `struct Options`, after `std::vector<std::string> cflags;`:

```cpp
std::string c_visibility;
```

Changed private signatures in `src/sema/c_headers.cpp` and `src/modules/module_graph.cpp`:

```cpp
bool HeaderReader::parse(const std::vector<const Import *> &imports, bool strict, std::vector<CDeclarations> &out);
Module *ModuleLoader::add_module(const std::vector<std::string> &segments, const fs::path &file, bool in_source_root);
```

`read_c_headers` keeps its signature; its comment in `src/sema/c_headers.h` gains one sentence (step 5).

---

## Internal Structure

All in `src/sema/c_headers.cpp`, in the anonymous namespace. Dispatch on libclang enums with `if`s, as the file does (`-Werror=switch-enum`).

The graph and the private-file test:

```cpp
/** Each file of a parse: the files its `#include` directives name, also those an include guard skips. */
using IncludeGraph = std::unordered_map<CXFile, std::vector<CXFile>>;

/** `clang_visitChildren`'s callback: add each `#include` directive to the IncludeGraph in `includes`. */
CXChildVisitResult visit_include_directive(CXCursor cursor, CXCursor /*parent*/, CXClientData includes) {
    if (clang_getCursorKind(cursor) == CXCursor_InclusionDirective) {
        CXFile includer = nullptr;
        clang_getFileLocation(clang_getCursorLocation(cursor), &includer, nullptr, nullptr, nullptr);
        (*static_cast<IncludeGraph *>(includes))[includer].push_back(clang_getIncludedFile(cursor));
    }

    return CXChildVisit_Continue;
}

/**
 * True for a file that strict visibility counts as part of the header `header` that reaches it (spec 2.4): one in a
 * `bits` directory or with a name starting with `_`, as C libraries name their internal headers, or one with the
 * header's own name, which a wrapper header such as clang's `stdint.h` reaches with `#include_next`.
 */
bool is_private(CXFile file, const std::string &header) {
    std::string path = "/" + take(clang_getFileName(file));  // the leading `/` lets a relative `bits/x.h` match

    return path.find("/bits/") != std::string::npos || path[path.rfind('/') + 1] == '_' ||
           path.ends_with("/" + header);
}
```

`clang_getFileLocation` gives the real file and line, ignoring the `#line` directives of the in-memory file, as `visit_inclusion` relies on. `CXFile` handles are stable map keys within one parse: the same file has the same handle from a directive, a declaration's location and `clang_getFile` (checked with a libclang 18 probe).

The strict attribution, a new private member of `HeaderReader`:

```cpp
/**
 * Give each file of `unit` the lines of `imports` whose header reaches it through private files only (strict
 * visibility, spec 2.4). Every `#include` counts, also one a guard skips, so the order of the lines does not matter.
 */
void HeaderReader::attribute_files_strictly(CXTranslationUnit unit, const std::vector<const Import *> &imports) {
    IncludeGraph includes;
    clang_visitChildren(clang_getTranslationUnitCursor(unit), visit_include_directive, &includes);

    // The in-memory file includes one header per line of `imports`, in order.
    std::vector<CXFile> headers = includes[clang_getFile(unit, _path.c_str())];

    for (size_t line = 0; line < headers.size(); ++line) {
        std::vector<CXFile> pending{headers[line]};

        while (!pending.empty()) {
            CXFile file = pending.back();
            pending.pop_back();
            std::vector<size_t> &lines = _lines_of[file];

            // Lines are walked in order, so a file this line already reached has it last.
            if (!lines.empty() && lines.back() == line) {
                continue;
            }

            lines.push_back(line);

            for (CXFile included : includes[file]) {
                if (is_private(included, imports[line]->header)) {
                    pending.push_back(included);
                }
            }
        }
    }
}
```

`headers` is a copy, not a reference, because the loop inserts into `includes`.

The member `_header_of` becomes:

```cpp
std::unordered_map<CXFile, std::vector<size_t>> _lines_of;  // each file of the unit: the header lines it belongs to
```

`visit_inclusion` stores `std::vector<size_t>{line / LINES_PER_HEADER - 1}` with `try_emplace`, so transitive mode keeps one line per file, the first.

`read_declaration` splits the recording of a name into a new private member, `record`, so it can run once per line:

```cpp
/** Add the typedef, function, variable, enumeration constant or macro `cursor` declares as `name` to `out`. */
void HeaderReader::record(CXCursor cursor, CXCursorKind kind, const std::string &name, CDeclarations &out) {
    if (kind == CXCursor_TypedefDecl) {
        out.typedefs[name] = CName{convert(clang_getTypedefDeclUnderlyingType(cursor))};
    } else if (kind == CXCursor_FunctionDecl || kind == CXCursor_VarDecl || kind == CXCursor_EnumConstantDecl) {
        out.values[name] = CName{convert(clang_getCursorType(cursor)),
                                 kind == CXCursor_FunctionDecl && is_must_use(cursor)};
    } else if (kind == CXCursor_MacroDefinition) {
        out.macros.insert(name);
    }
}

void HeaderReader::read_declaration(CXCursor cursor) {
    CXCursorKind kind = clang_getCursorKind(cursor);
    std::string name = take(clang_getCursorSpelling(cursor));
    CXFile file = nullptr;
    clang_getExpansionLocation(clang_getCursorLocation(cursor), &file, nullptr, nullptr, nullptr);
    auto lines = _lines_of.find(file);

    if (kind == CXCursor_StructDecl || kind == CXCursor_UnionDecl) {
        tag_of(cursor);  // keep today's comment
    } else if (kind == CXCursor_EnumDecl) {
        tag_of(cursor);
        clang_visitChildren(cursor, visit_declaration, this);
    } else if (lines == _lines_of.end() && kind == CXCursor_MacroDefinition) {
        // A built-in or command-line macro, or under strict visibility one in a file no header line reaches: every
        // module's C sees it.
        _program.c_macros.insert(name);
    } else if (lines != _lines_of.end() && !name.starts_with("__")) {
        // keep today's comment on names reserved for the implementation (C23 7.1.3)
        for (size_t line : lines->second) {
            record(cursor, kind, name, (*_out)[line]);
        }
    }
}
```

`parse` takes `bool strict` and fills `_lines_of` one way or the other:

```cpp
if (ok) {
    _out = &out;
    _lines_of.clear();

    if (strict) {
        attribute_files_strictly(unit, imports);
    } else {
        clang_getInclusions(unit, visit_inclusion, &_lines_of);
    }

    clang_visitChildren(clang_getTranslationUnitCursor(unit), visit_declaration, this);
}
```

`read_exports` decides the mode and keys the cache by it:

```cpp
// Strict visibility applies to the source root's modules only, so a library reads its headers the same way in
// every program (spec 2.4).
bool strict = _program.strict_c_visibility && module.in_source_root;

// No header name is empty, so a key starting with an empty line is a strict parse's.
std::string key = strict ? "\n" : "";
std::vector<const Import *> imports = file_headers(_program, module, key);
auto [entry, is_new] = _parsed.try_emplace(key, imports.size());

if (is_new && !parse(imports, strict, entry->second)) {
    return false;
}
```

The rest of `read_exports` and all of `read_c_headers` are unchanged.

---

## Ordered Implementation Steps

1. **Check the base.** `make` and `make test` pass on `main`.

2. **Data model and loader: `src/program.h`, `src/modules/module_graph.cpp`.**
   - Add `Module::in_source_root` and `Program::strict_c_visibility` with the comments in `## Public API`.
   - `ModuleLoader::add_module` ([src/modules/module_graph.cpp:102](src/modules/module_graph.cpp#L102)) takes `bool in_source_root` and sets `module->in_source_root`. `load` passes `true` for the entry ([line 53](src/modules/module_graph.cpp#L53)); `find_or_add` passes `i == 0` ([line 211](src/modules/module_graph.cpp#L211)), since `_dirs[0]` is the source root.
   - Check: `make` builds.

3. **Project key: `src/project/project.{h,cpp}`.**
   - Add `Project::c_visibility` and update the struct's comment (`## Public API`).
   - In `apply_key` ([src/project/project.cpp:128](src/project/project.cpp#L128)), add `{"build.c_visibility", &project.c_visibility}` to `strings`. After `*strings[path] = value.items[0];`, return `"'c_visibility' must be \"strict\" or \"transitive\""` when `path == "build.c_visibility"` and the value is neither.
   - Check: `make` builds.

4. **Command line: `src/main.cpp`.**
   - Add `Options::c_visibility`. Add `arg == "--c-visibility"` to `takes_value` ([line 129](src/main.cpp#L129)).
   - In `take_option_value`, before the final `else` (cflags), add a branch for `--c-visibility`: a value other than `strict` or `transitive` reports `'--c-visibility' needs 'strict' or 'transitive', not '<value>'` and returns false, like `-j`; otherwise store it.
   - Add to `USAGE`, after `--cflag`: `  --c-visibility V  what a source module's C header makes visible: strict (default) or transitive (spec 2.4)`.
   - In `run_program` ([line 345](src/main.cpp#L345)), after `cove::Program program;`, set the mode; the command line wins over the project:

     ```cpp
     const std::string &visibility =
         !opts.c_visibility.empty() || project == nullptr ? opts.c_visibility : project->c_visibility;
     program.strict_c_visibility = visibility != "transitive";
     ```
   - Check: `build/debug_checked/cove emit tests/run/std_libc/main.cove -d <scratch dir> --c-visibility loose` exits 2 with the message and the usage.

5. **The rule: `src/sema/c_headers.{h,cpp}`.**
   - Rename `_header_of` to `_lines_of` with the new type and comment; update `visit_inclusion` to store a one-element vector (`## Internal Structure`).
   - Add `IncludeGraph`, `visit_include_directive` and `is_private` after `visit_inclusion`.
   - Add the private members `record` and `attribute_files_strictly` to `HeaderReader`; rewrite `read_declaration`; give `parse` its `bool strict` parameter; change `read_exports` as shown.
   - Update `HeaderReader`'s class comment: a declaration belongs to the header lines `_lines_of` gives its file, with transitive visibility the line whose `#include` first brought the file in, and with strict visibility every line whose header reaches it through private files.
   - `c_headers.h`, `read_c_headers`' comment: add "With `program.strict_c_visibility`, a source-root module's headers make visible only their own declarations and those of their private files (spec 2.4)."
   - Check: `grep -n '_header_of' src/sema/c_headers.cpp` prints nothing; `make` builds clang-tidy clean; `make test` passes: the prototype passed all 183 existing tests with strict visibility as the default, and with `--c-visibility transitive` the output is today's.

6. **Tests** (see `## Expected Behaviour` for the cases):
   - `tests/diagnostics/c_header_strict/` (no `flags` file: strict is the default): the headers `outer.h`, `inner.h`, `deep.h`, `_outer_detail.h`, `bits/outer_part.h`, the modules `mid.cove` and `main.cove`, and `expected.txt`.
   - `tests/project/test_c_visibility.sh`.
   - `tests/project/test_project_file.sh`: add `bad build 'c_visibility = "loose"' "'c_visibility' must be \"strict\" or \"transitive\""` after the `cflags = "-Wall"` line, and `c_visibility = "transitive"` to the `[build]` section of the every-key block.
   - `tests/project/test_options.sh`: after the `--release` case, `fails "'--c-visibility' needs 'strict' or 'transitive', not 'loose'" "$COVE" build --c-visibility loose` and `[ "$status" -eq 2 ]`.
   - `tests/run/c_macros/main.cove`: add `import c "stdint.h";` after `import c "inttypes.h";`, so `int64_t` keeps its Cove type (`## Expected Behaviour`, Existing tests).
   - Check: `make test` passes.

7. **Docs** (`## Documentation Impact`): `docs/spec.md` 2.2 and 2.4, `docs/build.md`, `docs/tour.md`, `CLAUDE.md`, `NOTES.md`. Check: `grep -n 'c_visibility' docs/build.md docs/spec.md docs/tour.md CLAUDE.md NOTES.md` shows each file; `grep -n 'stdio.h. brings .size_t' docs/spec.md CLAUDE.md` matches only text that says it of transitive visibility.

8. **Budget and final check.** `git diff --numstat main -- src` sums to at most 125 added minus deleted lines; at most 75 of them are code (not blank, not comment). `make`, `make PROFILE=release` and `make test` pass. Commit the code and its tests as one functionality (the setting does nothing without the rule), and the docs separately.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/program.h` |
| Modify | `src/modules/module_graph.cpp` |
| Modify | `src/project/project.h` |
| Modify | `src/project/project.cpp` |
| Modify | `src/main.cpp` |
| Modify | `src/sema/c_headers.h` |
| Modify | `src/sema/c_headers.cpp` |
| Create | `tests/diagnostics/c_header_strict/outer.h` |
| Create | `tests/diagnostics/c_header_strict/inner.h` |
| Create | `tests/diagnostics/c_header_strict/deep.h` |
| Create | `tests/diagnostics/c_header_strict/_outer_detail.h` |
| Create | `tests/diagnostics/c_header_strict/bits/outer_part.h` |
| Create | `tests/diagnostics/c_header_strict/mid.cove` |
| Create | `tests/diagnostics/c_header_strict/main.cove` |
| Create | `tests/diagnostics/c_header_strict/expected.txt` |
| Create | `tests/project/test_c_visibility.sh` |
| Modify | `tests/project/test_project_file.sh` |
| Modify | `tests/project/test_options.sh` |
| Modify | `tests/run/c_macros/main.cove` |
| Modify | `docs/spec.md` |
| Modify | `docs/build.md` |
| Modify | `docs/tour.md` |
| Modify | `CLAUDE.md` |
| Modify | `NOTES.md` |

---

## Expected Behaviour

The tests use `.nope` to show whether Cove knows a name's type: on a visible C function returning `int` it is a Cove error, on an invisible one (unknown type) it passes to C with no diagnostic, as in `tests/diagnostics/c_header_visibility`.

### `tests/diagnostics/c_header_strict` (default options: strict)

Headers, each with an include guard (`#ifndef …` or `#pragma once`) and a one-line comment saying what it is for:

| File | Declares | Includes |
|---|---|---|
| `outer.h` | `int outer_value(void);` | `"inner.h"`, `"bits/outer_part.h"`, `"_outer_detail.h"` |
| `inner.h` | `int inner_value(void);` | |
| `bits/outer_part.h` | `int part_value(void);` | |
| `_outer_detail.h` | `int detail_value(void);` | `"deep.h"` |
| `deep.h` | `int deep_value(void);` | |

`mid.cove`:

```
// Imports outer.h: with strict visibility it makes visible outer.h and its private files only (spec 2.4).
import c "outer.h";

void in_mid() {
    outer_value().nope;     // outer.h's own
    part_value().nope;      // a private file: bits directory
    detail_value().nope;    // a private file: leading _
    inner_value().nope;     // inner.h is not private: no Cove type, no diagnostic
    deep_value().nope;      // reached through a private file, but deep.h is not private: no diagnostic
}
```

`main.cove`:

```
// Imports inner.h itself, which mid's outer.h included first: its names are visible here all the same (spec 2.4).
import mid;
import c "inner.h";
import c "stdio.h";
import c "stdint.h";

int main() {
    inner_value().nope;     // its own line reaches inner.h through a guarded #include
    outer_value().nope;     // mid exports outer.h's names
    fopen("x", "r").nope;   // stdio.h's own
    size_t n = 0;
    n.nope;                 // size_t comes from stddef.h, which is not private: no diagnostic
    int32_t i = 0;
    i.nope;                 // glibc's bits/stdint-intn.h, through clang's stdint.h wrapper of the same name
    return 0;
}
```

`expected.txt` (main is checked first, as in `c_header_same_header`; confirm the columns, which point at `nope`):

```
main.cove:8:19: error: '.nope' needs a struct or union, but the operand has type 'int' (spec 4.1)
main.cove:9:19: error: '.nope' needs a struct or union, but the operand has type 'int' (spec 4.1)
main.cove:10:21: error: 'struct _IO_FILE' has no member named 'nope'
main.cove:14:7: error: '.nope' needs a struct or union, but the operand has type 'int' (spec 4.1)
mid.cove:5:19: error: '.nope' needs a struct or union, but the operand has type 'int' (spec 4.1)
mid.cove:6:18: error: '.nope' needs a struct or union, but the operand has type 'int' (spec 4.1)
mid.cove:7:20: error: '.nope' needs a struct or union, but the operand has type 'int' (spec 4.1)
```

The `stdio.h` and `stdint.h` lines are the only part that depends on glibc and clang's resource headers; they pin the `#include_next` rule, which a local header cannot show without extra `-I` flags.

### `tests/project/test_c_visibility.sh`

Run in the fixture, with `source "$(dirname "$0")/lib.sh"` first, and in this order:

1. Write `source/outer.h` (`#include "inner.h"` and `#include "bits/part.h"`), `source/inner.h` (`struct Inner { int x; };` and `struct Inner *inner_make(void);`), `source/bits/part.h` (`struct Inner *part_make(void);`), `source/outer.cove` (`import c "outer.h";`) and `source/main.cove` (`import outer;` and `int main() { inner_make().nope; return 0; }`).
2. Default, strict: `"$COVE" emit` succeeds: `outer.h` does not make `inner.h`'s names visible, so `inner_make` has no Cove type.
3. `fails "'struct Inner' has no member named 'nope'" "$COVE" emit --c-visibility transitive`: transitive visibility brings `inner.h`'s names, and `main` sees them through `outer`.
4. Append `[build]` and `c_visibility = "transitive"` to `cove.project`. `fails "'struct Inner' has no member named 'nope'" "$COVE" emit`; `"$COVE" emit --c-visibility strict` succeeds: the command line wins.
5. `"$COVE" emit source/main.cove -d out` succeeds: a single file does not read `cove.project`, so it is strict. `fails "'struct Inner' has no member named 'nope'" "$COVE" emit source/main.cove -d out --c-visibility transitive`.
6. `printf '[project]\nname = "app"\n' >cove.project` (back to the default). `sed -i 's/inner_make()/part_make()/' source/main.cove`, then `fails "'struct Inner' has no member named 'nope'" "$COVE" emit`: `bits/part.h` is private, so part of `outer.h`.
7. Rewrite `source/main.cove` as `import outer;` and `int main() { outer::inner_make(); return 0; }`; `fails "module 'outer' has no declaration named 'inner_make'" "$COVE" emit`.
8. Restore step 1's `main.cove`, `mv source/outer.cove source/outer.h source/inner.h source/bits path/`, `export COVE_PATH=path`, then `fails "'struct Inner' has no member named 'nope'" "$COVE" emit`: a module from `COVE_PATH` is transitive in a strict project, and its importer sees what its header brings.

### Settings errors

| Input | Result |
|---|---|
| `[build]` `c_visibility = "loose"` | `cove: error: cove.project:4: 'c_visibility' must be "strict" or "transitive"`, exit 1 |
| `[build]` `c_visibility = ["strict"]` | `'c_visibility' must be a string, like "text"` (existing message) |
| `cove build --c-visibility loose` | `'--c-visibility' needs 'strict' or 'transitive', not 'loose'`, usage, exit 2 |
| `cove build --c-visibility` | `option '--c-visibility' needs a value` (existing message), exit 2 |

### Existing tests

Every existing test was checked against a prototype of this plan, built in a scratch copy: all 183 pass with strict visibility as the default. Every test module is in its test's source root, so all of them become strict. For all 173 `run`, `diagnostics` and `errors` tests, `cove emit` gives byte-identical generated C and diagnostics in both modes. Strict visibility loses 375 visible names across 43 modules, almost all `size_t`, `NULL` and guard macros (`_FEATURES_H`) that no test uses. Only two modules use a lost name in code:

| Test | Lost name | Where it came from | Change |
|---|---|---|---|
| `tests/run/c_macros/main.cove` | `int64_t` (line 100, `int64_t big = 9000000000;`) | `inttypes.h`, which includes `stdint.h` | add `import c "stdint.h";` after `import c "inttypes.h";`, so `big` keeps its Cove type (it parses either way, as `name name` is always a declaration, but with unknown type) |
| `tests/run/unknown_types/main.cove` | `NULL` (lines 24, 26) | `stdio.h`, `stdlib.h`, from `stddef.h` | none: the test is about `NULL` being a macro of unknown type, which it is in both modes |

No test pins transitive visibility itself: the `c_header_*` tests use names their headers declare themselves, or tags, which are program-wide. `tests/run/tour` (the tour's programs) uses no lost name. The project tests' fixture modules use no C header except `test_c_headers.sh`'s `cfg.h`, which declares its own struct. The new project test covers transitive visibility.

---

## Verification

- `make` builds with clang-tidy clean; `make PROFILE=release` builds.
- `make test` passes, including `diagnostics/c_header_strict`, `project/test_c_visibility`, and the edited `project/test_project_file` and `project/test_options`.
- `grep -n '_header_of' src/sema/c_headers.cpp` prints nothing.
- Manual: a scratch file holding `import c "stdio.h";` and `int main() { size_t n = 0; n.nope; fopen("x", "r").nope; return 0; }`, run through `build/debug_checked/cove emit <file> -d <scratch dir>`, reports only the `fopen` line; with `--c-visibility transitive` it reports both lines (the `n.nope` one with type `'unsigned long'`).
- `time build/release/cove emit tests/run/c_macros/main.cove -d <scratch dir>` takes about as long as with `--c-visibility transitive` (one extra visit over the parse; the prototype measured 0.01–0.02 s for both).
- The budget check in step 8.

---

## Documentation Impact

- **`docs/spec.md` 2.2**, third bullet: replace "The exception is C headers: a module's `import c` headers are also visible in the modules that import it directly, but no further (2.4)." with "The exception is C headers: the names a module's `import c` headers make visible, which depend on where the module was found (2.4), are also visible in the modules that import it directly, but no further."
- **`docs/spec.md` 2.4**, first bullet: delete the sentence "A module's headers make visible their own declarations, even when a module it imports imports the same header, and those of the headers they include (`stdio.h` brings `size_t`), except what a header of a module it imports already included." Add a new bullet after the first one:

  > What a header makes visible depends on where its module was found (2.6). In a module of the source root, a header makes visible its own declarations and those of its private files: the files it includes through private files only. A private file is in a directory named `bits`, has a name that starts with `_`, or has the header's own name, as a wrapper header reaches the real one with `#include_next`. Every `#include` counts, also one an include guard skips, so a header makes visible its names even when a module it imports, or another of its module's headers, included it first. With glibc, `import c "stdio.h";` makes `FILE`, `EOF`, `stdout` and `printf` visible, but not `size_t` or `NULL`, which `stdio.h` takes from `stddef.h`; `import c "stddef.h";` or `import std::libc;` provides them. In a module found in `COVE_PATH` or the system directory, a header also makes visible what the headers it includes declare (`stdio.h` brings `size_t`), except what a header of a module it imports already included: this is C's meaning, so a library reads its headers the same way in every program, and `import std::libc;` gives every name of the C standard library headers it imports. The modules of the source root get C's meaning too with `c_visibility = "transitive"` in `cove.project`, or `--c-visibility transitive` (docs/build.md).

  Section 8 is not touched.
- **`docs/build.md`**: in the `cove.project` example under `[build]`, add `c_visibility = "transitive"    # what a C header makes visible (spec 2.4); default "strict"`. In the keys table, add `| [build] | c_visibility (applies to the modules in source/) | "strict" or "transitive" | "strict" |`. In the options table, after `--cflag`, add `| --c-visibility V | strict (the default) or transitive, overriding the project's c_visibility; for a single file, the only way to set it (spec 2.4) |`. After the keys table, add: "`c_visibility` decides what an `import c` header in a module of `source/` makes visible: with `"strict"`, its own declarations and those of its internal sub-headers, but not what other public headers it includes declare (`stdio.h` does not bring `size_t`); with `"transitive"`, everything, as in C. Modules from `COVE_PATH` and the system directory always use `"transitive"`."
- **`docs/tour.md`**, the "Calling C from Cove" bullet (line 320): after its first sentence, add "In your own modules a header makes visible what it declares itself, not what the other headers it includes declare: `import c "stdio.h";` gives `printf` and `FILE` but not `size_t`, which comes with `import c "stddef.h";` or `import std::libc;` (`c_visibility = "transitive"` in `cove.project` gives C's meaning)." The tour's programs (`tests/run/tour`) need no change.
- **`CLAUDE.md`**:
  - Architecture item 6: replace "Each declaration belongs to the header whose `#include` line first brought in its file (`clang_getInclusions`);" with "In a module of the source root (`Module::in_source_root`), unless `[build] c_visibility` or `--c-visibility` is `transitive` (`Program::strict_c_visibility`), each file belongs to every header line whose header reaches it through private files (`is_private`: a `bits` directory, a leading `_`, the header's own name), counting every `#include` directive, guarded ones too (`attribute_files_strictly`, spec 2.4); otherwise, as in C, each declaration belongs to the header whose `#include` line first brought in its file (`clang_getInclusions`);".
  - Known gaps: begin the sentence on shared guarded sub-headers with "With transitive visibility (library modules, or `c_visibility = "transitive"`), a name that…", and add after it: "Strict visibility's private files are a naming convention: glibc's `errno.h` defines most `E…` constants in `linux/` and `asm-generic/` headers, which are not private, so a strict module's `m::ENOENT` does not resolve (a bare `ENOENT` still works as a macro)."
  - Decisions already made, the C header visibility bullet: append "In a module of the source root, a header makes visible only its own declarations and those of the private files it reaches through private files (a `bits` directory, a leading `_`, the header's own name), so `stdio.h` does not bring `size_t`; `[build] c_visibility = "transitive"` or `--c-visibility transitive` (the command line wins) restores C's meaning. Modules from `COVE_PATH` and the system directory always use C's meaning, so `std::libc` still exports everything its headers bring (user decision, 2026-11-14)."
- **`NOTES.md`**: in "Settled", append to the C header visibility bullet the same two sentences as CLAUDE.md's decision. In "What is left", item 1, add the `errno.h` gap as a sub-bullet.
- `lib/std/README.md`: no change; `std::libc` is a system module and keeps C's meaning.

---

## Potential Challenges

- **References into `IncludeGraph`**: `includes[file]` inserts while the loop runs; `attribute_files_strictly` copies the in-memory file's list, and takes no other reference across an insertion.
- **Cache key**: without the `"\n"` prefix, a strict module and a transitive module with the same list of headers would share one parse, and the second would get the first one's attribution. No test reaches that case (it needs a source-root module and an unrelated library module importing the same headers), so check the prefix in review.
- **Macros in files no line reaches** go to `Program::c_macros`, which is right: every header's macros apply in the generated C, and the struct-member rule (`sa_handler`) needs them.
- **A function a non-private sub-header also defines as a macro** stays visible under strict visibility, since only visible macros hide declarations. The transitive rule has the same case across modules; leave it.
- **`clang_getFile` on the in-memory file** returns its handle (checked with a libclang 18 probe); the in-memory file's directives come in source order, one per line of `imports`.
- **Flaky test**: `project/test_incremental` compares file times and has failed on timing before; rerun it once before suspecting this change.

---

## Critical Files

- [src/sema/c_headers.cpp:119](src/sema/c_headers.cpp#L119) — `visit_inclusion`, the transitive attribution and the precedent for the strict one; `read_declaration` (line 127), `read_exports` (line 368), `parse` (line 398).
- [src/sema/c_headers.cpp:99](src/sema/c_headers.cpp#L99) — `visit_attribute`, the shape of a captureless libclang callback.
- [src/main.cpp:85](src/main.cpp#L85) — `take_option_value`, and `make_cc_command` (line 194) for the command line winning over the project.
- [src/project/project.cpp:128](src/project/project.cpp#L128) — `apply_key`.
- [src/modules/module_graph.cpp:180](src/modules/module_graph.cpp#L180) — `find_or_add`, where the search directory index is known.
- [tests/diagnostics/c_header_visibility/](tests/diagnostics/c_header_visibility/) — the `.nope` technique for showing whether a C name is visible.
- [plans/implemented/c-header-visibility.md](plans/implemented/c-header-visibility.md) — `## Implementation Notes`, Visibility redesign: how context and own headers are read.

---

## Non-Goals

- **Updating existing tests to transitive**: none needs it (`## Expected Behaviour`, Existing tests); only `tests/run/c_macros` gains an import.
- **A setting per profile, per module or per `import c` line**: rejected for this version, so that the developer building the program decides and debug and release accept the same programs.
- **Strict visibility for library modules** (`COVE_PATH`, system directory): they always read their headers transitively.
- **Treating Linux kernel header directories (`linux/`, `asm/`, `asm-generic/`) as private**: glibc's `errno.h` constants are the visible cost; recorded as a known gap.
- **The escape hatch** (`import c "h" { __foo };`): planned separately; this plan only fixes how the two meet.
- **Per-module includes in the generated C**: `cove_types.h` still includes every header, so a name strict visibility hides still compiles in C.

---

## Addendum: Choosing the private-file rule

Counts are names other than macros / macros that each rule makes visible from one header, with names starting with `__` left out, from a libclang 18 probe on glibc 2.39 with `-std=c2x`. "Header only" counts the header's file alone; "bits or `_`" adds files in a `bits` directory or named with a leading `_`, when every file on the chain is one; "chosen" also counts files with the header's own name; "first step" decides by the header's direct `#include` alone; "C's meaning" is today's default.

| Header | Header only | bits or `_` | Chosen | First step | C's meaning |
|---|---|---|---|---|---|
| `stdio.h` | 49 / 16 | 61 / 26 | 61 / 26 | 61 / 29 | 62 / 31 |
| `time.h` | 14 / 2 | 18 / 10 | 18 / 10 | 18 / 10 | 19 / 15 |
| `stdint.h` | 0 / 0 | 0 / 0 | 28 / 102 | 28 / 105 | 28 / 105 |
| `sys/stat.h` | 6 / 21 | 7 / 29 | 7 / 29 | 7 / 29 | 7 / 32 |
| `inttypes.h` | 0 / 0 | 8 / 197 | 8 / 197 | 36 / 302 | 36 / 302 |
| `sys/socket.h` | 21 / 4 | 62 / 192 | 62 / 192 | 87 / 198 | 87 / 201 |
| `errno.h` | 0 / 2 | 0 / 4 | 0 / 104 | 0 / 139 | 0 / 142 |

- **Header only** loses `FILE` (glibc's `bits/types/FILE.h`), `struct tm` and `time_t` (`bits/types/`), and everything `stdint.h` declares.
- **bits or `_`** gives the expected answer for `stdio.h`, `time.h`, `sys/stat.h`, `stdlib.h` and `string.h`: each loses only `size_t`, `NULL`, `wchar_t` (from `stddef.h`) and guard macros such as `_FEATURES_H`. It fails on `stdint.h`, `limits.h` and `inttypes.h`, because clang's resource directory wraps them and reaches glibc's file of the same name with `#include_next`.
- **Chosen** fixes the wrappers. `inttypes.h` correctly loses `stdint.h`'s names, `sys/socket.h` loses `sys/types.h`'s (`pid_t`, `ssize_t`), and `pthread.h` loses `time.h`'s and `sched.h`'s. Its one weak spot is `errno.h`, whose `E…` constants of `asm-generic/errno-base.h` (`ENOENT`, `EDOM`, `ERANGE`) are not private; the 104 macros it keeps come from files that happen to be named `errno.h` (`linux/errno.h`, `asm-generic/errno.h`). Those constants are macros, which work unqualified either way.
- **First step** leaks: a wrapper's same-name file opens everything below it, so `inttypes.h` brings all of `stdint.h`, and `sys/socket.h` brings all of `sys/types.h` through `bits/socket.h`.
- **libclang's system-header flag** cannot tell `bits/types/FILE.h` from `stddef.h`: every file under `/usr/include` is a system header.
- **Include guards** (`clang_isFileMultipleIncludeGuarded`) do not help either: `bits/types/FILE.h` has a guard (`__FILE_defined`) like any public header.
- **"Headers no `import c` elsewhere names"** would make what `stdio.h` exposes in one module depend on unrelated modules' imports.

The naming convention also fits other C libraries: musl puts its shared types in `bits/alltypes.h`, and macOS in `sys/_types/_size_t.h` and similar files with a leading `_`.

---

## Notes

[^rule-survey]: Several definitions of "declared by the header itself" were measured on real glibc headers; the comparison is in `## Addendum: Choosing the private-file rule`. The header file alone loses `FILE` and `int32_t`. Private names alone fail on clang's wrapper headers. Deciding by the first step only leaks whole public headers. libclang's system-header and include-guard information does not separate internal from public headers. The chosen rule is the simplest that gives `stdio.h`, `time.h`, `stdint.h` and `sys/stat.h` their standard names and nothing from other public headers.

[^graph]: Using the inclusion stacks of `clang_getInclusions`, as transitive mode does, would see only each file's first inclusion. A header whose file another header included first would then make nothing visible: `std::libc` lists `inttypes.h` before `stdint.h`, glibc's `inttypes.h` includes `stdint.h` through clang's public wrapper, and the `stdint.h` line's own `#include` is skipped by the guard, so a strict reading would lose `int32_t` entirely. A probe confirmed that libclang reports a `CXCursor_InclusionDirective` with its included file for a directive a guard or `#pragma once` skips. Walking all directives costs one more `clang_visitChildren` over the parse, only in strict mode.

[^key-prefix]: `_parsed` caches one parse per distinct list of headers, keyed by the header names, each followed by a newline. A strict parse attributes files differently from a transitive one, and a source-root module and a library module can have the same list (both `import c "a.h";`, unrelated). The import scanner rejects an empty header name (`expect_plain_string` needs at least one character between the quotes), so a key that starts with `"\n"` cannot match a transitive key.

[^flag-place]: The user asked for a flag the developer can flip. A project setting is where a developer flips a setting once, and the command line is the only place for a single file, so both are needed, combined as `--cc` and `[build] cc` are. A profile setting would let debug and release accept different programs. A marker on `import c` or a per-module setting would be language syntax, which the user did not ask for, and would put the choice with each module's author rather than the developer building the program. The value is a string, not a boolean, because `cove.project`'s reader has only strings and lists, and naming both values keeps both expressible, whichever is the default.

[^source-root]: Applied program-wide, the strict default would break library modules: one that relies on a transitive name (`import c "stdio.h";` and then `size_t n;`) is valid Cove with transitive visibility, but would lose `size_t` in every program, with no way for its author to opt out, since the setting belongs to the program being built. Limiting strict visibility to the source root keeps every library building the same way in every program, keeps `std::libc` exporting everything its headers bring, and costs one `bool` set in the loader, which knows the search directory each module came from.

---

## Implementation Notes

- **Start point.** The branch starts at `feature/c-header-name-list` (2f8025c), on top of `feature/pkg-config` and `feature/incremental-staleness`. `src/project/project.cpp`, `src/main.cpp` and `tests/project/test_project_file.sh` had moved but kept the shapes the plan names (`apply_key`'s `strings` map, `take_option_value`, `takes_value`, the every-key block), so steps 2–4 and 6 applied as written. The baseline was 193 tests, not 183.
- **The name list replaces the plan's `__` filter in `read_declaration`.** The name-list branch made `read_declaration` record every name, `__` ones included, and `read_exports` end with `drop_unlisted(module, module.c_exported)`, which reports a listed name that the module's own headers do not bring and removes each unlisted `__` name. A parse is cached by its list of headers and shared by modules whose name lists differ, so the list cannot be checked inside `read_declaration`, as the plan's _Names the escape hatch lists stay visible_ proposed. Instead, a name starting with `__` keeps the transitive attribution in strict mode too: `_lines_of` (the plan's map, one line per file, from `clang_getInclusions`) is filled for every parse, a strict parse also fills `_private_lines_of` from the directive graph, and `read_declaration` picks `_private_lines_of` only for a strict parse (`_strict`) and a name not starting with `__`. So a listed name is found wherever any of the module's own headers brings it, private file or not, exactly as with transitive visibility, and `drop_unlisted` is unchanged. `tests/diagnostics/c_header_name_list` pins this under the strict default: `low.cove` lists `__lw_sub`, which comes from `lw_sub.h`, a file that is not private. By hand, `import c "inttypes.h" { __int32_t };` (from `bits/types.h`, reached through the public `stdint.h`) and `import c "stdio.h"; import c "sys/types.h" { __off_t };` both give typed names in a strict module. Spec 2.4's name-list bullet now says the listed name may come from any header the module's own headers include, "private or not", and CLAUDE.md says `__` names keep the first-line rule in any module.
- **Two maps instead of one.** Because of the previous note, the plan's single `_lines_of`, filled one way or the other, became `_lines_of` (always) and `_private_lines_of` (strict only), both of a new alias `FileLines`, plus the `bool _strict` member, and `parse` calls `clang_getInclusions` in both modes and `attribute_files_strictly` in strict mode. `read_declaration` drops the plan's separate `!name.starts_with("__")` test, since `drop_unlisted` does that filtering. The `_header_of` grep check still prints nothing.
- **Comments.** The cache-key comment and the strict-mode comment of `read_exports` are joined into one comment above `bool strict`; `attribute_files_strictly`'s note that `headers` is a copy went into the code comment above it.
- **Audit, round 1.** The cache-key prefix, which the plan left to review, is pinned at the end of `tests/project/test_c_visibility.sh`: a source-root `app` with the same single `import c "outer.h";` as the `COVE_PATH` `outer`, imported in both orders; without the prefix the first case fails. Spec 2.4's name-list bullet, which pointed "(above)" at a sentence this plan moved into the library half of the new visibility bullet, now spells out that the exception for what a module below already included holds in a module of the source root too. The `--c-visibility V` usage line no longer sits 2 columns right of the others: every option's description moved 2 columns. CLAUDE.md's known gaps now say that the shared-sub-header gap also applies to a listed `__` name in a strict module, and that the own-name rule makes any file ending in the imported name private (`openssl/config.h` for `import c "config.h"`). Two advisories are left. A listed `__` name from a header that a module below included first is reported missing in a strict module, as in a transitive one, although the header's other names are visible through the guarded `#include`; recording `__` names into the private lines as well would fix it in about 4 lines, which the exhausted budget does not allow. And `Program::strict_c_visibility` defaults to false and is a driver setting stored on `Program`, both as the plan's Public API sanctioned.

- **Audit, round 2** found nothing blocking. Two untested cases it named were added to `tests/diagnostics/c_header_strict`: `both.cove` has the plan's two own lines, `outer.h` then `inner.h`, and still sees `inner.h`'s names; and `deep.h` defines a member macro, `deep_alias`, used on `outer.h`'s `struct Deep` in `mid.cove`, which pins that a macro in a file no line reaches through private files goes to `Program::c_macros` (without that branch, `'struct Deep' has no member named 'deep_alias'`). `main.cove` imports `both`, so its expected lines moved down one. Left as advisories: the listed `__` name case of round 1, since fixed on `feature/c-header-name-list` at the user's request (`drop_unlisted` now finds a listed name anywhere in the module's C file), so it no longer applies; `_lines_of` holds one line per file and could have kept `_header_of`'s scalar type, but shares `FileLines` with `_private_lines_of` so `read_declaration` has one loop; `Program::strict_c_visibility`'s false default, sanctioned by the plan; and `apply_key` storing an invalid `c_visibility` before returning its error, the order the plan's step 3 gives, harmless since loading fails. `git diff --numstat 2f8025c -- src`: 162 insertions, 37 deletions (net +125, budget 125), of which 71 net lines are code (budget 75).
- **Checks.** `make` (clang-tidy clean), `make PROFILE=release` and `make test` (195 tests; 196 after the rebase onto the fixed `feature/c-header-name-list`) pass. For every `run`, `diagnostics` and `errors` test, `cove emit` gives identical generated C and diagnostics in both modes, except the new `c_header_strict`. The manual `stdio.h` check reports only the `fopen` line in strict mode and both lines with `--c-visibility transitive` (`'unsigned long'`); `--c-visibility loose` exits 2 with the message and the usage. `build/release/cove emit tests/run/c_macros/main.cove`, averaged over 20 runs, takes 21.1 ms in both modes. The `errno.h` gap was checked by hand: a strict module's `e::ENOENT` does not resolve, a bare `ENOENT` does.
