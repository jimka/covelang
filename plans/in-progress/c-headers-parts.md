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
| The state of one parse | members of `HeaderReader`, which `read_alone_keys` overwrites, right only as nothing reads them afterwards | `UnitReading`, one object per parse |
| What a question asks | the text of its C, whose probe names `read_answer` looks for; `warnings`, `probe` and `keep` are arguments beside it | `CQuestion`, a value with a kind |
| What an answer is kept under | a digest of the C file and the text | a digest of the whole question, taken apart by a structured binding, so that a new member does not compile until the digest has it |
| How an answer is read | one function of 160 lines for every kind | one reader per kind |
| libclang | linked, loaded at every start | loaded at the first call |

### A place in the in-memory C file is no place

A struct that a macro call makes in a question has its place in `cove-c-headers.c`, which exists only while libclang reads it. The index names that file as the definition of the struct and its members, and orders its lines by the file's path, so by where the cache is. Members of different structs share such a place, as each question starts at the same line. The header reader gives such a tag and such a member no place.

### libclang is loaded when it is needed

A function object per libclang function, under the function's own name in `namespace cove`, loads the library at the first call and finds the function in it, so that no call changes. What a warm check needs of libclang, the target and the limits of the number types, is kept in the header cache under the library file's path, size and time and the flags. The time and memory gained decide whether this stays.

### Files

One internal header, `c_reader.h`, as `check_internal.h` is the checker's, and a source file per job: the lookups, the cache, the macros, the declarations, one C file, the questions, what a name means in a module, and the target.

---

## Ordered Implementation Steps

1. No place in the in-memory file. Test first: the index of every test program names no such file, and is the same under two cache directories.
2. `UnitReading`.
3. `CQuestion`, its kinds and their readers.
4. The question units are freed before the index is written.
5. The split, moves only.
6. libclang at the first call. Test: a warm check, `cove help` and `cove fmt` without the library, and the one error without it.

`architecture/6-c-headers.md` and `.agents/ssot/c-headers.md` change with each step.

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/c_headers.cpp`, `src/sema/c_headers.h`, the callers of `CReader::ask` |
| Create | `src/sema/c_reader.h`, `src/sema/c_*.cpp` |
| Modify | `Makefile`, `src/main.cpp` |
| Modify | `tests/project/test_index_caches.sh`, `tests/project/test_c_header_cache.sh` |
| Modify | `architecture/6-c-headers.md`, `.agents/ssot/c-headers.md`, `CLAUDE.md` |

## Verification

- Generated C, diagnostics and index over `tests/run`, `tests/diagnostics` and `tests/errors` equal the start point's, cold and warm, but for the places in the in-memory file.
- The split's commit gives the same output, and its moved lines are the old ones.
- CPU time, instructions and peak memory of a cold and a warm check of std's tests and of a small program.

## Non-Goals

- A number per file name, in place of its text, in `CName` and `CPlace`: worth its code only with one table for the whole compiler.
- One writer for the two functions that write a Cove expression as C.
