# 10. Formatter

**Formatter** (`src/format/`): `format_program` picks the modules a run formats, in a project those under the source root and with `--libraries` the others, else the entry, and `format_module` gives each one's text, or an error, through a `Formatter`.

## Pieces and token marks

`collect_pieces` re-lexes the file from offset 0 with `LexRecords`, so the import section, the lines `#if` skips (`Module::skipped`, copied as written by `place_raw`, as preprocessor lines are), a `#!` line and every comment are pieces beside the tokens, and finds each token's `TokenMark` by its offset in `Module::tokens`.

## Line breaks, gaps and indentation

`place_token` keeps every line break: a token on the line of the one before gets the gap `spaced` gives, an ordered list of rules over the two tokens' texts and roles, which keeps a space where the two would lex as one punctuator (`punct_length`); a token that starts a line gets its indentation from the stack of `Frame`s, pushed by a `Block` `{` or an added one (`push_frame`, `track_braces`, `open_added_body`, `close_bodies`), at `inner` for an item start, `outer` for its `}`, and, for a continuation line, the new column of the token on an earlier line of its item that had its old column, else its item's shift.

## Added braces

Added braces go on the body's head line and after its last token, or on a line of their own (`flush_closes`), where `else` and `while` join them. A `Conditional` body gets a frame but no braces, and the warning `UNBRACED_BODY` at its head.

## Comments and blank lines

`place_comment` keeps comments' text, a line of comments alone waiting (`OutLine::waits`) until `joined_lines` gives it the indentation of the next line of code, and `align_comments` lines up the end-of-line comments of consecutive lines, four columns past the longest code, unless that passes 120 columns. Blank lines collapse to one, with none after a `{`, before a `}` or at the start (`add_blank_line`).

## Checking and writing the result

`run` then lexes the output and compares its tokens, with the added braces, and its comments, trimmed of leading blanks, with the input's (`reads_same`); a difference is an error that leaves the file as it was. `format_program` prints `--print`'s file, matched with `std::filesystem::equivalent`, or writes each changed file unless `--check` (`write_source`, [stage 7](7-driver.md)), and prints the paths of those it changed, sorted; then, but for `--print`, it names in a note each file of `Program::source_files` that no module is in, with the reason `why_unread` (`src/modules/`) gives: that it is outside the source root or no `.cove` file, the file of the source root's module of its name, as for another target's target file, or why its path cannot name a module, by `path_problem`, which `module_path_of` reports by too; `--print` of such a file is that error.
