# Lean builds — Implementation Plan

## Overview

Sections 2.2, 2.3, the first point of 2.5 and 3.3 of [the second compiler review](../../research/compiler-review.md): two slow searches, one digest per file and run (bug 7), a lock on a project's build and one build function (bug 12), the program freed before clang works, and one table of the command line's options. Budget: at most 260 added lines in `src/`, code, comments and blank lines, and fewer lines in total than before.

## Architecture Decisions

### Searches

`next_mark` looks for a newline and tests the byte after it. `lex_punct` tests a punctuator's first character before they compare the rest.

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

## Implementation Notes

- **Size over the budget.** `src/` has 571 lines added and 506 removed, 65 more than before, against at most 260 added and a net decrease. The options table replaces the parser's chain, the misuse lists and the usage text, and one pipeline replaces three; both rewrite the lines they join. The table is 21 lines shorter than what it replaces. The lock, the note for a silent compiler, the digests and the freed program are new behaviour and need the rest.
- **Measured** on a copy of `tests/std` with warm caches, release builds, the least of five runs. `check --tests`: 3.68 to 3.27 G instructions, 513 to 477 ms of CPU. `check --index --tests`: 5.98 to 5.58 G, 853 to 806 ms. `cove test` with nothing to compile: 3.69 to 3.30 G, 500 to 466 ms. A debug `cove test -j 12` from scratch, one run each: the peak of all processes 537 to 410 MB, and `cove` itself at its end 207 to 49 MB.
- **Order.** The options table went in before the freed program, since both change the same functions.
- **`punct_length` is unchanged:** only `cove fmt` uses it, on punctuators already lexed.
- **Bug 12.** Two builds shared each object's `.log`. One read and removed it while the other's compiler still wrote, so the other printed only the exit status. A test compile held open by a FIFO shows this each time with the old compiler. Which shared file made the first compiler of the review's one failure in fourteen fail was not observed; the generated C, the objects and `obj/main.o` were all shared, and the lock now covers them.
- **Plan choices, pending review:** `emit`, `run` and `test` wait like `build`; debug and release have separate locks; compilers inherit the lock; a file system without `flock` is an error, as it was for `cove test`; `cove clean` takes no lock (known gap).

## Notes

[^late]: A file that only clang reads, and that no earlier object listed, is read into the table after the compile, as before.
