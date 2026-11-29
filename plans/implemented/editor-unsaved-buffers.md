---
depends-on: [editor-index-gaps]
---

# Editor Features on Unsaved Buffers — Implementation Plan

## Overview

Today the VS Code extension runs `cove check --index` when a file is saved, so diagnostics, navigation, colours and completion describe the files on disk. Between saves, `lineMapping` ([editors/vscode/index.js:298](../editors/vscode/index.js#L298)) keeps the records of the lines above the first edit and below the last one, and everything between has none. This plan makes the check read the editor's text: `cove check` gets an option `--unsaved`, which reads the text of unsaved files from stdin and uses it instead of the files on disk. The extension sends every unsaved Cove buffer with each check, and checks a file 300 ms after its last edit as well as on save. The index and the diagnostics then describe the text the user sees, up to the edits made since the last check started.

The compiler side touches `load_source` ([src/support/source.cpp:47](../src/support/source.cpp#L47)), the driver ([src/main.cpp](../src/main.cpp)) and one line kind of the index ([src/sema/index.cpp:221](../src/sema/index.cpp#L221)). The extension side touches `check.js` (checks on change, the text sent on stdin, columns read from that text) and `index.js` (columns read from that text, an index kept across syntax errors). It builds on plan 1, [editor-index-gaps](editor-index-gaps.md), as if implemented: `targetsOf`, `index.outdate`, `index.has` and the per-build diagnostics come from there. [What Later Plans May Rely On](#what-later-plans-may-rely-on) lists what the rest of the series can build on.

**Size budget (hard).** `src/`: at most **45 code lines** of net growth (no blank lines or comments), about 70 lines in all with the doc comments and blank lines the conventions add. `editors/vscode/`: at most **40 code lines**, about 60 in all. Tests and documents are not counted. The estimate is 36 and 33.[^budget]

---

## Decisions Made by the User

1. Editor features come from the `cove check` command line, with no language server; one VS Code extension with no dependencies (no npm) (2026-11-26, `.agents/ssot/editor-support.md`, `editor-index.md`).
2. Editor features should work on unsaved buffers too, where possible, for faster feedback. This replaces "saved files only" (`.agents/ssot/editor-index.md`, Plan choices) as the goal (2026-11-29).
3. Refactorings in this series are refused on symbols declared outside the local project and edit only project files (2026-11-29). This plan adds no refactoring; it gives the later plans the current text's index they need.
4. The series covers the navigation gaps, document highlights, go to implementation, workspace symbols, call hierarchy, rename, extract function or variable, change signature, remove unused imports and rename or move a module (2026-11-29).

Every other choice below is this plan's and may be changed. The brief's proposal of "an overlay of file contents passed to cove" is kept, in its simplest form: stdin.

---

## Gap Decisions

The editor gaps of `.agents/ssot/` that unsaved buffers touch:

| Gap (area file) | Decision | After this plan |
|---|---|---|
| check on save sees saved files only (editor-support) | close | every unsaved Cove buffer is checked, as you type and on save |
| while a buffer has unsaved edits, the lines between its first and last edit have no records (editor-index) | narrow | only the lines edited since the last check started have none: about 0.3 to 0.5 s of typing |
| completion: a receiver must start with a name on a line unchanged since the save; a value declared since the save gives none (editor-completion) | narrow | "since the save" becomes "since the last check"; the line being typed still has no records |
| scope completion: a local declared since the save is missing, as are the locals of a block whose first or last line changed (editor-scope-completion) | narrow | the same, since the last check |
| new: a C header's unsaved text is not seen | leave | libclang reads headers from disk; the header cache stays keyed by files on disk |
| new: a file that is not on disk (deleted while open, a new test file never saved) is not found | leave | module search and test file discovery look at the disk |
| new: while a file of the build has a syntax error, the index stays at the last check without one | accept | diagnostics still follow every check |
| new: a file closed without saving keeps the discarded text's diagnostics and index until its target's next check | leave | closing schedules no check |

---

## Architecture Decisions

### `cove check --unsaved` reads unsaved texts from stdin

`--unsaved` makes `cove check` read stdin before it loads anything. Stdin holds any number of files, each a header line `<bytes> <path>` followed by exactly that many bytes of text, with nothing between files. The path is absolute, or relative to the directory cove works in (the project directory in a project). A loaded file whose path names the same file takes that text instead of what is on disk; a path cove does not load is ignored.[^stdin]

```text
29 /home/u/geo/source/extra.cove
int f() {
    return g();
}
41 /home/u/geo/source/main.cove
...
```

| Stdin | Result |
|---|---|
| the text of `source/extra.cove`, which the program loads | diagnostics and index records at the places of that text; the file on disk unchanged |
| the text of `/tmp/other.cove`, which the program does not load | as without it |
| nothing (empty stdin) | as without `--unsaved` |
| `99 source/extra.cove` and fewer than 99 bytes | status 1, `cove: error: '--unsaved' needs '<bytes> <path>' lines on stdin, each followed by that many bytes` |
| `--unsaved` with `cove emit` | status 2, `'--unsaved' belongs to 'cove check'` |

The option follows `--index` and `--tests`: a field of `Options`, a line in `USAGE`, a rule in `check_mode_options`.[^precedent]

### The texts live in a map that `load_source` consults

`src/support/source.cpp` keeps the texts in a file-scope map from each file's canonical path (`std::filesystem::weakly_canonical`) to its text, filled by a new `read_unsaved(std::istream &)`. `load_source` looks a path up there, by its canonical path, before it reads the disk; with an empty map it does not compute the canonical path. The map is global, as diag.cpp's `g_warnings_as_errors` is, set once by the driver before loading.[^global] Canonical paths on both sides make a project opened through a symbolic link match: VS Code names the file by the link, while cove's working directory is the resolved path.

Only `.cove` files reach the map in practice: the module loader is the only caller of `load_source` after `read_unsaved` runs, and the extension sends only Cove buffers. A file that exists only in the editor is not found, since module search and `find_test_files` test the disk (a gap, above).

### The index marks a file whose function body failed to parse

After a file's block lines, the index writes a `partial` line, two fields, when one of the file's function bodies had a syntax error that `cove check` went past: `partial` and the file. `Indexer::blocks` finds such a body as a `Decl` with `has_body` set and a null `body`, which `parse_group_bodies` leaves.

```text
block|source/geo.cove|12|9|14|5|method
partial|source/geo.cove
```

### The extension keeps the last index while a check reports a syntax error

`update` replaces a target's index only when the check printed one with no `partial` line, or when the target has no index yet. Otherwise it keeps the earlier one, whose records then map to the buffer through `lineMapping`, as today's saved index does. Diagnostics follow every check.[^keep-index]

| Check prints | Target has an index | Index after `update` |
|---|---|---|
| an index without `partial` | either | the new one |
| an index with `partial` (a body with a syntax error) | yes | the earlier one |
| an index with `partial` | no | the new one |
| nothing (syntax error at file scope) | yes | the earlier one (as today) |

The stale mark of plan 1 is cleared in every case, so that the open-file loop does not run the same check again and again; `has(target)` means "a check ended since the target went stale", not "the index matches the text".

### Each change schedules its document's check 300 ms later; a save checks at once

`check.js` listens to `onDidChangeTextDocument`. A change with content (`contentChanges.length > 0`) to an enabled document restarts that document's timer, `CHECK_DELAY_MS` (300 ms). When the timer fires, the extension does what a save does: `index.outdate(file)`, then `runCheck(checkTarget(file), …)`. A save clears the document's timer and checks at once, so a test that saves still sees its check start synchronously.[^delay]

Timers are kept per document file. Two documents of one project edited within 300 ms give two checks; the second replaces the first in the project's slot, and plan 1's stale mark makes the open-file loop check the replaced build afterwards. A running check is not stopped by an edit, only by the start of the next check of its slot, as `runCheck` already does ([editors/vscode/check.js:105-115](../editors/vscode/check.js#L105-L115)).

| Events | Checks |
|---|---|
| typing in `geo.cove`, a key every 100 ms for 2 s, then a pause | one, 300 ms after the last key |
| a change, then a save 100 ms later | one, at the save |
| a change event whose `contentChanges` is empty (VS Code sends one when only the dirty flag changes) | none |

### Every unsaved Cove buffer goes with every check

`runCheck` spawns cove with `--unsaved` after the target's arguments and writes to its stdin every open document that is dirty, has language `cove` and scheme `file`, in the format above, then closes stdin. Clean documents are not sent, since their text is the disk's. Buffers of other projects are sent too; cove ignores what it does not load, and an unsaved std module open in the editor is used by every check that loads it.

The map of texts sent, file to text, goes with the check's output to `parseDiagnostics` and `index.update`. Both convert cove's byte columns to UTF-16 through those texts, and through the disk for any other file, so places agree with the text the check read. `parseIndex` keeps that text as the entry's `lines`, so `lineMapping` now relates the checked text to the current text.

`child.stdin` gets an error handler that ignores errors: a cove that exits before reading stdin, as one that rejects `--unsaved` with status 2, makes the write fail with `EPIPE`, which would otherwise end the extension host.

### `lineMapping` stays, as the fallback between checks

`lineMapping` and every caller stay unchanged. Between a check's start and the next check's end, the records of the lines edited in between have none, as today's lines edited since the save. It costs nothing new and keeps semantic colours, hover and completion working while a check runs or while the index is kept across a syntax error.

### `runCheck` returns a promise, and `registerCheckOnSave` exposes `checkNow`

`runCheck` returns a promise resolved when its child closes, whatever the outcome. `registerCheckOnSave` returns `{ checkNow }`, where `checkNow(target)` runs `runCheck` for that target at once and returns that promise. Nothing in this plan calls it; it is for the refactorings of later plans.[^check-now]

---

## Public API

Command line:

```text
--unsaved         check: read unsaved files from stdin, '<bytes> <path>' then the text, and use them instead of the saved files
```

Index format (docs/build.md, The editor index): a `partial` line, two fields (`partial`, the file), after a file's block lines when one of its function bodies has a syntax error.

C++ (`src/support/source.h`):

```cpp
/**
 * Read files that replace saved ones from `in`: each a line `<bytes> <path>`, then that many bytes of text, until the
 * end. load_source then gives a file of the same canonical path that text instead of reading it.
 *
 * @returns false after reporting the input malformed.
 */
bool read_unsaved(std::istream &in);
```

`src/main.cpp`: `bool Options::unsaved`, with a doc comment like `Options::index`'s.

Extension (`editors/vscode/`):

```js
// check.js
const CHECK_DELAY_MS = 300;                       // exported, for the test
function registerCheckOnSave(context, index)      // returns { checkNow(target): Promise<void> }
function runCheck(target, collection, checks, reports, index)   // plan 1's parameters; now returns Promise<void>
function parseDiagnostics(cwd, text, texts = new Map())         // texts: file -> text the check read
// module.exports gains CHECK_DELAY_MS

// index.js
function parseIndex(cwd, text, texts = new Map())  // result gains `partial`: a Set of files with a `partial` line
// the store: update(target, text, texts = new Map())
```

---

## Internal Structure

**`read_unsaved` and the lookup** (`src/support/source.cpp`):

```cpp
/** The texts read_unsaved read, by canonical path, which load_source gives instead of the saved files. */
std::unordered_map<std::string, std::string> g_unsaved;

std::string canonical_path(const std::string &path) {
    std::error_code ec;
    return std::filesystem::weakly_canonical(path, ec).string();
}

bool read_unsaved(std::istream &in) {
    bool ok = true;
    size_t size = 0;
    while (ok && in >> size) {
        std::string path;
        in.get();  // the space before the path
        std::getline(in, path);
        std::string text(size, '\0');
        ok = !path.empty() && in.read(text.data(), static_cast<std::streamsize>(size));
        if (ok) {
            g_unsaved[canonical_path(path)] = std::move(text);
        }
    }
    if (!ok || !in.eof()) {  // a short text, or something other than a count where a header should start
        error_general("'--unsaved' needs '<bytes> <path>' lines on stdin, each followed by that many bytes");
        return false;
    }
    return true;
}

// load_source, in place of `if (!read_file(path, file->text))`:
auto unsaved = g_unsaved.empty() ? g_unsaved.end() : g_unsaved.find(canonical_path(path));
if (unsaved != g_unsaved.end()) { file->text = unsaved->second; } else if (!read_file(path, file->text)) { return nullptr; }
```

A short read sets `eofbit` as well as `failbit`, which is why the end test needs `ok` and not `in.eof()` alone. The loop ends cleanly when `in >> size` meets the end of input, which sets `eofbit`.

**The change listener and the stdin text** (`check.js`, inside `registerCheckOnSave` and `runCheck`, written over plan 1's code):

```js
const timers = new Map(); // a document's file -> the timer of its check after a change

// A save, or a pause after a change: check the document's target now, its indexes stale until a check ends.
const checkDocument = document => {
    const file = document.uri.fsPath;
    clearTimeout(timers.get(file));
    timers.delete(file);
    if (enabled(document)) {
        index.outdate(file);
        runCheck(checkTarget(file), collection, checks, reports, index);
    }
};

const onChange = ({ document, contentChanges }) => {
    if (contentChanges.length > 0 && enabled(document)) {
        clearTimeout(timers.get(document.uri.fsPath));
        timers.set(document.uri.fsPath, setTimeout(() => checkDocument(document), CHECK_DELAY_MS));
    }
};

// runCheck, before spawning:
const texts = new Map(vscode.workspace.textDocuments.filter(d => d.isDirty && d.languageId === 'cove' &&
    d.uri.scheme === 'file').map(d => [d.uri.fsPath, d.getText()]));
const child = childProcess.spawn(cove, [...target.args, '--unsaved'], { cwd: target.cwd });
child.stdin.on('error', () => {}); // a cove that exits before reading, as one rejecting --unsaved, closes the pipe
child.stdin.end([...texts].map(([file, text]) => `${Buffer.byteLength(text)} ${file}\n${text}`).join(''));
```

**`update`** (`index.js`, over plan 1's store):

```js
update(target, text, texts = new Map()) {
    const parsed = parseIndex(target.cwd, text, texts);
    if (!indexes.has(keyOf(target)) || (text && parsed.partial.size === 0)) {
        indexes.set(keyOf(target), parsed);
    }
    stale.delete(keyOf(target));
    changed.fire();
},
```

---

## Ordered Implementation Steps

Work in the worktree, after plan 1 is implemented there. Numbers in brackets are each step's estimated share of the budget (code lines).

1. **Unsaved texts in `load_source`** [22].
    - `src/support/source.h`: declare `read_unsaved` after `read_file` (line 50), with the doc comment of [Public API](#public-api); add `#include <istream>`.
    - `src/support/source.cpp`: add `#include <filesystem>` and `#include <unordered_map>`; in the anonymous namespace (create one after `namespace cove {`, line 16) `g_unsaved` and `canonical_path`; `read_unsaved` after `read_file`; the lookup in `load_source` (line 51), as [Internal Structure](#internal-structure) shows.
    - Check: `grep -n 'g_unsaved' src/support/source.cpp` shows the map, its fill and its lookup.
2. **The driver** [10].
    - `src/main.cpp`: a `USAGE` line after `--index` (line 69), the text of [Public API](#public-api); `bool unsaved = false;` in `Options` after `index` (line 157), with a doc comment; `else if (arg == "--unsaved") { opts.unsaved = true; }` after the `--index` branch (line 243); in `check_mode_options` after the `--index` rule (line 294), `else if (opts.unsaved && opts.command != "check") { message = "'--unsaved' belongs to 'cove check'"; }`.
    - `run_program`: before `if (!load(opts, project, program) …` (line 719), `if (opts.unsaved && !cove::read_unsaved(std::cin)) { return EXIT_COMPILE_ERROR; }`. A project command has changed to the project directory by then, so relative paths start there.
    - Check: `grep -n 'unsaved' src/main.cpp` shows the five places.
3. **The `partial` line** [4].
    - `src/sema/index.cpp` `Indexer::blocks` (line 221): in the `Decl` loop, set `bool partial` when `decl.has_body && decl.body == nullptr`; after both loops, `_out << "partial\t" << _module->file->path << '\n';` when it is set. Extend the function's doc comment with one sentence on the line.
    - Check: the compiler builds in the implementer's own run (not in parallel with other heavy work).
4. **Compiler tests.**
    - `tests/project/test_check.sh`, after the "Without a syntax error" part: the `--unsaved` cases of [Expected Behaviour](#expected-behaviour), with the buffer text written to a scratch file and its size from `wc -c <file`.
    - `tests/project/test_index.sh`: in the broken-body part (lines 128-134), `[[ $out == *"partial|source/geo.cove"* ]]`; after it is undone, `prints "$expected" index` already proves no `partial` line. Add the `--unsaved` case of [Expected Behaviour](#expected-behaviour): `geo.cove`'s text with a blank line added before its first line, checked with `grep -qF 'top|source/geo.cove|3|8|5|struct|source/geo.cove|3|8|'`, and the file on disk unchanged (`cmp` with a copy taken before).
5. **check.js** [27].
    - Header comment (lines 5-6) and `registerCheckOnSave`'s doc comment: checks as you type and on save, of the buffers' text.
    - `CHECK_DELAY_MS` after `SEVERITIES`, with a comment giving what it is and why 300 ([^delay]).
    - Replace plan 1's `onSave` by `checkDocument` and add `onChange`, as [Internal Structure](#internal-structure) shows; subscribe `vscode.workspace.onDidChangeTextDocument(onChange)` and `onDidSaveTextDocument(checkDocument)`; `stopAll` also clears every timer.
    - `runCheck`: the texts, the spawn with `--unsaved`, the stdin error handler and write; `index.update(target, stdout, texts)`; `parseDiagnostics(target.cwd, text, texts)`; `return new Promise(resolve => child.on('close', resolve));` as the function's last statement, after the existing `close` handler is registered, so that the index has reached `update` when the promise resolves (Node calls a `close` listener in the order they were added).
    - `registerCheckOnSave` returns `{ checkNow: target => runCheck(target, collection, checks, reports, index) }`.
    - `parseDiagnostics(cwd, text, texts = new Map())`: `lines.set(file, texts.get(file)?.split('\n') ?? readLines(file))`.
    - Export `CHECK_DELAY_MS`.
    - Check: `node --check editors/vscode/check.js`.
6. **index.js** [6].
    - `parseIndex(cwd, text, texts = new Map())` (line 232): `linesOf` takes `texts.get(file)?.split('\n')` before `readLines(file)`; a `partial` Set filled from two-field `partial` lines (beside the `test` and `keyword` branches, line 253), assigned with the other properties (line 287); its doc comment names `texts` and `partial`.
    - The store's `update`, as [Internal Structure](#internal-structure) shows; `registerIndex`'s doc comment says when the earlier index stays.
    - `lineMapping`'s doc comment: "the lines an index was read from" becomes "the text a check read", which is what it now relates.
    - Check: `node --check editors/vscode/index.js`.
7. **package.json**: `cove.checkOnSave`'s description: "Run `cove check --index` on the text of the open .cove files 300 ms after an edit, when one is saved, and when one is opened while its project has no index, and show its errors and warnings; navigation, completion and semantic colours use its index." `cove.path`: "checks .cove files" for "checks saved files". No new setting.[^setting]
8. **Extension tests** (`tests/project/test_vscode.sh`).
    - The stub: `workspace.onDidChangeTextDocument` keeps its handler (as `onDidSaveTextDocument` does, line 91); documents made by the test's `document()` helper get `isDirty` and `getText` when a test gives a text; the `spawn` wrapper (line 97) also wraps `child.stdin.end` to record what each check wrote.
    - Update the spawned command lines (lines 163, 171) to end in ` --unsaved`. `checkTarget`'s results and the warning texts (lines 136, 150) keep the target's arguments and do not change.
    - Add the "test_vscode" cases of [Expected Behaviour](#expected-behaviour).
9. **User documents.**
    - `docs/build.md`, Commands, Options: a row `--unsaved`, "`cove check` only: read unsaved files from stdin and check them instead of the saved ones ([Checking](#checking))". Checking, the last paragraph's last sentence: it reads the files as saved, unless `--unsaved` gives their text: then a paragraph with the format, the example of [Architecture Decisions](#cove-check---unsaved-reads-unsaved-texts-from-stdin), that paths are absolute or relative to the project directory (the current directory for a single file), that a file cove does not load is ignored, and that headers and files missing on disk are still read from disk. The editor index: the `partial` line after the block lines' paragraph, and `partial` in the reader's list of line kinds.
    - `docs/editors.md`: the opening paragraph ("checks each `.cove` file you save" → as you type and save); the Settings row of `cove.checkOnSave`; the section "Errors and warnings on save" renamed "Errors and warnings as you type" (no page links to its anchor), its first sentence (a check 300 ms after you stop typing, and at each save, of the text in the editor, unsaved files included) and the sentence "`cove check` reads files as saved, so unsaved changes in other files are not seen", which goes; the paragraph "The index follows your files as saved…" (line 58), rewritten: the index follows the text of the last check, the lines edited since it started keep none until the next, and while a file of the build has a syntax error the index stays at the last check without one; Completion (lines 64, 74, 76): "since the last save" → "since the last check".
10. **Project documents.** On 2026-11-29 `ARCHITECTURE.md` and `.agents/ssot/` exist only in the main tree, untracked. Edit them in the branch when the branch holds them; otherwise edit the main tree's copies and say so in the implementation report.
    - `ARCHITECTURE.md` item 1: `read_module` reads a module's file through `load_source`, which takes the text `read_unsaved` read for its canonical path when there is one. Item 7: `--unsaved` (`Options::unsaved`, read by `run_program` before `load`, `check_mode_options`), and in the index paragraph the `partial` line written by `Indexer::blocks`. Item 9: checks on change (`onDidChangeTextDocument`, `CHECK_DELAY_MS`, `checkDocument`), the dirty buffers on stdin, the texts given to `parseDiagnostics` and `parseIndex`, `update` keeping the earlier index for a `partial` one, `checkNow`, and `lineMapping` now relating the checked text to the current one.
    - `.agents/ssot/editor-index.md`: Decisions: add decision 2 of this plan with its date, as replacing "saved files only". Plan choices: "saved files only, with the extension mapping an edited buffer's lines by its unchanged first and last lines" becomes "the buffers' text through `cove check --unsaved` on stdin, a check 300 ms after an edit and on save, the last index kept while a check reports a body syntax error (`partial` lines), `lineMapping` between checks"; "one process per save" becomes "one process per pause or save". Known gaps: replace "while a buffer has unsaved edits, the lines between its first and last edit have no records" by the narrowed gap and the new gaps of [Gap Decisions](#gap-decisions).
    - `.agents/ssot/editor-support.md`, Known gaps: drop "check on save sees saved files only"; Plan choices: "check on save" becomes "check on save and 300 ms after an edit".
    - `.agents/ssot/editor-completion.md` and `editor-scope-completion.md`, Known gaps and Plan choices: "since the save" and "saved records" become "since the last check" and "the last check's records".
    - `.agents/ssot/README.md`, the Editor index line: "editor features from `cove check --index`, no language server; the editor's unsaved text through `--unsaved`, checked as you type; refactorings only on project symbols, editing project files."
11. **Verify** as [Verification](#verification) says.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/support/source.h` |
| Modify | `src/support/source.cpp` |
| Modify | `src/main.cpp` |
| Modify | `src/sema/index.cpp` |
| Modify | `editors/vscode/check.js` |
| Modify | `editors/vscode/index.js` |
| Modify | `editors/vscode/package.json` |
| Modify | `tests/project/test_check.sh` |
| Modify | `tests/project/test_index.sh` |
| Modify | `tests/project/test_vscode.sh` |
| Modify | `docs/build.md` |
| Modify | `docs/editors.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/editor-index.md` |
| Modify | `.agents/ssot/editor-support.md` |
| Modify | `.agents/ssot/editor-completion.md` |
| Modify | `.agents/ssot/editor-scope-completion.md` |
| Modify | `.agents/ssot/README.md` |

---

## Expected Behaviour

**Compiler** (test_check, test_index). The project fixture with `source/extra.cove` holding `int f() {` / `    return 1;` / `}` and `main.cove` importing `extra`:

- Stdin with `source/extra.cove` as `int f() {` / `    int unused = 0;` / `    return g();` / `}`: status 1, an error at `source/extra.cove:3:12:` (the unknown `g`), and `source/extra.cove` on disk unchanged.
- The same text named by its absolute path (`$PWD/source/extra.cove`): the same error.
- Stdin naming only `/tmp/x.cove` (not loaded): status 0, no output.
- Empty stdin with `--unsaved`: status 0, no output.
- `99 source/extra.cove` followed by 10 bytes: status 1, the message of [Architecture Decisions](#cove-check---unsaved-reads-unsaved-texts-from-stdin).
- `cove emit --unsaved`: status 2 and `'--unsaved' belongs to 'cove check'`.
- `cove check --index --unsaved` with `geo.cove`'s text with a blank line added before its first line: the `top` record of `Point` at line 3, column 8, with its target `source/geo.cove|3|8`, where the saved file gives line 2; `geo.cove` on disk unchanged.
- A body with a syntax error: the index holds `partial|source/geo.cove`; without one, no `partial` line.

**Extension** (test_vscode, with the stub):

- `parseDiagnostics(proj, 'source/main.cove:2:14: error: no x\n', new Map([[file, 'int main() {\n    int éé = x;\n}\n']]))` places the error from the given text (column 14 in bytes is UTF-16 column 11), not from the disk's `int é = x;`.
- `parseIndex` with a texts map: a record's columns come from the given text, and `entry.lines` equals its lines.
- `update` with an index holding a `partial` line keeps the target's earlier index; with no earlier index it keeps the new one; in both cases `has(target)` is true afterwards.
- A change event with content on an open project document starts no check at once; after `CHECK_DELAY_MS` plus a margin one check runs, its command line ending in `--unsaved`, and its stdin holds `<bytes> <file>\n<text>` of each dirty document (the stub's spawn records the stdin written). Two change events 100 ms apart give one check. A change event with an empty `contentChanges` gives none. A save 100 ms after a change gives one check, at once, and none when the timer would have fired.
- A dirty document's text with an error the file on disk lacks: the diagnostics set for it carry the buffer's line.
- `checkNow(target)` returns a promise that resolves after the check's index reaches `update`.

**Manual** (VS Code with `make vscode`'s package and a release `cove`): in a project, type `int n = undefined_name;` in a function without saving; the error appears about half a second after you stop. Declare `struct Point p = {};` on a new line, wait, then type `p.` on the next line: `x` and `y` are offered. Rename a function in `geo.cove` without saving: the call in `main.cove` shows an error. Type an unfinished statement (`int x = `) and pause: the error shows, while the function's colours and hover stay. Open `/home/u/geo` through a symbolic link: unsaved text is still checked.

---

## Verification

- The compiler and the guarded tests run in the implementer's session, one heavy run at a time: `make` (clang-tidy gate, ASan/UBSan), then `make test` only through the memory-guarded wrapper (`guarded-test.sh <worktree> <log>` from `/home/jika/.claude/projects/-home-jika-cpp-covelang/memory/guarded-test-runs.md`, recreated in the scratchpad if missing, run with `run_in_background`). It covers `test_check.sh`, `test_index.sh`, `test_vscode.sh`, the documents' code blocks and `mkdocs build --strict`.
- Budget: `git diff <base> -- src/ | grep '^+' | grep -v '^+++' | grep -vE '^\+\s*(//|/\*|\*|$)' | wc -l`, minus the same count for `^-` lines, at most 45, `<base>` being the commit with plan 1 implemented that this branch starts from; the same over `editors/vscode/*.js` at most 40. Past the budget by more than a few lines, stop and report.
- Timing: with the release `cove`, `cove check --index --unsaved </dev/null` in a project takes as long as `cove check --index` (the empty map skips every canonical path).
- `make vscode`, then the manual checks above.

---

## Documentation Impact

- `docs/build.md`: the `--unsaved` option row, the Checking paragraph, the `partial` line in The editor index.
- `docs/editors.md`: the opening paragraph, Settings, the renamed section "Errors and warnings as you type", the navigation paragraph on what the index follows, and the Completion limits.
- No spec, tour, rationale, README or `docs/std/` change: the language does not change.
- `ARCHITECTURE.md` items 1, 7 and 9; the four editor area files of `.agents/ssot/` and its README line.

---

## What Later Plans May Rely On

- **The index and diagnostics describe the editor's text.** Every check sends every dirty Cove buffer. An index entry's `lines` are the text the check read, and its places are in that text. Positions in a document go through `lineMapping(entry.lines, document lines)` as before; it is the identity when nothing changed since the check.
- **When an index is exact for a document:** `entry.lines.join('\n') === document.getText()`. For a file not open in the editor, an entry read from disk is exact unless the file changed outside VS Code.
- **Getting a current index for a refactoring** (`editor-rename`, `editor-extract-variable`, `editor-extract-function`, `editor-change-signature`, `editor-rename-module`, `editor-unused-imports`): keep `registerCheckOnSave`'s result in `extension.js` and pass `checkNow` to the provider. Run `await checkNow(t)` for each `t` of `targetsOf(file)`, one after the other (the two builds of a project share a slot, so running them together stops the first). Then require the exactness rule above for every file the edit touches; when it fails (the user typed during the check, or a syntax error kept the earlier index), refuse with a message asking to fix the errors or try again.
- **`has(target)`** means a check of the target ended since it went stale, not that its index is exact.
- **`--unsaved` for any tool**: the format is documented in docs/build.md; a language server wrapper or another editor can pass buffers the same way.
- **`parseIndex(cwd, text, texts)` and `parseDiagnostics(cwd, text, texts)`**: a later reader of new line kinds (plan 1's `implements` lines among them) converts columns through the same `columnOf`, so it reads the checked text without more work.
- **Syntax errors**: an index with a `partial` line never replaces an existing one; a plan that wants the partial index itself reads `parsed.partial` before `update` discards it.

---

## Potential Challenges

- **`EPIPE` on stdin** ends the extension host if unhandled: the empty `child.stdin.on('error', …)` handler of step 5 is required, and the test with the old-cove stub (status 2 before reading stdin, test_vscode lines 146-152) exercises it.
- **Plan 1's `runCheck` parameters**: the snippets write `runCheck(target, collection, checks, reports, index)`, `reports` being plan 1's per-build Map of reported files and failures; pass whatever plan 1's `runCheck` takes.
- **Large dirty buffers**: each check writes every dirty buffer; a few hundred KB costs well under a millisecond. Accept.
- **A slow `cove`** (the sanitizer build is about twenty times slower) runs one check per pause and is stopped by the next start: documents already recommend a release build in `cove.path`.
- **Header cache cut short** when a check is stopped while writing it: `load_cache` already ignores such a file (its first line's digest) and the next check reads the headers again (measured 0.13 s instead of 0.03 s with all of std).
- **`weakly_canonical` on every loaded path** only when the map is not empty; a project has tens of files, so the cost is a few hundred microseconds.
- **Plan 1 edits the Editor index line in `CLAUDE.md`**, which now lives in `.agents/ssot/README.md`: whichever plan lands second writes the line of step 10.
- **clang-tidy's function length** on `read_unsaved`: it stays under 20 lines; if the gate asks, move the header line's parse into `read_unsaved_header`.

---

## Critical Files

- [editors/vscode/check.js](../editors/vscode/check.js): `registerCheckOnSave`, `runCheck`, `parseDiagnostics` — the precedent for spawning, replacing and reporting checks.
- [editors/vscode/index.js](../editors/vscode/index.js): `registerIndex`'s store, `parseIndex`, `lineMapping`.
- [plans/editor-index-gaps.md](editor-index-gaps.md): the `has`, `outdate`, `targetsOf` and per-build `reports` this plan builds on, and its "What Later Plans May Rely On".
- [src/support/source.cpp](../src/support/source.cpp): `load_source`, `read_file`.
- [src/support/diag.cpp:17](../src/support/diag.cpp#L17): `g_warnings_as_errors`, the precedent for a file-scope setting the driver sets once.
- [src/main.cpp](../src/main.cpp): `Options`, `parse_options`, `check_mode_options`, `run_program`; `--index` is the precedent for a check-only option.
- [src/sema/index.cpp:221](../src/sema/index.cpp#L221): `Indexer::blocks`.
- [src/parse/parser.cpp:50-72](../src/parse/parser.cpp#L50-L72): `parse_group_bodies`, which leaves a failed body null.
- [tests/project/test_vscode.sh](../tests/project/test_vscode.sh), [tests/project/test_check.sh](../tests/project/test_check.sh), [tests/project/test_index.sh](../tests/project/test_index.sh).

---

## Non-Goals

- **Unsaved C headers**: libclang could take unsaved files (`CXUnsavedFile`), but the header cache's key reads files on disk; a header edit is rare next to Cove edits.
- **Files only in the editor** (a new module or test file never saved): module search and test discovery would need the map too; saving once is enough.
- **A language server or a long-running cove**: measured checks take 30 to 80 ms for std and a 9,000-line project, and 0.3 s for 40,000 lines ([Addendum](#addendum-measurements)), so a process per pause is fast enough.
- **Incremental checks or a per-file index**: each check still covers the whole build.
- **Checking on close** of a file whose changes were discarded: a gap until its target's next check.
- **A setting for the delay or for checks while typing**: `cove.checkOnSave` turns all checks off.[^setting]

---

## Addendum: Measurements

Taken on 2026-11-29 in WSL2 with the existing release build `build/release/cove` (built 2026-11-28, before the `float<4>` syntax, so `std::types` and `std::types::vector` were left out), `COVE_HOME=lib`, one command at a time, each run several times; `/usr/bin/time` wall clock and peak memory. Projects in the scratchpad: `allstd` imports every std module but those two, `bench` and `test` (2,216 lines of std); `mid` and `big` are generated: 40 and 120 modules, each with a struct, an impl, locals, loops, `io::printf` and calls into the previous module.

| Project | Cove lines | `check --index`, warm cache | `check`, no index | Peak memory | Index size | `parseIndex` in node |
|---|---|---|---|---|---|---|
| allstd | 2,216 (std) | 0.03 s (cold cache 0.13 s) | 0.02 s | 61 MB | 0.6 MB | 9-18 ms |
| mid | 9,159 + std | 0.07-0.08 s | 0.06 s | 83 MB | 1.9 MB | 40-51 ms |
| big | 40,439 + std | 0.31 s | 0.23 s | 169 MB | 7.6 MB | 135-173 ms |

A check after a 300 ms pause in a mid-size project shows its results after about 0.42 s (300 + 80 + 40). The cold header cache (0.13 s) is paid only when headers or flags change. GTK 3 makes a 3.5 MB part of the index alone (the editor-completion gap), about 70 ms more to parse by the table's rate; not measured, as no GTK project was at hand.

---

## Notes

[^budget]: Estimated shares: `read_unsaved`, `canonical_path` and the lookup 22; the driver 10 (usage 1, field 1, option 2, rule 2, the read 2, plus braces); the `partial` line 4; `check.js` 27 (constant 1, timers and `checkDocument` 9, `onChange` 6, subscriptions and `stopAll` 2, texts and stdin 6, promise and `checkNow` 2, `parseDiagnostics` 1); `index.js` 6 (`linesOf` 1, `partial` 3, `update` 2). The precedents: editor-index added 290 code lines, editor-completion 120, plan 1 budgets 140 and 75.

[^stdin]: Stdin needs no temporary files, so nothing is left behind when a check is stopped, and Node's `child.stdin.end` writes it in one call. The byte count before the path lets a text hold any byte, newlines included, with no escaping, and the path last on its line may hold spaces, as the header cache's member lines put the file last for the same reason (plan 1). Rejected: a temporary directory mirroring the project (copies every file, and paths in diagnostics and the index would name the copies); one `--unsaved <path>=<tmpfile>` option per buffer (temporary files to clean up, and command lines that grow with the buffers); a language server keeping the program in memory, which the user ruled out and which the measurements do not call for.

[^precedent]: Precedent: `--index` and `--tests` are check-only options parsed in `parse_options`, guarded in `check_mode_options` and listed in `USAGE`; the extension already spawns one `cove check` per target and replaces a running one (`runCheck`). This plan adds no new mechanism to either side, only an input to the same command.

[^global]: Passing the map through `load_program`, `load_tests`, `ModuleLoader` and `read_module` would touch four signatures for one lookup; the module loader is the only reader. diag.cpp keeps the error count and `-Werror` the same way, as file-scope state the driver sets.

[^keep-index]: Checks while typing often see an unfinished statement inside a function body. `cove check` then goes past that body, which keeps no records and no block line, so taking that index would drop the colours, hover and completion of the whole function each time the user pauses mid-statement, and bring them back at the next pause: worse than today, where those lines keep their saved records. Keeping the whole earlier index is the cheapest correct answer: its records map to the buffer through `lineMapping`, as the saved index's do today, so the edited function keeps everything but its edited lines. Keeping only the broken file's earlier entry was rejected: other files' records would point into it with line numbers of the new text, which its old lines do not match.

[^delay]: 300 ms is a pause in typing rather than the gap between keys (typing at 40 words a minute puts about 300 ms between keystrokes, so most checks start at a word's end or a pause), and with the measured 70-80 ms check and 40 ms parse of a 9,000-line project the results appear within about half a second of the pause. A shorter delay would start checks that the next key's check stops; a longer one would make completion after a new declaration wait. The save keeps checking at once because it is an explicit request and because `test_vscode.sh` awaits a save's check synchronously.

[^check-now]: The refactorings of the series need an index of the exact current text, and the only part that knows how to start a check is `check.js`. Returning a promise from `runCheck` costs one line; waiting for `index.onDidChange` and comparing texts instead would put the waiting logic in each refactoring.

[^setting]: Checks while typing follow the user's decision that features work on unsaved buffers, and the measured times keep them cheap, so they get no setting of their own; `cove.checkOnSave` keeps its name, as renaming a setting would drop users' values, and its description says what it now covers. A delay setting or a separate switch can come when someone needs one.

---

## Implementation Notes

- **Budget.** By the Verification formula, `src/` grew by 45 code lines, the plan's 45; `editors/vscode/*.js` by 21 of its 40. Before the user's follow-up requests (2026-11-29) `src/` was at 47: the conventions spread the plan's one-line lookup in `load_source` over five lines, and the anonymous namespace that `g_unsaved` and `canonical_path` live in, as diag.cpp's statics do, added two. Joining the `read_unsaved` call into `run_program`'s existing `load` condition saved three, which paid for `MAX_UNSAVED_BYTES` (below).
- **The `--unsaved` test's error.** The plan's compiler cases expected `return g();` to report the unknown `g` at `source/extra.cove:3:12`. Cove reports no unknown function or variable: name resolution leaves a name it cannot bind to C, whose compiler reports it, and `cove check` compiles no C (`return zz;` passes the check too). The tests use a syntax error in the unsaved text instead, `return 1 +;`, reported at `source/extra.cove:3:15`, which shows equally that the buffer's text, not the file's, was checked; the extension's test does the same (`return éé +;`). docs/build.md's example keeps `g()`, as it shows only the stdin format, with its byte count corrected to 28.
- **A project for the typing test.** The test_vscode fixture's `proj` has an empty `cove.project`, which every check of it rejects, so the checks on change run in a new project, `typing`. Its old-cove case now has a 1 MB dirty buffer open, so that writing stdin to a cove that exits without reading it exercises the `EPIPE` handler, as Potential Challenges asks.
- **`parseIndex`'s local map.** `parseIndex` already had a local `texts` (each file's lines, read once); it is now `read`, so the new parameter can be `texts` as the plan's signature names it.
- **package.json's description** said "diagnostics on save"; it says "diagnostics as you type" now, beside the two setting descriptions the plan named. docs/tour.md's link line to the editors page says the same.
- **Manual checks not run.** The plan's manual VS Code checks need VS Code, which this headless run does not have; `test_vscode.sh` covers the same paths through its stub (a check after the pause with the buffer on stdin, the buffer's diagnostics, a kept index across a `partial` one), `test_check.sh` the stdin format, and a symbolic-link run of `cove check --unsaved` by hand matched the file through its canonical path.
- **Audit round 1, stdin format coverage.** Every test sent one file, so the boundary between a text and the next header, a header that is not a count and an empty path had no test. Invariant pinned, with no code change: `read_unsaved` reads a header right after the previous text's last byte, whether or not it ends in a newline, and anything but a count where a header starts, or a header without a path, is the format error. test_check.sh now sends two files, the first ending without a newline, and the two malformed headers; all passed against the reviewed code.
- **Timing.** With the debug build (no release build was made for this run), `cove check --index --unsaved </dev/null` took 0.10 s, as `cove check --index` did (0.10 to 0.15 s), on the test_index fixture.
- **Follow-up after the audit (the user's requests, 2026-11-29).** Four changes, each folded into its commit, then one follow-up review.
    - *Symbolic links.* The final round found that nothing tested the canonical-path match, so swapping `weakly_canonical` for `std::filesystem::absolute` would have passed. test_check.sh now sends the buffer as `../linked/source/extra.cove` through a link to the project and expects the same error; it passed against the code as it was.
    - *Bad counts.* `read_unsaved` allocated `std::string(size)` before reading, so a count of `-1` (read as the largest unsigned value) or `99999999999999` aborted with `length_error` or `bad_alloc`. Invariant restored: any malformed header gives the documented format error and status 1, and no count makes cove set aside more than `MAX_UNSAVED_BYTES` (64 MiB, thousands of times std's largest file) before the read. The text is allocated as `min(size, MAX_UNSAVED_BYTES)`, and the `ok` test rejects a larger count before `read`. Only `read_unsaved` reads the count, so nothing else depends on it. The tests (negative, huge and `SIZE_MAX` counts) failed with status 134 before the change and pass now. The limit is in docs/build.md and the editor-index gaps.
    - *The trim* changes no behaviour: `read_unsaved` still runs first and its failure still returns `EXIT_COMPILE_ERROR` before `load`.
    - *Wording.* `checkTarget`'s doc comment, ARCHITECTURE.md item 9 and docs/build.md's Checking paragraph no longer speak of saves only.
