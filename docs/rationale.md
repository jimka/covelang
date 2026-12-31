# Cove Design Rationale

This document explains why Cove's features are shaped as they are. For each feature it says what the feature does, the C problem it answers, the C it lowers to and what it costs. [The specification](spec.md) holds the rules, and each section links the rules it explains. To learn the language, read [the tour](tour.md).

Each feature's section is a page of its own, listed here by topic. The principles and what Cove leaves out follow the list.

- Modules and export lines
    - [Modules](rationale/modules.md)
    - [Export lines](rationale/export-lines.md)
- Methods and traits
    - [Methods and impl blocks](rationale/methods-and-impl-blocks.md)
    - [Const methods](rationale/const-methods.md)
    - [Traits](rationale/traits.md)
- Member access and composition
    - [Dot through pointers](rationale/dot-through-pointers.md)
    - [Null-safe access](rationale/null-safe-access.md)
    - [Composition](rationale/composition.md)
- Return values and deferred statements
    - [Must-use results](rationale/must-use-results.md)
    - [Multiple return values](rationale/multiple-return-values.md)
    - [Deferred statements](rationale/deferred-statements.md)
- C headers, macros and target files
    - [C headers](rationale/c-headers.md)
    - [Checked names and calls](rationale/checked-names-and-calls.md)
    - [Conditional code](rationale/conditional-code.md)
    - [Macro calls](rationale/macro-calls.md)
    - [Checked macro calls](rationale/checked-macro-calls.md)
    - [No macros of your own](rationale/no-macros-of-your-own.md)
    - [Macros by place](rationale/macros-by-place.md)
    - [Target files](rationale/target-files.md)
    - [Documenting C names](rationale/documenting-c-names.md)
- Inlining and parameters
    - [Inlining](rationale/inlining.md)
    - [Copies per instruction set](rationale/copies-per-instruction-set.md)
    - [Named variadic parameters](rationale/named-variadic-parameters.md)
    - [Default arguments](rationale/default-arguments.md)
    - [Named arguments](rationale/named-arguments.md)
- Types and literals
    - [String literals as Str](rationale/string-literals-as-str.md)
    - [Arrays as slices](rationale/arrays-as-slices.md)
    - [128-bit integers](rationale/128-bit-integers.md)
    - [Vector types](rationale/vector-types.md)
    - [Matrix types](rationale/matrix-types.md)
- [Generics](rationale/generics.md)
- Supported C and syntax changes
    - [Supported C](rationale/supported-c.md)
    - [Syntax changes](rationale/syntax-changes.md)
    - [Inner braces](rationale/inner-braces.md)
- Asserts, tests and scripts
    - [Asserts](rationale/asserts.md)
    - [Tests](rationale/tests.md)
    - [Mocks](rationale/mocks.md)
    - [Benchmarks](rationale/benchmarks.md)
    - [Exact parameters](rationale/exact-parameters.md)
    - [Scripts](rationale/scripts.md)
- [The standard library](rationale/the-standard-library.md)
    - [Type names and the C library](rationale/type-names-and-the-c-library.md)
    - [Errors](rationale/errors.md)
    - [Memory and arenas](rationale/memory-and-arenas.md)
    - [Lists and slices](rationale/lists-and-slices.md)
    - [Pools](rationale/pools.md)
    - [Heaps and deques](rationale/heaps-and-deques.md)
    - [Maps and sets](rationale/maps-and-sets.md)
    - [Bit sets](rationale/bit-sets.md)
    - [Element access and iteration](rationale/element-access-and-iteration.md)
    - [Hashing and checksums](rationale/hashing-and-checksums.md)
    - [Sorting](rationale/sorting.md)
    - [Strings and text](rationale/strings-and-text.md)
    - [Numbers as text](rationale/numbers-as-text.md)
    - [JSON](rationale/json.md)
    - [CSV](rationale/csv.md)
    - [TOML](rationale/toml.md)
    - [INI](rationale/ini.md)
    - [XML](rationale/xml.md)
    - [Protocol Buffers](rationale/protobuf.md)
    - [Builders and writers](rationale/builders-and-writers.md)
    - [The simdutf binding](rationale/the-simdutf-binding.md)
    - [Files and paths](rationale/files-and-paths.md)
    - [Processes](rationale/processes.md)
    - [Threads](rationale/threads.md)
    - [Networking](rationale/networking.md)

## Principles

- **Every feature lowers to C you could write by hand.** Cove is sugar over C23, so a reader can open the generated C and see what a feature does. Nothing in it needs a Cove library at run time.
- **No runtime and no hidden allocation.** A method call is a function call, a module is a name prefix, and several return values are a struct. Nothing is allocated, boxed or looked up behind your back.
- **The same ABI and layout as C.** A Cove struct is a C struct, so C code can read it, and Cove code can use any C library through its header, without a wrapper or a binding generator.
- **A fixed list of C.** A Cove file holds the C that spec 7.1 lists. Every other form is an error that names the form to write ([spec 7.1](spec/7-1-supported-c.md)), and [From C to Cove](from-c/c-that-cove-rejects.md) lists them.
- **You pay only for what you use.** A feature you do not write costs nothing, in run time or in code size. A library module you do not import adds nothing to the build.

Compiling to C, instead of to machine code, gives Cove three things. Any C compiler's optimizer works on the result, so the code is as fast as the C compiler makes it. `#line` directives point debuggers and compiler errors back at the `.cove` source. And there is no new toolchain to trust: clang builds the output, and your build system can too ([From C to Cove](from-c/adopting-cove.md#adopting-cove-file-by-file)).

## What Cove leaves out, for now

- **Dynamic dispatch, exceptions and garbage collection.** Non-goals of v0.
- **Replacing the preprocessor.** Cove adds what modules need and leaves the rest to C. Macros are C, defined in C headers. Headers come in with `import c`. And `#if`, `#error` and `#warning` work as in C.
- **Const by default.** Declarations would be immutable unless marked `mut`. It needs a per-pointer-level rule. It adds friction at C APIs that write through a pointer, and it stops most pasted C from compiling.
- **Trait extensions.** Default methods and trait objects. A trait object is dynamic dispatch, a non-goal of v0. Default methods are not designed yet.
- **Private impl members.** `static` is taken inside impls, where it means "no `self`", so this needs another spelling, not chosen yet.
- **Upcasting and downcasting.** `Circle *` to `Shape *`, and a container-of for the way back. `&p->base` alone does not keep a null pointer null, so an implicit conversion needs a test the source does not show. Until one is chosen, the developer writes `&c.base` out ([spec 5.6](spec/5-composition.md#56-conversions)).
- **Pointer composition.** `compose T *p;` would promote through a pointer, hiding a dereference that may be null, which composition by value never has.
- **Multi-value functions in more places.** Pointers to them need declarator syntax for a return type list. At block scope, `(int, …` starts a cast, so a declaration there needs more lookahead.
- **Inlining forwarding calls.** A call that forwards a `va_list` could get an inline copy of the va_list variant. Named variadic parameters landed without one, so `inline` makes no copy of such a function and `[[inline]]` rejects its calls.
- **Literals as `Utf8`.** Converting a literal would skip `utf8::validate`. Checking its bytes at compile time needs Cove to decode its escapes. Even then, a literal with a string macro piece (`"%" PRId64`) could not be checked.
- **`??=`.** Assigning only when the left side is null was left out when `??` and `?.` landed, so it is a parse error today.
- **`errdefer`.** A deferred statement that runs only on an error return needs a rule for what an error return is. `defer` landed without one.

The first two are non-goals of [spec 1](spec.md#1-overview). Const by default was considered and deferred. The rest are the open questions of [spec 9](spec/9-open-questions.md), which gives the defaults chosen for now.
