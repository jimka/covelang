# String literals as Str

Only a literal, only std's `Str`, where the checker knows the target; never a `char *` value, a user's `Str` or `Utf8`.

## Decisions

String literals as `Str` (spec 7.7, user decisions, 2026-11-21): a literal converts to std's `Str`, a language item recognized by its symbol, where the checker knows the target is a `Str`; never a `char *` value, never a user's `Str`, never `Utf8`; no literal prefix and no exported macros; the length is `sizeof` minus 1, so the C compiler counts it.

## Known gaps

- A string literal in parentheses as a whole static initializer of a `Str` prints as a compound literal, which C does not accept there; a literal whose later piece has an encoding prefix (`"a" L"b"`) is wide in C but converted as plain, and the C compiler reports the pointer type.
