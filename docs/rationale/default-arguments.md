# Default arguments

`int width = TAB * 2` gives a parameter a default, which a call that leaves the parameter out passes. Rules: [spec 7.15](../spec/7-15-default-arguments.md).

```cove
// defaults.cove
import std::io;

constexpr int TAB = 4;

int indent(int depth, int width = TAB * 2, bool tabs = false) {
    return tabs ? depth : depth * width;
}

int main() {
    io::printf("%d %d %d\n", indent(2), indent(2, 3), indent(2, 3, true));

    return 0;
}
```
```c
// generated C, abridged
int defaults__indent(int depth, int width, bool tabs) {
    return tabs ? depth : depth * width;
}
    std__io__printf("%d %d %d\n", defaults__indent(2, 8, false), defaults__indent(2, 3, false), defaults__indent(2, 3, true));
```

**Why.** Many calls pass the same value for a trailing argument. std's allocators are the common case: null means the heap, and most calls pass `nullptr`, which says nothing at the call. Cove has no overloading (spec 8.1), so without defaults a shorter form needs a second name, as Rust's `new` and `new_in` are. A default lets `String::from("name")` stand for `String::from("name", nullptr)`. A call can also name an argument and leave out the defaults before it ([named arguments](named-arguments.md)).

A default is a constant, and Cove checks it once, where it is declared, by the rule of `[[exact]]` parameters. A default that C would convert silently, such as `uint8_t b = 300`, is an error at the default, not a warning at every call.

**Cost.** None when the program runs: each call is the one C would have written with every argument. The function, its prototype and its type do not change, so C callers and function pointers see a plain C function.

**Not chosen.**

- A default evaluated at each call, any expression, as in C++ and Kotlin: it would print the callee module's names, such as a static constant or a private macro, in the caller's C file, where they may not be visible.
- Defaults in traits: a call through a bound and a call on the concrete type could pass different values, the trap of C++'s defaults on virtual functions.
- An options struct with field defaults, as in Zig: a type per function, and a brace list at every call.
- `{}` as a default, the zero value of a struct parameter: no std function needs one, and it can be added later without changing a valid program.
- Rules for versioning, as in C# and Swift, where a library's defaults are compiled into its callers: Cove builds every caller from source, so a changed default reaches every call at the next build.
