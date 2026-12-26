# The editor index in sections — Implementation Plan

## Overview

The index of `cove check --index` is written and read in sections, one per file, each with a digest, so that the VS Code extension parses only what an edit changed.[^measured] A path is written once per section, and the facts of one place are one line. The change touches the writer (`src/sema/index.cpp`), the readers in C++ (`src/sema/query.cpp`, `src/sema/module_names.cpp`), JavaScript (`editors/vscode/index.js`) and Python (`tools/docs/gen_api.py`, the tests), and [docs/build/editor-index.md](../../docs/build/editor-index.md).

Budget: at most 250 added lines in `src/` and 250 in `editors/vscode/`, and fewer lines in total than before as the aim. Two wrong answers of the index are fixed first.

---

## Architecture Decisions

### The format

The first line is `index`, a tab and the format's number, `2`. Then come sections. A section starts with `section`, the path of the file its lines are about and its digest. `path` lines follow, the other files the section names, numbered from 2 in their order; the section's own file is 1. The lines of the section then write a number for a path, and no path at all for their own place:

```text
index|2
section|source/main.cove|8412870012345
path|source/geo.cove
use|6|17|1|variable|1|5|11|struct Point|read
use|6|19|3|method|2|14|9|int (const struct Point *)|call
```

The section without a path holds what is about no file: keywords, the word texts, the limits, the headers read, the modules an import could name.[^full-paths]

### A section is the same text while its facts are the same

The digest covers the section's path, its lines, its `path` lines and the text of a module's file. A reader that holds the parsed section of that path and digest keeps it. Three things in today's lines change without a change of facts, and go:

- **Type numbers.** `dot` and `member` lines number types over the whole program, so one new type in `main.cove` renumbers the types of every file. A type is named by the file that declares it and its spelling instead, with ` #2` after a spelling a second type of that file has. Its `member` and `shadowed` lines stand in that file's section.
- **The order of lines** never follows the address of a type or the order in which other files name a declaration.
- **Columns.** A column is in bytes. The extension needs UTF-16 units and gets them today from the text of each target's file, so a parsed section depends on other files' text. The index writes both where they differ, `12/10`.[^columns]

### The facts of a place are one line

A `place` line holds what is known of a name's place beyond its record, and replaces ten kinds: `span`, `doc`, `type`, `cdecl`, `callable`, `exported`, `qualifier`, `macrocall`, `untyped` and `designates`. Empty fields at the end of any line are left out. `number` stays a line of its own, as one place can declare several C names.

### One reader per language, one format

`each_index_line` in C++, `parseIndex` in JavaScript and `tools/docs/cove_index.py` in Python read the sections. The Python reader gives each fact as a row with its paths written out; the shell tests read those rows. The extension reads only format 2: at another first line it says that cove and the extension do not fit together and which of the two is older, and answers from no index.

### cove sends every section

The extension does not tell cove what it holds.[^sending]

---

## Ordered Implementation Steps

1. `src/sema/c_headers.cpp`: `has_effects` counts a `return`, and a `goto` to no label of the expansion. `src/sema/index.cpp`: the argument of a call that an object-like macro passes to a function-like one is `macro`. Tests in `tests/project/test_index.sh`, also for `__scoped_atomic_*`.
2. `src/sema/index.cpp`, `.h`: sections, `place` lines, types by file and spelling, both columns. `src/sema/query.cpp`, `src/sema/module_names.cpp`: read them with `each_index_line`. `tools/docs/cove_index.py`, `tools/docs/gen_api.py`, the tests that read index lines.
3. `editors/vscode/index.js`: `parseIndex` by sections, keeping those whose digest is held; `check.js`: the message for another format.
4. `docs/build/editor-index.md`, `architecture/`, `.agents/ssot/editor-index.md`.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/c_headers.cpp`, `src/sema/index.cpp`, `src/sema/index.h`, `src/sema/query.cpp`, `src/sema/module_names.cpp` |
| Create | `tools/docs/cove_index.py` |
| Modify | `tools/docs/gen_api.py`, the tests of `tests/project/` that read index lines |
| Modify | `editors/vscode/index.js`, `editors/vscode/check.js` and the readers of the merged kinds |
| Modify | `docs/build/editor-index.md`, `architecture/`, `.agents/ssot/editor-index.md` |

---

## Expected Behaviour

- After an edit inside a function of `main.cove`, the index differs from the one before in `main.cove`'s section alone. The first use of a type in the program also changes the section of the file that declares it, which holds its members, and for a generic instance the program's, which holds its spelling.
- Two runs on the same files print the same bytes.
- Every fact of the old index is in the new one: the rows of `tools/docs/cove_index.py` equal the old lines over tests/run, tests/diagnostics, tests/errors and std's tests, but for the type names.
- `cove query`'s answers stay the same. So do the extension's over the fixtures of `test_vscode`.
- The extension given an index of another format shows one message that names the older of the two, and no answer from it.

---

## Non-Goals

- No language server and no lasting process, a user decision.
- `cdocentry` and `spelling` stay kinds of their own: each has one reader.

---

## Notes

[^measured]: For a small program that imports `std::io`, one edit changes 2.4 KB of a 4.6 MB index, which the extension parses in 0.18 s. Paths are two thirds of the index (`research/compiler-review/editor.md`, findings 1 and 2).
[^full-paths]: Those lines name each path once, so a number would only add a line.
[^columns]: The other way, reading each target's file in the extension again, costs a read of hundreds of files per check, or a wrong column after an edit that keeps a line's length in bytes and changes its length in units.
[^sending]: cove has to make a section to know its digest, so only the pipe is saved; the measurements are in the Implementation Notes.

---

## Implementation Notes

- **Size over the budget.** `src/` has 731 lines added and 376 removed, `editors/vscode/` 323 and 242, against at most 250 each and a net decrease as the aim. In `src/`, about 190 lines are the sections, their numbers and the columns in UTF-16 units, 40 the types' names and 30 the reader that `cove query` and `ModuleNames` now share; most of the rest is every line that makes a line of the index, which changed. In the extension the reader is as long as before, and new are `Joined` and the message for another format.
- **Measured** after the move onto `feature/c-headers-parts` and against it, in a release build with warm caches. The extension's times are of `parseIndex` alone, the median of 3 runs, cove's the median of 5:

    | | std's tests before | after | a program importing `std::io` before | after |
    |---|---|---|---|---|
    | Size of the index | 36.3 MB | 11.1 MB | 4.83 MB | 1.26 MB |
    | Sections that an edit changed | all of it | 281 KB | all of it | 1.5 KB |
    | First parse | 666 ms | 366 ms | 103 ms | 58 ms |
    | Parse after an edit | 582 ms | 15 ms | 82 ms | 1.3 ms |
    | Heap of one index | 144 MB | 104 MB | 19.1 MB | 12.9 MB |

    `cove check --index --tests` of std's tests takes 4.43 G instructions against 4.29 G, 3 % more, for the digests and the facts by place, with the same peak, 194 MB. `cove query def Slice` takes 4.24 G against 4.21 G. `cove check` without `--index` is unchanged.
- **cove sends every section.** Leaving out those whose digest the extension holds would save only the writing and reading of at most 11 MB, and need an option and state on both sides. A reused section costs the extension no parsing.
- **The first design named a header once.** Two parses can name one header differently, `./shape.h` and `./sub/../shape.h`, and the audit found three wrong answers from it: the second section replaced the first, the members of a struct stood twice, and a held section was taken under another name. A type's key and the digest now hold the file as cove names it.
- **A fact that was missing.** The members of a C struct that only `member` lines named had no `cdecl` or `doc` line; they have one now.
- **Finding 10 of the review.** `list` searches the comments by position. Left: `words()` by the parser's marks, as it changes the parser and nothing in the format; the two tables of keywords in the extension, as another branch changes that file; `cprivate` lines, 1.4 MB of std's tests' index with file numbers.
- **`doc` lines stay their own**, so `place` replaces nine kinds, not ten. `feature/c-headers-parts`, onto which this branch moved, gives the struct members that one macro call makes one place, each with its own doc comment, and a `place` line holds one comment. A C name's `doc` line ends in its key, as a `number` line does. The `type` of a C member stands at its use, in that place's `place` line.
- **Compared with `feature/c-headers-parts`** over 598 test programs, std's tests, simdutf's and the test fixture: the same generated C and diagnostics, the same answers to 706 queries, and the extension reads the same. The rows differ in three ways, all in headers: more `cdecl` and more `doc` rows for the members above, and one `type` row where two parses of a header found the type in two places, the one the old extension took.
- **Known gaps**, in `.agents/ssot/editor-index.md`: columns after bytes that are not UTF-8, older than this plan, and a held section that keeps old lines when a file changes between cove's reading and the extension's and later returns to the same text.
- **Decided by the user**, 2026-12-26: the size is accepted; a computed `goto` in a macro counts as an effect, as Cove does not know its label; the extension refuses an index of another format and says which side is older.
- **Pending review:** the `doc` lines of their own, keyed for C names.
