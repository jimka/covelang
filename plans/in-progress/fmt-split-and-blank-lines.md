# Line Breaks and Blank Lines in `cove fmt` — Implementation Plan

## Overview

`cove fmt` puts every statement, declaration, field, enumerator and label on a line of its own, opens every block over lines, and adds the blank lines that the conventions ask for:

```cove
int sum(Point *ps, size_t n)
{
    int total = 0; int i = 0;
    while (i < n) { total += ps[i++].x; }
    if (total < 0) return 0;
    return total;
}
```

becomes

```cove
int sum(Point *ps, size_t n) {
    int total = 0;
    int i = 0;

    while (i < n) {
        total += ps[i++].x;
    }

    if (total < 0) {
        return 0;
    }

    return total;
}
```

The work is in [src/format/format.cpp](../src/format/format.cpp), with a small change to what the parser marks in [src/parse/parse_stmt.cpp](../src/parse/parse_stmt.cpp) and [src/program.h](../src/program.h). Line breaks inside a statement stay as written until a later plan.

**Budget:** `src/` grows by at most **50 lines of code net**, 85 with comments and blank lines.[^size] If the code goes past the budget, stop and report; do not add machinery.

---

## Architecture Decisions

The user decided on 2027-01-01 that `cove fmt` owns line breaks completely, which reverses the decision of 2026-12-18 to keep the writer's. The user also chose what this phase does: split blocks and statements, and add blank lines before `return`, around a statement over several lines and before the export lines. Everything else below is a choice of this plan and open to change.

### Where it belongs

- **Precedent:** `Formatter` already decides spacing and indentation from the marks that the parser leaves on tokens (`Module::token_marks`), and `TokenMark::item_start` already marks the first token of every item. An *item* is a statement, declaration, field, enumerator, label, or function of an impl or trait.
- **What changes first:** `item_start` comes to mean "starts a line". Today `parse_statement` also marks what follows `defer` and `else`, and the `{` of a braced body, none of which starts a line.
- **What goes away:** the second way to write an added `}` (on the body's line), `Frame::own_line`, `Frame::added`, `_force_line`, `note_item`, `add_blank_line`, and the distinction between `BodyStart::Then`, `Do` and `Other`. Added braces and written ones now follow the same rules.

The rule that changes is "a line break stays where the file has it". Only `format.cpp` reads it, in `place_token`, `place_comment`, `close_bodies` and `flush_closes`. `editors/vscode/format.js` takes cove's text as it is.

The parser needs no mark for where an item ends: an item ends where the next one of its block starts, or where the block closes.[^item-end]

### One function decides where a line starts

`starts_line` decides for each token, by the first rule that applies:

| Token | Starts a line |
|---|---|
| a block's `}` | always, but directly after its `{`, which gives `{}` |
| any token after a comment that starts its line | no: it stays on the comment's line |
| a block's `{`, unless it is a statement of its own | no: it joins the token before it |
| a `{` after a label's `:` | no: `case 1: {` |
| a token that is no item, after a block's `}`, `else` or `defer` | no: `} else {`, `} while (x);`, `} name;`, `else if`, `defer f();` |
| a lone `;` after a block's `}` | no: `};` |
| any other item | yes |
| anything else | where the file has a line break |

A token that joins stays on a line of its own only when a comment line or a preprocessor line stands between it and the token before it.

What follows from the table:

- `for (;;)` headers hold no items, so they are never split. Brace lists, `import m { a, b };` included, are no blocks, so their breaks stay as written.
- Several labels in a row get a line each. A `goto` label follows the same rule as `case`, and keeps its indentation.
- `{` or `else` on a line of its own joins the line before.
- An empty body written over two lines becomes `{}`.
- A null statement `;` after another statement gets its own line.

### Comments go with the code on their line

- A comment at the end of a line stays after the token it follows, also when the line is split: `{ return 1; } // one` ends as `}    // one`.
- A comment with code after it goes with that code when the code starts a line: `a(); /* c */ b();` gives `a();` and `/* c */ b();`. Before a block's `}` it gets a line of its own: `{ /* nothing */ }` becomes three lines.
- When `{` or `else` joins a line that ends in a comment, that comment stays at the end of the line. If the joined token has an end-of-line comment too, the second one goes on the next line, since a line holds one:

```cove
if (x) // why
{ // brace
```

becomes

```cove
if (x) {    // why
    // brace
```

### Blank lines

`cove fmt` asks for a blank line in three places:

1. **Above and below an item over several output lines.** This holds in every block and at file scope, not only in function bodies. The import section is left out.[^every-scope]
2. **Above an item that has a `return`** as its statement, `[[inline]] return` included.
3. **Between the last import and the first export line.**

A blank line asked for above an item goes above the comment lines directly over it, as they belong to it.

None is asked for:

- above the first item of a block, or the first after a label;
- above a `case` or `default` label;
- next to a preprocessor line or a line that `#if` skips.[^raw]

A blank line that the writer put elsewhere stays, as today: runs collapse to one, and none stays after a block's `{` or before its `}`.

### Continuation lines

A continuation line still lines up with the token it lined up with before, and otherwise moves as its statement does. "As its statement does" now means from the old indentation of the line the statement started on. Measuring from the statement's own column would push the later lines of a split statement to column 1.

### `tools/style_check.py` stays as it is

It keeps its nine rules and runs on `lib/`. `fmt/std` reads only what a build for the host reads: it misses 17 of the 110 files of `lib/`, and every line that `#if` skips.[^style-check]

---

## Internal Structure

`BodyStart` and `parse_body` lose what joined `else` and `while`:

```cpp
enum class BodyStart : uint8_t {
    None,
    Unbraced,     // cove fmt puts braces around it
    Conditional,  // not around this one, which has conditional lines of the preprocessor inside
};
```

`Frame` loses `added` and `own_line` and gains `size_t first`: the output line after its `{` or its last label, above which no blank line is asked for. `OutLine` gains `bool blank`, a blank line above it, so `_lines` holds no empty lines any more.

`_last.role` becomes `TokenRole::Block` for a block's `}`, written or added, which is how `starts_line` recognizes one.

```cpp
bool starts_line(const Piece &piece) const {
    bool written = _lines.empty() || piece.line > _prev->end_line;

    if (closes_block(piece)) {
        return !opens() || _prev->comment != nullptr;
    }

    if (!written && _lines.back().waits) {
        return false;
    }

    bool after_block = _last.text == "}" && _last.role == TokenRole::Block;
    bool item = piece.mark.item_start && !(piece.token->is(";") && after_block);
    bool opener = piece.token->is("{") && piece.mark.role == TokenRole::Block;
    bool goes_on = after_block || _last.text == "else" || _last.text == "defer";
    bool joins = opener ? !item || _last.text == ":" : !item && goes_on;

    return joins ? written && _last.out + 1 != _lines.size() : item || written;
}
```

The blank lines need no look ahead. When an item ends, its first and last output lines are known, and the flag is set on a line already written:

```cpp
/** End the innermost frame's current item at the last token; whether it is over several lines. */
bool end_item() {
    Frame &frame = _frames.back();
    frame.first = _last.text == ":" ? _last.out + 1 : frame.first;    // only a label ends in `:`
    bool over_lines = _last.out > frame.item_line && _last.end > _module.imports.end;

    if (over_lines) {
        ask_blank(frame);
    }

    return over_lines;
}

/** Put a blank line above `frame`'s current item and the comment lines directly above it. */
void ask_blank(const Frame &frame) {
    size_t top = frame.item_line;

    while (top > 0 && _lines[top - 1].waits && !_lines[top].blank) {
        top--;
    }

    if (top > frame.first && !_lines[top - 1].raw) {
        _lines[top].blank = true;
    }
}
```

---

## Ordered Implementation Steps

1. **Tests first.** Add the fixture `tests/format/line-breaks/` with `main.cove` and `expected.cove` from `## Expected Behaviour`. Rewrite the `expected.cove` of `braces`, `comments`, `indentation`, `preprocessor`, `spacing` and `types` by the rules above, by hand. `blank-lines` stays. In `tests/project/test_fmt.sh`, rewrite `formatted_util` (line 43) and the expected text of the loop macros (from line 146). Check: `make test ONLY='format/* project/test_fmt'` fails on these and passes `format/blank-lines`.

2. **Marks** (`src/program.h`, `src/parse/parser_internal.h`, `src/parse/parse_stmt.cpp`).
    - Replace `BodyStart` as above, and drop the parameter of `parse_body` and of its six calls.
    - Remove `mark_item(_pos)` from `parse_statement`. In `parse_body`, call `mark_item(_pos)` when the body has no `{`, before parsing it.
    - Update the comments of `BodyStart`, `TokenMark::item_start` ("…, which starts a line") and `parse_body`.
    - Check: `grep -rn 'BodyStart::\(Then\|Do\|Other\)' src/parse` gives no match.

3. **Lines** (`src/format/format.cpp`).
    - Add `indent_of(line)`, the number of blanks a line starts with, and use it in `shifted` and `comment_text`.
    - Add `closes_block` (a `}` while `_frames.back().block`), `is_label` (`case` or `default`, which `line_col` uses too) and `starts_line`.
    - Rewrite `place_token` in this order: `flush_closes`; `open_added_body`; read `closes_block` and `starts_line`; end the item before, if the token is an item or closes the block; write the token; start the item; `ask_blank` if the token is `return`; `track_braces`; `close_bodies`. A token counts as an item here when it is marked so and is the first token of its output line.
    - A token that joins from a later source line gets the gap `spaced` gives, and its new column for alignment is its line's column, as `else` after an added `}` has today.
    - `track_braces` sets `_last.role` to `Block` for the `}` of a frame with `block`, and `added_brace(text)` always does.
    - `push_frame(block, written)` takes `_last.out` as the frame's `item_line`, and `_last.out + 1` as `first`.
    - `close_bodies` calls `end_item` before each pop and always puts the `}` into `_closes`, now a vector of levels. `flush_closes()` takes no argument and returns nothing.
    - `start_item(piece, after, over_lines)` replaces `note_item`. It sets `item_shift` to `line.col - indent_of(_file.line_text(piece.line))`, and `first` to the next line for a `case` or `default`.
    - Remove `_force_line`, `LastToken::line`, `Frame::added` and `Frame::own_line`.

4. **Comments** (`place_comment`, which now takes the piece's index). After the case of an end-of-line comment, which now also requires that the line has no comment yet, call `flush_closes`. Then start a new line when one of these holds:
    - the comment starts a line in the file;
    - the output line has an end-of-line comment already;
    - no comment started the output line, and the next token is on the comment's last line and either closes a block or `starts_line`.

5. **Blank lines.**
    - Add `end_item` and `ask_blank`, and call `end_item` in `run` after the last piece, before `flush_closes`.
    - In `start_item`, set `blank` on line `after`, which is `_last.out + 1` taken before the token was written. Do so when the item before was over lines and this is no `case` or `default`, or when this is `export` and the item before starts with `import`; never when that line is `raw`.
    - `blank_above(piece)` replaces `add_blank_line`: whether the file has a blank line there, which is kept unless at the start of the file or after a block's `{`.
    - In `joined_lines`, write a LF before a line with `blank`, and drop the loop that removes empty lines at the end. `align_comments` stops its run of lines at a `blank` line.
    - Check: `make test ONLY='format/* project/test_fmt'` passes.

6. **Wrapped examples** (`tools/docs/gen_api.py`). `example_module` keeps the blank line after the imports: `[*code[:start + 1], "void example() {", …]`. Update its first doctest, and its text: the lines after the imports stand one line further down. Without this, all 1,777 generated modules need a change. Check: `make test ONLY='api/doctest api/word-examples'` passes.

7. **Format std and its tests.** Run `make PROFILE=release`, then `cove fmt --libraries` in `tests/std`. Read the diff: five files of `lib/std` change, by 10 lines added and 2 removed (`list`, `math`, `ordered`, `string`, `time`), and about 29 files of `tests/std/source`. Any other change in `lib/` is a bug in the formatter or a reason to stop and report. Check: `make test ONLY='fmt/std style/*'`.

8. **Format std's examples.** `make test ONLY=api/examples` names 41 examples in 11 files of `lib/std`: `cli/parser`, `ini`, `libc/io`, `libc/time`, `libc/varargs`, `posix/in`, `posix/netdb`, `posix/signal`, `posix/socket`, `posix/spawn` and `posix/unistd`. Nearly all lack a blank line around a statement over several lines. Edit each, then run `make PROFILE=release api-docs`. The check is skipped where pkg-config does not find simdutf; run `make simdutf` first.

9. **The other tests that state the old layout.**
    - `tests/project/fixes.py`, `written`: pass `formatted(text)` to `row`, so that the check is about the edit and not about the fixture.
    - `tests/project/test_index_missing.sh`, after line 158: `text = text if "{ case" in text else formatted(text)`.
    - `tests/project/test_lost_writes.sh`, line 47: the formatted file now has three lines.
    - `tests/project/test_vscode.sh`, line 5198: a blank line before `return 0;`.

10. **Documentation**, as `## Documentation Impact` lists.

11. Run the checks of `## Verification`.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Create | `tests/format/line-breaks/main.cove`, `tests/format/line-breaks/expected.cove` |
| Modify | `src/program.h`, `src/parse/parser_internal.h`, `src/parse/parse_stmt.cpp`, `src/format/format.cpp` |
| Modify | `src/main.cpp` (the help's line on `fmt`) |
| Modify | `tests/format/{braces,comments,indentation,preprocessor,spacing,types}/expected.cove` |
| Modify | `tests/project/test_fmt.sh`, `tests/project/fixes.py`, `tests/project/test_index_missing.sh`, `tests/project/test_lost_writes.sh`, `tests/project/test_vscode.sh` |
| Modify | `tools/docs/gen_api.py` |
| Modify | `lib/std/{list,math,ordered,string,time}.cove`, and the 11 files of step 8 |
| Modify | `tests/std/source/`, the files that `cove fmt` changes |
| Modify | `docs/api/`, by `make api-docs` |
| Modify | `docs/build/commands.md`, `docs/conventions/formatting-and-comments.md`, `docs/book/a-first-project.md`, `docs/releases.md`, `README.md` |
| Modify | `architecture/10-formatter.md`, `architecture/2-parser.md`, `ARCHITECTURE.md`, `CLAUDE.md` |
| Modify | `.agents/ssot/formatting.md`, `.agents/ssot/code-conventions.md`, `.agents/ssot/README.md` |

---

## Expected Behaviour

All of it is testable by `make test`. Each row names the fixture that shows it. `line-breaks` is new and holds every row that names it.

| Input | Output | Fixture |
|---|---|---|
| `int f() const { return 1; }` in an impl | three lines | `indentation` |
| `x++; y = f(1,` and `2);` on the next line | two items, the `2` still below the `1` | `line-breaks` |
| `struct P { int x; int y; };` | a line per field, `};` at the end | `line-breaks` |
| `enum E { A, B };` and `RED, GREEN,` in an enum over lines | a line per enumerator | `line-breaks`, `indentation` |
| `typedef struct { int k; } K;` | `} K;` | `line-breaks` |
| `void f(void) { }`, and `{` and `}` on two lines | `{}` | `line-breaks`, `indentation` |
| `int main(void)` with `{` on the next line | `int main(void) {` | `indentation` |
| `}`, then `else` on the next line | `} else {` | `indentation` |
| `else`, then `if (y)` on the next line | `} else if (y) {` | `line-breaks` |
| `do x++; while (x < 3);` | `do {`, `x++;`, `} while (x < 3);` | `braces` |
| `case 1: return 2;` | the label, then the statement | `line-breaks` |
| `case 2: case 3: { x++; } break;` | `case 2:`, `case 3: {`, `x++;`, `}`, a blank line, `break;` | `line-breaks` |
| `done: x = 1;` | the label, then the statement | `line-breaks` |
| `defer { x++; }`; `defer` with its call on the next line | three lines; one line | `line-breaks` |
| `{ int z = 1; f(z); }` as a statement | a block of its own, `{` on its own line | `line-breaks` |
| `for (int i = 0; i < 2; i++) { x += i; }` | the header on one line | `line-breaks` |
| `(Error){ x, 1 }`, `= { 1, 2 }`, `import m { a, b };` | unchanged | `spacing` |
| `EACH(i, 3) s += i;`, a loop macro | the layout of a `for` | `test_fmt.sh` |
| `#if 0` lines | as written | `preprocessor` |
| a body with `#if` inside | no braces, the warning as today | `preprocessor` |

Comments:

| Input | Output | Fixture |
|---|---|---|
| `int one(void) { return 1; } // one` | `}    // one` | `line-breaks` |
| `int x = 0; /* a */ int y = 1;` | `int x = 0;`, then `/* a */ int y = 1;` | `line-breaks` |
| `void none(void) { /* nothing */ }` | `{`, `/* nothing */`, `}` | `line-breaks` |
| `void none(void) { // none` with `}` on the next line | unchanged | `line-breaks` |
| `if (x) // why`, then `{ // brace` | `if (x) {    // why`, then `// brace` inside | `line-breaks` |
| `}`, a comment line, `else {` | unchanged: `else` cannot join over a comment line | `line-breaks` |

Blank lines:

| Case | Result | Fixture |
|---|---|---|
| `return` after another statement | a blank line above it | `braces` |
| `return` first in its block, or after a label | none | `braces`, `comments` |
| `/* why */ [[inline]] return f();` after a statement | a blank line above the comment | `line-breaks` |
| comment lines directly over a statement over several lines | the blank line goes above the comments | `line-breaks` |
| a statement over several lines, then a comment line, then a statement | a blank line above the comment line | `line-breaks` |
| a `case` label after a statement over several lines | none added | `line-breaks` |
| `#endif` or `#pragma` next to a loop | none added | `line-breaks`, `preprocessor` |
| two one-line functions of an impl | a blank line between them | `line-breaks` |
| an import list over several lines between imports | none added | `line-breaks` |
| `import`, a comment line, `export { … };` | a blank line above the comment | `line-breaks` |

---

## Verification

- **Formatting twice gives the same text.** `check_format` (`tests/run.sh`) already runs `cove fmt --check` on every `expected.cove`, and `fmt/std` shows it for std after step 7.
- **No program breaks it.** Write a throwaway script outside the repository. It copies each `tests/run/*`, `tests/errors/*` and `tests/diagnostics/*` directory, runs `cove fmt --print main.cove main.cove`, writes the output back and runs it again. Every second output must equal the first, and no run may print `which is a bug in cove fmt`. A program that does not parse is skipped. Run the script again on the same programs with every line break turned into a space, except next to lines with a comment, a `#` or no text.[^stress]
- **`lib/` is the corpus.** Besides the diff of step 7, join the lines of a copy of `lib/` the same way and format it. Compared with `lib/`, only three things may differ: where long statements wrap, skipped lines, and the blank lines that only the writer decides.
- **The style checker agrees.** `python3 tools/style_check.py` on std's tests after step 7 finds nothing in code that the host's build reads, apart from `line-length` and blank lines next to `#` lines.
- **Size:** lines of code of the four files under `src/` before and after, lines holding only a brace included, comments and blank lines not: at most +50. All lines: at most +85.
- While working: `make test ONLY='format/* fmt/* style/* project/test_fmt project/test_index* project/test_lost_writes project/test_vscode project/test_init api/*'`. At the end: `make test`, `make lint`, and `make test-checked` once on the stack's tip.
- By hand: in VS Code, Format Document on a file with `if (x) { return 1; }`. Undo brings the text back in one step.

---

## Documentation Impact

- **`docs/build/commands.md`, Formatting:** the first paragraph says what `cove fmt` does to lines and blank lines. The example's output gets its `if` over three lines, and blank lines before the `if` and the `return`. In "What it leaves alone":
    - the first item becomes: line breaks inside a statement, such as a list broken over lines or a line over 120 characters;
    - the second becomes: blank lines between the groups of a body, which only you can judge.

    Add the comment rules, and that no blank line is added next to a preprocessor line.
- **`docs/conventions/formatting-and-comments.md`:** the opening paragraph lists what stays the writer's: breaks inside a statement, line length, and blank lines between groups. The label rule names `goto` labels too. The blank-line rule on "a statement that spans several lines" becomes "a statement or declaration", in every block and at file scope, apart from imports. Say that none is needed next to a preprocessor line.
- **`docs/book/a-first-project.md`**, line 66: `cove fmt` also puts each statement on its own line. **`README.md`**, line 105: drop "keeping your line breaks". **`src/main.cpp`**, line 82: drop "keeping line breaks".
- **`docs/releases.md`**, Unreleased: `cove fmt` splits lines and adds blank lines, so `cove fmt --check` may fail on a project that passed before.
- **`architecture/10-formatter.md`:** rewrite the paragraphs "Line breaks, gaps and indentation", "Added braces" and "Comments and blank lines". **`architecture/2-parser.md`**, Token marks: what `item_start` marks, and the new `BodyStart`. **`ARCHITECTURE.md`**, line 17, and **`CLAUDE.md`**, item 10: the line on the formatter.
- **`.agents/ssot/formatting.md`:** replace the decision of 2026-12-18 on line breaks with the user's of 2027-01-01, its phases included, and that removing redundant braces and reflowing comments are out for good. Replace the plan choices on forbidden line breaks, blank lines and continuation lines. Add this plan's choices.
- **`.agents/ssot/code-conventions.md`:** what `cove fmt` applies, and why `style_check.py` keeps its rules. **`.agents/ssot/README.md`**, line 112: the summary.

---

## Potential Challenges

- **`}` and the comment before it:** `opens()` is still true while a comment directly after `{` is placed, so `starts_line` alone would say that the `}` joins. `place_comment` therefore asks `closes_block` first.
- **Two comments on one line:** code written after an `OutLine` got its comment ends up before that comment. That is right for a joined `{` or `else`, and wrong for a comment, which is why a line with a comment takes no other. `reads_same` reports a mistake here as a bug instead of writing the file.
- **A frame copied for a brace list** keeps `item_line` and `first` of the frame around it, so a list over several lines still counts as part of its item. Do not reset them.
- **The plan `sort-imports`** is written at the same time and may also touch `format.cpp`. Whichever comes second rebases. The blank line between imports and exports belongs to this plan.

---

## Critical Files

- [src/format/format.cpp](../src/format/format.cpp): all of `Formatter`.
- [src/parse/parse_stmt.cpp](../src/parse/parse_stmt.cpp): `parse_statement`, `parse_compound`, `parse_defer`, `parse_body`, `parse_labeled_body`.
- [docs/conventions/formatting-and-comments.md](../docs/conventions/formatting-and-comments.md): the rules.
- [tools/style_check.py](../tools/style_check.py): `spaced` and `check_multi_line`, the same blank-line rules read from text.
- [plans/implemented/cove-fmt.md](implemented/cove-fmt.md): the formatter's first plan.

---

## Non-Goals

- Breaking, joining or realigning long lines: a later plan, after a prototype.
- Formatting the rest of a file whose function body has a syntax error: the next plan.
- Sorting imports: the plan `sort-imports`.
- Removing redundant braces and reflowing comments: out for good.
- A blank line between the groups of a body, or after a call that ends a step: only the writer can tell.
- Adding a blank line above a `#pragma` that belongs to the loop below it: no blank line is asked for next to any preprocessor line.
- Reformatting the documents' `cove` blocks and the other test programs, which no check holds to `cove fmt`.

---

## Notes

[^size]: A prototype of the whole change, built and tested while this plan was written, grew `src/` by 37 lines of code and 64 in all: `format.cpp` by 37 and 62, `parse_stmt.cpp` by 2 and 4, `program.h` by -2 and -2. Three of its lines are over 120 characters and need wrapping.

[^item-end]: A mark for an item's last token was considered. It would need a place in every parse function that ends an item, while the starts are marked already and the formatter keeps a stack of open blocks anyway.

[^every-scope]: The conventions state this rule for the steps of a function body. Limiting it to bodies needs a second kind of `Block` mark, to tell a body from a struct. In `lib/`, the wider rule adds 10 blank lines, around unions in structs, tables and a `static_assert`, and one-line functions of an impl that get split need the blank line between them. Imports are left out because lists over several lines are common there, and ten files of `tests/std` have one between other imports.

[^raw]: A blank line between `}` and `#endif`, or `#if` and a loop, says nothing about steps. `style_check.py` also accepts a preprocessor line directly above a statement. It is stricter below a statement over several lines, where it asks for a blank line before a preprocessor line too; `lib/` has those already.

[^style-check]: The 17 files are target files of other architectures, portable files that the host's target file replaces, and modules that no test of `tests/std` imports, such as `std::text::simdutf`. A second run for AArch64 still leaves 8 of them. The checker needs no build and takes little time, and its agreement with `cove fmt` tests both. Once `cove fmt` also wraps long lines, a plan can weigh the checker again.

[^stress]: With the prototype, 491 of 704 programs parsed as written and 484 when joined, and each of them formatted to the same text the second time. So did std and its tests, joined.

---

## Implementation Notes

- **The line below an item.** The plan took `_last.out + 1` as the line after an item. After a statement whose line ends in a comment over several lines, that is the comment's second line, so the blank line would have landed inside the comment. `LastToken::below` records the line after the token and after such a comment, and `starts_line`, `opens`, `end_item`, `start_item` and `place_comment` all read it. It also fixes an older bug: an end-of-line comment after a comment over several lines was written inside that comment, which the safety check reported as a bug in `cove fmt`.
- **The last import.** `start_item` asks `Frame::item`, the first token of the frame's current item, whether the item before an `export` is an import. The plan's prototype read it back from the output text, which misses an import with a comment before it.
- **`return` in a macro argument.** A `return` that only the preprocessor reads, as in `NAME(return 1)`, asks for no blank line: its role is `Verbatim`.
- **Comments that document a declaration.** The plan let an end-of-line comment follow the token it stood after: `int one(void) { return 1; } // one` ended as `}    // one`. Cove takes such a comment as the doc comment only on the signature's line, so the split would have taken the doc away. A first version put the comment on the line of the block's `{`, which guessed the declaration and left five known gaps. Now one rule holds: the comment goes on the output line of the signature of the first declaration it documents, and one that documents nothing never lands on a signature's line. The parser marks the ends of the signatures (`TokenMark::signature_end`), since it alone knows them, and the formatter picks the first by the order of the items, as the index does. `test_fmt.sh` compares which name each comment documents before and after, over every kind of declaration.
- **The order of comments.** As an end-of-line comment can pass one inside the block, the safety check compares comments without their order. Comments in a row at a line's end move together; apart, `} /* two */ // notes` needed a second run.
- **A doc statement and a declaration on one line** share the comment at its end. It stays with the doc statement, which does not compile without one, and the declaration loses it: accepted.
- **Continuation lines.** Their shift is measured from the first token or comment of the line the item started on. The plan's measure, that line's blanks, belongs to the comment when a comment over several lines ends there, and then each run moved the lines further.
- **Blank lines after an added `{`.** One above a comment between the head and the body is dropped at once; before, only the second run dropped it, in the old formatter too.
- **Smaller structure.** `spaced` gets the text of the next token from the re-lexed tokens, without a search.
- **The example of `std::posix::netdb`** reached 13 lines with its blank lines, and a module's example may have 12. It now shows `resolves` in place of `first_family`.
- **Line numbers in std's tests.** The tests that expect an abort name its line. Those numbers moved with the formatting, in eight files.
- **`test_api_docs.sh`** states how `gen_api.py` wraps an example, so its expected modules got the blank line of step 6 too.
- **What cannot join the `}`, `else` or `defer` before it**, as a comment line stands between, goes to the level of its item. `goes_on` tells both where a line starts and its column. The plan left it a continuation line, whose old column says nothing once the line it lined up with is split.
- **Size:** `src/` grew by 73 lines of code and 130 in all. The budget was raised to 80 and 130 for the rule on comments; the version before it took 49 and 85.
