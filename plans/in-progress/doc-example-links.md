---
depends-on: [doc-and-import-rewrites, parameter-hover-docs]
---

# Links in Doc Comment Examples — Implementation Plan

## Overview

The names in the `cove` fences of doc comments, such as `Example:` sections, become navigable in the VS Code extension:

| Where | What the user does | What happens |
|---|---|---|
| a source file | F12 or Ctrl+click on `rotate_all` in an example | goes to the declaration of `rotate_all` |
| the hover popup | click on `rotate_all` in the example's code | the same; the name is the link, in a code colour, with a tooltip `lib/std/math.cove:4114` |

Cove checks the example's text as the entry file of a program and prints what each of its names is. The extension sends the text and turns the answer into a location or links. The compiler gets one small option, `cove check --index --entry FILE`; the rest is a new file, `editors/vscode/examples.js`, and a hook in [editors/vscode/index.js:366](../editors/vscode/index.js#L366).

**Start branch:** `feature/parameter-hover-docs`, once [its plan](parameter-hover-docs.md) is implemented.[^branch] That branch starts from `feature/doc-and-import-rewrites`, which is implemented. Line numbers are of the latter's tip, b0154b18, and differ from `main`. `parameter-hover-docs` moves some of them, in `index.js` above all, and rewrites `docTextOf`: check every line number, and step 9 against the code, before starting. Find each place by its symbol name.

**Size budget (hard), added lines**, a changed or moved line counting as one, by the commands in Verification:

| | Code | With comments and blank lines |
|---|---|---|
| `src/` | **25** | **40** |
| `editors/vscode/` | **190** | **290** |

A working prototype of the extension's part has 133 code lines in `examples.js` and about 30 changed lines in `index.js`. If a count passes its limit, stop and report.

---

## Architecture Decisions

The user decided (2026-12-24): Ctrl+click on a name in an example goes to its declaration; it works in the hover popup and in the source file; in the popup the names in the code are the links, in code colours, not link colour and not a separate list. The user also decided (2026-12-24) that an example whose library needs package settings the project lacks, as those of `std::text::simdutf` do, stays a plain block. Everything below is a choice of this plan.

### Cove checks the example's own text, and nothing guesses

The extension sends the example through `checkWith` ([editors/vscode/check.js:326](../editors/vscode/check.js#L326)), which already checks a given text in place of a file's (`--unsaved`). It reads the answer with `parseIndex`. The precedent is the refactorings, which check their proposed text the same way.

A name Cove gives no target gets no link. An example that Cove cannot check keeps today's plain code block.

### The text keeps every name at its place

The text sent has the example's lines at their own line numbers. Each comment marker is replaced by as many spaces, and every line before the example is empty. The places in Cove's answer are then the places in the source file, and no code translates them.

For this comment, whose fence opens on line 7:

```text
 7   * ```cove
 8   * import shapes;
 9   *
10   * int four = shapes::twice(2);
11   * ```
```

the two texts are, with `·` for an empty line:

```text
      as a file                          as a function's body
 7  ·                                    ·
 8     import shapes;                       import shapes;
 9  ·                                    void example() {
10     int four = shapes::twice(2);         int four = shapes::twice(2);
11                                       }
```

### The parser decides the form of an example

An example may be a whole file, a program, a test file, or imports followed by statements ([docs/conventions.md](../docs/conventions.md), Examples and Markdown). The extension has no rule for telling them apart. It checks both texts above at the same time and uses the first that gives an index, the file before the body.[^form]

| Example | As a file | As a body | Used |
|---|---|---|---|
| imports, then `assert(four == 4);` | syntax error, no index | index | body |
| imports, then `int main() { … }`, or an `impl` | index | not looked at | file |
| imports, then `[[test]] void t() { … }` | index, and an error about the mark | not looked at | file |
| no import, `int four = 2 * 2;` | index | not looked at | file |

In the body text, `void example() {` replaces the first empty line of the example if its first line starts with `import `. Otherwise it goes on the fence's line.

The wrapping rule of `make test` stays in `tools/docs/gen_api.py`, unchanged. The editor has no copy of it.[^gen-api]

### Names that need `_GNU_SOURCE`

If neither text gives an index, both are checked once more with `--cflag -D_GNU_SOURCE`. This gives the examples of functions such as `getaddrinfo_a` their links, which glibc declares only with that macro.[^gnu]

### The example is checked as its own file is

`checkTarget(file)` ([editors/vscode/check.js:160](../editors/vscode/check.js#L160)) says how, where `file` is the file that holds the comment, also when the hover is in another file:

| Comment in | Checked in | Entry | With |
|---|---|---|---|
| a file under a project's `source/` | the project's directory | `source/cove_doc_example.cove` | the project's flags, packages and modules |
| any other file, std's included | the file's directory | `cove_doc_example.cove` | Cove's defaults |

`cove_doc_example.cove` never exists on disk: Cove gets its text on stdin. Navigation in a source file needs no index of that file, so it also works in std's target files and in `libc/string.cove`, which have none when opened alone.

### One new option, `--entry FILE`

`cove check --index --entry FILE` checks FILE in place of the program's entry file, `source/main.cove` or the file named, and prints only the index lines of FILE's own names and blocks. The option is needed for two reasons: a project's flags otherwise come only with `source/main.cove`, and the whole index is about 2.8 MB for an example of `std::math`.

`Program` gets a flag that `write_index` reads. No signature changes.

### Targets in the comment's own file

- A local of the example has its declaration in the entry. Its target is the same place in the comment's file.
- Cove finds std through `build/lib/cove`, a link to `lib/`. A target that is the comment's own file by its real path is given as that file, so that VS Code opens no second tab of it.

### Answers are kept until something changes

An answer is kept by file and text. All are dropped when any document changes or is saved, or a setting changes. Nothing runs until a Ctrl+click, another go to definition or a hover asks. Checks as you type are not affected.

A hover waits at most one second for its links. If the check takes longer, as when Cove first reads a set of C headers, the hover shows the plain block, and the next one has the links.

Like every check, these run only in a trusted workspace with `cove.checkOnSave` on.

### The popup: only the example's part is HTML

A hover may hold several Markdown strings. The text before the example, the example and the text after it become one each, and only the example's has `supportHtml`. Text such as `Quat<T>` in the others is therefore never read as HTML.

The example's string is a `<pre>` block of escaped code. VS Code's sanitizer allows this form:

```html
<a href="file:///…/math.cove#4114%2C17" title="lib/std/math.cove:4114"><span style="color:var(--vscode-charts-yellow);">rotate_all</span></a>
```

The `span` sets the colour, which otherwise would be the link colour. The style must be written exactly so, with the `;` and no spaces.

After the block, on a line of its own, comes an empty Markdown link per target, `[](file:///…)`. With VS Code on Windows and the code in WSL, a `file:` address must be turned into one of the WSL machine. VS Code does so only for the addresses of Markdown links, and then uses the result for every link with the same address, HTML ones included.[^remote]

### Colours

An extension cannot read the theme's token colours, so each kind of token gets the nearest colour a theme does give. One table in `examples.js` holds them:

| Token | Theme colour | Default dark / light |
|---|---|---|
| keyword (`word` lines) | `debugTokenExpression-boolean` | `#4e94ce` / `#0000ff` |
| string, character | `debugTokenExpression-string` | `#ce9178` / `#a31515` |
| number | `debugTokenExpression-number` | `#b5cea8` / `#098658` |
| comment | `charts-green` | `#89D185` / `#388A34` |
| function, method, macro | `charts-yellow` | theme's yellow |
| module, struct, enum, type, trait, type parameter | `terminal-ansiCyan` | theme's cyan |
| variable, parameter, field, enum constant | `symbolIcon-variableForeground` | `#75BEFF` / `#007ACC` |

The kinds of names and the keywords come from Cove's answer. Strings, numbers and comments come from one regular expression; it decides colours only, never a link. In an example without links, the block keeps VS Code's own colours.

---

## Public API

Command line:

```text
--entry FILE      check --index: check FILE as the program's entry, and print the index of its names alone (docs/build.md)
```

`editors/vscode/`:

```js
// examples.js
function registerExamples(context, index)   // index: what registerIndex returned

// index.js, added to what registerIndex returns
useLinks(link)                              // link(hover, index, docs) gives a hover, or a promise of one

// index.js, exported
function commentLines(lines)                // [{ text, language }], language undefined outside a fence

// check.js, exported
function checksAllowed()                    // the setting and the workspace's trust
```

---

## Internal Structure

The entry's two texts, from `first`, the 0-based line of the example's first line, and `code`, each line's text and the column it starts at:

```js
function textsOf({ first, code }) {
    const file = [...Array(first).fill(''), ...code.map(({ at, text }) => ' '.repeat(at) + text)];
    const body = [...file, '}'];
    const imports = code[0].text.startsWith('import ');
    body[imports ? first + code.findIndex(({ text }) => !text) : first - 1] = 'void example() {';

    return [file, body].map(lines => `${lines.join('\n')}\n`);
}
```

An example with imports and no empty line puts the wrapper above the imports. Its body text then does not compile and gives no links, which is right.

`void` and `example` of the wrapper are in Cove's answer too. A record or word is kept only if it lies within its line's text: `start >= at && end <= at + text.length`, with no line for the fence.

The tokens of a line, tried in this order at each place:

```js
/(?<comment>\/\/.*)|(?<string>"(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])*')|(?<number>\d[\w.']*)|\w+/g
```

---

## Ordered Implementation Steps

1. **`src/main.cpp`: the option.** Add `std::string index_entry` to `Options`, a branch for `--entry` in `take_option_value`, and `--entry` to `takes_value` in `parse_options`, to the row `--index --extract --names` of `OPTION_USES` and to `USAGE`. In `check_mode_options`, reject `--entry` without `--index` with `'--entry' needs '--index'`, and with `--tests` with `'--entry' replaces the program that '--tests' checks`. In `load` ([src/main.cpp:1127](../src/main.cpp#L1127)), pass it as the entry path in both modes when it is given. In `run_loaded`, set `program.index_entry_only`. Check: `cove check --entry x.cove` exits with 2 and the first message.
2. **`src/program.h` and `src/sema/index.cpp`: the short index.** Add `bool index_entry_only = false;` beside `indexed` ([src/program.h:430](../src/program.h#L430)). In `write_index` ([src/sema/index.cpp:2519](../src/sema/index.cpp#L2519)), when it is set, call `indexer.module(*program.entry)` alone and return. Update the comment in `src/sema/index.h`.
3. **`src/support/source.cpp`: an entry that is not on disk.** In `canonical_path` ([src/support/source.cpp:34](../src/support/source.cpp#L34)), make the path absolute before `weakly_canonical`. Today a bare name such as `cove_doc_example.cove` stays relative when no such file exists, so its unsaved text is not found.[^canonical]
4. **`tests/project/test_index.sh`: the option.** Add the cases marked T1 in Expected Behaviour. Run `make PROFILE=release` and `make test ONLY='project/test_index project/test_check project/test_query'`.
5. **`editors/vscode/check.js`: `checksAllowed`.** Move the closure `allowed` of `registerCheckOnSave` to a function of the module and export it.
6. **`editors/vscode/index.js`: `commentLines`.** Take the walk over a comment's lines out of `docOf` ([editors/vscode/index.js:741](../editors/vscode/index.js#L741)) into `commentLines(lines)`, which gives each line's text as `docOf` shows it and the language of the fence that holds it: `undefined` outside a fence and on the fence's own lines, `''` for a fence without a language. A line that starts with `/*` closes a fence left open, so that one faulty comment does not affect the next. `docOf` keeps its cut of the first and last line, the `Cost:` line break and its result. Export `commentLines`. Check: `make test ONLY=project/test_vscode` passes with no test changed.
7. **`editors/vscode/examples.js`: go to definition.** Create it with the license header and these functions:
    - `examplesOf(file)`: the `cove` fences of `currentLines(file)`, by `commentLines`. A line's `at` is `line.lastIndexOf(text)`.
    - `textsOf(example)`: as above.
    - `checkExample(example)`: runs the checks through `checkWith`, reads each stdout with `parseIndex`, takes the entry's `records` and `words`, and maps the targets. Leave `--tests` out of the target's arguments.
    - `namesOf(example)`: the kept promise, `[]` where `checksAllowed()` is false or a check cannot start.
    - `provideDefinition(document, position)`: the target of the name at the position.
    - `registerExamples(context, index)`: registers the provider and drops the answers on `onDidChangeTextDocument`, `onDidSaveTextDocument` and `onDidChangeConfiguration`.

    VS Code asks every definition provider, so `definition` of `index.js` stays as it is. Call `registerExamples(context, index)` in `extension.js` after `index.useSettle(settle)`. Add the cases marked T2 to `tests/project/test_vscode.sh`.
8. **Gate: the popup in the user's VS Code.** An agent cannot judge this step. Do it before step 9.
    - In a scratch directory, not in the repository, make a small extension: a `package.json` (`name`, `publisher`, `displayName`, `description`, `version`, `license`, `engines` `^1.90.0`, `main`, `extensionKind` `["workspace"]`, `activationEvents` `["onLanguage:cove"]`, `categories`) and an `extension.js` that registers one hover provider for `cove`. The provider returns three Markdown strings: a plain one, one of the form in _The popup_ written by hand, and a plain one holding `Quat<T>`. The code shows every row of the colour table and links to `/usr/include/assert.h`, line 108, and to a place in `lib/std/math.cove`.
    - Package it with `python3 tools/vscode/package_vsix.py <dir> LICENSE <dir>.vsix`.
    - Ask the user to run `code --install-extension <dir>.vsix` in a WSL terminal of VS Code, reload the window, hover any name in a `.cove` file, and answer these questions. Afterwards: `code --uninstall-extension <publisher>.<name>`.

    | Question | If not |
    |---|---|
    | Do both links open the right file at the right line, in the WSL window? | stop: keep steps 1 to 7, leave out steps 9 and 10, and report |
    | Do the names have code colours, not the link colour? | the same |
    | Does the tooltip show the file and line? | go on without it, and say so |
    | Are the colours acceptable, in a dark and a light theme? | change the table with the user |
    | Is the block's font and spacing acceptable, with no large gap below it? | try `<pre><code>`, then ask again |
    | Does the last text show `Quat<T>`? | stop and report |

    If the user cannot be asked during the run, commit steps 1 to 7 with their documentation, and report the gate as open.
9. **`editors/vscode/index.js`: the hook.** Add `linker` and `useLinks` in the way of `settler` and `useSettle`. Add `docsAt` and `traitOf`, as shown below, before `docTextOf` ([editors/vscode/index.js:836](../editors/vscode/index.js#L836)). In `docTextOf`, as `parameter-hover-docs` leaves it, only the line that finds `trait` changes: `const trait = traitOf(index, of);`. At the end of `hoverAt`, for a record with a target, return `linker(hover, found.index, docs)` if there is a linker, else the hover; `docs` is `docsAt(…)` of the target.

    ```js
    /** The trait's function that the impl's function at `place` defines, its place, or undefined. */
    function traitOf(index, place) {
        return index.implements.find(([impl]) => placeKey(impl) === placeKey(place))?.[1];
    }

    /** The ranges, each with its `file`, of the whole doc comments docTextOf shows for `place`: none for a parameter. */
    function docsAt(index, place, named) {
        const rangeAt = at => at && index.docs.has(placeKey(at)) && { file: at.file, ...index.docs.get(placeKey(at)) };

        return index.parameters.has(placeKey(place)) ? []
            : [cdocOf(index, place, named) ?? rangeAt(place), rangeAt(traitOf(index, place))].filter(Boolean);
    }
    ```

    A parameter's hover shows single items of its function's comment, and an item never holds an example. It therefore needs no ranges, and `linkExamples` returns its hover as it is.
10. **`editors/vscode/examples.js`: the links.** Add:
    - `linkExamples(hover, index, docs)`: the examples of `docs` whose fence the hover's text holds. Map each range's lines with `lineMapping` from the index's lines to the file's lines now. With no example, return the hover itself, not a promise.
    - `withLinks(hover, examples)`: waits for the names, at most `HOVER_WAIT_MS`, 1000, and splits the text at each example with at least one target.
    - `linkedCode(example, names)`: the `<pre>` block and the empty links. Escape `&`, `<`, `>` and `"` as numeric entities.
    - the colour table and the token expression, each with its comment.

    Register `linkExamples` with `index.useLinks` in `registerExamples`. Add the cases marked T3.
11. **Documentation**, as Documentation Impact lists it.
12. **Install and try it.** `make vscode`, then ask the user to install `build/cove.vsix` and go through the manual cases.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Create | `editors/vscode/examples.js` |
| Modify | `src/main.cpp`, `src/program.h`, `src/sema/index.h`, `src/sema/index.cpp`, `src/support/source.cpp` |
| Modify | `editors/vscode/check.js`, `editors/vscode/index.js`, `editors/vscode/extension.js` |
| Modify | `tests/project/test_index.sh`, `tests/project/test_vscode.sh` |
| Modify | `docs/build/commands.md`, `docs/build/editor-index.md`, `docs/editors.md`, `docs/editors/checking-and-navigation.md`, `docs/editors/limits.md`, `ARCHITECTURE.md` |
| Modify | `.agents/ssot/editor-index.md`, `.agents/ssot/README.md` |

---

## Expected Behaviour

**T1, `test_index.sh`:**

| Command | Result |
|---|---|
| `check --index --entry source/x.cove --unsaved` in a project, `x.cove` only on stdin | status 0; every `use`, `decl` and `top` line is of `source/x.cove`; a name of `geo.cove` points into it; no `scope`, `keyword` or `worddoc` line |
| the same in a library without `source/main.cove` | the same |
| `check --index --entry x.cove --unsaved main.cove`, `x.cove` only on stdin | the same, for `x.cove` |
| the text uses a macro that only the project's `cflags` define | it resolves |
| the text has a syntax error at file scope | status 1, empty stdout |
| `check --entry x.cove`; `check --index --tests --entry x.cove` | status 2 and the message of step 1 |

**T2 and T3, `test_vscode.sh`, with the real `cove`.** One table drives both: each name is asked for with go to definition at its place in the source file, and looked up among the links of a hover on the documented declaration. Both must give the same target.

| Example of | Name | Target |
|---|---|---|
| a project's function | the function itself | its declaration in the project's file |
| the same | a local declared in the example | its declaration, in the comment |
| the same | `assert` | the macro in `assert.h` |
| the same | the module in `shapes::` | line 1 of `shapes.cove` |
| the same | a macro from the project's `cflags` | no target, and no link |
| `Quat::rotate_all` in `std/math.cove`, an indented comment | `rotate_all` | its line in the file that was opened, not in `build/lib/cove` |
| `memcpy` in `std/libc/string.cove` | `memcpy` | `string.h` |
| `getaddrinfo_a` in `std/posix/netdb.cove` | `getaddrinfo_a` | `netdb.h` |
| `mock` in `std/test.cove`, a test file | `noon` | its declaration, in the comment |
| a function documented with `//` lines | the function itself | its declaration |

The hover's column needs a use of the declaration in an indexed file. For the `_GNU_SOURCE` row, index a project whose `cflags` hold `-D_GNU_SOURCE`.

Further cases, all automated:

- A position on a comment, a string, a number, a keyword, the fence line, prose or code outside comments gives `null`. Outside a `cove` fence it starts no check.
- An example that does not compile: go to definition gives `null`, and the hover is one Markdown string, unchanged.
- The hover's strings, with tags removed, entities read back and the empty links cut, together hold the same text as the hover without links, apart from the fence's own two lines.
- An example with `a < b && c`, `"<b>"` and `&x` shows them as written. The strings beside the example have no `supportHtml`.
- A hover without an example, such as a parameter's whose function has one, gives its answer at once, not a promise, when no settle is set, as today.
- The same example asked for twice starts checks once. After a change of any document it starts them again.
- With `cove.checkOnSave` off or in an untrusted workspace, no check starts.
- With a `cove` that rejects `--entry`, there are no links and no message.
- An unsaved line above the declaration moves the target by one line.
- A non-ASCII character earlier on the line, as in `"é"`, does not shift a link.

The stub for VS Code in `test_vscode.sh` needs: `Uri.file(…).with({ fragment })` with a `toString`, `workspace.asRelativePath`, `workspace.onDidChangeConfiguration`, and a place of its own for this definition provider and change handler, since it keeps only the last one registered.

**Manual**, in VS Code: the questions of the gate on `Quat::rotate_all`, `memcpy` and a function of the user's own project; clicking a link; and that ordinary hovers look as before.

---

## Verification

```sh
make PROFILE=release
make test ONLY='project/test_index project/test_vscode project/test_check project/test_query project/test_extract'
make lint
make docs
# added lines: all, then code; the same two for editors/vscode, after `git add -N editors/vscode/examples.js`
base=$(git merge-base HEAD feature/parameter-hover-docs)
added=$(mktemp)
git diff -U0 "$base" -- src | grep '^+' | grep -v '^+++' | tee "$added" | wc -l
grep -vcE '^\+\s*($|//|/\*|\*)' "$added"
```

**All of std.** Run `checkExample` over every `cove` fence of `lib/` in a throwaway script, eight at a time. Of the 1,609 `Example:` sections, the plan's prototype got an index for all but the 18 of `std::text::simdutf`, which need simdutf's package. The only names without a target were 159 lanes of built-in vectors, such as `.x`, and 5 uses of `sig_atomic_t`.[^sweep]

**Time** (release build, headers cached): 0.1 to 0.45 s for a first answer, and nothing for a second. `cove check --index` without `--entry` takes the time it took.

Before calling the branch done, run the full `make test` as `CLAUDE.md` says.

---

## Documentation Impact

| File | Change |
|---|---|
| `docs/build/commands.md` | a row for `--entry FILE` after `--index` |
| `docs/build/editor-index.md` | a paragraph in _The editor index_: what `--entry` checks and which lines it prints |
| `docs/editors/checking-and-navigation.md` | the rows _Go to definition_ and _Hover_, and a subsection `### Examples in doc comments`: what is linked, how an example is checked, that it must compile with its own imports, and when the plain block is shown |
| `docs/editors/limits.md` | the colours are near the theme's, not its own; an example of a library that needs flags from the project using it has no links; completion's documentation and the examples of keywords have none |
| `docs/editors.md` | the sentence that lists the features |
| `ARCHITECTURE.md` | item 7 (`--entry`, `Program::index_entry_only`) and item 9 (`examples.js`, `commentLines`, `docsAt`, `traitOf`, `useLinks`) |
| `.agents/ssot/editor-index.md` | the user's decisions of 2026-12-24 under Decisions, the plain block included; a section _Plan choices of doc-example-links_; the gaps under Known gaps |
| `.agents/ssot/README.md` | the Editor index line |

`lib/` does not change, so `make api-docs` is not needed.

---

## Potential Challenges

- **VS Code's sanitizer is stricter in another version.** The form was read from the installed version, and the extension accepts 1.90 and later. Where a style is refused, the names show in the link colour and still work.
- **Two checks at once use the same header cache.** `cove query` already runs two side by side. A check of an example did not slow the project's next check.
- **A name nothing declares in an example.** On the start branch, Cove then reads every module once to suggest an import, which can take seconds the first time. The hover's one-second limit covers it.
- **`docOf` has a twin**, `comment_text` in `tools/docs/gen_api.py`. Step 6 must not change what `docOf` returns; `docItem` of `parameter-hover-docs` reads that text too.

---

## Critical Files

- [editors/vscode/index.js](../editors/vscode/index.js): `hoverAt`, `docTextOf`, `docOf`, `lineMapping`, `currentLines`, `parseIndex`
- [editors/vscode/check.js](../editors/vscode/check.js): `checkTarget`, `checkWith`, the precedent for checking a given text
- [src/main.cpp](../src/main.cpp): how `--extract` and `--names` are read and checked, the precedent for `--entry`
- [src/sema/index.cpp](../src/sema/index.cpp): `write_index`, `Indexer::module`
- [tests/project/test_vscode.sh](../tests/project/test_vscode.sh): the stub, and the part on `settle` for providers with the real `cove`
- `docs/conventions.md`, `WRITING.md`, `tests/CLAUDE.md`, `editors/CLAUDE.md`

---

## Non-Goals

- Hover, semantic colours, completion and rename inside examples in source files. The user asked for the jump.
- Links in completion's documentation ([editors/vscode/completion.js](../editors/vscode/completion.js), `docTextOf`). It is read while typing, and each item shown would start checks.
- Links in the examples of keywords, attributes and builtins. Their text is in the compiler, not in a doc comment, and has no place to jump back to.
- Links on the website's API pages.
- A project's flags for the examples of a library outside it. An example has one answer wherever it is shown. An example that needs those flags keeps the plain block.
- Guessing the import that an example leaves out. An example without its imports does not compile when copied, and it gets no links.

---

## Notes

[^branch]: `parameter-hover-docs` is the smaller plan and changes `docTextOf`, `parseIndex`, `index.cpp` and the same two tests, so it goes first. `feature/doc-and-import-rewrites`, below it, is the tip of one line of branches that holds `extract-function-results`, `diagnostic-fixes`, `index-unfinished-parentheses`, `unimported-names`, `extract-function-kept-declarations`, `spelling-suggestions`, `code-rewrites` and `mistyped-pointer-declaration`. They change `check.js`, `index.js`, `extension.js`, `main.cpp`, `index.cpp` and `test_vscode.sh`, which this plan changes too. Among other things they add `--names` in each place where `--entry` goes. `feature/endless-generic-naming` touches none of these files. Starting from `main` would work and cost a conflict in each.

[^form]: The alternative was the rule of `make test`: an example is wrapped unless it holds `int main() {`, holds a test, or belongs to a module or trait. The editor would then need to know which declaration a comment belongs to, and users' own examples follow no such rule. An index is printed only once name resolution has finished without an error, so a text that does not fit its form gives none. Of std's examples, 199 gave an index as a file and 1,392 as a body. Running both at once costs a second process of about 0.1 s and halves the wait for the common form.

[^gen-api]: Moving `examples`, `is_test` and `example_module` into cove was considered. `gen_api.py` would still need them for the layout checks and for the examples of `src/lex/words.h`, which are in no Cove file. The compiler would have to print every example's place and form in every index. Since the parser tells the form, there is no second copy of the rule to remove.

[^gnu]: `gen_api.py` finds these examples through the index's `?` marks on doc statements. Checking again needs no such mark and works for a user's binding too. The answer is exact for a program built with that macro, which is what the doc comments of these functions tell the reader to do.

[^remote]: Read from the installed VS Code. The extension host collects the addresses of the `link` tokens that its Markdown parser finds, into a table sent along with the text, and rewrites the table's values for the remote machine. The window looks up each `a` element's `href` in that table. An `a` written as HTML makes no `link` token, so without the empty links its `file:` address would open a path on Windows. The Markdown parser `marked` was run on the form and gives a `link` token for `[](file:///…)`. `MarkdownString.baseUri` was considered instead; it would encode the `#` before the line number.

[^canonical]: The same fault affects an open, never saved `.cove` file outside a project, whose text the extension sends today. In a project the path starts with `source/`, which exists, so it already resolves.

[^sweep]: Run on 2026-12-24 with the release build of `main`: 199 as a file, 1,308 as a body and 84 as a body with `_GNU_SOURCE`. The prototype's go to definition was also tried on a project with its own `cove.project`, on std opened in this repository, and on a copy of std installed beside a copy of `cove`. All gave the right places.

---

## Implementation Notes

**The gate (step 8):** the user tried the gate extension on 2026-12-25 and answered "Seems to work", which was taken as passed for the links and the look in general. They gave no separate answer on the light theme, the tooltip or `Quat<T>`. The colour table is the plan's.

**Start point.** `feature/reject-trailing-comma`, 9a59140a, not `feature/parameter-hover-docs`; use it in the Verification commands. Size against it: `src/` 20 code lines and 35 in all (of 25 and 40), `editors/vscode/` 190 and 309 (of 190 and 290, which the user raised to 210 and 310).

**Deviations in steps 1 to 7:**

- `commentLines` existed, as `commentLines(lines, doc)` with a flag `code` per line. It has `language` in place of the flag, and its two readers of the flag, `docOf` and `docItems`, use that. `examples.js` calls it with the whole file as the range.
- A line that starts with `*/` closes an open fence too, not only one that starts with `/*`. Otherwise a fence left open in a `/** … */` comment took in the code below it.
- `checkExample` returns the records and the text read of each file they point to.
- **A kept answer holds only while the files it points to read as the check read them (audit round 1).** The plan's events missed a file closed without saving, and a file changed on disk, and gave an old line without saying so. Invariant: a jump goes to a line of the text the check read, and that text is the file's now. `namesOf`, the one reader of the kept answers, compares them, but not for a request that waits while its own check runs, a window of under half a second; closing a document drops the answers too.
- **A target's file has the path the editor knows it by (audit round 1),** not only for the comment's own file: any file whose unsaved text cove was sent counts. One function, `linesRead` in `check.js`, gives a file's lines as the check read them, by the real paths of both sides, as cove does; `parseIndex` and `parseDiagnostics` are its readers (audit rounds 1 and 2). Before, an unsaved std file reached through `build/lib` gave wrong columns, in ordinary navigation and diagnostics as well.

**The rule "no index means try the other form"** still holds with the parser that reads on after an unfinished argument. At file scope a call is an error at its `(` whatever follows, and `int x = f(1, ;` stops with `expected ')'`. `test_index.sh` checks five such texts.

**The sweep over std**, repeated with this code: 1,609 examples, names for all but the 18 of `std::text::simdutf`, in 38 s with five at a time. Names without a target: the lanes of built-in vectors, and the segments of an import path that name no module the example loads, such as `std`.

**Deviations in steps 9 and 10:**

- `useLinks` takes `link(text, index, docs)`, which gets the hover's Markdown and returns what it shows, or undefined, not a hover. `hoverAt` makes the hover in one place, with its range.
- `docsAt` gives no range for a type parameter either, whose hover shows single items.
- **An example is linked only where the hover's text holds it, after the ones before it (audit round 1 of this part).** The text comes from the index and the examples from the file as it is now. When the file held them in another order or number, the text was cut in the wrong place. An example edited or moved since the index read it can stay a plain block.
- An example with an error inside a function's body can have an index. Its names that cove knows are links; the plan expected none.
- `linkedCode` puts a name's title together from its target, and gives each token one `span`. Characters outside ASCII are single characters without a colour.

**The popup's HTML over std:** for each of the 1,591 examples with names, the block was read by the Markdown parser and the style rule of the installed VS Code 1.148. The code reads back unchanged, every name with a target is a link (46,848), and each address has its empty link. The longest block is 35 KB, below the 100,000 characters at which VS Code cuts a text. The popup itself, with the finished extension, is still to be tried by hand.
