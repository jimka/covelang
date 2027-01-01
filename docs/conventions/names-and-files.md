# Names and files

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
  [std::types](../std/types.md) passes on.
- A name declared in Cove may not contain `__` ([spec 3.6](../spec/3-impl-blocks-and-traits.md#36-symbol-names)).
- A leading `_` marks a field that callers should not touch, or a name that a library does not mean programs to use
  ([std's internal names](../std/README.md#rules-for-every-module)).
- An action is a verb: `push`, `write_line`. An accessor is a noun: `len`, `capacity`. A yes-or-no question reads as
  one: `is_null`, `contains`, `failed`.
- A conversion is named by its cost. `as_` gives a view of what the value holds, in constant time: `as_str`,
  `as_slice`. `to_` does work that grows with the input: `to_str` on a C string scans it.
- A read-only accessor has the plain name, and its writable twin adds `_mut`: `at` and `at_mut`, as
  [std's rules](../std/README.md#rules-for-every-module) say.
- A function that builds a value is a static function named `make`, or `from` when it converts another value; on a
  built-in, vector or matrix type too, called through its typedef (`Mat4f::identity()`).
- A test's name is the sentence it checks: `reserve_is_exact_and_fails_without_change`.

## Files and modules

- One file is one module ([spec 2](../spec/2-modules.md)). A file name is snake_case.
- A target file is `<name>.<arch>.cove` ([spec 2.7](../spec/2-modules.md#27-target-files)).
- The parts of a file come in this order:
    1. The license header, in a library that has one.
    2. The module doc comment, as [Modules, types and
       traits](documenting-modules-and-types.md#modules-types-and-traits) describes it.
    3. Notes for maintainers, as `//` comments. Ported code gives its source, the commit and the license notice here.
    4. The imports, a blank line, then the export lines ([spec 2.1](../spec/2-modules.md#21-placement-rule)). An export
       line has a comment saying why importers need what it passes on.
       Write both in the order that `cove fmt --sort-imports` gives
       ([Sorting imports](../build/commands.md#sorting-imports)): `std`'s modules, `ext`'s, the others, the `import c`
       lines, the export lines, with a blank line between these parts.
    5. Constants, then types, impls and functions.
- A helper comes before the first function or impl that calls it. A reader then meets each name before its use, as
  in C. Functions that call each other keep any order.
- An impl follows its type, after the helpers it calls.
- Import the names you use unqualified with a list: `import std::types { size_t };`. Import a module whole to
  qualify its names: `io::printf`.
- A `//` comment about one import goes directly above its line or after its `;`. A heading for a group of imports is a
  `/* … */` comment, or a `//` comment with a blank line below it.
- A rename with `as` has a comment saying why.
- `static` keeps a function or variable inside its module ([spec 2.2](../spec/2-modules.md#22-visibility)).
