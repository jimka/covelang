# Formatting

`cove fmt` lays out Cove code by the Formatting rules of `docs/conventions.md` that change no line break, adding braces to one-statement bodies; VS Code's Format Document runs it on the editor's text (`docs/build/commands.md`, Formatting).

## Decisions

User decisions, 2026-12-18, on `plans/implemented/cove-fmt.md`:

- gofmt's model: the formatter keeps the writer's line breaks and changes only the whitespace between tokens, apart from the braces below.
- Lines that `#if` skips in the build are kept as written.
- Missing braces are added around a one-statement body of `if`, `else`, `for`, `while` and `do`.
- The formatter uses the real parser, with every module's type names known, to tell what each token is.

## Plan choices

Not the user's; open to change (cove-fmt, 2026-12-18). The user approved the plan seeing the first five.

- Line breaks the conventions forbid, such as a one-line body or a line over 120 characters, are kept; `tools/style_check.py` keeps checking them in the repository.
- Nothing is formatted unless the whole run loads and parses, through declaration collection, with no error; the note `nothing is formatted: cove fmt needs a program that parses` says so.
- A body with a conditional preprocessor line, or lines the build skips, between its head and its last token gets no braces, and a warning at its head instead; a `#pragma` there does not stop the braces. The parser tells it from `Module::skipped_tokens` (`BodyStart::Conditional`).
- A macro argument that is both a value and stringized, as `assert`'s, is formatted; only arguments libclang gives no value role, attribute arguments and a type macro call's arguments stay as written (`TokenRole::Verbatim`).
- A `goto` label is indented with the statements around it.
- The parser records one `TokenMark` per token for every command, not only for `cove fmt`.
- A continuation line keeps lining up with the token it lined up with, by old column, else moves with its statement; alignments are not recomputed from the grammar.
- Blank lines are only removed (runs over one, after a `{`, before a `}`, at the start of the file), never added.
- End-of-line comments on consecutive lines line up four columns past the longest code among them, unless that passes 120 columns, when a comment keeps four spaces after its own code.
- Before writing, the output is lexed and compared with the input; a difference is reported as a bug in `cove fmt` and leaves the file as it was.
- A source file is replaced by a rename, so that a failed write loses nothing (`plans/implemented/lost-writes.md`, 2026-12-27). A file in a directory that takes no new file is therefore an error, not written in place, and a hard link to a formatted file keeps the old text.
- In a project every module of `source/` is loaded, as an import finds it, and formatted, test files included; with a file, that file alone; `--libraries` adds the modules read from `COVE_PATH` and the system directory.
- A module with target files is formatted from the file this run's target picks; each file of `source/` no module is in, another target's file among them, is named in a note after formatting and left alone, for a run with its target's `--cflag --target=…` to format. Naming a target file as an entry file stays an error for every command (spec 2.7).
- `--check` lists and `--print FILE` prints, and they exclude each other; `--unsaved` needs `--print`, so the editor's unsaved text is never written.
- The extension replaces only the part between the common prefix and suffix of the old and new text, gives no edit when the document changed while cove ran, and runs only in a trusted workspace.

## Known gaps

None known.
