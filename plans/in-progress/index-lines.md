# Index lines from values — Implementation Plan

## Overview

Section 2.4 (its first paragraph) and the second point of 2.5 of [the second compiler review](../../research/compiler-review.md), with findings 3, 6 and 9 of its `data-structures.md`, 4 and 5 of `memory.md` and 7 and 9 of `editor.md`: the editor index is made from values instead of strings, `cove query` holds it once, and two facts kept in the form of an output line become values. Budget: at most 260 added lines in `src/`, code, comments and blank lines, and fewer lines in total than before. The index keeps its format and its lines.

## Architecture Decisions

### One way to write a line

`Indexer` writes every line by one of two functions, which take the line's kind and its fields: `write` sends the line on at once, `keep` keeps it for the sorted part. A field is a text, a number, a yes or no (`1` or `0`), a place in a file (`Target`: file, line and column, three fields) or a place on a known file (`Spot`: line and column, two fields). `append_fields` puts the tabs between them.

| Call | Line |
|---|---|
| `keep("impl", at, target_of(trait), type)` | `impl`, then three places of three fields each |
| `write("dot", file, spot_of(at), number)` | `dot`, the file, the line, the column, the number |

A `Target` is compared and ordered by value. The kept lines lie one after another in blocks that never move, and the lines to sort are views of them.

### A C declaration's lines once

`Indexer::_c_written` holds the address of each `CName` and `CPlace` whose lines are kept. A second use of one gets its target only.

### The kinds a query reads

`query_reads` in `src/sema/query.h` says whether `cove query` reads a kind. `Program::index_for_query`, which the driver sets as it sets `index_entry_only`, makes `write` and `keep` leave out every other kind, and the passes that make only such lines do not run.

### The query's child and parent

The child streams its index to its results file, then the diagnostics it held back, then a last line with the error count and the index's size, which it knows only at the end. The parent reads each file once, and `Place`, `Record` and the rest of `Index` hold views of those texts.

### Two values

- `Program::enumerator_values` holds a `std::variant`: the value, or why Cove cannot tell it. The index formats it and the fixes compare it.
- What an expression itself does is `own_effect` in `src/sema/index.h`: nothing, an effect, or untold. The index's `item` lines and the extract query's `evaluation` read it.

### What libclang does not show is read in `has_effects`

libclang has no cursor kind for `va_arg` and clang's atomic operations, only `CXCursor_UnexposedExpr`, but the token the cursor starts at names them, also through macros and `##`.[^token] `has_effects` reads that token, so `CName::effects` and `MacroAnswer::effects` are right where they are recorded, and `hides_effect`, which looked at every name a macro reaches, goes. Inline variable still counts every macro call as acting, a choice the user accepted (`.agents/ssot/editor-refactoring.md`).

## Ordered Implementation Steps

1. `src/sema/c_headers.cpp`, `.h`: `has_effects`, and `hides_effect` removed. `src/sema/index.cpp`, `.h`, `src/sema/extract.cpp`: `own_effect`, one `called_macro`. Tests in `tests/project/test_index.sh`.
2. `src/program.h`, `src/sema/check_constant.cpp`, `src/sema/fixes.cpp`, `src/sema/index.cpp`: `Program::enumerator_values`.
3. `src/sema/index.cpp`: `Target`, `Spot`, `append_fields`, `write`, `keep`, `_c_written`.
4. `src/sema/query.cpp`, `.h`, `src/main.cpp`, `src/program.h`, `src/sema/index.cpp`: `query_reads`, views, the streamed results.
5. `architecture/6-c-headers.md`, `7-driver.md`; `.agents/ssot/` where an entry names what changed.

## Expected Behaviour

- The index of every program of `tests/run`, `tests/errors` and `tests/diagnostics` and of std's tests is the same, byte for byte.
- A macro that forms an atomic operation's name with `##` has an effect.
- `sizeof` of a `va_arg` in a macro has no effect, as C does not evaluate it.
- Every answer of `cove query` is the same.

## Verification

`make test ONLY='project/test_index* project/test_query project/test_extract project/test_vscode project/test_fixes*'`, the comparison of indexes and generated C, and `make lint` for the changed files. CPU time, instructions and peak memory of `check --index --tests` and of a query in a copy of `tests/std`, before and after.

## Non-Goals

- A new index format, and the record of what a call calls: later branches.

## Notes

[^token]: Tried with libclang 20: `clang_getToken` at the cursor's location gives `__c11_atomic_fetch_add` for `(TICKET)` with `#define TICKET atomic_fetch_add(&t, 1)`, and `__builtin_va_arg` for a macro's `va_arg(ap, int)`. An implicit conversion's cursor starts where its operand does, which has the effect too.

## Implementation Notes

- **Size over the budget.** `src/` has 566 lines added and 450 removed, 116 more than before, against at most 260 added and a net decrease. Every signature that takes a place and each of the 44 places that make a line changed, and a changed line counts as added. What is new is the values and how they are written (about 100 lines, with their comments), the choice of kinds for a query (about 40) and `is_unexposed_operation` (about 20).
- **Measured** in a copy of `tests/std`, warm caches, median of 7, release build:

    | Command | CPU before | CPU after | Instructions before | Instructions after | Peak before | Peak after |
    |---|---|---|---|---|---|---|
    | `check --index --tests` | 0.798 s | 0.645 s | 5.17 G | 4.37 G | 285 MB | 258 MB |
    | `query def Slice` | 1.270 s | 0.639 s | 6.99 G | 4.25 G | 220 MB, and 351 MB in its child | 108 MB, and 208 MB in its child |
    | `check --tests` | 0.435 s | 0.430 s | 2.90 G | 2.90 G | 232 MB | 232 MB |

- **The passes a query skips.** The plan's kinds were to be left out as lines; the passes that make only such lines, the search for unused imports among them, are skipped too, which saves more than the lines do.
- **`write_names` keeps every kind.** The lists of names that diagnostics read are made by the same `Indexer`, also in a query's check, so the choice of kinds is an argument of the `Indexer` and not read from the program in it.
- **Pending review:** a macro call still counts as acting in Inline variable, though libclang's answer is now exact, as the user accepted that every macro call acts. The answer leaves out a jump of a statement expression, which would have to count before Inline variable believed it.
