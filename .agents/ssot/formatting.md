# Formatting

`cove fmt` lays out Cove code by the Formatting rules of `docs/conventions.md`, each item on a line of its own, adding braces to one-statement bodies and blank lines; line breaks inside a statement stay the writer's; VS Code's Format Document runs it on the editor's text (`docs/build/commands.md`, Formatting).

## Decisions

User decisions, 2026-12-18, on `plans/implemented/cove-fmt.md`:

- Lines that `#if` skips in the build are kept as written.
- Missing braces are added around a one-statement body of `if`, `else`, `for`, `while` and `do`.
- The formatter uses the real parser, with every module's type names known, to tell what each token is.

User decisions, 2027-01-01, on `plans/implemented/fmt-split-and-blank-lines.md`:

- `cove fmt` owns line breaks completely. This reverses the decision of 2026-12-18 to keep the writer's line breaks (gofmt's model).
- It comes in phases. The first splits blocks and statements and adds blank lines before `return`, around a statement over several lines and before the export lines. Formatting the rest of a file whose function body has a syntax error is the next. Breaking, joining and realigning long lines comes later, after a prototype.
- Removing redundant braces and reflowing comments are out for good.
- Blank lines go around an item over several lines in every block and at file scope, not only in function bodies; imports are left out.
- An empty body written over two lines becomes `{}`, as the conventions say.
- No blank line is added next to preprocessor lines, or lines that `#if` skips.
- A `goto` label gets its own line, as `case` does.

User decisions, 2027-01-01, on `plans/implemented/sort-imports.md`:

- The order of module imports stops having a meaning ([c-headers.md](c-headers.md)).
- Sorted imports are five sections with one blank line between them: `std` modules, `ext` modules, other modules, `import c` lines, export lines. Each is in order, except that `import c` lines keep the order they were written in. The names inside `{ }` are sorted too.
- `cove fmt --sort-imports` is opt-in. Formatting never sorts by default.
- The order is alphanumerical: uppercase before lowercase, and a run of digits by its value, as in `A`, `B`, `a`, `b`, `int8_t`, `int16_t`.
- A `/* */` comment belongs to the group of imports below it, a `//` comment to the adjacent line. The style decides, not the number of lines.
- `lib/` is sorted in a commit of its own; `tests/` is left alone.

The editor's commands are in [editor-support.md](editor-support.md), and what goes with a removed import in [unused-imports.md](unused-imports.md).

## Plan choices

Not the user's; open to change (cove-fmt, 2026-12-18). The user approved the plan seeing the first five.

- A line over 120 characters is kept until the later phase; `tools/style_check.py` keeps checking it in the repository.
- Nothing is formatted unless the whole run loads and parses, through declaration collection, with no error; the note `nothing is formatted: cove fmt needs a program that parses` says so.
- A body with a conditional preprocessor line, or lines the build skips, between its head and its last token gets no braces, and a warning at its head instead; a `#pragma` there does not stop the braces. The parser tells it from `Module::skipped_tokens` (`BodyStart::Conditional`).
- A macro argument that is both a value and stringized, as `assert`'s, is formatted; only arguments libclang gives no value role, attribute arguments and a type macro call's arguments stay as written (`TokenRole::Verbatim`).
- A `goto` label is indented with the statements around it.
- The parser records one `TokenMark` per token for every command, not only for `cove fmt`.
- A continuation line keeps lining up with the token it lined up with, by old column, else moves as its statement does, from the old column of the first token or comment on the line the statement started on; alignments are not recomputed from the grammar.
- Blank lines are removed in runs over one, after a `{`, before a `}` and at the start of the file.
- End-of-line comments on consecutive lines line up four columns past the longest code among them, unless that passes 120 columns, when a comment keeps four spaces after its own code.
- Before writing, the output is lexed and compared with the input; a difference is reported as a bug in `cove fmt` and leaves the file as it was.
- A source file is replaced by a rename, so that a failed write loses nothing (`plans/implemented/lost-writes.md`, 2026-12-27). A file in a directory that takes no new file is therefore an error, not written in place, and a hard link to a formatted file keeps the old text.
- In a project every module of `source/` is loaded, as an import finds it, and formatted, test files included; with a file, that file alone; `--libraries` adds the modules read from `COVE_PATH` and the system directory.
- A module with target files is formatted from the file this run's target picks; each file of `source/` no module is in, another target's file among them, is named in a note after formatting and left alone, for a run with its target's `--cflag --target=…` to format. Naming a target file as an entry file stays an error for every command (spec 2.7).
- `--check` lists and `--print FILE` prints, and they exclude each other; `--unsaved` needs `--print`, so the editor's unsaved text is never written.
- The extension replaces only the part between the common prefix and suffix of the old and new text, gives no edit when the document changed while cove ran, and runs only in a trusted workspace.

Plan choices of fmt-split-and-blank-lines, 2027-01-01:

- One function, `starts_line`, decides for every token whether it starts a line. The parser marks only where an item starts, not where it ends.
- `{` and `else` on lines of their own join the line before, unless a comment line or a preprocessor line stands between.
- A comment with code after it goes with that code; before a block's `}` it gets a line of its own. A line holds one end-of-line comment, so a second one goes on the next line.
- An end-of-line comment goes at the end of the output line that holds the end of the signature of the declaration it documents, by the rule of the index (`Indexer::docs`): of the signatures that end on the comment's line, that of the declaration that starts first. The parser marks those ends (`TokenMark::signature_end`). One that documents nothing stays after its code, or goes on the next line, with a blank line below it, where the line before it joined ends a signature. So comments may change their order, and the safety check compares them without it.
- `[[doc(abs)]]; int z = 0; // c`, in which both the doc statement and `z` have the comment, leaves it to the doc statement; `z` loses it.
- A blank line asked for above an item goes above the comment lines directly over it. None is asked for above the first item of a block or after a label, or above a `case` or `default` label.
- `tools/style_check.py` keeps its nine rules, as `fmt/std` reads only what a build for the host reads.

Plan choices of sort-imports, 2027-01-01:

- `--only-imports` stops after the import pre-pass, so it works where the code does not parse; of the two options the last one given wins.
- Export lines come in the order modules, C headers, lists. Lists are not merged, and no list is broken or joined.
- A list with a comment before the line's `;` keeps its order, as Cove cannot tell whether the comment is about one name or several.
- A heading goes to the top of the section that holds the line below it. A `//` comment with a blank line or a heading below it is a heading too, and keeps that blank line.
- The comments above the first import that may be about the file stay: the one that starts the file, every `//` and every `/** */`, with what stands above them. Another first import gets a blank line below them.
- A `/* */` comment before an import on its source line is that import's, also after another import's `;`, as `cove fmt` splits such a line before the comment.
- End-of-line comments do not line up across the end of the import section, also in plain `cove fmt`, so that no option moves a comment that another wrote.
- The modules of an import cycle follow the order of names too, where they followed their bytes.
- The sorted section is laid out by the `Formatter` like any other lines.

## Known gaps

- A comment above a line documents what starts that line. Above an unnamed enum, struct or union, or an impl, written on one line, it documents the first member; once the block is split, it documents nothing: `gap:comment-above-a-split-block`. In the same way a declaration that is not the first thing on its line, as after a `}`, loses the comment above the line once it stands on a line of its own. Closing the gap needs a wider doc rule, by which the comment above such a block documents its first member.
- After a typed discard, as in `int _, int _ = pair(); int kept = 0; // c`, the comment goes to the discard, as the parser does not tell it from a variable named `_`; `kept` loses it: `gap:comment-after-a-typed-discard`.
- A comment after a `}`, with the name that the block's declaration gives on the next line, as `} // a` and then `Key; // b`, becomes the doc comment of `Key`, as the name joins the `}`; `// b` goes on the next line: `gap:comment-before-a-joined-name`.
- After a body that gets no braces, as preprocessor lines stand inside it, an `else` or the `while` of a `do` that is not lined up with its statement goes to a column of its old neighbours, as `line_col` places it as a continuation line; the body's warning names the place: `gap:else-after-an-unbraced-body`.
- A comment followed on its line by one over several lines and then an item keeps its own gap, which a second run makes four spaces: `gap:comments-before-a-split-item`.
