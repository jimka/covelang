---
depends-on: [editor-import-completion]
---

# Editor Import List Reasons — Implementation Plan

## Overview

Two fixes, both about files and names the developer is not told about.

1. **An import list that gets no names says why.** Inside an import's `{ }`, `listItems` ([editors/vscode/completion.js:250](../editors/vscode/completion.js#L250)) now returns `[]` with no word of why in five cases: the extra check of the text without the list prints no index, that check cannot start, that check does not load the module, the workspace is not trusted, or no check of the file's build has finished. In each case the list now holds one item that inserts nothing. Its label says Cove cannot list the module's names, and its detail says why, for instance the extra check's first error as `main.cove:3: expected an expression, found ';'`. Only `editors/vscode/completion.js` changes, and `check.js` exports one constant.
2. **Test discovery finds an unsaved test file under a link.** `add_unsaved_files` ([src/project/test_runner.cpp:316](../src/project/test_runner.cpp#L316)) adds an unsaved file only by its path below the source root's canonical path. A link from `source/` to a directory outside it is followed for saved files, but an unsaved `*_test.cove` under that link is not found until it is saved. That contradicts [docs/build.md:265](../docs/build.md#L265), which says test discovery finds unsaved files. `find_test_files` now adds the unsaved files below every directory it entered, spelled by the path it walked, as `module_candidates` does for the `importable` lines.

Every path and line number below is as on `feature/editor-import-completion` at d3ba138d.

**Size budget (hard).** Counted by `## Verification`'s size formula; tests and documents are not counted.[^budget]

- `editors/vscode/`: at most **30 code lines** of net growth, about **45** with doc comments and blank lines; raised by the user (2026-12-03) to the **+38** the audit's fixes needed.
- `src/`: at most **8 code lines** of net growth, about **10** in all; raised by the user (2026-12-03) to what naming the error that stopped a check needs, measured at **+62** (test discovery's +5 among them), which the user accepted (2026-12-03, "It's fine.").

---

## Decisions Made by the User

- 2026-12-03: an import list that gets no names says why, instead of silently offering nothing. The user approved the recommendation "the check's first error as the only item or in the status bar".
- 2026-12-03 ("Fold it in"): this plan also fixes test discovery's unsaved file under a link, in the same shape as the `importable` walk's fix of `feature/editor-import-completion`, with a test that fails before the fix and its own `src/` budget line.
- Standing (CLAUDE.md, 2026-11-30): editor features are exact, or say plainly that they cannot tell.
- 2026-12-03 ("agreed", after the audit): the extension's net +38 code lines against the budget of 30 are accepted; the reason is the error that stopped the extra check exactly, which cove says, not its first error, with the `src/` budget raised to what that needs.
- 2026-12-03 ("It's fine."): the `src/` growth of net +62 code lines, +57 of them for naming the error that stopped a check and +5 for test discovery, against an estimate of about 10, is accepted.

The rest of this plan is plan choices.

---

## Architecture Decisions

### The reason is the list's only item

When `listItems` has no index that loaded the module, it returns one item made by a new `reasonItem`:

- **label** `Cove cannot list the names of '<path>'`, `<path>` the statement's module path as `listAt` gives it;
- **kind** `CompletionItemKind.Issue`;
- **detail** the reason (next decision);
- **range** the empty range at the cursor, so VS Code shows the item whatever was typed before the cursor;
- **insertText** `new vscode.SnippetString('')`, so choosing it inserts nothing.

The reason goes in the suggest widget, where the developer is looking when the list comes up empty.[^item-not-status] No other context changes. After `as` the list stays `[]`, since nothing can be offered there, and a list whose names are all listed already stays `[]` too. Both are exact answers, not failures.

The precedent is the status bar item of [editors/vscode/index.js:140](../editors/vscode/index.js#L140) `showIndexState`: a short statement as its text, the cause as its tooltip, the cause naming a file by its base name and line (`${path.basename(body.file)}:${body.line + 1}: …`). `reasonItem` follows that split: a short label, the cause as detail, the same `<base name>:<line>: <message>` form. The deviation is where it shows: in the list rather than the status bar.[^item-not-status]

### One reason per way the names can be missing

`listItems` decides in this order; the first case that holds gives the detail:

| # | Case | Detail |
|---|---|---|
| 1 | the answering index loaded the module | none: names, as today |
| 2 | the workspace is not trusted | `Cove runs no check until the workspace is trusted` |
| 3 | no answering index: in VS Code, after the file's own check could not start, which check.js reports in a warning | `no check of this file's build has finished yet` |
| 4 | the extra check could not start | the error's message, as `spawn /x/no-such-cove ENOENT` |
| 5 | the extra check printed no index | its first error, `<base name>:<line>: <message>`; with no located error, its first line of stderr; with none, `cove exited with status <n>` |
| 6 | the extra check printed an index that did not load the module | `no build loads <base name of the document>, so no check reads its imports` |

Examples, in the `lists` project of `tests/project/test_vscode.sh`:

| Document, `‸` the cursor | Detail |
|---|---|
| line 2 `import nothing { ‸ }` | `main.cove:2: cannot find module 'nothing' (looked for 'source/nothing.cove', …)` |
| line 2 `import shapes { ‸ }`, line 3 `int x = ;` | `main.cove:3: expected an expression, found ';'` |
| `source/loose.cove`, which no build loads, `import shapes { ‸ }` | `no build loads loose.cove, so no check reads its imports` |

Each detail is exact:

- **Case 5's first error stopped the index.** A check prints its index once name resolution finishes without an error, so every error a check without an index prints comes from a stage that stops it.[^first-error]
- **The line is the document's.** `withoutList` keeps every line's number (it replaces the statement's lines by the statement and empty lines), so the line number names the line in the document.
- **Case 6 means the document is not loaded.** When the extra check loads the document, its `import a::b;` loads the module, or the import fails and case 5 applies. So an index without the module is one that does not hold the document: a file no build loads.

### `withoutList` resolves to `{ index }` or `{ reason }`

[editors/vscode/completion.js:222](../editors/vscode/completion.js#L222) `withoutList` keeps its cache rule: a check that printed an index is kept per answering index, file and path, and a failed one is forgotten. Its promise now resolves to `{ index }` for a check that printed one. It resolves to `{ reason }` otherwise, the reason of case 4 or 5. `forget` takes the reason: `reason => (checks.delete(key), { reason })`.

Case 5's text comes from a new `stopReason(run)`. It finds the first error with check.js's `DIAGNOSTIC` pattern ([editors/vscode/check.js:16](../editors/vscode/check.js#L16)), which check.js now exports. `DIAGNOSTIC` is the pattern `parseDiagnostics` reads cove's stderr with. `parseDiagnostics` itself does not fit: it groups diagnostics by file, which loses which error came first.

### Test discovery adds unsaved files below each directory it entered

`find_test_files` ([src/project/test_runner.cpp:338](../src/project/test_runner.cpp#L338)) records each directory it enters as a pair: the path it walked, and the canonical path. It starts with `{root, inside}` and adds one pair each time `entered.insert(target)` succeeds. After the walk, `add_unsaved_files` runs once per pair. It adds each unsaved file below the pair's canonical directory, spelled from the pair's walked path.

The precedent is `module_candidates`' `add_unsaved` ([src/modules/module_graph.cpp:200](../src/modules/module_graph.cpp#L200)). It adds each unsaved file below each directory it enters, spelled from the path walked. One difference: `find_test_files` adds the files after the walk, not as it enters a directory.[^after-walk]

| Files (`source/ext -> ../outside`) | Found, before | Found, after |
|---|---|---|
| saved `outside/a_test.cove` | `source/ext/a_test.cove` | the same |
| unsaved `source/ext/fresh_test.cove` | none: its canonical path `outside/fresh_test.cove` is not below `source/` | `source/ext/fresh_test.cove` |
| unsaved `source/in/fresh_test.cove`, `in` a plain directory | `source/in/fresh_test.cove` | the same, once |
| unsaved `source/ext/a_test.cove` beside its saved file | `source/ext/a_test.cove` once | the same, once |

---

## Internal Structure

`listItems`, as it becomes (`position` is new: `complete` passes it):

```js
async function listItems(index, document, position, list) {
    if (list.renaming) {
        return [];
    }

    const file = document.uri.fsPath;
    const fileIn = i => i.importable.find(m => m.name === list.path)?.file;
    const loaded = i => (i?.modules.has(fileIn(i)) ? i : null); // an index whose check loaded the module's file
    const checked = loaded(index) ? { index } : !vscode.workspace.isTrusted ? { reason: UNTRUSTED_LIST }
        : !index ? { reason: NO_CHECK } : await withoutList(index, document, list);
    const source = loaded(checked.index);

    if (!source) {
        return [reasonItem(list.path, position,
            checked.reason ?? `no build loads ${path.basename(file)}, so no check reads its imports`)];
    }

    // … reached, offered, star and names as today, from `source` …
    return itemsFrom(source, names, '').map(i => Object.assign(i, { insertText: i.label }));
}
```

`i?.modules.has(fileIn(i))` with `i` undefined short-circuits the whole call, `fileIn` included, so `loaded(undefined)` is null.

`stopReason`:

```js
function stopReason(run) {
    const error = [...run.stderr.matchAll(DIAGNOSTIC)].find(m => m[4] === 'error');

    return error ? `${path.basename(error[1])}:${error[2]}: ${error[5]}`
        : run.stderr.split('\n')[0] || `cove exited with status ${run.status}`;
}
```

`find_test_files`, the changed lines only:

```cpp
std::vector<std::pair<fs::path, fs::path>> walked = {{root, inside}};  // each directory entered: as walked, canonical
// … in the directory branch:
} else if (!entered.insert(target).second) {
    error_general(…);

    return false;
} else {
    walked.emplace_back(entry->path(), target);
}
// … after the loop, in place of add_unsaved_files(root, inside, tests, all):
for (const auto &[spelled, held] : walked) {
    add_unsaved_files(spelled, held, tests, all);
}
```

---

## Ordered Implementation Steps

1. **Test discovery's test first.** In [tests/project/test_check.sh](../tests/project/test_check.sh), after the `fresh_test.cove` check (lines 115-117) and before `rm -r build/debug-test` (line 118), add:

    ```sh
    # An unsaved test file under a link to a directory outside the source root is found under the link's path, as a
    # saved one is.
    mkdir outside
    ln -s ../outside source/ext
    fails "source/ext/fresh_test.cove:3:16: error:" "$COVE" check --tests --unsaved \
        < <(printf '%s source/ext/fresh_test.cove\n' "$(wc -c <test.buffer)"; cat test.buffer)
    rm source/ext
    rmdir outside
    ```

    Run `bash tests/project/test_check.sh` through the guarded wrapper with the unchanged compiler. Expect a failure at that line: cove reports `no *_test.cove files in source/`, as checked at planning time.
2. **`add_unsaved_files`** ([src/project/test_runner.cpp:311-334](../src/project/test_runner.cpp#L311)): rename the parameters `root` and `inside` to `spelled` (`const fs::path &`) and `held`. Compute `relative` from `held` and `path` as `(spelled / relative).string()`. Keep the other checks: the dot-name test also rejects `..`, so files outside `held` are skipped. New doc comment: "Add each file `--unsaved` gave a text for below the directory whose canonical path is `held`, which the walk reached as `spelled`, spelled from there as the walk spells its files: a `.cove` file to `all`, a test file to `tests` too, none under a dot-name, each once."
3. **`find_test_files`** (line 338): add `walked` after `entered`, the `else` branch that records each entered directory, and the loop after the walk that replaces the single call at line 378, as `## Internal Structure` shows. Rebuild with `make`; step 1's test passes.
4. **check.js** ([editors/vscode/check.js:392](../editors/vscode/check.js#L392)): add `DIAGNOSTIC` to `module.exports`. Extend its doc comment (line 15) with "; completion.js reads the first error of a check that printed no index with it".
5. **completion.js** requires (lines 16-19): add `const path = require('path');`, and `DIAGNOSTIC` to the `./check` destructuring.
6. **completion.js constants**, after `IMPORT_LIST` (line 57):
    - `UNTRUSTED_LIST = 'Cove runs no check until the workspace is trusted'`, doc "Why an import list gets no names in a workspace not trusted, where no check runs (check.js).";
    - `NO_CHECK = "no check of this file's build has finished yet"`, doc "Why an import list gets no names before any check of the file's build has finished."
7. **`withoutList`** (line 222): `forget` becomes `reason => (checks.delete(key), { reason })`. The `.then` gives `{ index: parseIndex(…) }` when `run.stdout` is not empty, else `forget(stopReason(run))`, and `error => forget(error.message)` for a cove that cannot start. Update the doc comment's `@returns`: "a promise of `{ index }`, the parsed index, or of `{ reason }` when the check printed none (stopReason) or could not start (the error's message)".
8. **`stopReason`**, new, after `withoutList`, as `## Internal Structure` shows. Doc: "Why a check printed no index: its first error, as `<file>:<line>: <message>` with the file's base name, as index.js's status bar names a file; else its first line of stderr, else its status."
9. **`listItems`** (line 250): as `## Internal Structure` shows. Update its doc comment: "… none after `as`; when no index loaded the module, the one item reasonItem makes, with why: the workspace is not trusted, no check of the build has finished, the extra check could not start or printed no index (stopReason), or no build loads the document." Add `@param position - the cursor, where the reason's item starts.`
10. **`reasonItem`**, new, after `listItems`:

    ```js
    /**
     * The one item of an import list whose names Cove cannot tell: it says so, with `reason` as its detail, matches
     * whatever was typed, as its range starts at the cursor, and inserts nothing.
     *
     * @param modulePath - the statement's module path, as listAt gives it.
     */
    function reasonItem(modulePath, position, reason) {
        const result = new vscode.CompletionItem(`Cove cannot list the names of '${modulePath}'`,
            vscode.CompletionItemKind.Issue);
        result.detail = reason;
        result.range = new vscode.Range(position, position);
        result.insertText = new vscode.SnippetString('');

        return result;
    }
    ```

11. **`complete`** (line 96): `return listItems(answering(), document, position, list);`. In the file's header comment (line 6), after "the names that list can name", add ", or why Cove cannot tell them".
12. **Tests** in [tests/project/test_vscode.sh](../tests/project/test_vscode.sh), the import lists block (lines 2397-2490), per `## Expected Behaviour`. Write the new expectations first and see them fail against the unchanged extension. A helper `reasonOf = items => items.length === 1 && items[0].kind === 'Issue' ? items[0].detail : null` keeps each check one line.
13. **Documents**, per `## Documentation Impact`.
14. **Size** by `## Verification`'s formula.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/project/test_runner.cpp` |
| Modify | `editors/vscode/completion.js` |
| Modify | `editors/vscode/check.js` |
| Modify | `tests/project/test_check.sh` |
| Modify | `tests/project/test_vscode.sh` |
| Modify | `docs/editors.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/editor-completion.md` |
| Modify | `.agents/ssot/tests.md` |
| Modify | `.agents/ssot/README.md` |

---

## Expected Behaviour

**Import lists** (unit, `tests/project/test_vscode.sh`, the `lists` project and `listDoc` of lines 2397-2436). "Reason" is the detail of the one item, kind `Issue`; the reasons are those of `## Architecture Decisions`.

| # | Setup and document, `‸` the cursor | Expected |
|---|---|---|
| 1 | line 2 `import nothing { ‸ }` (now `[]`, line 2452) | reason starts with `main.cove:2: cannot find module 'nothing'` |
| 2 | as 1, the item itself | label `Cove cannot list the names of 'nothing'`; `insertText.value` `''`; `range.start` and `range.end` both the cursor (line 1, character 16) |
| 3 | `source/loose.cove`, `import shapes {  }`, cursor at character 16 (now `[]`, line 2457) | reason `no build loads loose.cove, so no check reads its imports` |
| 4 | after the new index, untrusted (now `[]`, line 2470) | reason `Cove runs no check until the workspace is trusted`; no spawn, as today |
| 5 | after that, `covePath` a file that does not exist (now `[]`, line 2474) | reason contains `ENOENT`; one spawn, as today |
| 6 | new, after 5 with `covePath` restored: line 2 `import shapes { ‸ }` and line 3 `int x = ;` (`listDoc(['import shapes { ‸ }', 'int x = ;'])`) | reason `main.cove:3: expected an expression, found ';'`; `spawned.length` is `listSpawns + 2` |
| 7 | new: as 6 again | the same reason; `listSpawns + 3`, since a check that printed no index is not kept. The unclosed-list case's count (line 2479) becomes `listSpawns + 4` |
| 8 | new: a document in a directory `nolists/` with a `cove.project` and `source/main.cove`, no index stored for it, line 1 `import shapes { ‸ }` | reason `no check of this file's build has finished yet`; no spawn (the block runs with no settler, `useSettle(null)` at line 425, so no check runs first) |
| 9 | `import shapes { area as ‸ }` (line 2442) | `[]`, unchanged |
| 10 | rows 23-32 of the earlier plan that give names | unchanged |

**Test discovery** (unit, `tests/project/test_check.sh`, step 1): with `source/ext -> ../outside` and the unsaved `source/ext/fresh_test.cove` holding `test.buffer`, `cove check --tests --unsaved` fails with `source/ext/fresh_test.cove:3:16: error:`. Before the fix it fails with `no *_test.cove files in source/`. The existing unsaved test-file check (line 116) keeps passing, as does every other `test_*.sh`, which run `find_test_files` through `cove test` and `cove check --tests`.

**Manual** (VS Code, a project using std): in a file that does not import `std::io`, with an error elsewhere such as `int x = ;` on a later line, Ctrl+Space in `import std::io { ‸ }` shows one item, `Cove cannot list the names of 'std::io'`, with `main.cove:<line>: expected an expression, found ';'` beside it. Enter inserts nothing and closes the list. Typing a letter closes the list, as the item no longer matches.

---

## Verification

- `make` builds, with clang-tidy as the gate. `make test` through the guarded wrapper (`guarded-test.sh`, the project's memory note) passes once, one heavy run at a time.
- Step 1's test fails before steps 2-3 and passes after them; step 12's new expectations fail before steps 4-11.
- `grep -n 'add_unsaved_files(' src/project/test_runner.cpp` shows the definition and one call, inside the loop over `walked`.
- Manual: the `## Expected Behaviour` manual case.
- Size: with `BASE` the commit the branch started from (d3ba138d), `git diff -U0 "$BASE"...HEAD -- src/ | grep -E '^[+-]' | grep -vE '^(\+\+\+|---)' | grep -vE '^[+-]\s*($|//|/\*|\*)'`: `+` lines minus `-` lines at most 8, all lines near 10. The same over `editors/vscode/*.js`: at most 30, near 45.

---

## Documentation Impact

- `docs/editors.md`, "Completion" (line 280): replace "In a file that no build loads, a list gets none, as the status bar's `Cove: not in any build` says." with "When Cove cannot tell a list's names, the list holds one item, `Cove cannot list the names of '<module>'`, with why beside it, and choosing it inserts nothing. The reason is the first error of that extra check, as `main.cove:3: expected an expression, found ';'` for an error elsewhere in your text, or `cannot find module` for a module that module search does not find; or that no build loads the file, that cove cannot start, that no check has finished yet, or that the workspace is not trusted."
- `docs/build.md`: none; line 265 already says test discovery finds unsaved files, which the fix makes true under links.
- `ARCHITECTURE.md`:
    - Item 8 (line 13): replace "then adds each file `--unsaved` gave a text for that the walk would have found, `add_unsaved_files`" with "then adds, below the source root and below each directory the walk entered, each file `--unsaved` gave a text for, spelled by the path the walk reached that directory by, so one under a followed link is found as a saved one is (`add_unsaved_files`)".
    - Item 9 (line 14), in `completion.js`'s description: after "of the text with the statement written without its list (`withoutList`, kept per answering index in `listChecks` while it printed an index) when that check loads it", add "; when no index loaded the module, one item that inserts nothing, `Cove cannot list the names of '<path>'`, with why as its detail (`reasonItem`): the extra check's first error (`stopReason`, by check.js's `DIAGNOSTIC`), that cove could not start, that no build loads the file, that no check of its build has finished, or that the workspace is not trusted".
- `.agents/ssot/editor-completion.md`:
    - Decisions (line 9): after "an import list that gets no names says why in a follow-up plan", add "(`plans/editor-import-list-reasons.md`; the user approved \"the check's first error as the only item or in the status bar\")".
    - Plan choices, the Lists sentence: add "; when no index loaded the module, the list's only item says why (`reasonItem`, label `Cove cannot list the names of '<path>'`, the reason as detail, an empty range at the cursor, inserting nothing): the extra check's first error as `<base name>:<line>: <message>`, cove not starting, no build loading the file, no check finished, or an untrusted workspace".
    - Known gaps: delete the line 23 gap ("An import list gets no names …"). Add: "An import list's reason item shows at Ctrl+Space and goes once a character is typed after it, as VS Code filters it out; the next Ctrl+Space shows it again."
- `.agents/ssot/tests.md`, Decisions (after line 13): "Unsaved test files under links (user decision, 2026-12-03, \"Fold it in\", `plans/editor-import-list-reasons.md`): test discovery finds an unsaved test file under a link from `source/` to a directory outside it, as it finds a saved one and as `docs/build.md` says, the way the `importable` walk adds unsaved files." Plan choices: "`find_test_files` adds the unsaved files below each directory it entered, after the walk, spelled by the path walked (`add_unsaved_files`)."
- `.agents/ssot/README.md` (line 64), the Editor completion line: append "; a list that gets none says why, in its only item".
- No spec, tour, rationale, from-c or README change: both are fixes of the editor and of test discovery, with no change to the language.

---

## Potential Challenges

- **An empty `insertText` string**: VS Code's API says a falsy `insertText` falls back to the label, so `''` could insert the label. `new vscode.SnippetString('')` is an object, so it inserts the empty snippet. The manual case confirms it.
- **Filtering**: VS Code filters items by the text between the item's range start and the cursor. Without the empty range at the cursor, a typed `op` would filter the reason out and the list would look empty again.
- **The `withoutList` result shape**: its one reader is `listItems`. The kept promise now holds `{ index }`, and `loaded(checked.index)` reads it the way `loaded(await withoutList(…))` read the bare index.
- **Spawn counts in the tests**: rows 6-7 add two spawns before the unclosed-list case, whose count at line 2479 moves from `listSpawns + 2` to `listSpawns + 4`.
- **Duplicates in `all`**: the unsaved files are added after the walk, so `add_unsaved_files`' existing `std::ranges::find(all, path)` check skips a file the walk found saved, and one that two entered directories both hold.[^after-walk]

---

## Critical Files

- [editors/vscode/completion.js](../editors/vscode/completion.js): `complete` (line 85), `withoutList` (line 222), `listItems` (line 250), `item` (line 459).
- [editors/vscode/index.js](../editors/vscode/index.js): `showIndexState` (line 140), the precedent for a short statement with its cause.
- [editors/vscode/check.js](../editors/vscode/check.js): `DIAGNOSTIC` (line 16), `checkWith` (line 317), `parseDiagnostics` (line 349).
- [editors/vscode/refactor.js](../editors/vscode/refactor.js): `UNTRUSTED` (line 26), the wording of the untrusted refusal.
- [src/project/test_runner.cpp](../src/project/test_runner.cpp): `add_unsaved_files` (line 316), `find_test_files` (line 338).
- [src/modules/module_graph.cpp](../src/modules/module_graph.cpp): `module_candidates` and its `add_unsaved` (lines 194-235), the precedent for unsaved files below each directory entered.
- [tests/project/test_vscode.sh](../tests/project/test_vscode.sh): the import lists block (lines 2397-2490).
- [tests/project/test_check.sh](../tests/project/test_check.sh): the unsaved module and test file checks (lines 101-118).
- `plans/implemented/editor-import-completion.md` on `feature/editor-import-completion`: its Implementation Notes.

---

## Non-Goals

- **A reason for an empty path list**: after `import `, an index with no `importable` lines is one of a check that stopped before printing any, since every printed index lists at least the loaded modules. The status bar's `Cove: incomplete index` already says so, with its cause.
- **Every error of the extra check**: the first one stopped the check and is enough to act on. The regular check's diagnostics show the rest.
- **The status bar**: rejected as the place for the reason.[^item-not-status]

---

## Notes

[^budget]: Estimated net code lines. `editors/vscode/`: `listItems` about +9 (the `renaming` return, `file`, `checked`, the reason branch), `reasonItem` 7, `stopReason` 5, `withoutList` about +1, the two constants 2, the requires and the export about 2: about 26. `src/`: `walked` 1, the `else` branch 2, the loop 2 in place of 1 call, `add_unsaved_files` 0: about 5.

[^item-not-status]: The status bar was the other option the user approved. The extension's two status bar items show the active file's index state and the paused unused imports. A reason for one Ctrl+Space would need a third item, shown on a failed request and hidden on the next request, edit or editor change: more state, and a message far from the cursor. The suggest widget otherwise says "No suggestions", where the developer is looking. An item that inserts nothing has no precedent in the extension: the precedent is for the wording only.

[^first-error]: The stages run in order: the import pre-pass, the two parser passes, declaration collection, name resolution. The index is printed once name resolution finishes without an error, and the type checker runs after that. So a check that printed no index stopped at or before name resolution, and every error it printed comes from one of those stages, each of which stops the check before the index. The first error is one that stopped the index; a warning is skipped, as it stops nothing.

[^after-walk]: Adding a directory's unsaved files as the walk enters it, as `module_candidates` does, would let a dirty buffer of a saved file be added before the walk reaches the saved file, which the walk would then add again; `module_candidates` collects into a set and has no such case. Adding them after the walk keeps `add_unsaved_files`' existing check against `all`, so neither the walk's loop nor the final sort changes.

---

## Implementation Notes

- **Base.** The branch starts at `feature/editor-import-completion` bb338f7a, whose tree is the plan's d3ba138d without the plan file, so the paths and lines held; sizes are measured against bb338f7a.
- **Expected Behaviour row 2.** The plan put the cursor of `import nothing { ‸ }` at character 16; it is at 17. The test compares the item's range with the cursor `listDoc` gives, which is the contract (an empty range at the cursor), rather than with a literal.
- **`withoutList`'s `.then`.** The plan's one-expression `.then(…, error => forget(error.message))` does not fit 120 columns; the reader of a finished check is the named `read`, and the texts the named `texts`, with the same behaviour.
- **Header comment.** Adding ", or why Cove cannot tell them" to `completion.js`'s header comment rewrapped its lines.
- **Size.** Against 2e624437: `src/` +81 -19 code lines (net +62, test discovery's +5 and the stop note's +57), +139 -22 in all (net +117); `editors/vscode/*.js` +49 -11 code lines (net +38), +110 -28 in all (net +82). Before the audit the extension was net +27; the round-1 fix (B1) adds `listCheck`'s loop over the builds, which the plan's single-build case table left out, and its doc comment; `reasonItem` was shortened to `Object.assign` to offset part of it. The user accepted both sizes (2026-12-03).
- **Audit round 1, B1 and B2 (reasons from facts).** Rule restored: each reason names a fact the extension has established, never the branch it reached. Untrusted comes from `isTrusted`; `cove.checkOnSave` off from the setting, the condition check.js's `allowed` reads, under which `docs/editors.md` says no check runs (the reason `CHECKS_OFF` replaces the plan's `NO_CHECK`, whose "yet" was false with the setting off, and whose other case, a cove that cannot start, the extra check now reports itself, as it runs with no index too); a stop or start error from that check's own run; "no build loads" only when every build of the file (`targetsOf`) printed an index without the document, the status bar's `unbuilt` rule. Readers: `listItems` only; `withoutList` now takes the build and keeps its check per that build's index (a fresh key while the build has none, so nothing is kept), and its one caller is the new `listCheck`, which tries the file's builds in `targetsOf`'s order, its own first, until one's index holds the document, else gives the first stop reason, else that no build loads it. The tests now cover `cove.checkOnSave` off, a file with no index stored, and a file only the test build loads while only the program's index is stored, which failed before the fix; the spawn counts follow from two builds in `lists`.
- **Audit round 2, N1 (the module's file by the index's module lines).** Rule restored: an index loaded the list's module exactly when its `module` lines name the module, as `ARCHITECTURE.md` already describes the list ("when its `module` lines name the module's file"); `fileIn` read the file from the `importable` lines only, which leave out source-root test files, so a loaded test helper module (spec 7.8) was never found and, after round 1, got the reason item with no detail. `fileIn` now reads the `module` lines first and the `importable` lines for a module the index did not load. Readers: `loaded` and `reachedNames`' file argument in `listItems`, nothing else. A `{ index }` from `listCheck` that holds the document but not the module now gets the detail `the check of <file> does not load '<path>'`, which states what that check showed. An import in a skipped `#if` region does not build that state, as the import pre-pass still reads it and loads its module, but a list inside a block comment does, which `listAt` reads as text and the lexer skips; audit round 3 (N3) found that, and a test now checks it, with the reason named in `listItems`' doc comment, `ARCHITECTURE.md`, `docs/editors.md` and `.agents/ssot/editor-completion.md`. That change, a test and documents with no code, came after the audit's third and last round and was reviewed by the implementer only. Tests added: the test helper module's names, and the state round 1's B1b named, the file's own build leaving the file out while the other build's extra check stops at an error in its test file, which the round-2 code already handled.
- **Audit round 1, B3 (decided by the user, 2026-12-03).** The plan's footnote [^first-error] says every error of a check without an index stopped it; a `__` name's error, an unknown attribute, a misplaced mark, a `u8` literal and, under `cove check`, a body's syntax error are printed without stopping the index, so the first error could be one of those. The user chose to have cove say which error stopped it. Stages stop by different rules: the parse stages on a thrown `fatal`; the import pre-pass (`run_loaded`, `error_count() > errors_before`), collection and name resolution on any counted error; the `#if` probe on its own errors, misplaced includes and libclang's reading on theirs; module binding and the "Cove read" error at an explicit flag. Rule made available, at each of those decisions: the diagnostics module keeps every counted error in order, and the stopping error is the first, in the order they were counted, of those `fatal`, `error_general` or the new `error_stopping` reports and those `stop_since(errors_before)` takes where a stage that stops at any error decides so (its follow-up review found a later fatal error winning over the stage's earlier one, so the kept error's place in that order, `g_stopping_at`, lets `stop_since` take the earlier); it is forgotten after the bodies, which `cove check` goes on past, and errors that stop nothing are never kept. `run_program` ends the stderr of a `cove check --index` that printed none (`Program::indexed`) with `cove: note: no index: <path>:<line>:<col>: <message>`, or that Cove cannot tell when nothing was kept, and `stopReason` reads that line (`STOPPED`) in place of the first located error, so check.js no longer exports `DIAGNOSTIC`. Readers of the kept error: that note only. A first version kept errors while a window flag was on around the stages thought to stop at any error; the short audit of the change found the import pre-pass stopping at any error, which the flag did not cover (import-section errors gave "cannot tell"), and the `#if` probe's `u8` literal errors, which stop nothing, kept; deciding the kept error where each stage decides to stop removes that drift. Tests: `test_index.sh` checks the note after a `__` name, an unknown attribute and a mark before a file-scope syntax error, after a `__` name before a redefinition, for the pre-pass's first error (a `__` name in an import section, an import list's error alone, a module that cannot be found before a fatal error in a module read after it), after a `u8` literal, after a body's syntax error before a name resolution error, and its absence when an index is printed; `test_vscode.sh` checks the reason after a `__` name, which failed before the change. The ssot gap is removed. `cove.project`'s own errors come before the check and end with no note, which `docs/build.md` says. The `src/` growth for this part is well past the earlier estimate of about 10 lines, as the stop rules differ by stage and the diagnostics module had no notion of a stopping error.
- **Rebase onto 2e624437.** `feature/editor-import-completion` now writes source-root test files in `importable` lines with a fourth field, so `fileIn` reads the module's file from them again, as the plan had it; round 2's lookup through the `module` lines, which a test helper module needed then, is reverted (net −2 lines), and the fixtures test keeps passing.
- **Manual step.** The plan's manual VS Code case (Enter inserting nothing with `SnippetString('')`, filtering) was not run: this environment has no VS Code. The unit tests check the item's label, detail, empty range at the cursor and empty snippet.
