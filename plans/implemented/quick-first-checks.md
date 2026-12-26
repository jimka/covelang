---
depends-on: [cove-sizes-in-enums]
---

# Quick First Checks — Implementation Plan

## Overview

A first check, with empty caches, asks libclang the same things several times. This plan removes the repeats in [src/sema/c_headers.cpp](../../src/sema/c_headers.cpp), gives each cache record one list of its fields, and makes a first check write the same index as a later one.

**Size budget (hard), `src/`:** at most **130** added lines, comments and blank lines included, and fewer lines in total than before.

---

## Architecture Decisions

### A question no header can influence is asked without headers

`HeaderReader::ask` asks such a question of a C file that holds only the command line's macros and the prelude. Its answers are kept once, for every C file and every program.

One function decides, `HeaderReader::needs_headers`. A question needs its module's headers when one of these holds:

- it defines or declares a Cove tag;
- it includes a header;
- it names something that a C file of the program declares or defines as a macro (`Program::c_identifiers`), the command line's and the predefined macros included;
- it names a clang built-in whose type clang takes from a header's typedef, as `__builtin_fprintf`, which exists only after `FILE`; `Builtins.inc` of LLVM lists the types;
- a flag such as `-include` brings a file into every C file, as the kept answers name the files they rest on.

| Question names | Asked of |
|---|---|
| `__builtin_clzll` and stand-ins | the C file without headers |
| `__builtin_fprintf` | the module's C file |
| `__builtin_clzll`, with `-D__builtin_clzll=f` | the module's C file |
| an enum's attribute `[[gnu::packed]]`, with `packed` a macro of a header | the module's C file |

The special case for enums without attributes in `Checker::decide_enum` goes: it asks its own module, and the rule decides.

### What a parse is read for is read once

A file's text, the macros' shapes and the top level's cursors are kept while a parse is read, in place of asking libclang again for each macro, include and kind of answer.

### One list of fields per cache record

`CName`, `MetTag`, `Field` and `MacroAnswer` are written and read by one function each, given a writer or a reader.

### A question's own tags are its own, whatever its lines are called

The question that finds a call's names calls its lines `cove-names`, so `HeaderReader::tag_of` took a `struct pt` there for a header's. The question's tag then replaced the place of the header's `struct pt`. A tag is a question's when it lies in the in-memory C file while a question is read.

---

## Ordered Implementation Steps

1. `tag_of`: tell a question's tag by its file. Test: a check in `tests/project/` that compares the index of a first and a second run over the programs of `tests/run`, `tests/diagnostics` and `tests/errors`.
2. `needs_headers`, the second question unit, and `decide_enum`. Test: built-ins with and without `FILE`, a macro in an attribute, and the number of answers files.
3. The lookups while a parse is read.
4. The lists of fields.
5. `architecture/6-c-headers.md` and `.agents/ssot/c-headers.md`.

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/c_headers.cpp`, `src/sema/check_constant.cpp` |
| Modify | `tests/project/test_c_header_cache.sh` or a new script beside it, `tests/run.sh` |
| Modify | `architecture/6-c-headers.md`, `.agents/ssot/c-headers.md` |

## Verification

- Generated C, diagnostics and index over `tests/run`, `tests/diagnostics` and `tests/errors` equal the start point's, but for the place of `struct pt`.
- CPU time, instructions and libclang units parsed, cold and warm, for a small program and `tests/std`.

## Non-Goals

- Splitting `c_headers.cpp`, and a type for questions; later branches do both.

## Implementation Notes

Choices of this plan, pending review:

- **Size.** `src/` gains 574 lines and loses 571, against a budget of 130 added lines and fewer in total. The rule and its question unit add about 80 of them. The rest rewrites existing lines: the visitors of a parse's top level and inclusions, and the cache's word functions and field lists, which remove 64. The overrun is a question for the user.
- **Answers files.** Each answer is kept as its digest, the size of its text and the text, in place of named lines, as `answer_fields` lists the fields.
- **`needs_headers` remembers its result per question text**, as std's tests ask 1,217 questions in a warm check and lexing each cost 0.7 %.
- **What a header leaves behind without a name** (audit, rounds 1 and 2). The rule went by names alone, so `#ifdef OLD` after a header's `#pragma GCC poison OLD` was decided without clang's error, silently, as the generated C holds no conditionals. A scan of the headers' text for such pragmas, the first fix, missed those a macro or a comment hides, and is gone. A module's conditionals are now always asked of its own C file, where clang decides. What remains is a call of a built-in that a header poisons: `cove check` accepts it, the C compiler reports it on a build, and in a generic function that is never instantiated nothing does (audit, round 3). It is a known gap and a question for the user; closing it takes about 20 lines and a question for each module that spells a built-in.
- **`tests/run.sh`** lists `tests/errors` among the project scripts' inputs, as the new check reads it.
- **Flags that bring in a file** (`-include`, `-imacros`) turn the C file without headers off, as only a module's C file lists the files its answers rest on.
- **The cold and warm check** (`tests/project/test_index_caches.sh`) covers the 123 test programs with a header of their own, about 30 seconds. All 589 programs took 450 seconds of CPU time; run once by hand, none differed.

Measured (start point → branch), `cove check`, on the same machine, averages of three cold and five warm runs (the small program stops at one unknown name, in both):

| | std's tests, cold | small program, cold | std's tests, warm |
|---|---|---|---|
| Instructions | 151.3 G → 119.3 G | 8.68 G → 7.36 G | 3.683 G → 3.666 G |
| CPU time | 14.3 s → 12.1 s | 0.96 s → 0.84 s | 0.48 s → 0.48 s |
| Peak memory | 318 MB → 317 MB | 122 MB → 122 MB | 240 MB → 240 MB |
| Units parsed (reparsed) | 356 (184) → 325 (166) | 68 (4) → 65 (4) | 1 → 1 |

libclang's file text lookups fell from 433,639 to 16,930 and its location lookups from 286,904 to 41,347 on std's tests.
