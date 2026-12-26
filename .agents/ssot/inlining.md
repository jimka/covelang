# Inlining

`inline` is a hint (a copy in the header), `[[inline]]` forces at the call site; Cove emits copies and the C compiler inlines.

## Decisions

Inlining (spec 7.5, user decisions, 2026-11-18 and 2026-11-19): `inline` on a function is a hint, and stays one (forcing belongs at the call site), that puts a copy of its body in its module's header, and `[[inline]]` before a statement inlines every Cove call in it, an error where a call cannot be inlined; in an `[[inline]]` statement, calls of C functions, macros and function pointers are left alone, and a statement with no Cove call is an error; `[[inline]]` marks only an expression statement, a `return` or a declaration; an exported function whose body uses a `static` name of its module cannot be copied. Cove inlines nothing itself: it emits `static inline` copies for the C compiler (confirmed 2026-11-22); `[[inline]]` forces a generic's call too, through an `always_inline` copy, and was an error where, inside a generic body, an instance's own function without type parameters replaces the callee (user decisions, 2026-11-22), since only printing found that function; since plan `generic-copies` (user decision, 2026-12-26) it is forced there too, as are a bound's method and an operator on a type parameter, and one that cannot be inlined is an error whose note names the copy. `inline` on a parameter of a generic function splits its copies by the function it receives ([Generics](generics.md), user decision, 2026-12-06), and `[[inline]]` before a parameter is an error that names `inline`.

## Known gaps

- An `[[inline]]` callee with `gnu::noinline` gets both attributes, which clang compiles as a call at `-O0` (`gap:inline-and-noinline`); `[[inline]]` anywhere but before a statement, a file-scope declaration or a parameter (after a parameter's first specifier, a member, a `for` clause, before the `_` that starts a destructuring) is ignored, like a misplaced `[[discardable]]` (`gap:misplaced-inline`); a `static` local whose type the frontend cannot see counts as modifiable (`gap:static-local-of-an-untold-type`); at `-O0` each module that calls an `inline` function compiles its own copy.
