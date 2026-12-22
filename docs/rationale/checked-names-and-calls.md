# Checked names and calls

`cove check` reports a name that nothing declares, a call with the wrong number of arguments and a call of a value that is not a function. So the editor shows them as you type, rather than the C compiler at the build. Rules: [spec 2.4](../spec/2-modules.md#24-c-headers-and-the-preprocessor), [spec 3.4](../spec/3-impl-blocks-and-traits.md#34-calls), [spec 7.6](../spec/7-6-named-variadic-parameters.md).

```cove
// geo.cove holds int twice(int x)
import geo;
import std::io;
import std::types;

int main() {
    io::printf("%d\n", twise(INT_MAX));     // 'twise' is not declared

    return geo::twice(1, 2);                // 'geo::twice' takes 1 argument, but 2 were given
}
```
```c
// generated C, abridged, as the C compiler saw it before
int main(void) {
    std__io__printf("%d\n", twise(INT_MAX)); // error: implicit declaration of function 'twise'
    return geo__twice(1, 2);                  // error: too many arguments to function 'geo__twice'
}
```

**Why.** A diagnostic is worth most where the code is written. Cove used to take any name it could not find for a C name, and leave it to the C compiler. It did so because it could not see everything C sees: a file's own `#include`s, the lines its `#if`s skip, and what only the C compiler knows, its builtins and predefined names.

Each of those is now information Cove has. A file holds no `#include` (spec 7.1). Cove leaves the file's `#if`s to libclang, the front end of the clang that the build compiles with. Cove asks libclang about a name that nothing Cove reads declares, after the module's C file. That compiler is the authority on what C accepts. So `__builtin_expect` and `__func__` stay valid without a list of builtins to keep up to date, and a typo is an error. A function of the C library, which clang counts among its builtins, is an error without its header, as the C compiler would make it, and its note names the header to import, which clang records for each such function and gives in the same answer. The note is given only when libclang, asked again with that header after the C file, knows the name, so the line it gives always makes the name known. The same answer tells a builtin apart, so a builtin named but not called, as `__builtin_trap;`, or used as a type, as `__builtin_trap x;`, is an error from `cove check` too. The argument count comes from the prototype that every call form already has, and a callee whose type Cove knows without one is no function, such as `p.zy()` on a vector, whose `.zy` is a swizzle.

**Cost.** A name that no header declares costs one libclang question: a parse of the module's C file with the question after it. Its answer is kept in the answers cache, a file per module C file ([The C header cache](../build/compiling.md#the-c-header-cache)), so the next check asks nothing. A C library function used as a value, whose header clang records, costs one parse more at each check that reports it, with the header after the C file, whether the note then names the header or not. That answer is not kept, as it reads files the C file does not, whose changes the cache would not see. A program whose names Cove all finds never asks.

**Not chosen.**

- A list of the compiler's builtins and predefined names: each release adds some (the editor's texts for the builtins std calls explain them on hover and decide nothing).
- A run of the C compiler per name: a check of a program that uses std would start a process for each builtin std uses.
