# Preprocessor

libclang, the C compiler's own front end, decides a file's `#if` lines, and Cove reads only the lines it keeps; a Cove file defines no macros and includes no file; its kept `#error`, `#warning` and `#pragma` lines stay where they stand in its `.c`.

## Decisions

Conditionals (user decision, 2026-11-30, the accuracy series' unseen-c-types): Cove declarations inside `#if` and `#ifdef` regions are read as the build compiles them, the C compiler being the authority (checked-names.md). Since clang-only (2026-12-04): libclang, the C compiler's own front end, decides them (c-compiler.md).

No macro definitions in Cove files (user decision, 2026-12-03: "reject macros outright in .cove files and delete things we don't need"): `#define`, `#undef`, `#pragma push_macro` and `#pragma pop_macro` are errors in a `.cove` file, wherever they stand; the error says what to write instead, `constexpr` or an `enum` for a constant, an `inline` function or a generic for a function-like macro, a `typedef` for a type, a `-D` flag in `cflags` for a configuration macro such as `_GNU_SOURCE`, and a C header brought in with `import c` for a macro that has to stay a macro (spec 2.4). The macros of C headers are called, typed and checked as before, as are the `#if` lines deciding on them; the frontend lost what only a file's own macros needed (no-cove-macros).

No `#include` in Cove files (user decision, 2026-12-03, supported-c.md): `#include` and `#include_next` are errors, as are `#line`, `#embed` and any other line but the conditionals, `#error`, `#warning` and `#pragma`; a `#pragma` outside a function body is an error too.

## Plan choices

Not the user's; open to change (unseen-c-types, 2026-11-30).

- libclang decides a module's conditionals, and a lone `#error`, with the build's flags, in a question after the module's C file as every other question about C is asked (`CReader::decide_lines`), once the headers are read and just before the module's declarations are parsed, so that the parser's questions reuse its parse: a marker declaration, `extern int __cove_kept_<i>__;`, follows each directive, and the lines after a directive are kept when its marker exists (`plans/implemented/c-questions-one-path.md`, 2026-12-25, which replaced a parse and a cache of its own and `clang_getSkippedRanges`, before the headers were read).
- An error libclang reports in those lines is reported at its place in the file, as a header's errors are: a second form of the question, asked only after an error or when a directive reaches `__LINE__`, puts each directive on its own line by empty lines, not by `#line`, which clang ignores among skipped lines (2026-12-25). Flags libclang cannot parse stop the build before that, when the headers are read.
- The answers are kept in the header cache's answers files, under the digest of the module's C file and the directives without their line numbers, but for a module whose own directives test for a file (`__has_include`, `__has_embed`, by `tested_names`) or reach `__LINE__`, which is asked in every run, about 35 ms with a large set of headers (2026-12-25). Not chosen: what the tests find as part of the key, which does not look in the compiler's own directories.

Not the user's; open to change (module-c-visibility, 2026-11-30, as no-cove-macros left it, 2026-12-03).

- Every kept own line stays in place in the module's `.c`; own lines are no part of the C file libclang reads, so a module's `.c` and the headers Cove prints read the same macros (supported-c, 2026-12-03, which replaced the move of `#include`, `#error` and `#warning` lines to the top of the `.c`).
- A macro line is reported also on a line the build skips, as the file is the same in every build; the build stops after lexing every module (supported-c, 2026-12-03, which replaced going on without the line).

## Known gaps

- A file test that a `##` pastes together in a module's own directive, as `CAT(__has_, include)("x.h")` with a header's `CAT`, is not seen, as in a header (c-headers.md), so its answer is kept and a file made later is not noticed (`gap:file-test-that-a-paste-forms`); and `__FILE__` in a test names the question, not the module's file (`gap:file-macro-in-a-test`).
- In a file whose directives reach `__LINE__`, a conditional on the line directly after another has no line for the first one's marker, which then counts as not kept. No line stands between the two, so what Cove reads is exact, but the index's `skip` runs, which an editor greys out, may cover conditional lines beside or between skipped ones, or start a run of such lines alone (`gap:kept-line-in-a-skipped-run`).
