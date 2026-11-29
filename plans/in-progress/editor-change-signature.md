---
depends-on: [editor-index-gaps, editor-unsaved-buffers, editor-navigation-providers, editor-rename]
---

# Editor Change Signature — Implementation Plan

## Overview

Change Signature for Cove functions and methods in the VS Code extension. On a function or method name, Ctrl+. offers **Change signature of 'mix'…**, and the command palette offers **Cove: Change Signature…**. Both open one input box that holds the parameter list as the declaration writes it, without `self`. The user reorders or removes parameters, adds one as `type name = value`, or changes a parameter's type. The extension then rewrites the parameter list of every declaration in the function's group (prototypes, a trait's function and every impl function of it), and the argument list of every call the index records in both builds: `f(a)`, `x.m(a)`, `T::f(a)`, `T::Tr::f(a)`, `Tr::m(p, a)`, calls with type arguments, calls through an import alias and bound calls in generic bodies. It checks the proposed text with cove before editing, as rename does. Places it cannot update (a preprocessor line, a function pointer, an `[[export]]` name) and removed arguments that may have side effects are listed in one confirmation dialog.

The work is in the extension only: a new [editors/vscode/signature.js](../editors/vscode/signature.js), two exported constants and an `endLine` in `refactor.js` (plan `editor-rename`), one export added to `rename.js`, two lines in [editors/vscode/extension.js:19-23](../editors/vscode/extension.js#L19-L23) and a command in `package.json`. The compiler does not change. Argument lists are read from the text the index was read from, by a small scanner; the index gives where each call's name is.

**Size budget (hard).** `src/`: **0 lines**. `editors/vscode/`: at most **200 code lines** (no blank lines or comments), about 300 lines in all with the doc comments and blank lines the conventions add. Tests and documents are not counted. The estimate is about 190.[^budget]

---

## Decisions Made by the User

1. Refactorings are refused on symbols declared outside the local project (std, `COVE_PATH` and system-directory modules, C headers) and edit only project files, so a project impl of a std trait's function cannot change signature (2026-11-29).
2. Editor features should work on unsaved buffers too, where possible; change signature reads the current text through `editor-unsaved-buffers` and leaves the edited files unsaved (2026-11-29).
3. The series covers the navigation gaps, document highlights, go to implementation, workspace symbols, call hierarchy, rename, extract function or variable, change signature, remove unused imports and rename or move a module (2026-11-29).
4. Earlier, settled: no language server, one extension with no dependencies (no npm) (`.agents/ssot/editor-support.md`, `editor-index.md`); no `__` in a Cove name (`mangling.md`); `self` implicit (`methods.md`); a trait impl defines every function of its trait with matching signatures (`impls-and-traits.md`, spec 3.3); `...args` and its variant (`named-variadic-parameters.md`).

Every other choice below is this plan's and may be changed. The brief proposed renaming parameters inside change signature, by reusing rename; this plan leaves renaming to Rename Symbol (F2), which already renames a parameter with its checks, and refuses a renamed parameter in the input box with a pointer to F2.[^no-rename]

---

## Architecture Decisions

### One input box holds the parameter list; the extension compares old and new

The command shows `vscode.window.showInputBox`, titled `Change Signature of 'mix'`, whose value is the parameter list of the group's first declaration (below), each parameter's text trimmed and joined by `, `: `int a, int b, int c`. `()` and `(void)` show as an empty value. The box validates as the user types (`validateInput`), so an error shows under the box and Enter does nothing until it is fixed. Escape ends the command with no change.[^interaction]

The most common case, reordering two parameters of a plain function: Ctrl+. on its name, choose **Change signature of 'mix'…**, edit `int a, int b, int c` to `int c, int a, int b`, press Enter. The declaration and every call change at once, with no dialog, unless a macro mentions the function.

### Parameters are matched by name

The new list is split at top-level commas. Each item is a kept parameter when its name is an old parameter's name, else a new one, which must end in `= value`. A kept parameter whose text differs from the old one (whitespace aside) has a new type. The name of an item is found by a rule on its text (`paramName`): the identifier after `(*` when the text has one (a function pointer or a pointer to an array), else the last identifier, followed only by array brackets. An item whose name is a keyword, or that has no identifier, has no name.

| Item | Name |
|---|---|
| `int v`, `const char *s`, `struct Point *p` | `v`, `s`, `p` |
| `int (*cb)(int x)`, `int (*rows)[4]` | `cb`, `rows` |
| `int a[n]`, `int a[static 4]` | `a` |
| `unsigned`, `int` | none |

The input with old parameters `int a, int b, int c` (function `mix`), first error wins:

| Input | Result |
|---|---|
| `int c, int a, int b` | reorder: old 3, 1, 2 |
| `int a, int c` | remove `b` |
| `int a, int b, int c, int d = 0` | add `d`; each call passes `0` |
| `long a, int b, int c` | `a` kept, its type now `long` |
| `int x, int b, int c` | `'int x' is not a parameter of 'mix': a new one needs the value calls pass, as 'int x = 0'; to rename one, use Rename Symbol (F2).` |
| `int a, int a, int b` | `'a' appears twice.` |
| `int a = 1, int b, int c` | `'a' is a parameter already: only a new one takes '= value'.` |
| `int a, int b, int c, int d =` | `'int d' needs a value after '='.` |
| `int, int b` | `'int' has no name.` |
| `int a[, int b` | `The brackets do not match.` |
| `int a, int b, int c, int a__b = 0` | rename's `nameError`: `A Cove name may not contain '__' (spec 3.6).` |

The `=` of an item is its first `=`, since a parameter's text never holds one; `int d = x == y` passes `x == y`. A list that keeps every parameter, in order and with the same texts, closes the box with no edit.

### A function's group, its declarations and its calls come from the index

The group is plan 1's `related(target)` of the record at the cursor: a trait function and every impl function linked to it by `implements` lines, else the target alone. Navigation's `recordsOf(group)` gives every record of every index whose target is in the group, each place once; change signature keeps those in local files (`isLocal`, plan `editor-rename`).

- Records with role `top` or `decl` are **declarations**: the trait's function, each impl function, and a prototype and its definition, whose `top` record targets the prototype (checked: `int twice(int v);` then `int twice(int v) {…}` gives both `top` records the target of the prototype).
- Records with role `use` are **uses**: each is a call when a parameter list follows its name, else a use that is not a call.
- The **group's first declaration** is the declaration record whose own place is the group's first key, the trait's function for a trait group, else the target. Its list is what the box shows.

### Argument lists are scanned in the text the index was read from

`listAt(text, offset)` reads the list after a name: from `offset` (the name's end), it skips blanks and newlines, skips a `<…>` of type arguments or parameters by counting `<` and `>`, and needs a `(`, else there is no list. It then walks to the matching `)`, counting `(`, `[` and `{`, stepping over string and character literals and comments, and splits at commas at depth 1. It returns the offsets of `(` and `)` and each item's trimmed text and offset. `text` is the file's index lines joined by `\n`, which equal the open buffer's text once the index is exact (plan `editor-unsaved-buffers`).[^scan]

| Text, from after the name | Items |
|---|---|
| `f(a, g(b, c), "x,)")` | `a`, `g(b, c)`, `"x,)"` |
| `pick<int>(1, 2)`, `scaled<T: Area>(const T *shape, int by)` | `1`, `2`; `const T *shape`, `int by` |
| `f /* note */ (` / `    a,` / `    b)` over three lines | `a`, `b` |
| `f()` | none |
| `fp;`, `f, fake)` | no list: not a call |

A rewritten list is its new items joined by `, `, so a list written over several lines becomes one line. A list one of whose items holds `//` or a line starting with `#` is refused, since joining would comment out or break what follows: `The list at source/main.cove:14:22 holds a // comment or a preprocessor line; change it by hand.`

### Every call form maps its arguments to the parameters by position

The argument list holds the parameters in order, after `self` for `Tr::m(p, …)` only. Arguments past the old fixed parameters are variable arguments and stay last.

| Call (record at the name) | Arguments that are parameters |
|---|---|
| `mix(1, 2, 3)`, `geo::mix(…)`, `dbl(1)` through `import geo { twice as dbl }` | all |
| `p.area(2)`, `shape.area(by)` (a bound call in a generic body) | all; `self` is `p` |
| `Point::unit(5)`, `Point::Area::unit(5)`, `Self::unit(5)` | all: a static function, kind `function` |
| `Area::area(&p, 3)`, `geo::Area::area(&p, 3)` | all but the first: kind `method` and `::` before the name |
| `pick<int>(1, 2)`, `s.map<double>(f)` | all, after the type arguments |
| `sum(2, 7, 8)` with `int sum(int count, ...args)` | `2`; `7, 8` stay last |
| `twice` in `import geo { twice };` | none: a use before the file's first `top` record is in its import section (spec 2.1) and is left as it is |
| `int (*fp)(int) = dbl;`, `test::mock(geo::twice, fake)`, `&twice` | not a call: listed in the dialog |

A call is rewritten as `[self argument,] new arguments, variable arguments`: a kept parameter takes the argument at its old position, a new one its value as written. A call with fewer arguments than the old fixed parameters, or more when the function has no variable arguments, is refused: `The call at source/main.cove:14:13 passes 2 arguments, where 'twice' takes 1.`

### Each declaration keeps its own parameter texts

Each declaration's list is rewritten by position from its own items, since an impl function may name and spell its parameters unlike its trait. A kept parameter keeps the declaration's own text when the box left its text unchanged; when the box changed it, the declaration gets the box's text with its own parameter name put in place of the box's name. A new parameter is the box's text before `=`, trimmed. A variable-arguments item stays last as the declaration writes it.

| Box, trait `int area(int scale) const;`, impl `int area(int factor) const {` | Trait becomes | Impl becomes |
|---|---|---|
| `int scale, int bias = 0` | `int area(int scale, int bias) const;` | `int area(int factor, int bias) const {` |
| `long scale` | `int area(long scale) const;` | `int area(long factor) const {` |

A removed parameter that its body still uses refuses the change: each declaration's removed parameter's place (its name's place, `paramName` on its item) is looked up with `recordsOf`, and a `use` record gives `'b' is still used at source/geo.cove:23:22; remove that use first.` A prototype's or a trait's parameter has no uses.

### Variable arguments cannot be added, removed or moved

An item starting with `...` (`...args` or `...`) is the variable-arguments item. The box must end with the old one, as written, and hold no other; otherwise `Variable arguments cannot be added, removed or moved.` New parameters therefore go before it, which spec 7.6 requires of named ones, and forwarding calls (`...e` as the last argument) keep `...e` last.

### A nested call is rewritten inside out

A call may sit in another's arguments (`mix(1, mix(2, 3, 4), next(&n))`), so their lists overlap. In each file the lists to rewrite, declarations and calls alike, are processed from the last `(` to the first, each scanned again in the text the later ones already rewrote. Each list keeps the range of its first scan. An edit is made only for a list that no other rewritten list contains, and its text, built from the scan after the inner rewrites, already holds them. The rewritten text of each file is also the proposed text for the check.

| Change on `mix` | `mix(1, mix(2, 3, 4), next(&n))` becomes | Edits |
|---|---|---|
| `int c, int a, int b` | `mix(next(&n), 1, mix(4, 2, 3))` | one, the outer list |

### Places it cannot update are confirmed in one dialog

Before applying, the command collects the places a user must look at. When there is any, it asks with `vscode.window.showWarningMessage(question, { modal: true, detail }, 'Change Signature')`, the question `Change the parameters of 'mix'? Check these places:` and one line per place in `detail`, paths relative to the project directory, `line:column` from 1. Anything but the button ends the command with no change.[^dialog]

| Place | Line in the dialog |
|---|---|
| a whole-word occurrence of the function's name in a preprocessor line of any local file an index holds (rename's `preprocessorWords`) | `source/main.cove:4:17: a preprocessor line, which cove does not read` |
| a use that is not a call | `source/main.cove:13:22: a use that is not a call, such as a function pointer or a mock` |
| a removed argument containing `(`, `++`, `--` or an assignment | `source/main.cove:14:74: removes the argument 'next(&n)', which may have side effects` |
| a declaration with `[[export` on its line or the line above | `source/geo.cove:22:5: exported to C with [[export]], so C callers keep the old parameters` |

### The proposed text is checked before editing

The command runs `checkProposed(targets, texts)` (plan `editor-rename`) with the rewritten text of every edited file, for both builds. It refuses with cove's first error line when a build prints no index (a syntax error in a typed parameter, which is outside every body), and with the first error `newErrors(errors, m => m)` finds otherwise, as `<file>:<line>:<column>: <message>` (a syntax error in a new parameter's value, which lands in the bodies holding the calls, past which `cove check` goes on, ARCHITECTURE.md item 7). When cove cannot check (`notChecked`), every edit gets `needsConfirmation` with the label `NOT_CHECKED` plus the reason, as rename does, and VS Code's refactor preview opens. The check is run before the dialog, so a refusal never follows a confirmation.[^check]

### The index must describe the current text, before and after

The command starts with rename's `currentIndexes(store, checkNow, targetsOf(file), document)`. After computing the edits, and again right before `vscode.workspace.applyEdit`, every open file it edits must be exact (`isExact`); otherwise it refuses with `NOT_EXACT`, the message `currentIndexes` throws (`The index does not match the text yet: fix the syntax errors, or try again.`). The second test catches text typed while cove checked.

### What can be changed: the command refuses with a message

The command shows a refusal with `vscode.window.showErrorMessage` and changes nothing. Checks before the box, in this order:

| Cursor on | Message |
|---|---|
| no record | `Nothing cove indexed is here.` |
| a record whose kind is not `function` or `method`, or with no target | `'p' is not a function or method.` |
| a group member outside the local root | `'printf' is declared outside this project, in /usr/include/stdio.h.` |
| `main`, kind `function`, outside an impl | `'main' is the program's entry point.` |
| a declaration with no list after its name | `No parameter list follows 'x' at source/geo.cove:3:5.` |
| a parameter of the group's first declaration with no name | `Parameter 2 of 'f' has no name; name it first.` |

After the box: a removed parameter still used, a call with the wrong number of arguments, a list with `//` or `#`, the check, and the exactness test, each with its message above.

### A code action and a command

`signature.js` registers the command `cove.changeSignature` and a code action provider for `{ language: 'cove', scheme: 'file' }`. The provider offers one action of kind `vscode.CodeActionKind.RefactorRewrite`, titled `Change signature of 'mix'…`, when the record at the range's start has kind `function` or `method` and a target in a local file; its command passes that position. The command, from the palette, takes the active editor's cursor. VS Code lists the action under Ctrl+. and Refactor… (Ctrl+Shift+R).[^precedent]

### No compiler support

`src/` does not change, and no `cove check` query is added: the index places every call's name, and the scanner reads the list after it. If `editor-extract-variable` adds a query mechanism, a calls query could replace `listAt` later; this plan does not need one.[^no-compiler]

---

## Public API

No command line or index change. `package.json` contributes the command `cove.changeSignature` (title `Change Signature…`, category `Cove`) and shows it in the command palette only when `editorLangId == cove`.

Extension (`editors/vscode/`):

```js
// signature.js, exported
function registerChangeSignature(context, store, checkNow) // the command cove.changeSignature and the code action provider
function listAt(text, offset)        // { open, close, items: [{ text, offset }] } for the list after `offset`, or null
function paramName(text, keywords)   // { name, offset } of a parameter's name in its text, or null
function parseParameters(value, old, name, keywords) // { change, error }: `old` the shown items; `change`, when error is
                                     // '', lists per new fixed parameter { old: k, text, changed } or { text, value }
function planChange(document, position)   // { target, name, group, declarations, uses, first, old, keywords };
                                          // throws an Error with a refusal message
function signatureEdits(plan, change)     // { edits, texts, notes }: edits for workspaceEdit, texts the proposed text of
                                          // each edited file, notes the dialog's lines; throws an Error with a refusal

// refactor.js (plan editor-rename), changed
const NOT_CHECKED = 'Not checked by cove: '   // moved here from rename.js
const NOT_EXACT = 'The index does not match the text yet: fix the syntax errors, or try again.' // thrown by currentIndexes
function workspaceEdit(edits, confirm, label) // an edit may carry `endLine`, the line its `end` is on (default `line`)

// rename.js (plan editor-rename), newly exported
function preprocessorWords(file, lines, old)
```

An edit is `{ file, line, start, endLine, end, text }`, places in VS Code's units from 0.

---

## Internal Structure

**The scanner** (`signature.js`):

```js
function listAt(text, offset) {
    let i = offset;
    const blanks = () => { while (/\s/.test(text[i] ?? '')) { i++; } };
    blanks();
    if (text[i] === '<') {                       // type arguments or parameters: `pick<int>(`, `max<T: Ord>(`
        for (let depth = 0; i < text.length && (depth += (text[i] === '<') - (text[i] === '>')) > 0; i++) {}
        i++;
        blanks();
    }
    if (text[i] !== '(') { return null; }
    const open = i;
    const items = [];
    let depth = 0;
    let start = i + 1;
    for (; i < text.length; i++) {
        // skip "…" and '…' (with \ escapes), // to the line's end, /* to */; then:
        // ( [ { → depth++; ) ] } → --depth === 0 ends the list; ',' at depth 1 ends an item
    }
    return null;                                 // unbalanced
}
// an item: { text: slice.trim(), offset: start + the slice's leading blanks }; a single empty item means no items
```

**One file's rewrite** (`signature.js`, `rewriteFile`):

```js
// lists: [{ open, close, items(now) }] from the first scan; items(now) gives the new item texts from the current ones
function rewriteFile(file, original, lists) {
    let text = original;
    for (const list of [...lists].sort((a, b) => b.open - a.open)) {
        const now = listAt(text, list.open);                       // after the inner rewrites
        list.text = list.items(now.items.map(item => item.text)).join(', ');
        text = text.slice(0, list.open + 1) + list.text + text.slice(now.close);
    }
    const outer = lists.filter(a => !lists.some(b => b.open < a.open && a.close <= b.close));
    const edits = outer.filter(list => list.text !== list.before)        // before: the first scan's items joined by ', '
        .map(list => ({ file, ...span(original, list.open + 1, list.close), text: list.text }));
    return { text, edits };
}
```

`span(text, from, to)` gives `{ line, start, endLine, end }` from offsets, through the file's line start offsets (`starts.findLastIndex(s => s <= offset)`). A list whose new text equals its old items joined by `, ` (`before`) gets no edit; an outer list whose inner call changed differs from its `before`, so it gets one.

**A call's new items** (`items` of a call's list), with `fixed` the old fixed count and `self` 1 for `Tr::m(p, …)`:

```js
now => {
    if (now.length - self < fixed || (!variadic && now.length - self > fixed)) { throw arity refusal; }
    removed old positions: a note per argument matching /\(|\+\+|--|(^|[^=!<>])=(?!=)/
    return [...now.slice(0, self), ...change.map(e => 'old' in e ? now[self + e.old] : e.value), ...now.slice(self + fixed)];
}
```

**The command's order** (`changeSignature(position)`): `currentIndexes` → `planChange` → `showInputBox` (validate with `parseParameters`) → `signatureEdits` → exactness of the edited open files → `checkProposed` (on `notChecked`, confirm every edit with `NOT_CHECKED` and the reason) → no index or `newErrors` refuses → the dialog when `notes` is not empty → exactness again → `vscode.workspace.applyEdit(workspaceEdit(…))`. Any thrown `Error` is shown with `showErrorMessage`.

---

## Ordered Implementation Steps

Work in the worktree. Plans `editor-index-gaps`, `editor-unsaved-buffers`, `editor-navigation-providers` and `editor-rename` are implemented first (frontmatter). Do not build cove or run `make test` except as [Verification](#verification) says. Line counts in brackets are each step's estimated share of the budget (code lines).

1. **refactor.js and rename.js** [2].
    - `refactor.js`: move rename's not-checked label prefix here as the exported `NOT_CHECKED`, and export `NOT_EXACT`, the message `currentIndexes` throws, which it now uses. `workspaceEdit` builds each range as `new vscode.Range(e.line, e.start, e.endLine ?? e.line, e.end)`.
    - `rename.js`: import `NOT_CHECKED`; add `preprocessorWords` to `module.exports`.
    - Check: `node --check editors/vscode/refactor.js editors/vscode/rename.js`; `grep -n 'NOT_CHECKED' editors/vscode/*.js` shows the definition in refactor.js and its uses.
2. **signature.js** [186]: new file with the license header and a module comment, holding the functions of [Public API](#public-api), each with a JSDoc comment, and these private ones.
    - Constants: `CALLABLE = new Set(['function', 'method'])`; `IDENT`, the identifier pattern of rename's `nameError`; `SIDE_EFFECT`, the regex of [Internal Structure](#internal-structure); the question, prompt and dialog line texts of [Architecture Decisions](#places-it-cannot-update-are-confirmed-in-one-dialog). The prompt reads `Reorder or remove parameters, change a type, or add one as 'type name = value', the value every call passes. self is not listed; rename a parameter with F2.`
    - `registerChangeSignature`: `vscode.commands.registerCommand('cove.changeSignature', changeSignature)` and `vscode.languages.registerCodeActionsProvider(selector, { provideCodeActions })`, both pushed on `context.subscriptions`. `provideCodeActions(document, range)` as [decided](#a-code-action-and-a-command), with `isLocal(target.file, checkTarget(document.uri.fsPath))`.
    - `listAt`, `span`, `paramName` and `parseParameters` as decided.
    - `planChange`: the refusals before the box, in the table's order; `group` from `related`; `declarations` and `uses` from `recordsOf(group)` kept by `isLocal`, each with its file's text (the index entry's `lines` joined) and line starts; `first`, `old` (the first declaration's items, a lone `void` read as none), `keywords` from the index's `keyword` lines.
    - `signatureEdits`: the removed-parameter use check; per file, the lists of its declarations and calls (a use before the file's first `top` record skipped, a use with no list noted), `rewriteFile`, the notes for preprocessor words (every local file an index holds) and `[[export`.
    - `changeSignature(position)`: the order of [Internal Structure](#internal-structure), with `position ?? editor.selection.active` and the active editor's document, inside `try`/`catch`.
    - Check: `node --check editors/vscode/signature.js`; keep each function under about 30 lines, splitting the call and declaration `items` builders out of `signatureEdits`.
3. **extension.js** [2]: require `registerChangeSignature` from `./signature` and call `registerChangeSignature(context, index, checkNow)` after `registerRename(context, index, checkNow)`.
4. **package.json**: under `contributes`, `"commands": [{ "command": "cove.changeSignature", "title": "Change Signature…", "category": "Cove" }]` and `"menus": { "commandPalette": [{ "command": "cove.changeSignature", "when": "editorLangId == cove" }] }`; the `description` lists `rename, change signature`. VS Code 1.90 activates the extension for a contributed command by itself, so `activationEvents` stays.
5. **Tests** (`tests/project/test_vscode.sh`, inside the node script, after rename's part).
    - The stub: `commands.registerCommand` keeps the handler; `languages.registerCodeActionsProvider` keeps the provider; `CodeAction` (`title`, `kind`, `command`) and `CodeActionKind.RefactorRewrite`; `window.showInputBox` returns a value the case sets and records the options; `window.showWarningMessage` records a modal call's question and detail and returns the case's answer; `window.showErrorMessage` records the message; `window.activeTextEditor` the case's document and selection; `workspace.applyEdit` records the `WorkspaceEdit`. A helper applies a recorded edit to the fixture's lines, for asserting the resulting lines.
    - Write the fixture project `sig` of [Expected Behaviour](#expected-behaviour), fill a real store from `cove check --index` and `cove check --tests --index` through `update`, and assert each case marked "test_vscode". Unit cases call `listAt`, `paramName` and `parseParameters` directly.
6. **User documents.** `docs/editors.md`: the opening paragraph lists changing a signature; a section **Changing a signature** after rename's "Renaming": where to start it (Ctrl+., Refactor…, the palette), the box and its rules (matching by name, `= value` for a new parameter, types, variable arguments, F2 for renaming), what is updated (declarations of the group, calls of every form in both builds, nested calls, lists joined on one line), the dialog and its four kinds of place, the check before editing and the refusals, and that cove leaves argument counts to the C compiler, so a call it does not index fails at the next build; a Limits bullet for the gaps of step 7.
7. **Project documents.**
    - `ARCHITECTURE.md` item 9: a sentence on `signature.js` (`planChange` from `related` and `recordsOf`, `parseParameters` matching by name, `listAt` scanning argument lists in the index's text, `rewriteFile` inside out, the dialog's notes, the check through `checkProposed`) and on the code action and command.
    - `.agents/ssot/editor-refactoring.md` (created by `editor-rename`): Plan choices: each Architecture Decision above, one clause each, marked as this plan's, and parameter renaming left to F2. Known gaps: calls cove does not index (in macros, in files no index holds, from C through the generated or `[[export]]` name) are not updated, and cove leaves argument counts to the C compiler, so they fail only at the next build; a use that is not a call is listed, not updated; argument lists are found by scanning the text, a list holding `//` or a preprocessor line is refused, and rewritten lists lose their line breaks; parameter names come from a rule on the text; side effects of a removed argument are guessed from its text; a new parameter's value is inserted as written in every call, its names resolve at each call, and an unknown name passes `cove check` (assumed to be C) and fails in the C compiler; doc comments naming parameters are not updated; a function of an impl on one instance that hides a generic impl's function is not in its group, so the check refuses the change (the signatures must match, spec 8.6); return types, type parameters and parameter names are not changed.
    - `.agents/ssot/README.md`: the **Editor refactoring** line gains `; change signature from one input box, by parameter name, every indexed call's argument list rewritten, refused like rename by a check of the proposed text`.
8. **Verify** as [Verification](#verification) says.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Create | `editors/vscode/signature.js` |
| Modify | `editors/vscode/refactor.js` |
| Modify | `editors/vscode/rename.js` |
| Modify | `editors/vscode/extension.js` |
| Modify | `editors/vscode/package.json` |
| Modify | `tests/project/test_vscode.sh` |
| Modify | `docs/editors.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/editor-refactoring.md` |
| Modify | `.agents/ssot/README.md` |

---

## Expected Behaviour

The fixture, a project `sig` with `cove.project` holding `[project]` and `name = "sig"`. Places are `line:column` from 1, as cove writes them; the test converts to VS Code's from 0. The fixture was indexed with `build/release/cove` on 2026-11-29: every record named below exists, the bound call `shape.area(by)` targets the trait's `area`, and the prototype's and definition's `top` records of `twice` both target 16:5.

`source/geo.cove`:

```cove
trait Area {
    int area(int scale) const;
}

struct Point {
    int x;
    int y;
}

impl Area for Point {
    int area(int factor) const {
        return self.x * self.y * factor;
    }
}

int twice(int v);

int twice(int v) {
    return 2 * v;
}

int mix(int a, int b, int c) {
    return a * 100 + b * 10 + c;
}

int first(int a, int b) {
    return a;
}

int sum(int count, ...args) {
    return count;
}

int scaled<T: Area>(const T *shape, int by) {
    return shape.area(by);
}
```

`source/main.cove`:

```cove
import geo { Point, Area, twice as dbl, mix, first, sum, scaled };
import std::libc::io;

#define MIX1(x) mix(x, 0, 0)

int next(int *n) {
    return ++*n;
}

int main() {
    Point p = { .x = 2, .y = 3 };
    int n = 0;
    int (*fp)(int) = dbl;
    int t = dbl(1) + mix(1, mix(2, 3, 4), next(&n)) + MIX1(5) + first(n, next(&n));
    t = t + p.area(2) + Area::area(&p, 3) + sum(2, 7, 8) + scaled<Point>(&p, 4);
    io::printf("%d\n", t + fp(1));
    return 0;
}
```

`source/geo_test.cove`:

```cove
import geo;
import std::test;

[[test]] void mixes() {
    test::check(geo::mix(1, 2, 3) == 123);
}
```

**Changes that apply** (test_vscode; the box's value as the case sets it, the dialog answered with the button; each changed line as it reads after the edit; every other line unchanged):

| Command at | Box shows | Box set to | Lines after | Dialog lines |
|---|---|---|---|---|
| `mix`, geo 22:5 | `int a, int b, int c` | `int c, int a, int b` | geo 22 `int mix(int c, int a, int b) {`; main 14 `    int t = dbl(1) + mix(next(&n), 1, mix(4, 2, 3)) + MIX1(5) + first(n, next(&n));`; geo_test 5 `    test::check(geo::mix(3, 1, 2) == 123);` | `source/main.cove:4:17: a preprocessor line, which cove does not read` |
| `dbl`, main 14:13 | `int v` | `int v, int k = 1` | geo 16 `int twice(int v, int k);`; geo 18 `int twice(int v, int k) {`; main 14 `dbl(1, 1)` in place of `dbl(1)` | `source/main.cove:13:22: a use that is not a call, such as a function pointer or a mock` |
| `area`, geo 2:9; the same from geo 11:9 and main 15:15 | `int scale` | `int scale, int bias = 0` | geo 2 `    int area(int scale, int bias) const;`; geo 11 `    int area(int factor, int bias) const {`; geo 35 `    return shape.area(by, 0);`; main 15 `p.area(2, 0)` and `Area::area(&p, 3, 0)` | none: no dialog |
| `area`, geo 2:9 | `int scale` | `long scale` | geo 2 `    int area(long scale) const;`; geo 11 `    int area(long factor) const {` | none |
| `sum`, main 15:45 | `int count, ...args` | `int count, int base = 10, ...args` | geo 30 `int sum(int count, int base, ...args) {`; main 15 `sum(2, 10, 7, 8)` | none |
| `first`, geo 26:5 | `int a, int b` | `int a` | geo 26 `int first(int a) {`; main 14 `first(n)` in place of `first(n, next(&n))` | `source/main.cove:14:74: removes the argument 'next(&n)', which may have side effects` |
| `scaled`, geo 34:5 | `const T *shape, int by` | `const T *shape, int by, int off = 0` | geo 34 `int scaled<T: Area>(const T *shape, int by, int off) {`; main 15 `scaled<Point>(&p, 4, 0)` | none |

The `mix` case gives three edits: geo 22, the outer call of main 14 (the inner call has none of its own), geo_test 5. With the dialog answered by Escape (the stub returns `undefined`), the `mix` case applies nothing. The box set to `int a, int b, int c` for `mix` applies nothing and shows no dialog.

**Changes refused** (test_vscode; `showErrorMessage`'s text contains):

| Command at | Box set to | Message contains |
|---|---|---|
| `mix`, geo 22:5 | `int a, int c` | `'b' is still used at source/geo.cove:23:22` |
| `p`, main 11:11 | (no box) | `'p' is not a function or method` |
| `printf`, main 16:9 | (no box) | `declared outside this project` |
| `check`, geo_test 5:11 | (no box) | `declared outside this project` |
| `main`, main 10:5 | (no box) | `entry point` |
| `define`, main 4:2 | (no box) | `Nothing cove indexed is here` |
| `mix`, geo 22:5 | `int a, int b, int c, int d = 1 +` | `source/main.cove:14:` or `source/geo_test.cove:5:`: cove's syntax error at a rewritten call; nothing applied |

**Unit cases** (test_vscode):

- `listAt` gives the five rows of its table, with the multi-line row's `close` on the third line; `paramName` the four rows of its table (`int (*cb)(int x)` gives `cb` at offset 6).
- `parseParameters` gives the eleven rows of the input table for `mix`; with old `int count, ...args`, `int count, int base = 10, ...args` gives one kept and one new parameter, and `...args, int count` and `int count` give `Variable arguments cannot be added, removed or moved.`
- A dirty `main.cove` whose line 14 reads `    int t = dbl(1) + mix(1, // one` / `        2, 3) + first(n, next(&n));`, with its index exact after `checkNow`: the `mix` reorder is refused with `holds a // comment`.
- With `cove.path` set to the `old-cove` script (status 2), the `dbl` case applies the same edits, each with `needsConfirmation` and a label starting `Not checked by cove`.
- The code action provider at geo 22:5 returns one action titled `Change signature of 'mix'…` whose command is `cove.changeSignature`; at main 16:9 (`printf`) and main 11:11 (`p`) it returns none.

**Manual** (VS Code with `make vscode`'s package): Ctrl+. on a function name offers Change signature; editing the box shows each error under it as you type; Enter reorders the arguments of every call, also in a test file; a trait's method changes with its impls; the dialog lists a `#define` that uses the function; a change in a buffer with unsaved edits applies and leaves the files unsaved; Ctrl+Z undoes it.

---

## Verification

- `node --check` on every changed `.js` file (also part of `test_vscode.sh`).
- `make test` only through the memory-guarded wrapper: recreate `guarded-test.sh` in the scratchpad from `/home/jika/.claude/projects/-home-jika-cpp-covelang/memory/guarded-test-runs.md` if missing, run `guarded-test.sh <worktree> <log>` with `run_in_background`, and never run two heavy runs at once. It covers `test_vscode.sh`, the documents' code blocks and the site build.
- Budget: `git diff <base> -- src/` is empty, `<base>` being the commit with the four earlier plans implemented; `git diff <base> -- editors/vscode/ | grep '^+' | grep -v '^+++' | grep -vE '^\+\s*(//|/\*|\*|$)' | wc -l`, minus the same count of `^-` lines, is at most 200 (count `signature.js` whole). Past the budget by more than a few lines, stop and report rather than trim by cleverness.
- `make vscode`, then the manual checks of [Expected Behaviour](#expected-behaviour).

---

## Documentation Impact

- `docs/editors.md`: the opening paragraph, a new section "Changing a signature", a Limits bullet. The index format does not change, so `docs/build.md` stays.
- No spec, tour, rationale, README, `from-c.md` or `docs/std/` change: the language and std do not change.
- `ARCHITECTURE.md` item 9; `.agents/ssot/editor-refactoring.md` and its line in `.agents/ssot/README.md`, which CLAUDE.md imports.

---

## What This Plan Needs From Earlier Plans

All of it is in those plans as drafted:

- `editor-index-gaps`: `related(target)` and `placeKey`; `implements` lines, so a trait function's group holds its impl functions, static ones included; both builds indexed (`targetsOf`).
- `editor-unsaved-buffers`: `checkNow` and the exactness rule; index lines that are the text the check read.
- `editor-navigation-providers`: `recordsOf(keys)`, each place once, over every held index.
- `editor-rename`: `localRoot`, `isLocal`, `nameError`, `isExact`, `currentIndexes`, `checkProposed` and its `notChecked`, `newErrors`, `workspaceEdit`, `preprocessorWords`, and `refactor.js` as the home of what refactorings share. `proposedTexts` and `renameEdits` are not used: the rewritten file texts are the proposed texts, and calls never name a parameter.

---

## Potential Challenges

- **Time before the edit applies**: one check per build, as for rename, about 0.2 to 1 s each with a release `cove`; VS Code shows no progress for a command, and none is added. docs/editors.md already recommends a release build.
- **A call the index holds in both builds** (a module both builds load) appears once, since `recordsOf` keeps each place once.
- **A list scanned in a string or comment**: `listAt` steps over them, but a `"` inside a character literal (`'"'`) must be read as part of the literal; the literal skip handles both quote kinds with `\` escapes.
- **`showInputBox` validation runs on every keystroke**: `parseParameters` is linear in the value's length and reads nothing else.
- **clang-tidy does not gate JavaScript**; keep each function under about 30 lines, as the extension's style does.

---

## Critical Files

- [plans/editor-rename.md](editor-rename.md): `refactor.js` and `rename.js`, the precedent this plan follows (a refactoring from the current index, checked on the proposed text before editing).
- [plans/editor-navigation-providers.md](editor-navigation-providers.md): `recordsOf`; [plans/editor-index-gaps.md](editor-index-gaps.md): `related`, `implements` lines; [plans/editor-unsaved-buffers.md](editor-unsaved-buffers.md): `checkNow`, exactness.
- [editors/vscode/index.js:114](../editors/vscode/index.js#L114): `recordAt`; [editors/vscode/check.js:76](../editors/vscode/check.js#L76): `checkTarget`.
- [editors/vscode/completion.js:58-62](../editors/vscode/completion.js#L58-L62): how a feature file registers.
- [tests/project/test_vscode.sh](../tests/project/test_vscode.sh): the VS Code stub (lines 59-96).
- [src/sema/index.cpp:28](../src/sema/index.cpp#L28) and [src/sema/index.cpp:428-441](../src/sema/index.cpp#L428-L441): kind `method` only for a function with `self`; the records of method, `Tr::m` and bound calls.
- `docs/spec.md` 2.1 (the import section), 3.1, 3.3, 3.4 (call forms), 6.2, 7.6 and 8.6.

---

## Non-Goals

- **Return types**: a return type list (spec 6.2) changes how each call uses the result, which no mechanical edit of the call can follow; the user edits it and the checker and C compiler report the calls.
- **Type parameters** of a generic function or impl, and the type arguments of calls.
- **Renaming parameters**: Rename Symbol (F2).
- **Renaming the function**: Rename Symbol (F2).
- Calls cove does not index: in macros, in files no index holds, in C code.
- Updating function pointer types, mocks' fakes or doc comments that name parameters.
- A dialog of several fields or a webview: the extension has no dependencies, and one input box carries every change in scope.

---

## Notes

[^budget]: Estimated shares: refactor.js and rename.js 2 (the `endLine` in `workspaceEdit`; the constants move, so net 0); extension.js 2; signature.js 186: requires and constants 12, registration and the code action provider 12, `listAt` with its literal and comment skips 26, `span` and line starts 4, `paramName` 5, `parseParameters` 26, `planChange` 24, the removed-parameter check 8, `rewriteFile` 14, the declaration and call `items` builders 22, notes (non-calls, preprocessor words, `[[export`) 10, `changeSignature` 23. Precedents: rename budgets 160 for a refactoring with the same check; change signature adds a scanner, a parameter parser and inside-out rewriting, about 30 lines more than rename's binding rules and spelling filter, which it does not need.

[^no-rename]: Calls in Cove and C never name a parameter, so renaming one changes only its declaration and its body's uses, which F2 already does, with rename's check that the new name moves no binding. In the box, matching by name makes a renamed parameter look like a removed one plus a new one; refusing an unmatched parameter without a value, and pointing to F2, keeps the rule simple. Doing the rename inside change signature would need rename's binding rules on text whose lists span lines, which rename's `moved` does not handle.

[^interaction]: The brief offered a quick input sequence, or editing the declaration and then a code action that diffs old and new lists. Diffing needs the old list after the edit, but with `editor-unsaved-buffers` the index follows the buffer within about half a second of the edit, so the old list is gone from the index before the user asks for the update; keeping old lists per declaration would be new state to manage. One input box holds old (its initial value) and new (what the user typed) at once, and VS Code shows the validation message under it as the user types. A sequence of quick picks (one per change) would take several steps for a reorder, the common case.

[^scan]: The index places a call's name but not its argument list, and `Expr` keeps only where an expression starts (`src/parse/ast.h`), so the compiler would need end places for every argument to give spans. The text after the name is C's grammar for a parenthesized list, which a scanner of about 26 lines reads: brackets, literals and comments are the only things that can hide a comma or a `)`. The scanner reads the text the index was read from, which is the buffer's text when the index is exact, so the name's place and the scanned text agree.

[^dialog]: These places are not errors: a macro may need the old parameters or may not, a function pointer may be meant to change with the function, and an argument's side effects may not matter. Refusing would block every change of a function that a macro mentions; ignoring them would leave the build broken with no hint, since `cove check` does not count arguments (checked: `twice(1, 2)` with `int twice(int v)` gives status 0). A modal dialog lists them once, before anything changes, and costs nothing when there is none, the common case. Edits marked `needsConfirmation` were rejected for these places: there is nothing to edit at a function pointer, and a no-op edit in the refactor preview would be a notice disguised as a change.

[^check]: The check finds what a mistake in the box causes in Cove: a syntax error in a typed parameter or value (no index), a trait impl or an instance's hiding function that no longer matches (spec 3.3, 8.6), a value of another type passed for a `T` in a generic body (spec 8.4), a multi-value call as a value (spec 6.4). It cannot find a call the plan missed, since cove leaves argument counts and types of ordinary calls to the C compiler. Rename's binding rules are not run: the edits touch no name except inside a new value, which is inserted as written.

[^precedent]: No code action or command exists in the extension yet; every feature so far is a provider VS Code calls. VS Code has no change-signature provider, so a command is required, and a code action of kind `refactor.rewrite` is how VS Code lists refactorings under Ctrl+. and Refactor…; the provider follows the shape of `registerCompletion` (a selector and an object of methods, pushed on `context.subscriptions`).

[^no-compiler]: A query such as `cove check --calls file:line:col` printing each call's argument spans would need end places in the parser for every expression, which it does not keep, plus a new output format; the scanner gives the same spans from the text in about 26 lines. Nothing else change signature needs is missing from the index.

---

## Implementation Notes

- **Budget, over: accepted by the user (2026-11-30).** By the Verification formula, counted against the start point `feature/editor-rename-module` (f2bd7de), `src/` is unchanged and `editors/vscode/` grew by 327 code lines against the plan's 200 (317 before the audit's fixes, 323 before the second exactness test the user asked back, below): `signature.js` 323, `extension.js` 2, `package.json` +2 net, `refactor.js` +1 net, `rename.js` -1 net, `navigation.js` 0. The first draft was at 340. 59 of `signature.js`'s lines are closing braces and brackets the conventions' always-braced blocks give, which the plan's per-piece estimates (186 for the file) did not count, as the editor-rename and editor-rename-module notes found for their plans; the rest is spread over the pieces rather than one of them: the command with its check (`changeSignature` 30 and `problemOf` 12 against 23), `planChange` with its two refusal tables (about 45 against 24), `parseParameters` (35 against 26) and `listAt` (about 33 against 26). Trimmed without dropping behaviour: `problemOf` folded the not-checked case into a `catch`, the per-file loop of `signatureEdits` became two maps, the gap helper went inline, the place formatter became the plan's `at`, and the exactness test before the check went, which the user restored (below). Getting to 200 would mean dropping what the plan requires, such as the `[[export]]` note (3 lines), the `//` refusal (5) or the removed-parameter check (13), which I did not do.
- **Codebase drift, adapted (the earlier phases' notes list it).** There is no `related(target)` or `recordsOf(keys)`: `planChange` maps the cursor's target through `currentPlaces`, takes the group from `related(placeKey(place), now)` for the outside-the-project refusal and the first declaration, and the records from `recordsOf(index, target, now)`, each at the line `recordsOf` maps it to now, kept to local files the targets' indexes hold, as rename's `renameEdits` does. `currentIndexes(store, checkNow, targets)` has no document. The refusal is the existing `NOT_CURRENT`, not a new `NOT_EXACT`. `preprocessorWords` takes a fourth argument, the edit's text, which change signature passes as ''. Only `NOT_CHECKED` moved to refactor.js; `workspaceEdit` reads `endLine` as the plan says.
- **`planChange(document, position, targets, indexes)`.** It takes the targets and their current indexes, which the command gets from `currentIndexes` first, since the keywords and the files that may be edited come from them; its result also carries `fixed` (the old fixed count) and `at` (a place as messages write it).
- **Two exactness tests, as the plan has them: user decision 2026-11-30.** The first draft kept only the test right before applying, since it catches everything the first would. The user restored the plan's first test too: `refuseTyped`, after `signatureEdits` and before `checkProposed`, so text typed in a file while the box is open refuses with `NOT_CURRENT` before cove runs and before the dialog; the same function tests again before applying, for text typed during the check or the dialog. The row typing in `geo.cove` from the box now also runs a cove that leaves a mark, and expects no mark and no dialog; it failed with the dialog shown and the mark left before the first test came back.
- **`CALLABLE` from navigation.js.** navigation.js already has the set of callable kinds; it is exported and reused rather than defined a second time.
- **Code action precedent.** The plan says no code action exists yet; imports.js (editor-unused-imports) now registers one, so the provider follows its shape, with `providedCodeActionKinds`. The test stub keeps imports' provider as `fixer` and the `refactor.rewrite` one as `refactorer`.
- **Messages.** A check that prints no index and no error refuses with `cove found errors in the changed text.`; a check's error is placed as rename's are, `<file>:<line>: <message>`, without a column, since `checkProposed` gives none. A call's count is written `1 argument` in the singular.
- **Scanner.** `listAt` skips comments as well as blanks before the list, as the table's `f /* note */ (` row needs; a `//` comment is flagged while scanning, so a `//` inside a string does not refuse.
- **Tests.** The tests (stub additions, unit cases and the `sig` cases) were written before `signature.js` and failed (module not found). Against the first draft, two cases failed: an implementation bug (the records' lines were read before being set) and a test bug (a default parameter turned the Escape answer `undefined` into the button). A mutation that never counts `self` made the `area` row fail, confirming the part runs. Two rows were added beyond the plan's: a box differing only in blanks applies nothing, and `int a), (int b` is refused as unmatched brackets.
- **Audit round 1, digit separators.** `listAt` read the `'` of a C23 digit separator (`1'000`, which cove's lexer accepts, `lex_number`) as the start of a character literal, so `sum(1'000, 'a', 7)` gave the items `1'000, 'a'` and `7`, and a variadic call was rewritten wrongly with no check to catch it. Invariant restored: the scanner reads the text as cove's lexer does wherever a `,` or bracket could hide, so a list's items are the call's arguments. `SKIPPED` now steps over a preprocessing number (a digit not after an identifier character, then identifier characters, `.` and `'` before one) before trying a literal; its readers are `listAt` alone, whose other cases (strings, `u8'a'`, comments) the number cannot match, since it starts with a digit after no identifier character. A unit row with `1'000` and a character literal failed before the fix.
- **Audit round 1, a preprocessor line in a list, dropped.** The refusal of a list holding a preprocessor line could not be tested as the plan meant it: cove does not parse one as an argument or parameter (`expected an expression, found '#if 1'`), so such a body has no records and `currentIndexes` refuses first. The test is gone; `unsafe` now flags only a `//` comment, and the message, the docs and the decisions file say so. The plan asked for both. A preprocessor line can still stand inside a struct body within a list (the final round's note); joining that list puts `#` mid-line, a syntax error the check refuses, so no wrong edit applies.
- **Audit round 1, untested refusals and notes.** The `sig` fixture gained `nameless` (a prototype without a parameter name), `exported` (with `[[export]]` on the line above), `none(void)` and `third`, called with one argument too many in `uses`, all after the plan's lines so its places stay. New rows: `(void)` shows an empty box and takes a parameter, the `[[export]]` note, the unnamed-parameter and arity refusals, a `//` flag that a `//` in a string does not raise, and text typed in a file while the box is open, which refuses with `NOT_CURRENT` (the stub's box runs a function that opens a dirty `geo.cove` before answering); that row failed with the exactness test removed. All new rows passed against the code otherwise; no source change was needed for them. `No parameter list follows` is tested too, with `int (wrapped)(int v)`, whose name a `)` follows (audit round 2 found it reachable, where this note first said it was not).
- **Audit round 1, `planChange` split.** Its first phase, refusing a name that is not a function or method of the project, is now `functionAt`, so neither function passes the conventions' 30 lines.
- **Final round (3), the checked text, fixed past the audit-round cap: accepted by the user (2026-11-30).** The skill sends a final round's `original` findings to the user. This one is a correctness bug of about 3 lines, so I fixed it and reviewed the fix myself rather than run a fourth round past the cap; the alternative was to stop with it open. `rewriteFile` spliced every list's joined text into the text it hands to the check, also lists the change leaves as they are, so an unchanged call holding a `//` comment had its `)` commented out in the checked text only, and a valid change (a retype) was refused with an error on a line it never touched. Invariant restored: the text checked is exactly the original with the edits applied. A list is spliced only when its text changes, and the edits are the changed lists no other changed list contains, so each edit holds the inner changes it covers and an unchanged list is joined only inside a changed one, whose own `//` flag then refuses it. Only `signatureEdits` calls `rewriteFile`, and its `edits` and `texts` are what the command applies and checks. The fixture gained `retyped`, called as `retyped(1 // one` over two lines; retyping it failed with `expected ')' to close the argument list` before the fix and applies one edit now. The final round's advisories that corrected this branch's own texts were also taken: the decisions file and the round-1 note now say a preprocessor line can stand in a list inside a struct body, and the docs' refusal table lists `No parameter list follows`. Its other advisories are left as they are: a third copy of the identifier pattern (`WORD`), a comment after a parameter's name making it look unnamed, a function name compared with `<` read as a call with type arguments, and `'' has no name.` for an empty item.
- **Manual checks not run.** The plan's manual VS Code checks need VS Code, which this headless run does not have; the stub covers the command, the box's validation, the dialog, the code action and the edits, but not VS Code's own box, dialog, preview or Ctrl+Z.
