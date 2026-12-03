# Preprocessor

The C compiler decides a file's `#if` lines, and Cove reads only the lines it keeps; a Cove file defines no macros and includes no file; its kept `#error`, `#warning` and `#pragma` lines stay where they stand in its `.c`.

## Decisions

Conditionals (user decision, 2026-11-30, the accuracy series' unseen-c-types): Cove declarations inside `#if` and `#ifdef` regions are read as the build compiles them, the C compiler being the authority (checked-names.md).

No macro definitions in Cove files (user decision, 2026-12-03: "reject macros outright in .cove files and delete things we don't need"): `#define`, `#undef`, `#pragma push_macro` and `#pragma pop_macro` are errors in a `.cove` file, wherever they stand; the error says what to write instead, `constexpr` or an `enum` for a constant, an `inline` function or a generic for a function-like macro, a `typedef` for a type, a `-D` flag in `cflags` for a configuration macro such as `_GNU_SOURCE`, and a C header brought in with `import c` for a macro that has to stay a macro (spec 2.4). The macros of C headers are called, typed and checked as before, as are the `#if` lines deciding on them; the frontend lost what only a file's own macros needed (no-cove-macros).

No `#include` in Cove files (user decision, 2026-12-03, supported-c.md): `#include` and `#include_next` are errors, as are `#line`, `#embed` and any other line but the conditionals, `#error`, `#warning` and `#pragma`; a `#pragma` outside a function body is an error too.

## Plan choices

Not the user's; open to change (unseen-c-types, 2026-11-30).

- The configured C compiler decides a module's conditionals, and a lone `#error`, in one `-E` run with the build's flags, its `-M` ones and `-P` left out, over a probe of the prelude, the module's headers and its own preprocessor lines, each followed by a marker the output holds when the lines after it are kept; before the headers are read, so libclang, the names probe and the generated C all see the kept lines alone, without the conditionals.
- A compiler that cannot be started, fails without an error at a line, or writes no line marker naming each probe file, which the answers and the cache's list of files are read from, stops the build with an error at the file's first conditional, and no answer is kept; an error at a line is reported there.
- The answers are kept in `cove-c-kept.cache` by the compiler's words and their files, the flags, each probe's text without its `#line` lines, and the files the run included, from its line markers; every module with a conditional is asked again when one has no answer.

Not the user's; open to change (module-c-visibility, 2026-11-30, as no-cove-macros left it, 2026-12-03).

- Every kept own line stays in place in the module's `.c`; own lines are no part of the C file libclang reads, so a module's `.c` and the headers Cove prints read the same macros (supported-c, 2026-12-03, which replaced the move of `#include`, `#error` and `#warning` lines to the top of the `.c`).
- A macro line is reported also on a line the build skips, as the file is the same in every build; the build stops after lexing every module (supported-c, 2026-12-03, which replaced going on without the line).

## Known gaps

- Like the header cache, the conditionals cache does not notice a header that would now be found where none was before.
