# Std doc comments

Every declaration in `lib/std` has a doc comment, shown on hover and in completion; the index carries function types.

## Decisions

Std doc comments (user decisions, 2026-11-28): every std library symbol gets a clear doc string, shown on hover and in completion; the scope is everything in `lib/std`, not only the public API: exported functions, types, fields, methods, enumerators and constants, and also static helpers and private `_` fields; the index carries function return types, and completion's `return` rule reads the function's type from the index instead of the declaration's text ("Yes, fold it in").

## Plan choices

Plan choices, not the user's and open to change (`plans/implemented/std-doc-comments.md`): the extension finds the comment in the source lines it already reads, with no compiler change for comments: the comment ending the declaration's line, which wins, else the block or run of `//` lines ending directly above it, any comment form, in Cove files and C headers alike, shown as Markdown after hover's type; completion reads it lazily through `resolveCompletionItem`; the std convention (`/** … */` above, a trailing `//` for fields, enumerators and one-line declarations in a group, notes for maintainers in bodies, group comments followed by a blank line) and its coverage check in `test_vscode.sh` through `commentOf`; how the function types are given: a function's `top` line's detail is its declared type and an impl function's impl moves to an optional eleventh field, replacing the earlier ten-field plan choice, a method call's `use` line has the method's type as called, and the `return` rule tests the `top` record's type for `void (`. Since the editor-accuracy-index plan (2026-12-01): the comment is the one ending the declaration's signature's last line, else the one ending directly above its first line, both from its `span` line; a C header's is shown as plain text, a Cove file's as Markdown; the impl is the twelfth field, `container`, of every record, after the access; the coverage check reads the spans as hover does.
