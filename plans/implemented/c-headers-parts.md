---
depends-on: [quick-first-checks]
---

# C Headers in Parts — Implementation Plan

## Overview

[src/sema/c_headers.cpp](../../src/sema/c_headers.cpp) holds 6,000 lines, and one class with fifty members that every stage of reading C shares. This plan gives the state of one parse and a question to libclang a type each, splits the file along them, and loads libclang only where a run asks it something.

**Size budget (hard), `src/`:** at most **260** added lines beyond moved ones, comments and blank lines included, aiming at fewer lines in total than before.

---

## Architecture Decisions

### Where it belongs, and what goes away

| Fact | Today | After |
|---|---|---|
| The state of one parse | members of `HeaderReader`, which `read_alone_keys` overwrites, right only as nothing reads them afterwards | `UnitReader`, one object per parse |
| What a question asks | the text of its C, whose probe names `read_answer` looks for; `warnings`, `probe` and `keep` are arguments beside it | `CQuestion`, a value with a kind |
| What an answer is kept under | a digest of the C file and the text | a digest of the whole question, taken apart by a structured binding, so that a new member does not compile until the digest has it |
| How an answer is read | one function of 160 lines for every kind | one reader per kind |
| libclang | linked, loaded at every start | loaded at the first call |

### A place in the in-memory C file is no place

A struct that a macro call makes in a question has its place in `cove-c-headers.c`, which exists only while libclang reads it. The index names that file as the definition of the struct and its members, and orders its lines by the file's path, so by where the cache is. Members of different structs share such a place, as each question starts at the same line. The header reader gives such a tag and such a member the place in the macro's definition that writes it, once, where it makes a declaration's place, so the index, `cove query`, hover and notes agree.

### libclang is loaded when it is needed

A function object per libclang function, under the function's own name in `namespace cove`, loads the library at the first call and finds the function in it, so that no call changes. What a warm check needs of libclang, the target and the limits of the number types, is kept in the header cache under the library file's path, size and time and the flags. The time and memory gained decide whether this stays.

### Files

One internal header, `c_reader.h`, as `check_internal.h` is the checker's, and a source file per job: the lookups, the cache, the macros, the declarations, one C file, the questions, what a name means in a module, and the target.

---

## Ordered Implementation Steps

1. No place in the in-memory file. Test first: the index of every test program names no such file, and is the same under two cache directories.
2. `UnitReader`.
3. `CQuestion`, its kinds and their readers.
4. The question units are freed before the index is written.
5. The split, moves only.
6. libclang at the first call. Test: a warm check, `cove help` and `cove fmt` without the library, and the one error without it.

`architecture/6-c-headers.md` and `.agents/ssot/c-headers.md` change with each step.

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/c_headers.cpp`, `src/sema/c_headers.h`, the callers of `CReader::ask` |
| Create | `src/sema/c_reader.h`, `src/sema/libclang.h`, `src/sema/libclang.cpp`, `src/sema/c_*.cpp` |
| Modify | `Makefile`, `src/main.cpp`, `docs/build/compiling.md` |
| Modify | `tests/project/test_index_caches.sh`, `tests/project/test_c_header_cache.sh` |
| Modify | `architecture/6-c-headers.md`, `.agents/ssot/c-headers.md`, and the pages that name `c_headers.cpp`: `ARCHITECTURE.md`, `ROADMAP.md`, `.agents/ssot/macro-calls.md` |

## Verification

- Generated C, diagnostics and index over `tests/run`, `tests/diagnostics` and `tests/errors` equal the start point's, cold and warm, but for the places in the in-memory file.
- The split's commit gives the same output, and its moved lines are the old ones.
- CPU time, instructions and peak memory of a cold and a warm check of std's tests and of a small program.

## Non-Goals

- A number per file name, in place of its text, in `CName` and `CPlace`: worth its code only with one table for the whole compiler.
- One writer for the two functions that write a Cove expression as C.

## Implementation Notes

Choices of this plan, pending review:

- **Size.** `src/` grows by 494 lines, against a budget of 260 beyond moved ones: 115 for the parse's reader, the question type and the freed units, 207 for the split alone (a license header, a namespace and includes per file, and the declarations and blank lines of the functions the files share), and 172 for loading libclang on demand and asking it which flags bring in a file. The user accepted the overrun, 2026-12-26.
- **`CLAUDE.md` is not changed.** Its line for stage 6 names `src/sema/c_headers.cpp`, which exists but is now one file of ten; `src/sema/c_*.cpp` would be exact.
- **No test for a part missing from a question's cache key**: no answer was wrong for it, as each caller that set `warnings` or a role probe also wrote a text of its own. `question_digest` takes the question apart, so a member left out does not compile.
- **What a macro call makes leads to the macro** (the user's decision, 2026-12-26, on this plan's question; the place was none in the plan's first version). libclang does give the member's place in the macro's definition, by its spelling location, so the place is the member's own name there, and only a name the definition does not write, an argument or a pasted one, has the macro's name. When macros nest, it is the inner macro, whose definition the reader must see to find the member. The names that a call used as a statement declares, enumeration constants among them, stay at the call: at the macro, the uses of two functions' names would be one name's.
- **Found on the way.** Two structs without a tag that one macro call makes, in a header too, were one type, so `t.y.b` of `#define TWINS struct { struct { int a; } x; struct { char b[3]; } y; }` was an error (`tests/run/macro_twin_structs`). A struct that an object-like macro names was called `__cove_type_VEC` in messages, and a member of a value passed through a macro call gave an error (`tests/errors/macro_named_struct`).
- **The key of the target's cache leaves out `-I` flags**, as each file's generated C has a directory of its own among them, so that each file loaded libclang anew.
- **libclang is told by its file's path, size and time**, not by its version, which only the loaded library gives.
- **`cove fmt` loads libclang once per set of C flags**, for the target, by which it finds the modules a file imports; after that it runs without it.
- **Whether the flags bring a file into each C file is asked of libclang** (audit, round 1). `needs_headers` and the target's cache each went by the flags' spelling, so `-Wp,-include,x.h`, which both missed, gave an answer kept from an earlier text of `x.h`: a built-in poisoned since passed, and the limits stayed. An empty file's parse now tells which files it entered (`brings_file`, `ask_target`).
- **`CLAUDE.md`, line 15**, says that `make` links libclang; since this plan it takes only its headers and its path.

Measured (start point → branch), `cove check`, averages of three cold and five warm runs, with other work on the machine, so the times are rough:

| | std's tests, cold | std's tests, warm | small program, cold | small program, warm |
|---|---|---|---|---|
| Instructions | 118.1 G → 117.7 G | 2.897 G → 2.849 G | 8.93 G → 8.89 G | 302 M → 268 M |
| CPU time | 14.2 s → 12.8 s | 0.43 s → 0.33 s | 1.11 s → 1.10 s | 55 ms → 38 ms |
| Peak memory | 315 MB → 315 MB | 241 MB → 169 MB | 123 MB → 122 MB | 99 MB → 26 MB |

Freeing the question units lowers the peak of a cold `cove check --index --tests` of std by about 5 MB, not the 24 MB the review estimated.
