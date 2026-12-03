# Line endings

LF only; a file containing a carriage return is rejected.

## Decisions

Source files use LF line endings; a file containing a carriage return is rejected when loaded (spec 7.1), and the lexer has no `\r` handling.

Plan choice of `plans/implemented/exactness-fixes.md`, not the user's and open to change: the first carriage return is reported at its line and column, so the editor shows it in place; `cove.project`'s check keeps its file-wide message.
