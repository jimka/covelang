# API reference

`docs/api/` is generated from `cove check --index` of `lib/` by `tools/docs/gen_api.py` and committed; `make test` checks it is current; doc comments are its Markdown text, with each declaration's cost; `docs/std/` pages are guides.

## Decisions

The API reference (user decisions, 2026-12-12, approving `plans/implemented/std-api-reference.md`):

- WRITING.md's scope includes the doc comments in `lib/`, since they are user-facing text on the website; the later readability rewrite of `docs/std/` covers them too.
- Each entry keeps its link to its source line, so any line shift under `lib/` makes the pages stale, and `make api-docs` regenerates them.

## Plan choices

Not the user's; open to change (`plans/implemented/std-api-reference.md`):

- The generator reads `cove check --index` of one program that imports every module of `lib/`, with `COVE_HOME` set to the checkout's `lib/`, and checks alone each base file that the host's target files keep out of it; it never parses `.cove` files itself.
- Pages are committed, one per module under `docs/api/<root>/`, plus `docs/api/README.md`; `make test` runs `gen_api.py --check` and fails naming each stale, missing or extra page, or prints a `SKIP api-docs` line with cove's error when pkg-config cannot give simdutf.
- Each entry has an explicit `<a id>` in its heading: the name, `Type.member`, `impl-…` for an impl block, `-2`, `-3` for a repeated id on a page; `tools/mkdocs/hooks.py` gives such a heading that id in the table of contents, so MkDocs does not add a second, colliding one.
- The selection: module-level declarations, fields, enumerators and impl functions that are neither `static` nor named with a `_` part; an impl block when it has a listed function or none; a type gets its impls listed, attached through the name its impl head names, so `File`'s methods show under `File`, not `struct _IO_FILE`.
- A doc comment is Markdown. A fence names its language and closes, and keeps its lines' indentation; a list item, a line that starts with `-`, `+` or a number and `.` or `)`, stands only in a `Parameters:` or `Returns:` section; outside fences, `<`, `>` and `*` outside a code span, which Markdown pairs across lines but never past a blank line, and a line that starts with `#` stop the generator with the file and line. The generator puts a blank line before each list and fence that follows text. A code span outside a fence that names a declaration, looked up as the declaring file looks names up, links to it, unless it is the entry it is in (since module-and-trait-docs, 2026-12-12).
- A module page shows the module's doc comment after its title; a trait impl's function without a doc comment shows its trait function's after "From `Trait::name`:"; a struct's or union's entry ends with its fields and an enum's with its values, from the index's `value` lines (module-and-trait-docs, 2026-12-12).
- A cut table row's facts about one declaration go into its doc comment, the contract first, then its cost as its own sentence, a function's, since 2026-12-15, in its `Cost:` section; facts about the module stay in the guide.
- A module page shows its export lines as written, then links each module they pass on whole and each name they pass on from another module to its entry.
- The website lists only `docs/api/README.md` in its navigation; module pages are `not_in_nav`.
- `span` lines carry two more fields, the columns of the first token and of the signature's end, `0` for C declarations; enumerators, impl blocks and compose members have spans.

From plan c-name-doc-statement: a doc statement is an entry of its module's page, headed by its names as written, with the statement as its signature, `_` names included ([Doc comments for C names](c-name-docs.md)).

## Known gaps

- A target file's own doc comments are never shown; the page documents the base file.
- Signatures are quoted as written, without links.
- Source links point at `main`, not at a release.
- A repeated id gets `-2`, `-3` in source order, so a link to one moves when an earlier repeat is added or removed; no guide links one.
- An attribute before `struct`, `union` or `enum` in a definition is not C23 and the C compiler rejects it, so a signature shows a tag's attributes only after its keyword, where C23 puts them.
- Hover and `cove query show` still show whole lines, not the new columns.
