# One model of an edit in the editor — Implementation Plan

## Overview

The compiler answers what an editor action changes with finished edits, and the VS Code extension checks and applies
every refactoring's edits in one function. Extract variable, Extract function, Inline variable and the unused imports
get complete edits, and the compiler reads the parameter list typed for Change Signature. This is section 3.7 of
[research/compiler-review.md](../../research/compiler-review.md), with findings 5 and 6 of
[research/compiler-review/editor.md](../../research/compiler-review/editor.md).

Budget: at most 350 added lines in `src/`, comments and blank lines included. The extension should lose about 200
lines, counted over `editors/vscode/*.js`.

---

## Architecture Decisions

### Where it belongs

The compiler has a model of an edit: `Edit` ([src/support/diag.h](../../src/support/diag.h)), which `fix_fields` writes
into `fix` and `rewrite` lines. The new answers use it. In the extension, [refactor.js](../../editors/vscode/refactor.js)
holds what the refactorings share, so its edit becomes the only one there: `{ file, from, to, text }`, `from` and `to`
places `{ line, character }`.

### The extract query answers with a `fix` line

| Line | Fields |
|---|---|
| `fix` | the title and the edits, as a diagnostic's `fix` line has them |
| `rename` | the byte offset, in the edited text, of the name whose rename box opens; none for `inline` |
| `message` | what to tell the user after the edit; only for a function that passes an object's address to a call |
| `refuse` | why there is no edit, alone |

Cove trims the blanks around the selection, picks the free name, indents the new function and checks that only blanks
and comments stand between the selection and its statements. The editor's indentation step comes with `--indent N`,
spaces, or `--indent tab`; it is 4 spaces when not given.

### The extract query reads a parameter list

`--extract parameters:<list>` parses `<list>` with the parser's own rule for a function's parameters and needs no
program and no file.[^no-program] It prints one `parameter` line per parameter: the text before the name, the name, the
text after it, and the default's text. The extension's `listAt`, `paramName`, `blanked` and `hasDefault` go, with
the reading of type arguments that "Read type arguments with commas in Change Signature and completion" added to them.
The list is read when the box opens, for the parameters as they are, and after each pause in typing.

| Text | The four fields |
|---|---|
| `const map::Map<int, int> *m` | `const map::Map<int, int> *`, `m`, none, none |
| `int (*cb)(int x)` | `int (*`, `cb`, `)(int x)`, none |
| `bool less = 1 < 2` | `bool `, `less`, none, `1 < 2` |
| `...args` | `...`, `args`, none, none |

### The index carries the edits of imports

An unused import's action must be there at once, so its edits stay in the index. An `unused` line holds the range, the
message, the title, the text to remove, and the text it stands for in "Remove all unused imports". An `importentry`
line holds the text to remove for that entry alone, and an `importstmt` line the place where another name is listed and
the text that lists it, which "Write a name with its module" uses. So `removal`, `wholeRemoval`, `insertion` and the
messages leave `imports.js`. The format's number becomes 3.

### The index says a generic's type parameters

A `place` line gets one more fact, `generic`: the names of a declaration's type parameters, which completion inserts.
Completion's search of the declaration's text for `<…>` goes.

### One check before an edit

`checkedEdit` in `refactor.js` is the only way from a refactoring's edits to a `WorkspaceEdit`. It refuses when the text
of an edited file is not the text the edits were made from, runs cove on the edited text in each build, refuses on a new
error or on what the caller's own rule finds, and tests the text again. Extract, Inline, Change Signature, Rename and
"Write a name with its module" use it. An unused import's edit is offered only while each line it touches is unchanged,
and a quick fix only while the text is.

---

## Ordered Implementation Steps

1. Record what the old extension and compiler do: a node script that runs each action over fixtures and generated
   positions, in several states of the text, and writes the resulting text or the refusal. It stays in the scratch
   directory.
2. `src/sema/extract.cpp`: the `fix`, `rename` and `message` lines, `--indent`; `extract.js` applies them.
3. `refactor.js`: the one edit type and `checkedEdit`; every refactoring on it.
4. `--extract parameters:`; `signature.js` reads the box through it.
5. `unused`, `importentry`, `importstmt` and `generic` in the index; `imports.js`, `qualify.js`, `completion.js`.
6. Compare again, measure the time from the call to the edit, update the docs, architecture and `.agents/ssot/`.

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/extract.cpp`, `src/sema/extract.h`, `src/main.cpp`, `src/sema/unused_imports.cpp`, `src/sema/unused_imports.h`, `src/sema/fixes.cpp`, `src/sema/fixes.h`, `src/sema/index.cpp`, `src/sema/index.h` |
| Modify | `editors/vscode/*.js`, `tools/docs/cove_index.py` |
| Modify | `tests/project/test_extract.sh`, `tests/project/test_vscode.sh`, `tests/project/test_index.sh` |
| Modify | `docs/build/editor-index.md`, `docs/build/commands.md`, `architecture/7-driver.md`, `architecture/9-editor-support.md`, `.agents/ssot/` |

## Expected Behaviour

- Every action gives the text it gives today, over all states: saved, unsaved, CRLF, characters beyond ASCII before the
  place, and a file changed since the check.
- An edit whose text has changed is refused with a message and changes nothing.
- `Map<int, int>` in a parameter list and in a bound keeps working (bug 13).
- A list that is no parameter list, `int a), (int b`, is refused.

## Verification

`make test ONLY='project/test_extract project/test_vscode project/test_index* project/test_query*'`, the comparison of
step 1, `make lint`.

## Non-Goals

- Editing defaults through Change Signature. The calls' and declarations' new lists stay the extension's to write, from
  the index's `list` and `item` lines of both builds.
- An answer of cove for "Write a name with its module": the action is offered from the index alone.

## Notes

[^no-program]: A check of the program would take up to a second for each pause in typing. A parameter's type needs no
    known name: C has no implicit `int`, so the first name is the type, as the parser's first pass relies on already.

## Implementation Notes

Choices of the implementation, pending the user's review:

- **Rename refuses when text is typed while cove checks it.** It wrote its edits at the old places before.
- **A refusal about the edited text starts with "In the changed text,"**, for every refactoring.
- **Change Signature needs a cove of its own age.** With an older one it refuses before the box opens, since the list
  has no other reader. A malformed list gets the parser's message in the box; the check of the edited text gave it
  before.
- **An unused import's fix stays while the lines it touches are unchanged.** It went when any line of the statement was
  edited, so an edit in a long list took away the fixes of its other entries.
- **The parser reads the list as a trait's static function's**, where `Self` is a type. In a function outside an impl
  the check of the edited text refuses `Self`.

Deviations:

- **Budget.** `src/` gains 552 lines and loses 75; the budget was 350 added. Placing an extracted function, its free
  name and its indentation took 241 lines, the parameter list 130, the imports' edits 146 and what a declaration takes
  28. The extension loses 374 lines (381 added, 755 removed), where the review expected about 200.
- **`takes` instead of `generic`.** The fact holds the number of a function's parameters beside the names of the type
  parameters, so completion reads neither from the declaration's text and the rest of bug 13's fix is gone. Checking
  that bug's neighbour showed that a method of `Map<int, int>` without arguments, a function with several results and
  `inner(/* none */)` kept the cursor in the brackets, which the fact answers too.

The audit's first round found that Change Signature refused every list with `Self`, and that completion, which then still
read the text, took a function imported with `as` for one without arguments; the second that a bracket in a default
(`1 << 3`) did the same. All three were regressions of the branch, with cases in `tests/project/test_vscode.sh` and
`test_extract.sh` that fail without the fixes. The third round found nothing that blocks. The `takes` fact came after it.

Compared with the branch below: 20,889 actions of the old and the new extension over the fixtures, generated positions
and several states of the text, some over programs with errors, of which 85 differ, each for a reason above; and the
generated C, diagnostics and index of 609 programs of `tests/run`, `tests/diagnostics` and `tests/errors`, which are the
same but for the kinds of lines this plan changed. The comparison found that completion took an exported function for a
generic one, which a case in `test_vscode.sh` now covers.
