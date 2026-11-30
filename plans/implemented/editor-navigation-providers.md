---
depends-on: [editor-index-gaps]
---

# Editor Navigation Providers — Implementation Plan

## Overview

The VS Code extension answers go to definition, hover, Find All References, the outline and semantic colours from the index that `cove check --index` prints ([src/sema/index.cpp](../src/sema/index.cpp), read by [editors/vscode/index.js](../editors/vscode/index.js)). This plan adds five more providers from the same indexes: **document highlights**, **Go to Implementation**, **Go to Type Definition**, **workspace symbols** (Ctrl+T) and **call hierarchy** (incoming and outgoing calls). They live in a new `editors/vscode/navigation.js`, registered from `extension.js` beside completion. It is plan 3 of the editor series and builds on plan 1, [editor-index-gaps](editor-index-gaps.md), as if it were implemented: its `implements` lines, `related(target)` and `placeKey` in `index.js`, references over every index the extension holds, and `self` targeting its own method's `(`.

The compiler gains two sorted line kinds in `index.cpp`, nothing else: an `impl` line per impl block (where its head is, and its trait), for Go to Implementation on a trait or a struct, and a `tag` line per struct, union or enum type the index names (its spelling and where it is declared), for Go to Type Definition. Call hierarchy needs no compiler change: the existing `block` lines give each use's enclosing function. Type hierarchy is left out.

**Size budget (hard).** `src/`: at most **20 code lines** of net growth (no blank lines or comments), about 30 in all. `editors/vscode/`: at most **150 code lines**, about 220 in all with the doc comments and blank lines the conventions add. Tests and documents are not counted. The estimate is 12 and 138.[^budget]

---

## Decisions Made by the User

1. Editor features come from `cove check --index`, with no language server; one VS Code extension with no dependencies (no npm) (2026-11-26, `.agents/ssot/editor-index.md`, `editor-support.md`).
2. The series covers the navigation gaps, document highlights, go to implementation, workspace symbols, call hierarchy, rename, extract function or variable, change signature, remove unused imports and rename or move a module (2026-11-29).
3. Editor features should work on unsaved buffers too, where possible; plan `editor-unsaved-buffers` does that work (2026-11-29). This plan reads only what the index holds, so it follows whatever that plan makes the index describe ([Unsaved buffers](#unsaved-buffers)).
4. Refactorings are refused on symbols declared outside the local project and edit only project files; navigation keeps working on library symbols (2026-11-29). Every provider here is navigation, so each works on std and C names too.

Every other choice below is this plan's and may be changed. The brief proposed the provider list and asked whether `block` lines already give a use's enclosing function; they do, so the brief's possible compiler change for call hierarchy is not needed. Go to Type Definition was offered "only if cheap"; it costs about 15 lines and is included. Type hierarchy is not.

---

## Architecture Decisions

### A new `navigation.js` reads the indexes that `index.js` holds

The five providers go in `editors/vscode/navigation.js`, which exports `registerNavigation(context)`, called from `activate` in [extension.js:19-23](../editors/vscode/extension.js#L19-L23). The file imports what it reads from `index.js` (`indexes`, `OUTLINE`, `recordAt`, `locationOf`, `related`, `placeKey`, `recordsOf`) and the type helpers from `completion.js` (`unqualified`, `elementType`, `returnType`). The precedent is [completion.js](../editors/vscode/completion.js): a feature in its own file with its own `register…`, reading `entryOf` and the readers of `index.js` ([completion.js:13-15](../editors/vscode/completion.js#L13-L15), [completion.js:58-62](../editors/vscode/completion.js#L58-L62)).[^precedent]

### Every provider starts from the record at the cursor and its target

Each provider except workspace symbols takes `recordAt(document, position)`, the record of the index under the cursor, and works from its `target`, as definition and references already do. Groups come from plan 1's `related(target)`: a trait function and the impl functions that define it, linked by `implements` lines. A place is compared through `placeKey`, which plan 1 defines as `file\nline\ncharacter` in VS Code's units.

### Document highlights: the group's records in this file, writes for declarations

Highlights are the records of the cursor's file, in the index `recordAt` found, whose target is in `related(target)`. A `top` or `decl` record is a `Write` highlight; a `use` record is a `Read` highlight. An assignment is a use, so it shows as a read.[^writes]

When the cursor has no record, or its record has no target, the provider returns the textual occurrences of the identifier under the cursor in the document, as `Text` highlights. VS Code stops its own word highlighting in a language once a highlight provider is registered, so without this a keyword, an unresolved name or a line edited since the last check would lose the highlights it has today.[^fallback]

| Cursor on (fixture of [Expected Behaviour](#expected-behaviour)) | Highlights |
|---|---|
| `p` in `Point p = …` (main 8:11) | 8:11 Write, 10:22 Read |
| `self` in `sum` (geo 16:16) | 16:16 Read, 16:25 Read (plan 1 gives `self` its method's `(` as target, so no other method's `self` matches) |
| `area` in `impl Area for Point` (geo 21:9) | 11:9 Write, 21:9 Write, 27:9 Write, 33:22 Read (the trait group, as references give it) |
| `return` (main 4:5) | 4:5 Text, 14:5 Text (no record: textual) |

### Go to Implementation: impl heads, then impl functions, else the definition

The provider answers, in this order, for the cursor's target:

1. **A trait, or a struct, union or enum with impls:** the head of each impl block whose trait is the target, or whose head names the target. The heads come from the new `impl` lines.
2. **A trait function with impl functions:** the impl functions of `related(target)`.
3. **Anything else**, an impl function or a call of one included: the target itself, as go to definition gives it.

| Cursor on | Implementations |
|---|---|
| `Area` (geo 10:7, or its use at 20:6) | geo 20:15 (`Point` in `impl Area for Point`), geo 26:15 (`Square`) |
| `Point` (geo 1:8, or main 8:5) | geo 14:6 (`impl Point`), geo 20:15 (`impl Area for Point`) |
| `area` in `trait Area` (geo 11:9), or the bound call `shape.area()` (geo 33:22) | geo 21:9, geo 27:9 |
| the call `p.area()` (main 4:24), which targets Point's `area` | geo 21:9 only (rule 3) |
| `sum` (main 4:14) | geo 15:9 |

Rule 3 keeps a call on a known type at the one function it calls; `related` would also list every other type's impl of the trait.[^impl-rule]

### `impl` lines: where each impl's head is, and its trait

`Indexer::declarations` ([src/sema/index.cpp:299-303](../src/sema/index.cpp#L299-L303)) writes, for each `ImplDecl`, a sorted line of seven fields: `impl`, the head's place, and the trait's place, empty with `0` and `0` for an inherent impl. The head's place is its last name segment (`Point`, `Pair` in `Pair<T>`, `box` in `impl struct box`); an impl on a type written as a type name (`impl int`, `impl char *`) has no name segment, and takes the place of its `impl` keyword.

```text
impl|source/geo.cove|14|6||0|0
impl|source/geo.cove|20|15|source/geo.cove|10|7
impl|source/shapes.cove|27|1||0|0
```

The extension finds which type an impl is on from the record at the head's place, whose target plan 1 fills for Cove structs, C structs and instances alike. Seven fields avoid ten and eleven, which readers take as names.[^impl-line]

### `tag` lines: a type's spelling to its declaration

`Indexer::type_members` ([src/sema/index.cpp:348-373](../src/sema/index.cpp#L348-L373)), which runs once per type key that `members()` walks, also writes a sorted line of five fields for a key that is a struct, union or enum with a known place: `tag`, the key, and the tag's place. The place is `declared_at(*tag->sym)` for a Cove tag (the generic's place for an instance, since an instance's `sym` is its generic), else plan 1's `TagInfo::c_place` for a C tag.

```text
tag|struct Point|source/geo.cove|1|8
tag|struct Pair<int>|source/shapes.cove|16|8
tag|struct box|source/box.h|1|8
```

### Go to Type Definition follows the detail's spelling to a `tag` line

For the cursor's record, the provider takes its `detail` (a value's type), or the result type when the detail is a function type (`returnType`), and walks it with completion's helpers: `unqualified`, then `elementType` (a pointer's pointee or an array's element) until a spelling has a `tag` line in the record's index. The answer is that line's place; none is found for a typedef of a built-in type, a type parameter or a built-in type.

| Cursor on | Detail | Type definition |
|---|---|---|
| `p` in `p.sum()` (main 4:12) | `const struct Point *` | geo 1:8 (through the pointee `struct Point`) |
| `s` (main 10:42) | `struct Square` | geo 6:8 |
| `all` (main 12:5) | `int` | none |
| `shape` (geo 33:16) | `const T *` | none |

### Workspace symbols: every `top` record and trait function of every index, each file once

Ctrl+T lists, from every index the extension holds, each `top` record that the outline shows (`OUTLINE` kinds) and each `decl` record of kind `method`, which is a trait's function. A file several indexes hold (both builds of a project, a std module several projects import) is listed from the first index that holds it. The impl of an impl function (the record's `container`) is the symbol's container name. A symbol matches when the query's characters appear in its name in order, ignoring case, as VS Code's API asks; VS Code then ranks the matches itself.

Library modules held by an index are listed too: std's symbols appear beside the project's, with their absolute paths, since navigation works on library symbols (user decision 4). Typing `push` in a project that imports `std::vec` lists `push` of `Vec` and of `SmallVec` beside the project's own `push`, if it has one. C declarations are not listed, as the index has no `top` records for them.[^workspace]

### Call hierarchy from use records and `block` lines

- **Prepare:** the record at the cursor, when its kind is `function` or `method` and it has a target, gives the item: its name as written, its kind, its detail (the function's type), and the target's place. The item keeps the target in a property `target`, which VS Code hands back with the same object to the two calls below.[^item-target]
- **Incoming calls:** every `use` record of kind `function` or `method`, in every index (`recordsOf`, each mapped place once), whose target is the item's target or the item's trait function; for a trait function, any function of its group. Each use's caller is the function whose `block` line holds it (kind `function`, `method` or `impl`); the caller's item comes from the `top` record at that block's start, the function's name in its definition. A use outside every function, such as in an import list or a global's initializer, has no caller and is left out.
- **Outgoing calls:** the item's definition is the `top` record, in any index, whose target is the item's target and at whose place a function `block` line starts. Every `use` record of kind `function` or `method` inside that block is a call; the callee's item is built from that use record. A function with no body in any index (a C function, a prototype only) has no outgoing calls.

Calls are grouped by caller or callee, with the ranges of each call.

| Item | Incoming | Outgoing |
|---|---|---|
| `area` of `impl Area for Point` (geo 21:9) | `total` [main 4:24], `twice` [geo 33:22] | none |
| `area` of `trait Area` (geo 11:9) | `total` [main 4:24], `twice` [geo 33:22] | none (no body) |
| `twice` (geo 32:5) | `main` [main 10:27] (the import list's `twice` at main 1:29 has no caller) | `area` of the trait [geo 33:22] |
| `main` (main 7:5) | none | `total` [main 10:15], `twice` [main 10:27] |
| `total` (main 3:5) | `main` [main 10:15] | `sum` [main 4:14], `area` [main 4:24] |

The incoming calls of an impl function include the bound calls of its trait's function, which may call it; the calls of the trait's other impls are not included.[^incoming]

### `recordsOf` is shared by references and incoming calls

Plan 1's references loop over every index, keep the records whose target is in a group, and count each place in the file as it is now once. That loop moves into an exported `recordsOf(keys)` in `index.js`, which returns `{ index, file, record, location }` for each such record; `references` filters its result by role and maps it to locations, and incoming calls filter it by kind.

### Type hierarchy is left out

VS Code's type hierarchy would show the traits a struct implements and the types that implement a trait. Go to Implementation on a trait or a struct already lists those impls, and `impl` lines hold what a type hierarchy needs, so it can be added later for about 25 lines.

---

## Public API

The command line is unchanged. The index format (docs/build.md, The editor index) gains two sorted line kinds:

- `impl`, seven fields: `impl`, the file, line and column of the impl's head (its last name segment, else its `impl` keyword), and the file, line and column of its trait's declaration, an empty file and `0` and `0` for an inherent impl;
- `tag`, five fields: `tag`, a type as a `member` line spells it, and the file, line and column of the struct, union or enum it names (a generic's for an instance, the header's for a C tag), written for each type the `member` lines are keyed by (whether or not it has members) that is such a tag with a known place.

Both sort with the `binding`, `export`, `implements`, `import`, `member` and `test` lines (`impl` before `implements`, `tag` after `member`).

Internal C++ addition (`src/sema/index.cpp`, class `Indexer`):

```cpp
/** Keep a `tag` line for `key` when `tag` is a struct, union or enum whose declaration has a place. */
void tag_line(const TagInfo *tag, const std::string &key);
```

Extension (`editors/vscode/`):

```js
// navigation.js, exported
function registerNavigation(context)   // registers the five providers below

// index.js, newly exported
indexes, OUTLINE                       // the Map of every held index, the outline's kinds (exist today, not exported)
recordAt(document, position)           // exists today, not exported
locationOf(index, file, line, start, end = start)   // exists today, not exported
related(target), placeKey(target)      // plan 1's, exported if plan 1 did not
recordsOf(keys)                        // [{ index, file, record, location }]: every record whose placeKey(target) is in
                                       // the Set `keys`, each place in the file as it is now once
// parseIndex's result gains:
//   impls: [{ file, line, character, trait }], trait a placeKey or null, places in UTF-16 units from 0
//   tags:  Map from a type's spelling to { file, line, character }

// completion.js, newly exported
unqualified(type), elementType(type), returnType(type)   // exist today
```

---

## Internal Structure

**The two line kinds** (`index.cpp`):

```cpp
// declarations(), in the ImplDecl loop (line 299), after the two path() calls:
const Loc &head = impl.target.segments.empty() ? impl.loc : impl.target.segments.back().loc;
const Loc trait = impl.trait.sym != nullptr ? declared_at(*impl.trait.sym) : Loc{};
_sorted.insert("impl\t" + target_of(head) + '\t' + target_of(trait) + '\n');

// type_members() (line 348) calls tag_line(tag, key) after computing `tag`:
void tag_line(const TagInfo *tag, const std::string &key) {
    Loc at = tag != nullptr && tag->sym != nullptr ? declared_at(*tag->sym) : Loc{};
    std::string to = at.file != nullptr                           ? target_of(at)
                     : tag != nullptr && !tag->c_place.file.empty() ? target_of(tag->c_place)
                                                                    : "";
    if (!to.empty()) {
        _sorted.insert("tag\t" + key + '\t' + to + '\n');
    }
}
```

`target_of(const CPlace &)` is plan 1's helper.

**Reading them** (`parseIndex`, beside the other line kinds, with the constants `IMPL_FIELDS = 7` and `TAG_FIELDS = 5`):

```js
} else if (f.length === IMPL_FIELDS && f[0] === 'impl') {
    const [file, line] = [fileOf(f[1]), f[2] - 1];
    const trait = f[4] && { file: fileOf(f[4]), line: f[5] - 1 };
    trait && (trait.character = columnOf(trait.file, trait.line, f[6] - 1));
    impls.push({ file, line, character: columnOf(file, line, f[3] - 1), trait: trait ? placeKey(trait) : null });
} else if (f.length === TAG_FIELDS && f[0] === 'tag') {
    const file = fileOf(f[2]);
    tags.set(f[1], { file, line: f[3] - 1, character: columnOf(file, f[3] - 1, f[4] - 1) });
}
```

`columnOf` reads a C header's lines for a C tag, as it already does for targets in headers.

**Go to Implementation** (`navigation.js`):

```js
function implementation(document, position) {
    const target = recordAt(document, position)?.record.target;
    if (!target) return null;
    const key = placeKey(target);
    const headTarget = (index, impl) => index.get(impl.file)?.records
        .find(r => r.line === impl.line && r.start === impl.character)?.target;
    const heads = [...indexes.values()].flatMap(index => index.impls
        .filter(impl => impl.trait === key || (headTarget(index, impl) && placeKey(headTarget(index, impl)) === key))
        .map(impl => placeKey(impl)));
    const group = [...related(target)];   // plan 1: the trait function first
    const keys = heads.length ? heads : group.length > 1 && group[0] === key ? group.slice(1) : [key];
    return [...new Set(keys)].map(k => locationAt(k));
}
```

`locationAt(key, length = 0)` splits a key and calls `locationOf` with an index that holds the file (`[...indexes.values()].find(i => i.has(file)) ?? new Map()`). The `Set` drops a head both builds' indexes hold.

**Callers and bodies** (`navigation.js`): a block holds a place when the place is at or after its start and at or before its end; the blocks of `FUNCTION_BLOCKS = new Set(['function', 'method', 'impl'])` are function definitions.

```js
// the top record of the function whose block holds record r of `file`, or undefined
const callerOf = (index, file, r) => {
    const block = (index.blocks.get(file) ?? []).find(b => FUNCTION_BLOCKS.has(b.kind) && holds(b, r));
    return block && index.get(file).records.find(t => t.role === 'top' && t.line === block.line && t.start === block.start);
};
// { index, file, block } of the definition of the function at `key`, or undefined
const bodyOf = key => { for each index, each [file, entry]: the first top record t with t.target and placeKey(t.target) === key
    and a FUNCTION_BLOCKS block of index.blocks.get(file) starting at (t.line, t.start) gives { index, file, block } };
```

**The callees of an incoming request**: `const group = [...related(item.target)]; const key = placeKey(item.target); const keys = new Set(group[0] === key ? group : [key, group[0]]);` (`group[0]` is the trait function, or the target itself when it has no group).

**The textual highlight fallback**: the identifier around the cursor is `/\w*$/` of the line before the cursor joined to `/^\w*/` of the line after it; when it matches `/^[A-Za-z_]\w*$/`, every match of `\bword\b` in `document.getText().split('\n')` is a `Text` highlight.

---

## Ordered Implementation Steps

Plan 1, `editor-index-gaps`, is implemented first. Do not run `make test` except through the memory-guarded wrapper, and never two heavy runs at once (see [Verification](#verification)). Bracketed numbers are each step's estimated share of the budget, in code lines.

1. **`impl` and `tag` lines** (`src/sema/index.cpp`) [12].
    - `declarations()`, ImplDecl loop (line 299): write the `impl` line after `path(impl.trait, nullptr, true)`, as [Internal Structure](#internal-structure) shows.
    - Add `tag_line` with the doc comment of [Public API](#public-api) after `type_members`; call it in `type_members` right after `tag` is computed (line 349).
    - Update the doc comment of `members()` (line 70) and of `_sorted` (line 536) to name the `impl` and `tag` lines with the others.
    - Check: `grep -n '"impl\\t"\|"tag\\t"' src/sema/index.cpp` shows both. Do not build here: the build and the tests run in step 9.
2. **index.js** [16].
    - Constants `IMPL_FIELDS = 7` and `TAG_FIELDS = 5`, each with a doc comment naming the fields, beside `BINDING_FIELDS` (line 44).
    - `parseIndex` (line 232): `impls` (an array) and `tags` (a Map) beside `members`, read as [Internal Structure](#internal-structure) shows, added to the `Object.assign` (line 287), and named in the doc comment's list of properties.
    - Extract `recordsOf(keys)` from plan 1's `references` loop and rewrite `references` on it, as decided.
    - Export `indexes`, `OUTLINE`, `recordAt`, `locationOf`, `related`, `placeKey` and `recordsOf` in `module.exports` (line 368).
    - Check: `node --check editors/vscode/index.js`.
3. **completion.js** [0]: add `unqualified`, `elementType` and `returnType` to `module.exports` (line 349).
4. **navigation.js** (new, license header, a file comment like completion.js's) [118].
    - `registerNavigation(context)`: with the selector `{ language: 'cove', scheme: 'file' }`, push `registerDocumentHighlightProvider`, `registerImplementationProvider`, `registerTypeDefinitionProvider`, `registerCallHierarchyProvider` (prepare, incoming, outgoing) and `registerWorkspaceSymbolProvider` (no selector) into `context.subscriptions`.
    - `highlights(document, position)`: as decided, with `vscode.DocumentHighlightKind.Write` for `top` and `decl`, `Read` for `use`, ranges through `found.mapping.toCurrent`, records on edited lines (`-1`) dropped; the textual fallback otherwise.
    - `implementation` and `locationAt` as in [Internal Structure](#internal-structure).
    - `typeDefinition(document, position)`: `found = recordAt(…)`; walk from `returnType(detail) ?? detail` with `unqualified`, then `elementType`, until `found.index.tags` has the spelling; return `locationOf` of that place, else null.
    - `workspaceSymbols(query)`: as decided; `vscode.SymbolInformation(name, vscode.SymbolKind[OUTLINE[kind]], container, location)`, with `'Method'` for a trait function's `decl` record. Name and location come from the entry's lines and `locationOf(index, file, r.line, r.start, r.end)`.
    - Call hierarchy: `itemOf(lines, record)` builds `new vscode.CallHierarchyItem(kind, name, record.detail, uri, range, range)` with `kind` `SymbolKind.Method` for `method`, else `Function`, the range from `locationAt(placeKey(record.target), name.length)`, and sets `item.target = record.target`. `prepare`, `incoming` and `outgoing` as decided, grouping by `placeKey` in a Map into `new vscode.CallHierarchyIncomingCall(item, ranges)` and `new vscode.CallHierarchyOutgoingCall(item, ranges)`.
    - Check: `node --check editors/vscode/navigation.js`.
5. **extension.js** [2]: require `registerNavigation` from `./navigation` and call it in `activate` after `registerCompletion(context)`; add navigation to the file comment if it lists features.
6. **Index tests** (`tests/project/test_index.sh`).
    - First expected index (line 55): add `impl|source/geo.cove|11|6||0|0` and `impl|source/geo.cove|17|15|source/geo.cove|7|7` after the last `export|` line and before plan 1's `implements|` line, and `tag|struct Point|source/geo.cove|2|8` after `member|struct Point|y|…`, before the `scope|` lines.
    - Member and scope part (loop at line 214): add `'tag|struct Circle|source/shapes.cove|11|8'`, `'tag|struct Pair<int>|source/shapes.cove|16|8'`, `'impl|source/shapes.cove|21|9||0|0'` (the generic impl), `'impl|source/shapes.cove|27|1||0|0'` (`impl char *`, its `impl` keyword) and `'impl|source/hidden.cove|3|6||0|0'`.
    - Plan 1's gap fixture: add `tag|struct box|source/box.h|1|8` to its checked lines, in both the first run and the run from the header cache.
7. **Extension tests** (`tests/project/test_vscode.sh`, inside the node part).
    - Stub: `Location` (`uri`, `range`), `DocumentHighlight` (`range`, `kind`), `DocumentHighlightKind: { Text: 0, Read: 1, Write: 2 }`, `SymbolInformation` (`name`, `kind`, `containerName`, `location`), `SymbolKind` as a `Proxy` like `CompletionItemKind`, `CallHierarchyItem` (`kind`, `name`, `detail`, `uri`, `range`, `selectionRange`), `CallHierarchyIncomingCall` (`from`, `fromRanges`), `CallHierarchyOutgoingCall` (`to`, `fromRanges`), and `register…` functions for the five providers that keep each provider, as `registerHoverProvider` does.
    - Add the `nav` project of [Expected Behaviour](#expected-behaviour), index it with `$COVE check --index`, give the text to `registerIndex(…).update(checkTarget(…), text)`, call `registerNavigation({ subscriptions: [] })`, and assert each row marked "test_vscode", through a document stub like `docsDocument`. Earlier parts of the test leave other projects' indexes in the shared `indexes`, so workspace symbol assertions keep only results under the `nav` directory.
8. **Documents.**
    - `docs/build.md`, The editor index: a paragraph with the `impl` example and one with the `tag` example of [Architecture Decisions](#impl-lines-where-each-impls-head-is-and-its-trait), after plan 1's `implements` paragraph; add `impl` and `tag` to the reader's list of line kinds (line 228) and to the sorted lines' list (line 230).
    - `docs/editors.md`: the opening paragraph's list of features; in Navigation, hover and colours (line 44), the first sentence and the table, with rows for document highlights (as the cursor moves; declarations as writes; textual where no record), Go to Implementation (Ctrl+F12), Go to Type Definition (the editor's context menu), Go to Symbol in Workspace (Ctrl+T; std's symbols too) and Show Call Hierarchy (Shift+Alt+H); the Limits bullet on navigation (line 165) gains the new gaps of [Potential Challenges](#potential-challenges) in short.
    - `ARCHITECTURE.md`: item 7, the index paragraph: `impl` lines from `Indexer::declarations`, `tag` lines from `Indexer::tag_line` in `type_members`. Item 9: `navigation.js` and its five providers, `recordsOf`, the `impls` and `tags` of `parseIndex`, the textual highlight fallback, callers from `block` lines.
    - `.agents/ssot/editor-index.md`: under Decisions, user decision 2 with its date, unless plan 1 added it; under Plan choices, this plan's choices (the five providers in `navigation.js`; `impl` and `tag` lines; highlights by group with `Write` for declarations and a textual fallback; implementation rules 1 to 3; workspace symbols from every held index, library modules included, each file once; call hierarchy from use records and `block` lines, an impl function's incoming calls including its trait function's; no type hierarchy); under Known gaps, the gaps listed in [Potential Challenges](#potential-challenges) marked "gap".
9. **Verify** as [Verification](#verification) says.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/index.cpp` |
| Create | `editors/vscode/navigation.js` |
| Modify | `editors/vscode/index.js` |
| Modify | `editors/vscode/completion.js` |
| Modify | `editors/vscode/extension.js` |
| Modify | `tests/project/test_index.sh` |
| Modify | `tests/project/test_vscode.sh` |
| Modify | `docs/build.md` |
| Modify | `docs/editors.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/editor-index.md` |

---

## Expected Behaviour

Places are written as the index writes them, line and column from 1; the tests subtract 1 for VS Code's positions.

**The `nav` fixture** (test_vscode), a project `nav` (`[project]` / `name = "nav"`). `source/geo.cove`:

```cove
struct Point {
    int x;
    int y;
}

struct Square {
    int side;
}

trait Area {
    int area() const;
}

impl Point {
    int sum() const {
        return self.x + self.y;
    }
}

impl Area for Point {
    int area() const {
        return self.x * self.y;
    }
}

impl Area for Square {
    int area() const {
        return self.side * self.side;
    }
}

int twice<T: Area>(const T *shape) {
    return 2 * shape.area();
}
```

`source/main.cove`:

```cove
import geo { Point, Square, twice };

int total(const Point *p) {
    return p.sum() + p.area();
}

int main() {
    Point p = { .x = 2, .y = 3 };
    Square s = { .side = 4 };
    int all = total(&p) + twice<Square>(&s);

    all = all - 43;

    return all;
}
```

**Index lines** (test_vscode can assert them on the same text; test_index asserts the geo fixture's of step 6):

- `impl|source/geo.cove|14|6||0|0`, `impl|source/geo.cove|20|15|source/geo.cove|10|7`, `impl|source/geo.cove|26|15|source/geo.cove|10|7`;
- `tag|struct Point|source/geo.cove|1|8`, `tag|struct Square|source/geo.cove|6|8`;
- no `tag` line for `const T *` or `int`.

**Providers** (test_vscode, all on the `nav` index):

- Document highlights: the four rows of the highlights table in [Architecture Decisions](#document-highlights-the-groups-records-in-this-file-writes-for-declarations), plus `all` (main 12:5): 10:9 Write, 12:5 Read, 12:11 Read, 14:12 Read.
- Go to Implementation: the five rows of its table.
- Go to Type Definition: the four rows of its table.
- Workspace symbols, results under `nav/` only: query `area` gives `Area` (Interface, geo 10:7, container `''`), `area` (Method, geo 11:9, `''`), `area` (Method, geo 21:9, `Point::Area`), `area` (Method, geo 27:9, `Square::Area`); query `TW` gives `twice` only; query `''` gives ten symbols (`Point`, `Square`, `Area`, the trait's `area`, `sum`, the two impl `area`s, `twice`, `total`, `main`); `zzz` gives none. With both the program index and a second index holding geo.cove loaded (a `--tests` check after adding `source/geo_test.cove` with one `[[test]]`), query `sum` still gives one `sum`.
- Call hierarchy: the five rows of its table; prepare on `all` (main 12:5) and on `Point` (main 8:5) gives no item; prepare on `total` in `total(&p)` (main 10:15) gives an item named `total` with detail `int (const struct Point *)` at main 3:5.

**Manual** (VS Code with `make vscode`'s package, on the fixture or a real project): moving the cursor over a name highlights its occurrences, declarations more strongly; on a keyword, its textual occurrences; Ctrl+F12 on a trait opens a peek list of its impls; Go to Type Definition from the context menu on a variable of a struct type opens the struct; Ctrl+T lists project and std symbols as typed; Shift+Alt+H on a function shows its callers, and expanding a caller shows its callers in turn (this exercises the `target` property VS Code hands back); switching the view to outgoing calls lists the callees.

---

## Verification

- No build or test run while drafting. When implementing, `make` (clang-tidy gate) once step 1 is done, then `make test` only through the memory-guarded wrapper: recreate `guarded-test.sh` in the scratchpad from `/home/jika/.claude/projects/-home-jika-cpp-covelang/memory/guarded-test-runs.md` if it is missing, run `guarded-test.sh <worktree> <log>` with `run_in_background`, and never run two heavy runs at once. It covers `test_index.sh`, `test_vscode.sh`, the documents' code blocks and `mkdocs build --strict`.
- `node --check` on each changed `.js` file.
- Budget: `git diff main -- src/ | grep '^+' | grep -v '^+++' | grep -vE '^\+\s*(//|/\*|\*|$)' | wc -l` minus the same count for `^-` lines is at most 20; the same over `editors/vscode/` (counting `navigation.js` whole) at most 150. Past the budget by more than a few lines, stop and report instead of trimming by cleverness.
- `make vscode`, then the manual checks of [Expected Behaviour](#expected-behaviour).

---

## Documentation Impact

- `docs/build.md`, The editor index: the `impl` and `tag` line kinds, their examples, the reader's list and the sorted list.
- `docs/editors.md`: the opening list of features, Navigation, hover and colours (sentence and table), Limits.
- `ARCHITECTURE.md` items 7 and 9; `.agents/ssot/editor-index.md` (decision, plan choices, known gaps).
- No spec, tour, rationale, README or `docs/std/` change: the language does not change, and the README's line on the extension links to `docs/editors.md`.

---

## Unsaved Buffers

From `editor-unsaved-buffers`, these providers need only what plan 1's providers need: the index of a check run on a buffer's text carries every line kind that check prints (records, `block`, `impl`, `tag`, `implements`), with places in that text, and `parseIndex` converts their columns through the text the check read. Then highlights, call sites and implementations on edited lines work through `recordAt`, `locationOf` and `recordsOf` unchanged, and workspace symbols list a buffer's new declarations after its check. Nothing here reads files on its own except `columnOf` in `parseIndex`, which that plan already changes.

---

## Potential Challenges

- **VS Code turns off its word highlighting once a highlight provider exists:** the textual fallback keeps it for positions with no record.
- **The call hierarchy item's `target` property** relies on VS Code handing the extension back its own item object, which its extension host does by caching items per request; the manual check expands a caller to confirm. If it ever did not, `itemOf` would map the item's `uri` and `selectionRange.start` back through `lineMapping`'s `toSaved`.
- **Workspace symbols scan every record of every index on each query:** a few thousand `top` records even with every std module; filtering is linear and cheap.
- Gaps to record (step 8):
    - gap: highlights show an assignment as a read; only declarations are writes.
    - gap: Go to Implementation does not find an impl on a pointer type written as a type name (`impl box_t *`) from the struct, as its head has no name segment; a prototype's later definition is not an implementation.
    - gap: Go to Type Definition reaches only structs, unions and enums, by the type's spelling; a typedef, a type parameter or a function pointer's target type gives none.
    - gap: workspace symbols list only files of the indexes held, so a project none of whose files has been opened lists nothing; C declarations, fields and locals are not listed.
    - gap: call hierarchy counts any use of a function as a call, taking its address too; calls through function pointers and function-like macros are not listed; a use outside every function body has no caller; a body with a syntax error has no `block` line, so its calls are missing; an impl function's incoming calls include its trait's bound calls, which may call another impl.
    - gap: no type hierarchy.

---

## Critical Files

- [editors/vscode/completion.js](../editors/vscode/completion.js): the precedent for a feature file reading `index.js`, and the type helpers (`unqualified`, `elementType`, `returnType`, lines 163-184).
- [editors/vscode/index.js](../editors/vscode/index.js), as plan 1 leaves it: `recordAt`, `locationOf`, `references`, `related`, `placeKey`, `parseIndex`, `OUTLINE`.
- [src/sema/index.cpp](../src/sema/index.cpp): `declarations`, `type_members`, `members`, `declared_at`, `target_of`, `_sorted`.
- [src/parse/ast.h:418-443](../src/parse/ast.h#L418-L443) (`ImplDecl`: `loc`, `target`, `type`, `trait`) and [src/sema/types.h](../src/sema/types.h) (`TagInfo::sym`, plan 1's `TagInfo::c_place`).
- [plans/editor-index-gaps.md](editor-index-gaps.md), "What Later Plans May Rely On".
- [tests/project/test_index.sh](../tests/project/test_index.sh), [tests/project/test_vscode.sh](../tests/project/test_vscode.sh): the stub and the hover part (`docsDocument`, `hoverer`) the new cases follow.

---

## Non-Goals

- Type hierarchy (see [Architecture Decisions](#type-hierarchy-is-left-out)).
- Assignments as writes in highlights: the index has no write role, and adding one changes the role field every reader reads.
- Waking the checks of projects with no open file for workspace symbols.
- Rename and the other refactorings: later plans of the series.
- Records on unsaved lines: `editor-unsaved-buffers`.

---

## Notes

[^budget]: Estimated shares. `src/`: the `impl` line 3, `tag_line` 8 and its call 1, so 12 of 20; the margin covers a clang-tidy split. `editors/vscode/`: `index.js` 16 (two constants, reading two line kinds 8, `recordsOf` net 3, exports); `completion.js` 0 (one export line changed); `extension.js` 2; `navigation.js` 118 (requires and registration 14, highlights with the fallback 18, implementation and `locationAt` 16, type definition 8, workspace symbols 14, call hierarchy 48: `itemOf` 7, prepare 5, incoming 14, outgoing 11, `callerOf`, `holds` and `bodyOf` 11). Total 136 of 150. Precedents: editor-index added 290 code lines in all, editor-completion 120.

[^precedent]: The search looked for an existing feature file that reads the indexes: `completion.js` is one, registered from `extension.js` with its own `registerCompletion(context)` and importing `entryOf` and readers from `index.js`. Adding the providers to `index.js` itself would also fit, but `index.js` holds the format reader and five providers already, and plan 1 adds to it; a sibling file keeps it readable and matches completion.

[^writes]: Telling an assignment from a read needs a role or flag per record from the compiler: the role field is read by every reader (references' `includeDeclaration`, semantic tokens' `declaration` modifier, completion), so a new role would change all of them, and a twelfth field would make every reader of today drop the line, since readers take only lines of ten or eleven fields as names, which is why plan 1 rejected one too. Declarations as writes costs nothing and matches what VS Code's TypeScript support shows for a declaration.

[^fallback]: VS Code's word highlighter asks the registered providers when one exists for the document's language and uses the first non-empty answer; it falls back to matching the word only when no provider is registered. Returning nothing from this provider therefore shows nothing. The common case it protects: after typing in a function and before the next check, the cursor on a name of the edited lines highlights the word's occurrences, as it does today.

[^impl-rule]: Listing `related(target)` minus the trait function for every impl function was considered: it is the same size, but Go to Implementation on `p.area()` with `p` a `Point` would then offer Square's `area` too, which is never called there.

[^impl-line]: Plan 1's `implements` lines link functions, not impls, so a trait with no functions (a marker trait) would have no link, and a trait's impls cannot be told from its function links without the trait's body range, which the index does not give. Writing the type's place on the `impl` line as well would make ten fields, which readers take as a name record; the head's record already gives the type. The `use` record of the trait name in the head cannot serve, since a use in a bound (`T: Area`) or a call (`geo::Area::area`) looks the same.

[^workspace]: Listing project files only was considered: it hides std's types and functions from Ctrl+T, where navigation to them is useful (opening `Vec` to read its methods), and needs the project directory of each index, which `index.js` does not keep. With VS Code's own ranking an exact name ranks first, so the project's symbol of a name usually leads.

[^item-target]: VS Code's extension host keeps each item it receives from `prepareCallHierarchy` and the two calls in a cache per request and passes the same object back when the user expands it, so a property set on the item survives. Without it, the provider would have to map the item's range in the file as it is now back to the index's lines.

[^incoming]: Using the whole group, as references do, would list under Point's `area` every call of Square's `area` as well. Using only the impl function's own place would miss calls through a bound, `shape.area()` in a generic function, which do call Point's `area` when `T` is `Point`. The item's own place plus its trait function's is the cheapest set with neither problem.

---

## Implementation Notes

- **Budget.** By the Verification formula, `src/` grew by 11 code lines (20 in all) of its 20; `editors/vscode/` by 164 (275 in all) of its 150: `navigation.js` 152 against the estimated 118, `index.js` net 10 against 16, `extension.js` 2, `completion.js` 0. The call hierarchy took 65 lines against 48 (an item that keeps its index, callers and callees grouped by item, `definitionOf` comparing places as they are now), workspace symbols 21 against 14, and Go to Implementation 23 against 16, 3 of them for a target on an edited line; the rest is the registration and constants. Inlining the one-use block lookup was the only trim that kept the code as readable. The user accepted the 164 lines against the 150, keeping all five providers (2026-11-29). Audit round 1's fixes (below) added 6 more, for 170: the mapped place and its test in outgoing calls and workspace symbols, and the `only` option.
- **`recordsOf` takes a target, not keys.** The plan's `recordsOf(keys)` and `related(target)` assumed plan 1's promised API. Plan 1 shipped `related(key, now)`, with `currentPlaces` and a raw comparison within the cursor's index when the target's line was edited since that index read the file. So `recordsOf(index, target, now, { narrow, only })` works out the group itself, as `references` did, keeping that fallback for references, highlights and incoming calls alike; `narrow` gives incoming calls the plan's set, the target and its trait's function, and `only` limits the walk to one file.
- **Highlights through `recordsOf`.** The plan read only the entry of the index `recordAt` found; highlights call `recordsOf` with `only` set to the document's file, which walks that file's entry in each index holding it and gives the same places, each once, already mapped to the buffer, with no second mapping code.
- **Places of `impl` lines and keys.** `impls` keeps each trait as a place, not a `placeKey`, so it maps through `currentPlaces` as the `implements` links do. `locationAt` builds a Location straight from a key, since every key there is already a place as it is now, where the plan's `locationOf` would have mapped it a second time.
- **Items keep their index.** A call hierarchy item keeps the index of its record beside `target`, since a target compares through the index that read it.
- **Go to Implementation on an edited line.** When the cursor's target maps to no current place, the provider gives the target as go to definition does (`locationOf`); recorded as a known gap.
- **`tag_line`** uses a boolean for the C case instead of the plan's nested conditional, with the same lines printed.
- **Workspace symbols skip a record whose line its entry lacks**, as an index of a file deleted since its check has: the extension test's earlier hand-written indexes crashed the first draft.
- **Test-first.** test_index's new lines were written before the compiler change, but the worktree had no build, so their failure was not watched on a run; the navigation tests take every expectation from the plan's tables and were written after the first draft of navigation.js. All passed against the code as written, apart from the crash above.
- **Audit round 1, highlights over every index.** The first version called `recordsOf` over every file of every index and filtered to the document's file afterwards, so each cursor move walked, and mapped through `currentPlaces` (reading closed files from disk), every record of every held index, std's included. Invariant restored: a highlight request touches only the document's file in each index, and the targets its records name. `recordsOf`'s new `only` option restricts the files it walks; its result is the unrestricted result's subset in that file, so references and incoming calls, which pass no `only`, are unchanged.
- **Audit round 1, records on edited lines.** Outgoing calls and workspace symbols placed records through `locationOf`, whose fallback puts a record on a line edited since its index read the file at its old line, where other text may now be (the bug plan 1's audit round 2 removed from references). Invariant restored, as plan 1 set it: a record of an index is shown only where `currentPlaces` maps its own place, and skipped when that is null; `recordsOf`, `outline` and `semanticTokens` already follow it, and now `outgoing` and `workspaceSymbols` do too, building their ranges from the mapped line. Targets (a call hierarchy item's declaration, a type definition, Go to Implementation's fallback) still go through `locationOf`, as go to definition does. A test with an edited `main.cove` buffer (a changed line and an inserted one) pins highlights, outgoing calls and symbols, both those left out on the changed line and those shifted below it, and one with an edited `geo.cove` line pins a symbol left out and Go to Implementation's fallback, which now returns a list like its other answers; the outgoing calls' assertion failed against the round-1 code, and audit round 2's shift assertions fail when a range is built from the index's line instead of the mapped one.
- **Manual checks not run.** The plan's manual VS Code checks need VS Code, which this headless run does not have; the call hierarchy's reliance on VS Code handing the item back, with its `target` and `index`, is therefore unverified outside the stub.
