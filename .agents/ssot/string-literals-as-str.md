# String literals as Str

Only a literal, only std's `Str`, where the checker knows the target; never a `char *` value, a user's `Str` or `Utf8`.

## Decisions

String literals as `Str` (spec 7.7, user decisions, 2026-11-21): a literal converts to std's `Str`, a language item recognized by its symbol, where the checker knows the target is a `Str`; never a `char *` value, never a user's `Str`, never `Utf8`; no literal prefix and no exported macros; the length is `sizeof` minus 1, so the C compiler counts it.

A literal item fills a `Str` member or element whole (spec 7.7). The user's decision of 2026-12-01, that a literal fills a `Str` wherever brace elision places it, lapsed with brace elision itself, which the user rejected on 2026-12-03 ([Brace lists](brace-lists.md)).

`u8` literals rejected (user decision, 2026-12-03, the coordinator's recommendation approved): a `u8` string literal or character constant in a `.cove` file is an error, also on a line the build skips, as the lexer checks it (supported-c, 2026-12-03). A string literal's message says to write a plain literal, which gcc and clang encode in UTF-8, or a `Str` with std: C23 gives its elements `char8_t` (`unsigned char`), gcc 13 follows and clang 18 does not, so Cove cannot type it alike for both compilers. A character constant, `unsigned char` in both, is rejected with it so that `u8` is no prefix of Cove's, its message giving `(unsigned char)'a'`; this replaced ast-structure's rule that typed a literal with a `u8` piece `unsigned char[]`. `u`, `U` and `L` literals keep the types libclang gives them; a `u8` literal in a header macro's expansion is the header's, typed by libclang.

## Plan choices

Not the user's; open to change (`plans/implemented/ast-structure.md`, 2026-12-02): a literal converts when its type is a `char` array, so `PRId64 "\n"` converts and a literal with a prefixed piece does not.

## Known gaps

- A string literal in parentheses as a whole static initializer of a `Str` prints as a compound literal, which C does not accept there.
- A literal whose header macro expands to a `u8` literal has the type libclang 18 gives it, a `char` array, where C23 (6.4.5) and gcc 13 give an array of `unsigned char`, so it converts to `Str` and gcc then warns that the pointer's signedness differs; the header's C is left to libclang, as the 2026-12-03 decision says, and such a header macro is rare.
- A literal with a piece libclang does not know, which only the C compiler is asked about, has a type Cove cannot tell, with that piece's reason, so it does not convert to `Str`, and a warning gives the reason where a `Str` is expected (`plans/implemented/unknown-reasons.md`).
- A string literal beside a `Str` in `?:` that no `Str` target converts is reported when its module's check ends (`report_literals_beside_str`), as a target found later may still convert it, so the error comes after those of the lines below it (stack-fixups' question 4; left by the 2026-12-03 stopping rule).
- A literal of several pieces reports only its first piece that cannot join, and gives no type, so a second such piece is reported once the first is fixed (`string_literal_type`; ast-structure's advisory; left by the 2026-12-03 stopping rule).
