# Documentation Writing Guide and Rationale Pilot — Implementation Plan

## Overview

This plan carries out steps 1 and 2 of [research/docs-readability.md](research/docs-readability.md) ("Scope and order"). It adds four things:

- `WRITING.md` at the repository root: the six rules, the rules per document, how to rewrite a page safely, and seven before-and-after pairs from the real documents. Its full text is in [Addendum: WRITING.md](#addendum-writingmd).
- One pointer sentence at the end of the user-documentation bullet of [CLAUDE.md:7](CLAUDE.md#L7).
- `tools/docs/prose_check.py`, a Python script that uses only the standard library. It lists the paragraphs over 150 words and the sentences over 40 words of each user document, as a worklist. With `--before OLD`, it also lists what a rewrite lost: each heading, code block, link target, code span and number of the old version that the new one lacks. A small test in `make test` pins both outputs.
- A rewrite of [docs/rationale.md](docs/rationale.md) as the pilot, in five documentation commits, so the user can review it section by section before the rest of the documents are planned.

The decisions are recorded in a new area file of `.agents/ssot/`, as CLAUDE.md requires for every decision.

**Start point.** The rewrite starts from `main` with the earlier branch stack merged: the tier 1 stack (ec27e642) and the slices stack (95e43e0a). The leftover branch `feature/bench-gaps` is a stale pre-rebase copy of that stack; its own two commits are on `main` as d02a992f and e45dab38, so it is no precondition.[^precondition]

**Budget:**

| Part | Budget |
| --- | --- |
| `tools/docs/prose_check.py` | at most **170** lines that are not blank and not comments (`grep -cvE '^\s*($\|#)'`, which counts docstrings), at most 230 lines in all. A prototype measured 154 and 206.[^prototype] |
| `WRITING.md` | at most 1,800 words (`wc -w`), none of its own paragraphs over 150 words |
| `docs/rationale.md` | `wc -w` at most 10% above the start point's; no paragraph over 150 words; at most 10 sentences over 40 words, each named in `## Implementation Notes` |
| `tests/run.sh`, `tests/docs/` | about 25 lines and four small files; tests, outside the budget |
| `CLAUDE.md`, `Dockerfile`, `.agents/ssot/` | one pointer sentence, two clauses, one comment phrase, one new area file of about 15 lines and one index line |

---

## Decisions Made by the User

Recorded as the user's, and in the new ssot file (step 4):

- **2026-12-08:** the user documentation is written plainly: one idea per sentence, subject and verb early, names instead of possessive chains, long paragraphs split, and lists or subheadings where a section covers several items. Any documentation text written or touched follows this.
- **2026-12-10:** the six rules of the research report are approved as written.
- **2026-12-10:** Claude rewrites the pages from `WRITING.md`, in the report's order. The rationale comes first, as the pilot, and the user reviews it before the rest. The spec comes last and keeps its exact meaning.
- **2026-12-10:** after the whole rewrite, `make test` will fail a paragraph above 150 words. Until then `tools/docs/prose_check.py` is only a worklist, and this plan does not add the limit to `make test`.
- **2026-12-10:** the guide never covers internal files: `CLAUDE.md` (except the one pointer), `ARCHITECTURE.md` and `.agents/ssot/`.

Everything else in this plan is a plan choice, open to change at the pilot's review.

---

## Architecture Decisions

### The guide sits at the root, beside ARCHITECTURE.md, and is written in full by this plan

`WRITING.md` goes at the repository root, as [ARCHITECTURE.md](ARCHITECTURE.md) does. MkDocs reads only `docs/` (`docs_dir` in [mkdocs.yml:8](mkdocs.yml#L8)), so the website does not publish it. The implementer copies the text of [Addendum: WRITING.md](#addendum-writingmd), checking each quoted "before" passage against the document it names.[^full-text]

### Rule 6 is read with one exception for single costs

The guide states the six rules verbatim, with "How std compares" made a link. Its "Applying the rules" list reads rule 6 this way: two or more benchmark figures go in a table, while a single cost the reader needs may stay in its sentence. A "Not chosen" bullet in the rationale keeps the one figure that decided it, in a short sentence of its own. This reading is a plan choice for the user to confirm at the pilot's review.[^rule-six]

### prose_check.py follows the repository's other Python tools

The script follows [tools/vscode/gen_grammar.py](tools/vscode/gen_grammar.py): the license header, a module docstring with a `Usage:` line, typed module-level constants, functions with Google-style docstrings, `sys.argv` read in `main()` with `sys.exit(USAGE)` on a wrong call, and no third-party import. Its regular expressions are typed constants with a comment each, as in [tools/mkdocs/hooks.py:23-31](tools/mkdocs/hooks.py#L23-L31). It is not executable and is run as `python3 tools/docs/prose_check.py`, as `gen_grammar.py` is. No Makefile target is added.[^no-target]

### What prose_check counts

The worklist reads each document as lines, with one rule per kind of line. A blockquote's `>` markers are removed from a line first, so a quoted line is read like any other:

- A line from a fence (` ``` ` after optional spaces) to the next fence is code, and is skipped.
- A blank line, a table row (`|` after optional spaces) and a heading (`#` at the start) are not prose. Each ends the current paragraph.
- A list item (`-`, `*`, `+` or `1.` and a space, after optional spaces) starts a new paragraph. Its marker is not a word.
- Any other line continues the current paragraph, or starts one.
- A word is a run of characters between spaces, after each link target `](…)` is removed, so `[How std compares](performance.md#results)` is three words.
- A sentence ends at `.`, `!` or `?`, optionally followed by `)`, then spaces, then a capital letter, `` ` ``, `*`, `[` or `(`. A sentence reports the line its paragraph starts on.

| Text | Paragraphs | Words | Sentences |
| --- | --- | --- | --- |
| `One two three. Four five six.` | 1 | 6 | 2 |
| `- A list item with [a link](x.md#y) here.` | 1 (marker dropped) | 7 | 1 |
| `**Why.** The rule holds.` | 1 | 4 | 1 (no break after `**`) |
| `See e.g. the spec.` | 1 | 4 | 1 (no capital after `e.g.`) |
| a fenced block, a table row, `## Heading` | 0 | 0 | 0 |

The limits are two named constants: `PARAGRAPH_LIMIT = 150`, the user's limit, and `SENTENCE_LIMIT = 40`, the length the research report counted.

### --before lists what a rewrite lost

`prose_check.py --before OLD NEW` compares two versions of one document and prints what `OLD` has that `NEW` lacks:

- **Headings and code blocks**, in order: each heading line, and each code block from its opening fence to its closing fence, must appear in `NEW` in the same order. New ones in between are allowed.
- **Link targets, code spans and numbers**, counted: each must appear in `NEW` at least as often as in `OLD`. They are read outside code blocks and headings, tables included, with link targets removed before code spans and numbers are found. A number is a run of digits with `.`, `,`, `:`, `/` or `-` between digit runs, so `2026-12-06`, `921062.50` and `100000` are one number each.

It exits 1 when anything is missing, and 0 with a line saying everything was kept. This gives the reviewer a mechanical proof that no figure, link or name went missing, which a reading of a 27,000-word diff cannot give.[^before-check]

### A small test in make test, inside check_profile

`make test` runs `prose_check.py` on two fixture documents and compares its output with committed files, in both modes. The check goes at the end of `check_profile` in [tests/run.sh](tests/run.sh), after the `fmt pow10 table` check ([tests/run.sh:485-490](tests/run.sh#L485-L490)), which already holds every Python check that is not a project test. This is a test of the tool, not the paragraph limit: it reads only `tests/docs/`, never the user documents.[^test]

### The rationale rewrite changes wording only

The rewrite keeps, in every section:

- every heading, word for word, so every anchor other pages link to stays (the README has 31 links to them and `docs/from-c.md` links `#the-standard-library` 39 times);
- every code block, byte for byte, in its place, so the whole-file `cove` blocks (28 at 95e43e0a) still compile under `make test` and the Cove and generated-C pairs (36) stay adjacent for the tab hook ([tools/mkdocs/hooks.py:25-27](tools/mkdocs/hooks.py#L25-L27));
- each section's opening (what the feature does, then `Rules: [spec …]`), and the labels **Why.**, **Cost.** and **Not chosen.** in that order;
- every claim, figure, link target and code span, which `--before` checks.

What changes: long sentences become several, possessive chains become names, passive sentences get Cove or the developer as the subject, and a **Why.** or **Cost.** over 150 words continues in further paragraphs. A "Not chosen" bullet keeps its shape, the option, a colon, then the reason, and a long reason continues in more sentences. When a sentence's meaning is unclear, the implementer keeps its words, splits it only where its clauses already break, and lists it in `## Implementation Notes` for the user.

### The standard library section gets a subheading per module group

"The standard library" is the one section that covers many items: its **Why.** is one paragraph of about 4,700 words and its **Cost.** one of about 1,600. The rewrite gives it `###` subheadings. The section's top keeps the module list, turned into a bulleted list, the example pair, and a short **Why.**, **Cost.** and **Not chosen.** for what applies to all of `std`. Each subsection then has its own **Why.**, a table of its benchmark figures where it has two or more, **Cost.** and **Not chosen.**, holding the sentences and bullets about its modules.

| Subheading | Modules and topics |
| --- | --- |
| Type names and the C library | `std::libc`, `std::types`, short type names |
| Errors | `std::error`, errors as values |
| Memory and arenas | `std::mem`, `Allocator`, `std::mem::arena` |
| Lists and slices | `std::list` (`List`, `SmallList`, `SegmentedList`), `std::slice` |
| Pools | `std::pool`, handles |
| Hashing and checksums | `std::hash`, rapidhash, SipHash, `std::hash::crc32` |
| Sorting | `std::sort`: `sort`, `sort_with`, `search_with`, `sort_stable` |
| Heaps and deques | `std::heap`, `std::deque` |
| Maps and sets | `std::map`, `std::set`, `std::ordered`, the map's group |
| Bit sets | `std::bitset` |
| Strings and text | `std::string` (`Str`, `String`, `find`, `rfind`, `find_any`, `compare`), `std::text` (`utf8`, `ascii`) |
| Numbers as text | `std::fmt`, formatting and parsing |
| Builders and writers | `string::Builder`, `string::Writer`, `printf` |
| Files and paths | `std::io`, `io::FileWriter`, paths, `std::fs` |
| The simdutf binding | `std::text::simdutf` |
| Element access and iteration | read-only accessors, `_mut` twins, walks |

A sentence or bullet about one module goes to that module's subsection. One about several modules, or about `std` as a whole, stays at the top. No subheading repeats a heading of the page, and none holds code or a colon, so its anchor is the same on GitHub and on the website.[^subsections]

A figures table has these columns, one row per comparison, every figure copied exactly as written:

| Work | std | Other | Measured in |
| --- | --- | --- | --- |
| `sort_stable`, 100000 random `int`s | 1190547.62 ns | Rust's `sort`: 1167943.62 ns | [How std compares](performance.md#results), default flags, each pair together |
| arena, binary trees | 5 to 12 times faster, 1.8 times less memory | `malloc` and `free` | research report `goose-performance`, 2026-11-21, Ryzen 9 7900 |

### Five documentation commits, one per group of sections

The commit standard asks for one documentation commit per functionality. This plan splits the rationale into five commits on purpose, so the user can review one group of sections at a time and compare it with the old text in `git show`:

| Commit | Sections |
| --- | --- |
| A | the title and introduction, Principles, Modules, Export lines, Methods and impl blocks, Const methods, Traits, Dot through pointers, Null-safe access, Composition, Must-use results, Multiple return values, Deferred statements |
| B | C headers, Checked names and calls, Conditional code, Macro calls, Checked macro calls, No macros of your own, Macros by place, Target files, Inlining, Named variadic parameters |
| C | String literals as Str, Arrays as slices, 128-bit integers, Vector types, Generics, Supported C, Syntax changes, Inner braces |
| D | Asserts, Tests, Mocks, Benchmarks, Exact parameters, Scripts, What Cove leaves out, for now |
| E | The standard library |

Each commit leaves the page whole and passing: code blocks never change, so every commit compiles the same examples.

### A new ssot area for documentation writing

`.agents/ssot/` has no area for the documentation, so this plan adds `.agents/ssot/docs-writing.md` and one line at the end of the index in [.agents/ssot/README.md:94](.agents/ssot/README.md#L94). CLAUDE.md imports that index, so every session sees the line. Recording the decisions there does not make the guide cover internal files: the guide itself never mentions them as subjects.

---

## Public API

```text
python3 tools/docs/prose_check.py [FILE ...]
    The worklist. With no FILE: README.md, docs/*.md and docs/std/*.md of the repository, in that order, each
    sorted, printed relative to the repository's root. Always exits 0, unless a FILE does not exist (exit 1 with
    "prose_check: no such file: FILE").

python3 tools/docs/prose_check.py --before OLD NEW
    What NEW lacks of OLD. Exits 1 when anything is missing, else 0. A wrong call exits with the usage text.
```

---

## Internal Structure

```python
ROOT: Path = Path(__file__).resolve().parents[2]
DOCUMENTS: tuple[str, ...] = ("README.md", "docs/*.md", "docs/std/*.md")
PARAGRAPH_LIMIT: int = 150  # the user's limit for make test once every page is rewritten (WRITING.md)
SENTENCE_LIMIT: int = 40  # the length research/docs-readability.md counted as too long
QUOTED_WORDS: int = 10  # enough of the text to find it in an editor, short enough for one line

FENCE = re.compile(r"^\s*```")
NOT_PROSE = re.compile(r"^\s*(?:$|\||#)")             # blank line, table row, heading
HEADING = re.compile(r"^#+ ")
LIST_ITEM = re.compile(r"^\s*(?:[-*+]|\d+\.)\s+")
QUOTE = re.compile(r"^\s*(?:>\s?)+")                   # removed from each line before anything else
LINK_TARGET = re.compile(r"\]\(([^)]*)\)")              # group 1 is the target
CODE_SPAN = re.compile(r"`[^`]+`")
NUMBER = re.compile(r"\d+(?:[.,:/-]\d+)*")
SENTENCE_END = re.compile(r"(?<=[.!?])\)?\s+(?=[A-Z`*\[(])")

@dataclass
class Text:          # a paragraph or a sentence
    line: int        # the line its paragraph starts on
    words: list[str]

def paragraphs(lines: list[str]) -> list[Text]: ...
def sentences(paragraph: Text) -> list[Text]: ...
def report(name: str, text: str) -> None: ...                   # the summary line and the worklist
def parts(text: str) -> tuple[list[str], list[tuple[int, str]], str]: ...
    # headings; code blocks with the line of their opening fence; the rest, outside code blocks and headings
def missing_in_order(old: list, new: list) -> list: ...        # items of old that new lacks in that order
def missing_counted(pattern: re.Pattern[str], old: str, new: str) -> list[tuple[str, int, int]]: ...
def compare(old: Path, new: Path) -> int: ...                   # prints the lost items; returns the exit status
def main() -> None: ...
    # first: signal.signal(signal.SIGPIPE, signal.SIG_DFL), so a reader such as `head` ends it quietly
```

`missing_in_order` walks `new` with one index: for each item of `old`, it searches `new` from the index on, and moves the index past the match, or records the item as missing and leaves the index where it was.

**Output.** The worklist prints, per document, one summary line, then the paragraphs over the limit and then the sentences over the limit, each longest first, and in document order among equals:

```text
docs/rationale.md: 24348 words; 450 paragraphs, 19 over 150 words, longest 4819 at line 1518; 886 sentences, 159 over 40 words
   1518  paragraph  4819 words  **Why.** The standard library follows one rule: a wrapper is …
   1520  paragraph  1698 words  **Cost.** None beyond the C call and the test of …
   1520  sentence    156 words  An integer's or pointer's hash is two XORs and a …
```

The summary line is `f"{name}: {words} words; {paragraphs} paragraphs, {long} over {PARAGRAPH_LIMIT} words, longest {n} at line {line}; {sentences} sentences, {long} over {SENTENCE_LIMIT} words"`. A worklist line is `f"  {line:5}  {kind:9}  {count:4} words  {first QUOTED_WORDS words} …"`. A document with no prose reports `longest 0 at line 0`.

`--before` prints `f"{new} lacks, of {old}:"`, then one line per missing item, `f"  {kind:<10}  {detail}"`, grouped in this order: `heading` (the heading line), `code block` (`line N: ` and the block's first line after its fence), `link`, `code span`, `number` (each followed by ` (B before, A after)`). Within a group, items keep the order of their first appearance in `OLD`. When nothing is missing it prints `f"{new} keeps every heading, code block, link, code span and number of {old}"`.

---

## Ordered Implementation Steps

1. **Check the start point.** Run `git -C /home/jika/cpp/covelang merge-base --is-ancestor 95e43e0a main` and expect success. Then save the start point's rationale outside the worktree: `git -C <worktree> show HEAD:docs/rationale.md > <scratch>/rationale-before.md`, and note `wc -w` of it.

2. **Write the test fixtures first** (test-first), in a new directory `tests/docs/`, exactly as in [Expected Behaviour](#expected-behaviour): `before.md`, `after.md`, `expected.txt` and `lost.txt`. They go into step 3's commit. Fixtures carry no license header (CLAUDE.md: test programs and fixtures carry none).

3. **Add the check and `prose_check.py`** (one tooling commit, "Add a prose checker for the user documents"):
    - In [tests/run.sh](tests/run.sh), at the end of `check_profile` after the `fmt pow10 table` check, add the three checks of [Expected Behaviour](#expected-behaviour), named `prose/worklist`, `prose/lost` and `prose/kept`, in the shape of the `profile/convert` check. Extend the function's comment: "Then std::fmt's table of powers of ten, also written by Python, and the documents' prose checker on its fixtures." Add to the header list, after the `tools/fmt/gen_pow10.py` line: `#   tools/docs/prose_check.py  with python3, must print tests/docs/expected.txt for before.md and after.md, lost.txt with --before, and keep everything of a file compared with itself`.
    - Run the three checks' commands by hand and see them fail, since the script does not exist yet.
    - Write `tools/docs/prose_check.py` per [Internal Structure](#internal-structure), with the license header of [tools/vscode/gen_grammar.py:1-3](tools/vscode/gen_grammar.py#L1-L3).
    - In [CLAUDE.md:17](CLAUDE.md#L17), after "with `python3`, `tools/fmt/gen_pow10.py` must write `lib/std/fmt/pow10.cove` as it is committed;", insert: "with `python3`, `tools/docs/prose_check.py` must print `tests/docs/expected.txt` for `tests/docs/before.md` and `after.md`, fail with `tests/docs/lost.txt` under `--before`, and keep everything of a file compared with itself;".
    - In [CLAUDE.md:22](CLAUDE.md#L22), change "the table check of `std::fmt`, cove-mcp's test" to "the table check of `std::fmt`, the prose checker's test, cove-mcp's test". In [Dockerfile:63](Dockerfile#L63), change "the check of std::fmt's generated table," to "the check of std::fmt's generated table, the prose checker's test,", rewrapping the comment at 120 columns.
    - Check: the three `prose/` checks pass; `grep -cvE '^\s*($|#)' tools/docs/prose_check.py` prints at most 170; `python3 tools/docs/prose_check.py docs/rationale.md | head -1` prints a summary line. Record it as the "before" numbers.

4. **Add the guide** (one tooling commit, "Add WRITING.md, the guide for writing the user documents"):
    - Create `WRITING.md` with the text of [Addendum: WRITING.md](#addendum-writingmd). For each "before" quote, open the named document and copy the passage exactly as it stands now. If it differs from the addendum, because a figure or a word changed since the plan was written, use the document's text and change the "after" to match its facts.
    - Append to the user-documentation bullet, [CLAUDE.md:7](CLAUDE.md#L7), after its last sentence: "Write and rewrite their prose by [WRITING.md](WRITING.md), the writing guide; `python3 tools/docs/prose_check.py` lists each document's longest paragraphs and sentences, and with `--before` what a rewrite lost."
    - Create `.agents/ssot/docs-writing.md` with the text of [Addendum: the ssot area](#addendum-the-ssot-area), and append to [.agents/ssot/README.md](.agents/ssot/README.md), after the `Const by default` line: `- [Documentation writing](docs-writing.md): WRITING.md's six rules for README.md, docs/ and docs/std/, never internal files; Claude rewrites page by page, the rationale first as the pilot, the spec last with its exact meaning; prose_check.py a worklist until then, after which make test fails a paragraph over 150 words.`
    - Check: `wc -w WRITING.md` at most 1,800; `python3 tools/docs/prose_check.py WRITING.md` lists no paragraph, and lists sentences only inside "before" quotes.

5. **Rewrite group A** of the rationale (documentation commit, "Rewrite the rationale's language sections in plain sentences"), per [The rationale rewrite changes wording only](#the-rationale-rewrite-changes-wording-only). Check after the edit:
    - `python3 tools/docs/prose_check.py --before <scratch>/rationale-before.md docs/rationale.md` prints the "keeps every" line;
    - `python3 tools/docs/prose_check.py docs/rationale.md` lists no paragraph and no sentence whose line falls in group A, other than sentences recorded for the notes;
    - the tab-pair count of [Verification](#verification) is unchanged.

6. **Rewrite group B** ("Rewrite the rationale's C interoperation sections in plain sentences"), with the checks of step 5.

7. **Rewrite group C** ("Rewrite the rationale's type and syntax sections in plain sentences"), with the checks of step 5.

8. **Rewrite group D** ("Rewrite the rationale's testing and scripting sections in plain sentences"), with the checks of step 5.

9. **Rewrite group E** ("Split the rationale's standard library section by module"), per [The standard library section gets a subheading per module group](#the-standard-library-section-gets-a-subheading-per-module-group), with the checks of step 5. Write the subsections in the table's order. Turn the module list into a bulleted list as WRITING.md's rule-5 pair shows.

10. **Verify the whole page** as [Verification](#verification) says, then record in `## Implementation Notes` (the bookkeeping commit): the before and after summary lines of `prose_check.py`, the `wc -w` before and after, each sentence over 40 words left with its reason, each `--before` item left with its reason (there should be none), and each sentence whose meaning was unclear.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Create | `tools/docs/prose_check.py` |
| Create | `tests/docs/before.md` |
| Create | `tests/docs/after.md` |
| Create | `tests/docs/expected.txt` |
| Create | `tests/docs/lost.txt` |
| Modify | `tests/run.sh` |
| Modify | `CLAUDE.md` |
| Modify | `Dockerfile` |
| Create | `WRITING.md` |
| Create | `.agents/ssot/docs-writing.md` |
| Modify | `.agents/ssot/README.md` |
| Modify | `docs/rationale.md` |

---

## Expected Behaviour

### The fixtures (unit-tested by `make test`)

`tests/docs/before.md` has these 18 lines, where line 10 is the sentence `One` followed by 39 times `word` and then `ends.` (41 words), then three times the sentence `Two` followed by 35 times `word` and then `ends.` (37 words each), separated by single spaces: 152 words in all.

~~~~text
# Fixture

## Kept

Cove checks names. It reads [the spec](spec.md#2-modules) first, in 37 ms.

- A list item with `code` and 0.61 ns.
- Another item, 0.61 ns too.

<line 10: the 152-word paragraph>

```cove
int x = 1;
```

| Work | Time |
| --- | --- |
| Sort | 921062.50 ns |
~~~~

`tests/docs/after.md` has 19 lines: `# Fixture`, blank, `## New`, blank, the same first paragraph with the link target `spec.md#3-impl-blocks-and-traits`, blank, the one item `- Two list items with `code` and 0.61 ns.`, blank, line 9 the `One` sentence and one `Two` sentence (78 words), blank, line 11 two `Two` sentences (74 words), blank, the code block with `int x = 2;`, blank, and the same three table lines. Write both files with a short Python one-off so the word counts are exact.

`tests/docs/expected.txt`, the output of `python3 tools/docs/prose_check.py tests/docs/before.md tests/docs/after.md`, exit 0:

```text
tests/docs/before.md: 176 words; 4 paragraphs, 1 over 150 words, longest 152 at line 10; 8 sentences, 1 over 40 words
     10  paragraph   152 words  One word word word word word word word word word …
     10  sentence     41 words  One word word word word word word word word word …
tests/docs/after.md: 171 words; 4 paragraphs, 0 over 150 words, longest 78 at line 9; 7 sentences, 1 over 40 words
      9  sentence     41 words  One word word word word word word word word word …
```

`tests/docs/lost.txt`, the output of `python3 tools/docs/prose_check.py --before tests/docs/before.md tests/docs/after.md`, exit 1. The `2` inside the lost link target is not a lost number, since targets are removed before numbers are counted; the second `0.61` is:

```text
tests/docs/after.md lacks, of tests/docs/before.md:
  heading     ## Kept
  code block  line 12: int x = 1;
  link        spec.md#2-modules (1 before, 0 after)
  number      0.61 (2 before, 1 after)
```

`python3 tools/docs/prose_check.py --before tests/docs/before.md tests/docs/before.md` exits 0 and prints exactly `tests/docs/before.md keeps every heading, code block, link, code span and number of tests/docs/before.md`.

These outputs were produced by a prototype of this design, so they agree with the rules above.

### The checks in tests/run.sh

```bash
    # The documents' prose checker (WRITING.md): its worklist of two fixtures, what the second lacks of the first,
    # and a file compared with itself.
    if python3 tools/docs/prose_check.py tests/docs/before.md tests/docs/after.md >"$work/prose" 2>"$work/stderr" &&
        diff "$work/prose" tests/docs/expected.txt >>"$work/stderr"; then
        report_pass prose/worklist
    else
        report_failure prose/worklist
    fi

    if ! python3 tools/docs/prose_check.py --before tests/docs/before.md tests/docs/after.md >"$work/prose" 2>"$work/stderr" &&
        diff "$work/prose" tests/docs/lost.txt >>"$work/stderr"; then
        report_pass prose/lost
    else
        report_failure prose/lost
    fi

    if python3 tools/docs/prose_check.py --before tests/docs/before.md tests/docs/before.md >"$work/prose" 2>"$work/stderr" &&
        grep -qxF 'tests/docs/before.md keeps every heading, code block, link, code span and number of tests/docs/before.md' "$work/prose"; then
        report_pass prose/kept
    else
        report_failure prose/kept
    fi
```

### Other cases (checked by hand in step 3)

| Call | Result |
| --- | --- |
| `prose_check.py` with no argument, from any directory | one summary line per document, `README.md` first, then `docs/build.md` … `docs/tour.md`, then `docs/std/README.md` … `docs/std/types.md`, paths relative to the root |
| `prose_check.py missing.md` | `prose_check: no such file: missing.md` on standard error, exit 1 |
| `prose_check.py --before a.md` (one file) | the usage text, exit 1 |

### The rationale (checked by review)

- **A long Why. splits by topic.** The Modules **Why.** (211 words) becomes three paragraphs: C's one namespace, the compiler-made prefix, the generated header and `static`; then the `_` names and the ban on `__`; then export lines and `import m { * };`, with its rule that the file's own names win.
- **A long Not chosen bullet keeps its shape.** "Holding `*` to a list's rules, where every clash is an error at the import: a new export in a module would break every file that imports it with `*` and declares or imports that name, used or not." becomes "Holding `*` to a list's rules, where every clash is an error at the import: a new export in a module would then break every file that imports the module with `*` and declares or imports that name. Such a file would break whether it uses the name or not."
- **Benchmark figures move into a table.** The `sort_stable` sentence becomes the table of WRITING.md's rule-6 pair, under the Sorting subsection, with the prototype's figures on records and strings in a second row group or a sentence of their own.
- **Pairs stay pairs.** Nothing is written between a ` ```cove ` block and the ` ```c ` block that follows it.

---

## Verification

Run from the worktree, with `<scratch>/rationale-before.md` from step 1.

- **The tool and its test:** `make test` through the guarded runner (the implementer is told how), with every check passing, including `prose/worklist`, `prose/lost`, `prose/kept` and every `docs/rationale.md:<line>` whole-file check.
- **Nothing lost:** `python3 tools/docs/prose_check.py --before <scratch>/rationale-before.md docs/rationale.md` exits 0.
- **Lengths:** `python3 tools/docs/prose_check.py docs/rationale.md | head -1` reports `0 over 150 words` for paragraphs and at most 10 sentences over 40 words. `wc -w docs/rationale.md` is at most 1.10 times `wc -w <scratch>/rationale-before.md`.
- **Tab pairs:** this count is the same for both files (36 at 95e43e0a):

    ```sh
    pairs() { awk 'p2 == "```" && p1 == "```c" && /^\/\/ generated C, abridged/ { n++ } { p2 = p1; p1 = $0 } END { print n + 0 }' "$1"; }
    pairs <scratch>/rationale-before.md; pairs docs/rationale.md
    ```

- **The website:** `make docs` succeeds (it runs `mkdocs build --strict`, so a broken anchor fails it), and `grep -o 'class="tabbed-set' build/site/rationale/index.html | wc -l` prints the pair count.
- **Headings:** `diff <(grep '^## ' <scratch>/rationale-before.md) <(grep '^## ' docs/rationale.md)` prints nothing, and `grep '^### ' docs/rationale.md` prints the 16 subheadings of the table, in its order.
- **Budgets:** `grep -cvE '^\s*($|#)' tools/docs/prose_check.py` at most 170, `wc -l` at most 230; `wc -w WRITING.md` at most 1,800.
- **Review:** `git show <commit>` for each of the five rewrite commits reads as the same content in plainer words.

---

## Documentation Impact

- `docs/rationale.md` is the only user document that changes. No other page's links change, since every heading keeps its anchor.
- `CLAUDE.md` gets the pointer sentence and the `make test` and Dockerfile clauses; `tests/run.sh` its header line; `Dockerfile` one comment phrase.
- `.agents/ssot/docs-writing.md` and its index line record the decisions.
- `ARCHITECTURE.md` is unchanged: no compiler stage changes.

---

## Potential Challenges

- **A rewrite that changes a meaning.** Keep the words of any sentence you cannot restate exactly, split only at its existing clause breaks, and list it in the notes.
- **Python-Markdown is stricter than GitHub.** Put a blank line before every list and table, and indent a table inside a list item by four spaces; the hook warns about a list run into a paragraph, and `--strict` fails on it.
- **A subheading that repeats a heading.** MkDocs would add `_1` to its anchor and GitHub `-1`, so links would differ; the table's names are unique on the page.
- **Text between a pair.** A sentence written between a ` ```cove ` block and its ` ```c ` block breaks the tab pair silently on GitHub and visibly on the site; the pair count check catches it.
- **main changes the rationale during the work.** Rebase, apply the other change to the rewritten wording, save the new start point's rationale again and rerun `--before` against it.
- **A figure that appears twice.** `--before` counts occurrences, so merging two mentions of one figure shows as lost; keep both, or record why in the notes.

---

## Critical Files

- [research/docs-readability.md](research/docs-readability.md): the six rules, the rules per document and the order.
- [docs/rationale.md](docs/rationale.md): the pilot page.
- [tools/vscode/gen_grammar.py](tools/vscode/gen_grammar.py): the precedent for the script's shape.
- [tools/mkdocs/hooks.py](tools/mkdocs/hooks.py): the tab pairs (`PAIR`) and the list warning (`MERGED_LIST`) the rewrite must not break.
- [tests/run.sh](tests/run.sh): `check_profile` and `check_doc`.
- [CLAUDE.md](CLAUDE.md): the documentation rules (fence languages, whole-file blocks, Python-Markdown indentation) and the test list.
- [mkdocs.yml](mkdocs.yml): the slugify setting that makes anchors match GitHub's.

---

## Non-Goals

- **The other pages.** The tour, From C to Cove, build.md, editors.md, performance.md, profiling.md, the README and the std pages are follow-up plans, written after the user reviews the pilot and adjusts the guide.
- **The spec.** Its own plan, last, keeping every rule's exact meaning.
- **The limit in make test.** The plan that ends the rewrite makes `make test` fail a paragraph over 150 words, by the user's decision.
- **Internal files.** `CLAUDE.md` beyond its pointer and test clauses, `ARCHITECTURE.md`, `NOTES.md` and `.agents/ssot/` keep their style.
- **Retargeting From C to Cove's 39 links** from `#the-standard-library` to the new subsections: the From C to Cove rewrite does it; the links stay correct meanwhile.
- **Internal names in the rationale,** such as `macro_at` and plan names given as sources: they are claims the pilot keeps; whether user documents should name them is a question for the review.

---

## Addendum: WRITING.md

The file's full text follows, between the two rules of `~` (which are not part of it).

~~~~markdown
# Writing Cove's documentation

This guide is for anyone who writes or rewrites Cove's user documentation: `README.md`, the pages in `docs/` and the standard library pages in `docs/std/`.

The documents are accurate, but often hard to read. A reader should understand each sentence on the first pass. Every rule below serves that goal, and none of them may cost accuracy.

## The six rules

1. One idea per sentence. A sentence that needs "and" to join a second claim becomes two sentences.
2. Subject and verb early. The reader should know who does what within the first few words.
3. Name things instead of chaining possessives. "The definition its module's C file leaves" becomes "what the module's C headers define".
4. Active voice, with Cove or the developer as the subject.
5. Short paragraphs. A paragraph makes one point; a section that covers several modules or measurements uses a list or subheadings.
6. Numbers in tables. Benchmark figures go in a table, or in [How std compares](docs/performance.md) with a link, not inside a sentence.

## Applying the rules

- Most sentences fit in 25 words. A sentence over 40 words almost always holds two ideas.
- A paragraph has at most 150 words. Once every page is rewritten, `make test` will fail a longer one.
- Keep the exact terms. Plain wording replaces a chain of clauses, never a precise name such as `Str`, lvalue or monomorphization.
- A sentence that names more than three things, each with a clause of its own, becomes a list.
- A benchmark figure is a measured time, size or ratio set against another implementation or an earlier version. Two or more of them go in a table that says where they were measured. A single cost that the reader needs to judge a feature may stay in its sentence: "Reading headers takes about 37 ms for `std::libc`."
- For the website, put a blank line before every list and table, and indent anything inside a list item by four spaces.

## Rules per document

- The tour and From C to Cove speak to the reader as "you".
- The rationale keeps its sections (what, Cove beside its C, why, cost, not chosen), with a list wherever a section covers several items. A **Why.** or **Cost.** longer than 150 words continues in more paragraphs. A section that covers several modules gets a subheading for each module or group.
- The spec stays normative, but states one rule per sentence.
- The std pages lead with a working example, then tables of names.
- The other pages follow the six rules.

## Rewriting a page

A rewrite changes how a page says things, never what it says.

- Keep every claim, figure, link and code span. `python3 tools/docs/prose_check.py --before OLD PAGE` lists each heading, code block, link target, code span and number of the old version that the page lacks.
- Keep every heading as it is, since other pages link to its anchor. A new subheading must not repeat a heading of its page.
- Leave code blocks as they are. A Cove block directly followed by its generated C stays that way: the website shows the pair as two tabs.
- When a sentence's meaning is unclear, keep its words and split it only where its clauses already break. List it for the reviewer rather than guess.
- Rewrite a long page in sections, one commit each, so that a reviewer can compare before and after.
- `python3 tools/docs/prose_check.py PAGE` gives the worklist: the paragraphs over 150 words and the sentences over 40, longest first.
- Check the result with `make test`, which compiles the page's whole-file examples, and `make docs`, which fails on a broken link or anchor.
- In the spec, every changed sentence keeps its exact meaning.

## Before and after

These pairs come from the documents as they stood when this guide was written.

### One idea per sentence

From the rationale, Macros by place:

> A macro means the definition its module's C file leaves, the same in the module's `.c` and in the headers Cove prints for it, and the code other modules read gets its module's definitions back around it.

After:

> A macro in a module's code means the definition that the module's C headers leave: the last one, if a header defines it again. Cove keeps that meaning wherever the code ends up: in the module's `.c` file, in the headers Cove writes for it, and in code that other modules compile, such as a copy of a generic function. Where another module defines the macro differently, Cove puts the original definition back around that code.

### Subject and verb early

From Building Cove programs, on warnings for C names. The verb, "never warn", came after 60 words:

> Names Cove leaves to the C compiler without a declaration (those a header the module cannot see declares, the arguments a function-like macro does not look up, and the names the C compiler confirms, such as `__builtin_expect`, [spec 2.4](docs/spec.md#24-c-headers-and-the-preprocessor)), names on lines an `#if` skips, which Cove does not read, C struct tags and members, attributes and the names inside a macro's expansion never warn.

After:

> These names never warn:
>
> - names on lines that an `#if` skips, which Cove does not read;
> - C struct tags and members;
> - attributes;
> - the names inside a macro's expansion;
> - names that Cove leaves to the C compiler without a declaration ([spec 2.4](docs/spec.md#24-c-headers-and-the-preprocessor)):
>     - those that a header the module cannot see declares;
>     - the arguments that a function-like macro does not look up;
>     - the names that the C compiler confirms, such as `__builtin_expect`.

### Name things instead of chaining possessives

From the rationale, Macros by place:

> One record per macro, typed as the headers leave it, and one lookup of it, `macro_at`, answer every question alike, and with the definition's text a guard can write each piece's macros back.

After:

> Cove keeps one record per macro, with the type the headers leave it. One lookup, `macro_at`, reads that record, so every question about the macro gets the same answer. The record holds the definition's text, so a guard can write back the macros of each piece of code.

### Active voice

From Editors and debugging, on changing a signature:

> A new parameter's value is inserted as written at every call, where its names may mean something else; an unknown name in it, or a call that then has the wrong number of arguments, is reported by the check that refuses the change.

After:

> Cove inserts the new parameter's value as written at every call, where its names may mean something else. If the value holds an unknown name, or a call then has the wrong number of arguments, the check reports it and refuses the change.

### Short paragraphs and lists

From the rationale, The standard library, abridged:

> `std` has `std::libc`, the C standard library, `std::types`, the type names and their limits with names for vector types, `std::io`, files and streams as methods on `FILE`, `std::fs`, the file system by path, … and `std::bench`, what benchmarks call.

After:

> `std` has these modules, each documented in [the reference](docs/std/README.md):
>
> - `std::libc`: the C standard library.
> - `std::types`: the type names and their limits, with names for vector types.
> - `std::io`: files and streams, as methods on `FILE`.
> - `std::fs`: the file system, by path.
> - …
> - `std::bench`: what benchmarks call.

### Numbers in tables

From the rationale, The standard library:

> At default flags in [How std compares](docs/performance.md#results), it sorts 100000 random `int`s in 1190547.62 ns against Rust's `sort`'s 1167943.62, in 1190919.88 ns against C++'s `std::stable_sort`'s 2485615.00 and in 1156424.69 ns against `qsort`'s 6605728.50, each pair measured together; …

After:

> [How std compares](docs/performance.md#results) times `sort_stable` on 100000 random `int`s against three other sorts, each pair together, at default flags:
>
> | Compared with | `sort_stable` | The other sort |
> | --- | --- | --- |
> | Rust's `sort` | 1190547.62 ns | 1167943.62 ns |
> | C++'s `std::stable_sort` | 1190919.88 ns | 2485615.00 ns |
> | `qsort` | 1156424.69 ns | 6605728.50 ns |

### One rule per sentence in the spec

From the spec, 2.1:

> An `import` after an export line is a compile error, `imports come before export lines`, and so is an `import` after any other token, `imports must come before all declarations and preprocessor lines`, and an export line after any other token, `export lines come right after the imports, before any declaration or preprocessor line`.

After:

> Each of these placements is a compile error, with its own message:
>
> - An `import` after an export line: `imports come before export lines`.
> - An `import` after any other token: `imports must come before all declarations and preprocessor lines`.
> - An export line after any other token: `export lines come right after the imports, before any declaration or preprocessor line`.
~~~~

---

## Addendum: the ssot area

The full text of `.agents/ssot/docs-writing.md`:

~~~~markdown
# Documentation writing

WRITING.md's six rules for README.md, docs/ and docs/std/, never internal files; Claude rewrites the pages, the rationale first as the pilot and the spec last; prose_check.py a worklist until the rewrite ends, then make test fails a paragraph over 150 words.

## Decisions

Plain documentation (user decision, 2026-12-08): the user documentation is written plainly: one idea per sentence, subject and verb early, names instead of possessive chains, long paragraphs split, and lists or subheadings where a section covers several items; any documentation text written or touched follows this.

The writing guide (user decisions, 2026-12-10, on research/docs-readability.md): the report's six rules are approved as written, in `WRITING.md` at the repository root, which CLAUDE.md points to; Claude rewrites the pages from `WRITING.md` in the report's order, the rationale first as the pilot, which the user reviews before the rest, and the spec last, keeping its exact meaning; after the whole rewrite `make test` fails a paragraph above 150 words, and until then `tools/docs/prose_check.py` is only a worklist; the guide never covers the internal files, `CLAUDE.md` (except its pointer), `ARCHITECTURE.md` and `.agents/ssot/`.

## Plan choices

Plan choices of `plans/implemented/docs-writing-guide-pilot.md`, not the user's and open to change: rule 6 read as two or more benchmark figures in a table, a single cost allowed in its sentence, and a rationale "Not chosen" bullet keeping the figure that decided it; prose_check's measure of paragraphs, sentences and words, and its `--before` check of headings, code blocks, link targets, code spans and numbers; its test in `make test` on fixtures in `tests/docs/`; the rationale's standard library section split into sixteen subsections, each with its Why, figures table, Cost and Not chosen; the rationale rewrite committed in five groups of sections.
~~~~

---

## Notes

[^precondition]: `git diff --stat main...feature/bench-gaps` measures from an old merge base, so it shows the whole pre-rebase stack as new; `git cherry -v main feature/bench-gaps` and the history of `docs/performance.md` show that the branch's own commits, e20d0d25 and 5f60820b, are on `main` as d02a992f and e45dab38. `plans/generated-c-compile-fixes.md` says it changes no rationale text, so it may merge in any order with this plan.

[^prototype]: A prototype of the script with both modes, written while planning, had 206 lines, 154 of them neither blank nor comments, and 116 lines of code without docstrings. It produced every output in Expected Behaviour, and these numbers for `docs/rationale.md` at 95e43e0a: 24,348 words, 450 paragraphs, 19 over 150 words, the longest 4,819 at line 1518 (the standard library's **Why.**), 886 sentences, 159 over 40 words. On `feature/bench-gaps`' version: the longest 4,659 at line 1444, 18 paragraphs over 150 and 151 sentences over 40. The research report counted 744 sentences and 77 over 40 with a rougher script, and a longest paragraph of 2,093 words, before the stack grew the section.

[^full-text]: The guide's wording is its substance: the six rules are the user's, word for word, and the pairs teach the style better than rules, as the report says. Leaving the text to the implementer would leave every sentence of it to judgement. Each "after" was checked against its source: the macros pair against spec 2.4 and 8.5 (the copy's prototype and definition get the macros its generic's module has, each undefined and defined again where the reading module has another), the spec pair keeps each placement's message, and the table pair adds no claim the sentence did not make.

[^rule-six]: Read strictly, rule 6 would put a table under every cost sentence that holds one figure, such as "about 37 ms for `std::libc`", and under many of the standard library's hundred "Not chosen" bullets. That would make the pages harder to read, which defeats the rule's purpose. The report's own example of the problem is "dated benchmark figures" mixed into reasons, which the tables answer. The pilot shows the reading in practice, so the user can tighten it at the review.

[^no-target]: A `make prose` target would add a Makefile rule for a command of one line that needs no build. `gen_grammar.py` has a target because `make vscode` depends on its output; this script's output is read by a person.

[^before-check]: The brief asks that every technical claim, cost figure, measurement and link stays. A reviewer reading a rewrite of 27,000 words can check claims, but cannot reliably notice that one of about 1,000 numbers disappeared. Counting occurrences, rather than checking that each value appears somewhere, catches a figure that appeared twice and now appears once, which happens when two sentences that quote the same value are merged. The same check serves the follow-up rewrites, the spec's above all. Headings are compared in order because their text makes the anchors other pages link to. Code blocks are compared in order because `make test` compiles the whole-file ones into one directory per document in order. A rejected alternative was a shell recipe in WRITING.md with `grep -o` and `comm`: it cannot tell code blocks from prose without reimplementing the fence rule, and each rewrite would retype it.

[^test]: CLAUDE.md's test standard and the implement workflow's test-first rule both ask for a test of new behaviour, and the `--before` check is what proves the rewrite kept every figure, so a silent fault in it would give the user wrong information. The fixtures are small and the check costs a few milliseconds. The user's decision keeps the 150-word limit out of `make test` until the rewrite ends; this test never reads a user document, so it does not bring the limit in early. `check_profile` already holds the generator check of `std::fmt`, which is not about profiling either; a new `start_check` function for three lines would be a second home for the same kind of check.

[^subsections]: The section's two paragraphs cover sixteen topics, and rule 5 asks for a list or subheadings. Subheadings keep the rationale's layout of Why, Cost and Not chosen inside each, so a reader looking for why `std::map` has no seed finds it under Maps and sets beside the map's costs, instead of in a list of a hundred bullets. Code and colons are left out of the subheadings because GitHub and the website's slugify drop punctuation differently around them; plain words give the same anchor on both (`mkdocs.yml` sets `pymdownx.slugs.slugify` to match GitHub).

---

## Implementation Notes

**Numbers.** `prose_check.py` measures 164 lines that are neither blank nor comments and 230 in all. On `docs/rationale.md` it printed, before and after the rewrite:

```text
docs/rationale.md: 24348 words; 450 paragraphs, 19 over 150 words, longest 4819 at line 1518; 886 sentences, 159 over 40 words
docs/rationale.md: 23484 words; 648 paragraphs, 0 over 150 words, longest 147 at line 242; 1453 sentences, 0 over 40 words
```

`wc -w docs/rationale.md` went from 27,716 to 29,359, 5.9% more; most of the growth is the table pipes of the standard library section, whose prose fell by about 1,300 words. `wc -w WRITING.md` is 1,545. No sentence over 40 words is left. `--before` against the start point's rationale lists one item, `` `-E` (3 before, 2 after) ``, the claim corrected below.

**WRITING.md's rule-6 pair.** `docs/rationale.md` at 6317ebc4 holds newer `sort_stable` figures than the addendum quotes: 1215421.94 ns against Rust's 1195447.19, 1218679.50 against C++'s 2550238.25, and 1210925.75 against `qsort`'s 6980520.00. The guide's "before" quote and its table use these, as step 4 says. Every other quote matches its document.

**Tab pairs (outside the plan, at the user's request).** The awk count of Verification gave 36 for both files, but the website had 28 tab sets, also at the start point: eight pairs open their C block with `// generated C, abridged` followed by more text on the same line (such as `, without -DFAST`), which the hook's `PAIR` pattern did not match. `PAIR` in `tools/mkdocs/hooks.py` now takes any text after "abridged" on that line, in a tooling commit of its own. `mkdocs build --strict` gives 36 tab sets on the rationale's page; no other page had a tab set before or has one now (README.md's one `// generated C, abridged` block follows a blank line, so it is no pair).

**Sentence starts outside ASCII (the user's answer 5).** `SENTENCE_END` took a capital from `A` to `Z` only, so a sentence starting with `Ż` joined the one before it. A sentence now starts after an end wherever `str.isupper` holds for the next character, or it is one of `` ` ``, `*`, `[` and `(` (`SENTENCE_START`). The fixtures end their quoted paragraph with "Żmij too.", which the old pattern fails. The std::fmt **Why.** says "Żmij takes" again. The script stays at 164 lines of code and 230 in all, its module docstring one line shorter.

**Sentences the review found unclear, settled from their context (the user's answer 2):**

- Modules, the clash list: "as the compiler would report a clash" meant "because". It now says the C compiler would report a clash at a line of a generated header, which the developer never wrote, so Cove checks the names first.
- Macros by place, **Cost.**: the guard's effect, from spec 8.5's copy rule (`docs/spec.md:1434`, each macro "undefined and defined again around them where the module has another, and the file's own restored after"). It now says each C file that reads the piece sees its macros as the piece's module does, and gets its own definitions back after it.
- No macros of your own, Not chosen: read against the section's **Why.** (a file's own macros needed rules of Cove's own). It now says Cove prints the C in its own order, so local macros would need rules for where each takes effect, and those rules would buy only what Cove's declarations give.
- Supported C, **Cost.**: "where an enum constant names it" is the warning's fix, from `src/sema/check_constant.cpp:378-380` ("name the length with an enum constant, as 'enum { N = … };', which the C compiler checks").
- Builders and writers: the fast paths test the heap bit and expect the inline layout (`__builtin_expect`), as the footnote `own-layout` of `plans/implemented/std-string-builder.md` says; a builder's text is usually longer, so a builder that wrapped a `String` was slower.

While there, two sentences of Conditional code and Macros by place that read oddly were reworded: "Cove reads, once per macro, how the macro's expansion uses each argument" and "Cove keeps one record per macro, typed by the definition the headers leave".

**Readings the rewrite chose, for review.**

- Lists and slices: "Its capacity is a type argument read with `sizeof`" stood after the `SegmentedList` sentences; it now follows `SmallList`, whose capacity it describes.
- Builders and writers: the 1.5 times faster long-string build came from two changes together, now "With both changes, …".
- Two standard library tables compare no other library, the header read times and the first `cove check` times, so they have two columns instead of the plan's four. Sorting has the plan's four-column table for `sort` and `sort_with`, and WRITING.md's rule-6 table for `sort_stable`.
- Figures by context (the user's answer 1, now rule 6 of WRITING.md and a decision in `.agents/ssot/docs-writing.md`): a table where the reader compares several figures across items or implementations, a sentence where one or two figures back a single point. The cases the reviews raised, judged that way (every other sentence with figures holds one or two for one point and stays):
    - tables: Sorting's `sort_stable` against three sorts; the bit-set walk, two forms at two flag sets; and the `FileWriter` drain's Not chosen bullet, three drains compared, now a table inside the bullet;
    - sentences, one or two figures for one point: the builder that wrapped a `String` (1.63 to 1.71 times slower) and `append`'s 1.5 times; `ascii::equals_ignore_case`'s 0.06; a path's copy, about 6 ns; eight writes by `fwrite` against `fputs` (46.28 against 48.98 ns); descriptors reading whole files 19 to 26% faster than stdio; the pools' 2.4 and 1.26 times, two conditions of one finding; `str::from_utf8`'s two levels, which explain one reading; Scripts' 20 against 90 ms; Numbers as text's rounded 0.5 against 1.0 µs, which backs the exact path's cost; the map walk's 0.64 against 1.70; and the Not chosen bullets of `SmallList`'s capacity (1.76), `find_any`'s tables (41 against 10 cycles), the keyed `string::sort` (2.3 and 0.86), fast_float's comparison (0.85 against 0.63), the big-integer division (4.4 against 1.0), the buffer in `Writer` and `printf` on `Writer`, the heap copy of a path (10.8 against 5.6) and `io::printf` (37.67 against 73.54).
- Placement: the `FileWriter` buffer sentence, the `inline` sentence that explains the example and the bullet against a profile key for run-time SIMD stay at the section's top; end of file as an error is under Files and paths; the bit-set walk bullet is under Bit sets. Bit sets has no **Why.** and Type names and the C library no **Cost.**, since the old section had no sentence for them.

**Claims corrected (the user's answer 4),** in a documentation commit of their own, after the rewrite's five:

- Conditional code's **Cost.** said "One run of the compiler with `-E`". `decide_conditionals` (`src/backend/c_probe.cpp:253`) asks `HeaderReader::kept_lines` (`src/sema/c_headers.cpp:3887-3897`), one libclang parse with `CXTranslationUnit_SkipFunctionBodies` and the detailed preprocessing record, for each module whose own preprocessor lines hold a conditional or an `#error` (`src/backend/c_probe.h:29-33`), and stops after reporting libclang's errors. The **Cost.** now says that, and "A build cannot go on without that compiler" became "When libclang cannot parse the file, the build stops at libclang's errors". This is the `-E` that `--before` lists.
- Target files' **Why.** said Cove reads declarations before the preprocessor runs. Cove reads only the lines libclang keeps (`src/backend/c_probe.h:29-33`), but imports must come before all preprocessor lines (`docs/spec.md:49`), so only an `import c` line cannot be conditional. The **Why.** and the `#if` Not chosen bullet now say that.
- CRC-32's **Cost.** exempted builds with VPCLMULQDQ and AVX-512 from all three x86-64 costs. `fold_kind` (`lib/std/hash/crc32.x86_64.cove:75-89`) makes the fold a constant in such a build, so the per-call test and libgcc's `__cpu_indicator_init` go, but the fold still runs its carry-less multiplies (`fold_512`, from line 235). The multiplies are now the fold's own cost, and the exemption covers the two costs of choosing at run time.

**The checker's fixtures.** The plan fixed `tests/docs/before.md` and `after.md` exactly, and those cases left most of the checker's rules unpinned. Round 1 of the audit found that a regression in quote stripping, the sentence rules, indented fences, dates or lost code spans would go unnoticed. Both fixtures now end with a blockquoted paragraph (`**Why.**`, `e.g.`, a `.)` break, a sentence starting with `*`, a code span the second file drops and a date it changes) and a list item holding an indented fence. `expected.txt` and `lost.txt` were derived by hand from the plan's rules first; each of those rules, broken on purpose in a copy of the script, now fails a check.

**Audit fixes.** Round 1 found eight sentences whose meaning the rewrite had changed, each where a split gave a clause a new subject or pronoun or dropped a connective ("so", "but", "because", "none of which"). Each is restored to the old sentence's meaning: the markers declared as values or types of structs of their own, `c_visibility` no longer a consequence of the imports, the benchmark (not its inner loop) calling `next()`, clang removing the compares and the call, both `make` readings marked high, "in the same measurements" covering the keyed sort's figures, fast_float's comparison contrasted again, and the CRC-32 exemption covering all three costs. The same pass restored the connective or scope in ten other sentences the review listed: Modules' attribute exception, Methods' `static`, Traits' one impl per type, the shared types header, the macro cache's two triggers, Syntax changes' rejected member macro, the slice's hand-written length, the inline parameter's copies, the arena's release `assert`s and `append`'s terminator. The invariant: a rewritten sentence keeps the old one's subject, scope and connectives; `--before` cannot check this, so the review compares the sentences.
