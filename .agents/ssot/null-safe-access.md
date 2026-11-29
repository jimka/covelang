# Null-safe access

`??` and `?.` on pointers only, chains as in C#, no implicit address.

## Decisions

Null-safe access (spec 4.4, 7.4, user decisions 2026-11-21): `a ?? b` takes a pointer `a`, evaluated once, or a `?.` chain written directly before it; `?.` works only on pointers and tests every level auto-deref passes, while `.` never tests; a chain is the postfix sequence after its first `?.`, as in C#, ended by parentheses; it gives a pointer value or null, and any other value only before `??`, after `&`, or thrown away by a statement or `(void)`; giving an address implicitly was rejected; `?.` before a digit lexes as `?`; `??=` is an open question.

## Known gaps

- The lowering of `??` and `?.` needs C23 `typeof_unqual` (gcc 13, clang 16); inside `sizeof`, `typeof` or `_Generic` it assigns temporaries in an operand that is not evaluated, which clang reports under `-Wunevaluated-expression`; a function-like C macro that expands an argument holding one twice assigns its temporaries twice, unsequenced if the expansion is, as with `i++`; `typeof` evaluates an operand of variably modified type a second time; a pointer chain on the left of `=` or before `++`, and `&` on a bit-field or a call at the end of a chain, are reported by the C compiler as not lvalues; a cast to a typedef of `void` does not discard a chain's value; a `goto` or `case` that jumps past an expression statement whose `??` or `?.` operand points to a variably modified type is rejected by the C compiler, its temporary being in scope to the end of the block; `??` after a chain whose value has a type the frontend cannot see tests only the chain, so a null value is not replaced by the default.
