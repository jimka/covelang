# Documentation writing

WRITING.md's six rules for README.md, docs/ and docs/std/, never internal files; Claude rewrites the pages, the rationale first as the pilot and the spec last; prose_check.py a worklist until the rewrite ends, then make test fails a paragraph over 150 words.

## Decisions

Plain documentation (user decision, 2026-12-08): the user documentation is written plainly: one idea per sentence, subject and verb early, names instead of possessive chains, long paragraphs split, and lists or subheadings where a section covers several items; any documentation text written or touched follows this.

The writing guide (user decisions, 2026-12-10, on research/docs-readability.md): the report's six rules are approved as written (rule 6 since amended, below), in `WRITING.md` at the repository root, which CLAUDE.md points to; Claude rewrites the pages from `WRITING.md` in the report's order, the rationale first as the pilot, which the user reviews before the rest, and the spec last, keeping its exact meaning; after the whole rewrite `make test` fails a paragraph above 150 words, and until then `tools/docs/prose_check.py` is only a worklist; the guide never covers the internal files, `CLAUDE.md` (except its pointer), `ARCHITECTURE.md` and `.agents/ssot/`.

Numbers by context (user decision, 2026-12-11, at the pilot's review): rule 6 says that context decides; figures go in a table where the reader compares several of them across items or implementations, and one or two figures that back a single point stay in their sentence.

## Plan choices

Plan choices of `plans/implemented/docs-writing-guide-pilot.md`, not the user's and open to change: prose_check's measure of paragraphs, sentences and words, and its `--before` check of headings, code blocks, link targets, code spans and numbers; its test in `make test` on fixtures in `tests/docs/`; the rationale's standard library section split into sixteen subsections, each with its Why, figures table, Cost and Not chosen; the rationale rewrite committed in five groups of sections.
