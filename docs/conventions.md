# Code conventions

This page says how Cove code is written in this project, and how we recommend you write yours. The
[specification](spec.md) says what is valid Cove; this page says what reads well. The compiler enforces a few of these
rules, and each such rule links its spec section. The standard library follows the page, and so will the libraries
that ship with Cove later (`ext`).

## A module written by these rules

The module below counts a text's bytes by class, and shows each kind of doc comment this page asks for.

```cove
// tally.cove
/**
 * Counts of a text's bytes by class: letters, digits, spaces and the rest. A `Tally` counts the bytes `add` gives
 * it, `count` reads one class back and `most` finds the largest. A value of your own type is counted by `add_one`
 * once the type implements `Classify`.
 *
 * Example:
 * ```cove
 * import std::types { size_t };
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
import std::types { size_t };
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
     *
     * Cost:
     * An impl's own. `char`'s costs up to three tests of `std::text::ascii`.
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
    /**
     * A view's class is its first byte's; an empty view is `OTHER`.
     *
     * Cost:
     * A test of the length, then `char`'s `classify`.
     */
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
 *
 * Example:
 * ```cove
 * import std::libc::assert;
 * import tally { Tally };
 *
 * Tally seen = {};
 * seen.add("Room 12");
 *
 * assert(seen.count(tally::LETTER) == 4);
 * assert(seen.total == 7);
 * ```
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
     *
     * Cost:
     * O(n) in `text`'s bytes: a `classify` and an increment per byte.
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
     * Type parameters:
     * - `T`: the value's own type, whose `classify` gives the class to count.
     *
     * Parameters:
     * - `value`: the value to count.
     *
     * Cost:
     * `T`'s `classify`, then two increments.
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
     *
     * Cost:
     * A load.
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
     *
     * Cost:
     * A compare of the counts for each of the three classes after `LETTER`.
     *
     * Example:
     * ```cove
     * import std::types { size_t };
     * import std::libc::assert;
     * import tally { Tally, Class };
     *
     * Tally seen = {};
     * seen.add("a1 b2");
     * Class which, size_t bytes = seen.most();
     *
     * assert(which == tally::LETTER && bytes == 2);    // as many digits, but letters come first
     * ```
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

The example follows the [order of a file](#files-and-modules), the [block and blank-line rules](#formatting) and the
[doc-comment layout](#doc-comments), with a [trait impl's function](#modules-types-and-traits) documented only where it
differs.

## Names

- Types are CamelCase: structs, unions, enums, typedefs and traits, such as `Str`, `File` and `Map`.
- Functions, methods, variables, parameters, fields and modules are snake_case: `open_file`, `write_line`,
  `std::libc::io`.
- Enumerators, `constexpr` objects and tables of numbers are UPPERCASE: `READ`, `NOT_FOUND`, `BUFFER_SIZE`,
  `DIGIT_PAIRS`.
- A `const` object that stands for a thing is named like a variable, as the allocator `mem::heap` is. It is passed by
  address, not compared or computed with, and C names such objects the same way (`stdout`).
- Type parameters are one capital letter: `T` for an element, `K` and `V` for a key and its value, `C` for a capacity
  type.
- A C name keeps C's spelling: `FILE`, `size_t`. A wrapper is named for what it does, not for the C call it makes:
  `open_file`, not `fopen`.
- A type you declare has no `_t` suffix. Do not declare a short alias such as `i32` either: use C's names, which
  [std::types](std/types.md) passes on.
- A name declared in Cove may not contain `__` ([spec 3.6](spec/3-impl-blocks-and-traits.md#36-symbol-names)).
- A leading `_` marks a field that callers should not touch, or a name that a library does not mean programs to use
  ([std's internal names](std/README.md#rules-for-every-module)).
- An action is a verb: `push`, `write_line`. An accessor is a noun: `len`, `capacity`. A yes-or-no question reads as
  one: `is_null`, `contains`, `failed`.
- A conversion is named by its cost. `as_` gives a view of what the value holds, in constant time: `as_str`,
  `as_slice`. `to_` does work that grows with the input: `to_str` on a C string scans it.
- A read-only accessor has the plain name, and its writable twin adds `_mut`: `at` and `at_mut`, as
  [std's rules](std/README.md#rules-for-every-module) say.
- A function that builds a value is a static function named `make`, or `from` when it converts another value; on a
  built-in, vector or matrix type too, called through its typedef (`Mat4f::identity()`).
- A test's name is the sentence it checks: `reserve_is_exact_and_fails_without_change`.

## Files and modules

- One file is one module ([spec 2](spec/2-modules.md)). A file name is snake_case.
- A target file is `<name>.<arch>.cove` ([spec 2.7](spec/2-modules.md#27-target-files)).
- The parts of a file come in this order:
    1. The license header, in a library that has one.
    2. The module doc comment, as [Doc comments](#doc-comments) describes it.
    3. Notes for maintainers, as `//` comments. Ported code gives its source, the commit and the license notice here.
    4. The imports, a blank line, then the export lines ([spec 2.1](spec/2-modules.md#21-placement-rule)). An export
       line has a comment saying why importers need what it passes on.
    5. Constants, then types, impls and functions.
- A helper comes before the first function or impl that calls it. A reader then meets each name before its use, as
  in C. Functions that call each other keep any order.
- An impl follows its type, after the helpers it calls.
- Import the names you use unqualified with a list: `import std::types { size_t };`. Import a module whole to
  qualify its names: `io::printf`.
- A rename with `as` has a comment saying why.
- `static` keeps a function or variable inside its module ([spec 2.2](spec/2-modules.md#22-visibility)).

## Formatting

`cove fmt` applies the spacing, indentation, brace and comment rules below and keeps your line breaks
([Formatting](build/commands.md#formatting)). Where lines break, the blank lines between steps and the length of a line
stay the writer's. In Cove's repository, `make test` checks `lib/` with `tools/style_check.py` against nine of the
layout rules below, those that need no judgment.

- Indent by four spaces per level, never tabs. The first line of each statement or declaration has four spaces for
  each block it is in.
- A continuation line is the second or a later line of one statement or declaration. It lines up with what it
  continues: an opening parenthesis, the first operand, or four spaces more. The rows of a brace list do the same.
- `case` and `default` labels sit at their `switch`'s indentation, and the statements under them one level in. A
  label stands on its own line.
- Preprocessor lines, such as `#pragma clang loop unroll(full)`, start in column 1.
- Lines end in LF; Cove rejects a carriage return ([spec 7.1](spec/7-1-supported-c.md)). A line has at most 120
  characters.
- A block's `{` ends its line, after one space: `) {`, `else {`. Its `}` starts a line, and `else` follows it:
  `} else {`.
- Every block holds its statements, fields or enumerators on lines of their own, even a single one. A block is the
  body of a function, of `if`, `else`, `for`, `while`, `do` and `switch`, and of a `struct`, `union`, `enum`, `impl` or
  `trait`. Only an empty body, `{}`, stays on one line.
- A brace list is not a block: `(Error){ error::OUT_OF_MEMORY, error::STD }` and `= { 1, 2 }` stay on one line when
  they fit. A compound literal's `{` follows its type's `)` with no space.
- Every body of `if`, `else`, `for`, `while` and `do` has braces, even for one statement.
- One statement per line.
- The `*` of a pointer goes with the name: `char *p`, `const T *at(size_t i) const`.

How the block rule applies:

| Code | Rule |
| --- | --- |
| `size_t len() const { return self._len; }` | three lines: the signature and `{`, then `return self._len;`, then `}` |
| `impl Hash for bool { inline uint64_t hash(uint64_t seed) const { … } }` | five lines; the function has a doc comment only where it differs from the trait's |
| `struct Cap4 { char n[4]; }` | three lines |
| `case _FOLD_512: return fold_512(crc, data, size);` | the label on its line, the statement on the next |
| `(Error){ error::OUT_OF_MEMORY, error::STD }`, `= { 1, 2 }`, `import m { a, b };` | allowed: a brace list, not a block |
| `[[maybe_unused]] size_t align) {}` | allowed: an empty body |

Blank lines separate the steps of a body:

- between the logical groups of a body;
- before and after a statement that spans several lines, such as an `if` with its block or an initializer broken over
  lines, except before the first statement of a scope and after the last;
- before every `return`, unless it is the only statement of its scope;
- after a call that changes state and ends a logical step.

Inside a `case`, its statements up to `break` count as a scope's statements. So a statement over several lines before
`break;` gets a blank line before `break;`.

Before:

```cove
String path = {};
defer path.free();
Error e = path.append(name);
if (e.failed()) {
    return e;
}
return path.append(".txt");
```

After:

```cove
String path = {};
defer path.free();
Error e = path.append(name);

if (e.failed()) {
    return e;
}

return path.append(".txt");
```

## Comments and numbers

- A comment says why; the code says what. Notes for maintainers are `//` comments in the body.
- A comment at the end of a line starts four spaces after the code. The end-of-line comments of consecutive lines line
  up.
- A comment that heads a group of declarations is a `//` comment followed by a blank line, so that it is not the first
  declaration's doc comment.
- Every number other than 0, 1 and 2 has a name, or a comment that says what it is and why it has that value. The
  comment may be on the number's line. It may also head its block or function and cover every number in it.
- Four kinds of number need neither, as the code around them says what they are:
    - an index into an array of fixed length: `lanes[3]`;
    - the width in bytes or bits of a type that the expression reads or shifts, or a multiple of the width a loop
      steps by: `_read64(p + len - 8)`, or `p + 32` in a loop of 16-byte loads;
    - an argument of an attribute that numbers parameters: `gnu::format(printf, 2, 3)`;
    - a constant of a function ported from a source that its doc comment names, with the source's value.
- A public constant is an enumerator, as in `enum : size_t { BUFFER_SIZE = 32, }` written over lines. An enumerator
  gives other modules a constant, while a `constexpr` object stays in its module
  ([spec 2.2](spec/2-modules.md#22-visibility)). An internal constant is a `static constexpr` object.
- Code ported from another project names its source. The project, the commit and the license notice go at the top of
  the file. Each ported function's doc comment names its source function in a `See:` note: "See: ported from
  fast_float's `parse_eight_digits_unrolled`."

## Doc comments

- A library documents every declaration: types, functions, methods, fields, enumerators and constants, statics and
  `_` names included. A function of a trait impl is the one exception, below.
- A program documents every function, method and type, and each field or enumerator whose name and type do not say
  what it holds. A `[[test]]` function needs none, since its name is the sentence.
- A doc comment is a `/** … */` block directly above the declaration. A field, an enumerator or a one-line declaration
  in a group, such as a typedef, takes a `//` comment at the end of its line instead, when one line says enough. The
  editor shows the comment on hover and in completion
  ([editors](editors/checking-and-navigation.md#navigation-hover-and-colours)), and writes the layout of a missing one
  ([Adding a doc comment](editors/refactoring.md#adding-a-doc-comment)).
- Notes on how a declaration is built go in `//` comments inside its body, or above its doc comment when it has no
  body.

### A function's doc comment

A function's doc comment has seven parts, in a fixed order. Hover and completion show the comment, so fixed sections
let a reader find a parameter, a result, the cost or an example at a glance, without reading the signature.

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
 * Cost:
 * O(n) in the bytes of `text`, which `memcpy` copies; when the block must grow, also what `reserve` costs.
 *
 * Example:
 * ```cove
 * import std::libc::assert;
 * import std::string { String };
 *
 * String path = {};
 * defer path.free();
 * string::Error e = path.append("notes.txt");
 *
 * assert(!e.failed());
 * assert(path == "notes.txt");
 * ```
 *
 * See: [std::string](https://covelang.org/std/string/).
 */
```

1. **Description.** One or more paragraphs: what the function does for its caller, and what it does to `self`.
2. **`Type parameters:`** For a generic function, a label line, then directly below it one item per type parameter
   that the function itself declares, in the order of `<…>`, laid out as those of `Parameters:`
   ([What a type parameter's item says](#what-a-type-parameters-item-says)). A library's generic functions all have it.
3. **`Parameters:`** A label line, then directly below it one item per parameter, in the signature's order. Each item
   is `` - `name`: ``, followed by what the parameter means and what values it takes. A parameter with a default
   says so in its item, as in "null, its default, meaning `mem::heap`". Hovering a parameter shows its item alone, so
   each item reads without the others; an item's further lines are indented by two spaces, which hover needs to tell
   where it ends.
4. **`Returns:`** A label line, then directly below it one item per returned value, in order. Each item is labelled
   with the value's type exactly as the signature writes it: `` - `size_t`: ``, `` - `const T *`: ``,
   `` - `error::Error`: ``. A return type list `(size_t, bool)` gets two items, `` `size_t` `` and `` `bool` ``.
5. **`Cost:`** A label line, then directly below it one paragraph: what a call costs. A cost that grows with the input
   gives its order first, in a size that a parameter or `self` names, as in `O(log n)`, then what dominates it:
   allocations, copies, calls and system calls. A constant cost names its few operations: "A load, a shift and a
   store." Where the cost depends on code that Cove does not see, such as the C library, the kernel, a function
   pointer or a trait impl, the paragraph names that code and says that it decides. A library's functions all have
   the section; a program's function has it where its cost matters to its caller.
6. **`Example:`** A label line, then directly below it a fenced `cove` block that calls the function and shows the
   result ([Examples and Markdown](#examples-and-markdown)). It shows the usual use, and what sets the function apart
   from its neighbours. A library's public functions all have one; a program's function has one where it helps.
7. **Notes,** optional: paragraphs after the sections. A deprecation comes first and starts with `Deprecated:`,
   naming what to use instead. References start with `See:`, followed by links or spec sections ("See: spec 7.5.").
   Any other note is a plain paragraph.

A blank comment line separates the parts. A label line is followed directly by its list, its paragraph for
`Cost:` or its fence for `Example:`, with no blank line between them. Leave out an empty section: it would add two
lines that say what the signature already shows.

| Case | Rule |
| --- | --- |
| No parameter, `self` aside | no `Parameters:` section |
| Returns `void` | no `Returns:` section |
| Neither section | the description, then `Cost:`; in a program without a cost to state, the description alone, which may be a one-line `/** … */` |
| `self` | never listed; the description says what happens to "this list" |
| A static function in an impl | every parameter listed |
| `...args`, or C's `...` | listed as `` - `...args`: `` or `` - `...`: `` |
| A function-pointer parameter | listed by its name, saying what it returns for which arguments |
| A type parameter `T` | an item where the function itself declares it; a method has none for the `T` of its type or impl |
| A trait's function | the layout; its description states the contract that every impl keeps, and its `Cost:` the cost of each impl of the library that states none; where they differ by the trait's type argument, each is stated, the first argument's first: "In `float`, …; in `double`, …"; its `Example:` calls it on a type of the library that implements the trait |
| A function of a trait impl | an `Example:` only where its use differs from the trait function's |
| A function whose example cannot run | `Example (not run):` in place of `Example:` ([below](#examples-and-markdown)) |
| A typedef or field of function-pointer type | the layout, by the parameter names its type writes, without `Cost:`, which the function it points to decides |
| A precondition on one parameter | in that parameter's item: "below `len()`; debug builds assert it" |
| A call to code Cove does not see | `Cost:` names the code and says that it decides: "then C's `remove`, whose cost the C library and the kernel decide" |

An item is one paragraph. A long item continues on the next comment line, indented two spaces more than the `-`,
with no blank line and no nested list.

The description says what the declaration is or does, for its caller. The rest of the contract goes where its reader
looks for it:

- a precondition on one parameter, in that parameter's item;
- what a failure returns, and what holds after it, in the `Returns:` item;
- ownership, and how long a pointer stays valid, in the item of the parameter or value concerned, or in the
  description when it concerns `self`.

### What a type parameter's item says

An item says what the type stands for in this declaration, and what the caller chooses with it. Hover shows the item
alone, wherever the type parameter is used, so it reads without the rest of the comment.

| Say | Do not say |
| --- | --- |
| The role: "a slot: an `Entry` in a map, the key in a set" | "the type `T`", "a type parameter" |
| What the type must be when no bound says it: "an element, whose size must not be 0" | The bounds, which the signature shows |
| A default with what it means: "`uint32_t`, its default, for 4 bytes" | The default alone |
| What is read from a type that carries a number: "a type whose size in bytes is the number of inline elements, such as `Cap4`" | |
| Where a type that a bound decides comes from: "the form that a key is looked up by, `K` itself without an `ops::Key` impl" | |

Where no bound can state what the type must be, the body states it too: the function that relies on it starts with a
`static_assert`, such as `static_assert(sizeof(T) > 0, "an element's size must not be 0");`. Cove reports one that fails
at the use, where it can tell ([spec 8.4](spec/8-generics.md#84-checking-generic-bodies)).

### Modules, types and traits

- **A module's doc comment** opens the file, after the license header and before any `//` notes. It is the first
  `/** … */` comment before the first import, export line or declaration. Its parts, a blank comment line between
  them:
    1. A description of at most 60 words: what the module is for, and its main types and functions as code spans.
    2. `Example:`, a label line followed directly by a fenced `cove` block of at most 12 lines.
    3. `See:` links to the module's guide and API pages, by their site addresses, since a relative link means nothing
       in hover. A new module's API page counts before `make api-docs` first writes it.
- The guide page keeps the long form, read from start to end. The module doc comment is the short form, for a
  glance. A target file has a module doc comment of its own: one sentence on what it adds, and the same `See:` links.
- A program's modules may have a module doc comment; a library's must.
- **A struct's, union's or enum's doc comment** describes the type: what a value represents, its zero value, who
  owns what it points to and for how long, and the rules between its fields. A generic struct's `Type parameters:`
  section comes next, with an item for each, as a function's does. `Example:` and `See:` sections follow. A
  library's public type has an `Example:`: a struct's or union's makes a value, uses it and frees it, and an enum's
  passes or tests a value.
- **A variable's doc comment** is laid out as a type's. A library's public variable has an `Example:` with one typical
  use. A typedef has one where its use is not obvious, which its author judges.
- A type's doc comment never lists the members. Each member has its own comment, so a list by hand would say each
  thing twice and drift from the declaration. The editor and the API reference generate the list from the members'
  comments, as below.
- **A trait's doc comment** says what a type that implements the trait promises, and who calls its functions. A generic
  trait's has a `Type parameters:` section next, as a struct's. Then
  `Example:` shows a short impl, as `Classify`'s does in the module above. Do not list the types that implement it:
  the API reference lists them.
- **A generic impl's doc comment** stands directly above it. In a library, an impl has one only when no other
  declaration describes one of its type parameters: not the struct it is on, nor the trait it implements or bounds the
  parameter with. `impl<T: ops::Float> T<3>` is such an impl. The comment is a description, then `Type parameters:`
  with those parameters.
- **A function of a trait impl** has no doc comment, unless the impl deviates from or adds to the trait function's
  documentation. Its doc comment then says only that, as `Str`'s `classify` does above. It uses the function layout's
  sections only for the parameters, results and cost it has something to say about: a `Cost:` where its cost differs
  from what the trait function's `Cost:` says.
- Hover, completion and the API reference show the trait function's doc comment for such a function, after its own
  when it has one.

Hover on `Tally` shows:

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

For an enum, the list is "Values:", with each enumerator's name and value, then its comment. Neither list shows a
member whose name starts with `_`. For a typedef, the editor adds a vector's lanes and operators or a matrix's columns
and operators, and the impls in scope through it with their functions, so a typedef's doc comment lists none of them
either.

### C names

A module that imports a C header documents the names it brings with a doc statement: a doc comment, then
`[[doc(name)]];` ([spec 2.8](spec/2-modules.md#28-documenting-c-names)). The comment follows the layouts above.

```cove
/**
 * The sine of `x`, in radians. `sinf` and `sinl` do the same for `float` and `long double`.
 *
 * Parameters:
 * - `x`: the angle.
 *
 * Returns:
 * - `double`, `float`, `long double`: its sine.
 *
 * Cost:
 * One call of the C library, which decides its cost.
 *
 * Example:
 * ```cove
 * import std::libc::assert;
 * import std::libc::math;
 *
 * double height = 10 * sin(M_PI / 6);    // a slope of 10 at 30 degrees
 *
 * assert(fabs(height - 5) < 1e-9);
 * ```
 *
 * See: C23 7.12.4.6.
 */
[[doc(sin, sinf, sinl)]];

[[doc(LIMIT)]];  // The largest count. See: kit.h.
```

- **A function or a function-like macro** takes a function's layout. Name the parameters as C23 does, or as POSIX does
  where C23 has no such function, or as the function's own documentation does where neither has it. Where the standard
  tells parameters with different jobs apart only by a number, name each for its job: `memcpy` has `dest` and `src`, not
  `s1` and `s2`, while `strcmp` keeps `s1` and `s2`, whose job is the same. A header writes `__dest` or no name, so the
  check counts the items and does not compare their names. Editors show these names in the function's declaration by
  position, so write the items in the order of the parameters. A function-like macro's `Returns:` follows a function's:
  it labels the type of a call with the arguments the parameters describe, and a macro whose call has no value has none.
- **A family** of names that differ only in type, as `sin`, `sinf` and `sinl`, takes one statement. Its `Returns:`
  item lists the family's types, one per member, as `` - `double`, `float`, `long double`: ``. Its `Example:` calls
  one member or more.
- **A type, a tag, a member, a variable, a constant or an object-like macro** takes a type's prose: what it is, then
  its contract, in one `//` line or a `/** … */` block.
- **A group** of names, each with a meaning of its own, as `errno`'s codes, takes one statement. It has a paragraph for
  every name, `` `ENOENT`: no file or directory has that path. ``, or for none. An editor shows one name's paragraph
  without the others ([spec 2.8](spec/2-modules.md#28-documenting-c-names)), so:
    - The common text says only what holds for every name. A fact about one name stands in that name's paragraph.
    - A name's paragraph can be read alone. It says `reads and writes`, not `both`, and names the other name it
      compares itself with, not `the same`.
    - A name's text is one paragraph. A list or a second paragraph below a blank line is common text, shown for every
      name.
    - An `Example:` for the whole group stands above the first name's paragraph. One for a single name stands below that
      name's paragraph.
- `Cost:` stands on its own line with its paragraph below it, as in any function's doc comment. `Example:` follows it
  in the statement of a function or a function-like macro.
- The statement of a struct or a union has an `Example:`. So have those of a variable, of an `errno` code
  that programs handle on their own, as `EINTR`, and of a typedef, unless it is a plain number type: an integer, a
  floating type or an enumeration that a program only stores, compares and computes with. `nullptr_t`, `caddr_t`, a
  member and any other constant have none. The check asks for each of these except a code's, and except that of a
  typedef of a number type that programs use in another way, as `sig_atomic_t`.
- Every statement's comment ends with a `See:` reference, as its last paragraph or its last sentence: the C23 clause,
  the POSIX page or the header.
- Mark a statement `optional` only for names that some target or C library may lack, as
  `[[doc(FP_FAST_FMA), optional]];` or, in `std::libc`, every name that is not C23's: a typo in it is not reported
  where no header declares the name.
- Document each C name once, in the module that brings its header. A second documentation in the program is an
  error.

### Examples and Markdown

- **An example** has one of four forms. A reader copies it as it is, imports included. Its own declarations need no
  doc comments.

    | Form | Used for | What it holds |
    | --- | --- | --- |
    | Statements | the default | one paragraph of `import` lines, a blank line, then statements |
    | Program | an example that must declare something, such as a comparison function | imports, declarations and `int main() {`, on a line of its own; its `main` has no `return` |
    | Whole file | a module's or a trait's example | imports, then declarations, with any statements inside a function; no `main` |
    | Test file | an example of `[[test]]` or `[[bench]]`, which stand only there | imports, then declarations and tests |

- **`Example:`** labels an example that runs. **`Example (not run):`** labels one that would end or replace the
  process, wait for something outside the program, or need a network, a terminal or a privilege. It is
  compiled only.
- An example names what it documents, and states each result with `assert`. A release build drops an `assert`, so make
  the call in a statement of its own and test its result. Aim for at most 12 lines after the imports.
- An example holds wherever the library runs: in a container as well as on a desktop, on any processor. It asserts what
  the doc comment or a standard promises, never one machine's value. It asserts no error text, no refused permission and
  no file that a minimal container lacks. It removes the files it makes.
- An example is safe to copy into a directory that holds the reader's own files. It never empties, overwrites or removes
  a file or directory that it did not make. It takes a new name from `mkstemp`, `mkdtemp` or `fs::make_temp_file`, or
  makes the name with a call that refuses one already there, as `mkdir`, `O_EXCL`, `fopen`'s `"wx"` and
  `io::WRITE_NEW` do.
- An `assert` is no guard where going on would do harm, as a release build drops it. Test such a result with an `if`:
  that of `mkdir` before the directory's files are removed, and that of `fork` before `kill`, to which -1 means every
  process.
- A comment in an example says one of three things, and nothing else:
    - what an `assert` of the example tests;
    - what the doc comment, the spec, C23, POSIX or the Linux manual page of its `See:` promises;
    - what a value or a piece of the example's own code stands for in its situation, as
      `// a slope of 10 at 30 degrees` or `// other work goes here, while the child runs`.
- Functions that are nearly alike each show what sets them apart: for `List::remove`, that the order is kept, and for
  `List::swap_remove`, that the last element fills the gap.
- Doc comments are Markdown. Put code in backticks: names, types, expressions and literals. Always do so when the code
  holds `<`, `>` or `*`, which Markdown would otherwise read as markup.
- Any other declaration's doc comment, such as a field's, an enumerator's or a constant's, is prose: what it is, then
  its contract.
- A public declaration's doc comment names no internal name, one that is `static` or starts with `_`. Describe the
  step in words instead: "grows through an out-of-line path". The reader of a public page cannot look the name up.
- Cite the spec by section number: "spec 7.5".
- Write the prose by the six rules of [WRITING.md](https://github.com/jimka/covelang/blob/main/WRITING.md).

## Types and declarations

- One declarator per declaration
  ([spec 7.3](spec/7-3-one-declarator-per-declaration.md)).
- Write a local's type where it tells the reader something. Use `auto` for a type that the initializer already shows,
  or one too long to help, such as a walk: `auto it = m.iter();`. `auto` takes the initializer's type, with no
  conversion.
- Write `nullptr` for a null pointer, and `bool` with `true` and `false`.
- Compare strings with the operators, `line == "quit"` or `a < b`, between `Str`, `String`, `Utf8` and literals, rather
  than with `equals` and `compare`, which the operators call, at the same cost
  ([spec 8.8](spec/8-generics.md#88-operator-traits)).
- A function that only reads text takes a `Str`. Pass a `String`, a `Utf8` or another string type to it as it is,
  `width(s)`, rather than `width(s.as_str())`: the call takes its view, at the same cost
  ([spec 7.7](spec/7-7-string-literals-as-str.md)).
- Look a container keyed by `String` up by what is in hand, `m.get(name)`, `m.get(view)` or `m.get("ada")`, never by
  `m.get(name.as_str())` or a `String` copied for it: each converts to the key's form, `Str`, at the same cost
  ([spec 8.8](spec/8-generics.md#88-operator-traits)).
- Use C's integer types: `int32_t`, `uint64_t`, and `size_t` for sizes and indexes. Import them, with their limits,
  from [std::types](std/types.md). `std::libc` is for std's own modules and for porting C code that already uses its
  headers.
- Give a loop's variable the type of what it holds. The same goes for an index declared outside a loop:
    - `size_t` for a variable used in a subscript, or passed as a `size_t`, be it an index or a size:
      `for (size_t i = 0; i < 3; i++) { total += prices[i]; }`. Print it with `%zu`.
    - `int` for any other small count, such as one of days, ids, attempts or repetitions.
    - `int` also for an index that the code needs as an `int`, and write no cast to make it a `size_t`. The variable is
      stored or passed as an `int`, as in `squares[i] = i * i`; or it can be negative; or its limit is an `int` that
      other code gives, such as `argc` or the result of `scandir`.
- Count a `size_t` down with `for (size_t i = n; i-- > 0;)`, whose body sees `n - 1` first and 0 last. `i >= 0` is
  always true of a `size_t`, so a loop with that condition never ends.
- A method that only reads its receiver is `const`
  ([spec 3.1](spec/3-impl-blocks-and-traits.md#31-methods-and-static-functions)). A pointer parameter that a function
  only reads is `const T *`.
- Design a struct so that its zero value, `{}`, is valid and empty, as `List`, `String` and `Map` are. Otherwise give
  it a static `make`.
- Build a value whole, with a designated initializer such as `(Self){ ._slots = slots }`, rather than by assigning one
  field at a time.
- A field that callers should not touch starts with `_`.
- A trait whose functions differ between its impls only in a type, such as an element type, takes that type as a type
  parameter, `trait Matrix<T>`, rather than one trait per type
  ([spec 3.3](spec/3-impl-blocks-and-traits.md#33-traits)).

## Functions

- Split a function that grows long or branches deeply into named sub-functions:
    - when its body passes about 30 lines of code, or has several phases that each have a name;
    - when the branches of a `switch` or an `if` ladder run past a few lines each;
    - when it mixes orchestration with low-level detail.
- A sub-function's name reads like a note in the margin: `collect_visible_rows`, not `do_step1`. Do not split a short
  function with one phase.
- A sub-function with one caller is `static`. In hot code, mark it `inline`, or force it with `[[inline]]` at the call
  ([spec 7.5](spec/7-5-inlining.md)).
- Mark with `[[cpu]]` the function whose loop does the work, not the small functions it calls: they inline into each of
  its copies and are compiled for its set there, while a marked helper called from unmarked code pays a test and a call
  each time ([spec 7.18](spec/7-18-copies-per-instruction-set.md)). List the widest set first. Where a release build
  warns that a set's copy gains nothing, drop that set, or the attribute.
- In a hot loop that stores through a pointer, copy into a local, before the loop, what the loop reads but never
  writes: a field of `self`, or a value behind another pointer. A store through a character type or through the
  value's own type might change that value, so the C compiler reads it again on every pass. `BitSet::union_with` and
  `sort`'s `_partition` copy theirs this way. Do not write `restrict` for it. Clang honours `restrict` only on a
  parameter, and a call that passes overlapping pointers then has undefined behaviour.
- A function ported from another project keeps its source's boundaries, so that a reader can compare the two. Its doc
  comment names the source function.
- Return several results as a return type list, `(T, Error)`, not through out-parameters
  ([spec 6.2](spec/6-return-values.md#62-multiple-return-values)).
- Release what a function holds on every exit with `defer` ([spec 7.12](spec/7-12-deferred-statements.md)).
- Give a parameter a default when most calls pass the same value, and put it last where you can, as an allocator comes
  last and defaults to `nullptr` ([spec 7.15](spec/7-15-default-arguments.md)). Leave an argument out where a call
  passes its default.
- A parameter's name is part of the function's API, since a call may name it
  ([spec 7.16](spec/7-16-named-arguments.md)): renaming a library function's parameter breaks the calls that name it.
  Name an argument whose value does not say what it is, such as `true`, a number or `nullptr`, and name one to leave
  out the defaults before it.
- A function whose first parameter is the type it works on is a method in that type's impl.
- Write one generic body over `T: ops::Float` instead of a `float` and a `double` twin, with literals as written,
  `x * 0.5`, which the `float` copy takes as `0.5f`
  ([spec 8.4](spec/8-generics.md#84-checking-generic-bodies)).
- Write one family impl, `impl<T: ops::Float> T<3>`, instead of a `float<3>` and a `double<3>` impl, and an impl on
  one member only for the functions that member does better ([spec 8.6](spec/8-generics.md#86-generic-impls)). Where
  neither element type's form can be generic code, the family function's body is the plainest correct form, commented
  as one no copy uses, and both types hide it.
- Check what a caller can get wrong, and do not check what cannot happen. An `assert` states a precondition that debug
  builds check.

## Errors and warnings

- A function that can fail returns its values, then an `Error`, and the caller tests `e.failed()`
  ([the convention](std/error.md#the-convention)).
- Results must be used ([spec 6.1](spec/6-return-values.md#61-must-use-results)). Mark a function `[[discardable]]`
  only when ignoring its result is normal, as for a write to a sink that keeps its first failure.
- A `(void)` cast that drops a result has a comment saying why the result does not matter there.
- A library that defines its own errors picks its own [domain](std/error.md#domains).
- Code compiles without warnings under `-Werror`. Fix the cause of a warning; never silence it to pass.
- A `#pragma clang diagnostic ignored` has a comment saying why the warning is wrong in that place.

## Tests and benchmarks

- Tests are `[[test]]` functions in `*_test.cove` files beside the code they test
  ([spec 7.8](spec/7-8-tests.md), [testing](build/testing.md#testing)).
- A test checks one behaviour, and its name says which.
- Test the failure paths too. `mem::failing`, the allocator with no memory, makes every growth fail.
- Benchmarks are `[[bench]]` functions ([benchmarks](build/testing.md#benchmarks)).
- A module with a faster implementation of a portable one, such as a SIMD kernel, tests the two against each other.

## Libraries shipped with Cove

This section is for contributors to `std`, and to the `ext` libraries that
[ROADMAP.md](https://github.com/jimka/covelang/blob/main/ROADMAP.md#principles) plans.

- Every std module follows [the rules for every module](std/README.md#rules-for-every-module), and so will every
  `ext` module: zero cost, errors, walks, accessors, paths, internal names and SIMD.
- The roadmap's principles apply to both: performance first, build or bind, a facade with readable names over every
  binding, C libraries only, allocation from the caller, and one error convention. A binding's raw C names stay
  reachable through a module that only imports the header, as `std::libc::io` does for `stdio.h`.
- A new module starts from the fastest known strategy. It is measured against the common C, C++, Rust and Zig
  implementations ([How std compares](performance.md)).
- Each module is a file under `lib/<root>/`, where the root is `std` or `ext`. Code for one architecture is a small
  leaf module with target files and a `portable` submodule.
- Every source file starts with the license header that `LICENSE` goes with.
- Every declaration has a doc comment, as [Doc comments](#doc-comments) says, except a function of a trait impl that
  adds nothing to its trait's.
- Every module has a module doc comment, every trait a doc comment with an `Example:`, and every struct, union and
  enum a structured doc comment.
- Every function's doc comment has the sectioned layout, with its `Cost:` section: public or internal, method, static
  function or trait function alike.
- Every public function, struct, union, enum and variable has an `Example:`, and so has each doc statement of a C
  function, function-like macro, struct or union. A function of a trait impl and a typedef may have
  one, and [C names](#c-names) says which other doc statements do. A `static` or `_` name, a field and an enumerator
  need none, nor does a target file.
- When the compiler or a C library stands in the way, fix it there or record the limit as a known gap. Do not work
  around it inside the library.

In Cove's repository, `make test` checks the layout of every function, type, trait and module doc comment in `lib/`,
from the compiler's index. It checks each example with `cove fmt --check`, compiles it as a module of a project, and
runs it under AddressSanitizer and UBSan, in an empty directory that it must leave empty. A module's or a trait's
example and one labelled `Example (not run):` are compiled only. The examples that hover shows for keywords,
attributes and builtins (`src/lex/words.h`) have the same forms and get the same checks. Where node is installed, it
also checks that every declaration of `lib/std` but a function of a trait impl has a doc comment. The API
reference's generator accepts the sections' items and fenced `Example:` blocks. It stops at any fault of the layouts,
at the comment of a doc statement that has a paragraph for some of its names and none for others, and at a doc comment that holds a heading, a list item outside a `Parameters:` or `Returns:` section, a fence with no
language or one that does not close, or a `<`, `>` or `*` outside a code span and a fence. It also names each code
span of a public doc comment that names an internal declaration of std, a `static` one or a `_` name.

The check finds a missing example, one in the wrong place or form, and one that never names what it documents. It
cannot tell:

- whether an example shows the usual way to use the name;
- whether a typedef of Cove, an `errno` code or a C typedef of a number type, as `sig_atomic_t`, should have an example
  and has none;
- whether the example needs each of its imports;
- a leak of a block that the program can still reach, or of a `String` short enough to need no block;
- whether a comment in an example is true. The author and the reviewer read each one against the
  [three things it may say](#examples-and-markdown).

`make test` builds the examples of the C names that only `-D_GNU_SOURCE` declares with that flag, apart from the
others. `NO_EXAMPLE` in `tools/docs/gen_api.py` lists the names that can or should have no example, each with the reason.

`python3 tools/docs/gen_api.py --doc-format build/release/cove [MODULE ...]` checks the doc-comment layouts of a few
modules alone: a module's functions, its module doc comment, its traits, structs, unions, enums and variables, their
examples, and the internal names of its public doc comments. It says where it
cannot tell a function's parameters or results. Every std module follows the layouts. The check reads the target files
of the host's architecture, and knows only the internal names of those, so `make test` on x86-64 and on AArch64
together check every target file.

## Documents

- Write the prose of pages and doc comments by the six rules of
  [WRITING.md](https://github.com/jimka/covelang/blob/main/WRITING.md).
- Every code fence names its language.
- Examples follow this page, the doc-comment layout and the block rule included.
- A whole-file example starts with a `// <path>.cove` line and compiles without warnings. In Cove's own documents,
  `make test` compiles it.
- A module's page leads with a working example, then its names.
- A page about a public API names no internal name, as for [doc comments](#doc-comments).
- A new page gets a line in its index page and an entry in the site's navigation.
