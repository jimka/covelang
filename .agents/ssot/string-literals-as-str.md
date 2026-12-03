# String literals as Str

Only a literal, only std's `Str`, where the checker knows the target; never a `char *` value, a user's `Str` or `Utf8`.

## Decisions

String literals as `Str` (spec 7.7, user decisions, 2026-11-21): a literal converts to std's `Str`, a language item recognized by its symbol, where the checker knows the target is a `Str`; never a `char *` value, never a user's `Str`, never `Utf8`; no literal prefix and no exported macros; the length is `sizeof` minus 1, so the C compiler counts it.

A literal item fills a `Str` member or element whole (spec 7.7). The user's decision of 2026-12-01, that a literal fills a `Str` wherever brace elision places it, lapsed with brace elision itself, which the user rejected on 2026-12-03 ([Brace lists](brace-lists.md)).

## Plan choices

Not the user's; open to change (`plans/implemented/ast-structure.md`, 2026-12-02): a literal converts when its type is a `char` array, so `PRId64 "\n"` converts and a literal with a prefixed piece does not.

## Known gaps

- A string literal in parentheses as a whole static initializer of a `Str` prints as a compound literal, which C does not accept there.
- A literal with a name piece, as `PRId64 u8"x"`, or one whose macro expands to a `u8` literal has the type libclang 18 gives it, a `char` array, where C23 (6.4.5) and gcc 13 give an array of `unsigned char`, so it converts to `Str` and gcc then warns that the pointer's signedness differs; a literal of literals alone has C23's type (spec 2.4), which clang 18 does not implement, so built with clang 18 the C has a `char` array where Cove shows `unsigned char[]` (plans/implemented/ast-structure.md, audit round 3).
- A literal with a piece libclang does not know, which only the C compiler is asked about, has no Cove type, so it does not convert to `Str` and gives no reason, until plan G's reasons (`plans/unknown-reasons.md`).
