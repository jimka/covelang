# Deferred statements

The keyword `defer`, block scope as in ISO/IEC TS 25755, no `errdefer`; a later declaration of a name a pending defer uses is an error.

## Decisions

Deferred statements (spec 7.12, user decisions, 2026-11-28): the keyword is `defer`, not `_Defer` plus a macro; block scope as in ISO/IEC TS 25755, not Go's function scope; no error-only `errdefer` for now (spec section 9); and a declaration of a name a pending defer's statement uses is a Cove error, since the copies at later exits would refer to it instead.

## Plan choices

Plan choices, not the user's and open to change (`plans/implemented/defer-statement.md`): `defer` only as a block item; no labels or `static` and `thread_local` declarations in a deferred statement; no copy at a `}` after a jump; copies keeping the deferred statement's lines.

## Known gaps

- Deferred statements: the capture rule sees the names written in a deferred statement, not those a macro's expansion uses (`LOG(x)` expanding to `fprintf(log_file, …)`) or those in attribute arguments; a preprocessor line inside a deferred statement is printed with every copy; a block that ends in an `if` whose branches all jump still gets copies at its `}`, which gcc's `-Wimplicit-fallthrough` may flag before a following `case`; a `[[fallthrough]];` that ends a block holding a `defer` is followed by the copy, which C rejects (put it after the block); `longjmp` into or out of a deferred statement is left to C.
