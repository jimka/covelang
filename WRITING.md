# Writing Cove's documentation

This guide is for anyone who writes or rewrites Cove's user documentation: `README.md` and the pages in `docs/` and in its directories, such as the standard library pages in `docs/std/`. It also covers the doc comments in `lib/`, which the API reference in `docs/api/` shows.

The documents are accurate, but often hard to read. A reader should understand each sentence on the first pass. Every rule below serves that goal, and none of them may cost accuracy.

## The six rules

1. One idea per sentence. A sentence that needs "and" to join a second claim becomes two sentences.
2. Subject and verb early. The reader should know who does what within the first few words.
3. Name things instead of chaining possessives. "The definition its module's C file leaves" becomes "what the module's C headers define".
4. Active voice, with Cove or the developer as the subject.
5. Short paragraphs. A paragraph makes one point; a section that covers several modules or measurements uses a list or subheadings.
6. Numbers by context. Benchmark figures go in a table where the reader compares several figures across items or implementations, or in [How std compares](docs/performance.md) with a link. One or two figures that back a single point stay in their sentence.

## Applying the rules

- Most sentences fit in 25 words. A sentence over 40 words almost always holds two ideas.
- A paragraph has at most 150 words. Once every page is rewritten, `make test` will fail a longer one.
- Keep the exact terms. Plain wording replaces a chain of clauses, never a precise name such as `Str`, lvalue or monomorphization.
- A sentence that names more than three things, each with a clause of its own, becomes a list.
- A benchmark figure is a measured time, size or ratio set against another implementation or an earlier version. A table of them says where they were measured. A single cost may stay in its sentence: "Reading headers takes about 37 ms for `std::libc`."
- For the website, put a blank line before every list and table, and indent anything inside a list item by four spaces.

## Rules per document

- The tour and From C to Cove speak to the reader as "you".
- The Book of Cove speaks to the reader as "you" and assumes no C. A `console` block there is run by `make test`, and its output compared; a `text` block is not.
- The example programs speak to a reader who knows the language: a few notes on why a program is built as it is, and no teaching. `make test` runs their `console` blocks as it does the book's.
- The rationale keeps its sections (what, Cove beside its C, why, cost, not chosen), with a list wherever a section covers several items. A **Why.** or **Cost.** longer than 150 words continues in more paragraphs. A section that covers several modules gets a subheading for each module or group.
- The spec stays normative, but states one rule per sentence.
- The std pages lead with a working example and link their module's page of the API reference, which lists each declaration.
- The other pages follow the six rules.

## Rewriting a page

A rewrite changes how a page says things, never what it says.

- Keep every claim, figure, link and code span. `python3 tools/docs/prose_check.py --before OLD PAGE` lists each heading, code block, link target, code span and number of the old version that the page lacks.
- Keep every heading as it is, since other pages link to its anchor. A new subheading must not repeat a heading of its page.
- Leave code blocks as they are. A Cove block directly followed by its generated C stays that way: the website shows the pair as two tabs.
- When a sentence's meaning is unclear, keep its words and split it only where its clauses already break. List it for the reviewer rather than guess.
- Rewrite a long page in sections, one commit each, so that a reviewer can compare before and after.
- `python3 tools/docs/prose_check.py PAGE` gives the worklist: the paragraphs over 150 words and the sentences over 40, longest first.
- Check the result with `make test`, which compiles the page's whole-file examples, and `make docs`, which fails on a broken link or anchor.
- In the spec, every changed sentence keeps its exact meaning.

## Before and after

These pairs come from the documents as they stood when this guide was written.

### One idea per sentence

From the rationale, Macros by place:

> A macro means the definition its module's C file leaves, the same in the module's `.c` and in the headers Cove prints for it, and the code other modules read gets its module's definitions back around it.

After:

> A macro in a module's code means the definition that the module's C headers leave: the last one, if a header defines it again. Cove keeps that meaning wherever the code ends up: in the module's `.c` file, in the headers Cove writes for it, and in code that other modules compile, such as a copy of a generic function. Where another module defines the macro differently, Cove puts the original definition back around that code.

### Subject and verb early

From Building Cove programs, on warnings for C names. The verb, "never warn", came after 60 words:

> Names Cove leaves to the C compiler without a declaration (those a header the module cannot see declares, the arguments a function-like macro does not look up, and the names the C compiler confirms, such as `__builtin_expect`, [spec 2.4](docs/spec/2-modules.md#24-c-headers-and-the-preprocessor)), names on lines an `#if` skips, which Cove does not read, C struct tags and members, attributes and the names inside a macro's expansion never warn.

After:

> These names never warn:
>
> - names on lines that an `#if` skips, which Cove does not read;
> - C struct tags and members;
> - attributes;
> - the names inside a macro's expansion;
> - names that Cove leaves to the C compiler without a declaration ([spec 2.4](docs/spec/2-modules.md#24-c-headers-and-the-preprocessor)):
>     - those that a header the module cannot see declares;
>     - the arguments that a function-like macro does not look up;
>     - the names that the C compiler confirms, such as `__builtin_expect`.

### Name things instead of chaining possessives

From the rationale, Macros by place:

> One record per macro, typed as the headers leave it, and one lookup of it, `macro_at`, answer every question alike, and with the definition's text a guard can write each piece's macros back.

After:

> Cove keeps one record per macro, with the type the headers leave it. One lookup, `macro_at`, reads that record, so every question about the macro gets the same answer. The record holds the definition's text, so a guard can write back the macros of each piece of code.

### Active voice

From Editors and debugging, on changing a signature:

> A new parameter's value is inserted as written at every call, where its names may mean something else; an unknown name in it, or a call that then has the wrong number of arguments, is reported by the check that refuses the change.

After:

> Cove inserts the new parameter's value as written at every call, where its names may mean something else. If the value holds an unknown name, or a call then has the wrong number of arguments, the check reports it and refuses the change.

### Short paragraphs and lists

From the rationale, The standard library, abridged:

> `std` has `std::libc`, the C standard library, `std::types`, the type names and their limits with names for vector types, `std::io`, files and streams as methods on `FILE`, `std::fs`, the file system by path, … and `std::bench`, what benchmarks call.

After:

> `std` has these modules, each documented in [the reference](docs/std/README.md):
>
> - `std::libc`: the C standard library.
> - `std::types`: the type names and their limits, with names for vector types.
> - `std::io`: files and streams, as methods on `FILE`.
> - `std::fs`: the file system, by path.
> - …
> - `std::bench`: what benchmarks call.

### Numbers by context

From the rationale, The standard library. The reader compares `sort_stable` with three other sorts, so the figures go in a table:

> At default flags in [How std compares](docs/performance/results.md), it sorts 100000 random `int`s in 1215421.94 ns against Rust's `sort`'s 1195447.19, in 1218679.50 ns against C++'s `std::stable_sort`'s 2550238.25 and in 1210925.75 ns against `qsort`'s 6980520.00, each pair measured together; …

After:

> [How std compares](docs/performance/results.md) times `sort_stable` on 100000 random `int`s against three other sorts, each pair together, at default flags:
>
> | Compared with | `sort_stable` | The other sort |
> | --- | --- | --- |
> | Rust's `sort` | 1215421.94 ns | 1195447.19 ns |
> | C++'s `std::stable_sort` | 1218679.50 ns | 2550238.25 ns |
> | `qsort` | 1210925.75 ns | 6980520.00 ns |

### One rule per sentence in the spec

From the spec, 2.1:

> An `import` after an export line is a compile error, `imports come before export lines`, and so is an `import` after any other token, `imports must come before all declarations and preprocessor lines`, and an export line after any other token, `export lines come right after the imports, before any declaration or preprocessor line`.

After:

> Each of these placements is a compile error, with its own message:
>
> - An `import` after an export line: `imports come before export lines`.
> - An `import` after any other token: `imports must come before all declarations and preprocessor lines`.
> - An export line after any other token: `export lines come right after the imports, before any declaration or preprocessor line`.
