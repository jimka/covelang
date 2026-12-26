# Lean builds — Implementation Plan

## Overview

Sections 2.2, 2.3, the first point of 2.5 and 3.3 of [the second compiler review](../../research/compiler-review.md): two slow searches, one digest per file and run (bug 7), a lock on a project's build and one build function (bug 12), the program freed before clang works, and one table of the command line's options. Budget: at most 260 added lines in `src/`, code, comments and blank lines, and fewer lines in total than before.

## Architecture Decisions

### Searches

`next_mark` looks for a newline and tests the byte after it. `lex_punct` and `punct_length` test a punctuator's first character before they compare the rest.

### One table of digests

`file_digest(path)` in `src/support/source.cpp` keeps each file's digest for the run. The first reading counts, whoever makes it: the cache check, libclang's parse (`note_read`) or the build. `write_file` puts what it wrote there. `files_digest` digests the paths with those digests, so an object's `.sum` says what the front end read. A header saved between that reading and the end of the build then differs from the record, and the next build compiles the object again.[^late]

| Header | Read by the front end | Read by clang | `.sum` | Next build |
|---|---|---|---|---|
| unchanged | A | A | A | compiles nothing |
| saved before clang reads it | A | B | A | compiles once more |
| saved after clang reads it | A | A | A | compiles, reading B |

A text that libclang parsed and that differs from the table's digest keeps its C file out of the header cache, since the section would hold another text's names.

### The lock

User decision, 2026-12-26: a second `cove build` of a project waits for the first, and `cove check` never waits. `emit`, `build`, `run` and `test` take the lock of the directory they build in before they load the program, so that a build that waited reads the sources as they are then. A build that has to wait says so on stderr. `cove run` of a project gives up the lock once its program has started. While C compilers run they hold the lock too, so that those a killed cove leaves behind cannot write into the next build.

### One build function

`BuildTarget`, made once per command, holds the directories, the executable and the lock. `build_target` compiles, writes the names and checks the gains for every command. A single file is a `Project` whose `ldflags` are the `--cflag`s, so no function asks which of the two it has by a null pointer.

### The program freed

`BuildOutput` holds what the steps after the front end read: the commands, the C files, the debugger's names, the `[[cpu]]` copies with their files and the tests' names. `compile_incrementally` calls a function once the first compilers have started, which frees the program; a build that compiles nothing never pays for it.

### One row per option

`OPTIONS` has per option its name, value, commands, mode, hint, help and the function that stores it. Parsing, the check for misuse and the option lines of the usage text read it.

### A C compiler that fails in silence

`run_parallel` says so when a compiler that failed wrote nothing: which C file it compiled, and that it printed nothing.

## Ordered Implementation Steps

1. The two searches.
2. `file_digest`, `note_read`, their users; `test_incremental.sh` tests the header saved during the compile, `test_watch.sh` the same under `--watch`.
3. The lock, `BuildTarget`, `build_target`; `test_build_lock.sh`.
4. `BuildOutput` and the program freed.
5. The options table; the usage text stays byte for byte the same.

## Expected Behaviour

The tests hold a compile open without timing: a header with `__asm__(".include \"gate\"");` makes clang, not libclang, read `gate`, a FIFO, after it has read every header.

- A header saved while its program compiles is compiled by the next build, which then compiles nothing more.
- Under `--watch` the run that the save starts gives the new value.
- A second `cove build`, `emit` or `run` waits and says so; `cove check` does not wait; debug and release do not wait for each other.
- While the program of `cove run` runs, `cove build` does not wait.
- A build after a killed one waits until its compilers have ended, then builds; no lock is held afterwards.
- `make test ONLY` of the project scripts for builds, options, the watch, tests and scripts passes; generated C, diagnostics and index of `tests/run`, `tests/diagnostics` and `tests/errors` are as before.

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/backend/c_statements.cpp`, `src/lex/lexer.cpp`, `src/support/source.{h,cpp}`, `src/sema/c_headers.cpp`, `src/backend/cc.{h,cpp}`, `src/project/test_runner.{h,cpp}`, `src/main.cpp` |
| Create | `tests/project/test_build_lock.sh` |
| Modify | `tests/project/test_incremental.sh`, `tests/project/test_watch.sh`, `docs/build/`, `architecture/`, `.agents/ssot/` |

## Non-Goals

- The printer keeps its marks in the text (review, backend-driver 5).
- `cove query`'s index as views, the second point of 2.5.

## Notes

[^late]: A file that only clang reads, and that no earlier object listed, is read into the table after the compile, as before.
