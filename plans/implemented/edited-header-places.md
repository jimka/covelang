---
depends-on: [exact-line-mapping]
---

# Places in Edited C Headers — Implementation Plan

## Overview

The VS Code extension answers from the index of the last check. For a Cove file it keeps the lines which that check read, so `lineMapping` can say where each of them is now. For a C header it keeps no lines. After a line is inserted above a declaration in a header, go to definition goes to the old line and hover shows whatever stands there, until the next complete check. A header shortened by the edit, or deleted, even makes hover fail with an error.

This plan keeps the lines of every C header in the header's section of the index, as for a Cove file. All readers then ask one function, `linesIn(index, file)`. The compiler puts each header it read in a section of its own and lets the section's digest cover the header's text, so that a kept section always has the right text.

The second leftover, wrong callers through a header's macro, **cannot happen today**. It becomes possible once header places follow edits, so its fix belongs in this change.

**Size budget (hard), net growth.** `editors/vscode/`: 18 lines of code, 35 lines with comments and blank lines. `src/`: 3 lines of code, 6 in all. `tools/`: 0. The prototype of the extension needed 12 and 22. The changes in `src/` are not prototyped, since no build was run; they are three replaced lines.

The branch starts from `feature/exact-line-mapping` (`8b988da3`), not `main`. All line numbers are of that commit.

---

## Architecture Decisions

### One root: a place is only right together with the text it was read in

Both leftovers come from places that do not go through the mapping: header places cannot, and `incoming` compares an unmapped place with a mapped one. The fix is one source for "the lines the check read", `linesIn`, which works for any file. It replaces six lookups that each had their own fallback:

| Reader | Fallback today |
|---|---|
| `locationOf` ([index.js:243](editors/vscode/index.js#L243)) | the old line number |
| `currentPlaces` ([index.js:340](editors/vscode/index.js#L340)) | the old line number |
| `hoverAt`'s `linesOf` ([index.js:407](editors/vscode/index.js#L407)) | the file as saved now |
| `itemsFrom` ([completion.js:190](editors/vscode/completion.js#L190)) | the file as saved now |
| `hintAt` ([hints.js:50](editors/vscode/hints.js#L50)) | the file as saved now |
| `grouped` ([navigation.js:349](editors/vscode/navigation.js#L349)) | no lines |

The rule that changes is "only a Cove file has lines in the index". The entry of a Cove file, `index.get(file)`, stays as it is, since many readers take it to mean "a Cove file of the program".

### Every header the check read has a section

Today a header has a section only if some fact is stated about it. A place can point into a header without one, and std's index has three such headers. The `header` line therefore moves from the program's section to a section of the header's own, and loses its field: the section names the file.

No rule selects headers. Project headers, those beside the project and those of installed packages are all treated alike.[^which]

### A header section's digest covers the header's text

The extension keeps a parsed section while its digest is the same. A header's digest covers only its lines in the index today. After a comment is reworded without moving a line, a kept section would hold the old text, and hover would show the old comment. `Section::write` therefore adds `file_digest` of the header.

This costs the compiler nothing measurable. `file_digest` has already read each of these headers in the run, for the header cache, and remembers the answer.

### The index's format becomes 4

An extension with this change would silently keep old header text from an older cove, and an older extension would misread the new `header` line. The number on the index's first line exists to refuse both.

### The text must be the one the check read

The extension reads a file's lines after the check ends, so a file saved in between could give a text the check did not read. This is what makes the text known:

| The header | What the extension keeps |
|---|---|
| has unsaved edits when the check starts | the text it sent to cove, which is exactly what cove read |
| did not change on disk since the check started | its lines on disk |
| changed on disk since the check started | no lines, and no digest, so that the next check reads the section anew |

"Changed" is the inode's change time (`ctimeMs`) being later than the start of the check, which `checkWith` records. A file's own date can be set to an older one; the change time cannot.[^ctime]

For Cove files the extension makes no such check today; it is a recorded gap (`index-format`). With this change the section of a Cove file that changed during the check also gets no digest, so its lines are at least read again at the next check. The rest of that gap stays.

### What each reader does when a line cannot be told

No reader gives a silently wrong line. Two cases differ: a line edited since the check, and a header whose text is not known because it changed during the check.

| Reader | Header line edited | Header's text not known |
|---|---|---|
| Go to definition, type definition, implementation, the call hierarchy's item | where the edited lines start (`locationOf`, as for a Cove file) | the header's first line |
| Hover, completion's details | the declaration and comment as the check read them | the type and `/* its file changed while the check ran: known after the next check */` |
| Parameter hints | the header's comment as the check read it | the signature, which the index holds, without the comment |
| References, highlights, callers | the uses in the cursor's own index | the same |
| Rename, change signature | refused, as every C declaration is | refused |

### Callers through a macro compare as references do

`incoming` ([navigation.js:262](editors/vscode/navigation.js#L262)) uses `now(index, target) ?? target`, which compares an old line number with a current one. It takes over the rule of `recordsOf`: a target with a place now is compared by that place in every index; one on an edited line is compared by its old place, within the item's own index alone.

The input that needs the fix is a header with `int two(int x);` on line 5, `int half(int x);` on line 6 and `#define M two`. When line 5 is deleted, `half` is on line 5. With header lines but the old comparison, `half` lists `via`, which only calls `M(1)`, as its caller.[^callers]

### Other comparisons of lines were checked and stay

| Comparison | Why it is right |
|---|---|
| `place ?? target` in `recordsOf` | with no place now, only the one index is searched, so both sides are old |
| `types.get(…) ?? target` in `implementation` | the choice between two targets of one index, both mapped afterwards |
| `now(…) ?? place` in `implementation` | gives the declaration when the definition's line was edited |
| `r.line === …` in `index.js`, `rename.js`, `signature.js`, `extract.js`, `qualify.js`, `hints.js`, `examples.js` | both sides are of one index or one text, and `recordAt` and `wordAt` map the cursor first |
| `mapping` in `completion.js`, `imports.js`, `skipped.js`, `examples.js` | goes through `lineMapping` |

### Precedent

The lines of a Cove file's section (`entry.lines` in `parseSection`) are the precedent for the header's. `recordsOf` is the precedent for `incoming`. The `test` line, a kind that only marks its section's file, is the precedent for the new `header` line.

---

## Internal Structure

`check.js`:

```js
function linesRead(texts, started = Infinity)   // returns { linesOf(file), isKnown(file) }

isKnown: file => sent.has(realPath(file)) || !(fs.statSync(file, { throwIfNoEntry: false })?.ctimeMs > started)
```

`index.js`:

```js
function linesIn(index, file) {
    return index.sections.get(file)?.lines ?? [];
}

function parseIndex(cwd, text, texts = new Map(), started = Infinity)
function parseSection(cwd, file, digest, written, { linesOf, isKnown })
```

In `parseSection`:

```js
const known = !file || isKnown(file);
// Without a digest no later index takes the section, and with it lines that may not be those the check read.
const section = { file, digest: known ? digest : '', /* as before, without `headers` */ };
// in `reading`:
header: () => (section.isHeader = true),
// after `section.entry` is set:
section.lines = section.entry?.lines ?? (file && known ? linesOf(file) : []);
```

An empty list of lines needs no case of its own: `lineMapping` relates nothing, so `locationOf` gives the first line and `currentPlaces` gives null.

In `incoming`:

```js
const key = placeKey(here ?? item.target); // on a line edited since, it compares as recordsOf has it
for (const index of here ? indexes.values() : [item.index]) {
    // for each { use, target } of index.designates:
    const to = here ? now(index, target) : target;
    const at = to && placeKey(to) === key && now(index, use);
```

`Section::write` in `src/sema/index.cpp`, in the digest's expression:

```cpp
(source.empty() ? file_digest(std::string(_path)) : text_digest(source))
```

The call must come after the early return for a section without lines, where the digest already is. Otherwise the second loop of `Indexer::write` would read every Cove file again.

---

## Ordered Implementation Steps

1. **Failing tests.** Add the cases of _Expected Behaviour_ to `tests/project/test_vscode.sh`, after the block that starts "While an earlier index is kept, definition gives" ([line 877](tests/project/test_vscode.sh)), with the real `$COVE` for the index. Add the digest case to `tests/project/test_index.sh` after line 3823. Check: `make test ONLY='project/test_vscode project/test_index'` fails in both. In `test_vscode.sh` each assertion stops the script, so run the groups one at a time once to see each fail.
2. **`src/sema/index.cpp`:** `indexer.keep("header", header);` in place of `keep("header", "", header)` ([line 3369](src/sema/index.cpp#L3369)), and the digest ([line 218](src/sema/index.cpp#L218)) with the comment of `Section::write`. The set `headers` must stay alive until `indexer.write`, since sections are keyed by `string_view`; it does, as both are in `write_index`. In `src/sema/index.h`, `INDEX_START` becomes `"index\t4"` and `write_index`'s comment says that each header read has a section. Check: the digest case passes.
3. **`src/sema/query.cpp:237`:** `index.headers.insert(line.files[1]);`.
4. **`tools/docs/cove_index.py`:** `START` becomes 4, `"header": ""`, and `header` leaves `WHOLE`. The row stays `header`, then the file. In `tests/project/test_index.sh` line 3816 expects 4. Check: `make test ONLY='project/test_index project/test_query api/*'`.
5. **`editors/vscode/check.js`:** `INDEX_VERSION = 4`; `linesRead` as above; `started`, taken with `Date.now()` right before the spawn in `checkWith` and returned with `child` and `sent`; `runCheck` passes `run.started` to `index.update`; `parseDiagnostics` takes `linesOf` out of `linesRead`'s answer.
6. **`editors/vscode/index.js`:**
    - `update(target, text, texts, started)` passes `started` to `parseIndex`;
    - `parseSection` as above; `parseIndex` sets `headers` to the Set of the files of all sections with `isHeader`;
    - add and export `linesIn`; use it in `locationOf`, `currentPlaces` and `hoverAt`, without their fallbacks;
    - `commentLines` returns `[]` also for no lines, and `declarationOf` returns the comment of the table above for no lines;
    - update the doc comments of `registerIndex` (`update`), `parseIndex`, `parseSection` and `locationOf`.
7. **`completion.js`, `hints.js`:** `linesOf = path => linesIn(index, path)`; drop the unused `readLines` imports and `itemsFrom`'s `texts` map.
8. **`navigation.js`:** `incoming` as above, with `key` in place of each `placeKey(here)`; `grouped` uses `linesIn` of `index.js` instead of its own. Check: `grep -n '?? target' editors/vscode/navigation.js` shows line 138's choice only.
9. **`tests/project/test_vscode.sh`:** `indexFrom` writes `index\t4`, and `header` leaves `programKinds` (line 296). No other expectation changes: the whole node part passed with the prototype after this one edit.
10. **Documents,** as _Documentation Impact_ lists.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/index.cpp`, `src/sema/index.h`, `src/sema/query.cpp` |
| Modify | `tools/docs/cove_index.py` |
| Modify | `editors/vscode/check.js`, `index.js`, `navigation.js`, `completion.js`, `hints.js` |
| Modify | `tests/project/test_vscode.sh`, `tests/project/test_index.sh` |
| Modify | `docs/build/editor-index.md`, `docs/editors/checking-and-navigation.md` |
| Modify | `architecture/7-driver.md`, `architecture/9-editor-support.md` |
| Modify | `.agents/ssot/editor-index.md` |

---

## Expected Behaviour

All cases are unit-testable. Lines and columns count from 0. The header `m.h` and the Cove file:

```c
/* A point. */
typedef struct { int x; } point_t;

/* Doubles. */
int two(int x);
int half(int x);
#define M two
```

```cove
import c "m.h";

int use(point_t p) {
    return two(p.x) + half(0);
}

int via() {
    return M(1);
}

int main() {
    return use((point_t){ 0 }) - via();
}
```

One check runs, then the header changes on disk and no check follows. "Today" was reproduced with the real compiler and the extension's own providers, and "after" with the prototype.

**The bug, as a table-driven test: one row per edit, one column per reader.**

| Header now | Definition of `two` | Type definition of `p` | Hover on `two` | Callers of `two` | Callers of `half` |
|---|---|---|---|---|---|
| unchanged | 4:4 | 1:26 | `int two(int x);`, Doubles. | `use`, `via` | `use` |
| two lines inserted at the top: today | 4:4, wrong | 1:26, wrong | nothing, and the text `typedef struct`, wrong | same | same |
| two lines inserted at the top: after | 6:4 | 3:26 | `int two(int x);`, Doubles. | `use`, `via` | `use` |
| `two`'s line now `long two(long x);`: today | 4:4 | 1:26 | `long two(long x);` | same | same |
| `two`'s line now `long two(long x);`: after | 4:0 | 1:26 | `int two(int x);`, as the check read it | `use`, `via` | `use` |
| `two`'s line deleted: today | 4:4, which is `half` | 1:26 | `int half(int x);`, wrong | `use`, `via` | `use`, item on 5:4, wrong |
| `two`'s line deleted: after | 4:0 | 1:26 | `int two(int x);`, Doubles. | `use`, `via` | `use` alone, item on 4:4 |
| the file deleted: today | 4:4 | 1:26 | an error (`reading 'slice'`) | not tried | not tried |
| the file deleted: after | 0:0 | 0:0 | `int two(int x);`, Doubles. | `use`, `via` | `use` |

Go to implementation on `two` gives the same places as its definition. In the row "deleted: after", `half`'s callers fail if step 8 is left out: `via` is then listed too.

**Further cases:**

1. **The header changed during the check:** `store.update(target, index, new Map(), 0)`, a start before every change. Definition gives 0:0, and hover shows the comment that says so, without an error. The same index given again without the early start gives 4:4 and the right hover, so no section without lines was kept.
2. **A section kept by its digest keeps its lines:** after a normal `update`, the same index with a start of 0 still gives 4:4.
3. **A comment reworded, with no line moved:** after `/* Doubles. */` becomes `/* Twice as much. */` and a new check, hover shows `Twice as much.` It passes today and guards step 2: without the digest it fails.
4. **An unsaved header:** `update` with the header's text in `texts`, and another text on disk; the mapping starts from the text in `texts`.
5. **`test_index.sh`:** after `sed -i 's|A pair|A twosome|' sections/c.h`, `changed` prints `./c.h`. Today it prints nothing.
6. **`test_index.sh`:** a header that is read but of which the index states nothing has a section with a `header` line. Today it has none.
7. **Must keep working:** the rows `cove_index.py` prints, `header|source/calc.h` among them; `readersOf`, so a header's change still starts the checks of the builds that read it; a header that two paths name, whose parts share one section.

---

## Verification

- `make test ONLY='project/test_vscode project/test_index project/test_query docs/* api/*'` while working, `make lint` for `src/`, and `make test` once at the end. `src/` changes, so `make test-checked` runs once on the stack's tip.
- **Budget:** `git diff --numstat 8b988da3 -- editors src tools`, added minus removed: at most 35, 6 and 0. For the lines of code in `editors/`, run this at `8b988da3` and now; the difference is at most 18:

    ```sh
    cat editors/vscode/*.js | python3 -c 'import re,sys; t=re.sub(r"/\*\*.*?\*/","",sys.stdin.read(),flags=re.S); print(sum(1 for l in t.split("\n") if l.strip() and not l.strip().startswith("//")))'
    ```
- **Cost,** on std's test build, the largest index at hand (404 sections, 331 headers of 4.1 MB, all of them system headers), with the prototype:

    | | Before | After |
    |---|---|---|
    | reading and splitting all headers, once per session | — | 7 ms, 8 MB of memory |
    | reading an index in which nothing changed | 6.3 ms | 6.7 ms |
    | Find All References | 29 ms | 38 ms |
    | go to definition, hover | 0.1 to 0.2 ms | the same |

    A header is read again only when its section changes. The builds of one project share their sections, so a second build adds nothing for the headers they read alike.
- **By hand in VS Code** (`make vscode`, install `build/cove.vsix`): in a project with a header, break a function's body so that the status bar says `Cove: earlier index`, insert lines at the top of the header, save, and press F12 on a call of one of its functions.

---

## Documentation Impact

- `docs/build/editor-index.md`: the format number (line 19); the digest covers the text of the section's file, Cove file or header (line 33); every header read has a section; `header` leaves the list of rows about no file (line 56); the paragraph on the `header` line (line 452), whose row stays the same.
- `docs/editors/checking-and-navigation.md`, the sentence "While an earlier index is kept, go to definition on a name whose declaration you have edited since goes to where the edited lines start": add that this holds for a declaration in a C header too.
- `architecture/7-driver.md` (lines 130 and 217): where the `header` line stands and what the digest covers. `architecture/9-editor-support.md` (_The index store_): `linesIn`, `section.lines`, `isKnown`, and `incoming`'s comparison.
- `.agents/ssot/editor-index.md`: a section "Plan choices of edited-header-places"; the known gap on C headers goes; the gap of plan `index-format` on a text that changes between cove's reading and the extension's says what is left (_Non-Goals_). The format number in "The format of the index" becomes 4.

---

## Potential Challenges

- **An index and a cove of different ages.** After the change of format, the extension refuses a cove built before it, with the existing message. Build both from the same checkout.
- **Tests that write a header and check at once.** The change time is never later than the write, so such a check knows the text. Only a write after the start is refused.
- **`currentPlaces` keys its mappings by the list of lines.** `linesIn` must return the section's own list, never a new one per call, or every record builds a mapping.

---

## Critical Files

- [editors/vscode/index.js](editors/vscode/index.js): `parseIndex`, `parseSection`, `locationOf`, `recordsOf` (the precedent for `incoming`), `currentPlaces`.
- [editors/vscode/check.js](editors/vscode/check.js): `checkWith`, `runCheck`, `linesRead`.
- [editors/vscode/navigation.js](editors/vscode/navigation.js): `incoming`, `grouped`.
- [src/sema/index.cpp](src/sema/index.cpp): `Section::write`, `Indexer::write`, the end of `write_index`.
- [tests/project/test_vscode.sh](tests/project/test_vscode.sh): `indexFrom`, and the kept-index block that the new tests follow.

---

## Non-Goals

- **A Cove file that changes on disk while a check runs** keeps the lines the extension read, as today, until the next check. Its records need lines to be shown at all. The gap is already recorded.
- **A change in the first milliseconds of a check.** Linux writes change times with a delay of up to 10 ms (7 ms measured). A header that something outside the editor changes within that time of the check's start, but after cove read it, is not noticed. It is recorded with the gap above.
- **A new check when a header changes on disk outside the editor.** Nothing watches files that are not open, as today. The mapping makes the answers right meanwhile.

---

## Notes

[^which]: A filter such as "under the project's directory" would leave out headers beside the project and those of a package the user rebuilds, and they would keep silently wrong lines.
    It would save little: a program that uses a few headers reads far less than the 4 MB measured for all of std.
    System headers do not change while someone edits, so their lines are never compared with anything new, but they cost only the memory.

[^ctime]: Two other ways were weighed.
    The digest in the index cannot be checked by the extension: it is the C++ library's `std::hash`, which JavaScript could compute only slowly, about a quarter of a second for std's headers.
    cove could print each header's size and time. On the first read of a header libclang reads the text before cove learns the header's name, so cove could take the time only afterwards, which leaves the same hole, for about ten lines more in `src/` and an index that is no longer the same text for the same facts.
    A save inside the editor stops the running check and starts another, so the case needs a change from outside, as a `git checkout` or a generator.
    On a network or Windows drive whose clock runs ahead, a header changed within that lead counts as changed during the check, and its places give its first line until the next check.

[^callers]: Reproduced with the prototype that keeps header lines and leaves the comparison as it was.
    Without header lines it cannot happen. The function that a `designates` line names is always a declaration in a header (`function_line` in `src/sema/index.cpp` takes it from the module's C file), also when a Cove function with `[[export("real")]]` defines it. A macro whose value names a function that only Cove declares gets no such line, since libclang does not know the name.
    A header place is never null today, so `?? target` is never taken, and both sides are old line numbers.

---

## Implementation Notes

- **A hash of the text in place of the change time.** The plan told whether a header is still the one the check read by its inode's change time and the check's start (`isKnown`, `started`). The first review showed the clock to be a stand-in that fails both ways: a symbolic link set to another file during a check left a wrong line, a file written in the check's own millisecond counted as changed, and the clock of this machine steps back by 2 s at times.
  cove knows the text it read. So each `section` line now ends in a hash of it, 32-bit FNV-1a, which the extension computes too. The plan had weighed only the `std::hash` digest for this. The hash also covers a header that is gone. cove writes none where the header changed while cove itself read it (`note_read`). `started` is not needed.
  *Rule:* a section is kept, and a header has lines, exactly if the hash of the bytes the extension read is the one of its `section` line. Only `parseSection` decides it, and every reader goes through `linesIn`.
- **One rule for comparing a target.** Go to Implementation lost the impls of a C type once the line that declares it was edited, a regression the first review found, as header places had no "no place now" before. `comparing` now holds the rule that `recordsOf` and `incoming` each had, and `implementation` asks it too. That also mends two older faults: a Cove type on an edited line lost its impls, and the impls of a typedef were looked up in another index at the old line, where another typedef may stand.
  *Rule:* a target with a place now compares by that place in every index, and one without by its old place in its own index alone.
- **A `\r` alone ends a line** of a file on disk (`linesOf` of `check.js`), as it does for libclang and VS Code. The second review found that such a header, unedited but open, gave a line too far down, since its lines were split at `\n` only.
- **A `..` after a symbolic link** is not followed: the extension takes the path without the link's name, as before. The third review found that such a header's text then never has the section's hash. Following the link took about 30 lines and a second condition for keeping a section, so it was taken out again for so rare a case (decided by the coordinator of the work, 2026-12-27). Hover says that it cannot tell, and the gap is in `.agents/ssot/editor-index.md`.
  A header of the project's own at the same path loses its lines too. Giving the merged section the lines of the part whose hash fits was tried: the other header's declarations then show this header's lines.
- **Hover's words for a header without lines** hold for each reason: it changed, it is gone, or it is another file. They no longer say that the next check will know.
- **The size** is over the plan's budget, because of what the reviews found: `src/` grows by 19 lines in place of 6, and `editors/` by 55 in place of 35.
- **A place of a file that is gone and unknown** is at column 0. `locationOf` compared two missing lines as equal and kept the old column.
- **The digest's test rewords the comment to one of the same length.** With another length, the `doc` line's end column changes the digest already, so the plan's `A twosome` and `Twice as much.` did not fail without the change.
- **More headers than planned had no section:** 46 of std's 331, not 3. `FileTexts` reads 43 of them once more, as it reads every header with a section, for the columns and now for the hash. So `Section::write` needs no `file_digest`. `cove check --tests --index` in `tests/std` takes as long as before, 0.45 s of processor time.
- **What the extension's reading costs** on that index: 6 to 7 ms once for the hashes beside the plan's figures, and nothing when no section changed. The lines of the 260 files of `--names` are now read with the index, not when an item is shown, about 12 ms.
- **`tests/gaps/editor-index.txt`** reads the line after a header's `header` line now.
