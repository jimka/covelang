# Preprocessor

The C compiler decides a file's `#if` lines, and Cove reads only the lines it keeps; a file's file-scope lines move to the top of its `.c`, up to the first in a body.

## Decisions

Conditionals (user decision, 2026-11-30, the accuracy series' unseen-c-types): Cove declarations inside `#if` and `#ifdef` regions are read as the build compiles them, the C compiler being the authority (checked-names.md).

## Plan choices

Not the user's; open to change (unseen-c-types, 2026-11-30).

- The configured C compiler decides a module's conditionals in one `-E` run with the build's flags, its `-M` ones and `-P` left out, over a probe of the prelude, the module's headers and its own preprocessor lines, each followed by a marker the output holds when the lines after it are kept; before the headers are read, so libclang, the names probe and the generated C all see the kept lines alone, without the conditionals.
- A compiler that cannot be started, fails without an error at a line, or writes no line marker naming each probe file, which the answers and the cache's list of files are read from, stops the build with an error at the file's first conditional, and no answer is kept; an error at a line is reported there.
- The answers are kept in `cove-c-kept.cache` by the compiler's words and their files, the flags, each probe's text without its `#line` lines, and the files the run included, from its line markers; every module with a conditional is asked again when one has no answer.

Not the user's; open to change (module-c-visibility, 2026-11-30).

- A file's preprocessor lines at file scope move, in source order, to the top of its `.c`, after its includes and the instances it spells and before its static declarations: each `#define`, `#undef`, `#include`, `#error` and `#warning`. They stop at the first line inside a function, struct, impl or trait body, which the plan did not list: moving a line past it would change what that line sees, so every preprocessor line keeps its order. `#pragma` and `#line` stay in place without stopping them. Until unseen-c-types they stopped at the first conditional block that holds Cove code too.
- A name of a file's own line is an error where Cove prints C that the module's importers read (a type definition, an exported declaration, an impl's signature, an exported `inline` or generic body; a trait's declarations print no C), and in a `static` declaration's type when its line stays in place, rather than a C error in a generated header.
- Each macro of a file has one meaning in its `.c`: a `#define` or `#undef` that moves to the top, of a name an earlier moved `#define` defines, is an error. One that stays in place keeps C's order, so it is allowed; the plan made every such line an error. A moved `#undef` of a header's macro is allowed and undefines it in the whole `.c`, also above its line.
- A local, a parameter or a member name spelled like a macro of the file's own `#define` is an error where that macro replaces it: anywhere for a moved `#define`, after its line for one in place; for a function-like macro, only a call of such a name that prints as written (a method prints mangled).

## Known gaps

- Preprocessor lines other than the conditionals are passed through to the module's `.c` and read by libclang with the module's C file, but the frontend applies only its `#define`s' and `#include`s' names to Cove code, not the meaning of a macro that replaces Cove text (c-headers.md).
- Like the header cache, the conditionals cache does not notice a header that would now be found where none was before.
