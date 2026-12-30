# Documentation writing

WRITING.md's six rules for README.md, docs/, docs/std/ and lib/'s doc comments, never internal files; Claude rewrites the pages, the rationale first as the pilot and the spec last; prose_check.py a worklist until the rewrite ends, then make test fails a paragraph over 150 words.

## Decisions

Plain documentation (user decision, 2026-12-08): the user documentation is written plainly: one idea per sentence, subject and verb early, names instead of possessive chains, long paragraphs split, and lists or subheadings where a section covers several items; any documentation text written or touched follows this.

The writing guide (user decisions, 2026-12-10, on research/docs-readability.md): the report's six rules are approved as written (rule 6 since amended, below), in `WRITING.md` at the repository root, which CLAUDE.md points to; Claude rewrites the pages from `WRITING.md` in the report's order, the rationale first as the pilot, which the user reviews before the rest, and the spec last, keeping its exact meaning; after the whole rewrite `make test` fails a paragraph above 150 words, and until then `tools/docs/prose_check.py` is only a worklist; the guide never covers the internal files, `CLAUDE.md` (except its pointer), `ARCHITECTURE.md` and `.agents/ssot/`.

Numbers by context (user decision, 2026-12-11, at the pilot's review): rule 6 says that context decides; figures go in a table where the reader compares several of them across items or implementations, and one or two figures that back a single point stay in their sentence.

Splitting the large documents (user decisions, 2026-12-11): `docs/spec.md`, `docs/rationale.md`, `docs/performance.md`, `docs/build.md` and `docs/editors.md` are split into pages, and each main file becomes an index of its pages; `docs/tour.md` and `docs/from-c.md` stay whole (superseded 2026-12-27, below); the spec keeps its section numbers, which diagnostics cite, and its section 7 spans several pages, each subsection whole on one page in runs of consecutive numbers, with every number and anchor unchanged and the index leading from each number to one place; plan `generated-c-compile-fixes` is implemented first, and the split's branch stacks on it, the two merging in order; the split is its own branch, after the pilot and before the rewrite of the remaining pages.

A finer split (user decisions, 2026-12-12, at the split's review): one topic per page in the rationale and the spec; the rationale gets a page for each `##` feature section and for each of the standard library's sixteen subsections, its principles and what Cove leaves out staying on the index; the spec keeps sections 2 to 6, 8 and 9 a page each and gives section 7 a page per subsection, 7.1 to 7.14, every number and anchor surviving; the branch is rewritten to show one split; the budget overrun of the first split (724 removed lines against 700, and the rewrapped comments past 80 changed lines) is accepted; spec 7.1's citation of constexpr objects stays "(2.2, 7.4)".

Doc comments in scope (user decision, 2026-12-12, on plan std-api-reference): WRITING.md's scope includes the doc comments in `lib/`, user-facing text on the website through the API reference; the later readability rewrite of `docs/std/` covers them too.

C23 citations (user decisions, 2026-12-15): every C23 clause the repository cites is numbered as N3220 numbers it, the public draft of ISO/IEC 9899:2024 on open-std.org, checked against its text; the plan keyword-hover-docs corrected the existing citations that differed. A citation names the narrowest subclause that holds what it cites: two declarations of one name in one block break C23 6.7.1 (General, paragraph 4), while 6.7 stays for the Declarations clause as a whole, such as an attribute declaration (user decision, 2026-12-15).

Splitting the architecture (user decision, 2026-12-26): `ARCHITECTURE.md`, whose ten stages were one paragraph each, is split into a page per stage in `architecture/`, and stays at the root as their index. The split moved the text and kept its sentences; the pages stay internal files, outside WRITING.md's scope and the website.

Splitting the guides (user decision, 2026-12-27): `docs/tour.md`, `docs/from-c.md` and `docs/conventions.md` are split into smaller pages too, since they are daunting to open. This supersedes the decision of 2026-12-11 that the first two stay whole.

The Book of Cove (user decisions, 2026-12-27): the documentation gets a book, `docs/book.md`, that takes a reader from a first program to the end of the standard library, succinct but approachable. Its readers are not assumed to know C. It is started now, before ROADMAP tier 3. The pilot is Part 1 and the grep chapter of Part 3, and the user judges it before the rest is written. The outline has six parts, each with a program; the programs hold for now:

- Part 1, First steps: a guessing game.
- Part 2, Data and memory: a to-do list.
- Part 3, Larger programs: a small grep.
- Part 4, Abstractions: a log analyser.
- Part 5, Systems: a key-value server.
- Part 6, Going further: the log analyser made faster.

`cove init` writes a program that uses `std::io` instead of C's `printf` (user decision, 2026-12-27), so that a newcomer's first project is Cove. That it is the book's first program, which [A first project](../../docs/book/a-first-project.md) runs as written, is a plan choice of `plans/implemented/init-writes-std-io.md`.

The checks of Part 6 (user decision, 2026-12-29): `make test` checks both the changes to the log analyser, by a script that follows the pages' fragments, and the page on zlib, for which the test image installs it.

Release notes (user decision, 2026-12-30): the website links the GitHub repository and has a page of release notes, `docs/releases.md`, whose first text is written from the git history. Its form is Claude's choice, open to change: one page, newest first, with an Unreleased section for what is on `main`, and a list per release of the changes that break code.

## Plan choices

Plan choices of `plans/implemented/book-of-cove-pilot.md`, not the user's and open to change: a chapter's page is its project, each file shown once and whole, with no copy of a program elsewhere; in the book, a `console` block is run by `make test` and its output compared, and a `text` block is not; the pilot's chapter list and the word target of each chapter; `Error` and `Str` imported by name, since `io::Error`, `fmt::Error` and the others would look like different types to a newcomer; plain `//` comments in the programs instead of sectioned doc comments; the book is the beginner's tutorial, and the tour, which assumes C, the quick route.

Plan choices of `plans/implemented/book-data-and-memory.md`, which wrote Part 2, not the user's and open to change: the eleven chapters and the word cap of each; memory taught through what owns it, a `String` first, with no `malloc` or `mem::heap`; a function takes a slice, so a list is handed on as `list[:]`, and no function in Part 2 takes a pointer to a `List`; the arena as one short chapter, with allocator arguments only as a link; AddressSanitizer as the one tool shown; code lines of at most 80 characters, the width of the site's code box.

Plan choices of `plans/implemented/book-larger-programs.md`, which wrote Part 3, not the user's and open to change: the nine chapters and the word cap of each; two chapters for reading a file, line by line and whole; tests and benchmarks on one page of their own, which the user asked for, with the tests first; a written file closed with a test of `close()` and a read one with `defer`; an error of one's own made from `std`'s codes, a list of codes of one's own only as a link; a function that adds to a list takes a pointer to it, `List<Str> *lines`; the leak checker's setting typed once with `export`.

Plan choices of `plans/implemented/book-abstractions.md`, which wrote Part 4, not the user's and open to change: the eleven chapters and the word cap of each; two of `std`'s traits met in use before a trait of one's own; traits of one's own and bounds on one page; a walk through a map as a `while` loop over a pointer, so no `continue` in one; fields compared with `ops::compare`, never two texts in quotes with each other; `get_or` before `get`; the log analyser's groups in an `OrderedMap`, which leaves Part 6 the change to a `Map` to find by measuring.

Plan choices of `plans/implemented/book-systems.md`, which wrote Part 5, not the user's and open to change: the eight chapters and the word cap of each, with no page of its own for lines over a connection; a race shown before its mutex, with ThreadSanitizer as the tool; a server piped into its client, so that a transcript needs no fixed port and no waiting; the session with the running key-value server in a `text` block, which `make test` does not check; its four workers, one of them the main thread, that each accept clients and share one task; its values in memory only.

Plan choices of `plans/implemented/book-going-further.md`, which wrote Part 6, not the user's and open to change: the nine chapters and the word cap of each, the last a farewell without a program; C taught through `fnmatch`, which needs nothing installed, and then zlib, whose page is skipped where zlib is missing and prints no size, as sizes differ between versions; vectors first as values and then for speed, with a case where they lose; the slow part found with `time::Instant` and by leaving steps out, perf only as a link; the log analyser's changes shown as fragments, each after one of four fixed sentences that say where it goes; four threads, each with a report of its own; the measured times in prose, tables and `text` blocks only.

Choices of the architecture split, not the user's and open to change: the type checker in three pages by subject; headings that name a subject, a function or a file; a long sentence whose clauses each have a subject of their own shown as a list, its words unchanged; references between stages as links.

Plan choices of `plans/implemented/docs-writing-guide-pilot.md`, not the user's and open to change: prose_check's measure of paragraphs, sentences and words, and its `--before` check of headings, code blocks, link targets, code spans and numbers; its test in `make test` on fixtures in `tests/docs/`; the rationale's standard library section split into sixteen subsections, each with its Why, figures table, Cost and Not chosen; the rationale rewrite committed in five groups of sections.

Plan choices of `plans/implemented/docs-split-into-index-pages.md`, not the user's and open to change: each index at the old path, its pages in the directory of the same name, named after their headings; the build reference, the editors guide and How std compares in pages of whole `##` sections, small ones grouped; section 7's heading and introduction on the spec's index, with section 1; the standard library's own text on a page of its own, `rationale/the-standard-library.md`; the rationale's pages listed on its index, and grouped in the site's navigation, under eleven topics, section 7's pages under its heading; sections that frame a document (the spec's overview, the rationale's principles and what Cove leaves out, the comparison's Running it, the editors' installing, settings and other editors) stay on its index; headings move up so that each page starts with one `#` title, so anchors stay; links updated in place, no redirects, `research/` and `plans/` left as written; a mention naming a section names its page, a plain mention stays.

Plan choice of `plans/implemented/std-api-reference.md`, not the user's and open to change: `prose_check.py` does not read the generated `docs/api/`.

Plan choice of `plans/implemented/keyword-hover-docs.md`, not the user's and open to change: WRITING.md covers the texts of `WORDS` (`src/lex/words.h`), which hover shows; `prose_check.py` does not read them.

Plan choices of `plans/implemented/guides-split-into-pages.md`, not the user's and open to change: the tour's headings without numbers, its index a numbered list and each page ending with a link to the next; Getting started on the tour's index; the tour's section on C in four pages by topic; the table of C patterns in 16 tables on five pages; a mention in text may name the main file and a section that its index lists, so only the comments that cited the tour's section numbers changed; the document check gives the tour's pages the files that its Modules page shows.
