---
depends-on: [shared-sub-header-visibility]
---

# Guarded declaration visibility — Implementation Plan

## Overview

glibc declares `off_t`, `ssize_t` and some macros in several headers, each copy under a conditional of its own: `stdio.h`, `unistd.h`, `sys/types.h` and `fcntl.h` each hold `#ifndef __off_t_defined` / `typedef __off_t off_t;`, and `unistd.h` holds `#ifndef _STDIO_H` / `#define SEEK_SET 0`. When a module below has read `stdio.h`, a module's own `unistd.h` skips its copies. No `#include` links the two headers, so even after plan `shared-sub-header-visibility` the names belong to the lower module's `stdio.h` line only. The module then gets `'off_t' is not visible here; module 'lower' imports "stdio.h" but does not export it: …` in both visibility modes, although `unistd.h` read alone declares `off_t`. The same happens inside one module: with `import c "stdio.h"; import c "unistd.h"; export c "unistd.h";`, the export does not pass on `off_t`. This is the known gap that plan `shared-sub-header-visibility` writes into [.agents/ssot/c-headers.md](.agents/ssot/c-headers.md#known-gaps).

The fix reads, a second time, the header of every header line whose files test or use a macro that another header line's files define: alone, after the command line's lines only, once per header and run. Each name or tag that reading declares, which the module's C file declares through another line, joins that line's entry: its names, or with strict visibility its hidden names when no private file declares it. A header that does not compile alone gets libclang's error recorded on its line (`Context::unreadable`), and a name its module cannot see then warns that Cove cannot tell whether the header declares it. The change lives in `src/sema/c_headers.cpp` (`read_reliance`, `parse`, `read_exports`, the cache section, and new functions `read_alone`, `alone_unit`, `read_alone_keys`, `give_alone_names`), `src/sema/c_headers.h` (`Context::unreadable`, `own_import`) and `src/sema/names.cpp` (the warning). The cache keeps its format, with one new line kind.

**Budget: at most 185 added code lines in `src/`** (neither blank nor comment; lines holding only a brace count), **at least 30 removed, and at most 280 added lines in all.** `read_reliance` is rewritten to use the shared plan's `_reaching_lines_of` instead of its own walk, which removes about 30 code lines and adds about 35. A prototype on top of the shared plan's prototype came to 184 added and 34 removed code lines, 269 added lines in all (251 in `c_headers.cpp`, 5 in `c_headers.h`, 13 in `names.cpp`). It passed all 117 existing diagnostics tests, the shared plan's two new ones (with `off_t`'s warning gone from `c_header_shared_transitive`) and this plan's new one, and `test_c_visibility.sh`, `test_c_header_cache.sh`, `test_c_headers.sh`, `test_c_names.sh`, `test_c_probe.sh`, `test_index.sh`, `test_module_c_files.sh`, `test_unseen_c.sh`, `test_check.sh`, `test_extract.sh` and `test_query.sh`. A cold `cove check --tests` of `tests/std` took 0.37 s more CPU time (median of five paired rounds, +2.3%, 16.37 s against 16.00 s), a warm one the same 0.57 s, and the header cache grew by 13.8 KB of 36.6 MB; the `crelies` lines of the cold run's cache were the same as with the shared plan's prototype.[^timing]

---

## Decisions Made by the User

1. Plan `shared-sub-header-visibility` lands with this case accepted as a known gap for now; this plan is the follow-up the user chose (2026-12-07, that plan's option (c)): make the answer exact by reading a module's headers a second time without the headers read before them, so the names they declare alone are known.
2. Diagnostics are exact or say plainly that Cove cannot tell (CLAUDE.md, 2026-11-30); missing information is made available, with simple holistic code.
3. The visibility decisions of [.agents/ssot/c-headers.md](.agents/ssot/c-headers.md) stand.

---

## Architecture Decisions

### A header line's names include what its header declares alone

A header makes visible what it declares read alone, after the command line's lines and no other header, in both visibility modes. The shared plan's model stays: a file's names belong to every line whose header reaches it. This plan adds the names that a line's header declares alone but that the C file declares only in a file of another line, because a conditional of the line's own files skipped its copy.[^per-line]

The precedent for the second reading is `HeaderReader::assert_file` ([src/sema/c_headers.cpp:3015](src/sema/c_headers.cpp#L3015)), which parses one header with `_command_line` and `_args`, the preprocessing record and the unsaved files, and notes each file it read (`note_contents`). The precedent for giving a line a name another line's file declares is the shared plan's `entries_of`, which puts one `CName` into several lines' entries.

| Module's C file, in order | Line read alone | It declares alone | The C file declares it in | Added to |
|---|---|---|---|---|
| `stdio.h` (lower), `unistd.h` (main), transitive | `unistd.h` | `off_t`, `ssize_t`, `SEEK_SET` in `unistd.h` | `stdio.h`, `stdio.h`'s line only | `unistd.h`'s `names` |
| the same, strict | `unistd.h` | the same, in `unistd.h` itself, a private file | the same | `unistd.h`'s `names` |
| the same, strict | `unistd.h` | `size_t` in `__stddef_size_t.h`, not private | a file `unistd.h` reaches (shared plan) | nothing: `unistd.h`'s `hidden` holds it already |
| `lower.h` (lower), `own.h` (main) | `own.h` | `count_t`, `LIMIT`, `struct span` | `lower.h` | `own.h`'s `names` |
| `lower.h` (lower), `needy.h` (needy) | `needy.h` | nothing: `unknown type name 'lower_t'` | `lower.h` | `Context::unreadable[needy.h's line]` |

### Only a line that relies on another line's macro is read alone

A conditional can skip a declaration that the header makes alone only when it tests a macro that the header's files do not define, which here means a file of another header line defines it. So a line is read alone when its reach expands a macro, `#if`, `#ifdef` and `#ifndef` included, or a macro whose replacement names such a macro (`macro_files`), whose definition lies in a file outside the line's reach that a header line brought. A line's reach is the files its header reaches, every `#include` counting (the shared plan's `_reaching_lines_of`).

`read_reliance` ([src/sema/c_headers.cpp:1482](src/sema/c_headers.cpp#L1482)) already finds exactly these expansions for the lines of source-root modules, to fill `Context::relies`. It is restructured: its own walk of each line's reach goes, it reads `_reaching_lines_of` instead, it looks at macro expansions for every line, and it returns the lines that rely on another line's macro ("guarded lines"). Declarations are still visited only for source-root lines, and `Context::relies` comes out as before.[^reliance-same]

| Expansion | Its file | Definition's file | Guarded line |
|---|---|---|---|
| `__off_t_defined` in `#ifndef` | `unistd.h` | `stdio.h`, not reached by `unistd.h` | `unistd.h` |
| `__need_size_t` in `#ifdef` | `stddef.h`, reached by `stdio.h` and `unistd.h` | `unistd.h` | `stdio.h` (it changes nothing, and costs a reading) |
| `__SSE2__` | `emmintrin.h` | none, predefined | none |

### Each header is read alone once per run, for its keys only

`read_alone(line)` keeps its result per header name in `HeaderReader::_alone` (`AloneRead`), as the reading depends only on the header, the command line, the flags and the unsaved files, which a run fixes. It records keys (a name, or a tag as `struct tm`) and, per key, whether a file the header reaches through private files declares it. It records no `CName` and calls no `tag_of`, `record` or `convert`.[^keys-only] It also lists the files it read, which `note_contents` digests.

Macros take two parses. A first parse lists the macros the header's files define; a second parse has, after the header, an `#ifdef NAME` / `#endif` pair per such name, and the preprocessing record references the definition in effect for each that is still defined.[^two-parses] Declarations come from the second parse's cursors. A header that does not compile alone gets libclang's first located error, as `<file's last path component>:<line>: <message>`, and no keys.

### A key joins a line's entry only where the C file declares it

`give_alone_names(line, alone, headers)` copies each key of `alone`, unless it starts with `__`, from the first header entry of the context that holds it, `names[0…]` then `hidden[0…]`, into the line's `names` (transitive visibility, or a private file declares it) or `hidden` (strict, no private file declares it). It skips a key the C file does not declare and one the line's `names` or chosen entry holds already. The copied `CName` or `CTag` is the C file's own record, so its type, place and tag are what the C compiler compiles against.[^c-files-record]

Names starting with `__` stay with the line that first brought their file, as in the shared plan.

### A header that does not compile alone makes its module's warnings say Cove cannot tell

`give_alone_names` stores the reading's error in `Context::unreadable[line]`. In `report_finding`'s `NotVisible` case ([src/sema/names.cpp:170](src/sema/names.cpp#L170)), when one of the module's own lines (`own_import`) has an error there, the warning is:

```text
needy.cove:5:1: warning: Cove cannot tell whether 'count_t' is visible here: 'needy.h' may declare it alone, but does not compile alone: needy.h:6: unknown type name 'lower_t' (spec 2.4)
```

in place of the usual `'count_t' is not visible here; module 'lower' imports …`. It applies to every name the module cannot see, as Cove cannot tell which of them the header would declare alone.[^cannot-tell-broad] A line that is not guarded is never read alone, so a header that needs another one first and tests none of its macros, as `jpeglib.h` needs `stdio.h`, keeps today's exact warnings.

### The header cache keeps its format, with one more line kind

A cache section writes every entry by its index (`context_section`), so the added names are lines of the existing forms. `Context::unreadable` is written as `cunreadable <line> <error>` lines after the `crelies` lines and read back in `read_entries`, the error being the rest of the line, as `cfile` reads its path. The files the alone reading read join `Context::files`, so the section lists them with their digests and a change to one reads the C file again. The key holds the digest of the `cove` executable (`reader_identity`), so the first run of the new compiler reads every C file again, and no version changes.

### Unused imports keep their rules

A name now visible through a module's own line counts as `ImportUses::c_name_use` counts any visible name (`exposed`), and `Context::relies` is unchanged. So `--warn-unused-imports` reports what it reported before, for `off_t` too.[^relies-guard]

---

## Public API

`src/sema/c_headers.h`, in `Context` after `files`:

```cpp
std::vector<std::string> unreadable;  // per header line: libclang's first error where its header, read alone because it
                                      // relies on another line's macro, does not compile (read_alone); else empty
```

`src/sema/c_headers.h`, after `find_in_c_file`: the declaration of the shared plan's `own_import`, which moves out of the anonymous namespace of `c_headers.cpp` so `names.cpp` can call it.

```cpp
/**
 * The import of `module` whose header is `line`'s, which makes the line the module's own also where a module below
 * imports the same header and owns the C file's line; null for none (spec 2.4).
 */
const Import *own_import(const Module &module, const CHeaderLine &line);
```

---

## Internal Structure

In the first anonymous namespace of `c_headers.cpp`, beside `FileLines`:

```cpp
/** What a header declares read alone, after the command line only (HeaderReader::read_alone). */
struct AloneRead {
    std::unordered_map<std::string, bool> keys;  // each name and tag its files declare: whether a private file does
    std::vector<std::string> files;              // the files it read, as libclang names them
    std::string error;                           // libclang's first error, when it does not compile alone
};
```

`HeaderReader` gets the member `std::unordered_map<std::string, AloneRead> _alone;  // read_alone's, by header` and these declarations in place of `read_reliance`'s:

```cpp
std::vector<size_t> read_reliance(CXTranslationUnit unit, const std::vector<CHeaderLine> &lines);
CXTranslationUnit alone_unit(CXIndex index, const std::string &source, std::string &error);
const AloneRead &read_alone(const CHeaderLine &line);
void read_alone_keys(CXTranslationUnit unit, const CHeaderLine &line, AloneRead &out);
void give_alone_names(size_t line, const AloneRead &alone, size_t headers);
```

`read_reliance`, rewritten (doc comment: today's, with "A line's reach is every file its headers include, at any depth, every `#include` counting, also one an include guard skips (_reaching_lines_of)", and an `@returns` naming the guarded lines with the `unistd.h` example):

```cpp
std::vector<size_t> HeaderReader::read_reliance(CXTranslationUnit unit, const std::vector<CHeaderLine> &lines) {
    _out->relies.assign(lines.size(), {});
    std::set<size_t> guarded;
    // tops and definitions as today
    std::map<std::pair<CXFile, unsigned>, std::vector<CXFile>> macro_files_at;  // by the definition's file and offset

    // A file `from` relies on `files`: each outside the reach of a line that reaches `from`, brought by a header line,
    // marks that line for a judged line, and makes a line that relies so on a macro a guarded one.
    auto rely = [&](CXFile from, const std::vector<CXFile> &files, bool macro) {
        for (size_t l : lines_in(_reaching_lines_of, from)) {
            for (CXFile file : files) {
                auto brought = _lines_of.find(file);
                size_t k = brought != _lines_of.end() ? brought->second.front() : lines.size();
                bool outside = k < lines.size() && std::ranges::count(lines_in(_reaching_lines_of, file), l) == 0;

                if (outside && macro) {
                    guarded.insert(l);
                }

                if (outside && lines[l].module->in_source_root && std::ranges::count(_out->relies[l], k) == 0) {
                    _out->relies[l].push_back(static_cast<uint32_t>(k));
                }
            }
        }
    };
    auto judged = [&](size_t l) { return lines[l].module->in_source_root; };

    for (CXCursor top : tops) {
        CXFile from = file_of(top);
        CXCursorKind kind = clang_getCursorKind(top);

        if (kind == CXCursor_MacroExpansion && !lines_in(_reaching_lines_of, from).empty()) {
            // macro_files of clang_getCursorReferenced(top), once per definition (macro_files_at)
            rely(from, files, true);
        } else if (kind != CXCursor_MacroDefinition && std::ranges::any_of(lines_in(_reaching_lines_of, from), judged)) {
            visit_references(top, [&](CXCursor declaration) { rely(from, {file_of(declaration)}, false); });
        }
    }

    // sort each relies list, as today
    return {guarded.begin(), guarded.end()};
}
```

`report_header_errors` ([src/sema/c_headers.cpp:2090](src/sema/c_headers.cpp#L2090)) gets a third parameter, `std::string *first = nullptr`: with it, nothing is reported, and the first error goes there as `<file's last path component>:<line>: <message>`; the return value is unchanged.

The reading alone, placed between `name_unsaved_headers`' neighbours and `parse` (after `report_header_errors`, which it calls):

```cpp
/** Parse `source`, one header line's C file: the build's flags, the preprocessing record, no function bodies. */
CXTranslationUnit HeaderReader::alone_unit(CXIndex index, const std::string &source, std::string &error) {
    // clang_parseTranslationUnit2 with _args, unsaved_c_files and
    // CXTranslationUnit_DetailedPreprocessingRecord | CXTranslationUnit_SkipFunctionBodies;
    // error = UNPARSED_FLAGS for no unit; report_header_errors(unit, nullptr, &error) false: dispose, return null
}

const AloneRead &HeaderReader::read_alone(const CHeaderLine &line) {
    auto [found, is_new] = _alone.try_emplace(line.import->header);
    AloneRead &out = found->second;

    if (!is_new) {
        return out;
    }

    CXIndex index = clang_createIndex(0, 0);
    std::string source = context_source({line});
    CXTranslationUnit unit = alone_unit(index, source, out.error);

    if (unit != nullptr) {
        source += defined_probes(unit, clang_getFile(unit, _path.c_str()));
        clang_disposeTranslationUnit(unit);
        unit = alone_unit(index, source, out.error);
    }

    if (unit != nullptr) {
        read_alone_keys(unit, line, out);
        clang_disposeTranslationUnit(unit);
    }

    clang_disposeIndex(index);

    return out;
}
```

`defined_probes(unit, own)`, a free function: one `#ifdef <name>\n#endif\n` per distinct name of the unit's `CXCursor_MacroDefinition` children (`children_of`) whose file (`file_of`) is neither null nor `own` and which does not start with `__`.

`declared_keys(parent, found)`, a free function template: for each child of `parent` (`visit_child`), recurse into a struct, union or enum; for a typedef, function, variable, enumeration constant, struct, union or enum, call `found(reference_key(child), file_of(child))`. `reference_key` ([src/sema/c_headers.cpp:852](src/sema/c_headers.cpp#L852)) gives `struct tm` for a named tag and an empty key for an anonymous one.

`read_alone_keys(unit, line, out)` sets `_own_file`, `_headers = 1` and `_lines_of` (`clear`, `clang_getInclusions(unit, visit_inclusion, this)`) for the alone unit, then `IncludeGraph includes = include_graph(unit);` and `FileLines visible; attribute_files(includes, {line}, is_private, visible);`. A key counts when it is not empty, does not start with `__`, and its file is one `_lines_of` gives line 0 (the header's, not the command line's): `out.keys[key]` becomes true if `visible` holds the file. It takes the keys of `declared_keys(clang_getTranslationUnitCursor(unit), …)`, then each `CXCursor_MacroExpansion` child in `_own_file` (the `#ifdef` lines) by its spelling and the file of `clang_getCursorReferenced`. Last, `note_contents(unit, file)` and `out.files.push_back(take(clang_getFileName(file)))` for each file of `_lines_of`. Its doc comment says that it overwrites the unit state of the C file being read (`_own_file`, `_headers`, `_lines_of`), which nothing reads after `read_reliance`.

`give_alone_names`, placed after `copy_c_name` ([src/sema/c_headers.cpp:2238](src/sema/c_headers.cpp#L2238)), which it calls:

```cpp
void HeaderReader::give_alone_names(size_t line, const AloneRead &alone, size_t headers) {
    _out->unreadable.at(line) = alone.error;
    _out->files.insert(alone.files.begin(), alone.files.end());

    for (const auto &[key, through_private] : alone.keys) {
        CDeclarations &into = !_strict || through_private ? _out->names.at(line) : _out->hidden.at(line);
        const CDeclarations *from = nullptr;

        // Most keys are the line's already, from the files it reaches.
        for (size_t i = 0; i < 2 * headers && from == nullptr && !into.has(key) && !_out->names.at(line).has(key); ++i) {
            const CDeclarations &entry = i < headers ? _out->names[i] : _out->hidden[i - headers];
            from = entry.has(key) ? &entry : nullptr;
        }

        if (from == nullptr) {
            continue;
        }

        copy_c_name(*from, into, key);

        if (auto tag = from->tags.find(key); tag != from->tags.end()) {
            into.tags.insert(*tag);
        }
    }
}
```

In `parse` ([src/sema/c_headers.cpp:2415](src/sema/c_headers.cpp#L2415)), `read_reliance(unit, lines, includes);` becomes:

```cpp
for (size_t line : read_reliance(unit, lines)) {
    give_alone_names(line, read_alone(lines[line]), lines.size());
}
```

It stays after `read_macros`, so every entry holds its names and macros, and before the loop that copies `out.files` into `_record->files`, so the alone reading's files are in the section.

---

## Ordered Implementation Steps

1. **`src/sema/c_headers.cpp`, `read_reliance`.** Rewrite it as in Internal Structure: drop the `includes` parameter, the `headers`, `reach` and `owners` locals and their walk; `rely` reads `_reaching_lines_of`; macro expansions are looked at for every reached line, declarations for lines of source-root modules; return the guarded lines. Update its declaration and its doc comment. In `parse`, replace `read_reliance(unit, lines, includes);` with `read_reliance(unit, lines);`, its result unused until step 4 writes the loop. Check: build, then the `crelies` lines of a cold `tests/std` check's `build/debug-test/c/cove-c-headers.cache` and of each diagnostics test's cache are the same as with the shared plan's compiler (Verification, item 3).
2. **`src/sema/c_headers.cpp`, `report_header_errors`.** Add the `first` parameter (Internal Structure) and its line in the doc comment. Check: `grep -n 'report_header_errors(' src/sema/c_headers.cpp` shows the existing callers unchanged.
3. **`src/sema/c_headers.h`.** Add `Context::unreadable` (Public API) and the `own_import` declaration; in `c_headers.cpp`, move `own_import`'s definition out of the anonymous namespace (above `find_in_c_file`, which is outside it). Update `Context::names`' and `hidden`'s comments to say they also hold what a line's header declares alone (`give_alone_names`).
4. **`src/sema/c_headers.cpp`, the reading alone.** Add `AloneRead`, `_alone`, the member declarations, `alone_unit`, `defined_probes`, `declared_keys`, `read_alone` and `read_alone_keys` as in Internal Structure, after `report_header_errors` and before `parse`; add `give_alone_names` after `copy_c_name`; write `parse`'s loop. In `read_exports` ([src/sema/c_headers.cpp:2300](src/sema/c_headers.cpp#L2300)), after `entry->second.hidden.resize(lines.size());`, add `entry->second.unreadable.resize(lines.size());`. Update the `HeaderReader` class comment ([src/sema/c_headers.cpp:376](src/sema/c_headers.cpp#L376)): a line whose files rely on another line's macro also gets what its header declares alone (read_alone), which a conditional may have skipped.
5. **`src/sema/c_headers.cpp`, the cache.** In `context_section`, after the `crelies` loop, write `cunreadable <line> <error>` for each non-empty `Context::unreadable` entry; in `read_entries`, before the `crelies` branch, read `cunreadable` with `in.read(index); in.skip(); context.unreadable.at(index) = in.line();`. Check: `grep -c cunreadable` of the cache that step 7's `c_header_guarded` writes is 1.
6. **`src/sema/names.cpp`, `report_finding`.** At the start of the `NotVisible` case, loop over `module.c_file_lines`; for the first line with `own_import(module, line) != nullptr` and a non-empty `module.c_context->unreadable[i]` (with `module.c_context` not null), issue the warning of Architecture Decisions and `return` from the case instead of the usual warning. Keep the loop in a file-local helper, `unreadable_own_line(module)`, returning the index or `module.c_file_lines.size()`, with a doc comment.
7. **Build and size.** `flock …/heavy.lock make` and `flock …/heavy.lock make PROFILE=release`; clang-tidy must pass. Run the size check of Verification.
8. **Tests.** Update `tests/diagnostics/c_header_shared_transitive` and create `tests/diagnostics/c_header_guarded` (Expected Behaviour). Run every `tests/diagnostics/*` test as `tests/run.sh` does (its loop over `tests/diagnostics/*/`), and the project tests of Verification, item 4.
9. **Documents** (Documentation Impact).
10. **Timing** (Verification, item 5).

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/c_headers.cpp` |
| Modify | `src/sema/c_headers.h` |
| Modify | `src/sema/names.cpp` |
| Modify | `tests/diagnostics/c_header_shared_transitive/main.cove` |
| Modify | `tests/diagnostics/c_header_shared_transitive/expected.txt` |
| Create | `tests/diagnostics/c_header_guarded/{main.cove, lower.cove, needy.cove, exporter.cove, user.cove, lower.h, own.h, needy.h, expected.txt}` |
| Modify | `docs/spec.md` |
| Modify | `docs/rationale.md` |
| Modify | `docs/build.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/c-headers.md` |

---

## Expected Behaviour

All cases run through `cove emit` as diagnostics tests; the expected lines are what the prototype printed.

**`c_header_shared_transitive`** (the shared plan's test, `--c-visibility transitive --cflag -D_POSIX_C_SOURCE=200809L`): its `off_t` line's comment becomes `// unistd.h declares it alone, so it is visible, though stdio.h's came first (spec 2.4)`, and `expected.txt` becomes empty. Before this plan it held `main.cove:9:5: warning: 'off_t' is not visible here; module 'lower' imports "stdio.h" but does not export it: …`.

**`c_header_guarded`** (new, no `flags`, so strict visibility):

- `lower.h`: a first comment line, then `count_t` (`#ifndef COUNT_DEFINED` / `#define COUNT_DEFINED` / `typedef long count_t;` / `#endif`), `LIMIT` (`#ifndef LIMIT` / `#define LIMIT 8` / `#endif`), `struct span { int first; int last; };` under `SPAN_DEFINED` the same way, then `typedef int lower_t;` and `int lower_value(void);`.
- `own.h`: the same three guarded blocks and `int own_value(void);`; it compiles alone.
- `needy.h`: the `count_t` block and `lower_t needy_value(void);`, which does not compile alone.
- `lower.cove`: `import c "lower.h";` and `int lower_twice() { return 2 * lower_value(); }`.
- `needy.cove`: `import lower;`, `import c "needy.h";`, `count_t needy_count() { return needy_value(); }`.
- `exporter.cove`: `import c "lower.h";`, `import c "own.h";`, `export c "own.h";`, `int exporter_value() { return lower_value() + own_value(); }`.
- `user.cove`: `import exporter;`, `count_t user_count() { return exporter::exporter_value(); }`.
- `needy.h` and `needy.cove` exactly, as the expected line holds their line numbers:

    ```c
    // Repeats lower.h's count_t, but needs its lower_t, so does not compile alone.
    #ifndef COUNT_DEFINED
    #define COUNT_DEFINED
    typedef long count_t;
    #endif
    lower_t needy_value(void);
    ```

    ```cove
    // needy.h tests lower.h's COUNT_DEFINED but does not compile alone: whether it declares count_t alone, Cove cannot tell.
    import lower;
    import c "needy.h";

    count_t needy_count() { return needy_value(); }
    ```

- `main.cove`:

```cove
// own.h declares count_t, LIMIT and struct span read alone, so all three are visible here, in strict visibility,
// though lower.h declared them first (spec 2.4).
import lower;
import needy;
import user;
import c "own.h";

int main() {
    count_t n = LIMIT;
    struct span s = {0, 1};

    return (int)n + s.last + own_value() + lower::lower_twice() + (int)needy::needy_count() + (int)user::user_count();
}
```

Each `.cove` file starts with a comment line saying what it checks. `expected.txt`:

```text
needy.cove:5:1: warning: Cove cannot tell whether 'count_t' is visible here: 'needy.h' may declare it alone, but does not compile alone: needy.h:6: unknown type name 'lower_t' (spec 2.4)
```

| Case | Before | After |
|---|---|---|
| `count_t`, `LIMIT`, `struct span` in `main` (own `own.h`) | three warnings naming module `lower` | none |
| `count_t` in `user`, through `exporter`'s `export c "own.h"` after its own `lower.h` | `module 'exporter' imports "lower.h" but does not export it` | none |
| `count_t` in `needy` (`needy.h` does not compile alone) | `module 'lower' imports "lower.h" but does not export it` | `Cove cannot tell whether 'count_t' is visible here: …` |

**By hand, with glibc** (the brief's case; `lower.cove` imports `stdio.h`, `main.cove` imports `lower` and `unistd.h` and uses `off_t`, `ssize_t`, `SEEK_SET` and `size_t`, with `--cflag -D_POSIX_C_SOURCE=200809L`):

| Visibility | Expected |
|---|---|
| transitive | no warning |
| strict | only `'size_t' is not visible here: '__stddef_size_t.h' declares it, which 'unistd.h' includes but does not make visible (spec 2.4)` |

**Unchanged:** every other existing `tests/diagnostics` expectation, the shared plan's `c_header_shared_strict` included, and `cove check --tests` in `tests/std` prints no warning.

---

## Verification

1. **Size.** With `BASE` the commit the branch starts from: added code lines, `git diff BASE -- src/ | grep '^+[^+]' | grep -cvE '^\+\s*(//|/\*|\*|$)'`, at most 185; removed code lines, `git diff BASE -- src/ | grep '^-[^-]' | grep -cvE '^-\s*(//|/\*|\*|$)'`, at least 30; all added lines, the first column of `git diff --numstat BASE -- src/` summed, at most 280.
2. **Grep.** `grep -n 'IncludeGraph &includes' src/sema/c_headers.cpp` shows `attribute_files` only, not `read_reliance`; `grep -n 'off_t' .agents/ssot/c-headers.md` shows no known-gap line.
3. **Reliance unchanged.** Release builds of `BASE` and the branch: for a cold `cove check --tests` of a copy of `tests/std` and a cold `cove emit` of each diagnostics test, `grep '^crelies' <cache> | sort` is the same for both.
4. **Tests.** Step 8, and `tests/project/test_c_visibility.sh`, `test_c_header_cache.sh`, `test_c_headers.sh`, `test_c_names.sh`, `test_c_probe.sh`, `test_index.sh`, `test_module_c_files.sh`, `test_unseen_c.sh`, `test_check.sh`, `test_extract.sh` and `test_query.sh`, as `tests/run.sh` runs them (a fresh copy of `tests/project/fixture`, `COVE` set). All pass unchanged. The full suite (`make test`) runs through the user's guard, by the user.
5. **Timing.** Release builds of `BASE` and the branch, the script of Addendum: Measurements, under `flock`: (a) the glibc case above as a scratch project, 7 cold and 7 warm runs of `cove check`; (b) a copy of `tests/std`, 3 rounds of 2 cold and 2 warm runs of `cove check --tests`, alternating the builds. The branch's cold median of (b) must be within 4% of `BASE`'s and its warm medians within 3%; a larger difference stops the implementation for review. Record the medians and the cache sizes in the plan's implementation notes.

---

## Documentation Impact

- **`docs/spec.md`, 2.4, second bullet ([docs/spec.md:118](docs/spec.md#L118)), as the shared plan leaves it.** After "Every `#include` counts, also one an include guard skips, so a header makes visible its names even when a module it imports, or another of its module's headers, included it first." add: "So does a declaration that a header repeats under a conditional of its own: a header makes visible what it declares read alone, after none of the C file's other headers, so with glibc `import c "unistd.h";` brings `off_t` and `SEEK_SET` also after a module it imports read `stdio.h`, whose copies come first. Where such a header does not compile alone, as one that needs another header included before it, a name the module cannot otherwise see warns that Cove cannot tell whether the header declares it: `Cove cannot tell whether 'count_t' is visible here: 'needy.h' may declare it alone, but does not compile alone: …`." In the transitive sentence that follows, after the shared plan's "every `#include` counting here too", add "and what it declares alone".
- **`docs/rationale.md`, C headers ([docs/rationale.md:459](docs/rationale.md#L459)).** In Why, after the shared plan's sentence on include guards, add: "A header that repeats a declaration under its own `#if`, as glibc repeats `off_t`, makes it visible too: Cove reads such a header once more alone, so what a header makes visible does not depend on what was read before it." In Cost, add the measured cold cost on `tests/std` (about 0.4 s, 2%, of a cold `cove check --tests`) and that warm builds read the result from the cache. In Not chosen, add: "- Reading each module's own headers together, without its imports' headers: a module's C file is shared by every module with the same headers, and a header read alone answers for every module and C file that includes it, also inside one module, for `export c`."
- **`docs/build.md`, The C header cache ([docs/build.md:929](docs/build.md#L929)).** After "libclang parses them twice for each distinct module C file, …", add: "; a header whose files use a macro that another header of the C file defines, as glibc's `unistd.h` tests `stdio.h`'s, is parsed twice more, alone, once a run". In the list of what must be unchanged, "the content of every file those headers include, directly or not, as libclang read it" gains ", alone too".
- **`ARCHITECTURE.md`, step 6 ([ARCHITECTURE.md:10](ARCHITECTURE.md#L10)).** In the sentence on `Context::relies`, replace "from the include graph `parse` builds once (`include_graph`, which `attribute_files_strictly` reads too), a line's reach is every file its headers include, every `#include` counting" (as the shared plan leaves it) with "a line's reach is every file its headers include, every `#include` counting (`_reaching_lines_of`)", and add after the reliance sentence: "`read_reliance` also returns every line, of any module, whose reach expands a macro that a file outside it defines, which a header line brought; each such line's header is read alone, after the command line's lines only, once a run per header (`read_alone`, `_alone`, `AloneRead`: two parses, `alone_unit`, the second with an `#ifdef` per macro the first found its files define, `defined_probes`, so the preprocessing record references the definition still in effect; the keys of its declarations, `declared_keys`, with whether a file it reaches through private files declares them, `read_alone_keys`), and each key the C file declares through another line joins the line's names, or with strict visibility its hidden names where no private file declares it, as the record the C file holds (`give_alone_names`); a header that does not compile alone gets libclang's first error (`report_header_errors`' `first`) as `Context::unreadable`, written as `cunreadable` lines, and `report_finding` then warns that Cove cannot tell for each name its module cannot see. The alone reading's files join `Context::files`."
- **`.agents/ssot/c-headers.md`.**
    - Known gaps: delete the line the shared plan wrote for a declaration a module's own header skips under its own `#if`.
    - Plan choices: add "Guarded declarations (`plans/implemented/guarded-declaration-visibility.md`, 2026-12-07): a header line whose files expand a macro another header line's files define (`read_reliance`'s guarded lines) gets what its header declares read alone, after the command line only, once a run per header, two parses, macros by `#ifdef` probes after the header; each key the C file declares through another line joins the line's names, or hidden names under strict visibility where no private file declares it, as the C file's own record; `__` names excluded; a header that does not compile alone makes each name its module cannot see warn that Cove cannot tell (`Context::unreadable`, `cunreadable` cache lines); every line that relies so is read, also one whose reading changes nothing (`stddef.h`'s `__need_` macros make most glibc lines guarded); cost about 2% of a cold `tests/std` check, none warm."

---

## Potential Challenges

- **`read_alone_keys` overwrites `_own_file`, `_headers` and `_lines_of`.** Nothing in `parse` reads them after `read_reliance` returns; keep the loop of step 4 the last use of the C file's unit state, and say so in the comment.
- **A key in a file of the command line's.** `read_alone_keys` counts only files `_lines_of` gives line 0, so a `-include` flag's file and the in-memory file's `-D` lines are skipped, as `entries_of` puts them in `COMMAND_LINE`.
- **The reliance rewrite changes `Context::relies`.** Verification item 3 compares the `crelies` lines; a difference stops the implementation for review, as the rewrite must keep them.
- **libclang reports a fatal error for a header found only through the C file's other headers' include paths.** The alone C file is written beside `cove_types.h` like the module's, with the same `_args`, so quoted and angled includes resolve the same way; a header that does not resolve alone is an ordinary error of the reading and gives the cannot-tell warning.

---

## Questions for the User

1. **A header's guard test counts as reliance for unused imports.** `read_reliance` records a line's test of another line's macro, `#ifndef __off_t_defined` or `#ifndef __intptr_t_defined`, as reliance on that line, so `--warn-unused-imports` keeps an import whose module brings a header that a module's own header only tests. In the prototype, `import lower; import c "unistd.h";` with `lower` importing only `stdint.h`, or only `string.h`, and nothing of `lower` used, reports nothing, before and after this plan, though removing `import lower` changes nothing that compiles. This plan does not change it. With the alone reading the information to make it exact now exists for the lines that are read alone: a line whose header compiles alone relies on another line's macro only for the names its C-file entry holds that its alone reading lacks. Options: (a) leave it and record it as a known gap of [.agents/ssot/unused-imports.md](.agents/ssot/unused-imports.md); (b) a follow-up plan that makes `relied_on` use the alone readings. Recommendation: (b), as the case reaches every module that imports a glibc header next to std's modules.

---

## Critical Files

- [src/sema/c_headers.cpp](src/sema/c_headers.cpp), as plan `shared-sub-header-visibility` leaves it: `HeaderReader` (384, members at 489-528), `is_private` (1043), `visit_inclusion` and `note_inclusion` (1050, 1058), `reference_key` (852), `note_contents` and `visit_child` (1300, 1307), `children_of` (1314), `include_graph` (1383), `attribute_files` (the shared plan's, at 1414), `file_of` and `macro_files` (1443, 1454), `read_reliance` (1482), `headers_source` (2055), `report_header_errors` (2090), `copy_c_name` (2238), `read_exports` (2286), `context_source` (2367), `parse` (2415), `read_entries` (2634, `crelies` at 2691), `context_section` (2905, `crelies` at 2953), `assert_file` (3015, the precedent), `find_in_c_file` (3634).
- [src/sema/c_headers.h](src/sema/c_headers.h): `CDeclarations` (133-163), `Context` (172).
- [src/sema/names.cpp](src/sema/names.cpp): `report_unknown` (142, the precedent for "Cove cannot tell whether …"), `report_finding` (162).
- [src/sema/unused_imports.cpp](src/sema/unused_imports.cpp): `c_name_use` (222), `relied_on` (386), which this plan leaves alone.
- [plans/shared-sub-header-visibility.md](plans/shared-sub-header-visibility.md): `attribute_files`, `_reaching_lines_of`, `_visible_lines_of`, `lines_in`, `own_import`, and its two diagnostics tests.

---

## Non-Goals

- **Unused imports and `Context::relies`.** Unchanged (Questions for the User, 1).
- **Reading only the lines whose reading adds a name.** Whether a skip happened is not in libclang's record per inclusion of a shared file, so every guarded line is read; the cost is measured instead.
- **Narrowing "cannot tell" to the names a header might declare.** It would need the text of the skipped regions parsed; a header that tests another line's macro and does not compile alone is rare, and the warning stays true.
- **Names starting with `__`.** They stay with the line that first brought their file.

---

## Addendum: Measurements

Release builds (`make PROFILE=release`, clang 20) of the shared plan's prototype (B) and of this plan's (C, built on B), on a 16-thread x86-64 WSL2 machine under the build lock, user plus system CPU time of `/usr/bin/time`, the cache removed for a cold run.

**`tests/std`, `cove check --tests` in a copy, five paired rounds (B then C), one cold and one warm run each:**

| Round | B cold | C cold | B warm | C warm |
|---|---|---|---|---|
| 1 | 16.09 s | 16.49 s | 0.57 s | 0.56 s |
| 2 | 16.11 s | 16.65 s | 0.57 s | 0.57 s |
| 3 | 15.97 s | 16.34 s | 0.57 s | 0.59 s |
| 4 | 16.00 s | 16.37 s | 0.57 s | 0.54 s |
| 5 | 16.00 s | 16.26 s | 0.56 s | 0.57 s |
| Median | 16.00 s | 16.37 s | 0.57 s | 0.57 s |

Cold: +0.37 s (+2.3%); per-round differences 0.26 to 0.54 s. Four earlier rounds of the same comparison, taken while the machine was busier, gave differences from -0.10 to +1.03 s, so the run-to-run noise is about ±0.5 s; the bound of Verification item 5 (4%) leaves room for it. Warm: unchanged. Cache: 36,643,745 bytes (B) against 36,657,528 (C), +13.8 KB; no `cunreadable` line, so every guarded header std reaches compiles alone. The nine `crelies` lines were the same in both caches.

**Where the cold time goes (C, `GDV_TIME` instrumentation, removed before the counts above):** `read_reliance` with the `macro_files` memo and `visit_references` only for files a source-root line reaches; without the memo the guard detection alone cost about 0.5 s. `give_alone_names` cost 0.12 s with its first loop, 0.035 s with the order the snippet shows (the line's own names checked before the search).

**The glibc case (`lower` imports `stdio.h`; `main` imports `lower` and `unistd.h`), `cove check`, seven paired rounds:** CPU 0.06 s for both at the 10 ms resolution of `/usr/bin/time`; wall-clock cold medians 0.083 s (B) and 0.098 s (C); the two alone readings (`stdio.h` and `unistd.h`) took 0.015 s by the instrumentation; warm 0.02 to 0.03 s for both. Cache: 306,167 bytes against 306,820.

**Size of the prototype against the shared plan's:** `git diff -- src/`: 184 added and 34 removed code lines, 269 added lines in all (`c_headers.cpp` 251/47, `c_headers.h` 5/0, `names.cpp` 13/0).

---

## Notes

[^per-line]: The brief proposed reading a module's own headers together, without the lower modules' headers. A module's C file, and its `Context`, is shared by every module with the same header list, and which lines are a module's own differs between those modules, so that reading would need a result per module and a cache of its own. Reading each guarded header alone gives one result per header for every C file and module that includes it, fits the context's entries, which the cache already keeps, and also answers the case inside one module, where `export c "unistd.h"` after the module's own `stdio.h` did not pass on `off_t`. Spec 2.4 already says a header makes visible its names "even when a module it imports, or another of its module's headers, included it first". The cost of the per-header reading is that a header needing an earlier header of its own module does not compile alone; that only matters for a guarded line, where the warning says Cove cannot tell.

[^reliance-same]: `read_reliance`'s own walk (its `reach` and `owners`) follows every `#include` from each line's header, which is the walk `attribute_files` does for `_reaching_lines_of` with "follow every include"; the shared plan says so of `read_reliance` too. Only the lines of source-root modules got a walk, and only their files' cursors were visited. After the rewrite, macro expansions are looked at in every reached file, as a library module's line can be guarded too (the `nmmintrin.h` case of the shared plan was std's), while `visit_references`, the costly part, still runs only for files a source-root line reaches. A memo of `macro_files` per definition keeps the extra expansions cheap: in the prototype, without it, the guard detection cost about 0.5 s of a cold `tests/std` check.

[^keys-only]: Reading the alone C file through `parse`, as a context of one line, was not chosen. It would register the tags of definitions the program's C files never read (`tag_of`: a later definition of a tag is a distinct TagInfo and joins `_definitions`, which the incomplete-tag error lists), add their macros to `Program::c_macros`, which the backend's guards read, and run the macro probes. Unless those contexts were also written to the cache, a warm run would differ from a cold one. Recording keys and copying the C file's own records has none of these effects.

[^two-parses]: libclang's preprocessing record keeps a `#define` after a later `#undef` of the same name, and records no `#undef`, so a macro a header defines and then removes, as a helper macro `#define ENTRY(x) …` / `#undef ENTRY`, would count as defined. An `#ifdef` of a defined macro is recorded as an expansion referencing the definition in effect (clang's `PreprocessingRecord::Ifdef`), and of an undefined one not at all, so the probes after the header tell which macros are still defined, and by which file. The names have to be known before the second parse, hence the first. Both parses skip function bodies.

[^c-files-record]: A name the alone reading declares that the C file does not declare is not added: the module's generated C includes the C file, not the alone reading, so such a name does not exist there. A key both declare is the C file's declaration, as the C compiler sees it; its `CName` keeps the place of that declaration, `stdio.h:64` for `off_t`, which hover and go-to-definition show.

[^cannot-tell-broad]: Narrowing it to the names of the lines whose macros the header tests is not exact: a guard can test one line's macro and skip a name that a third line declares. The rule as chosen is true for every name it covers, and it covers no module whose own guarded headers all compile alone.

[^relies-guard]: `--warn-unused-imports` already kept the lower import in the `off_t` case through `Context::relies` (the guard test), and keeps it now; see Questions for the User, 1.

[^timing]: Measured with release builds of the shared plan's prototype and of this plan's, user plus system CPU time; see Addendum: Measurements.
