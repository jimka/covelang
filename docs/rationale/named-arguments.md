# Named arguments

`indent(2, .tabs = true)` names the argument it gives and leaves out the defaults before it. Rules: [spec 7.16](../spec/7-16-named-arguments.md).

```cove
// named.cove
import std::io;

int indent(int depth, int width = 8, bool tabs = false) {
    return tabs ? depth : depth * width;
}

int main() {
    io::printf("%d %d %d\n", indent(2, .tabs = true), indent(.depth = 3), indent(1, .width = 4));

    return 0;
}
```
```c
// generated C, abridged
int named__indent(int depth, int width, bool tabs) {
    return tabs ? depth : depth * width;
}
    std__io__printf("%d %d %d\n", named__indent(2, 8, true), named__indent(3, 8, false), named__indent(1, 4, false));
```

**Why.** A `true` or a number at a call says nothing about what it sets: `indent(2, 8, true)` needs the declaration to be read. A comment, `/* tabs */ true`, says it, but nothing checks it. A name says it, and Cove checks the name.

Names also let a call leave out a default that comes before a parameter it must pass. `std::sort`'s `sort_stable_with` takes its allocator before its comparator, so that the comparator comes last, as in every function of `std::sort`. A call by position passes both; `sort_stable_with<Person>(people, n, .compare = by_name)` leaves the allocator to its default. Cove has no overloading (spec 8.1), so without names that call needs a second function.

**Cost.** None when the program runs: the C call is the positional one, each default in its place. A parameter's name becomes part of the function's API, so renaming one can break its callers; the editor's rename edits the calls that name it.

**Not chosen.**

- `name: value`, as in C3, Swift and Kotlin: `.name = value` reads like C's designators, `(struct P){ .x = 1 }`, which give a member its value the same way.
- `name = value`: it is C's assignment, and a call's argument may be one.
- Named arguments in any order, as C#, Kotlin and Python allow: the declared order keeps each call readable against the declaration, and Cove can allow any order later without changing a valid program.
- Names for C functions: their names come from whichever declaration is read, may differ between declarations, and are reserved names in glibc's headers, such as `__restrict __format`.
- Names through function pointers: a pointer's type carries no names, as Swift's SE-0111 took argument labels out of function types.
- A mark that keeps parameters positional-only, as Python's `/`: no need has appeared.
- Requiring a trait impl's functions to keep their trait's parameter names: a call of the impl's function names the trait's parameters instead, so the impl keeps its own names.
- An options struct with field defaults, as in Zig: a type per function, and a brace list at every call.
