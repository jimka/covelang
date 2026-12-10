# Making Cove's documentation readable

Date: 2026-12-10. Scope: why the user documentation (README.md, docs/ and docs/std/) is hard to read, what readable
prose looks like, how to codify it in the repository, and in what order to rewrite the documents.

## Summary

Cove's documentation is accurate but hard to read. Two writing habits cause most of it: sentences that stack several
clauses, and paragraphs that cover many topics at once.

The proposal has three parts:

- A short writing guide in the repository, `WRITING.md`, with rules and before-and-after examples.
- One line in `CLAUDE.md` that points to it, so every contributor and every Claude session follows it.
- Later, a small script that lists the longest sentences and paragraphs: first as a worklist, then as a limit in
  `make test`.

The rewrite itself waits until the open branch stack and its follow-up plans have merged, since they touch 30 of the
34 pages.

## The problem

Two habits make the documents hard to read. Both run through most pages, so this is more than a few bad sentences.

**Stacked clauses.** One sentence carries three or four ideas, joined by commas, with possessive chains such as "the
definition its module's C file leaves". The reader holds every part in mind until the end, then starts over. The
"Macros by place" sentence in the next section is a typical case.

**One paragraph per topic.** The rationale's standard-library section has a "Why." of 2,093 words in a single
paragraph. It covers about fifteen modules and mixes design reasons with dated benchmark figures.

Three documents hold most of the long sentences: spec.md, build.md and rationale.md have 360 of the 495 sentences
over 40 words (73%).

| Document | Sentences | Over 40 words | Longest paragraph (words) |
| --- | --- | --- | --- |
| spec.md | 1,291 | 179 | 618 |
| build.md | 552 | 104 | 605 |
| rationale.md | 744 | 77 | 2,093 |
| editors.md | 282 | 61 | 449 |
| std pages (19) | 718 | 44 | 178 |
| performance.md | 89 | 16 | 218 |
| tour.md | 239 | 7 | 146 |
| from-c.md | 80 | 4 | 183 |
| README.md | 71 | 2 | 108 |
| profiling.md | 52 | 1 | 100 |

Counted on 2026-12-10 over README.md, docs/*.md and docs/std/*.md by a rough script: code blocks and tables are
excluded, and sentence breaks are approximate.

The three largest documents hold most of the work. By share, editors.md is the densest: 22% of its sentences run past
40 words.

## What good looks like

A reader should understand each sentence on the first pass. Six rules get there:

1. One idea per sentence. A sentence that needs "and" to join a second claim becomes two sentences.
2. Subject and verb early. The reader should know who does what within the first few words.
3. Name things instead of chaining possessives. "The definition its module's C file leaves" becomes "what the
   module's C headers define".
4. Active voice, with Cove or the developer as the subject.
5. Short paragraphs. A paragraph makes one point; a section that covers several modules or measurements uses a list
   or subheadings.
6. Numbers in tables. Benchmark figures go in a table, or in How std compares with a link, not inside a sentence.

The opening of the rationale's "Macros by place" shows the difference.

Before:

> A macro means the definition its module's C file leaves, the same in the module's `.c` and in the headers Cove
> prints for it, and the code other modules read gets its module's definitions back around it.

After:

> A macro in a module's code means what that module's C headers define it as. Cove keeps that meaning wherever the
> code ends up: in the module's `.c` file, in the headers Cove writes for it, and in code that other modules
> compile, such as a copy of a generic function. If another module defines the macro differently, Cove puts the
> original definition back around that code.

The second version is longer but reads once. It should still be checked against spec 2.4 before it replaces the
first.

## How to codify it

The rules live in the repository, where every contributor and every Claude session reads them. Each part has a
different job:

| Part | Where | What it does | When |
| --- | --- | --- | --- |
| Writing guide | `WRITING.md` at the repository root, beside `ARCHITECTURE.md` | States the six rules, the rules per document, and before-and-after pairs | Before the rewrite |
| Pointer | One line in the user-documentation bullet of `CLAUDE.md` | Makes the guide a project rule for every session | With the guide |
| Checker | `tools/docs/prose_check.py` | Lists the longest sentences and paragraphs per document | During the rewrite, as a worklist |
| Limit | `make test` | Fails a paragraph above a set word count | After the rewrite |

The guide sits outside `docs/`, so the website does not publish it as a page.

The guide's rules per document:

- The tour and From C to Cove speak to the reader as "you".
- The rationale keeps its sections (what, Cove beside its C, why, cost, not chosen), with a list wherever a section
  covers several items.
- The spec stays normative, but states one rule per sentence.
- The std pages lead with a working example, then tables of names.

Examples teach the style better than rules, so the guide should hold several before-and-after pairs from the real
documents.

The checker measures length, not clarity. It finds the worst places, but the guide stays the standard.

## Scope and order

The rewrite starts once the open branch stack and its follow-up plans have merged: the three compiler fixes and the
seven benchmark-gap plans. Together they touch 30 of the 34 pages, so rewriting earlier would mean conflicts on
almost every page.

The order:

1. Write `WRITING.md` and the `CLAUDE.md` line. Neither touches a documentation page, so this can happen before the
   stack merges.
2. Rewrite the rationale first, as the pilot. It has the longest paragraph by far, and its fixed section layout makes
   a before-and-after easy to judge.
3. Review the pilot, then adjust the guide.
4. Rewrite the tour, From C to Cove, build.md, editors.md and the std pages.
5. Rewrite the spec last and separately. Its wording is normative, so every changed sentence must keep its exact
   meaning.

Out of scope for now: `CLAUDE.md`, `ARCHITECTURE.md` and the `.agents/ssot/` files. They are internal and written in
the same dense style; the guide can cover them later.

Meanwhile, any documentation text that is written or touched follows the six rules, so the problem does not grow.

## Decisions needed

- Approve the six rules, or change them, before `WRITING.md` is written.
- Choose who rewrites the pages: the user by hand, Claude from the guide with the user's review, or a mix.
- Approve the rationale as the pilot document.
- Decide whether the checker becomes a limit in `make test` after the rewrite, and at what paragraph length.
- Decide whether the guide later covers the internal files (`CLAUDE.md`, `ARCHITECTURE.md`, `.agents/ssot/`).
