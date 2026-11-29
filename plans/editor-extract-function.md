---
depends-on: [editor-index-gaps, editor-unsaved-buffers, editor-rename, editor-extract-variable]
---

# Editor Extract Function — Implementation Plan

## Overview

A second extract action for Cove files in the VS Code extension, after `editor-extract-variable` ([plans/editor-extract-variable.md](editor-extract-variable.md)). **Extract function** turns selected whole statements of a function at file scope into a new `static void` function after the enclosing one, and puts a call where they were. Locals the statements read become parameters; locals they change, or whose address the function takes, go by pointer. After the edit the extension opens VS Code's rename box on the new name, as extract variable does. Inside an impl, extract function refuses until Cove decides on private impl members (spec 9).

The query `cove check --extract`, which `editor-extract-variable` adds, gains the kind `function`: `cove check --extract function:<begin>:<end>:<file>` prints where the statements and the enclosing function are, which locals become parameters and how, and where each pointer local is used, or the reason for refusing. It is a new `write_function` in [src/sema/extract.cpp](../src/sema/extract.cpp), reusing that file's `walk` and `enclosing_function`. The extension builds the edit from the answer with a new `extractFunction` in [editors/vscode/extract.js](../editors/vscode/extract.js), reusing `query`, `apply` and `freshName`. `Param` gets the place of its first token ([src/parse/ast.h:206](../src/parse/ast.h#L206)), since a parameter's declaration text needs it.

**Size budget (hard).** `src/`: at most **150 code lines** (no blank lines or comments), about 220 in all with the doc comments and blank lines the conventions add. `editors/vscode/`: at most **40 code lines**, about 60 in all. Tests and documents are not counted. The estimate is 137 and 36.[^budget]

---

## Decisions Made by the User

1. Refactorings are refused on symbols declared outside the local project and edit only project files (2026-11-29). Extract edits only the file it is run in, and refuses a file outside the local root (`isLocal` of `editor-rename`, through `query` of `editor-extract-variable`).
2. Editor features should work on unsaved buffers too, where possible (2026-11-29). The query and the check of the proposed text both read the open buffers through `--unsaved`.
3. The series covers the navigation gaps, highlights, go to implementation, workspace symbols, call hierarchy, rename, extract function or variable, change signature, remove unused imports and rename or move a module (2026-11-29).
4. Extract variable is a plan of its own; extract function is this later plan (2026-11-29, accepted the recommendation).
5. Extract function refuses inside impls, inherent and trait impls alike, until spec section 9's open question on private impl members is decided: no public helper methods, and no file-scope function with `self` rewritten (2026-11-29, accepted the recommendation).
6. The default name is `helper` (then `helper2`, `helper3`…), followed by the rename box (2026-11-29, accepted the recommendation).
7. Earlier, settled: no language server, one extension with no dependencies (no npm) (`.agents/ssot/editor-support.md`, `editor-index.md`); one declarator per declaration (`declarators.md`); lowering, multiple return values, `defer`, null-safe access and generics as their area files decide.

Every other choice below is this plan's and may be changed.

---

## Architecture Decisions

### The extract query gains the kind `function`

`write_extract` accepts `function` beside `variable` and calls `write_function`; a malformed request now reports `'--extract' needs '<variable or function>:<begin>:<end>:<file>'`. The answer is a `function` line, a `param` line per parameter and a `use` line per use of a pointer parameter ([Public API](#public-api)). The precedent is `write_variable` of `editor-extract-variable`, in the same file, over the same `walk` and `enclosing_function`.

### The extension asks cove only when the user picks the action

The code action provider offers **Extract function** (kind `refactor.extract.function`) beside Extract variable, for every non-empty selection, without running anything. The action carries the command `cove.extractFunction`, which runs the query, builds the edit, checks it with `apply` and applies it. A refusal shows as an error message, as for extract variable.

### Extract function takes whole statements of one block

The selection must hold consecutive items of one block: the innermost compound statement whose braces hold the selection is the block, and its items that start inside the selection are the statements. The query answers with the first of them and with the start of the item after the last one, or the block's `}`. The extension then requires the text from the trimmed selection's start to the first statement, and from its end to that next start, to be blanks and comments only; otherwise it refuses with `Select whole statements of one block.`

| Block `{ a(); b(); c(); }` | Selection | Result |
|---|---|---|
| | `b();` | `b();` |
| | `b(); c();` and the blanks after | both |
| | `(); c();` | refused: the text before `c();` holds the end of `b();` |
| | `b(); c` | refused: `c` starts inside, and `();` lies between the selection and `}` |

### What extract function refuses

In this order; among rows 5 to 9, the first statement of the selection that breaks one decides:

| Selection or enclosing function | Message |
|---|---|
| outside every function body, or in one that failed to parse | `Select code inside a function body that parses.` |
| in a function of an impl, inherent or trait | `Extracting a function from an impl is not supported yet: Cove has no private impl members (spec 9).` |
| in a generic function | `Extracting from a generic body is not supported yet (spec 8).` |
| no item of one block starts inside it | `Select whole statements of one block.` |
| holds a `return` | `The selection holds a return.` |
| holds a `goto` or a label | `The selection holds a goto or a label.` |
| holds a `break`, `continue`, `case` or `default` whose loop or `switch` is outside it | `The selection holds a break, continue, case or default of a statement around it.` |
| holds a `defer` as one of its own items | `A defer at the selection's own level would run at the end of the new function (spec 7.12).` |
| holds a preprocessor line | `The selection holds a preprocessor line.` |
| names an enum constant declared in the function outside it | `The selection names 'RED', an enum constant declared in the function.` |
| names a local declared with `auto` and no type | `'it' is declared with auto; write its type first.` |
| names the named variadic parameter (spec 7.6) | `'args' cannot be passed to another function.` |
| declares a local that code after it uses | `'w' is declared in the selection and used after it; declare it before the selection.` |

The impl refusal is user decision 5; support returns when spec 9's private impl members are decided.[^impl-refused] A `defer` of a block around the selection is allowed, and so is an `[[inline]]` statement inside it.[^defer-around]

### Parameters: the locals read, by value or by pointer

Every local variable and parameter of the enclosing function that the selection names, declared outside it, becomes a parameter of the same name, in the order of their declarations. A local goes **by pointer** when the selection assigns it, increments or decrements it, or takes its address, and when the enclosing function takes its address anywhere or calls a method on it that receives its address; a local array always goes by pointer to the array. The call passes `&name`, and each use in the moved statements is written `(*name)`. Every other local goes by value.[^pointer]

The parameter's declaration is the local's own, as written: from its first token to the end of its declarator, without storage-class specifiers (`static`, `extern`, `register`, `auto`, `thread_local`, `_Thread_local`, `constexpr`), with `*` before the name for a pointer, or the name written `(*name)` for an array.[^decl-text]

| Local | Selection does | Parameter | Argument | A use becomes |
|---|---|---|---|---|
| `const char *s` (a parameter) | reads `s` | `const char *s` | `s` | `s` |
| `int total = 0;` | `total += x;` | `int *total` | `&total` | `(*total)` |
| `Point p = {…};`, with `p.area()` elsewhere in the function | reads `p.x` | `Point *p` | `&p` | `(*p).x` |
| `char buf[16];` | `snprintf(buf, sizeof buf, …)` | `char (*buf)[16]` | `&buf` | `(*buf)`, so `sizeof` still gives 16 |
| `static int calls = 0;` | `calls++;` | `int *calls` | `&calls` | `(*calls)++` |
| `int (*cmp)(int, int)` | calls `cmp` | `int (*cmp)(int, int)` | `cmp` | `cmp` |

### The new function is `static void` after the enclosing one

The new function is `static void helper(<params>) {` at file scope, and the call is `helper(<args>);`. It goes on a new line after the line of the enclosing function's `}`, after one blank line, at the indentation of the enclosing function's first line; its statements are indented one step further, the step being the active editor's (`TextEditor.options`, four spaces when unknown).

### A fresh name, then the rename box

The new function is named `helper`; when that word occurs in the file, `helper2`, `helper3` and so on (user decision 6), with `freshName` of `editor-extract-variable`. Only the file counts, since a `static` function is reachable only in its file. After applying the edit, the extension puts the cursor on the call's name and runs `editor.action.rename`, through `apply`.[^fresh]

### The proposed text is checked in both builds before the edit

`apply` of `editor-extract-variable` runs `checkProposed` on the spliced text and refuses on the first new error, as for extract variable. For a function, it catches what the query does not look for: an exported `inline` enclosing function that now calls a `static` one, or a type declared in the enclosing function and used in the moved statements.[^verify]

---

## Public API

Command line (`USAGE` and docs/build.md), replacing the line of `editor-extract-variable`:

```text
--extract K:B:E:FILE  check: print what extracting bytes B to E of FILE as K, variable or function, needs (docs/build.md)
```

The answer (docs/build.md, The extract query) gains three line kinds, tab-separated:

| Line | Fields |
|---|---|
| `function` | the offset of the enclosing function's first token; of its `}`; of the first statement selected; of the item after the last one, or the block's `}` |
| `param` | name; `value` or `pointer`; the parameter's declaration |
| `use` | the offset of a name of a `pointer` parameter in the selection; the name |

For the loop of [Expected Behaviour](#expected-behaviour), with `|` for each tab and made-up offsets:

```text
function|560|1032|612|741
param|p|pointer|Point *p
param|total|pointer|int *total
use|656|total
use|665|p
use|690|total
```

`src/sema/extract.h`: `write_extract`'s doc comment names the kinds `variable` and `function`.

`src/parse/ast.h`: `Loc Param::loc`, "Parser: the first token of the parameter's declaration, for cove check --extract; none for `self` and a named variadic parameter."

Extension (`editors/vscode/extract.js`), exported beside `editor-extract-variable`'s:

```js
async function extractFunction(document, range)   // throws an Error with the refusal; the command shows it
function reindent(body, prefix, indent)           // body's lines re-indented to indent; prefix: the text before body
                                                  // on its first line
```

---

## Internal Structure

**Extract function** (`write_function`), in the order of the refusal table:

1. `enclosing_function`; an `ImplDecl` refuses (user decision 5); generic when the function's `type_params` are not empty.
2. The block: of the `Compound` statements `walk` finds in the body, the last one whose `{` is before `begin` and whose `}` is at or after `end` (the walk visits outer blocks first). The statements: its items whose `loc` is in `[begin, end)`.
3. `walk` each statement with an empty path: `Return`; `Goto` or `Label`; `Break` with no `While`, `DoWhile`, `For` or `Switch` on the path, `Continue` with no loop, `Case` or `Default` with no `Switch`; `Defer` with an empty path; a `Decl` of a `Directive` group.
4. The locals (`Local`): each `Name` expression of `module.ast.all<Expr>()` whose `loc` is in `[begin, end)` and whose `name.local` is set. An `enumerator`, a `tag` or a `decl` whose group has `STORAGE_TYPEDEF`, declared outside the selection, refuses with the enum constant message. A type declared in the function and used in the selection as a type is not looked for: the moved code no longer sees it, which the check of the proposed text reports. A `decl` or `param` declared outside the selection is a `Local`, once, with its uses; one whose type is `Inferred` (`innermost(decl->type)`) refuses, and so does a `param` with no `loc` (the named variadic parameter, since `self` exists only in impls). Sorted by declaration offset.
5. Used after: a `Name` whose `loc` is after `end` and before the function's `}` and whose `name.local.decl` has its name in `[begin, end)` refuses.
6. Pointers: in `[begin, end)`, the root local (`root_local`: through `Paren`, a `.` `Member` with no auto-deref, and an `Index` of an array) of the left of `Assign`, the operand of `PostIncDec` and of `Unary` `++`, `--` and `&`; in the whole body, the operand of `&` and the receiver of a `Call` with `ReceiverKind::Address` (its callee's `lhs`); and every variable whose `decl->type->kind` is `TypeKind::Array`.
7. Print `function`, then a `param` line per local (`parameter_text`), then a `use` line per use of a pointer local, in offset order.

**`parameter_text`**: lex from the local's first token (`DeclGroup::loc`, or `Param::loc`), stopping at `=`, `;`, `,` or `)` at bracket depth 0. Take the text up to the end of the last token, replace the name for a pointer local (`*name`, `(*name)` for an array), then erase each storage-class keyword the lexer met and the blanks after it, from the last to the first; the keywords come before the name, so the replacement does not move them.

**The extension** (`extract.js`):

```js
const BLANK = /^(?:\s|\/\/[^\n]*|\/\*[\s\S]*?\*\/)*$/;               // blanks and comments only
```

`extractFunction`: trim; `query(…, 'function', …)`; the `BLANK` tests of the two gaps; `name = freshName([text], 'helper')`; the body is `text.slice(start, end)` with each `use` written `(*name)`, from the last; `reindent(body, <text before start on its line>, outer + step)`, `outer` being the leading blanks of the enclosing function's first line; the call `<name>(<args>);`; two edits: the call over `[start, end)`, and `'\n\n' + outer + 'static void ' + name + '(' + <params> + ') {\n' + body + '\n' + outer + '}'` inserted at the end of the line of the enclosing function's `}`; the rename at `start`.

`reindent(body, prefix, indent)`: the common indentation is the shortest leading blanks of the body's non-blank lines after the first, and of `prefix` when `prefix` is blank. The first line gets `indent`; every other non-blank line loses the common indentation and gets `indent`; blank lines become empty.

| `prefix` | body | `indent` | Result |
|---|---|---|---|
| `"    "` | `"for (…) {\n        x++;\n    }"` | `"    "` | `"    for (…) {\n        x++;\n    }"` |
| `"    a(); "` | `"b();\n    c();"` | `"        "` | `"        b();\n        c();"` |

---

## Ordered Implementation Steps

Work in the worktree. Plans `editor-index-gaps`, `editor-unsaved-buffers`, `editor-rename` and `editor-extract-variable` are implemented first (frontmatter). Numbers in brackets are each step's estimated share of the budget (code lines).

1. **`Param::loc`** [2].
    - `src/parse/ast.h` (line 206): `Loc loc;` after `name`, with the doc comment of [Public API](#public-api).
    - `src/parse/parse_decl.cpp` `Parser::parse_parameter_list` (line 1254): `param.loc = spec.loc;` after `Param param;`.
    - Check: `grep -n 'param.loc = spec.loc' src/parse/parse_decl.cpp` prints one line.
2. **The kind `function`** [3].
    - `src/main.cpp`: the `USAGE` line of [Public API](#public-api).
    - `src/sema/extract.cpp` `write_extract`: accept `function` and call `write_function`; the malformed-request message `'--extract' needs '<variable or function>:<begin>:<end>:<file>'`. `src/sema/extract.h`: the doc comment names both kinds.
    - Check: `grep -n 'variable or function' src/main.cpp src/sema/extract.cpp` prints the usage line and the message.
3. **`write_function`** [132], as [Internal Structure](#internal-structure) says, with items 1 to 5 of its list in `function_refusal`, which returns the message or an empty string: `Local` (the `Decl` or `Param`, name, first-token offset, name offset, `array`, `pointer`, uses), `root_local`, `parameter_text`, the storage-class words as a `constexpr std::array<std::string_view, 7>` used with `contains` of `lex/lexer.h`, and the output.
    - Check: `grep -n 'ReceiverKind::Address' src/sema/extract.cpp` prints the receiver rule.
4. **Compiler tests**: in `tests/project/test_extract.sh`, every row of the query table of [Expected Behaviour](#expected-behaviour), and change the malformed-request assertion of `editor-extract-variable` to `--extract other:1:2:x` failing with `'--extract' needs '<variable or function>`.
5. **`extractFunction` and `reindent`** [36] in `extract.js`.
    - `provideCodeActions` returns a second `vscode.CodeAction` (title `Extract function`, kind `RefactorExtract.append('function')`, command `cove.extractFunction`); `registerExtract` registers `cove.extractFunction` as it does `cove.extractVariable`.
    - `BLANK`, `extractFunction` and `reindent` as [Internal Structure](#internal-structure) gives them; export the last two.
    - `editors/vscode/package.json`: the `description`'s "extract variable" becomes "extract variable and function".
    - Check: `node --check editors/vscode/extract.js`.
6. **Extension tests** (`tests/project/test_vscode.sh`, after extract variable's part): the provider with a selection now gives two actions (change extract variable's assertion of one); then each case of "The extension" in [Expected Behaviour](#expected-behaviour).
7. **User documents.**
    - `docs/editors.md`: the opening paragraph lists extracting a function beside a variable; a section **Extracting a function** after "Extracting a variable": what the action writes, with the loop of Expected Behaviour as a before and after `cove` fragment; the refusals as a short list, the impl one with its reason; parameters by value or by pointer and `(*name)`; the new function's place; a Limits bullet for the gaps of step 8.
    - `docs/build.md`: the `--extract` Options row reads "as K, variable or function"; "The extract query" gains the `function`, `param` and `use` lines of [Public API](#public-api) with the example.
8. **Project documents.**
    - `ARCHITECTURE.md` item 2: `Param::loc`, the parameter's first token. Item 7: the sentence on `write_extract` gains `write_function`'s impl and generic refusals, block, jumps, `Local`s, pointer rule (`root_local`) and `parameter_text`. Item 9: `extract.js` gains `extractFunction` and `reindent`.
    - `.agents/ssot/editor-refactoring.md`: Decisions gain user decisions 5 and 6 (the impl refusal and the name `helper`), dated 2026-11-29; Plan choices gain one clause per Architecture Decision above, marked as this plan's; Known gaps gain: extract function refuses inside impls until spec 9's private impl members are decided; a `register` local that goes by pointer, and a local whose declared type names another local (a variable-length array's size, `typeof(x)`) that the selection does not pass, give parameters the C compiler rejects, since `cove check` resolves an unknown name as C; a type declared in the function and used in the moved code is found only when the check of the proposed text reports it.
    - `.agents/ssot/README.md`: the Editor refactoring line gains "; extract function (a `static void` function, parameters by value or pointer, refused in impls)".
9. **Verify** as [Verification](#verification) says.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/parse/ast.h` |
| Modify | `src/parse/parse_decl.cpp` |
| Modify | `src/main.cpp` |
| Modify | `src/sema/extract.h` |
| Modify | `src/sema/extract.cpp` |
| Modify | `editors/vscode/extract.js` |
| Modify | `editors/vscode/package.json` |
| Modify | `tests/project/test_extract.sh` |
| Modify | `tests/project/test_vscode.sh` |
| Modify | `docs/editors.md` |
| Modify | `docs/build.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/editor-refactoring.md` |
| Modify | `.agents/ssot/README.md` |

---

## Expected Behaviour

The fixture is the project `ext` of `editor-extract-variable`'s Expected Behaviour, which `tests/project/test_extract.sh` and `test_vscode.sh` already write; `at(T)` is as defined there. Its `main`, which most rows below use:

```cove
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

**The query** (test_extract; `|` for each tab):

| Selection, from … to | Answer |
|---|---|
| `at(for (int i)` to `at(if (total > 100))` | `function\|at(int main)\|at(} // end main)\|at(for (int i)\|at(if (total > 100))`, `param\|p\|pointer\|Point *p`, `param\|total\|pointer\|int *total`, `use\|at(total += p.x)\|total`, `use\|at(p.x * i)\|p`, `use\|at(total > 4)\|total` |
| `at(io::snprintf)` to `at([[inline]])` | `function\|at(int main)\|at(} // end main)\|at(io::snprintf)\|at([[inline]])`, `param\|total\|value\|int total`, `param\|buf\|pointer\|char (*buf)[16]`, `use\|at(buf, sizeof)\|buf`, `use\|at(buf, sizeof) + 12\|buf` |
| `Point p = { 2, 3 };` | `refuse\|'p' is declared in the selection and used after it; declare it before the selection.` |
| `return 2 * v;` | `refuse\|The selection holds a return.` |
| `break;` | `refuse\|The selection holds a break, continue, case or default of a statement around it.` |
| `return a;` | `refuse\|Extracting from a generic body is not supported yet (spec 8).` |
| `at(self.x += by)` to `at(} // end grow)` | `refuse\|Extracting a function from an impl is not supported yet: Cove has no private impl members (spec 9).` |
| `int h = self.y;` (in the const method `area`) | `refuse\|Extracting a function from an impl is not supported yet: …` |

`p` goes by pointer although the loop only reads it, because `main` calls `p.grow(1)` and `p.area()`, which receive its address; `total` goes by value in the second row, which only reads it.

**The extension** (test_vscode, with the fixture and the real `cove`):

- `provideCodeActions` with a selection gives two actions, of kinds `refactor.extract.variable` and `refactor.extract.function`.
- Extract function of the loop, selected from the start of its line to the end of the line of its `}`: the loop becomes `helper(&p, &total);` and after `} // end main` comes:

    ```text

    static void helper(Point *p, int *total) {
        for (int i = 0; i < 3; i++) {
            (*total) += (*p).x * i;
            if ((*total) > 4) {
                break;
            }
        }
    }
    ```

    then the rename at `helper` of the call.
- Extract function of grow's two statements: no edit; the message of the impl refusal.
- Extract function from `total += p.x` to the end of `if (total > 4) {`: no edit; `Select whole statements of one block.`
- `freshName(['x'], 'helper')` is `helper`.
- `reindent` gives the two rows of its table.

**Manual** (VS Code with `make vscode`'s package and a release `cove`): select a loop in `main`, Ctrl+. offers both actions; Extract function inserts the call and the function and opens the rename box; Ctrl+Z undoes the rename, then the extraction. Extract function of a loop in an unsaved buffer works and leaves the file unsaved. Inside a method, it shows the impl refusal.

---

## Verification

- `node --check` on every changed `.js` file (also part of `test_vscode.sh`).
- The compiler and the tests run in the implementer's session, one heavy run at a time: `make` (the clang-tidy gate, ASan and UBSan), then `make test` only through the memory-guarded wrapper (`guarded-test.sh <worktree> <log>` from `/home/jika/.claude/projects/-home-jika-cpp-covelang/memory/guarded-test-runs.md`, recreated in the scratchpad if missing, run with `run_in_background`). It covers `test_extract.sh`, `test_vscode.sh`, the documents' code blocks and `mkdocs build --strict`.
- Budget: `git diff <base> -- src/ | grep '^+' | grep -v '^+++' | grep -vE '^\+\s*(//|/\*|\*|$)' | wc -l`, minus the same count of `^-` lines, at most 150, `<base>` being the commit with `editor-extract-variable` that this branch starts from; the same over `editors/vscode/*.js` at most 40. Past the budget by more than a few lines, stop and report rather than trim by cleverness.
- `make vscode`, then the manual checks of [Expected Behaviour](#expected-behaviour).

---

## Documentation Impact

- `docs/editors.md`: the opening paragraph, a section "Extracting a function", a Limits bullet.
- `docs/build.md`: the `--extract` option row and three line kinds in "The extract query".
- No spec, tour, rationale, README, `from-c.md` or `docs/std/` change: the language and std do not change.
- `ARCHITECTURE.md` items 2, 7 and 9; `.agents/ssot/editor-refactoring.md` and its line in `.agents/ssot/README.md`. `CLAUDE.md` already names `--extract` after `editor-extract-variable`.

---

## What This Plan Needs From the Earlier Plans

- `editor-extract-variable`: `--extract` and `write_extract`; in `extract.cpp`, `walk`, `enclosing_function` (with its `ImplDecl`) and `refuse`; in `extract.js`, `query`, `apply` (edits as a list, the rename after), `freshName` and the provider and command registration; the fixture in `test_extract.sh` and `test_vscode.sh`.
- `editor-rename`, `editor-unsaved-buffers` and `editor-index-gaps`: what `editor-extract-variable` takes from them.

---

## Potential Challenges

- **A lexer error from a bad start**: `parameter_text` starts at a declaration's first token, never at `begin`, so it cannot start inside a literal.
- **Discarded parse nodes**: the `Name` loops read `name.local`, which resolution sets only on nodes it reached.
- **Two edits apart**: the call replaces the selection and the function goes after the enclosing function's `}` line, which comes after the selection, so the edits never overlap.
- **clang-tidy's function size** on `write_function`: keep it under about 40 lines by moving items 1 to 5 into `function_refusal`, as step 3 names it.

---

## Critical Files

- [plans/editor-extract-variable.md](editor-extract-variable.md) and its `src/sema/extract.cpp` and `editors/vscode/extract.js`: `write_variable` is the precedent; `walk`, `enclosing_function`, `query`, `apply` and `freshName` are reused.
- [src/parse/ast.h](../src/parse/ast.h): `LocalRef`, `NamePath`, `Param` (line 206), `DeclGroup`, `ImplDecl`, `Expr` (line 557, `ReceiverKind`, `auto_derefs`), `Stmt` (line 686), `STORAGE_*`, `TypeKind::Inferred`, `innermost`.
- [src/parse/parse_decl.cpp](../src/parse/parse_decl.cpp): `Parser::parse_parameter_list` (line 1254).
- [src/lex/lexer.h](../src/lex/lexer.h): `Lexer(file, start_offset)`, `Token::is`, `contains`.
- [tests/project/test_vscode.sh](../tests/project/test_vscode.sh): the VS Code stub as `editor-extract-variable` leaves it.
- `docs/spec.md` 3.4, 6.2, 6.3, 7.6, 7.12, 8, 9 (Private impl members).

---

## Non-Goals

- **Extract function inside impls** (user decision 5): returns in a later plan once spec 9's private impl members are decided.[^impl-refused]
- **Results**: a local declared in the selection and used after it is refused; returning it, or several through a return type list and a destructuring (spec 6.2, 6.3), is for a later plan.
- **Generic bodies**: carrying type parameters and bounds over (spec 8) is for a later plan.
- **Inline function**: not asked for.
- **Edits outside the current file** (user decision 1).

---

## Notes

[^budget]: Estimated shares in code lines. `src/`: `Param::loc` 2; the kind `function` in `write_extract` and `USAGE` 3; `write_function` and its helpers 132 (block and items 14, jumps 16, locals 25, used after 7, pointers with `root_local` 23, `parameter_text` 22, impl and generic refusals 5, output 12, `Local` 8); 137 in all. `editors/vscode/`: the second action and command 5, `BLANK` 1, `extractFunction` 22, `reindent` 8; 36 in all. The combined extract plan estimated about 160 and 55 for extract function; refusing in impls removes the four kinds of new function, the `self.` and `Self::` call prefixes, the trait impl refusal and the search of every index for a free method name.

[^impl-refused]: Cove has no private impl members: every impl function is visible wherever the impl is, and `static` inside an impl means "no `self`" (`.agents/ssot/methods.md`; spec 9, Private impl members, an open question). A helper extracted from a method would therefore be a public method of the type. The other shape, a file-scope `static` function taking the receiver as a named parameter, would need every `self` rewritten and `Self` spelled as the struct's name. The user accepted refusing in impls on 2026-11-29 rather than either. Once private impl members are decided, a later plan mirrors the enclosing function: a method beside it, `const` for a const method, `static` for one without `self`, called as `self.helper(…)` or `Self::helper(…)`, with the fresh name searched in every file of both builds' indexes, since a new method could take over a call of a same-named trait method elsewhere (spec 3.4).

[^defer-around]: A `defer` of an enclosing block runs when control leaves that block; the call that replaces the selection stays in the block and nothing in the moved code leaves it, since jumps out are refused, so the deferred statement runs where it did. A `defer` that is one of the selection's own items would run at the end of the new function instead of the end of the original block, and is refused. `[[inline]]` marks a statement and moves with it; an `[[inline]]` call of the enclosing function, or an exported `inline` enclosing function, that can no longer be copied because it now calls a `static` function, is reported by cove and refused by the check of the proposed text. A variable-length array is not refused: its parameter's size names a local, which works when the selection passes that local too, since parameters come in declaration order (`void helper(int n, int (*a)[n])`), and otherwise names an unknown name that `cove check` resolves as C, so the C compiler reports it (a known gap, step 8); a refusal would cost a loop over every captured declaration.

[^pointer]: Passing a changed local by value would change a copy, silently. A method call on a struct local passes its address as `self` (spec 3.4), so the method may change it or keep the pointer: that counts as taking the address. When the function takes a local's address anywhere, another pointer may read or write it while the moved code runs, so a by-value copy could read a stale value; going by pointer keeps one object. Arrays go by pointer to the array so that `sizeof buf` keeps giving the array's size and `&buf` its type; an array parameter `char buf[16]` would decay, a silent change in the common `snprintf(buf, sizeof buf, …)`. Writing `(*name)` at each use keeps every operator's precedence, at a cost in looks; `(*p).x` reads as `p.x` would after auto-deref, which a later plan may print instead.

[^decl-text]: The written declaration keeps typedef names, qualifiers, attributes and declarator shapes (`int (*cmp)(int, int)`) exactly, which a type spelled from semantic types would not: those resolve typedefs (`src/sema/types.h:29`), so `size_t` would come out as `unsigned long`. One declarator per declaration (spec 7.3) makes the text from a declaration's first token to its `=`, `;`, `,` or `)` that declarator alone. Storage-class specifiers are not allowed on parameters except `register`, which goes too since a by-pointer argument takes the address. A parameter's own first token was not recorded, hence `Param::loc`.

[^fresh]: The user accepted the default name and the rename box on 2026-11-29. A name that occurs nowhere in the file cannot bind anything the file already names, so the edit moves no binding, and the user's real name then goes through rename's checks, which find clashes from the proposed text in both builds. A file-scope `static` function is reachable only in its file (a target file replaces its module's file rather than joining it, `.agents/ssot/target-files.md`), so the file alone is searched.

[^verify]: The query rules out what changes meaning silently; the check of the proposed text catches what cove reports as an error in the result, in both builds, as rename does. Edits are not applied when either finds a problem. With no binding moved (a fresh name), rename's rules 3 and 4 are not needed here.
