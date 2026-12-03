# Preprocessor

The C compiler decides a file's `#if` lines, and Cove reads only the lines it keeps; a Cove file defines no macros; a file's `#include`, `#error` and `#warning` lines between declarations move to the top of its `.c`.

## Decisions

Conditionals (user decision, 2026-11-30, the accuracy series' unseen-c-types): Cove declarations inside `#if` and `#ifdef` regions are read as the build compiles them, the C compiler being the authority (checked-names.md).

No macro definitions in Cove files (user decision, 2026-12-03: "reject macros outright in .cove files and delete things we don't need"): `#define`, `#undef`, `#pragma push_macro` and `#pragma pop_macro` are errors in a `.cove` file, wherever they stand; the error says what to write instead, `constexpr` or an `enum` for a constant, an `inline` function or a generic for a function-like macro, a `typedef` for a type, a `-D` flag in `cflags` for a configuration macro such as `_GNU_SOURCE`, and a C header brought in with `import c` for a macro that has to stay a macro (spec 2.4). The macros of C headers, those of `import c` and of a file-scope `#include`, are called, typed and checked as before, as are the `#if` lines deciding on them; the frontend lost what only a file's own macros needed (no-cove-macros).

## Plan choices

Not the user's; open to change (unseen-c-types, 2026-11-30).

- The configured C compiler decides a module's conditionals in one `-E` run with the build's flags, its `-M` ones and `-P` left out, over a probe of the prelude, the module's headers and its own preprocessor lines, each followed by a marker the output holds when the lines after it are kept; before the headers are read, so libclang, the names probe and the generated C all see the kept lines alone, without the conditionals.
- A compiler that cannot be started, fails without an error at a line, or writes no line marker naming each probe file, which the answers and the cache's list of files are read from, stops the build with an error at the file's first conditional, and no answer is kept; an error at a line is reported there.
- The answers are kept in `cove-c-kept.cache` by the compiler's words and their files, the flags, each probe's text without its `#line` lines, and the files the run included, from its line markers; every module with a conditional is asked again when one has no answer.

Not the user's; open to change (module-c-visibility, 2026-11-30, as no-cove-macros left it, 2026-12-03).

- A file's `#include`, `#error` and `#warning` lines between declarations, at file scope or among an impl's or trait's items, move in source order to the top of its `.c`, after its includes and the instances it spells and before its static declarations; every other line, a `#pragma`, a `#line` or a line inside a body, stays in place. Until no-cove-macros they stopped at the first line inside a body other than a `#pragma` or `#line`, and a line among an impl's items stayed in place, which mattered only for an own `#define` or `#undef`; now a module's `.c` has one set of macros, after its own lines (`MacroScope::Code`), and the headers it includes first another (`MacroScope::Types`).
- A name of a file's own `#include` is an error where Cove prints C that the module's importers read (a type definition, an exported declaration, an impl's signature, an exported `inline` or generic body; a trait's declarations print no C), rather than a C error in a generated header.
- A macro line is reported also on a line the build skips, as the file is the same in every build; the lexer leaves it out and the stages after it go on, so they report their own errors too.

## Known gaps

- Preprocessor lines other than the conditionals are passed through to the module's `.c` and read by libclang with the module's C file, but the frontend applies only its `#include`s' names to Cove code, not the meaning of a macro that replaces Cove text (c-headers.md).
- Like the header cache, the conditionals cache does not notice a header that would now be found where none was before.
