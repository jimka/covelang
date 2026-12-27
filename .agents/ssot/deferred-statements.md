# Deferred statements

The keyword `defer`, block scope as in ISO/IEC TS 25755, no `errdefer`; a later declaration of a name a pending defer uses is an error.

## Decisions

Deferred statements (spec 7.12, user decisions, 2026-11-28): the keyword is `defer`, not `_Defer` plus a macro; block scope as in ISO/IEC TS 25755, not Go's function scope; no error-only `errdefer` for now (spec section 9); and a declaration of a name a pending defer's statement uses is a Cove error, since the copies at later exits would refer to it instead.

## Plan choices

Plan choices, not the user's and open to change (`plans/implemented/defer-statement.md`): `defer` only as a block item; no labels or `static` and `thread_local` declarations in a deferred statement; no copy at a `}` after a jump; copies keeping the deferred statement's lines.

## Known gaps

- Deferred statements: the names a macro uses in a `defer` are those that libclang says its expansion references outside the call (`Checker::check_captures`), so a later declaration of one is an error only where libclang read the call without an error of its own; untold, and so not reported, are the names of a call that does not compile with its stand-ins, as one that dereferences or assigns to a value of a type parameter `T`, where a copy after the later declaration then silently reads that one (`gap:later-name-of-a-macro-over-a-type-parameter`), needs a block's enumerator to be a constant, or expands to a bare `break` or `continue`, those in the arguments of an attribute (`gap:later-name-in-an-attribute-argument`), and an `[[export]]` struct's tag that the expansion only names behind a pointer (`gap:exported-tag-behind-a-pointer`); a preprocessor line inside a deferred statement is printed with every copy (`gap:preprocessor-line-in-a-defer`); a block that ends in an `if` whose branches all jump still gets copies at its `}`, which nothing reaches and clang's `-Wimplicit-fallthrough` does not flag (`gap:copies-after-branches-that-all-jump`); a `[[fallthrough]];` that ends a block holding a `defer` is followed by the copy, which C rejects (put it after the block) (`gap:fallthrough-at-the-end-of-a-defer-block`); `longjmp` into or out of a deferred statement is left to C (`gap:longjmp-out-of-a-defer`).
