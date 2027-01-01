# Doc comments

- A library documents every declaration: types, functions, methods, fields, enumerators and constants, statics and
  `_` names included. A function of a trait impl is the one exception ([Modules, types and
  traits](documenting-modules-and-types.md#modules-types-and-traits)).
- A program documents every function, method and type, and each field or enumerator whose name and type do not say
  what it holds. `main` needs none, since it does what the program does, nor does a
  `[[test]]` function, whose name is the sentence.
- A doc comment is a `/** … */` block directly above the declaration. A field, an enumerator or a one-line declaration
  in a group, such as a typedef, takes a `//` comment at the end of its line instead, when one line says enough. The
  editor shows the comment on hover and in completion
  ([editors](../editors/checking-and-navigation.md#navigation-hover-and-colours)), and writes the layout of a missing
  one ([Adding a doc comment](../editors/refactoring.md#adding-a-doc-comment)). `cove check` warns at
  each function that needs one and has none ([`warn_missing_docs`](../build/projects.md#coveproject)).
- Notes on how a declaration is built go in `//` comments inside its body, or above its doc comment when it has no
  body.

## A function's doc comment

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
   ([What a type parameter's item says](documenting-modules-and-types.md#what-a-type-parameters-item-says)). A library's
   generic functions all have it.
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
   result ([Examples and Markdown](examples-and-markdown.md)). It shows the usual use, and what sets the function apart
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
| A function whose example cannot run | `Example (not run):` in place of `Example:` ([Examples and Markdown](examples-and-markdown.md)) |
| A typedef or field of function-pointer type | the layout, by the parameter names its type writes, without `Cost:`, which the function it points to decides |
| A precondition on one parameter | in that parameter's item: "below `len()`; one past it aborts", or for an `assert` "above 0; debug builds assert it" |
| A call to code Cove does not see | `Cost:` names the code and says that it decides: "then C's `remove`, whose cost the C library and the kernel decide" |

An item is one paragraph. A long item continues on the next comment line, indented two spaces more than the `-`,
with no blank line and no nested list.

The description says what the declaration is or does, for its caller. The rest of the contract goes where its reader
looks for it:

- a precondition on one parameter, in that parameter's item;
- what a failure returns, and what holds after it, in the `Returns:` item;
- ownership, and how long a pointer stays valid, in the item of the parameter or value concerned, or in the
  description when it concerns `self`.
