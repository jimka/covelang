---
depends-on: [doc-and-import-rewrites]
---

# Parameter Documentation on Hover — Implementation Plan

## Overview

In the VS Code extension, hovering a function's parameter also shows what the function's doc comment says about it: its item under `Parameters:`. For `apply(.factor = 4)`, hovering `factor` shows:

```text
int apply(int factor)
Type: `int`
`factor`: how much to scale by
```

The compiler already prints an `item` line that links each parameter to its function, but only for the functions of the program's own source root. It now prints them for the declarations of every module, std included. The extension reads the link in `parseIndex` and uses it in `docTextOf` ([editors/vscode/index.js:836](../editors/vscode/index.js#L836)), so hover and completion's item details both get the text.

**Start branch:** `feature/doc-and-import-rewrites` (b0154b18). Line numbers are of that commit and differ from `main`. Find each place by its symbol name.

**Size budget (hard), added lines**, a changed line counting as one, by the commands in Verification:

| | Code | With comments and blank lines |
|---|---|---|
| `src/` | **4** | **10** |
| `editors/vscode/` | **45** | **85** |

A working prototype has 2 code lines in `src/` and 35 in `editors/vscode/`. If a count passes its limit, stop and report.

---

## Architecture Decisions

The user decided (2026-12-24) that hovering a function parameter shows the information about it from the function's documentation. Everything below is a choice of this plan.

### The compiler says which function a parameter belongs to

An `item` line holds the place of the function's name, the parameter's number in the list, and the place of the parameter's name. `Indexer::lists` ([src/sema/index.cpp:1936](../src/sema/index.cpp#L1936)) writes these lines for declarations only where `_module->in_source_root`. That condition goes, for declarations. Lines for calls keep it.[^why-src]

The number counts unnamed parameters and leaves out `self`. The parameters of a function-pointer parameter, such as `a` in `int (*f)(int a)`, have no `item` line, so they are never taken for the function's own.

This follows the rule of plan `editor-index-facts`: the compiler writes each fact an editor needs once, and the extension derives nothing from the text's structure.

### A named variadic parameter has its place too

For `...args`, the `item` line now gives the place of `args` instead of `0` and `0`. A plain `...` keeps `0` and `0`.

### One text for hover and completion

`docTextOf` composes a parameter's text as it does a function's, in the same order: the function's own words, then its trait function's after a line that names it.

| Hovered parameter | Text added |
|---|---|
| its function's doc comment has its item | the item |
| a trait impl's function has no item for it, the trait's function has | ``From `Area::scaled`:`` and the trait's item |
| both have one | both, the impl's first |
| neither has one | nothing; the hover is as today |

The trait's parameter is the one with the same number, since its name may differ:

```cove
trait Area {
    /**
     * Scaled area.
     *
     * Parameters:
     * - `factor`: the factor
     * - `extra`: the extra
     */
    int scaled(int factor, int, int extra);
}

impl Area for P {
    int scaled(int by, int extra, int factor) { … }
}
```

| Parameter of the impl | Text |
|---|---|
| `by`, number 0 | ``From `Area::scaled`:`` then `` `factor`: the factor `` |
| `extra`, number 1 | nothing: the trait's parameter 1 has no name |
| `factor`, number 2 | ``From `Area::scaled`:`` then `` `extra`: the extra `` |

A named argument at a call needs no code of its own. Its `use` record already targets the parameter, for a trait's function the trait's own (spec 7.16).

### The item is shown as written

The text is the item without its `- `, label included. The label says which parameter a trait's item is about, and keeps an item shared by two parameters readable.

`docItem` finds the item by the layout of `docs/conventions.md` (Doc comments): the paragraph that starts with the label line and a list item directly below it. A comment laid out otherwise has no item, and the hover is as today. This plan adds no looser reading.

| Item | Found for |
|---|---|
| `` - `a`: the base `` | `a` |
| `` - `low`, `high`: the bounds `` | `low` and `high` |
| `` - `...args`: the values `` | `args` |
| `` - `b`: a multiple of `a`: 2 or 4 `` | `b` only |

---

## Public API

`editors/vscode/index.js`, internal to the file:

```js
// parseIndex: a new property of its result, from a parameter's name's placeKey
parameters: Map<string, { list, number }>   // list: its function's name's place, a target; number: from 0

function docItem(text, label, name)                    // the item of `name` under `label` in a doc text, or ''
function parameterDoc(index, place, number, linesOf)   // that of parameter `number` of the function at `place`, or ''
function declaredName(index, place, linesOf)           // the name declared at `place`, or ''
```

`docItem` takes any text `docOf` returns. A doc statement's comment on a C function (`cdocOf`) and a label other than `Parameters:` fit it unchanged. Do not export the functions until another file uses them.

---

## Internal Structure

The new middle of `docTextOf`; `cdoc` and `own` stay as they are:

```js
    const parameter = index.parameters.get(placeKey(place));
    const of = parameter?.list ?? place;
    const trait = index.implements.find(([impl]) => placeKey(impl) === placeKey(of))?.[1];
    const textAt = at => (parameter ? parameterDoc(index, at, parameter.number, linesOf)
        : docOf(linesOf(at.file), index.docs.get(placeKey(at))));
    const item = parameter ? textAt(of) : '';
    const inherited = trait ? textAt(trait) : '';
    const from = inherited && `From \`${declaredAt(index, trait)?.container}::` +
        `${declaredName(index, trait, linesOf)}\`:\n\n${inherited}`;

    return [own, item, from, memberList(index, place, linesOf), typedefLists(index, place, linesOf, file)]
        .filter(Boolean).join('\n\n');
```

The helpers:

```js
function parameterDoc(index, place, number, linesOf) {
    const at = index.lists.get(placeKey(place))?.items[number]?.name;
    const text = docOf(linesOf(place.file), index.docs.get(placeKey(place)));

    return at ? docItem(text, 'Parameters:', declaredName(index, at, linesOf)) : '';
}

function docItem(text, label, name) {
    const section = text.split(/\n\s*\n/).find(part => part.startsWith(`${label}\n- `)) ?? '';
    const labels = item => /^`[^`]+`(?:, `[^`]+`)*(?=:)/.exec(item)?.[0].split(', ') ?? [];

    return section.split('\n- ').slice(1)
        .find(item => labels(item).some(each => each === `\`${name}\`` || each === `\`...${name}\``)) ?? '';
}
```

---

## Ordered Implementation Steps

1. **`src/sema/index.cpp`: the lines.** In `Indexer::lists`, in the loop over `Decl`s, remove `_module->in_source_root &&` from the condition ([line 1954](../src/sema/index.cpp#L1954)). In the line for a variadic list ([line 1965](../src/sema/index.cpp#L1965)), write `fields_of(type->va_param.name.loc)` in place of `fields_of(Loc{})`; it gives `0` and `0` for a plain `...`. Leave the loop over calls and `called_name` alone. Correct the function's comment: calls of the source root's functions, declarations of every module. Run `make PROFILE=release`.
2. **`tests/project/test_index.sh`: the lines.** Add the cases marked T1 in Expected Behaviour, beside `facts_lines` ([line 1390](../tests/project/test_index.sh#L1390)). Run `make test ONLY='project/test_index project/test_query'`.
3. **`editors/vscode/index.js`: `parseIndex`.** Add the map `parameters`, and return it with the others. In the `item` handler ([line 629](../editors/vscode/index.js#L629)), make `name` with `placeOf`, which adds the file to the place, and where there is a name, set `parameters` from its `placeKey` to `{ list, number }`. Describe the property in `parseIndex`'s comment.
4. **`editors/vscode/index.js`: the text.** Add `declaredName`, `parameterDoc` and `docItem` after `docTextOf`, each with a doc comment, and change `docTextOf` as shown above. Extend its comment by the parameter's case. `hoverAt` does not change.
5. **`tests/project/test_vscode.sh`: the grid.** Add T2 and T3 of Expected Behaviour after the `tally` block, before the comment that starts "A typedef of a file's top level shows" ([line 1845](../tests/project/test_vscode.sh#L1845)). Follow that block: a project written by the test, a real `cove check --index`, `hoverer.provideHover`, and completion through a check with `--unsaved`. Run `make test ONLY=project/test_vscode`.
6. **Documentation,** as Documentation Impact lists it.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/index.cpp` |
| Modify | `editors/vscode/index.js` |
| Modify | `tests/project/test_index.sh`, `tests/project/test_vscode.sh` |
| Modify | `docs/build/editor-index.md`, `docs/editors/checking-and-navigation.md`, `docs/editors/imports-and-completion.md`, `docs/editors/limits.md`, `docs/conventions.md`, `ARCHITECTURE.md` |
| Modify | `.agents/ssot/editor-index.md`, `.agents/ssot/README.md` |

---

## Expected Behaviour

All cases are automated.

**T1, `test_index.sh`,** in a project that imports `std::io`:

- `printf` of `std/io.cove` has a `list` line, an `item` line whose name place is `format`'s, and one whose name place is that of `args`.
- Every `item` line of a file outside the project has an empty effect: std's calls still have no lines.
- A function of the project with a plain `...` keeps an `item` line ending in `0` and `0` for it.

**T2, `test_vscode.sh`: the hover.** One table, a row per place and the end of its hover's text. An empty cell cannot be written, or another row covers it.

| Function | In the signature | In the body | Named argument at a call |
|---|---|---|---|
| a project's function | the item | the item | the item |
| the same, an item on two lines with `**bold**` | both lines, Markdown kept | the same | the same |
| the same, its `...args` | the item `` `...args`: … `` | the same | |
| a generic function | the item | the item | the item |
| a trait's function | the item | | the item, called on an impl's type |
| a trait impl's function without a doc comment, names and an unnamed parameter as in the example above | the trait's item by number, or nothing | the same | |
| a trait impl's function whose comment lists only `extra` | `extra`: both items, its own first; `factor`: the trait's | the same | |
| a function of std, `clamp` of `std::math` on a `Vec4f` | | | the items of `low` and `high` |
| a function without a doc comment | as today | as today | as today |

Further rows of the same table:

- In `int apply(int a, int (*f)(int a, int b))`, whose comment lists `a`: the second `a` and `b` show nothing more than today.
- An item with two labels, `` `v`, `w` ``, shows for both.
- An `Example:` fence that holds the line ``- `a`: not this`` does not change `a`'s text.
- `Parameters:` with a blank line below it gives nothing.
- Hovering a plain argument `x` in `f(x)` describes `x`, as today.
- `self` shows what it shows today.

**T3, `test_vscode.sh`: completion.** With `ar` typed in the body of a function with parameters `a`, `f` and `...args`, the item details of `a`, `f` and `args` are their items.

---

## Verification

```sh
make PROFILE=release
make test ONLY='project/test_index project/test_vscode project/test_query project/test_check project/test_api_docs'
make docs
# added lines: all, then code; the same two for editors/vscode
base=$(git merge-base HEAD feature/doc-and-import-rewrites)
added=$(mktemp)
git diff -U0 "$base" -- src | grep '^+' | grep -v '^+++' | tee "$added" | wc -l
grep -vcE '^\+\s*($|//|/\*|\*)' "$added"
```

**All of std.** In a throwaway script, read the index of `tests/std` (`cove check --tests --index`) with `parseIndex` and call `docTextOf` for each `parameter` record of a file under `lib/std` whose role is `decl`. Only the parameters of function-pointer fields and typedefs may have no text, in `mem.cove` and `string.cove`.[^sweep]

**Cost.** The index of `tests/std` grows by about 2,660 lines, 325 KB of 33.7 MB, and the check's time does not measurably change.

**Manual,** in VS Code after `make vscode`: hover a parameter in a signature, and a named argument of a std function.

Before calling the branch done, run the full `make test` and `make test-checked` as `CLAUDE.md` says.

---

## Documentation Impact

| File | Change |
|---|---|
| `docs/build/editor-index.md` | the paragraph on `list` and `item` lines: declarations of every module, calls of the source root's functions only; a named variadic parameter's name place |
| `docs/editors/checking-and-navigation.md` | the _Hover_ row, for a parameter its item; the paragraph on doc comments: where the item is read from, that a trait impl's function takes its trait's by position, and that a comment not in the layout gives none |
| `docs/editors/imports-and-completion.md` | the paragraph on an item's details: a parameter's item |
| `docs/editors/limits.md` | the parameters of a function-pointer typedef or field show no item |
| `docs/conventions.md` | under `Parameters:`, one sentence: hover shows an item alone, so each reads without the others |
| `ARCHITECTURE.md` | item 7, the sentence on `list` lines; item 9, `docTextOf`, `parameters` and `docItem` |
| `.agents/ssot/editor-index.md` | the user's decision of 2026-12-24 under Decisions; a section _Plan choices of parameter-hover-docs_; in _Plan choices of editor-index-facts_, a note that this plan supersedes "the source root's declarations of function type"; the limit under Known gaps |
| `.agents/ssot/README.md` | the Editor index line |

`lib/` does not change, so `make api-docs` is not needed.

---

## Potential Challenges

- **`plans/doc-example-links.md` changes the same functions.** This plan goes first, as it is the smaller one. That plan then starts from this branch, and its step 9 moves the comment ranges out of the `docTextOf` written here. The two do not conflict in what they show: a parameter's text is one item and never holds an example.
- **Change Signature reads the same lines** (`listOf`, [editors/vscode/signature.js:388](../editors/vscode/signature.js#L388)). It refuses functions outside the project before it reads a list, and it tells variable arguments by their `...`, so it needs no change. Its tests in `test_vscode.sh` must pass unchanged.
- **`memberList` has a local `nameAt`.** It reads a name by pattern at places that may have no record. Leave it.

---

## Critical Files

- [src/sema/index.cpp](../src/sema/index.cpp): `Indexer::lists`, `Indexer::list`
- [editors/vscode/index.js](../editors/vscode/index.js): `parseIndex`, `docOf`, `docTextOf`, `hoverAt`
- [editors/vscode/completion.js](../editors/vscode/completion.js): `itemsFrom`, the other caller of `docTextOf`
- [tests/project/test_vscode.sh](../tests/project/test_vscode.sh): the `tally` block, the precedent for a test of doc comments
- [docs/conventions.md](../docs/conventions.md): Doc comments, the layout `docItem` reads
- `WRITING.md`, `tests/CLAUDE.md`, `editors/CLAUDE.md`

---

## Non-Goals

- Parameter hints while typing a call, and documentation of type parameters. Each gets its own plan.
- The parameters of a function-pointer typedef or field. They are not a function's, and they have no `item` line. Their hover stays as today.
- Text for the items completion offers after `.` at an argument's start. The `argument` lines they come from do not give the parameter's place.
- A C function's parameters. No name in a Cove file refers to one.
- A link or note at a plain argument about the parameter it is passed to.

---

## Notes

[^why-src]: The extension could find the function without a change to the compiler, from the `block` lines: the
    innermost block that holds the parameter is its function's, or a `prototype` block after its function's name.
    That needs a rule for definitions, one for prototypes and one for unnamed function-pointer parameters. It also
    cannot give a parameter's number, because an unnamed parameter has no record. Matching a trait's parameter by
    counting the named ones would then show the wrong item, and matching by name would too, where an impl swaps two
    names. The `item` lines already hold the exact answer, and a later plan for parameter hints needs them for std's
    functions as well.

[^sweep]: Run on 2026-12-24 with the prototype on the start branch. The parameters of every function of std that the
    index of `tests/std` holds had a text. The 15 without one belong to function pointers: 12 in `mem.cove`, from line
    92, and 3 in `string.cove`, at line 1534. The existing tests `test_index`, `test_vscode`, `test_query`,
    `test_check` and `test_api_docs` passed unchanged.

## Implementation Notes

- **`docItem` reads lines, not `docOf`'s text (audit round 1).** The plan's `docItem(text, label, name)` split the text
  that `docOf` returns, whose lines have lost their indentation and fences. It showed a nested item as a parameter's,
  ran an item into a `Returns:` line without a blank line above it, cut an item at a blank line inside it, and read a
  fence's sample section. The first parameter is now `comment`, the result of the new `commentLines(lines, doc)`:
  `{ text, code }` per line, `text` with its indentation, `code` for a line inside a fence. `docOf` joins the same lines.
  Invariant: where a section and its items end is decided by the comment's own layout. The readers of the comment's
  lines are `docOf` and `docItem`, both through `commentLines`. `parameterDoc` keeps its signature.
- **A side effect on `docOf`:** in a block comment whose lines have no leading `*`, a fence's lines now keep their
  indentation too; they lost it before.
- **A nested list is part of its item** and shows with it; the layout does not forbid one. Pending review.
- **A typedef of a function type** (`typedef int Compare(int left, int right);`) has `item` lines, so its parameters show
  their items. The user's answer keeps the hover of function-pointer fields and typedefs, which is unchanged. Pending
  review.
- **Size:** `editors/vscode/` adds 50 code lines against 45, and 87 lines against 85 with comments and blank lines, for the
  fix above. Pending review.
- **T2:** no row hovers `.factor` at a call of `scaled`, since the trait's unnamed second parameter needs a positional
  argument, which cannot follow a named one; `.extra` covers the case.
