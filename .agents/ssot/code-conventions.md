# Code conventions

`docs/conventions.md` says how Cove code is written: names, files, four-space indentation, every block on lines of its own, comments and numbers, doc comments with a sectioned layout for functions, module, trait and structured type doc comments, functions, errors, tests, std and ext, and documents; std is brought into line by the plans that follow it.

## Decisions

Code conventions (user decisions, 2026-12-12, on `plans/implemented/cove-code-conventions.md`):

- Cove gets a document of recommended code conventions for writing Cove code, covering Cove code in general, documentation (doc comments and the user documents), and how `lib/std` and the future `ext` libraries are written.
- It is based on the global conventions (`~/.claude/CODE_CONVENTIONS.md`) and on the conventions of the projects under `~/typescript/`, their documentation conventions included, adapted to Cove, with no rule that is only about TypeScript or React.
- `lib/std` is brought into line with it.
- Type parameters are one capital letter.
- Helpers come before their callers in a file.
- Constants: UPPERCASE names enumerators, `constexpr` objects and tables of numbers; a `const` object that stands for a thing, such as the allocator `mem::heap`, is named like a variable.
- The rules the plan filled in stand: the order inside a file, long functions and ports, numbers and their four cases, `auto`, constants, `case` scopes, 120 characters, test names, `make` and `from`, the zero value.
- Function doc comments follow a fixed sectioned layout: a description, then the parameters, then the return values, then optional notes, deprecation and references; no `@param` tags. It is the convention for all Cove code, and required for every function doc comment in `lib/std` and `ext`: public and internal functions, methods, static functions, trait functions and impl functions alike. The user's reason: the docs are shown in editors, and fixed sections let a developer parse the important information quickly, which matters most for std and ext.
- A section's label line is followed directly by its list, with no blank line between them; blank comment lines separate the sections only.
- Return items are labelled by the return type as the signature writes it, and the check compares each label with that text, not only the number of items.
- Module and trait documentation: every module of a library opens with a module doc comment (a description, an `Example:` and `See:` links to its guide and API pages); a trait's doc comment states what implementing it promises and shows an `Example:` impl; both required in `lib/std` and `ext`.
- A trait impl's function gets a doc comment of its own only when the impl deviates from, or adds to, the trait function's documentation ("Trait function implementations should only get its own documentation if there's something in that implementation that deviates from the documentation on the trait declaration."); hover, completion and the API pages show the trait function's doc for such a function.
- Struct, union and enum doc comments are structured: a description, then optional `Example:` and `See:`; members keep their own doc comments and are never listed by hand; hover, completion and the API pages generate "Fields:" and "Values:" lists from them, each enumerator with its value.
- Every `Example:` block compiles: module, trait and type examples include their imports, and a check compiles each one, as `make test` compiles the documents' whole-file examples; so does a function's example. Since 2026-12-24 a function's, a type's and a variable's example also runs (Example section, below).
- The page's example module shows every kind of doc comment: a module doc comment, a struct and an enum with structured doc comments and documented members, a trait with its doc comment, a trait impl function without a doc comment and one with a deviation doc, and functions in the sectioned layout.
- A blank line separates the import lines from the export lines.
- No one-line bodies: a function body always holds its statements on lines of their own, even a single statement.
- Indentation is four spaces per level, never tabs.
- At the review (2026-12-12, "all as recommended"): `docs/std/README.md` says an enumerator or `constexpr` constant is uppercase and no longer names a one-line struct or impl, so it agrees with the page until plan std-code-conventions shortens its bullets; the review's advisory findings were all applied.
- Integer types (user decision, 2026-12-12): import `int32_t`, `uint64_t`, `size_t` and their limits from `std::types`; `std::libc` exists mostly for std's own modules and for porting C code. std's own imports from `std::libc::stdint` and `std::libc::stddef` stay internal use.
- Cost section (user decisions, 2026-12-15, on `plans/implemented/doc-cost-section.md`): a function's cost gets its own labelled section, `Cost:`, so that hover and the API reference show it clearly. It comes after `Returns:` and before the notes and `See:`: description, `Parameters:`, `Returns:`, `Cost:`, notes, `See:`. `Cost:` is a label line with a paragraph directly below it, no blank line between, like the list sections' labels. It is required for every function and method of `lib/std`, trait functions included, and `gen_api.py --doc-format` checks it; a function of a trait impl without its own doc comment shows its trait function's, as before, and one with its own doc comment repeats `Cost:` only where its cost differs, the trait function's `Cost:` standing for it otherwise. Hover, completion and the API reference show `Cost:` on its own line, like `Parameters:` and `Returns:`, by a hard line break after the label. Trivial cases state it too, such as `O(1).` or a single C call. std's doc comments are rewritten to it: each existing cost statement moves into the section, and one is written where a function had none, stating facts the code shows.
- Example section (user decisions, 2026-12-24, on `plans/implemented/doc-example-section.md`):
    - A function's doc comment has a section beneath `Cost:` with a usage example; types, variables and similar declarations have something similar. Only public functions need one.
    - The C names of `std::libc` and `std::posix` get examples too: "I would like a developer to have everything in front of him, instead of having to constantly go to a separate documentation source."
    - Examples run, not only compile, so that a wrong claimed result fails. Longer hovers are acceptable, so nothing is trimmed or hidden.
    - C structs, unions, variables, typedefs whose use is not obvious and about 15 `errno` codes have examples; plain number types, members, other codes and other constants have none (2026-12-27, [c-name-docs.md](c-name-docs.md)). Keywords, attributes and builtins (`src/lex/words.h`) get examples in hover too, in a separate plan, `plans/implemented/keyword-examples.md` ([editor-index.md](editor-index.md)).
    - The shape of the first 92 examples is right, and longer examples are fine (at the review of the pilot, 2026-12-24).
    - The checks of an example's layout and name cover optional examples too.
    - The pilot's budget overruns are accepted.
    - The remaining examples are written: "continue with the remaining examples".
- Type parameters (user decisions, 2026-12-24 and 2026-12-25, on `plans/implemented/type-parameter-docs.md`):
    - Hovering a type parameter, wherever it is used, shows documentation about it. Doc comments have a `Type parameters:` section for it, laid out like `Parameters:`.
    - The section is required in std.
    - The four inherent impls of `std::math` on a family of vectors or matrices, `impl<T: ops::Float> T<3>` and its like, get doc comments of their own.
    - Where a struct and a trait could both describe an impl's type parameter, only the struct's item shows.
- Loop variables (user decisions, 2026-12-25, on `plans/implemented/loop-variable-types.md`): a variable that is an index is a `size_t`; a loop that counts attempts, days or ids, or whose limit is an `int` from C, keeps `int`; counting down is `for (size_t i = n; i-- > 0;)`; and the rule stands in `docs/conventions.md`. The hover examples of `for` and `__builtin_unpredictable` (`src/lex/words.h`) index with `size_t` too.

A program that people run for its output tests standard output before it ends (user decision, 2026-12-30). That a short example may leave the test out, and the rule's place under Errors and warnings, are choices of `plans/implemented/examples-report-lost-output.md`, open to change.

## Plan choices

Not the user's; open to change (`plans/implemented/cove-code-conventions.md`):

- The page's place, a website page after "From C to Cove", and its links to `WRITING.md` and `ROADMAP.md` by GitHub address, since `mkdocs build --strict` refuses a relative link outside `docs/`.
- The page as the home of the naming and doc-comment rules; since plan std-code-conventions, `docs/std/README.md` links them and keeps only what holds for std.
- The layout's spelling: the labels `Parameters:` and `Returns:`, items `` - `name`: ``, and return items labelled by their type.
- The API reference generator inserting the blank line Python-Markdown needs before a list or a fence, so the source keeps the user's spelling.
- Empty sections left out, and a one-line comment when only the description is left.
- `self` never listed; `...args` and `...` listed; trait functions in the layout; function-pointer typedefs and fields in the layout but unchecked.
- A trait impl function's own doc comment shown before the trait function's, after a line naming it, in hover, completion, `cove query show` and the API pages; its sections optional, holding only what it has to say.
- The module doc comment's parts and limits (60 words, 12 lines of example, `See:` by site address), its place before the imports, and a module doc comment in each target file.
- A trait's doc comment with `Example:`, and its impls listed by the API page, not by hand.
- Notes after the sections, with `Deprecated:` first and `See:` for references, and the function's cost ending the comment as a sentence of its own, as `docs/std/README.md` says for every std declaration; since 2026-12-15 the cost is the `Cost:` section (Decisions).
- An item as one paragraph, with no nested list.
- Type parameters (`plans/implemented/type-parameter-docs.md`): the section stands first after the description; required of internal declarations of std too, and only of the declaration that declares the parameter, not of a method that uses its type's; optional in other projects; an impl's own doc comment only where no other declaration describes one of its type parameters, listing those; what an item says, by the table of `docs/conventions.md`.
- Empty bodies `{}` allowed; brace lists not blocks; a compound literal's `{` directly after its `)`.
- Continuation lines free, `case` labels at the `switch`'s indentation and on their own line, preprocessor lines in column 1.
- Functions that call each other keep any order.
- A type's member list generated where the text is shown, internal members left out, a field by its declaration as written, an enumerator by the value the compiler computes for it, or "value unknown" with the reason.
- An example in one of three forms, told apart by its text and by what it documents: statements after a paragraph of imports, which the check wraps in a function; a program, with the line `int main() {`; and a module's or trait's whole file. `lib/`'s examples are built as modules of a few projects (`plans/implemented/doc-example-section.md`).
- The page stated the tooling the rules need as planned, not present: until plans std-doc-format-* were in, the std modules they had not yet rewritten kept prose function doc comments, no `Example:` blocks and a doc comment on each function of a trait impl. Plan module-and-trait-docs (2026-12-12) brought the rest: hover, completion, `cove query show` and the API reference show a trait function's doc comment and a type's member list, the generator accepts the layout's items and fenced examples, and `test_vscode.sh` exempts a trait impl's functions. Plan std-doc-format-text (2026-12-12) added the layout check, run by hand as `gen_api.py --doc-format`, and `api/examples` in `make test`, which builds every `Example:` block of `lib/`, and brought `std::string`, `std::text` and `std::fmt` into the layouts. Plan std-doc-format-containers (2026-12-12) brought `std::list`, `std::deque`, `std::heap`, `std::slice`, `std::pool` and `std::sort` into them. Plan std-doc-format-tables (2026-12-12) brought `std::map`, `std::set`, `std::ordered`, `std::hash` and `std::bitset` into them: `Hash` states its contract and how integers up to 64 bits, `bool` and pointers hash once, and only the impls that add to it keep a doc comment. Plan std-doc-format-system (2026-12-12) brought `std::io`, `std::fs`, `std::posix`, `std::mem`, `std::error`, `std::ops`, `std::test`, `std::bench`, `std::libc` and `std::types` into them, so every module of `lib/` follows the layouts, and made the check part of `make test`.

Not the user's; open to change (`plans/implemented/std-code-conventions.md`):

- `tools/style_check.py` checks nine rules of the page that need no judgment: line length, braces on every body, one statement per line, every block on lines of its own, indentation, a blank line before `return`, a blank line before the export lines, four spaces before an end-of-line comment, and blank lines around a statement over several lines in a body. It reads text with comments and literals blanked, tells a block's `{` from a brace list's by its statement's code before it, whatever the spacing (a body after the `)` of a function's parameters or a condition, `const` allowed, after `else`, `do`, `defer` or a label, or as a statement of its own; a type after a head starting with `struct`, `union`, `enum`, `impl` or `trait` and holding no `=` or `(`; any other `{` a brace list), and takes a line as starting a statement when the code line before it ends in `;`, a block's `{` or `}`, or a label, every other line being a continuation line, whose alignment it leaves alone. `make test` runs it on `lib/` only, std and every later `ext` module, and on its fixtures in `tests/style/`; `tests/std` and the documents' examples follow the page by review.
- `cove fmt` applies the page's layout rules, but for line breaks inside a statement, line length and the blank lines between groups (formatting.md). `tools/style_check.py` keeps its nine rules, though `cove fmt` applies most of them: `fmt/std` reads only what a build for the host reads, which leaves out 17 of the 110 files of `lib/` and every line that `#if` skips.
- std's long functions are split into helpers that the caller calls under `[[inline]]`, so the generated code keeps one body; `scan_decimal`, `eisel_lemire` and `_driftsort` are ports and stay whole.
- Helpers first by a stable order: each function moves to just before the first code that calls it, with any of its own callees that would then come after it; every other function keeps its place, and functions that call each other keep their order.
- The comment of a one-line declaration that is opened over lines moves into the block word for word; only its wrapping changes.

Not the user's; open to change (`plans/implemented/std-doc-format-text.md`):

- The layout check lives in `tools/docs/gen_api.py` (`--doc-format`), reading each function's parameters from the index's parameter records within its signature, its results from the text of its name's line before the name, and the trait impl pairs from `implements` lines; where the index's function type counts otherwise, it says it cannot tell. It also checks that a `See:` link to `https://covelang.org/` names a page of `docs/`. Since plan std-doc-format-system it runs in `make test` too (below).
- Every `Example:` block of `lib/` is formatted, built and, but for a module's or a trait's, run by `make test` as `api/examples`: `gen_api.py --examples` writes each as a module of a project, after a line naming its doc comment's file and fence line, and a test for each that runs; where cove cannot get simdutf's flags, the whole check is skipped, as `api-docs` is, not only simdutf's examples. Examples come from the host's index, so an `Example:` in another architecture's target file is built on that architecture only; likewise `--doc-format` checks such a file only there, and `--doc-format`, `--doc-dump` and `--examples` name on stderr each one they do not read.
- `--doc-dump` prints each function's own doc text for `prose_check.py --before`; module and type comments are compared by reading their word diff.

Not the user's; open to change (`plans/implemented/std-doc-format-system.md`, for the four doc-format plans):

- The check lives in `gen_api.py`: parameters from the index, return labels from the signature's text, and a "cannot tell" fault where they disagree with the index's function type; a trait impl function's sections optional, each a subsequence of the function's; a module's, trait's and type's parts; `See:` links to the website looked up as pages of `docs/`. Every `Example:` is built as a module of a project by `api/examples`. Each rewrite kept its facts by comparing two `--doc-dump`s with `prose_check.py --before` and reading their word diff; function-pointer fields and the documents' examples are checked by reading. std was rewritten in four groups: the text modules, the containers, the tables, then the system, test and header modules.
- Writing the API reference and its `--check` first run the layout check over all of `lib/`, as `--doc-format` does, and stop with its lines on a fault, so `make api-docs` and `make test`'s `api-docs` check fail until a new declaration is laid out; `--doc-format` stays for a few modules at a time. Every mode names on stderr the target files of another architecture that it does not read; CI's `make test` on x86-64 and on AArch64 together check every target file. `tests/project/test_api_docs.sh`'s fixture follows the layouts, and checks the stop for a missing `Returns:` section and a module without a module doc comment.
- A trait states its contract once, with an example impl for a small struct; an impl function that only says the trait's words for one more type has no doc comment, its facts in a note of the trait's (`Show`'s twelve, as `Hash`'s thirteen).

Not the user's; open to change (`plans/implemented/doc-cost-section.md`):

- A program's function has `Cost:` where its cost matters to its caller, a library's always; a trait function's `Cost:` states the cost of each impl of the library that states none.
- The paragraph's forms: an order in a size a parameter or `self` names, then what dominates; a constant cost's few operations; another function's cost by its name; code Cove does not see (the C library, the kernel, a function pointer, a trait impl) named, with the statement that it decides; each choice of the flags or the processor with its condition; a debug build's added check last. A moved paragraph drops a leading "It costs" and keeps its facts.
- The hard line break as two trailing spaces, added by `with_breaks` (the API pages) and `docOf` (hover and completion) to a `Cost:` line outside a fence; the source keeps the label alone on its line.
- No `Cost:` on function-pointer typedefs and fields, which the function pointed to decides.
- The check's faults: a blank line between the label and its text, a label with its text on its line, no text, the section twice, out of order, a note before it, and a missing section, except in a trait impl's function; `Cost:` in a module's, trait's or type's doc comment is a fault too.
- The rewrite in the four groups of the std-doc-format plans, the check last.

Not the user's; open to change (`plans/implemented/doc-example-section.md`):

- An example is required in every module of `lib/` since plan `doc-examples-required` (2026-12-24); `NO_EXAMPLE` holds the exceptions. A trait impl's function, a typedef and a doc statement that names no function, struct or union may have one.
- `Example (not run):` labels an example that is compiled only, visibly, so that the reader learns that its result was not checked. An example that runs is one test in an empty directory of its own, under AddressSanitizer and UBSan, and leaves no file behind.

Not the user's; open to change (`plans/implemented/doc-examples-groundwork.md`, for the plans `doc-examples-*`):

- `gen_api.py --examples` writes the examples of doc statements whose every name the default flags hide, `?` in the index, into a project of their own built with `-D_GNU_SOURCE`. Building every example with the flag would hide that an example needs it, and gives `strerror_r` another type.
- `NO_EXAMPLE` in `gen_api.py` names each declaration that no example can show, with the reason; an entry that has an example is a fault, and so, when all of `lib/` is checked, is one whose declaration is gone (user decision, 2026-12-24).
- A test file's label must match what `cove test` does: `Example:` with a `[[test]]`, `Example (not run):` with `[[bench]]` alone.
- Deprecated C functions are shown: `api/examples` passes `-Wno-error=deprecated-declarations`.
- `api/examples` stays one check, with the memory class `heavy`, whose examples `gen_api.py` splits into projects of at most 400 (`PROJECT_EXAMPLES`), checked one after another (plan `doc-examples-required`, 2026-12-24): with all of std in one project, `cove fmt` of a sanitized cove took 4.6 GB, and 2.1 GB with 400.
- A comment in an example says what an `assert` tests, what its sources promise, or what a value or the example's own code stands for; the plan's author and its audit each read every one.
- An example never harms a file, directory or process that it did not make, in a release build either, where its asserts are gone; the page's Examples and Markdown says how. No check sees a breach, so the author and the reviewer read for it. Every example of `lib/` that runs was tried by hand on 2026-12-24, in release, in directories that held its names, and with `fork` and `posix_spawn` failing; those that are compiled only were read.

Not the user's; open to change (`plans/implemented/loop-variable-types.md`):

- Three questions in this order decide a loop variable's type: whether it is used in a subscript or passed as a `size_t`, else `int`; whether the code needs it as an `int`, then `int` without a cast; otherwise `size_t`. An example imports `size_t` only where no import of its own brings it.
- No check in `make test` keeps the rule: the second question is a judgement about what the code means, and the index does not record which uses are subscripts.

Not the user's wording; open to change (`plans/implemented/error-message-and-sort-forms.md`). The user was told that a rule would be written, and did not object (2026-12-29):

- A function that works on one value of a struct type is a method of that type, as `e.message()`. A function on text or on a slice stays a function, since a literal or an array converts to a parameter but not to a receiver, and so does one that needs its module's name to say what it does, as `path::join`. A new function gets one of the two forms, not both. std still has second forms from before the rule: `string::view(text)` beside `text.to_str()`, and `std::io`'s short forms for standard output, such as `io::write(text)` beside `stdout.write(text)`.

## Known gaps

- `std::posix::stat::getumask` and `std::posix::in::bindresvport6` have no example: glibc declares them, `getumask` under `-D_GNU_SOURCE` only, and defines neither, so a program that calls one does not link (`gap:declared-but-not-defined`) (glibc 2.39, 2026-12-24).
- Hover on a name declared in a target file shows that file's comment, without an example: only the base file's public names, which the API page lists, need one (2026-12-24).

## Open questions

None.
