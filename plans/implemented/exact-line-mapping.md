# Exact Line Mapping in the Editor — Implementation Plan

## Overview

The VS Code extension answers from the index of the last check. `lineMapping` ([editors/vscode/index.js:824](editors/vscode/index.js#L824)) relates the lines that check read to the document's lines now. Today it relates only the lines before the first changed line and after the last one, so every line between two edits loses its records. `locationOf` ([index.js:236](editors/vscode/index.js#L236)) then falls back to the old line number, which is a wrong line.

This plan gives `lineMapping` a real line diff, with the interface unchanged, so all its callers gain. It also makes `locationOf` give the place of the edit where a line cannot be related. The change is in `editors/vscode/index.js`, with tests in [tests/project/test_vscode.sh](tests/project/test_vscode.sh) and three short document changes.

**Size budget (hard).** `editors/vscode/`: at most 40 lines of code net, and at most 70 lines net with comments and blank lines. `src/` and `lib/`: 0. The prototype needed 36 and 66.

The branch starts from `feature/c-type-examples` (`b9e60696`), not `main`. All line numbers are of that commit.

---

## Architecture Decisions

### The diff belongs inside `lineMapping`

Every reader of the mapping goes through `lineMapping`: `entryOf`, `locationOf` and `currentPlaces` in `index.js`, and `linkExamples` in `examples.js`. Changing its inside therefore needs no change at any caller. It keeps returning `toCurrent` and `toSaved`, with -1 for a line that has no counterpart.

The rule that changes is "the related lines are one block at the start and one at the end". No caller relies on it. They rely on a weaker rule, which stays true: related lines have equal text and come in the same order in both texts.[^callers]

### Three steps relate the lines

For a range of saved lines and a range of current lines, at first the two whole texts:

1. Relate the equal lines at the start of both ranges, then those at the end, as today.
2. In what is left, find each line that is **written once in the saved part and once in the current part**. Of those pairs, keep the most whose line numbers rise in both texts. This drops lines that moved past others.
3. The pairs divide what is left into smaller ranges. Treat each range in the same way, up to 3 times deep.

This method is known as patience diff. A repeated line, such as `}` or an empty line, is never used as evidence by itself. It is related only when it is next to a related line, or is the only one of its kind in a small range.

| Saved lines | Lines now | Line now of each saved line | Why |
|---|---|---|---|
| `a b c d e` | `a B c D e` | `0 - 2 - 4` | `c` lies between two edits; today it is lost |
| `a b c d e` | `x a b y y c d` | `1 2 5 6 -` | insertions above and between, `e` deleted |
| `f } g } h }` | `F } g } H }` | `- 1 2 3 - 5` | each `}` follows a related neighbour |
| `a } b } c` | `A } B } C` | `- - - - -` | no `}` here can be told from the other |
| `a b c d` | `c d a b` | `- - 0 1` | of two parts that changed places, one is kept |

### What can go wrong with equal lines

A line can still be related to an equal line that is, to the author, another one. An example is a function that was deleted while a copy of its body was pasted next to it. This is acceptable for three reasons:

- The two lines have the same text and lie between the same related neighbours, so nothing in the two texts tells them apart.
- Navigation, hover and completion first wait for a check of the current text. They use the mapping for the document only when that check left something out and an earlier index is kept, which the status bar and the hover say. Semantic colours, the outline and the faded lines do not wait, and the next check replaces them.
- Refactorings check their proposed text with cove before they apply it.

In random edits it happened for about 1 line in 6,000 (3 edits in files of 50 to 200 lines) and 1 in 90,000 (20 edits in files of 1,500 to 4,200 lines), counting lines that hold a word.[^random]

### A place that cannot be related gives the place of the edit

`locationOf` no longer returns the old line number. For a line without a counterpart, it goes up to the nearest saved line that has one and returns the line below that line's place now. This is where the edited lines start. With no such line above, it returns line 0.

The column stays when the text before it on that line is unchanged, and is 0 otherwise. The range is empty, since the name may be gone.

| Edit to `int add(int a) {`, saved on line 2 and now on line 4 | Result for the name at column 4 |
|---|---|
| none | line 4, columns 4 to 7 |
| `int add(int a, int b) {` | line 4, column 4 |
| `static int add(int a) {` | line 4, column 0 |

### Content-change events are not used

VS Code's change events could carry the mapping forward without a diff. A diff is simpler and covers more.[^events]

### Precedent

`lineMapping` itself is the precedent for the interface. The extension has no line diff to follow: [format.js](editors/vscode/format.js) only trims what two texts have in common at the start and the end. VS Code's API offers extensions no function that computes a diff. A new helper, `writtenOnce`, is therefore needed.

---

## Internal Structure

```js
/** How many times lineMapping divides a range of lines … */
const MAX_RANGE_DEPTH = 3;

function lineMapping(saved, current)    // returns { toCurrent, toSaved }, as before
function writtenOnce(saved, current)    // returns [[savedLine, currentLine], …], rising in both
```

The core of `lineMapping`, with `now` and `then` two `Int32Array`s filled with -1:

```js
const relate = (from, to, end, toEnd, depth) => {
    // … relate the equal lines from the start, moving `from` and `to`; then from the end, moving `end` and `toEnd`

    const pairs = depth < MAX_RANGE_DEPTH ? writtenOnce(saved.slice(from, end), current.slice(to, toEnd)) : [];

    // Each range starts with its pair, whose equal lines the first loop relates.
    for (const [n, [line, at]] of pairs.length ? [[0, 0], ...pairs].entries() : []) {
        const [next, nextAt] = pairs[n] ?? [end - from, toEnd - to];
        relate(from + line, to + at, from + next, to + nextAt, depth + 1);
    }
};
```

- A pair is the first line of its range, so the first loop relates it. No other code records a pair.
- The `[0, 0]` entry covers the range before the first pair. Its end loop relates the lines directly above that pair.
- `toCurrent` and `toSaved` end in `?? -1`, so a line outside the text, -1 included, gives -1.

`writtenOnce` builds one Map per text from a line to its number, or to -1 for a line written twice. It then goes through the saved lines in order and keeps the longest rising run of current line numbers (longest increasing subsequence). It finds each pair's place by binary search, not by a linear scan, so its worst case is `n log n`.

The body of `locationOf`:

```js
const saved = index.get(file)?.lines;
const current = saved ? currentLines(file) : [];
const { toCurrent } = saved ? lineMapping(saved, current) : { toCurrent: same => same };
let kept = line;

while (toCurrent(kept) < 0 && kept >= 0) {
    kept--;
}

const now = toCurrent(kept) + (kept < line ? 1 : 0); // the file's first line when none before it is kept
const same = kept === line || current[now]?.startsWith(saved[line]?.slice(0, start));
const range = new vscode.Range(now, same ? start : 0, now, kept === line ? end : same ? start : 0);
```

---

## Ordered Implementation Steps

1. **Write the failing tests** in `tests/project/test_vscode.sh`, after the two assertions on `moved` ([line 845](tests/project/test_vscode.sh#L845)), which stay:
    - the table of _Expected Behaviour_ 1, as a loop over `[before, now, lines]`;
    - the random check of _Expected Behaviour_ 2, with a fixed seed so that every run draws the same texts;
    - the definition cases of _Expected Behaviour_ 3, through `registerIndex`, `update` with an index from `indexFrom`, then `update(target, '')`, which keeps that index, and `definer.provideDefinition`. Reset `vscode.workspace.textDocuments` to `[]` and remove the file afterwards.

    Check: `make test ONLY='project/test_vscode'` fails on the first row, `a b c d e`, with `0 - - - 4`. Comment that loop out for one run to see the definition cases fail with the old line number, then put it back.
2. **`editors/vscode/index.js`:** add `MAX_RANGE_DEPTH` beside the other constants, with a comment that says what it is and why 3. Replace the body and the doc comment of `lineMapping`, and add `writtenOnce` below it. Check: the table and the random check pass.
3. **`editors/vscode/index.js`:** replace the body and the doc comment of `locationOf`. The doc comment states the rule for an edited line. Check: the definition cases pass, and so does the existing `assert.deepStrictEqual(implementations('main', 4, 14), ['geo 15:9'])`, unchanged.
4. **Two expectations in `tests/project/test_vscode.sh` change,** because examples between two edits now keep their links. Both are about hover's example links, whose contract is "the examples whose place now can be told have their links":
    - [line 5816](tests/project/test_vscode.sh#L5816), with one word changed in two places, `{ LEFT: [], RIGHT: [], TOP: [[1, 3]] }` becomes `{ LEFT: [[0, 0], [1, 2]], RIGHT: [[0, 1], [1, 2]], TOP: [[0, 2], [1, 3]] }`, the same as for the unedited text in the row two above;
    - [line 5891](tests/project/test_vscode.sh#L5891), with two examples that changed places, the count `0` after `` `${second} *\n${first}` `` becomes `1`: one of the two can be told.

    Check: `make test ONLY='project/test_vscode'` passes. No other expectation changes.
5. **Documents,** as _Documentation Impact_ lists. Check: `make docs` passes.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `editors/vscode/index.js` |
| Modify | `tests/project/test_vscode.sh` |
| Modify | `docs/editors/checking-and-navigation.md` |
| Modify | `architecture/9-editor-support.md` |
| Modify | `.agents/ssot/editor-index.md` |

---

## Expected Behaviour

**The bug.** `add` is declared on line 4. Lines are inserted in a function above it, `add` gets a third parameter, and a function below it has a body that does not parse, so the editor keeps the earlier index. Lines are counted from 0.

| Asked | Today | After |
|---|---|---|
| Go to definition on a call of `add` | line 4, now `    return z;` in another function | line 7, `int add(int a, int b, int c) {` |
| The call hierarchy's item for `add` | line 4, columns 4 to 7 | line 7, column 4 |
| Without the edit to `add`: definition on a use of `a` inside it | nothing | line 7, on `a` |

All three were reproduced with the real compiler and the extension's own providers.

All cases below are unit-testable in `test_vscode.sh`.

1. **`lineMapping`**, texts written as words, one per line: the five rows of the table in _Three steps relate the lines_, and:

    | Saved | Now | Result |
    |---|---|---|
    | `a x b c y d` | `a X c b Y d` | `0 - - 2 - 5` |
    | `a b` | (empty) | `- -` |
    | (empty) | `a b` | (nothing) |

2. **For any two texts,** 20,000 random pairs of up to 11 lines drawn from 9 different ones: each related line equals its counterpart, `toSaved(toCurrent(n))` is `n`, the related lines rise in both texts, and `toCurrent` and `toSaved` relate the same number of lines.
3. **Definition while an index is kept.** The file is `int first() {`, `}`, `int add(int a) {`, `    return a;`, `}`, `int last() {`, `    return add(1);`, `}`. Two lines are inserted in `first` and one, `    int = ;`, in `last`:

    | Asked | Range `[line, column, line, column]` |
    |---|---|
    | `add` in `last`, the declaration unchanged | `[4, 4, 4, 4]` |
    | `a` in `return a;` | `[4, 12, 4, 12]` |
    | `add`, now `int add(int b, int a) {` | `[4, 4, 4, 4]` |
    | `add`, now `static int add(int a) {` | `[4, 0, 4, 0]` |

4. **Must keep working:** a single edit, an insertion and a deletion give the same mapping as today; an unused import's removal is offered only while its lines keep one shift (`movedSpan`); a skipped `#if` run with a changed or inserted line inside it is not faded.

---

## Verification

- `make test ONLY='project/test_vscode docs/*'` while working, and `make test` once before the branch is done. Nothing under `src/` changes, so `make test-checked` is not needed.
- **Budget:** `git diff --numstat b9e60696 -- editors` (added minus removed at most 70), and `git diff --stat b9e60696 -- src lib` prints nothing. For the lines of code, compare the output of this command at `b9e60696` and now; the difference is at most 40:

    ```sh
    python3 -c 'import re,sys; t=re.sub(r"/\*\*.*?\*/","",sys.stdin.read(),flags=re.S); print(sum(1 for l in t.split("\n") if l.strip() and not l.strip().startswith("//")))' <editors/vscode/index.js
    ```
- **Speed:** time `lineMapping` with node on `lib/std/posix/unistd.cove` (5,788 lines), median of 30 runs. The prototype's times, in milliseconds:

    | Texts | Today | Prototype |
    |---|---|---|
    | the same, or one line edited | 0.01 | 0.14 |
    | first and last lines edited | 0.00 | 1.3 (the first run 6) |
    | every third line edited | 0.00 | 1.3 |
    | all lines different | 0.00 | 0.5 |
    | all lines in reverse order | 0.00 | 1.2 |
    | 6,000 lines made to divide as often as possible | 0.0 | 2.6 (428 without the depth limit) |

    A keystroke computes the mapping once per feature that refreshes, about five times. A result above 5 ms for any row is a mistake in `writtenOnce`.
- **By hand in VS Code** (`make vscode`, install `build/cove.vsix`): in a file with three functions, add a line in the first and break the last one's body. The names in the middle function keep their colours while you type, and F12 on a call of it goes to its declaration.

---

## Documentation Impact

- `docs/editors/checking-and-navigation.md`, the paragraph that begins "A check goes on past the syntax errors" ([line 147](docs/editors/checking-and-navigation.md#L147)): add one sentence after the one that ends "`does not parse.`": while an earlier index is kept, go to definition on a name whose declaration you have edited since goes to where the edited lines start. Line 143's sentence that only the names on lines you changed are uncoloured becomes true and stays.
- `architecture/9-editor-support.md`, [line 30](architecture/9-editor-support.md#L30): `lineMapping` relates the texts by their equal first and last lines and, between them, by the lines written once in both (`writtenOnce`). In line 28, where `locationOf` is named, add that it gives the place where the edited lines start for a line edited since.
- `.agents/ssot/editor-index.md`: a section "Plan choices of exact-line-mapping", not the user's and open to change, before "The format of the index". It gives the method and its depth limit, why no change events, and `locationOf`'s rule. In the known gaps, add the C header gap of _Non-Goals_.

---

## Potential Challenges

- **Fast in the common case, slow in a rare one.** Without the depth limit, two texts can be built that take 0.4 s. Keep `MAX_RANGE_DEPTH`.
- **Stale test directory.** `test_vscode.sh` creates directories where it runs. Run it through `make test ONLY=…`, or in an empty directory each time.

---

## Critical Files

- [editors/vscode/index.js](editors/vscode/index.js): `entryOf`, `locationOf`, `currentPlaces`, `lineMapping`.
- [editors/vscode/imports.js](editors/vscode/imports.js) (`movedSpan`), [skipped.js](editors/vscode/skipped.js) (`skippedIn`), [examples.js](editors/vscode/examples.js) (`linkExamples`) and [completion.js](editors/vscode/completion.js) (`scopeNames`): the callers that compare several mapped lines.
- [tests/project/test_vscode.sh](tests/project/test_vscode.sh): the stub of VS Code, `indexFrom` and the `keptStore` cases, which the new tests follow.

---

## Non-Goals

- **C headers edited since the check.** The index holds the lines of Cove files only, so a place in a C header keeps its old line number, and the hover reads the header's text at that number. After a declaration is inserted above it, both show the wrong declaration until the next complete check. A diff cannot help, since the header's earlier text is not kept. The gap is recorded in `.agents/ssot/editor-index.md`.
- **Following a moved function.** Of two parts that changed places, one has no counterpart until the next check.
- **Records on an edited line.** Go to definition from a line that was itself edited still answers nothing while an earlier index is kept, since that index does not know the line.
- **Caching the mapping per document.** The times above do not need it.

---

## Notes

[^callers]: What each caller does with -1, checked at `b9e60696`:
    `recordAt` and `wordAt` find no record. `outline`, `semanticTokens` and `scopeNames` leave the item out.
    `currentPlaces` returns null; references, highlights, workspace symbols and the call hierarchy then leave the place out, a target on such a line is compared by its old place within its own index only, and rename and change signature refuse.
    `membersAt` and `staticNames` find nothing, and `isSkipped` says no.
    `importItems` still offers the module of an edited import.
    `movedSpan`, `skippedIn` and `linkExamples` compare every line of a run, so a run with an edit inside is dropped.
    Only `locationOf` turned -1 into a line number. It serves definition, type definition, the implementation fallback, call hierarchy items and the hover's "The whole comment" link.

[^random]: The prototype ran 6,000 rounds on 50 small Cove files and 300 rounds per edit count on `fs`, `math`, `list` and `net` of std.
    The edits were changed lines, insertions, deletions, single repeated lines, pasted copies and moved blocks, and each line's true place was tracked.
    With 20 edits in std's files, today's mapping lost 91% of the lines that were still in their order and the prototype 0.01%.
    With 3 edits in the small files, today's lost 52% and the prototype 0.2%.
    A single level, without step 3, lost ten times as many lines at 20 edits, and it left the braces and empty lines around an edited declaration unrelated, so that `locationOf` landed in the function above. More than 3 levels changed no result.

[^events]: The events exist only for open documents, so a file that changes on disk outside the editor (a `git checkout`, another editor) needs a diff anyway, and there would be two mechanisms.
    The mapping would also be state: a log of changes per document, tied to the version each check was sent, for each index that holds the file.
    Undo is worse with events: a line that was replaced and then restored counts as edited, while a diff sees that it equals the saved one.
    The gain would be the author's own choice between equal lines, which matters only in the rare case described under _What can go wrong with equal lines_.

---

## Implementation Notes

- **Line ends (deviation).** The plan compared lines as they are. `lineMapping` now leaves out a `\r` that ends a line. VS Code gives an opened document one line end, also where its file mixes `\n` and `\r\n`, while the index read the file from disk. A run of lines with the other line end then has no counterpart although nobody edited it. The old fallback gave the right line number there. The new rule of `locationOf` would have given the start of the run, so definition would have become wrong. A row of the table test covers it, and it failed before the change.
- **`MAX_RANGE_DEPTH`'s comment** gives other figures than the plan's note. With 20 random edits in files of std, more levels changed the mapping of 1 text in 400, and a single level changed that of about a third.
- **The column of an edited place (deviation).** The plan kept the column while the text before the name is the same. `int ` is before most names, so definition could land on a neighbour's name. `locationOf` now keeps the column only while the line has the same text up to the end of the name. The plan's four cases give the same results.
- **`editors/vscode/navigation.js` (not in the plan).** The call hierarchy grouped its items by the place they show. With the new rule all targets in one run of edited lines share that place, so two callees became one item (audit, round 1). `grouped` now goes by the item's target. The rule: an item is one per target and how it is used. Its three calls, for incoming and outgoing calls, all pass `currentPlaces`' function, and items for a whole file go by the file.
- **When two edited targets are one function (root fix).** A target on a line edited since the check has no place now. The audit found three stand-ins for it wrong, one a round: the place shown (merges two callees), the old line number (merges two callers that two indexes read on one line), and the old line number within its index (splits a caller that two indexes hold). Both indexes hold the text they read, so `lineMapping` between those texts answers it: the target goes by its place in the first index whose text has its line. Where that line differs in the two texts as well, or one index has read the edited line and the other not, they stay two items, each with its own calls. The known gaps name this. An item of an open call hierarchy can hold an index that a later check replaced, so the target's own place ends the list (audit, round 4: without it, the callers of such an item gave an error).
- **More definition cases** in the tests: with no line above left, the place is the file's first line, and where the line there declares another name, the column is 0.
- **Size:** `editors/vscode/` grows by 44 lines of code and 76 lines in all, over the budget of 40 and 70. `index.js` alone, which the plan is about, grows by 39 and 69. The rest is `grouped`.
