# Modules

A file is a module, named by its path, and what it declares is visible to the files that import it. Rules: [spec 2](../spec/2-modules.md).

```cove
// shapes.cove
struct Rect {
    float w;
    float h;
}

static float sq(float x) {
    return x * x;
}

float area(Rect *r) {
    return r->w * r->h;
}
```
```c
// generated C, abridged
static float shapes__sq(float x) {
    return x * x;
}
float shapes__area(struct shapes__Rect *r) {
    return r->w * r->h;
}
```

**Why.** C has one global namespace, so libraries prefix every name by hand (`png_`, `SDL_`) and repeat each declaration in a header. A module is the prefix made by the compiler: `area` in `shapes` is `shapes__area`, and the header is generated. `static` keeps its C meaning, a name visible in its file only.

A name that starts with `_` is internal by convention, as in C++'s standard library headers and in Python. It stays exported, since a copy of an `inline` or generic function in another module may call it. But `*` does not bring it, and completion offers it only in its own file. Names declared in Cove may not contain `__`, so a mangled name never clashes with a name you wrote.

A module can pass another module, or some of its names, on with an export line ([Export lines](export-lines.md)). That is how `std::io` offers a few `stdio.h` names without a wrapper for each. `import m { * };` makes a module's names unqualified for a file that uses it throughout. Its names yield to the file's own declarations and listed names. Two of its names that collide are an error only where they are used, so a module that adds an export does not break the files that import it with `*`.

The C compiler would report a clash of C names at a line of a generated header, which the developer never wrote. So Cove checks the C names it prints before the C compiler sees them, and reports these clashes:

- two Cove declarations, copies or instances that print one name: `Box<int *>` and `Box<struct int_ptr>` both print `main__Box__int_ptr`, and C would take the first definition for both;
- a C declaration that conflicts with an `[[export]]` name;
- a macro that would replace one.

Whether two declarations of a name fit is C's rule, with compatible types, kinds and linkage, so libclang answers it. libclang reads, after the module's C file, a declaration that stands for Cove's:

```cove
import c "stdio.h";

[[export("puts")]] double shout(double x) {
    return x;
}
```
```c
// generated C, abridged: stdio.h declares int puts(const char *)
double puts(double x);
```

Cove reports that as `the C name 'puts' of function 'shout' clashes with the C of module 'main': libclang reports "conflicting types for 'puts'"`, at `shout`. A declaration that fits passes. Its module's header then leaves it to the C file's declaration, so `-Wredundant-decls` stays quiet, unless Cove's declaration carries an attribute C's may lack, which importers' calls need. A `static` C declaration of the name is an error: Cove's declaration after it would take its internal linkage, which C reports only at the link or not at all. A header declaration that would repeat a type definition, or name a static the header does not declare, is an error for the same reason.

**Cost.** None at run time: the prefix is in the symbol name. Each module is one more `.c` file, which a project compiles only when it changed. A module with nothing to compile gets none.

A file-scope `constexpr` object that names only types and constants is defined in its import cycle's types header. So any declaration may use it wherever it stands, and changing one recompiles the modules that include that header. One that names a variable, as `sizeof(table)` does, is defined among its `.c`'s declarations, after the variable. It too may be used above its definition, but in no type definition.

`*` is resolved by the compiler and changes no generated C. The check of C names asks libclang one question per module for each declaration whose C name some C file of the program declares. A program without `[[export]]` names of C declarations never asks such a question. The answers are cached with the answers to the macro questions.

**Not chosen.**

- Forbidding import cycles: the compiler collects every module's declarations before it reads any file-scope expression or function body. So modules that use each other, and declarations that use later ones, need no forward declarations ([spec 2.3](../spec/2-modules.md#23-namespace-and-cycles)).
- A `from m import n` form: the brace list on `import` already selects and renames names, `import m { n as z };`.
- Holding `*` to a list's rules, where every clash is an error at the import: a new export in a module would then break every file that imports the module with `*` and declares or imports that name. Such a file would break whether it uses the name or not.
- The later import winning, as in Python: which declaration a name reaches would depend on the order of the imports.
- Comparing a Cove declaration with C's by Cove's type equality: Cove's type equality treats an unknown type as matching and keeps no compatibility of an enum with its underlying type. It would answer wrongly one way or the other; libclang knows C's rules.
- Printing an own macro with the C names of the Cove declarations it spells: C looks a macro's names up where it expands. So the rewrite would change the macro's meaning where a local of that name is in scope, and would change the text the developer wrote.
- Every constant in the types header: `sizeof(table) / sizeof(table[0])`, C's way of writing an array's length, needs `table`'s definition first. The types header comes before that definition.
- An error for a constant that names a variable used above its definition: the `.c` declares its statics ahead of all its definitions. So even a static sized by such a constant below it would have been an error.
- An exported `constexpr` defined in each importer through its module's header: the header has no includes of the module's imports and declares in source order. So an initializer that names another module's constant would not compile. A file-scope `constexpr` has internal linkage in C (C23 6.2.2), so it is `static` in Cove too. An enumerator gives other modules a constant.
- Letting a copy use its module's `static` names, as Rust's and Zig's generics do: each such static would need external linkage. An `inline` one would also need a copy in the header, found by following what every copied body reaches. Types and impl functions, which cannot be `static`, would still need another way.
- A `detail` submodule for each module's internals, as C++ libraries keep: an impl function cannot move out of its type's module. Each submodule is also one more header context to read.
