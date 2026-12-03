# Editor Import Completion — Implementation Plan

## Overview

Import completion in the VS Code extension, in two parts:

- **Paths.** After `import ` (or `export import `), Ctrl+Space offers the modules the file can import, one path segment at a time; after `import std::` it offers what is under `std`.
- **Lists.** Inside an import's `{ … }`, as in `import std::io { open_‸ }`, it offers exactly the names that list can name, also for a module the file does not import yet.

Today the provider has no import context ([editors/vscode/completion.js:64](../editors/vscode/completion.js#L64) `complete`): `import std::` reaches `moduleNames`, which knows only the modules the file already binds, and inside `{ }` the scope names answer.

The compiler makes the path list. `cove check --index` writes one `importable` line per module an import could name in the build: the loaded modules by their files, then every module that module search finds in the source root, each `COVE_PATH` directory and the system directory ([spec 2.6](../docs/spec.md#26-finding-modules), [2.7](../docs/spec.md#27-target-files)). The search rule moves out of `ModuleLoader::find_or_add` ([src/modules/module_graph.cpp:281](../src/modules/module_graph.cpp#L281)) into a free function `locate`, which both the loader and the new `importable_modules` call, so the list follows the search by construction, the unknown-target error and the record of looked-at files included. The index writer ([src/sema/index.cpp:1602](../src/sema/index.cpp#L1602) `write_index`) prints the lines; `parseIndex` reads them; `completion.js` turns them into items.

A list's names are what `m::name` reaches for its module, minus what a list cannot hold. They come from the module's `export` and `passes` lines through `exportsOf`, as `m::` completion takes them. When the answering index has not loaded the module, the extension checks the document once with that statement's list taken out (`import std::io;`), through `checkWith`, and reads the names from that check's index. The result is kept per index, file and statement path. Lists need no compiler change.

Every path and line number below is as on `main` at 13e07593.

**Size budget (hard).** `src/`: at most **95 code lines** of net growth, about **155** with the doc comments and blank lines the conventions add. `editors/vscode/`: at most **90 code lines** of net growth, about **150** in all: about 25 for paths and 60 for lists. Code lines are counted by `## Verification`'s size formula; tests and documents are not counted.[^budget] The user raised both by about 5 code lines on 2026-12-03, to **100** for `src/` and **95** for `editors/vscode/`, for the two fixes decided then (below), and `src/` again, to **102**, for test files' helper modules, decided the same day.

---

## Decisions Made by the User

All of 2026-12-02:

- After `import ` Ctrl+Space offers the modules that can be imported; after `import std::` it offers what is under `std`.
- Inside `{ … }` of an import list it offers the names the list can name, also for a module the file does not import yet (`import std::io { open_‸ }`). Headers after `import c` stay out of scope.
- The path list while an import is half-typed comes from the last index, a known gap. The user's words: "When you're typing an import, the only thing that you're interested in is that import. So as long as the developer gets good suggestions when typing, then it's fine." That sets the bar: the suggestions for the import being typed must be good.
- Source-root `*_test` modules stay out of the path list.
- The cost of walking a single file's directory on every check (a loose file in `$HOME`) stays a known gap for now.
- An import statement that does not start its line, or whose path is on the next line, stays a known gap. Since then, main's `importstmt` lines give every statement's places. That closes this gap except for statements on lines edited since the last index.[^text-imports]

Of 2026-12-03, on the implementation's questions ("Go for the recommendations"):

- The empty import list with no reason, when the extra check prints no index or does not load the module, becomes a follow-up plan that reports the reason; this branch keeps it as a known gap, noting that plan.
- In a file no index holds, the modules its other import statements name are left out of the path list too, read from its text as `listAt` reads the statement being typed; the `editors/vscode/` budget grows by about 5 code lines for it.
- Unsaved files under linked directories are listed under every path the walk reaches them by, as saved files are, added as the walk enters each directory; the `src/` budget grows by about 5 code lines for it.
- Later that day ("agreed", on a review's FOUND LATER that a test file is never offered the helper test modules spec 7.8 lets it import): source-root `*_test` modules stay out of the path list except in a test file, where they are offered; a small budget rise for it.

Standing decisions:

- Accurate information comes first (2026-11-30): the information comes from the compiler, not from the extension re-deriving module search.
- Editor features come from `cove check --index`, with no language server (2026-11-26); minimal designs with a hard budget per plan.

The rest of this plan is plan choices.

---

## Architecture Decisions

### The compiler lists the modules, as `importable` index lines

`write_index` prints, after the `skip` lines and before the `unused` count line and the `keyword` lines, one line per module an import could name:

```text
importable|source/geo.cove|geo
importable|source/net/http.cove|net::http
importable|/usr/local/lib/cove/std/io.cove|std::io
```

Three fields: `importable`, the module's file as diagnostics name it, and its module path. Lines are sorted by module path. The precedent is the `keyword` lines: program-wide facts the extension cannot compute, written once per index and read by completion ([src/sema/index.cpp:1643](../src/sema/index.cpp#L1643)).[^no-query]

### `importable` beside `module`

The index already has a `module` line, with the same fields, for each loaded module ([src/sema/index.cpp:172](../src/sema/index.cpp#L172)). It is a fact about loaded files: their names, for qualifiers in `cove query` and for telling a module's file. `importable` answers another question: what an import could name, loaded or not, test files left out. So it is a line kind of its own.[^two-kinds]

### One search rule: `locate`, shared by the loader and the listing

The search of `find_or_add` (lines 296-326) becomes the free function `locate`. It tries the search directories in order, only the system directory for `std::…` (spec 2.6). In each directory it first asks `unknown_target_file`, which reports while the target is unknown (driver-process-facts' `Program::target_problem`), then asks `module_file`, the target file before `<path>.cove` (spec 2.7). It stops at the first file that exists. `module_file` ([module_graph.cpp:233](../src/modules/module_graph.cpp#L233)) and `unknown_target_file` (line 255) leave the class as free functions taking what they read. `module_file` appends each path it tests to a list the caller passes, which `find_or_add` makes `Program::looked_files` (read by `--watch`) and the listing makes null, since the listing is not the pre-pass.

`find_or_add` keeps its segment check, its two errors and its `module_dirs` bookkeeping, and calls `locate`. `importable_modules` calls the same `locate` and lists a module only when it found a file. So a module is listed exactly when an import of it would load that file, and a module whose import would report the unknown-target error is not listed.

This is a restructuring of `find_or_add`, done so that the search rule exists once.

### What `importable_modules` lists

The module an import of a name would bind in this build, for every name some file could give:

1. **Each loaded module, by its file.** `find_or_add` returns an already loaded module by name before searching ([module_graph.cpp:284](../src/modules/module_graph.cpp#L284)), so an entry file, a script's module `main` and a test file are what an import of their names binds.[^loaded-first]
2. **Each other candidate path that `locate` finds.** A candidate is the module path of a `.cove` file under a search directory (`module_candidates`): the walked files and the files `--unsaved` gave a text for, which `source_exists` counts as on disk. A last segment ending in `.<arch>`, the build's architecture, loses that suffix, so a target file gives its module's path. A path with an invalid segment is dropped, which also drops another architecture's target file (`group.aarch64` has a dot).
3. **Not a test file of the source root**: a module found in the source root whose name ends in `_test` (spec 7.8) is left out.[^test-files]

The walk follows links to directories, enters each directory once by its canonical path, and does not enter a directory whose name cannot be a module segment (`is_valid_module_segment`: a dot-directory, `bad-name`, a keyword such as `int`), since no importable module is under it.[^links]

| Files (target `x86_64`, `COVE_PATH=path`, `COVE_HOME=home`) | Line written |
|---|---|
| `source/net/greet.cove`, `path/net/greet.cove` | `importable\|source/net/greet.cove\|net::greet`: the source root comes first |
| `path/std/text.cove`, `home/std/text.cove` | `importable\|<abs>/home/std/text.cove\|std::text`: `std` only from the system directory |
| `source/group.cove`, `source/group.x86_64.cove` | `importable\|source/group.x86_64.cove\|group` |
| `source/only.aarch64.cove` alone | none: `only` cannot be found on `x86_64` |
| `source/main.cove` (the entry), `source/main.x86_64.cove` | `importable\|source/main.cove\|main`: the loaded entry wins |
| `source/main_test.cove` | none: a test file of the source root |
| `path/tool_test.cove` | `importable\|<abs>/path/tool_test.cove\|tool_test`: not in the source root |
| `source/.hidden/x.cove`, `source/bad-name/y.cove`, `source/int/z.cove` | none: no module can be under those directories |
| `source/group.cove`, `source/group.x86_64.cove`, the target unknown | none: its import reports that Cove cannot tell which file is `group` |

Both a project's checks (program and `--tests`) and a single file's write the lines, as all go through `write_index`.

### The extension offers the next path segment

On a line whose text before the cursor matches `IMPORT_PATH`, `complete` returns `importItems` and nothing else. `IMPORT_PATH` is `import` or `export import`, then zero or more `name ::`, then a partial word; spaces around `::` are allowed and taken out of the prefix.

`importItems` takes each `importable` module under the typed prefix and offers its next segment. A module that ends there gives a **module item**: kind `Module`, its file as the detail, inserted bare. A segment with modules further down gives a **folder item**: kind `Folder`, inserted with `::`, and the suggest command, so the list opens again, as a module name in scope completion does ([completion.js:289](../editors/vscode/completion.js#L289)). A segment that is both gets both items.[^both-items] Items sort alphabetically (rank 0).[^alphabetical]

Two kinds of module are left out, since importing them is an error ([module_graph.cpp:210](../src/modules/module_graph.cpp#L210), [:219](../src/modules/module_graph.cpp#L219)):

- the document's own module: the `importable` line whose file is the document's;
- each module another import statement of the document names: module.js's `importsOf(found.index, file)` ([editors/vscode/module.js:100](../editors/vscode/module.js#L100)), the index's `importstmt` places. A statement counts when its first and last lines map to the document now (`found.mapping.toCurrent` is not -1) and neither is the cursor's line.[^text-imports]

With the hand-written index of `## Expected Behaviour` (geo, main, net::http, std::io, std::libc, std::libc::math, std::posix::signal) and the document `source/main.cove` holding `import geo;` and `import std::io as out;`:

| Text before the cursor | Items (label, kind) |
|---|---|
| `import ` | `net` Folder, `std` Folder |
| `import std::` | `libc` Module, `libc` Folder, `posix` Folder |
| `import std :: li` | `libc` Module, `libc` Folder, `posix` Folder (VS Code filters by `li`) |
| `export import std::libc::` | `math` Module |
| `import std::` on the line of `import std::io as out;` | `io` Module, `libc` Module, `libc` Folder, `posix` Folder |
| `import nothing::` | none |
| `import std::io { ` | not a path: the list items below |
| `import std::io as ` | neither: the other contexts answer, as today |

### Which index answers

The index that holds the document (`entryOf`, [editors/vscode/index.js:199](../editors/vscode/index.js#L199)), else the index of the document's own target (`indexes.get(keyOf(checkTarget(file)))`), so a new module that nothing imports yet still gets completion. While an import names no module yet, the check stops in the import pre-pass and prints no index. `update` ([index.js:109](../editors/vscode/index.js#L109)) then keeps the earlier index as the same object and the status bar says `Cove: earlier index`, so completion answers from that index's lines.[^kept-index]

### Inside `{ }`: exactly what the list can name

A list `import a::b { … }`, and an `export import` list, can name each name for which `b::name` names one declaration, statics only in a test file, and each C name or macro `a::b` exposes, but no name containing `__` (spec 2.2, 2.5; `bind_selected_names`, [src/sema/collect.cpp:426](../src/sema/collect.cpp#L426), and `lookup_exported`, [src/sema/lookup.cpp:279](../src/sema/lookup.cpp#L279)). `{ * }` must be the list's only entry. `listItems` offers:

- what `m::name` reaches for the module, as `moduleNames` computes it, ranked the same way (own names first, then re-exports by depth, C names last), with Cove `_` names only in their own file by completion's existing rule;
- without names containing `__`, which a list cannot hold (a `__` C name a module lists after `import c` is in its export lines);
- without the names this list already holds, entries before and after the cursor, each by its name before `as`;
- `*` when the list holds no other entry;
- nothing after `as`, where a new name is being chosen.

Every item inserts its name bare: in a list, a function takes no brackets and a type no space.

With `shapes.cove` holding `struct Circle`, `int area(int)`, `static int hidden`, `int _private`, `import c "shapes.h" { __low };` (`shapes.h` defines `SHAPES_MAX`) and `export import shapes::extra;` (`int make(void)`), in `source/main.cove`:

| Text, `‸` the cursor | Offered |
|---|---|
| `import shapes { ‸ }` | `Circle`, `area`, `make`, `SHAPES_MAX`, `*` |
| `import shapes { area, ‸ }` | `Circle`, `make`, `SHAPES_MAX` |
| `import shapes { ‸ , area }` | `Circle`, `make`, `SHAPES_MAX` |
| `import shapes { area as ‸ }` | none |
| `import shapes {` / `    area,` / `    ‸` / `}` over four lines | `Circle`, `make`, `SHAPES_MAX` |

`hidden` would be offered only in a test file. `_private` is offered only in `shapes.cove` itself, and `__low` never.

### Where a list's names come from

`listItems` finds the module's file from the answering index's `importable` lines, by the statement's path:

1. **The answering index has loaded the module** (its `module` lines name the file: `index.modules.has(file)`): the names come from its export lines, with no check. This covers a list added to an existing import, and a module the build imports elsewhere.
2. **Otherwise**: `withoutList` checks the document's own target through `checkWith` ([editors/vscode/check.js:317](../editors/vscode/check.js#L317)), with the document's text changed so that the statement is `import a::b;`, and reads the names from that check's index, where the module is now loaded. Its `importable` lines give the module's file again.

The statement's lines, from its head to the line of its `}`, become the head up to `{` and `;`, followed by empty lines, so every other line keeps its number. A check of the text as it is cannot answer: a list being typed fails the import pre-pass (`{ op` with no `}`, no `;` after `}`) or declaration collection (`op` is no declaration), and either stops the check before the index.[^list-source]

Each such check is kept in a `WeakMap` keyed by the answering index, then by the document's file and the statement's path, as a promise. While the list is typed, the checks of the current text keep stopping, and `update` keeps the same index object, so the check runs once per module. A check that prints an index replaces the object, which drops what was kept.[^list-cache] No check runs in a workspace that is not trusted, as no other check does there ([check.js:49](../editors/vscode/check.js#L49)). A check that prints no index, because of an error elsewhere in the text, gives no names: its diagnostics are not shown, and the regular check's are.

### The list being typed is read from the text

`listAt` finds the statement around the cursor from the document's text.

- **Where it starts:** the nearest line at or above the cursor that starts an import (`IMPORT_HEAD`).
- **What it must look like:** the text from there to the cursor must match `IMPORT_LIST`: an optional `export`, `import`, a module path, an optional `as name`, `{`, then entries with no `{` or `}`.
- **Where it ends:** at the first `}` after the cursor, on its line or a later one. If a line that starts another import comes first, it ends at the cursor's line.

The last index's `importstmt` and `importentry` lines describe the statement as it was before the edit. Its lines are the ones being edited, which `lineMapping` marks changed, so those places give nothing for the statement being typed. The text is the only source.[^text-imports]

---

## Public API

```cpp
// src/modules/module_graph.h, after library_dirs (line 58)
/**
 * Every module an import could name in `program`'s build, by module path, to its file as diagnostics name it: each
 * loaded module, then each module path of a `.cove` file under a search directory, unsaved ones included, that module
 * search finds (spec 2.6, 2.7); a test file of the source root (spec 7.8) left out.
 */
std::map<std::string, std::string> importable_modules(const Program &program);

// src/program.h, struct Program, after module_dirs (line 218)
/** The source root, then each library directory, in search order (spec 2.6); set when the program is loaded. */
std::vector<std::string> search_dirs;
```

Index line: `importable`, file, module path (three fields). `editors/vscode/completion.js` exports `listAt` beside its other exports, for the tests.

---

## Internal Structure

`src/modules/module_graph.cpp`, anonymous namespace, after `is_valid_module_segment`:

```cpp
/** The end of a test file's module name (spec 7.8), as find_test_files' `_test.cove`. */
constexpr std::string_view TEST_MODULE_SUFFIX = "_test";

// module_file(dir, stem, arch, tested): the body of today's member, with `arch` for _program.target_arch and each
// tested path appended to *tested when tested is not null.
fs::path module_file(const fs::path &dir, const std::string &stem, const std::string &arch,
                     std::vector<std::string> *tested);

// unknown_target_file(program, dir, stem): today's const member, reading program.target_arch and target_problem.
std::string unknown_target_file(const Program &program, const fs::path &dir, const std::string &stem);

/** What module search finds for one module path (spec 2.6, 2.7). */
struct Located {
    fs::path file;               // the module's file; empty when none is found
    size_t dir = 0;              // the index in the search directories of the one holding it
    std::string unknown_target;  // a target file that leaves the module's file unknown, while the target is unknown
    std::string looked;          // each file tried, quoted, for the "cannot find" error
};

/**
 * Search `dirs` for the module at `path`, whose segments are valid: the first directory, only the last one, the system
 * directory, for `std::…`, where a target file leaves the file unknown or where the module's file exists.
 *
 * @param tested - receives each path module_file tests; null for none.
 */
Located locate(const Program &program, const std::vector<fs::path> &dirs, const std::vector<std::string> &path,
               std::vector<std::string> *tested) {
    Located found;
    std::string stem = join_path(path, "/");

    // A std module comes only from the system directory, the last one searched (spec 2.6).
    for (size_t i = path.front() == STD_SEGMENT ? dirs.size() - 1 : 0; i < dirs.size(); i++) {
        // unknown_target_file not empty: set found.unknown_target and return found.
        // file = module_file(dirs[i], stem, program.target_arch, tested); source_exists: set file and dir, return;
        // else append the quoted file to found.looked.
    }

    return found;
}

/** Add the module path of the file at `relative` under a search directory, if it ends in `.cove` (spec 2.7). */
void add_candidate(fs::path relative, const std::string &arch, std::set<std::vector<std::string>> &paths);
    // strip `.cove`; strip `.<arch>` when arch is not empty and it is the extension now; push each part's string

/** The module paths of the `.cove` files under each of `dirs`, walked and unsaved (read_unsaved). */
std::set<std::vector<std::string>> module_candidates(const std::vector<fs::path> &dirs, const std::string &arch);
```

`find_or_add` after the segment check, in place of lines 296-326:

```cpp
Located found = locate(_program, _dirs, import.path, &_program.looked_files);

if (!found.unknown_target.empty()) {
    // today's error: "Cove cannot tell which file is module '…': '…' is a target file, and the target is unknown, as
    // " + _program.target_problem + " (spec 2.7)"; return nullptr
}

if (found.file.empty()) {
    error(import.loc, "cannot find module '" + name + "' (looked for " + found.looked + ")");

    return nullptr;
}
// module_dirs bookkeeping with _dirs[found.dir], then add_module(import.path, found.file, found.dir == 0)
```

`module_candidates`, per directory `dir`:

```cpp
std::error_code ec;
std::error_code ignored;  // a broken link is neither a directory nor a file
fs::path inside = fs::weakly_canonical(dir, ignored);
std::set<fs::path> entered = {inside};  // each directory once, so that a link back to a parent ends
auto options = fs::directory_options::follow_directory_symlink | fs::directory_options::skip_permission_denied;

for (fs::recursive_directory_iterator entry(dir, options, ec), end; !ec && entry != end; entry.increment(ec)) {
    if (!entry->is_directory(ignored)) {
        add_candidate(entry->path().lexically_relative(dir), arch, paths);
    } else if (!is_valid_module_segment(entry->path().filename().string()) ||
               !entered.insert(fs::canonical(entry->path(), ignored)).second) {
        entry.disable_recursion_pending();
    }
}

for (const std::string &unsaved : unsaved_paths()) {  // canonical paths
    fs::path relative = fs::path(unsaved).lexically_relative(inside);
    // add_candidate when relative is not empty and does not start with ".."
}
```

`importable_modules`:

```cpp
std::vector<fs::path> dirs(program.search_dirs.begin(), program.search_dirs.end());
std::map<std::string, std::string> found;
std::set<std::string> seen;  // names decided, listed or left out
auto add = [&](const std::string &name, const std::string &file, bool in_root) {
    // A test file of the source root is an entry of the test build, not a module to import (spec 7.8).
    if (seen.insert(name).second && !(in_root && name.ends_with(TEST_MODULE_SUFFIX))) {
        found.emplace(name, file);
    }
};

for (const auto &module : program.modules) {
    add(module->name, module->file->path, module->in_source_root);
}

for (const std::vector<std::string> &path : module_candidates(dirs, program.target_arch)) {
    // skip unless every segment is_valid_module_segment; Located at = locate(program, dirs, path, nullptr);
    // add when at.file is not empty, in_root = (at.dir == 0)
}

return found;
```

`editors/vscode/completion.js`, the path part:

```js
/** An import path being typed: `import` or `export import`, the segments typed with their `::` (group 1), a word. */
const IMPORT_PATH = /^\s*(?:export\s+)?import\s+((?:[A-Za-z_]\w*\s*::\s*)*)\w*$/;

function importItems(index, found, document, position, prefix) {
    const now = line => found.mapping.toCurrent(line);
    const other = im => now(im.line) >= 0 && now(im.endLine) >= 0 && now(im.line) !== position.line &&
        now(im.endLine) !== position.line;
    const taken = new Set(found ? importsOf(found.index, document.uri.fsPath).filter(other).map(im => im.path) : []);
    const items = new Map();

    for (const m of index?.importable ?? []) {
        const [next, ...rest] = m.name.slice(prefix.length).split('::');

        if (m.name.startsWith(prefix) && m.file !== document.uri.fsPath && !taken.has(m.name)) {
            const key = rest.length ? `${next}::` : next;
            items.has(key) || items.set(key, rest.length ? { name: next, kind: 'folder', file: '', rank: 0 }
                : { name: next, kind: 'module', file: '', type: m.file, rank: 0 });
        }
    }

    return index ? itemsFrom(index, items, '') : undefined;
}
```

With `file: ''`, `item` reads no declaration and sets `detail` to `member.type`, and a `module` item gets no `insertText`.

The list part:

```js
/** A line starting an import statement, of a module or a C header. */
const IMPORT_HEAD = /^\s*(?:export\s+)?import\b/;

/** An import list being typed up to the cursor: the path (group 1), an `as` (group 2), the entries after `{` (group 3). */
const IMPORT_LIST = /^\s*(?:export\s+)?import\s+([A-Za-z_]\w*(?:\s*::\s*[A-Za-z_]\w*)*)(\s+as\s+\w+)?\s*\{([^{}]*)$/;

/** Each answering index's checks without a list, by `<file>\0<path>`: promises of an index or null. */
const listChecks = new WeakMap();

/**
 * The import list the cursor is in, from the document's text; null when it is in none.
 *
 * @returns `{ path, head, end, statement, listed, star, renaming }`: the path with `::` and no spaces; the statement's
 * first and last line; its text without the list, `import a::b;`; the names of the other entries, each before `as`;
 * whether no other entry is listed; whether the cursor's entry has an `as`.
 */
function listAt(document, position) {
    // head: the nearest line at or above position.line matching IMPORT_HEAD; before: lines head..cursor, joined by
    // '\n', the cursor's line cut at the cursor; m = before.match(IMPORT_LIST), else null.
    // end: the first line from position.line holding a `}` (after the cursor on its own line), stopping before a
    // line matching IMPORT_HEAD; else position.line. after: the text from the cursor to that `}`.
    // pieces = (m[3] + after).split(','); the cursor's piece is number m[3].split(',').length - 1.
    // listed: each other piece's first token (/^\s*([A-Za-z_]\w*|\*)/); star: every other piece blank;
    // renaming: the cursor's piece before the cursor is not /^\s*\w*$/.
    // statement: before up to its `{` (before.length - m[3].length - 1), newlines as spaces, trimmed, plus ';'.
}

/** The index of a check of `document` with the list's statement written without its list; kept per `index`. */
function withoutList(index, document, list) {
    const checks = listChecks.get(index) ?? listChecks.set(index, new Map()).get(index);
    const key = `${document.uri.fsPath}\0${list.path}`;

    if (!checks.has(key)) {
        const lines = document.getText().split('\n');
        lines.splice(list.head, list.end - list.head + 1, list.statement, ...Array(list.end - list.head).fill(''));
        const target = checkTarget(document.uri.fsPath);
        checks.set(key, checkWith(target, new Map([[document.uri.fsPath, lines.join('\n')]]))
            .then(run => (run.stdout ? parseIndex(target.cwd, run.stdout, run.texts) : null), () => null));
    }

    return checks.get(key);
}

async function listItems(index, document, list) {
    const fileIn = i => i?.importable.find(m => m.name === list.path)?.file;
    const source = list.renaming || !index ? null : index.modules.has(fileIn(index)) ? index
        : vscode.workspace.isTrusted ? await withoutList(index, document, list) : null;
    const names = fileIn(source) ? reachedNames(source, document.uri.fsPath, fileIn(source)) : new Map();
    // delete each name containing '__' or in list.listed; when list.star, set '*' as { name: '*', kind: 'keyword',
    // file: '', rank: 0 }
    return source ? itemsFrom(source, names, '').map(i => Object.assign(i, { insertText: i.label })) : [];
}
```

Two refactors make the shared pieces callable:

- `reachedNames(index, file, moduleFile)` is `moduleNames`' body after its binding lookup ([completion.js:153-160](../editors/vscode/completion.js#L153), with `binding.file` as `moduleFile` and `found.index` as `index`). `moduleNames(found, file, name)` becomes the lookup and `binding ? reachedNames(found.index, file, binding.file) : new Map()`.
- `itemsFrom(index, names, space)` is `complete`'s item building (lines 78-89: `texts`, `read`, `linesOf`, `span`, `doc`, then the `map` over `item`), with `found.index` as `index`, returning the array. `complete` keeps `names ? itemsFrom(found.index, names, atEnd ? ' ' : '') : undefined`.

---

## Ordered Implementation Steps

1. **`src/program.h`.** Add `search_dirs` after `module_dirs` (line 218) as `## Public API` shows. Check: `grep -n 'search_dirs' src/program.h` finds it.
2. **`src/modules/module_graph.cpp`, the search.**
    - Add `#include <map>` and `#include <set>`.
    - Add `TEST_MODULE_SUFFIX` after `SELF_EXE` (line 35).
    - Move `ModuleLoader::module_file` (lines 228-249) and `unknown_target_file` (lines 251-277) out of the class, before `class ModuleLoader`, as the free functions of `## Internal Structure`. Their bodies are otherwise unchanged; `module_file` appends to `*tested` where it pushed to `_program.looked_files`.
    - Add `Located` and `locate` after them.
    - In `find_or_add`, replace the lines from `std::string stem = …` to the `return nullptr;` after the "cannot find module" error (lines 296-326) with the code of `## Internal Structure`, keeping both error texts, the `module_dirs` push and `add_module`.
    - In `search_dirs` (line 432), after `program.module_dirs = …` (line 440), set `program.search_dirs` to the root's string followed by `library_dirs`.
    - Check: `make` builds; `tests/project/test_module_search_path.sh`, `test_target_files.sh` and `test_watch.sh` pass unchanged (the error texts and the looked-at files are the same).
3. **`src/modules/module_graph.cpp`, the listing.** Add `add_candidate` and `module_candidates` in the anonymous namespace after `locate`, and `importable_modules` after `load_files` (line 624), as `## Internal Structure` shows. Declare it in `src/modules/module_graph.h` after `library_dirs` (line 58), with `#include <map>`.
4. **`src/sema/index.cpp`.** `#include "modules/module_graph.h"`. In `write_index`, after the `skip` loop (lines 1632-1637) and before `if (unused == nullptr)` (line 1639), write `importable\t<file>\t<name>\n` for each entry of `importable_modules(program)`, under the comment `// Each module an import could name, so that an editor completes import paths (spec 2.6).` Update the doc comment of `write_index` in `src/sema/index.h` to name the importable lines before the keyword lines. Check: in `tests/project/fixture`, `COVE_PATH=path COVE_HOME=home build/debug_checked/cove check --index | grep '^importable'` prints `main`, `net::greet` (source's), `ab`, `extra` and `std::text` (home's).
5. **`editors/vscode/index.js`.** Add `importable: 3` to `FIELDS` (lines 27-30); in `parseIndex` declare `const importable = [];` beside the other collections (line 487), add `importable: f => importable.push({ file: fileOf(f[1]), name: f[2] }),` to `lines` after `tag` (line 531), and add `importable` to the `Object.assign` (line 586). Check: `node --check editors/vscode/index.js`.
6. **`editors/vscode/completion.js`, the refactors and paths.**
    - Requires: `checkTarget, keyOf` from `./check` (line 15), `indexes` from `./index` (line 16), and `const { importsOf } = require('./module');`.
    - Make the two refactors of `## Internal Structure`: `reachedNames` out of `moduleNames` (line 152), `itemsFrom` out of `complete` (lines 78-89).
    - `ITEM_KINDS` (lines 19-21): add `module: 'Module', folder: 'Folder'`.
    - Add `IMPORT_PATH` after `FUNCTION_BLOCKS` (line 41), with its doc comment.
    - In `complete`, directly after `const file = document.uri.fsPath;` (line 69) and before `const saved`, add: when `before.match(IMPORT_PATH)` matches, return `importItems(found?.index ?? indexes.get(keyOf(checkTarget(file))), found, document, position, match[1].replace(/\s+/g, ''))`. It must come before line 72, which reads `found.index` when `found` is null.
    - Add `importItems` after `complete`, with a JSDoc comment (`@param index` the index answering, or undefined; `@param found` the document's entry, or null; `@param position` the cursor, whose line holds the statement being typed; `@param prefix` the segments typed, with `::`, spaces taken out; `@returns` the items, or undefined with no index).
    - In `item` (line 289), treat `folder` like `namespace`: `if (member.kind === 'namespace' || member.kind === 'folder')`. Update `item`'s and `complete`'s doc comments and the file's header comment (lines 5-11) to name the import contexts.
    - Check: `node --check editors/vscode/completion.js`; `grep -n "require('./completion')" editors/vscode/module.js editors/vscode/refactor.js editors/vscode/check.js editors/vscode/index.js` finds nothing (no require cycle); `grep -n 'moduleNames(' editors/vscode/completion.js` shows the definition and the one call in `qualified`.
7. **`editors/vscode/completion.js`, lists.**
    - Requires: `checkWith` from `./check`, `parseIndex` from `./index`.
    - Add `IMPORT_HEAD`, `IMPORT_LIST`, `listChecks`, then `listAt`, `withoutList` and `listItems` after `importItems`, each with a JSDoc comment.
    - In `complete`, before the path branch of step 6: `const list = listAt(document, position);` and, when it is not null, `return listItems(found?.index ?? indexes.get(keyOf(checkTarget(file))), document, list);`. The provider may now return a promise, which `ready` passes on.
    - Add `listAt` to `module.exports` (line 330).
    - Check: `node --check editors/vscode/completion.js`.
8. **Tests**, the rows of `## Expected Behaviour`:
    - `tests/project/test_index.sh`: add `/^importable|/d` to `index()`'s `sed` (line 18) and say so in its comment (lines 15-16), so the exact expectations stay as they are; add a part at the end for the importable lines (rows 1-13).
    - `tests/project/test_vscode.sh`: after the hand-written block that ends at line 1091, a hand-written index for import paths (rows 14-22), then a project checked with the real `cove` for lists (rows 23-32).
9. **Documents**, as `## Documentation Impact` lists.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/program.h` |
| Modify | `src/modules/module_graph.h` |
| Modify | `src/modules/module_graph.cpp` |
| Modify | `src/sema/index.h` |
| Modify | `src/sema/index.cpp` |
| Modify | `editors/vscode/index.js` |
| Modify | `editors/vscode/completion.js` |
| Modify | `tests/project/test_index.sh` |
| Modify | `tests/project/test_vscode.sh` |
| Modify | `docs/build.md` |
| Modify | `docs/editors.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/editor-completion.md` |
| Modify | `.agents/ssot/README.md` |

---

## Expected Behaviour

**The index** (unit, `tests/project/test_index.sh`). A project `imp/` beside the fixture's `path/` and `home/`, checked as `(cd imp && COVE_PATH=../path:extra_path COVE_HOME=../home "$COVE" check --index)`, with `host=$(uname -m)` and `other` the other architecture as `test_target_files.sh` sets them. `imp/source/main.cove` is `int main() {\n    return 0;\n}\n`; every other file holds `int f$N(void);` for a distinct `N`. `P` is the test's directory.

| # | Setup | Expected `importable` lines (`\|` for tab) |
|---|---|---|
| 1 | the files below, all at once | exactly, in this order: `P/path/ab.cove\|ab`, `P/path/extra.cove\|extra`, `source/far/thing.cove\|far::thing`, `source/group.$host.cove\|group`, `source/main.cove\|main`, `source/net/greet.cove\|net::greet`, `P/home/std/text.cove\|std::text`, `P/imp/extra_path/tool_test.cove\|tool_test` |
| 2 | `source/net/greet.cove` beside the fixture's `path/net/greet.cove` | `net::greet` once, the source root's file |
| 3 | the fixture's `path/std/text.cove` and `home/std/text.cove` | `std::text` once, home's file |
| 4 | `source/group.cove` and `source/group.$host.cove` | `group`, the target file |
| 5 | `source/only.$other.cove` alone | no `only` |
| 6 | `source/main_test.cove`, `source/net/greet_test.cove` | neither |
| 7 | `extra_path/tool_test.cove` | `tool_test`: outside the source root |
| 8 | `source/.hidden/x.cove`, `source/bad-name/y.cove`, `source/int/z.cove` | none of them |
| 9 | `linked/thing.cove` and the link `source/far -> ../linked` | `far::thing`, file `source/far/thing.cove` |
| 10 | the link `source/net/up -> ..` | no name containing `up`; the check ends |
| 11 | `--unsaved` with `0 source/fresh.cove` and no such file on disk | `source/fresh.cove\|fresh` among the lines |
| 12 | the existing `loose/one.cove` part (line 261), plus `loose/two.cove` | `one.cove\|one` and `two.cove\|two` |
| 13 | row 1's files, checked with `--cc` naming a compiler that does not exist, so the target is unknown | no `group` line, as its import reports the unknown target |

Also: `cove check --tests --index` in `imp/` with `COVE_PATH` and `COVE_HOME` unset lists `main` (`source/main.cove`) and no `main_test`; a check that stops in name resolution still prints nothing at all (the existing test at line 242).

**Paths** (unit, `tests/project/test_vscode.sh`, hand-written index through `registerIndex(...).update(checkTarget(file), text)` and the provider, as the block at line 1073 does). A project directory `imp/` with `cove.project` and `source/main.cove` saved with the lines `import geo;` and `import std::io as out;`; each document is that text with the line under test added as line 3. The index text, tabs written as `|`:

```text
use|source/main.cove|1|8|3|namespace|source/geo.cove|1|1||||
importstmt|source/main.cove|1|1|1|8|1|11|1|11|0|0|0|0|1|11|geo|geo
importstmt|source/main.cove|2|1|2|8|2|15|2|22|0|0|0|0|2|22|std::io|out
importable|source/geo.cove|geo
importable|source/main.cove|main
importable|source/net/http.cove|net::http
importable|/sys/std/io.cove|std::io
importable|/sys/std/libc.cove|std::libc
importable|/sys/std/libc/math.cove|std::libc::math
importable|/sys/std/posix/signal.cove|std::posix::signal
```

| # | Line typed, cursor at its end | Labels and kinds |
|---|---|---|
| 14 | `import ` | `net` Folder, `std` Folder: `geo` imported on line 1, `main` the document's own |
| 15 | `import std::` | `libc` Module, `libc` Folder, `posix` Folder: `io` imported on line 2 |
| 16 | `import std :: li` | the same as 15 |
| 17 | `export import std::libc::` | `math` Module |
| 18 | `import nothing::` | `[]` |
| 19 | no line added, the cursor on line 2 after `import std::` | `io` Module, `libc` Module, `libc` Folder, `posix` Folder: line 2's statement spans the cursor's line |
| 20 | `import std::io as ` | not the import items: what the other contexts give today |
| 21 | `import std::`, choosing items | `libc` Module: no `insertText`, no `command`, detail `/sys/std/libc.cove`; `libc` Folder: `insertText` `libc::`, `command.command` `editor.action.triggerSuggest`, no detail |
| 22 | `import ` in a document `source/fresh.cove` the index does not hold, in the same project | `geo` Module, `main` Module, `net` Folder, `std` Folder |

**Lists** (unit, `tests/project/test_vscode.sh`, with the real `cove` as `covePath`, line 53). A project `lists/` with `cove.project`, `source/geo.cove` (`struct Point { int x; }` and `int area(int w) { return w; }`), and `source/shapes.cove`, `source/shapes.h` and `source/shapes/extra.cove` as in the example of `## Architecture Decisions`. `source/main.cove` is saved as `import geo;`, an empty line, then `int main() {\n    return 0;\n}`. The index is stored from `cove check --index` of the saved text, so `geo` is loaded and `shapes` is not. Each document below is that text with line 2 (index 1) replaced, and the provider's promise is awaited.

| # | Line 2 of the document, `‸` the cursor | Labels (sorted), and what else |
|---|---|---|
| 23 | `import shapes { ‸ }` | `*`, `Circle`, `SHAPES_MAX`, `area`, `make` |
| 24 | `import shapes { area, ‸ }` | `Circle`, `SHAPES_MAX`, `make` |
| 25 | `import shapes { ‸ , area }` | `Circle`, `SHAPES_MAX`, `make` |
| 26 | `import shapes { area as ‸ }` | `[]` |
| 27 | `import shapes {`, `    area,`, `    ‸`, `}` as lines 2-5 | `Circle`, `SHAPES_MAX`, `make` |
| 28 | as 23, the items | `area`'s `insertText` is `area` and `Circle`'s is `Circle`; `area`'s detail is its declaration's line |
| 29 | as 23 again, with `covePath` set to a file that does not exist | the same labels: the kept check answers, no new one runs |
| 30 | line 1 replaced by `import geo { ‸ }`, `covePath` not existing | `*`, `Point`, `area`: `geo` is loaded in the stored index, so no check runs |
| 31 | `import nothing { ‸ }` | `[]` |
| 32 | as 23, after storing a new index (any `update` that prints one), with `vscode.workspace.isTrusted` false | `[]`: the kept check went with the old index, and none runs untrusted |

Also (unit): `listAt` gives `statement` `import shapes;` for row 23 and `export import shapes::extra;` for `export import shapes::extra { ‸ }`, `end` 4 for row 27, and null for `import std::io;` with the cursor at its end and for a cursor in a function body.

**Manual** (VS Code, a project using std): `import ` then Ctrl+Space lists the project's modules and `std`; choosing `std` inserts `std::` and the list opens again with `io`, `libc` twice and the folders; while the line is incomplete the status bar shows `Cove: earlier index`. In a file that does not import `std::io`, typing `import std::io {` gives `{}`. Ctrl+Space between the braces lists `open_file` and std::io's other names after a short wait, the first time only, and choosing `open_file` inserts the bare name.

---

## Verification

- `make` builds, with clang-tidy as the gate; `make test` through the guarded wrapper (`guarded-test.sh`, the project's memory note) passes once, one heavy run at a time.
- `grep -n 'fs::path module_file\|std::string unknown_target_file' src/modules/module_graph.cpp` shows the free functions only; `grep -c 'module_file(' src/modules/module_graph.cpp` is 2 (its definition and the call in `locate`).
- The cost of the walk: time `build/debug_checked/cove check --index` on a single `.cove` file placed in `$HOME` (its source root) before and after the change, with a warm cache, and record both in the plan's implementation notes; the difference is the walk of the home directory (about 0.1 s for 28,000 entries, as `find` measured it at planning time).
- The cost of a list's check: time the first Ctrl+Space in `import std::io { ‸ }` of a project that does not import `std::io` (the extra `cove check`) and a second one (kept), and record both in the implementation notes.
- Manual: the `## Expected Behaviour` manual case.
- Size: with `BASE` the commit the branch started from, `git diff -U0 "$BASE"...HEAD -- src/ | grep -E '^[+-]' | grep -vE '^(\+\+\+|---)' | grep -vE '^[+-]\s*($|//|/\*|\*)'`: `+` lines minus `-` lines at most 95, all lines near 155. The same over `editors/vscode/*.js`: at most 90, near 150.

---

## Documentation Impact

- `docs/build.md`, "The editor index" (line 271): in the order paragraph (line 308), "the `skip` lines, the `importable` lines, and last the `keyword` lines". A paragraph before "Last comes a `keyword` line" (line 470): "An `importable` line, three fields, gives each module an import could name in this build: `importable`, the module's file and its module path. They are the modules the program loads, the entry and test files included, and every other module that [Finding modules](#finding-modules) finds in the source root, the `COVE_PATH` directories and the system directory, by its target file where the build's architecture has one ([spec 2.7](spec.md#27-target-files)), unsaved files included. A test file of the source root is left out, as is a module whose import cannot tell its file while the target is unknown. Where a `module` line names the files the program loads, these name what an import could load. They are sorted by module path, and the check walks the search directories for them, skipping directories whose names cannot be a module segment:" with the three-line example of `## Architecture Decisions`.
- `docs/editors.md`: the intro (line 3), "completes members after `.`, a module's names after `::` and import paths and lists after `import`". In "Completion" (line 276), a paragraph after the first: "After `import ` or `export import `, the extension offers the next segment of every module the file can import, as module search finds them ([finding modules](build.md#finding-modules)): a module comes as named, with its file beside it, and a folder of modules comes with `::`, the list opening again for it, so `import std::` offers `io`, `libc` twice (the module and the folder of `std::libc::…`), `posix` and the others. The file's own module, the modules its other import statements name and the project's test files are not offered. The list is that of the last index: while the import you are typing names no module yet, the check stops at it and the status bar shows `Cove: earlier index`, so a module file added since that index is missing until the import is complete. Inside an import's `{ }`, it offers the names the list can name: what `m::name` reaches for the module, its C names and macros among them, but not a name with `__`, a static outside a test file or a name the list holds already, and `*` while the list is empty. Each is inserted bare. For a module the build does not load yet, the first Ctrl+Space in its list runs one more check of your text with that list taken out, so it takes a moment. A file that no build loads gets none, as the status bar's `Cove: not in any build` says. The headers of `import c` are not completed."
- `ARCHITECTURE.md`:
    - Item 1 (line 5): "`locate` searches for a module path by spec 2.6 and 2.7 (`unknown_target_file`, `module_file`, which adds each tested path to the list it is given, all free functions) and returns a `Located`, for `ModuleLoader::find_or_add`, which passes `Program::looked_files`, and for `importable_modules`, which gives the editor index every module an import could name: each loaded module, then each path `module_candidates` finds under `Program::search_dirs` (the source root and the library directories, which `search_dirs` records), walked, links followed and each directory once, and unsaved, that `locate` finds a file for, a source-root test file left out".
    - Item 7 (line 11), in the index writer's description: "`importable` lines (`importable_modules`, item 1) after the `skip` lines".
    - Item 9 (line 14), in `completion.js`'s description: "on a line whose text before the cursor is an import path (`IMPORT_PATH`), the next segment of each `importable` line (`importItems`): a module bare with its file as detail, a folder with `::` and `editor.action.triggerSuggest`, both for a name that is both, leaving out the document's own module and those its other import statements name (`importsOf` over the index's `importstmt` lines, those on lines unchanged and not the cursor's), from the index holding the file, else its target's; inside an import's `{ }` (`listAt`, `IMPORT_LIST`), the names `reachedNames` gives for the module (`listItems`), from the answering index when its `module` lines name the module's file, else from a `checkWith` check of the text with the statement written without its list (`withoutList`, kept per answering index in `listChecks`), without `__` names or those already listed, `*` while the list is empty, each inserted bare; `moduleNames` calls `reachedNames`, and every context builds its items through `itemsFrom`"; and `parseIndex`'s `importable`.
- `.agents/ssot/editor-completion.md`:
    - Under Decisions: "Import completion (user decisions, 2026-12-02, `plans/editor-import-completion.md`): after `import ` Ctrl+Space offers the modules that can be imported, after `import std::` what is under `std`; inside an import list's `{ }` the names that list can name, also for a module the file does not import yet; no `import c` header names; the path list while an import is half-typed may come from the last index ("When you're typing an import, the only thing that you're interested in is that import. So as long as the developer gets good suggestions when typing, then it's fine"), which sets the bar that the import being typed gets good suggestions; source-root `*_test` modules not offered; the walk of a single file's directory on every check and imports not on their own line accepted as gaps for now".
    - Under Plan choices:
        - the lines: `importable` lines (three fields, file then module path, beside the `module` lines of loaded files) for every module an import would bind in the build, loaded modules first, then `locate` over a walk of each search directory and the unsaved files at each `--index` check; source-root test files and modules of an unknown target left out; directories that cannot be a module segment not entered, links followed, each directory once;
        - paths: the next segment offered, a module bare with its file as detail, a folder with `::` and completion opened again, both for a name that is both, alphabetical; the document's own module and those its other import statements name left out, by the index's `importstmt` places on unchanged lines; from the index holding the file, else its target's;
        - lists: names by `reachedNames` (what `m::name` reaches) without `__` names and listed ones, `*` while the list is empty, each bare; from the answering index when it loaded the module, else from one `checkWith` check of the text with the statement's list taken out, kept per answering index, file and statement path, none in an untrusted workspace; the statement being typed read from the text (`listAt`).
    - Under Known gaps: the `## Non-Goals` gaps and those of `## Potential Challenges` marked as gaps.
- `.agents/ssot/README.md` (line 64): the Editor completion line gains "; after `import`, the modules module search finds, from `importable` lines; in an import's `{ }`, what `m::name` reaches, through a check without the list for a module not loaded".
- No spec, tour, rationale, from-c or README change: the feature is the editor's, and module search does not change.

---

## Potential Challenges

- **The early return's place**: `complete` reads `found.index` at line 72 when the line has `m::` and no index holds the file; the import branches must come before it, or `import std::` in a new file throws.
- **`locate`'s two callers**: `find_or_add` passes `&_program.looked_files` while `locate` also reads `_program` through a const reference; the listing passes null, so `--watch` does not watch every candidate.
- **Link loops**: `recursive_directory_iterator` with `follow_directory_symlink` loops on a link to a parent; the `entered` check runs on each directory entry before `increment` descends, and `disable_recursion_pending` stops it.
- **The walk's cost** (a gap): every `--index` check walks the source root, each `COVE_PATH` directory and the system directory. A project's `source/` and std are small, but a single file's source root is its directory, so a file in a home directory pays for walking it on every check, about 0.1 s for 28,000 entries; Verification measures it.
- **A directory reached twice** (a gap): a module under a directory that a link also reaches is offered under the path walked first only; a loop gives no endless paths.
- **Unreadable directories** (a gap): `skip_permission_denied` leaves them out, and another read error ends that directory's walk; the modules there are missing from the list.
- **Other statements on edited lines** (a gap): an import statement on a line edited since the last index has no current places, so its module is still offered after `import `.
- **An asynchronous provider**: `listItems` returns a promise; `ready` passes it on, and the tests must await the provider's result, which for every other context stays an array.
- **The check without the list may fail** (a gap): an error elsewhere in the text, such as a second half-typed statement, gives no index, and the list offers nothing. A module only a file outside every build imports gives nothing either, as that file's imports are never loaded; the status bar says `Cove: not in any build` there.
- **A list's text** (a gap): a comment inside the list, or a `}` in it, is read as text by `listAt`, so a commented-out name still counts as listed.
- **Exact expectations**: `test_index.sh` compares whole indexes; `index()` drops the new lines, and their own part checks them.
- **Index lines read elsewhere**: `src/sema/query.cpp`'s `parse_index` skips a kind it does not know ([query.cpp:160](../src/sema/query.cpp#L160)), so `cove query` needs no change.

---

## Critical Files

- [src/modules/module_graph.cpp](../src/modules/module_graph.cpp): `module_file` (line 233), `unknown_target_file` (line 255), `find_or_add` (line 281), `resolve_import`'s two errors (lines 210, 219), `search_dirs` (line 432).
- [src/project/test_runner.cpp](../src/project/test_runner.cpp): `add_unsaved_files` and `find_test_files` (lines 316-385), the precedent for a walk of the source root with links and unsaved files.
- [src/support/source.h](../src/support/source.h): `unsaved_paths`, `source_exists` (lines 99-105).
- [src/sema/index.cpp](../src/sema/index.cpp): `write_index` (line 1602), the `keyword` and `skip` lines, the precedent for program-wide lines; the `module` line (line 172).
- [editors/vscode/completion.js](../editors/vscode/completion.js): `complete` (line 64), `moduleNames` (line 152), `item` (line 278), the `namespace` items that insert `::` and reopen the list (line 289).
- [editors/vscode/index.js](../editors/vscode/index.js): `FIELDS` (line 27), `parseIndex` (line 468), `update` (line 109), `entryOf` (line 199).
- [editors/vscode/module.js](../editors/vscode/module.js): `importsOf` (line 100).
- [editors/vscode/check.js](../editors/vscode/check.js): `checkWith` (line 317); [editors/vscode/refactor.js](../editors/vscode/refactor.js): `checkProposed`, the precedent for a check of proposed text parsed into an index.
- [src/sema/collect.cpp](../src/sema/collect.cpp): `bind_selected_names` (line 426); [src/sema/lookup.cpp](../src/sema/lookup.cpp): `lookup_exported` (line 279), what a list can name.
- [tests/project/test_vscode.sh](../tests/project/test_vscode.sh): the hand-written completion block (lines 1070-1091, from its comment).

---

## Non-Goals

- **`import c "…"` header names**: a header search of the C compiler's include paths, another feature, out of scope by the user's decision.
- **A current path list while the import is incomplete**: the pre-pass stops at the import being typed, so the path list is the last index's, which the user accepted (2026-12-02).[^kept-index]
- **Ranking by search directory** and doc comments on module items.

---

## Notes

[^budget]: Estimated net code lines, as the formula counts them. `src/`: `Located` and `locate` 26, `add_candidate` 13, `module_candidates` 24, `importable_modules` 24, `find_or_add` about −10, the two moved functions about 0, includes and the constant 3, `search_dirs` 2, `program.h` 1, `module_graph.h` 2, `index.cpp` 4: about 89. That is 10 more than the earlier estimate, because `locate` now carries driver-process-facts' unknown-target error and the record of looked-at files. `editors/vscode/`, paths: `importItems` 15, `complete` 5, `IMPORT_PATH`, `ITEM_KINDS` and requires 3, `index.js` 3: about 26. Lists: `listAt` 22, `withoutList` 12, `listItems` 11, the two constants and the cache 3, `reachedNames` and `itemsFrom` 6 net, `complete` 3, requires 1: about 58. Lists cost more than paths because the statement being typed must be read from the text and a second check run and kept; they need nothing in `src/`.

[^no-query]: Two other shapes were considered and rejected. A separate command run at completion time would need its own load of the project and would duplicate the index's path; the index already reaches completion. Having the extension read the search directories itself would re-derive the module search rules (the order, `std` only from the system directory, target files, shadowing, the unknown target), which the standing accuracy decision rules out.

[^two-kinds]: Folding the two into `module` lines for every importable module would change what `cove query` and hover read as "a module's file": a module no import loads would count as one, with no records. Writing `importable` only for modules that are not loaded would make the extension merge two kinds and tell test files apart again. One complete line per question keeps both readers simple.

[^loaded-first]: Taking a loaded module's file before searching follows `find_or_add`, which looks a name up in `_by_name` first. It matters where search alone would answer otherwise: an entry file has no target file (spec 2.7), so with `source/main.x86_64.cove` present, search gives that file while `import main;` binds the entry `source/main.cove`; and a script's module `main` has no `.cove` file to walk.

[^test-files]: Importing a test file is legal, but spec 7.8 makes a test file an entry of the test build, and a project usually has one beside each module, which would double the list. The user confirmed leaving them out (2026-12-02). The rule is the spec's own test file definition, a source-root module whose name ends in `_test`, so a `COVE_PATH` module of such a name is still offered.

[^links]: Module search follows links, so a module under a linked directory is importable and is listed. Each directory is entered once by its canonical path, the way `find_test_files` guards its walk, without its error: a link to a parent would otherwise give endless paths (`net::up::net::up::…`), every one importable. Not entering a directory whose name is no valid segment is exact, since no import can name a path through it, and it keeps `.git` and build trees out of the walk.

[^both-items]: One item for a name that is both a module and a folder would need a rule for which wins and would hide one of the two; two items come from one model (each module gives an item for its next segment) with no rule.

[^alphabetical]: Scope completion sorts by context, which has no counterpart here: every module is equally reachable. Ranking by search directory would need the directory's index on the line, for no decision the user made.

[^text-imports]: Main's `importstmt` lines give each statement's places, whatever its layout, so the other statements of the file come from the index, mapped to the document through `lineMapping`. A statement on a line edited since the index, or between two such lines, has no current place and is not seen. The statement spanning the cursor's line is skipped, so Ctrl+Space on an existing `import std::io;` still offers `io`. The statement being typed is in no index at all: the check of its text stops before printing one, and the kept index describes the text before the edit, on lines `lineMapping` marks changed. So `IMPORT_PATH` and `listAt` read that one statement from the text.

[^list-source]: Two compiler-side shapes were considered and rejected. Writing export lines for every importable module would load every module of the search directories, std and `COVE_PATH`, with their C headers, on every check. Letting `cove check` go on past a broken import list would mean recovering in the import scanner, which stops at the first syntax error (`scan_import_section`, [src/modules/imports.cpp:285](../src/modules/imports.cpp#L285)), and in declaration collection, whose errors end the check before the index (`collect_declarations`, [src/sema/collect.cpp:605](../src/sema/collect.cpp#L605)). Neither would fix the case that matters most: a list typed with VS Code's auto-closed `{}` and no `;` fails the scanner at once. A check of the text with the list taken out is exact, because it is the same build with the same flags and search, and it reuses `checkWith` and `exportsOf` unchanged.

[^list-cache]: The cost of a check is that of the project's check, a fraction of a second with the header cache, and it is paid at the first Ctrl+Space in a list of a module not loaded. Keying by the answering index object, rather than by time or text, ends the cache exactly when the compiler has said something newer: `update` stores the same object while checks stop and a new one when a check prints an index. Keying by file and path keeps two documents, or two statements, apart, and a check that printed no index is kept too, until the next index.

[^kept-index]: A half-typed import (`import `, `import std::`, `import std::i`) fails the import pre-pass ("expected module name in import", "cannot find module"), so the check prints no index and the extension keeps the earlier one, as for any check that stops before name resolution. The path list is then that earlier index's: a module file created since is missing until the import names a module. The status bar's `Cove: earlier index` says the answers come from an earlier check. The user accepted this (2026-12-02), as long as the import being typed gets good suggestions. Closing the gap would mean letting `cove check` go on past an import that names no module, reporting it and loading the rest, as it goes on past a body's typing errors. That changes the pre-pass and what every later stage sees.

---

## Implementation Notes

- **The hand-written test index.** The plan's `use` line for the paths tests, `use|source/main.cove|1|8|3|namespace|source/geo.cove|1|1||||`, has thirteen fields, one more than a record's twelve, so `parseIndex` skipped it and no index held the document. The test writes it with twelve (`…|1|1|||`), as the hand-written block before it does.
- **Where the list tests run.** They await the provider's promise, so they are a `.then(async () => …)` link at the end of the script's chain, before its `.catch`, rather than top-level code after the hand-written block; the path tests are where the plan puts them.
- **`importable_modules` without `seen`.** `found.emplace` already keeps the first file of a name, the loaded module's, and a name left out as a source-root test file is left out again when the walk finds it, since `locate` finds it in the source root too, so the set the plan sketched decides nothing and is not there.
- **`search_dirs` returns `Program::search_dirs`.** It records the directories and returns them as paths, rather than building the same list twice.
- **`IMPORT_LIST`'s `as` is not a group.** Nothing reads it; the entries are group 2.
- **Where a list ends.** The plan ends the statement at the first `}` after the cursor. `listAt` ends it there only when no `{` comes first: with no `}` typed yet, the first `}` below is a function body's, and the plan's rule would read that body as entries and `withoutList` would blank its lines. A `{` first, like a line starting another import, ends the statement at the cursor's line. This is the same rule `IMPORT_LIST` applies before the cursor (entries hold no brace).
- **Names only from an index that loaded the module.** The plan's `listItems` read names whenever the answering or the extra check's index had an `importable` line for the module, so in a file no build loads, whose imports are never loaded, the list offered `*` alone, as if the module had no names. `listItems` now takes an index only when its `module` lines name the module's file, the extra check's too, and offers nothing otherwise, as `docs/editors.md` says; a test of a file under `source/` that nothing imports pins it (written first, seen failing with `*`).
- **`item` and `*`.** `item` built a pattern from the name to find a generic's type parameters on its declaration's line, and `*` is no valid pattern. The pattern is now built only when there is a declaration's line, which an import list's `*` and every other item without a file lack.
- **Measured costs** (`build/debug_checked/cove`, ASan and UBSan, warm caches). `cove check --index` of a one-function file: 0.44 s in `/home/jika` (about 150,000 entries; the walk lists 733 importable modules there), 0.04 s in an empty directory, so the walk costs about 0.4 s in this build. The extra check of a list, `cove check --index` of a project whose `main.cove` imports `std::io`: 0.42 s, against 0.05 s without the import; a second Ctrl+Space in the same list runs no check (test row 29).
- **Manual step not run.** This environment has no VS Code, so the `## Expected Behaviour` manual case (Ctrl+Space after `import ` and in `import std::io { }` in VS Code) is not verified by hand; the provider's behaviour for each of its steps is covered by `test_vscode.sh` with the stub.
- **Size.** `src/`: 160 code lines added, 58 removed, 102 net (budget 102 since the test-file change of 2026-12-03, 100 after the two fixes before it, 95 at first). `editors/vscode/`: 113 added, 19 removed, 94 net (budget 95 since 2026-12-03, 90 before). Before the two fixes of 2026-12-03 they were at 95 and 89, and before the test-file change at 100 and 92. The round 1 fixes first took them to 96 and 94; round 2 found that over the hard budgets, and simplifying brought them back: the walk's target is declared in the `else if` that tests it, `forget` is one expression, and `listItems` builds its names in one pass (filter, then `*`) instead of deleting from the map. In all lines the net is 175 and 191, against about 155 and 150, the excess the doc comments the conventions ask for on six new functions.
- **Audit round 1 fixes**, each with the rule it restores and its readers:
    - *A failed extra check is not kept.* Rule: `listChecks` holds a promise only for a check that printed an index; one that printed none, or could not start, is deleted when it settles (`forget` in `withoutList`, the one expression `(checks.delete(key), null)`), so the next Ctrl+Space checks again once the error elsewhere is gone. Only `withoutList` reads `listChecks`, and a kept index is still dropped with its answering index object, so the plan's "once per module while the list is typed" holds whenever the check succeeds. Test: after a new index, a check with a cove that cannot start gives `[]`, and the next request spawns again and answers.
    - *The extra check is of the build whose index answered.* Rule: `withoutList` checks `targetsOf(file).find(t => indexes.get(keyOf(t)) === index)`, falling back to `checkTarget(file)` for an index of another target; that build loads the document, so its imports are loaded. The plan's "the document's own target" sent a file only the test build loads to the program build, which never loads it, and the list was silently empty. Test: `helper.cove`, imported only by `helper_test.cove`, gets shapes' names.
    - *Linked directories under every path, loops cut by the directories that hold the entry.* Rule: `module_candidates` follows each link, as module search does, and does not enter a directory whose canonical path is one of the directories holding the entry (`holding`, kept per depth), so a link back to a parent ends while a directory two links reach gives its modules under both paths. The plan's `entered` set listed such a directory under whichever path the filesystem's order walked first, and the precedent `find_test_files` skips links inside the root, which would drop an importable `alias::greet` (and any module only a link reaches); both are less exact than module search, which follows any link. `importable_modules` alone reads the candidates; each still goes through `locate`. Test: `source/alias -> net` lists both `alias::greet` and `net::greet`, and `net/up -> ..` still ends.
    - *Docs.* `docs/build.md` no longer says the loaded test files are listed, which the next sentence and the code leave out; the walk's rule for links is stated there, in `ARCHITECTURE.md` and in the ssot.
    - *Tests the audit found too weak.* Row 32's untrusted case could not see whether the kept check went with the old index; it is now followed by a trusted request that spawns a check. The unclosed-list end rule of this section has a test (`listAt` gives `end` 1 for `import shapes { ‸` above `int main() {`, and the labels come back).
- **The user's fixes of 2026-12-03**, each with the rule it restores and its readers:
    - *Other imports from the text in a file no index holds.* Rule: the path list leaves out each module another import statement of the document names; with an entry, from the index's `importstmt` places, and with none (a new file, row 22), from the text: each line other than the cursor's that matches `IMPORT_NAMED`, an import of a module whose path is followed by `;`, `{` or `as` on that line, read only then (`written`). Only `importItems` reads `taken`. Row 22 now expects `main` Module, `net` Folder and `std` Folder (no `geo`), and `import std::` there no `io`. Gap: a statement whose path is not on its `import` line, or one inside a comment, is read as the text has it.
    - *Unsaved files below every directory the walk enters.* Rule: `module_candidates` adds an unsaved file under each directory it enters, the search directory first, by the path the walk reached that directory by (`add_unsaved`), so a file under a linked directory is a candidate under every path that reaches it, as a saved one is, and one in a directory that does not exist on disk still comes from the nearest directory above it. Each candidate still goes through `locate`, and the set drops the repeats an unsaved file gets from each of its directories. Test: with `source/alias -> net` and `source/far -> ../linked`, unsaved `source/net/new.cove` gives `net::new` and `alias::new`, and unsaved `linked/fresh.cove` gives `far::fresh`.
- **Test files' helper modules (user decision, 2026-12-03).** Rule: the compiler no longer leaves a source-root test file (spec 7.8) out of the `importable` lines but marks it, in a fourth field (`Importable::test_file`, `in_root` and a name ending in `_test`, the rule it left out by before), in every build; `importItems` offers a marked line only when the document is a test file: by the mark of its own `importable` line, else, as for a new file, by its module name ending in `_test`, as every file is in its own check's source root. A first version took `checkTarget`'s rule (under a project's `source/`), which the audit of this change found wrong for a file checked alone, whose directory is its source root, so that the compiler counts a `*_test` file there as a test file (`is_test_module`); a test of a lone `x_test.cove` beside `y_test.cove` pins it. The coordinator's suggestion, the test build's index writing them and only test files answered from it, does not hold: `entryOf` answers a file from any index that holds it, so a module only the tests import, and every file of a library (no `source/main.cove`), is answered from the test build's index. Marking the line and deciding by the document keeps it exact in every case, the fallback to the target's index for a file no index holds included. Readers of the lines: `parseIndex` (`importable`, now with `test`), `importItems`, and `listItems`' `fileIn`, which finds a module's file by its name and so is unchanged; `cove query` skips the line kind. Tests: `test_index.sh` expects the marks (`main_test`, `net::greet_test` and `alias::greet_test` with `1`, `COVE_PATH`'s `tool_test` with `0`) in the program and the test build; `test_vscode.sh` offers `geo_test` after `import ` in a new `source/fresh_test.cove` answered from the test build's index, and not in `main.cove` nor in `helper.cove`, which that index answers for, and `y_test` to a lone `x_test.cove`; the single-file index marks `three_test`. All failed before the change.
