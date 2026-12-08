---
depends-on: [shared-sub-header-visibility]
---

# Guarded declaration visibility — Implementation Plan

## Overview

glibc declares `off_t`, `ssize_t` and some macros in several headers, each copy under a conditional of its own: `stdio.h`, `unistd.h`, `sys/types.h` and `fcntl.h` each hold `#ifndef __off_t_defined` / `typedef __off_t off_t;`, and `unistd.h` holds `#ifndef _STDIO_H` / `#define SEEK_SET 0`. When a module below has read `stdio.h`, a module's own `unistd.h` skips its copies. No `#include` links the two headers, so even with plan `shared-sub-header-visibility`'s include graph the names belong to the lower module's `stdio.h` line only. The module then gets `'off_t' is not visible here; module 'lower' imports "stdio.h" but does not export it: …` in both visibility modes, although `unistd.h` read alone declares `off_t`. The same happens inside one module: with `import c "stdio.h"; import c "unistd.h"; export c "unistd.h";`, the export does not pass on `off_t`. This is the known gap that plan `shared-sub-header-visibility` wrote into [.agents/ssot/c-headers.md:41](.agents/ssot/c-headers.md#L41).

The fix reads, a second time, the header of every header line whose files test or use a macro that another header line's files define: alone, after the command line's lines only, once per header and run. Each name or tag that reading declares, which the module's C file declares through another line, joins that line's entry: its names, or with strict visibility its hidden names when no private file declares it. A header that does not compile alone gets libclang's error recorded on its line (`Context::unreadable`), and a name its module cannot see then warns that Cove cannot tell whether the header declares it. The change lives in `src/sema/c_headers.cpp` (`read_reliance`, `report_header_errors`, `parse`, `read_exports`, the cache section, and new functions `alone_unit`, `defined_probes`, `declared_keys`, `read_alone`, `read_alone_keys`, `give_alone_names`), `src/sema/c_headers.h` (`Context::unreadable`, the `own_import` declaration) and `src/sema/names.cpp` (the warning). The cache keeps its format, with one new line kind.

**Budget: at most 185 added code lines in `src/`** (neither blank nor comment; lines holding only a brace count) **and at most 280 added lines in all.** A prototype on `8b59241d`, the shared plan's finished branch, came to 184 added and 16 removed code lines, 270 added lines in all (`c_headers.cpp` 238 lines, 166 of them code; `c_headers.h` 10, 3; `names.cpp` 22, 15). Its debug_checked build passed clang-tidy. It passed all 120 diagnostics tests: the 118 existing ones unchanged, `c_header_shared_transitive` with its `off_t` warning gone, and this plan's new `c_header_guarded`; and `test_c_visibility.sh`, `test_c_header_cache.sh`, `test_c_headers.sh`, `test_c_names.sh`, `test_c_probe.sh`, `test_index.sh`, `test_module_c_files.sh`, `test_unseen_c.sh`, `test_check.sh`, `test_extract.sh` and `test_query.sh`. The `crelies` lines of every diagnostics test's cache and of a cold `tests/std` check's were the same as `8b59241d`'s. A cold `cove check --tests` of `tests/std` took 0.22 s more CPU time (median of five paired rounds, +1.5%, 15.14 s against 14.92 s), a warm one 0.53 s against 0.52 s, one 10 ms tick, and the header cache grew by 13.8 KB of 36.4 MB.[^timing]

---

## Decisions Made by the User

1. Plan `shared-sub-header-visibility` landed with this case as a known gap; this plan is the follow-up the user chose (2026-12-07, that plan's option (c)): make the answer exact by reading a header a second time without the headers read before it, so the names it declares alone are known.
2. The size budget of 185 added code lines in `src/` is accepted ("185 is fine", 2026-12-07).
3. A header that does not compile alone gets "Cove cannot tell" (2026-12-07).
4. The unused-imports case the earlier draft raised (a guard test counts as reliance, so `import lower;` that brings only `stdint.h` or `string.h` is never reported) gets a later plan of its own, written after this one is implemented (2026-12-07, option (b)). This plan neither fixes it nor records it as a known gap.
5. Diagnostics are exact or say plainly that Cove cannot tell (CLAUDE.md, 2026-11-30); missing information is made available, with simple holistic code; a rare C layout gets an honest gap line, not more machinery (review stopping rule, 2026-12-03).
6. The visibility decisions of [.agents/ssot/c-headers.md](.agents/ssot/c-headers.md) stand.

---

## Architecture Decisions

### A header line's names include what its header declares alone

A header makes visible what it declares read alone, after the command line's lines and no other header, in both visibility modes. The shared plan's model stays: a file's names belong to every line whose header reaches it. This plan adds the names that a line's header declares alone but that the C file declares only in a file of another line, because a conditional of the line's own files skipped its copy.[^per-line]

The precedent for the second reading is `HeaderReader::assert_file` ([src/sema/c_headers.cpp:3101](src/sema/c_headers.cpp#L3101)), which parses one header with `_command_line` and `_args`, the preprocessing record and the unsaved files, and notes each file it read (`note_contents`). The precedent for giving a line a name another line's file declares is the shared plan's `entries_of` ([src/sema/c_headers.cpp:1176](src/sema/c_headers.cpp#L1176)), which puts one `CName` into several lines' entries.

| Module's C file, in order | Line read alone | It declares alone | The C file declares it in | Added to |
|---|---|---|---|---|
| `stdio.h` (lower), `unistd.h` (main), transitive | `unistd.h` | `off_t`, `ssize_t`, `SEEK_SET` in `unistd.h` | `stdio.h`, `stdio.h`'s line only | `unistd.h`'s `names` |
| the same, strict | `unistd.h` | the same, in `unistd.h` itself, a private file | the same | `unistd.h`'s `names` |
| the same, strict | `unistd.h` | `size_t` in `__stddef_size_t.h`, not private | a file `unistd.h` reaches (shared plan) | nothing: `unistd.h`'s `hidden` holds it already |
| `lower.h` (lower), `own.h` (main) | `own.h` | `count_t`, `LIMIT`, `struct span` | `lower.h` | `own.h`'s `names` |
| `lower.h` (lower), `needy.h` (needy) | `needy.h` | nothing: `unknown type name 'lower_t'` | `lower.h` | `Context::unreadable[needy.h's line]` |

### Only a line that relies on another line's macro is read alone

A conditional can skip a declaration that the header makes alone only when it tests a macro that the header's files do not define, which here means a file of another header line defines it. So a line is read alone when its reach expands a macro, `#if`, `#ifdef` and `#ifndef` included, or a macro whose replacement names such a macro (`macro_files`), whose definition lies in a file outside the line's reach that a header line brought. A line's reach is the files its header reaches, every `#include` counting (`_reaching_lines_of`).

`read_reliance` ([src/sema/c_headers.cpp:1575](src/sema/c_headers.cpp#L1575)) already finds exactly these expansions for the lines of source-root modules, to fill `Context::relies`, and already reads `_reaching_lines_of`. It changes in three ways: it looks at macro expansions for the lines of every module, it returns the lines that rely on another line's macro ("guarded lines"), and it keeps each macro definition's `macro_files` in a map so that the extra expansions stay cheap. Declarations are still visited only for source-root lines, and `Context::relies` comes out as before.[^reliance-same]

| Expansion | Its file | Definition's file | Guarded line |
|---|---|---|---|
| `__off_t_defined` in `#ifndef` | `unistd.h` | `stdio.h`, not reached by `unistd.h` | `unistd.h` |
| `__need_size_t` in `#ifdef` | `stddef.h`, reached by `stdio.h` and `unistd.h` | `unistd.h` | `stdio.h` (it changes nothing, and costs a reading)[^by-file] |
| `__SSE2__` | `emmintrin.h` | none, predefined | none |

### Each header is read alone once per run, for its keys only

`read_alone(line)` keeps its result per header name in `HeaderReader::_alone` (`AloneRead`), as the reading depends only on the header, the command line, the flags and the unsaved files, which a run fixes. It records keys (a name, or a tag as `struct tm`) and, per key, whether a file the header reaches through private files declares it. It records no `CName` and calls no `tag_of`, `record` or `convert`.[^keys-only] It also lists the files it read, which `note_contents` digests.

Macros take two parses. A first parse lists the macros the header's files define; a second parse has, after the header, an `#ifdef NAME` / `#endif` pair per such name, and the preprocessing record references the definition in effect for each that is still defined.[^two-parses] Declarations come from the second parse's cursors. A header that does not compile alone gets libclang's first located error, as `<file's last path component>:<line>: <message>`, and no keys.

### A key joins a line's entry only where the C file declares it

`give_alone_names(line, alone, strict)` copies each key of `alone`, unless it starts with `__`, from the first header entry of the context that holds it, `names[0…]` then `hidden[0…]`, into the line's `names` (transitive visibility, or a private file declares it) or `hidden` (strict, no private file declares it). It skips a key the C file does not declare and one the line's `names` or chosen entry holds already. The copied `CName` or `CTag` is the C file's own record, so its type, place and tag are what the C compiler compiles against.[^c-files-record] `parse` passes its own `strict`, as `HeaderReader` keeps no visibility mode of its own since the shared plan.

Names starting with `__` stay with the line that first brought their file, as in the shared plan.

### A header that does not compile alone makes its module's warnings say Cove cannot tell

`give_alone_names` stores the reading's error in `Context::unreadable[line]`. In `report_finding`'s `NotVisible` case ([src/sema/names.cpp:170](src/sema/names.cpp#L170)), when one of the module's own lines (`own_import`) has an error there, the warning is:

```text
needy.cove:5:1: warning: Cove cannot tell whether 'count_t' is visible here: 'needy.h' may declare it alone, but does not compile alone: needy.h:6: unknown type name 'lower_t' (spec 2.4)
```

in place of the usual `'count_t' is not visible here; module 'lower' imports …`. It applies to every name the module cannot see, as Cove cannot tell which of them the header would declare alone.[^cannot-tell-broad] A line that is not guarded is never read alone, so a header that needs another one first and tests none of its macros, as `jpeglib.h` needs `stdio.h`, keeps today's exact warnings.

### `own_import` becomes a function of the header

`names.cpp` needs the shared plan's `own_import` ([src/sema/c_headers.cpp:2356](src/sema/c_headers.cpp#L2356)), which sits in the second anonymous namespace of `c_headers.cpp`. Its declaration, with its doc comment, moves to `c_headers.h`, and its definition stays where it is: the anonymous namespace is closed before it and opened again after it. `headers_source` ([src/sema/c_headers.cpp:2127](src/sema/c_headers.cpp#L2127)) is the precedent: a function of the header, between two anonymous namespaces, with its doc comment in `c_headers.h`.

### The header cache keeps its format, with one more line kind

A cache section writes every entry by its index (`context_section`), so the added names are lines of the existing forms. `Context::unreadable` is written as `cunreadable <line> <error>` lines after the `crelies` lines and read back in `read_entries`, the error being the rest of the line, as `cfile` reads its path. The files the alone reading read join `Context::files`, so the section lists them with their digests and a change to one reads the C file again. The key holds the digest of the `cove` executable (`reader_identity`), so the first run of the new compiler reads every C file again, and no version changes.

### Unused imports keep their rules

A name now visible through a module's own line counts as `ImportUses::c_name_use` counts any visible name, and `Context::relies` is unchanged. So `--warn-unused-imports` reports what it reported before, for `off_t` too. The case where a guard test keeps an import that nothing else needs is the later plan's (Decisions Made by the User, 4).[^relies-guard]

---

## Public API

`src/sema/c_headers.h`, in `Context` after `files` ([src/sema/c_headers.h:178](src/sema/c_headers.h#L178)):

```cpp
std::vector<std::string> unreadable;  // per header line: libclang's first error where its header, read alone as it
                                      // relies on another line's macro, does not compile (read_alone); else empty
```

`src/sema/c_headers.h`: `struct Import;` beside the forward declarations `struct Module;` and `struct CHeaderLine;` ([src/sema/c_headers.h:191](src/sema/c_headers.h#L191)), and after `find_in_c_file` ([src/sema/c_headers.h:206](src/sema/c_headers.h#L206)) the declaration of `own_import`, with the doc comment it has in `c_headers.cpp` today, which leaves the `.cpp`:

```cpp
/**
 * The import of `module` whose header is `line`'s, which makes the line the module's own also where a module below
 * imports the same header and owns the C file's line; null for none (spec 2.4).
 */
const Import *own_import(const Module &module, const CHeaderLine &line);
```

---

## Internal Structure

In the first anonymous namespace of `c_headers.cpp`, after `lines_in` ([src/sema/c_headers.cpp:276](src/sema/c_headers.cpp#L276)):

```cpp
/** What a header declares read alone, after the command line only (HeaderReader::read_alone). */
struct AloneRead {
    std::unordered_map<std::string, bool> keys;  // each name and tag its files declare: whether a private file does
    std::vector<std::string> files;              // the files it read, as libclang names them
    std::string error;                           // libclang's first error, when it does not compile alone
};
```

`HeaderReader` gets the member `std::unordered_map<std::string, AloneRead> _alone;  // read_alone's, by header` after `_visible_lines_of` ([src/sema/c_headers.cpp:538](src/sema/c_headers.cpp#L538)), and these declarations in place of `read_reliance`'s ([src/sema/c_headers.cpp:501](src/sema/c_headers.cpp#L501)):

```cpp
std::vector<size_t> read_reliance(CXTranslationUnit unit, const std::vector<CHeaderLine> &lines);
CXTranslationUnit alone_unit(CXIndex index, const std::string &source, std::string &error);
const AloneRead &read_alone(const CHeaderLine &line);
void read_alone_keys(CXTranslationUnit unit, const CHeaderLine &line, AloneRead &out);
void give_alone_names(size_t line, const AloneRead &alone, bool strict);
```

`read_reliance`, changed (its doc comment gains an `@returns`: every header line, of any module, whose reach so expands a macro of a file outside it, as a conditional of its files may have skipped what its header declares alone, as glibc's `unistd.h` skips `off_t` after `stdio.h` defined `__off_t_defined` (read_alone)):

```cpp
std::vector<size_t> HeaderReader::read_reliance(CXTranslationUnit unit, const std::vector<CHeaderLine> &lines) {
    auto judged = [&](size_t l) { return lines[l].module->in_source_root; };
    _out->relies.assign(lines.size(), {});
    std::set<size_t> guarded;
    // tops and definitions as today
    std::map<std::pair<CXFile, unsigned>, std::vector<CXFile>> macro_files_at;  // by the definition's file and offset

    // A file `from` of the reach relies on `files`: each outside a line's reach marks the line that brought it, for a
    // judged line, and makes a line that relies so on a macro a guarded one.
    auto rely = [&](CXFile from, const std::vector<CXFile> &files, bool macro) {
        for (size_t l : lines_in(_reaching_lines_of, from)) {
            for (CXFile file : files) {
                auto brought = _lines_of.find(file);
                size_t k = brought != _lines_of.end() ? brought->second.front() : lines.size();
                bool outside = std::ranges::count(lines_in(_reaching_lines_of, file), l) == 0 && k < lines.size() &&
                               k != l;

                if (outside && macro) {
                    guarded.insert(l);
                }

                if (outside && judged(l) && std::ranges::count(_out->relies[l], k) == 0) {
                    _out->relies[l].push_back(static_cast<uint32_t>(k));
                }
            }
        }
    };

    for (CXCursor top : tops) {
        CXFile from = file_of(top);
        CXCursorKind kind = clang_getCursorKind(top);

        if (kind == CXCursor_MacroExpansion && !lines_in(_reaching_lines_of, from).empty()) {
            // the definition, clang_getCursorReferenced(top); its file and offset by clang_getFileLocation; its
            // macro_files computed once per file and offset (macro_files_at)
            rely(from, files, true);
        } else if (kind != CXCursor_MacroDefinition && std::ranges::any_of(lines_in(_reaching_lines_of, from), judged)) {
            visit_references(top, [&](CXCursor declaration) { rely(from, {file_of(declaration)}, false); });
        }
    }

    // sort each relies list, as today
    return {guarded.begin(), guarded.end()};
}
```

A predefined macro's definition has no file, but `clang_getFileLocation` still gives its offset in the predefined text, so the map keeps different definitions apart.

`report_header_errors` ([src/sema/c_headers.cpp:2162](src/sema/c_headers.cpp#L2162)) gets a third parameter, `std::string *first = nullptr`: with it, nothing is reported, and the first error goes there as `<file's last path component>:<line>: <message>`; the return value is unchanged.

The reading alone, placed after `unsaved_c_files` and before `parse` ([src/sema/c_headers.cpp:2497](src/sema/c_headers.cpp#L2497)):

```cpp
/** Parse `source`, one header line's C file: the build's flags, the preprocessing record, no function bodies. */
CXTranslationUnit HeaderReader::alone_unit(CXIndex index, const std::string &source, std::string &error) {
    // clang_parseTranslationUnit2 with _path, _args, unsaved_c_files({_path, source}) and
    // CXTranslationUnit_DetailedPreprocessingRecord | CXTranslationUnit_SkipFunctionBodies;
    // error = UNPARSED_FLAGS for no unit, else empty; report_header_errors(unit, nullptr, &error) false: dispose,
    // return null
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

`declared_keys(parent, found)`, a free function template: for each child of `parent` (`visit_child`), recurse into a struct, union or enum; for a typedef, function, variable, enumeration constant, struct, union or enum, call `found(reference_key(child), file_of(child))`. `reference_key` ([src/sema/c_headers.cpp:878](src/sema/c_headers.cpp#L878)) gives `struct tm` for a named tag and an empty key for an anonymous one.

`read_alone_keys(unit, line, out)` sets `_own_file`, `_headers = 1` and `_lines_of` (`clear`, `clang_getInclusions(unit, visit_inclusion, this)`) for the alone unit, which `include_graph` reads, then `IncludeGraph includes = include_graph(unit);` and `FileLines visible; attribute_files(includes, {line}, is_private, visible);`. A key counts when it is not empty, does not start with `__`, and its file is one `_lines_of` gives line 0 (the header's, not the command line's): `out.keys[key]` becomes true if `visible` holds the file. It takes the keys of `declared_keys(clang_getTranslationUnitCursor(unit), …)`, then each `CXCursor_MacroExpansion` child in `_own_file` (the `#ifdef` lines) by its spelling and the file of `clang_getCursorReferenced`. Last, `note_contents(unit, file)` and `out.files.push_back(take(clang_getFileName(file)))` for each file of `_lines_of`. Its doc comment says that it overwrites the unit state of the C file being read (`_own_file`, `_headers`, `_lines_of`), which nothing reads after `read_reliance`.

`give_alone_names`, placed after `copy_c_name` ([src/sema/c_headers.cpp:2310](src/sema/c_headers.cpp#L2310)), which it calls. It takes the number of header lines from `_out->hidden`, as `read_alone` has overwritten `_headers`:

```cpp
void HeaderReader::give_alone_names(size_t line, const AloneRead &alone, bool strict) {
    size_t headers = _out->hidden.size();
    _out->unreadable.at(line) = alone.error;
    _out->files.insert(alone.files.begin(), alone.files.end());

    for (const auto &[key, through_private] : alone.keys) {
        CDeclarations &into = !strict || through_private ? _out->names.at(line) : _out->hidden.at(line);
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

In `parse`, `read_reliance(unit, lines);` ([src/sema/c_headers.cpp:2550](src/sema/c_headers.cpp#L2550)) becomes:

```cpp
for (size_t line : read_reliance(unit, lines)) {
    give_alone_names(line, read_alone(lines[line]), strict);
}
```

It stays after `read_macros`, so every entry holds its names and macros, and before the loop that copies `out.files` into `_record->files`, so the alone reading's files are in the section.

---

## Ordered Implementation Steps

1. **`src/sema/c_headers.cpp`, `read_reliance`.** Change it as in Internal Structure: `rely` takes `macro` and looks at every line that reaches `from`, adding to `Context::relies` for judged lines only; macro expansions are looked at for every reached file, through `macro_files_at`; declarations for files a judged line reaches, as today; return the guarded lines. Update its declaration and its doc comment. In `parse`, the call stays `read_reliance(unit, lines);`, its result unused until step 4 writes the loop. Check: build, then the `crelies` lines of a cold `tests/std` check's `build/debug-test/c/cove-c-headers.cache` and of each diagnostics test's cache are the same as with `BASE`'s compiler (Verification, item 3).
2. **`src/sema/c_headers.cpp`, `report_header_errors`.** Add the `first` parameter (Internal Structure) and its line in the doc comment. Check: `grep -n 'report_header_errors(' src/sema/c_headers.cpp` shows the existing callers unchanged.
3. **`src/sema/c_headers.h` and `own_import`.** Add `Context::unreadable`, `struct Import;` and the `own_import` declaration (Public API). In `c_headers.cpp`, delete `own_import`'s doc comment, put `} // namespace` and a blank line before its definition and a blank line and `namespace {` after it. Update `Context::names`' and `hidden`'s comments to say they also hold what a line's header declares alone (`give_alone_names`). Check: `grep -c 'own_import' src/sema/c_headers.h` is 1.
4. **`src/sema/c_headers.cpp`, the reading alone.** Add `AloneRead`, `_alone`, the member declarations, `alone_unit`, `defined_probes`, `declared_keys`, `read_alone` and `read_alone_keys` as in Internal Structure, after `unsaved_c_files` and before `parse`; add `give_alone_names` after `copy_c_name`; write `parse`'s loop. In `read_exports`, after `entry->second.hidden.resize(lines.size());` ([src/sema/c_headers.cpp:2383](src/sema/c_headers.cpp#L2383)), add `entry->second.unreadable.resize(lines.size());`. Update the `HeaderReader` class comment ([src/sema/c_headers.cpp:399](src/sema/c_headers.cpp#L399)): a line whose files rely on another line's macro also gets what its header declares alone (read_alone), which a conditional may have skipped.
5. **`src/sema/c_headers.cpp`, the cache.** In `context_section`, after the `crelies` loop ([src/sema/c_headers.cpp:3037](src/sema/c_headers.cpp#L3037)), write `cunreadable <line> <error>` for each non-empty `Context::unreadable` entry; in `read_entries`, before the `crelies` branch ([src/sema/c_headers.cpp:2777](src/sema/c_headers.cpp#L2777)), read `cunreadable` with `in.read(index); in.skip(); context.unreadable.at(index) = in.line();`. Check: `grep -c cunreadable` of the cache that step 8's `c_header_guarded` writes is 2, one for `needy`'s C file and one for `main`'s, which holds `needy.h` too but not as `main`'s own line, so `main` gets no cannot-tell warning.
6. **`src/sema/names.cpp`, `report_finding`.** Add a file-local helper above `report_finding` ([src/sema/names.cpp:162](src/sema/names.cpp#L162)), `size_t unreadable_own_line(const Module &module)`, with a doc comment: the index of the first of `module.c_file_lines` with `own_import(module, line) != nullptr` and a non-empty `module.c_context->unreadable[i]` (with `module.c_context` not null), else `module.c_file_lines.size()`. At the start of the `NotVisible` case, when it gives a line, issue the warning of Architecture Decisions and `break` instead of the usual warning.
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

**`c_header_shared_transitive`** (the shared plan's test, `--c-visibility transitive --cflag -D_POSIX_C_SOURCE=200809L`): the comment of its `off_t` line, line 10, becomes `// unistd.h declares it alone, so it is visible, though stdio.h's came first`, and `expected.txt` loses its first line, `main.cove:10:5: warning: 'off_t' is not visible here; module 'lower' imports "stdio.h" but does not export it: …`. Its `ptrdiff_t` and `need_b_value` lines stay: `unistd.h` read alone declares neither, as it asks `stddef.h` for `size_t` and `NULL` only. Its line 1 to 3 comment stays true.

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

| Case | Before (`BASE`) | After |
|---|---|---|
| `count_t`, `LIMIT`, `struct span` in `main` (own `own.h`) | three warnings naming module `lower` | none |
| `count_t` in `user`, through `exporter`'s `export c "own.h"` after its own `lower.h` | `module 'exporter' imports "lower.h" but does not export it` | none |
| `count_t` in `needy` (`needy.h` does not compile alone) | `module 'lower' imports "lower.h" but does not export it` | `Cove cannot tell whether 'count_t' is visible here: …` |

**By hand, with glibc** (`lower.cove` imports `stdio.h`, `main.cove` imports `lower` and `unistd.h` and uses `off_t`, `ssize_t`, `SEEK_SET` and `size_t`, with `--cflag -D_POSIX_C_SOURCE=200809L`):

| Visibility | Before (`BASE`) | After |
|---|---|---|
| transitive | `off_t`, `ssize_t`, `SEEK_SET`: `module 'lower' imports "stdio.h" but does not export it` | no warning |
| strict | the same three, and `size_t` | only `'size_t' is not visible here: '__stddef_size_t.h' declares it, which 'unistd.h' includes but does not make visible (spec 2.4)` |

The same inside one module, `ex.cove` with `import c "stdio.h"; import c "unistd.h"; export c "unistd.h";` and `main.cove` importing `ex` and using `off_t`: before, `module 'ex' imports "stdio.h" but does not export it` in both modes; after, no warning.

**Unchanged:** every other existing `tests/diagnostics` expectation, the shared plan's `c_header_shared_strict` included, and `cove check --tests` in `tests/std` prints no warning.

---

## Verification

1. **Size.** With `BASE` the commit the branch starts from: added code lines, `git diff BASE -- src/ | grep '^+[^+]' | grep -cvE '^\+\s*(//|/\*|\*|$)'`, at most 185; all added lines, the first column of `git diff --numstat BASE -- src/` summed, at most 280.
2. **Grep.** `grep -c 'guarded-declaration-visibility. is to give' .agents/ssot/c-headers.md` prints 0 (the known-gap line is gone); `grep -n 'own_import' src/sema/c_headers.h` shows the declaration.
3. **Reliance unchanged.** Release builds of `BASE` and the branch: for a cold `cove check --tests` of a copy of `tests/std` and a cold `cove emit` of each diagnostics test, `grep '^crelies' <cache> | sort` is the same for both.
4. **Tests.** Step 8, and `tests/project/test_c_visibility.sh`, `test_c_header_cache.sh`, `test_c_headers.sh`, `test_c_names.sh`, `test_c_probe.sh`, `test_index.sh`, `test_module_c_files.sh`, `test_unseen_c.sh`, `test_check.sh`, `test_extract.sh` and `test_query.sh`, as `tests/run.sh` runs them (a fresh copy of `tests/project/fixture`, `COVE` set). All pass unchanged. The full suite (`make test`) runs through the user's guard, by the user.
5. **Timing.** Release builds of `BASE` and the branch, the script of Addendum: Measurements, under `flock`: (a) the glibc case above as a scratch project, 7 cold and 7 warm runs of `cove check`; (b) a copy of `tests/std`, at least 3 rounds of a cold and a warm run of `cove check --tests`, alternating the builds. The branch's cold median of (b) must be within 4% of `BASE`'s and its warm median within 3%, or one 10 ms tick of `/usr/bin/time`, whichever is larger. A larger difference stops the implementation for review. Record the medians and the cache sizes in the plan's implementation notes.

---

## Documentation Impact

- **`docs/spec.md`, 2.4, second bullet ([docs/spec.md:118](docs/spec.md#L118)).** After "Every `#include` counts, also one an include guard skips, so a header makes visible its names even when a module it imports, or another of its module's headers, included it first." add: "So does a declaration that a header repeats under a conditional of its own: a header makes visible what it declares read alone, after none of the C file's other headers, so with glibc `import c "unistd.h";` brings `off_t` and `SEEK_SET` also after a module it imports read `stdio.h`, whose copies come first. Where such a header does not compile alone, as one that needs another header included before it, a name the module cannot otherwise see warns that Cove cannot tell whether the header declares it: `Cove cannot tell whether 'count_t' is visible here: 'needy.h' may declare it alone, but does not compile alone: …`." In the transitive sentence that follows, after "every `#include` counting here too", add "and what it declares alone".
- **`docs/rationale.md`, C headers ([docs/rationale.md:459](docs/rationale.md#L459)).** In Why, after "Every `#include` counts, also one an include guard skips, so what a header makes visible does not depend on which module included a shared sub-header first.", add: "A header that repeats a declaration under its own `#if`, as glibc repeats `off_t`, makes it visible too: Cove reads such a header once more alone, so what a header makes visible does not depend on what was read before it." In Cost ([docs/rationale.md:463](docs/rationale.md#L463)), add the branch's measured cold cost on `tests/std` (about 0.2 s, 1.5%, of a cold `cove check --tests`) and that warm builds read the result from the cache. In Not chosen ([docs/rationale.md:465](docs/rationale.md#L465)), add: "- Reading each module's own headers together, without its imports' headers: a module's C file is shared by every module with the same headers, and a header read alone answers for every module and C file that includes it, also inside one module, for `export c`."
- **`docs/build.md`, The C header cache ([docs/build.md:929](docs/build.md#L929)).** After "libclang parses them twice for each distinct module C file, …", add: "; a header whose files use a macro that another header of the C file defines, as glibc's `unistd.h` tests `stdio.h`'s, is parsed twice more, alone, once a run". In the list of what must be unchanged, "the content of every file those headers include, directly or not, as libclang read it" gains ", alone too".
- **`ARCHITECTURE.md`, step 6 ([ARCHITECTURE.md:10](ARCHITECTURE.md#L10)).** After the sentence on `Context::relies`, which ends "unused imports keeps the pairs whose relied line is another module's.", add: "`read_reliance` also returns every line, of any module, whose reach expands a macro that a file outside it defines, which a header line brought (each definition's `macro_files` kept once, `macro_files_at`); each such line's header is read alone, after the command line's lines only, once a run per header (`read_alone`, `_alone`, `AloneRead`: two parses, `alone_unit`, the second with an `#ifdef` per macro the first found its files define, `defined_probes`, so the preprocessing record references the definition still in effect; the keys of its declarations, `declared_keys`, with whether a file it reaches through private files declares them, `read_alone_keys`), and each key the C file declares through another line joins the line's names, or with strict visibility its hidden names where no private file declares it, as the record the C file holds (`give_alone_names`); a header that does not compile alone gets libclang's first error (`report_header_errors`' `first`) as `Context::unreadable`, written as `cunreadable` lines, and `report_finding` then warns that Cove cannot tell for each name its module cannot see, when the line is the module's own (`own_import`, declared in `c_headers.h`). The alone reading's files join `Context::files`."
- **`.agents/ssot/c-headers.md`.**
    - Known gaps: delete line 41, the one for a declaration a module's own header skips under its own `#if`.
    - Plan choices: add after the "Shared sub-headers" bullet (line 34): "Guarded declarations (`plans/implemented/guarded-declaration-visibility.md`, 2026-12-07): a header line whose files expand a macro another header line's files define (`read_reliance`'s guarded lines) gets what its header declares read alone, after the command line only, once a run per header, two parses, macros by `#ifdef` probes after the header; each key the C file declares through another line joins the line's names, or hidden names under strict visibility where no private file declares it, as the C file's own record; `__` names excluded; a header that does not compile alone makes each name its module cannot see warn that Cove cannot tell (`Context::unreadable`, `cunreadable` cache lines; the user's decision of 2026-12-07); every line that relies so is read, also one whose reading changes nothing (`read_reliance` places a cursor by its file, so `stddef.h`'s `__need_` macros make most glibc lines guarded); cost about 1.5% of a cold `tests/std` check, none warm."

---

## Potential Challenges

- **`read_alone_keys` overwrites `_own_file`, `_headers` and `_lines_of`.** Nothing in `parse` reads them after `read_reliance` returns; keep the loop of step 4 the last use of the C file's unit state, and say so in the comment. This is also why `give_alone_names` counts the header lines by `_out->hidden.size()`.
- **A key in a file of the command line's.** `read_alone_keys` counts only files `_lines_of` gives line 0, so a `-include` flag's file and the in-memory file's `-D` lines are skipped, as `entries_of` puts them in `COMMAND_LINE`.
- **The reliance change could alter `Context::relies`.** Verification item 3 compares the `crelies` lines; a difference stops the implementation for review, as the change must keep them.
- **libclang reports a fatal error for a header found only through the C file's other headers' include paths.** The alone C file is the in-memory file `_path` beside `cove_types.h`, like the module's, with the same `_args`, so quoted and angled includes resolve the same way; a header that does not resolve alone is an ordinary error of the reading and gives the cannot-tell warning.
- **The budget is tight.** The prototype used 184 of the 185 added code lines. Moving `own_import`'s definition instead of closing the anonymous namespace around it costs 3 lines more, past the budget; follow the namespace split.

---

## Questions for the User

Answered. The one question of the earlier draft, whether a guard test should keep counting as reliance for unused imports, was answered on 2026-12-07 with option (b): a later plan of its own, written after this one is implemented (Decisions Made by the User, 4).

---

## Critical Files

- [src/sema/c_headers.cpp](src/sema/c_headers.cpp), as plan `shared-sub-header-visibility` leaves it at `8b59241d`: `IncludeGraph` (258), `FileLines` and `lines_in` (273, 276), `HeaderReader` (the class comment at 399, the class at 408, members at 515-554), `reference_key` (878), `is_private` (1087), `visit_inclusion` and `note_inclusion` (1094, 1102), `entries_of` (1176), `note_contents` and `visit_child` (1356, 1363), `children_of` (1370), `include_graph` (1443), `attribute_files` (1502), `file_of` and `macro_files` (1536, 1547), `read_reliance` (1575), `headers_source` (2127, the precedent for `own_import`'s place), `report_header_errors` (2162), `copy_c_name` (2310), `own_import` (2356), `read_exports` (2369), `context_source` (2449), `unsaved_c_files` (2482), `parse` (2497), `read_entries` (2720, `crelies` at 2777), `context_section` (2991, `crelies` at 3037), `assert_file` (3101, the precedent), `find_in_c_file` (3720).
- [src/sema/c_headers.h](src/sema/c_headers.h): `CDeclarations` (133-160), `Context` (172), `find_in_c_file` (206), `headers_source` (252).
- [src/sema/names.cpp](src/sema/names.cpp): `report_unknown` (142, the precedent for "Cove cannot tell whether …"), `report_finding` (162).
- [src/sema/unused_imports.cpp](src/sema/unused_imports.cpp): `c_name_use` (222), `relied_on` (386), which this plan leaves alone.
- [plans/implemented/shared-sub-header-visibility.md](plans/implemented/shared-sub-header-visibility.md): `attribute_files`, `_reaching_lines_of`, `_visible_lines_of`, `lines_in`, `own_import`, its two diagnostics tests, and its Implementation Notes on the per-entry include graph.
- [.agents/ssot/c-headers.md](.agents/ssot/c-headers.md) (known gaps 41 and 42) and [.agents/ssot/unused-imports.md](.agents/ssot/unused-imports.md) (known gap 21, cursors placed by file).

---

## Non-Goals

- **Unused imports and `Context::relies`.** Unchanged; the guard-test case is the later plan's (Decisions Made by the User, 4).
- **Placing `read_reliance`'s cursors in their entries.** It would make fewer lines guarded, as `stddef.h`'s `__need_` expansions would count only for the line whose entry they are in, but it is the restructuring the unused-imports gap of [.agents/ssot/unused-imports.md:21](.agents/ssot/unused-imports.md#L21) names, and here it would only save readings whose result adds nothing.
- **Reading only the lines whose reading adds a name.** Whether a skip happened is not in libclang's record per inclusion of a shared file, so every guarded line is read; the cost is measured instead.
- **Narrowing "cannot tell" to the names a header might declare.** It would need the text of the skipped regions parsed; a header that tests another line's macro and does not compile alone is rare, and the warning stays true.
- **Names starting with `__`.** They stay with the line that first brought their file.

---

## Addendum: Measurements

Release builds (`make PROFILE=release`, clang 20) of `8b59241d` (B) and of this plan's prototype on it (C), each with its own `lib/`, on a 24-thread x86-64 WSL2 machine under the shared build lock, 2026-12-08, user plus system CPU time of `/usr/bin/time`, the `build` directory removed for a cold run and a warm run right after it. The script is `pair.sh` of the prototype's scratch directory: per round, B's cold and warm run, then C's.

**`tests/std`, `cove check --tests` in a copy, five paired rounds:**

| Round | B cold | C cold | B warm | C warm |
|---|---|---|---|---|
| 1 | 15.03 s | 15.17 s | 0.53 s | 0.54 s |
| 2 | 14.85 s | 15.07 s | 0.52 s | 0.52 s |
| 3 | 14.87 s | 15.16 s | 0.52 s | 0.52 s |
| 4 | 15.16 s | 15.10 s | 0.52 s | 0.53 s |
| 5 | 14.92 s | 15.14 s | 0.53 s | 0.53 s |
| Median | 14.92 s | 15.14 s | 0.52 s | 0.53 s |

Cold: +0.22 s (+1.5%); per-round differences -0.06 to +0.29 s. The earlier draft's prototype, on a per-file prototype of the shared plan, measured +0.37 s (+2.3%); the run-to-run noise of these measurements is about ±0.5 s. Warm: one 10 ms tick. Cache: 36,374,960 bytes (B) against 36,388,743 (C), +13.8 KB; no `cunreadable` line, so every guarded header std reaches compiles alone. The nine `crelies` lines were the same in both caches, and C's check printed no warning.

**The glibc case (`lower` imports `stdio.h`; `main` imports `lower` and `unistd.h`, `-D_POSIX_C_SOURCE=200809L` in `[build]`), `cove check`, seven paired rounds:** CPU 0.05 to 0.06 s cold and 0.01 to 0.03 s warm for both, at the 10 ms resolution of `/usr/bin/time`. Cache: 306,166 bytes against 306,819.

**Diagnostics tests:** the `crelies` lines of all 120 tests' caches, 60 in all, were the same for B and C; C's caches hold two `cunreadable` lines, both `c_header_guarded`'s.

**Size of the prototype against `8b59241d`:** 184 added and 16 removed code lines, 270 added lines in all (`c_headers.cpp` 238 added, 166 code, 16 code removed; `c_headers.h` 10, 3; `names.cpp` 22, 15). Moving `own_import`'s definition next to `find_in_c_file`, as the earlier draft planned, came to 187; closing the anonymous namespace around it, as `headers_source` is, saves the difference.

---

## Notes

[^per-line]: The brief proposed reading a module's own headers together, without the lower modules' headers. A module's C file, and its `Context`, is shared by every module with the same header list, and which lines are a module's own differs between those modules, so that reading would need a result per module and a cache of its own. Reading each guarded header alone gives one result per header for every C file and module that includes it, fits the context's entries, which the cache already keeps, and also answers the case inside one module, where `export c "unistd.h"` after the module's own `stdio.h` did not pass on `off_t`. Spec 2.4 already says a header makes visible its names "even when a module it imports, or another of its module's headers, included it first". The cost of the per-header reading is that a header needing an earlier header of its own module does not compile alone; that only matters for a guarded line, where the warning says Cove cannot tell.

[^reliance-same]: The shared plan already made `read_reliance` read `_reaching_lines_of` instead of a walk of its own, so the change here is which expansions it looks at. Before, it skipped a cursor whose file no source-root line reaches, and only source-root lines got reliance. After it, macro expansions are looked at in every reached file, as a library module's line can be guarded too (the `nmmintrin.h` case of the shared plan was std's), while `visit_references`, the costly part, still runs only for files a source-root line reaches. The memo of `macro_files` per definition keeps the extra expansions cheap: in the earlier prototype, without it, the guard detection cost about 0.5 s of a cold `tests/std` check.

[^by-file]: `read_reliance` places each cursor by its file, not by the entry the shared plan's include graph tells apart, so an expansion in `stddef.h`'s entry that `unistd.h` opened counts for every line whose header reaches `stddef.h`. That makes extra lines guarded, never fewer: a guarded line is read alone and gets only what its header declares alone, so the answer stays exact, and the cost is measured with it.

[^keys-only]: Reading the alone C file through `parse`, as a context of one line, was not chosen. It would register the tags of definitions the program's C files never read (`tag_of`: a later definition of a tag is a distinct TagInfo and joins `_definitions`, which the incomplete-tag error lists), add their macros to `Program::c_macros`, which the backend's guards read, and run the macro probes. Unless those contexts were also written to the cache, a warm run would differ from a cold one. Recording keys and copying the C file's own records has none of these effects.

[^two-parses]: libclang's preprocessing record keeps a `#define` after a later `#undef` of the same name, and records no `#undef`, so a macro a header defines and then removes, as a helper macro `#define ENTRY(x) …` / `#undef ENTRY`, would count as defined. An `#ifdef` of a defined macro is recorded as an expansion referencing the definition in effect (clang's `PreprocessingRecord::Ifdef`), and of an undefined one not at all, so the probes after the header tell which macros are still defined, and by which file. The names have to be known before the second parse, hence the first. Both parses skip function bodies.

[^c-files-record]: A name the alone reading declares that the C file does not declare is not added: the module's generated C includes the C file, not the alone reading, so such a name does not exist there. A key both declare is the C file's declaration, as the C compiler sees it; its `CName` keeps the place of that declaration, `stdio.h:64` for `off_t`, which hover and go-to-definition show.

[^cannot-tell-broad]: Narrowing it to the names of the lines whose macros the header tests is not exact: a guard can test one line's macro and skip a name that a third line declares. The rule as chosen is true for every name it covers, and it covers no module whose own guarded headers all compile alone.

[^relies-guard]: `--warn-unused-imports` already kept the lower import in the `off_t` case through `Context::relies` (the guard test), and keeps it now. With the alone readings the information to make that exact exists for the lines read alone: a line whose header compiles alone relies on another line's macro only for the names its C-file entry holds that its alone reading lacks. The later plan uses it.

[^timing]: Measured with release builds of `8b59241d` and of the prototype on it, user plus system CPU time; see Addendum: Measurements.

---

## Implementation Notes

**Started from the prototype.** The source change is the one of the prototype the Overview measures, reviewed as new code, with these differences: `context_section` writes `cunreadable` with an `if`, as its `crelies` neighbour does, instead of a conditional expression; `parse`'s loop has the blank line before it that the conventions ask for; and the `HeaderReader` class comment says that a guarded line also gets what its header declares alone (step 4), which the prototype left out.

**Context's comments (step 3).** The plan asks to update the comments of `Context::names` and `Context::hidden`. Rewriting those member lines counts them as added code, which took the size to 187 of 185, so the note went into `Context`'s doc comment instead, which says the same in comment lines only.

**Hidden names dropped (audit round 1, finding 2).** The plan put a key that the alone reading found only through a file that is not private into the line's hidden names under strict visibility. The record copied there is the C file's, from another line's file. So the hidden-name warning, `'count_t' is not visible here: 'lower.h' declares it, which 'own.h' includes but does not make visible`, named a file that `own.h` never includes, where the base printed the true `module 'lower' imports "lower.h"` warning. `give_alone_names` now gives only the line's `names`, and under strict visibility only keys a private file declares alone. Invariant restored: a line's hidden entry holds only declarations of files its header reaches in the C file. That entry is read by `find_in_c_file` (`CFileDeclaration::hidden`) and `where_to_find`'s "includes but does not make visible" warning, which names the declaring file as one the line includes; nothing else writes it now. The plan's own glibc case is unchanged, since `size_t` was in `unistd.h`'s hidden names already (Architecture Decisions, the table's third row). A new diagnostics test, `c_header_guarded_indirect`, pins the base's warning for that layout: `indirect.h` includes the non-private `count.h` only where `lower.h` has not defined `COUNT_DEFINED`. It fails with the round-1 code and passes with the base's. It is a test of its own, not part of `c_header_guarded`, because there `exporter` passes on `count_t` through `own.h`, and a module that exposes a name takes precedence in the warning (`where_to_find`'s `finding_exposer`), which hides the hidden-name message. The change keeps the code line count, and its longer doc comment brings the lines in all to 280 of 280.

**Tests added (audit round 1, finding 3).** `main.cove` of `c_header_guarded` uses `lower_t`. `main`'s C file holds `needy.h`'s unreadable line, which is not `main`'s own, so the test pins that the cannot-tell warning needs an own line: `lower_t` gets the usual warning. `tests/project/test_c_header_cache.sh` replays `c_header_guarded` cold and warm with its other diagnostics tests. This covers the `cunreadable` lines, the names added by the alone reading and its files in the section.

**Expansions placed in their include entry (audit round 1, finding 1; the user's decision of 2026-12-08).** `read_reliance` placed each macro expansion by its file, as footnote [^by-file] and the Non-Goals chose, so clang's `stddef.h` and `stdarg.h`, which expand `stdio.h`'s `__need_` macros in the entries `stdio.h` opened, made every line that reaches them guarded. A guarded header that does not compile alone, as one that needs `stdio.h` first (readline's `readline.h`, or `mylog.h` holding `#include <stddef.h>` and `void log_to(FILE *f, size_t n);`), then turned every warning of its module into "Cove cannot tell", where the base gave the exact warning with the import fix. The user chose the structural fix and raised the budget to about 220 code lines ("Go with (a), 220 is fine"). `include_graph`, which already walks the `#include` directives in the order the preprocessor met them, now walks the macro expansions with them (`visit_include_directive` collects both) and places each in its file's first entry where its location lies there, else in the latest entry of its file, as it places directives (`IncludeGraph::expansions`). `attribute_files` also gives each entry the lines that reach it (`entry_lines`), and `read_reliance` counts an expansion for those lines. Invariant: an expansion counts for exactly the lines whose header reaches the entry it lies in, where the preprocessor expanded it with that entry's macros; a file entered again while it is still open puts the expansions after that entry in the latest entry, the re-entry case `.agents/ssot/c-headers.md` already records for directives. Readers: the guarded lines (`give_alone_names`) and `Context::relies` (unused imports, `relied_on`), which share `rely`.

**`Context::relies` moved with it.** The coordinator relayed the user's condition: move `Context::relies` to per-entry placement in this change only if it reuses the same code, with nothing but test and output changes. It does: one `rely` lambda serves both, and keeping relies by file would have needed a second walk. Declarations stay placed by file, as libclang does not promise their cursors in order with the preprocessing record's directives, and the unused-imports gap line now says so. The plan's Verification item 3 (`crelies` unchanged) no longer holds by design. Over the 122 diagnostics tests, the caches hold 20 `crelies` lines against the base's 63, in 14 tests, with every expected output unchanged. Two tests are new. `c_header_needs_first` (strict) pins the exact warnings for a header that needs `stdio.h` first and includes `stddef.h` and `stdarg.h`; it fails with the round-1 code. `c_header_entry_reliance` pins that an import a header relied on only through another module's entry of a shared header is now reported unused; the base keeps it. By hand, `import std::string; import c "immintrin.h";` now reports `std::string` unused, the case the unused-imports gap line named.

**Only a conditional guards a line (audit round 2, finding 1).** Round 2 found the same cannot-tell symptom from a second cause. A line was guarded by any expansion of another line's macro, but a header that only uses such a macro cannot have skipped anything. That covers a library's export macro from its config header (`#define API extern` before `API int foo(void);`), `NULL` in gawk's `gawkapi.h`, which needs `stddef.h` first, and `BUFSIZ` in a struct. Line 46 of the plan says the same: only a conditional can skip a declaration. `on_conditional_line` now tells whether an expansion lies on an `#if`, `#ifdef`, `#ifndef` or `#elif` line, also one a backslash continues. libclang's preprocessing record does not say which directive an expansion belongs to, so it reads the expansion's line in the file's text (`clang_getFileContents`). Only such an expansion makes a line guarded, and `Context::relies` keeps every expansion, as before. Invariant: a line is read alone only when an entry it reaches tests another line's macro in a conditional, the one way that entry can have skipped what its header declares alone; the guarded lines are read only by `parse`'s loop over `give_alone_names`. `c_header_needs_first` gains `config.h` and `foo.h`, which fail with the round-2 code. `c_header_guarded` gains `cont.h`, whose only test of `lower.h`'s macro, `CONT_DEFINED`, is on a continued `#if` line, which pins the continuation: the base warns that `cont_t` is not visible.

**Gaps recorded (audit round 2, finding 2).** A file whose include guard does not cover all of it is entered again. Its first entry's expansions are now placed in that entry, while its declarations stay placed by file. So a line that reaches only the later entry misses two things. First, a reliance: with `#define BAR 1` before `#if BAR` in a header of another module, a module that uses the name is told that import is unused. Second, the alone reading of a test in the first entry. The layout is rare, so under the stopping rule it gets a gap line each in `.agents/ssot/unused-imports.md` and `.agents/ssot/c-headers.md`, not code. Placing declarations in their entries too would close both.

**Size.** The branch adds 233 code lines in `src/` and removes 28. That is 13 past the budget of about 220 the user set on 2026-12-08: `on_conditional_line` takes 17 of them, and nothing could be cut without losing exactness. It adds 358 lines in all against the plan's 280, a figure the user did not raise; the lines over are comments and blank lines, mostly the doc comments of the per-entry walk and of `on_conditional_line`. Both overruns need the user's agreement.

**Timing (Verification item 5).** Release builds of `8b59241d` (B) and of the branch (C), 2026-12-08, under the shared build lock with no other `tests/run.sh` running, user plus system CPU time of `/usr/bin/time`, the script of Addendum: Measurements. On a copy of `tests/std`, `cove check --tests`, three paired rounds: cold 15.69, 15.80 and 15.99 s for B against 15.97, 16.01 and 16.06 s for C, medians 15.80 against 16.01 s (+0.21 s, +1.3%, within the plan's 4%). Warm: medians 0.55 against 0.54 s, within one 10 ms tick. Cache: 36,374,960 bytes against 36,382,575 (+7.6 KB), with no `cunreadable` line; the check prints no warning. On the glibc case, `cove check`, seven paired rounds: 0.05 to 0.07 s cold and 0.02 to 0.03 s warm for both, at the timer's 10 ms resolution, cache 306,166 against 306,806 bytes.

**`crelies` (Verification item 3).** It no longer holds by design (see above). On `tests/std` the cache holds 4 `crelies` lines against the base's 9: line 17 no longer relies on lines 3, 7, 10, 13 and 14, as the expansions behind them now count for the entries that other lines' headers opened, the only change to what `rely` is given. `cove check --tests --warn-unused-imports` reports the same one finding with both builds (`hash_test.cove:8:35`, a listed `Error`).
