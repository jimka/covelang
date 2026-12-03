# Auto-deref

At any pointer depth; arrays do not decay for `.`; object-like macros and function-like macro calls are typed; `?:` and `_Generic` have C23's types.

## Decisions

Auto-deref on `.` applies at any pointer depth, and arrays do not decay for `.` (spec 4.1). `arr.x` is an error, because a future `arr.m()` should mean a method on the array, not on its first element; auto-deref at any depth closed what used to be a spec open question. Object-like macros are typed (spec 2.4, user decision 2026-11-17): one whose expansion is an expression has the C type of that expansion (`stdout` is `FILE *`, `NULL` is `void *`), so `.` auto-derefs it (`stdout.x` → `stdout->x`); function-like macros were C, not Cove, with `.` on their result plain C, until the user's decision of 2026-11-30 (macro-calls.md) made a call's result typed, so `.` auto-derefs `FIRST(nodes).value`.

Not the user's; open to change (`plans/implemented/unknown-reasons.md`, 2026-12-02): `?:` and `_Generic` are typed as C23 6.5.15 and 6.5.1.1 type them. A null pointer constant is decided where Cove can tell it: a constant 0 it evaluates, or one cast to `void *`; a macro by libclang's value question where it is used (a line `__typeof__(nullptr) __cove_null__ = (X);`, valid exactly for one); a macro call by the same line of its question, unless stand-ins, never constants, took the place of operands that may be, which an operand that is a call, an assignment or an object that is no `constexpr` one rules out; an integer Cove gives no value is none only when an operand rules out an integer constant expression (C23 6.6), else the `?:` has a type Cove cannot tell. A `_Generic` is selected by C's compatibility after lvalue conversion, a type Cove does not model being compatible only with itself. Two pointers to incompatible types and a pointer beside a value that is no null pointer constant are errors, which C23 makes constraint violations and gcc and clang only warn about; so are two branches that are no pointers and of no compatible types, and a string literal beside a `Str` in a `?:` that no `Str` target converts, reported at the module's end, or in a `??` (2026-12-03).

## Known gaps
