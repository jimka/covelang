# Documentation Set — Implementation Plan

## Overview

This plan turns Cove's user documentation into a set organised by what the reader wants: to learn, to do a task, to look something up, or to understand why. That split is known as Diátaxis. It grows [README.md](README.md) into a front page and writes two new documents: [docs/from-c.md](docs/from-c.md), a guide for bringing C code over, and [docs/rationale.md](docs/rationale.md), the reasons for each feature with its lowering and its cost. It moves the porting material out of [docs/tour.md](docs/tour.md) so the tour stays a tutorial. It splits the standard library reference, `lib/std/README.md`, into an index and one page per module under `docs/std/`. It also makes `make test` compile every whole-file example in the user documents. [tests/run.sh](tests/run.sh) already compiles the tour's programs, but only as copies made by hand. All of this is plain Markdown in the repo. The website comes later.

No `src/` code changes. **Budgets**:[^budgets]

| File | Today | Budget |
|---|---|---|
| `tests/run.sh` (tooling) | 106 lines | at most 60 lines added, comments included |
| `README.md` | 25 lines | at most 100 lines, with at most 450 words of prose outside code blocks and the Install section |
| `docs/from-c.md` (new) | — | at most 230 lines |
| `docs/rationale.md` (new) | — | at most 470 lines, at most 35 lines per feature section, blank lines included |
| `docs/tour.md` | 464 lines | at most 430 lines: it shrinks |
| `docs/std/README.md` (moved from `lib/std/README.md`, now the index) | 145 lines | at most 40 lines |
| `docs/std/libc.md` (new, split out) | — | at most 50 lines |
| `docs/std/io.md` (new, split out) | — | at most 105 lines |
| `docs/spec.md`, `docs/build.md` | | language tags and labels only, plus at most 3 lines each |
| `CLAUDE.md` | | at most 4 lines more |

---

## Decisions Made by the User (2026-11-21)

- **Front page:** `README.md`, grown, says what Cove is and why it exists, gives a 30-second example and the install steps, and carries a short summary of Cove's features and reasons to exist, each feature linking to its section in the rationale.
- **Tutorial:** `docs/tour.md` serves as the tutorial, with a short getting-started part. Every Cove user is a C programmer, so there is no separate tutorial for now.
- **From C to Cove** (new): a guide for bringing existing C code over: adopting Cove file by file, calling C from Cove and Cove from C, the C forms Cove rejects and their replacements, and a table mapping C patterns to Cove features.
- **Design rationale** (new): for each feature, what it does, why it exists, how it lowers to C (Cove next to the generated C) and what it costs at run time. Sources: the spec, `CLAUDE.md` "Decisions already made", `NOTES.md` and `plans/implemented/*.md`.
- **Language reference** is `docs/spec.md`, which stays authoritative and normative and does not absorb the rationale.
- **Standard library reference:** written by hand for now (`lib/std/README.md`, possibly split per module). A `cove doc` generator from `/** */` comments is a later feature, out of scope.
- **Tooling reference** is `docs/build.md`.
- **Contributor documents** (`CLAUDE.md`, `NOTES.md`) stay internal, outside the user-facing set.
- **Timing:** the two new documents and the grown front page are written now, as plain Markdown in the repo. The website comes after generics land, once the content has settled.

Answers of 2026-11-21 to the plan's questions:

- **The tour's porting material moves:** the §9 cheat sheet and the porting and calling-Cove-from-C passages move into From C to Cove, and §9 becomes "Where next".
- **The site tool is MkDocs with the Material theme.** It is decided now and set up later, at the site step. The Markdown stays portable until then.
- **The std reference is split per module now,** not kept as one file.

The fence languages, the labelling rule, the test-runner extension, and where and how the std reference is split are this plan's proposals, not the user's decisions.

---

## Architecture Decisions

### The document set

Each document has one job. A document links to another one instead of repeating what it says.

| Reader wants to | Document | Diátaxis kind | State |
|---|---|---|---|
| know what Cove is and why, and install it | `README.md` | entry point | grown |
| learn Cove | `docs/tour.md` | tutorial | trimmed; §1 becomes "Getting started" |
| port C code, mix C and Cove | `docs/from-c.md` | how-to guide | new |
| understand a design choice | `docs/rationale.md` | explanation | new |
| look up a language rule | `docs/spec.md` | reference, normative | unchanged except tags |
| look up a std module or function | `docs/std/`: `README.md` (index), `libc.md`, `io.md` | reference | split from `lib/std/README.md` |
| look up a command or `cove.project` key | `docs/build.md` | reference | unchanged except tags |

`README.md` is the only entry point. Its "Documentation" table is the map, and no `docs/index.md` is added. Contributor documents (`CLAUDE.md`, `NOTES.md`, `plans/`) stay internal: no user document links to them, to `plans/` or to `src/`.[^no-internal-links]

The spec states rules, and the rationale explains them. The spec keeps the short reasons it already gives, and new reasoning goes only into the rationale.[^spec-reasons]

### Where existing passages go

| Passage | Goes to | What stays behind |
|---|---|---|
| [docs/tour.md:7](docs/tour.md#L7), the status note | deleted; `README.md` "Status" covers it | nothing |
| [docs/tour.md:320](docs/tour.md#L320), the sentences on `libc::remove`, `__` names and their list, `link`, `pkg`, `c_visibility = "transitive"`, and macros that take a type or expand to a string | `docs/from-c.md` "Calling C from Cove" | `import c`, strict visibility in one sentence (`stdio.h` gives no `size_t`), typed macros, and a link |
| [docs/tour.md:333](docs/tour.md#L333) and [:353](docs/tour.md#L353), the list of `stdio.h` names that `std::io` passes on, and how errors work | already in `lib/std/README.md`, which becomes `docs/std/io.md` | the example, plus one sentence linking `docs/std/io.md` |
| [docs/tour.md:385-399](docs/tour.md#L385), "Calling Cove from C", "Friendlier names for C" and `legacy.c` | `docs/from-c.md` "Calling Cove from C" | one bullet with a link |
| [docs/tour.md:402](docs/tour.md#L402), "Porting C code" | `docs/from-c.md` "C that Cove rejects" | one sentence with a link |
| [docs/tour.md:441-464](docs/tour.md#L441), §9 "Cheat sheet" | `docs/from-c.md` "C patterns and their Cove form" | §9 becomes "Where next", a list of links[^moves] |
| [lib/std/README.md:1-6](lib/std/README.md#L1), the opening | `docs/std/README.md` | |
| [lib/std/README.md:10-49](lib/std/README.md#L10), `std::libc` and its topics | `docs/std/libc.md`, except the rules shared by every module (next row) | |
| The shared rules inside that passage: C headers reach only direct importers (line 12); module names live apart from C names (lines 38-42, without the `std::libc` examples); every module is one more header context when the cache misses, and a module with nothing to compile adds no C file (lines 43-45, without the figures) | `docs/std/README.md` "Rules for every module" | the figures and the topic-specific advice stay in `docs/std/libc.md` |
| [lib/std/README.md:51-145](lib/std/README.md#L51), `std::io` | `docs/std/io.md`, unindented to top level; its "no wrapper checks, locks or allocates anything its C call does not" (line 121) also becomes the index's zero-cost rule | |
| [README.md:3](README.md#L3), the one-line description | grows into the README's opening and "Why Cove" | |
| [README.md:9](README.md#L9), the status line | README "Status", rewritten | |
| [README.md:11-25](README.md#L11), building and installing | README "Install", text unchanged | |
| The reasons in `NOTES.md` "Decisions", `CLAUDE.md` "Decisions already made" and `plans/implemented/*.md` | retold for users in `docs/rationale.md`, without internal names (functions, files, plan names) | the originals stay as they are |

### The std reference lives in `docs/std/`, one page per top-level module

`lib/std/README.md` moves to `docs/std/README.md` with `git mv`, so its history follows the index. Two pages are split out of it, and nothing stays in `lib/std/`.[^std-pages]

| Page | Holds |
|---|---|
| `docs/std/README.md` | what `std` is (modules named `std::<path>`, found only in the system directory, installed with `cove`); one line per module group, linking its page; "Rules for every module": the zero-cost rule (a wrapper is its C call and checks, locks or allocates nothing more, and you import only what you use), C visibility (std modules read their headers with C's transitive meaning; C names reach only direct importers, so import in each module that uses them), module names apart from C names, and what one more module costs |
| `docs/std/libc.md` | `std::libc` and its twelve `std::libc::<topic>` modules, with the topics table, the `assert`/`NDEBUG` note, the measured costs and why a topic imports no other module |
| `docs/std/io.md` | `std::io`: its example (whole file `// notes.cove`), names, functions, modes, methods and notes |

A page covers one top-level module together with its submodules, which is why `std::libc` and its topics share a page. A new top-level module, such as a container module once generics land, gets a page of its own and a line on the index.

### Code blocks name their language, and whole files carry a label

This is a new pattern. Today the tour's programs are copied by hand into `tests/run/tour/` and `tests/run/hello/`, and checked once by a diff in the plan that added them ([plans/implemented/compose.md:648](plans/implemented/compose.md#L648)). Nothing extracts examples from the documents.[^precedent]

Every code fence in a user document names its language: `cove`, `c`, `sh` (commands to type), `console` (a session with `$` prompts and output), `toml` (`cove.project`) or `text` (directory trees, output alone, command templates, mixed Cove and C columns).[^fence-tags]

A `cove` block whose first line is a comment naming a `.cove` file is **that whole file**. Any other `cove` block is a **fragment**.[^label-rule]

| First line of a `cove` block | Kind | Compiled by `make test` |
|---|---|---|
| `// geo.cove` | whole file `geo.cove` | yes |
| `// util/mathx.cove` | whole file `util/mathx.cove` | yes |
| `impl Vec2 {` | fragment | no |
| `// in shapes.cove` | fragment (several files, or part of one) | no |

Write the label only on a block that holds the whole file, compiles without any warning, and needs no file that the document does not show. These are fragments:

- a snippet without its surrounding file (statements at file scope, one impl);
- a block that shows an error or a warning;
- a block that shows several files;
- a block that needs a C header, a library or a module that the document shows only in pieces.

### How `make test` compiles whole files

[tests/run.sh](tests/run.sh) gets one more loop, after the project tests ([tests/run.sh:92-103](tests/run.sh#L92)). It covers `README.md`, `docs/*.md` and `docs/std/*.md`. For each document:

1. Its whole files are written, in document order, into one directory for that document. A later block with the same path replaces the earlier file.[^tree-per-doc]
2. Each whole file is compiled when it is written. A file with a line starting `int main(` gets `cove build` with the strict C flags, and any other file gets `cove emit`. Both run with `--root` set to the document's directory and with `-Werror`.[^werror]
3. Each whole file counts as one test, named `<document>:<line of its opening fence>`, such as `docs/tour.md:47`.
4. An opening fence without one of the six languages is a failed test with the same kind of name.

The tour's §2 blocks show the effect. `// geo.cove` (line 47) is written and checked with `cove emit`. `// main.cove` (line 65) imports `geo`, finds the file just written, and is built. `// util/mathx.cove` (line 201) imports `geo { Vec2 }` and is checked with `cove emit`.

### Three existing blocks become fragments

- The tour's §8 program ([docs/tour.md:408](docs/tour.md#L408)) loses its `// main.cove` first line. It needs the finished `geo.cove`, which the tour shows only in pieces. `tests/run/tour/` keeps checking it, output included.[^tour8]
- The two multi-file blocks in spec 2.2 ([docs/spec.md:56](docs/spec.md#L56), [:70](docs/spec.md#L70)) change their file comments to `// in shapes.cove`, `// in streams.cove` and `// in main.cove`. The first needs `shapes/circle.cove`, and the second shows an error on purpose. This matches the existing `// in main:` comment in [docs/spec.md:562](docs/spec.md#L562).

### New documents use unnumbered headings and fixed anchors

`docs/rationale.md` and `docs/from-c.md` use unnumbered `##` headings, so that adding a section, such as Generics, breaks no link.[^unnumbered] Links between documents are relative Markdown links (`rationale.md#composition`, `../README.md#install`), and spec references keep the project's form as link text: `[spec 6.2](spec.md#62-multiple-return-values)`. Anchors are GitHub's slugs: lowercase, punctuation dropped, spaces turned into `-`.

| Heading | Anchor |
|---|---|
| `## Dot through pointers` | `#dot-through-pointers` |
| `## What Cove leaves out, for now` | `#what-cove-leaves-out-for-now` |
| `### 6.2 Multiple return values` | `#62-multiple-return-values` |

The Markdown uses only what GitHub, MkDocs and mdBook all render: GFM tables, fenced blocks, block quotes and relative links. It uses no admonitions, includes, tabs or HTML.[^site]

### Cove next to its generated C

In `docs/rationale.md`, each feature section shows a `cove` block directly followed by a `c` block, with nothing between them. The `c` block's first line is `// generated C, abridged`. Writing every pair the same way lets a later site turn each one into "Cove / generated C" tabs with one search-and-replace.

Every rationale `cove` block that has a C partner is a whole file with a label, so `make test` compiles it. The `c` block is `cove emit`'s output for exactly that file, with the banner, `#include`, `#line` and blank lines removed. Declarations the section does not discuss are removed too. No remaining line is edited, except to re-indent it. The `c` blocks are not checked automatically.[^c-excerpts] The README's example follows the same rule.

### How the documents take in generics and later features

A feature change updates, in the same change: the spec; the tour where it teaches the feature; a `docs/rationale.md` section with the template below; a row in `docs/from-c.md` "C patterns and their Cove form" when the feature replaces a C idiom; a README feature bullet linking that section; and `lib/std/README.md` when std uses it. This rule goes into `CLAUDE.md` (step 9).

Generics get no section now. "What Cove leaves out, for now" lists them in one bullet. The generics plans then add a `## Generics` section before "What Cove leaves out, for now", using the same template, and remove the bullet. The from-C rows they add would cover `void *` containers and macro-generated code. This plan does not describe generics' design.[^generics-first]

The feature-section template, used by every section from "Modules" to "The standard library":

1. One paragraph: what the feature does, ending with its spec link (`Rules: [spec 5](spec.md#5-composition).`).
2. The Cove and C pair.
3. `**Why.**` One paragraph: the C problem it solves and why it takes this shape.
4. `**Cost.**` One to three sentences: run time first (usually none beyond the C shown), then compile time or code size where they matter.
5. `**Not chosen.**` One to three bullets: an alternative that was considered, and why it lost. The reasons come from the sources in the step 5 table.

---

## Internal Structure

The extraction in `tests/run.sh`. It was tried against the current documents: the labelled blocks pass, except the three that this plan turns into fragments. It takes about 0.2 s per block with the debug compiler.

```bash
# Prints "<line> <path>" for each whole file of a Markdown document: a ```cove block whose first line is `// <path>.cove`.
# Writes the block, without the indentation of its fence, to $TMP/block<line>. Prints "<line> -" for an opening fence
# without a known language.
#
#   $1  the document
extract_whole_files() {
    awk -v tmp="$TMP" '
        !fence && match($0, /^ *```/) {
            fence = 1
            indent = RLENGTH - 3
            start = NR
            lang = substr($0, RLENGTH + 1)
            path = ""
            if (lang !~ /^(cove|c|sh|console|toml|text)$/) print NR " -"
            next
        }
        fence && /^ *```$/ { fence = 0; if (path != "") { close(file); print start " " path }; next }
        fence {
            line = $0
            for (i = 0; i < indent && substr(line, 1, 1) == " "; i++) line = substr(line, 2)
            if (NR == start + 1 && lang == "cove" && line ~ /^\/\/ [A-Za-z0-9_\/]+\.cove$/) {
                path = substr(line, 4)
                file = tmp "/block" start
            }
            if (path != "") print line > file
        }
    ' "$1"
}
```

The loop that consumes it has to run in the main shell, so that `pass` and `fail` keep their counts. Feed it with `done < <(extract_whole_files "$doc")`, never through a pipe, because a pipe runs the loop in a subshell. For each line it reads, it:

- reports `"$doc:$line"` as failed when the path is `-`, writing to `$TMP/stderr` the text `a code block needs a language after the backticks: cove, c, sh, console, toml or text`;
- copies `$TMP/block$line` to `$TMP/doc-trees/$doc/$path`, after creating the parent directory;
- runs `"$COVE" build "$file" --root "$tree" -d "$TMP/doc-c" -o "$TMP/doc-exe" -Werror "${STRICT_C[@]}"` when `grep -q '^int main(' "$file"` succeeds, and `"$COVE" emit "$file" --root "$tree" -d "$TMP/doc-c" -Werror` otherwise, with stdout to `/dev/null` and stderr to `$TMP/stderr`;
- counts a pass on exit status 0, else calls `report_failure "$doc:$line"`.

The awk interval form `{0,n}` is avoided on purpose, because mawk, the default `awk` on some Debian systems, lacks it. The loop over leading spaces does the same job.

---

## Ordered Implementation Steps

1. **Split the std reference, then tag every fence and label the whole files.**
   - Run `git mv lib/std/README.md docs/std/README.md`. Cut its `std::libc` entry into `docs/std/libc.md` and its `std::io` entry into `docs/std/io.md`, as "Where existing passages go" and the std-pages table say. Give each page a `# std::libc` or `# std::io` title, unindent the list-item text to top level, and keep the text otherwise as it stands. Each page opens with a link back to the index (`[The standard library](README.md)`), and the index lists both pages.
   - In the index, change the opening's "Each `.cove` file here" to say the modules are the `.cove` files in the repository's `lib/std/`; the paths `lib/std/io.cove` and `lib/std/libc/io.cove` stay as examples.
   - Update every reference to the old path: [docs/tour.md:332](docs/tour.md#L332) and [:353](docs/tour.md#L353) (step 6 rewrites them), [docs/build.md:41](docs/build.md#L41) ("`lib/std/README.md` lists them" becomes "[docs/std/](std/README.md) documents them"), [NOTES.md:7](NOTES.md#L7) (the README link becomes `docs/std/README.md`), and the first comment lines of `tests/run/std_io/main.cove`, `tests/errors/std_io_hides_stdio/main.cove`, `tests/diagnostics/std_io_must_use/main.cove` and `tests/project/test_std_io.sh` (`lib/std/README.md` becomes `docs/std/io.md`; each comment keeps its line count, since `tests/diagnostics` compares line numbers).
   - Check: `grep -rn 'std/README' --exclude-dir=plans --exclude-dir=.worktrees --exclude-dir=build .` prints only links to `docs/std/README.md`. `wc -l docs/std/*.md` is within the budgets.
   - Then tag every fence and label the whole files in `docs/spec.md`, `docs/tour.md`, `docs/build.md`, `docs/std/io.md` and `README.md`. Use the languages from the decision above. The line numbers below are those of the files before this step; added label lines shift the later ones, so work from the bottom of each file up.
   - `docs/spec.md`: Cove examples get `cove`. The lowerings at lines 519, 568 and 626 get `c`. The two-column block at line 538 gets `text`. Change the file comments of the blocks at lines 56 and 70 to `// in shapes.cove`, `// in streams.cove` and `// in main.cove`. Add the label `// log.cove` as the first line of the block at line 584.
   - `docs/tour.md`: the blocks at lines 21 and 431 get `console`, and the tree at line 38 gets `text`. Every other block gets `cove`, except `legacy.c` (line 395), which gets `c`; step 6 moves that block. Add labels as new first lines: `// digits.cove` (block at line 288), `// notes.cove` (335), `// tagged.cove` (356), `// twice.cove` (370). Delete the `// main.cove` line of the §8 block (line 409).
   - `docs/std/io.md`: the example block gets `cove` and the label `// notes.cove`. After the split it is no longer indented.
   - `docs/build.md`: the blocks at lines 7 and 21 get `console` and `text`, the block at line 47 gets `toml`, and the block at line 132 gets `text`.
   - `README.md`: both blocks get `sh`.
   - Check: `grep -nE '^ *```$' README.md docs/*.md docs/std/*.md` prints only closing fences. Every match must follow an opening fence that has a language.

2. **Add the whole-file check to `tests/run.sh`.** Add `extract_whole_files` (see Internal Structure) after `report_failure` ([tests/run.sh:30-34](tests/run.sh#L30)). Add the loop over `README.md docs/*.md docs/std/*.md` after the project loop (line 103) and before the summary `echo` (line 105). Add a line to the header comment (lines 2-8): `README.md, docs/*.md, docs/std/*.md  each whole-file \`\`\`cove block (first line // <path>.cove) must compile, and every fence must name its language`.
   - Check: `make test` passes, with 11 more tests than before: the 8 whole files of the tour (`hello`, `geo`, `main`, `util/mathx`, `digits`, `notes`, `tagged`, `twice`), 2 of the spec (`calc`, `log`) and 1 of `docs/std/io.md` (`notes`). Run the manual cases in Expected Behaviour.

3. **Write `docs/rationale.md`** with these sections, in this order and with these exact headings, because the README links them: `# Cove Design Rationale`, an untitled opening paragraph (what the document is, and that the spec holds the rules), `## Principles`, `## Modules`, `## Methods and impl blocks`, `## Traits`, `## Dot through pointers`, `## Composition`, `## Must-use results`, `## Multiple return values`, `## C headers`, `## Inlining`, `## Named variadic parameters`, `## Syntax changes`, `## The standard library`, `## What Cove leaves out, for now`.
   - "Principles" (at most 25 lines): every feature lowers to C you could write by hand; no runtime and no hidden allocation; the same ABI and layout as C; most C stays valid; you pay only for what you use. Also why Cove compiles to C: any C compiler's optimizer, `#line` for debuggers and compiler errors, and no new toolchain to trust. Sources: spec §1, `CLAUDE.md` "Decisions already made".
   - Feature sections from "Modules" to "The standard library" follow the template, within 35 lines each, and draw on the sources in the table below. Write each `cove` block as a labelled whole file under a file name that no other section uses. Make the `c` block with `build/debug_checked/cove emit <file> -d <scratch>` and abridge it as the decision says.
   - "Must-use results" shows a warning, so its `cove` block is an unlabelled fragment. Its `c` block comes from a scratch copy without the ignored call.
   - "What Cove leaves out, for now" (at most 25 lines): the spec §1 non-goals (dynamic dispatch, exceptions, garbage collection, replacing the preprocessor); the spec §8 open questions, each in one line with its reason; "Const by default" with the spec §8 reason; and the bullet "Generics: being designed; a section of their own will replace this line." Link [spec 8](spec.md#8-open-questions).

   | Section | Sources |
   |---|---|
   | Modules (also symbol names, `__` ban, re-exports) | spec 2, 3.6; `plans/implemented/module-namespace.md`, `import-aliases.md`, `reexports.md`, `selective-reexports.md`, `module-search-path.md` |
   | Methods and impl blocks | spec 3.1-3.2, 3.4-3.5; `impl-blocks-and-traits.md`; `NOTES.md` "Impl blocks and traits" |
   | Traits (orphan rule, extension methods) | spec 3.3, 3.5; `impl-blocks-and-traits.md` |
   | Dot through pointers (any depth, arrays do not decay) | spec 4; `type-checker.md`; `NOTES.md` "Settled" |
   | Composition (Go's embedding, no overriding, no upcasting) | spec 5; `compose.md`; `NOTES.md` "Composition" |
   | Must-use results | spec 6.1; `type-checker.md` |
   | Multiple return values (a struct per function, no tuple, C23 conversions) | spec 6.2-6.4, 7.4; `multiple-return-values.md` |
   | C headers (libclang, strict visibility, typed macros, impls on C structs, header cache) | spec 2.4, 3.7; `c-header-import.md`, `c-header-visibility.md`, `strict-c-visibility.md`, `c-header-macros.md`, `c-struct-features.md`, `c-header-name-list.md`, `c-macro-calls.md`, `c-header-cache.md` |
   | Inlining (hint and force, copies in headers, cost at `-O0`) | spec 7.5; `inlining.md` |
   | Named variadic parameters | spec 7.6; `named-varargs.md` |
   | Syntax changes (definitions end at `}`, one declarator, tags as type names, LF) | spec 7.1-7.3; `no-declaration-lists.md`, `tag-namespace.md`, `simplify-compiler.md` |
   | The standard library (zero cost, topics, `std::io` over `stdio.h`) | `docs/std/`; `std-c-bindings.md`, `libc-submodules.md`, `std-io.md`, `std-io-api.md` |

   - Check: `make test` passes, including the new `docs/rationale.md:<line>` tests. `wc -l docs/rationale.md` is at most 470. `grep -nE 'plans/|NOTES|CLAUDE|src/' docs/rationale.md` prints nothing.

4. **Add one sentence to spec §1** after "Everything not specified here follows ISO C23." ([docs/spec.md:7](docs/spec.md#L7)): `This document states the rules; the [design rationale](rationale.md) explains why each feature is shaped as it is.`
   - Check: `grep -n 'rationale.md' docs/spec.md` prints one line.

5. **Write `docs/from-c.md`**, titled `# From C to Cove`, with these sections (line limits in parentheses):
   - An untitled opening (8): for C programmers bringing existing code over. What stays the same: the ABI, struct layout, your headers, your libraries and your C compiler. Link the tour for learning the language.
   - `## Adopting Cove file by file` (55). **Keep your build:** convert one `.c` file to a `.cove` module, generate its C with `cove emit geo.cove -d build/cove`, and compile `build/cove/*.c` in your existing build with `-std=c2x -I build/cove` (gcc 13 or clang 18). The C code includes `geo.cove.h`. Show a labelled `// geo.cove` with an `[[export("geo_distance")]]` function and a `(int, int) divmod` function, a `c` block `main.c` calling `geo_distance` and `geo__divmod`, and an `sh` block with the two commands. **Move the build to Cove:** `cove init`, then keep the remaining C as a library, reached with `import c "legacy.h" link "legacy";` (a fragment, since the header is not shown) and a `toml` block giving `[build] cflags = ["-I../c"]` and `ldflags = ["-L../c"]`. End with one paragraph on when to choose which.
   - `## Calling C from Cove` (35): the tour sentences that move here (see "Where existing passages go"), regrouped as visibility (strict by default, `c_visibility`, names starting with `__` and their list), qualification (`libc::remove`), macros (typed object-like macros, macros with a type argument, string macros), libraries (`link`, `pkg`, binding modules), and impls on C structs (one sentence and a link to the tour). Link [spec 2.4](spec.md#24-c-headers-and-the-preprocessor) and `build.md#packages`.
   - `## Calling Cove from C` (40): generated headers and `cove_types.h`; a table of C names (below); `self` is the first argument; `[[export("c_name")]]`, with the tour's moved `impl Vec2` fragment and `legacy.c`; a function with a return type list returns `struct <name>__ret` with fields `_0`, `_1`; a function with `...args` also gets `<name>__va__`, which takes a `va_list`; an `inline` function stays callable under its own name. Link [spec 3.6](spec.md#36-symbol-names) and [spec 7.4](spec.md#74-lowering).
   - `## C that Cove rejects` (25): a table with the columns `C you have | Write in Cove | Rule`. One row per line of [spec 7.1](spec.md#71-differences-from-c23) that affects C code: keyword identifiers, a declarator after a struct body, declaration lists (`int a, b;`, a `for` with two declarations, `typedef int A, *B;`), a name containing `__`, an ignored result, CRLF files, a typedef and a tag with the same name but different types, and `#include` of a `.cove` file. The Rule column links the spec section. One sentence says that spec 7.1 is the complete list.
   - `## C patterns and their Cove form` (40): the tour's §9 table, moved as it stands, with a third column `Why` linking the rationale section of each row. Add three rows: `va_list` with `va_start`/`va_end` boilerplate → `...args`; a `#define` constant shared through a header → an exported `enum` or `const`; header guards → not needed.
   - `## Reading and debugging the generated C` (10): `#line` directives, where the C goes (`build/<profile>/c`, `cove-out`), and `cove emit` for reading it. Link `build.md#commands`.

   | Cove | C name |
   |---|---|
   | `distance` in module `geo` | `geo__distance` |
   | `struct Vec2` in module `geo` | `struct geo__Vec2` |
   | method `length` in `impl Vec2`, module `geo` | `geo__Vec2__length(struct geo__Vec2 *self)` |
   | `area` in `impl Measure for Circle`, module `geo` | whatever `cove emit` prints (spec 3.6: `geo__Circle__geo__Measure__area`) |

   Take every name in the table from `cove emit` output, not from this plan.
   - Check: `make test` passes, including `docs/from-c.md`'s `geo.cove`. `wc -l docs/from-c.md` is at most 230.

6. **Trim `docs/tour.md`** in the same commit as step 5, so that no moved passage is missing in between:
   - Delete the status block quote (line 7).
   - Rename `## 1. Hello, Cove` to `## 1. Getting started`. Add as its first paragraph: `Install \`cove\` as the [README](../README.md#install) describes. Then save this file and run it:`.
   - Cut the line 320 bullet down to what "Where existing passages go" keeps. End it with `[From C to Cove](from-c.md#calling-c-from-cove) covers qualified C names, names starting with \`__\`, linking libraries and pkg-config.`
   - In the `std::io` bullet (lines 333-353), replace the list of passed-on names and the errors paragraph with `[Its reference](std/io.md) lists its functions and the \`stdio.h\` names it passes on.`
   - Replace lines 385-399 (calling Cove from C, `[[export]]`, `legacy.c`) with the bullet `**Calling Cove from C:** every module gets a generated C header; [From C to Cove](from-c.md#calling-cove-from-c) shows how C calls it, and how \`[[export]]\` gives a function a C name of your choice.`
   - Replace line 402 with `**Porting C code:** most C pastes in unchanged; [From C to Cove](from-c.md#c-that-cove-rejects) lists the exceptions.`
   - Replace §9 (lines 441-464) with `## 9. Where next`, five bullets: [From C to Cove](from-c.md) (with the C-to-Cove table), [the design rationale](rationale.md), [the specification](spec.md), [the standard library](std/README.md), [building programs](build.md).
   - In the "C standard library" bullet (line 332), "the rest listed in `lib/std/README.md`" becomes "the rest listed on [its page](std/libc.md)".
   - Check: `wc -l docs/tour.md` is at most 430. `grep -n 'Cheat sheet\|legacy.c\|libc::remove' docs/tour.md` prints nothing. `make test` passes.

7. **Grow `README.md`** to this outline:
   - `# Cove` and one paragraph: Cove is C23 with modules, methods and traits, `.` through pointers, struct composition, multiple return values and must-use results. Every feature lowers to plain C you could have written by hand: no runtime, no hidden allocation, the same ABI, and C headers imported as they are.
   - `## Why Cove` (at most 5 sentences): C is still the language of systems, libraries and ABIs, and its pain points are well known: headers that repeat declarations, name prefixes instead of namespaces, `->` beside `.`, out-parameters for a second result, error codes that are easy to drop. Languages that fix these also replace C's toolchain, ABI or memory model. Cove fixes these and keeps the rest of C23, compiling to readable C that gcc 13 or clang 18 builds, so your headers, libraries, debugger and optimizer keep working.
   - `## A first look`: the labelled `// counter.cove` program below, then `It compiles to this C:` and a `c` block holding `main` from `cove emit`, abridged, then a `console` block with `$ cove run counter.cove` and `1 hits, 1 misses`.
   - `## Features`: twelve one-line bullets in rationale order, each ending with `([why](docs/rationale.md#<anchor>))`. The anchors are those of step 3 (`#modules`, …, `#the-standard-library`; "Syntax changes" is `#syntax-changes`).
   - `## Documentation`: a table `I want to | Read`, with one row for each document in "The document set" except `README.md` itself (six rows).
   - `## Status`: early, with no releases yet and the language still changing (generics are next). Developed on Linux; elsewhere, set `COVE_HOME` (`docs/build.md`).
   - `## Install`: README lines 11-25 as they stand.

   ~~~cove
   // counter.cove
   import std::io;

   struct Counter { int hits; int misses; }

   impl Counter {
       void record(bool hit) {
           if (hit) {
               self.hits++;                 // self is a Counter *, and . dereferences it
           } else {
               self.misses++;
           }
       }

       (int, int) totals() { return self.hits, self.misses; }
   }

   int main() {
       Counter c = {};
       Counter *p = &c;
       p.record(true);                      // a method call through a pointer
       c.record(false);

       int hits, int misses = c.totals();   // two results, no out-parameters
       io::printf("%d hits, %d misses\n", hits, misses);
       return 0;
   }
   ~~~

   - Check: `make test` passes, including `README.md:<line>`. `wc -l README.md` is at most 100. The anchor check in Verification prints nothing.

8. **Update `NOTES.md` line 7:** after "compile and run as tests", add `, and every whole-file example in the user documents compiles`. Update the test count to the number `make test` prints.

9. **Update `CLAUDE.md`.** Replace lines 5-6 with:

   ```text
   - User documentation: `README.md` is the entry point; `docs/tour.md` is the tutorial, `docs/from-c.md` the guide to porting C and mixing it with Cove, `docs/rationale.md` the reasons for each feature with its lowering and cost, `docs/spec.md` the authoritative language specification, `docs/build.md` the tooling reference, and `docs/std/` the standard library reference: an index with the rules shared by every module, and one page per top-level module with its submodules. Read the relevant spec section before implementing or changing a feature.
   - A feature change updates, in the same change, the spec, and where they cover it the tour, the feature's `docs/rationale.md` section (what, Cove beside its generated C, why, cost, not chosen), the C-patterns table of `docs/from-c.md`, the README's feature list and the module's page in `docs/std/` (a new top-level module gets its own page and an index line). The spec states rules, the rationale explains them, and the others link rather than repeat.
   - Every code fence in those documents names its language (`cove`, `c`, `sh`, `console`, `toml`, `text`). A `cove` block whose first line is `// <path>.cove` is that whole file, and `make test` compiles it; write the label only on a whole file that compiles without warnings and needs no file the document does not show. Any other `cove` block is a fragment.
   ```

   In line 12 (`make test`), before "`tests/deps/*.expected` checks", add: `each whole-file \`cove\` block of \`README.md\`, \`docs/*.md\` and \`docs/std/*.md\` must compile, written in order into one directory per document (\`cove build\` with the strict C flags when it defines \`main\`, else \`cove emit\`, both with \`-Werror\`), and every code fence must name its language;`.
   - Check: `grep -n 'user guide' CLAUDE.md` prints nothing. `grep -c 'rationale.md' CLAUDE.md` is at least 1.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Create | `docs/rationale.md` |
| Create | `docs/from-c.md` |
| Modify | `README.md` |
| Modify | `docs/tour.md` |
| Modify | `docs/spec.md` |
| Modify | `docs/build.md` |
| Move | `lib/std/README.md` → `docs/std/README.md` (then edited into the index) |
| Create | `docs/std/libc.md` |
| Create | `docs/std/io.md` |
| Modify | `tests/run/std_io/main.cove`, `tests/errors/std_io_hides_stdio/main.cove`, `tests/diagnostics/std_io_must_use/main.cove`, `tests/project/test_std_io.sh` (first comment line only) |
| Modify | `tests/run.sh` |
| Modify | `CLAUDE.md` |
| Modify | `NOTES.md` |

---

## Expected Behaviour

The whole-file check (manual: `tests/run.sh` has no test of its own; make each change in a scratch copy or revert it afterwards):

| Input | Result |
|---|---|
| The documents after step 1 | every labelled block passes, and `make test` passes |
| `struct Vec2 { float x; float y; }` changed to `struct Vec2 { float x, y; }` in the tour's `// geo.cove` | `FAIL docs/tour.md:47` with `a declaration declares only one name in Cove (spec 7.3)`. `docs/tour.md:65` (`main.cove`) fails too, since it imports `geo` |
| A label added to a block that calls `parse("42");` and ignores the result | `FAIL`, because of `-Werror` |
| An opening fence ```` ``` ```` without a language, or ```` ```cvoe ```` | `FAIL <document>:<line>` with the message about languages |
| A `cove` block without a label that does not compile | not compiled, not counted |
| Two blocks labelled `// geo.cove`, the second adding a function that a later `// main.cove` calls | `main.cove` builds against the second `geo.cove` |
| A labelled block inside a list, indented two spaces (in a scratch copy of a document) | the indentation is stripped, and it passes |
| `docs/std/io.md`'s `// notes.cove` | built in its own directory, `docs/std/io.md`'s, and passes |
| A `docs/from-c.md` block labelled `// geo.cove` | does not see `docs/tour.md`'s `geo.cove`: each document has its own directory |
| A labelled `util/mathx.cove` that imports `geo` | checked with `cove emit --root <document directory>`, so it is module `util::mathx` and finds `geo.cove` |

The documents (manual):

- Reading only `README.md`, a C programmer learns what Cove is, sees one program and its C, and reaches the tour, from-c, rationale, spec, std reference and build reference from the Documentation table.
- From `docs/std/README.md`, both module pages are one link away, and each page links back. Every text line of the old `lib/std/README.md` is on exactly one of the three pages, apart from the rewritten opening and the shared rules gathered on the index.
- Each README feature link opens the matching rationale section.
- Every `c` block in `docs/rationale.md` and the README matches `cove emit`'s output for its `cove` block, apart from the removed lines.
- Every C name and command in `docs/from-c.md` "Adopting Cove file by file" works when run: `cove emit`, the `cc` line and the program's output; for the second path, `cove run` in a project with `cflags` and `ldflags` pointing at a static library.
- Nothing moved out of the tour is missing from `docs/from-c.md` (check each row of "Where existing passages go").

---

## Verification

- `make test` passes. Run it after steps 2, 3, 5-6 and 7.
- Line budgets: `wc -l README.md docs/tour.md docs/from-c.md docs/rationale.md docs/std/*.md` against the Overview table. Word budget: strip code blocks and the Install section from `README.md`, then `wc -w` the rest: at most 450.
- No untagged fence: covered by `make test`.
- Anchors: in the scratchpad, list every `rationale.md#…` and `from-c.md#…` link target, and compare with the slugs of the `##` headings:

  ```sh
  grep -oh 'rationale.md#[a-z0-9-]*' README.md docs/*.md | sed 's/.*#//' | sort -u > links
  grep '^## ' docs/rationale.md | sed 's/^## //' | tr 'A-Z' 'a-z' | sed 's/[^a-z0-9 -]//g; s/ /-/g' | sort -u > slugs
  comm -23 links slugs   # prints nothing
  ```

  Repeat for `from-c.md#`. For links into `spec.md#`, check each target heading by hand.
- No internal links: `grep -nE '\]\((\.\./)*(plans|src|NOTES|CLAUDE)' README.md docs/*.md docs/std/*.md` prints nothing.
- The manual cases in Expected Behaviour.

---

## Potential Challenges

- **A renamed heading breaks README links.** Rationale headings are fixed by step 3; the anchor check in Verification catches a mismatch.
- **Generated temporaries carry source positions** (`cove_r24_5__` is line 24, column 5). After editing a `cove` block, regenerate its `c` block rather than editing it.
- **A whole file can accidentally depend on an earlier one** in the same document. That is intended: it is how the tour builds `geo` across sections. Give each rationale section its own file names, so a section never picks up another's by mistake.
- **A whole file without `main` gets only `cove emit`,** which runs the frontend but not the C compiler, and passes a name the frontend does not know through to C. A misspelt C function there (`sqrtx`) passes until a program in the same document imports the module and is built. Where a module matters, follow it with a whole-file program that imports it, as the tour's §2 does.
- **`int main(` detection is textual.** Write `main` as `int main(` at the start of a line in examples, as every current example does.
- **The spec will be renumbered by generics,** which turns `spec x.y` links stale, as it does every textual spec reference in the repo. The generics plans own that update; the spec-link check in Verification shows the scope.
- **`docs/std/README.md` is the index under its GitHub name.** MkDocs serves a directory's `README.md` as its index page when there is no `index.md`, so the site step needs no rename.

---

## Critical Files

- [tests/run.sh](tests/run.sh) — the runner the check extends; follow `report_failure`, `STRICT_C` and the loop shapes.
- [docs/tour.md](docs/tour.md) — the source of the moved passages and the labelled blocks.
- [docs/spec.md](docs/spec.md) — §1, 2.2, 3.6, 7.1, 7.4, §8; link targets and rationale sources.
- [plans/implemented/compose.md:594-648](plans/implemented/compose.md#L594) — the precedent: `tests/run/tour` copies of the tour's program, checked by a diff.
- [tests/run/tour/](tests/run/tour/) — keeps checking the tour's §8 program.
- [NOTES.md](NOTES.md) "Decisions" and [CLAUDE.md](CLAUDE.md) "Decisions already made" — the rationale's main sources, with `plans/implemented/*.md`.
- [lib/std/README.md](lib/std/README.md) — the std reference that step 1 splits into `docs/std/`.

---

## Non-Goals

- **The website.** It comes after generics land. It will use MkDocs with the Material theme (user decision, 2026-11-21), set up at the site step, with content tabs for the Cove and generated-C pairs.[^site]
- **A `cove doc` generator** from `/** */` comments; the `docs/std/` pages stay hand-written.
- **Checking the shown generated C** against `cove emit` automatically, checking program output of document examples (`tests/run/` does that for the tour), and checking links and anchors automatically. Each is a later tooling step if drift shows up.
- **Removing `tests/run/hello` or `tests/run/tour`,** which now overlap the whole-file check but also check output.
- **Later documents:** an error-message index, a cookbook (wrapping a C library, writing a std-style module), a comparison with C3, Odin, Zig and aardappel/goose, and a changelog once there are releases.
- **Generics' design.** This plan only says where generics' documentation goes.
- **Rewriting the spec,** beyond tags, the two relabelled blocks, the `// log.cove` label and the one sentence of step 4.

---

## Notes

[^budgets]: The budgets aim at documents short enough to keep current. README: a page a reader takes in within a minute, about 450 words of prose, plus one 25-line example and the existing install text. From C to Cove: six sections, of which the two tables (about 10 and 25 rows) and the adoption example are most of the length; at most 230 lines. Rationale: twelve features of about 30 lines each (a 6-10 line Cove block, a similar C block, a paragraph each for why and cost, and up to three rejected alternatives), plus principles and the left-out list; at most 470 lines, still shorter than the 656-line spec it explains. The tour has to shrink, because its reference passages move to from-c. Tooling: the extraction and loop are about 45 lines with comments; the prototype run against the current documents was that size.

[^std-pages]: The pages live in `docs/std/` rather than beside the modules in `lib/std/` for three reasons. MkDocs serves only its `docs/` directory, so pages in `lib/` would have to be moved at the site step anyway. `make install` copies all of `lib/` into `<prefix>/lib/cove`, so pages there would be installed as part of the module tree. And `docs/std/*.md` joins the example check with one glob. No pointer file is left in `lib/std/`: `docs/build.md` "Finding modules" already says where the modules are and now links the pages. One page per top-level module is the simplest split that follows the module tree. A page per topic would be twelve pages of three lines each, since the topics differ only by their headers, and every topic shares the same rules. The index keeps the rules every module shares, so a page does not repeat them. The budgets add up to 195 lines, against 145 today: the shared rules gather onto the index almost unchanged, and each page gains a title, a link back and unindented text.

[^no-internal-links]: Internal documents name source functions and plan files, and change with every branch. A user document that links them inherits that churn and exposes work in progress. The rationale retells their reasons in user terms instead.

[^spec-reasons]: The spec gives a one-clause reason in a few places ("This lets the compiler read every file's dependencies with a cheap pre-pass", 7.3's `int *a, b;`) and argues C23 equivalence in 7.4 and 7.6, which is normative by the user's decision that a lowering must have the C23 meaning. Moving those out would make the spec harder to read and risk changing normative text. The rationale may expand a reason the spec states in one clause; it never restates a rule.

[^moves]: The user asked From C to Cove to hold "a table mapping C patterns to Cove features". The tour's §9 cheat sheet is exactly that table. Keeping both would say everything twice, and the two copies would drift. The tour's reference passages (header visibility details, linking, calling Cove from C, porting exceptions) are how-to material too, and moving them is what keeps the tour a tutorial.

[^precedent]: Searched for: any script or test that reads Markdown (`grep -rn '\.md' tests/`), how `tests/run/tour` was created ([plans/implemented/compose.md:594](plans/implemented/compose.md#L594), [:648](plans/implemented/compose.md#L648)), and other copies of tour code ([plans/implemented/impl-blocks-and-traits.md:1187](plans/implemented/impl-blocks-and-traits.md#L1187)). The existing pattern is a hand-made copy under `tests/run/`, checked once by a diff when the plan lands. It cannot carry "every example compiles": the copies drift silently, and new documents would need a copy per example. The extraction reuses everything else in the runner (`STRICT_C`, `report_failure`, the pass and fail counts, `$TMP`), so the only new pattern is reading the documents.

[^fence-tags]: Tags let a later site highlight the code and let the runner tell Cove from C. GitHub has no Cove highlighter, so a `cove` block looks as plain as the untagged blocks do today, and nothing gets worse. MkDocs and mdBook can both map `cove` to a highlighter later. Rejecting untagged or unknown languages keeps a typo such as `cvoe` from silently skipping a whole file.

[^label-rule]: The label is the comment the tour already puts on its whole files (`// hello.cove`, `// geo.cove`), so readers see which blocks they can save as a file, and no tool-specific syntax is needed. Two alternatives were rejected. Extra words in the info string (```` ```cove fragment ````) are read differently by MkDocs' superfences, mdBook and GitHub. An HTML comment before each block (`<!-- fragment -->`) is invisible to readers and would be needed on most blocks, since most are fragments. Labelling the few whole files keeps the default safe: an unlabelled block is never compiled, and a labelled one always is.

[^tree-per-doc]: The tour builds one program across sections: §2's `main.cove` imports §2's `geo.cove`, and §4's `util/mathx.cove` imports it too. Writing a document's whole files into one directory, in order, gives exactly the state a reader has at each point. Separate documents get separate directories, so `docs/from-c.md`'s `geo.cove` does not clash with the tour's.

[^werror]: `cove build` compiles and links, which proves the example compiles, without running code from a document (the `std::io` example writes `notes.txt`). `-Werror` holds whole files to the same standard as `tests/run`: no warning, either from cove or from the C compiler. A block that means to show a warning is a fragment by the labelling rule.

[^tour8]: The tour shows `geo.cove` in pieces across §2-§5, and §5 redefines §4's `Circle`, so no in-order assembly of the shown blocks gives the finished module. Repeating the finished `geo.cove` in §8 would add about 60 lines of duplicate text. `tests/run/tour/` already holds the finished program and checks its output, as before.

[^unnumbered]: A numbered heading puts its number into its anchor (`#62-multiple-return-values`), so inserting a section renumbers and breaks every link after it. The spec and tour keep their numbers, because the rest of the repo cites "spec 6.2" and "tour section 6". The new documents have no such citations to keep.

[^site]: The user chose MkDocs with the Material theme on 2026-11-21. It has content tabs, which suit Cove-beside-C examples, plus search and versioning. mdBook, the lighter alternative, has no tabs. Both read the Markdown this plan writes: relative links, GFM tables, fenced blocks with languages. Neither needs anything the documents would have to carry now.

[^c-excerpts]: Comparing a shown C excerpt with `cove emit` automatically would need the abridging rule turned into code (which lines may be dropped), and the generated C changes with each backend change. The rule "only delete lines, never edit one" makes a manual comparison quick, and regenerating is the fix when a reader reports drift.

[^generics-first]: If a generics plan merges before this one is implemented, the implementer writes the `## Generics` section from that plan's spec text and `plans/implemented/` entry, using the template, in place of the bullet. The heading's anchor is `#generics`, and the README gets a thirteenth feature bullet.

---

## Implementation Notes

- **Examples shortened to fit the per-section budget.** The plan asked for 6-10 line `cove` blocks and at most 35 lines per rationale section. Written faithfully (the `c` blocks keep each emitted line whole, none joined), the first drafts ran to 43 lines, so the examples are smaller than a natural example: `Meter` has no `static new`, `Dog` has a free function `loud` instead of a `main`, the multiple-return example is `divmod`, not `parse_digit` with an `Error`, `syntax.cove` has no `main` and no `for` loop, and the `clib` and `Meter` programs end without `return 0;`. Sections with three "Not chosen" bullets have one or two. Total: 413 lines after the audit fixes, against 470.
- **README example.** To reach 100 lines, `counter.cove` has `hit()` and `miss()` in place of `record(bool)` and no `return 0;`; its `c` block matches `cove emit` for that file.
- **Tour trimmed to exactly 430 lines** by also folding the tour's "A trait impl for a C struct …" sentence and the `std::io` reference sentence into the bullets that introduce their code blocks, by dropping the "Cove compiles to C, so the two mix freely." sentence of section 7, and by dropping the tour's "Debugging" bullet, whose content is in `docs/from-c.md` "Reading and debugging the generated C".
- **`docs/from-c.md` "C that Cove rejects"** cites [spec 2.4](docs/spec.md#24-c-headers-and-the-preprocessor) for the `#include` of a `.cove` file, because spec 7.1's table has no row for it.
- **The std index** is 22 lines, under its 40-line budget, because the shared rules were written compactly.
- **Whole-file test count.** `make test` went from 240 to 264 tests, not 251: the 11 files of step 2, 11 of the rationale, 1 of `docs/from-c.md` and 1 of the README.
- **Commit order.** The std split and fence tagging (documentation) come before the `tests/run.sh` change (tooling), because the runner fails on a fence without a language.
- **Audit round 1 fixes.** Invariant for each: a rationale `c` block is `cove emit` output for its `cove` block with lines deleted only, and a "Not chosen" reason is the one the sources give. The Must-use fragment now opens with `// in results.cove` (not a label, so it is not compiled) and its `c` block shows `results__parse`, with the ignored call deleted; the inlining and tag reasons were reworded from the inlining and tag-namespace plans; two README feature lines and one sentence in "Dot through pointers" were reworded. Only the prose of one section each changed, so no line budget moved.
- **`git mv` history.** The std move and the rewrite share one commit, so `git log --follow` stops there; the plan's own step order has no pure-move commit.
- **Factual advisories fixed before merging (user request).** Invariant: every "Not chosen" bullet names a rejected alternative and a reason the spec, CLAUDE.md's decisions or an implemented plan gives; bullets without one were dropped (typed variadics, transitive imports, the function-like macro and `#if` bullets) or replaced by a sourced alternative (`->` for methods, trait objects as dynamic dispatch, one C file for every header, a shared struct per type list). The struct-return, std cost and closing-list sentences now say what holds. In `docs/from-c.md`, the generated header is named by the module's C prefix, `legacy.c` is valid C, `geo.cove`'s method is `length_squared` so the `[[export]]` fragment adds `length` rather than redefining it, and `...args` takes effect on a definition. `docs/std/README.md` drops the `std::libc` examples from the module-names rule, as the plan's table says.
- **Final audit round fixes.** Invariant: every "Not chosen" bullet names a rejected alternative with a reason from the spec, CLAUDE.md's decisions, NOTES.md or an implemented plan, and a section keeps at least one. Seven unsourced bullets were dropped, and "Must-use results" gained the sourced one on function pointers (spec 6.1). The `lib/std` module comments that pointed at the moved README now point at `docs/std/libc.md` or `docs/std/io.md` (one line each, line counts kept); `docs/std/io.md` links the topics reason on `libc.md` instead of "above"; the `std::libc` name examples dropped from the index moved to `libc.md`; the C-patterns row for a shared `#define` constant says only an exported `enum`, since an exported `const` is not a constant expression in an importer; the C-names table uses names `geo.cove` does not rename.
- **Third audit round fixes.** Invariant: what the documents claim holds when a reader follows it. "Keep your build" now says that one `cove emit` run, on a module that imports the others, writes every module, since each run replaces the files the previous one wrote in its directory. The `[[export]]` fragment adds `norm1`, which needs no header and clashes with nothing in `geo.cove`, and `legacy.c` calls `vec2_norm1`. "C that Cove rejects" cites spec 7.1 and 2.4 for its list. The rationale's composition, function-pointer, topic-cost and `stdio.h` re-export sentences were corrected, and `tests/run.sh` documents its two numbers and gives `cove` no stdin from the loop.
