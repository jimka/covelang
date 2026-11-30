---
depends-on: [editor-index-gaps, editor-unsaved-buffers, editor-rename]
---

# Editor Extract Variable — Implementation Plan

## Overview

A code action for Cove files in the VS Code extension. **Extract variable** turns a selected expression into `auto value = <expression>;` before its statement and puts `value` where the expression was. After the edit the extension opens VS Code's rename box on the new name, so the user names it with the checks of `editor-rename`. Extract function is a later plan, `editor-extract-function` ([plans/editor-extract-function.md](editor-extract-function.md)), which builds on this one.

What the editor index cannot tell (whether a selection is a whole expression, and where its statement starts) comes from a one-off compiler query: `cove check --extract variable:<begin>:<end>:<file>`, in a new [src/sema/extract.cpp](../src/sema/extract.cpp), which prints the answer or the reason for refusing on stdout. The extension builds the edit from it in a new [editors/vscode/extract.js](../editors/vscode/extract.js), checks the proposed text in both builds with `checkProposed` of [plans/editor-rename.md](editor-rename.md), and applies it. The query reads the editor's unsaved text through `--unsaved` ([plans/editor-unsaved-buffers.md](editor-unsaved-buffers.md)). The driver ([src/main.cpp](../src/main.cpp)) gets the option.

**Size budget (hard).** `src/`: at most **190 code lines** (no blank lines or comments), about 280 in all with the doc comments and blank lines the conventions add. `editors/vscode/`: at most **70 code lines**, about 105 in all. Tests and documents are not counted. The estimate is 181 and 62.[^budget]

---

## Decisions Made by the User

1. Refactorings are refused on symbols declared outside the local project and edit only project files (2026-11-29). Extract edits only the file it is run in, and refuses a file outside the local root (`isLocal` of `editor-rename`).
2. Editor features should work on unsaved buffers too, where possible (2026-11-29). The query and the check of the proposed text both read the open buffers through `--unsaved`.
3. The series covers the navigation gaps, highlights, go to implementation, workspace symbols, call hierarchy, rename, extract function or variable, change signature, remove unused imports and rename or move a module (2026-11-29).
4. Extract variable is a plan of its own; extract function moves to its own later plan, `editor-extract-function` (2026-11-29, accepted the recommendation).
5. Extract variable writes `auto`, not the spelled type (2026-11-29, accepted the recommendation).
6. The default name is `value` (then `value2`, `value3`…), followed by the rename box (2026-11-29, accepted the recommendation).
7. Earlier, settled: no language server, one extension with no dependencies (no npm) (`.agents/ssot/editor-support.md`, `editor-index.md`); one declarator per declaration (`declarators.md`); lowering, multiple return values, `defer`, null-safe access, string literals as `Str` and generics as their area files decide.

Every other choice below is this plan's and may be changed. The brief proposed "a one-off compiler query for rare actions, such as `cove check --query extract <file>:<range>`"; this plan keeps the idea, as an option of `cove check` named after its one use.

---

## Architecture Decisions

### A compiler query answers what the index does not hold

`cove check --extract <kind>:<begin>:<end>:<file>` runs the check as usual and, once name resolution has succeeded, prints the answer for one selection instead of anything else on stdout. `<kind>` is `variable`; `editor-extract-function` adds `function`. `<begin>` and `<end>` are byte offsets from 0 in the file's text as cove reads it, `--unsaved` text included; `<file>` is the file, absolute or relative to the working directory, last so that it may hold `:`. The option follows `--index`: a field of `Options`, a line in `USAGE`, a rule in `check_mode_options`, and a call in `generate_c` beside `write_index`.[^query]

| Request (offsets illustrative) | First line of the answer |
|---|---|
| `variable:812:819:/home/u/ext/source/main.cove`, a whole expression | `variable<TAB>790` |
| the same with a selection that is half an expression | `refuse<TAB>Select a whole expression of a statement.` |
| `variable:5:9:/tmp/other.cove`, a file the build does not load | `refuse<TAB>cove does not load /tmp/other.cove in this build.` |
| `function:780:1004:x.cove` (before `editor-extract-function`) | status 1, `cove: error: '--extract' needs 'variable:<begin>:<end>:<file>'` |

### The extension asks cove only when the user picks the action

The code action provider offers **Extract variable** (kind `refactor.extract.variable`) for every non-empty selection in a Cove file, without running anything. The action carries the command `cove.extractVariable`, which runs the query, builds the edit, checks it and applies it. A refusal shows as an error message (`vscode.window.showErrorMessage`).[^lazy]

### Extract variable writes `auto`

The new declaration is `auto <name> = <selected text>;` (user decision 5). C23 `auto` gives the variable the expression's own type after lvalue conversion, so no conversion happens; `cove check` gives it that type for auto-deref, methods and the index; and a type the frontend cannot see, such as a function-like macro's result, is inferred by the C compiler.[^auto]

| Selected in | Result |
|---|---|
| `total += p.x * i;` (`p.x * i`) | `auto value = p.x * i;` then `total += value;` |
| `n = strlen(s) + 1;` (`strlen(s)`) | `auto value = strlen(s);`, of type `size_t` |
| `x = MAX(a, b) * 2;` (`MAX(a, b)`, a C macro) | `auto value = MAX(a, b);`, typed by the C compiler |

### A whole expression: its first and last tokens are a node's

A selection is extracted only when it spans exactly one expression of the AST. The extension trims blanks off both ends. The query lexes the selection from the enclosing function's `{`: its tokens must start at `<begin>`, end at `<end>` and balance their brackets. The node is the expression, in some statement's own expressions, whose first token starts at `<begin>` and whose last name, literal, operator or member token is the selection's last token that is not a closing bracket. The search goes from each statement's expressions down, outermost first, so a `?.` chain wins over the postfix expression it wraps.[^span]

| Statement | Selection | Result |
|---|---|---|
| `int n = a + b * c;` | `b * c` | the `*` node |
| same | `a + b` | refused: `a + b` is no node (the `+` node ends at `c`) |
| `f((x));` | `(x)` | the parenthesized node |
| same | `x)` | refused: the brackets do not balance |
| `int m = p?.next ?? q;` | `p?.next` | the chain |
| `int s = sizeof(int);` | `sizeof(int)` | refused as no node: `int` is a type's token, not an expression's (a known gap) |

### What extract variable refuses, and where the declaration goes

The checks run in this order; the first that holds refuses with its message.

| Selection | Message |
|---|---|
| outside every function body, or in a function whose body failed to parse | `Select code inside a function body that parses.` |
| no whole expression (above), or one inside a type or a designator | `Select a whole expression of a statement.` |
| of type `void` (`p.grow(1)`) | `The expression has no value.` |
| a call of a function with a return type list | `A call that returns several values can only be destructured (spec 6.4).` |
| of array type (`buf`) | `An array would become a pointer in a variable.` |
| of function type (`twice`, not called) | `A function would become a function pointer in a variable.` |
| a string literal that converts to `Str` where it stands (`width("ab")`) | `This string literal becomes a Str only where it is written (spec 7.7).` |
| right of `&&`, `\|\|`, `??` or `,`, a branch of `?:`, or inside a `?.` chain | `The expression runs only in some cases, or after another part of its statement, so it cannot run first.` |
| inside `sizeof`, `alignof` or `_Generic` | `The expression is not evaluated here (sizeof, alignof, _Generic).` |
| the left of `=` or a compound assignment, the operand of `&`, `++` or `--`, or the object of a `.` that does not auto-deref | `The expression is changed or its address taken here; a variable would hold a copy.` |
| a loop's condition, or a `for`'s third clause | `The expression runs on every iteration of its loop.` |
| a `case` value | `A case value must stay a constant.` |
| the initializer of a `static`, `thread_local` or `constexpr` declaration | `The initializer of a static, thread_local or constexpr object must stay a constant.` |
| inside a deferred statement | `The expression is in a deferred statement, which runs later (spec 7.12).` |
| in a statement that is the body of `if`, `else`, a loop or a `switch` without braces | `Put the statement in braces first.` |

Otherwise the answer is `variable` and the offset of the **statement** to insert before: the statement holding the expression in its own expressions (an expression statement, a declaration, a destructuring, `return`, the condition of `if` or `switch`), or the `for` when it is the `for`'s first clause. That statement is an item of a block or the statement of a label, `case` or `default`. The extension inserts `auto <name> = <selected text>;`, a newline and the statement line's leading blanks at that offset. The rest of the statement keeps its place: after a label the declaration follows the label, which C23 allows.[^insert]

| Before | After |
|---|---|
| `    total += p.x * i;` | `    auto value = p.x * i;` / `    total += value;` |
| `    for (int i = n * 2; i > 0; i--) {` (`n * 2`) | `    auto value = n * 2;` / `    for (int i = value; i > 0; i--) {` |
| `    case 1: y = f(a);` (`f(a)`) | `    case 1: auto value = f(a);` / `    y = value;` |

Only the selection is replaced, not other occurrences of the same text.[^one-occurrence]

### A fresh name, then the rename box

The new variable is named `value`; when that word occurs in the file, `value2`, `value3` and so on (user decision 6). After applying the edit, the extension puts the cursor on the new name at the place of the replaced selection and runs `editor.action.rename`, so the user types the real name and rename's checks apply.[^fresh]

| File holds | Variable name |
|---|---|
| no word `value` (most files) | `value` |
| a field `value` and a local `value2` | `value3` |

### The proposed text is checked in both builds before the edit

The extension splices the edit into the document's text and runs `checkProposed(targetsOf(file), texts)` of `editor-rename`. It refuses with cove's first error when a build prints no index, and with the first error that `newErrors(errors, m => m)` reports. With `[[inline]] int t = twice(2);` and `twice(2)` selected, the query accepts, and the check refuses with `'[[inline]]' statement calls no Cove function it can inline (spec 7.5)`.[^verify]

### Extract splices offsets; rename's `proposedTexts` stays single-line

Extract computes the proposed text with offsets in the document's text, not with `proposedTexts`, and builds its `vscode.WorkspaceEdit` itself. `proposedTexts`, `moved` and `workspaceEdit` stay as `editor-rename` wrote them.[^splice]

### Placement of the code

The query lives in `src/sema/extract.cpp`, with `write_extract` declared in `src/sema/extract.h`, beside `index.cpp`, which reads the same checked AST. The extension's part is `extract.js`, registered in `extension.js`; it imports `checkTarget`, `checkWith` and `targetsOf` from `check.js`, and `isLocal`, `checkProposed` and `newErrors` from `refactor.js`. `editor-extract-function` adds its query to `extract.cpp` and its command to `extract.js`, reusing the shared parts this plan writes.

---

## Public API

Command line (`USAGE` and docs/build.md):

```text
--extract K:B:E:FILE  check: print what extracting bytes B to E of FILE as K (variable) needs (docs/build.md)
```

`cove check --extract` prints no index and rejects `--index` beside it: `'--extract' replaces '--index'`. Outside `cove check`: `'--extract' belongs to 'cove check'`. The exit status is the check's.

The answer (docs/build.md, The extract query), tab-separated lines on stdout; this plan prints exactly one line:

| Line | Fields |
|---|---|
| `refuse` | the message |
| `variable` | the offset of the statement the declaration goes before |

C++ (`src/sema/extract.h`):

```cpp
/**
 * Answer `cove check --extract` (docs/build.md, The extract query): what extracting a selection needs, or why it
 * cannot be done, in tab-separated lines.
 *
 * @param request - `<kind>:<begin>:<end>:<file>`, the kind `variable`, the offsets in bytes from 0.
 * @returns false after reporting a malformed request.
 */
bool write_extract(const Program &program, const std::string &request, std::ostream &out);
```

`src/main.cpp`: `std::string Options::extract`, with a doc comment like `Options::index`'s; `generate_c` takes `const std::string &extract` after `index`.

Extension (`editors/vscode/`):

```js
// extract.js, exported
function registerExtract(context)                 // the code action provider and the command cove.extractVariable (uri, range)
async function extractVariable(document, range)   // throws an Error with the refusal; the command shows it
function freshName(texts, base)                   // base, base2, …: the first that is no word of any of texts
```

---

## Internal Structure

**Operands and spans** (`extract.cpp`, anonymous namespace). One function lists an expression's operands with how each is evaluated; the span, the search and nothing else use it.

```cpp
/** How an operand is evaluated relative to its expression, from the least to the most restrictive. */
enum class Edge : uint8_t { Plain, Later, Unevaluated };

/** Call f(operand, edge) for each operand of `e`, initializer items included. */
template <typename F>
void for_operands(const Expr *e, F &&f) {
    bool unevaluated = e->kind == ExprKind::SizeofExpr || e->kind == ExprKind::SizeofType ||
                       e->kind == ExprKind::AlignofType || e->kind == ExprKind::Generic;
    bool right_later = (e->kind == ExprKind::Binary && (e->op == "&&" || e->op == "||")) ||
                       e->kind == ExprKind::Coalesce || e->kind == ExprKind::Comma || e->kind == ExprKind::Conditional;
    auto edge = [&](bool later) { return unevaluated ? Edge::Unevaluated : later ? Edge::Later : Edge::Plain; };
    // cond (Conditional's condition), then lhs (a branch of ?:, a chain's postfix expression), rhs, args, init, assocs
    ...
}

/** The offsets of the first token of `e` and of its last name, literal, operator or member token. */
struct Span { uint32_t first; uint32_t last; bool operator==(const Span &) const = default; };
Span span(const Expr *e);  // own loc; member.loc for a Member, the last segment for a Name; min and max over operands

/** Where find_selected found the selection: the node, its parent, and the most restrictive edge on the way. */
struct Found { const Expr *expr = nullptr; const Expr *parent = nullptr; Edge edge = Edge::Plain; };

void find_selected(const Expr *e, Span want, Edge edge, const Expr *parent, Found &found) {
    Span s = span(e);
    if (found.expr != nullptr || want.first < s.first || s.last < want.last) {
        return;
    }
    if (s == want) {
        found = {e, parent, edge};
        return;
    }
    for_operands(e, [&](const Expr *operand, Edge to) { find_selected(operand, want, std::max(edge, to), e, found); });
}
```

**The selection's last token** (`last_operand`): `Lexer lexer(*module.file, body_open)` from the enclosing function's `{`, skipping tokens before `begin`. The first token kept must start at `begin`, none may reach past `end`, the bracket depth (`(`, `[`, `{` up; `)`, `]`, `}` down) never goes below 0 and ends at 0, and the last token must end at `end`. It returns the offset of the last token that is not a closing bracket, else `NONE` (`UINT32_MAX`). Lexing starts at the `{` because it is a token's start, which `begin` may not be.

**Statements** (`walk`, `for_roots`): `walk(stmt, path, f)` calls `f(stmt, path)`, then walks `items`, `init`, `body` and `else_body` with `stmt` pushed on `path`. `for_roots(stmt, f)` calls `f` with `expr`, `inc` and each expression of the initializer of `decl->decls.front()` (`for_initializer` flattens brace lists).

**The enclosing function** (`enclosing_function`): every function definition at file scope or in an impl whose body's `{` comes before `begin` and whose `}` is at or after `end`; it returns the `Decl` and its `ImplDecl` (null at file scope), or nulls. Extract variable reads only the `Decl`; `editor-extract-function` refuses on the `ImplDecl`.

**Extract variable** (`write_variable`): `enclosing_function`; `last_operand`; `walk` the body, and for each root `find_selected(root, {begin, last}, Edge::Plain, nullptr, found)`, keeping the statement, its `path` and the root at the first find; then `variable_refusal` in the order of the refusal table; the statement to insert before is the holder, or `path.back()` when that is a `for` whose `init` is the holder, and its parent (the next entry of `path`) must be a `Compound`, or a `Label`, `Case` or `Default` whose `body` it is.

**The extension** (`extract.js`):

```js
const byteOf = (text, at) => Buffer.byteLength(text.slice(0, at));    // UTF-16 offset -> byte offset
const charOf = (text, byte) => Buffer.from(text).subarray(0, byte).toString().length;

// query(document, kind, start, end): isLocal, else refuse with 'Extract edits only files of this project.';
// vscode.workspace.isTrusted, else refuse with 'Extract runs cove, which waits until the workspace is trusted.'; spawn
// through checkWith with the target of checkTarget(file), `--index` left out of its args, plus
// `--extract kind:byteOf(start):byteOf(end):file`; status 2 refuses with 'This cove does not know --extract; point
// cove.path at a cove built with the extension.'; a changed document.version refuses with 'The text changed while cove
// read it: try again.'; a `refuse` line refuses with its message; no line of kind `kind` refuses with cove's first
// stderr line; else { text, lines }.

// apply(document, edits, at): edits [{ start, end, text }] in UTF-16 offsets, ascending, not overlapping;
// proposed = edits applied from the last; for each result of checkProposed(targetsOf(file), Map(file -> proposed)):
// index null -> refuse with the first error; newErrors(errors, m => m)[0] -> refuse with it; then a WorkspaceEdit of
// edit.replace per edit, vscode.workspace.applyEdit, and, when the active editor shows the document, its selection at
// document.positionAt(at) and executeCommand('editor.action.rename').
```

`query` and `apply` take a list of edits and a `kind` so that `editor-extract-function` reuses them unchanged.

`extractVariable`: trim the range's blanks; `query(…, 'variable', …)`; `insert = charOf(text, offset)`; `name = freshName([text], 'value')`; `declaration = 'auto ' + name + ' = ' + text.slice(start, end) + ';\n' + <leading blanks of the insert's line>`; one edit `{ start: insert, end, text: declaration + text.slice(insert, start) + name }`; the rename at `start + declaration.length`.

---

## Ordered Implementation Steps

Work in the worktree. Plans `editor-index-gaps`, `editor-unsaved-buffers` and `editor-rename` are implemented first (frontmatter). Numbers in brackets are each step's estimated share of the budget (code lines).

1. **The driver** [12].
    - `src/main.cpp`: the `USAGE` line of [Public API](#public-api) after `--index` (line 69); `std::string extract;` in `Options` after `index` (line 157), with a doc comment; `--extract` in `takes_value` (line 226) and `else if (option == "--extract") { opts.extract = value; }` in `take_option_value` beside `--filter` (line 199); in `check_mode_options` after the `--index` rule (line 294): `else if (!opts.extract.empty() && opts.command != "check") { message = "'--extract' belongs to 'cove check'"; } else if (!opts.extract.empty() && opts.index) { message = "'--extract' replaces '--index'"; }`.
    - `generate_c` (line 441): a parameter `const std::string &extract` after `index`, documented; in place of the `write_index` call (line 469): `if (resolved && !extract.empty()) { ok = cove::write_extract(program, extract, std::cout) && ok; } else if (index && resolved) { cove::write_index(program, std::cout); }`. Pass `opts.extract` at the three call sites (lines 482, 592, 633). Include `sema/extract.h`.
    - Check: `grep -n 'extract' src/main.cpp` shows the usage line, the field, both option lines, the two rules, the parameter, the call and three call sites.
2. **`src/sema/extract.h` and the shared part of `src/sema/extract.cpp`** [114]: both files with the license header; the header declares `write_extract` as [Public API](#public-api) gives it.
    - In `extract.cpp`'s anonymous namespace: `Edge`, `Span`, `Found`, `for_initializer`, `for_operands`, `span`, `find_selected`, `last_operand`, `walk`, `for_roots`, `enclosing_function`, and `refuse(out, message)`, printing `refuse\t<message>\n`.
    - `write_extract`: split the request at its first three `:` (`std::from_chars` for the offsets); a kind other than `variable`, or a bad number, reports `'--extract' needs 'variable:<begin>:<end>:<file>'` with `error_general` and returns false. Find the module whose `file->path` is `std::filesystem::equivalent` to the file; none refuses with `cove does not load <file> in this build.`; `end` past the text's size, or below `begin`, refuses with `Select code inside a function body that parses.`. Call `write_variable`; return true.
    - Check: `grep -c 'ExprKind::' src/sema/extract.cpp` is above zero; the compiler builds in the implementer's own run, alone.
3. **`write_variable`** [55], as [Internal Structure](#internal-structure) says, with the checks of the refusal table in `variable_refusal`, with the messages of the refusal table written as string literals where they are used, and `variable\t<offset>\n` at the end.
4. **Compiler tests** (`tests/project/test_extract.sh`, new): the license header, `source "$(dirname "$0")/lib.sh"`, a comment on what it tests, the fixture of [Expected Behaviour](#expected-behaviour) written with a heredoc, and helpers `at TEXT` (`grep -bo -F -- "$1" source/main.cove | head -1 | cut -d: -f1`) and `ask KIND BEGIN END` (`"$COVE" check --extract "$1:$2:$3:$PWD/source/main.cove" | tr '\t' '|'`). Assert every row of the query table of Expected Behaviour with `prints`, and the option errors with `fails`.
5. **`extract.js` and its registration** [62].
    - New file with the license header and a module comment. `registerExtract`: `vscode.languages.registerCodeActionsProvider({ language: 'cove', scheme: 'file' }, { provideCodeActions }, { providedCodeActionKinds: [vscode.CodeActionKind.RefactorExtract] })`, where `provideCodeActions(document, range)` returns `[]` for an empty range and else one `vscode.CodeAction` (title `Extract variable`, kind `RefactorExtract.append('variable')`) whose `command` is `{ command: 'cove.extractVariable', title, arguments: [document.uri, range] }`; and `vscode.commands.registerCommand('cove.extractVariable', …)`, finding the open document of the URI and calling `extractVariable` inside `try`, a caught `Error` going to `vscode.window.showErrorMessage(error.message)`. Everything pushed on `context.subscriptions`.
    - `byteOf`, `charOf`, `freshName` (the word test of `editor-rename`'s `preprocessorWords`: `(?<![\w\u{80}-\u{10FFFF}])name(?![\w\u{80}-\u{10FFFF}])` with the `u` flag), `query`, `apply`, `extractVariable`, as [Internal Structure](#internal-structure) gives them.
    - `editors/vscode/extension.js`: `const { registerExtract } = require('./extract');` and `registerExtract(context);` after `registerRename`.
    - `editors/vscode/package.json`: the `description` adds "extract variable" after "rename".
    - Check: `node --check editors/vscode/extract.js editors/vscode/extension.js`.
6. **Extension tests** (`tests/project/test_vscode.sh`, inside the node script after rename's part).
    - The stub: `CodeAction` and `CodeActionKind` (`RefactorExtract` with an `append` that joins with `.`), `languages.registerCodeActionsProvider` keeping the provider, `commands.registerCommand` keeping each handler and `commands.executeCommand` recording its arguments, `window.showErrorMessage` recording messages, `window.activeTextEditor` settable, `workspace.applyEdit` recording the `WorkspaceEdit` and returning true, and documents with `getText`, `offsetAt`, `positionAt` and `version` (the `document()` helper of `editor-unsaved-buffers`, with those added).
    - Write the fixture project `ext` of [Expected Behaviour](#expected-behaviour) and assert each case of "The extension", with the real `cove` of `$COVE`.
7. **User documents.**
    - `docs/editors.md`: the opening paragraph lists extracting a variable; a section **Extracting a variable** after rename's "Renaming": select, then the light bulb, Ctrl+. or Refactor… (Ctrl+Shift+R); what the action writes, with a before and after `cove` fragment; that it writes `auto` and why in one sentence; the refusals as a short list; the check of both builds before the edit; the rename box that follows; a Limits bullet for the gaps of step 8.
    - `docs/build.md`: an Options row `| --extract K:B:E:FILE | cove check only: print what extracting bytes B to E of FILE as K (variable) needs, instead of the index ([The extract query](#the-extract-query)) |` after `--index`; a section **The extract query** after "The editor index": the request, that the answer replaces the index and comes once name resolution has succeeded, the two line kinds of [Public API](#public-api), and that the refusals are messages meant for a person, not a list to match.
8. **Project documents.**
    - `ARCHITECTURE.md` item 7: `--extract` (`Options::extract`, `check_mode_options`, `generate_c`'s `extract`) and a sentence on `write_extract` in `src/sema/extract.cpp`: `last_operand` and `find_selected` over `for_operands` and `span`, `walk` and `for_roots`, `enclosing_function`, `write_variable`'s statement and refusals. Item 9: `extract.js` (the code action provider and command, `query` over `checkWith`, `apply` over `checkProposed` and `newErrors`, `freshName`, the rename box after).
    - `CLAUDE.md`, Architecture: item 7 "`cove check` and its `--index`" becomes "`cove check`, its `--index` and `--extract`"; item 9 "fed by `cove check --index`" becomes "fed by `cove check --index` and `--extract`".
    - `.agents/ssot/editor-refactoring.md` (created by `editor-rename`): Decisions gain user decisions 4 to 6, dated 2026-11-29; Plan choices gain one clause per Architecture Decision above, marked as this plan's; Known gaps gain: a selection `last_operand` cannot match although it is an expression (`sizeof(T)`, `alignof(T)`, a literal of several pieces, a name with type arguments and no call, an expression in a type or designator); an expression naming the variable its own declaration declares (`int n = f(n);`) moves before it and names an outer one or none; a bit-field read into `auto` follows the C compiler's rule; the query checks one build.
    - `.agents/ssot/README.md`: the Editor refactoring line gains "; extract variable (`auto`, named `value`) from a `cove check --extract` query, checked in both builds, then renamed".
9. **Verify** as [Verification](#verification) says.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Create | `src/sema/extract.h` |
| Create | `src/sema/extract.cpp` |
| Modify | `src/main.cpp` |
| Create | `editors/vscode/extract.js` |
| Modify | `editors/vscode/extension.js` |
| Modify | `editors/vscode/package.json` |
| Create | `tests/project/test_extract.sh` |
| Modify | `tests/project/test_vscode.sh` |
| Modify | `docs/editors.md` |
| Modify | `docs/build.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `CLAUDE.md` |
| Modify | `.agents/ssot/editor-refactoring.md` |
| Modify | `.agents/ssot/README.md` |

---

## Expected Behaviour

The fixture, a project `ext` (`cove.project`: `[project]`, `name = "ext"`), `source/main.cove`; `cove check` passes it with no diagnostic (checked with `build/release/cove` on 2026-11-29). `editor-extract-function` reuses it unchanged, which is why it holds a `break` and the `// end` comments:

```cove
import std::libc::io;
import std::string { Str };

struct Point {
    int x;
    int y;
}

impl Point {
    int area() const {
        int w = self.x;
        int h = self.y;
        return w * h;
    }

    void grow(int by) {
        self.x += by;
        self.y += by;
    } // end grow
}

size_t width(Str s) {
    return s.len;
}

T first<T>(T a, T b) {
    return a;
}

int twice(int v) {
    return 2 * v;
}

int main() {
    Point p = { 2, 3 };
    int total = 0;
    char buf[16];
    for (int i = 0; i < 3; i++) {
        total += p.x * i;
        if (total > 4) {
            break;
        }
    }
    if (total > 100)
        total = p.y * 2;
    p.grow(1);
    io::snprintf(buf, sizeof buf, "%d", total);
    [[inline]] int t = twice(2);
    io::printf("%s %d\n", buf, p.area() + (int)width("ab") + first<int>(t, 0));
    return total > 0 && p.y > 1 ? 0 : (int)sizeof(p.x * 2);
} // end main
```

Every quoted text below occurs once in the file. `at(T)` is the byte offset of `T`; a selection named by its text runs from `at(T)` to `at(T) + length(T)`.

**The query** (test_extract; `|` for each tab):

| Selection | Answer |
|---|---|
| `p.x * i` | `variable\|at(total += p.x)` |
| `w * h` | `variable\|at(return w * h)` |
| `p.area() + (int)width("ab")` | `variable\|at(io::printf)` |
| `first<int>(t, 0)` | `variable\|at(io::printf)` |
| `a` of `return a;` (from `at(return a;) + 7`) | `variable\|at(return a;)` |
| `twice(2)` | `variable\|at([[inline]])` |
| `p.area() + (int)width` | `refuse\|Select a whole expression of a statement.` |
| `"ab"` | `refuse\|This string literal becomes a Str only where it is written (spec 7.7).` |
| `p.y > 1` | `refuse\|The expression runs only in some cases, …` |
| `i < 3` | `refuse\|The expression runs on every iteration of its loop.` |
| `total` of `total += p.x` (5 bytes from `at(total += p.x)`) | `refuse\|The expression is changed or its address taken here; …` |
| `buf` of `buf, sizeof` (3 bytes) | `refuse\|An array would become a pointer in a variable.` |
| `p.x * 2` | `refuse\|The expression is not evaluated here (sizeof, alignof, _Generic).` |
| `p.y * 2` | `refuse\|Put the statement in braces first.` |
| `p.grow(1)` | `refuse\|The expression has no value.` |
| `int x;` (the field) | `refuse\|Select code inside a function body that parses.` |

Also (test_extract): `--extract variable:1:2:/tmp/none.cove` gives `refuse|cove does not load /tmp/none.cove in this build.`; `--extract function:1:2:x` fails with `'--extract' needs 'variable:<begin>:<end>:<file>'`; `cove emit --extract …` fails with `'--extract' belongs to 'cove check'`; `cove check --index --extract …` fails with `'--extract' replaces '--index'`.

**The extension** (test_vscode, with the fixture and the real `cove`):

- `provideCodeActions` with an empty range gives `[]`; with a selection, one action of kind `refactor.extract.variable`.
- Extract variable of `p.x * i`: one replace, from `at(total += p.x)` to the selection's end, with `auto value = p.x * i;\n        total += value`; then `editor.action.rename` with the editor's selection at `value` of `total += value`.
- Extract variable of `twice(2)`: no edit; the error message contains `'[[inline]]' statement calls no Cove function it can inline`.
- Extract variable of `"ab"`: no edit; the message of the query.
- `freshName(['int value; int value2;'], 'value')` is `value3`; `freshName(['x'], 'value')` is `value`.
- With `vscode.workspace.isTrusted` false, Extract variable refuses with a message containing `trusted`.

**Manual** (VS Code with `make vscode`'s package and a release `cove`): select an expression, Ctrl+. offers Extract variable; it inserts the declaration and opens the rename box; typing a name and Enter renames it; Ctrl+Z undoes the rename, then the extraction. Extract variable in an unsaved buffer works and leaves the file unsaved.

---

## Verification

- `node --check` on every changed `.js` file (also part of `test_vscode.sh`).
- The compiler and the tests run in the implementer's session, one heavy run at a time: `make` (the clang-tidy gate, ASan and UBSan), then `make test` only through the memory-guarded wrapper (`guarded-test.sh <worktree> <log>` from `/home/jika/.claude/projects/-home-jika-cpp-covelang/memory/guarded-test-runs.md`, recreated in the scratchpad if missing, run with `run_in_background`). It covers `test_extract.sh`, `test_vscode.sh`, the documents' code blocks and `mkdocs build --strict`.
- Budget: `git diff <base> -- src/ | grep '^+' | grep -v '^+++' | grep -vE '^\+\s*(//|/\*|\*|$)' | wc -l`, minus the same count of `^-` lines, at most 190, `<base>` being the commit with the three earlier plans that this branch starts from; the same over `editors/vscode/*.js` at most 70. Past the budget by more than a few lines, stop and report rather than trim by cleverness.
- `make vscode`, then the manual checks of [Expected Behaviour](#expected-behaviour).

---

## Documentation Impact

- `docs/editors.md`: the opening paragraph, a section "Extracting a variable", a Limits bullet.
- `docs/build.md`: the `--extract` option row and the section "The extract query".
- No spec, tour, rationale, README, `from-c.md` or `docs/std/` change: the language and std do not change, and the README's table already sends editor questions to `docs/editors.md`.
- `ARCHITECTURE.md` items 7 and 9; `CLAUDE.md`'s Architecture items 7 and 9; `.agents/ssot/editor-refactoring.md` and its line in `.agents/ssot/README.md`.

---

## What This Plan Needs From the Earlier Plans

All of it is in those plans as drafted:

- `editor-rename` (What Later Plans May Rely On): `isLocal(file, target)` for user decision 1; `checkWith(target, texts)` to run the query with the open buffers on stdin, called with a copy of the target whose `args` replace `--index` by `--extract …`; `checkProposed(targets, texts)` and `newErrors(errors, rewrite)` for the check before the edit; and its rename provider, which `editor.action.rename` reaches after the edit.
- `editor-unsaved-buffers`: `cove check --unsaved`, so the query's offsets and the proposed text's check are those of the buffers.
- `editor-index-gaps`: `targetsOf(file)`.

`currentIndexes` and the exactness rule are not needed: the query reads the document's text itself, and a changed `document.version` refuses.

---

## Potential Challenges

- **A lexer error from a bad start**: `Lexer` throws `FatalError` on a string without its quote, which a start inside a literal could meet; `last_operand` starts at the function's `{`, never at `begin`.
- **Discarded parse nodes**: `find_selected` searches down from statements, so a node the parser made and dropped is never found.
- **Offsets after an edit during the query**: the query takes about as long as a check; `document.version` is compared after it, and the user tries again.
- **Three checks per action**: the query, then one check per build of the proposed text; with a release `cove` about 0.1 to 0.3 s each on a mid-size project (`editor-unsaved-buffers`, Addendum). `docs/editors.md` already recommends a release build.
- **Touching edits**: the insertion and the replacement are one edit, since they may touch.
- **clang-tidy's function size** on `write_variable`: keep it under about 40 lines by moving the refusal checks into `variable_refusal`.
- **The rename box after the edit** runs `editor-rename`'s `currentIndexes`, which checks both builds again before the box opens; that is the cost of naming through rename.

---

## Critical Files

- [src/sema/index.cpp](../src/sema/index.cpp): `write_index` (line 542), the precedent for a query over the checked AST that prints tab-separated lines, and how it reads `Ast::all`.
- [src/main.cpp](../src/main.cpp): `USAGE` (line 69), `Options` (line 157), `take_option_value` (line 164), `check_mode_options` (line 294), `generate_c` (lines 441-474); `--index` is the precedent for a check-only option.
- [src/parse/ast.h](../src/parse/ast.h): `DeclGroup`, `ImplDecl`, `Expr` (line 557, `str_literal`, `auto_derefs`), `Stmt` (line 686), `STORAGE_*`.
- [src/parse/parse_expr.cpp](../src/parse/parse_expr.cpp): which token each expression's `loc` is (an operator's for binary forms, `(` for a call, a cast and a compound literal, `?.` for a chain).
- [src/lex/lexer.h](../src/lex/lexer.h): `Lexer(file, start_offset)`, `Token::is`.
- [src/sema/types.h](../src/sema/types.h): `SemKind`, `is_void`.
- [editors/vscode/check.js](../editors/vscode/check.js) and the rename plan's `refactor.js` and `rename.js`: `checkWith`, `checkProposed`, `newErrors`, `isLocal`, how a refusal is an `Error`.
- [tests/project/test_index.sh](../tests/project/test_index.sh) and [tests/project/test_vscode.sh](../tests/project/test_vscode.sh): fixture style and the VS Code stub.
- `docs/spec.md` 4.4 (`?.` and `??`), 6.4, 7.4, 7.7, 7.12.

---

## Non-Goals

- **Extract function**: the later plan `editor-extract-function` (user decision 4).
- **Replacing every occurrence** of the extracted expression, and extracting from a loop's condition.
- **Spelling the variable's type** instead of `auto` (user decision 5).[^auto]
- **Extract constant, inline variable**: not asked for.
- **Edits outside the current file** (user decision 1).

---

## Notes

[^budget]: Estimated shares in code lines. `src/`: driver 12; the shared part of `extract.cpp` 114 (structs 12, `for_initializer` 8, `for_operands` 14, `span` 9, `find_selected` 9, `last_operand` 17, `walk` and `for_roots` 15, `enclosing_function` 14, `write_extract` 16); `write_variable` and `variable_refusal` 55; 181 in all. `editors/vscode/`: registration 11, `byteOf` and `charOf` 2, `freshName` 6, `query` 16, `apply` 16, `extractVariable` 9, `extension.js` 2; 62 in all. The combined extract plan estimated about 170 and 55 for extract variable; listing the shared part in full gives 181, since that plan's step 3 named 70 for a part its own breakdown summed to 116. Precedents: the editor index took about 290 code lines in all, completion 120, `editor-rename` budgets 160 in the extension, `editor-unsaved-buffers` 45 and 40.

[^query]: The index cannot answer: it has records for names, not the extent of expressions or the statements around them. Growing it with every expression's span and every statement would multiply its size (7.6 MB for 40,000 lines already) for a rare action. A language server was ruled out by the user. A one-off query reuses the whole check, reads the AST once and prints a line, at the cost of one check per action. `--index` is the precedent for a check-only option that prints on stdout; no earlier code answers a question about a selection, so the AST search is a new pattern, justified by the absence of any comparable query. `--extract` replaces the index rather than adding to it, since the extension needs only the answer and the index costs tens of milliseconds to print and parse. The `<kind>:` field stays although only `variable` exists, so that `editor-extract-function` adds `function` without changing the option; it costs one comparison.

[^lazy]: VS Code asks for code actions on every selection change, to decide whether to show the light bulb. Running a check each time would start a process per cursor move. Offering the action on any selection costs nothing, and the work happens once, when the user picks it. `CodeAction.disabled` with a reason would need the query up front. A refusal then comes after the pick, as VS Code's own extension for TypeScript does for some refactorings.

[^auto]: The user accepted `auto` on 2026-11-29. Cove's semantic types resolve typedefs (`src/sema/types.h:29`), so the spelling cove knows loses them: checked with `build/release/cove check --index` on 2026-11-29, `auto w = width("hi");` with `size_t width(Str s)` gives the detail `unsigned long`, and a `FILE *` value would spell glibc's `struct _IO_FILE *`. Writing `unsigned long` where the code says `size_t` changes what the code means on a platform where they differ, and a value of a type the frontend cannot see (a function-like macro's result, spec 2.4) could not be spelled at all. The lowering decision (`.agents/ssot/lowering.md`) allows `auto` "for a value that needs no conversion", which an initializer of the expression's own type is. Effect on the most common case: selecting `p.x * 2` in `int area = p.x * 2 + 1;` gives `auto value = p.x * 2;`, not `int value = p.x * 2;`; a user who prefers the type writes it over `auto`. Cove programs need gcc 13 or clang 18 for C23 `auto` already (`multiple-return-values.md`, Known gaps).

[^span]: Expressions record one place, their operator's for binary forms (`src/parse/parse_expr.cpp`), and no end. The first token of a node is the smallest place in its subtree, and its last token that is not a closing bracket is the largest, counting a member's name and a qualified name's last segment. Brackets after it can only close brackets the node opened, since the selection balances them; so a selection that starts at a node's first token, balances, and ends with closing brackets after that node's last such token is exactly the node. Recording an end on every expression in the parser was rejected: about twelve creation sites in the parser for an editor feature, against a lexer pass in the query. Searching down from statements rather than over `Ast::all<Expr>` skips nodes the parser dropped and gives the parent and the evaluation context on the way.

[^insert]: Moving an expression to just before its statement keeps its meaning when every part of the statement that runs before it in C still may: operands of `+`, a call's arguments and an assignment's two sides are unsequenced or indeterminately sequenced (C23 6.5), so running the expression first is one order C allows. The right of `&&`, `||`, `??` and `,`, a branch of `?:` and the rest of a `?.` chain run after another part or not at all, and operands of `sizeof`, `alignof` and `_Generic` do not run; those are refused. A loop's condition and third clause run on each iteration, and an object changed or addressed would be copied, so those are refused too. A declaration after a label is allowed in C23, so a labelled statement keeps its label on the new first line, and a `goto` to it runs the declaration. Jumping past the new declaration into its scope is allowed for a type that is not variably modified. A static initializer must be a constant expression, which a variable is not.

[^one-occurrence]: Replacing other occurrences needs proof that each gives the same value at its place, with nothing in between changing what it reads; that is the analysis this plan avoids. It can be a second action later.

[^fresh]: The user accepted the default name and the rename box on 2026-11-29. A name that occurs nowhere in the file cannot bind anything the file already names, so the edit moves no binding, and the user's real name then goes through rename's checks, which find clashes from the proposed text in both builds. A local is reachable only in its file, so the file alone is searched. Asking for the name first, with an input box, was rejected: it would duplicate rename's validation and clash checks, and VS Code's other languages extract with a default name and then rename.

[^verify]: The query rules out what changes meaning silently; the check of the proposed text catches what cove reports as an error in the result, such as an `[[inline]]` statement left with no Cove call, in both builds, as rename does. Edits are not applied when either finds a problem. With no binding moved (a fresh name), rename's rules 3 and 4 are not needed here.

[^splice]: `proposedTexts` takes one-line edits and its `moved` shifts columns on a line, which rename needs for its binding rules. Extract replaces a range that may span lines and inserts a line, and compares no places between the two texts, so the proposed text is all it needs; splicing the document's text by offsets gives it in one expression. Extending `moved` to shift lines, as `editor-rename` foresaw, would add code nothing reads.

---

## Implementation Notes

- **Budget, over: accepted by the user (2026-11-30).** By the Verification formula, counted against the start point `feature/editor-change-signature` (d737a57), `src/` grew by 268 code lines against the plan's 190, and `editors/vscode/*.js` by 96 against its 70 (258 and 91 before audit round 1's fixes, 265 before the `[[inline]]` refusal the user asked for, below). `src/`: `extract.cpp` 249, `extract.h` 7, `main.cpp` +12 net. `editors/vscode/`: `extract.js` 94, `extension.js` 2, `rename.js` 0 net (`wordOf` exported). 49 of `extract.cpp`'s lines and 14 of `extract.js`'s are closing braces and brackets that the conventions' always-braced blocks give, which the plan's per-piece estimates did not count, as the earlier editor plans' notes found for theirs; without them `src/` is at 216 and the extension at 82. The rest is spread over the pieces: the refusal table with its predicates (`variable_refusal`, about 40 against the 55 for it and `write_variable` together), `last_operand` (17, as estimated), and `write_extract` with `read_offset` (about 25 against 16). Trimmed without dropping behaviour: `for_operands` became `operands`, returning the list both callers loop over, and `query`'s two refusals before cove runs share one test. Getting to the budget would mean dropping refusals the plan's table requires, which I did not do.
- **Codebase drift, adapted.** `generate_c` has a fourth caller, `cove run` on a file (`build_and_run`), which passes an empty request (`{}`); the plan named three. The plan's line numbers in `src/main.cpp` have moved; the places are the ones it describes.
- **`operands` for `for_operands`.** The plan's `for_operands(e, f)` calls a function per operand; `operands(e)` returns the operands with their `Edge`, nulls removed, which `span` and `find_selected` loop over. Same operands, same edges.
- **Braces.** The plan requires the inserted-before statement's parent to be a `Compound`, or a `Label`, `Case` or `Default` whose body it is. `variable_refusal` skips every label, `case` and `default` around it and requires the first other statement to be a `Compound`, so `if (x) L: y = f(a);` is refused rather than given a declaration inside the unbraced body, which would change what the `if` runs.
- **`freshName` reuses rename.js's `wordOf`.** The plan describes the same pattern ("the word test of `editor-rename`'s `preprocessorWords`"); rename.js now exports `wordOf` and `freshName` calls it, rather than writing the pattern a second time. rename.js is not in the plan's file table; its change is the export only.
- **Messages.** A new error of the check of the edited text is shown as change signature's are, `<file>:<line>: <message>`, the file relative to the target's directory; a check that prints no index and no error refuses with `cove found errors in the extracted text.`; a query with no answer and an empty stderr refuses with `cove gave no answer (status N).`
- **An `[[inline]]` statement is refused: user decision 2026-11-30.** A statement's place is after its attributes unless it is a declaration (`parse_statement` reads them first), so in `[[inline]] x = f(1);` the first draft put the declaration between the attribute and the statement, a known gap the plan did not list. The user ruled that extracting from a statement marked `[[inline]]`, a declaration or not, is refused, since it could change which calls are inlined: `variable_refusal` refuses it after the deferred statement's row, with the message `The statement is marked '[[inline]]': extracting from it could change which calls are inlined (spec 7.5).` The gap is gone from the decisions file and the editors page's Limits, and the plan's `[[inline]] int t = twice(2);` row, which the check of the edited text refused, is now refused by the query before any check: test_extract.sh expects the refusal there and on a new `[[inline]] b = twice(a + 7);` in its second file, and the extension's row expects it as the error shown; both rows failed before the change. The docs' example of a check's refusal, which was this one, is gone.
- **Tests.** test_extract.sh and the extract part of test_vscode.sh were written before the code and failed (`unknown option '--extract'`, then `extract.js` not found); every case passed at the first run of the implementation, after the test's own `prints` of the `/tmp/none.cove` row was corrected to expect a tab (it was written with `|` but not piped through `tr`). A deliberately wrong `freshName` expectation confirmed the extension part runs. The stub gained `Range` from two positions and `isEmpty`, `Selection`, `CodeActionKind.RefactorExtract` (`value` and `append`), `commands.executeCommand`, and the dispatch of a `refactor.extract` provider; the test's document has a mutable text, which an `applyEdit` wrapper edits as VS Code would, so the rename's cursor is checked in the edited text. A hand run of the query on a second file also gave the expected answers for a `for`'s first clause, a `case` body (after the label), a `?.` chain and the `??` around it, a `static` initializer, a `defer` and parenthesized selections.
- **Audit round 1, stores through a wrapper.** The copy rule looked only at the selected node's parent, so `p` in `(p).x = 4;`, `v` in `v[0] = 5.0f;` on a vector and `a` in the destructuring `a, b = pair();` were extracted, and the store went to the copy, with no error to catch it. Invariant restored: an expression whose object the statement uses in place (assigns, increments, addresses or reads a member of without auto-deref) is never moved into a copy, however it is reached. `find_selected` now carries an `in_place` flag down (`used_in_place`): set on the left of an assignment and `x++`, the operand of `&`, `++` and `--` and the object of a `.` that does not auto-deref, kept through parentheses, an array or vector subscript and the commas of a destructuring statement (`Stmt::destructures`, the flag of its root), cleared everywhere else; `variable_refusal` reads it in place of the parent tests, the only reader, so `Found` no longer keeps the parent (the plan's `Found` had one, which nothing else read). Tests for the three cases failed before the fix.
- **Audit round 1, C macro arguments.** Every call argument was an ordinary operand, but a function-like macro may evaluate its argument once, several times or not at all: `f(n)` in `assert(f(n) > 1);` moved out runs even under `NDEBUG`. Invariant: an expression that may not run exactly once where it stands is not moved. `operands` gives the arguments of a call whose callee is a name Cove does not declare and the headers give as no function or variable (no `sym`, no local, and no `c_decl` or a macro's, which covers a `.cove` file's own `#define`) the new `Edge::Macro`, between `Later` and `Unevaluated`, with its refusal row after `sizeof`'s; `span` and `find_selected` read edges only through `std::max`, so the new value cannot change a span. Tests with `assert` and a file's `#define TWICE(x)` failed before the fix.
- **Audit round 1, text typed during the check.** `apply` placed the edits by offsets of the text read before `checkProposed`, so typing during the two checks put the edit in the wrong place, as signature.js guards against before applying. Invariant: edits apply only to the text they were computed from. `apply` compares `document.version` before and after the checks and refuses with the query's message (`CHANGED`, now shared); only `extractVariable` calls `apply`. A stub test that changes the version during the checks failed with the guard removed.
- **Audit round 1, coverage.** test_extract.sh gained a second file, checked alone so the shared fixture stays as `editor-extract-function` expects, with a row for each refusal and placement the first part lacked: before the `for` of its first clause, after a `case` label, a loop's third clause, a `case` value, a static initializer, a deferred statement, several values, a function, `&`, `++` and the in-place cases and macro arguments above. The rows other than those of the two fixes passed against the reviewed code.
- **Audit round 1, budget (B5).** The reviewer asks for the user's ruling on the overrun; I kept going, as instructed, and the user accepted it (2026-11-30). The fixes added 7 `src/` and 5 extension lines. The reviewer's suggested saving, sharing `apply`'s refusal loop with signature.js's `problemOf`, would change signature.js, outside this plan, and its not-checked branch, which extract does not have; I left it.
- **Audit round 2 (follow-up): converged, no BLOCKING finding.** Of its advisories I fixed, as my choice, which the user accepted (2026-11-30), the three texts that were wrong rather than incomplete: `operands`' doc comment now names macro arguments, `variable_refusal`'s comment points to docs/editors.md's list (docs/build.md has none), and that list puts the macro bullet before the in-place one, in the order of the checks, saying it also covers other names left to the C compiler. The other advisories (untested forms of tested rows, a vector subscript with no type information, helpers duplicated in the test, includes) stay as they are; the skill fixes advisories only when the user asks.
- **Final round (3), a relative path, fixed past the audit-round cap: accepted by the user (2026-11-30).** The skill sends a final round's `original` findings to the user; this one was a sentence of docs/build.md, inherited from the plan's "relative to the working directory": in a project cove changes to the project directory before the check, so a relative `<file>` is relative to it, as for `--unsaved`. The code was right and the extension sends absolute paths, so I corrected the sentence and added a test row that runs the query from `source/` with `source/main.cove`, which passed against the code; the alternative was to stop with it open. The final round's advisories are listed in the report, not fixed.
- **Manual checks not run.** The plan's manual VS Code checks need VS Code, which this headless run does not have; the stub covers the code action, the command, the edit, the check before it and the rename command after it, but not VS Code's light bulb, rename box or Ctrl+Z.
