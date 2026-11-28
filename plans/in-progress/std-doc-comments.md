# Std Doc Comments — Implementation Plan

## Overview

Every declaration in `lib/std` gets a clear doc comment, and the VS Code extension shows a declaration's doc comment in hover and as a completion item's documentation. The extension finds the comment itself, in the source lines it already reads for hover's code block: the comment that ends the declaration's line, else the comment block that ends on the line directly above it. The index that `cove check --index` prints already gives each declaration's file and line, so finding comments needs no compiler change. The same rule shows a C header's comment above a C declaration, such as glibc's `/* Write formatted output to STREAM. */` above `fprintf`, and a user's own comments in their Cove code.

The extension change lives in [editors/vscode/index.js](../editors/vscode/index.js) (`splitComment`, `commentOf`, `hover`, `declarationOf`) and [editors/vscode/completion.js](../editors/vscode/completion.js) (`resolveCompletionItem`). The std change is comments only, in 11 files of `lib/std`: 69 doc comments added where a declaration has none and about 50 rewritten, so that each starts with what the symbol does for a caller. [tests/project/test_vscode.sh](../tests/project/test_vscode.sh) gains tests of the rule, of hover and completion, and a check that every std declaration has a doc comment. `docs/std/README.md`, `docs/editors.md` and `CLAUDE.md` record the convention and the feature.

A small compiler change rides along: the index states a function's type where it declares the function and where a method is called. In [src/sema/index.cpp](../src/sema/index.cpp), the `top` line of a function (plain, impl or generic, in its declared form) gets the function's type as its detail, and the impl's name, which that detail holds today and the outline shows, moves to an eleventh field of that line. A method call's `use` line gets the method's type as called. Completion's `return` rule then reads the enclosing function's return type from its `top` line instead of the text before its name.

**Size budget (hard).** `editors/vscode/*.js`: at most **40 code lines of net growth** (no blank lines or comments), about 34 estimated (31 for doc comments, 3 for the index's function types), and at most 76 lines inserted in all, by `git diff main -- editors/vscode/`. `src/`: at most **12 code lines of net growth**, about 8 estimated, and at most 20 lines inserted in all, by `git diff main -- src/`, all in `src/sema/index.cpp`. `lib/std/`: comments and blank lines only; no line's code changes, measured by the check in step 15. Tests and documents are not counted.

---

## Decisions Made by the User

1. Every std library symbol gets a clear doc string, shown on hover and in completion (2026-11-28).
2. The scope is everything in `lib/std`, not only the public API: exported functions, types, fields, methods, enumerators and constants, and also static helpers and private `_` fields (2026-11-28).
3. The index carries function return types, and completion's `return` rule reads the function's type from the index instead of the declaration's text (2026-11-28, "Yes, fold it in"). How it is done is this plan's choice.

Every other choice below is this plan's, including how decision 3 is done (an eleventh field for the impl name, the `void (` test). The brief's proposals were kept, with these settled: C headers' comments are shown too; any comment form counts, not only `/** */`; a trailing comment wins over one above; completion reads the comment lazily through `resolveCompletionItem`; the coverage check lives in `test_vscode.sh` and reuses the extension's own `commentOf`.

---

## Architecture Decisions

### The extension finds the comment in the source lines it already reads

The precedent is hover's code block: `hover` ([editors/vscode/index.js:153](../editors/vscode/index.js#L153)) reads the target's line through `declarationOf` ([editors/vscode/index.js:309](../editors/vscode/index.js#L309)) from the lines the index entry holds, and completion's `item` ([editors/vscode/completion.js:291](../editors/vscode/completion.js#L291)) reads the same line through `linesOf` for its detail. A new `commentOf(lines, line)` beside `declarationOf` reads the lines around that same place. Finding comments needs no compiler or index change.[^no-index-change]

### The rule: the comment ending the line, else the comment directly above

`commentOf(lines, line)` returns, as Markdown text:

1. the comment that ends line `line` (`// …` to the end of the line, or a `/* … */` that closes at its end), if there is one;
2. else the `/* … */` block that closes on line `line - 1` and whose first line starts with `/*`, or the run of lines starting with `//` that ends on line `line - 1`;
3. else `''`.

Comment markers (`/**`, `/*`, `*/`, `//`, a leading `*`) and each line's indentation are removed, and the lines are joined with `\n`, so a blank line inside a block keeps its paragraph break. String and character literals are skipped when looking for a trailing comment. Both forms count, in Cove files and C headers alike.[^any-form] A trailing comment wins over one above.[^trailing-first]

| Lines (the declaration is the last) | `commentOf` |
|---|---|
| `/** The elements in use. */` · `size_t len() const;` | `The elements in use.` |
| `/**` · ` * A.` · ` * B.` · ` */` · `int f();` | `A.\nB.` |
| `    T *_data;    // the elements` | `the elements` |
| `// a` · `// b` · `int f();` | `a\nb` |
| `/** Above. */` · `int n;    // trailing` | `trailing` |
| `    READ,    // "r": read` | `"r": read` |
| `/* Write formatted output to STREAM.` · (blank line) · `   This function is a possible cancellation point.  */` · `extern int fprintf (FILE *s);` | `Write formatted output to STREAM.\n\nThis function is a possible cancellation point.` |
| `#define EOF (-1) /* end of file */` | `end of file` |
| `/** Doc. */` · (blank line) · `int f();` | `''` (a blank line between) |
| `int a; /* about a */` · `int b;` | `''` (the comment belongs to `a`'s line) |
| `const char *u = "http://x";` | `''` (the `//` is inside a string) |
| `/**/` · `int z;` | `''` |

`declarationOf` drops the trailing comment too, through the same `splitComment`, so hover's code block and completion's detail no longer repeat the comment: `declarationOf(['    T *_data;    // the elements'], 0)` is `T *_data;`.

### Hover shows the comment last, as Markdown

Hover keeps its code block and its `Type:` line, then appends the doc comment as a Markdown paragraph. The text is passed to `appendMarkdown` unchanged, so backticks render as code and blank lines as paragraph breaks.[^markdown]

### Completion fills the documentation when VS Code resolves an item

`item` remembers, in a module-level `WeakMap`, how to read each item's doc comment, for items whose declaration has a file (members, module names after `m::`, and the file's module-level, imported and C names). The provider gains `resolveCompletionItem`, which VS Code calls for the item it shows details for; `resolve` sets `item.documentation` to a `MarkdownString` of the comment. Locals, `self`, `Self`, module names and keywords have no file in their items and get none.[^resolve]

### The std convention, and a check that every declaration follows it

`docs/std/README.md`'s "Rules for every module" gains a "Doc comments" rule, and `CLAUDE.md` a line pointing to it:

- Every declaration in `lib/std` has a doc comment: module-level declarations, impl functions, trait functions, fields and enumerators, statics and `_` fields included.
- The form is a `/** … */` block directly above the declaration, or, for a field, an enumerator or a one-line declaration in a group (a typedef, a one-line struct or impl), a `//` comment at the end of its line.
- The first sentence says what the symbol is or does, for its caller. The contract follows: what it returns on failure, who owns what, how long a pointer stays valid, preconditions and which builds check them.
- Code (names, types, expressions, literals) is written in backticks, always when it holds `<`, `>` or `*`.
- Notes on how a declaration is built go in `//` comments inside its body, or above its doc comment for a declaration with no body. A comment that heads a group of declarations is a `//` comment followed by a blank line, so that it is not the first declaration's doc comment.

| Before | After |
|---|---|
| `/** fputs of the string text, with no newline: errno's Error when it fails. */` | ``/** Writes the C string `text` to this stream with no newline, as `fputs` does: errno's `Error` when it fails. */`` |
| `grow`'s doc ending "It takes and returns values and is never inlined, so a Vec's address never reaches it." | that sentence moved to a `//` comment at the top of `grow`'s body |
| a `/** Geometry: … */` block above `Vec2f` only | a `// Geometry: …` comment and a blank line, then ``typedef float Vec2f [[vector(2)]];    // 2 `float` lanes, 8 bytes`` and one trailing comment per typedef |

`test_vscode.sh` checks the first rule mechanically: it indexes a project that imports every std module and asserts that `commentOf` finds a comment for every declaration the index records in a std file.[^coverage-check] Wording is not checked.

### Which std docs are rewritten

A doc comment is rewritten when its first words do not say what the symbol does (`std::io`'s docs open with the C function's name: "fopen of the file at path…"), when it holds a note for std's maintainers, when it is a group comment standing as one declaration's doc, or when Markdown would misread it (`<code>`, `Pool<T>`).[^io-rewrite] Every other existing doc comment stays as it is. The exact texts are in [Addendum: std doc work list](#addendum-std-doc-work-list).

### The index states a function's type where the function is declared and where a method is called

Today a function's own `top` line has an empty detail, or for an impl function the impl's name (`Point`, `Point::Area`), which the outline shows. A method call's `use` line (`p.sum()`) has an empty detail, while a plain call's has the function's type (`int (int)`). So the index never states a function's return type where the function is declared, and completion's `return` rule reads the text before the function's name on its saved line instead, which a typedef of `void` defeats (`Nothing reset()` gets `return ` with a space).

`src/sema/index.cpp` changes in three places:

- `Indexer::declare` ([src/sema/index.cpp:330](../src/sema/index.cpp#L330)): for a symbol whose `type` is a function type (`SemKind::Function`), the `top` line's detail is `described(type)`; `declarations` already passes `decl.sem`, the declared type, so a generic function shows its type parameters as written (`T (T *)`) and a method `self` as its first parameter (`int (const struct Point *)`), as member lines do. Other `top` lines keep an empty detail.
- An impl function's impl name moves to an **eleventh field**, written only on the `top` line of an impl function: `record` gains a `container` argument and writes `'\t' << container` after the detail when it is not empty.[^eleventh-field]
- `Indexer::callee` ([src/sema/index.cpp:424](../src/sema/index.cpp#L424)): the two branches of a call through `call.method` pass `described(function.sem)`, the method's type as the checker recorded it for the call, substituted for a generic impl (`struct Error (struct Vec<int> *, int)`). A bound call on a `T` keeps an empty detail, as its callee's type is unknown.

| Source | Line before | Line after (`\|` for a tab) |
|---|---|---|
| `int main() {` | `top\|…\|function\|…\|4\|5\|` | `top\|…\|function\|…\|4\|5\|int (void)` |
| `int sum() const {` in `impl Point` | `…\|method\|…\|12\|9\|Point` | `…\|method\|…\|12\|9\|int (const struct Point *)\|Point` |
| `int area() const {` in `impl Area for Point` | `…\|method\|…\|18\|9\|Point::Area` | `…\|method\|…\|18\|9\|int (const struct Point *)\|Point::Area` |
| `typedef void Nothing;` · `Nothing quiet(void) {}` | `…\|function\|…\|` | `…\|function\|…\|void (void)` (the typedef resolved) |
| `p.sum()` | `use\|…\|method\|…\|12\|9\|` | `use\|…\|method\|…\|12\|9\|int (const struct Point *)` |

(`main`'s spelling is the expected one, not yet run; the implementer copies the exact spellings from a run into the tests.)

The extension reads the new field and the new details:

- `parseIndex` accepts a record line of `FIELDS` or `FIELDS + 1` fields and keeps the eleventh as the record's `container` (`''` when absent).
- `outline` shows `r.container` as the symbol's detail, so the outline is unchanged: an impl function with its impl, any other declaration with none.
- `scopeNames`' `return` rule finds the `top` record at the start of `outer`, the function block holding the cursor (a function's block starts at its name, where its `top` record is), and inserts `return` bare when that record's detail starts with `void (`, the spelling of a function returning `void`; otherwise, also when the type is unknown, with a space. `void * (int)` returns a pointer and keeps the space.

Hover and completion are otherwise unchanged: hover's `Type:` line shows only for a `use` that is not a function or method, `typeOfName` reads no `top` records, and `item()` keeps counting arguments from `member.type`, else from the declaration's line.[^item-args]

---

## Public API

`editors/vscode/index.js` exports `commentOf` beside `declarationOf`:

```js
/** The doc comment of the declaration on line `line` (from 0) of `lines`, as Markdown; '' when it has none. */
function commentOf(lines, line) {}

module.exports = { registerIndex, parseIndex, lineMapping, declarationOf, commentOf, entryOf };
```

The completion provider gains `resolveCompletionItem`. Nothing else changes for callers.

---

## Ordered Implementation Steps

1. **`editors/vscode/index.js`: the rule.** Add `CODE`, `splitComment` and `commentOf` after `declarationOf` ([editors/vscode/index.js:309](../editors/vscode/index.js#L309)), as in [Addendum: extension code](#addendum-extension-code). Change `declarationOf` to cut the trailing comment through `splitComment`. Add `commentOf` to `module.exports` ([editors/vscode/index.js:313](../editors/vscode/index.js#L313)). Check: `node --check editors/vscode/index.js`.
2. **`editors/vscode/index.js`: hover.** In `hover` ([editors/vscode/index.js:153](../editors/vscode/index.js#L153)), read `commentOf(lines, target.line)` where the code block is appended, and append it after the `Type:` line when it is not empty. Update `hover`'s doc comment and the file's header comment (line 5) to mention the doc comment. Check: `node --check`.
3. **`editors/vscode/completion.js`.** Import `commentOf` from `./index` ([editors/vscode/completion.js:15](../editors/vscode/completion.js#L15)). Add the `docs` `WeakMap`, register each item's reader in `item` before its `namespace` early return, add `resolve`, and pass `resolveCompletionItem: resolve` in `registerCompletion` ([editors/vscode/completion.js:56](../editors/vscode/completion.js#L56)). Mention the documentation in `item`'s doc comment. Check: `node --check`; `git diff main --stat -- editors/vscode/` within the budget.
3a. **`src/sema/index.cpp`: function types.** In `declare`, pass `described(type)` as the `top` line's detail when `type` is a function type, and the impl spelling (today's `container`) as the new last argument of `record`. Give `record` a `const std::string &container = ""` parameter, written as an eleventh tab-separated field after the detail only when it is not empty. In `callee`, pass `described(function.sem)` as the detail of the two `call.method` branches. Update the doc comments of `declare`, `record` and `callee`. Check: `make`; `cove check --index` on the probe of the table above prints those lines; `git diff main --stat -- src/` within the budget.
3b. **`tests/project/test_index.sh`.** Update the expected lines ([tests/project/test_index.sh:55](../tests/project/test_index.sh#L55) on): `main`'s `top` line gains its type, the `top` lines of `sum` and `area` become `…|int (const struct Point *)|Point` and `…|int (const struct Point *)|Point::Area`, and the `use` line of `p.sum()` gains `int (const struct Point *)`; the `use` line of `geo::Area::area(&p)` gains its callee's type if the checker recorded one on that name (`function.sem`), else stays empty. Copy the exact text from a run, and add any `member` lines the new details bring (member lines follow every type a detail names). The substring checks at lines 125, 132 and 154 still hold. Check: the script passes.
3c. **`editors/vscode/index.js` and `completion.js`: read them.** In `parseIndex` ([editors/vscode/index.js:222](../editors/vscode/index.js#L222)), take a record line of `FIELDS` or `FIELDS + 1` fields, with `container: f[10] ?? ''`; document the field in `parseIndex`'s comment and beside `FIELDS`. In `outline` ([editors/vscode/index.js:179](../editors/vscode/index.js#L179)), pass `r.container` as the detail. In `scopeNames` ([editors/vscode/completion.js:217](../editors/vscode/completion.js#L217)), replace `inFunction` and `head` with the lookup of the `top` record at `outer`'s line and start, and `spaced`'s test with `!/^void \(/.test(record?.detail ?? '')`; name the record `enclosing`, as `own` is taken. Check: `node --check`; the existing assertion that `return` is bare in `void touch` still passes.
4. **`tests/project/test_vscode.sh`: the stub.** In the `vscode` stub ([tests/project/test_vscode.sh:57](../tests/project/test_vscode.sh#L57)) add `MarkdownString` (a `value` string, `appendCodeblock(code, lang)` appending a fenced block, `appendMarkdown(text)` appending `text`, each returning `this`, and a constructor taking the initial value) and `Hover` (keeping `contents` and `range`), and capture the hover provider: `registerHoverProvider: (selector, provider) => { hoverer = provider; }`, with `let hoverer = null;` beside `completer` (line 55).
5. **`tests/project/test_vscode.sh`: unit tests.** After the `declarationOf` assertion (line 191), assert every row of the table in "The rule" against `commentOf`, and `declarationOf(['    T *_data;    // the elements'], 0) === 'T *_data;'`.
6. **`tests/project/test_vscode.sh`: hover and completion against a real index.** Before the `manifest` lines (line 414), write the `docs` project of [Expected Behaviour](#expected-behaviour), index it with `$COVE check --index`, hand the index to `registerIndex(…).update(checkTarget(file), text)` as the scope test does, and assert the hover and completion cases there. Completion items come from `completer.provideCompletionItems` on a typed line, as `itemsAt` does for the scope project, and their documentation from `completer.resolveCompletionItem(item)`. Assert the function-type cases of Expected Behaviour too, and beside the `parseIndex` unit test (line 182) one that an eleventh field becomes `container`. Check: `bash -e` of the script passes (run it as `tests/run.sh` does, or through `make test`).
7. **`lib/std/types/vector.cove`.** Turn the three group docs into `//` comments each followed by a blank line, and give each of the 32 typedefs a trailing doc comment, per the work list. Check: `cove check` of a file that imports `std::types` succeeds.
8. **`lib/std/vec.cove`.** Per the work list: the `Cap` group comment, a trailing doc on each `Cap` struct, `grow`'s maintainer sentence moved into its body.
9. **`lib/std/test.cove`.** Per the work list: `PASSED`, `Case`'s fields, the five statics, `Show::show_value`, and one `/** … */` above each of the 16 one-line `Show` impls, the three `//` notes folded into those docs and the trait's.
10. **`lib/std/io.cove`.** Per the work list: the 22 function and method docs reworded to start with what they do, the six binary-mode enumerators, `File::printf`'s `gnu::format` sentence moved into its body.
11. **`lib/std/bench.cove`.** Per the work list.
12. **`lib/std/mem.cove` and `lib/std/mem/arena.cove`.** Per the work list.
13. **`lib/std/ops.cove`, `lib/std/string.cove`, `lib/std/error.cove`, `lib/std/pool.cove`.** Per the work list.
14. **`tests/project/test_vscode.sh`: the coverage check.** After the step 6 tests, in the same node script, write a project whose `source/main.cove` imports every std module, each under its own name (`import std::<path> as m<n>;`), and has a `main` returning 0. Require `path` at the script's top (it does not yet). List the modules with `fs.readdirSync(path.resolve(process.env.EXT, '../../lib/std'), { recursive: true })`, keeping names that end in `.cove` but not in `.<arch>.cove` (`/\.\w+\.cove$/`), and turning `mem/arena.cove` into `std::mem::arena`. Index it, `parseIndex` the text, and for every file of the index outside that project, collect each record that is `top`, or `decl` of kind `property` or `method`, whose `commentOf(entry.lines, r.line)` is `''`, as `file:line`. Assert the list is empty, printing it. Check: it passes after steps 7 to 13; run it once before step 7 to get the work list as the compiler sees it (69 lines on main).
15. **Check that std's code did not change.** `git diff -U0 main -- lib/std | grep -E '^[-+][^-+]' | grep -vE '^[-+]\s*(//|/\*|\*|$)'` lists only lines that gained or lost a trailing comment; for each, the code before the comment must equal the old line's. Then `make test`.
16. **`docs/std/README.md`.** Add the "Doc comments" rule to "Rules for every module", worded as in "The std convention" above, linking to [docs/editors.md](../docs/editors.md)'s "Navigation, hover and colours".
17a. **`docs/build.md`.** In "The editor index", the field count and the detail row, and the new eleventh-field row, as in Documentation Impact.
17. **`docs/editors.md`.** First paragraph (line 3): "shows types on hover" becomes "shows types and doc comments on hover". The Hover row (line 51): add "and its doc comment: the comment at the end of its line, else the comment directly above it, also a C header's". The completion section (line 58 on): one sentence that an item's details show its declaration's doc comment, and the `return` sentence's typedef clause from Documentation Impact. Add the gaps of "Potential Challenges" that a user meets to the paragraph after the table (line 55).
18. **`CLAUDE.md`.** (a) After the source-file license bullet (line 8), the line: "Every declaration in `lib/std`, statics and `_` fields included, has a doc comment, written as `docs/std/README.md` (Rules for every module) says; `tests/project/test_vscode.sh` checks that each has one by the rule the VS Code extension shows it with (`commentOf` in `editors/vscode/index.js`)." (b) Architecture item 7: after "A `decl` record's detail is the declared type (…)", add "as is a function's `top` record's, an impl function's with its impl as an eleventh field, and a method call's `use` record has the type the checker recorded for its callee (`Expr::sem`)". Architecture item 9: the outline reads `top` records' `container`; `return` is spaced "unless the `top` record at the start of the function block holding the cursor has a type starting `void (`" instead of the text before the name; and hover becomes "(the declaration's line, the value's type and the declaration's doc comment, `commentOf`: the comment ending its line, else the comment directly above it)", and `completion.js` gains "its `resolveCompletionItem` gives an item with a declaration its doc comment as `documentation`". (c) The editor-index gaps: the gaps of "Potential Challenges" marked *gap*. (d) A "Std doc comments" bullet under "Decisions already made", after the editor scope completion bullet, recording the three user decisions with their date and this plan's choices as plan choices (the eleventh field among them).
19. **Final check.** `make test`; `git diff main --stat`.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/index.cpp` |
| Modify | `tests/project/test_index.sh` |
| Modify | `docs/build.md` |
| Modify | `editors/vscode/index.js` |
| Modify | `editors/vscode/completion.js` |
| Modify | `tests/project/test_vscode.sh` |
| Modify | `lib/std/types/vector.cove` |
| Modify | `lib/std/vec.cove` |
| Modify | `lib/std/test.cove` |
| Modify | `lib/std/io.cove` |
| Modify | `lib/std/bench.cove` |
| Modify | `lib/std/mem.cove` |
| Modify | `lib/std/mem/arena.cove` |
| Modify | `lib/std/ops.cove` |
| Modify | `lib/std/string.cove` |
| Modify | `lib/std/error.cove` |
| Modify | `lib/std/pool.cove` |
| Modify | `docs/std/README.md` |
| Modify | `docs/editors.md` |
| Modify | `CLAUDE.md` |

---

## Expected Behaviour

**The rule (unit-testable).** Each row of the table in "The rule" holds for `commentOf`, and `declarationOf` drops a trailing comment.

**Hover and completion (unit-testable, against a real index).** The `docs` project:

```c
/* Doubles x.

   Never fails. */
int kit_twice(int x);
```

saved as `docs/source/kit.h`, and `docs/source/main.cove`:

```cove
import c "kit.h";
import std::vec;

/** A point on the plane, in pixels. */
struct Point {
    int x;    // the column, from the left
    int y;
}

enum Shade {
    DARK,     // "d": no light
    LIGHT,
}

int main() {
    vec::Vec<int> v = {};
    Point p = { 1, 2 };

    if (v.push(kit_twice(p.x)).failed()) {
        return 1;
    }

    v.free();

    return LIGHT - DARK - 1 + p.y;
}

typedef void Nothing;

Nothing reset(Point *q) {
    q.x = 0;
}
```

with `docs/cove.project` holding `[project]\nname = "docs"\n`. Its index checks cleanly on main (records for `Point`, `x`, `y`, `DARK`, `kit_twice`, `push` at the places used below were confirmed; `Nothing` and `reset` come after `main`, so they move no line the tables use).

| Hover at (0-based line, on the name) | `contents.value` |
|---|---|
| `Point` in `Point p` (line 16) | holds the code block `struct Point`, then `A point on the plane, in pixels.` |
| `x` in `p.x` (line 18) | the code block `int x;` (no comment in it), `` Type: `int` ``, then `the column, from the left`, in that order |
| `y` in `p.y` (line 24) | the code block `int y;` and the type, and no further text |
| `DARK` (line 24) | ends with `"d": no light` |
| `kit_twice` (line 18) | a `c` code block, then `Doubles x.\n\nNever fails.` |
| `push` (line 18) | holds `Appends` (std's doc of `Vec::push`) |

| Completion | Result |
|---|---|
| `p.` typed on a new line after line 16 | items `x` and `y`; `resolveCompletionItem(x).documentation.value` is `the column, from the left`; `y` resolves with no `documentation` |
| `vec::` typed there | the `Vec` item resolves to a documentation holding `growable array` |
| a bare name typed there (`ki`) | the `kit_twice` item resolves to `Doubles x.\n\nNever fails.`; the `Point` item's `detail` is `struct Point` |
| `DARK` among the same items | its `detail` is `DARK,`, without the comment |

| Function types | Result |
|---|---|
| `main`'s `top` record | detail `int (void)` (as a run prints it), no `container` |
| `reset`'s `top` record | detail `void (struct Point *)`: the typedef of `void` is resolved |
| the `use` record of `push` in `v.push(…)` | detail starts with `struct Error (` (the method's type, substituted for `Vec<int>`) |
| a hand-written line `top\tf.cove\t1\t5\t3\tmethod\tf.cove\t1\t5\tint (const struct P *)\tP` through `parseIndex` | `detail` `int (const struct P *)`, `container` `P`; a 10-field line gives `container` `''` |
| completion on a blank line typed inside `reset`'s body (after `q.x = 0;`) | the `return` item inserts bare `return` (no `insertText`) |
| the same inside `main`'s body | the `return` item inserts `return ` |

**Std coverage (unit-testable).** Every `top` record, and every `decl` record of kind `property` or `method`, in a std file of the all-std index has a non-empty `commentOf`. On main 69 lines fail it (335 records); after the std steps none do.

**Manual (VS Code).** With the packaged extension (`make vscode`, install `build/cove.vsix`), in a project that imports `std::vec`: hovering `push` in `v.push(1)` shows the signature, then std's doc; typing `v.` and expanding an item's details (Ctrl+Space again) shows the doc; hovering `printf` after `import std::libc::io;` shows glibc's comment.

---

## Verification

- `node --check editors/vscode/*.js`.
- `git diff main --numstat -- editors/vscode/` within the budget; count code lines with `git diff main -U0 -- editors/vscode/ | grep '^+' | grep -vE '^\+\+\+|^\+\s*($|//|/\*|\*)' | wc -l` (at most 40 net of removed code lines).
- `git diff main -U0 -- src/` adds at most 12 code lines net and 20 lines in all, only in `src/sema/index.cpp`; `make` builds it (clang-tidy included).
- `tests/project/test_index.sh` passes with the updated expected lines.
- Step 15's check: std's code lines are unchanged.
- `make test`, which runs `test_vscode.sh` with node (the rule, hover, completion, coverage), `tests/std` in three profiles, and the documents' code blocks.
- `make docs` builds with `--strict` (the new link from `docs/std/README.md` to `docs/editors.md`'s anchor).
- The manual check in Expected Behaviour.

---

## Documentation Impact

- `docs/std/README.md`, "Rules for every module": the "Doc comments" rule (step 16).
- `docs/editors.md`: the first paragraph, the Hover row, the completion section and the gaps (step 17).
- `CLAUDE.md`: the convention line, Architecture items 7 and 9, the editor-index gaps and the decision bullet (step 18).
- `docs/build.md`, "The editor index" (step 17a): "Each line holds ten fields" gains "and the `top` line of an impl's function an eleventh, its impl"; the detail row becomes "for a `use`, the type of what it names, also a method a call calls, as cove's messages spell it …; for a `decl`, the type it declares; for the `top` line of a function, its function type, spelled the same way; otherwise empty", and a new row "impl (eleventh field) | on the `top` line of an impl's function only, the impl, such as `Point` or `Point::Area`".
- `docs/editors.md`: "`return` comes with a space, unless the function you are in returns `void`" gains ", also through a typedef such as `typedef void Nothing;`".
- The per-module pages in `docs/std/` stay the reference; doc comments do not replace them, and they need no change.

---

## Potential Challenges

- *Gap:* the comment is looked for only on the line the index gives, the name's line, and directly above it, so a declaration whose name is not on its first line (glibc's `extern int` on a line of its own), or with an attribute line between the comment and the declaration, shows none. Std writes its declarations on one line from their start, so none of std's is affected.
- *Gap:* a comment above a group of C declarations documents only the first (glibc's `/* Maximum of signed integral types. */` shows for `INT8_MAX` only), and any `//` comment directly above a declaration counts, a note to maintainers included.
- *Gap:* the text is read as Markdown, so `<…>` or a pair of `*` outside backticks in a C header's comment may be lost or shown as emphasis, and doc tags (`@param`, gtk-doc) show as written.
- *Gap:* items of locals, `self`, `Self`, module names and keywords get no documentation in completion (a local's comment still shows on hover).
- The new details make the index longer (one type per function and method call) and may bring `member` lines for types only a function's signature names; `test_index.sh`'s expected block is copied from a run rather than written by hand.
- *Gap:* a bound method call on a `T` (`x.show()` inside a generic) keeps an empty detail, as the checker records no type for its callee; it is never a function's own `top` line, so the `return` rule does not need it.
- The 16 one-line `Show` impls in `lib/std/test.cove` are already up to 125 columns: their docs go on a line above each, not at the end.
- A rewritten doc can drift from the code it describes: each new text in the work list was written from the code, and the implementer reads the declaration before pasting it.
- `test_vscode.sh` skips its node part where node is missing (the container's `test` stage may have none): the coverage check then runs only where node is installed, as the other extension tests do.
- The all-std project imports every module under an alias, since `std::io` and `std::libc::io` (and `std::string`, `std::libc::string`) would otherwise bind the same name twice; the std files' paths in the index are the compiler's (`build/lib/cove/std/…` in the repo), so the check selects files outside the project, not files under `$repo/lib/std`.

---

## Critical Files

- [editors/vscode/index.js](../editors/vscode/index.js): `hover` (line 153), `declarationOf` (line 309), `parseIndex` (what an entry's `lines` are).
- [editors/vscode/completion.js](../editors/vscode/completion.js): `registerCompletion` (line 54), `complete` (line 64, `linesOf`), `item` (line 291).
- [editors/vscode/check.js](../editors/vscode/check.js): `readLines` (line 207).
- [src/sema/index.cpp](../src/sema/index.cpp): `declarations` (line 268), `declare` (line 330), `callee` (line 424), `described` (line 496), `record` (line 506).
- [tests/project/test_index.sh](../tests/project/test_index.sh): the expected index block (line 55 on).
- [tests/project/test_vscode.sh](../tests/project/test_vscode.sh): the stub (line 57), the scope project and `itemsAt` (lines 289 to 412), the precedent for steps 6 and 14.
- [docs/build.md](../docs/build.md), "The editor index": what `top`, `decl` and the target fields mean.
- [docs/std/README.md](../docs/std/README.md), "Rules for every module".
- Each `lib/std` file of the work list, read before its step.

---

## Non-Goals

- A compiler or index change for doc comments: the extension reads them from the source lines it already has. The only index change is the function types above.
- Types on `top` lines of variables and typedefs, and an outline that shows function types: the outline keeps today's details.
- Fixing the array spelling `int[]` that details use for `int arr[2]`.
- Export and import lines with types, so that `item()` could count arguments without the declaration's line.
- Docs for the names std passes on from C headers (`std::types::integer` and `std::types::floating`, the `std::libc` and `std::posix` topics): those modules declare nothing of their own, and their names show whatever comment their header has.[^c-passed-on]
- A module's doc on hovering its name, and documentation for locals, module names and keywords in completion.
- Parsing doc tags (`@param`, `@returns`, doxygen, gtk-doc) or signature help.
- Checking a doc comment's wording mechanically; the check covers only that one exists.
- Changing the per-module pages of `docs/std/`.
- Requiring doc comments in user projects or in `tests/std`.

---

## Addendum: extension code

`editors/vscode/index.js`, after `declarationOf` (a sketch, checked against the table's cases with node on main):

```js
/**
 * The code at the start of a line, up to a comment that may end it: string and character literals are skipped, so
 * the `//` in `"http://x"` starts no comment.
 */
const CODE = /^(?:[^"'/]|"(?:[^"\\]|\\.)*"|'(?:[^'\\]|\\.)*'|\/(?![/*]))*/;

/** A line's code and the text of the comment that ends it: `int n;  // count` gives `int n;` and `count`. */
function splitComment(text) {
    const code = text.match(CODE)[0];
    const comment = text.slice(code.length).match(/^\/\/(.*)$|^\/\*+(.*?)\*\/\s*$/);

    return comment ? [code, (comment[1] ?? comment[2]).trim()] : [text, ''];
}

/**
 * The doc comment of the declaration on line `line` (from 0), as Markdown: the comment that ends that line, else the
 * block comment or run of `//` lines that ends on the line above it, each line without its markers and indentation.
 *
 * @returns the comment's text, '' when there is none.
 */
function commentOf(lines, line) {
    const trailing = splitComment(lines[line] ?? '')[1];
    const above = (lines[line - 1] ?? '').trim();
    const marker = above.startsWith('//') ? '//' : above.endsWith('*/') ? '/*' : '';
    const continues = n => (marker === '//' ? lines[n - 1].trim().startsWith('//') : !lines[n].includes('/*'));
    let first = line - 1;

    while (!trailing && marker && first > 0 && continues(first)) {
        first--;
    }

    if (trailing || !marker || !lines[first].trim().startsWith(marker)) {
        return trailing;
    }

    return lines.slice(first, line).map(text => text.trim().replace(/^(?:\/\*+\/?|\/\/+|\*(?!\/))\s?|\s*\*+\/$/g, '')
        .trim()).join('\n').trim();
}
```

`declarationOf` becomes `return splitComment(lines[line] ?? '')[0].trim().replace(/\s*\{$/, '');`.

In `hover`:

```js
    let doc = '';

    if (target && record.kind !== 'namespace') {
        const lines = found.index.get(target.file)?.lines ?? readLines(target.file);
        text.appendCodeblock(declarationOf(lines, target.line), target.file.endsWith('.cove') ? 'cove' : 'c');
        doc = commentOf(lines, target.line);
    }

    // the Type: block as now

    if (doc) {
        text.appendMarkdown(`\n\n${doc}`);
    }
```

`editors/vscode/completion.js`:

```js
/** Each item's reader of its declaration's doc comment, which `resolve` calls when VS Code shows the item's details. */
const docs = new WeakMap();

// in registerCompletion:
const provider = { provideCompletionItems: complete, resolveCompletionItem: resolve };

// in item, right after `result` is made:
if (member.file) {
    docs.set(result, () => commentOf(linesOf(member.file), member.line));
}

/** An item with its declaration's doc comment as its documentation, when it has one. */
function resolve(item) {
    const doc = docs.get(item)?.() ?? '';

    if (doc) {
        item.documentation = new vscode.MarkdownString(doc);
    }

    return item;
}
```

---

## Addendum: std doc work list

Line numbers are those of main; they shift as comments are added, so find each declaration by name. A "trailing" entry is a `//` comment at the end of the declaration's line, aligned with its neighbours'; any other entry is a `/** … */` block directly above. Comment lines wrap at 120 columns, as std's do. A file not listed needs nothing: `error.cove` and `pool.cove` need one fix each (below), `text/ascii.cove` and `text/utf8.cove` none, and `types.cove`, `types/integer.cove`, `types/floating.cove`, `libc.cove`, `libc/*.cove` and `posix/*.cove` declare nothing.

| File | Declarations (lines) | Added | Rewritten |
|---|---|---|---|
| `types/vector.cove` | 32 | 29 | 3 group docs |
| `test.cove` | 59 | 23 | 3 notes folded in |
| `io.cove` | 37 | 0 | 28 |
| `bench.cove` | 24 | 2 | 6 |
| `mem.cove` | 15 | 4 | 0 |
| `mem/arena.cove` | 29 | 1 | 2 |
| `ops.cove` | 12 | 6 | 0 |
| `string.cove` | 35 | 1 | 3 |
| `vec.cove` | 37 | 3 | 2 |
| `error.cove` | 12 | 0 | 1 |
| `pool.cove` | 18 | 0 | 1 |

### `lib/std/types/vector.cove`

The three group docs (lines 11-15, 29-32, 44) become `//` comments with the same text, each followed by a blank line, `Vec2i`, `Vec3i` and `Vec4i` in backticks. Each typedef gets a trailing doc, by this pattern:

- Geometry: ``// 2 `float` lanes, 8 bytes``; a 3-lane one ``// 3 `float` lanes, stored as 4: 16 bytes`` (`double`: 32 bytes); `Vec2i`, `Vec3i`, `Vec4i` add ``; the lane mask of `Vec2f`'s ordering comparisons`` (of `Vec3f`, `Vec4f`).
- 16-byte: ``// 16 `uint8_t` lanes, one SSE2 or Neon register``; each signed one adds ``; the lane mask of comparisons of 16 1-byte lanes`` (of its own lane count and width).
- 32-byte: ``// 32 `uint8_t` lanes, one AVX2 register``, the signed ones with the same mask clause.

### `lib/std/vec.cove`

- The `Cap` doc (lines 20-23) becomes a `//` comment followed by a blank line, `SmallVec<T, CapN>` and `struct Cap12 { char n[12]; }` in backticks.
- `Cap4`, `Cap8`, `Cap16`, `Cap32` trailing: ``// `SmallVec` capacity: 4 elements inline, for short lists`` (8 the same; 16 and 32 "for short lists of small elements").
- `grow`: its last sentence becomes a `//` comment as the first line of its body; the doc keeps the rest, with `alloc`, `data`, `cap`, `len` and `mem::heap` in backticks.
- `Vec`'s first sentence stays "A growable array of `T` from an allocator." (step 6 asserts `growable array`), and `Vec::push`'s doc keeps starting with "Appends".

### `lib/std/test.cove`

- `PASSED` trailing: `// a passed check`.
- `Case` fields trailing: `name` ``// the test's name, `module::function`, which selects it on the command line``; `body` `// the test's function`.
- `failures`: ``/** The failed checks of the running test, which make its exit status `EXIT_FAILURE`. */``
- `expecting`: ``/** Set by `expect_abort`: from then on the test passes only if it aborts. */``
- `pass_status`: ``/** The exit status of a passing test: `PASSED_STATUS` under cove's runner (`--worker`), else `EXIT_SUCCESS`. */``
- `details`: ``/** The text a failed check prints after its place, from `equal` or `checkf`; empty when there is none. */``
- `stopped_by`: ``/** The `Error` of a failed `succeeded`, printed with its message. */``
- `Show`'s doc gains "A typedef of a built-in type, such as `size_t`, has that type's impl." (from the note above `impl Show for bool`).
- `Show::show_value`: ``/** Writes this value as text into `out`, an array of `size` bytes, null-terminated. */``
- One doc above each impl line, the three `//` notes removed: ``/** Shows a `bool` as `true` or `false`. */``; the integer types ``/** Shows a `char` as its number, with `%d`. */`` (each with its conversion: `%d`, `%u`, `%ld`, `%lu`, `%lld`, `%llu`); ``/** Shows a `float` with 9 significant digits, which read back exactly (`FLT_DECIMAL_DIG`). */``, `double` with 17 (`DBL_DECIMAL_DIG`), `long double` with 21, x87's `LDBL_DECIMAL_DIG`; ``/** Shows a pointer with `%p`. Object pointers convert to `void *` and `const void *`, the only pointer types with an impl, since a `char *` would look like a comparison of text. */`` and ``/** Shows a pointer to `const` with `%p`. */``.

### `lib/std/io.cove`

Each doc starts with what the function does and names the C call after, as below; the second sentences not shown stay as they are, with code in backticks.

| Declaration | New first sentence(s) |
|---|---|
| `open_file` | Opens the file at `path` in `mode`, as `fopen` does: the stream, or null and errno's `Error`. (The cost sentence stays.) |
| `temp_file` | Opens a new temporary file in `"w+b"`, removed when it is closed, as `tmpfile` does: the stream, or null and errno's `Error`. |
| `remove` | Removes the file at `path`, as `remove` does: errno's `Error` when it fails. |
| `rename` | Renames the file at `old_path` to `new_path`, as `rename` does: errno's `Error` when it fails. |
| `printf` | Writes `format` and the arguments after it to the standard output, as `printf` does: errno's `Error` when it fails. |
| `write` | Writes the C string `text` to the standard output with no newline, as `fputs` does: errno's `Error` when it fails. |
| `write_line` | Writes the C string `text` and a newline to the standard output, as `puts` does: errno's `Error` when it fails. |
| `File::printf` | Writes `format` and the arguments after it to this stream, as `fprintf` does: errno's `Error` when it fails. (The `gnu::format` sentence moves to a `//` comment in the body; the forwarding sentence stays.) |
| `File::write` | Writes the C string `text` to this stream with no newline, as `fputs` does: errno's `Error` when it fails. |
| `File::write_line` | Writes the C string `text` and a newline to this stream, with `fputs`: errno's `Error` when either write fails. |
| `putc` | Writes the character `c` to this stream, as `fputc` does: errno's `Error` when it fails. |
| `write_bytes` | Writes the `size` bytes at `data` to this stream, as `fwrite` does with items of 1 byte: errno's `Error` when not all of them are written. |
| `getc` | Reads the next character, as `fgetc` does: the character, or `EOF` at end of file or on a read error, with the `Error` set only for the read error. |
| `read_line` | Reads a line into `buffer`, an array of `size` characters, as `fgets` does: … (rest as now) |
| `read_bytes` | Reads up to `size` bytes into `buffer`, as `fread` does with items of 1 byte: … (rest as now) |
| `read_exact` | Reads exactly `size` bytes into `buffer`, with `fread`: … (rest as now) |
| `seek` | Moves to `offset` bytes from `origin`, as `fseek` does: errno's `Error` when it fails. |
| `tell` | The position in bytes from the start, as `ftell` gives it, or -1 and errno's `Error`. |
| `rewind` | Moves to the start and clears the end-of-file and error indicators, as `rewind` does. |
| `flush` | Writes buffered output, as `fflush` does: errno's `Error` when it fails. |
| `close` | Closes this stream, writing buffered output first, as `fclose` does: errno's `Error` when it fails. (Second sentence stays.) |
| `clear_error` | Clears the end-of-file and error indicators, as `clearerr` does, so a later end of file is not reported as an error. |

The binary-mode enumerators' trailing docs gain a meaning: `// "rb": READ in binary mode`, `// "wb": WRITE in binary mode`, and so on for `ab`, `r+b`, `w+b`, `a+b`.

### `lib/std/bench.cove`

- `VARIANTS_MAX` trailing: ``// the most variants one `Bench` measures: two, for `compare` ``.
- `_names` trailing: `// each variant's name, as printed`; `_variants` trailing: `// the variants measured: 1, or 2 for a comparison`; `_calibrating` trailing: `` // true while `next` is still choosing `_n`, before the measured samples ``.
- `now_ns`: "The wall clock in ns, or 0 if it fails."; the rest becomes a `//` comment in its body.
- `median_and_spread`: "Sorts one variant's per-iteration times, the `SAMPLES` values at `times`, in place, and returns their median, then half their interquartile range as a percentage of the median." (no `@param` or `@returns`).
- `next`: "Ends the running sample, if one is, and starts the next: the iterations the next sample runs, or 0 once the result is printed. It is never inlined, so it does not change the timed loop."
- `variant`: "The variant the running sample is for: 0, or 1 for the second of a comparison." (", inline, as the loop reads it" dropped).

### `lib/std/mem.cove` and `lib/std/mem/arena.cove`

- `AllocatorFunctions` fields, trailing: `allocate` ``// a block of `size` bytes aligned to `align`, or null``; `resize` ``// `p`, of `old_size` bytes, resized to `new_size` with `realloc`'s meaning, or null with `p` still valid``; `free` ``// gives back `p`, of `size` bytes and alignment `align`; null does nothing``. Lines that pass 120 columns put the doc above the field instead.
- `heap_functions`: ``/** The heap's functions, which `mem::heap` points to. */``
- `arena_functions`: ``/** The arena's functions, which `allocator()` points to. */``
- `ALIGNMENT` and `GUARD_SIZE`: their `//` comments become `/** … */` blocks that start with what the constant is: "The alignment of every allocation, and the step its size is rounded up to: 8 bytes, …" and "The size of the inaccessible guard after a reservation, and the unit a reservation's size is rounded up to: 1 MiB. …", the rest as now.

### `lib/std/ops.cove`

Each trait function gets a doc: ``/** Whether this value equals `other`; `==` calls it and `!=` negates it. */``, ``/** Negative, 0 or positive as this value orders before, with or after `other`; `<`, `<=`, `>` and `>=` compare its result with 0. */``, ``/** This value plus `other`; `+` calls it. */`` and the same for `sub` (minus, `-`), `mul` (times, `*`) and `div` (divided by, `/`).

### `lib/std/string.cove`, `lib/std/error.cove`, `lib/std/pool.cove`

- `Str::len` trailing: ``// the number of bytes at `data` ``.
- `String`: "An owning byte string, always null-terminated, that keeps up to `INLINE_CAPACITY` bytes inside the struct and longer ones in a block from its allocator. A zero-initialized String is the empty string and allocates from `mem::heap`." (the pointer to the reference page dropped).
- `append`: its last sentence becomes a `//` comment as the first line of its body.
- `append_growing`: "Grows the string, then appends `text`: the growth path of `append`, which calls it only when it must grow, so call `append` instead. It grows to the larger of the needed length and twice the capacity, rounded up. `OUT_OF_MEMORY`, with the string unchanged, when it cannot grow. `text` must not point into this string. It is exported only so that the inline `append` can call it (spec 7.5)."
- `error::message`: `"no error"`, `strerror`, `ERRNO`, `STD` and `error <code> in domain <domain>` in backticks.
- `Handle`: `Pool<T>` in backticks.

---

## Notes

[^no-index-change]: The compiler could print each declaration's comment in the index instead, but that changes the index format, `src/sema/index.cpp` and `docs/build.md`, costs `src/` lines, and still could not give C header comments without asking libclang for them. The extension already holds every Cove file's lines (`parseIndex` reads them) and reads a header's lines for hover's code block, so the comment is a few lines away from what it reads today.

[^any-form]: clangd, the C language server, shows any comment attached directly above a declaration, `//` or `/* */`, and glibc writes `/* … */`. Accepting only `/** */` would show no C header comment and none of a user's `//` comments. The cost is that a maintainer's `//` note directly above a declaration also shows, which the std convention avoids by placing such notes in bodies.

[^trailing-first]: A trailing comment is the more specific: it sits on the declaration's own line, while a comment above may head a group (a group comment above the first of several typedefs). Std documents fields, enumerators and typedefs with trailing comments, so a group heading directly above the first of them must not hide that one's own comment.

[^markdown]: `MarkdownString.appendText` would escape the text, but it turns every newline into a paragraph break and every space run into `&nbsp;`, which breaks a comment's wrapped lines apart. Std's docs already use backticks for code (`` `==` ``, `` `Self` ``), which only Markdown renders. A C header's comment rarely holds Markdown syntax; the cases it does are listed as a gap.

[^resolve]: Scope completion offers every C name a file sees, which for a module exposing a large header with C's visibility is tens of thousands of items (GTK 3: 30,681 export lines, measured for the editor-completion plan). Setting `documentation` on each item in `provideCompletionItems` would send every comment from the extension host to the editor with the list. `resolveCompletionItem` reads only the comment of the item the user looks at. VS Code passes the provider the same item object it returned, which is why a `WeakMap` keyed by the item finds its reader. The reader reuses `complete`'s `linesOf`, whose file cache the item's `detail` already filled.

[^coverage-check]: The check reuses `commentOf`, so it holds std to the rule the extension shows comments by; a separate checker in Python or C++ could drift from it. It costs no `src/` line and one `cove check --index` of every std module, about 0.6 s with the debug compiler. Run on main, it finds 69 declaration lines without a doc comment out of 335 records, matching the work list.

[^io-rewrite]: `std::io`'s docs follow the design rule that every wrapper is its one C call, so they open with that call's name ("fopen of the file at path in mode: …"). That reads well beside the C manual but does not say what the function does to a reader who hovers `open_file`. The rewrite leads with the action and keeps the C call's name in the same sentence, so both readers are served.

[^eleventh-field]: The impl's name and the type cannot share the detail field without a separator that neither spelling may contain, and the outline would then show both run together. Deriving the impl in the extension does not work for every impl function: member lines give a method's type but leave out static functions, and no line names a trait impl (`Point::Area`). An optional last field keeps every other line as it is, the old ten-field lines still parse, and the outline stays as documented. The extension and `cove` are installed from the same checkout (docs/editors.md), so no reader of the old format needs to keep working.

[^item-args]: `item()` falls back to the declaration's line for names that come from `export` and `import` lines, which hold no type; the file's own functions come from export lines too. Reading the `top` record instead would need the index and the file's records inside `item()`, more code than the fallback it replaces, so it stays.

[^c-passed-on]: `std::types::integer` passes on `int32_t`, `INT32_MAX` and the rest by `export import std::libc::stdint { … }`; their declarations are in glibc's and clang's headers. Std could document them only by declaring its own typedefs and constants, which would change what `std::types` is (the user's 2026-11-27 decision has it pass on the C names). Hover on such a name shows its header's comment, when the header has one directly above it.

---

## Implementation Notes

- **Size.** Measured against the start point `feature/c-name-warning`, whose `editors/vscode/` and `src/sema/index.cpp` are main's. `src/`: +7 and -5 code lines (net +2), 15 lines inserted. `editors/vscode/`: +50 and -10 code lines (net 40, the budget), but 97 lines inserted against the plan's 76: the overrun is doc comments, blank lines the conventions ask for, lines rewrapped at 120 columns (the header comment of `index.js`, the `FIELDS` comment, the comment-stripping `map`) and the `return` rule split into `starts`, `enclosing` and `returnsVoid` to stay within 120 columns.
- **Coverage check.** The index of the all-std project is over 1 MB, past `execFileSync`'s default buffer, so the check passes `maxBuffer` (64 MiB). It found the plan's 69 lines before the std steps and none after.
- **`main`'s spelling.** `int (void)`, as the plan expected; the `use` line of `geo::Area::area(&p)` has `int (const struct Point *)`, the checker having recorded the callee's type on that name.
- **`types/vector.cove`.** The pattern's mask clauses do not fit 120 columns at the end of an aligned typedef, so they read ``; `Vec2f`'s ordering mask`` and `; 1-byte comparisons' mask` (of the lane width), the group comments saying the rest.
- **`mem.cove`.** All three `AllocatorFunctions` fields pass 120 columns with a trailing doc, so each has a `/** … */` above it, as the work list allows.
- **`test.cove`.** Each one-line `Show` impl with its doc above is separated from the next by a blank line, and the docs say "an `int`", "an `unsigned …`".
- **`vec.cove`.** `grow`'s doc puts `need`, `size`, `align`, `realloc` and `Error` in backticks too.
- **Documents.** `docs/std/README.md`'s rule is a bullet, which has no anchor, so `docs/editors.md` does not link back to it. The decision bullet in `CLAUDE.md` follows the c-name-warning bullet, the previous phase's, which now follows the editor scope completion bullet; the Editor index decision's "ten tab-separated fields" notes the eleventh.
- **Audit round 1: a function typedef's `top` line.** Step 3a's literal rule, a detail for any symbol whose type is a function type, also gave `typedef int Fn(int);` a type on its `top` line, which the Non-Goals and `docs/build.md` ("otherwise empty") exclude. The invariant restored: a `top` line has a detail only when it declares a function (`SymbolKind::Function`, plain, impl or generic). `declare` now tests the symbol's kind instead of the type's; its readers are the outline (which reads `container`), the `return` rule (which reads the `top` record at a function block's start, which only a function has) and `test_index.sh`'s expected lines, none of which a typedef reaches. The `docs` project of `test_vscode.sh` gains `typedef int Twice(int);`, whose `top` detail must be empty.
- **Audit round 3 (final), fixed at the user's request.** (1) `splitComment`'s block pattern, `^\/\*+(.*?)\*\/\s*$` from the addendum, ran past an earlier `*/`, so `int f(/* x */ int a); /* doc */` gave the comment `x */ int a); /* doc` and the declaration `int f(`. The invariant restored: a comment's text never holds `*/`. The trailing pattern excludes `*/` from its text, `CODE` skips a block comment that has code after it (so the trailing comment is the one that ends the line), and `commentOf` gives `''` when a block above still holds a `*/` once its markers are stripped, as `/** a */ /** b */` does (the block closed before its line's end, so it is not one comment). Readers: `declarationOf` (hover's code block, completion's detail), hover's and `resolve`'s doc, and the coverage check, which still passes on std. `test_vscode.sh`'s `commentOf` table gains both lines and a `declarationOf` row. (2) Seven doc comments the work list kept (`bench.cove`'s `_taken`, `Allocator::allocate`, `Arena`, `String::_alloc`, `Str::slice`, both `at`s of `vec.cove`) put code in backticks, as `docs/std/README.md`'s rule asks; `allocate`'s doc moved to a block to stay within 120 columns. (3) `File::write_line`'s doc says it writes with `fputs` and `fputc`, as its code does. The plan's manual VS Code check was not run: nothing was installed into VS Code.
