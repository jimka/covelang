# Parsing

What the two-pass parser and name resolution cannot tell apart; known gaps only.

## Known gaps

- A call argument is read as a type only when it starts with a type keyword or a name known to be a type, so a C typedef from a header reached only through `#include` works alone (`va_arg(ap, my_t)`) but not with a declarator (`va_arg(ap, my_t *)`).
- At file scope, where pass 1 knows only the module's earlier declarations, a type declared later or named through a module is read as a value and rejected, in `sizeof(Later)` as in `offsetof(Later, x)`.
- A member name in a macro argument resolves like any other name, so `offsetof(Pair, b)` with a module-level `b` prints that variable's C name, and the C compiler reports the mistake.
- An identifier directly before a string literal, or after one on the same line, is always read as a string macro, so a missing `,` between them (`printf("%d\n" x)`) is left to the C compiler.
