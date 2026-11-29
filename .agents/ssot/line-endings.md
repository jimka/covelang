# Line endings

LF only; a file containing a carriage return is rejected.

## Decisions

Source files use LF line endings; a file containing a carriage return is rejected when loaded (spec 7.1), and the lexer has no `\r` handling.
