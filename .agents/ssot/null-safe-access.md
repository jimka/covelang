# Null-safe access

`??` and `?.` on pointers only, chains as in C#, no implicit address.

## Decisions

Null-safe access (spec 4.4, 7.4, user decisions 2026-11-21): `a ?? b` takes a pointer `a`, evaluated once, or a `?.` chain written directly before it; `?.` works only on pointers and tests every level auto-deref passes, while `.` never tests; a chain is the postfix sequence after its first `?.`, as in C#, ended by parentheses; it gives a pointer value or null, and any other value only before `??`, after `&`, or thrown away by a statement or `(void)`; giving an address implicitly was rejected; `?.` before a digit lexes as `?`; `??=` is an open question.

## Known gaps

- The lowering of `??` and `?.` needs C23 `typeof_unqual` (clang 20); inside `sizeof` or `typeof` it assigns temporaries in an operand that is not evaluated, which clang reports under `-Wunevaluated-expression` (`gap:chain-in-sizeof`); a function-like C macro that expands an argument holding one twice assigns its temporaries twice, unsequenced if the expansion is, as with `i++` (`gap:chain-in-an-argument-expanded-twice`); a cast to a typedef of `void` does not discard a chain's value (`gap:cast-to-a-typedef-of-void`); `??` after a chain whose value has a type the frontend cannot see tests only the chain, so a null value is not replaced by the default, with a warning that says so (`gap:default-after-an-untold-value`).
