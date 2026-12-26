# API reference

`docs/api/` is generated from `cove check --index` of `lib/` by `tools/docs/gen_api.py` and committed; `make test` checks it is current; doc comments are its Markdown text, with each declaration's cost; `docs/std/` pages are guides.

## Decisions

The API reference (user decisions, 2026-12-12, approving `plans/implemented/std-api-reference.md`):

- WRITING.md's scope includes the doc comments in `lib/`, since they are user-facing text on the website; the later readability rewrite of `docs/std/` covers them too.
- Each entry keeps its link to its source line, so any line shift under `lib/` makes the pages stale, and `make api-docs` regenerates them.

Two checks of the generator (user decisions, 2026-12-15, given to the branch `feature/api-docs-checks` without a plan):

- `make api-docs` works the first time for a new module: a `See:` link to a page of `docs/api/` is judged by the pages the run writes, so a new module's doc comment may link its own page, and a link to a page that no run writes stays a fault, which `--check` names.
- `--doc-format`, and so `make test`'s `api-docs` check, rejects a code span in a public doc comment that names an internal declaration of std, a `static` one or one whose name starts with `_`, which the reference leaves out and a reader cannot look up.

Examples (user decisions, 2026-12-24): a page shows each declaration's `Example:` beneath its `Cost:`, whole; `gen_api.py` checks and writes them for `make test` ([Code conventions](code-conventions.md)).

## Plan choices

Not the user's; open to change (`plans/implemented/std-api-reference.md`):

- The generator reads `cove check --index` of one program that imports every module of `lib/`, with `COVE_HOME` set to the checkout's `lib/`, and checks alone each base file that the host's target files keep out of it; under `--doc-format`'s `--cflag` flags it reads them with the flags, so a module the flags break stops the run (plan std-net's second, unflagged read was undone by plan transparent-union-parameters, 2026-12-23, once every module built under `-D_GNU_SOURCE`); it never parses `.cove` files itself.
- Pages are committed, one per module under `docs/api/<root>/`, plus `docs/api/README.md`; `make test` runs `gen_api.py --check` and fails naming each stale, missing or extra page, or prints a `SKIP api-docs` line with cove's error when pkg-config cannot give simdutf.
- Each entry has an explicit `<a id>` in its heading: the name, `Type.member`, `impl-…` for an impl block, `-2`, `-3` for a repeated id on a page; `tools/mkdocs/hooks.py` gives such a heading that id in the table of contents, so MkDocs does not add a second, colliding one.
- The selection: module-level declarations, fields, enumerators and impl functions that are neither `static` nor named with a `_` part; an impl block when it has a listed function or none; a type gets its impls listed, attached through the name its impl head names, so `File`'s methods show under `File`, not `struct _IO_FILE`, and since plan `impl-resolution-one-source` (2026-12-21) also through each typedef the index's `alias` lines name at an impl's head or function, every impl and function its type has.
- A doc comment is Markdown. A fence names its language and closes, and keeps its lines' indentation; a list item, a line that starts with `-`, `+` or a number and `.` or `)`, stands only in a `Type parameters:`, `Parameters:` or `Returns:` section; outside fences, `<`, `>` and `*` outside a code span, which Markdown pairs across lines but never past a blank line, and a line that starts with `#` stop the generator with the file and line. The generator puts a blank line before each list and fence that follows text. A code span outside a fence that names a declaration, looked up as the declaring file looks names up, links to it, unless it is the entry it is in (since module-and-trait-docs, 2026-12-12).
- A module page shows the module's doc comment after its title; a trait impl's function without a doc comment shows its trait function's after "From `Trait::name`:"; a struct's or union's entry ends with its fields and an enum's with its values, from the index's `value` lines (module-and-trait-docs, 2026-12-12).
- A generic impl's entry shows its doc comment, and the layout check takes the names a `Type parameters:` section must list from the index's `typeparam` lines (plan `type-parameter-docs`, 2026-12-25).
- A cut table row's facts about one declaration go into its doc comment, the contract first, then its cost as its own sentence, a function's, since 2026-12-15, in its `Cost:` section; facts about the module stay in the guide.
- A module page shows its export lines as written, then links each module they pass on whole and each name they pass on from another module to its entry.
- The website lists only `docs/api/README.md` in its navigation; module pages are `not_in_nav`.
- What names an internal declaration (2026-12-15): a code span outside fences, in a module doc comment or in a listed entry's own doc comment, whose text is a name path, `()` allowed, whose last part, or the part before it as in `_Table::find`, is the name of a declaration or member of `lib/` that starts with `_`, or whose last part is that of a `static` declaration of the module, base or target file, or of the module a qualified path's leading parts name, as the documented file binds them, else the one module whose name ends with them, as `crc32::fold_512`; the `T::f` form counts for `_` names only. Only the target files of the host's architecture are read, so another architecture's internal names are checked on that architecture, as the layouts are. Never a span naming a parameter or a declaration the reference lists, which holds public fields and the names a module passes on, nor a C name, which no file of `lib/` declares. A span that holds an expression, `_blocks(s)` or `s.len >= 64`, is not looked at, nor a bare name of another module's static, which names nothing where it stands. Each fault names the file, the span's line, the declaration documented and the span.
- `span` lines carry two more fields, the columns of the first token and of the signature's end, `0` for C declarations; enumerators, impl blocks and compose members have spans.

From plan c-name-doc-statement: a doc statement is an entry of its module's page, headed by its names as written, with the statement as its signature, `_` names included ([Doc comments for C names](c-name-docs.md)).

## Known gaps

- A target file's own doc comments are never shown; the page documents the base file.
- Signatures are quoted as written, without links.
- Source links point at `main`, not at a release.
- A repeated id gets `-2`, `-3` in source order, so a link to one moves when an earlier repeat is added or removed; no guide links one.
- An attribute before `struct`, `union` or `enum` in a definition is not C23 and the C compiler rejects it, (`gap:attribute-before-struct`) so a signature shows a tag's attributes only after its keyword, where C23 puts them.
- Hover and `cove query show` still show whole lines, not the new columns (`gap:whole-lines-shown`).
