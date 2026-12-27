# A Tour of Cove

This guide walks through Cove by building a small program, one feature at a time. It assumes you know C. If you don't, start with [The Book of Cove](book.md). For exact rules and edge cases, see the [Cove Language Specification](spec.md); this guide shows how the pieces feel in use.

Cove is a fixed list of C23 with a handful of additions: modules, methods and traits, automatic dereferencing with `.`, struct composition, multiple return values, must-use return values, and generic functions and structs. Everything compiles to plain C function calls and field accesses, with no runtime and no hidden costs. If you can picture the C a construct turns into, you understand it.

The tour has these pages, to be read in order. Getting started follows the list.

1. [Modules](tour/modules.md)
2. [Structs and methods](tour/structs-and-methods.md)
    - [Default and named arguments](tour/structs-and-methods.md#default-and-named-arguments)
    - [Dot works on pointers](tour/structs-and-methods.md#dot-works-on-pointers)
    - [Null-safe access](tour/structs-and-methods.md#null-safe-access)
3. [Traits and extension methods](tour/traits-and-extension-methods.md)
    - [Extension methods](tour/traits-and-extension-methods.md#extension-methods)
    - [Methods on built-in and pointer types](tour/traits-and-extension-methods.md#methods-on-built-in-and-pointer-types)
4. [Composition](tour/composition.md)
    - [Shadowing, not overriding](tour/composition.md#shadowing-not-overriding)
    - [A few more rules](tour/composition.md#a-few-more-rules)
5. [Return values](tour/return-values.md)
    - [Returning several values](tour/return-values.md#returning-several-values)
    - [Cleaning up with defer](tour/return-values.md#cleaning-up-with-defer)
6. [Working with C](tour/working-with-c.md)
7. [Input, output and text](tour/input-output-and-text.md)
8. [Memory, containers and algorithms](tour/memory-containers-and-algorithms.md)
9. [Inlining, vectors and math](tour/inlining-vectors-and-math.md)
10. [Generics](tour/generics.md)
    - [Methods on generic structs](tour/generics.md#methods-on-generic-structs)
11. [Bounds and operators](tour/bounds-and-operators.md)
12. [Putting it together](tour/putting-it-together.md)
13. [Tests and benchmarks](tour/tests-and-benchmarks.md)
    - [Where next](tour/tests-and-benchmarks.md#where-next)

## Getting started

Install `cove` as the [README](../README.md#install) describes. Then save this file and run it:

```cove
// hello.cove
import std::io;

int main() {
    io::printf("Hello, Cove\n");

    return 0;
}
```

```console
$ cove run hello.cove
Hello, Cove
```

With `#!/usr/bin/env -S cove run` as its first line and `chmod +x hello.cove`, the file runs as `./hello.cove`, or as `./hello` when it is named without `.cove` ([Scripts](build/commands.md#scripts)).

A program with several files is easier to build as a project: `cove init hello` creates one, and `cove run` inside it builds and runs it. See [Building Cove Programs](build.md).

Three things already differ from C:

- **`import` instead of `#include`.** `std::io` is a module of Cove's standard library, and its names are reached as `io::name`. C headers come in with `import c` ([Working with C](tour/working-with-c.md)); `#include` is an error in a Cove file.
- **`main()` takes `()`, not `(void)`.** In C23 an empty parameter list means no parameters, so the old idiom is unnecessary.
- **`io::printf`'s ignored result is fine.** It returns an `Error`, but is marked `[[discardable]]`, as a print usually goes unchecked. Cove's other functions are stricter, as [Return values](tour/return-values.md) shows.

Next: [Modules](tour/modules.md)
