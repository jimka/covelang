# Macro calls

A function-like macro's call is what the module's C file makes of it, as libclang reads it: a type, a statement that declares names, or a value of the type C gives it; an argument the expansion drops in this build is not checked; where Cove cannot type a call and a decision needs the type, it warns.

## Decisions

The user's decision of 2026-11-30 for the accuracy series (unseen-c-types): types and declarations from function-like macros (`VEC(int) *p = …;`), replacing checked-names-and-calls' transitional rule, and the result types of function-like macro calls, so that auto-deref, must-use, method lookup and diagnostics work on accurate types. This replaces the part of the decision of 2026-11-17 (auto-deref.md) that made function-like macros C, with `.` on their result plain C member access. Checking the role of a macro's kept arguments, argument counts and header macros that collide with Cove names are checked-macro-calls'.

## Plan choices

Not the user's; open to change (`plans/implemented/unseen-c-types.md`).

- libclang answers in the module's C file, with probes after it: `typedef <call> __cove_type__;`, the call as a statement in a function, and, in a question of its own asked only for the error where only a type may come, the call alone at file scope, which says whether it declares there, a declaration libclang made up to recover from an error on its line not counting; and `__typeof__((<call>)) *__cove_result__;`. One parse per question, the last context's unit kept with a precompiled preamble; answers kept in `cove-c-macros.cache` while the header cache is the same.
- A call that names a type is printed as written, its arguments C tokens; where only a type may come, a call that names none is an error rather than a declaration Cove cannot see.
- A statement that is exactly a macro call declares the variables and functions its expansion declares at the statement's level, as C locals of its block; typedefs and tags it declares are not read. An argument that spells a declared name, where libclang's file location of that name lies in the call, is C tokens; the others are values, resolved, checked and lowered.
- A value question writes a literal, a type, an argument the expansion drops, and a name nothing binds or that names a C declaration of the C file, as written, any other argument as `(*(__typeof__(T) *)0)` of its Cove type, defining the Cove structs held by value and declaring those reached through pointers, a Cove enum with its base or `int` as its fixed type; an array stand-in has one element.
- A macro whose replacement is empty or one parenthesized group is never asked about as a type or a declaration; a statement's own call is not asked about its value.
- Where `.`, `?.`, a method call or `??` needs the type of a call Cove cannot type, a warning gives libclang's first error or the type that blocks the question, and what follows: `.` and a method call print as written, `?.` and `??` take the call for a pointer; nowhere else.
- A function-like macro's arguments: per parameter, whether its expansion in this C file holds that argument as a token outside literals, from a string of its expansion with marker arguments (`CName::uses`); a dropped argument is skipped by the parser, as C splits arguments, only parentheses nesting, and printed as written.

## Known gaps

- A macro whose expansion selects what it uses by its arguments' tokens (`CAT(SEL_, a)(b)`, `__VA_OPT__` on an empty argument): `uses` is found with markers, so an argument such a call drops may still be checked.
- A macro type that defines a struct without a tag (`#define VEC(T) struct { T *items; }`) is one type per distinct call text to Cove, while each use is its own type in C; the C compiler reports an assignment between two of them, and such an answer is not cached across runs.
- A qualified macro call as a type (`m::VEC(int) *p`) is read as an expression.
- A call C cannot type with Cove's stand-ins (an argument pasted into a name, one used as a constant expression, one naming a local of the caller, a type parameter in a generic body) keeps the unknown type; a warning says so where its type is needed, and nowhere else. A result that depends on an array argument's size may differ, as the stand-in has one element.
- Declarations a macro call expands to outside a function body are an error that says to put the call in a header, since reading them needs the call in the module's C file, which libclang reads before the parser finds the call.
- A name a macro call statement declares whose declaration libclang finds invalid, as one whose type names the caller's local, has the unknown type, and its uses get no warning that Cove cannot tell.
