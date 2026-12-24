# Deferred statements

The keyword `defer`, block scope as in ISO/IEC TS 25755, no `errdefer`; a later declaration of a name a pending defer uses is an error.

## Decisions

Deferred statements (spec 7.12, user decisions, 2026-11-28): the keyword is `defer`, not `_Defer` plus a macro; block scope as in ISO/IEC TS 25755, not Go's function scope; no error-only `errdefer` for now (spec section 9); and a declaration of a name a pending defer's statement uses is a Cove error, since the copies at later exits would refer to it instead.

## Plan choices

Plan choices, not the user's and open to change (`plans/implemented/defer-statement.md`): `defer` only as a block item; no labels or `static` and `thread_local` declarations in a deferred statement; no copy at a `}` after a jump; copies keeping the deferred statement's lines.

## Known gaps

- A macro's expansion in a deferred statement, which the capture rule does not see (next item), may name what a local declared later hides, so the copy at a `return` in that local's block reads the local. Where it is a constant and gives an array's length, the copy's array has another length than the statement's as written: with `enum { kd = 7 };` and `#define KDO kd` in a header, `defer { char b[KDO]; }` and a later `constexpr int kd = 3;`, `b` has 3 elements in the copy there. Cove takes such a length as unknown, so its slices follow the array, and constant bounds and indexes are checked at run time.
- Deferred statements: the capture rule sees the names written in a deferred statement, not those a macro's expansion uses (`LOG(x)` expanding to `fprintf(log_file, …)`) or those in attribute arguments; a preprocessor line inside a deferred statement is printed with every copy; a block that ends in an `if` whose branches all jump still gets copies at its `}`, which `-Wimplicit-fallthrough` may flag before a following `case`; a `[[fallthrough]];` that ends a block holding a `defer` is followed by the copy, which C rejects (put it after the block); `longjmp` into or out of a deferred statement is left to C.
