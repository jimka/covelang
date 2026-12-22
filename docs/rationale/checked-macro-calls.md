# Checked macro calls

Cove checks a call of a function-like macro as it checks a function call. It counts the arguments as the C preprocessor splits them, and reads each one by how the macro's expansion uses it. A name that a macro of the module's C file would replace in the generated C is an error. The text of a module keeps its meaning in the C of other modules that includes it. Rules: [spec 2.4](../spec/2-modules.md#24-c-headers-and-the-preprocessor).

```cove
// in module pair
import std::libc::stddef;

struct Pair {
    int a;
    int b;
}

int b = 0;

unsigned long where() {
    return offsetof(struct Pair, b);
}
```
```c
// generated C, abridged, in module pair
int pair__b = 0;

unsigned long pair__where(void) {
    return offsetof(struct pair__Pair, b);
}
```

Take a module whose C file has no `limit` macro. Cove prints `inline int scaled(int limit)` into its header with the macro undefined around it, for a module whose C file defines one. [Macros by place](macros-by-place.md) also defines again a macro that the module has, where the C file of another module defines it otherwise. The header holds:

```c
#pragma push_macro("limit")
#undef limit
int lib__scaled(int limit);
#pragma pop_macro("limit")
```

**Why.** Only a macro's expansion says what its arguments are:

- a value in `MAX(a, b)`;
- a type in `va_arg(ap, T)`;
- a member name in `offsetof(T, m)`;
- or tokens it stringizes, pastes or drops.

libclang already expands the module's C file with the build's flags, so Cove asks it. Cove calls the macro with one undeclared marker per argument, and C reports a marker where it looks it up as a value or a type. Cove also declares the markers as values or types of structs of their own. That makes C report a member name looked up in another argument.

So `lenght` in `MAX(lenght, 0)` is an error. Cove checks `b` in `offsetof(struct Pair, b)` against the struct's members, and prints it as written, although the module has a variable `b`. `NAME(any tokens at all)` is valid, as in C. The preprocessor, not Cove's grammar, decides what an argument is. So the count follows C23, and `F()` passes one empty argument.

A name that a macro replaces was a C compiler error or a silent change of meaning. The module's C file says which macros it sees, so Cove reports it. The C files of other modules are not the module's to check, so the generated C undefines their macros around its text instead.

**Cost.** One question per macro and shape a module's C file calls, kept in the answers cache ([The C header cache](../build/compiling.md#the-c-header-cache)); nothing for a macro no code calls. The guards are a few pragma lines, only where a name of the module's text is a macro in some other C file of the program.

**Not chosen.**

- Reading roles from the expansion's text: it repeats C's grammar by guessing from neighbouring tokens.
- libclang's cursors over declared markers: a reference is lost where the expansion is invalid with the marker's declaration. And libclang gives no record of how a name was looked up, so Cove reads its diagnostics, whose texts are libclang 20's.
- Counting arguments from Cove's parse: it loses empty arguments and splits at no comma inside braces, as the preprocessor does.
- Renaming colliding locals in the generated C: it silences what should be reported, and debuggers would show other names.
- A role probe per function-like macro in the parse that types object-like macros: it took 8.3 s of a cold check of std of 29 s, for 2,700 macros of which std calls 28 (2026-12-22).
