# String literals as Str

Only a literal, only std's `Str`, where the checker knows the target; never a `char *` value, a user's `Str` or `Utf8`.

## Decisions

String literals as `Str` (spec 7.7, user decisions, 2026-11-21): a literal converts to std's `Str`, a language item recognized by its symbol, where the checker knows the target is a `Str`; never a `char *` value, never a user's `Str`, never `Utf8`; no literal prefix and no exported macros; the length is `sizeof` minus 1, so the C compiler counts it.

A literal item fills a `Str` member or element whole (spec 7.7). The user's decision of 2026-12-01, that a literal fills a `Str` wherever brace elision places it, lapsed with brace elision itself, which the user rejected on 2026-12-03 ([Brace lists](brace-lists.md)).

`u8` literals are C23's (user decision, 2026-12-04, "let's change trajectory here", replacing the rejection of 2026-12-03 once clang 20 was the only compiler): a `u8` string literal has `unsigned char` elements and a `u8` character constant is an `unsigned char`, typed by libclang as the other prefixed literals are, and neither converts to a `Str`, which only a plain literal does. The 2026-12-03 rejection was made because gcc 13 and clang 18 typed a `u8` string literal differently (supported-c.md).

## Plan choices

Not the user's; open to change (`plans/implemented/ast-structure.md`, 2026-12-02): a literal converts when its type is a `char` array, so `PRId64 "\n"` converts and a literal with a prefixed piece does not.

From plan `str-literal-comparison` (2026-12-23), accepted by the user: a literal converts as the operand beside a `Str` of an operator trait's operator, since the impl's function takes `const Str *`, the target known as an argument's is; `got == "x"` costs what `got.equals("x")` does. `String == "x"` compares `s.as_str()` with the literal, by plan `string-comparisons` (2026-12-23); the literal still converts only to `Str`.

A value of a string type converts to `Str` as an argument for a parameter declared `Str` (plan `str-argument-conversion`, 2026-12-23); a literal's places are unchanged.

## Known gaps

- A string literal in parentheses as a whole static initializer of a `Str` prints as a compound literal, which C does not accept there.
- A literal with a piece libclang does not know, which only the C compiler is asked about, has a type Cove cannot tell, with that piece's reason, so it does not convert to `Str`, and a warning gives the reason where a `Str` is expected (`plans/implemented/unknown-reasons.md`).
- A string literal beside a `Str` in `?:` that no `Str` target converts is reported when its module's check ends (`report_literals_beside_str`), as a target found later may still convert it, so the error comes after those of the lines below it (stack-fixups' question 4; left by the 2026-12-03 stopping rule).
- A literal of several pieces reports only its first piece that cannot join, and gives no type, so a second such piece is reported once the first is fixed (`string_literal_type`; ast-structure's advisory; left by the 2026-12-03 stopping rule).
