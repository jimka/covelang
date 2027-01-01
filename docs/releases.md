# Release notes

Cove is developed at [github.com/jimka/covelang](https://github.com/jimka/covelang). Each release is a tag there, and a container image of the same version ([Container images](build/container-images.md)). The language is still changing, so each release lists what it breaks and what to write instead.

## Unreleased

Changes on `main` that are in no release yet. This website describes `main`. [All commits since 0.3.0](https://github.com/jimka/covelang/compare/v0.3.0...main)

### Changes that break code

- Cove checks the arguments of `io::printf`, C's `printf` and every function with `gnu::format` [against the format](rationale/named-variadic-parameters.md). A wrong type, a missing argument and an argument that no conversion uses are now errors. `%s` now takes a `Str`, a `String` and every other string type, so `io::printf("%s\n", s)` replaces `%.*s` with `(int)s.len, s.data`, which still works. `%.3s` prints at most three bytes of one.
- `as_slice` and `as_slice_mut` of `List`, `SmallList`, `Heap` and an arena's `Builder` are now functions of the traits `AsSlice` and `AsSliceMut` of [`std::slice`](std/slice.md). If a trait of your own gives one of these types a method of the same name, name the trait in the call: `AsSlice::as_slice(&list)`.
- `cove fmt` now puts each statement, field and label on a line of its own, opens every block over lines, and adds the blank lines that the [conventions](conventions/formatting-and-comments.md) ask for. End-of-line comments of the last import or export line no longer line up with those of the code directly below it. So `cove fmt --check` may fail on a project that passed before; run `cove fmt` once.
- The order of a file's module imports [no longer means anything](rationale/c-headers.md). Cove reads the C headers of imported modules in the order of the modules' names, `std`'s first, then `ext`'s, then the others. The order of `import c` lines still counts. What may change:
    - A header may no longer compile, or a name may read another declaration, which Cove reports. Where the old order gave such a warning and the new one does not, a value can change without one. Import the module whose header must come first from the module that needs it.
    - A project header that defines a feature macro such as `_GNU_SOURCE` now comes after `std`'s headers. Give the macro in [`cflags`](build/projects.md#coveproject).
    - Static libraries of unrelated modules may link in another order. Import the module of the library that another one needs, or name both in one `link` clause.
    - `export { n };`, where two import lists bind the C name `n`, now passes on the impls of the module whose name comes first.

### New in the language

- A `List`, a `SmallList`, a `Heap` and an arena's `Builder` pass to a `Slice` parameter [as their elements](rationale/arrays-as-slices.md): `sort::sort(list)`. A type of your own does with an impl of `std::slice`'s `AsSlice` or `AsSliceMut`. `x[a:b]` works on each of them too: `heap[0:3]`.

- Cove warns about a function that passes its format and its arguments on to a `printf` or `scanf` function without declaring [`gnu::format`](spec/7-6-named-variadic-parameters.md#functions-that-pass-a-format-on), as Cove does not check its calls then. The warning names the attribute, and the editor inserts it. A build with `-Werror` fails until you write it.

- A struct may hold a `Slice`, a `List` or another generic struct of an enum that is declared after it. That was an error of the C compiler.
- `offsetof(Box, size)` names the member also where a type `size` is visible. That was an error.

### New in the standard library

- [`std::encoding`](std/encoding.md) writes bytes as hexadecimal, URL text and base64, and reads them back. `std::error` gets the codes `INVALID_HEX` and `INVALID_ESCAPE`. `std::text::simdutf` now takes its `Base64` from there, and code that uses `simdutf::Base64` stays as it is.
- [`std::json`](std/json.md) reads and writes JSON: `Reader` steps through a text without memory, `Writer` writes into a `Builder` and refuses calls in a wrong order, and `std::json::tree` holds a document as a tree.
- [`std::csv`](std/csv.md) reads and writes comma-separated values: `Reader` reads a row at a time, from a text or from a file or pipe of any size, and `Writer` writes into a `Builder` and refuses calls in a wrong order. Both refuse a delimiter that is not allowed.
- [`std::toml`](std/toml.md) reads TOML 1.1 into a tree, whose values know their places in the text.
- [`std::ini`](std/ini.md) reads INI files: `Reader` steps through sections and entries without memory, and takes an argument for each thing that a dialect has beyond the default.
- [`std::xml`](std/xml.md) reads and writes XML: `Reader` steps through a text without memory and never expands or loads what a document type declares, and `Writer` writes into a `Builder` and refuses calls in a wrong order.
- [`std::protobuf`](std/protobuf.md) reads and writes the binary format of Protocol Buffers without a schema: `Reader` steps through a message without memory, and `Writer` writes into a `Builder`.
- [`std::protobuf::message`](std/protobuf.md#generated-messages) is the runtime for messages generated from a `.proto` file: structs with a `decode` into an `Arena` and an `encode` into a `Builder`.
- `utf8::is_valid` tells whether a text is UTF-8, and `string::Builder` has `as_slice_mut`, to change bytes already written, `truncate`, to give up the text after a length, and `refuse_own`, which refuses a text that lies in the builder's own memory. `Str::overlaps` tells whether a text shares bytes with some memory.
- `Arena::try_alloc` gives a null pointer where `alloc` aborts, when the arena is full.
- `Str::line_and_column` gives the line and column of a byte in a text.
- `fmt::decimal_to_double` converts digits and a power of ten to the nearest `double`, for a parser of its own.
- `std::error` has codes for parsers: `INVALID_SYNTAX`, `UNEXPECTED_END`, `TOO_DEEP`, `DUPLICATE_KEY`, `WRONG_TYPE`, `NO_ROOM`, `WRONG_COUNT`, `MISSING_KEY`, `MISMATCHED_TAG` and `TOO_MANY`.

### New in the tools

- `cove fmt --sort-imports` also [sorts each file's imports](build/commands.md#sorting-imports), and `cove fmt --only-imports` sorts them and changes nothing else. Plain `cove fmt` never sorts.
- In VS Code, Organize Imports (Shift+Alt+O) now removes the unused imports and sorts the others. [Sort Imports](editors/imports-and-completion.md#sort-imports) is new and only sorts.
- Removing an unused import now also removes its comments: the `//` lines directly above it, a `/* … */` before it on its line, and a comment after its `;` with no code after it. Comments above the file's first import stay.
- `protoc-gen-cove`, a plugin of `protoc`, writes [a Cove module for a `.proto` file](std/protobuf.md#generating-a-module) of proto2, proto3 or an edition. `make install` puts it beside `cove`, and the container image has it.
- `cove check` and VS Code warn at each function without a doc comment, `main` apart, and the warning's quick fix writes the comment's layout. `warn_missing_docs = false` in [`cove.project`](build/projects.md#coveproject) turns the warnings off, as `--no-warn-missing-docs` does for one check and the setting `cove.warnMissingDocs` for single files in VS Code. With `-Werror`, `cove check` now fails where such a comment is missing.

### New in the documentation

- Cove has a logo, which the README, this website and the VS Code extension show.

## 0.3.0

Released on 2026-12-30. [Source](https://github.com/jimka/covelang/tree/v0.3.0) · [All commits since 0.2.0](https://github.com/jimka/covelang/compare/v0.2.0...v0.3.0)

### New in the language

- [Default arguments](rationale/default-arguments.md) and [named arguments](rationale/named-arguments.md): `indent(2, .tabs = true)`.
- [Matrix types](rationale/matrix-types.md): `float<4,4>`, with `*` as the matrix product.
- [Generics](rationale/generics.md):
    - A call may leave out the type arguments that its arguments decide.
    - Trailing type parameters may have defaults.
    - Traits may take type parameters.
    - An operator may take two different types.
    - One body can serve `float` and `double`.
- [`[[cpu("avx2")]]`](rationale/copies-per-instruction-set.md) compiles a function for more instruction sets and picks a copy when the program runs.
- `s[i]` and `s[a:b]` also work on a `Str` and on std's lists and deques, [checked in every build](rationale/arrays-as-slices.md).
- A `String` passes to a `Str` parameter [as its view](rationale/string-literals-as-str.md), and `==`, `<` and the other comparisons work between a `Str`, a `String` and a literal.
- [`[[doc(name)]]`](rationale/documenting-c-names.md) gives a C name Cove's own documentation.

### New in the standard library

- New modules: [`std::math`](std/math.md), [`std::net`](std/net.md), [`std::thread`](std/thread.md), [`std::time`](std/time.md), [`std::random`](std/random.md), [`std::os`](std/os.md), [`std::path`](std/path.md) and [`std::cli`](std/cli.md).
- [`std::cli::parser`](std/cli.md#stdcliparser) reads a command line that the program declares in an array: options, arguments and subcommands. It writes the messages and the help.
- `command.extend_args(args.rest())` appends a program's arguments to a `List<Str>`, ready for [`os::run`](std/os.md), and `text.as_slice_mut()` gives a `String`'s bytes as a `Slice<char>`, to change them in place.
- [`std::fs`](std/fs.md) grows from removing and renaming to directories, metadata and whole files.
- [`std::io`](std/io.md) gains `Fd` for descriptors, `LineReader` to read lines from one, and `poll` to wait for several.
- A map or set with `String` keys is looked up by a `Str` or a literal, and `counts.get_or(word, 0)` gives a value or a fallback ([`std::map`](std/map.md)).
- The allocator may be left out: `List<int>::make()` uses the heap.
- Release builds now also check list indexes, bit-set integers and buffer lengths. A wrong one ends the program and names the line of the call.

### New in the tools

- [`cove fmt`](build/commands.md#formatting) formats Cove code, and VS Code's Format Document runs it.
- VS Code offers [quick fixes](editors/checking-and-navigation.md#quick-fixes), completion of [names that are not imported](editors/imports-and-completion.md#names-that-are-not-imported), [parameter hints](editors/imports-and-completion.md#parameter-hints), [inlining a variable](editors/refactoring.md#inlining-a-variable) and [adding missing cases](editors/refactoring.md#adding-missing-cases).
- Hover explains keywords, attributes, clang's builtins and the C library, with examples.
- Every `cove` process shares one [C header cache](build/compiling.md#the-c-header-cache).
- In a project, `--cflag` now also reaches the link, so `cove run --cflag -fsanitize=address` works.

### New in the documentation

- [The Book of Cove](book.md) teaches Cove from the beginning, without assuming C.
- [Example programs](examples.md) shows six small, complete tools that combine modules of the standard library.

### Changes that break code

- C's `_Atomic`, `_Complex` and `_BitInt(N)` are now written `atomic`, `complex` and `bitint(N)`. The new words are keywords, so nothing else can have those names.
- These conversions are now errors without a cast: between a number and a pointer, to an incompatible pointer type, and one that drops a `const`.
- A trailing comma in a call's arguments is an error.
- `std::sort`'s functions take a slice instead of a pointer and a length: `sort::sort(values)`. Their method forms on `Slice` are gone.
- Functions that read into a buffer or format into one take a slice. Functions that write or hash bytes take a `Str`. With a pointer `p` and a length `n`, write `(Slice<char>){ p, n }` or `(Str){ p, n }`.
- The versions whose names end in `_slice`, such as `File::read_line_slice` and `Builder::over_slice`, are gone. The names without `_slice` take the slice.
- The `write` function of a `string::Writer` you make takes a `Str` instead of a pointer and a length.
- `File::write_bytes` is gone, since `File::write` takes the same bytes.
- `error::message(e)` is now `e.message()`.
- `fmt::append_int(&s, 7)` is now `s.append_int(7)`, and so are its siblings for other number types.
- `File::rewind` returns an `Error`.
- `std::posix::io` is gone: `std::libc::io` has its names.

## 0.2.0

Released on 2026-12-13. [Source](https://github.com/jimka/covelang/tree/v0.2.0) · [All commits since 0.1.0](https://github.com/jimka/covelang/compare/v0.1.0...v0.2.0)

### New in the language

- [Deferred statements](rationale/deferred-statements.md): `defer free(p);` runs when the block is left.
- [Vector types](rationale/vector-types.md), such as `float<4>`, and [128-bit integers](rationale/128-bit-integers.md).
- [Arrays as slices](rationale/arrays-as-slices.md): an array converts to a `Slice<T>`, and `x[a:b]` gives a part of it, checked in every build.
- [Target files](rationale/target-files.md): `group.x86_64.cove` replaces `group.cove` on x86-64.
- [Wildcard imports](spec/2-modules.md): `import a::b { * };`.
- [Exact parameters](rationale/exact-parameters.md): `[[exact]]` refuses an argument that would be converted.
- [Checked names and calls](rationale/checked-names-and-calls.md): Cove reports undeclared names and wrong argument counts itself, before the C compiler runs.

### New in the standard library

- New containers: [`std::map`](std/map.md), [`std::set`](std/set.md), [`std::ordered`](std/ordered.md), [`std::heap`](std/heap.md), [`std::deque`](std/deque.md) and [`std::bitset`](std/bitset.md).
- Other new modules: [`std::slice`](std/slice.md), [`std::sort`](std/sort.md), [`std::hash`](std/hash.md), [`std::fmt`](std/fmt.md), [`std::fs`](std/fs.md), [`std::types`](std/types.md), [`std::bench`](std/bench.md) and [`std::text::simdutf`](std/text.md).
- [`std::string`](std/string.md) gains `Builder`, which builds text by appending, and `Writer`, an interface to write bytes through.

### New in the tools

- A [VS Code extension](editors.md) with checks as you type, navigation, completion, refactoring and debugging.
- [`cove check`](build/commands.md#checking) reports errors without building.
- [`cove query`](build/queries.md) answers questions about a program's names.
- [Scripts](rationale/scripts.md): a Cove file can run as `./tool`.
- [`--watch`](build/commands.md#watching) reruns a program or its tests after each change.
- [Benchmarks](rationale/benchmarks.md), run by `cove test --bench`.
- Every build includes debug information by default, for [debugging](editors/debugging.md) and [profiling](profiling.md).

### Changes that break code

- A Cove file holds [a fixed list of C](rationale/supported-c.md). `#include` and [macros of your own](rationale/no-macros-of-your-own.md) are errors.
- Each nested struct or array in a brace list needs [its own braces](rationale/inner-braces.md).
- `export import a::b;` is now an import and an [export line](rationale/export-lines.md), `export a::b;`.
- `import c` is private to its module. `export c "h";` passes a header on.
- An unknown attribute without a prefix is an error.
- Cove builds only with clang, and the `--cc` option and the `cc` setting are gone.
- `std::vec` is now [`std::list`](std/list.md), with `List` and `SmallList` for `Vec` and `SmallVec`.
- `std::io` takes text and paths as `Str`. Its `remove` and `rename` moved to `std::fs`, and `File`'s `putc` and `getc` are now `write_byte` and `read_byte`.
- Containers' accessors, such as `at` and `data`, return pointers to `const`. `at_mut` and `data_mut` give writable ones.
- An allocator's functions also take the block's alignment, and `free` its size.

## 0.1.0

Released on 2026-11-25. [Source](https://github.com/jimka/covelang/tree/v0.1.0)

The first release:

- [Modules](rationale/modules.md), [C headers](rationale/c-headers.md) imported as they are, and packages through pkg-config.
- [Methods](rationale/methods-and-impl-blocks.md), [traits](rationale/traits.md) and [composition](rationale/composition.md).
- [`.` through pointers](rationale/dot-through-pointers.md) and [null-safe access](rationale/null-safe-access.md) with `?.` and `??`.
- [Multiple return values](rationale/multiple-return-values.md) and [must-use results](rationale/must-use-results.md).
- [Generics](rationale/generics.md) with trait bounds and operators.
- [Inlining](rationale/inlining.md), [named variadic parameters](rationale/named-variadic-parameters.md) and [string literals as `Str`](rationale/string-literals-as-str.md).
- [`cove test`](rationale/tests.md) with [mocks](rationale/mocks.md).
- The first modules of [the standard library](std/README.md): `std::libc`, `std::io`, `std::string`, `std::text`, `std::error`, `std::mem`, `std::ops`, `std::vec`, `std::pool`, `std::test` and `std::posix`.
- A [container image](build/container-images.md) with the compiler and everything it needs.
