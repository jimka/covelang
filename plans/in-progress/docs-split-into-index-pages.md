---
depends-on: [generated-c-compile-fixes]
---

# Split the Large Documents into Index Pages — Implementation Plan

## Overview

Five documents are split into pages, and each main file becomes an index of its pages: [docs/spec.md](docs/spec.md) (12 pages), [docs/rationale.md](docs/rationale.md) (15), [docs/performance.md](docs/performance.md) (5), [docs/build.md](docs/build.md) (7) and [docs/editors.md](docs/editors.md) (5). Each index stays at its old path, and its pages go in a directory of the same name (`docs/spec/`, `docs/rationale/`, …). `docs/tour.md` and `docs/from-c.md` stay whole. The spec keeps every section number, so "spec 7.4" in a compiler message still names the same rule, and the spec's index lists every numbered rule with a link to its page. Section 7 spans five pages, each holding whole consecutive subsections.

The plan runs on `main` after `plans/generated-c-compile-fixes.md` has merged, which edits spec 7.1, 7.4, 7.7 and 7.14. Line numbers here are of `d45ea676` and serve only to orient the reader: the scratch script finds sections by their headings, and every other place is named by its text, so the implementer re-reads line numbers on the branch's base. `<base>` below is the `main` commit the branch starts from.

The text moves unchanged. What changes: a `#` title on each page, heading levels where a page holds one section, the index pages' contents lists, the link targets that point into the moved text, five sentences that said "above" or "below" across a page break, and the `mkdocs.yml` nav. Outside the documents it touches the example check and the prose checker's file globs (`tests/run.sh`, `tools/docs/prose_check.py`), comments that cite a section of a split document, `CLAUDE.md`, `ARCHITECTURE.md`, `WRITING.md` and `.agents/ssot/`. A scratch script, not committed, does the moves and the link updates.

**Budget.** Source code: 2 changed lines of logic (two glob lists), no new logic. Comments and strings outside the documents: at most 80 changed lines. Everything that is not a moved line, over the whole branch: at most **1,000 added and 700 removed lines**, counted by the command in [Verification](#verification). A prototype of the five splits with their nav and links came to 763 added and 521 removed, with section 7 on one page; its four extra pages add about 15 lines (titles and nav).[^prototype]

---

## Architecture Decisions

### Each index stays at its old path, with its pages in a directory of the same name

`docs/spec.md` stays and lists `docs/spec/*.md`; likewise for the other four. The precedent for a page with its own directory of pages is the standard library reference: [docs/std/README.md](docs/std/README.md) and its `nav` section at [mkdocs.yml:65](mkdocs.yml#L65). This plan diverges in one respect: the index is not `docs/spec/README.md`. Keeping the old path keeps every file-level reference valid: `cove`'s own messages ("(docs/build.md)" in [src/main.cpp:235](src/main.cpp#L235) and [src/project/project.cpp:200](src/project/project.cpp#L200), which two project tests check), `CLAUDE.md`'s document list, about 150 comments, and GitHub links to the files. The site's URLs stay the same too: `docs/spec.md` is still `/spec/`, and its pages are `/spec/2-modules/` and so on.[^index-path]

### Pages follow the existing sections

A page holds whole sections or subsections, never part of one. Small neighbouring sections share a page; sections that frame the whole document stay on the index. The tables under [Layout](#layout) fix every page, its title and its sections. A page's sections keep their order in the old file. Three of the rationale's standard-library subsections join a page that is not next to them in the old file: Element access and iteration and the simdutf binding join the containers and text pages, and Hashing and Sorting get their own page.[^std-pages]

### The spec gets a page per numbered section, and section 7 five pages; the index maps numbers to pages

Sections 2 to 9 are a page each, except section 7, which is five pages of consecutive subsections. Section 1, the overview, stays on the index. Every subsection sits whole on one page, so each number and each anchor stays as it was.

| Page `docs/spec/…` | Title | Subsections | Words |
| --- | --- | --- | --- |
| `7-compatibility-and-lowering.md` | 7. Compatibility and lowering (the section's heading and its one-sentence introduction) | 7.1 Supported C, 7.2 Definitions end at the closing brace, 7.3 One declarator per declaration, 7.4 Lowering | about 5,700 |
| `7-5-inlining-and-string-literals.md` | 7.5 to 7.7 Inlining, variadic parameters and string literals | 7.5 Inlining, 7.6 Named variadic parameters, 7.7 String literals as Str | about 2,450 |
| `7-8-tests-and-mocks.md` | 7.8 and 7.9 Tests and mocks | 7.8 Tests, 7.9 Mocks and statics in tests | about 1,500 |
| `7-10-integer-and-vector-types.md` | 7.10 and 7.11 128-bit integers and vector types | 7.10 128-bit integers, 7.11 Vector types | about 2,350 |
| `7-12-defer-exact-parameters-and-slices.md` | 7.12 to 7.14 Deferred statements, exact parameters and slices | 7.12 Deferred statements, 7.13 Exact parameters, 7.14 Arrays as slices | about 4,550 |

The first page keeps section 7's heading as its title, so `#7-compatibility-and-lowering` survives too. The other four titles start with their numbers, so the site's navigation shows where each belongs. The other sections' pages are named by their old anchor (`2-modules.md`); section 7's later pages by the number of their first subsection and a short topic. The headings carry the numbers:

| Old line in `docs/spec.md` | New line |
| --- | --- |
| `## 7. Compatibility and lowering` | `# 7. Compatibility and lowering` in `7-compatibility-and-lowering.md` |
| `### 7.4 Lowering` | `## 7.4 Lowering` in `7-compatibility-and-lowering.md` |
| `### 7.13 Exact parameters` | `## 7.13 Exact parameters` in `7-12-defer-exact-parameters-and-slices.md` |

The index lists each page and, under it, each numbered rule as a link, so a reader with "(spec 7.4)" from a diagnostic finds "7.4 Lowering" in the list, once. Compiler messages and the spec's own cross-references ("(7.4)") stay as they are.[^spec-numbers]

### Headings move up so that each page starts with one `#` title; anchors do not change

Let d be the level of the shallowest heading moved to a page.

- When exactly one heading has level d and the layout gives the page no title, that heading becomes the `#` title, and every heading on the page moves up d − 1 levels.
- Otherwise the layout's new title is written as `# <title>` and a blank line, and every heading moves up d − 2 levels.

| Page | Old headings | New headings |
| --- | --- | --- |
| `spec/7-compatibility-and-lowering.md` | `## 7. Compatibility…`, `### 7.1 Supported C`, …, `### 7.4 Lowering` | `# 7. Compatibility…`, `## 7.1 Supported C`, …, `## 7.4 Lowering` |
| `spec/7-8-tests-and-mocks.md` | `### 7.8 Tests`, `### 7.9 Mocks and statics in tests` | new `# 7.8 and 7.9 Tests and mocks`; `## 7.8 Tests`, `## 7.9 …` |
| `rationale/methods.md` | `## Methods and impl blocks`, `## Const methods`, `## Traits` | new `# Methods and traits`; the three stay `##` |
| `rationale/std-text.md` | `### Strings and text`, … | new `# Standard library text`; `## Strings and text`, … |
| `rationale/std-files.md` | `### Files and paths` | `# Files and paths` |
| `build/queries.md` | `## Queries`, `### For AI agents` | `# Queries`, `## For AI agents` |

A heading's text never changes, so its anchor (GitHub's and the site's, which `mkdocs.yml` makes the same) is the same on the new page. Every new title is unique on its page and holds no code and no colon.[^anchors]

### Every link is updated in place; nothing redirects

Two rules, applied by the scratch script:

1. **Moved text keeps its targets.** A relative link in text that moved down into `docs/<doc>/` gets `../` in front of its path, and a same-page link `#a` becomes `../<doc>.md#a`.
2. **A link into a split document points at the page holding its anchor.** A link to `<doc>.md#a` is resolved against the linking file's directory; `a` is looked up among the headings of the index and its pages, and the link is rewritten to the page that holds it, relative to the linking file. When that page is the linking file, the link becomes `#a`. When `a` is that page's title, the anchor is dropped. A link to a split document without an anchor stays as it is.

| File | Before | After |
| --- | --- | --- |
| `docs/tour.md` | `spec.md#74-lowering` | `spec/7-compatibility-and-lowering.md#74-lowering` |
| `README.md` | `docs/build.md#queries` | `docs/build/queries.md` |
| `docs/rationale/types.md` (moved) | `spec.md#714-arrays-as-slices` | `../spec/7-12-defer-exact-parameters-and-slices.md#714-arrays-as-slices` |
| `docs/rationale/std.md` (moved) | `std/README.md` | `../std/README.md` |
| `docs/build/commands.md` (moved) | `#incremental-builds` | `compiling.md#incremental-builds` |
| `docs/build/projects.md` (moved) | `#coveproject` | `#coveproject` |
| `docs/rationale.md` (index) | `spec.md#9-open-questions` | `spec/9-open-questions.md` |

The script rewrites only link targets that end in `.md`, contain `.md#`, or start with `#`, and only outside code fences. The scope is `README.md`, `WRITING.md`, `ROADMAP.md`, `NOTES.md`, `docs/**/*.md`, and, in the last tooling commit, `CLAUDE.md`, `ARCHITECTURE.md` and `.agents/ssot/*.md`. `research/`, `plans/` and the fixtures in `tests/docs/` stay as written. An old deep link from outside the repository, such as `https://covelang.org/spec/#74-lowering`, lands at the top of the index, whose list names the rule.[^no-redirects]

### A mention that names a section names its page; a plain mention stays

Comments, strings and internal notes cite documents as text, not links. A mention that names a section, by `, <Section>`, `(<Section>)`, `'s <Section>` or "the <Section> section of", names the page that holds it now. When the section is the page's title, the section name goes. A mention of a document alone stays: the index is still there.

| Before | After |
| --- | --- |
| `(docs/build.md, Testing)` | `(docs/build/testing.md, Testing)` |
| `(docs/build.md, Queries)` | `(docs/build/queries.md)` |
| `(docs/build.md, warn_unused_imports)` | `(docs/build/projects.md, warn_unused_imports)` |
| `(docs/build.md, Options)` | `(docs/build/commands.md, Options)` |
| `the Instruction sets section of docs/build.md` | `the Instruction sets section of docs/build/compiling.md` |
| `in the order of docs/editors.md's list` ([src/sema/extract.cpp:260](src/sema/extract.cpp#L260)) | `in the order of the list in docs/editors/refactoring.md, Extracting a variable` |
| `` `docs/performance.md`'s Limits `` | `` `docs/performance/limits.md` `` |
| `(docs/performance.md, Running it)` ([bench/compare/run.py:131](bench/compare/run.py#L131)) | unchanged: Running it stays on the index |
| `(docs/build.md)` | unchanged |

A key of `cove.project` (`warn_unused_imports`) is in the `cove.project` section, and `Options` is the options table of the Commands section. "docs/build.md's table" in [ARCHITECTURE.md:13](ARCHITECTURE.md#L13) is the Testing section's table of verdicts. Line 541 of `extract.cpp` gets "Extracting a function".[^mentions]

### The example check and the prose checker read one directory level deeper

[tests/run.sh:604](tests/run.sh#L604) loops over `README.md docs/*.md docs/*/*.md`, and [tools/docs/prose_check.py:24](tools/docs/prose_check.py#L24) lists `("README.md", "docs/*.md", "docs/*/*.md")`. `docs/*/*.md` includes `docs/std/*.md`, so nothing that was checked drops out. Each page is a document of its own for `check_doc`: its whole-file examples go into one directory, in order. No example needs a file another page shows: every whole-file example of the spec and the rationale imports only `std` modules and C headers, and the one test file, `clamp_test.cove`, defines its own `clamp`.[^examples]

### One commit per document, done by a scratch script

The branch has one tooling commit for the globs, five documentation commits (spec, rationale, performance, build, editors), one code commit for comments, and one tooling commit for the internal files. Each documentation commit moves one document, updates every link into it, and changes its `nav` block, so the site builds at every commit. A Python script outside the repository does the moves and the links, from the tables under [Layout](#layout); it is not committed. Reviewers see moved text with `git show --color-moved`.[^commits]

### The decisions go into the documentation-writing area

[.agents/ssot/docs-writing.md](.agents/ssot/docs-writing.md) gets the user's decisions of 2026-12-11 and this plan's choices, and its line in [.agents/ssot/README.md:95](.agents/ssot/README.md#L95) gets a clause. The text is in step 10.

---

## Implementation

### Layout

Line ranges are of `d45ea676`, for orientation only: on `<base>`, after generated-c-compile-fixes, the lines of section 7 differ, and the script works by heading. "Index" rows stay on the index page. A page with no title takes its title from its single top section, per the heading rule.

In the script's data, the first page of section 7 lists only `7. Compatibility and lowering`, so 7.1 to 7.4 follow their parent; the other four pages list their subsections by heading.

**`docs/spec.md`** keeps lines 1–21 (title, byline, `## 1. Overview`). Contents sentence: *The specification has nine numbered sections. Section 1 follows the list. Each other section is a page of its own, except section 7, which spans five pages. A rule cited by its number, as in "(spec 7.4)" in a compiler message, is listed under the page that holds it.*

| Page `docs/spec/…` | Title | Sections | Old lines |
| --- | --- | --- | --- |
| `2-modules.md` | (from section) | 2. Modules, with 2.1–2.7 | 22–250 |
| `3-impl-blocks-and-traits.md` | (from section) | 3. Impl blocks and traits, 3.1–3.8 | 251–428 |
| `4-member-access-and-auto-deref.md` | (from section) | 4. Member access and auto-deref, 4.1–4.4 | 429–496 |
| `5-composition.md` | (from section) | 5. Composition, 5.1–5.6 | 497–583 |
| `6-return-values.md` | (from section) | 6. Return values, 6.1–6.4 | 584–658 |
| `7-compatibility-and-lowering.md` | (from section) | 7. Compatibility and lowering, its introduction and 7.1–7.4 | 659–875 |
| `7-5-inlining-and-string-literals.md` | 7.5 to 7.7 Inlining, variadic parameters and string literals | 7.5 Inlining, 7.6 Named variadic parameters, 7.7 String literals as Str | 876–1018 |
| `7-8-tests-and-mocks.md` | 7.8 and 7.9 Tests and mocks | 7.8 Tests, 7.9 Mocks and statics in tests | 1019–1054 |
| `7-10-integer-and-vector-types.md` | 7.10 and 7.11 128-bit integers and vector types | 7.10 128-bit integers, 7.11 Vector types | 1055–1158 |
| `7-12-defer-exact-parameters-and-slices.md` | 7.12 to 7.14 Deferred statements, exact parameters and slices | 7.12 Deferred statements, 7.13 Exact parameters, 7.14 Arrays as slices | 1159–1325 |
| `8-generics.md` | (from section) | 8. Generics, 8.1–8.8 | 1326–1622 |
| `9-open-questions.md` | (from section) | 9. Open questions | 1623–1649 |

**`docs/rationale.md`** keeps lines 1–14 (title, introduction, Principles) and 2206–2221 (What Cove leaves out, for now). Contents sentence: *Each feature's section is on one of these pages. The principles and what Cove leaves out follow the list.*

| Page `docs/rationale/…` | Title | Sections | Old lines |
| --- | --- | --- | --- |
| `modules.md` | Modules and export lines | Modules, Export lines | 15–113 |
| `methods.md` | Methods and traits | Methods and impl blocks, Const methods, Traits | 114–222 |
| `member-access.md` | Member access and composition | Dot through pointers, Null-safe access, Composition | 223–319 |
| `return-values.md` | Return values and deferred statements | Must-use results, Multiple return values, Deferred statements | 320–449 |
| `c-headers.md` | C headers, macros and target files | C headers, Checked names and calls, Conditional code, Macro calls, Checked macro calls, No macros of your own, Macros by place, Target files | 450–780 |
| `inlining.md` | Inlining and variadic parameters | Inlining, Named variadic parameters | 781–862 |
| `types.md` | Types and literals | String literals as Str, Arrays as slices, 128-bit integers, Vector types | 863–1098 |
| `generics.md` | (from section) | Generics | 1099–1237 |
| `syntax.md` | Supported C and syntax changes | Supported C, Syntax changes, Inner braces | 1238–1358 |
| `testing.md` | Asserts, tests and scripts | Asserts, Tests, Mocks, Benchmarks, Exact parameters, Scripts | 1359–1602 |
| `std.md` | (from section) | The standard library (its text before the first `###`), Type names and the C library, Errors, Memory and arenas | 1603–1724 |
| `std-containers.md` | Standard library containers | Lists and slices, Pools, Heaps and deques, Maps and sets, Bit sets, Element access and iteration | 1725–1785, 1870–1972, 2185–2205 |
| `std-hashing-and-sorting.md` | Standard library hashing and sorting | Hashing and checksums, Sorting | 1786–1869 |
| `std-text.md` | Standard library text | Strings and text, Numbers as text, Builders and writers, The simdutf binding | 1973–2121, 2172–2184 |
| `std-files.md` | (from section) | Files and paths | 2122–2171 |

**`docs/performance.md`** keeps lines 1–12 (title, introduction) and 735–758 (Running it). Contents sentence: *The figures and the notes on them are on these pages. How to run the comparison follows the list.*

| Page `docs/performance/…` | Title | Sections | Old lines |
| --- | --- | --- | --- |
| `results.md` | (from section) | Results | 13–524 |
| `contenders.md` | (from section) | Contenders | 525–579 |
| `how-it-measures.md` | (from section) | How it measures | 580–626 |
| `llvm-20-against-llvm-22.md` | (from section) | LLVM 20 against LLVM 22 | 627–734 |
| `limits.md` | (from section) | Limits | 759–807 |

**`docs/build.md`** keeps lines 1–4 (title, introduction). Contents sentence: *The reference has these pages:*

| Page `docs/build/…` | Title | Sections | Old lines |
| --- | --- | --- | --- |
| `projects.md` | Projects and packages | Creating a project, Layout, Finding modules, cove.project, Packages | 5–142 |
| `commands.md` | The command line | Commands, Scripts, Watching, Checking | 143–277 |
| `editor-index.md` | Editor index and extract query | The editor index, The extract query | 278–563 |
| `queries.md` | (from section) | Queries, with For AI agents | 564–678 |
| `testing.md` | Tests and benchmarks | Testing, Benchmarks | 679–812 |
| `compiling.md` | Compiling | Instruction sets, The compile commands, Incremental builds, The C header cache | 813–942 |
| `container-images.md` | (from section) | Container images | 943–1008 |

**`docs/editors.md`** keeps lines 1–26 (title, introduction, Installing the extension, Settings) and 389–391 (Other editors). Contents sentence: *Each group of the extension's features has a page of its own. Installing the extension, its settings and other editors follow the list.*

| Page `docs/editors/…` | Title | Sections | Old lines |
| --- | --- | --- | --- |
| `checking-and-navigation.md` | Checking and navigation | Errors and warnings as you type, Navigation, hover and colours | 27–68 |
| `refactoring.md` | Refactoring | Renaming, Extracting a variable, Extracting a function, Changing a signature, Renaming and moving modules | 69–257 |
| `imports-and-completion.md` | Unused imports and completion | Unused imports, Completion | 258–292 |
| `debugging.md` | Building and debugging | Building from VS Code, Debugging in VS Code, What the debugger shows, gdb and LLDB on the command line | 293–372 |
| `limits.md` | (from section) | Limits | 373–388 |

### Index page shape

The index is: its title chunk as it was (the `#` title and the text before the first `##`), a blank line, the contents sentence, a blank line, the contents list, a blank line, then the sections the index keeps, in their old order. The list has one item per page, the page's title linking to the page, and under it one item per `##` heading of the page (after the heading shift), indented four spaces, linking to `<page>#<anchor>`:

```markdown
The specification has nine numbered sections. Section 1 follows the list, and each of the others is a page of its own. A rule cited by its number, as in "(spec 7.4)" in a compiler message, is rule 7.4 on the page of section 7.

- [2. Modules](spec/2-modules.md)
    - [2.1 Placement rule](spec/2-modules.md#21-placement-rule)
    - [2.2 Visibility](spec/2-modules.md#22-visibility)
- [9. Open questions](spec/9-open-questions.md)

## 1. Overview
```

(The example is abridged; the real list has every page and every `##` heading.) Sub-pages get no back link or byline: the site's navigation and the GitHub path give the context.

### The scratch script

Write it outside the repository and run it with the documentation site's Python, `/home/jika/cpp/covelang/build/docs-venv/bin/python`, so that anchors come from the same slug function as the site's: `pymdownx.slugs.slugify(case="lower")(text, "-")`. It has two commands, `split <doc>` and `relink <files…>`, and holds the layout above as data: for each document, its contents sentence and a list of `(stem, title or None, [section headings])`.

`split` reads the document as chunks, a heading line and the lines up to the next heading of any level, with code fences tracked so that a `# comment` line in a `toml` or `sh` block is not a heading. Each chunk goes to the page whose list names its heading, else to the page of the nearest preceding heading of a lower level, else to the index:

```python
stack = []  # (level, stem) of the headings above the current chunk
for chunk in chunks:
    while stack and stack[-1].level >= chunk.level:
        stack.pop()
    chunk.stem = owner.get(chunk.heading, stack[-1].stem if stack else None)
    stack.append((chunk.level, chunk.stem))
```

For each page, in layout order: compute the shift by the heading rule; write the title (if any), then the page's chunks in their old order, each heading shifted and each non-fence line passed through rule 1 of the link rules; strip trailing blank lines and end with one newline. Then write the index: the unassigned chunks in old order, with the contents sentence and list inserted after the level-1 title chunk.

`relink` builds a map from (document, anchor) to file over each split document's index and pages, and a map from each page to its title's anchor. It then rewrites, in each given file, every link that rule 2 covers. It stops with `<file>:<line>: no heading <anchor> in <doc>` when an anchor is not found, so a link cannot silently go stale. Both commands are idempotent, so `relink` runs over the whole scope after each split.

### Wording fixes

Five sentences pointed across what is now a page break. Each gets the smallest change that keeps it true. Make them after the split, in the new files:

| Old place | Old text | New text |
| --- | --- | --- |
| `docs/performance.md:9–11` (index) | `The tables are one run of it, pasted whole, measured on 2026-12-10 at commit 4794612f, as the header below says. The notes after them quote that run, unless they name another measurement.` | `The tables of [Results](performance/results.md) are one run of it, pasted whole, measured on 2026-12-10 at commit 4794612f, as their header says. The other pages quote that run, unless they name another measurement.` |
| `docs/performance.md:612` (`how-it-measures.md`) | `while several contenders choose at run time (above).` | `while several contenders choose at run time ([Contenders](contenders.md)).` |
| `docs/performance.md:749` (index, Running it) | `It takes about 40 minutes on the machine above,` | `It takes about 40 minutes on the machine that [Results](performance/results.md) names,` |
| `docs/editors.md:379` (`limits.md`) | `Only the types in the table above have printers;` | `Only the types in the table of [What the debugger shows](debugging.md#what-the-debugger-shows) have printers;` |
| `docs/spec.md` 7.1, its first paragraph (`7-compatibility-and-lowering.md`) | `unless this document says otherwise` | `unless this specification says otherwise` |

Rewrap `docs/performance.md`'s introduction at its existing 120 columns. The other "above" and "below" in the five documents point within their own page.[^positional]

### The nav

Each split document's entry becomes a section whose first item is the index, without a nav title, so the page keeps its `#` title as its browser title:

```yaml
  - Design rationale:
      - rationale.md
      - rationale/modules.md
      # … every page of docs/rationale/, in the layout's order
  - Language specification:
      - spec.md
      - spec/2-modules.md
      # … spec/7-compatibility-and-lowering.md, then spec/7-5-…, spec/7-8-…, spec/7-10-…, spec/7-12-…, to spec/9-open-questions.md
```

`How std compares` stays inside `The standard library`, as a nested section (`- How std compares:` then `- performance.md` and its five pages, indented under it). `Building Cove programs` and `Editors and debugging` become sections the same way.

---

## Ordered Implementation Steps

1. **Tooling commit: check the documents in `docs/`'s directories.**
    - [tests/run.sh:604](tests/run.sh#L604): `for doc in README.md docs/*.md docs/*/*.md; do`. [tests/run.sh:35](tests/run.sh#L35): the comment's list becomes `README.md, docs/*.md, docs/*/*.md`.
    - [tools/docs/prose_check.py:24](tools/docs/prose_check.py#L24): `DOCUMENTS` becomes `("README.md", "docs/*.md", "docs/*/*.md")`; the docstring at line 11 says `docs/*/*.md`.
    - [CLAUDE.md:17](CLAUDE.md#L17): "`README.md`, `docs/*.md` and `docs/std/*.md` must compile" becomes "`README.md`, `docs/*.md` and `docs/*/*.md` must compile".
    - [WRITING.md:3](WRITING.md#L3): "`README.md`, the pages in `docs/` and the standard library pages in `docs/std/`." becomes "`README.md` and the pages in `docs/` and in its directories, such as the standard library pages in `docs/std/`."
    - Check: `python3 tools/docs/prose_check.py | grep -c '^docs/std/'` prints 25. Commit: "Check the user documents in every directory under docs".
2. **Write the scratch script** per [The scratch script](#the-scratch-script), outside the repository. Nothing to commit.
3. **Documentation commit: split the spec.** Run `split docs/spec.md`, then `relink README.md WRITING.md ROADMAP.md NOTES.md docs/*.md docs/*/*.md`. Make the spec's wording fix. Replace the nav entry at [mkdocs.yml:64](mkdocs.yml#L64) with the spec's section. Run the checks of step 8's list (site, words, examples count) for the spec. Commit: "Split the spec into pages by numbered section", with a body saying the text moved unchanged and that `git show --color-moved` shows it.
4. **Documentation commit: split the rationale.** As step 3, for `docs/rationale.md` and [mkdocs.yml:63](mkdocs.yml#L63). Check that the site's rationale pages hold 36 tab sets. Commit: "Split the design rationale into pages of related features".
5. **Documentation commit: split How std compares.** As step 3, for `docs/performance.md` and [mkdocs.yml:91](mkdocs.yml#L91), with its three wording fixes. Also [ROADMAP.md:64](ROADMAP.md#L64): "`docs/performance.md`'s Limits" becomes "`docs/performance/limits.md`". Commit: "Split How std compares into its results and notes".
6. **Documentation commit: split the build reference.** As step 3, for `docs/build.md` and [mkdocs.yml:92](mkdocs.yml#L92). Commit: "Split the build reference into pages".
7. **Documentation commit: split the editors guide.** As step 3, for `docs/editors.md` and [mkdocs.yml:93](mkdocs.yml#L93), with its wording fix. Commit: "Split the editors guide into pages".
8. **Checks after each of steps 3 to 7** (`<doc>` is the document just split):
    - `NO_MKDOCS_2_WARNING=1 /home/jika/cpp/covelang/build/docs-venv/bin/mkdocs build --strict --site-dir <scratch>/site` exits 0 with no `WARNING` line. Run it by path: the worktree has no `build/docs-venv`, so `make test` would skip the site check without saying so.
    - The words check of [Verification](#verification) prints no `<` line for `<doc>`, except the words its wording fixes replace.
    - `grep -c '^// [A-Za-z0-9_/]*\.cove$'` summed over `docs/<doc>.md docs/<doc>/*.md` equals the count in `git show <base>:docs/<doc>.md` (at `d45ea676`: spec 4, one each in 7.5, 7.6, 7.7 and 7.14; rationale 32; the others 0).
9. **Code commit: name the new pages in comments.** Apply [the mention rule](#a-mention-that-names-a-section-names-its-page-a-plain-mention-stays) to every match of `git grep -nE "docs/(spec|rationale|performance|build|editors)\.md(\`?'s|, [A-Za-z_]| \(|,$)|docs/build\.md in" -- src lib editors tools tests` except the plain lists of documents named in [Verification](#verification). Files: those under *Code commit* in the files table. Rewrap a changed comment within the file's width; in `tests/diagnostics/*/main.cove` keep the same number of lines, since `expected.txt` names line numbers, and in `lib/std/` keep it where the paragraph allows. In [tests/run.sh:217](tests/run.sh#L217) the hint becomes `docs/build/compiling.md (Instruction sets) names the packages`, which `make test` prints. Commit: "Name the documents' new pages in the comments that cite their sections".
10. **Tooling commit: the internal files.**
    - `relink CLAUDE.md ARCHITECTURE.md .agents/ssot/*.md` (it changes the links of `enum-types.md` and `maps.md`).
    - Mentions by the rule: [ARCHITECTURE.md:11](ARCHITECTURE.md#L11) (two, both to `docs/build/editor-index.md`), [ARCHITECTURE.md:13](ARCHITECTURE.md#L13) (`docs/build/testing.md's table`), [Makefile:36](Makefile#L36) (`docs/build/projects.md, Packages`), [Dockerfile:5](Dockerfile#L5) and [.github/workflows/ci.yml:3](.github/workflows/ci.yml#L3) (`docs/build/container-images.md`), [.agents/ssot/deques.md:22](.agents/ssot/deques.md#L22) and [.agents/ssot/ordered-maps.md:34](.agents/ssot/ordered-maps.md#L34) (`docs/performance/limits.md`).
    - [CLAUDE.md:7](CLAUDE.md#L7): after "one page per top-level module with its submodules." add "`docs/spec.md`, `docs/rationale.md`, `docs/performance.md`, `docs/build.md` and `docs/editors.md` are index pages: each lists the pages in the directory of its name, such as `docs/spec/`, which hold its sections." [CLAUDE.md:8](CLAUDE.md#L8): "the feature's `docs/rationale.md` section" becomes "the feature's section in `docs/rationale/`". [CLAUDE.md:21](CLAUDE.md#L21): "which `docs/performance.md` holds as printed" becomes "which `docs/performance/results.md` holds as printed". [CLAUDE.md:22](CLAUDE.md#L22): "(`docs/build.md`, Container images)" becomes "(`docs/build/container-images.md`)".
    - [.agents/ssot/docs-writing.md](.agents/ssot/docs-writing.md), under `## Decisions`, add: "Splitting the large documents (user decisions, 2026-12-11): `docs/spec.md`, `docs/rationale.md`, `docs/performance.md`, `docs/build.md` and `docs/editors.md` are split into pages, and each main file becomes an index of its pages; `docs/tour.md` and `docs/from-c.md` stay whole; the spec keeps its section numbers, which diagnostics cite, and its section 7 spans several pages, each subsection whole on one page in runs of consecutive numbers, with every number and anchor unchanged and the index leading from each number to one place; plan `generated-c-compile-fixes` is implemented and merged first; the split is its own branch, after the pilot and before the rewrite of the remaining pages." Under `## Plan choices`, add: "Plan choices of `plans/implemented/docs-split-into-index-pages.md`, not the user's and open to change: each index at the old path, its pages in the directory of the same name; pages of whole `##` sections, small ones grouped, the rationale's standard library in five pages; the spec a page per numbered section, section 7 in five (7.1–7.4 with the section's heading, 7.5–7.7, 7.8–7.9, 7.10–7.11, 7.12–7.14), section 1 on the index, which lists every numbered rule under its page; sections that frame a document (the spec's overview, the rationale's principles and what Cove leaves out, the comparison's Running it, the editors' installing, settings and other editors) stay on its index; headings move up a level where a page holds one section, so anchors stay; links updated in place, no redirects, `research/` and `plans/` left as written; a mention naming a section names its page, a plain mention stays."
    - [.agents/ssot/README.md:95](.agents/ssot/README.md#L95): before the final period add "; the five large documents split into an index and pages (2026-12-11)".
    - Commit: "Point the internal notes at the documents' new pages".
11. **Final checks**: everything in [Verification](#verification), with one `make test` run through the project's memory-guarded wrapper (one heavy run at a time).

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `tests/run.sh` (glob, comment, hint), `tools/docs/prose_check.py`, `WRITING.md`, `CLAUDE.md` |
| Modify | `docs/spec.md`, `docs/rationale.md`, `docs/performance.md`, `docs/build.md`, `docs/editors.md` (become index pages) |
| Create | `docs/spec/{2-modules,3-impl-blocks-and-traits,4-member-access-and-auto-deref,5-composition,6-return-values,7-compatibility-and-lowering,7-5-inlining-and-string-literals,7-8-tests-and-mocks,7-10-integer-and-vector-types,7-12-defer-exact-parameters-and-slices,8-generics,9-open-questions}.md` |
| Create | `docs/rationale/{modules,methods,member-access,return-values,c-headers,inlining,types,generics,syntax,testing,std,std-containers,std-hashing-and-sorting,std-text,std-files}.md` |
| Create | `docs/performance/{results,contenders,how-it-measures,llvm-20-against-llvm-22,limits}.md` |
| Create | `docs/build/{projects,commands,editor-index,queries,testing,compiling,container-images}.md` |
| Create | `docs/editors/{checking-and-navigation,refactoring,imports-and-completion,debugging,limits}.md` |
| Modify | `mkdocs.yml` (nav) |
| Modify (links) | `README.md`, `ROADMAP.md`, `docs/tour.md`, `docs/from-c.md`, `docs/profiling.md`, and `docs/std/` `README.md`, `bench.md`, `bitset.md`, `deque.md`, `fmt.md`, `hash.md`, `heap.md`, `io.md`, `libc.md`, `list.md`, `map.md`, `mem.md`, `ordered.md`, `pool.md`, `slice.md`, `string.md`, `test.md`, `text.md`, `types.md` |
| Modify (code commit) | `src/main.cpp`, `src/project/test_runner.cpp`, `src/project/test_runner.h`, `src/project/watch.h`, `src/sema/extract.cpp`, `src/sema/extract.h`, `src/sema/index.cpp`, `src/sema/index.h`, `src/sema/query.cpp`, `src/sema/query.h`, `src/sema/unused_imports.cpp`, `src/sema/unused_imports.h` |
| Modify (code commit) | `lib/std/bitset/popcount.x86_64.cove`, `lib/std/hash/crc32.x86_64.cove`, `lib/std/hash/crc32.aarch64.cove`, `lib/std/string/search.x86_64.cove`, `lib/std/text/utf8/scan.x86_64.cove`, `lib/std/text/utf8/scan.aarch64.cove` |
| Modify (code commit) | `editors/vscode/{check,completion,extract,index,module,navigation,refactor,rename,signature}.js`, `tools/cove_mcp.py` |
| Modify (code commit) | `tests/diagnostics/c_header_entry_reliance/main.cove`, `tests/diagnostics/c_header_tested_reliance/main.cove`, `tests/project/{test_c_header_cache,test_c_headers,test_c_probe,test_check,test_enum_types,test_extract,test_index,test_query,test_unseen_c,test_watch}.sh` |
| Modify (tooling commit) | `ARCHITECTURE.md`, `Makefile`, `Dockerfile`, `.github/workflows/ci.yml`, `.agents/ssot/{deques,ordered-maps,enum-types,maps,docs-writing,README}.md` |

`tools/mkdocs/hooks.py`, `tests/project/test_vscode.sh`, `bench/compare/run.py`, `research/`, `plans/` and `tests/docs/` need no change.[^untouched]

---

## Expected Behaviour

1. A compiler message ending "(spec 7.4)": `docs/spec.md` lists `- [7.4 Lowering](spec/7-compatibility-and-lowering.md#74-lowering)`, and the page's `## 7.4 Lowering` heading has the anchor `74-lowering`. "(spec 7.13)" leads the same way to `spec/7-12-defer-exact-parameters-and-slices.md#713-exact-parameters`. Automated by the site build (anchor validation).
2. `README.md`'s table row "Let an AI agent ask about a program's names" links `docs/build/queries.md`; its feature list links `docs/rationale/modules.md#modules` and so on. Automated by the site build, which reads the README as its front page.
3. The site keeps `/spec/`, `/rationale/`, `/performance/`, `/build/` and `/editors/` as the index pages, and adds `/spec/7-compatibility-and-lowering/` and the other 43. Check by listing the built site.
4. The rationale's 36 Cove and generated-C pairs are tabs: the built pages under `rationale/` hold 36 `class="tabbed-set` in total.
5. `make test` compiles the 36 whole-file examples, named like `docs/rationale/testing.md:<line>`; `clamp_test.cove` is checked in a project holding `score.cove` and itself.
6. `python3 tools/docs/prose_check.py` lists `docs/spec/2-modules.md` and the other pages.
7. `cove init --cc gcc x` still ends its message with "(docs/build.md)", and that file exists. `run.py`'s "(docs/performance.md, Running it)" still names a section of that page.
8. `https://covelang.org/spec/#74-lowering`, an old deep link, shows the top of the spec's index (manual; see Non-Goals).

---

## Verification

- **Site**: the `mkdocs build --strict` of step 8 exits 0 with no warning, and `grep -o 'class="tabbed-set' <site>/rationale/index.html <site>/rationale/*/index.html | wc -l` prints 36.
- **No word lost**, for each `<doc>`:

    ```sh
    words() { sed -E 's/\]\([^)]*\)/]/g; s/^#+ //' "$@" | tr -s '[:space:]' '\n' | sort; }
    diff <(git show <base>:docs/<doc>.md | words) <(cat docs/<doc>.md docs/<doc>/*.md | words) | grep '^<'
    ```

    prints nothing for the rationale and the build reference; for the others only the words their wording fixes replace ("document" for the spec; "the", "below", "notes", "after", "them", "(above).", "above," for the comparison; "above" for the editors). The prototype printed nothing for all five before the wording fixes.
- **Section 7**: each of the 14 headings `## 7.1 …` to `## 7.14 …` occurs once in `docs/spec/7-*.md`, and in the order of its number when the five pages are read in nav order: `cat docs/spec/7-compatibility-and-lowering.md docs/spec/7-5-*.md docs/spec/7-8-*.md docs/spec/7-10-*.md docs/spec/7-12-*.md | grep -oE '^## 7\.[0-9]+' | tr '\n' ' '` prints `## 7.1 ## 7.2` and so on to `## 7.14`. The spec's index holds each `#7<n>-` anchor link once: `grep -oE '#7[0-9]+-[a-z0-9-]+' docs/spec.md | sort | uniq -d` prints nothing, and `grep -cE '^    - \[7\.[0-9]+ ' docs/spec.md` prints 14.
- **Links**: `git grep -nE '(^|[^-[:alnum:]])(spec|rationale|performance|build|editors)\.md#' -- . ':!plans' ':!research' ':!tests/docs' | grep -vE 'spec\.md#1-overview|rationale\.md#(principles|what-cove-leaves-out-for-now)|performance\.md#running-it|editors\.md#(installing-the-extension|settings|other-editors)'` prints nothing.
- **Mentions**: `git grep -nE "docs/(spec|rationale|performance|build|editors)\.md(\`?'s|\`?, [A-Za-z_]|\` section| \(|,$)|docs/build\.md in" -- . ':!plans' ':!research'` matches only these plain lists and the one kept section: `bench/compare/run.py` (Running it), `src/main.cpp` ("docs/editors.md, docs/profiling.md"), `tests/project/test_bench.sh`, `tests/project/test_cove_test.sh`, `tests/project/test_debug_info.sh` and `ROADMAP.md:38` (a plain mention followed by a comma).
- **Examples and checks**: `make test` passes in full, through the memory-guarded wrapper; `ls README.md docs/*.md docs/*/*.md | wc -l` prints 78 (34 before).
- **Budget**: with `C='-c color.diff.oldMoved=blue -c color.diff.newMoved=blue -c color.diff.oldMovedAlternative=blue -c color.diff.newMovedAlternative=blue'`, `git $C diff --color=always --color-moved=plain <base> HEAD -- . ':!plans'` piped to `grep -c $'^\e\[32m+'` prints at most 1,000, and to `grep -c $'^\e\[31m-'` at most 700. Moved lines are blue and not counted.
- **Review aid**: `git show --color-moved=dimmed-zebra <commit>` shows each documentation commit as moved blocks plus the titles, lists and links.

---

## Documentation Impact

- `CLAUDE.md`: the document list, the rationale rule, the `make test` globs, the results page and the container-images page (steps 1 and 10).
- `WRITING.md`: its scope sentence (step 1); its links follow the relink (steps 3 to 7).
- `.agents/ssot/docs-writing.md` and its index line (step 10).
- `ARCHITECTURE.md`: three mentions; no stage changes, so no paragraph is rewritten.
- The documents themselves are the change. No spec rule, rationale, tour or `docs/std/` content changes meaning.

---

## Potential Challenges

- **`#` lines in code blocks.** `toml` and `sh` blocks hold `# comment` lines; the script tracks fences, or it would cut a section there.
- **Link-shaped text in code spans.** `` `fps[0](1)` `` in `docs/build.md` looks like a link; the script rewrites only `.md` and `#` targets, so it is left alone.
- **Line numbers in diagnostics tests.** A rewrapped comment that gains a line in `tests/diagnostics/*/main.cove` shifts every diagnostic of `expected.txt`; keep the line count.
- **The site check is skipped in a fresh worktree.** `make test` sets `MKDOCS` only when `build/docs-venv` exists there; run the main tree's `mkdocs` by path as step 8 says.
- **Branches that edit the five documents.** A branch written against the old files conflicts. `plans/generated-c-compile-fixes.md` merges first (frontmatter `depends-on`), so its spec edits are in the text this plan moves; start the branch from `main` after that merge and use that commit as `<base>`. Its added sentences in 7.1, 7.4, 7.7 and 7.14 shift section 7's line numbers, which is why the layout's line ranges are for orientation and the script cuts by heading.
- **Material's section index.** `navigation.indexes` attaches only `index.md` or `README.md` to a section, so the index shows as the section's first page rather than as the section's own link.

---

## Critical Files

- [docs/std/README.md](docs/std/README.md) and [mkdocs.yml:59](mkdocs.yml#L59): the precedent of an index and its pages in the nav.
- [tools/mkdocs/hooks.py:26](tools/mkdocs/hooks.py#L26) (`PAIR`) and [:30](tools/mkdocs/hooks.py#L30) (`README_LINK`): why they need no change.
- [tests/run.sh:124](tests/run.sh#L124) (`extract_whole_files`) and [:390](tests/run.sh#L390) (`check_doc`): how examples are checked per document.
- [tools/docs/prose_check.py](tools/docs/prose_check.py): the default globs.
- [plans/implemented/docs-writing-guide-pilot.md](plans/implemented/docs-writing-guide-pilot.md): the rationale's standard-library subsections, the rule that subheadings hold no code or colon, and the review-by-commit grouping this plan follows.
- [.agents/ssot/docs-writing.md](.agents/ssot/docs-writing.md): the area the decisions go to.

---

## Non-Goals

- **Redirects and old anchors.** No redirect plugin, no anchor stubs on the index pages. Links in the repository are updated; a deep link from outside lands at the top of the index, which lists the section.
- **`research/`, `plans/` and `tests/docs/`.** They stay as written; their links to old anchors open the index page.
- **Rewording.** Only the five fixes above, the titles, the contents sentences and the link targets change. The rewrite of each page is later work, one sub-file at a time.
- **`docs/tour.md` and `docs/from-c.md`.** They stay whole (user decision).
- **Plain mentions.** A mention of a split document without a section, `cove`'s messages included, stays.
- **A committed split tool.** The script is used once.

---

## Notes

[^prototype]: The prototype ran the layout of this plan with the scratch script, updated the nav and every link, and built the site with `mkdocs build --strict`: no warnings, 36 tab sets on the rationale pages, every page at the URL this plan gives. The words check printed no `<` line for any document. `git diff --color-moved=plain` counted 5,681 moved lines, 763 added and 521 removed ones outside them, before the wording fixes, comments and internal files, which add about 100 changed lines. It kept section 7 on one page; the four extra pages add four titles with their blank lines, four nav lines and four contents items, about 15 lines.

[^index-path]: Moving each index to `docs/<doc>/README.md`, as `docs/std/` does, would attach it to its nav section, but would change about 250 mentions, among them `cove`'s help and error texts and the two tests that check them (`tests/project/test_options.sh:37`, `tests/project/test_settings.sh:31`). It would also break every GitHub link to the five files. A stub left at the old path would collide with the README on the site, as both would be `/spec/`.

[^std-pages]: The rationale's standard library section is about 11,300 words with 16 subsections, too long for one page. Its subsections' old order mixes topics: Hashing and Sorting sit between Pools and Heaps, the simdutf binding after Files and paths, and Element access and iteration at the end. Grouping by topic gives pages a reader can name; within each page the old order holds, so the moves stay reviewable.

[^spec-numbers]: One page per subsection would give 51 pages, some of 24 words (4.2). One page per numbered section keeps a citation's page easy to find, but section 7 is about 16,500 words, so the user chose to split it (2026-12-11). Its pages group subsections by topic and size: the C a Cove file holds and how it lowers (7.1–7.4), then call-site lowering features, tests, types, and the remaining rules. 7.12 to 7.14 share a page because 7.14 alone (about 2,000 words) and 7.12–7.13 (about 2,550) would each be a page with less in common than the five pages already have; the user suggested 7.10–7.14 as one page, which would be about 6,900 words. Section 7's introduction is one sentence about 7.1 and the rest of the section, so it reads best before 7.1 on the first page, whose title keeps the anchor `#7-compatibility-and-lowering`. Section 1 is 151 words and frames the whole spec, so it stays on the index, where its anchor `#1-overview` also keeps working.

[^anchors]: GitHub and the site (`toc.slugify` in `mkdocs.yml`) both slug a heading from its text: lower case, punctuation dropped, spaces as `-`. The level is not part of it, so `## 7.4 Lowering` keeps `74-lowering`. No two headings of one document have the same text, so no `-1` suffix changes when a document is cut. The pilot made the same rule for subheadings: no code, no colon.

[^no-redirects]: `mkdocs-redirects` maps whole pages, not anchors, and a page's URL does not change here. Anchor stubs would need raw HTML in the index, which GitHub rewrites, for links that no file in the repository still uses.

[^mentions]: About 75 comments cite a section by name, such as "(docs/build.md, The editor index)". Left alone they would still reach the index, but they would name a section that file no longer holds. Plain mentions, about 150, stay true as they are.

[^examples]: `check_doc` writes a document's whole files into one directory, so a later example could import an earlier one. None does: the imports are `std::…` modules and C headers only. Splitting a document can only remove earlier files from that directory, so every example compiles alone as before.

[^commits]: Git detects renames only for files at least half similar, so a page cut from a long document shows as a new file. `--color-moved` marks the moved lines across files instead, as the budget command does. The pilot committed the rationale's rewrite in five groups for the same reason: review one part at a time.

[^positional]: A scan of every "above", "below", "this document" and "this page" in the five documents found these five crossing a page break under this layout. The others refer within their section or page, such as spec 2.4's "(below)" rules and build's "the table below" in The editor index.

[^untouched]: `hooks.py`'s `README_LINK` takes any number of `../`, so a page in `docs/spec/` that links `../../README.md` still reaches the front page, and `PAIR` works per page. `test_vscode.sh` reads no document. `run.py` prints the tables to standard output; where they are pasted is `CLAUDE.md`'s concern, changed in step 10.
