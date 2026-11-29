# Inlining

`inline` is a hint (a copy in the header), `[[inline]]` forces at the call site; Cove emits copies and the C compiler inlines.

## Decisions

Inlining (spec 7.5, user decisions, 2026-11-18 and 2026-11-19): `inline` on a function is a hint, and stays one (forcing belongs at the call site), that puts a copy of its body in its module's header, and `[[inline]]` before a statement inlines every Cove call in it, an error where a call cannot be inlined; in an `[[inline]]` statement, calls of C functions, macros and function pointers are left alone, and a statement with no Cove call is an error; `[[inline]]` marks only an expression statement, a `return` or a declaration; an exported function whose body uses a `static` name of its module cannot be copied. Cove inlines nothing itself: it emits `static inline` copies for the C compiler (confirmed 2026-11-22); `[[inline]]` forces a generic's call too, through an `always_inline` copy, and is an error where, inside a generic body, an instance's own function without type parameters replaces the callee (user decisions, 2026-11-22).

## Known gaps

- A copy is printed in its module's header, so a macro the module's `.cove` file defines, or a header it `#include`s under `#if`, is missing there and the C compiler reports the name; a cycle of `[[inline]]` calls through several functions is reported by gcc ("function not inlinable") and compiled as ordinary calls by clang; an `[[inline]]` callee with `gnu::noinline` gets both attributes, which gcc warns about and clang compiles as a call at `-O0`; `[[inline]]` anywhere but before a statement or a file-scope declaration (a parameter, a member, a `for` clause, before the `_` that starts a destructuring) is ignored, like a misplaced `[[discardable]]`; a `static` local whose type the frontend cannot see counts as modifiable; at `-O0` each module that calls an `inline` function compiles its own copy.
