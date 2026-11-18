---
depends-on: [c-header-macros, c-struct-features]
---

# C Header Cache — Implementation Plan

## Overview

Phase 5 of [c-header-import.md](plans/implemented/c-header-import.md). Every `cove build`, `run` and `emit` reads the `import c` headers through libclang, once per *header context*: the in-memory C file a module's headers are read in, which holds the headers of every module it imports and then its own, read with strict or transitive visibility. After [c-header-macros.md](plans/c-header-macros.md), each context is parsed twice (once for the declarations, once for the macro probes). This plan keeps what a run read in one file, `cove-c-headers.cache`, in the directory of the generated C (`build/<profile>/c/` in a project, `cove-out/` or `-d DIR` for a single file). The next run reads that file instead of calling libclang when nothing the reading depends on has changed.

All the work is in the header reader, [src/sema/c_headers.cpp](src/sema/c_headers.cpp), plus a digest helper that moves out of [input_digest, src/backend/cc.cpp:100](src/backend/cc.cpp#L100) into [src/support/source.cpp](src/support/source.cpp) so that both use it. The driver, the checker and the generated C do not change. A run that reads the cache gives exactly what parsing would give, so no language behaviour changes and the spec is untouched.

Measured on this machine with a prototype of this plan (release build, on `main` before phase 3; see `## Addendum: Measurements`):

| Program | `main` | Cache read | Cache missing (first run) | Expected after phase 3, without the cache |
|---|---|---|---|---|
| `tests/run/std_libc` (one context) | 30 ms | 17 ms | 36 ms | about 45 ms |
| six modules, each `import std::libc;` and one own header (7 contexts) | 107 ms | 23 ms | 118 ms | about 210 ms |
| the same project, `cove build` with nothing to compile | 118 ms | 27 ms | | |
| `import c "Python.h";` | 66 ms | 18 ms | | about 115 ms |
| `import c "gtk/gtk.h" pkg "gtk+-3.0";` | 203 ms | 43 ms | 226 ms | about 370 ms |

**Budget: `src/` grows by at most 240 lines in total and at most 205 lines of code** (insertions minus deletions, counted with `git diff --numstat main -- src`; code lines are lines that are neither blank nor comments, braces included). The prototype measured 239 and 206 on `main`; phase 3's `CDeclarations::macros` map lets the three kinds of names share one loop each way, about 9 lines less. About 222 of the lines are in `c_headers.cpp`, 19 in `support/source.{h,cpp}`, and `cc.cpp` shrinks by 6. Tests and docs are extra: one new project test and edits to `docs/build.md`, `CLAUDE.md` and `NOTES.md`. This is the largest frontend budget so far; it buys a 2–8 times faster frontend on every run that does not change a header.[^worth-it]

---

## Architecture Decisions

### Requirements from the user and the earlier plans

1. *(c-header-import.md, phase 5)* Cache parsed headers only if measured to matter. Measured: see the table above.
2. *(c-header-macros.md, user decision 2, 2026-11-17)* The second parse of phase 3 costs time "until the header cache of phase 5". This plan is that cache.
3. *(this plan's brief)* Invalidate by content digest, as [incremental-staleness.md](plans/implemented/incremental-staleness.md) does, never by modification time, because the WSL2 clock steps back. Strict and transitive readings must never be mixed up.

### One cache file holds the whole run, read all or nothing

The cache file is a snapshot of everything the reader produced in the last run that read the headers successfully: each context's names per header line (`HeaderReader::_parsed`), every C tag with its members, and `Program::c_macros`. It has two checks. The first is the *key*, a digest of everything that decides what the parses give, apart from file contents. The second is a digest of the contents of every file the parses read. If both match, `load_cache` fills `_parsed`, the tags and `c_macros` before the module loop of `read_c_headers`, `read_exports` then finds every context in `_parsed` and parses nothing, and the rest of `read_c_headers` runs unchanged. If either differs, every context is parsed as today and `save_cache` writes the file again.[^all-or-nothing]

This follows three precedents. `obj/<module>.sum` keeps a digest of the contents of every input of an object and compares it on the next build ([input_digest and object_is_stale, src/backend/cc.cpp:100](src/backend/cc.cpp#L100)). `obj/command` keeps a stamp that, when it differs, rebuilds everything ([command_stamp, src/backend/cc.cpp:229](src/backend/cc.cpp#L229)). `_parsed` already caches the result of each context within a run, keyed by its header list ([read_exports, src/sema/c_headers.cpp:487](src/sema/c_headers.cpp#L487) on `main`). The file format is new: the codebase stores no semantic data on disk, so there is no format to follow.

### The key and the file list

| Input | Kept as | Why it matters |
|---|---|---|
| libclang's version (`clang_getClangVersion`) | part of the key | predefined macros, parsing |
| the content of the running `cove` (`/proc/self/exe`) | part of the key | what the reader records, and the file format |
| libclang's arguments (`HeaderReader::_args`: the C compiler's flags, including `-I <c dir>`, package flags and `--cflag`s, then `-w`) | part of the key | include search, `-D` macros |
| each distinct context's key text, in the order the modules read them (`file_headers`' header list, after an empty line for a strict context) | part of the key | header order, strict or transitive |
| the path and content of every file any parse read (`clang_getInclusions`) | a list of paths and one digest | header edits, also of headers included indirectly |

Each part of the key is written after its length and the whole is hashed with `std::hash`, as `input_digest` does, so the key is one decimal number on the cache file's first line. The digest of the cove executable is what keeps a cache from another build of cove from being read, so the format needs no version number.[^exe-digest]

| Change between two runs | Key | Files digest | Second run |
|---|---|---|---|
| none, or only `.cove` code below the import section | same | same | reads the cache |
| `_cfg.h`, which `cfg.h` includes, edited | same | differs | parses every context |
| `--cflag -DKEEP` added | differs | (not checked) | parses every context |
| `--c-visibility transitive` given | differs: the context's key loses its leading empty line | (not checked) | parses every context |
| a module with a header of its own added | differs: one more context | (not checked) | parses every context |
| `cove` rebuilt | differs | (not checked) | parses every context |

### The cache lives beside the generated C, under the reader's own file name

The file is `<c_dir>/cove-c-headers.cache`, next to the in-memory file name `cove-c-headers.c` that libclang already sees there ([HEADERS_FILE, src/sema/c_headers.cpp:17](src/sema/c_headers.cpp#L17)). `read_c_headers` already receives `c_dir`, so no signature changes. `cove clean` removes it with `build/`. `cove run file.cove` generates its C in a temporary directory that it deletes, so it writes a cache it never reads.[^location] `save_cache` writes `<cache>.new` and renames it over the cache, so a run that stops while writing leaves the old cache, which is still checked as usual.

### The file is text, with types and tags numbered

The file is lines of space-separated words, read with `>>` from an `std::ifstream` and written with `<<` to `std::ostringstream`s, as `split_command` and `library_dirs` read text with `std::istringstream`. A type is written once, on a `type` line that comes before every line that uses it, and is named by its 1-based index; index 0 means none. Types are rebuilt on loading with the same `TypeTable` calls `convert` makes, so a loaded type behaves exactly like a parsed one. A tag is written by kind and name, `-` for an anonymous tag, and rebuilt with `TypeTable::c_tag` or `anonymous_c_tag`, as `tag_of` makes it.[^text-format]

For this header, read by a module of the source root:

```c
struct cpair { int a; int b; };
typedef struct { unsigned w; } csize;
[[nodiscard]] int cpair_sum(const struct cpair *p, ...);
#define CPAIR_MAX 10
```

the prototype wrote (the digests are shortened here, and about 390 `cmacro` lines for the predefined macros are left out):

```
2490730535785325039
file ./pair.h
files 9760889131113088591
tag 0 -
tag 0 cpair
type 1 0 8 0 0 0 0
type 1 0 7 0 0 0 0
type 6 0 7 0 1 0 0
type 6 1 7 0 2 0 0
type 3 0 7 0 0 4 0
type 5 0 7 1 0 2 1 5
fields 1 1 1 w
fields 2 2 2 a 2 b
context 1
typedef 0 3 0 csize
value 0 6 1 cpair_sum
macro 0 0 0 CPAIR_MAX
cmacro __STDC__
```

| Line | Fields | Meaning in the example |
|---|---|---|
| first | the key | |
| `file <path>` | a path to the end of the line, as libclang named the file | `./pair.h` |
| `files <digest>` | `files_digest` of the paths above, in order | |
| `tag <kind> <name>` | `TagKind` as a number, the name or `-` | tag 1 is `csize`'s anonymous struct, tag 2 `struct cpair` |
| `type <kind> <quals> <builtin> <variadic> <tag> <base> <count> <params…>` | `SemKind`, `QUAL_*` bits, `BuiltinKind`, 0 or 1, tag index, base type index, number and indexes of the parameters | type 1 `unsigned int`, 2 `int`, 3 the anonymous struct, 4 `const struct cpair`, 5 a pointer to type 4, 6 `int (const struct cpair *, ...)`. A `builtin` field that does not apply holds `SemType`'s default |
| `fields <tag> <count> (<type> <name>)…` | the members of a tag whose members were read | `struct cpair` has `int a`, `int b` |
| `context <lines>` | the next context in `_contexts` order, with its number of header lines | |
| `typedef`, `value`, `macro` `<line> <type> <must_use> <name>` | a name of that header line of the current context | `cpair_sum` is must-use; after phase 3 `CPAIR_MAX` gets its type instead of 0 |
| `cmacro <name>` | a name of `Program::c_macros` | |

### A shared helper digests file contents

`files_digest(paths)` in [src/support/source.h](src/support/source.h) returns `std::hash` of each path, its length and its content, or `""` when a file cannot be read. That is the loop `input_digest` has today, moved unchanged except that it reads with the file-local `read_file` instead of `load_source`, which also builds a line table nobody needs. `input_digest` keeps parsing the dependency file and calls it, so a `.sum` written before this change still matches.[^same-digest]

---

## Public API

`src/support/source.h`, after `write_file`:

```cpp
/**
 * A digest of the path and content of each file of `paths`, in order, to tell whether any of them changed.
 *
 * @returns the digest, or "" if one of the files cannot be read.
 */
std::string files_digest(const std::vector<std::string> &paths);
```

`src/sema/c_headers.h`: `read_c_headers` keeps its signature. Its doc comment gains, after the sentence ending "and the tags of `program.types`.": "What was read is kept in `cove-c-headers.cache` in `c_dir`, which the next run reads instead of the headers when nothing it depends on changed." The `@returns` line becomes "false after reporting the libclang errors of the first file that has any, or that the cache cannot be written."

---

## Internal Structure

All of the following is in `src/sema/c_headers.cpp`. Add `#include <filesystem>`, `<fstream>`, `<set>` and `<sstream>`, and `#include "support/source.h"` if phase 3 has not already added it. Name the C++ standard filesystem functions in full (`std::filesystem::rename`), since the file has no `fs` alias. Dispatch on `SemKind` with `==` as below, never with a `switch` (`-Werror=switch-enum`).

### Constants, after `HEADERS_FILE`

```cpp
/** The file in the generated C's directory that keeps what the last run read from the headers; see save_cache. */
constexpr const char *CACHE_FILE = "cove-c-headers.cache";

/** The running cove, whose content is part of the cache key, so another build of cove reads the headers anew. */
constexpr const char *SELF_EXE = "/proc/self/exe";
```

`SELF_EXE` repeats the constant of the same name in `src/modules/module_graph.cpp:26`, which is file-local there.

### `HeaderReader` members

The constructor initializes `_cache_path(c_dir + "/" + CACHE_FILE)` after `_path`. Public, after `read_exports`:

```cpp
bool load_cache();
bool save_cache();
```

Private, before `parse`:

```cpp
std::vector<const Import *> context(const Module &module, std::string &key) const;
std::string cache_key();
const SemType *read_type(std::istream &in, const std::vector<TagInfo *> &tags,
                         const std::vector<const SemType *> &types);
size_t write_type(const SemType *type, std::ostream &out);
```

Data, after `_path`:

```cpp
std::string _cache_path;
std::string _key;                    // the cache's key; empty when the cache is off (cache_key)
std::vector<std::string> _contexts;  // the keys of _parsed, in the order the modules read them
std::set<std::string> _files;        // every file a parse of this run read
std::unordered_map<const TagInfo *, size_t> _tag_ids{{nullptr, 0}};   // save_cache: each tag's index
std::unordered_map<const SemType *, size_t> _type_ids{{nullptr, 0}};  // save_cache: each type's index
```

### `context` takes the start of `read_exports`

`cache_key` must find each module's context exactly as `read_exports` does, so the first half of `read_exports` moves into `context`, defined after it:

```cpp
/**
 * The `import c` lines of `module`'s C file (file_headers), with in `key` the text that tells that file from others;
 * none when the module has no header of its own.
 */
std::vector<const Import *> HeaderReader::context(const Module &module, std::string &key) const {
    if (std::ranges::none_of(module.imports.imports, [](const Import &import) { return !import.header.empty(); })) {
        return {};
    }

    // Strict visibility applies to the source root's modules only, so a library reads its headers the same way in
    // every program (spec 2.4). No header name is empty, so a key starting with an empty line is a strict parse's.
    key = _program.strict_c_visibility && module.in_source_root ? "\n" : "";

    return file_headers(_program, module, key);
}
```

`read_exports` then starts:

```cpp
bool HeaderReader::read_exports(Module &module) {
    std::string key;
    std::vector<const Import *> imports = context(module, key);

    // With no header of its own, the module exports nothing, so nothing needs reading.
    if (imports.empty()) {
        return true;
    }

    auto [entry, is_new] = _parsed.try_emplace(key, imports.size());

    if (is_new && !parse(imports, key.starts_with("\n"), entry->second)) {
        return false;
    }
    // … the rest unchanged
```

### `parse` records the files it read

Right after `clang_getInclusions(unit, visit_inclusion, &_lines_of);`:

```cpp
for (const auto &[included, lines] : _lines_of) {
    _files.insert(take(clang_getFileName(included)));
}
```

`_lines_of` has every file the unit entered except the in-memory file, which `visit_inclusion` skips (depth 0) and which the key covers.

### `cache_key`, `load_cache`, `read_type`, `write_type`, `save_cache`

Defined in this order after `parse`, inside the anonymous namespace.

```cpp
/**
 * The cache's key: libclang's version, the cove executable, libclang's flags and each distinct header context, in the
 * order the modules read them, which `_contexts` receives; each part after its length, so that different lists never
 * give the same text. Empty, which turns the cache off, when no module has a header or the executable cannot be read.
 */
std::string HeaderReader::cache_key() {
    for (const auto &module : _program.modules) {
        std::string key;

        if (!context(*module, key).empty() && std::ranges::find(_contexts, key) == _contexts.end()) {
            _contexts.push_back(key);
        }
    }

    std::string exe = _contexts.empty() ? "" : files_digest({SELF_EXE});
    std::vector<std::string> parts{take(clang_getClangVersion()), exe};
    parts.insert(parts.end(), _args.begin(), _args.end());
    parts.insert(parts.end(), _contexts.begin(), _contexts.end());
    std::string key;

    for (const std::string &part : parts) {
        key += std::to_string(part.size()) + "\n" + part;
    }

    return exe.empty() ? "" : std::to_string(std::hash<std::string>{}(key));
}

/**
 * Fill `_parsed`, the C tags and `program.c_macros` from the cache file, when save_cache wrote it with this run's key
 * and every file it lists still has the content it had then.
 *
 * @returns true if the cache was read; false leaves everything as it was.
 */
bool HeaderReader::load_cache() {
    _key = cache_key();
    std::ifstream in(_cache_path);
    std::string word;
    std::vector<std::string> files;

    if (_key.empty() || !(in >> word) || word != _key) {
        return false;
    }

    while (in >> word && word == "file") {
        in.get();  // the space before the path, which may contain spaces
        std::getline(in, files.emplace_back());
    }

    if (word != "files" || !(in >> word) || word != files_digest(files)) {
        return false;
    }

    std::vector<TagInfo *> tags{nullptr};  // by the index save_cache gave them; 0 is none
    std::vector<const SemType *> types{nullptr};
    std::vector<CDeclarations> *lines = nullptr;  // the context whose names follow

    while (in >> word) {
        size_t index = 0;
        size_t count = 0;
        size_t type = 0;
        int must_use = 0;
        std::string name;

        if (word == "tag") {
            in >> count >> name;
            auto kind = static_cast<TagKind>(count);
            tags.push_back(name == "-" ? &_types.anonymous_c_tag(kind) : &_types.c_tag(kind, name));
        } else if (word == "type") {
            types.push_back(read_type(in, tags, types));
        } else if (word == "fields") {
            in >> index >> count;
            tags.at(index)->fields_state = FieldsState::Built;

            for (size_t i = 0; i < count && in >> type >> name; ++i) {
                tags.at(index)->fields.push_back(Field{name, types.at(type), false});
            }
        } else if (word == "context") {
            in >> count;
            // Contexts come in `_contexts` order, so the next one is the first `_parsed` does not have yet.
            lines = &_parsed[_contexts.at(_parsed.size())];
            lines->resize(count);
        } else if (word == "cmacro") {
            in >> name;
            _program.c_macros.insert(name);
        } else {
            in >> index >> type >> must_use >> name;
            CDeclarations &c = lines->at(index);
            auto &names = word == "typedef" ? c.typedefs : word == "value" ? c.values : c.macros;
            names[name] = CName{types.at(type), must_use != 0};
        }
    }

    return true;
}

/** Read the rest of a `type` line (write_type) and make its type from the `tags` and `types` read before it. */
const SemType *HeaderReader::read_type(std::istream &in, const std::vector<TagInfo *> &tags,
                                       const std::vector<const SemType *> &types) {
    int kind = 0;
    int quals = 0;
    int builtin = 0;
    int variadic = 0;
    size_t tag = 0;
    size_t base = 0;
    size_t count = 0;
    in >> kind >> quals >> builtin >> variadic >> tag >> base >> count;
    std::vector<const SemType *> params(count);

    for (const SemType *&param : params) {
        size_t index = 0;
        in >> index;
        param = types.at(index);
    }

    auto sem = static_cast<SemKind>(kind);
    const SemType *type = sem == SemKind::Builtin    ? _types.builtin(static_cast<BuiltinKind>(builtin))
                          : sem == SemKind::Pointer  ? _types.pointer_to(types.at(base))
                          : sem == SemKind::Array    ? _types.array_of(types.at(base))
                          : sem == SemKind::Function ? _types.function(types.at(base), std::move(params), variadic != 0)
                          : sem == SemKind::Tag      ? _types.tag_type(*tags.at(tag))
                          : sem == SemKind::Nullptr  ? _types.nullptr_type()
                                                     : _types.unknown();

    return _types.with_quals(type, static_cast<uint8_t>(quals));
}

/**
 * The index of `type` in the cache file. On its first use, append to `out` the `type` lines of its parts, then its own:
 * kind, qualifiers, builtin, variadic flag, tag, base, and the number and indexes of its parameters.
 */
size_t HeaderReader::write_type(const SemType *type, std::ostream &out) {
    if (auto found = _type_ids.find(type); found != _type_ids.end()) {
        return found->second;
    }

    std::vector<size_t> params;

    for (const SemType *param : type->params) {
        params.push_back(write_type(param, out));
    }

    size_t base = write_type(type->base, out);
    out << "type " << static_cast<int>(type->kind) << ' ' << static_cast<int>(type->quals) << ' '
        << static_cast<int>(type->builtin) << ' ' << static_cast<int>(type->variadic) << ' ' << _tag_ids.at(type->tag)
        << ' ' << base << ' ' << params.size();

    for (size_t param : params) {
        out << ' ' << param;
    }

    out << '\n';
    size_t index = _type_ids.size();
    _type_ids.emplace(type, index);

    return index;
}

/**
 * Write what this run read to the cache file: the key, each file the parses read and the digest of them all, then the
 * C tags, the types, the tags' members, each context's names by header line, and `program.c_macros`. Every type line
 * comes before the lines that use it. The file is written under another name and renamed, so a run that stops halfway
 * leaves the old cache.
 */
bool HeaderReader::save_cache() {
    if (_key.empty()) {
        return true;
    }

    std::ostringstream head;
    std::ostringstream types;
    std::ostringstream body;
    std::vector<std::string> files(_files.begin(), _files.end());
    head << _key << '\n';

    for (const std::string &file : files) {
        head << "file " << file << '\n';
    }

    head << "files " << files_digest(files) << '\n';

    for (const auto &[usr, tag] : _tags) {
        _tag_ids.emplace(tag, _tag_ids.size());
        head << "tag " << static_cast<int>(tag->kind) << ' ' << (tag->name.empty() ? "-" : tag->name) << '\n';
    }

    for (const auto &[usr, tag] : _tags) {
        if (tag->fields_state == FieldsState::Built) {
            body << "fields " << _tag_ids.at(tag) << ' ' << tag->fields.size();

            for (const Field &field : tag->fields) {
                body << ' ' << write_type(field.type, types) << ' ' << field.name;
            }

            body << '\n';
        }
    }

    for (const std::string &key : _contexts) {
        const std::vector<CDeclarations> &lines = _parsed.at(key);
        body << "context " << lines.size() << '\n';

        for (size_t line = 0; line < lines.size(); ++line) {
            for (const auto &[word, names] : {std::pair{"typedef", &lines[line].typedefs},
                                              {"value", &lines[line].values}, {"macro", &lines[line].macros}}) {
                for (const auto &[name, c] : *names) {
                    body << word << ' ' << line << ' ' << write_type(c.type, types) << ' '
                         << static_cast<int>(c.must_use) << ' ' << name << '\n';
                }
            }
        }
    }

    for (const std::string &macro : _program.c_macros) {
        body << "cmacro " << macro << '\n';
    }

    std::error_code ec;
    std::string temporary = _cache_path + ".new";
    std::filesystem::create_directories(std::filesystem::path(_cache_path).parent_path(), ec);
    bool ok = write_file(temporary, head.str() + types.str() + body.str());
    std::filesystem::rename(temporary, _cache_path, ec);

    return ok;
}
```

Points the code relies on:

- **Order of the sections.** `write_type` writes into `types` while the line that uses the type goes to `body`, and `save_cache` writes `head`, then `types`, then `body`. So every `type` line precedes its first use, and the `<<` chains may call `write_type` in the middle of a line. The tag lines in `head` precede every type, and every tag a type can name is in `_tags`, because `convert` reaches tags only through `tag_of`.
- **Tags are written by name, not by USR.** A run either loads the whole cache or parses everything, so no later parse needs to match a loaded tag by USR. `c_tag` shares a tag between kind and name, as `tag_of` does for a tag with a name of its own.
- **Members.** A tag's members are written whenever they were read, by whichever context read them first, as `tag_of` keeps them today.
- **`program.c_macros`** is written whole, after `read_c_headers` has added the exported macros to it; loading it before the module loop gives the same set at the end.
- **When nothing is written.** A program with no header of its own in any module gets an empty key, reads no executable and writes no file. A run that fails reading headers returns before `save_cache`, so the previous cache stays. A run that read the cache does not write it, so its time stamp does not change.

### `read_c_headers`

```cpp
bool read_c_headers(Program &program, const std::vector<std::string> &cflags, const std::string &c_dir) {
    HeaderReader reader(program, cflags, c_dir);
    bool cached = reader.load_cache();

    // … both module loops unchanged …

    return cached || reader.save_cache();
}
```

### `files_digest` and `input_digest`

`src/support/source.cpp`, after `write_file` (add `#include <functional>`):

```cpp
std::string files_digest(const std::vector<std::string> &paths) {
    std::string inputs;

    for (const std::string &path : paths) {
        std::string text;

        if (!read_file(path, text)) {
            return "";
        }

        // The length before each file's text marks where it ends, so two different lists never give the same string.
        inputs += path + "\n" + std::to_string(text.size()) + "\n" + text;
    }

    return std::to_string(std::hash<std::string>{}(inputs));
}
```

In `input_digest` ([src/backend/cc.cpp:100](src/backend/cc.cpp#L100)), `inputs` becomes a `std::vector<std::string>` of the listed paths: the loop keeps its `:` and `\` handling, pushes each other entry, and the function ends with `return files_digest(inputs);`. The `load_source` call and the length comment leave `cc.cpp`.

---

## Ordered Implementation Steps

1. **Check the base.** c-header-macros and c-struct-features are merged: `grep -n 'unordered_map<std::string, CName> macros' src/sema/c_headers.h` and `grep -n 'find_c_tag' src/sema/types.h` each print a line. `make` and `make test` pass. Build the release compiler (`make PROFILE=release`) and record the baseline timings of `## Verification`, in a scratch directory.

2. **`files_digest`.** Add the declaration to `src/support/source.h` after `write_file`, the definition to `src/support/source.cpp` after `write_file`, and rewrite the loop of `input_digest` in `src/backend/cc.cpp` to call it (`## Internal Structure`). Check: `grep -n 'load_source(input)' src/backend/cc.cpp` prints nothing; `make test` passes, including `tests/project/test_incremental.sh`.

3. **`context`.** In `src/sema/c_headers.cpp`, declare `context` in `HeaderReader`, define it after `read_exports`, and replace the start of `read_exports` with the version in `## Internal Structure`. Behaviour does not change. Check: `make test` passes.

4. **The cache.** In `src/sema/c_headers.cpp`: the includes, `CACHE_FILE` and `SELF_EXE`, the new members and `_cache_path` in the constructor, the `_files` loop in `parse`, then `cache_key`, `load_cache`, `read_type`, `write_type` and `save_cache` after `parse`, and the two changes to `read_c_headers`. Update the doc comment of `read_c_headers` in `src/sema/c_headers.h` (`## Public API`). Check: `make` passes clang-tidy; `make test` passes; `cove emit tests/run/std_libc/main.cove -d <scratch>/o` twice leaves `<scratch>/o/cove-c-headers.cache` with the same time stamp after the second run (`find <scratch>/o/cove-c-headers.cache -printf '%T@\n'`).

5. **Test.** Add `tests/project/test_c_header_cache.sh` (`## Expected Behaviour` gives the script). Check: `make test` passes, and the new test fails when `load_cache` skips the files digest check (comment it out by hand, run, restore).

6. **Docs** (`## Documentation Impact`): `docs/build.md`, `CLAUDE.md`, `NOTES.md`. Check: `grep -n 'planned fix is the header cache' CLAUDE.md` and `grep -n 'header cache would remove' NOTES.md` print nothing.

7. **Measure and count.** Repeat the timings of `## Verification` with the cache warm and with it deleted before each run; record them in the plan's Implementation Notes. `git diff --numstat main -- src`: insertions minus deletions at most 240, at most 205 of them code lines.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/c_headers.cpp` |
| Modify | `src/sema/c_headers.h` |
| Modify | `src/support/source.h` |
| Modify | `src/support/source.cpp` |
| Modify | `src/backend/cc.cpp` |
| Create | `tests/project/test_c_header_cache.sh` |
| Modify | `docs/build.md` |
| Modify | `CLAUDE.md` |
| Modify | `NOTES.md` |

---

## Expected Behaviour

Unit-testable through `tests/project/test_c_header_cache.sh`, which runs in a fresh copy of `tests/project/fixture/` like every project test. The test tells a reading from the headers apart from a stale one through the must-use warning (spec 6.1), and tells reading the cache apart from rewriting it through the cache file's time stamp, as `test_incremental.sh` does with objects.

| Case | Expected |
|---|---|
| `main.cove` replaced by one that imports nothing (the fixture's modules import `stdio.h`) | `cove emit` writes no `build/debug/c/cove-c-headers.cache` |
| First `cove emit` with `cfg.h` | warns that `cfg_get()`'s result is unused; writes the cache |
| Second `cove emit`, nothing changed | the same warning; cache time stamp unchanged |
| A function body in `main.cove` edited | the same warning; cache time stamp unchanged |
| `_cfg.h` (included by `cfg.h`) loses `[[nodiscard]]` | no warning |
| `_cfg.h` has `[[nodiscard]]` under `#ifdef KEEP`: without flag, with `--cflag -DKEEP`, without again | no warning, warning, no warning |
| `other_get()` from the public `other.h`, which `cfg.h` includes: default, `--c-visibility transitive`, default again | no warning (strict hides it), warning, no warning |
| A header error (`#error` in `_cfg.h`) | `cove emit` fails with the error; cache time stamp unchanged; after the edit is undone, the next run warns as before and leaves the time stamp unchanged |
| A second module with a header of its own added | two runs succeed, the second without rewriting the cache |

The script:

```bash
source "$(dirname "$0")/lib.sh"

cache=build/debug/c/cove-c-headers.cache

# A program whose modules import no header writes no cache (the fixture's own modules import stdio.h).
printf 'int main() { return 0; }\n' >source/main.cove
"$COVE" emit
test ! -e "$cache"

# cfg.h includes its private _cfg.h, whose function's result must be used (spec 6.1), and the public other.h.
printf '#include "_cfg.h"\n#include "other.h"\n' >source/cfg.h
printf '[[nodiscard]] int cfg_get(void);\n' >source/_cfg.h
printf '[[nodiscard]] int other_get(void);\n' >source/other.h
printf 'import c "cfg.h";\nint main() { cfg_get(); other_get(); return 0; }\n' >source/main.cove

# warns NAME CMD...: CMD must succeed; print yes if it warns that NAME's result is unused, else no.
warns() {
    local name=$1 err
    shift
    err=$("$@" 2>&1 >/dev/null)
    [[ $err == *"result of '$name()' is unused"* ]] && echo yes || echo no
}

# stamp: the cache file's modification time; a run that rewrites the cache changes it.
stamp() {
    find "$cache" -printf '%T@\n'
}

# The first run reads the headers and writes the cache; the next ones read it and leave it alone.
test "$(warns cfg_get "$COVE" emit)" = yes
test -s "$cache"
before=$(stamp)
test "$(warns cfg_get "$COVE" emit)" = yes
sed -i 's/return 0;/return 1;/' source/main.cove
test "$(warns cfg_get "$COVE" emit)" = yes
test "$(stamp)" = "$before"

# A header that fails leaves the cache as it was, and undoing the edit reuses it.
echo '#error broken' >>source/_cfg.h
fails "broken" "$COVE" emit
test "$(stamp)" = "$before"
sed -i '/#error/d' source/_cfg.h
test "$(warns cfg_get "$COVE" emit)" = yes
test "$(stamp)" = "$before"

# An edit of a header the imported one includes is seen.
printf 'int cfg_get(void);\n' >source/_cfg.h
test "$(warns cfg_get "$COVE" emit)" = no

# So is a flag that changes what the headers declare, in both directions.
printf '#ifdef KEEP\n[[nodiscard]]\n#endif\nint cfg_get(void);\n' >source/_cfg.h
test "$(warns cfg_get "$COVE" emit)" = no
test "$(warns cfg_get "$COVE" emit --cflag -DKEEP)" = yes
test "$(warns cfg_get "$COVE" emit)" = no

# Strict and transitive readings are kept apart: only transitive visibility makes other.h's names visible (spec 2.4).
test "$(warns other_get "$COVE" emit)" = no
test "$(warns other_get "$COVE" emit --c-visibility transitive)" = yes
test "$(warns other_get "$COVE" emit)" = no

# A second module with a header of its own adds a context: read once, then from the cache.
printf 'int more_get(void);\n' >source/more.h
printf 'import c "more.h";\n' >source/more.cove
printf 'import c "cfg.h";\nimport more;\nint main() { more::more_get(); return 0; }\n' >source/main.cove
"$COVE" emit
before=$(stamp)
"$COVE" emit
test "$(stamp)" = "$before"
```

Checked by hand, not by the suite:

- Rebuilding `cove` (any source change) makes the next run parse the headers and rewrite the cache.
- For every `tests/run`, `tests/diagnostics` and `tests/errors` case, `cove emit` with `-d` a directory of its own, run twice, prints the same diagnostics and writes the same generated C the second time (from the cache) as `main` writes (the prototype passed this for all 184 cases).
- `cove build` in a project whose C headers did not change prints nothing new and compiles nothing, as before.

---

## Verification

- `make` (clang-tidy gate, debug_checked with ASan and UBSan) and `make test` pass, with `tests/project/test_c_header_cache.sh` among the project tests. `make PROFILE=release` passes.
- `grep -n 'switch (' src/sema/c_headers.cpp` prints nothing.
- Timings, with `build/release/cove`, each the median of 20 runs (10 for the larger ones) after one warm-up run. Time with a monotonic clock, because the shell's `time` reads the wall clock, which WSL2 steps back (one such run printed −3.94 s while preparing this plan):

  ```bash
  # bench N CMD...: median milliseconds of N runs of CMD, after one warm-up run.
  bench() { python3 -c 'import subprocess,sys,time,statistics
  n=int(sys.argv[1]); run=lambda: subprocess.run(sys.argv[2:], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
  run(); ts=[]
  for _ in range(n): t=time.perf_counter(); run(); ts.append((time.perf_counter()-t)*1000)
  print(f"{statistics.median(ts):.1f} ms")' "$@"; }
  bench 20 build/release/cove emit tests/run/std_libc/main.cove -d "$scratch/o"
  bench 20 bash -c "rm -f $scratch/o/cove-c-headers.cache; build/release/cove emit tests/run/std_libc/main.cove -d $scratch/o"
  ```

  Do the same for a scratch project of six modules `m1`…`m6`, each `import std::libc; import c "own<i>.h";` with a one-line `own<i>.h`, and `main` importing `std::libc` and all six (`cove emit` and `cove build` in it), and, where installed, for a single file `import c "gtk/gtk.h" pkg "gtk+-3.0";`. Expected: cache read about 17 ms for `std_libc`, 23 ms for the six modules, 45 ms for GTK; a cold run at most about 10 % slower than without the cache (`## Addendum: Measurements`).
- `git diff --numstat main -- src` within the budget (step 7).

---

## Documentation Impact

The texts below refer to `CLAUDE.md` and `NOTES.md` as c-header-macros and c-struct-features leave them; find each place by the quoted words, not by line number.

### `docs/build.md`

- Layout ([line 27](docs/build.md#L27)): `    c/                   generated C` becomes `    c/                   generated C, and cove-c-headers.cache (see The C header cache)`.
- Finding modules ([line 39](docs/build.md#L39)): after "so a header that is missing or does not parse is reported by `cove` itself." add "What it read is kept for the next run (see The C header cache)."
- New section after "## Incremental builds":

  > ## The C header cache
  >
  > Reading the headers named by `import c` is the slowest part of `cove` itself: libclang parses them twice for each module with a header of its own, about 30 ms with `std::libc` and 0.3 s with `<gtk/gtk.h>`. `cove` keeps what it read in `cove-c-headers.cache` in the directory of the generated C (`build/<profile>/c/` in a project, `cove-out/` or `-d DIR` for a single file), and the next command that generates C there reads that file instead, when all of these are unchanged:
  >
  > - the `cove` executable and libclang's version;
  > - the flags given to libclang, which are the C compiler's: every `-I`, each package's compile flags and each `--cflag`;
  > - each module's list of headers, in order, and whether it reads them with strict or transitive visibility;
  > - the content of every file the headers include, directly or not.
  >
  > Any other change makes `cove` read every module's headers again and rewrite the cache; a run that fails while reading them leaves it as it was. As for objects, only contents count, not modification times. `cove clean` removes the cache with the rest of `build/`; for a single file, delete it or its directory. `cove run file.cove` generates its C in a temporary directory, so it reads the headers every time, and two files that share `cove-out/` replace each other's cache.
  >
  > Limits: a header that would now be found where none was before is not noticed, such as one added to a directory searched before the one that supplied it, or one that a `__has_include` tests; neither is a change of variables such as `CPATH` that change the include search. Delete the cache or run `cove clean` after such a change. The cache is off where `/proc/self/exe` cannot be read (outside Linux).

### `CLAUDE.md`

- Architecture item 6, after "Identical files are read once, and a module with no header of its own is not read.": "What every parse of a run gave (`HeaderReader::_parsed`, the C tags with their members, `Program::c_macros`) is kept in `<c dir>/cove-c-headers.cache`; the next run reads it instead of calling libclang when its key (libclang's version, a digest of the cove executable, libclang's flags, and each distinct header list in module order with its visibility) is the same and a digest of the content of every file the parses read (`clang_getInclusions`) is unchanged (`load_cache`, `save_cache`), and otherwise parses every file again and rewrites it."
- Known gaps: replace "each module with headers of its own reads its whole header context through libclang again (0.09 s against 0.02 s on main for six modules that each import `std::libc` and one own header), which is expected, and the planned fix is the header cache of phase 5 of the C header plan; typing object-like macros parses each such file a second time, with a probe per macro (std::libc: about 15 ms more per run), also fixed by that cache;" with "when the header cache cannot be used, each module with headers of its own reads its whole header context through libclang again, twice with the macro probes (about 30 ms for `std::libc`), and any change the cache depends on reads every context again; the cache does not notice a header that would now be found where none was before (in a directory searched earlier, or by `__has_include`) or a change of `CPATH` and similar variables, and it is off where `/proc/self/exe` cannot be read;".

### `NOTES.md`

- "What is left", item 1: add phase 5 to the phases done, linking [c-header-cache.md](plans/implemented/c-header-cache.md). Delete the sub-bullets that start "each module with headers of its own reads its whole header context" and "typing object-like macros parses each header file a second time". Add the sub-bullet "the header cache (`<c dir>/cove-c-headers.cache`) is all or nothing: editing any header, or changing a module's header list, reads every context again, and a header that appears earlier on the search path is not noticed;".
- "Lessons and fixes worth remembering", new bullet at the end: "**libclang's saved ASTs are no cache.** Loading a saved translation unit takes under 6 ms, but visiting it deserializes declarations lazily and costs about 80 % of parsing the headers again (std::libc 11 ms against 13 ms, GTK 3 115 ms against 155 ms), so the header cache stores the reader's own results instead (c-header-cache.md)."

---

## Potential Challenges

- **The cove executable's digest in a debug_checked build.** Reading and hashing the 23 MB ASan binary costs 20–60 ms per run that imports a header, against about 1 ms for the release binary. Mitigation: it is still far below the parse it replaces (debug_checked `std_libc`: 93 ms reading the cache against 134 ms without it), and only runs with headers pay it.
- **Two `cove` processes writing the same cache at once**, such as two builds of one project and profile in parallel, can interleave the `.new` file. Mitigation: the generated C in that directory has the same problem today; such builds are not supported.
- **A malformed file read with a matching key.** Only cove writes the file, whole and then renamed, so this needs a crash of the rename or a hand edit. Mitigation: every index is read through `.at()`, so a bad index stops cove with an exception rather than reading out of bounds.
- **`_parsed.size()` as the context counter** in `load_cache` works because `_parsed` is empty when `load_cache` runs, which `read_c_headers` guarantees by calling it before the module loop. Keep the call there.
- **Phase 3's probe parse** passes `-ferror-limit=0` and `-Wno-fatal-errors` on a local copy of `_args`; the key reads `_args` itself, which is correct, since the probe flags are the same in every run.
- **clang-tidy and `-Werror=shadow`.** The prototype of this code passed both profiles' clang-tidy gate. Keep the names of the snippets, in particular the loop variable `key` in `save_cache`, which must not be called `context` (the member function).

---

## Critical Files

- [src/sema/c_headers.cpp](src/sema/c_headers.cpp): `HeaderReader`, `read_exports`, `parse`, `tag_of`, `file_headers`, `read_c_headers`, and phase 3's `type_macros`.
- [src/backend/cc.cpp:99-142](src/backend/cc.cpp#L99): `input_digest` and `object_is_stale`, the precedent for content digests.
- [src/support/source.cpp](src/support/source.cpp): `read_file`, `write_file`.
- [src/sema/types.h](src/sema/types.h): `SemType`, `TagInfo`, `Field`, and the `TypeTable` constructors the loader calls.
- [tests/project/test_incremental.sh](tests/project/test_incremental.sh) and [tests/project/lib.sh](tests/project/lib.sh): the shape of the new test.
- [plans/implemented/incremental-staleness.md](plans/implemented/incremental-staleness.md): why contents and not times.

---

## Non-Goals

- **Re-reading only the contexts that changed.** Editing a header reads every context again in that one run; the next run reads the cache.[^all-or-nothing]
- **A cache for `cove run file.cove`.** Its C goes to a temporary directory that is deleted; it pays a cold run's extra cost each time (about 5 ms with `std::libc`).[^location]
- **A cache shared between projects** in a user directory such as `$XDG_CACHE_HOME`.[^location]
- **Noticing a header that would now be found where none was before**, and include-search environment variables (`CPATH`). The C compiler's dependency files, which incremental builds trust, have the same blind spot.
- **Caching failures.** A run whose headers do not parse reports the errors and writes nothing.
- **Pruning old caches.** There is one file per directory of generated C, replaced whole.
- **Systems without `/proc/self/exe`.** The cache is off there, as the default system directory already needs `COVE_HOME` there.

---

## Addendum: Measurements

All on this machine (WSL2, Linux 5.15, libclang 18.1.3), warm file cache, medians measured with a monotonic clock.

`cove` on `main` (release, before phase 3) and the prototype of this plan, built in a scratch copy of `main`:

| Command | `main` | Prototype, cache read | Prototype, cache deleted before each run |
|---|---|---|---|
| `cove deps tests/run/std_libc/main.cove` (no headers read: process start, with libclang loaded) | 12.3 ms | | |
| `cove emit tests/run/std_libc/main.cove` | 30.0 ms | 16.6 ms | 36.0 ms |
| `cove emit tests/run/c_headers/main.cove` | 21.2 ms | 14.5 ms | |
| six-module project, `cove emit` | 106.8 ms | 23.2 ms | 118.1 ms |
| six-module project, `cove build` with nothing to compile | 117.9 ms | 26.9 ms | |
| single file, `import c "Python.h";` | 66.1 ms | 18.4 ms | |
| single file, `import c "gtk/gtk.h" pkg "gtk+-3.0";` (two pkg-config runs included) | 202.6 ms | 42.7 ms | 226.3 ms |
| debug_checked, `cove emit tests/run/std_libc/main.cove` | | 93.4 ms | 134.3 ms |

Cache sizes: 98 KB for `std::libc`, 177 KB for `Python.h`, 666 KB for GTK 3, 531 KB for the six-module project (seven contexts). With phase 3, each context adds a probe parse of about the cost of its first parse (c-header-macros.md: 13–15 ms for `std::libc`, 48 ms for `Python.h`, 165 ms for GTK 3), which a cache read skips; the macro types add a few percent to the cache.

The prototype passed `make test` (196 tests) in both profiles and the test script above, and `cove emit` from the cache matched `main`'s generated C and diagnostics for all 184 `run`, `diagnostics` and `errors` cases.

A standalone program against libclang 18 measured the parts (`-std=c2x -w`, `SkipFunctionBodies | DetailedPreprocessingRecord`):

| Headers | Parse | Visit the cursors | Save the AST | AST size | Load the AST | Visit the loaded AST | Read and hash the included files |
|---|---|---|---|---|---|---|---|
| `std::libc`'s 15 headers | 13.3 ms | 0.7 ms | 10.5 ms | 0.9 MB | 0.3 ms | 10.5–11.4 ms | 1.2 ms (111 files, 0.5 MB) |
| `<Python.h>` | 47 ms | 3.3 ms | 34 ms | 2.9 MB | 0.7 ms | 39–40 ms | 3.8–4.7 ms (320 files, 1.5 MB) |
| `<gtk/gtk.h>` | 155 ms | 13.3 ms | 117 ms | 9.2 MB | 5.7 ms | 111–118 ms | 9.4–11.4 ms (894 files, 7.3 MB) |

Reading a text file of the cache's shape back into maps took 1.2 ms for `std::libc`, 3.6 ms for `Python.h` and 12 ms for GTK 3.

---

## Notes

[^worth-it]: The cache is worth its size because the header reading it removes is most of the frontend's time whenever headers are imported: `cove deps`, which reads no header, already takes 12 ms, so on `main` a `std::libc` program spends about 15 of its 30 ms in libclang, a six-module project about 90 of its 107 ms, and a GTK program about 170 of its 203 ms; phase 3 doubles those parts. No smaller change removes them. Parsing the contexts in parallel threads would cut the six-module case but not a single large header such as GTK's, and would keep every translation unit in memory at once. Folding phase 3's probe parse into the first parse is not possible: the probes are made from the macro names the first parse finds, and reading header errors from the probe parse took 5.4 s for GTK (c-header-macros.md's addendum). Reusing libclang's own saved ASTs saves only about 20 %, because visiting a loaded AST costs about 80 % of a parse (`## Addendum: Measurements`), and saving one costs another 80 % on every cold run.

[^all-or-nothing]: The alternative, one entry per context that is checked and reused on its own, would re-parse only the edited contexts. But the C tags are shared between contexts (one `TagInfo` per USR, with members from the first context that defines the tag), so each entry would have to record the USRs of the tags it met and of those its types name, and a run would mix loaded and parsed tags. That costs about 40 more lines, and pays only on the run right after a header edit, which then costs what every run costs on `main`. Loading only some contexts must also not register the tags of a context the program no longer has, which `find_c_tag` (phase 4) would then find; the all-or-nothing key, which lists every context, rules that out.

[^exe-digest]: A version number in the file would have to be raised by hand whenever the reader changes what it records, and a forgotten raise would make a developer's project read results of an older reader without any error. The digest of the executable needs no such care. It costs about 1 ms per run for the 0.9 MB release binary, and 20–60 ms for the 23 MB debug_checked one. Comparing the executable's size and modification time instead would cost nothing, but the project compares contents, not times (incremental-staleness.md); see the questions in the report.

[^location]: `read_c_headers` already receives the generated C's directory, and in a project that directory is per profile under `build/`, so `cove clean` and the existing layout cover the cache with no new path or option. A single file's `cove run` would need a flag passed through `build` and `generate_c` to skip writing, about 6 lines, to save about 5 ms per run; a cache directory per user would need its own location rules, locking between projects and pruning.

[^text-format]: Text keeps the format inspectable and is fast enough: reading 12,000 names and 10,000 types for GTK took 12 ms. A binary format would need explicit lengths and endianness and save little. No version or format number is written; the key's digest of the cove executable rules out reading another build's file.

[^same-digest]: `files_digest` hashes exactly the string `input_digest` builds today (each path, a newline, the length, a newline and the content), so the `.sum` records that existing projects have keep matching and nothing is compiled again after upgrading. `read_file` returns the same text as `load_source`.

---

## Implementation Notes

- **Decisions made by the user (2026-11-17)**: the plan's three defaults stand. The key holds a digest of the cove executable's content, not a format version or its size and time ([^exe-digest]); the cache is checked and reused all or nothing, not per context ([^all-or-nothing]); there is one cache per directory of generated C, not per user or for `cove run file.cove` ([^location]).
- **Built on c-header-macros and c-struct-features as merged**: the plan's code already used phase 3's `CDeclarations::macros` map of `CName`, so the three kinds of names share one loop each way as planned. Phase 3's probe parse needs nothing of its own: a cache read skips `parse`, and with it `type_macros`; the macro types are written like any other type. Phase 4's `find_c_tag` sees exactly the tags a fresh read makes, because the cache writes every tag of `_tags`, also one that no type names (`struct tm` before a function uses it), and rebuilds it with `c_tag` or `anonymous_c_tag`. The size is counted against the start point 3810655 rather than `main`, which has neither phase.
- **A tag reached through two USRs is written once**: a struct defined in a prototype (`void f(struct foo { int a; } *p);`) has the USR `c:h.h@7@F@f@S@foo`, the file-scope `struct foo` `c:@S@foo`, and `tag_of` maps both to the one `c_tag(Struct, "foo")`. The plan's two loops over `_tags` would write that tag's `tag` line twice, shifting every later index, and its `fields` line twice, doubling its members on loading. `save_cache` writes a `tag` line only when `_tag_ids.emplace` adds the tag, and the `fields` loop walks `_tag_ids` instead of `_tags` (3 lines more).
- **Two streams, not three**: `write_type` appends its `type` lines to `head`, after the key, the files and the tags, so `save_cache` has no `types` stream; the order of the file is the plan's. `input_digest` pushes each entry other than `\` with one `if (input != "\\")` instead of keeping its `continue`, and `cc.cpp` loses its `<functional>` include, so `cc.cpp` shrinks by 10 lines, not 6.
- **Size, over the total budget**: against 3810655, `src/` grows by 287 lines in total and 202 of code (291 and 204 after audit round 2), against the plan's 240 and 205. The code is within budget; the overrun is blank lines and comments, and comes from the plan itself: its snippets of `## Internal Structure`, copied as written, already add about 285 lines, so the 222 it gives for `c_headers.cpp` does not match its own code. Nothing in the snippets could be dropped without leaving a function, member or constant undocumented.
- **Numbers in the docs**: `docs/build.md` gives about 35 ms for `std::libc` and 0.4 s for GTK 3 (the plan: 30 ms and 0.3 s), and `CLAUDE.md`'s known gaps about 35 ms (the plan: 30 ms), measured below as the time of a run without the cache less that of `cove deps`. The known-gaps text replaced reads "about 20 ms more per run", as c-header-macros left it, not the plan's 15 ms.
- **Equivalence**: for all 195 `run`, `diagnostics` and `errors` cases, `cove emit -d` into a directory of its own with the base compiler (3810655), then twice with this branch's, gave byte-identical generated C, stderr and exit status all three times, with both the release and the debug_checked build; 58 cases wrote a cache and read it on the second run (the cache's time stamp did not change). The other 10 that import headers fail before the cache is written: a header error, a parse error in the import section or a listed name that no header declares. A cache written by the release build is rewritten by the debug_checked one, whose executable differs. `tests/project/test_c_header_cache.sh` fails when `load_cache` skips the files digest check (at the `#error` step), as step 5 asks.
- **Timings** (release, medians of 20 runs, 10 for the larger ones, monotonic clock, this WSL2 machine). "Cold" deletes the cache before each run, through `bash -c`, which adds about 2 ms.

  | Command | Base (3810655) | Cache read | Cold |
  |---|---|---|---|
  | `cove deps tests/run/std_libc/main.cove` | 11.8 ms | | |
  | `cove emit tests/run/std_libc/main.cove` | 50.5–53.9 ms | 17.6 ms | 56.4–57.6 ms |
  | six-module project, `cove emit` | 232.6 ms | 26.1 ms | 246.1 ms |
  | six-module project, `cove build`, nothing to compile | 238.5 ms | 29.1 ms | |
  | `import c "Python.h";` (`--cflag -I/usr/include/python3.12`) | 130.9 ms | 20.8 ms | 138.3 ms |
  | `import c "gtk/gtk.h" pkg "gtk+-3.0";` | 407.7–434.9 ms | 44.8 ms | 454.7–468.7 ms |

  A cold run costs about 3.5 ms more for `std::libc` and 35–40 ms more for GTK 3 (7–9 %), within the plan's 10 %. Cache sizes: 99 KB for `std::libc`, 178 KB for `Python.h`, 664 KB for GTK 3, 536 KB for the six-module project.
- **The test's `warns` helper fails when the command fails** (`|| return 1`): the plan's version printed `no` for a failing `cove emit`, so "CMD must succeed" did not hold.
- **Audit, round 1**: the suite checked only must-use through the cache, so loading every macro as untyped or dropping the `cmacro` lines still passed all tests (the plan left the generated C's identity to a hand check). The project test now ends with a header whose pointer macro `CP` is used with `.`, whose struct member points to another struct, and a member named like a `--cflag -Dmemb=a` macro; it checks that the fresh run writes `CP->a + cp.next->v + cp.memb` and that the run from the cache writes the same C (`diff -r`), and both mutations now fail it. Also fixed: the "context added" step checks that the first run rewrites the cache; `cache_key` asks libclang for its version only when some module has a header, so a program that imports none still never calls libclang, as `read_c_headers`' doc comment says; `docs/build.md` names `[build]` and profile `cflags` among libclang's flags and says "A change to any of these" where the plan's text said "Any other change". Left as they are: `load_cache` and `save_cache` keep the plan's bodies, each about 50 code lines, since splitting them adds lines to a total already over budget; a failed rename of the `.new` file is not reported, which only makes the next run read the headers again; and `files_digest` stays in the cache's code commit, as a refactor the cache needs.
- **Audit, round 2**: the plan's `save_cache` renamed the `.new` file over the cache even when `write_file` had failed, say on a full disk, and a cut-off file keeps its key and files digest, so the next run would have read it as a whole cache. The rename now happens only after a successful write (4 lines), as the plan's "a run that stops while writing leaves the old cache" intends. The size is now 291 lines in total and 204 of code.
- **Audit, round 3**: no blocking findings. One advisory was fixed: the step that adds a second context now gives `more_get` `[[nodiscard]]` and checks the warning on the run that reads the headers and on the run that reads the cache, not only the cache's time stamp. Left as advisories: the length of `load_cache` and `save_cache` (round 1); a hand-edited cache whose key and digest still match can stop cove without a message (a name line before any `context` line, or a bad index), as the plan's Potential Challenges accepts; the files digest is taken after the parses, so a header edited during a run is missed until the next change, as with the `.sum` records; a listed file that cannot be read again turns the cache off without a message.
- **Test-first order**: `tests/project/test_c_header_cache.sh` was written before any source change and failed at its first check of the cache file (line 31); after the change all 208 tests pass. The audit's additions to it were checked against the two mutations they target before the fix was folded in.
- **Follow-up (user request, 2026-11-18)**: the round 3 advisories and the length of `load_cache` and `save_cache` are fixed. Each file's digest is now taken from the text libclang parsed (`clang_getFileContents`, while the unit is open) and listed beside the file, `<digest> <path>`, instead of one digest of every file read from disk after the parses; so a header edited during a run no longer leaves a cache that matches the edit, and no file is read again when writing, so none can turn the cache off. The cache file's first line is a digest of the rest, checked before anything is read, so a hand-edited or cut-off file is ignored and written again; that makes the `.new` file and its rename unnecessary, and with them the unreported rename failure. `load_cache` keeps the checks and `read_entries` reads the rest; `save_cache` writes the head and the file, `write_entries` the tags, types, members, names and C macros. `read_file` is now public in `support/source.h`, beside a new `text_digest`, which `files_digest` uses too. `src/` grows by 23 more lines (66 added, 43 removed), so 314 in total against the plan's 240; the user accepted the overrun. `tests/project/test_c_header_cache.sh` now edits one `context` line of the cache, which made the old `load_cache` throw, and then cuts the file to 100 bytes; each run must rewrite the same cache and the same C.
- **Rebased on c-struct-features' follow-up (2026-11-18)**: `TagInfo::name` is now the name messages use (`struct tm`, `struct <anonymous>`, or a typedef's, `div_t`), never empty, and `anonymous_c_tag` takes the typedef's name. A `tag` line now holds that name to the end of the line, and `read_entries` gives it back to `c_tag` when it is the keyword and a name of the tag's own, else to `anonymous_c_tag`. The equivalence check was run again: all 196 `run`, `diagnostics` and `errors` cases give byte-identical C, stderr and exit status when read from the cache, 59 of them reading it.
