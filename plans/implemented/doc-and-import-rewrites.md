---
depends-on: [code-rewrites, mistyped-pointer-declaration]
---

# Doc Comment Skeletons and Qualified or Listed Names — Implementation Plan

## Overview

Two code actions for the VS Code extension, the last of their series:

| With the cursor on | Title | What it does |
|---|---|---|
| the name of a declaration without a doc comment | `Add a doc comment` | writes the comment's layout above it, without the texts |
| `io::printf` | `Write 'io::printf' as 'printf'` | lists `printf` in the import of `std::io` and drops `io::` in the file |
| `printf`, which an import lists | `Write 'printf' as 'io::printf'` | takes `printf` off the list and adds `io::` in the file |

The first comes from the compiler, as a `rewrite` line of the index, written by `write_rewrites` in [src/sema/fixes.cpp:907](../src/sema/fixes.cpp#L907). The second is a new file of the extension, `editors/vscode/qualify.js`. It takes the edits from the index's records and applies them only after cove has checked the edited text.

The plan also fixes a bug found on the way: `Remove '…' from the import` writes a wrong list when the list goes past column 99.

The branch is `feature/doc-and-import-rewrites`, from commit 442103c3. Line numbers are of that commit.

**Size budget (hard), added lines**, a changed or moved line counting as one, by the commands in Verification:[^budget]

| | Code | With comments and blank lines |
|---|---|---|
| `src/` | **115** | **170** |
| `editors/vscode/` | **155** | **235** |

If a count passes its limit, stop and report.

**Time budget** (release build): at most 15 ms more for `cove check --index` of 38,000 lines with 1,269 undocumented declarations, and nothing measurable for `cove check`.[^cost]

---

## Architecture Decisions

Every decision here is a choice of this plan. The user approved the two actions, not their form.

### The doc comment comes from the compiler

The layout needs each result's type as the signature writes it. Only the parsed declaration gives that exactly, and the extension parses no source. The precedent is `Add the missing cases` ([src/sema/fixes.cpp:907](../src/sema/fixes.cpp#L907)): one `rewrite` line per place, which `rewritesFor` in [editors/vscode/fixes.js](../editors/vscode/fixes.js) already offers. The extension needs no change for this action.

### The skeleton holds the labels, and the user writes the texts

```cove
/**
 *
 *
 * Parameters:
 * - `text`:
 * - `...args`:
 *
 * Returns:
 * - `size_t`:
 * - `const T *`:
 */
static (size_t, const T *) find(Str text, ...args) {
```

- The first empty line is the description's. The second separates the parts.
- An item is written as [docs/conventions.md](../docs/conventions.md) (A function's doc comment) has it: a parameter by its name, a result by its type. A parameter's type is not part of the layout.
- A section without items is left out. `self` is never listed.
- Anything but a function gets `/**`, one ` *` line and ` */`.
- No line ends with a space, as `cove fmt` removes one.
- There is no `Cost:`. Only a library's functions must have it, and Cove cannot tell a library's function from a program's.

### What gets the action

| Declaration | Action |
|---|---|
| function, function of an inherent impl, function of a trait | with sections |
| struct, union, enum or trait with a name; typedef; variable or constant at file scope | description only |
| function of a trait impl | none: the trait's comment is its comment |
| `[[test]]` or `[[bench]]` function | none: its name says what it tests |
| field, enumerator | none: these take a `//` comment at the end of the line, which has no layout |
| function with an unnamed parameter | none: an item needs the name |
| function that returns a pointer to a function; typedef or variable whose type holds a function type | none: its result's type stands on both sides of the name |
| declaration that does not start its line | none: the comment could not stand alone above it |

"Without a doc comment" is what `doc_comment` in [src/support/source.cpp:61](../src/support/source.cpp#L61) says, the rule hover uses.

### The switch between `io::printf` and `printf` is the extension's

The action needs every use of the name in the file, which the index's records give. Whether the new spelling still names the same declaration at each use is name resolution, which only the compiler can answer. So the extension writes the edited text and asks cove, as Rename Symbol does.[^why-extension]

### The edited text is right if every name of the file keeps its declaration

`cove check --index --unsaved` runs on the edited text, in each build that holds the file (`checkProposed`, [editors/vscode/refactor.js:185](../editors/vscode/refactor.js#L185)). The names outside the import statements are then compared one by one, in order, with those of the index of the text now. The action is refused if one names another declaration, or if cove reports a new error.

This one comparison answers every clash. No case has a rule of its own:

| In the file | After `geo::size` → `size` | Refused, because |
|---|---|---|
| a local or parameter `size` around a use | the use names the local | that name changed |
| `int size = geo::size();` | the call names the variable being declared | that name changed |
| `geo::remove(1)` and C's `remove("x")` | C's use names `geo`'s function | that name changed, though nobody edited it |
| `import other { * };` also gives `size`, used bare | the bare use names `geo`'s | that name changed |
| the file's own function `size` | | cove's error: `imported name 'size' clashes with …` |
| a local `size` in another function | each name keeps its declaration | not refused |

`rebound` in [editors/vscode/rename.js:226](../editors/vscode/rename.js#L226) is the precedent. It is not reused, since it looks only for names of the renamed declaration.

### Which uses are edited

- **To the bare name:** each `io::printf`, `io` being this import's name, outside import statements and export lines. If the list has `printf as p`, the uses become `p` and the list stays. With `import geo { * };` the list stays too.
- **To the qualified name:** each bare use that names what the list's entry names, export lines included, since `export { size };` needs the list. An alias `p` becomes `io::printf`. The entry is removed, and an empty list goes with its braces.
- Another module's name for the same declaration, `mid::size`, is never edited.
- Strings and comments have no records, so they are never edited.
- A `geo::size` with a line break or a comment around its `::` stays as written, which is still right, and offers no action itself.

### Lines another build reads

Cove does not read the lines that an `#if` leaves out. A bare `size` there could be a local, or a use that needs the list. So both directions are refused if a skipped or preprocessor line holds the bare name as a word without `::` before it. The words come from `preprocessorWords` ([editors/vscode/rename.js:172](../editors/vscode/rename.js#L172)). A `geo::size` there refuses nothing, because it stays valid whether the name is listed or not.

### A refusal is a message when the action runs

The check takes as long as one check of each build, too long for each move of the cursor. So the action is offered from the index alone, and a refusal shows an error message with the place. Rename Symbol, Change Signature and the two Extract actions do the same.

---

## Public API

In [src/sema/extract.h](../src/sema/extract.h):

```cpp
/** What `function`, which returns no pointer to a function, returns, as declared. */
std::string returned_text(const SourceFile &file, const Decl &function);
```

In `editors/vscode/`:

```js
// imports.js, beside `removal`: the edit { from, to, text } that lists `name` in a statement.
function insertion(statement, name)

// refactor.js: textOf and placeAt move here from signature.js, and:
/** Whether a record is in one of `statements`, import statements or export lines of its file; undefined for none. */
function within(statements, record)

// qualify.js exports
function registerQualify(context, store, checkNow)
function changeAt(index, file, record)   // { title, bare, qualified, edits }, or null
function proposal(now, edits)            // { text, moved(place) }
function problemOf(result, was, file, change, moved)   // '' or the refusal
```

The command is `cove.requalify`, with the position as its argument. It gets no entry in `package.json`, as the Extract commands have none.

---

## Internal Structure

### `src/sema/fixes.cpp`

New functions in the second unnamed namespace, before `is_misspelling`:

| Function | Gives |
|---|---|
| `write_rewrite(module, begin, end, title, edits, out)` | the `rewrite` line, taken out of `write_rewrites` |
| `return_labels(type)` | `{}` for `void`, `{"Error"}`, or a return list's types, split at the commas outside `()`, `[]` and `<>` |
| `parameter_labels(type)` | the names, then `...args` or `...`; none if a parameter has no name |
| `holds_function(type)` | whether a function type is under the declarator's pointers and arrays |
| `doc_comment_edit(module, group, signature_line)` | the insertion at the start of the declaration's first line, or none |
| `write_doc_rewrite(module, group, out)` | the line, offered at the declaration's name |

The unit is the `DeclGroup`, as Cove has one declarator per declaration. The name and the signature's last line come from its declarator, else its trait, else its tag with a body.

`write_rewrites` returns at once for a module outside the source root. It then calls `write_doc_rewrite` for each item of `module.ast.items`, and for the items inside a trait or an inherent impl.

### `src/sema/extract.cpp`

`parameter_text` ([:491](../src/sema/extract.cpp#L491)) already writes a function's return type, but reads on through the body and often the rest of the file. Let it stop at the name of a function. The cut at the tab in `declared_around` ([:996](../src/sema/extract.cpp#L996)) is then not needed.[^quadratic]

```cpp
if (returned && named) {
    // … as now …
    if (type->kind == TypeKind::Function) {
        break;  // its parameters and body, which the type it returns has no part in
    }
}
```

`returned_text` is `parameter_text(…, true)` without the blanks and the tab at its end.

### `editors/vscode/qualify.js`

`namesOf(index, file)` gives the file's records outside its import statements, in order. Each has its text, and the record before its `::` if both stand on one line with only blanks around the `::`.

`changeAt` finds the name at the cursor, which may be on `io` or on `printf`, then its import statement:

- For a qualified name, the statement whose `binding` is the module's name.
- For a bare one, the statement with an entry that binds that text and whose own record has the same target. The target is needed because a listed C name may be hidden by a declaration of the file, which the list then does not bind.

`problemOf` compares the names before and after:

```js
// The changed name's own qualifiers come or go; every other name stays, in order.
const names = each => namesOf(each, file).filter((n, k, all) => all[k + 1]?.qualifier !== n.record ||
    `${n.text}::${all[k + 1].text}` !== change.qualified);
```

A target in the edited file is moved by `moved` before it is compared. The message about a changed name comes before cove's errors, which are often only its result.

`requalify` is the command: `currentIndexes`, `changeAt`, `proposal`, the skipped lines, `checkProposed`, `problemOf` per build, then `isExact` for text typed meanwhile (`NOT_CURRENT`), then `workspaceEdit`. If cove cannot check the text, the message is shown and nothing is edited.

---

## Ordered Implementation Steps

Steps 1, 2 to 4, and 5 to 7 are one code commit each, with their tests.

1. **`editors/vscode/index.js:669`, the bug.** The `importentry` lines are sorted as text, so an entry at column 100 comes before one at column 14, and `removal` trusts the order. Sort each statement's `entries` by line and character. Test: the last of nine entries, `long_name_0` to `long_name_8`, whose list passes column 100, is unused; `removal` leaves the other eight, each once.
2. **`src/sema/extract.{h,cpp}`.** As above. Check: `make test ONLY='project/test_extract project/test_index'` passes with no test changed.
3. **`src/sema/fixes.cpp`.** As above.
4. **Tests of step 3** in [tests/project/test_index.sh](../tests/project/test_index.sh):
   - The whole index compared at line 171 gets four new lines, for `main`, `Area`, its `area`, and `sum`.
   - `rewrites` (line 3748) asserts one title. Give it the title as a parameter, with `Add the missing cases` as the default, and let it skip lines with another title.
   - Add the table under Expected Behaviour.
5. **`refactor.js`, `signature.js`, `imports.js`.** Move `textOf` and `placeAt`, add `within` and `insertion`, and let `importing` ([signature.js:473](../editors/vscode/signature.js#L473)) call `within`. Check: `make test ONLY='project/test_vscode'` passes with no test changed.
6. **`qualify.js`** and its registration in `extension.js`.
7. **Tests of step 6** in [tests/project/test_vscode.sh](../tests/project/test_vscode.sh). The stub of `registerCodeActionsProvider` (line 169) tells providers apart by function name. Name this one `qualifyActions` and give it a branch of its own.
8. Documents, then count, measure and run Verification.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Create | `editors/vscode/qualify.js` |
| Modify | `editors/vscode/index.js`, `editors/vscode/imports.js`, `editors/vscode/refactor.js`, `editors/vscode/signature.js`, `editors/vscode/extension.js` |
| Modify | `src/sema/fixes.cpp`, `src/sema/extract.h`, `src/sema/extract.cpp` |
| Modify | `tests/project/test_index.sh`, `tests/project/test_vscode.sh` |
| Modify | `docs/editors/refactoring.md`, `docs/editors.md`, `docs/build/editor-index.md`, `docs/conventions.md`, `ARCHITECTURE.md` |
| Modify | `.agents/ssot/editor-index.md`, `.agents/ssot/editor-refactoring.md`, `.agents/ssot/README.md` |

---

## Expected Behaviour

### Doc comments, automatic, in `test_index.sh`

Each applied text must have no diagnostic, no second `Add a doc comment` at that name, and no change by `cove fmt`.

| Declaration | Items |
|---|---|
| `int f(int a)` | `a`; `int` |
| `void f()` | none: the description alone |
| `[[nodiscard]] static inline const unsigned` ⏎ `long *f(const long /* c */ *p, int xs[3], int (*fn)(int q))` | `p`, `xs`, `fn`; `const unsigned long *` |
| `static (int, const Str *) f(const Str *s)` | `s`; `int`, `const Str *` |
| a result list with `Pair<int, Str>` in it | the comma inside `<>` does not split |
| `void f(const char *format, ...args)` | `format`, `...args` |
| `const T *at(size_t n) const` in `impl<T> Box<T>`, indented by 4 | `n`; `const T *`; each line indented by 4 |
| a trait's function; the trait | sections; the description alone |
| `struct`, `enum`, `typedef struct { … } Q;`, `static int count = 3;` | the description alone |
| each "none" row of the table above | no line |
| a declaration with `/** … */` above it, with `// …` above it, or with `// …` at the end of its signature's line | no line |
| `int x; // note`, directly above `int f();` | a line for `f`: that comment is `x`'s |
| a file outside the source root, as std's | no line |

Then check the layout itself once: fill each item of one skeleton with a word, add a `Cost:`, and let `layout_faults` of [tools/docs/gen_api.py](../tools/docs/gen_api.py) find no fault.

### Names, automatic, in `test_vscode.sh`

A table over a project with `geo.cove` (`Point` with `make`, `Side`, `Box<T>`, `size`, `remove`, `count`), `other.cove` (another `size`) and `mid.cove` (`import geo; export geo;`). Each row runs the command and compares the text or the message.

| File | From | Result |
|---|---|---|
| `import geo;`, two `geo::size()` on a line after `"é😀"` | either use, on `geo` or on `size` | `import geo { size };`, both bare |
| `import geo as g;` | `g::size` | `import geo as g { size };` |
| `import geo { Side };`, `geo::Point` in `compose`, `impl`, `struct geo::Point`, `geo::Box<geo::Point>`, a cast, `sizeof`, `geo::Point::make` | any | `{ Side, Point }`, each bare, `geo::Box<Point>` |
| that result | `Point` | the first text again |
| `import geo { size as gs };` | `geo::size` | `gs`, the list as it was |
| the same | `gs` | `import geo;`, `geo::size` |
| `import geo { * };` | `geo::size` | `size`, the import as it was |
| a list over lines, `size` on one of its own | `size` | that line is gone |
| `export { size };` with `import geo { size };` | `size` | `export { geo::size };` |
| `export { geo::size };` | `geo::size` in a function | the export line as it was |
| `mid::size()` beside `geo::size()` | `geo::size` | `mid::size` as it was |
| `"geo::size"` and `// geo::size` | `geo::size` | both as they were |
| `geo::size();` under `#ifdef NOPE` | `geo::size` | that line as it was |
| `int size = 1;` under `#ifdef NOPE` | `geo::size` | refused, with that line |
| `size();` under `#ifdef NOPE`, `size` listed | `size` | refused, with that line |
| each refused row of the clash table above | | refused, with the place |
| `int stdout = 1;` with a list that names C's `stdout` | the file's `stdout` | no action |
| a clash in `main_test.cove`, which only the test build reads | `geo::size` there | refused, with the place |
| text typed since the last check | | the edits fit the text now |
| text typed during the check | | `NOT_CURRENT`, no edit |
| a file of std; a local; a keyword | | no action |

**By hand in VS Code:** each action from the light bulb and Ctrl+., and one Ctrl+Z that undoes it whole.

---

## Verification

```sh
make PROFILE=release
make test ONLY='project/test_index project/test_vscode project/test_extract project/test_query project/test_check project/test_typedef_statics'
make docs
# added lines: all, then code; the same two for editors/vscode, after `git add -N editors/vscode/qualify.js`
added=$(mktemp)
git diff -U0 442103c3 -- src | grep '^+' | grep -v '^+++' | tee "$added" | wc -l
grep -vcE '^\+\s*($|//|/\*|\*)' "$added"
```

**The layout against std.** Copy `lib/std` to a scratch directory and take the doc comments off every file without a `[[doc(…)]]`. Let `write_rewrites` run for all modules in a throwaway build, and compare each skeleton's labels with those of the comment taken off. The plan's prototype gave 1,164 equal and none different.

**The names against std.** For each name that `changeAt` offers in eleven modules of `lib/std` (`list`, `fs`, `io`, `string`, `fmt`, `mem`, `path`, `map`, `sort`, `cli`, `os`), run the change on a check of the file alone. The prototype gave 214 changes: 208 applied without an error, and 6 rightly refused, such as `unistd::write` in `io.cove`, which has a `write` of its own.

**Time.** Time the loop in `write_rewrites` in that throwaway build. The prototype took 8 to 10 ms.

---

## Documentation Impact

- `docs/editors/refactoring.md`: two sections after `Adding missing cases`. `Adding a doc comment`: the example above, and what gets none. `Writing a name with or without its module`: both directions, the clash table shortened to three rows, skipped lines. Add both to the list in `docs/editors.md`.
- `docs/build/editor-index.md`: the paragraph on the `rewrite` line gets the second kind, its place and one example.
- `docs/conventions.md`, Doc comments: one sentence that the editor writes the layout, with a link.
- `ARCHITECTURE.md`: item 9, `qualify.js`; the index's paragraph on `write_rewrites`, `write_doc_rewrite`.
- `.agents/ssot/editor-index.md` and `editor-refactoring.md`: the two actions are a feature (user decision, 2026-12-24: "the rest of your suggestions"). Everything under Architecture Decisions is a plan choice, not the user's. The Non-Goals are known gaps. Update the two README lines.
- The spec, the tour, `docs/std/` and `docs/api/` do not change.

---

## Potential Challenges

- **`rewrite` lines now appear in nearly every index.** A test that compares a whole index, or takes the only `rewrite` line, must name the title.
- **Records are in the text the index read.** `requalify` calls `currentIndexes` first; do not compute edits from an older index.
- **An edit's end counts in `moved`.** A place at the end of an edit moves with it, a place at its start does not.
- **C names.** A C name is visible without the list, so listing it only checks it. The action works the same.
- **The lexer starts at a byte offset by walking the file**, so `returned_text` costs time that grows with the declaration's place. That is part of the measured time; leave it.

---

## Critical Files

- [src/sema/fixes.cpp](../src/sema/fixes.cpp): `missing_cases`, `write_rewrites`, `above_comment`.
- [src/sema/extract.cpp](../src/sema/extract.cpp): `parameter_text`, `declared_around`.
- [editors/vscode/rename.js](../editors/vscode/rename.js): `renameTo`, `problemOf`, `rebound`, the precedent.
- [editors/vscode/refactor.js](../editors/vscode/refactor.js), [editors/vscode/imports.js](../editors/vscode/imports.js): `removal`.
- [editors/vscode/signature.js](../editors/vscode/signature.js): the registration of an action with a command.
- [docs/conventions.md](../docs/conventions.md), Doc comments; [docs/spec/2-modules.md](../docs/spec/2-modules.md), 2.2 and 2.5.

---

## Non-Goals

- **`Cost:`, `Example:` and `See:` in the skeleton,** and a module's doc comment.
- **A comment for a field or an enumerator,** and the layout for a typedef of a function pointer.
- **Placing the cursor in the new comment.** The edit is plain text, as every `rewrite` is.
- **Switching all names of a module at once,** or one use alone.
- **Joining `geo::` and a name on the next line.** It stays as written.
- **A C typedef that two headers declare.** `varargs::va_list` and a bare `va_list` can name the declarations of two headers. The action is then refused with "would name another declaration", which is true, though the type is the same.

---

## Notes

[^budget]: The prototype has 111 code lines and 157 in all in `src/`, and 146 and 223 in `editors/vscode/`,
    about 20 of them moved from `signature.js`. The brief guessed 70 and 120. The compiler's part is larger because
    of the return type lists, the unnamed parameters and the types on both sides of a name. The extension's part is
    larger because of the comparison of every name, which replaces a rule per kind of clash.

[^cost]: Measured on a copy of `lib/std` with 1,269 undocumented declarations: 249 KB of 19.4 MB of index, 196
    bytes a line, and 8 to 10 ms of a check of about 1 s. A project whose declarations have comments pays only the
    look for the comment. Std's own modules print no line in a project's index, as they are outside its source root.

[^quadratic]: Without this change the same measurement took 85 to 100 ms, nearly all of it in `parameter_text`
    reading function bodies.

[^why-extension]: In the compiler, each use would need a `rewrite` line of its own, since a line has one place, and
    each line would hold the edits of all uses: with 300 uses of `io::printf`, 300 lines of 300 edits. The compiler
    would also need a second name resolution that answers for a spelling nobody wrote. The extension has the uses,
    and the check of the edited text is the compiler's own resolution.

---

## Implementation Notes

The branch was built from the plan's prototype, with each line reviewed. What differs from the plan:

- **The five open questions** are decided as the plan recommends, pending the user's review: no `Cost:` in the layout, a refusal as a message when the name switch runs, no layout for fields, enumerators and function pointer typedefs, a refusal for a bare name on a line that cove does not read, and the refusal of a C typedef that two headers declare as a known gap.
- **A result's type on both sides of the name** is told by the text: `returned_text` stops at the name, and an open `(` there means that the type goes on after the parameters. The prototype looked for a function type alone, so `int (*f(int a))[3]` got the label `int (*`.
- **A typedef of a function type** (`typedef int F(int a);`) gets no layout, as the plan's table says. The prototype gave it the label `typedef int`.
- **`doc_comment_edit` is `doc_comment_layout`**, which gives the text alone; `write_doc_rewrite` decides whether the declaration gets it.
- **The name an entry binds** is its last word, not what follows the last blank. The prototype missed `{size}` and `{count,size}`, which have no blank before the name.
- **The cursor on a type before `::`**, as on `Point` in `geo::Point::make`, offers the action for the type. The prototype offered none, since it read each record before a `::` as a module's.
- **A name after a `::` with a line break or a comment beside it** counts as qualified. The prototype took it for a bare name, so the change from `size` to `geo::size` edited it too and was refused with a wrong cause.
- **A new error** is shown as `In the changed text, <place>: <message>`, since a removed list entry can move the lines. A build that gives no index is refused with its first new error, else with the old one that stops it.
- **A file of std** opened by itself offers the action, though the plan's table has "no action". It is then a loose file, whose edits stay in it, and the plan's own verification runs the change on such files.
- **A result's own qualifiers** stay in its label, `const int` for `const int f()`, as docs/conventions.md asks for the type as the signature writes it. The plan left them out.
- **The labels were compared with std's** by a build whose `write_rewrites` runs for all modules, over a copy of `lib/std` without its doc comments: 1,163 equal, none different, and the one line left is in a file with `[[doc(…)]]`, whose comments stayed.
