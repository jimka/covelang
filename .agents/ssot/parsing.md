# Parsing

What the two-pass parser and name resolution cannot tell apart; known gaps only.

## Plan choices

Not the user's; open to change (`plans/implemented/editor-accuracy.md`, 2026-12-01): three syntax errors that typing makes are reported and parsing goes on as if the missing token were there: a member name missing after `.`, `->` or `?.` (an empty name at the operator), a name missing after `::` in a body (an empty last segment), and a `;` missing before a token on a later line than the last one consumed; after a missing name, a next token on a later line that could continue the expression gets a `;` before it, unless a bracket the statement opened is still open, so that the next line is a statement of its own (a continuation line, as `area = p.` above `* p.h;`, is then read as a new statement); one error is reported per place; a `;` missing between two tokens of one line still stops the body, as recovering there would split a typo such as `x = 1 y = 2;` into two statements silently; statement-level recovery to the next `;` was rejected, as it drops the statement being typed.

## Known gaps

- At file scope, where pass 1 knows only the module's earlier declarations, a type declared later or named through a module is read as a value and rejected where C reads either, as in `sizeof(Later)`; a macro argument where only a type may stand, as in `offsetof(Later, x)`, is read as a type (macro-calls.md).
- An identifier directly before a string literal, or after one on the same line, is always read as a string macro, so a missing `,` between them (`printf("%d\n" x)`) is left to the C compiler.
- A qualified function-like macro call as a type (`m::VEC(int) *p`) is read as an expression (macro-calls.md), and an object-like macro that expands to specifiers, `#define CONST const` or `#define API __attribute__((…))`, is still a parse error where used.
