---
depends-on: [editor-index-gaps]
---

# Unused Imports — Implementation Plan

## Overview

Cove finds the imports a file does not use, and two tools report them. `cove build`, `cove check` and the other commands warn about them when `[build] warn_unused_imports = true` or `--warn-unused-imports` turns the warning on. The VS Code extension shows them faded, with a quick fix for each unused import, each unused entry of an import's list and each unused `{ * }`, and a source action, "Remove all unused imports", which VS Code's Organize Imports (Shift+Alt+O) runs. While the program has errors, the extension shows no hints and says so in the status bar.

One detection serves both. A new pass, `find_unused_imports` in `src/sema/unused_imports.cpp`, runs after type checking when no error was reported. [src/main.cpp:466](../src/main.cpp#L466) (`generate_c`) calls it, turns its findings into warnings when the option is on, and hands them to `write_index`, which writes one `unused` line per finding into the editor index. The extension reads those lines (a new `editors/vscode/imports.js`, and `parseIndex` in [editors/vscode/index.js](../editors/vscode/index.js)) and computes the text edits from the document's text. It is plan 5 of the editor series and builds on plan 1, [editor-index-gaps](editor-index-gaps.md), as if it were implemented.

No language rule changes, so the spec does not change, as for `warn_c_names`. `docs/build.md` (the option, the key, the index format), `docs/editors.md`, `ARCHITECTURE.md` items 1, 4, 7 and 9, and a new `.agents/ssot/unused-imports.md` with its line in `.agents/ssot/README.md` do.

**Size budget (hard).** `src/`: at most **130 code lines** of net growth (no blank lines or comments), about 200 in all with the doc comments and blank lines the conventions add. `editors/vscode/`: at most **150 code lines**, about 230 in all. Tests and documents are not counted. The estimate is 120 and 138.[^budget]

---

## Decisions Made by the User

1. The editor series covers, among others, removing unused imports (2026-11-29).
2. Refactorings are refused on symbols declared outside the local project and edit only project files (2026-11-29).
3. Editor features should work on unsaved buffers too, where possible; plan `editor-unsaved-buffers` does that work (2026-11-29).
4. No language server; one VS Code extension with no dependencies, no npm (2026-11-26, `.agents/ssot/editor-support.md`, `editor-index.md`).
5. A compiler warning for unused imports exists, for `cove build` and `cove check` on the command line (2026-11-29). Accepted with the request, as proposed: off by default, like `warn_c_names`; turned on by `[build] warn_unused_imports = true` or `--warn-unused-imports`; `-Werror` makes it an error (2026-11-29).
6. While the program has an error, the editor shows no unused-import hints, and that paused state is clearly flagged, so the developer does not take the feature for broken (2026-11-29).

Every other choice below is this plan's and may be changed.

---

## Architecture Decisions

### One pass after type checking finds unused imports, for the warning and the index

`find_unused_imports(Program &)` returns, for every module of the source root, its unused imports and the unused entries of the imports it does use. `generate_c` calls it once, after `check_types`, when `error_count()` is 0 and either the warning or `--index` is on. The warning and the index's `unused` lines both read its result, so they always agree.

The pass reads each module's arenas one node kind at a time (`Ast::all`), as the editor index does ([src/sema/index.cpp:383-418](../src/sema/index.cpp#L383-L418), `Indexer::uses`), and the resolution and checking results stored on the nodes: `NamePath::sym`, `c_decl`, plan 1's `c_module`, `Expr::method`, `Expr::bound_trait`. The precedent for a check over every source-root module after resolution is `warn_c_names` ([src/sema/resolve.cpp:1116-1117](../src/sema/resolve.cpp#L1116-L1117)), which reports through `warning()` in the same way.[^where]

### Which imports are judged

Only these are judged, and so can be reported:

- a module import (`ImportKind::Module`), not `export import`, whose module loaded (`Import::target`);
- in a module found in the source root (`Module::in_source_root`), test files included.

`export import` is never reported: its importers use it. `import c` headers are never reported.[^c-headers] A module from `COVE_PATH` or the system directory gets no finding, so every fix edits a project file (user decision 2), and std's own imports never warn. The `std::test` that a test build loads is not an import of any file ([src/modules/module_graph.cpp:74-77](../src/modules/module_graph.cpp#L74-L77)), so nothing reports it; a test file's own `import std::test;` is judged like any other.[^test-files]

### What counts as a use

An import is used when anything below marks it. An entry of its list is used when its own binding is marked. A `{ * }` is used when a name it brings is marked. An import with no list entry used can still be used as a whole, through `m::` or its impls; then each unused entry is reported, not the import.

| Written in the file | Marks |
|---|---|
| `m::name`, `m` a module binding (also plan 1's `NamePath::c_module` of `m::cname`) | the import whose binding is `m` |
| an unqualified name an import list or `*` binds (`ModuleScope::imported` gives the name's symbol) | the entry whose binding it is; a `*` import whose module reaches the name |
| an unqualified C name, or `m::cname` (`NamePath::c_decl`) | every import whose module exposes that name (`Module::c_exported`), and a listed C name's entry |
| a call or name of an impl's function (`Expr::method`, a `NamePath::sym` with `impl`), an operator on two structs (`Expr::bound_trait`) | every import whose module is the impl's module or re-exports it (as `impl_in_scope` decides, spec 3.5) |
| a word in a preprocessor line, or an identifier inside `[[ … ]]` | as an unqualified name of that spelling: a binding, an entry, a name a `*` module reaches, a C name an import exposes |
| a name left to C: an unqualified name nothing resolves (except a macro the file `#define`s), a C struct tag, or an impl on a C struct | every judged import |

The last row is the conservative answer: such a name may be declared by any header that any import brings into the program, so no import is reported.[^left-to-c] The word rows make a name used only in the file's own macros or in an attribute count, by its spelling.[^words]

### Only a check without errors judges imports

The pass runs only when `error_count()` is 0 after type checking (user decision 6). A check with any error, a type error included, gives no warning and no `unused` line. `write_index` then writes one `unused` line of two fields, `unused` and the number of errors, which tells the extension that judging was skipped.[^errors]

### The warning

| | |
|---|---|
| On | `--warn-unused-imports` (`Options::warn_unused_imports`) or `[build] warn_unused_imports = true` (`Project::warn_unused_imports`), either one; nothing turns the key off, as for `warn_c_names` |
| Applies to | the modules of the source root, test files included, in every command that runs `generate_c` (`build`, `run`, `emit`, `check`, `test`) |
| Place | the import's first token for a whole import, the listed name for an entry, the `*` for a `{ * }` (`Import::wildcard_loc`, new) |
| `-Werror` | makes each warning an error, as for every cove warning |

Messages, the same words the editor shows, with the switch's name after them as `warn_c_names` does:

```text
main.cove:6:1: warning: 'math' is imported but never used (warn_unused_imports)
main.cove:2:20: warning: 'two' is listed but never used (warn_unused_imports)
main.cove:7:15: warning: no name that '*' brings from 'text' is used (warn_unused_imports)
```

The name in the first message is the import's binding: the alias after `as`, else the path's last segment. The warnings come in the order of the modules and of their imports, an import's entries in list order.

### An `unused` line names the import by its place, and an entry by its name

Five fields: `unused`, the file, the line and column of the import's first token (`Import::loc`, the `import` keyword), and what is unused: empty for the whole import, `*` for its `{ * }`, else a listed name as written before `as`. The lines are sorted with the `binding`, `export`, `implements`, `import`, `member` and `test` lines. The two-field `unused` line of a check with errors comes once, before the `keyword` lines. For the fixture of [Expected Behaviour](#expected-behaviour):

```text
unused|source/main.cove|2|1|two
unused|source/main.cove|6|1|
unused|source/main.cove|7|1|*
```

and, after a type error, `unused|1`. The extension finds the statement and its entries in the document's current text from these, so the index carries no end place or entry spans.[^format]

### The extension computes the edits from the document's text

`imports.js` maps each `unused` line's place to the document as it is now (`entryOf` and its `lineMapping`, as every provider does), checks that the text there starts an import, reads the statement up to its `;`, and finds the entries between its `{` and `}`. A finding whose line has changed since the check, whose text no longer starts an import, or whose named entry is gone is dropped. A statement with a comment inside it (`/*` or `//` before its `;`) gets its diagnostic but no fix.

Removing follows these rules:

- **A whole import**: when only blanks come before it on its first line, and only blanks or a `//` comment after its `;`, its lines go, from the start of its first line to the start of the line after it. Otherwise the statement goes, with the blanks after it.
- **Entries, some kept**: an entry before the last kept one goes from its start to the next entry's start (its comma and the blanks after it). The removed entries after the last kept one go together, from the end of the last kept entry to the end of the last entry, so the comma before them goes and a trailing comma stays.
- **Entries, none kept**: the list goes, from the end of the text before `{` to the `}`, leaving `import m;`. A `{ * }` is an entry named `*`.

| Before | Removed | After |
|---|---|---|
| `import geo;          // shapes` on its own line | the import | the line is gone |
| `import a; import b;` | `a` | `import b;` |
| `import util { one, two, three };` | `one` | `import util { two, three };` |
| `import util { one, two, three };` | `two`, `three` | `import util { one };` |
| `import util { one, two };`, util used through `util::` | `one`, `two` | `import util;` |
| `import text { * };` | `*` | `import text;` |
| `import geo { Point as P, Size };` | `Point` | `import geo { Size };` |
| `import geo {` / `    Point,` / `    Size,` / `};` | `Size` | `import geo {` / `    Point,` / `};` |
| `import geo { /* kept */ Point };` | `Point` | no fix offered |

The source action groups the findings by statement and removes each statement's findings in one `removal` call, so its edits never overlap.

### Diagnostics are hints with the "unnecessary" tag

Each finding is a `vscode.Diagnostic` of severity `Hint`, tag `DiagnosticTag.Unnecessary`, source `cove`, in a collection of its own (`cove-unused`), so VS Code fades the text and the Problems view does not list it. Its range is the whole statement, the entry, or the `*`. Messages are the warning's without the suffix:

| Finding | Message | Quick fix |
|---|---|---|
| whole import, binding `util` | `'util' is imported but never used` | `Remove unused import 'util'` |
| entry `two` | `'two' is listed but never used` | `Remove 'two' from the import` |
| `{ * }` of `text` | `no name that '*' brings from 'text' is used` | `Remove '{ * }'` |

The binding is read from the statement, as the warning names it. The collection is refreshed for every open document when an index changes (`index.onDidChange`), for a document when it opens or its text changes, and cleared when it closes. With `warn_unused_imports = true` in the project, the check's own warnings also appear, in the Problems view, at the same places.

### A status bar item flags the paused state

An index is paused when its check judged nothing because of errors (the two-field `unused` line), or when the extension kept it because the latest check of its target printed no usable index. While the active editor shows a Cove file with an import line and its index is paused, a status bar item on the left reads `$(eye-closed) Unused imports paused: 2 errors` (or `…paused: errors` when the count is not known), with the tooltip `Cove shows unused imports again once the program checks without errors`, and a click opens the Problems view (`workbench.actions.view.problems`). Otherwise the item is hidden. Its hints are not shown while paused, also those an earlier, kept index holds.[^pause-signal]

---

## Public API

**Command line and `cove.project`:**

- `--warn-unused-imports`: warn about each unused import, list entry or `{ * }` in the source's modules, as `warn_unused_imports = true` does; for a single file, the only way to turn the warnings on.
- `[build] warn_unused_imports`: `true` or `false`, default `false`; applies to the modules in `source/`.

**Index format** (docs/build.md, The editor index): the five-field `unused` line, and the two-field `unused` line of a check with errors.

**Internal C++:**

```cpp
// src/sema/unused_imports.h
/** An unused import, or an unused entry of a used import (docs/build.md, warn_unused_imports). */
struct UnusedImport {
    const Module *module = nullptr;
    const Import *import = nullptr;
    std::string entry;   // "" for the whole import, "*" for its `{ * }`, else the listed name as written before `as`
    Loc loc;             // where to warn: Import::loc, the entry's ImportedName::loc, or Import::wildcard_loc
};

/** The unused imports of every module of the source root, in module and import order; call only after an error-free check. */
std::vector<UnusedImport> find_unused_imports(Program &program);

/** The message for a finding, without the `(warn_unused_imports)` suffix. */
std::string unused_import_message(const UnusedImport &unused);

// src/sema/index.h: `unused` is null when the check had errors, so no import was judged
void write_index(Program &program, std::ostream &out, const std::vector<UnusedImport> *unused);

// src/modules/imports.h, struct Import
Loc wildcard_loc;            // the `*` of `{ * }`; set with is_wildcard

// src/program.h, struct Program
bool warn_unused_imports = false;   // set by the driver

// src/main.cpp, struct Options
bool warn_unused_imports = false;

// src/project/project.h, struct Project
bool warn_unused_imports = false;
```

**Extension** (`editors/vscode/`):

```js
// imports.js, exported
function registerUnusedImports(context, index)   // diagnostics, the code action provider, the status bar item
function findingsIn(lines, places)               // places: [{ line, character, name }] in the document's lines
function statementAt(lines, line, character)     // { body, open, close, entries, at, binding, line, start, endLine } or null
function removal(lines, statement, names)        // names: null for the whole import, else entry names; -> [{ from, to }]

// index.js: parseIndex's result gains `unused`, a Map from a file to [{ line, character, name }], and `paused`:
// the error count of a two-field unused line, else 0; registerIndex's `update` sets `paused = true` on an index it keeps
```

---

## Internal Structure

**`src/sema/unused_imports.cpp`**, anonymous namespace: `class ImportUses`, one object per judged module.

```cpp
struct Use {
    bool whole = false;          // the import is used
    bool wildcard = false;       // a name its `*` brings is used
    std::vector<bool> entries;   // per Import::names
};
const Module &_module;
std::vector<Use> _uses;                     // per _module.imports.imports, in order
std::unordered_set<std::string> _defines;   // names the file's `#define` lines define
```

`judged(import)`: `import.kind == ImportKind::Module && !import.is_export && import.target != nullptr`.

`ImportUses` members:

- **The constructor** sizes `_uses`, then for each `Directive` token of `module.tokens` calls `word` on each identifier in its text (a run of letters, digits and `_` not starting with a digit) and, when the text is `#` `define` `NAME` (blanks allowed after `#`), adds `NAME` to `_defines`. It also calls `word` on each `Identifier` token between a `[` `[` pair and its `]` `]`.
- **`word(name)`**, for each judged import:

    ```cpp
    bool listed = false;
    for (size_t j = 0; j < import.names.size(); j++) {
        if (import.names[j].binding == name) {    // a C entry's binding is its name
            use.entries[j] = true;
            listed = true;
        }
    }
    bool exported = !exported_declarations(*import.target, name).empty();
    use.wildcard = use.wildcard || (import.is_wildcard && exported);
    use.whole = use.whole || listed || exported || import.binding == name || import.target->c_exported.has(name);
    ```

    `exported` counts for an import without `*` too, so an `[[export]]`ed name written in a macro marks its module; it only ever adds uses.
- **`impl(m)`**: `use.whole` for each judged import whose `target == &m` or whose `target->reexports` holds `&m`.
- **`all()`**: `use.whole` for every judged import.
- **`name(path)`**, for each `NamePath` the walk meets:

    ```cpp
    if (path.segments.empty()) { return; }
    const std::string &last = path.segments.back().name;
    auto imported = _module.scope.imported.find(last);
    bool bare = !path.is_qualified();   // also true for `m::cname`, whose `m` bind_c_name erased
    bool unresolved = path.sym == nullptr && path.local == LocalRef{} && path.c_decl == nullptr;
    if (path.is_qualified() && _module.scope.module_bindings.contains(path.segments[0].name)) { word(path.segments[0].name); }
    if (!path.c_module.name.empty()) { word(path.c_module.name); }
    if (path.sym != nullptr && path.sym->impl != nullptr) { impl(*path.sym->impl->module); }
    if (bare && (path.c_decl != nullptr || (imported != _module.scope.imported.end() && imported->second == path.sym))) {
        word(last);
    } else if ((path.sym != nullptr && path.sym->is_c_struct()) || (bare && unresolved && !_defines.contains(last))) {
        all();
    }
    ```

- **`unused(out)`**: appends an `UnusedImport` for each judged import with `!use.whole`; otherwise one per entry not used (`entry` = `names[j].name`, `loc` = `names[j].loc`), and one with `entry` `"*"` and `loc` `wildcard_loc` when `is_wildcard && !use.wildcard`.

**The walk** (`walk(ImportUses &, const Module &, const ImplTable &)`), over the module's arenas:

| Nodes | Calls |
|---|---|
| `Type` of kind `Named` | `name(type.name)` |
| `TagDecl` | `name(tag.name)`; `name(bound)` for each bound of its `type_params` |
| `Decl` | `name(bound)` for each bound of its `type_params` |
| `ImplDecl` | `name(impl.target)`, `name(impl.trait)`, and the bounds of its `type_params` |
| `Expr` of kind `Name` | `name(expr.name)` |
| `Expr` with `method` set (a call's `x.m()`, `Tr::m(p)`, promoted methods) | `impl(*expr.method->impl->module)` when `method->impl` is set |
| `Expr` with `bound_trait` set and a `receiver_type` that is not `SemKind::Param` | `impl(*found->module)` for `found = find_type_trait_impl(impls, receiver_type, *bound_trait)`, when found |

The method is on the call `Expr` (`Expr::method`, [src/parse/ast.h:588](../src/parse/ast.h#L588)); a C struct tag written as `struct tm` reaches `name` from the `TagDecl` row with nothing resolved, so `all()` covers it.

**`find_unused_imports`**: for each module with `in_source_root`, build an `ImportUses`, walk, then `unused(result)`. `unused_import_message` builds the three messages of [The warning](#the-warning), reading the binding from `import->binding`.

**`generate_c`** ([src/main.cpp:463-473](../src/main.cpp#L463-L473)) becomes:

```cpp
bool resolved = (ok || check_only) && cove::resolve_names(program);
ok = resolved && cove::check_types(program) && cove::error_count() == 0;
bool clean = ok;   // judged only after an error-free check (user decision 6)
std::vector<cove::UnusedImport> unused;

if (clean && (index || program.warn_unused_imports)) {
    unused = cove::find_unused_imports(program);
}

for (size_t i = 0; program.warn_unused_imports && i < unused.size(); i++) {
    cove::warning(unused[i].loc, cove::unused_import_message(unused[i]) + " (warn_unused_imports)");
}

ok = ok && cove::error_count() == 0;   // -Werror turns those warnings into errors

if (index && resolved) {
    cove::write_index(program, std::cout, clean ? &unused : nullptr);
}
```

With `-Werror` and the warning on, the findings were taken before the warnings counted as errors, so `clean` is still true and the index holds them; null goes to `write_index` only when judging was skipped.

**`write_index`**: with `unused` set, a sorted line `unused\t<file>\t<line>\t<col>\t<entry>\n` per finding, `file`, `line` and `col` from `finding.import->loc`; with null, `unused\t<error_count()>\n` written before the `keyword` lines.

**The extension's statement reader** (`statementAt`): joins the document's lines from `line` (sliced at `character`) until the text holds a `;`; returns null when the text does not match `/^(?:export\s+)?import\s+([\w:]+)(?:\s+as\s+(\w+))?/`, has no `;`, or has `/*` or `//` before it. `body` is the text through `;`; `open` and `close` the indexes of `{` and `}` in it (−1 without a list); `entries` the matches of `ENTRY = /\*|\w+(?:\s+as\s+\w+)?/g` between them, each `{ text, start, end }` as indexes into `body`; `at(index)` turns an index of `body` into `{ line, character }` of the document; `binding` is the alias, else the last path segment. An entry's name is its text up to the first blank.

**The status bar item** (in `registerUnusedImports`): `vscode.window.createStatusBarItem(vscode.StatusBarAlignment.Left)`, `command` `workbench.actions.view.problems`, the tooltip of the decision. `showPause()` reads `entryOf(activeEditor.document)?.index.paused`; when it is truthy and the document's text matches `/^\s*import\b/m`, it sets the text (`${paused} errors` for a number, `errors` for `true`; `1 error` for 1) and calls `show()`, else `hide()`. It runs on `vscode.window.onDidChangeActiveTextEditor` and on `index.onDidChange`. `unusedIn` returns no findings for a paused index.

---

## Ordered Implementation Steps

Work in the worktree, after plan 1 is implemented. Build with `make` after each compiler step. Line counts in brackets are the step's estimated share of the budget (code lines).

1. **The `*`'s place** [2]: `src/modules/imports.h`, `Loc wildcard_loc` after `is_wildcard` (line 61) with its doc comment; `src/modules/imports.cpp` `parse_wildcard`, `import.wildcard_loc = loc;` beside `import.is_wildcard = true;` (line 188). Check: `make`.
2. **The pass** [80]: create `src/sema/unused_imports.h` and `src/sema/unused_imports.cpp` (license header, file comment, includes `program.h`, `sema/impls.h`, `sema/lookup.h`), with `UnusedImport`, `find_unused_imports`, `unused_import_message` and, in the `.cpp`'s anonymous namespace, `ImportUses` and the walk of [Internal Structure](#internal-structure), each with a doc comment. Split the constructor's two token loops into `directive_words` and `attribute_words` if clang-tidy's function size gate asks. The Makefile finds the new file by itself (`find $(SRCDIR) -name "*.cpp"`). Check: `make` (clang-tidy gate).
3. **The driver and the key** [16].
    - `src/program.h`: `bool warn_unused_imports = false;` after `warn_c_names` (line 143), with a doc comment.
    - `src/project/project.h`: `bool warn_unused_imports = false;` after `warn_c_names` (line 48); `src/project/project.cpp`: `{"build.warn_unused_imports", &project.warn_unused_imports}` in `bools` (line 181).
    - `src/main.cpp`: `Options::warn_unused_imports` (after line 142); `--warn-unused-imports` parsed after `--warn-c-names` (line 253); a help line after line 62, `  --warn-unused-imports  warn at each import, list entry or { * } the source's modules do not use`, aligned as the others are; `program.warn_unused_imports = opts.warn_unused_imports || (project != nullptr && project->warn_unused_imports);` after line 714; `generate_c` as in [Internal Structure](#internal-structure), with `#include "sema/unused_imports.h"`.
    - Check: `make`; a scratch project with an unused import prints its warning with `cove check --warn-unused-imports`, and none without it.
4. **The index** [8]: `src/sema/index.h` and `index.cpp`, `write_index` gains `const std::vector<UnusedImport> *unused` and writes the lines of [Internal Structure](#internal-structure): the five-field lines into `Indexer`'s `_sorted` (pass the vector to `members()` or insert them in `write_index` before `indexer.members(program)`, as `members()` prints `_sorted`), the two-field line just before the keyword loop. Update `write_index`'s doc comment. Check: `make`; the fixture's `cove check --index | grep '^unused'` prints the three lines.
5. **Compiler tests.**
    - `tests/diagnostics/unused_imports/`: `main.cove`, `util.cove`, `text.cove`, `flags` (`--warn-unused-imports`) and `expected.txt`, as [Expected Behaviour](#expected-behaviour) gives them. `tests/diagnostics/unused_imports_off/`: the same three Cove files, no `flags`, an empty `expected.txt`.
    - `tests/project/test_index.sh`: a new part before the keyword part (line 386), in its own project directory `unused/` (`cove.project`, the fixture's files), checking the three five-field `unused` lines with `grep -qxF`, that `grep -c '^unused'` is 3, then with `[build] warn_unused_imports = true` added to its `cove.project` that `cove check` prints the three warnings on stderr, then, after adding the type error of [Expected Behaviour](#expected-behaviour), that the index holds `unused|1` and no five-field `unused` line and stderr no `warn_unused_imports` warning.
6. **`parseIndex` and `update`** [6], `editors/vscode/index.js`.
    - After `BINDING_FIELDS` (line 44): `/** The fields of an unused line: \`unused\`, the file, the import's line and column, and the unused entry or ''. */ const UNUSED_FIELDS = 5;`.
    - A `const unused = new Map();` and `let paused = 0;` beside the other collections; a branch after the `block` branch (line 259) adding `{ line: f[2] - 1, character: columnOf(file, f[2] - 1, f[3] - 1), name: f[4] }` under `fileOf(f[1])` for five fields, and `paused = Number(f[1])` for `f.length === TEST_FIELDS && f[0] === 'unused'`; add `unused` and `paused` to the `Object.assign` (line 287) and to the doc comment.
    - `registerIndex`'s `update` (line 85): when it keeps the earlier index instead of the new text, set `indexes.get(key).paused ||= true`. (Plan `editor-unsaved-buffers` adds a second reason to keep it, a `partial` index; the same line covers both, written in the branch that keeps.)
    - Check: `node --check editors/vscode/index.js`.
7. **`imports.js`** [129], a new file with the license header and a file comment.
    - `registerUnusedImports(context, index)`: the `cove-unused` collection; `refresh(document)` sets a `cove` document's findings as diagnostics (`diagnosticOf`); the status bar item and `showPause` of [Internal Structure](#internal-structure); subscriptions to `index.onDidChange` (every open document, and `showPause`), `vscode.window.onDidChangeActiveTextEditor` (`showPause`), `vscode.workspace.onDidOpenTextDocument`, `onDidChangeTextDocument` (its `document`), `onDidCloseTextDocument` (delete), the item itself, and `vscode.languages.registerCodeActionsProvider({ language: 'cove', scheme: 'file' }, { provideCodeActions: actionsFor }, { providedCodeActionKinds: [vscode.CodeActionKind.QuickFix, vscode.CodeActionKind.SourceOrganizeImports] })`.
    - `unusedIn(document)`: `entryOf(document)`; nothing when its index is paused; else its index's `unused.get(file)`, each line mapped with `mapping.toCurrent` and dropped at −1, then `findingsIn(document.getText().split('\n'), places)`.
    - `findingsIn(lines, places)`: per place, `statementAt`; for a name, the entry whose name equals it; returns `{ statement, name, from, to, message, title }`, dropping a place as the decision says.
    - `statementAt`, `removal` (with a private `wholeRemoval`) as decided and in [Internal Structure](#internal-structure).
    - `actionsFor(document, range)`: findings whose range meets `range` (`range.intersection(…)`) each give a `QuickFix` `CodeAction` with its title, `diagnostics` set to the matching ones of the context, `isPreferred`; when there are findings, also `Remove all unused imports` of kind `SourceOrganizeImports` over all of them. `editOf(uri, lines, findings)` groups findings by statement (key: its line and start) and turns each group's `removal` (names `null` when one finding is the whole import) into `edit.delete` calls of a `vscode.WorkspaceEdit`.
    - `diagnosticOf(finding)`: the decided severity, tag, source and message.
    - Export the four functions of [Public API](#public-api).
    - Check: `node --check editors/vscode/imports.js`.
8. **`extension.js`** [3]: require `registerUnusedImports`; in `activate`, `const index = registerIndex(context);`, `registerCheckOnSave(context, index);`, `registerUnusedImports(context, index);`. **`package.json`**: add "unused imports" to `description`.
9. **Extension tests**, `tests/project/test_vscode.sh`, in the node block.
    - The stub gains `DiagnosticSeverity.Hint`, `DiagnosticTag: { Unnecessary: 1 }`, `CodeAction`, `CodeActionKind: { QuickFix: 'quickfix', SourceOrganizeImports: 'source.organizeImports' }`, `WorkspaceEdit`, `StatusBarAlignment: { Left: 1 }`, `window.createStatusBarItem` (returning an object with `show`, `hide` and `dispose` that record the state), `window.onDidChangeActiveTextEditor`, `window.activeTextEditor`, `languages.registerCodeActionsProvider`, `workspace.onDidChangeTextDocument` and `onDidCloseTextDocument` (`onDidOpenTextDocument` is there already).
    - Require `imports.js`; for each row of the removal table, build `lines`, call `statementAt(lines, 0, 0)` and `removal`, apply the deletions from last to first, and compare the joined text with the expected one; the comment row gives `statementAt` null.
    - `findingsIn` over the fixture's `main.cove` text with the three places gives the cases of [Expected Behaviour](#expected-behaviour).
    - `parseIndex` of a hand-written index holding `unused|2` gives `paused` 2; one without it, 0.
10. **User documents.**
    - `docs/build.md`: the `cove.project` example (line 61) gains `warn_unused_imports = true     # warn about unused imports (default false)`; the key table (after line 82) a row `[build]` | `warn_unused_imports` (applies to the modules in `source/`) | `true` or `false` | `false`; a paragraph after the `warn_c_names` paragraph (line 100) on what it warns about (the three findings and messages), what counts as used in short, which imports are judged, that it runs only when the check found no error, that test files are included and modules from `COVE_PATH` and the system directory are not, that `-Werror` makes the warnings errors, and that the VS Code extension shows the same findings as hints whatever the key says; the options table (after line 144) a row `--warn-unused-imports`; in The editor index, line 228's reader list adds `unused`, line 230's list of sorted lines adds `unused` (and plan 1's `implements`), and a paragraph before "Last comes a `keyword` line" (line 286) defines both `unused` lines with the example of the decision.
    - `docs/editors.md`: the opening paragraph (line 3) gains "shows the imports a file does not use and removes them"; a section `## Unused imports` after "Navigation, hover and colours" (before line 60) saying how they show (faded, not in the Problems view), the three quick fixes and Organize Imports (Shift+Alt+O) / Source Action…, which imports are judged, what counts as used and its conservative cases (a file that names a C struct tag, a name nothing declares such as `__func__`, or an impl on a C struct gets no import reported; names in your macros and attributes count by spelling; an import that another import makes redundant is not reported), that while the program has errors the hints pause and the status bar says `Unused imports paused: N errors`, which opens the Problems view when clicked, that edited lines lose their hints until the next check, that removing does not sort, and that `warn_unused_imports = true` adds the check's own warnings in the Problems view.
11. **Project documents.**
    - `ARCHITECTURE.md` item 1: "`Import::wildcard_loc` keeps the place of `*`." Item 4, at its end: "After type checking, when no error was reported and `--warn-unused-imports`, `[build] warn_unused_imports` (`Program::warn_unused_imports`) or `--index` asks, `find_unused_imports` (`src/sema/unused_imports.cpp`) judges each module import of a source-root module that is not `export import`: an `ImportUses` per module, marked by a walk of its arenas (a binding before `::` or `NamePath::c_module`, a list entry or a `*` name, a C name its module exposes, an impl's function in its module or one it re-exports through `Expr::method`, `NamePath::sym` or an operator's `Expr::bound_trait`, a word of a preprocessor line or of an attribute, and every import for a name left to C), giving each unused import, else each unused entry or `*`, as an `UnusedImport`." Item 7: the option and key beside `warn_c_names`'s sentence; `generate_c` warning about each finding and passing them to `write_index`, which writes an `unused` line per finding among the sorted lines, or one `unused` line with the error count when the check had errors. Item 9: "`imports.js` reads the `unused` lines (`parseIndex`'s `unused` and `paused`) into hint diagnostics tagged unnecessary, a quick fix per finding and the source action `source.organizeImports`, computing the edits from the document's text (`statementAt`, `removal`), and shows a status bar item while the active file's index is paused."
    - Create `.agents/ssot/unused-imports.md`, in the form of `c-name-warnings.md`: a title, a one-line summary ("Found once after an error-free check; a warning, off by default, and editor hints with fixes, paused and flagged while the program has errors."), `## Decisions` with decisions 5 and 6 of this plan dated 2026-11-29 (and 1 and 2 as they apply), `## Plan choices` listing this plan's choices (the pass after type checking shared by warning and index; source-root module imports only, never `export import` or `import c`, test files included; the marking rules and the conservative "left to C" rule; the messages and their places, `Import::wildcard_loc`; the five- and two-field `unused` lines; edits computed from the text, no fix with a comment inside, no sorting; hints tagged unnecessary in their own collection; the status bar item and its click), and `## Known gaps`: "a file that names a C struct tag, an impl on a C struct or a name nothing resolves (`__func__`, a member name in `offsetof`) gets no import reported; names in macros and attributes count by spelling, so a match by chance keeps an import; an import made redundant by another that gives the same names or impls is not reported; a program with any error judges none; an import statement with a comment inside gets no fix; a hint on a line edited since the check disappears until the next check; with the key on, each finding shows twice in the editor, as a hint and as the check's warning."
    - `.agents/ssot/README.md`: a line after the C name warnings line, `- [Unused imports](unused-imports.md): \`warn_unused_imports\`, off by default; editor hints and fixes from the same detection, paused and flagged while the program has errors.`
12. **Verify** as [Verification](#verification) says.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/modules/imports.h` |
| Modify | `src/modules/imports.cpp` |
| Create | `src/sema/unused_imports.h` |
| Create | `src/sema/unused_imports.cpp` |
| Modify | `src/sema/index.h` |
| Modify | `src/sema/index.cpp` |
| Modify | `src/program.h` |
| Modify | `src/project/project.h` |
| Modify | `src/project/project.cpp` |
| Modify | `src/main.cpp` |
| Create | `editors/vscode/imports.js` |
| Modify | `editors/vscode/index.js` |
| Modify | `editors/vscode/extension.js` |
| Modify | `editors/vscode/package.json` |
| Create | `tests/diagnostics/unused_imports/main.cove`, `util.cove`, `text.cove`, `flags`, `expected.txt` |
| Create | `tests/diagnostics/unused_imports_off/main.cove`, `util.cove`, `text.cove`, `expected.txt` |
| Modify | `tests/project/test_index.sh` |
| Modify | `tests/project/test_vscode.sh` |
| Modify | `docs/build.md` |
| Modify | `docs/editors.md` |
| Modify | `ARCHITECTURE.md` |
| Create | `.agents/ssot/unused-imports.md` |
| Modify | `.agents/ssot/README.md` |

---

## Expected Behaviour

**The project fixture** (test_index, project `unused/`). `source/calc.h` is `int twice(int x);`. `source/shapes.cove` is `export import shapes::circle;` and `struct Rect { int w; }`. `source/shapes/circle.cove` declares `struct Circle { int r; }` and `impl Circle` with `int area() const`. `source/ext.cove` is `import shapes::circle;` and `impl circle::Circle` with `int twice() const`. `source/util.cove` declares `int one(void)` and `int two(void)`; `source/text.cove` declares `int size(void)` and `int width(void)`. `source/main.cove`:

```cove
import shapes;
import util { one, two };
import ext;
import std::libc::io;
import std::libc::stdlib as cstd;
import std::libc::math;
import text { * };
import c "calc.h";

#define SAY(s) puts(s)

int main() {
    shapes::Circle c = { 2 };
    int a = cstd::abs(-1);

    SAY("hi");

    return c.area() + c.twice() + one() + text::size() + a - 20;
}
```

| Import | Its uses | Index line | Warning (with the key) |
|---|---|---|---|
| `import shapes;` | `shapes::Circle`; `c.area()`, an impl of `shapes::circle`, which shapes re-exports | none | none |
| `import util { one, two };` | `one()` | `unused|source/main.cove|2|1|two` | `source/main.cove:2:20: warning: 'two' is listed but never used (warn_unused_imports)` |
| `import ext;` | only `c.twice()`, a method of ext's impl | none | none |
| `import std::libc::io;` | only `puts`, in the `#define` line | none | none |
| `import std::libc::stdlib as cstd;` | `cstd::abs` | none | none |
| `import std::libc::math;` | nothing | `unused|source/main.cove|6|1|` | `source/main.cove:6:1: warning: 'math' is imported but never used (warn_unused_imports)` |
| `import text { * };` | only `text::size()` | `unused|source/main.cove|7|1|*` | `source/main.cove:7:15: warning: no name that '*' brings from 'text' is used (warn_unused_imports)` |
| `import c "calc.h";` | nothing | none: never judged | none |

`SAY("hi")` is a name nothing resolves, but the file `#define`s it, so it does not mark every import (else `math` would not be reported). No other finding: `shapes.cove`'s `export import` is not judged, and std's modules are not in the source root.

With `int bad(shapes::Circle c) { return c.nothing(); }` added to `main.cove`, the check fails with one type error; the index holds `unused|1` and no five-field `unused` line, and no `warn_unused_imports` warning is printed.

**The diagnostics test** (`tests/diagnostics/unused_imports/`, `cove emit main.cove --warn-unused-imports`): `util.cove` and `text.cove` as above; `main.cove`:

```cove
import util { one, two };
import std::libc::math;
import text { * };

int main() {
    return one() + text::size() - 3;
}
```

`expected.txt`:

```text
main.cove:1:20: warning: 'two' is listed but never used (warn_unused_imports)
main.cove:2:1: warning: 'math' is imported but never used (warn_unused_imports)
main.cove:3:15: warning: no name that '*' brings from 'text' is used (warn_unused_imports)
```

`unused_imports_off`, the same files without `flags`, prints nothing.

Further rules, by reasoning from the decisions (not in the fixtures): a file holding `struct tm t;` or `__func__` gets no finding for any import; a name a list renames, `import geo { Point as P };`, is used by `P`, and `geo::Point` alone leaves the entry unused; a test file's `import std::test;` with `test::check(…)` is used, with no use it is reported; with `-Werror` and the key on, the three warnings print as errors, the command fails, and `--index` still writes the three five-field lines.

**Removal** (test_vscode): each row of the table in [The extension computes the edits](#the-extension-computes-the-edits-from-the-documents-text) gives its "After" text; the comment row gives no statement.

**Findings** (test_vscode): over the project fixture's `main.cove`, places `(1, 0, 'two')`, `(5, 0, '')`, `(6, 0, '*')` give `'two' is listed but never used` on `two` (line 1, characters 19 to 22), `'math' is imported but never used` on line 5 from 0 to the `;`, and `no name that '*' brings from 'text' is used` on the `*`; the same places over a text whose line 5 is `int x;` give two findings.

**Manual** (VS Code with the packaged extension, `make vscode`, in the project fixture): after the first check, line 6, `two` and `*` show faded; hovering shows the messages; Ctrl+. on `two` offers `Remove 'two' from the import`, which leaves `import util { one };`; Shift+Alt+O removes all three, leaving line 6 gone, `import util { one };` and `import text;`; saving checks again and shows nothing faded. Adding a type error and saving hides the hints and shows `Unused imports paused: 1 error` in the status bar; clicking it opens the Problems view; switching to a file without imports hides it; fixing the error and saving brings the hints back and hides the item.

---

## Verification

- `make` (clang-tidy gate, ASan/UBSan build).
- `make test` only through the memory-guarded wrapper: recreate `guarded-test.sh` in the scratchpad from `/home/jika/.claude/projects/-home-jika-cpp-covelang/memory/guarded-test-runs.md` if missing, run `guarded-test.sh <worktree> <log>` with `run_in_background`, and never two heavy runs at once. It covers the two diagnostics tests, `test_index.sh`, `test_vscode.sh` (node and the package listing, which picks up `imports.js` by itself), the documents' code blocks and `mkdocs build --strict`.
- Budget: `git diff main -- src/ | grep '^+' | grep -v '^+++' | grep -vE '^\+\s*(//|/\*|\*|$)' | wc -l` minus the same count for `^-` lines is at most 130; the same over `editors/vscode/` at most 150. Past the budget by more than a few lines, stop and report rather than trim by cleverness.
- `cove help` lists `--warn-unused-imports`; `make vscode`, then the manual checks of [Expected Behaviour](#expected-behaviour).

---

## Documentation Impact

- `docs/build.md`: the `cove.project` example and key table, the `warn_unused_imports` paragraph, the options table, and The editor index (both `unused` lines).
- `docs/editors.md`: the opening paragraph and the new section "Unused imports", with the paused state.
- No spec change: the warning is a tool diagnostic and changes no rule of the language, as `warn_c_names` changed none (`plans/implemented/c-name-warning.md`, Documentation Impact). No tour, rationale, `from-c.md`, README or `docs/std/` change.
- `ARCHITECTURE.md` items 1, 4, 7 and 9; `.agents/ssot/unused-imports.md` and its line in `.agents/ssot/README.md`.

---

## What This Plan Needs From `editor-unsaved-buffers`

Nothing to start: the findings come from the last check's index and follow edits through `lineMapping`, so they work on saved files now and drop on lines edited since. With that plan, these keep holding: `entryOf(document)` returns `entry.lines` as the text the check read, so `toCurrent` maps the `unused` places; `index.onDidChange` fires after each check, buffer checks included, which refreshes the hints and the status bar item; a check of an unsaved buffer counts its errors as a saved check does; and the branch of `update` that keeps the earlier index for a `partial` one sets `paused`, as step 6 says.

---

## Potential Challenges

- **`exported_declarations` per word**: called for each judged import at each imported name, C name and word. Mitigation: only for source-root modules after an error-free check, and only when the warning or `--index` asks; it is a few map lookups per call, as `m::name` resolution does.
- **Plan 1's `NamePath::c_module`**: the walk reads it; if plan 1 is not yet implemented, the `c_decl` row still marks the import through `c_exported`, so drop that line rather than add the field.
- **A Range after the last line**: removing a whole import on the file's last line deletes to the end of that line instead of the start of the next.
- **The program's and the test build's index both hold a shared file**: `entryOf` takes the file's own target's index; both decide alike, since the file's names resolve alike in both builds.
- **clang-tidy's function size check** on `ImportUses`' constructor, `name` or the walk: split as step 2 says, the walk by node kind if needed.

---

## Critical Files

- [src/sema/resolve.cpp:1110-1125](../src/sema/resolve.cpp#L1110-L1125) and [src/main.cpp:705-718](../src/main.cpp#L705-L718): `warn_c_names`, the precedent for an opt-in warning over source-root modules, its option, key and `Program` field.
- [src/sema/index.cpp:383-418](../src/sema/index.cpp#L383-L418): `Indexer::uses`, the precedent for reading names from the arenas; `write_index`, `_sorted`.
- [src/sema/impls.cpp:66-73](../src/sema/impls.cpp#L66-L73): `impl_in_scope`, whose import test `ImportUses::impl` repeats.
- [src/sema/lookup.h](../src/sema/lookup.h): `exported_declarations`.
- [src/program.h](../src/program.h) and [src/sema/symbols.h](../src/sema/symbols.h): `Module::c_exported`, `reexports`, `in_source_root`, `tokens`; `ModuleScope::imported`, `module_bindings`; `Symbol::impl`, `is_c_struct`.
- [src/modules/imports.h](../src/modules/imports.h): `Import`, `ImportedName`.
- [editors/vscode/index.js](../editors/vscode/index.js): `parseIndex`, `entryOf`, `lineMapping`, `registerIndex`'s `update`; [editors/vscode/check.js](../editors/vscode/check.js) for the diagnostic collection's pattern.
- [plans/editor-index-gaps.md](editor-index-gaps.md), [plans/implemented/c-name-warning.md](implemented/c-name-warning.md).
- [tests/diagnostics/c_name_warnings](../tests/diagnostics/c_name_warnings), [tests/project/test_index.sh](../tests/project/test_index.sh), [tests/project/test_vscode.sh](../tests/project/test_vscode.sh).

---

## Non-Goals

- An option to turn the project's key off for one command, as `warn_c_names` has none.
- Imports made redundant by another import, and unused C headers: not detected.
- Sorting or grouping imports in Organize Imports; removing a blank line left above the first declaration after every import goes.
- Unused declarations, locals or parameters.
- Judging imports after a check with errors.

---

## Notes

[^budget]: Estimated shares in `src/`: the `*`'s place 2; `unused_imports.h` 8; `ImportUses` 50 (state and `judged` 8, constructor with the two token loops 15, `word` 13, `impl` 6, `all` 3, `name` 13, `unused` 12, minus overlap); the walk and `find_unused_imports` 22; `unused_import_message` 6; the driver, option, help line, key and `Program` field 16; `write_index` 8; about 120 in all, against the 90 of the earlier draft that rode the index writer's passes, the 40 more that moving to a pass of its own costs. In `editors/vscode/`: `parseIndex` and `update` 6, `imports.js` 129 (registration 18, the status bar item 13, `unusedIn` 8, `findingsIn` 18, `statementAt` 17, `removal` and `wholeRemoval` 30, `actionsFor` 13, `editOf` 9, `diagnosticOf` 6, constants 2, minus overlap), `extension.js` 3. Precedents: c-name-warning's plan and editor-completion's 120 code lines in `src/`; plan 1 budgets 75 for the extension. The text edits are most of the extension's share, since the compiler gives places only.

[^where]: The extension alone cannot decide two common cases from the index. A method call's record points to the impl's file, but the extension cannot tell which import put that impl in scope: `scope` lines are per file, the union over all its imports, and `passes` lines cover only whole re-exports, compacted, so `import shapes;` used only for `c.area()` through `export import shapes::circle` would look unused. An unqualified C name's record points to its header, and attributing it to an import needs every imported module's export lines followed through `passes`. The compiler has both facts at hand (`ImplInfo::module`, `Module::reexports`, `Module::c_exported`). An earlier draft rode the index writer's passes, about 40 lines cheaper; with the warning in scope (user decision 5) one pass of its own serves both and keeps them in agreement.

[^c-headers]: An `import c` line can matter with no name of its header used: its `link` and `pkg` clauses link libraries, its macros apply in the C of every module, its C tags are known program-wide, and C code in the file's own macros may need its declarations. Which header declares a used name also depends on private files and the visibility mode (spec 2.4). Judging it reliably would need all of that, so it is left out.

[^test-files]: `warn_c_names` leaves test files out because they name C functions by necessity (mocks). An unused import in a test file is as removable as any, and `cove check --tests` and `cove test` are the only commands that load test files, so including them costs nothing in other builds.

[^left-to-c]: Every header goes into `cove_types.h` program-wide, and a C tag such as `struct tm` is known program-wide (`.agents/ssot/c-headers.md`, Known gaps). So a name the frontend leaves to the C compiler, or a C tag, compiles as long as any module in the program brings the right header, and removing an import can drop that module from the program. The cheapest correct answer is that such a name keeps every import. The cost falls on files that name a C struct tag (`struct timespec`), use `__func__`, or pass a member name to `offsetof`: they show no unused import. Narrowing it to imports whose module brings C names was rejected: a pure Cove module can bring a header through its own imports.

[^words]: Preprocessor lines pass through to C uninterpreted and attribute arguments are C text, so nothing resolves the names in them (plan 1, Gap Decisions). A name used only there, such as `puts` in `#define SAY(s) puts(s)`, would otherwise make `import std::libc::io;` look unused, and removing it would break the C. Matching by spelling can only add uses, so the worst case is an import kept by a chance match, such as the attribute name `test` in `[[test]]` keeping `import std::test;`.

[^errors]: After a type error, the checker leaves some calls without `Expr::method`, so an import used only for its impl's methods would look unused, and a body with a syntax error has no names at all. Judging only after a clean check is the simplest correct answer, now the user's decision 6. `error_count()` is the whole program's, as `generate_c` reads it; a per-module error count does not exist, so an error in any file pauses every file's hints.

[^format]: Giving the import's first token and the entry's name, not spans, lets the extension find the text in the current document, which may have changed since the check; an entry is matched by name, so an entry removed or renamed since is skipped. The warning uses the entry's and the `*`'s own places, which the index does not need. The two-field line reuses the kind `unused`, told apart by its field count as other readers tell lines apart; a reader that does not know it skips it.

[^pause-signal]: The user asked for the paused state to be clearly flagged (decision 6); the signal is this plan's choice. A status bar item is the one place VS Code keeps for a state of the editor: it shows only while it applies, costs no Problems entry, and its click leads to what needs fixing. An information diagnostic on the first import was rejected: it would add a row to the Problems view beside the errors themselves on every check that fails, and in a project with many files one per open file. The kept-index case covers a check that stopped before name resolution, which prints no index at all; its count is not known, so the item says only "errors".

---

## Implementation Notes

- **Budget, accepted by the user.** By the Verification formula, `src/` grew by 243 code lines against the plan's 130 when the user accepted it, and by 286 after the audit's fixes (43 for the imports kept without a name and the impl heads, below); `editors/vscode/` by 175 against its 150. The plan's per-piece estimates counted only the inner bodies of its snippets: about 59 of the pass's 210 code lines are closing braces the conventions ask for, the rest the per-import loops, the two token scanners, the `Use` record and the walk's six arena loops. Shown at 255 lines with a list of cuts (a preprocessor line keeping every import instead of the word scanners, whole-import findings only, fewer walks), the user kept the plan as written and accepted the overrun (2026-11-29); only two cuts that change no behaviour were applied: `_uses` holds one entry per judged import, with its `Import`, so the `judged` test is made once, and the `c_module` word went, since `m::cname` already marks m's import through the C name its module exposes.
- **Every qualified name marks its first segment** (widened to every name before a `::`, and an impl's head, in audit round 3, below). The plan called `word` on the first segment only when it is a module binding. Then `import boxes { Box };` used only as `Box::make()` reported the entry `Box`, whose removal breaks the code: the path's symbol is `make`, which marks the import through its impl but not the entry. Invariant: a name written before `::` is a use of what binds it, module or type. `word` on any first segment only adds uses. test_index's `unused2` project pins it.
- **Only an attribute's arguments are words.** The plan made every identifier between `[[` and `]]` a word, so `[[test]]` always kept `import std::test;`, against Expected Behaviour, by which a test file's unused `import std::test;` is reported. An attribute's name names nothing an import declares; its arguments are C text. `attribute_words` counts the parentheses inside an attribute and takes identifiers inside them only.
- **Entries are still judged in a file that names a C struct tag.** Expected Behaviour says such a file "gets no finding for any import"; the Internal Structure's `all()` marks the imports whole and leaves their entries to their own names, which this implementation follows: removing a list entry never drops a module from the program, so the reason for the conservative rule does not apply to it. A plan choice, recorded in `.agents/ssot/unused-imports.md` and docs/editors.md.
- **A statement with a comment inside.** The plan has `statementAt` return null for it and also says such a statement keeps its diagnostic but gets no fix. `findingsIn` gives it a finding without a statement, whose range runs from the import to the end of its first line, with its message; `actionsFor` offers fixes only for findings with a statement.
- **Test-first.** The diagnostics tests and test_index's part were written before the pass and its index lines; the extension tests were written after the first draft of imports.js, and watched failing on `parseIndex`'s missing `unused` before index.js changed. Beyond the plan's tests, test_vscode drives `registerUnusedImports` through the stub: hints after a check, the quick fix and the source action and their edits, the paused item with a count, hidden again after a clean check, `errors` after a check that printed no index, and hidden for a file without imports.
- **Manual checks not run.** The plan's manual VS Code checks need VS Code, which this headless run does not have; test_vscode covers the same paths through its stub.
- **Audit round 1, imports the program relies on without a name.** The review found two kinds of used import that the plan's table missed and the pass reported, both breaking the build once removed: one whose module holds a trait impl for a built-in type that a bound needs (`Checker::satisfies` and instance generation find trait impls program-wide, and the orphan rule lets such an impl live in any module), and one whose module's header the file's own `import c` header relies on (the file's headers are read after its imports', `.agents/ssot/c-headers.md`). Invariant restored: an import is never reported when removing it may drop from the program a module holding a trait impl a bound finds program-wide, or, in a file with an `import c` line, a C header the file's headers may rely on. `ImportUses::relied_on` marks whole, before any name is read, each import whose modules at any depth (`reaches`) hold a free trait impl (`free_impl_modules`: a trait impl outside its trait's module on a type its module does not declare; an impl in the trait's or the struct's module is loaded wherever they are named) or, in a file with an `import c` line, a header of their own; entries stay judged by their names, as under `all()`. Only `unused()` reads the marks, and the change only adds uses. This changes the plan's fixture: test_index's `main.cove` has `import c "calc.h"`, so `std::libc::math` is no longer reported there (two `unused` lines and two warnings instead of three); the diagnostics test, with no `import c`, still reports it. My choice, pending the user's review: the alternative was to record both as known gaps and keep the plan's fixture, which would let the extension's fix break a build.
- **Audit round 1, coverage.** test_index's project `unused3` now pins, by each check's exact `unused` lines: both kept imports above (the two cases failed before the fix), a C struct tag and `__func__` keeping every import but not an unused list entry, an alias entry used by its alias, a `#define`d name keeping nothing, a name in an attribute's arguments counting, and a test file's `import std::test;` reported despite `[[test]]`.
- **Audit round 2, advisory batch (my choice, pending the user's review).** Round 2 closed round 1's findings with none blocking. Of its advisories I took those that change no behaviour: the `unused3` cases now require a printed index (`unused_lines` reports `no index` when no `scope` line came, so a fixture that fails to load cannot pass vacuously), a case keeps an import that reaches the free impl one module further (`wrap`), the pass's file comment and docs/editors.md name the relied-on modules as the code has them, and the invariant above says only what the code keeps. Left as they are, all on the safe side or cosmetic: an impl on one instance in the struct's own module counts as free, so imports reaching it are kept; an import cycle back to the file keeps its imports in a file with `import c`; a kept partial index shows "errors" rather than its count; the status bar item follows a file's last import only at the next check; removing `b` from `import a; import b;` leaves a trailing blank. Recorded as a known gap: a module whose `[[export]]` function the file reaches only through a C declaration of its own header is reported when it has no `import c`, and removing it can leave the function undefined at link time.
- **Audit round 3 (final), names `ImportUses::name` did not look at.** The final review found used imports reported, and the extension's fix breaking the build, where an import's name is written but not where `name()` looked: a listed trait in the middle of `Spot::Make::make()` (only the first segment was a word), and a listed generic or typedef named only as an impl's head (`impl Stack<int>`, `impl Pt`), whose `NamePath::sym` collection sets to the instance or to the struct behind the typedef, not to the symbol the import binds. Invariant restored: every name written before a `::`, and an impl's head, is a use of what binds that spelling. `name()` calls `word` on every segment but the last, and `walk` calls it on an impl head's last segment; `word` only adds uses, and only `unused()` reads them. The tests came first: three `unused3` cases, failing before the fix. The round also asked for the `-Werror` path's test: the diagnostics test `unused_imports_werror` prints the three findings as errors, and test_index checks that `index -Werror` with the key on still writes the five-field lines; and, advisory, `unused2` now requires a printed index, and four multi-line statements got the blank line before them that the conventions ask for. The skill sends a final round's `original` findings to the user; fixing them, with a fourth, follow-up round past the cap of three to review the fixes, is my choice, pending the user's review, since leaving them would let the extension break a build. Round 4 closed both findings with none blocking; of its advisories I took the reflowed doc comments, the file comment naming impl heads, a test that `cove check -Werror` fails with the key on, and this note's cross-reference above.
