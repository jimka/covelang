# Parsing

What the two-pass parser and name resolution cannot tell apart; known gaps only.

## Known gaps

- At file scope, where pass 1 knows only the module's earlier declarations, a type declared later or named through a module is read as a value and rejected where C reads either, as in `sizeof(Later)`; a macro argument where only a type may stand, as in `offsetof(Later, x)`, is read as a type (macro-calls.md).
- An identifier directly before a string literal, or after one on the same line, is always read as a string macro, so a missing `,` between them (`printf("%d\n" x)`) is left to the C compiler.
- A qualified function-like macro call as a type (`m::VEC(int) *p`) is read as an expression (macro-calls.md), and an object-like macro that expands to specifiers, `#define CONST const` or `#define API __attribute__((…))`, is still a parse error where used.
