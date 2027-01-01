# 10. Formatter

**Formatter** (`src/format/`): `format_program` picks the modules a run formats, in a project those under the source root and with `--libraries` the others, else the entry, and `format_module` gives each one's text, or an error, through a `Formatter`, and sorts its imports when `FormatRequest::imports` says so.

## Pieces and token marks

`collect_pieces` re-lexes the file from offset 0 with `LexRecords`, so the import section, the lines `#if` skips (`Module::skipped`, copied as written by `place_raw`, as preprocessor lines are), a `#!` line and every comment are pieces beside the tokens, and finds each token's `TokenMark` by its offset in `Module::tokens`.

## Line breaks, gaps and indentation

An item is a statement, declaration, field, enumerator, label, or function of an impl or trait, and `TokenMark::item_start` marks its first token. An item ends where the next one of its block starts, or where the block closes, so the parser marks no end. `starts_line` alone decides where an output line starts. An item and a block's `}` do. A block's `{` and what goes on after a block's `}`, an `else` or a `defer` join the line before, unless a comment line or a preprocessor line stands between (`LastToken::below` is then not the end of the output). One that cannot join stands at the level of the item (`goes_on`, which `line_col` reads too). Any other token keeps the line break the file has.

`place_token` writes each token by that answer. A token that continues a line gets the file's own gap after a comment, else what `spaced` gives, an ordered list of rules over the two tokens' texts and roles, which keeps a space where the two would lex as one punctuator (`punct_length`).

A token that starts a line gets its indentation from the stack of `Frame`s, pushed by a `Block` `{` or an added one (`push_frame`, `track_braces`, `open_added_body`, `close_bodies`): `inner` for an item, `outer` for the frame's `}`. A continuation line gets the new column of the token on an earlier line of its item that had its old column. Without one it moves as its item did (`Frame::item_shift`), measured from the old column of the first token or comment on the line the item started on (`_indent`).

## Added braces

An added `{` goes on the body's head line. An added `}` waits in `_closes` for the body's end-of-line comment, and `flush_closes` then writes it on a line of its own. From there on `_last` is a block's brace, so added and written braces follow the same rules. A `Conditional` body gets a frame but no braces, and the warning `UNBRACED_BODY` at its head.

## Comments

`place_comment` keeps comments' text. A comment at the end of a line stays after its token (`OutLine::comment`), and `align_comments` lines up those of consecutive lines, four columns past the longest code, unless that passes 120 columns, but not across the end of the import section (`_code`), where the sort may put a blank line or move a line away. Comments after it on the line move with it.

Such a comment goes on the output line of the declaration it documents. The parser marks the last token of each signature that the index looks for a comment at (`TokenMark::signature_end`, [stage 2](2-parser.md)), and `end_signature` keeps in `Documented`, for the line of the file at hand, the output line of the signature whose item starts first, as `Indexer::docs` chooses. Without one the comment goes on the last line, unless that line ends a signature (`OutLine::signs`), which only happens when a `{` or `{}` joined it: then it goes on a line of its own, with a blank line below it (`blank_above`), and documents nothing. A second comment for one line, after an `else` that joined, does the same.

A comment before a token that starts a line starts that line. A line of comments alone waits (`OutLine::waits`) until `joined_lines` gives it the indentation of the next line of code.

## Blank lines

`OutLine::blank` is a blank line above a line. `blank_above` keeps the file's, except at the start and after a block's `{`. The others need no look ahead, as they are set on lines already written. When an item ends, `end_item` knows whether it is over several lines, and `ask_blank` puts a blank line above it and the comment lines over it; `start_item` puts one below it, and between the last import and the first export line. A `return` asks for one above its item. `Frame::first` is the line above which none is asked for, the first of its block or after its last label, and none is asked for next to a raw line.

## Sorting imports

`sort_imports` works on a file's text, the formatted one or, for `--only-imports`, the file's own. It scans the import section, takes `sorted_imports` of it ([stage 1](1-import-pre-pass.md)), and lays that out with a `Formatter` over a `Module` that holds only those lines. Such a module needs no token marks, as each of its lines stands alone already. Then it puts the text above and below back, with one blank line before the code. Its own check compares the section's tokens and comments before and after, in any order (`parts_of`, which `reads_same` uses too).

## Checking and writing the result

`run` then lexes the output and compares its tokens, with the added braces, and its comments, in any order and trimmed of leading blanks, with the input's (`reads_same`); a difference is an error that leaves the file as it was. `format_program` prints `--print`'s file, matched with `std::filesystem::equivalent`, or writes each changed file unless `--check` (`write_source`, [stage 7](7-driver.md)), and prints the paths of those it changed, sorted; then, but for `--print`, it names in a note each file of `Program::source_files` that no module is in, with the reason `why_unread` (`src/modules/`) gives: that it is outside the source root or no `.cove` file, the file of the source root's module of its name, as for another target's target file, or why its path cannot name a module, by `path_problem`, which `module_path_of` reports by too; `--print` of such a file is that error.
