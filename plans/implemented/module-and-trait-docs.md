---
depends-on: [std-api-reference, cove-code-conventions]
---

# Module, Trait and Type Doc Comments in the Tools — Implementation Plan

## Overview

The user decided on 2026-12-12, as `docs/conventions.md` states after plan [cove-code-conventions](cove-code-conventions.md):

- Every module of a library opens with a module doc comment: a description, an `Example:` and `See:` links.
- A function of a trait impl has a doc comment only where it deviates from or adds to the trait function's documentation. Readers of the code are then shown the trait function's documentation.
- The API generator accepts the layouts these rules and the function layout write: section labels followed by `- ` items, and fenced `Example:` blocks with blank lines in them. It keeps its guard against stray Markdown where that still protects a page (user decision, 2026-12-12, after the merged generator was found to reject both).
- A struct's, union's or enum's doc comment describes the type and never lists its members by hand. Each member keeps its own doc comment, and the readers generate a "Fields:" or "Values:" list from them, an enumerator with its value.

This plan builds what those rules need, in the tools that show doc comments. It writes no std comment: the four doc-format plans that follow write each file's comments in one pass.

| Reader | Module doc comment | Function of a trait impl | Struct, union or enum |
| --- | --- | --- | --- |
| The index (`src/sema/index.cpp`) | a `doc` line at the module file's line 1, column 1 | nothing new: `implements` lines pair it with its trait function | a `value` line per enumerator: its enum's place and its value |
| Hover (`editors/vscode/index.js`) | shown on an import path and on `m::` | its own doc, if any, then "From `Hash::hash`:" and the trait function's | the doc, then "Fields:" or "Values:" |
| Completion (`editors/vscode/completion.js`) | shown for a module after `import` and for `m` | as hover | as hover |
| `cove query show` (`src/sema/query.cpp`) | not a subject today; unchanged | as hover | unchanged: it prints the declaration's lines, members and their comments included |
| The API pages (`tools/docs/gen_api.py`) | after the page's title, replacing the known gap that a module page has no description | as hover, read from `implements` lines, which the generator does not read today | as hover, each item linking the member's entry |
| `test_vscode.sh`'s coverage check | | an undocumented impl function is exempt | unchanged: members keep their own doc comments |

It also keeps a fenced example's indentation, which hover and the pages lose today, and changes the generator's Markdown check so that the sectioned layout and fenced examples pass it and render as lists and code blocks on the site.

**Budget.**

| Part | Budget (lines that are not blank and not comments) |
| --- | --- |
| `src/` | at most 50: 30 for the module's doc line, 20 for the enumerator's enum and value |
| `editors/vscode/` | at most 75: 45 for modules and impl functions, 30 for member lists |
| `tools/docs/gen_api.py` | at most 110: 30 for modules and impl functions, 25 for member lists, 55 for the Markdown rule, the fences and the blank lines |
| Tests (`tests/project/test_index.sh`, `test_vscode.sh`, `test_query.sh`, `test_api_docs.sh`) | at most 190, outside the source budget: 50 of them in `test_api_docs.sh` |
| Documents | at most 65 changed lines, `.agents/ssot/api-reference.md` included |

The type part was costed in plan cove-code-conventions ("Addendum: Structured type comments") and decided by the user on 2026-12-12. It joins this plan rather than one of its own because it changes the same three readers in the same places, `docTextOf` and the generator's entry text, and the plan stays one review of the tools within these budgets.[^types-here]

---

## Architecture Decisions

### A module's doc comment is found by one rule, beside `doc_comment`

The module doc comment is the first comment of the module's file that starts with `/**`, stands alone on its lines, and ends before the line of the file's first import, export line or declaration. The license header and `//` notes are `//` comments, so they are never it. A function `module_doc_comment(comments, first_code_line, text)` in [src/support/source.cpp](src/support/source.cpp), beside `doc_comment` ([src/support/source.cpp:60](src/support/source.cpp#L60)), returns its range, or none.

| File starts with | Module doc comment |
| --- | --- |
| license header, blank, `/** Growable arrays. … */`, blank, `// notes`, `import …` | the `/** … */` |
| license header, blank, `// std::list: …`, `import …` | none |
| `/** Counts of byte values. */` directly above `struct Tally {` with no import | none: that comment is `Tally`'s, since it is directly above a declaration |

The index writes it as a `doc` line keyed at the module file's line 1, column 1, which is the place every `use` record of the module's name targets today. The index's `doc` lines are written in `docs()` ([src/sema/index.cpp:859](src/sema/index.cpp#L859)); the module's line is written once per module file there.[^place]

### The trait's doc is looked up through `implements`, by each reader

The index already pairs each impl function with its trait function: an `implements` line holds both places. Hover, completion and `cove query show` read those lines already ([editors/vscode/index.js:525](editors/vscode/index.js#L525), [src/sema/query.cpp:176](src/sema/query.cpp#L176)); the generator starts reading them in this plan. Each gains one lookup: for a place that has an `implements` pair, the text shown is the place's own doc text, if any, then a line "From `<Trait>::<name>`:" and the trait function's doc text. The trait's name and the function's come from the trait function's record, its container and its name.

```text
Hash for bool's hash, undocumented        Show for double's show_value, documented
---------------------------------         -----------------------------------------
From `Hash::hash`:                         Shows a `double` with 17 significant digits, which read back
                                           exactly (`DBL_DECIMAL_DIG`).
This value's hash under `seed`, …
                                           From `Show::show_value`:
Parameters:
- `seed`: …                                Writes this value as text into `out`, …
```

In the extension, one function `docTextOf(index, place, linesOf)` returns that text, and hover and completion both call it.[^one-lookup]

### A fenced example keeps its indentation

`docOf` ([editors/vscode/index.js:656](editors/vscode/index.js#L656)) and the generator's `doc_text` ([tools/docs/gen_api.py:297](tools/docs/gen_api.py#L297)) both trim every line. Inside a fence, from a line starting with ```` ``` ```` to the next, it now removes only the comment marker and the one space after it, so an example's indentation survives. The generator's doc text follows the same rule, as std-api-reference defines it as `docOf`'s.

| Comment line | Doc text line, outside a fence | Inside a fence |
| --- | --- | --- |
| ` * Appends a value.` | `Appends a value.` | — |
| ` *     return false;` | `return false;` | `    return false;` |

### The API pages get a blank line before a list and before a fence

The user's layout puts a section's list or fence directly under its label line. Measured with the site's own Markdown extensions (`build/docs-venv`): without a blank line, Python-Markdown prints `Parameters:` and its items as one paragraph, and `pymdownx.superfences` puts the fence's code block inside the label's `<p>`, which is invalid HTML. VS Code renders a `MarkdownString` with markdown-it, which follows CommonMark: a list or a fence may start right after a paragraph line, so hover and completion need nothing. Python-Markdown, which renders the website, needs a blank line before both. When `gen_api.py` writes a doc text into a page, it inserts an empty line before a line starting with `- ` or ```` ``` ```` when the line before it is not empty and is not part of the same list.

| Doc text | Written to the page |
| --- | --- |
| `Parameters:` / `` - `n`: the bytes `` / `` - `m`: more `` | `Parameters:` / (empty) / `` - `n`: the bytes `` / `` - `m`: more `` |
| `` - `n`: the bytes, `` / `continued here` / `` - `m`: more `` | unchanged: the continuation and the second item belong to the list |
| `Example:` / ```` ```cove ```` / `x();` / ```` ``` ```` | `Example:` / (empty) / the fence unchanged |

A line belongs to a list from a `- ` line to the next empty line.

### The generator's Markdown check accepts the layouts and still stops stray Markdown

The merged generator stops on a doc comment when, outside a code span, a line starts with `#`, `- `, `+ ` or a number and `.` or `)`, or the text holds `<`, `>` or `*` (`NOT_MARKDOWN`, [tools/docs/gen_api.py:45](tools/docs/gen_api.py#L45), checked in `doc_text`). A code span never crosses a blank line (`CODE_SPAN`, line 41). So every `Parameters:` item stops it, and so does a fenced example with a blank line in it, since the fence then is no code span and its code's `*` and `<` are outside one. The rule becomes block by block:

1. **Fences first.** A line starting with ```` ``` ```` and a language, such as ```` ```cove ````, opens a fence, and the next line that is exactly ```` ``` ```` closes it. A fence's lines are code: no check reads them, no code span in them is linked, and they keep their indentation. A fence with no language, or one that does not close, stops the generator, as `make test` stops a document's fence with no language.
2. **Lists only in a section.** A line starting with `- ` is a list item only in the paragraph whose first line is `Parameters:` or `Returns:`; the paragraph's other lines are its items and their continuation lines. Anywhere else it stops the generator, as today.
3. **The rest as today.** Outside fences, `<`, `>` and `*` outside a code span, and a line starting with `#`, `+ ` or a number and `.` or `)`, stop it. Code spans are found in the text between fences, so a fence never pairs with a stray backtick.

| Doc text | Result |
| --- | --- |
| a description, `Parameters:`, `` - `n`: the bytes, `` and `to make room for` on the next line, then `Returns:` and an item | passes; the page shows two lists |
| `Example:`, then a ```` ```cove ```` fence holding `int *p = nullptr;`, a blank line and `    return p < q;` | passes; the page shows the code with its indentation |
| `Example:`, then a fence ```` ``` ```` with no language | stops: `the doc comment of f opens a fence with no language` |
| a fence that does not close | stops: `the doc comment of f opens a fence at line N that does not close` |
| a line `- by Point::sum` in the description | stops, as `test_api_docs.sh` checks today: `holds '-'` |
| `See:`, then `` - `List` `` | stops: a list item outside a `Parameters:` or `Returns:` section |
| `# Usage` | stops: `holds '#'` |
| `` ` alone ``, a blank line, then `Then <b> by` | stops at the `<`, as today |
| `1. first` outside a fence | stops: `holds '1.'` |

The error names the file and line as today, and says "a list item outside a Parameters: or Returns: section" for the second rule. The layout's own checks, section order and labels, are plan std-doc-format-text's `--doc-format`; this rule only keeps a page from rendering what the author did not mean.[^markdown-rule]

### A type's doc text is followed by a list of its members

For a struct, a union or an enum, every reader appends to the type's doc text a list generated from its members' records, in declaration order:

| Type | List |
| --- | --- |
| struct, union | "Fields:", then one item per field: the field's declaration as its line writes it, from its first character to its `;`, then `:` and its doc text on one line |
| enum | "Values:", then one item per enumerator: its name, ` = ` and its value, then `:` and its doc text on one line |

The `decl` records of kind `property` already carry their struct or union as container. A member whose name starts with `_` is left out, as completion and the API pages leave internal names out, and a type with no other member gets no list. A member with no doc comment is listed without the `:` part. A field whose `;` is not on its line, such as a nested union, is listed by its name and the type the index gives it.

The index gives an enumerator's enum and value:

- **Its enum:** a new line `value <file> <line> <column> <enum file> <enum line> <enum column> <decimal> <reason>` per Cove enumerator gives its enum's place. The `top` record's container field stays empty: every reader takes a `top` record with a container for an impl function (the generator's `declaration`, [tools/docs/gen_api.py:357](tools/docs/gen_api.py#L357), would stop on it), so the enum's place goes on the new line instead. An enumerator of an anonymous enum, such as `enum : size_t { BOUND = 256, }`, has empty enum fields and is in no list.
- **Its value:** the `value` line's `<decimal>`, with an empty `<reason>`. The checker already computes every value, by spec 7.13, before it asks libclang an enum's underlying type: `enum_values` ([src/sema/check_constant.cpp:655](src/sema/check_constant.cpp#L655)) gives `= e` the value of `e`, the first enumerator without one 0, and each later one the previous plus 1. A C name in `e` has the value libclang gave it through the header cache, so `FROM_START = SEEK_SET` gets 0 on Linux. The index writes those values; it asks nothing new.
- **When it cannot tell:** for a value the checker does not evaluate, such as `= sizeof(int)`, or one C leaves undefined, the line's value is `-` and its reason `decide_enum` already gives for the enum's type ("Cove does not evaluate the value of 'X'"), and the item reads `` `X` (value unknown: Cove does not evaluate the value of 'X') ``. No reader guesses a value by counting enumerators.

The lists are generated where the text is shown, never stored in the index, so a member's comment edited in the editor shows in the type's hover at the next check.[^member-lists]

### Undocumented trait impl functions are exempt from "every declaration has a doc comment"

`test_vscode.sh`'s coverage check ([tests/project/test_vscode.sh:1489](tests/project/test_vscode.sh#L1489)) leaves out each record whose place is the first of an `implements` pair. CLAUDE.md's line 11 and docs/std/README.md's "Doc comments" bullet say the same. The layout check of plan std-doc-format-text applies the rest of the rule.

---

## Ordered Implementation Steps

1. **Re-read the merged generator** (main 2c983ad2): `doc_text`, `NOT_MARKDOWN`, `CODE_SPAN`, `declaration`, `describe`, `render_entry` and `render_module` in `tools/docs/gen_api.py`; `tests/project/test_api_docs.sh`; `.agents/ssot/api-reference.md`. What this plan relies on, as found when it was amended: `FIELDS` reads no `implements` or `value` line, `parse_index` already keys `doc` lines by line and column, so the module's `doc` line at 1:1 needs no new parsing, and an entry with no doc comment renders without one, so an undocumented impl function does not stop the generator. Check: `grep -n 'NOT_MARKDOWN' tools/docs/gen_api.py` prints its definition and its use.
2. **The module's `doc` line.** Add `module_doc_comment` to `src/support/source.cpp` and its declaration to `source.h`, with a doc comment. In `src/sema/index.cpp`'s `docs()`, write the module's `doc` line through `doc_line`, keyed at the module file's 1:1. Update [ARCHITECTURE.md](ARCHITECTURE.md)'s paragraph on the index. Check: in `tests/project/test_index.sh`, a fixture module with a license header, a `/** */` block and an import prints `doc|<file>|1|1|<start>|<end>`; one with only `//` lines prints none; the third row of the rule's table prints `Tally`'s doc line and no module line.
3. **`docOf` keeps fence indentation.** Check: `test_vscode.sh`'s `docOf` cases ([tests/project/test_vscode.sh:671](tests/project/test_vscode.sh#L671)) gain the two rows of the table, and the old cases still pass.
4. **`docTextOf` and hover.** Add `docTextOf` to `index.js` and export it. `hoverAt` uses it for every target, and for a `namespace` record shows a `module <name>` code line, the name from the module's `module` line, then the module doc. Check: `test_vscode.sh` hovers on an import path, on an undocumented impl function and on a documented one, and gets the three texts of [the lookup](#the-traits-doc-is-looked-up-through-implements-by-each-reader).
5. **Completion.** `item`'s documentation comes from `docTextOf`. A module item, after `import` ([editors/vscode/completion.js:202](editors/vscode/completion.js#L202) and line 232) or a bound module name (line 263), carries its file and gets the module doc, without the declaration line a module does not have. Check: `test_vscode.sh` resolves a module item and an undocumented impl method and gets the doc texts.
6. **`cove query show`.** For a function with an `implements` pair, `show` prints its own doc comment, if any, then "From `<Trait>::<name>`:" and the trait function's doc comment. Check: `tests/project/test_query.sh` on a fixture with an undocumented impl function prints the trait's comment.
7. **The generator.** In `gen_api.py`: `implements` and `value` in `FIELDS` and `parse_index`; the Markdown rule of [The generator's Markdown check](#the-generators-markdown-check-accepts-the-layouts-and-still-stops-stray-markdown) in `doc_text`, as a function `markdown_fault(text: str) -> tuple[int, str] | None`, the line and the thing it stops on, with the table's rows as doctest examples, and `render_entry` linking code spans only outside fences; the module doc text after a page's title, in `render_module`; an impl function's doc text as `docTextOf` composes it; the blank lines of [The API pages get a blank line](#the-api-pages-get-a-blank-line-before-a-list-and-before-a-fence), as a function `with_breaks(text: str) -> str` whose docstring holds the table's three rows as doctest examples; the fence rule of `docOf`, in `doc_text`. Add `api/doctest`, `python3 -m doctest tools/docs/gen_api.py`, to `check_profile` ([tests/run.sh:436](tests/run.sh#L436)) in the shape of the prose checks, with its line in the header comment. In `tests/project/test_api_docs.sh`, the fixture's `geo.cove` gains a function in the sectioned layout with a continuation line and an `Example:` fence holding a blank line, `*`, `<` and an indented line; the test checks the page holds the blank line before `- ` and before the fence, and the indented line as written, and that `--check` passes; then, each in turn as the existing cases do, a fence with no language, a fence that does not close, a list item after `See:` and a `#` line stop it, naming the line. The three existing stops stay as they are. Check: `python3 -m doctest tools/docs/gen_api.py` passes; `make PROFILE=release api-docs` regenerates `docs/api/` with no other change than those rules make, since no std comment has a list or a fence yet.
8. **Member lists.**
    - In the compiler: each enumerator's `value` line, with its enum's place, from `enum_values`, with `decide_enum`'s reason where a value is not known; the checker keeps the values for the index as it keeps its other answers. Update ARCHITECTURE.md's paragraph on the index. Check: `test_index.sh` on a fixture enum with a plain enumerator, one set to a macro (`SEEK_END`) and one set from an earlier enumerator prints the enum's place and the three values; one set to `sizeof(int)` prints `-` and the reason; the index of the generator's program, every module of `lib/`, prints no `value` line with `-`.
    - In the extension: `docTextOf` appends the list for a struct, union or enum, by [the rule](#a-types-doc-text-is-followed-by-a-list-of-its-members). Check: `test_vscode.sh` hovers on a fixture struct with a public field, an internal one and a field with no comment, and on an enum, and gets the two lists; completion's `resolve` on the struct gets the same text.
    - In the generator: the same list under a type's entry, each item linking the member's anchor. Check: the regenerated page of `std::io` lists `Mode`'s 12 values and `Origin`'s three, `FROM_START = 0`.
9. **The coverage exemption.** In `test_vscode.sh`, build a set of the first places of `all.implements` and leave them out of `undocumented`. Check: the check still passes, and removing the doc comment of `Hash for short`'s function in a scratch copy leaves it passing, while removing `List::len`'s fails it.
10. **Documents.**
    - `docs/build/editor-index.md`, the `doc` section: a module's doc line, keyed at line 1, column 1, and its rule.
    - `docs/editors/` page on hover ([editors](docs/editors/checking-and-navigation.md#navigation-hover-and-colours)): hover on a module, on an impl function, and on a type with its member list.
    - `docs/build/editor-index.md`: the `value` line.
    - `docs/build/queries.md`, `show`: the trait function's doc comment.
    - `docs/std/README.md`, "Doc comments": every module has a module doc comment; a function of a trait impl has one only where it differs from its trait's, and is otherwise exempt.
    - `CLAUDE.md:11`: "Every declaration in `lib/std` … has a doc comment" gains "except a function of a trait impl that adds nothing to its trait's, and every module has a module doc comment".
    - `.agents/ssot/api-reference.md`: its plan-choice bullet on what stops the generator becomes the rule of [The generator's Markdown check](#the-generators-markdown-check-accepts-the-layouts-and-still-stops-stray-markdown), and its known gap "A module's header comment is not a doc comment, so a module page has no description of its own" is removed, since the module doc comment fills it.
    - `.agents/ssot/std-doc-comments.md`, `editor-index.md`, `agent-queries.md`, `enum-types.md`: a plan-choice sentence each; `enum-types.md`'s says the index shows the values spec 7.13 gives, and "value unknown" with the reason where the checker does not evaluate one.
    - Check: `make docs` passes.
11. **Last.** `make`, `make PROFILE=release`, `make PROFILE=release api-docs`, `make test` through the memory-guarded wrapper. Check: no `FAIL` line.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `src/support/source.cpp`, `src/support/source.h`, `src/sema/index.cpp`, `src/sema/query.cpp`, and where the checker hands the index its answers (`src/sema/check_constant.cpp`, `src/sema/check_internal.h`), `ARCHITECTURE.md` |
| Modify | `editors/vscode/index.js`, `editors/vscode/completion.js` |
| Modify | `tools/docs/gen_api.py`, `tests/run.sh` |
| Modify | `tests/project/test_index.sh`, `tests/project/test_vscode.sh`, `tests/project/test_query.sh`, `tests/project/test_api_docs.sh` |
| Modify | `docs/build/editor-index.md`, the hover section of `docs/editors/`, `docs/build/queries.md`, `docs/std/README.md`, `CLAUDE.md`, `.agents/ssot/std-doc-comments.md`, `.agents/ssot/editor-index.md`, `.agents/ssot/agent-queries.md`, `.agents/ssot/enum-types.md`, `.agents/ssot/api-reference.md` |
| Modify | `docs/api/` (regenerated) |

---

## Expected Behaviour

- The three rows of the module doc comment rule, in `test_index.sh`.
- Hover on `list` in `import std::list;`: a `module std::list` line, then the module doc, once the group plan has written it; before that, the line alone.
- Hover on `x.hash(s)` with `x` a `short`, whose impl function has no doc comment: "From `Hash::hash`:" and the trait function's doc.
- Hover on `d.show_value(…)` with `d` a `double`, documented: its own doc, then the trait's after the line.
- `cove query show 'Show::show_value'` on a fixture: the same composition.
- `docOf` keeps `    return false;` inside a fence and trims it outside.
- `with_breaks` of a text with no list and no fence returns it unchanged.
- The generator passes a doc comment in the sectioned layout and one with a fenced example holding a blank line, `*` and `<`, and still stops on a `#` line, raw HTML outside code spans and fences, a list item outside a section, `1.` outside a fence, a fence with no language and one that does not close (`test_api_docs.sh`).
- The coverage check passes with an undocumented impl function, and fails for an undocumented ordinary method.
- Hover on `io::Origin`: its doc, then "Values:" with `` `FROM_START` = 0 ``, `` `FROM_CURRENT` = 1 `` and `` `FROM_END` = 2 ``, each with its comment.
- Hover on `io::PathBuffer`: its doc and no list, since its one field is internal.
- The renderings of `Tally`, `Class` and an undocumented `classify` in plan cove-code-conventions ("What hover shows for the example").

---

## Verification

- `make test` passes, with the new cases of `test_index.sh`, `test_vscode.sh`, `test_query.sh` and `test_api_docs.sh`, and `api/doctest`.
- `make docs` passes `--strict` with the fixture-like pages: no list run into a paragraph ([tools/mkdocs/hooks.py:133](tools/mkdocs/hooks.py#L133)).
- `make docs` passes `--strict`.
- Manual, in VS Code: hover on an import path, on an impl function with and without its own doc, and completion after `import std::`.

---

## Potential Challenges

- **The module's 1:1 key and the file's first declaration.** A declaration can never start at line 1, column 1 while a module doc comment is above it, so the key cannot collide with a declaration's `doc` line in a file that has a module doc comment.
- **A module item in completion has no span.** `item` reads a declaration line from a span; a module item takes its documentation without one.
- **A trait in a C header.** Traits are Cove only, so the trait function's doc is always a Cove file's, rendered as Markdown.
- **An enum of a C header.** Hover on a C enum shows its declaration from the header and no list: member lists are for Cove types, whose members' comments are doc comments. Its constants keep the values the header cache already holds.
- **The value of an enumerator in a target file.** A target file's enum is read in its base file's place, so its values are those of the build's target, as everything else in the index is; a value set from a C macro is the value of the build's headers.
- **Values Cove does not evaluate.** The user's decision said the values are read through libclang. The checker's values are libclang's wherever a C name is involved, and Cove evaluates the rest by C23's rules; an expression it does not evaluate, `sizeof(int)`, is the one case where libclang could tell and Cove does not. Asking libclang for it would mean building the module's C file before its enum is known, a restructuring of `decide_enum`; std has no such enumerator, so the plan shows the reason instead and the report names the choice.[^unevaluated]

---

## Critical Files

- [src/support/source.cpp:60](src/support/source.cpp#L60) (`doc_comment`), [src/sema/index.cpp:859](src/sema/index.cpp#L859) (`docs`, `doc_line`): the precedent for the module's line.
- [editors/vscode/index.js:348](editors/vscode/index.js#L348) (`hoverAt`), [editors/vscode/index.js:656](editors/vscode/index.js#L656) (`docOf`), [editors/vscode/completion.js:621](editors/vscode/completion.js#L621) (`item`), [editors/vscode/completion.js:664](editors/vscode/completion.js#L664) (`resolve`).
- [src/sema/query.cpp:593](src/sema/query.cpp#L593) (`show`): where it prints a doc comment with the declaration's lines; a trait function's comment is printed after them, as it is in another file.
- [tools/docs/gen_api.py:45](tools/docs/gen_api.py#L45) (`NOT_MARKDOWN`), [tools/docs/gen_api.py:297](tools/docs/gen_api.py#L297) (`doc_text`), [tools/docs/gen_api.py:490](tools/docs/gen_api.py#L490) (`render_entry`), [tools/docs/gen_api.py:507](tools/docs/gen_api.py#L507) (`render_module`).
- [tests/project/test_api_docs.sh](tests/project/test_api_docs.sh): the generator's cases, which the new rule extends.

---

## Non-Goals

- **Writing std's module, trait or impl doc comments:** the four doc-format plans, each file in one pass.
- **The layout check of module docs, trait docs and impl functions:** plan std-doc-format-text, where the check is built.
- **A module subject for `cove query`:** it has none today; adding one is not needed for these rules.
- **The layout check of type doc comments, and compiling the examples:** plan std-doc-format-text.

---

## Notes

[^place]: Keying the module's doc at 1:1 needs no new kind of index line: every reader already looks up `doc` lines by a place, and a module name's `use` records already target that place, so hover finds the module doc with the lookup it uses for any declaration. A new `moduledoc` line was considered; it would need a parser change in every reader for the same information.

[^types-here]: A plan of its own was considered: about 75 lines of tools and 50 of tests. It would edit `docTextOf`, `resolve`'s text and the generator's entry text right after this plan adds them, a second review of the same functions. Together the plan stays under 240 lines of source, the size of the earlier tool plans in this repository.

[^member-lists]: Storing each type's list as text in the index was considered; the index would then repeat every member's comment, and a reader would still need the members' places to link them. The value is the one thing no reader can work out from the index today, so only it is added. Counting enumerators to guess a value was rejected by the accuracy rule: `= SEEK_SET`, or a value set from another constant, would be guessed wrong.

[^markdown-rule]: Dropping the check for list items and keeping only `<`, `>` and `*` was considered; a stray `- ` line would then turn a sentence into a list on the site with no warning, which is what the check was added for. Allowing lists after any line ending in `:` was considered too; it would let `See:` and `Example:` hold hand-made lists, which the conventions do not have, and the narrower rule costs no more. Fences are taken out before code spans are found because a fence is a block, not a span: Markdown ends a code span at a blank line but not a fence.

[^unevaluated]: `decide_enum` already stops at the first value it cannot evaluate and gives the enum's type as "cannot tell" with that reason, so such an enum is rare in practice: its type is unknown to every check that needs it. The member list says the same thing about the same enumerator, so the two answers agree.

[^one-lookup]: Writing the trait's doc range under the impl function's key in the index was considered. A `doc` line's range is in the declaration's own file, while a trait function is often in another module's file, so the line would need a new field, and every reader would change anyway. Each reader already holds the `implements` pairs, so the lookup costs a few lines in each and keeps the index as it is.

## Implementation Notes

- **Where the module doc comment is found.** The plan has the index find it. The import pre-pass reads past the comments before the imports without recording them, and the index sees only the parser's records, so `lex_module` lexes the file's first token once more from offset 0 with a `LexRecords` and stores the result as `Module::doc`; the index writes it at 1:1. `module_doc_comment` takes the comments, the first token's line, whether that token starts a declaration and the file (to see that a comment opens with `/**`), not the signature the plan sketched.
- **An unclosed fence** is reported at its opening line, where the writer must add the closing one, not at the comment's last line.
- **The check that no std enumerator has `-` as its value** is in `test_vscode.sh`'s coverage check, which already reads the index of every std module, not in `test_index.sh`.
- **Enumerator values** are kept in `Program::enumerator_values` as the `value` line's last two fields, since `Ast::all` is const to the checker (as `Program::bound_impls`); `Checker::unknown_value` gives the reason `decide_enum` gives too.
- **Documents edited beyond the plan's list:** `docs/conventions.md` (its "are to"/"will" sentences in the present tense, and the paragraph on what `make test` checks), `docs/editors/imports-and-completion.md` (completion's module documentation), and `.agents/ssot/code-conventions.md` (its plan choice on tooling as planned).
- **Shared files changed** (with plan std-code-conventions): `CLAUDE.md` (line 11), `docs/std/README.md` (the Doc comments bullet), `.agents/ssot/std-doc-comments.md` (a plan-choice sentence), `tests/project/test_vscode.sh` (the coverage check and the tally cases), and `docs/api/` (regenerated in the code commits that change the generator). `tests/run.sh` gained the `api/doctest` check in the first code commit.
- **Sizes** (lines that are not blank and not comments): `src/` 101 added, 11 removed, against 50: 52 for the module's doc line and the values, 12 in `query.cpp` for `show`, which the budget's breakdown left out, and 37 from the audit's fixes (a field's container through anonymous structs and typedefs, and one doc comment per declaration); `editors/vscode/` 71 against 75; `gen_api.py` 108 against 110; tests 230 against 190, 53 of them in `test_api_docs.sh` against 50, the audit's fixes adding 56; documents within 65 changed lines.
- **Audit round 1, member lists of anonymous members.** Invariant: a field record's container is the name the field is reached by: its struct's or union's; for an anonymous struct or union without a declarator, whose fields C23 6.7.2.1 makes its enclosing one's, the enclosing one's, through any depth; for an anonymous one a typedef names, the typedef's; empty for one with a declarator, which no name reaches. Readers: `memberList` (by container, within the type's span, a typedef's included), the generator's `member` (by container alone: its span-containment owner, which put a declared nested struct's fields under the outer struct, is gone), `cove query`'s qualified names and the outline's detail, which now name the enclosing struct for a promoted field. Named structs keep their containers, so only anonymous members change, from no container to the one C gives them.
- **Audit round 1, a one-line type's comment.** Invariant: a doc comment documents one declaration, of those `doc_comment` finds it for the one whose first token comes first (`docs`; round 2 found that ordering them by their names gave a one-line `typedef struct { … } T;`'s comment to its first field), so a one-line enum's, struct's or typedef's comment is not its members'; and `reach` follows only anonymous members, so a named struct nested without a declarator keeps its own name, whatever order the tags come in. Every `doc` line reader is unchanged. `io::Origin`'s enumerators, `Cap4.n` to `Cap32.n` and `Utf8.bytes` lost the type's comment, so their types are now written on lines of their own with a comment per member, as the conventions ask; `lib/std/io.cove`, `list.cove` and `text/utf8.cove` are thereby shared with plan std-code-conventions too, and so are the places that quote `List::at`'s assert by its line, which moved from 116 to 131: `tests/project/test_asserts.sh`, `tests/project/test_std_list.sh` (with `SmallList`'s, from 402 to 417), `docs/build/projects.md`, `docs/spec/7-4-lowering.md` and `docs/std/libc.md`. api-reference.md's known gap about it is removed.
