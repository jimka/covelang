# Split the Tour, From C to Cove and the Code Conventions into Pages — Implementation Plan

## Overview

[docs/tour.md](docs/tour.md), [docs/from-c.md](docs/from-c.md) and [docs/conventions.md](docs/conventions.md) are split into 12, 9 and 10 pages. Each main file stays at its path as an index, and its pages go in a directory of the same name (`docs/tour/`, `docs/from-c/`, `docs/conventions/`). The text moves with its wording kept, except where the split forces a change. The user decided the split on 2026-12-27; it replaces the 2026-12-11 decision that the tour and From C to Cove stay whole.

The change also touches [mkdocs.yml](mkdocs.yml) (navigation), [tests/run.sh](tests/run.sh) (two tour pages use a file that another page shows), the links into the three documents, `CLAUDE.md` and `.agents/ssot/`. Nothing under `src/` or `lib/` changes.

**Size budget.** Source code: 0 lines. `tests/run.sh`: at most 12 added lines. Documents, with moved lines not counted: at most 560 added and 420 removed lines, most of them lines whose link targets change. When link targets are ignored, at most 210 lines of the documents are new or changed.[^budget]

`<base>` below is the `main` commit the branch starts from. The line numbers are of `57cacc67` and only orient the reader; the script finds sections by their headings.

---

## Architecture Decisions

### Follow the earlier split

The precedent is [plans/implemented/docs-split-into-index-pages.md](plans/implemented/docs-split-into-index-pages.md), which split the spec, the rationale and three more documents. These rules are taken from it unchanged:

- The index stays at the old path, so `docs/conventions.md` in comments, `cove help` and `CLAUDE.md` still names a file.
- A page's top heading becomes its `#` title and its other headings move up, so anchors stay the same.
- Links are updated in place, and nothing redirects.
- `research/` and `plans/` stay as written.

This plan departs from the precedent in three places: the tour's section numbers, the mention rule, and the splitting of one table. Each has a section below.

### Pages hold one topic and read in a few minutes

[Layout](#layout) fixes every page. Most have 400 to 1,000 words, and the longest has about 1,200. Small neighbouring sections share a page. The tour's Getting started stays on its index, as Installing the extension does in [docs/editors.md](docs/editors.md), so the reader's first page has something to run.

### The tour's section 7 becomes four pages

Section 7, Working with C, is one list of 25 items, most of them about the standard library. Its items are divided over four pages by topic. An item is a line starting `- **Name:**` and everything up to the next such line or heading, code blocks included. Items keep their order within a page. Each of the four pages gets one new introductory sentence, given in the layout.

### The tour's headings lose their numbers

`## 2. Modules` becomes `# Modules`. The new pages from section 7 would otherwise renumber sections 8 to 10. "Section 6" in the text becomes a link to the page, and the index is a numbered list, which shows the order.[^numbers]

### Each tour page ends with a link to the next

The tour is read in order. Its index and every page but the last end with a blank line and one line:

```markdown
Next: [Structs and methods](structs-and-methods.md)
```

The line works on the site and on GitHub alike. The other two documents are looked up rather than read through, so their pages have no such line.[^next]

### The table of C patterns becomes four pages of small tables

The section C patterns and their Cove form is one table of 144 rows. Its rows go to four pages, each with a `##` heading and a table per topic, 16 tables in all. Every table repeats the two header lines. A row's text does not change, and rows keep their order within a table. The section's old heading becomes the label of the four pages in the index and in the navigation.

### A mention in text stays valid when the index lists the section

About 30 comments and notes cite a section in words, such as `docs/conventions.md, Doc comments`. They stay as they are. The rule: **a mention may name the main file and a section when the index lists that section by its exact heading.** Every page title and every `##` heading is on the index, so each cited section is one click away.[^mentions]

Links are different: a link to a section points at the page that holds it.

| Kind | Before | After |
| --- | --- | --- |
| Mention in `src/format/format.cpp` | `(docs/conventions.md, Formatting)` | unchanged |
| Mention in `tests/run.sh` | `(docs/conventions.md, Examples and Markdown)` | unchanged |
| Link in `docs/std/README.md` | `../conventions.md#names` | `../conventions/names-and-files.md#names` |
| Link in `docs/std/list.md` | `../from-c.md#inlining-where-it-pays` | `../from-c/inlining-where-it-pays.md` |
| Link in `README.md` | `docs/tour.md` | unchanged |

### The document check lets a tour page use the tour's `geo.cove`

`make test` compiles each document's whole-file examples in a directory of its own. After the split, `util/mathx.cove` (Traits and extension methods) and `geo_test.cove` (Putting it together) import `geo`, which only the page Modules shows, so both would fail. `check_doc` in [tests/run.sh:703](tests/run.sh#L703) gets an optional second argument, the document whose whole files are put in the directory first. The loop at [tests/run.sh:1307](tests/run.sh#L1307) passes `docs/tour/modules.md` for the tour's other pages. No other whole-file example of the three documents needs a file from another page.[^check-doc]

---

## Implementation

### Layout

"Index" rows stay in the main file. A page without a title takes the title of its one top section. Word counts are approximate.

**`docs/tour.md`** keeps its title, its introduction and Getting started (410 words with the list). Contents sentence: *The tour has these pages, to be read in order. Getting started follows the list.*

| Page `docs/tour/…` | Title | Content, by old heading or item | Words |
| --- | --- | --- | --- |
| `modules.md` | Modules | 2. Modules | 640 |
| `structs-and-methods.md` | Structs and methods | 3. Structs and methods, with its three `###` | 690 |
| `traits-and-extension-methods.md` | Traits and extension methods | 4. Traits and extension methods, with its two `###` | 700 |
| `composition.md` | Composition | 5. Composition, with its two `###` | 400 |
| `return-values.md` | Return values | 6. Return values, with its two `###` | 490 |
| `working-with-c.md` | Working with C | 7. Working with C, items: Calling C from Cove, Methods on C structs, Documenting C names, The C standard library, Variadic functions, Calling Cove from C, Porting C code | 590 |
| `input-output-and-text.md` | Input, output and text | items: Cove-shaped I/O, Strings, Numbers as text, Command-line arguments | 650 |
| `memory-containers-and-algorithms.md` | Memory, containers and algorithms | items: Memory, Containers, Pools, Priority queues, Deques, Hashing, Sorting, Maps, Bit sets | 830 |
| `inlining-vectors-and-math.md` | Inlining, vectors and math | items: Inlining across modules, Instruction sets chosen at run time, Vector types, Matrix types, Math | 570 |
| `generics.md` | Generics | 8. Generics, with Methods on generic structs | 950 |
| `bounds-and-operators.md` | Bounds and operators | Bounds and operators | 940 |
| `putting-it-together.md` | Putting it together | 9. Putting it together, with Testing it; 10. Where next as `## Where next` | 460 |

New introductory sentences, each a paragraph after the page's title:

- `working-with-c.md`: *C code and Cove code call each other directly.*
- `input-output-and-text.md`: *These parts of the standard library read and write files, handle text and read the command line.*
- `memory-containers-and-algorithms.md`: *These parts of the standard library allocate memory, store and find values, sort and hash.*
- `inlining-vectors-and-math.md`: *These features are for the code where a program spends its time.*

**`docs/from-c.md`** keeps its title and introduction (220 words with the list). Contents sentence: *The guide has these pages:*

| Page `docs/from-c/…` | Title | Content | Words |
| --- | --- | --- | --- |
| `adopting-cove.md` | Adopting Cove | Adopting Cove file by file; Reading and debugging the generated C | 530 |
| `calling-c-from-cove.md` | Calling C from Cove | the section | 810 |
| `calling-cove-from-c.md` | Calling Cove from C | the section | 390 |
| `c-that-cove-rejects.md` | C that Cove rejects | the section, one table | 1,020 |
| `modules-headers-and-macros.md` | Modules, headers and macros | rows, below | 820 |
| `files-processes-and-networking.md` | Files, processes and networking | rows, below | 910 |
| `text-memory-and-containers.md` | Text, memory and containers | rows, below | 1,160 |
| `types-functions-and-tests.md` | Types, functions and tests | rows, below | 1,100 |
| `inlining-where-it-pays.md` | Inlining where it pays | the section | 390 |

The four pages of rows form the group *C patterns and their Cove form*. Row 1 is the first row below the table's header, `` `#include "geo.h"` ``, and row 144 the last, `Header guards`:

| Page | `##` heading | Rows |
| --- | --- | --- |
| `modules-headers-and-macros.md` | Modules and headers | 1–4, 6, 8–10, 25, 97–99, 124, 143, 144 |
| | Macros and conditional code | 7, 11–24 |
| `files-processes-and-networking.md` | Files and streams | 26–30, 41–45, 57–59 |
| | Processes and scripts | 31–33, 46, 69 |
| | Networking | 34–40 |
| | Time, threads and random numbers | 47–56 |
| `text-memory-and-containers.md` | Text and numbers | 60–68, 70, 94–96, 134 |
| | Errors and memory | 71–73, 83 |
| | Lists and slices | 74–81 |
| | Other containers | 82, 86, 87, 89–93 |
| | Sorting and hashing | 84, 85, 88 |
| `types-functions-and-tests.md` | Structs and methods | 100–111 |
| | Functions and return values | 112–115, 123, 125–129 |
| | Generic functions and types | 5, 116–122 |
| | Integers, vectors and matrices | 135–142 |
| | Tests and benchmarks | 130–133 |

The script stops unless the table has 144 rows and each number is used once. If the table changed after `57cacc67`, find the added or removed rows with `git diff 57cacc67 <base> -- docs/from-c.md`, adjust the numbers and put a new row under the heading of its topic.

**`docs/conventions.md`** keeps its title and introduction (160 words with the list). Contents sentence: *The conventions have these pages:*

| Page `docs/conventions/…` | Title | Content | Words |
| --- | --- | --- | --- |
| `a-module-written-by-these-rules.md` | A module written by these rules | the section, mostly one code block | 900 |
| `names-and-files.md` | Names and files | Names; Files and modules | 530 |
| `formatting-and-comments.md` | Formatting and comments | Formatting; Comments and numbers | 920 |
| `doc-comments.md` | Doc comments | Doc comments' own text; A function's doc comment | 1,210 |
| `documenting-modules-and-types.md` | Documenting modules and types | What a type parameter's item says; Modules, types and traits | 920 |
| `c-names.md` | C names | the `###` section | 490 |
| `examples-and-markdown.md` | Examples and Markdown | the `###` section | 600 |
| `types-and-declarations.md` | Types and declarations | the section | 520 |
| `functions-errors-and-tests.md` | Functions, errors and tests | Functions; Errors and warnings; Tests and benchmarks | 760 |
| `libraries-and-documents.md` | Libraries and documents | Libraries shipped with Cove; Documents | 860 |

### Index shape

The index is the document's title and introduction, the contents sentence, the list, then the sections it keeps. The list has an item per page and, indented four spaces, an item per `##` heading of that page. The tour's list is numbered; the other two use `-`. The group in From C to Cove is a plain item with its pages under it.

```markdown
2. [Structs and methods](tour/structs-and-methods.md)
    - [Default and named arguments](tour/structs-and-methods.md#default-and-named-arguments)
```

```markdown
- C patterns and their Cove form
    - [Modules, headers and macros](from-c/modules-headers-and-macros.md)
        - [Modules and headers](from-c/modules-headers-and-macros.md#modules-and-headers)
```

### The scratch script

Write a Python script outside the repository and run it with `/home/jika/cpp/covelang/build/docs-venv/bin/python`, so that anchors come from the site's own function, `pymdownx.slugs.slugify(case="lower")(text, "-")`, given the heading without its backticks. The script is not committed. For one document it does this:

1. **Cut** the document into chunks at each heading and, inside the tour's section 7, at each `- **Name:**` line. Track code fences: a `#` line inside a fence is not a heading.
2. **Assign** each chunk to the page that names it, else to the page of the nearest heading above it of a higher level, else to the index.
3. **Write each page.** If the layout's title is the page's one top heading, that heading becomes the `#` title and the rest move up with it. Otherwise write the new title, and the page's top headings become `##`. In the tour, drop the number from each heading. `putting-it-together.md` is the one mixed case: section 9 is the title, and section 10 becomes `## Where next`.
4. **Fix links in moved text.** Outside fences, a relative link to a `.md` file gets `../` in front, and `#a` becomes `../<doc>.md#a`.
5. **Relink** `README.md`, `WRITING.md`, `docs/*.md` and `docs/*/*.md`, but not `docs/api/`. A link to `<doc>.md#a` is pointed at the page that holds heading `a`. It becomes `#a` when that is the same page, and loses its anchor when `a` is the page's title. The script stops with the file and line when no page has the heading. `tour.md#7-working-with-c` is the one old anchor with a number that is linked from another document; it leads to `tour/working-with-c.md`.

### Wording fixes

Each sentence below pointed across a page break or called the whole document "this page". Make the changes after the script has run. Each old text occurs once in its file. "…" stands for unchanged text.

| File | Old text | New text |
| --- | --- | --- |
| `docs/tour.md` | `[section 7](…)` | `[Working with C](tour/working-with-c.md)` |
| `docs/tour.md` | `as section 6 shows` | `as [Return values](tour/return-values.md) shows` |
| `docs/tour/structs-and-methods.md` | `Section 6 explains` | `[Return values](return-values.md) explains` |
| `docs/tour/traits-and-extension-methods.md` | `A generic function (section 8)` | `A generic function ([Bounds and operators](bounds-and-operators.md))` |
| `docs/tour/traits-and-extension-methods.md` | `generic functions (section 8)` | `generic functions ([Bounds and operators](bounds-and-operators.md))` |
| `docs/tour/composition.md` | `from section 4` | `from [Traits and extension methods](traits-and-extension-methods.md)` |
| `docs/tour/return-values.md` | `did in section 3` | `did in [Structs and methods](structs-and-methods.md)` |
| `docs/tour/generics.md` | `(section 6)` | `([Return values](return-values.md))` |
| `docs/tour/putting-it-together.md` | `With everything above in` | `With everything so far in` |
| `docs/tour/putting-it-together.md` | `a table of C patterns with their Cove form` | `tables of C patterns with their Cove form` |
| `docs/from-c/calling-cove-from-c.md` | `` as `geo__divmod` does above `` | `` as `geo__divmod` does in [Adopting Cove](adopting-cove.md) `` |
| `docs/conventions.md` | `This page says how` … `this page says what` … `follows the page` | `This guide says how` … `this guide says what` … `follows the guide` |
| `docs/conventions/a-module-written-by-these-rules.md` | `doc comment this page asks for` | `doc comment this guide asks for` |
| `docs/conventions/doc-comments.md` | `is the one exception, below.` | `is the one exception ([Modules, types and traits](documenting-modules-and-types.md#modules-types-and-traits)).` |
| `docs/conventions/doc-comments.md` | `([below](…))` | `([Examples and Markdown](examples-and-markdown.md))` |
| `docs/conventions/documenting-modules-and-types.md` | `does in the module above.` | `does in [the example module](a-module-written-by-these-rules.md).` |
| `docs/conventions/documenting-modules-and-types.md` | `` `classify` does above. `` | `` `classify` does in the example module. `` |
| `docs/conventions/c-names.md` | `follows the layouts above.` | `follows the layouts of [a function](doc-comments.md#a-functions-doc-comment) and of [a type](documenting-modules-and-types.md#modules-types-and-traits).` |
| `docs/conventions/libraries-and-documents.md` | `Examples follow this page,` | `Examples follow this guide,` |

The other uses of "above" and "below" in the three documents point within their own page. `docs/conventions.md` is wrapped at 120 columns, so rewrap the paragraphs of `docs/conventions/` that have a longer line. `awk 'length>120' docs/conventions/*.md | grep -v '^ *|'` lists seven such lines before the rewrap. Table rows stay on one line.

### The document check

In `check_doc`, read the second argument with `base=${2:-}` and add this before the document's own files are extracted:

```sh
if [ -n "$base" ]; then
    extract_whole_files "$base" | while read -r line path; do
        mkdir -p "$(dirname "$tree/$path")"
        cp "$work/block$line" "$tree/$path"
    done
fi
```

In the loop over the documents:

```sh
base=
# The tour's pages build one program, whose geo.cove the page Modules shows.
[[ $doc == docs/tour/* && $doc != docs/tour/modules.md ]] && base=docs/tour/modules.md
start_check "$class" "$doc" "$doc $base lib" check_doc "$doc" $base
```

The third argument of `start_check` lists the check's inputs for the result cache, so it must name `$base`. Declare `base` with `check_doc`'s other locals, and say in the function's comment ([tests/run.sh:700](tests/run.sh#L700)) what `$2` is.

### The navigation

In [mkdocs.yml:65](mkdocs.yml#L65), the three entries become sections. Each lists its index first, without a title, then its pages in the layout's order:

```yaml
  - A Tour of Cove:
      - tour.md
      - tour/modules.md
      # … to tour/putting-it-together.md
  - From C to Cove:
      - from-c.md
      - from-c/adopting-cove.md
      # … to from-c/c-that-cove-rejects.md
      - C patterns and their Cove form:
          - from-c/modules-headers-and-macros.md
          # … the other three pages of rows
      - from-c/inlining-where-it-pays.md
  - Code conventions:
      - conventions.md
      - conventions/a-module-written-by-these-rules.md
      # … to conventions/libraries-and-documents.md
```

---

## Ordered Implementation Steps

1. **Tooling commit: the document check.** Change [tests/run.sh](tests/run.sh) as [The document check](#the-document-check) says. In [CLAUDE.md:9](CLAUDE.md#L9), "needs no file the document does not show" becomes "needs no file the document does not show, except that a page of the tour may use the files that `docs/tour/modules.md` shows". Check: `bash -n tests/run.sh`.
2. **Write the scratch script** as [The scratch script](#the-scratch-script) says. Nothing to commit.
3. **Documentation commit: split the tour.** Run the script for `docs/tour.md`, make its wording fixes, and change its `nav` entry. Run the checks of step 6.
4. **Documentation commit: split From C to Cove.** The same for `docs/from-c.md`.
5. **Documentation commit: split the code conventions.** The same for `docs/conventions.md`, with the rewrap.
6. **Checks after each of steps 3 to 5:** the site, the words and the code blocks, as [Verification](#verification) gives them. The commit body says that the text moved and that `git show --color-moved` shows it.
7. **Bookkeeping commit: the internal notes.**
    - [CLAUDE.md:7](CLAUDE.md#L7): the sentence that names the index pages gets `docs/tour.md`, `docs/from-c.md` and `docs/conventions.md` too.
    - [CLAUDE.md:8](CLAUDE.md#L8): "the C-patterns table of `docs/from-c.md`" becomes "the C-patterns tables in `docs/from-c/`".
    - [.agents/ssot/docs-writing.md:13](.agents/ssot/docs-writing.md#L13): after "`docs/tour.md` and `docs/from-c.md` stay whole", add "(superseded 2026-12-27, below)". After the paragraph on splitting the architecture, add: "Splitting the guides (user decision, 2026-12-27): `docs/tour.md`, `docs/from-c.md` and `docs/conventions.md` are split into smaller pages too, since they are daunting to open. This supersedes the decision of 2026-12-11 that the first two stay whole."
    - The same file, at the end of `## Plan choices`: "Plan choices of `plans/implemented/guides-split-into-pages.md`, not the user's and open to change: the tour's headings without numbers, its index a numbered list and each page ending with a link to the next; Getting started on the tour's index; the tour's section on C in four pages by topic; the table of C patterns in 16 tables on four pages; a mention in text may name the main file and a section that its index lists, so no comment changed; the document check gives the tour's pages the files that its Modules page shows."
    - [.agents/ssot/README.md:115](.agents/ssot/README.md#L115): after "the five large documents split into an index and pages (2026-12-11)", add ", the tour, From C to Cove and the code conventions too (2026-12-27)".
8. **Final checks:** everything in [Verification](#verification). The full `make test` runs once at the end of the whole chain. `make test-checked` is not needed, since nothing under `src/` changes.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify (become indexes) | `docs/tour.md`, `docs/from-c.md`, `docs/conventions.md` |
| Create | the 12 pages of `docs/tour/`, the 9 of `docs/from-c/` and the 10 of `docs/conventions/` in [Layout](#layout) |
| Modify (link targets only) | `docs/rationale.md`, `docs/rationale/{copies-per-instruction-set,inlining,no-macros-of-your-own,syntax-changes}.md`, `docs/spec/2-modules.md`, `docs/build/{commands,editor-index}.md`, `docs/editors/{checking-and-navigation,refactoring}.md`, `docs/std/{README,list,pool}.md` |
| Modify | `mkdocs.yml`, `tests/run.sh` |
| Modify | `CLAUDE.md`, `.agents/ssot/docs-writing.md`, `.agents/ssot/README.md` |

These need no change: `README.md`, `ROADMAP.md`, `WRITING.md`, `architecture/`, `src/`, `lib/`, `docs/api/`, `editors/`, `tools/` (`hooks.py` and `prose_check.py` included), `tests/project/`.[^untouched]

---

## Expected Behaviour

1. `docs/tour.md` shows the introduction, a numbered list of 12 pages, Getting started and `Next: [Modules](tour/modules.md)`. Following `Next:` from page to page visits all 12 in the list's order and ends at Putting it together, which has no such line. Checked by the site build (links) and by reading (order).
2. `cove help` prints "in the layout of docs/conventions.md", as today. A reader of `(docs/conventions.md, Comments and numbers)` in a comment finds "Comments and numbers" in the index's list. Checked by grep.
3. The document check of `docs/tour/traits-and-extension-methods.md` compiles `util/mathx.cove`, and that of `docs/tour/putting-it-together.md` checks `geo_test.cove`, both with the `geo.cove` of `docs/tour/modules.md`. Without step 1 both fail with `cannot find module 'geo'`. Automated.
4. The three documents and their pages report 16 whole-file examples, as many as before: 12 in the tour, 3 in From C to Cove, 1 in the conventions. Automated.
5. The site keeps `/tour/`, `/from-c/` and `/conventions/`. An old deep link from outside, such as `/from-c/#inlining-where-it-pays`, shows the top of the index, whose list names the section. Manual.

---

## Verification

- **Site:** in the worktree, `NO_MKDOCS_2_WARNING=1 /home/jika/cpp/covelang/build/docs-venv/bin/mkdocs build --strict --site-dir <scratch>/site` exits 0 and prints no `WARNING`. This also proves every link and anchor. Name `mkdocs` by its path, since `make test` skips the site check in a worktree that has no `build/docs-venv`.
- **No word lost,** for each `<doc>`:

    ```sh
    norm() { sed -E 's/\]\([^)]*\)/]/g; s/^#+ ([0-9]+\. )?/# /' "$@"; }
    words() { norm "$@" | tr -s '[:space:]' '\n' | sort; }
    diff <(git show <base>:docs/<doc>.md | words) <(cat docs/<doc>.md docs/<doc>/*.md | words) | grep '^<'
    ```

    prints only words that the wording fixes replace. For the tour these are "section" and "Section" with their numbers, "above" and "table"; for From C to Cove "above."; for the conventions "page", "above.", "below.", "([below])" and "exception,".
- **Code blocks and numbers:** write `norm` of the old document to one file, and `norm` of the index and its pages, in the layout's order, to another. `python3 tools/docs/prose_check.py --before OLD NEW | grep -E '^  (heading|code block|number) '` prints:
    - for the tour, the block `// tagged.cove`, which moved to an earlier page, and the numbers 6 and 8, which were section numbers;
    - for From C to Cove, the headings C patterns and their Cove form, now a label, and Reading and debugging the generated C, now on an earlier page;
    - for the conventions, nothing.

    The `code span` lines for the conventions are noise: the tool pairs backticks across paragraphs there. The words check covers them.
- **Rows:** `cat docs/from-c/{modules,files,text,types}-*.md | grep '^| ' | grep -vE '^\| (In C|---)' | wc -l` prints 144.
- **Links:** `git grep -nE '(tour|from-c|conventions)\.md#' -- . ':!plans' ':!research'` finds nothing.
- **Examples:** `make PROFILE=release`, then `make test ONLY='docs/tour* docs/from-c* docs/conventions* tools site'` passes with 16 whole-file examples.
- **Mentions:** each section that `git grep -nE 'docs/conventions\.md' -- src lib tools tests editors architecture .agents` cites is on the index: Formatting, Comments and numbers, Doc comments, A function's doc comment, Modules, types and traits, Examples and Markdown, Functions.
- **Budget:** with `C='-c color.diff.oldMoved=blue -c color.diff.newMoved=blue -c color.diff.oldMovedAlternative=blue -c color.diff.newMovedAlternative=blue'`, `git $C diff --color=always --color-moved=plain <base> HEAD -- docs` piped to `grep -c $'^\e\[32m+'` prints at most 560, and to `grep -c $'^\e\[31m-'` at most 420.
- **By eye:** open the site's three indexes and the pages Working with C, Input, output and text, and Text, memory and containers. Check that lists and tables render and that the navigation shows the sections.

---

## Potential Challenges

- **Another branch edits one of the three documents.** The script cuts by heading, so start from the newest `main` and run it again rather than resolve a conflict by hand.
- **A blank line lost between an item and what follows it.** Python-Markdown then runs a list or a code block into the paragraph. Keep each item's own trailing blank lines; `hooks.py` warns about a list run into a paragraph, and strict mode fails on it.
- **Two pages with a heading of the same text,** such as Tests and benchmarks in From C to Cove and in the conventions. They are in different documents, so the script's map must use the document and the anchor together as its key.

---

## Critical Files

- [plans/implemented/docs-split-into-index-pages.md](plans/implemented/docs-split-into-index-pages.md): the precedent, with the script's design and the link rules in more detail.
- [docs/build.md](docs/build.md) and [docs/editors.md](docs/editors.md): what an index looks like, without and with sections of its own.
- [tests/run.sh:373](tests/run.sh#L373) (`extract_whole_files`) and [:703](tests/run.sh#L703) (`check_doc`).
- [mkdocs.yml:63](mkdocs.yml#L63): the navigation.
- [WRITING.md](WRITING.md): the rules for the few new sentences.

---

## Non-Goals

- **No readability rewrite.** Long list items, such as the tour's Containers, stay as they are. The rewrite of these documents is a task of its own (`.agents/ssot/docs-writing.md`).
- **No Book of Cove.** It is planned after this split, and nothing here links to it.
- **No redirects** from old deep links, as in the earlier split.

---

## Notes

[^budget]: Measured on a prototype of the whole split, built while planning and then deleted: 487 added and 364 removed lines in `docs/`, moved lines not counted, and 176 new or changed lines when link targets are ignored. The rest is allowance for the rewrap. A moved line whose link gets `../` counts as one removed and one added line, which is why the first pair of numbers is much larger.

[^numbers]: Only From C to Cove links to a numbered anchor of the tour (`#7-working-with-c`), and that link now leads to a page. Keeping the numbers was considered: section 7's four pages would then be 7 to 10 and Generics 11, so nearly every number would change anyway, and each later page added to the tour would change them again. The spec keeps its numbers because compiler messages cite them; nothing cites the tour's.

[^next]: The theme's `navigation.footer` feature was considered. It shows links to the previous and next page on the site only, not on GitHub, and it would do so on every page, also where the order means nothing.

[^mentions]: The earlier split changed such mentions to name the new page. Doing that here would edit comments in `src/`, `tools/`, `editors/` and `tests/`, which changes no behaviour but needs a rebuild and the sanitized test run. It would also break again at the next split.

[^check-doc]: Checked on the prototype with the changed `check_doc` and the release build: all 16 whole-file examples compiled, and without the second argument exactly the two named here failed. The flags of `STRICT_C` were not applied in that run. Two other ways were considered: removing the labels of the two examples, which would lose their check, and showing `geo.cove` again on both pages, which would add text the reader has seen.

[^untouched]: `README.md` links the three main files without anchors. `tools/docs/prose_check.py` and `tests/run.sh` already read `docs/*/*.md`. `docs/api/` and `lib/` do not link the three documents. `src/lex/words.h` holds the text `docs/tour.md` only as a string in an example.

---

## Implementation Notes

- **The tour's section numbers were cited after all.** The note on the numbers says that nothing cites them. A comment in 13 files of `tests/run/` did, such as `// Tour section 3: …`, and so did `NOTES.md`. They now name the page, `// Tour, Structs and methods: …`, each comment still on one line. Three were shortened to fit 120 columns. A search of every tracked file outside `plans/` and `research/` for section numbers found no others.
- **Two links go elsewhere than step 5 of the script says.** The old section Doc comments also held the sections on types, C names and examples, which now have pages of their own. The link in `names-and-files.md` about the module doc comment leads to Modules, types and traits, and the one in `libraries-and-documents.md` about internal names to Examples and Markdown. Invariant: a link leads to the page that holds what its sentence speaks of. Every other old link to `#doc-comments` was read, and the page Doc comments answers it.
- **Size of `tests/run.sh`.** It has 14 added and 3 removed lines, where the plan allowed 12 added. The code is the plan's; the rest is its comment and a blank line.
- **The site check** is skipped by `make test` in the worktree, so the strict build was run by MkDocs's path, as the plan says.
- **`tests/CLAUDE.md`** describes the document check, so its description now names the files a tour page starts with. The plan's file table leaves it out.
- **Tests and benchmarks have a page of their own in each guide** (user, at the review of the branch). The tour has 13 pages, From C to Cove 10 and the conventions 11. The tour's Testing it became that page and holds Where next, as the last one. The pages it left are now Types and functions, and Functions and errors.
