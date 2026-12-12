# Cove Code Conventions Document — Implementation Plan

## Overview

This plan writes `docs/conventions.md`, a page of the website titled "Code conventions". The page tells a Cove programmer how to write Cove code:

- names, file layout and formatting;
- comments, numbers and doc comments: the fixed layout of a function's doc comment, a module's doc comment at the top of each file, a trait's doc comment, and when a trait impl's function has one;
- types, functions, errors and tests;
- how the libraries under `lib/` are written;
- examples in documents.

The standard library is the page's running example. The page gathers rules that already exist in the repository, linking where a rule is stated elsewhere. It fills the gaps that the global conventions and the TypeScript projects' conventions reveal, and it states the rules the user decided on 2026-12-12.

The plan touches only documentation:

- the new page;
- its navigation entry in [mkdocs.yml:62](mkdocs.yml#L62);
- one row in the README's documentation table ([README.md:94](README.md#L94));
- a pointer in [CLAUDE.md:7](CLAUDE.md#L7) and [CLAUDE.md:8](CLAUDE.md#L8);
- a new area file of `.agents/ssot/` with its index line.

It changes no `.cove` file and no page of `docs/std/`. Six later plans build the tools the rules need and bring `lib/std` and the documents' examples into line with the page and add the checks that keep them there ([The plans that follow](#the-plans-that-follow)). They run after `feature/std-api-reference`.[^split]

**Budget.**

| Part | Budget |
| --- | --- |
| `docs/conventions.md` | at most 5,000 words (`wc -w`), its example included; no paragraph over 150 words (`python3 tools/docs/prose_check.py docs/conventions.md` lists none) |
| `mkdocs.yml`, `README.md` | one line each |
| `CLAUDE.md` | one sentence added to line 7, one clause to line 8 |
| `.agents/ssot/` | one new area file of at most 60 lines, one index line |
| Source code | none |

---

## Decisions Made by the User

Recorded as the user's, and in the new ssot file (step 4), dated 2026-12-12:

- Cove gets a document of recommended code conventions for writing Cove code.
- It covers three things: Cove code in general; documentation, meaning doc comments and the user documents; and how `lib/std` and the future `ext` libraries are written.
- It is based on the global conventions (`~/.claude/CODE_CONVENTIONS.md`) and on the conventions of the projects under `~/typescript/`, their documentation conventions included. It is adapted to Cove, with no rule that is only about TypeScript or React.
- `lib/std` is brought into line with it.
- **Type parameters** are one capital letter.
- **Helpers come before their callers** in a file.
- **Constants:** UPPERCASE names enumerators, `constexpr` objects and tables of numbers. A `const` object that stands for a thing, such as the allocator `mem::heap`, is named like a variable.
- **The rules this plan filled in stand:** the order inside a file, long functions and ports, numbers and their four cases, `auto`, constants, `case` scopes, 120 characters, test names, `make` and `from`, the zero value.
- **Function doc comments follow a fixed sectioned layout:** a description, then the parameters, then the return values, then optional notes, deprecation and references. There are no `@param` tags. The layout is the convention for all Cove code. It is required for every function doc comment in `lib/std` and `ext`: public and internal functions, methods, static functions, trait functions and impl functions alike. The reason is the editor: hover and completion show the comment, and a fixed layout lets a developer find the parameters and results at a glance, without reading the signature.
- **A section's label line is followed directly by its list,** with no blank line between them. Blank comment lines separate the sections only.
- **Return items are labelled by the return type as the signature writes it,** and the check compares each label with that text, not only the number of items.
- **Module and trait documentation** (go, as proposed): every module of a library opens with a module doc comment: a description, an `Example:` and `See:` links to its guide and API pages. A trait's doc comment states what implementing it promises and shows an `Example:` impl. Both are required in `lib/std` and `ext`.
- **Trait impl functions** get a doc comment of their own only when the impl deviates from, or adds to, the trait function's documentation. In the user's words: "Trait function implementations should only get its own documentation if there's something in that implementation that deviates from the documentation on the trait declaration." Hover, completion and the API pages show the trait function's doc for such a function.
- **Struct, union and enum doc comments are structured** (2026-12-12, as costed in [Addendum: Structured type comments](#addendum-structured-type-comments)): a description, then optional `Example:` and `See:`. Members keep their own doc comments and are never listed by hand; hover, completion and the API pages generate "Fields:" and "Values:" lists from them, each enumerator with its value.
- **Every `Example:` block compiles:** module, trait and type examples include their imports, and a check compiles each one, as `make test` compiles the documents' whole-file examples. A function's example, where one has any, follows the same rule.
- **The page's example module shows every kind of doc comment:** a module doc comment, a struct and an enum with structured doc comments and documented members, a trait with its doc comment, a trait impl function without a doc comment and one with a deviation doc, and functions in the sectioned layout.
- **A blank line separates the import lines from the export lines.**
- **No one-line bodies:** a function body always holds its statements on lines of their own, even a single statement.
- **Indentation is four spaces per level,** never tabs.

Settled earlier, and only linked or restated by the page:

- the naming rule (2026-11-22);
- `WRITING.md`'s six rules (2026-12-10);
- the rules for every std module in [docs/std/README.md:55](docs/std/README.md#L55);
- std's API conventions in `.agents/ssot/` (errors, element access, iteration, memory, doc comments, internal names, strings);
- the spec's rules on what is valid Cove;
- the license header rule of [CLAUDE.md:10](CLAUDE.md#L10).

No question of this plan is open.

---

## Architecture Decisions

### One user-facing page, `docs/conventions.md`, beside the guides

The page is a website page for Cove programmers, listed in the navigation after "From C to Cove". Rules that only contributors need sit in its section "Libraries shipped with Cove", which says so in its first sentence. The precedent is [docs/std/README.md:55](docs/std/README.md#L55), "Rules for every module": a user page that already holds std's writing rules, internal ones included.[^placement]

### The page links a rule stated elsewhere and states the rest once

Each rule has one home.

| Rule | Home | The page |
| --- | --- | --- |
| What is valid Cove (`__` in names, one declarator, placement of imports) | the spec | links the section |
| std's API rules (zero cost, errors, walks, accessors, paths, internal names, SIMD) | [docs/std/README.md:55](docs/std/README.md#L55) | links the section |
| How prose is written | `WRITING.md` | links it by its GitHub address |
| Names, layout, formatting, comments, numbers, doc comments, types, functions, errors and warnings, tests, examples | this page | states them |

The naming rule and the doc-comment rule are stated today in docs/std/README.md's "Names" and "Doc comments" bullets ([docs/std/README.md:60](docs/std/README.md#L60), [docs/std/README.md:114](docs/std/README.md#L114)). They apply to all Cove code, so this page becomes their home. Plan std-code-conventions shortens those two bullets to the std-only parts and a link, since `docs/std/` is being edited by `feature/std-api-reference`. Until then both pages state them. The page's doc-comment rules add the sectioned layout, which docs/std/README.md does not state; the two pages must not contradict each other.[^two-homes]

### Links outside `docs/` use the GitHub address

`WRITING.md` and `ROADMAP.md` are not in `docs/`, so `mkdocs build --strict` refuses a relative link to them. The page links them by their GitHub address:

- `https://github.com/jimka/covelang/blob/main/WRITING.md`
- `https://github.com/jimka/covelang/blob/main/ROADMAP.md#principles`

Every license header already uses that address form for `LICENSE`, as [lib/std/pool.cove:2](lib/std/pool.cove#L2) shows.

### A function's doc comment has four parts, in a fixed order

Every function doc comment is laid out as follows. A blank comment line separates the parts; a label line is followed directly by its list, as the user decided. The sections are plain Markdown: hover and completion render them as they are, and the API reference generator adds the blank line its Markdown needs before a list.[^doc-layout]

```cove
/**
 * Appends `text` to the end of the string, growing its block when needed.
 *
 * Parameters:
 * - `text`: the bytes to append; may be empty.
 *
 * Returns:
 * - `Error`: `OUT_OF_MEMORY` when the block cannot grow, with the string unchanged.
 *
 * See: [std::string](https://covelang.org/std/string/).
 */
```

1. **Description.** One or more paragraphs, saying what the function does for its caller, its cost where it matters, and what it does to `self`.
2. **`Parameters:`** A label line, then directly below it one list item per parameter in the signature's order. Each item is `` - `name`: `` followed by what the parameter means and what values it takes.
3. **`Returns:`** A label line, then directly below it one item per returned value in order. Each item is labelled with the value's type exactly as the signature writes it, `` - `size_t`: ``, `` - `const T *`: ``, `` - `error::Error`: ``. A return type list `(size_t, bool)` gets two items, `` `size_t` `` and `` `bool` ``. The layout check compares each label with the signature's text.
4. **Notes,** optional: paragraphs after the sections. A deprecation comes first and starts with `Deprecated:`, naming what to use instead. References start with `See:`, followed by links or spec sections ("See: spec 7.5."). Any other note is a plain paragraph.

How each case is written:

| Case | Rule |
| --- | --- |
| No parameter, `self` aside | no `Parameters:` section |
| Returns `void` | no `Returns:` section |
| Neither section | the description alone, which may be a one-line `/** … */` |
| `self` | never listed; the description says what happens to "this list". A `const` method says nothing more, since its signature shows `const`. |
| A static function in an impl | every parameter listed, as for any function |
| `...args` | listed as `` - `...args`: ``, and a C variadic `...` as `` - `...`: `` |
| A function-pointer parameter, `inline int (*compare)(…)` | listed by its name, `` - `compare`: ``, saying what it returns for which arguments |
| A type parameter `T` | no section; the signature shows its bound, and the description or an item says what `T` is when that matters |
| A trait's function | the layout; its description states the contract every impl keeps |
| A function of a trait impl | no doc comment, unless the impl deviates from or adds to the trait function's documentation; see [A trait impl's function](#a-trait-impls-function-is-documented-only-where-it-differs) |
| A typedef or field of function-pointer type | the layout, by the parameter names its type writes; no tool checks it |
| A precondition on one parameter | in that parameter's item: "below `len()`; debug builds assert it" |

An item is one paragraph. A long item continues on the next comment line, indented two spaces more than the `-`, with no blank line and no nested list.[^item-shape]

### Empty sections are left out

A function with no parameters has no `Parameters:` section, and a `void` function has no `Returns:` section. An empty section would add two lines that say what the signature already shows.[^empty-sections]

### Every module opens with a module doc comment

A module's doc comment is the first `/** … */` comment of its file that comes before the first import, export line or declaration. It follows the license header and comes before any `//` notes for maintainers. Its parts, a blank comment line between them:

1. **Description,** at most 60 words: what the module is for, and its main types and functions as code spans, which the API page links.
2. **`Example:`,** a label line followed directly by a fenced `cove` block of at most 12 lines: a whole file, as [Every `Example:` block is a whole file](#every-example-block-is-a-whole-file-that-make-test-compiles) says.
3. **`See:`** its guide page and its API page, by their site addresses, since a relative link means nothing in hover: `See: [the guide](https://covelang.org/std/list/), [the API reference](https://covelang.org/api/std/list/).`

The guide page keeps the long form, read from start to end; the module doc comment is the short form for a glance, and may share the guide's first paragraph and example word for word. A target file carries a module doc comment of its own, since the compiler reads it in the base file's place: one sentence on what it adds, and the same `See:` links. A program's modules may have one; a library's must.[^module-docs]

### A trait's doc comment states the promise and shows an impl

A trait's doc comment has a description: what a type that implements the trait promises, and who calls its functions. Then `Example:` with a short impl in a fenced `cove` block, then notes. Each function of the trait has the function layout, its description stating what every impl must keep. Which types implement the trait is not written by hand: the API page lists them under "Impls:".

### A trait impl's function is documented only where it differs

A function of a trait impl has no doc comment, unless the impl deviates from or adds to the trait function's documentation. Its doc comment then says only that: what this type does differently, or what it adds, such as how `Show` writes a `float`. It uses the function layout's sections only for the parameters and results it has something to say about, in the signature's order.

Hover, completion, `cove query show` and the API page show, for a function of a trait impl:

| The impl's function | Shown |
| --- | --- |
| has no doc comment | the trait function's doc comment, after a line naming it: "From `Hash::hash`:" |
| has a doc comment | its own doc comment, then the trait function's, after the same line |

The index already pairs each impl function with its trait function (`implements` lines), so each reader looks the trait's doc up there. An undocumented function of a trait impl is exempt from every "every declaration has a doc comment" rule and check.[^impl-docs]

### A struct's, union's or enum's doc comment describes; the readers list its members

A type's doc comment is a description, then optional `Example:` and `See:`, a blank comment line between them. The description says what a value represents, its zero value, who owns what it points to and for how long, and the rules that hold between its fields. It never lists the members: each field and enumerator keeps its own comment, and hover, completion's details and the API pages generate the list from those comments, so the list cannot drift from the declaration.

| Type | Generated list |
| --- | --- |
| struct, union | "Fields:", one item per field: its declaration as written, then its comment |
| enum | "Values:", one item per enumerator: its name and value, then its comment |

A member whose name starts with `_` is left out of the list, as completion and the API pages leave internal names out. An enumerator's value is the one spec 7.13 gives it, which the compiler already computes; where the compiler does not evaluate a value, such as `= sizeof(int)`, the item says "value unknown" and why. [What hover shows for the example](#what-hover-shows-for-the-example) shows both lists.[^type-docs]

### Every `Example:` block is a whole file that `make test` compiles

An example in a doc comment, a module's, a trait's, a type's or a function's, is a whole Cove file: its import lines, then declarations, with any statements inside a function the example declares. It defines no `main`. A reader copies it as it is, and a check of plan std-doc-format-text compiles every example of `lib/` in `make test`, with `-Werror` and the strict C flags of the documents' examples, so an example cannot drift from the library.[^examples]

### A blank line between the imports and the export lines

The export lines, with the `//` comment above them, start after a blank line. On main, all 63 files of `lib/std` that have export lines put them directly after the last import.

### Every block holds its contents on lines of its own

A block is the body of a function, of `if`, `else`, `for`, `while`, `do` and `switch`, and of a `struct`, `union`, `enum`, `impl` or `trait`. Its `{` ends its line and its `}` starts one. Each statement, field or enumerator stands on a line of its own.

| Code | Rule |
| --- | --- |
| `size_t len() const { return self._len; }` | three lines: signature and `{`, `return self._len;`, `}` |
| `impl Hash for bool { inline uint64_t hash(uint64_t seed) const { … } }` | five lines, the doc comment above the function |
| `struct Cap4 { char n[4]; }` | three lines |
| `case _FOLD_512: return fold_512(crc, data, size);` | the label on its line, the statement on the next |
| `(Error){ error::OUT_OF_MEMORY, error::STD }`, `= { 1, 2 }`, `import m { a, b };` | allowed: a brace list, not a block |
| `[[maybe_unused]] size_t align) {}` | allowed: an empty body |

A compound literal's `{` follows its type's `)` with no space, `(Error){}`, and a block's `{` follows a `)` after one space, `) {`. The checker of plan std-code-conventions tells the two apart by that space.[^one-line]

### Four spaces per level, with continuation lines free

The first line of each statement or declaration is indented four spaces for each block it is in. Three kinds of line are not counted that way:

- **Continuation lines,** the second and later lines of one statement or declaration, and the rows of a brace list: they line up with what they continue, such as an opening parenthesis or the first operand, by any number of spaces.
- **`case` and `default` labels** sit at the `switch`'s own indentation, and the statements under them one level in. A `{` after a label opens no further level.
- **Preprocessor lines,** such as `#pragma` and `#ifdef`, start in column 1.

Comments are not counted either.[^continuation]

### A whole-file example that `make test` compiles

The page opens with one module written by its rules, labelled `// tally.cove`. `tests/run.sh`'s `check_doc` compiles every whole-file `cove` block of `docs/*.md` with `-Werror`, so the example cannot drift from the language. It defines no `main`, so `check_doc` runs `cove emit` on it.

---

## The page's content

The page follows `WRITING.md`: one idea per sentence, lists where a section covers several items, paragraphs of at most 150 words. Each section below gives its rules. The implementer writes them as short bullets, with one example each where an example shows the rule faster than words. Code examples follow every rule of the page. The headings are fixed, as other pages may link them.

### Title and introduction (no heading of its own)

`# Code conventions`, then at most 120 words:

- The page says how Cove code is written in this project, and how we recommend writing it.
- The spec says what is valid Cove; this page says what reads well. The compiler enforces a few of these rules, and each such rule links its spec section.
- The standard library follows the page, and so will the libraries shipped with Cove later (`ext`).

### `## A module written by these rules`

One sentence, then the example. It shows each kind of doc comment the page asks for:

- a module doc comment whose example imports what it uses and declares a function around its statements;
- `Class`, an enum, and `Tally`, a struct, with structured doc comments and a comment on each member;
- `Classify`, a trait, with its doc comment and an example impl;
- `char`'s impl of `classify` with no doc comment, since it does what the trait says, and `Str`'s with a doc comment saying only how it differs;
- functions in the sectioned layout, each label line followed directly by its list, a return type list `(Class, size_t)` labelled item by item.

Every block holds its contents on lines of their own, indentation is four spaces, and a blank line separates the imports from the export line. On main (7951a0e6), `build/debug_checked/cove emit tally.cove -Werror` printed nothing. The module example and the trait example, each copied into a file of its own in a project beside `tally.cove`, with a `main` that imported both and called `add`, `add_one`, `most` and `count`, built with `-Werror` and printed the counts expected.

```cove
// tally.cove
/**
 * Counts of a text's bytes by class: letters, digits, spaces and the rest. A `Tally` counts the bytes `add` gives
 * it, `count` reads one class back and `most` finds the largest. A value of your own type is counted by `add_one`
 * once the type implements `Classify`.
 *
 * Example:
 * ```cove
 * import std::libc::stddef { size_t };
 * import std::string { Str };
 * import tally;
 *
 * size_t digits_in(Str text) {
 *     tally::Tally seen = {};
 *
 *     seen.add(text);
 *
 *     return seen.count(tally::DIGIT);
 * }
 * ```
 *
 * See: [std::text::ascii](https://covelang.org/api/std/text/ascii/), which classifies one byte.
 */
import std::libc::stddef { size_t };
import std::string { Str };
import std::text::ascii;

// Importers get size_t, the type of the counts, and Str, the type of the text add counts.
export { size_t, Str };

/**
 * The class of a byte, by ASCII: what a `Tally` counts. A byte from 128 up is `OTHER`, so each byte of a UTF-8
 * character outside ASCII counts once.
 *
 * See: [std::text::ascii](https://covelang.org/api/std/text/ascii/), whose `is_alpha`, `is_digit` and `is_space`
 * draw the lines.
 */
enum Class {
    LETTER,    // `A` to `Z` and `a` to `z`
    DIGIT,     // `0` to `9`
    SPACE,     // a space, tab, line feed, vertical tab, form feed or carriage return
    OTHER,     // every other byte
}

/**
 * A value that falls into one `Class`. A `Tally` calls `classify` to count a value with `add_one`, so a type that
 * implements it can be counted.
 *
 * Example:
 * ```cove
 * import tally;
 *
 * struct Token {
 *     char first;    // the token's first byte
 * }
 *
 * impl tally::Classify for Token {
 *     tally::Class classify() const {
 *         return self.first.classify();
 *     }
 * }
 * ```
 */
trait Classify {
    /**
     * The class this value falls into.
     *
     * Returns:
     * - `Class`: the same class for equal values.
     */
    Class classify() const;
}

impl Classify for char {
    Class classify() const {
        if (ascii::is_alpha(*self)) {
            return LETTER;
        }

        if (ascii::is_digit(*self)) {
            return DIGIT;
        }

        if (ascii::is_space(*self)) {
            return SPACE;
        }

        return OTHER;
    }
}

impl Classify for Str {
    /** A view's class is its first byte's; an empty view is `OTHER`. */
    Class classify() const {
        if (self.len == 0) {
            return OTHER;
        }

        return self.data[0].classify();
    }
}

/**
 * Counts of bytes by class. The zero `Tally`, `{}`, has counted nothing. It owns no memory, so it needs no cleanup,
 * and a copy counts on by itself. `total` is always the sum of `counts`.
 */
struct Tally {
    size_t counts[OTHER + 1];    // the bytes of each class, indexed by `Class`
    size_t total;                // the bytes of every class together
}

impl Tally {
    /**
     * Counts each byte of a text by its class.
     *
     * Parameters:
     * - `text`: the bytes to count; may be empty.
     */
    void add(Str text) {
        for (size_t i = 0; i < text.len; i++) {
            self.counts[text.data[i].classify()]++;
        }

        self.total += text.len;
    }

    /**
     * Counts one value of a type that implements `Classify`, as one byte of its class.
     *
     * Parameters:
     * - `value`: the value to count.
     */
    void add_one<T: Classify>(const T *value) {
        self.counts[value.classify()]++;
        self.total++;
    }

    /**
     * How many bytes of one class were counted.
     *
     * Parameters:
     * - `which`: the class to read.
     *
     * Returns:
     * - `size_t`: the bytes of `which` counted so far.
     */
    size_t count(Class which) const {
        return self.counts[which];
    }

    /**
     * The class counted most often: the first in `Class`'s order on a tie, and `LETTER` when nothing was counted.
     *
     * Returns:
     * - `Class`: the class with the most bytes.
     * - `size_t`: the bytes of that class.
     */
    (Class, size_t) most() const {
        Class best = LETTER;

        for (Class c = DIGIT; c <= OTHER; c++) {
            if (self.counts[c] > self.counts[best]) {
                best = c;
            }
        }

        return best, self.counts[best];
    }
}
```

After the example, one sentence names the rules it shows, each linked to its section below.

#### What hover shows for the example

Not part of the page: what VS Code's hover shows for three of the example's names once plan module-and-trait-docs is in, the declaration line in a code block, then the doc text, then the generated list. Code spans are shown here in backticks; hover renders them as code.

Hover on `Tally`:

```text
┌──────────────────────────────────────────────────────────────────────────────────────────────────────────┐
│ struct Tally                                                                                             │
└──────────────────────────────────────────────────────────────────────────────────────────────────────────┘
Counts of bytes by class. The zero `Tally`, `{}`, has counted nothing. It owns no memory, so it needs no cleanup,
and a copy counts on by itself. `total` is always the sum of `counts`.

Fields:
- `size_t counts[OTHER + 1]`: the bytes of each class, indexed by `Class`
- `size_t total`: the bytes of every class together
```

Hover on `Class`, or on `tally::DIGIT`'s enum:

```text
┌──────────────────────────────────────────────────────────────────────────────────────────────────────────┐
│ enum Class                                                                                               │
└──────────────────────────────────────────────────────────────────────────────────────────────────────────┘
The class of a byte, by ASCII: what a `Tally` counts. A byte from 128 up is `OTHER`, so each byte of a UTF-8
character outside ASCII counts once.

See: std::text::ascii, whose `is_alpha`, `is_digit` and `is_space` draw the lines.

Values:
- `LETTER` = 0: `A` to `Z` and `a` to `z`
- `DIGIT` = 1: `0` to `9`
- `SPACE` = 2: a space, tab, line feed, vertical tab, form feed or carriage return
- `OTHER` = 3: every other byte
```

Hover on `classify` in `impl Classify for char`, or on `c.classify()` with `c` a `char`, whose function has no doc comment:

```text
┌──────────────────────────────────────────────────────────────────────────────────────────────────────────┐
│ Class classify() const                                                                                   │
└──────────────────────────────────────────────────────────────────────────────────────────────────────────┘
From `Classify::classify`:

The class this value falls into.

Returns:
- `Class`: the same class for equal values.
```

On `Str`'s `classify`, hover shows its own line, "A view's class is its first byte's; an empty view is `OTHER`.", then the same "From `Classify::classify`:" and the trait function's text. The member list comes after the type's whole doc text, its `See:` included, since it is generated where the text ends.

### `## Names`

- Types (struct, union, enum, typedef, trait) are CamelCase: `Str`, `File`, `Map`.
- Functions, methods, variables, parameters, fields and modules are snake_case: `open_file`, `write_line`, `std::libc::io`.
- Enumerators, `constexpr` objects and tables of numbers are UPPERCASE: `READ`, `NOT_FOUND`, `BUFFER_SIZE`, `DIGIT_PAIRS`. A `const` object that stands for a thing, such as the allocator `mem::heap`, is named like a variable.[^constants]
- Type parameters are one capital letter: `T` for an element, `K` and `V` for a key and its value, `C` for a capacity type.
- A C name keeps C's spelling: `FILE`, `size_t`. A wrapper is named for what it does, not for the C call it makes: `open_file`, not `fopen`.
- No `_t` suffix and no short alias such as `i32`: use the names of [std::types](std/types.md).
- A name with `__` is an error ([spec 3.6](spec/3-impl-blocks-and-traits.md#36-symbol-names)).
- A leading `_` marks a field that callers should not touch, or a name a library does not mean programs to use ([std's internal names](std/README.md#rules-for-every-module)).
- An action is a verb (`push`, `write_line`). An accessor is a noun (`len`, `capacity`). A yes-or-no question reads as one (`is_null`, `contains`, `failed`).
- A conversion is named by its cost. `as_` gives a view of what the value holds, in constant time (`as_str`, `as_slice`). `to_` does work that grows with the input (`to_str` on a C string scans it).
- A read-only accessor has the plain name, and its writable twin adds `_mut` (`at`, `at_mut`), as [std's rules](std/README.md#rules-for-every-module) say.
- A function that builds a value is a static function named `make`, or `from` when it converts another value.
- A test's name is the sentence it checks: `reserve_is_exact_and_fails_without_change`.

### `## Files and modules`

- One file is one module (spec 2). A file name is snake_case. A target file is `<name>.<arch>.cove` ([spec 2.7](spec/2-modules.md#27-target-files)).
- The parts of a file, in order:
    1. The license header, in a library that has one.
    2. The module doc comment, as [Doc comments](#doc-comments) describes it.
    3. Notes for maintainers, as `//` comments. Ported code gives its source, the commit and the license notice here.
    4. The imports; a blank line; then the export lines ([spec 2.1](spec/2-modules.md#21-placement-rule)). An export line has a comment saying why importers need what it passes on.
    5. Constants, then types, impls and functions.
- A helper comes before the first function or impl that calls it, so a reader meets each name before its use, as in C. Functions that call each other keep any order.[^order]
- An impl follows its type, after the helpers it calls.
- Import the names you use unqualified with a list (`import std::libc::stddef { size_t };`), and import a module whole to qualify its names (`io::printf`). A rename with `as` has a comment saying why.
- `static` keeps a function or variable inside its module ([spec 2.2](spec/2-modules.md#22-visibility)).

### `## Formatting`

- Indent by four spaces per level, never tabs. The first line of each statement or declaration has four spaces for each block it is in.
- A continuation line, the second or a later line of one statement or declaration, lines up with what it continues: an opening parenthesis, the first operand, or four spaces more. So do the rows of a brace list.
- `case` and `default` labels sit at their `switch`'s indentation, the statements under them one level in. A label stands on its own line.
- Preprocessor lines, such as `#pragma clang loop unroll(full)`, start in column 1.
- Lines end in LF; Cove rejects a carriage return. A line has at most 120 characters.
- A block's `{` ends its line, after one space: `) {`, `else {`. Its `}` starts a line, and `else` follows it: `} else {`.
- Every block holds its statements, fields or enumerators on lines of their own, even a single one: a one-line function body is written over three lines. Only an empty body, `{}`, stays on one line.
- A brace list is not a block: `(Error){ error::OUT_OF_MEMORY, error::STD }` and `= { 1, 2 }` stay on one line when they fit. A compound literal's `{` follows its type's `)` with no space.
- Every body of `if`, `else`, `for`, `while` and `do` has braces, even one statement.
- One statement per line.
- The `*` of a pointer goes with the name: `char *p`, `const T *at(size_t i) const`.
- Blank lines, from the global conventions, with a short before-and-after example:
    - between the logical groups of a body;
    - before and after a statement that spans several lines, such as an `if` with its block or an initializer broken over lines, except before the first statement of a scope and after the last;
    - before every `return`, unless it is the only statement of its scope;
    - after a call that changes state and ends a logical step.
- Inside a `case`, its statements up to `break` count as a scope's statements: a statement over several lines before `break;` gets a blank line before `break;`.

### `## Comments and numbers`

- A comment says why; the code says what. Notes for maintainers are `//` comments in the body.
- A comment at the end of a line starts four spaces after the code. The end-of-line comments of consecutive lines line up.
- A comment that heads a group of declarations is a `//` comment followed by a blank line, so that it is not the first declaration's doc comment.
- Every number other than 0, 1 and 2 has a name, or a comment that says what it is and why it has that value. The comment may be on its line, or head its block or function and cover every number in it. Four cases need neither, as the code around them says what they are:
    - an index into an array of fixed length: `lanes[3]`;
    - the width in bytes or bits of a type the expression reads or shifts, or a multiple of the width a loop steps by: `_read64(p + len - 8)`, `p + 32` in a loop of 16-byte loads;
    - an argument of an attribute that numbers parameters: `gnu::format(printf, 2, 3)`;
    - a constant of a function ported from a source its doc comment names, with the source's value.[^numbers]
- A public constant is an enumerator, as `enum : size_t { BUFFER_SIZE = 32, }` written over lines, since an enumerator gives other modules a constant and a `constexpr` object stays in its module ([spec 2.2](spec/2-modules.md#22-visibility)). An internal one is a `static constexpr` object.
- Code ported from another project names its source: the project, commit and license notice at the top of the file, and "Ported from fast_float's `parse_eight_digits_unrolled`" in the doc comment of each function, as a `See:` note.

### `## Doc comments`

- A library documents every declaration: types, functions, methods, fields, enumerators and constants, statics and `_` names included. A program documents every function, method and type, and each field or enumerator whose name and type do not say what it holds. A `[[test]]` function needs none: its name is the sentence.
- Form: a `/** … */` block directly above the declaration. A field, an enumerator or a one-line declaration in a group, such as a typedef, takes a `//` comment at the end of its line instead. The editor shows the comment on hover and in completion ([editors](editors/checking-and-navigation.md#navigation-hover-and-colours)).
- Notes on how a declaration is built go in `//` comments inside its body, or above its doc comment when it has no body.
- **A function's doc comment** has the four parts of the decision above, shown with the `append` example and its table of cases: the description; `Parameters:`, one item per parameter; `Returns:`, one item per returned value, labelled by its type; then notes, `Deprecated:` first and `See:` for references. Leave out an empty section. A blank comment line separates the parts, and a label line is followed directly by its list. The page gives the reason in one sentence: hover shows the comment, and fixed sections let the reader find a parameter or a result at a glance.
- The description says what the declaration is or does, for its caller. The contract goes where its reader looks for it: a precondition on one parameter in that parameter's item; what a failure returns, and what holds after it, in the `Returns:` item; ownership and how long a pointer stays valid in the item of the parameter or value concerned, or in the description when it concerns `self`.
- **A module's doc comment** opens the file: a description of at most 60 words naming the main types, `Example:` with a fenced `cove` block of at most 12 lines, and `See:` links to the guide and API pages by their site addresses. The guide keeps the long form.
- **A struct's, union's or enum's doc comment** describes the type: what a value represents, its zero value, ownership and lifetime, the rules between its fields; then optional `Example:` and `See:`. It never lists the members: each has its own comment, and hover and the API pages list them, with each enumerator's value. Show the `Tally` hover as a `text` block.
- **An `Example:` block** is a whole file: its imports, then declarations, its statements inside a function it declares, and no `main`. In a library, `make test` compiles every one.
- **A trait's doc comment** says what implementing it promises and who calls its functions, then shows an `Example:` impl, as the example module's `Classify` does.
- **A function of a trait impl** has no doc comment unless it deviates from or adds to the trait function's documentation, and then says only that. Hover, completion and the API pages show the trait function's doc with it, or in its place.
- Any other declaration's doc comment, a field's, an enumerator's, a constant's, is prose: what it is, then its contract.
- Doc comments are Markdown. Put code in backticks: names, types, expressions and literals, always when the code holds `<`, `>` or `*`, which Markdown would otherwise read as markup.
- A public declaration's doc comment names no internal name, `static` or starting with `_`: describe the step in words ("grows through an out-of-line path"). The reader of a public page cannot look the name up.
- Cite the spec by section number: "spec 7.5".
- Write the prose by `WRITING.md`'s six rules (GitHub link).

### `## Types and declarations`

- One declarator per declaration ([spec 7.3](spec/7-3-one-declarator-per-declaration.md)).
- Write a local's type where it tells the reader something. Use `auto` for a type that the initializer already shows, or one too long to help, such as a walk: `auto it = m.iter();`. `auto` takes the initializer's type, with no conversion.
- `nullptr` for a null pointer; `bool` with `true` and `false`.
- Integer types from [std::types](std/types.md): `int32_t`, `uint64_t`, and `size_t` for sizes and indexes.
- A method that only reads its receiver is `const` ([spec 3.1](spec/3-impl-blocks-and-traits.md#31-methods-and-static-functions)). A pointer parameter that a function only reads is `const T *`.
- Design a struct so that its zero value, `{}`, is valid and empty, as `List`, `String` and `Map` are. Otherwise give it a static `make`.
- Build a value whole, with a designated initializer such as `(Self){ ._slots = slots }`, rather than by assignments one field at a time.
- A field that callers should not touch starts with `_`.

### `## Functions`

- Split a function that grows long or branches deeply into named sub-functions, as the global conventions say:
    - when its body passes about 30 lines of code, or has several phases that each have a name;
    - when the branches of a `switch` or an `if` ladder run past a few lines each;
    - when it mixes orchestration with low-level detail.
- A sub-function's name reads like a note in the margin: `collect_visible_rows`, not `do_step1`. Do not split a short function with one phase.
- A sub-function used by one caller is `static`. In hot code, mark it `inline`, or force it with `[[inline]]` at the call ([spec 7.5](spec/7-5-inlining.md)).
- A function ported from another project keeps its source's boundaries, so a reader can compare the two, and its doc comment names the source function.[^ports]
- Return several results as a return type list, `(T, Error)`, not through out-parameters ([spec 6.2](spec/6-return-values.md#62-multiple-return-values)).
- Release what a function holds on every exit with `defer` ([spec 7.12](spec/7-12-deferred-statements.md)).
- A function whose first parameter is the type it works on is a method of that type's impl.
- Check what a caller can get wrong; do not check what cannot happen. An `assert` states a precondition that debug builds check.

### `## Errors and warnings`

- A function that can fail returns its values, then an `Error`, and the caller tests `e.failed()` ([the convention](std/error.md#the-convention)).
- Results must be used ([spec 6.1](spec/6-return-values.md#61-must-use-results)). Mark a function `[[discardable]]` only when ignoring its result is normal, as for a write to a sink that keeps its first failure.
- A `(void)` cast that drops a result has a comment saying why the result does not matter there.
- A library that defines its own errors picks its own domain ([domains](std/error.md#domains)).
- Code compiles without warnings under `-Werror`. Fix the cause of a warning; never silence it to pass. A `#pragma clang diagnostic ignored` has a comment saying why the warning is wrong in that place.

### `## Tests and benchmarks`

- Tests live in `*_test.cove` files beside the code they test, as `[[test]]` functions ([spec 7.8](spec/7-8-tests.md), [testing](build/testing.md#testing)).
- A test checks one behaviour, and its name says which. Test the failure paths too: `mem::failing`, the allocator with no memory, makes every growth fail.
- Benchmarks are `[[bench]]` functions ([benchmarks](build/testing.md#benchmarks)).
- A module with a faster implementation of a portable one, such as a SIMD kernel, tests the two against each other.

### `## Libraries shipped with Cove`

First sentence: this section is for contributors to `std` and to the `ext` libraries planned in [ROADMAP.md](https://github.com/jimka/covelang/blob/main/ROADMAP.md#principles).

- Every std module follows [the rules for every module](std/README.md#rules-for-every-module), and so does every `ext` module: zero cost, errors, walks, accessors, paths, internal names and SIMD.
- The roadmap's principles apply to both, linked rather than restated: performance first, build or bind, a readable facade over every binding with the raw C names in a submodule (as `std::text::simdutf::raw`), C libraries only, allocation from the caller, one error convention.
- A new module starts from the fastest known strategy and is measured against the common C, C++, Rust and Zig implementations ([How std compares](performance.md)).
- Layout: a module per file under `lib/<root>/`, `std` or `ext`. Code for one architecture is a small leaf module with target files and a `portable` submodule.
- Every source file starts with the license header that `LICENSE` goes with.
- Every declaration has a doc comment, as [Doc comments](#doc-comments) says, except a function of a trait impl that adds nothing to its trait's. Every module has a module doc comment, every trait a doc comment with an `Example:`, and every struct, union and enum a structured doc comment. Every function's doc comment has the sectioned layout, public or internal, method, static function or trait function alike. `make test` checks all of these for `lib/`, and compiles every `Example:` block.
- When the compiler or a C library stands in the way, fix it there or record the limit as a known gap. Do not work around it inside the library.

### `## Documents`

- Write the prose of pages and doc comments by `WRITING.md`'s six rules (GitHub link).
- Every code fence names its language. Examples follow this page, the doc-comment layout and the block rule included. A whole-file example starts with a `// <path>.cove` line and compiles without warnings; in Cove's own documents, `make test` compiles it.
- A module's page leads with a working example, then its names.
- A page about a public API names no internal name, as for [doc comments](#doc-comments).
- A new page gets a line in its index page and an entry in the site's navigation.

---

## The plans that follow

These plans apply the page to `lib/std` and the documents. Each depends on `std-api-reference` and on this plan. The four doc-format plans write each file's module doc comment, type, trait and function doc comments in one pass, so each file's comments are reviewed once.

| Plan | What it does |
| --- | --- |
| [std-code-conventions](std-code-conventions.md) | `tools/style_check.py` with nine formatting rules, the block, indentation and import-export rules among them; std's formatting, one-line blocks, long functions, order and numbers; the documents' examples' formatting |
| [module-and-trait-docs](module-and-trait-docs.md) | the tools for module doc comments, for the trait doc of an undocumented impl function and for a type's generated member list: the index, with each enumerator's enum and value, hover, completion, `cove query show`, the API generator with its blank line before a list or a fence, and the coverage check |
| [std-doc-format-text](std-doc-format-text.md) | the layout check in `tools/docs/gen_api.py`, for functions, impl functions, modules, traits and types, with return labels compared with the signature's text; `api/examples`, which compiles every `Example:` of `lib/` in `make test`; the doc dump; the module, type and function doc comments of `std::string`, `std::text` and `std::fmt` |
| [std-doc-format-containers](std-doc-format-containers.md) | the module, type and function doc comments of `std::list`, `std::deque`, `std::heap`, `std::slice`, `std::pool` and `std::sort` |
| [std-doc-format-tables](std-doc-format-tables.md) | the module, trait, type and function doc comments of `std::map`, `std::set`, `std::ordered`, `std::hash` and `std::bitset` |
| [std-doc-format-system](std-doc-format-system.md) | the rest of std, with the traits of `std::ops` and `std::test`, `std::libc` and `std::types`; the layout check made part of `make test`; the doc comments of the documents' examples |

---

## Ordered Implementation Steps

1. **Write `docs/conventions.md`** with the headings and rules of [The page's content](#the-pages-content), in that order. The "Doc comments" section shows the `append` example and the table of cases of [A function's doc comment has four parts](#a-functions-doc-comment-has-four-parts-in-a-fixed-order), with the table shortened to its rules. The "Formatting" section shows the table of [Every block holds its contents on lines of its own](#every-block-holds-its-contents-on-lines-of-its-own). Check:
    - `wc -w docs/conventions.md` prints at most 5,000.
    - `python3 tools/docs/prose_check.py docs/conventions.md` lists no paragraph over 150 words.
    - `grep -c '^## ' docs/conventions.md` prints 12.
2. **Compile the example.** Copy the `tally.cove` block into an empty directory and run `build/debug_checked/cove emit tally.cove -Werror`, as `check_doc` does ([tests/run.sh:421](tests/run.sh#L421)), with the repository's build (`make` first). Then make a project (`cove init`) with `tally.cove`, the module example and the trait example in files of their own, and a `main` that imports both and calls `add`, `add_one`, `most` and `count`; `cove run -Werror` prints the counts. Both printed what was expected when this plan was written; if the merged main has changed, fix the example until they do, keeping every rule of the page. The two inner examples are not whole-file blocks of the document, so `make test` compiles only `tally.cove` itself. Check: both commands exit 0.
3. **Navigation and README.**
    - In `mkdocs.yml`, after line 62 (`- From C to Cove: from-c.md`), add `  - Code conventions: conventions.md`.
    - In `README.md`, after line 94, add the row `| Write Cove code the way std is written | [Code conventions](docs/conventions.md) |`.
    - Check: `grep -n 'conventions.md' mkdocs.yml README.md` prints two lines.
4. **ssot.** Create `.agents/ssot/code-conventions.md` in the shape of [.agents/ssot/docs-writing.md](.agents/ssot/docs-writing.md): a one-line summary, then:
    - `## Decisions`: the user decisions of 2026-12-12 listed in [Decisions Made by the User](#decisions-made-by-the-user), each with its reason where the user gave one. The sectioned layout's entry quotes the user's reason: the docs are shown in editors, and fixed sections let a developer parse the important information quickly, which matters most for std and ext.
    - `## Plan choices`: the choices of this plan, open to change:
        - the page's place, and its links to `WRITING.md` and `ROADMAP.md` by GitHub address;
        - the page as home of the naming and doc-comment rules;
        - the layout's spelling: the labels `Parameters:` and `Returns:`, items `` - `name`: `` and return items labelled by their type;
        - the API reference generator inserting the blank line Python-Markdown needs before a list or a fence, so the source keeps the user's spelling;
        - empty sections left out, and a one-line comment when only the description is left;
        - `self` never listed; `...args` and `...` listed; trait functions in the layout; function-pointer typedefs and fields in the layout but unchecked;
        - a trait impl function's own doc comment shown before the trait function's, after a line naming it, in hover, completion, `cove query show` and the API pages; its sections optional, holding only what it has to say;
        - the module doc comment's parts and limits (60 words, 12 lines of example, `See:` by site address), its place before the imports, and a module doc comment in each target file;
        - a trait's doc comment with `Example:`, and its impls listed by the API page, not by hand;
        - notes after the sections, with `Deprecated:` first and `See:` for references;
        - an item as one paragraph, with no nested list;
        - empty bodies `{}` allowed; brace lists not blocks; a compound literal's `{` directly after its `)`;
        - continuation lines free, `case` labels at the `switch`'s indentation and on their own line, preprocessor lines in column 1;
        - functions that call each other keep any order;
        - a type's member list generated where the text is shown, internal members left out, a field by its declaration as written, an enumerator by the value spec 7.13 gives it, or "value unknown" with the reason;
        - an example as a whole file with no wrapping rule, and all of `lib/`'s examples built as one project.
    - `## Open questions`: none.

    Add the index line `- [Code conventions](code-conventions.md): docs/conventions.md, how Cove code is written; names, layout, four-space indentation, every block on lines of its own, numbers, doc comments with a sectioned layout for functions (description, Parameters, Returns, notes), module doc comments, trait doc comments with an example, structured type doc comments with generated member lists, every example compiled, trait impl functions documented only where they differ, functions, errors, tests, libraries; std brought into line by plans std-code-conventions, module-and-trait-docs and std-doc-format-*.` to `.agents/ssot/README.md`, after the "Std doc comments" line ([.agents/ssot/README.md:91](.agents/ssot/README.md#L91)). Check: `grep -c 'code-conventions.md' .agents/ssot/README.md` prints 1, and `wc -l .agents/ssot/code-conventions.md` prints at most 60.
5. **CLAUDE.md.**
    - Line 7: after the sentence on `WRITING.md`, add "Write Cove code, in `lib/`, tests and examples alike, by [docs/conventions.md](docs/conventions.md), the code conventions, whose function doc comments have a fixed sectioned layout."
    - Line 8: in the list of what a feature change updates, add "`docs/conventions.md` where the feature changes how Cove code is best written" after the README's feature list.
    - Check: `grep -c 'docs/conventions.md' CLAUDE.md` prints 2.
6. **Build and test.** Run `make docs`, which must pass with `--strict`, then `make test` through the memory-guarded wrapper the user's workflow uses. Check: no `FAIL` line, and `check_doc` compiled the page's example (the `docs/conventions.md` block appears in no `FAIL` line).

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Create | `docs/conventions.md` |
| Create | `.agents/ssot/code-conventions.md` |
| Modify | `mkdocs.yml` |
| Modify | `README.md` |
| Modify | `CLAUDE.md` |
| Modify | `.agents/ssot/README.md` |

---

## Verification

- `make docs` builds with `--strict`: every link and anchor of the page resolves, and the page is in the navigation. The page's doc-comment examples sit in code blocks, where the hook of [tools/mkdocs/hooks.py:133](tools/mkdocs/hooks.py#L133), which warns about a list run into a paragraph, does not look.
- `make test` compiles the page's whole-file example with `-Werror` and checks that every fence names its language.
- `python3 tools/docs/prose_check.py docs/conventions.md` lists no paragraph over 150 words; at most 5 sentences over 40 words, each named in `## Implementation Notes`.
- By reading: every rule of [The page's content](#the-pages-content) is on the page, and the page says nothing the spec or docs/std/README.md contradicts. In particular the "Names" and "Doc comments" sections agree with [docs/std/README.md:60](docs/std/README.md#L60) and [docs/std/README.md:114](docs/std/README.md#L114) where they overlap. The page adds the sectioned layout, which that page does not mention.
- By reading: the example's doc comments follow the layout, and its blocks the block rule.

---

## Documentation Impact

- New page `docs/conventions.md`, linked from the site's navigation, the README's documentation table and CLAUDE.md.
- No page of the spec, rationale, tour or `docs/std/` changes in this plan. Plan std-code-conventions points docs/std/README.md's "Names" and "Doc comments" bullets at the new page and formats the documents' examples; plan std-doc-format-system lays out the documents' function doc comments.

---

## Potential Challenges

- **The example must compile with `-Werror` in a project-less directory.** C names reach a Cove file only through its imports, so `UINT32_MAX` must be in the import list. `import std::error;` and `import std::error { Error };` cannot both stand ("module 'std::error' is imported more than once"), so the example qualifies `error::Error`.
- **Merging after `feature/std-api-reference`.** That branch also edits `mkdocs.yml`, `README.md`, `CLAUDE.md` and `.agents/ssot/README.md`. Each edit here is one added line or clause, so a conflict is resolved by keeping both.
- **Anchors.** The page links seven anchors of other pages. `make docs --strict` fails on a wrong one, so step 6 finds it.
- **std does not follow the page yet.** Until the six plans that follow have merged, `lib/std` has one-line bodies and prose doc comments. The page says what code should look like, and std catches up; the page needs no note about that.

---

## Critical Files

- [WRITING.md](WRITING.md): the style of every sentence of the page.
- [docs/std/README.md:55](docs/std/README.md#L55): the rules the page links, and the precedent for its placement.
- `~/.claude/CODE_CONVENTIONS.md`: the global rules the page adapts.
- `~/typescript/typescript-ui/CODE_CONVENTIONS.md`, `~/typescript/typescript-ui/.claude/skills/_shared/docs-conventions.md`, `~/typescript/sqladmin/frontend/COMPONENT_CONVENTIONS.md`, `~/typescript/sqladmin/LIBRARY_NOTES.md`, `~/typescript/loom/CLAUDE.md`: the TypeScript conventions the page adapts ([Addendum: Sources](#addendum-sources)).
- `.agents/ssot/type-names.md`, `std-internal-names.md`, `std-doc-comments.md`, `errors.md`, `element-access.md`, `iteration.md`, `memory.md`, `strings.md`: the decisions the page restates.
- [tests/run.sh:390](tests/run.sh#L390) (`check_doc`): how the example is compiled.
- [editors/vscode/index.js:656](editors/vscode/index.js#L656) (`docOf`) and `plans/std-api-reference.md`, section "Doc comments are Markdown": how a doc comment reaches hover, completion and the API pages.

---

## Non-Goals

- **Changing `lib/std`, `docs/std/` or any other page.** That is the work of [The plans that follow](#the-plans-that-follow), after `feature/std-api-reference`.
- **A rule for the order of imports.** std has no consistent order, and none was asked for; the page asks only for lists and a comment on `as`.
- **Conventions for C++ in `src/` and Python in `tools/`.** The global conventions cover them; this page is about Cove code.
- **Rules about TypeScript or React,** such as the options bag, `declare` fields, `callable()` exports and arrow-function handlers, and the agents' workflow rules of the TypeScript projects' `CLAUDE.md` files ([Addendum: Sources](#addendum-sources)).

---

## Addendum: Sources

What each source gave the page, and what was left out.

| Source | Taken, in Cove's form | Left out |
| --- | --- | --- |
| Global `CODE_CONVENTIONS.md` | blank lines, one statement per line, braces, `_` for private fields, doc comments on every function and type with the description, each parameter and the return value, explicit types (Cove's language already requires them on functions and fields), numbers, decomposition | the tag syntax (`@param`), replaced by Markdown sections; Python's and TypeScript's syntax notes |
| typescript-ui `CODE_CONVENTIONS.md` | build a value whole at construction, not by setters; public docs name no internal symbol; a zero-warning bar, and never silencing a warning | `declare` fields, TypeDoc link forms |
| typescript-ui docs conventions and document skill | a new page gets an index line and a navigation entry; a page leads with usage; public docs link only public names | barrels, `llms.txt`, TypeDoc |
| sqladmin `COMPONENT_CONVENTIONS.md` | nothing beyond the above: its rules are about classes, `super()` and React-era factories | all |
| sqladmin `LIBRARY_NOTES.md`, loom `CLAUDE.md` | a library does not work around a gap in what it builds on; it fixes it there or records it | the notes format, the library-first UI rule |
| typescript-ui `CLAUDE.md` | nothing: its rules are about how an agent works, not how code reads | all |

---

## Addendum: Module and trait documentation today

What the decided rules need, found on main (7951a0e6). Plan [module-and-trait-docs](module-and-trait-docs.md) builds it.

- A `lib/std` file's header comment, after the license header, is a `//` run of about four lines (245 lines over 66 files). It names the module's main types, links its guide page ("see the standard library reference, docs/std/list.md"; std-api-reference changes "reference" to "guide" in 45 files), and mixes in notes for maintainers, such as "the first two grow through _grow()".
- The compiler treats no comment as a module's doc comment. `doc_comment` ([src/support/source.cpp:60](src/support/source.cpp#L60)) finds the comment ending a declaration's signature line, else the comment directly above its first line, and only for declarations. `cove check --index` reports a module as `module <file> <name>` and `importable <file> <name> <test>` lines, with no `doc` line.
- Hover skips a module name: `hoverAt` shows a doc comment only when `record.kind !== 'namespace'` ([editors/vscode/index.js:363](editors/vscode/index.js#L363)). Completion after `import` builds each module item with an empty `file` ([editors/vscode/completion.js:202](editors/vscode/completion.js#L202)), so `resolve` finds no doc.
- `docOf` trims every line, so a fenced example in a doc comment loses its indentation in hover.
- std-api-reference's module pages open with the title, the guide link, the export lines and the target files; it lists "a module's own description on its page" as a non-goal.
- A trait's doc comment is prose of one to three lines, as `Hash`'s at [lib/std/hash.cove:20](lib/std/hash.cove#L20). The API page lists a trait's impls under "Impls:" by itself.
- A trait impl's function without a doc comment shows nothing in hover, completion or `cove query show`: each looks up the declaration's own `doc` line only. Each already reads the index's `implements` lines, which pair an impl function with its trait function ([editors/vscode/index.js:525](editors/vscode/index.js#L525), [src/sema/query.cpp:176](src/sema/query.cpp#L176)). `test_vscode.sh`'s coverage check ([tests/project/test_vscode.sh:1489](tests/project/test_vscode.sh#L1489)) requires a doc line for every method.
- std has 58 modules in 66 files, 8 traits (`Eq`, `Ord`, `Add`, `Sub`, `Mul`, `Div` in `std::ops`, `Hash`, `Show`) and 42 functions of trait impls, all with doc comments today: 25 only say what the trait says, for one more built-in type, and 17 add something.

---

## Addendum: Structured type comments

**Status: decided by the user on 2026-12-12, as recommended and costed here.** Plan module-and-trait-docs builds the tools, plan std-doc-format-text the check, and the four doc-format plans write std's 62 type comments, each file once. One detail changed when the plan was written: the values come from the compiler's own evaluation (spec 7.13), which reads C names' values from libclang, rather than from a new libclang question. The user asked: "I wonder if we should add structured struct comments as well. Would be helpful for developers, I think. How about enums?"

### Recommendation, as decided

- **Struct, union and enum doc comments are structured too, but never list their members by hand.** Each field and enumerator keeps its own doc comment, as std already requires, so a member list cannot drift from the declaration.
- **The type's comment** has a description: what a value represents, its zero-initialized state, ownership and lifetime, and its rules (what holds between fields). Then optional `Example:` and `See:`, in the same layout as a function's.
- **Hover on the type, and its API page, generate the member list** from the members' own doc comments: "Fields:" with each field's name, type and doc comment's first sentence; "Values:" with each enumerator's name, value and doc comment's first sentence.
- **The layout check** covers the type comments: a description first, sections only from `Example:` and `See:`, and no hand-written "Fields:" or "Values:" section.

### What it needs

| Place | Change |
| --- | --- |
| The index | Fields already carry their struct as container and their type (`decl` records of kind `property`), and their `doc` lines. Enumerators (`top` records of kind `enumMember`) carry neither their enum nor their value: a new `value` line, `value <file> <line> <col> <enum file> <enum line> <enum col> <decimal|-> <reason>`, gives each enumerator its enum's place and the value spec 7.13 gives it, while the `top` record's container stays empty, since readers take a container to mean an impl function. The compiler already computes the value before it asks libclang an enum's type, C names' values coming from libclang through the header cache. Where the compiler does not evaluate a value, the line says why, and hover writes "value unknown" with the reason rather than a guess. |
| Hover | after a struct's, union's or enum's doc text, the generated list, from the fields whose container is the type and the enumerators whose `value` line names it |
| Completion | the same text, through `resolve` |
| The API page | the same list under the type's entry; each member keeps its own entry and anchor, which the list links |
| The check | the type comments' layout |

### Cost

- Tooling: about 30 lines in `src/` (the enumerator's enum and value), 25 in `editors/vscode/`, 20 in `gen_api.py`, 10 in the check, and 40 lines of tests.
- std: 62 type comments (54 structs, 8 named enums) to read; most are already a description, and a few list members in prose, which the generated list replaces. About 150 changed comment lines.
- As planned: the tools in module-and-trait-docs (20 lines in `src/`, since the compiler already computes the values; 30 in `editors/vscode/`; 25 in `gen_api.py`; 50 of tests), the check in std-doc-format-text (10 lines), and the comments in the four doc-format plans (170 changed lines).

---

## Notes

[^split]: The work is seven plans because `feature/std-api-reference`, being implemented now, rewrites many doc comments in `lib/std`, the pages of `docs/std/` and `WRITING.md`'s scope. The page itself depends on none of that: every rule it states holds on main. So the page can merge first, and the plans that edit `lib/std` and `docs/std/` wait for that branch and re-read what it changed. The doc-comment work is split by module group because it touches about 680 function doc comments, 66 module doc comments and 8 traits, and adds about 6,000 comment lines, too much for one review. The tools for module docs and for trait impl functions come first, in a plan of their own, because they touch the compiler, the extension and the generator, a different review from comment text; the group plans then write every comment of a file in one pass.

[^placement]: The brief proposed this placement. A root file named `CODE_CONVENTIONS.md`, as the TypeScript projects have, was considered: it is what the global conventions look for, but it would be a second document for agents only, while the user wants a document a Cove programmer follows. CLAUDE.md's pointer gives agents the page. The page covers Cove code only, so it does not take the role of a `CODE_CONVENTIONS.md` for the C++ and Python of the repository.

[^two-homes]: Moving the two bullets in this plan would edit `docs/std/README.md`, which `feature/std-api-reference` also edits, and would make this plan wait for that branch. The overlap lasts only until plan std-code-conventions merges.

[^doc-layout]: A doc comment reaches the reader three ways, and all three keep blank lines and `- ` items. `cove check --index` writes the comment's range as a `doc` line ([src/sema/index.cpp:858](src/sema/index.cpp#L858)). The extension's `docOf` ([editors/vscode/index.js:656](editors/vscode/index.js#L656)) takes each line, trims it, removes the comment markers (`MARKERS`, line 33) and trims again, then joins the lines with newlines, so a blank comment line stays an empty line. Hover appends that text to a `vscode.MarkdownString` ([editors/vscode/index.js:378](editors/vscode/index.js#L378)), and completion's `resolve` makes it one ([editors/vscode/completion.js:665](editors/vscode/completion.js#L665)). VS Code renders a `MarkdownString` with markdown-it, which follows CommonMark: a bullet list may start directly after a paragraph line, so `Parameters:` followed by its items renders as a label and a list with no change to the extension. std-api-reference's generator writes the same text into the website's pages, which Python-Markdown renders; it starts a list only after a blank line, so the label and its items would print as one run-on paragraph, and the site's hook ([tools/mkdocs/hooks.py:133](tools/mkdocs/hooks.py#L133)) would fail `make docs --strict`. Plan module-and-trait-docs therefore makes the generator insert a blank line before a list's first item, and before a fence, when it writes a doc text into a page. A bold label `**Parameters**` was considered and not taken: it reads worse in the source, where most readers meet the comment. Tags such as `@param` were the global conventions' form and are not taken either: hover would show them as plain text.

[^item-shape]: `docOf` trims every line, so indentation never reaches the reader: a nested list or a second paragraph inside an item would flatten into the item's text, or start a new paragraph after the list. A continuation line without a blank line before it is a lazy continuation in both markdown-it and Python-Markdown, so it stays in its item. The two-space indent is for the source's reader only.

[^empty-sections]: The coordinator leaned this way, and the alternative fails the user's reason: a `Returns:` section reading "nothing" costs the reader a look for no information. 25 public std functions have neither parameters nor a result; they keep one-line comments.

[^one-line]: Measured on main (7951a0e6): 217 lines of `lib/std` hold a block's contents beside its braces: 178 one-line function bodies, 32 one-line trait impls, and 7 one-line types (`Cap4` to `Cap32`, `Utf8`, `Origin` and the enum of `REPLACEMENT`). Seven more put a statement after a `case` label. The user's own count, 209, is the function bodies and the impls. In the documents' examples, 153 lines in 70 blocks hold one-line blocks. An empty body is left as `{}` because splitting it says nothing; std has one, in `mem.cove`. Telling a brace list from a block by text alone needs one clue, and the space before a block's `{` is the one std already writes consistently: no `(T) {` compound literal exists in `lib/std`.

[^continuation]: std lines up its continuation lines with an opening parenthesis or an operand: 52 lines of `lib/std` are not a multiple of four spaces, all of them continuation lines of argument lists, conditions and tables. A rule of "four more spaces" for them would move those 52 lines and make argument lists harder to scan, so continuation lines are left free. With that and the two other exceptions, a prototype of the check finds no indentation fault in `lib/std` on main. std already puts `case` labels at their `switch`'s indentation (`fmt.cove:651`), so the rule writes that down.

[^order]: Measured on main: 20 files of `lib/std` call only functions declared above the caller. `sort.cove` and `heap.cove` put the public functions first and the helpers after them, and `io.cove`, `fmt.cove` and `hash.cove` do so in places: 64 calls in all reach a later function outside the caller's own impl. Functions that call each other cannot all come first, so they keep any order.

[^ports]: `fmt.cove`'s `scan_decimal` (47 lines, from fast_float's `parse_number_string_impl`) and `sort.cove`'s `_driftsort` (33 lines, from driftsort) are longer than 30 lines. Splitting them would break the line-by-line comparison with the source, which is how a port is checked and updated.

[^numbers]: The global rule asks for a name or a comment on every number. Applied literally to `lib/std` it flags about 1,000 lines, most of them table entries, array indexes, byte widths next to a 64-bit read, or offsets of unrolled vector loads, which the code already explains. The four cases leave about 300 lines in 89 functions, plan std-code-conventions' worklist. A comment heading a block or function may cover all its numbers, which keeps SIMD kernels and ports readable.

[^constants]: Without this definition the rule "constants are UPPERCASE" would ask to rename `mem::heap` and `mem::failing`, public objects of type `const Allocator`, and five internal tables of functions such as `heap_functions`. These are things passed by address, not values to compare or compute with, and C names such objects like variables (`stdout`). std's tables of numbers are already UPPERCASE (`DIGIT_PAIRS`, `TABLES`).

[^type-docs]: Listing the members by hand in the type's comment, as a function lists its parameters, was the alternative. A function's parameters have no comments of their own, so its doc comment is the only place to describe them; a type's members do, and std already requires one on each (156 fields and 70 enumerators on main), so a hand list would say each thing twice and drift. Generating the list costs a lookup of records the index already holds, and the enumerator's value, which no reader could know before.

[^examples]: A fragment wrapped in a function by rule was considered. A rule that tells imports, declarations and statements apart from text would guess, and one wrapper fits neither an example that returns a value nor one that declares a struct and its impl, as a trait's example does. A whole file needs no rule and is exactly what the reader copies. Building all of `lib/`'s examples as one project, each a module of its own, compiles std once for all of them: measured on main, 132 example modules built in 47.5 s with the debug compiler, of which std's own modules took 39 s.

[^module-docs]: Measured on main: a `lib/std` header comment averages four lines and mixes what a user needs with notes for maintainers, and nothing shows it on hover. The 60-word and 12-line limits keep the comment to what a hover can show without scrolling. Site addresses are used because hover has no base for a relative link, and the API page then links to its own site. Generating the module doc from the guide, or the guide's opening from the module doc, was considered and not taken: the guide's opening paragraph runs longer than hover can show. A target file needs its own because the index of a target's build reads the target file in the base file's place, so a module doc only in the base file would not reach hover there.

[^impl-docs]: The user decided that an impl's function is documented only where it deviates from the trait; then the trait's documentation is what a reader needs, and showing it is the only way the reader gets it. Showing the trait's doc also when the impl has its own keeps the contract in view, since the impl's comment says only what differs. The `implements` lines already pair the two, so each reader adds a lookup and no new index line. On main, 25 of std's 42 trait impl functions only repeat their trait for one more built-in type, such as "Hashes a `short` with `word`"; their facts that hold for every such type move to the trait's doc comment, and the 17 that say something particular to their type, such as `Show for double`'s 17 significant digits, stay.

---

## Implementation Notes

- **Tooling stated as planned, not present.** The branch stacks on `feature/std-api-reference`, and the six plans that follow are not in, so the generated member lists, hover's fallback to a trait function's doc, the layout check and the compiling of `lib/`'s `Example:` blocks do not exist yet. Where [The page's content](#the-pages-content) words them in the present tense ("hover and the API pages list them", "In a library, `make test` compiles every one", "`make test` checks all of these for `lib/`"), the page says instead that the tools "are to" do it, and introduces the `Tally` hover with "Once the editor generates the member list, hover on `Tally` will show:". The section "Libraries shipped with Cove" ends with three sentences: what `make test` checks today (a doc comment on every declaration of `lib/std`, trait impl functions included, through `test_vscode.sh`), that the layout, module, trait and example checks are planned with the editor's support, and that std keeps a doc comment on each function of a trait impl until then. Without that last sentence the page's trait-impl rule would contradict `test_vscode.sh`, CLAUDE.md and docs/std/README.md's "Doc comments" bullet; [Potential Challenges](#potential-challenges) said the page needed no note about std's catching up, but this note is about the check a contributor meets today.
- **The function's cost.** docs/std/README.md, as `feature/std-api-reference` left it, says a declaration's cost ends its doc comment as its own sentence, and so do the plan choices of `.agents/ssot/std-doc-comments.md` and `api-reference.md`; the plan, drafted on main, puts the cost in the description. The page makes the cost, where it matters, the last note, ending the comment as a sentence of its own, which is one of the "optional notes" of the user's layout and agrees with std's rule; the ssot file records it as a plan choice.
- **Subsections in "Doc comments".** The section holds three `###` subsections, "A function's doc comment", "Modules, types and traits" and "Examples and Markdown", so that the long section reads in parts; the twelve `##` headings are as the plan fixes them.
- **Enumerator values.** The plan's architecture section says an enumerator's value is "the one spec 7.13 gives it"; on this branch spec 7.13 is exact parameters. The page does not cite a section for it, and the ssot file says "the value the compiler computes for it".
- **Line numbers.** On this branch the nav entry follows `- From C to Cove: from-c.md` at line 66 of `mkdocs.yml`, and the README row follows the "Port C code" row at line 94; both found by text.
- **The blank-line example** of "Formatting", which the plan asks for without giving one, builds a path in a `String` with `defer`, `append` and an early `return`, before and after.
- **Audit round 1, the generator.** `tools/docs/gen_api.py` (on this branch) stops at a doc-comment line that starts with `- `, so a std function written in the sectioned layout would stop `make api-docs` and fail `make test`. Invariant restored: the page states the rules as the target, and one paragraph at the end of "Libraries shipped with Cove" says what the tools accept today; the CLAUDE.md sentence and the ssot's last plan choice say the same. The paragraph now names the generator and says that std's function doc comments keep their prose form until it accepts the sections, besides the trait-impl comments `test_vscode.sh` requires (which runs where node is installed). The "do not yet" and "today" sentences of "Modules, types and traits" say the same of the editor, each beside its rule.
- **Audit round 1, `__`.** The Names bullet said "A name with `__` is an error"; spec 3.6 forbids `__` only in a name declared in Cove, while C names keep theirs. It now says "A name declared in Cove may not contain `__`", spec 3.6's own wording.
- **Audit round 1, the member lists' tense.** The sentence after the `Tally` hover described the enum list in the present tense; it now says what the lists will show, like the sentence before the hover.
- **Overlap with docs/std/README.md.** Besides the cost, docs/std/README.md's "Names" bullet called every constant uppercase, and its "Doc comments" bullet named a one-line struct or impl among the forms that take a `//` comment; the page, by the user's decisions of 2026-12-12, names a `const` object that stands for a thing like a variable and puts every block on lines of its own. The plan kept docs/std/README.md unchanged ([Non-Goals](#non-goals), `[^two-homes]`). At the user's request after the audit ("all as recommended", 2026-12-12), two words of plan std-code-conventions' step on that page are taken here: the "Names" bullet says "enumerator or `constexpr` constant", and the "Doc comments" bullet no longer names a one-line struct or impl. The rest of that step, shortening both bullets to a link, stays with plan std-code-conventions.
- **Audit round 2, examples in std.** The generator also stops at a `<`, `>` or `*` outside a code span; its code spans do not cross a blank line, and a fenced example's code is not one, so a trait's `Example:` impl, or any fenced `Example:` with a blank line and a pointer, would stop `make api-docs` too. Same invariant as round 1's fix: the closing paragraph, the CLAUDE.md sentence ("accepts its layouts") and the ssot's last plan choice now say that std keeps its doc comments' current form, prose function comments and no `Example:` blocks, until the generator accepts the layouts. Neither plan module-and-trait-docs nor std-doc-format-text, as drafted, says it lifts those two stops; that is reported to the user.
- **Merged early, then reverted.** While the round 2 review ran, `merge.sh` merged this branch into main (as 30c8ecda) and removed its worktree; the user had main reset to 2c983ad2, the merge of `feature/std-api-reference`, and the branch recreated at its tip, caf37465, whose tree is the one the round 1 fixes left. Its base is now main rather than f003ce7f, with no change of content, and the audit went on from round 2.
- **The audit's advisory findings, applied at the user's request.** The integer-type rule first said to import `int32_t`, `uint64_t` and `size_t` from `std::libc::stdint` and `std::libc::stddef`, as std does (63 import lines in 36 files of `lib/std`); the user then decided (2026-12-12) that `std::types` is the place to import them from, and `std::libc` is mostly for std's own modules and for porting C, so the rule, the example module and the import-list example now use `std::types`; the `_t` bullet is about types you declare. The block table's trait-impl row follows the trait-impl rule. The page says a program's modules may have a module doc comment and a library's must, that an `Example:` block's own declarations need no doc comments, and links spec 7.1 for the carriage return. The roadmap's facade principle is in ROADMAP's own words, `std::libc::io` for `stdio.h`. The generator list names a heading, which `NOT_MARKDOWN` rejects too. Prose lines over 120 characters are wrapped.
- **The index design of the structured type comments, changed by the later plan.** Plan module-and-trait-docs, amended after this plan was written, gives an enumerator its enum's place on a new `value` line, `value <file> <line> <col> <enum file> <enum line> <enum col> <decimal|-> <reason>`, and leaves the `top` record's container empty, since readers take a container to mean an impl function; the addendum "Structured type comments" now says so. The hook reference in [Verification](#verification) and `[^doc-layout]` now reads `tools/mkdocs/hooks.py:133`, where `on_page_content` warns about a list run into a paragraph. Neither `docs/conventions.md` nor the ssot file names these internals.
