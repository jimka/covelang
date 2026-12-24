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

libclang already expands the module's C file with the build's flags, so Cove asks it. Cove calls the macro with one undeclared marker per argument, and C reports a marker where it looks it up as a value or a type. Cove also declares the markers as values or types of structs of their own. That makes C report a member name looked up in another argument. The call stands as a statement and as an initializer, since C reads a brace list with designators only there.

So `lenght` in `MAX(lenght, 0)` is an error. Cove checks `b` in `offsetof(struct Pair, b)` against the struct's members, and prints it as written, although the module has a variable `b`. `NAME(any tokens at all)` is valid, as in C. The preprocessor, not Cove's grammar, decides what an argument is. So the count follows C23, and `F()` passes one empty argument.

A function-like macro's name in an argument expands only where the call's expansion puts `(` after it, and what the macro and its other arguments do with it decides that. So Cove asks the preprocessor. It stringizes the call as the backend prints it, after type checking, in a `_Static_assert` that fails. It does so again once per such name, with its token replaced by an alias: a function-like macro that expands to a marker and the call of the name. It reads the expansions from libclang's messages. A copy that C does not call stays the alias, a name. Each copy that C calls leaves the marker, followed by what the macro made of the call.

So `APPLY(TWICE, 3)` with `#define APPLY(f, x) f(x)` is valid, and `ID(TWICE)` with `#define ID(x) x` is an error, as C leaves `TWICE` unexpanded there. That holds also where another argument decides, as `CALL3` in `APPLY(CALL3, TWICE)`, or gives the `(`, as `PAREN3` in `JOIN(TWICE, PAREN3)`. Where the alias changes the rest of the expansion, as a `##` may, Cove says that it cannot tell. So it does for a local or a member where the name and `(` follow the marker: C left the call as it is inside the macro's own expansion, or the macro's expansion starts with its own call. C calls the name either way, so any other name there is the declaration it names. Each call in the question stands at the same line, so `__LINE__` expands alike in each, while `__COUNTER__` counts on, and a macro that expands it gets the warning.

A name that a macro replaces was a C compiler error or a silent change of meaning. The module's C file says which macros it sees, so Cove reports it. The C files of other modules are not the module's to check, so the generated C undefines their macros around its text instead.

**Cost.** One question per macro and shape a module's C file calls, kept in the answers cache ([The C header cache](../build/compiling.md#the-c-header-cache)); nothing for a macro no code calls. A call whose arguments hold a function-like macro's name asks one more question, a line for the call and one per such name, once per printed copy of it, cached by its text. The guards are a few pragma lines, only where a name of the module's text is a macro in some other C file of the program.

**Not chosen.**

- Reading roles from the expansion's text: it repeats C's grammar by guessing from neighbouring tokens.
- libclang's cursors over declared markers: a reference is lost where the expansion is invalid with the marker's declaration. And libclang gives no record of how a name was looked up, so Cove reads its diagnostics, whose texts are libclang 20's.
- Stand-in macros for the arguments, which model what the preprocessor does with each argument's written tokens: another argument that is a macro, or expands to `(`, decides too, and each such case needed a rule of its own (2026-12-23).
- An object-like stand-in that puts a marker before each copy of the name: the marker shows where a copy starts, not what C made of it. An empty expansion followed by the name read as a name, and an expansion that starts with a longer name as a paste (2026-12-23).
- Asking about the call as written: a Cove declaration's name is its C name in the generated C, so a macro of the written name expanded in the question and not in C (2026-12-23).
- Asking while parsing, with the call spelled as the parser expects the backend to print it: the backend rewrites a value argument by its types after checking, so `FA(TWICE, ps?.a ?? 0)` was a false error and `FA(halve, ps?.a ?? 0)` with a local `halve` passed (2026-12-23).
- Defining `__COUNTER__` as 0 in the question: a value pasted into a name could change what C calls (2026-12-23).
- Counting arguments from Cove's parse: it loses empty arguments and splits at no comma inside braces, as the preprocessor does.
- Renaming colliding locals in the generated C: it silences what should be reported, and debuggers would show other names.
- A role probe per function-like macro in the parse that types object-like macros: it took 8.3 s of a cold check of std of 29 s, for 2,700 macros of which std calls 28 (2026-12-22).
