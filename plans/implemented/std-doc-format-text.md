---
depends-on: [std-api-reference, cove-code-conventions, std-code-conventions, module-and-trait-docs]
---

# Doc Comments of std's Text Modules, and the Layout Check — Implementation Plan

## Overview

The user decided on 2026-12-12 that doc comments have fixed layouts, which `docs/conventions.md`, written by plan [cove-code-conventions](cove-code-conventions.md), states:

- every function doc comment: a description, `Parameters:`, `Returns:` with each item labelled by the return type as the signature writes it, then notes;
- every module of a library: a module doc comment with a description, `Example:` and `See:`;
- every trait: a doc comment stating its promise, with an `Example:` impl;
- a function of a trait impl: no doc comment unless it deviates from or adds to the trait function's, and then only what differs;
- every struct, union and enum: a description, then optional `Example:` and `See:`, its members never listed by hand, since the readers generate "Fields:" and "Values:" from the members' own comments;
- every `Example:` block is a whole file, its imports included, and a check compiles it.

All are required in `lib/std`: about 680 function doc comments, public and internal, 66 module doc comments, 8 trait doc comments and 62 type doc comments. Four plans write them by module group, each file's comments in one pass; this is the first. Plan [module-and-trait-docs](module-and-trait-docs.md), before it, builds the tools: the module's `doc` line, the trait function's doc shown for an impl function, the member lists of a type, and the blank lines the API pages need before a list or a fence.

This plan does two things:

1. **Tooling,** in `tools/docs/gen_api.py`, the API reference generator that `feature/std-api-reference` adds, and in `tests/run.sh`:
    - `--doc-format`, a check of the five layouts against the index, which knows each function's parameters, each impl function's trait function, each trait, each type and each module;
    - `--examples`, which writes every `Example:` block of `lib/` into one Cove project, and `api/examples` in `make test`, which builds it;
    - `--doc-dump`, which prints the doc text of each function, so that `tools/docs/prose_check.py --before` can show what a rewrite lost.
2. **The rewrite** of the doc comments of `std::string`, `std::text` and `std::fmt`, in `lib/std/string.cove`, `lib/std/string/`, `lib/std/text/` and `lib/std/fmt.cove`, `lib/std/fmt/`:

    | Item | Count |
    | --- | --- |
    | Function doc comments in the layout | 191: 109 public, 82 internal |
    | Functions of trait impls, kept and cut to what differs | 4: `Str`'s and `String`'s `ops::Eq` and `ops::Ord` |
    | Module doc comments | 14: 11 in full, 3 target files with one sentence and `See:` |
    | Type doc comments | 14: 11 structs, 3 enums, with their 40 fields' and 15 enumerators' comments |
    | Traits | none in this group |

The layout check runs by hand in this plan and the next two, on the modules each has rewritten. Plan [std-doc-format-system](std-doc-format-system.md), the last, makes it part of `make test` for all of `lib/`. The example check is part of `make test` from this plan on, since it passes whatever the state of the other modules: a module without examples gives it nothing to build.

**Budget.**

| Part | Budget |
| --- | --- |
| `tools/docs/gen_api.py` | at most 190 added lines that are not blank and not comments, at most 250 in all: 145 for the function, module and trait checks, 10 for type comments, 35 for `--examples` |
| `tests/run.sh` | at most 20 added lines: `api/examples` |
| `tools/fmt/gen_pow10.py` | at most 15 added lines: the module doc comment of `fmt/pow10.cove` |
| `lib/std` comments | at most 2,750 added or changed comment lines (an estimated 1,700 added and 540 rewritten for functions, 250 for module doc comments, 40 for type doc comments, 60 header lines moved); no code line changes |
| `docs/api/` | regenerated |

---

## Architecture Decisions

### The layout check reads the index, in the API generator

`gen_api.py` already reads `cove check --index` for a program that imports every module under `lib/`, and already computes each declaration's doc text as hover shows it. The layout check adds a pass over that data, so it needs no second index run and no second copy of the doc-text rule. The precedent is the generator's own stop on `<`, `>` or `*` outside backticks in a listed doc comment.[^where]

```text
gen_api.py --doc-format COVE [MODULE ...]   prints each layout fault of MODULE and its submodules
                                            (every module under lib/ when none is named); exits 1 when there is one
gen_api.py --doc-dump COVE [MODULE ...]     prints the doc text of each function, as Markdown, one heading each
```

What it checks, each counted only at its own declaration, where the record's place and its definition's place are the same:

| Subject | Records | Layout |
| --- | --- | --- |
| A function | each `top` record of kind `function` or `method`, and each `decl` record of kind `method` whose container is a trait, whose declaring file is under `lib/`; static and internal functions included | [the function layout](#what-the-check-compares-for-a-function) |
| A function of a trait impl | a function whose place is the first of an `implements` pair | none required; [a doc comment, if any, only what differs](#a-trait-impl-functions-doc-comment) |
| A trait | each `top` record of kind `interface` | [a description and `Example:`](#a-modules-and-a-traits-doc-comment) |
| A module | each `module` line whose file is under `lib/` | [a description, `Example:` and `See:`](#a-modules-and-a-traits-doc-comment); a target file a description and `See:` |
| A struct, union or enum | each `top` record of kind `struct`, `union` or `enum` with a name | [a description, then optional `Example:` and `See:`](#a-types-doc-comment) |

### What the check compares for a function

The check takes the doc text as `docOf` gives it and splits it into paragraphs at blank lines. From the index and the source it takes:

- **The parameters:** the `decl` records of kind `parameter` in the same file, after the function's name and up to the end of its signature (its `span` line), in order. Each name is read from the source at the record's place. A parameter whose source text is preceded by `...` is written `...args`. A C variadic `...`, which has no record, shows as `...` at the end of the function type in the `top` record's detail, and is written `...`. A method's `self` has no record and is never listed.
- **The results, as the signature writes them:** the source text of the name's line before the name, with attributes (`[[…]]`), `static`, `inline` and `constexpr` removed and spaces trimmed. `void` gives none; a return type list `(a, b)` gives one label per element, split at the commas outside brackets and trimmed; any other text gives one label, itself. On main every function of `lib/std` writes its return type on its name's line: 594 single types and 76 lists.
- **Cross-checks:** the number of parameter records, plus one for a method's `self`, plus one for a C `...`, must equal the number of parameters in the detail's function type; the number of results must equal the detail's. When either differs, the check cannot tell, and says so instead of guessing.

The faults it reports, with `P` for the path and `N` for the line of the function's name:

| Doc text | Function | Output |
| --- | --- | --- |
| the `append` example of `docs/conventions.md` | `Error append(Str text)` | nothing |
| `Removes every element.` | `void clear()` | nothing |
| `Removes every element.` | `Error reserve(size_t n)` | `P:N: reserve: no Parameters: section, for n` and `P:N: reserve: no Returns: section, for Error` |
| `Parameters:`, then `` - `b`: … `` and `` - `a`: … `` | `f(int a, int b)` | `P:N: f: Parameters: names b, a; the function takes a, b` |
| `Returns:`, then `` - `size_t`: … `` | `(size_t, bool) find(…)` | `P:N: find: Returns: labels size_t; the signature returns size_t, bool` |
| `Returns:`, then `` - `Error`: … `` | `error::Error add(…)` | `P:N: add: Returns: labels Error; the signature returns error::Error` |
| `Returns:`, then `` - `const T *`: … `` | `const T *at(size_t i) const` | nothing |
| `Parameters:`, a blank line, then `` - `n`: … `` | `f(size_t n)` | `P:N: f: a blank line between Parameters: and its list` |
| `Returns:` before `Parameters:` | any | `P:N: f: Returns: comes before Parameters:` |
| a paragraph `Parameters:` | `size_t len() const` | `P:N: len: Parameters: section, but the function takes none` |
| text starting with `Parameters:` | any | `P:N: f: the description is missing` |
| `` - `...args`: … `` and `` - `format`: … `` in that order | `printf(const char *format, ...args)` | `P:N: printf: Parameters: names ...args, format; the function takes format, ...args` |
| a `//` comment | any | `P:N: f: a function's doc comment is a /** */ block` |
| none | any function not of a trait impl | `P:N: f: no doc comment` |
| any | a function whose parameter records and type disagree | `P:N: f: cannot tell the parameters: the index has 2 parameter names and a type with 3` |
| any | a function whose return type is not on its name's line | `P:N: f: cannot tell the results: no return type before the name` |

A section is a paragraph whose first line is exactly `Parameters:` or `Returns:`; its other lines are its list. An item is a line of the list that starts with `- `; its label is the first code span, followed by `:`. Other lines of the list are continuations. A label matches when it equals the parameter's name, or the result's text with runs of spaces made one. The check does not judge the words.[^labels]

### A trait impl function's doc comment

The undocumented case is the common one, and the check reports nothing for it: hover, completion, `cove query show` and the API page show the trait function's doc, as module-and-trait-docs makes them. A function of a trait impl that has a doc comment states only what differs, so its sections are optional, and what it does write follows the function layout:

| Doc text | Function | Output |
| --- | --- | --- |
| none | `Str`'s `compare(const Self *other) const`, of `ops::Ord` | nothing |
| `Orders by bytes; a prefix orders first.` | the same | nothing |
| `Returns:`, then `` - `int`: … `` | the same | nothing |
| `Parameters:`, then `` - `that`: … `` | the same | `P:N: compare: Parameters: names that; the function takes other` |
| `Returns:` before `Parameters:` | the same | `P:N: compare: Returns: comes before Parameters:` |

Its `Parameters:` items are a subsequence of the parameters, in order; its `Returns:` items a subsequence of the results, labelled as the signature writes them. The impl function's own signature is the one compared, since it may write `Self` where the trait does, or a type the trait spells as `Self`.

### A module's and a trait's doc comment

A module's doc text is the `doc` line module-and-trait-docs writes at the module file's 1:1; a trait's is its `top` record's. A part is a paragraph: `Example:` is a paragraph whose first line is exactly `Example:` and whose next line opens a fence; `See:` is a paragraph starting `See: `.

| Doc text | Subject | Output |
| --- | --- | --- |
| the `tally.cove` module doc comment of `docs/conventions.md` | a module file | nothing |
| none | a module file | `P:1: std::string: no module doc comment` |
| a description and `See:` | a module file | `P:1: std::string: no Example:` |
| a description and `Example:` | a module file | `P:1: std::string: no See: links` |
| a description of 75 words | a module file | `P:1: std::string: the description has 75 words; at most 60` |
| an example of 15 lines between its fences | a module file | `P:1: std::string: the example has 15 lines; at most 12` |
| `Example:`, a blank line, then the fence | a module file or a trait | `P:N: <name>: a blank line between Example: and its fence` |
| `See: [the guide](https://covelang.org/std/strng/)` | a module file | `P:1: std::string: See: links https://covelang.org/std/strng/, which is no page of docs/` |
| a description and `See:` | a target file, `string/search.x86_64.cove` | nothing |
| a description | a trait | `P:N: Hash: no Example:` |
| `Example:` first | a module file or a trait | `P:N: <name>: the description is missing` |

A `See:` link that starts with `https://covelang.org/` must name a page that exists: with its `#…` part removed, the address's path `p` names `docs/<p>.md`, `docs/<p>/README.md` or `docs/<p>/index.md`, or `docs/api/<…>.md` for an API page. The website's `--strict` build checks relative links but not these, since they are absolute.[^see]

A target file is a file whose name has the form `<path>.<arch>.cove`. The index of an x86-64 build reads the `x86_64` target files in their base files' place, so their module records name them, and the check reaches them there; the `aarch64` ones are checked by reading.

### A type's doc comment

A struct's, union's or enum's doc text is a description, then optionally `Example:` and `See:`, in that order. The description says what a value represents, its zero value, who owns what it points to and for how long, and the rules between its fields; the check does not judge the words. Its members are never listed by hand, since hover, completion and the API pages generate the list from their own comments:

| Doc text | Type | Output |
| --- | --- | --- |
| a description | `struct String` | nothing |
| a description, `Example:` and `See:` | any | nothing |
| a description, then `Fields:` and a list | a struct | `P:N: String: Fields: is written by hand; hover lists the fields from their comments` |
| a description, then `Values:` and a list | an enum | `P:N: Mode: Values: is written by hand; hover lists the values from their comments` |
| `Parameters:` or `Returns:` | any | `P:N: String: Parameters: is not a section of a type's doc comment` |
| `See:` before `Example:` | any | `P:N: String: See: comes before Example:` |
| none | any | `P:N: String: no doc comment` |

A member's comment, a `//` at the end of its line or a `/** */` above it, is prose and is not checked here; `test_vscode.sh`'s coverage check already requires one.

### Every `Example:` block compiles

An example in any doc comment of `lib/`, a module's, a trait's, a type's or a function's, is a whole Cove file: its import lines, then declarations, with any statements inside a function the example declares, as `digits_in` in the page's `tally.cove`. It defines no `main`. The check compiles it as written, so what a reader copies is what was compiled.[^whole]

```text
gen_api.py --examples COVE DIR     writes a project into DIR: cove.project, source/example_<n>.cove for each Example:
                                   block of lib/, and source/main.cove, which imports each and returns 0
```

- **The files.** `example_<n>.cove` holds the fence's lines as `docOf` gives them, indentation kept, after a first line `// <file>:<line>` naming the doc comment's file and the fence's first line, so an error in it leads back to the comment. Numbers follow file and line order.
- **The build.** `api/examples` in `tests/run.sh` runs `--examples` into its work directory, then `cove build -Werror` with `STRICT_C` there, as `check_doc` builds a document's whole file that defines `main` ([tests/run.sh:419](tests/run.sh#L419)). It passes when the build does; on a failure it prints cove's diagnostics.
- **One project, not one build per example.** Each example is a module of its own, so two examples may both declare a `struct Token` without a clash, and std's modules are compiled once for all of them.
- **The time.** Measured on main with the debug cove of `make`, four jobs: a project of 132 example modules importing std's 22 top-level modules built in 47.5 s, and one of 22 in 39.2 s, so std's own modules take most of it and each example about 0.07 s. All of std's examples, about 90, take under a minute, and `make test` starts the check with std's runs, among its long checks, so it overlaps them.
- **simdutf.** The examples of `std::text::simdutf` and `std::text::simdutf::raw` need the library. They go into the project only when cove can get the package's flags, as `make test` decides for `tests/simdutf`; otherwise the check leaves them out and prints `SKIP api/examples: simdutf:` with cove's error, counted as skipped.

### The doc dump feeds prose_check's `--before`

`--doc-dump` prints, for each function in file and line order, `## <module>::<container>::<name>`, a blank line and its own doc text, without the trait function's that hover adds. `prose_check.py --before OLD NEW` ([tools/docs/prose_check.py:172](tools/docs/prose_check.py#L172)) then lists what the new dump lacks of the old: headings in order, code blocks, links, code spans and numbers. The words are compared by reading `git diff --no-index --word-diff` of the two dumps.[^facts]

### How a comment is rewritten

Every fact of the old comment stays, in the part where its reader looks for it:

| Old text says | Goes to |
| --- | --- |
| what the function does, its cost, what it does to `self` | the description |
| what a parameter means, its range, a precondition on it ("debug builds assert it") | that parameter's item |
| what a returned value is; each failure code and what holds after it | that value's item under `Returns:` |
| who owns a returned pointer, and how long it stays valid | that value's item |
| a source it is ported from, a spec section | a `See:` note |
| a reason to prefer another function | a note; `Deprecated:` only for a deprecated function |

Before and after, for `String::reserve`, with the wording `feature/std-api-reference` leaves to be re-read:

```cove
/** Makes room for `n` more bytes in one growth, without changing the text; `OUT_OF_MEMORY` leaves it unchanged. */
```

```cove
/**
 * Makes room for more bytes in one growth, without changing the text.
 *
 * Parameters:
 * - `n`: the bytes to make room for, beyond the length.
 *
 * Returns:
 * - `Error`: `OUT_OF_MEMORY` when the block cannot grow, with the string unchanged.
 */
```

The `Returns:` label is `Error` because `string.cove` writes `Error reserve(size_t n)`; a module that writes `error::Error` labels it so.

While rewriting a comment, also:

- put every piece of code in backticks: names, types, expressions and literals;
- in a public declaration's comment, describe an internal step in words instead of naming a `static` or `_` name: `String::append` names `_append_growing` today;
- give the same treatment to the doc comments of this group's fields, enumerators and constants, which stay prose; types follow [A type's doc comment](#a-types-doc-comment).

### The four trait impl functions keep only what differs

| Impl function | Its doc comment today | After |
| --- | --- | --- |
| `Str`'s `ops::Ord::compare` | "Negative, 0 or positive as this view orders before, with or after `*other` by bytes; a prefix orders first." | "Orders by bytes; a view that is a prefix of the other orders first." |
| `Str`'s `ops::Eq::equals` | "Whether `*other` has the same length and the same bytes." | "Equal when the lengths and the bytes are the same." |
| `String`'s `ops::Eq::equals` | "Whether `*other` holds the same bytes." | "Equal when the bytes are the same." |
| `String`'s `ops::Ord::compare` | four lines: the order, as `Str`'s, then how it compares (masks, 8 bytes a step, the 8 bytes of storage it needs) | the order in one sentence, then the rest word for word |

The part they share with `ops::Eq` and `ops::Ord` ("Negative, 0 or positive as this value orders before, with or after …", "Whether this value equals …") is cut, since hover shows the trait's after them. The wording in the table is a starting point; the step re-reads each against the trait function's comment as `feature/std-api-reference` leaves it.

### A module doc comment from each file's header

Each file of the group opens today, after the license header, with a `//` run naming the module, its main types and its guide page, mixed with notes for maintainers. The module doc comment takes the reader's part:

| Header says | Goes to |
| --- | --- |
| what the module is for, its main types and functions | the description, at most 60 words, names as code spans |
| "see the standard library guide, docs/std/text.md" | `See:`, the guide page and the module's API page by site address |
| a source it is ported from and its license notice; how a target file is chosen; what `make test` checks; "its thin functions are `inline`" | stays a `//` note, after the module doc comment |

The `Example:` is new: a whole file of at most 12 lines, its imports included, that uses the module's main type the way its guide page's first example does, with its statements in a function. Each module of the group:

| File | Module doc comment |
| --- | --- |
| `string.cove` | full; the example makes a `String`, appends and views it as a `Str` |
| `string/search.cove` | full; the example calls `find_pair` as `Str::find` does |
| `string/search/portable.cove` | full |
| `string/search.x86_64.cove` | target file: what it adds (AVX2, SSE4.2) |
| `text/ascii.cove`, `text/utf8.cove`, `text/simdutf.cove`, `text/simdutf/raw.cove` | full |
| `text/utf8/scan.cove`, `text/utf8/scan/portable.cove` | full |
| `text/utf8/scan.x86_64.cove`, `text/utf8/scan.aarch64.cove` | target file |
| `fmt.cove` | full; the example formats a `double` into a 32-byte buffer |
| `fmt/pow10.cove` | full, written by `tools/fmt/gen_pow10.py`, since `make test` compares the file with the generator's output |

---

## Ordered Implementation Steps

1. **Re-read after the plans this one depends on have merged.**
    - `tools/docs/gen_api.py`: how it runs cove, reads the index (`top`, `decl`, `span` with nine fields, `doc`, `implements`, `module`), computes doc text, selects listed declarations, and stops on a doc comment; module-and-trait-docs's `docTextOf` rule and its `with_breaks`.
    - The doc comments and header comments of `string.cove`, `string/`, `text/`, `fmt.cove` and `fmt/`: `feature/std-api-reference` moved facts from the tables of `docs/std/` into them, in today's prose form. They are this plan's starting text.
    - The site addresses of the guide and API pages, from `mkdocs.yml` and `docs/api/`.
    - `docs/conventions.md`, its "Doc comments" section and the table of cases.
    - The comments std-code-conventions moved from one-line declarations, word for word, onto their functions.

    Check: `grep -n 'Parameters:' docs/conventions.md` prints a line, and `grep -n 'def with_breaks' tools/docs/gen_api.py` prints one.
2. **`--doc-format` for functions.** Add the check of [What the check compares for a function](#what-the-check-compares-for-a-function) and [A trait impl function's doc comment](#a-trait-impl-functions-doc-comment) to `gen_api.py`: a function `layout_faults(text: str, parameters: list[str], results: list[str], partial: bool) -> list[str]` that judges one doc text, `partial` for a function of a trait impl, with both tables' cases as doctest examples in its docstring; a function `return_labels(before_name: str) -> list[str]`, with doctest examples for `void`, `const T *`, `[[nodiscard]] static inline Error` and `(size_t, Slice<const T>)`; and the code that collects each function's parameters, results and `implements` pair. Check: `python3 -m doctest tools/docs/gen_api.py` passes; `python3 tools/docs/gen_api.py --doc-format build/release/cove std::string` lists faults for the unconverted comments, and none of the form "cannot tell".
3. **`--doc-format` for modules, traits and types.** Add [A module's and a trait's doc comment](#a-modules-and-a-traits-doc-comment) and [A type's doc comment](#a-types-doc-comment): a function `part_faults(text: str, kind: str) -> list[str]`, `kind` one of `module`, `target`, `trait` and `type`, with both tables' cases as doctest examples, and the `See:` page lookup. Check: doctests pass; `--doc-format build/release/cove std::string` reports `no module doc comment` for `string.cove`, and `--doc-format build/release/cove std::ops` reports `no Example:` for each of its six traits.
4. **`--examples` and `api/examples`.** Add [Every `Example:` block compiles](#every-example-block-compiles) to `gen_api.py`, with a doctest of the function that takes the fences out of a doc text, and the check to `tests/run.sh`, started with std's runs, with its line in the header comment. Check: `make test` shows no `FAIL api/examples` on main, where no example exists; a scratch module under a copy of `lib/` with an example that calls an undeclared function makes it fail, naming the comment's file and line.
5. **`--doc-dump`.** Check: `python3 tools/docs/gen_api.py --doc-dump build/release/cove std::fmt | grep -c '^## '` prints 65: `fmt.cove`'s 64 functions on main and `append_literal_run`.
6. **The old text.** Before any comment changes: `python3 tools/docs/gen_api.py --doc-dump build/release/cove std::string std::text std::fmt > <scratch>/old.md`, and `git show HEAD:<file> | sed -n '1,/^import\|^export/p'` of each of the 14 files into `<scratch>/headers-old/`.
7. **Rewrite,** one commit per row, by [How a comment is rewritten](#how-a-comment-is-rewritten), [The four trait impl functions](#the-four-trait-impl-functions-keep-only-what-differs), [A module doc comment from each file's header](#a-module-doc-comment-from-each-files-header) and [A type's doc comment](#a-types-doc-comment), each type's comment cut to its description: a member it lists in prose keeps that fact in the member's own comment:

    | Commit | Files | Functions | Module doc comments |
    | --- | --- | --- | --- |
    | 1 | `string.cove` | 56, the four of trait impls cut | 1 |
    | 2 | `string/search.cove`, `string/search/portable.cove`, `string/search.x86_64.cove` | 25, with the two helpers std-code-conventions adds | 3 |
    | 3 | `text/ascii.cove`, `text/utf8.cove`, `text/utf8/scan.cove`, `text/utf8/scan/portable.cove`, `text/utf8/scan.x86_64.cove`, `text/utf8/scan.aarch64.cove`, `text/simdutf.cove`, `text/simdutf/raw.cove` | 50 | 8 |
    | 4 | `fmt.cove`, `fmt/pow10.cove` through `tools/fmt/gen_pow10.py` | 65, with the helper std-code-conventions adds | 2 |

    After each commit: `python3 tools/docs/gen_api.py --doc-format build/release/cove <its modules>` prints nothing, and `api/examples` builds the new examples. `scan.aarch64.cove` is not in an x86-64 index; check its four functions and its module doc comment by reading, against the same rules.
8. **Facts kept.** `python3 tools/docs/gen_api.py --doc-dump build/release/cove std::string std::text std::fmt > <scratch>/new.md`, then `python3 tools/docs/prose_check.py --before <scratch>/old.md <scratch>/new.md`. Each item it lists is put back, or named in `## Implementation Notes` with the place the fact now has; the code spans cut from the four impl functions are named there as said by the trait. Then read `git diff --no-index --word-diff <scratch>/old.md <scratch>/new.md` and check, comment by comment, that every fact of the old text is in the new. Read the word diff of each file's header against `<scratch>/headers-old/` the same way: each fact is in the module doc comment or in a `//` note.
9. **Last.** `make PROFILE=release api-docs`; `make docs`; `make test` through the memory-guarded wrapper. Check: no `FAIL` line, `api/examples` passes with the group's 11 module examples, and `--doc-format` for the three modules prints nothing.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `tools/docs/gen_api.py`, `tests/run.sh` |
| Modify | `tools/fmt/gen_pow10.py` |
| Modify | `lib/std/string.cove`, `lib/std/string/**/*.cove`, `lib/std/text/**/*.cove`, `lib/std/fmt.cove`, `lib/std/fmt/pow10.cove` (regenerated): comments only |
| Modify | `docs/api/` (regenerated) |

---

## Expected Behaviour

- The cases of the five tables, as doctest examples of `layout_faults`, `return_labels` and `part_faults`, unit-testable.
- `api/examples` builds every `Example:` block of `lib/` and fails, naming the comment, when one does not compile without warnings.
- On the rewritten modules, `--doc-format` prints nothing and exits 0. On a module not yet rewritten, it lists faults and exits 1.
- `--doc-dump` of an unchanged module prints the same text twice in a row, so `prose_check.py --before` of a dump against itself lists nothing.
- Hover over `s.reserve(` in VS Code shows the description, then "Parameters:" with `n`, then "Returns:" with `Error`, as three blocks (manual).
- Hover over `std::string` in `import std::string { Str };` shows the module doc comment, its example indented (manual).
- Hover over `==` between two `Str` values, or over `equals` in `Str`'s impl, shows "Equal when the lengths and the bytes are the same.", then "From `Eq::equals`:" and the trait function's doc (manual).
- `docs/api/std/string.md` opens with the module doc comment and shows each list and the example as a list and a code block, not as one paragraph (manual, in `make docs-serve`).

---

## Verification

- `python3 -m doctest tools/docs/gen_api.py` passes; `make test` runs it as `api/doctest`, which module-and-trait-docs added.
- `python3 tools/docs/gen_api.py --doc-format build/release/cove std::string std::text std::fmt` prints nothing.
- `prose_check.py --before` of the two dumps lists nothing that `## Implementation Notes` does not account for.
- `make docs` passes `--strict`, so no list ran into a paragraph on the API pages (the hook of [tools/mkdocs/hooks.py:133](tools/mkdocs/hooks.py#L133)).
- `make test` passes, `tests/std` runs as many tests as before, since no code line changed, and the check of `fmt/pow10.cove` against `tools/fmt/gen_pow10.py` passes.

---

## Potential Challenges

- **The index's `span` and `doc` lines changed with `feature/std-api-reference`.** Use the generator's own reader of them, never a second one.
- **A generic function's copies.** The index records a generic once, at its declaration. If the merged generator sees more than one record per place, the check takes each place once.
- **Long items.** A continuation line follows its item with no blank line. A blank line would end the list, and the next line would start a paragraph.
- **Modules whose names a user does not call.** `string::search`, `utf8::scan`, their `portable` submodules and `fmt::pow10` serve another std module. Their example shows the call that module makes, and the description says which module calls them, so a reader who lands there knows where to go.
- **An example's own imports.** An example that imports what its module already passes on, or a module twice, fails to compile ("module 'std::string' is imported more than once"), which is right: a reader copying it would meet the same error. Write each import once.
- **The lines that tests quote.** No file of this group is quoted by a test or document line number (`grep -rnE '(string|fmt|text/[a-z0-9_/.]+)\.cove:[0-9]' tests docs`); a module doc comment moves every line of its file down, so if the merged main adds such a quote, update it in the same commit.

---

## Critical Files

- `tools/docs/gen_api.py` (after `feature/std-api-reference` and module-and-trait-docs merge): the generator this plan extends, and the precedent for the check.
- [tools/docs/prose_check.py:172](tools/docs/prose_check.py#L172) (`compare`): the before-and-after check.
- `docs/conventions.md`: the layouts and their cases.
- [editors/vscode/index.js:656](editors/vscode/index.js#L656) (`docOf`): the doc text the check reads, which hover shows.
- [tools/fmt/gen_pow10.py](tools/fmt/gen_pow10.py): writes `fmt/pow10.cove`, its module doc comment included.

---

## Non-Goals

- **The other modules' comments:** plans std-doc-format-containers, std-doc-format-tables and std-doc-format-system.
- **Making the check part of `make test`:** plan std-doc-format-system, once every module is rewritten.
- **Function-pointer typedefs and fields:** the index gives no parameter names for a type, so the check leaves them to review. This group has none.
- **Rewording for readability:** a rewrite keeps the old words where they fit, and moves them where the layout puts them.

---

## Notes

[^where]: A text check, such as `tools/style_check.py`, would have to parse signatures to know a function's parameters, and it would disagree with the compiler on generics, function-pointer parameters and named variadic parameters. A separate script reading the index would repeat the generator's index reader and its doc-text rule. Adding the check to the generator keeps one reader of each. The generator's index covers the files of the host's target: on x86-64 the `x86_64` target files, on AArch64 the `aarch64` ones. CI builds on both, so plan std-doc-format-system's `make test` wiring checks every target file there; on one developer's machine the other architecture's files are checked by reading.

[^whole]: Wrapping a fragment in a function by rule was considered. It would need a rule for which lines are imports, which are declarations and which are statements, decided from text, and a return type for the wrapper; an example that returns a value, or declares a struct and its impl as a trait's example does, would not fit one wrapper. A whole file needs no rule, compiles as the reader sees it, and costs the example a function header and its closing brace.

[^labels]: The user decided on 2026-12-12 that the check compares each return label with the return type as written in the source, not only the number of items. The index's detail spells a type as C sees it, typedefs resolved: `(struct Arena, struct Error) (unsigned long)` for `Arena`'s `static (Arena, Error) reserve(size_t bytes)`, so it cannot give the written text; the name's line can, and on main it holds the return type of all 670 functions of `lib/std`. The detail still gives the count, so a signature the text rule misreads is reported as "cannot tell", never as a wrong label.

[^see]: The website's link check sees only relative links; a module doc comment's links are absolute because hover has no base for a relative one (cove-code-conventions). Without this lookup a renamed guide page would leave every module doc comment that links it broken, unseen.

[^facts]: `prose_check.py --before` counts code spans, numbers and links over the whole dump, not per comment, so a code span moved from one function's comment to another's would pass it. The word diff, read comment by comment, catches that, and also a lost fact in plain words, which no count sees. The dump's headings, compared in order, catch a function whose comment disappeared. The headers are `//` comments, which no index line holds, so they are compared by reading their word diff; 14 headers of about four lines each make that a short read.

---

## Implementation Notes

- **`api/examples` without simdutf.** The plan left out only `std::text::simdutf`'s examples where cove cannot get the package's flags. `gen_api.py` finds the examples through the index of a program that imports every module of `lib/`, and without the package that check fails before any index is printed, so no example can be found; knowing which modules need the package would need the module graph from a check that fails. The check is skipped whole instead, with cove's error, as `api-docs` is, through a shared `report_gen_api_failure` in `tests/run.sh`.
- **A failing example names its comment in the report.** Cove's diagnostics name `source/example_<n>.cove`, in a work directory that the run removes, so `api/examples` adds a line per example they name: "example_1.cove is the example whose fence opens at lib/std/ops.cove:13", taken from the file's first line. Checked with an example calling an undeclared function in `std::ops`, then removed.
- **More than the tables report.** The function check also reports a section written twice, a list item without a `` `label`: ``, and a `See:` link to a missing site page in a function's comment, by the module rule. `--doc-format` and `--doc-dump` take a module path with no file of its own, such as `std::text`, for its submodules, and stop on a name that is neither a module nor a prefix of one, which would otherwise print nothing.
- **The cost sentence last.** The plan's table puts a function's cost in the description; `docs/conventions.md`, the approved rules, end the comment with it as a sentence of its own, which the rewrite follows.
- **`WriterFunctions::write`.** The plan says this group has no function-pointer field; `string.cove` has one. Its comment takes the function layout by its type's parameter names (`context`, `data`, `len`), as `docs/conventions.md` asks; the check does not read fields.
- **Facts the dump comparison lists** (`prose_check.py --before` of the old and new dumps):
    - `start <= end <= len`: `Str::slice`'s items say `start <= end` and `end <= len`.
    - `*other` (4): cut from the four trait impl functions of `Str` and `String`; `ops::Eq::equals` ("Whether this value equals `other`") and `ops::Ord::compare` ("Negative, 0 or positive …"), shown after them, say it.
    - `kernel_kind` (5 to 3), `has_sse42` (1 to 0) and the number 42: the public `find_pair`, `rfind_pair`, `find_any` of `string/search.x86_64.cove` and `count` of `text/utf8/scan.x86_64.cove` named these internal functions; each now says in words which instructions run when the flags enable them or the processor runs them, unless `COVE_STD_NO_RUNTIME_SIMD`.
    - The float grammar of `parse_double` and `scan_decimal`: the same span, now on one line instead of broken across two.
- **Headers.** Each file's old header is in its module doc comment or a `//` note after it; `simdutf.cove`'s note that a function given an empty view skips the C call, and `simdutf/raw.cove`'s link order, stay `//` notes.
- **Sizes.** `tools/docs/gen_api.py`: 242 added code lines against 190, and 552 in all against 250; the doctests of every table case and the conventions' docstrings take most of the rest. `tests/run.sh`: 40 added, 12 removed, against 20, with the shared skip function. `tools/fmt/gen_pow10.py`: 15 net. `lib/std`: 2,262 added and 525 removed comment lines, against 2,750; the code-unchanged check strips comments from the old and new files and finds the code the same.
- **Examples.** `api/examples` builds 11 module examples: `string`, `string::search` and its `portable`, `text::ascii`, `text::utf8`, `utf8::scan` and its `portable`, `text::simdutf`, `simdutf::raw`, `fmt` and `fmt::pow10`.
- **Audit round 1 fixes.**
    - A trait impl function's comment may open with a section (`layout_faults`, `partial`): the rule restored is the plan's table, where such a comment's sections are optional and it needs no description, since the trait function's follows it in hover. Only the "description is missing" fault reads `partial` there; a function outside an impl still needs one. The two doctests now use the plan's texts, with no description before the section.
    - A function the check cannot tell prints only its reasons (`function_faults`): an empty reason, which `signature_of` gives for the results when it has already failed on the parameters, is no fault line.
    - `kernel_kind`'s cost in both x86-64 target files holds only where the processor decides, as the old text said; with the flags or `COVE_STD_NO_RUNTIME_SIMD` it is a constant.
    - ARCHITECTURE.md's stage 9 paragraph describes `--doc-format`, `--doc-dump`, `--examples` and `api/examples`, and the code conventions' ssot bullet on planned tooling says what this plan brought.
- **Final audit round fix.** `--doc-format`, `--doc-dump` and `--examples` read the files of the host's index, so on x86-64 they passed over the `aarch64` target files without a word, and `--doc-format std::text` printed nothing though it had not read `scan.aarch64.cove`. Each now names on stderr every target file of another architecture that it does not read (`modules_named` with `held` false); the exit status is unchanged. `docs/build/projects.md` names the `SKIP api/examples:` line beside the other two.
