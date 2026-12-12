# Cove Design Rationale

This document explains why Cove's features are shaped as they are. For each feature it says what the feature does, the C problem it answers, the C it lowers to and what it costs. [The specification](spec.md) holds the rules, and each section links the rules it explains. To learn the language, read [the tour](tour.md).

## Principles

- **Every feature lowers to C you could write by hand.** Cove is sugar over C23, so a reader can open the generated C and see what a feature does. Nothing in it needs a Cove library at run time.
- **No runtime and no hidden allocation.** A method call is a function call, a module is a name prefix, and several return values are a struct. Nothing is allocated, boxed or looked up behind your back.
- **The same ABI and layout as C.** A Cove struct is a C struct, so C code can read it, and Cove code can use any C library through its header, without a wrapper or a binding generator.
- **A fixed list of C.** A Cove file holds the C that spec 7.1 lists. Every other form is an error that names the form to write ([spec 7.1](spec/7-1-supported-c.md)), and [From C to Cove](from-c.md#c-that-cove-rejects) lists them.
- **You pay only for what you use.** A feature you do not write costs nothing, in run time or in code size. A library module you do not import adds nothing to the build.

Compiling to C, instead of to machine code, gives Cove three things. Any C compiler's optimizer works on the result, so the code is as fast as the C compiler makes it. `#line` directives point debuggers and compiler errors back at the `.cove` source. And there is no new toolchain to trust: clang builds the output, and your build system can too ([From C to Cove](from-c.md#adopting-cove-file-by-file)).

## Modules

A file is a module, named by its path, and what it declares is visible to the files that import it. Rules: [spec 2](spec/2-modules.md).

```cove
// shapes.cove
struct Rect { float w; float h; }

static float sq(float x) { return x * x; }

float area(Rect *r) { return r->w * r->h; }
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

A module can pass another module, or some of its names, on with an export line ([Export lines](#export-lines)). That is how `std::io` offers a few `stdio.h` names without a wrapper for each. `import m { * };` makes a module's names unqualified for a file that uses it throughout. Its names yield to the file's own declarations and listed names. Two of its names that collide are an error only where they are used, so a module that adds an export does not break the files that import it with `*`.

The C compiler would report a clash of C names at a line of a generated header, which the developer never wrote. So Cove checks the C names it prints before the C compiler sees them, and reports these clashes:

- two Cove declarations, copies or instances that print one name: `Box<int *>` and `Box<struct int_ptr>` both print `main__Box__int_ptr`, and C would take the first definition for both;
- a C declaration that conflicts with an `[[export]]` name;
- a macro that would replace one.

Whether two declarations of a name fit is C's rule, with compatible types, kinds and linkage, so libclang answers it. libclang reads, after the module's C file, a declaration that stands for Cove's:

```cove
import c "stdio.h";

[[export("puts")]] double shout(double x) { return x; }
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

- Forbidding import cycles: the compiler collects every module's declarations before it reads any file-scope expression or function body. So modules that use each other, and declarations that use later ones, need no forward declarations ([spec 2.3](spec/2-modules.md#23-namespace-and-cycles)).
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

## Export lines

A file's import lines say what it uses. Its export lines, after the imports, say what it passes on to the files that import it: a module whole, a C header, or names. A module's `import c` headers are its own until an export line passes them on. Rules: [spec 2.2](spec/2-modules.md#22-visibility).

```cove
// streams.cove
import std::libc::io { FILE, stdout, EOF };
export { FILE, stdout, EOF };

int put(FILE *out, char c) { return fputc(c, out) == EOF ? -1 : 0; }
```
```c
// generated C of a module that imports streams and calls streams::put(stdout, 'x'), abridged:
// its types header still includes stdio.h, through std::libc::io's
#include "streams.types.cove.h"
int streams__put(FILE *out, char c);
    return streams__put(stdout, 'x');
```

**Why.** One `export import` statement had two meanings. A reader could not tell from an import line whether the module used the names it listed or offered them. With export lines, the import section reads as the module's needs and the export lines as its offer. A wrapper module keeps its header's names to itself. So a module that wraps `stdio.h` behind a readable API, as `std::io` does, does not hand every `stdio.h` name to its users. A binding module says in one more line that it passes its header on. An export line names a module by its full path, so the same line means the same module in every file, whatever name its import binds.

**Cost.** None at run time: export lines change which names a module sees, not what the generated C does. Privacy concerns names only. So an importer's generated C still includes the header, and the header's macros and tags apply there. A wrapper may also return a header's type that it does not pass on, and an importer holds such a value with `auto`. A binding module is two lines, its `import c` line and its `export c` line. A module that imports something only to pass it on writes its path twice.

**Not chosen.**

- `export import` in one line: one statement with two meanings. That is the form export lines replace, and it is now an error that gives the lines to write.
- Export lines that import, as Rust's `pub use`: they would be a second source of the module graph and of `link`. It would also be an open question whether the exporting module sees what it exports.
- Exporting by the import's binding, as Haskell's `module N` export: the same line would name a different module in each file that binds `N` to another.
- Renaming on the export line: importers reach a name by its own name, as everywhere else.
- Hiding a private header from importers' generated C: they need its types and macros for the wrapper's types and inline functions.

## Methods and impl blocks

An `impl` block attaches functions to a struct, and `x.m()` calls them. Inside a method, `self` is a pointer to the receiver. Rules: [spec 3](spec/3-impl-blocks-and-traits.md).

```cove
// meters.cove
struct Meter { int ticks; }

impl Meter {
    void tick() { self.ticks++; }
}

int main() {
    Meter m = {};
    m.tick();
}
```
```c
// generated C, abridged
void meters__Meter__tick(struct meters__Meter *self) {
    self->ticks++;
}
int main(void) {
    struct meters__Meter m = {};
    meters__Meter__tick(&m);
}
```

**Why.** C code that works on a struct already looks like methods, with a `Meter_tick(Meter *self)` prefix and a hand-written `self`. An impl block gives that convention one spelling, without a class. The struct stays a plain struct, and a method is a function whose first parameter the compiler adds. Because `self` is always a pointer, a method can change the receiver, as the C version would. Inside an impl, `static` means "no `self`", for a function called on the type (`Meter::new()`), since a function with a receiver is the common case.

**Cost.** None. A method call is a call of an ordinary function with the receiver's address first. When the receiver is not an lvalue, the compiler passes the address of a copy.

**Not chosen.**

- Calling methods with `->` too: for now `->` keeps its C meaning, so `p->m()` is an error that suggests `p.m()`.

## Const methods

A method declared with `const` after its parameter list only reads its receiver: its `self` is a pointer to `const`, so it can be called on a `const` value. Rules: [spec 3.1](spec/3-impl-blocks-and-traits.md#31-methods-and-static-functions).

```cove
// gauge.cove
struct Gauge { int level; }

impl Gauge {
    int read() const { return self.level; }
    void fill() { self.level++; }
}

int peek(const Gauge *g) { return g.read(); }
```
```c
// generated C, abridged
int gauge__Gauge__read(const struct gauge__Gauge *self) {
    return self->level;
}
void gauge__Gauge__fill(struct gauge__Gauge *self) {
    self->level++;
}
int gauge__peek(const struct gauge__Gauge *g) {
    return gauge__Gauge__read(g);
}
```

**Why.** C marks a function that only reads a struct with `const struct T *`, and C APIs hand out pointers to `const`. A method whose `self` could never be `const` could not be called on them without a C warning. C++'s spelling puts `const` where the generated `self` would be written. It leaves every method that changes its receiver as it was, and needs no new keyword. Calling a method that is not const on a `const` receiver is a Cove error that names the method, rather than a C warning about the generated call. The operator traits' functions are const, so `a < b` works on `const` structs and passes both operands by address.

**Cost.** None: the `const` appears in the generated prototype and nowhere else.

**Not chosen.**

- Const by default, with a mark on methods that change `self`: see [What Cove leaves out](#what-cove-leaves-out-for-now).
- Writing `self` out, `int read(const self)`: every method would have one parameter with a syntax of its own.
- Inferring constness from the body: a method's signature would change with its body, and a trait could not state it.
- Overloading on constness, as C++ allows: a name is one function per type in Cove.

## Traits

A trait names functions that a type promises to provide, and an `impl Trait for Type` supplies them. Rules: [spec 3.3](spec/3-impl-blocks-and-traits.md#33-traits).

```cove
// speaker.cove
trait Speak { int volume(); }

struct Dog { int bark; }

impl Speak for Dog {
    int volume() { return self.bark; }
}

int loud(Dog *d) { return d.volume(); }
```
```c
// generated C, abridged
int speaker__Dog__speaker__Speak__volume(struct speaker__Dog *self) {
    return self->bark;
}
int speaker__loud(struct speaker__Dog *d) {
    return speaker__Dog__speaker__Speak__volume(d);
}
```

**Why.** A trait is a contract the compiler checks. The impl defines exactly the functions the trait declares, with the declared types, and `Self` names the implementing type. The orphan rule keeps traits predictable: an impl of a trait for a type must be in the module of the trait or of the type. So two libraries cannot give the same type conflicting implementations. A C struct, a built-in type or a pointer type belongs to no module, so any module may implement a trait for one. The program may hold only one impl of each trait for such a type. Two libraries that implement one trait for `int` cannot be linked together, which the compiler reports. Inherent impls have no such rule, so any module can add methods to a type, as an extension method.

**Cost.** None: a trait call resolves at compile time to one direct call. A trait is not a type, so there is no table of function pointers and no indirect call.

**Not chosen.**

- Trait objects (`dyn Trait`): a call through one is dynamic dispatch, which v0 leaves out ([spec 1](spec.md#1-overview)).

## Dot through pointers

`.` works on a value and on a pointer to it, at any depth of pointers. `->` keeps its C meaning. Rules: [spec 4](spec/4-member-access-and-auto-deref.md).

```cove
// pointers.cove
struct Node { int value; struct Node *next; }

int second(Node **head) {
    return head.next.value;
}
```
```c
// generated C, abridged
int pointers__second(struct pointers__Node **head) {
    return (*head)->next->value;
}
```

**Why.** In C the operator you write depends on whether you hold a value or a pointer. Changing a variable's type then means rewriting every access to it. The compiler knows the type, so it can pick `.` or `->` for you. That also lets `self.x` in a method read like `v.x` on a value. Any depth works because C code often has `Node **`. A rule that stopped at one level would give you an error message for something the compiler can see how to fix. The type `.` reads is the one C gives the operand, so `?:` and `_Generic` are typed as C types them. `c ? p : NULL` is `p`'s type because `NULL` is a null pointer constant, which the C compiler itself tells for a macro. A `_Generic` selection is the association C selects, and an lvalue when that one is.

**Cost.** None. The generated C has the `*` and `->` you would have written.

**Not chosen.**

- Letting an array decay for `.`, so that `arr.x` means `arr[0].x`: a future `arr.m()` should mean a method on the array, not on its first element, so `arr.x` is an error.
- Counting any `void *` branch of `?:` as `NULL`, and any integer as a null pointer: `(c ? p : vp).x` would print `->x` on a `void *`, which only the C compiler would report.
- Refusing a method call on a `_Generic` selection: with the selection known, a selected lvalue passes its address and anything else is copied, like any receiver.
- A null check on each dereference: it would add code C does not have. So `p.x` on a null `p` is undefined behaviour, as `p->x` is ([spec 4.3](spec/4-member-access-and-auto-deref.md#43-null-pointers)). `?.` adds the checks where you ask for them ([Null-safe access](#null-safe-access)).

## Null-safe access

`p?.m` is `.` that tests each pointer it goes through, and `a ?? b` gives `b` when the pointer `a` is null. Rules: [spec 4.4](spec/4-member-access-and-auto-deref.md#44-null-safe-access).

```cove
// config.cove
struct Limits { int max; }
struct Config { Limits *limits; }

int max_of(Config *cfg) {
    return cfg?.limits?.max ?? 64;
}
```
```c
// generated C, abridged
int config__max_of(struct config__Config *cfg) {
    { [[maybe_unused]] typeof_unqual(cfg) cove_n6_15_1__; [[maybe_unused]] typeof_unqual(cove_n6_15_1__->limits) cove_n6_23_1__; return ((cove_n6_15_1__ = cfg) && (cove_n6_23_1__ = cove_n6_15_1__->limits) ? cove_n6_23_1__->max : 64);
    }
}
```

**Why.** Following pointers that may be null is everyday C: a configuration with optional parts, a list whose next node may be missing, a lookup that may fail. The C repeats each step: `cfg && cfg->limits ? cfg->limits->max : 64`. A step that is a call either runs twice or needs a variable declared before the statement. `?.` says once where a null pointer is expected, and `??` gives the default. Both are explicit: `.` still never tests, so code that knows its pointers are valid pays nothing. A chain that ends at an `int` has no `int` to give when a test fails. So it takes `?? default`, or `&` for an address, which can be null.

**Cost.** The tests you would write by hand, and one temporary per tested value, which the C compiler keeps in a register. Each operand runs once. The generated C needs C23 `typeof_unqual`, which clang 20 has.

**Not chosen.**

- Giving the address of a value that is not a pointer without `&`, so that `int *n = p?.count;` works: the chain's type would change from `int` to `int *` without the code saying so. `&p?.count` says it.
- `?.` on a struct value: a value is never null, so there is nothing to test.
- Testing at `.` too, or only the first level: `.` keeps C's meaning of no checks. `?.` tests every level auto-deref passes, so `pp?.x` on a `Node **` is safe at both levels.
- GNU C's `a ?: b` or statement expressions `({ … })` in the generated C: they are not standard C23. A temporary declared before the statement and the standard `?:` give the same evaluation.
- `??=`: left open ([spec 9](spec/9-open-questions.md)).

## Composition

`compose T name;` in a struct makes it contain a `T` whose members and methods can be used on the outer struct directly. Rules: [spec 5](spec/5-composition.md).

```cove
// composed.cove
struct Shape { float x; float y; }

impl Shape { float norm1() { return self.x + self.y; } }

struct Circle { compose Shape base; float r; }

float reach(Circle *c) {
    return c.x + c.norm1();
}
```
```c
// generated C, abridged
float composed__Shape__norm1(struct composed__Shape *self) {
    return self->x + self->y;
}
float composed__reach(struct composed__Circle *c) {
    return c->base.x + composed__Shape__norm1(&c->base);
}
```

**Why.** C programs share fields by putting a common struct first or inside another, and then write `c->base.x` everywhere. Composition keeps that layout, so C code sees an ordinary member, and lets the compiler write the path. It follows Go's embedding: the shallowest member wins, and a clash at the same depth is an error only where it is used. So adding a field deep in a library breaks only code that uses a name that now clashes. A field added at a shallower depth, though, changes what a name reaches.

**Cost.** None: the layout and the generated code are what you would write by hand. The path is printed in full.

**Not chosen.**

- No overriding: a promoted method is the composed struct's own, and its `self` is the composed field. Overriding would need dispatch.

## Must-use results

A call that ignores a result gives a warning. Cast to `void`, or mark the function `[[discardable]]`, when ignoring it is right. Rules: [spec 6.1](spec/6-return-values.md#61-must-use-results).

```cove
// in results.cove
int parse(const char *s);

int main() {
    parse("42");          // warning: result of parse() is unused
    int n = parse("42");  // fine
    (void)parse("42");    // fine: discarded on purpose
    return n;
}
```
```c
// generated C, abridged
int main(void) {
    int n = results__parse("42");
    (void)results__parse("42");
    return n;
}
```

**Why.** The commonest silent bug in C is a dropped error code. Making the result matter by default turns it into a diagnostic. Functions that return something only for chaining, or whose result is rarely useful, say so with `[[discardable]]`. Functions from C headers are exempt unless the header marks them `[[nodiscard]]` or `warn_unused_result`, so `printf` and `memcpy` stay quiet.

**Cost.** None in the output: the generated C is the same with or without the warning. Build with `-Werror` to make the warning an error.

**Not chosen.**

- Checking calls through function pointers: the property belongs to the function, not to its type, as with `[[nodiscard]]` in C ([spec 6.1](spec/6-return-values.md#61-must-use-results)).

## Multiple return values

A function can list several result types, `(int, int) divmod(…)`, and a caller takes them apart with `int q, int r = divmod(…);`. Rules: [spec 6.2](spec/6-return-values.md#62-multiple-return-values).

```cove
// pairs.cove
(int, int) divmod(int a, int b) {
    return a / b, a % b;
}

int main() {
    int q, int r = divmod(7, 2);
    return q + r - 4;
}
```
```c
// generated C, abridged
struct pairs__divmod__ret { int _0; int _1; };
struct pairs__divmod__ret pairs__divmod(int a, int b) {
    { int cove_v0__ = a / b; int cove_v1__ = a % b; return (struct pairs__divmod__ret){ cove_v0__, cove_v1__ }; }
}
int main(void) {
    auto cove_r7_5__ = pairs__divmod(7, 2); int q = cove_r7_5__._0; int r = cove_r7_5__._1;
    return q + r - 4;
}
```

**Why.** C returns one value, so a second one goes through an out-parameter. The call site then no longer says what is an input and what is an output. A struct return is the C way to return two values. A small one is passed in registers on common ABIs, and a large one through a hidden pointer, as in hand-written C. Cove writes that struct for you and takes it apart at the call. Each function gets a struct of its own, so there is no shared tuple type to name, and C code can call the function and read `_0` and `_1`. The temporaries convert each value to its declared type, so the meaning is C23's own ([spec 7.4](spec/7-4-lowering.md)).

Generic functions and the functions of generic impls may return several values too, each copy through a struct of its own. So a container's growth path can take and return its buffer and capacity as values: `(T *, size_t) grow<T>(T *data, size_t cap)`. The C compiler keeps those values in registers on common ABIs. A function that takes the container's address instead makes the C compiler keep them in memory.

**Cost.** One struct return, as in hand-written C, and no allocation. The generated C needs `auto`, from C23, which clang 20 has.

**Not chosen.**

- A shared struct per list of types, a tuple type: it needs a registry and an encoding of the element types in a tag name. Sharing matters only where tuple values flow between functions, which Cove does not allow.
- For a generic function, one struct named after the generic, its element types spelled per copy: two copies in one translation unit would define one tag twice with different members, so each copy names its struct after itself.

## Deferred statements

`defer free(p);` runs `free(p)` when the block is left, however it is left. Rules: [spec 7.12](spec/7-12-deferred-statements.md).

```cove
// cleanup.cove
import std::libc;

long sum_squares(int n) {
    long *squares = malloc(sizeof(long) * (size_t)n);

    if (squares == nullptr) {
        return -1;
    }

    defer free(squares);

    long total = 0;

    for (int i = 0; i < n; i++) {
        squares[i] = (long)i * i;
        total += squares[i];
    }

    return total;
}
```
```c
// generated C, abridged
long cleanup__sum_squares(int n) {
    long *squares = malloc(sizeof(long) * (size_t)n);
    if (squares == nullptr) {
        return -1;
    }
    long total = 0;
    for (int i = 0; i < n; i++) {
        squares[i] = (long)i * i;
        total += squares[i];
    }
    { long cove_r__ = total;
        free(squares);
        return cove_r__;
    }
}
```

**Why.** Each acquisition in C needs its release on every way out: a `free` before each `return`, or a `goto cleanup` ladder whose labels must stay in the reverse order of the acquisitions. `defer` writes the release once, next to the acquisition, and the compiler puts it at every exit. It is block-scoped as in the C TS. So a `defer` in a loop body runs on each iteration, and the copies are fixed at compile time.

**Cost.** None at run time beyond the deferred statements themselves, which run where hand-written C would run them. There is no flag and no list. Code size grows with each exit that runs a copy, so a long deferred statement belongs in a function.

**Not chosen.**

- Go's function-scoped `defer`: a `defer` in a loop would need a run-time list.
- `[[gnu::cleanup(f)]]`: one function on one variable, and not standard C.
- A goto-cleanup chain in the generated C: a `defer` reached only on some paths needs a run-time flag.
- Printing C2y's `_Defer`: clang 20 lacks it.
- Renaming later declarations instead of rejecting them: it would change the C names a debugger shows, and could not rename a C function such as `free` hidden by a local.
- Labels inside a deferred statement: each copy would repeat them.
- `errdefer`: left open ([spec 9](spec/9-open-questions.md)).

## C headers

`import c "stdio.h";` reads a C header. Cove then knows its functions, types and macros, and can attach methods to its structs. Rules: [spec 2.4](spec/2-modules.md#24-c-headers-and-the-preprocessor), [spec 3.7](spec/3-impl-blocks-and-traits.md#37-impls-on-c-structs).

```cove
// clib.cove
import c "stdio.h";

impl FILE {
    void line(const char *text) { fputs(text, self); fputc('\n', self); }
}

int main() {
    stdout.line("hi");
}
```
```c
// generated C, abridged
void clib__FILE__line(FILE *self, const char *text) {
    fputs(text, self);
    fputc('\n', self);
}
int main(void) {
    clib__FILE__line(stdout, "hi");
}
```

**Why.** The point of Cove is that C libraries keep working, so a header has to be usable as it is. Cove reads it with libclang and the C compiler's flags, instead of guessing from the text. That gives the types that `.` and must-use need. A macro that stands for a value has that value's type, so `stdout.x` is `stdout->x`.

In your own modules, a header makes visible only what it declares, not what it includes: `stdio.h` does not bring `size_t`. So the imports of a file say what it uses. `c_visibility = "transitive"` gives C's meaning back. Every `#include` counts, also one that an include guard skips. So what a header makes visible does not depend on which module included a shared sub-header first. A header may repeat a declaration under its own `#if`, as glibc repeats `off_t`, and that makes the declaration visible too. Cove reads such a header once more alone, so what a header makes visible does not depend on what was read before it.

The generated C of each module holds its own C file only: the headers of its imports at any depth, and its own headers. So the macros of a header reach only the modules that import it, and what Cove reads for a module is exactly what the C compiler sees for it. A name or tag in that C that the module cannot see still works, typed, with a warning that says which module to import.

Cove keeps what libclang reports, so no later decision guesses from text. Each C name records what it is: a variable, a function, a constant or a macro. So `first_pair.swap()` on a header's global passes `&first_pair`. A macro whose expansion C can take the address of, such as `#define FIRST (g_pairs[0])`, is passed by address too; a probe beside its type probe answers that. Cove asks clang whether a mocked C function returns, by a call of it that ends a function returning a value. It asks because the function's attributes reach libclang in several spellings, and `[[gnu::noreturn]]` in none.

A type that Cove does not model keeps its C spelling, so a question can write a stand-in of `_Float16`. The macro of a `-D` flag is a line of the C file that libclang reads, so Cove types and checks it like a header's macro. A tag has one record per definition. So two headers may define `struct node` differently, and a module whose C file only declares the tag finds it incomplete, as its C does.

**Cost.** Reading headers is compile time: about 37 ms for `std::libc` in plan `cold-header-reads`'s measurements (2026-11-19, libclang 18, WSL2 on 10 cores). A cache keeps the result, and the next build reads the cache instead. Each distinct module C file is one more parse when the cache cannot be used; most modules share one. A type definition is in the types header of its import cycle. So changing it compiles again only the modules whose C includes that header.

The address probe adds a line per object-like macro to the probe parse. Each mocked C function costs one question, kept in the answers cache. With `-D` or `-U` flags, every module has a C file, which the modules without headers share. A file's names are kept once per header line that reaches it. That makes the header cache of `tests/std` 8% larger and its warm check about 2% slower. When the files of a header test another header's macro, Cove parses that header twice more, alone, once a run. That adds about 0.2 s, 1.3%, to a cold `cove check --tests` of `tests/std`; a warm build reads the result from the cache.

**Not chosen.**

- Reading every header of the program as one C file: C libraries declare shared typedefs in several headers under guards. Only the first header read would then declare them, and the modules of the other headers would not see them.
- One types header shared by every module: the C of every module would then see every header and the macros of every header. So a name that a module cannot see would still compile, and a macro of one module's header would replace a name in another module's code.
- Reading `noreturn` from the declaration libclang prints: libclang 18 prints `[[noreturn]]` as `[[_Noreturn]]` and shows `[[gnu::noreturn]]` nowhere.
- One tag per name for the whole program: a module whose C file only declares a tag would use members its C never sees. With two definitions, Cove would have to guess which one.
- Supporting gcc as well: two C implementations answer differently (research/c-oracle.md, §3.3), and every answer would need the build's compiler to confirm it.
- Reading each module's own headers together, without the headers of its imports: every module with the same headers shares one C file. A header read alone answers for every module and C file that includes it, also inside one module, for `export c`.

## Checked names and calls

`cove check` reports a name that nothing declares and a call with the wrong number of arguments. So the editor shows them as you type, rather than the C compiler at the build. Rules: [spec 2.4](spec/2-modules.md#24-c-headers-and-the-preprocessor), [spec 3.4](spec/3-impl-blocks-and-traits.md#34-calls), [spec 7.6](spec/7-6-named-variadic-parameters.md).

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

Each of those is now information Cove has. A file holds no `#include` (spec 7.1). Cove leaves the file's `#if`s to libclang, the front end of the clang that the build compiles with. Cove asks libclang about a name that nothing Cove reads declares, after the module's C file. That compiler is the authority on what C accepts. So `__builtin_expect` and `__func__` stay valid without a list of builtins to keep up to date, and a typo is an error. The argument count comes from the prototype that every call form already has.

**Cost.** A name that no header declares costs one libclang question: a parse of the module's C file with the question after it. Its answer is kept in `cove-c-macros.cache`, so the next check asks nothing. A program whose names Cove all finds never asks.

**Not chosen.**

- A list of the compiler's builtins and predefined names: each release adds some.
- A run of the C compiler per name: a check of a program that uses std would start a process for each builtin std uses.

## Conditional code

libclang, the front end of the C compiler, decides which lines a file's `#if`s keep, before Cove reads the file. Cove reads, checks and prints only those lines. Rules: [spec 2.4](spec/2-modules.md#24-c-headers-and-the-preprocessor).

```cove
// pick.cove
#ifdef FAST
int pick() { return 1; }
#else
int pick() { return 2; }
#endif
```
```c
// generated C, abridged, without -DFAST
int pick__pick(void) {
    return 2;
}
```

**Why.** Cove used to read every line, also the branch the build skips. So the two `pick`s were defined twice, and code that only one build compiles was checked in every build. Which lines a build keeps depends on its compiler and flags (`#ifdef __clang__`, `-DFAST`) and on the macros of its headers. Only that compiler's preprocessor knows them exactly, so Cove asks libclang, which is that preprocessor. Every stage after it sees one file, the one the build compiles, and so does libclang's reading of the file's own lines.

An argument that a macro drops in this build, as `assert` drops its argument under `NDEBUG`, is not compiled either. So a release build does not check `assert(p == self._last)` for a field it no longer declares. Cove reads, once per macro, how the macro's expansion uses each argument, with the other macro probes (Checked macro calls, below).

**Cost.** One parse by libclang, without function bodies, for every module whose own preprocessor lines hold a conditional or an `#error`. Its result is kept in `cove-c-kept.cache` until the file's preprocessor lines, a file they include, the compiler or the flags change. A program with no conditional or `#error` of its own never runs it. When libclang cannot parse the file, the build stops at libclang's errors.

**Not chosen.**

- A run of the C compiler with `-E`: a process for every check, where libclang, the compiler's own front end, gives the same answer.
- Evaluating `#if` in Cove: it repeats the preprocessor and still needs every header's macros.
- Keeping the conditionals in the generated C: an exported `inline` body could then be checked one way, and compiled another way in a module that reads the condition otherwise.

## Macro calls

A call of a function-like macro is what the module's C file makes of it: a type, a statement that declares names, or a value of the type C gives it. Rules: [spec 2.4](spec/2-modules.md#24-c-headers-and-the-preprocessor).

```cove
// with vec.h: struct vec_int { int n; };, #define VEC(T) struct vec_##T and #define FIRST(list) ((list)[0])
import c "vec.h";

int first_size(VEC(int) **lists) {
    VEC(int) *p = FIRST(lists);
    return p.n + FIRST(lists).n;
}
```
```c
// generated C, abridged, in module vec
int vec__first_size(VEC(int) **lists) {
    VEC(int) *p = FIRST(lists);
    return p->n + FIRST(lists)->n;
}
```

**Why.** libclang already preprocesses and types the module's C file. So Cove asks it what a call is, rather than guessing from the macro's tokens. Guessing went wrong: `VEC(int) *p` was read as a product, `DECLARE_COUNTER(hits);` left `hits` undeclared, and `.` on a macro's result could not auto-deref. A call that names a type is printed as written, since its arguments are C tokens that C pastes, as in `struct vec_##T`.

In a statement that declares, only the argument that spells a declared name is C tokens, as the role probes read it, since C looks up nothing in a name it declares. The other arguments are values. So `helper()` in `DECLARE_INIT(y, helper())` is the Cove function, lowered, and a typo there is an error. A value's type depends on the arguments. So each argument stands for a value of its Cove type, with a Cove struct defined as Cove prints it.

Where C cannot type a call that way, its type carries C's reason. Wherever a decision needs that type, a warning says that Cove cannot tell the type, and why, rather than printing a guess. Every other type that Cove cannot tell carries its own reason the same way: a C type it does not model as `_Float16`, a name only the C compiler knows, or an enum whose underlying type it cannot ask. What an operator computes from such a type passes the reason on, so one cause gets one warning. It is a warning, not an error, since C judges the code Cove prints there. An `[[exact]]` argument is an error, as its promise is one that C does not check.

**Cost.** One parse of a module's C file per new question, with a precompiled preamble, so that the next question about that file costs less. The answers are kept in `cove-c-macros.cache` until the module's list of headers changes, or a header that its C file reads changes. A macro whose replacement is one parenthesized group, as `MAX` and `assert`, is never asked about as a type. A statement's value is not asked for.

**Not chosen.**

- Expanding macros in Cove from their tokens: it repeats the preprocessor and meets the C library's reserved internals.
- Reading the types from the generated C after it is printed: printing needs them, for `.` and `->`.
- Lowering a type call's arguments as Cove: `VEC(Point)` would print `VEC(struct main__Point)`, which pastes to `struct vec_struct main__Point`.

## Checked macro calls

Cove checks a call of a function-like macro as it checks a function call. It counts the arguments as the C preprocessor splits them, and reads each one by how the macro's expansion uses it. A name that a macro of the module's C file would replace in the generated C is an error. The text of a module keeps its meaning in the C of other modules that includes it. Rules: [spec 2.4](spec/2-modules.md#24-c-headers-and-the-preprocessor).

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

Take a module whose C file has no `limit` macro. Cove prints `inline int scaled(int limit)` into its header with the macro undefined around it, for a module whose C file defines one. Macros by place, below, also defines again a macro that the module has, where the C file of another module defines it otherwise. The header holds:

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

**Cost.** Three probe lines per function-like macro, in the parse that already types object-like macros, kept in the header cache. A call of any other shape, or of a builtin with a name argument, is one question, kept in `cove-c-macros.cache`. The guards are a few pragma lines, only where a name of the module's text is a macro in some other C file of the program.

**Not chosen.**

- Reading roles from the expansion's text: it repeats C's grammar by guessing from neighbouring tokens.
- libclang's cursors over declared markers: a reference is lost where the expansion is invalid with the marker's declaration. And libclang gives no record of how a name was looked up, so Cove reads its diagnostics, whose texts are libclang 20's.
- Counting arguments from Cove's parse: it loses empty arguments and splits at no comma inside braces, as the preprocessor does.
- Renaming colliding locals in the generated C: it silences what should be reported, and debuggers would show other names.

## No macros of your own

A Cove file defines no macros. `#define`, `#undef` and `#pragma push_macro` and `pop_macro` are errors there, and the error says what to write instead. Macros stay where C keeps them, in headers, which Cove reads and checks. Rules: [spec 2.4](spec/2-modules.md#24-c-headers-and-the-preprocessor).

```cove
// own.cove
constexpr int LIMIT = 64;

typedef unsigned char u8;

inline int twice(int x) {
    return x * 2;
}

int main() {
    u8 small = (u8)twice(LIMIT);

    return small == 128 ? 0 : 1;
}
```
```c
// generated C, abridged: typed C declarations in place of `#define LIMIT 64`, `#define u8 unsigned char` and
// `#define twice(x) ((x) * 2)`, the inline copy in the header
typedef unsigned char own__u8;
constexpr int own__LIMIT = 64;
[[maybe_unused]] static inline int own__twice__inline__(int x) {
    return x * 2;
}
int main(void) {
    own__u8 small = (own__u8)own__twice__inline__(own__LIMIT);
    return small == 128 ? 0 : 1;
}
```

**Why.** Everything a macro of a C file does has a Cove form, which is typed, scoped, and exported or `static` as Cove's other declarations are:

- a constant is a `constexpr` or an `enum`;
- a function-like macro is an `inline` function, or a generic where it works on several types;
- a type is a `typedef`.

A configuration macro, as `_GNU_SOURCE`, must reach the headers before anything includes them, so it is a `-D` flag in `cflags`. A macro that has to stay one is C: a header keeps it, and `import c` brings it in.

A file's own macros were the one C feature that needed rules of Cove's own. Every question, the guards of copies and the editor had to follow which definition applied at which line. And a macro that spelled a Cove name never reached its mangled C name. Without them, a module's `.c` has one set of macros, the one its headers leave.

**Cost.** A C file ported to Cove rewrites its macros, which the error lists, or keeps them in a header of its own. A file that has to keep macros in its code stays C ([From C to Cove](from-c.md#adopting-cove-file-by-file)).

**Not chosen.**

- Macros local to their file, as before: Cove prints the C in an order of its own, so it would need rules for where each macro takes effect in that order. Those rules would buy only what Cove's own declarations already give.
- Only object-like `#define`s: a second way to write a constant, still with those rules.
- `#undef` of a header's macro, to reach the function it hides: a header that undefines it, imported after the first, does the same as C reads it.

## Macros by place

A macro in a module's code means the definition that the module's C headers leave: the last one, if a header defines it again. Cove keeps that meaning wherever the code ends up: in the module's `.c` file, in the headers Cove writes for it, and in code that other modules compile, such as a copy of a generic function. Where another module defines the macro differently, Cove puts the original definition back around that code. Rules: [spec 2.4](spec/2-modules.md#24-c-headers-and-the-preprocessor), [spec 8.5](spec/8-generics.md#85-lowering).

```cove
// with caps.h: #define CAP 4, which caps' generic pick uses, and recap.h: #undef CAP, #define CAP 1
import caps;
import c "recap.h";

int main() {
    int a[4] = { 10, 20, 30, 40 };

    return caps::pick<int>(&a);  // 40: caps' CAP
}
```

A copy of another module's generic gets that module's macros of the names it spells, defined again around the copy:

```c
// generated C, abridged: main's header includes recap.h
#pragma push_macro("CAP")
#undef CAP
#define CAP 4
static int caps__pick__int(int (*a)[CAP]);
#pragma pop_macro("CAP")
```

**Why.** The meaning of a macro in C depends on its file. A later header may define a name again or undefine it, and the C files of two modules hold different headers. Cove keeps one record per macro, typed by the definition the headers leave. One lookup, `macro_at`, reads that record, so every question about the macro gets the same answer. The record holds the definition's text, so a guard can write back the macros of each piece of code.

**Cost.** One batch of probes in the parse that types macros. A guard adds a `#define` only for a macro that the piece spells and that a C file reading the piece defines otherwise. So each C file that reads the piece sees its macros as the piece's module does, and gets its own definitions back after the piece.

**Not chosen.**

- Probing a macro only where its header defines it: a header's macro could not see a later header that defines what it uses.
- Asking a question per use of an object-like macro: a parse per place for every use.
- Listing the names a copy reaches through `##` from the configured compiler's `-E`: its output is fully expanded. A formed name that is a macro is already replaced there, and the names met on the way are not printed. C23 defines `##` on a call's arguments as written, so Cove computes them from the call, and warns where only another expansion gives them.

## Target files

A module can have a version per architecture: `group.x86_64.cove` replaces `group.cove` when the build targets x86-64. Rules: [spec 2.7](spec/2-modules.md#27-target-files).

```cove
// group.x86_64.cove, used instead of group.cove when the target is x86-64
import c "emmintrin.h";
import std::types;

int match(const uint8_t *ctrl, uint8_t h2) {
    __m128i group = _mm_loadu_si128((const __m128i *)ctrl);
    return _mm_movemask_epi8(_mm_cmpeq_epi8(group, _mm_set1_epi8((char)h2)));
}
```
```c
// generated C, abridged: group.c, from group.x86_64.cove on x86-64
int group__match(const uint8_t *ctrl, uint8_t h2) {
    __m128i group = _mm_loadu_si128((const __m128i *)ctrl);
    return _mm_movemask_epi8(_mm_cmpeq_epi8(group, _mm_set1_epi8((char)h2)));
}
```

**Why.** Code that uses one architecture's instructions, such as SSE2 intrinsics, must not reach the compiler on another. C hides it with `#if defined(__x86_64__)`. Cove reads only the lines that `#if` keeps, but a file's imports come before its preprocessor lines, so an `import c` line cannot be conditional. A file per architecture keeps each version plain Cove with its own imports. The choice happens where Cove already chooses files: when it looks a module up. Go chooses files the same way (`match_amd64.go`). The target is the one that the C flags give with `--target`. The C compiler and the header reader see it too, so all three agree.

**Cost.** None at run time: the other files are not read. In the build, one more file test per module and search directory, and no process.

**Not chosen.**

- `#if` around declarations: it cannot hide an `import c` line, and a file would hold several versions of a function.
- Conditional imports: the code that uses the header would still need hiding.
- Asking the C compiler for its target (`cc -dumpmachine`): a process on every build, and the header reader would still follow only the flags.
- Names for operating systems: std supports POSIX systems only for now.

## Inlining

`inline` on a function lets the compilers of its callers inline it. `[[inline]]` before a statement inlines every Cove call in it, a generic's too. Rules: [spec 7.5](spec/7-5-inlining.md).

```cove
// fast.cove
inline int twice(int x) { return 2 * x; }
T same<T>(T x) { return x; }

int main() {
    [[inline]] int a = twice(same<int>(2));
    return twice(a) - 8;
}
```
```c
// generated C, abridged
[[maybe_unused]] static inline int fast__twice__inline__(int x) {
    return 2 * x;
}
[[gnu::always_inline, maybe_unused]] static inline int fast__twice__always_inline__(int x) {
    return 2 * x;
}
[[gnu::always_inline, maybe_unused]] static inline int fast__same__int__always_inline__(int x);
int main(void) {
    int a = fast__twice__always_inline__(fast__same__int__always_inline__(2));
    return fast__twice__inline__(a) - 8;
}
[[gnu::always_inline, maybe_unused]] static inline int fast__same__int__always_inline__(int x) {
    return x;
}
```

**Why.** A C compiler can inline only a body it can see, and a function in another `.c` file is invisible to it. Link-time optimization is the exception: a project's release build uses it ([building programs](build.md#coveproject)), but a debug build and a single file do not. C's own `inline` is easy to get wrong across files. So Cove puts the body in the module's header as a `static inline` copy, and leaves the choice to the compiler.

Forcing belongs to the call: `[[inline]]` calls a copy marked `always_inline`, and an error says when a call cannot be inlined. A generic's call needs forcing as much as another call. The generic's copy in the module lets the compiler inline it, but does not make it, and gcc stops after a number of call sites. So a forced generic call has a copy of its own, and the generic's other calls keep theirs. Cove inlines nothing itself.

Forced calls can lead back to their caller: `ping` forcing `pong` and `pong` forcing `ping`. They would make copies without end, which gcc reports as "function not inlinable" and clang compiles as ordinary calls without a word. So Cove reports each call of the cycle.

**Cost.** Each file that includes the header compiles the copies, a little compile time. At `-O0` each file that calls an `inline` function keeps its own copy. A forced generic call adds one copy per module and list of type arguments. Forced code can be larger and slower, so force only where it pays ([From C to Cove](from-c.md#inlining-where-it-pays)).

**Not chosen.**

- `inline` as a force: the hint stays a hint, as in C, and force is at the call, where the author knows.
- C's model, an inline definition in the header and a declaration in the `.c` file: C23 forbids an inline definition with external linkage to use any name with internal linkage. Such a name may be a `static inline` helper of a C header, so bodies that look fine would be rejected. A `static` copy has no such limit.
- `always_inline` on a generic's one copy: it would force the calls nobody marked.
- A second, clang-only lowering with attributes on statements: it is worth its code only if the copies become a problem.

## Named variadic parameters

`int log(const char *fmt, ...args)` names the variable arguments as a `va_list`. Another such function can receive it with `g(x, ...args)`. Rules: [spec 7.6](spec/7-6-named-variadic-parameters.md).

```cove
// logger.cove
import std::io;

io::Error say(const char *fmt, ...args) {
    return io::printf(fmt, ...args);
}

io::Error warn(const char *fmt, ...args) {
    return say(fmt, ...args);
}
```
```c
// generated C, abridged
struct std__error__Error logger__say(const char *fmt, ...) { va_list args; va_start(args, fmt); struct std__error__Error cove_r__ = logger__say__va__(fmt, args); va_end(args); return cove_r__; }
struct std__error__Error logger__say__va__(const char *fmt, [[maybe_unused]] va_list args) {
    return std__io__printf__va__(fmt, args);
}
struct std__error__Error logger__warn__va__(const char *fmt, [[maybe_unused]] va_list args) {
    return logger__say__va__(fmt, args);
}
```

**Why.** C's `...` cannot be forwarded. To pass variable arguments on, a function needs a second `v` version that takes a `va_list`, and a wrapper with `va_start` and `va_end` for each. Cove writes both. The function keeps its C signature, so C callers and function pointers work. A forwarding call goes straight to the variant, with no re-packing.

**Cost.** One extra function per variadic function, and a wrapper that is one line. A forwarding call costs a direct call. `inline` makes no copy of such a function, since C compilers do not inline a function that calls `va_start`.

**Not chosen.**

- Copying the `va_list` on a forward: C passes it to `vprintf` without a copy, so Cove does too; use `va_copy` where you need one.

## String literals as Str

A string literal becomes a `std::string::Str`, a pointer and a length, where the compiler sees that a `Str` is wanted. Rules: [spec 7.7](spec/7-7-string-literals-as-str.md).

```cove
// lengths.cove
import std::io;
import std::string { Str };

static const Str words[] = { "if", "else" };

size_t width(Str s) {
    return s.len;
}

int main() {
    io::printf("%zu %zu\n", words[1].len, width("a\0b"));

    return 0;
}
```
```c
// generated C, abridged
static const struct std__string__Str lengths__words[] = {{ "if", sizeof("if") - 1 }, { "else", sizeof("else") - 1 }};
size_t lengths__width(struct std__string__Str s) {
    return s.len;
}
int main(void) {
    std__io__printf("%zu %zu\n", lengths__words[1].len, lengths__width((struct std__string__Str){ "a\0b", sizeof("a\0b") - 1 }));
    return 0;
}
```

**Why.** `string::view("x")` has three faults. It runs `strlen`, which only an optimizing compiler folds. It stops at an embedded `\0`. And it is noise at every call. The checker already knows the target type of an initializer, argument, return or assignment. So it can make the literal a `Str` there, with the length that C itself counts. A literal is never a `char *` value in disguise, so the conversion cannot hide a `strlen`.

**Cost.** None at run time: the length is a constant. Cove writes each converted literal twice in the generated C, the second time under `sizeof`. That creates no second string.

**Not chosen.**

- A prefix, `s"…"`: noise at every use, for a target type the compiler already knows.
- Exported macros: macros never cross modules, and making them do so would bypass the module system.
- Converting any `char *`: a hidden `strlen` per conversion. Passing one where a `Str` is expected is an error. Its note names `to_str()`, the conversion written out.
- Any struct shaped like `Str`, or a user's own `Str`: the compiler knows only std's `Str`, as Rust's compiler knows `str`.
- Converting to `Utf8`: it would skip validation.

## Arrays as slices

An array becomes a `std::slice::Slice`, a pointer and a length, where the compiler sees that a slice is wanted. A `Slice<T>` becomes a `Slice<const T>` there. On a slice, `s[i]` reads element `i`, with its index checked in every build. Rules: [spec 7.14](spec/7-14-arrays-as-slices.md).

```cove
// sums.cove
import std::io;
import std::slice { Slice };

static const int primes[] = { 2, 3, 5, 7 };

long total(Slice<const int> s) {
    long sum = 0;

    for (size_t i = 0; i < s.len; i++) {
        sum += s[i];
    }

    return sum;
}

int main() {
    int counts[] = { 1, 2, 3 };
    Slice<int> all = counts;

    io::printf("%ld %ld\n", total(primes), total(all));

    return 0;
}
```
```c
// generated C, abridged
static const int sums__primes[] = {2, 3, 5, 7};
long sums__total(struct std__slice__Slice__const_int s) {
    long sum = 0;
    for (size_t i = 0; i < s.len; i++) {
        sum += std__slice__Slice___at__const_int(&s, i, "sums.cove", 11)[0];
    }
    return sum;
}
int main(void) {
    int counts[] = {1, 2, 3};
    struct std__slice__Slice__int all = { counts, sizeof (counts) / sizeof (counts)[0] };
    std__io__printf("%ld %ld\n", sums__total((struct std__slice__Slice__const_int){ sums__primes, sizeof (sums__primes) / sizeof (sums__primes)[0] }),
                   sums__total(((union { struct std__slice__Slice__int from; struct std__slice__Slice__const_int to; }){ all }).to));
    return 0;
}
```

`x[a:b]` gives the elements from `a` up to `b` as a slice, on an array or a slice. `x[:b]`, `x[a:]` and `x[:]` leave a bound out. Cove checks the bounds in every build. On an array with constant bounds, `x[a:b]` is a brace list that the compiler checks when compiling: a constant that a static initializer can hold. Otherwise it calls `slice` or `slice_from` with the call's place:

| Cove, in `sums.cove`, with `static int keep[6]`, `int counts[4]` and `size_t n`, on line 30 | Generated C |
| --- | --- |
| `static Slice<int> part = keep[1:3];` | `static struct std__slice__Slice__int sums__part = { (sums__keep) + (1), (3) - (1) };` |
| `Slice<int> mid = counts[1:n];` | `struct std__slice__Slice__int mid = std__slice__Slice___slice__int(&(struct std__slice__Slice__int){ counts, sizeof (counts) / sizeof (counts)[0] }, 1, n, "sums.cove", 30);` |

std keeps its functions that take a pointer and a length. Beside each one that takes a typed array the caller owns, std adds a version that takes a slice. The new version is a `Slice` method, `a[:].heapsort(compare)`, or has the function's name with `_slice`, `f.read_line_slice(line)`. So no existing call changes.

**Why.** A slice exists to prevent one mistake: an array's length written by hand beside it. Such a length is written as in `{ counts, sizeof(counts) / sizeof(counts[0]) }`, or kept as a count that drifts from the array. The compiler can count it where the slice is made. `*s.at(i)` was the checked form, and it was longer to write than the unchecked `s.data[i]`, so code took the unchecked one. `s[i]` makes the checked form the short one.

Every language with built-in slices turns an array into a slice without its length written: Go, Rust, Zig, D, Odin and C3. Rust, Zig, D and C3 do it implicitly. All of them index a slice with `[]`.

The bounds of a sub-range, `f(a + i, j - i)`, are the second place where a hand-written length goes wrong. `x[:]` gives a slice where no target type is written, as with `auto` or a receiver. `slice` checks in every build, so that the check of `s[i]` can trust a slice's length. Unchecked, `s[0:9]` on four elements would make a slice whose `s[6]` passes its check and reads past the array.

**Cost.** None for the conversions: the length is a constant, and the `const` conversion is a union read that compiles to nothing. The index check costs this much, as measured in `research/language-slices.md`, section 4:

| Code | Cost of the index check |
| --- | --- |
| A loop up to `s.len` | nothing, since clang removes the check |
| A binary search | about 4 to 5% |
| A gather by data-dependent indices | about 55% |

`s.data[i]` skips the check where the index is already proven. A sub-slice costs two compares and a cold call. Clang removes the compares and the call when it can prove the bounds. On an array with constant bounds, a sub-slice costs nothing at all.

**Not chosen.**

- New type syntax, `T[]`, `[]T` or `T a[..]`: `Slice<T>` already is the type. And C readers read `T[]` as an array parameter, which is a pointer.
- The check under `asserts`, off in release builds, which the research report recommended: Cove checks a slice's index in every build, as users of slices expect (user decision, 2026-12-10).
- A profile key to turn the check off: `s.data[i]` is the unchecked form, per access, where the index is proven. A key can come later if a real program needs it.
- `as_const()` calls for the `const` conversion at every call: noise for a conversion C itself makes for pointers. `as_const()` stays for other places.
- `ops::Index`, a trait for `[]` on any type: it needs traits with associated types, for the element type (spec 8.7).
- `x[a..b]` for sub-slices: the lexer reads `1..3` as one preprocessing number (`research/language-slices.md`, section 5.5).
- An inclusive end, as C3 has: with an exclusive one, `x[a:b]` holds `b - a` elements and `x[:n]` the first `n`.
- `slice` checked under `asserts` only: a sub-slice longer than its array would make every later `s[i]` check trust a wrong length.
- `x[a:b] = s` copying elements, as Python's slice assignment: a sub-slice is a new slice, as in Go, so it is no lvalue, and a copy stays a call.

## 128-bit integers

`int128_t` and `uint128_t` are built-in 128-bit integers, and C's `__int128` spells the same types. Rules: [spec 7.10](spec/7-10-128-bit-integers.md).

```cove
// mulhi.cove
import std::types;

uint64_t multiply_high(uint64_t a, uint64_t b) {
    uint128_t product = (uint128_t)a * b;

    return (uint64_t)(product >> 64);
}
```
```c
// generated C, abridged
__extension__ typedef unsigned __int128 uint128_t;    // in cove_types.h
uint64_t mulhi__multiply_high(uint64_t a, uint64_t b) {
    uint128_t product = (uint128_t)a * b;
    return (uint64_t)(product >> 64);
}
```

**Why.** Fast hashing (rapidhash, foldhash) and number formatting (Dragonbox, Schubfach, fast_float) are built on the full 128-bit product of two 64-bit values. C reaches it only through `__int128`, an extension. Both gcc and clang compile `(uint128_t)a * b` to one multiply instruction. The names follow the pattern of `<stdint.h>`, which C23 reserves for such types. As keywords, they need no import and no header. Cove accepts `__int128` so that pasted C and C headers keep their types.

C23's bit-precise and complex types are arithmetic types in the same way, whether written in Cove or read from a header. `_BitInt(N)` keeps its width in its type, since `_BitInt(8)` and `_BitInt(64)` differ in every operation. The usual arithmetic conversions follow C23's ranks. So with `_BitInt(24) a`, `(a + 1).x` reports an `int`, and `Box<_BitInt(24)>` is a type ([spec 7.10](spec/7-10-128-bit-integers.md)).

**Cost.** None at run time: the type is the C compiler's own. `cove_types.h` carries two `__extension__` typedefs.

**Not chosen.**

- `i128` and `u128`: they would decide the naming of fixed-width types, which is deferred.
- `unsigned _BitInt(128)`: gcc 13 has no `_BitInt`.
- The product from four 32-bit multiplies: it is portable, but gcc and clang leave it at four multiplies and 24 to 30 instructions. The 128-bit product takes one multiply and 4 to 5.
- A helper header in C: std would hold C code beside Cove.
- Names a declaration can shadow, as a typedef can be: pasted `typedef unsigned __int128 uint128_t;` would keep compiling, at the cost of a second way to look up a type name.

## Vector types

`float<4>` is a SIMD vector of 4 `float` lanes, with C's operators lane by lane, swizzles and a `bool` from `==`. Rules: [spec 7.11](spec/7-11-vector-types.md).

```cove
// vectors.cove
typedef float<3> Vec3;
typedef float<4> Vec4;

impl Vec3 {
    float dot(Vec3 other) const {
        Vec3 m = *self * other;

        return m.x + m.y + m.z;
    }
}

Vec4 point(Vec3 p) {
    return (Vec4){ p, 1 };
}

bool same_xy(Vec4 a, Vec4 b) {
    return a.xy == b.xy;
}

bool same(Vec4 a, Vec4 b) {
    return a == b;
}
```
```c
// generated C, abridged; V2 is typeof(float __attribute__((vector_size(2 * sizeof(float)))))
typedef typeof(float __attribute__((vector_size(4 * sizeof(float))))) vectors__Vec3;    // in vectors.types.cove.h
typedef typeof(float __attribute__((vector_size(4 * sizeof(float))))) vectors__Vec4;
float vectors__float_x3__dot(const typeof(float __attribute__((vector_size(4 * sizeof(float))))) *self, vectors__Vec3 other) {
    vectors__Vec3 m = *self * other;
    return m[0] + m[1] + m[2];
}
vectors__Vec4 vectors__point(vectors__Vec3 p) {
    return (vectors__Vec4){p[0], p[1], p[2], 1};
}
bool vectors__same_xy(vectors__Vec4 a, vectors__Vec4 b) {
    { [[maybe_unused]] typeof(int __attribute__((vector_size(2 * sizeof(int))))) t;
      return ((t = ((V2){ a[0], a[1] } == (V2){ b[0], b[1] })), (bool)((t[0] & t[1]) != 0)); }
}
bool vectors__same(vectors__Vec4 a, vectors__Vec4 b) {
    { [[maybe_unused]] typeof(int __attribute__((vector_size(4 * sizeof(int))))) t;
      return ((t = (a == b)), (bool)((t[0] & t[1] & t[2] & t[3]) != 0)); }
}
```

**Why.** Game math wants `a + b` on 2, 3 and 4 lanes, and SIMD code wants it on 16 or 32. Since clang already compiles the `vector_size` extension to SSE, AVX or NEON, Cove types that extension rather than wrapping a library. A swizzle, as a compound literal of lane reads, compiles to the same single shuffle as `__builtin_shufflevector`, with no power-of-two limit.

`==` gives one `bool` because `if (pos == target)` is what game code means. The ordering comparisons keep SIMD's masks. A 3-lane vector takes 16 bytes because a register holds 4 lanes, and packed storage measured no slower.

The lane count follows the type, so a vector needs no typedef. It reads like the generic types beside it (`Stack<int>`, `Pair<float<2>>`). And `<` followed by a number was free after a type: no type argument starts with a number, and no C expression puts a type before `<`.

**Cost.** None at run time beyond C's: the operators are the C compiler's. A value that a lowering reads more than once costs a local, which the compiler keeps in a register. `==` costs a reduction over the mask. For a mask of up to 16 bytes, clang turns that reduction into one mask move.

**Not chosen.**

- `[[vector(n)]]` on a typedef, Cove's first spelling: every vector type needed a typedef, so a parameter, cast or type argument could not name one directly.
- `float[<3>]` or built-in names such as `float3`: `[<` is new punctuation, and names do not scale to SIMD widths.
- `rgba` swizzles: two spellings of one thing.
- `==` as C's mask: `if (a == b)` would not compile.
- A statement expression `({ … })` for values read twice: not C23, as for `??`.
- A generated typedef per vector type without one: a registry, like the one for struct instances, for something `typeof` already spells.
- Reading the mask whole as one integer: it costs clang up to three instructions, where clang already turns the lane test into one mask move, as for `(b & 0x80) == 0`.

## Generics

A generic function or struct takes type parameters, `max<T>` or `struct Stack<T>`, and each use names its type arguments, `push<int>(&s, x)` or `Stack<int>`. Rules: [spec 8](spec/8-generics.md).

```cove
// stack.cove
import std::types;

struct Stack<T> { T items[4]; size_t count; }

void push<T>(Stack<T> *s, T value) {
    s->items[s->count] = value;
    s->count++;
}

int first(int x) {
    Stack<int> s = {};
    push<int>(&s, x);

    return s.items[0];
}
```
```c
// generated C, abridged
struct stack__Stack__int {        // in each file that spells Stack<int>
    int items[4];
    size_t count;
};

[[maybe_unused]] static void stack__push__int(struct stack__Stack__int *s, int value);
int stack__first(int x) {
    struct stack__Stack__int s = {};
    stack__push__int(&s, x);
    return s.items[0];
}
[[maybe_unused]] static void stack__push__int(struct stack__Stack__int *s, int value) {
    s->items[s->count] = value;
    s->count++;
}
```

**Why.** C writes a container once per element type, by hand or with a macro that expands to a struct and its functions. Or it writes the container once for all types, with `void *`, a size and a compare callback. That costs a pointer per element, a call per comparison and every check the compiler could have made. A generic is the macro done by the compiler: one copy per list of type arguments (monomorphization), with real types in it. So `Stack<int>` is the struct you would have written, and `push<int>` the function.

Each module that uses a copy gets a `static` copy of its own. So the C compiler can inline it without link-time optimization, and a new use compiles only that module. A generic written `inline` passes the hint on to its copies, for a C compiler that would not inline one unasked.

Cove checks a body once, against what every type supports, rather than once per copy as C++ checks templates. So an error in a generic shows at the generic, not at a use three modules away. The developer always writes the type arguments, so a call says which copy it makes.

Methods of a generic struct come from `impl<T> Stack<T>`. Its functions are generic functions, copied like any other, so `s.push(x)` costs what `push<int>(&s, x)` costs. An impl may also name one instance, `impl Stack<char>`. Its function replaces the function of the same name in the generic impl, for that instance. The replacement holds in every module and inside the generic's own copies. So a type can get a faster or different version without a second container. The replacing function must keep the signature of the generic one, since Cove checked the generic body that calls it against that signature. Rules: [spec 8.6](spec/8-generics.md#86-generic-impls).

A bound, `T: ops::Ord`, lets a body use what a trait declares. Cove still checks the body once, against the bound. The operator traits of `std::ops` give a bounded `T` C's operators. In the copy for a built-in type, the operator stays. In the copy for a struct, it calls the function of the struct's impl directly, as ordinary code does too. A bounded body may also call `compare` of `Ord`, a three-way result that no operator gives. So a search can stop at an equal key with one call. In the copy for a built-in type, `compare` compares the two values with `<` and `>`. Rules: [spec 8.7](spec/8-generics.md#87-bounds) and [spec 8.8](spec/8-generics.md#88-operator-traits).

```cove
// order.cove
import std::ops;

struct Point { int x; int y; }

impl ops::Ord for Point {
    int compare(const Self *other) const { return self.x < other.x ? -1 : self.x > other.x; }
}

T max<T: ops::Ord>(T a, T b) { return a < b ? b : a; }

Point later(Point p, Point q) { return max<Point>(p, q); }
```
```c
// generated C, abridged
int order__Point__std__ops__Ord__compare(const struct order__Point *self, const struct order__Point *other) {
    return self->x < other->x ? -1 : self->x > other->x;
}
struct order__Point order__later(struct order__Point p, struct order__Point q) {
    return order__max__order__Point(p, q);
}
[[maybe_unused]] static struct order__Point order__max__order__Point(struct order__Point a, struct order__Point b) {
    return (order__Point__std__ops__Ord__compare(&a, &b) < 0) ? b : a;
}
```

C's `qsort` reaches the comparison through a function pointer. Here it is a direct call that the C compiler can inline, and the copy for `int` is `a < b` itself. An impl anywhere in the program satisfies a bound. An impl may cover every instance of a generic struct whose arguments satisfy its bounds: `impl<T: ops::Eq> ops::Eq for Stack<T>`. An instance's own impl wins over it. Impls may also attach to built-in and pointer types, `impl Hash for int` or `impl Hash for const char *`, so those types meet user bounds too ([spec 3.8](spec/3-impl-blocks-and-traits.md#38-impls-on-built-in-and-pointer-types)). Their operators stay C's.

A function passed through a pointer, as `less` is to the `max<T>` of [spec 8](spec/8-generics.md), is inlined only while it is the only function that the module's copy receives. The reason: clang puts the function in place of the parameter only when every call of the `static` copy passes the same one. A second order for the same type in the same module made every comparison in the copy of `std::sort` an indirect call. On a Ryzen 9 7900 (2026-12-06), that made the sort this much slower:

| Elements | Time with two orders, against one |
| --- | --- |
| ints | 2.7 to 3.9 times as slow |
| 32-byte records | 1.3 to 1.4 times as slow |

A parameter written `inline` gives each function that a call passes there a copy of its own. So each copy sees one function, as C++ gives each lambda a type of its own and Rust each closure. Rules: [spec 8.1](spec/8-generics.md#81-generic-functions) and [spec 8.5](spec/8-generics.md#85-lowering).

```cove
// apply.cove
int twice_of<T>(T x, inline int (*f)(T)) { return 2 * f(x); }

int plus_one(int x) { return x + 1; }
int plus_two(int x) { return x + 2; }
int both(int x) { return twice_of<int>(x, plus_one) + twice_of<int>(x, plus_two); }
```
```c
// generated C, abridged
int apply__both(int x) {
    return apply__twice_of__int__fn__apply__plus_one(x, apply__plus_one) +
           apply__twice_of__int__fn__apply__plus_two(x, apply__plus_two);
}
[[maybe_unused]] static int apply__twice_of__int__fn__apply__plus_one(int x, int (*f)(int)) {
    return 2 * f(x);
}
[[maybe_unused]] static int apply__twice_of__int__fn__apply__plus_two(int x, int (*f)(int)) {
    return 2 * f(x);
}
```

A type argument keeps its qualifiers. So a `Slice<const int>` is the read-only view that std's containers give, and a body that writes to a `T` cannot take one. Cove checks the body once, and that check also records what the body needs of its arguments:

- a modifiable `T`, where the body assigns to one;
- the qualifiers that a pointer type keeps, where the body converts a `T *` to it;
- an unqualified `T`, where the body calls a method of a bound that is not const.

So when a body writes, Cove reports a `const` argument given to it at the use, with the path of copies to the line that writes ([spec 8.4](spec/8-generics.md#84-checking-generic-bodies)). The C compiler would otherwise report it inside the generic's file.

**Cost.** None at run time beyond the copies themselves. Each list of type arguments is one more function or struct in the C, as if written by hand. A function's copy is compiled once in each module that uses it. A new instance struct is defined in the files that spell it, so only the modules that use it compile again. The address of a copy can differ between modules.

A function passed to an `inline` parameter adds, in each module that passes it, a copy of the generic and a copy of each generic that the copy passes it on to. A variable passed there calls the shared copy, through the pointer. The check of what bodies need adds nothing at run time. After every body is checked, Cove walks each use whose arguments are concrete once through the copies it makes. A bound's `compare` in the copy for a built-in type reads its two values into temporaries, which the C compiler removes.

**Not chosen.**

- Type erasure, one `void *` version for all types: it costs an indirection per element and a call per operation, which a caller pays whether it needs them or not.
- One copy for the whole program: it needs link-time optimization to inline, and every new use would compile the module that defines the generic.
- Checking each copy, as C++ does: errors would appear at uses, and a body would mean whatever its arguments allow. Bounds keep the body checked once, as in Rust.
- A written bound for writable arguments: every generic that writes would have to spell it, std's `List::push` and the sort's helpers among them, for what the body already shows.
- Reporting the C compiler's errors in a copy with the use's line attached: the message would still be C's, about the generated code. And `cove check` and the editor, which run no C compiler, would see nothing.
- Operator traits built into the language, visible with no import: they would need declarations without source, and a rule for a user trait of the same name. A module in `std` is ordinary Cove, which costs nothing to a program that does not import it.
- Type inference of type arguments: deferred. Since every use writes its arguments now, inference can be added later without changing what existing code means.
- Making it an error when a function of an impl on one instance has the name of a function of the generic impl: an instance could then never get its own version. Giving it one is the reason for an impl on one instance.
- Leaving a copy per function to the C compiler: the function specialization of LLVM 20 did not clone a copy per function passed, at `-O2` or `-O3`, with LTO. And `[[inline]]` at a call forces only the callee's copy, not the recursive steps it calls.
- A comparator as a type argument, a struct with a static `compare`: it needs a trait with a type parameter, `trait Compare<T>`, or calls of a bound's static functions. Cove has neither, and it would also need a struct per order.
- Making an argument that names no function, such as a variable, an error at an `inline` parameter: a function chosen at run time is legitimate. The shared copy gives the same result, only through the pointer.
- A `<=>` operator or a separate trait for a three-way result: `Ord` already declares `compare`, so a bounded body calls it as any bound's method (the user's choice, 2026-12-08).
- Calling `equals`, `add`, `sub`, `mul` and `div` on a `T`: their operators say the same. And the copy of `add` for a built-in type would have to convert the promoted result of `+` back to `T`.

## Supported C

A Cove file holds a fixed list of C23 and Cove's additions. Every other C form is an error at its token or line, and the error names the form to write, or says there is none. C headers stay full C. Rules: [spec 7.1](spec/7-1-supported-c.md).

```cove
// supported.cove
// `bool` for `_Bool`, `[[gnu::cold]]` for `__attribute__((cold))`, and no `register`, each an error in Cove
bool ready = true;

[[gnu::cold]] void report(void) {}

int count(int limit) {
    int total = 0;

    for (int i = 0; i < limit; i++) {
        total += i;
    }

    return total;
}
```
```c
// generated C, abridged
bool supported__ready = true;
[[gnu::cold]] void supported__report(void) {
}
int supported__count(int limit) {
    int total = 0;
    for (int i = 0; i < limit; i++) {
        total += i;
    }
    return total;
}
```

**Why.**

- Cove's checks, lowering and editor read every construct that a file holds. So no construct reaches the C compiler unread, with a meaning Cove did not check.
- Without a file's own macros, `_Generic`, statement expressions and `__extension__` lose their reason: they serve macros, and generics serve the rest.
- A positional `#include` needed per-line macro records, three findings and the editor's own completions. An `import c` header needs none of them. A conditional include goes into a C header of your own.
- Cove judges the length of a variable-length array where it has the names, by the operand rules of C23 6.6. Where only the C compiler can judge a length, Cove says so.

**Cost.** Porting renames and deletes: the error for each form names its replacement. A conditional include moves into a C header. A function-like macro's call as an array length gets a warning that Cove cannot tell whether the length is constant, with the fix: name the length with an enum constant, which the C compiler checks.

**Not chosen.**

- "C23 plus" with a table of exceptions: every extension it did not list went to the C compiler unread.
- `-Werror=vla` on the generated C: it fires on the variable-length parameters of project headers. And it reports only at the build, in the compiler's words.
- Keeping `#include` with positional visibility: it needs rules of Cove's own for where the names and macros of each header take effect, for what `import c` already gives.

## Syntax changes

Cove rejects a few C forms, so that the rest of Cove parses without guessing. Definitions end at `}`, a declaration declares one name, a tag you declare is a type name, and source files use LF line endings. Rules: [spec 7.1](spec/7-1-supported-c.md), [7.2](spec/7-2-definitions-end-at-the-closing-brace.md), [7.3](spec/7-3-one-declarator-per-declaration.md).

```cove
// syntax.cove
struct Point { float x; float y; }

Point origin;
```
```c
// generated C, abridged
struct syntax__Point {
    float x;
    float y;
};
struct syntax__Point syntax__origin;
```

**Why.** Each rule removes an ambiguity that Cove's other features would otherwise inherit.

- If `struct A { … } a;` were allowed, `struct A { … }` followed by `a = foo();` would read as a declaration.
- A `,` after a declarator is free for `int n, Error e = f();`. One name per declaration also ends `int *a, b;`, where `b` is not a pointer.
- A tag you declare is a type name, so `Node n;` works. But naming a tag, as in `struct stat st;`, does not make it one, so `stat(…)` still calls the function.
- Cove rejects CR bytes because the lexer has no use for them.
- The alignment of a parameter or a cast, which C23 forbids, is an error. Cove rejects the alignment of a compound literal, which C23 allows, rather than printing it. Keeping it would need two more fields on an expression, and a visit in each stage that reads the type of a compound literal. And clang rejects the result anyway.
- Cove rejected a `u8` literal while clang 18 was one of the compilers. clang 18 gives the elements of a `u8` string the type `char`, where C23 gives `char8_t`, an `unsigned char`. So the literal's type, and whether it converts to a `Str`, would have depended on the compiler. With clang 20 alone, which follows C23, a `u8` literal has C23's meaning.
- Cove rejects a member call that a function-like macro of a header replaces, such as `q.at(1)` with `#define at(i) v[i]`, because the preprocessor makes the call another member before C reads it, which the call does not show. `(q.at)(1)` calls a member that the macro hides, as in C. An object-like member macro, such as glibc's `st_mtime`, stays: it renames a member, the way C libraries keep old names.

**Cost.** None at run time. The cost is on porting: the rules reject some C, and [From C to Cove](from-c.md#c-that-cove-rejects) shows the replacement for each form.

**Not chosen.**

- Making every tag a type name: after `struct stat st;`, the name `stat` would be a type name and the call `stat(…)` would no longer parse.

## Inner braces

In a brace list, each nested struct, union, array or vector has its own braces. C's brace elision lets an item without braces start filling a nested aggregate. In Cove it is an error that names the member and shows its braces. Rules: [spec 5.5](spec/5-composition.md#55-initializers).

```cove
// braces.cove
struct Entry { const char *key; int value; }
struct Table { Entry first; int count; }

Table table = { { "one", 1 }, 1 };
Table empty = {0};
```
```c
// generated C, abridged
struct braces__Table braces__table = {{"one", 1}, 1};
struct braces__Table braces__empty = {0};
```

Without the inner braces, `Table table = { "one", 1, 1 };` is an error that says to write `{ "one", 1 }` for `first`.

**Why.** With brace elision, where an item goes depends on counting the members of every nested type. So a member added to `Entry` silently moves every later item of every list that leaves out its braces. A reader has to do that counting, and so did the compiler. Following C's elision took four things:

- a stack of the objects being filled;
- a rule for a string literal that elision brought to a `Str`;
- a warning where a type Cove cannot see might start elision;
- an error for the hidden lane of a 3-lane vector.

With braces required, each item fills one member or element, which the text shows and the checker reads directly.

**Cost.** None at run time: the generated C is the same list with its braces. Porting C that leaves out braces means adding them. The error shows where, and which items go inside. `{0}` stays valid as C's zero initializer, and `{}` as C23's.

**Not chosen.**

- Following C's brace elision: the counting above, in every reader and in the checker.
- A warning, as gcc's `-Wmissing-braces`: the checker would still have to follow elision to place the items after it.

## Asserts

A failed `assert` in Cove code prints the place, the function as Cove declares it, and the condition as written in Cove; `__func__` gives the same name. Rules: [spec 7.4](spec/7-4-lowering.md).

```cove
// score.cove
import std::libc::assert;

int tens(int score) {
    assert(score >= 0);

    return score / 10;
}
```
```c
// generated C, abridged
int score__tens(int score) {
    assert((score >= 0) || (cove_assert__("score >= 0", "source/score.cove", 5, "tens"), false));
    return score / 10;
}
// cove-assert.c
void cove_assert__(const char *text, const char *file, int line, const char *function) {
    fprintf(stderr, "%s:%d: %s: assertion failed: %s\n", file, line, function, text);
    abort();
}
```

`tens(-1)` prints `source/score.cove:5: tens: assertion failed: score >= 0`.

**Why.** The developer reads Cove. C's message, `Assertion 'i < self->_len' failed` in `std__list__List__at__int`, names code they did not write: the `->` that auto-deref added, and the mangled name of a generic copy. With Cove's message, a test's `expect_abort` can match the line as the developer wrote it. Cove keeps C's `assert` around the condition, so `NDEBUG` stays with the C preprocessor. Only the preprocessor knows whether a flag, a profile or a header defines it.

**Cost.** None while the condition holds. The `||` calls the helper only when the condition fails, as C's `assert` calls its own failure function. The helper is `_Noreturn`, so the C compiler still knows after the assert that the condition holds. With `NDEBUG`, nothing is evaluated. A program that prints an assert gets one more small file, `cove-assert.c`, and a prototype in `cove_types.h`. The condition's text is a string in the program, as C's `#expr` already is. When a system header defines an `assert`, a build that reads the C headers parses `#include <assert.h>` once more, to learn which file is C's. The header cache keeps the answer.

**Not chosen.**

- A condition of Cove's own, `cond ? (void)0 : fail(...)`, without C's `assert`: Cove would need to know whether `NDEBUG` is set at each place, which only the C preprocessor knows.
- Calling glibc's `__assert_fail` with Cove's text: it is a libc internal, which musl declares differently and macOS replaces with `__assert_rtn`.
- The Cove text as a string inside the condition, `assert(("i < self._len", cond))`: C's message would still print C's text beside it.
- `assert` as a Cove keyword: `assert.h` stays the user's header, and `std::libc::assert` a plain import.
- Recognizing `assert` by its header's name, `assert.h`, or as any system header's: a project's own `assert.h` would be taken for C's, and so would a system directory's header whose `assert` logs and goes on. Instead, Cove asks libclang in which file `#include <assert.h>` defines `assert` with the build's flags, and takes only that file's.
- `__func__` in macro expansions as the Cove name: the expansion spells `__func__`, so only a `#define` or a declaration of that reserved identifier could change what it names (C23 7.1.3). A `static const char` name of Cove's is not one the expansion spells. Cove rewrites `__func__` written in Cove code, and a macro's stays C.
- The helper `static inline` in `cove_types.h`: that header comes before every C header of the program, so the `<stdio.h>` it needs would come first too. A header that defines `_GNU_SOURCE` before its own includes would then lose it.

## Tests

A `[[test]]` function in a `*_test.cove` file beside the code is a test, and `cove test` runs each in a process of its own. Rules: [spec 7.8](spec/7-8-tests.md).

```cove
// clamp_test.cove
import std::test;

static int clamp(int score) {
    return score > 100 ? 100 : score;
}

[[test]] void clamps() {
    test::check(clamp(250) == 100);
}
```
```c
// generated C, abridged
void clamp_test__clamps(void) {
    std__test__report__inline__(std__test__check__inline__(clamp_test__clamp(250) == 100), "source/clamp_test.cove", 9, "test::check(clamp(250) == 100);");
}
// cove-test-main.c
static const struct std__test__Case cases[] = {
    { "clamp_test::clamps", clamp_test__clamps },
};
int main(int argc, char **argv) {
    return std__test__run(argc, argv, cases, sizeof(cases) / sizeof(cases[0]));
}
```

**Why.** C has no test runner, so each project picks a framework and registers every test a second time, or finds them with macros and linker tricks. The compiler already knows every function, so it writes the table. It also knows where each check is written, so a check needs no macro to report its file, line and text. A process per test keeps a crash, a hang or changed global state in that one test. Starting the process by exec leaves the test a clean process for threads and debuggers.

The runner judges each test from what the test wrote to its results file. The file holds a line per fact (a failed check, a skip, an expected abort with its text, the test's return). Every process of the test appends to it, so no exit status, forked child or `_Exit` can fake or hide a result. The runner tells an expected abort from another by what it prints. The checks are not `assert`, so a release run still checks.

**Cost.** None in a normal build: test files and `std::test` are not read. A test build is one program, so one test file that does not compile stops all tests. With optimization, a passing check is a compare and a branch where the C compiler inlines it. Each test costs one process: 1,000 trivial tests ran in under two seconds.

**Not chosen.**

- One program per test file: each file would be compiled and linked as an executable of its own.
- Exit statuses as the protocol, such as 96 for a pass: one number from one process cannot say whether a forked child failed a check, or whether an abort was the expected one. And any code can exit with any number.
- A `SIGABRT` handler for `expect_abort` that exits with the pass status: the runner could not tell an abort from an exit. With the default action, the kernel reports the signal, which only a real abort produces.
- A pipe to the runner in place of the results file: the runner would have to drain it while the test runs, and it would lose what a killed process had not flushed.
- `fork` without exec: the child inherits the runner's state, and gdb cannot start one test.
- Registration by constructors or linker sections: a static library loses them.
- Tests inside the module they test: every build would read them.
- Test files in a single file's build, run by `cove test x_test.cove`: a test build gathers every test file under a project's `source/`, and a single file has no such set. So a `*_test` module there is an ordinary one.
- A text form for every type: `equal` prints built-in types until std has formatting.

## Mocks

A test replaces a function with `test::mock(f, fake)`, a method as `T::m`, and reaches any module's statics as `m::name`. Rules: [spec 7.9](spec/7-9-mocks-and-statics-in-tests.md).

```cove
static time_t at_200([[maybe_unused]] time_t *t) { return 200; }

[[test]] void reads_the_clock() {
    test::mock(time, at_200);
    test::equal<long>(net::uptime(), 100);
}
```
```c
// generated C, abridged
void net_test__reads_the_clock(void) {
    ((void)(time__mock__ = (void (*)(void))_Generic((net_test__at_200), typeof(time) *: (net_test__at_200))));
    std__test__report__inline__(std__test__equal__long(net__uptime(), 100), …);
}
// net.c
long net__uptime(void) {
    return (*(time__mock__ != nullptr ? (typeof(time) *)time__mock__ : &time))(nullptr) - 100;
}
```

**Why.** A unit test needs to replace what its code calls: the clock, the file system, a method of another module. Seams alone reach only the calls a design passes in, so most calls could not be tested. The compiler knows every call and every definition, so it gives a mocked function a hook that the function tests first. The hook covers calls through pointers, inline copies and generic copies. The linker's wrapping misses those under inlining and link-time optimization. A test can read a module's statics because the test build gives them external linkage; the code the test calls is unchanged. A fake of another type is a Cove error that names both types. The `_Generic` keeps C's check only for the types Cove cannot tell.

**Cost.** None in a normal build or under `cove test --release`. Neither has hooks, so release tests test what ships. In a debug test build, a mocked function tests a pointer on each call. A module without a mocked function generates the same C. The hooks are declared in the shared types header, so a change in the set of mocks compiles every module again.

**Not chosen.**

- Mocks under `--release` too: the shipped code would be tested with hooks in it.
- Only `x_test.cove` reaching the statics of `x.cove`: a test of one module often needs another's.
- A hook in every function of every test build: every module's C would differ from what ships, and calls through hooks would slow every test.
- Wrapping at the link (`--wrap`): an inlined, generic or same-file call never reaches the linker.

## Benchmarks

A `[[bench]]` function in a test file is a benchmark, which `cove test --bench` runs in the release profile, one at a time, with `std::bench` measuring it. Rules: [spec 7.8](spec/7-8-tests.md).

```cove
[[bench]] void find_4_kib() {
    bench::Bench b = bench::start("find 4 KiB");

    for (size_t n = b.next(); n > 0; n = b.next()) {
        for (size_t i = 0; i < n; i++) {
            bench::keep(text);
            size_t at = find::find_byte(text, sizeof(text), 'x');
            bench::keep(&at);
        }
    }
}
```
```c
// generated C, abridged
void find_test__find_4_kib(void) {
    struct std__bench__Bench b = std__bench__start("find 4 KiB");
    for (size_t n = std__bench__Bench__next(&b); n > 0; n = std__bench__Bench__next(&b)) {
        for (size_t i = 0; i < n; i++) {
            std__bench__keep__inline__(find_test__text);
            size_t at = find__find_byte(find_test__text, sizeof (find_test__text), 'x');
            std__bench__keep__inline__(&at);
        }
    }
}
// std__bench.cove.h
[[maybe_unused]] static inline void std__bench__keep__inline__(const void *p) {
    std__bench___sink = p;
    __atomic_signal_fence(__ATOMIC_SEQ_CST);
}
```

**Why.** std's performance decisions rest on measurements. A benchmark written by hand in C repeats the same timing loop, repetition count and `volatile` sink each time, often with the mistakes that make its numbers meaningless. The benchmark writes its own inner loop, so the measured code inlines into it as it would in a program. The benchmark calls `next()` once per sample, not per iteration. `keep` is a store and a compiler fence, so the work behind its pointer is neither removed nor computed once. Two variants take turns sample by sample, so drift in the machine's speed reaches both alike.

**Cost.** None in other builds. Only `cove test` reads test files and `std::bench`, and it compiles the benchmarks without running them. In a benchmark, each `keep` is one store, and the fence emits no instruction. A variant takes about 0.25 s: 21 samples of at least 10 ms, after the calibration.

**Not chosen.**

- A `cove bench` command with `*_bench.cove` files: a second kind of file, list and runner, where the test files' rules, table and runner serve as they are.
- A convention on plain `cove test`, such as running benchmarks once as tests: each test run would pay about 0.25 s per variant.
- A body passed as a function pointer and called per iteration: an indirect call that blocks inlining, so a body of a few nanoseconds would mostly measure the call.
- An `asm` barrier in `keep`: Cove does not parse `asm`. A signal fence measured within 1.5% of it, with gcc and clang, in the research behind plan `std-bench` (2026-11-27).

## Exact parameters

`[[exact]]` on a parameter makes an argument that C would convert a Cove error at that argument, while a constant passes when the parameter's type holds its value. `std::test`'s `equal`, `equal_text` and `equal_c_text` use it. Rules: [spec 7.13](spec/7-13-exact-parameters.md).

```cove
static bool same([[exact]] long a, [[exact]] long b) {
    return a == b;
}

bool five(long l) {
    return same(l, 5);    // 5 is an int that a long holds; same(l, i) for an int i is an error
}
```
```c
// generated C, abridged
static bool lengths__same(long a, long b) {
    return a == b;
}
bool lengths__five(long l) {
    return lengths__same(l, 5);
}
```

**Why.** A compare after a silent conversion can pass by accident: `equal<int>(n, 0)` for a `size_t n` of 4294967296 compares 0 with 0. The checker already sees every argument meet its parameter, so it can refuse the conversion there. It does so for every call, in every module and copy, where the C compiler's warnings see only the code they are asked to warn about. The attribute records the information where it exists, at the parameter, so a test's own helper can opt in as std's checks do.

A constant says its value. Its type is an accident of spelling (C has no literal of type `uint8_t`) or of a header (`UINT8_MAX` is an `int`), so Cove judges a constant by its value. An enum's arithmetic follows its underlying type: `w + 0` is an `unsigned long` for `enum Wide : unsigned long`. For an enum without a fixed type, only the compiler the build uses knows that type, since flags such as `-fshort-enums` change it. So Cove asks libclang, its front end, as it asks about `#if` lines ([spec 7.4](spec/7-4-lowering.md)).

**Cost.** None at run time: the attribute changes no C. At compile time, Cove makes one comparison per marked argument, and one libclang evaluation per object-like macro of integer type, kept in the header cache. It asks libclang one question per Cove enum without a fixed type, when its type is first needed, and keeps the answer in `cove-c-macros.cache`. It reads a header enum's type with its declaration.

**Not chosen.**

- `-Wconversion` pragmas around test code, as before: they missed `bool`, signedness, copies and helper modules. They also made every narrowing conversion in test code an error.
- A rule for `std::test`'s checks only: the compiler would need a list of which parameters of which check are compared values.
- A rule on every parameter of type `T` in a generic: it would change every generic call, `v.push(i)` on a `List<long>` included.
- Allowing conversions that keep every value, as `int` to `long`: the check would then depend on which values can reach it, and `equal<long>(l, i)` reads as a compare of two `long`s.
- Judging named constants by type: `equal<uint8_t>(b, UINT8_MAX)` would be an error.
- Asking the C compiler for constant values through `constexpr` compound literals: the answer would be a C error rather than a Cove one at the argument.
- `int` for every enum without a fixed type: `paint(f ? k : RED)` would convert, where clang gives the `?:` `unsigned int`. And `take_ulong(w + 0)` would be an error naming `int`.
- Cannot tell for every enum without a fixed type: the common `enum Color { RED, GREEN }` would make every arithmetic on its values one Cove cannot judge.

## Scripts

A file whose first line is `#!/usr/bin/env -S cove run` runs as `./tool`, and `cove` keeps its build, so a second run starts no C compiler. Rules: [spec 2.1](spec/2-modules.md#21-placement-rule) and [Scripts](build.md#scripts).

```cove
#!/usr/bin/env -S cove run
import std::io;

int main(int argc, char **argv) {
    io::printf("%d arguments, first %s\n", argc - 1, argc > 1 ? argv[1] : "none");

    return 0;
}
```
```console
$ chmod +x count
$ ./count a -v
2 arguments, first a
```

**Why.** A small tool should not need a project or a build line. It should still get the optimizing C compiler, which an interpreter for C would give up. Cove keeps the build and reuses it as it does a project's. So a second run of a hello world with `std::io` takes about 20 ms instead of about 90 ms, in plan `shebang-scripts`'s measurements (2026-11-27, a release build). `cove` replaces itself with the program, so a shell, `make` or `systemd` sees the program's exit status and signals. It does not see those of a `cove` process waiting beside it.

**Cost.** Nothing in the language or in the generated C: Cove skips the interpreter line like a comment, and C rejects `#!` anyway. The first run compiles everything. Each later run still parses, checks and writes the C. Each script keeps a directory under `$XDG_CACHE_HOME/cove/run/` that nothing removes.

**Not chosen.**

- A cache that skips the Cove frontend for an unchanged script: it would save under 10 ms of a run's 20 ms in the same measurements, with a second rule for staleness beside the incremental build's.
- Keeping `cove`'s options after the file: `cove` would take a script's own `--release` or `-j`.
- Dropping a `--` right after the file: `./tool -- -file` would reach the program as `-file`, which its option parser reads as an option.
- A second executable name, `cove-script`, chosen through `argv[0]`: deferred until the argument rule proves awkward.

## The standard library

`std` has these modules, each documented in [the reference](std/README.md):

- `std::libc`: the C standard library.
- `std::types`: the type names and their limits, with names for vector types.
- `std::io`: files and streams, as methods on `FILE`.
- `std::fs`: the file system, by path.
- `std::string`: byte strings.
- `std::text`: UTF-8 and ASCII over byte strings, with `std::text::simdutf`, the simdutf binding.
- `std::error`: the error type.
- `std::mem`: allocation.
- `std::slice`: typed arrays as a pointer and a length.
- `std::list`: containers.
- `std::pool`: handles and slot pools.
- `std::heap`: priority queues.
- `std::deque`: a double-ended queue in one ring buffer.
- `std::hash`: hashing.
- `std::sort`: sorting and binary search.
- `std::map`: hash maps.
- `std::set`: hash sets.
- `std::ordered`: ordered maps and sets.
- `std::bitset`: bit sets.
- `std::fmt`: numbers as text and back.
- `std::test`: what unit tests call.
- `std::bench`: what benchmarks call.

```cove
// fileio.cove
import std::io;

int main() {
    stdout.write_line("hi");
    return stdout.flush().failed();
}
```
```c
// generated C, abridged
[[maybe_unused]] static inline struct std__error__Error std__io__File__flush__inline__(std__io__File *self) {
    return fflush(self) == EOF ? std__error__from_errno__inline__() : (struct std__error__Error){};
}
int main(void) {
    std__io__File__write_line__inline__(stdout, (struct std__string__Str){ "hi", sizeof("hi") - 1 });
    return std__error__Error__failed__inline__((struct std__error__Error[1]){ std__io__File__flush__inline__(stdout) });
}
```

**Why.** The standard library follows one rule: a wrapper is its C call and a test of its result, and checks, locks or allocates nothing more. A `FileWriter` is a buffer, not a wrapper: it calls stdio, and so locks its stream, only when it drains. The functions of `std::io` are `inline`, so `stdout.flush()` costs what `fflush(stdout)` and a test of its result cost.

**Cost.** None beyond the C call and the test of its result that C code makes anyway, from `-O1` up. `errno` is read only after a failure, `ferror` only after a read reports end of file or an error, and `open_file`'s `Mode` is one load from a table. At `-O0` a file that calls a wrapper keeps a copy of it. A module you do not import adds nothing. `inline` is a hint, so what to inline is still the C compiler's choice.

**Not chosen.**

- A runtime with buffering, locking or allocated error objects of its own: it would make every program pay for what some need. `FileWriter`'s buffer is the caller's, used only by a program that asks for it.
- A profile key for turning run-time SIMD selection off: std's target files already choose by `#if` on the compiler's macros. A build's `cflags` reach both the C compiler and the `#if` lines, so `-DCOVE_STD_NO_RUNTIME_SIMD` needs no compiler change. A key would add driver code only to pass the same `-D` on.

### Type names and the C library

**Why.** `std::libc` is the C headers in one import, or in twelve topic modules by header. A few topics cost less to read than `std::libc`, but all twelve cost more, so a module that needs most of libc imports `std::libc`. Plan `cold-header-reads` measured the reads when the header cache misses (2026-11-19, libclang 18, WSL2 on 10 cores):

| Import | Time to read |
| --- | --- |
| `std::libc::io` | about 13 ms |
| `std::libc` | 37 ms |
| all twelve topic modules | 78 ms |

`std::types` gathers the type names, their limits and the common vector types in one import. Typedefs are transparent, so its `Vec4f` is the same type as a user's own or a header's `__m128`.

**Not chosen.**

- Short names such as `i32` and `u8`: they change no semantics, and they differ between targets: `i64` is `long` on Linux and `long long` on macOS. So they stay deferred (NOTES.md, "Fixed-width type names and a warning on C's integer types").
- The vector names in `std::simd` or `std::vector`: the module also holds the scalar types and limits, and `std::types` says what it holds.

### Errors

**Why.** `std::error` gives std one way to fail: the values, then an `Error` of a code and a domain. An `Error` is 8 bytes, so a result and its error return in registers. `errno` codes keep their numbers in a domain of their own. `std::io` and `String` follow this way, as new modules will.

**Cost.** `std::error`'s `failed()` is one compare, and `error::message(e)` is an ordinary call. A program that imports `std::error` holds its C file and 39 bytes of thread-local storage per thread, for the text of other domains.

**Not chosen.**

- An error trait or an error object with a vtable: dynamic dispatch is a non-goal.
- A registry of error domains filled at startup: it is code that runs before `main`. Domains picked at random accept rare collisions instead.
- `errno` alone: one global, overwritten by the next call.
- C's errors in `std::io`, `NULL` or `EOF` and `errno`: they were its first version. std modules move to one way of failing, and an `Error` comes back from the call that failed, so a later call cannot overwrite it.
- A caller's buffer for `message`: every library's `message` would need one too.

### Memory and arenas

**Why.** `std::mem::arena` is Goose's data stack: one `mmap` reservation. It allocates by moving a pointer after one compare with the reservation's end, and frees by moving the pointer back. The research report `goose-performance` measured it against `malloc` and `free`:

| Work | std | Other | Measured in |
| --- | --- | --- | --- |
| binary trees | 5 to 12 times faster, 1.8 times less memory | `malloc` and `free` | research report `goose-performance`, 2026-11-21, Ryzen 9 7900 |
| eight million small vectors | 5.4 times faster | `malloc` and `free` | the same |

Every build checks the end. A request that does not fit prints what it asked for and the room left, then aborts. Code that must recover from a full arena allocates through `arena.allocator()`, which returns `OUT_OF_MEMORY` instead. Debug builds also check misuse with `assert`. A release build removes those `assert`s, since it defines `NDEBUG` by default ([building programs](build.md#coveproject)).

The compare costs nothing measurable on `make`. `make_n<T>(n)` gives room for `n` values. `copy_str` keeps a `Str`'s bytes for a symbol table keyed by `Str`.

| Work | std | Other | Measured in |
| --- | --- | --- | --- |
| `make` | 0.62 ns | the unchecked arena it replaced: 0.60 | plan `std-arena-additions`, 2026-12-06, Ryzen 9 7900 |
| `make`, a 16-byte node | 0.73 ns | Rust's bumpalo: 0.63 | [How std compares](performance.md#results), default flags, each pair together |
| `make`, a 16-byte node | 0.70 ns | a plain C bump allocator: 0.82 | the same |
| `make_n`, 1 to 32 `uint32_t` | 0.73 ns, 0.10 ns more than the unchecked arena | bumpalo: 0.89; the C bump allocator: 0.82 | plan `std-arena-additions`, 2026-12-06, Ryzen 9 7900 |
| `copy_str` | about 0.2 ns more than an unchecked copy | an unchecked copy | the same |
| `copy_str`, an identifier | 1.65 ns | bumpalo's `alloc_str`: 2.52 | [How std compares](performance.md#results), default flags, each pair together |

The 0.73 ns and 0.70 ns of `make` on a 16-byte node are a high reading: std took 0.61 to 0.64 ns in the page's other runs ([Limits](performance.md#limits)).

`Allocator` is a context and a table of functions, called only when a container grows or is freed, so its indirect call costs nothing measurable. Its functions take each block's alignment, so a container of 32-byte vectors or cache-line structs gets blocks aligned for them. `free` takes the block's size too, so an allocator with size classes needs no header. `mem::heap` calls `malloc` up to `malloc`'s alignment and `aligned_alloc` above it, one compare on the common path.

**Cost.** An arena allocation calls nothing: it is a subtract, a compare and a branch, an add, a mask and a store. A debug build adds a store and an `assert` that the top is not past the end. `make_n` adds a compare with a constant, and a builder's `push` a compare with the room it found at `start`.

**Not chosen.**

- An allocator trait with bounds: every container would be generic over its allocator, one copy per allocator type. The function table gives one copy.
- Blocks of `malloc`'s alignment only, with over-aligned element types rejected at compile time, and a `free` without the size, std's first form: the first module that needed either would have changed every allocator and container.
- No check of the arena's end in release builds, as std's first arena had: an allocation that skipped the guard wrote other memory silently, and the compare costs nothing measurable on `make`.
- An `Error` from every arena allocation: every `make<Node>()` would need a destructuring and a test. `arena.allocator()` gives that path.

### Lists and slices

**Why.** `std::list`'s containers grow through one function that takes the list's fields and returns the new block. The function does not take the list's address, so a `List`'s address does not escape through it. `push`, `extend` and `reserve` are written `inline`, since `gcc -O2` otherwise often leaves them out of line, where the address escapes into them.

`SmallList` keeps a few elements inside the struct. Its capacity is a type argument read with `sizeof`, until integer generic parameters exist. `SegmentedList` keeps its elements in shelves that double, as Zig's `SegmentedList` does, so growth copies nothing and an element's address stays valid. An index finds its shelf with a count of leading zeros.

| Work | std | Other | Measured in |
| --- | --- | --- | --- |
| 400 million pushes, in C | a growth function that took values: 0.32 s | one that took the list's address: 0.98 s | the research report `goose-performance` |
| 2 million small adjacency lists | `SmallList`, in that report's prototype without an allocator pointer: 3.5 times faster, in 1.5 times less memory | a `List` on the heap per list | the same |
| two `SegmentedList`s pushed in turns into one arena | from 1.18 times as fast to 1.24 times the time | two `List`s | [How std compares](performance.md), over the page's eight runs, the same build moving by up to 31% between its two runs |
| random reads by `at` | 2.1 to 2.6 times the time | `List::at` | the same, at default flags |
| random reads by `at` | 1.2 to 1.3 times as fast | `std::deque` | the same, at default flags |

The lists shift with `memmove` and append with `memcpy`, as libstdc++'s `std::vector` and Rust's `Vec` do for elements that copy as bytes. All three call glibc's functions, which pick AVX2 or AVX-512 code at run time, so std has no SIMD code of its own there.

| Work | std | Other | Measured in |
| --- | --- | --- | --- |
| an insert and a remove at the middle of 1,000 `int`s | 40.41 ns | `std::vector`: 43.04 | [How std compares](performance.md#results), default flags, each pair together |
| the same | 39.98 ns | `Vec`: 39.96 | the same |
| extending a list by 8 `int`s at a time up to 4,096 | 1,235.95 ns | `std::vector`'s range insert: 2,063.97 | the same |
| the same | 1,231.93 ns | `Vec`'s `extend_from_slice`: 1,142.61 | the same |

std's extend takes 1.08 to 1.30 times `Vec`'s time across the page's builds ([Limits](performance.md#limits)). Every method that adds elements grows through `grow_for`, to the largest of the need, twice the capacity and 4, as Rust's `Vec` grows. So adding in batches costs amortized constant time per element.

`std::slice`'s `Slice<T>` is how std passes a typed array: two words. The C ABIs of x86-64, AArch64 and RISC-V 64 pass and return those in two registers. So a function that takes a `Slice<const int>` compiled to the instructions of one that takes a `const int *` and a `size_t` (clang 20, `-O2`, 2026-12-06). Its read-only form is the element type's `const`, `Slice<const T>`, as in C++'s `std::span<const T>`. The containers give their elements as one with `as_slice()`.

**Cost.** A `List` is 32 bytes on 64-bit targets, and a `SmallList` carries its inline storage, used or not. A program that imports `std::list` holds its growth function, and each module holds a copy of each method it uses per instance. A `SmallList` tests whether it is inline on each element access. `insert` and `remove` move every element after the index with one `memmove`. `swap_remove`, `last` and `truncate` touch at most two elements, and `extend` is one `memcpy`.

A `SegmentedList` is 56 bytes on 64-bit targets. Its `at` is a count of leading zeros, a load of the shelf's address and the element's load. Growth allocates a shelf and copies nothing but the table of shelf pointers.

A `Slice` is 16 bytes on 64-bit targets, and `std::slice` has no C file. `at` and `slice` add a compare in debug builds only, and each module holds a copy of each method it uses per instance.

**Not chosen.**

- A growth method that takes the list's address: the address escapes into it. The same pushes took three times as long in C in the research report `goose-performance` (2026-11-21, Ryzen 9 7900).
- One inline capacity for every small list: with 4 inline, the same lists built only 1.76 times faster than lists on the heap in the same report. So the capacity is the caller's choice.
- Integer generic parameters for `SmallList<int, 8>`: deferred (spec 8). A capacity type gives one implementation for every capacity today.
- `Vec<T>` and `std::vec`, Rust's names for the growable array: `std::types` names its vector types `Vec4f`, `Vec16u8` and the like, so `Vec<T>` read as one of them.
- Bounds checks on every element access of a container: `List`'s `at(i)` checks in debug builds only. A slice's `s[i]` and `at(i)` check in every build ([Arrays as slices](#arrays-as-slices)).
- `remove(i)` returning `(T, bool)`, as `pop` does: an index out of range is a mistake in the caller, a precondition as for `at(i)`. Every call would test a flag that is true whenever the caller's code is correct.
- Exact growth for `extend` and `resize`: adding in batches would reallocate on every call and cost quadratic time. `reserve(n)` stays exact for a caller who knows the total.
- An `extend` that forbids its own elements, as `String::append` does when it grows: the growth path of `extend` finds them again in the new block with a subtraction and a compare, so the rule goes away instead.
- An inline copy loop for short shifts: clang turns it into the same `memmove` call.
- A separate read-only view type beside `Slice<T>`: `Slice<const T>` already is one, with every method.
- An inline first segment for `SegmentedList`, as Zig's `SegmentedList(T, prealloc_item_count)` has: elements inside the struct would move with it, which breaks the one promise the type exists for. `SmallList` serves short lists that want inline storage.
- Fixed-size chunks for `SegmentedList`, as `std::deque`'s 512 bytes: an index is a shift and a mask instead of a count of leading zeros. But the table of chunks grows with the list, one pointer per chunk, and is copied as it grows. In an arena, that is the waste the type exists to avoid.

### Pools

**Why.** `std::pool` gives linked structures 4-byte links. A `Handle<T>` is a slot index into a `Pool<T>`, so a tree node with two links and an `int` shrinks from 24 to 12 bytes. The prototype of the research report `goose-performance` measured links of that size as self-relative offsets. They halved a list's nodes. The list's traversal was 2.4 times faster where that brought the list under the L3 cache, 1.26 times at 64 MB, and no faster when walked in order, in noisy runs. Handles were not measured against pointers.

A step through a handle reads the slots' pointer and the link. Unlike an offset from the link's own address, a handle stays correct when the node is copied.

**Cost.** A `Pool` is 40 bytes on 64-bit targets, and its slots are each the item's size rounded up to a multiple of 4. `at(h)` reads the slots' pointer and indexes from it, and each `add` compares the free list's head with the slots' count.

**Not chosen.**

- Self-relative references (`Rel32<T>`, an offset from the field's own address): copying the struct or calling a method on a temporary receiver breaks them silently. Cove cannot forbid either (NOTES.md, "Types that cannot be copied").
- Generation counters in handles and slots: they double a handle to 8 bytes and add a compare to every access. Goose has none either, and a stale handle reads a wrong value of the right type, inside the pool.

### Hashing and checksums

**Why.** `std::hash`'s trait `Hash` has one `inline` method, so a monomorphized map's copy calls its key type's hash, and can inline it. An integer or pointer hashes with one folded multiply. That is the cheapest hash whose low and high bits are both well mixed, as a Swiss table's bucket and tag need.

`Str` keys take foldhash's string hash: one folded multiply up to 16 bytes, and its long path above. It hashed faster than rapidhash at every length measured, 17 to 65,536 bytes. `hash::rapidhash` stays for stored hashes, since its outputs are published. SipHash, which resists keys chosen to collide, is opt-in through the key type, since it costs every lookup.

`crc32::update`'s portable code braids three lanes of 8-byte words, each through its own chain of table loads, where slice-by-8 had one chain. That made it 2.1 times as fast as slice-by-8 at 1 KiB and above, in plan `std-crc32-speed`'s measurements (2026-12-05, Ryzen 9 7900). On x86-64 it folds with carry-less multiplies 512, 256 or 128 bits wide, the widest the processor runs. It asks the processor at each call, unless the build's flags fix the fold. No `-march=x86-64-vN` level enables even PCLMULQDQ, so with compile-time choice alone a default build would run the tables. On AArch64 it runs the CRC32 instructions when the flags enable them.

| Work | std | Other | Measured in |
| --- | --- | --- | --- |
| a checksum of 4 KiB | 71.69 ns | crc32fast: 89.09 | [How std compares](performance.md#results), default flags, each pair together |
| a checksum of 4 KiB | 71.36 ns | libdeflate: 256.76 | the same |

The portable braid took 743.72 ns in std's `checksums_4_kib` benchmark (2026-12-06, Ryzen 9 7900).

**Cost.** An integer's or pointer's hash is two XORs and a folded multiply. A `Str`'s hash is inline, with one multiply, a shift and an XOR up to 16 bytes, and a call above. `rapidhash` is inline with two multiplies up to 16 bytes under a constant seed, and a call above with one more multiply per 16 bytes. `crc32::update` is a call, with 24 table loads in three chains per 24 bytes and 16 KiB of tables. On x86-64 its fold runs two carry-less multiply instructions per register of the fold's width. Choosing the fold at run time adds two costs, which a build whose flags enable VPCLMULQDQ and AVX-512 does not pay, nor one that defines `COVE_STD_NO_RUNTIME_SIMD`, which runs the fold its flags enable:

- a test of the processor's features per call, about 0.4 ns below 64 bytes and nothing measurable above, in plan `std-crc32-speed`'s measurements (2026-12-05, Ryzen 9 7900);
- libgcc's `__cpu_indicator_init`, 4.3 KiB of code that runs up to 13 `CPUID` or `XGETBV` instructions once at startup.

**Not chosen.**

- SipHash as the default hash, as Rust has it: every lookup would pay for resistance to chosen keys that most maps do not need.
- rapidhash for `Str` keys: two multiplies in a chain up to 16 bytes where foldhash has one, and slower above at every length measured. It spreads keys that differ only in their last bytes as well as the chosen hash does with its last xor-shift (plan `std-short-str-hash`, 2026-12-09).
- foldhash's one multiply without a last step: keys that differ only in their last bytes, such as `user_0001` to `user_9999`, crowded into few groups for some prefixes. A lookup took up to 78% longer.
- A second multiply to spread such keys: what the plan saves. `h ^ h >> 48` spreads them for a shift and an XOR.
- The identity hash for integers, as C++'s `std::hash<int>` is: a Swiss table takes its bucket from the low bits and its tag from the top bits. Consecutive integers would share tags in consecutive buckets.
- CRC-32 inside `std::hash` itself: it has target files, so a leaf of its own, `std::hash::crc32`, keeps them small. A program that only checksums holds no `std::string`.
- Slice-by-16 for CRC-32's portable code, crc32fast's fallback: 16 KiB of tables like the braid, and 1.7 times as slow at 4 KiB in plan `std-crc32-speed`'s measurements (2026-12-05, Ryzen 9 7900).
- A function pointer to CRC-32's fold, set at the first call: no faster than the test per call from 32 bytes up, and a mutable global.
- An `ifunc` resolver for CRC-32's fold: the attribute's string is not mangled, so the resolver would need an `[[export]]` name, a global C name in every program that imports the leaf. Every call would go through the PLT, and musl has no `ifunc`.

### Sorting

**Why.** `std::sort` is generic over `ops::Ord`, so each element type gets a copy whose comparison is C's `<` or a direct call of the type's `compare`. The C compiler inlines that call, where `qsort` calls a function pointer per comparison.

`sort::sort_with` sorts by a comparator, a pointer to a function. `sort::search_with` searches by one between an element and a key of any type. Each function passed gets its own copy (spec 8.5), so a comparator of the calling module, or any with link-time optimization, inlines as `<` does.

The sort sends short ranges to ipnsort's sorting networks, whose comparators are selects rather than branches, then to insertion and a merge of the two halves.

`sort::sort_stable` ports driftsort, Rust's stable sort. It does four things:

- It finds the runs already in order, or leaves short stretches as unsorted runs while the scratch holds two of them.
- It merges the runs in powersort's order.
- It sorts the unsorted runs by a stable quicksort through the scratch.
- Below 33 elements, it runs a small sort of 4- and 8-element networks, insertion and a bidirectional merge.

| Work | std | Other | Measured in |
| --- | --- | --- | --- |
| `sort`, 100000 random `int`s | 920815.56 ns, 7.45 times faster | glibc's `qsort`: 6857300.00 | [How std compares](performance.md#results), default flags |
| `sort_with`, 100000 random `int`s descending | 947252.19 ns | C++'s `std::sort` with a lambda: 3531947.50 | the same, each pair together |
| `sort_with`, 100000 random `int`s descending | 918070.12 ns | Rust's `sort_unstable_by`: 872518.69 | the same, each pair together |
| `sort`, 30 random `int`s | 58 ns | the sort before the networks, which insertion-sorted ranges of up to 20: 200 | std's `sorts_30_ints` benchmark, 2026-12-06, Ryzen 9 7900 |

[How std compares](performance.md#results) times `sort_stable` on 100000 random `int`s against three other sorts, each pair together, at default flags:

| Compared with | `sort_stable` | The other sort |
| --- | --- | --- |
| Rust's `sort` | 1215421.94 ns | 1195447.19 ns |
| C++'s `std::stable_sort` | 1218679.50 ns | 2550238.25 ns |
| `qsort` | 1210925.75 ns | 6980520.00 ns |

Its prototype was faster than Rust's `sort` on 32-byte records (Rust's time 1.05 to 1.16 times its own) and on strings (1.00 to 1.05), in plan `std-stable-sort`'s measurements (2026-12-06, Ryzen 9 7900).

**Cost.** `sort::sort` allocates nothing. It nests at most `2 * floor(log2 n) + 1` partitioning calls, the last of which turns to heapsort. It takes a buffer of 32 elements, at most 4,096 bytes, on the stack for its small sort. Each module that sorts a type holds a copy of the sort for it.

`sort::sort_stable` needs a scratch of up to `n` elements, at least `n - n / 2`:

- below 8 elements none, since it inserts;
- then a 4,096-byte stack buffer when that holds the scratch;
- else one allocation and one free, through the caller's allocator or `mem::heap`.

On one run, ascending or strictly descending, it makes `n - 1` comparisons. `sort::sort_stable_scratch` takes the caller's buffer and allocates nothing.

**Not chosen.**

- `sort::sort` taking a `Slice`: it would break every caller, for what the `Slice` methods already give.
- An in-place stable sort, Zig's block sort after WikiSort or Go's `SortStableFunc`: it needs no buffer, but moves the elements many more times than a buffered merge. `OUT_OF_MEMORY` with the elements unchanged, or `sort_stable_scratch`, covers the case where memory is short.
- Insertion up to 20 elements, as Rust's stable sort does: from 12 to 20 `int`s it took 1.37 to 1.96 times the small sort's time in plan `std-stable-sort`'s measurements (2026-12-06, Ryzen 9 7900). So the stable sort inserts only below 8.
- Glidesort, driftsort's predecessor: faster on some inputs, but several times the code, which is why Rust replaced it with driftsort.
- A merge sort alone, timsort's or powersort's: it merges random input that driftsort sorts by a stable quicksort.
- A vector sort for arithmetic keys in `sort`'s small sort, AVX-512 or Neon: it needs the element type, which needs specialisation (spec 8).
- A plain function-pointer comparator for `sort_with`, without `inline`: one copy of the generic would serve every comparator of an element type, so the C compiler would inline it only while a module used one. A typed comparator trait needs traits with type parameters, which Cove does not have.

### Heaps and deques

**Why.** `std::heap`'s `Heap<T>` gives the least element first by `ops::Ord`, as the searches, timers and event queues that use a priority queue want it. `Reverse<T>` gives the greatest first. `Heap<T>` is a 4-ary heap, with half the levels of the binary heaps of Rust, libstdc++ and Zig. It finds the least of 4 adjacent children by selects two compares deep. Its `pop` is Floyd's, which moves the free place to a leaf before the last element moves up, saving a compare per level.

| Work | std | Other | Measured in |
| --- | --- | --- | --- |
| 100,000 random `int`s pushed and popped | 2994724.00 ns | Rust's `BinaryHeap`: 3535786.00 | [How std compares](performance.md#results), default flags, each pair together |
| the same | 2982293.50 ns | `std::priority_queue`: 5638508.50 | the same |
| building a heap of 100,000 pairs, then popping the least and pushing it back with a key no smaller a million times | 39636028.00 ns | `BinaryHeap`: 60638142.00 | the same |

A vector minimum of the children, with SSE4.1 over 4 or AVX2 over 8, was slower than the selects in every case measured in plan `std-binary-heap`'s C prototype (2026-12-06, Ryzen 9 7900). So the module has no target files.

`heapify_with`, `push_last_with` and `pop_to_last_with` take a comparator for the steps over a slice, each function passed getting its own copy as `sort_with`'s does. `heapify`, `push_last` and `pop_to_last` are those steps by `sort::less<T>`. They compiled to the same instructions as before in plan `std-heap-with`'s prototype (2026-12-08, clang 20, `-O2`).

`std::deque`'s `Deque<T>` keeps a double-ended queue in one ring buffer of power-of-two capacity, with a front index and a length, so an index wraps with a mask. Rust's `VecDeque` takes any capacity and wraps by a compare and subtract. `Deque<T>` grows by resizing the block and moving the shorter run, through a function that takes and returns values, as `List`'s does.

| Work | std | Other | Measured in |
| --- | --- | --- | --- |
| a queue of 1,000 `int`s, a pop | 0.71 ns | `VecDeque`: 1.43 | [How std compares](performance.md#results), default flags, each pair together |
| the same | 0.72 ns | `std::deque`: 1.36 | the same |
| 100,000 pushes at the back into an empty deque | 31346.89 ns | `VecDeque`: 46068.59 | the same, a figure that takes one of two levels from run to run ([Limits](performance.md#limits)) |

Random reads are level with a hand-written C ring buffer, whose reads are the same instructions.

**Cost.** A `Heap` is a `List`, 32 bytes on 64-bit targets. `push` and `pop` cost O(log₄ n) compares and moves, and allocate only as `List`'s `push` does. Each module that uses a heap of a type holds a copy of its methods.

A `Deque` is 40 bytes on 64-bit targets. A push or pop is a compare, one store or load and two field updates, `at(i)` an add and a mask, and growth the allocator's `resize` and at most one copy of the shorter run. `reserve(n)` rounds up to a power of two, so a deque may hold up to twice what was reserved.

**Not chosen.**

- A decrease-key in `Heap`: each element's place would be kept in a second table, a store per level of every `push` and `pop` that every user pays. A search pushes again and skips the stale entry, which a 2007 study (UTCS TR-07-54) found faster for Dijkstra's search than a heap with decrease-key.
- A SIMD minimum of a heap's children: slower than two scalar selects at every size measured, and it needs bare integer keys, not the records a queue holds.
- A comparator inside `Heap<T>`: an `inline` parameter belongs to a call, not a struct, so a stored comparator is a function pointer called at every comparison. A key type with its own `ops::Ord`, as `Reverse<T>`, orders a `Heap` at no cost, and the `_with` steps over a `List` give a queue in any order.

### Maps and sets

**Why.** `std::map` is generic too, so each key type's hash and `==` are inlined into its copy of the probe loop, where a C hash table calls function pointers. Its layout is Abseil's control bytes with an 8-wide SWAR group. In a C prototype, that layout looked up identifier keys faster than Boost's 15-slot groups from 1,000 keys up to 10,000, and faster than ankerl's dense layout at 10,000.

The group is a leaf with target files, chosen at compile time, as std's SIMD code is wherever the flags decide ([Instruction sets](build.md#instruction-sets)). On x86-64 one SSE2 compare and movemask match 16 slots. On AArch64 a Neon compare matches 8, as Abseil's does. The map measures as below. Its rows from How std compares have foldhash's string hash and the probe inlined into every lookup.

| Work | std | Other | Measured in |
| --- | --- | --- | --- |
| identifier keys, 10,000, a hit | 9.9 ns | Boost's 15-slot groups: 12.7; ankerl's dense layout: 16.1 | plan `std-map`'s C prototype, committed 2026-12-04, Ryzen 9 7900 |
| 1,000 integer keys, hits | SSE2 group: 0.845 times SWAR's time | SWAR group | a scratch benchmark of plan `std-simd-pass-leaves`, 2026-12-05, Ryzen 9 7900 |
| 1,000 integer keys, misses | SSE2 group: 0.808 times SWAR's time | SWAR group | the same |
| a `Map<Str, uint32_t>` of 10,000 identifiers, a hit | 5.37 ns | Rust's `HashMap` with foldhash: 5.91 | [How std compares](performance.md#results), default flags, each pair together |
| the same, a miss | 2.87 ns | the `HashMap`: 3.04 | the same |
| the same, a hit | 5.60 ns | Abseil's `flat_hash_map`: 11.52 | the same |
| the same, a miss | 3.00 ns | `flat_hash_map`: 7.35 | the same |
| keys of 17 to 51 bytes, a hit | 7.24 ns | the `HashMap`: 7.96 | the same |
| keys of 17 to 51 bytes, a miss | 4.34 ns | the `HashMap`: 4.43 | the same |

`std::set` shares the map's table, which is not generic over the slot, and pays nothing for values.

`std::ordered` is a B-tree of 512-byte nodes. Each node is scanned from the left to the first key not less. Its slots hold whole entries, so that a walk reads them in order.

| Work | std | Other | Measured in |
| --- | --- | --- | --- |
| an `OrderedMap<uint64_t, uint64_t>` of 1,000,000 random keys, a hit | 155 ns | Abseil's `btree_map`: 183 | [How std compares](performance.md#results), default flags, each pair together |
| the same, a hit | 149 ns | Rust's `BTreeMap`: 210 | the same |
| the same, a hit | 154 ns | C++'s `std::map`: 282 | the same |
| the same, a hit | 161 ns | Zig's `Treap`: 776 | the same |
| a walk, per entry | 4.8 to 5.4 ns | `btree_map`, `BTreeMap`, `std::map` and `Treap`: 11.3, 16.9, 122 and 121 | the same |
| a range of 16 entries from a key | 231 to 255 ns | the same four: 333, 494, 2,096 and 2,500 | the same |
| identifier keys, a hit | 89.93 ns | `BTreeMap`: 86.77 | the same |

On identifier keys, std is behind `BTreeMap` beyond the spreads in this pair, which [Limits](performance.md#limits) describes.

**Cost.** A map lookup is a hash and usually one probe of a group of control bytes and one key comparison. A `Map` or a `Set` is 48 bytes on 64-bit targets, and its table is one block of `cap * (slot + 1)` bytes. A growth hashes every key again.

An ordered map's lookup reads a few nodes, each scanned to the first key not less. An insert or remove moves the later slots of one node, and of a few more when a node splits or merges.

**Not chosen.**

- A portable group of 16 bytes in vector types, as the other portable SIMD code is: a vector compare has no movemask, and narrowing its lanes to a bit per slot took two multiplies per match. On 1,000 integer keys it took 1.06 times SWAR's time on hits and 1.41 on misses, in a scratch benchmark of plan `std-simd-pass-leaves` (2026-12-05, Ryzen 9 7900).
- Boost's 15-slot groups with an overflow byte for `std::map`: misses end sooner in full tables, but the code is larger. At the compiler port's sizes, 1,000 to 10,000 keys, it measured slower.
- ankerl's dense layout, the entries in one array beside an index: the fastest to iterate and the best up to about 1,000 keys. But its lookups are slower once the table leaves the L1 cache, since each takes two dependent loads.
- A seed per map, as Rust's maps have: every hash would pay for a defence that only keys from untrusted input need. A key type whose `Hash` calls `hash::siphash13` opts in.
- A `Set` as a `Map` with a one-byte value: C has no zero-size member, so every slot would carry the byte and its padding. A `Str` slot would grow from 16 to 24 bytes.
- A red-black tree for `std::ordered`, C++'s `std::map`: a node and a pointer per key. At 1,000,000 keys, in plan `std-ordered-map`'s prototype, its hits took 3.3 times the B-tree's time and its walks 39 times (2026-12-06, Ryzen 9 7900).
- A node's keys and values in separate arrays, as Rust's nodes keep them: a walk could not return one address per entry.
- A SIMD search of a node for integer keys: in the same prototype, a vectorized count of the keys less took 1.22 times the linear search's time on a `uint64_t` map and 0.96 times on a set. Choosing it per key type needs specialisation.
- A comparator stored in the map: every comparison would be an indirect call. A key type with its own `ops::Ord` gives any order, inlined.

### Bit sets

**Cost.** A `BitSet` is 32 bytes on 64-bit targets, with one bit per integer of its range in its words. `insert`, `remove`, `flip` and `contains` are a load, a shift and a store or a test. A walk is a `ctz` and an add per element, and a load per word.

On x86-64, `BitSet::count()` runs AVX-512's `vpopcntq` where the processor has it, else Harley–Seal's carry-save adders, one popcount per 64 words. It asks the processor at each call, unless the flags enable VPOPCNTDQ or the build defines `COVE_STD_NO_RUNTIME_SIMD`. A program that calls it then holds libgcc's `__cpu_indicator_init`.

| Work | std | Other | Measured in |
| --- | --- | --- | --- |
| `count()` on 1,048,576 bits, on a Ryzen 9 7900, where it chooses `vpopcntq` | 0.88 to 0.93 µs | C++'s and Rust's popcount per word: 6.2 to 6.5 µs | [How std compares](performance.md), default flags, 2026-12-10, at commit 4794612f |
| the same, with `COVE_STD_NO_RUNTIME_SIMD`, which runs SSE2 Harley–Seal | 2.6 to 3.1 µs | | `cove test --bench` of `tests/std` in plan `std-bit-set`'s measurements, 2026-12-08 |
| a walk of a half-full set, at default flags | `while (it.next(&i))`: 294,000 to 304,000 ns | std's first form, whose `next()` returns the element: 350,000 to 354,000 ns | 2026-12-09 |
| the same, with `x86-64-v3` | 217,000 to 225,000 ns | the first form: 252,000 to 256,000 ns | the same |

**Not chosen.**

- A bit-set walk whose `next()` returns the element or `NOT_FOUND`, std's first form: the C compiler kept the index as a value of its own. A walk of a half-full set took 14 to 18% longer than `while (it.next(&i))`, as the table above shows.
- A fixed-size `BitSet<N>`: it needs integer type parameters (spec section 9). A `BitSet` resized once, from an arena, serves meanwhile.
- Compressed bitmaps such as Roaring: another structure, for sparse sets over a large range, not a replacement for a dense bit set.

### Strings and text

**Why.** `std::string` and `std::text` treat strings as bytes, conventionally UTF-8, with a checked `Utf8` made only by validation or by a conversion whose output is valid UTF-8. A `String` is always null-terminated, keeps short contents inline and takes its blocks from a `std::mem` allocator. A failed allocation returns `OUT_OF_MEMORY` from `std::error`, which must-use makes the caller check.

`append`'s body is small, and its growth is a call of an out-of-line function. `String` keeps its inline bytes inside the struct. With it, an `inline` growth path or an inline copy of short data made gcc 13 stop inlining `append` in measured C versions. Those versions then ran up to 1.7 times slower, in plan `string-update`'s measurements (2026-11-23, gcc 13.3 and clang 18.1).

`append` tests the heap bit once and stores the terminator before `memcpy`. It does so because a `char` store may alias the bit's word, and a terminator stored after the copy had its address loaded again after the call. With both changes, building a long string got 1.5 times faster with gcc 13.3 and clang 18.1, in plan `string-append`'s measurements (2026-11-24, Ryzen 9 7900). Growth rounds the capacity up to fill glibc's `malloc` chunk. So strings built from pieces took 4 to 9% less memory in the research report `string-performance` (2026-11-23, Ryzen 9 7900).

`utf8::validate` asks the leaf `std::text::utf8::scan` for a prefix it knows valid, and decodes the rest. On x86-64 the leaf tests whole 64-byte blocks for ASCII with SSE2. From the first block that is not all ASCII, it runs John Keiser's and Daniel Lemire's validator, simdutf's lookup algorithm, with AVX2 or SSSE3, the widest the processor runs. Each kernel skips an ASCII run in a loop of its own.

No `-march=x86-64-vN` level below v3 enables AVX2, so a default build asks the processor per call. The user decided this on 2026-12-06: compile time where the flags decide, run time where they cannot, and `COVE_STD_NO_RUNTIME_SIMD` to turn the asking off ([Instruction sets](build.md#instruction-sets)). On AArch64 the leaf runs the validator in Neon. Elsewhere it tests ASCII in 8-byte words, 32 bytes a step, the last word overlapping.

| Work | std | Other | Measured in |
| --- | --- | --- | --- |
| validating 64 KiB of ASCII with an é every 1 KiB | 542.14 ns | simdutf: 762.57 | [How std compares](performance.md#results), default flags, each pair together |
| the same | 542.19 ns | `str::from_utf8`: 1,983.66 | the same |
| the same, before the plan | 1,960 to 1,981 ns | | plan `std-text-speed`'s measurements, 2026-12-06, Ryzen 9 7900 |
| validating 64 KiB of Cyrillic | the AVX2 kernel: 2,730 to 3,300 ns | std before the plan: 32,600 | the same |

The 1,983.66 of `str::from_utf8` is the higher of the two levels it takes between runs: 1,251.16 and 1,265.87 in its other runs at default flags. A loop of 64 bytes a step also ends a code-layout swing: the old 8-byte loop ran at half speed in builds where it crossed a 64-byte line.

`utf8::count` counts in the same leaf. On x86-64 from 32 bytes, it counts 128 bytes a step in AVX2 where the validator's kernel is AVX2, chosen in the same way, its last bytes one masked register that ends at the text's end. Elsewhere, and below 32 bytes, it counts 16 bytes a step in portable vectors, then 8-byte words with a masked last word. SSSE3 adds nothing to a count, so a processor without AVX2 runs the portable code.

| Work | std | Other | Measured in |
| --- | --- | --- | --- |
| counting 64 KiB of Cyrillic | 446 to 456 ns | simdutf: 463 to 477 | [How std compares](performance.md) |
| the same | 446 to 456 ns | Rust's `chars().count()`: 1,778 to 1,799 | the same |
| the same, by the portable vectors alone | 805 to 852 ns | | before plan `std-utf8-count-speed`, 2026-12-06, Ryzen 9 7900 |

Texts from 7 bytes up count at or close to simdutf's time, in plan `std-utf8-count-speed`'s measurements (2026-12-06). `ascii::equals_ignore_case` takes 16 bytes a step in portable vectors. On 4 KiB that takes 0.06 times the time of its byte loop, in plan `std-simd-pass-text`'s measurements (2026-12-05, Ryzen 9 7900).

`Str::find` works in three stages:

- It tests the needle's first and last bytes at its first candidate.
- It lets `memchr` skip on the rarer byte of the pair that the Rust crate `memchr`'s rank table rates rarest.
- Once candidates come closer than 512 bytes apart on average, it hands the rest to a pair search of 64 starts a step, in AVX2 when the processor has it. There, that search starts to beat `memchr` restarting at each one.

The search lives in the leaf `std::string::search`, written in vector types. On x86-64 the leaf reads `nmmintrin.h`, SSE4.2's header, for `find_any`'s byte shuffles and `pcmpestri`, which vector types cannot write. It does not read `immintrin.h`, nine times its size. A check that finds the header cache warm takes 0.05 s either way (2026-12-07, Ryzen 9 7900). A first `cove check` of a file importing `std::string`, with the release `cove`, takes:

| Header | First check |
| --- | --- |
| none | 0.31 s |
| `nmmintrin.h` | 0.59 s |
| `immintrin.h` | 2.7 to 4.8 s |

`Str::rfind` runs the same stages from the end, with a pair search of its own. `Str::find_any` compares a set of up to 3 bytes byte by byte. It looks larger ones up in Wojciech Muła's nibble tables, 32 to 128 bytes a step with AVX2, and a text below 32 bytes with SSE4.2's `pcmpestri`.

| Work | std | Other | Measured in |
| --- | --- | --- | --- |
| `find`: "tehn", whose rarest bytes are frequent, nowhere in 64 KiB of words | 721.96 ns | `memchr::memmem`: 862.40 | [How std compares](performance.md#results), default flags, each pair together |
| `find`: "the zebra" | 5,582 to 5,813 ns before the plan, 415 to 428 after it | `memchr::memmem`: 815 to 831 | plan `std-text-speed`'s measurements |
| `rfind`: "tehn" nowhere in 64 KiB of words | 725.81 ns | `memchr::memmem::rfind`: 25,762.88 | [How std compares](performance.md#results), default flags, each pair together |
| the same | 730.97 ns | `str::rfind`: 22,768.60 | the same |
| `find_any`: none of "xyz" | 706.94 ns | `memchr::memchr3`: 633.94 | the same |
| `find_any`: none of 8 bytes | 1,461.61 ns | `strcspn`: 2,611.70 | the same |

`String`'s `compare` picks each string's layout with masks and compares 8-byte words. Plan `std-string-additions` measured `sort::sort<String>` against Rust's `sort_unstable`:

| Work | std | Other | Measured in |
| --- | --- | --- | --- |
| `sort::sort<String>`, 100,000 random strings | 5.25 ms | Rust's `sort_unstable`: 5.96 | plan `std-string-additions`'s measurements, 2026-12-06, Ryzen 9 7900 |
| the same, identifiers that share prefixes | 7.38 ms | Rust's `sort_unstable`: 6.66 | the same |

**Cost.** A `String` is 32 bytes on 64-bit targets, with 22 inline. A program that imports `std::string` also holds the C files of `std::error`, `std::mem` and `std::list`, whose growth function its `reserve` calls.

`utf8::validate` below 64 bytes does no block work, so a short text costs the portable words. On x86-64, a text with a block that is not all ASCII costs a test of the processor's features per call of the kernel, unless the flags enable AVX2 or the build defines `COVE_STD_NO_RUNTIME_SIMD`. So does each `utf8::count` from 32 bytes, and each pair search of `Str::find`. Unless one of those holds, a program that imports `std::string` or `std::text::utf8` holds libgcc's `__cpu_indicator_init` and runs it at startup, as one that calls `crc32::update` does.

`Str::find` ranks the needle only after its first candidate fails, about 0.4 to 0.5 ns per needle byte. A program that imports `std::string` holds memchr's 256-byte rank table. Both are from plan `std-text-speed`'s measurements (2026-12-06, Ryzen 9 7900). `Str::rfind` costs what `find` does, from the end. `Str::find_any` builds its set at every call, about 1 to 4 ns. On x86-64 a text below 32 bytes costs a test of SSE4.2 per call, unless the flags enable it, as `-march=x86-64-v2` and above do, or the build defines `COVE_STD_NO_RUNTIME_SIMD`. `String`'s `compare` picks each string's layout with masks rather than a branch and compares 8 bytes a step.

**Not chosen.**

- A string type per encoding, or a trait over encodings: strings are bytes, and other encodings are handled by conversion functions.
- Aborting on a failed allocation, as rapidstring's unchecked growth effectively does: the caller gets a result it must check.
- A 40-byte `String`, the allocator pointer beside a 30-byte inline buffer: 25% larger. It is faster on strings of 23 to 30 bytes, which it keeps inline, and slower over large collections of short strings. Sorting a million short `String`s took 1.3 times as long in plan `string-update`'s measurements (2026-11-23, gcc 13.3 and clang 18.1).
- Inline compares and copies of short strings before `memcmp` and `memcpy`, as Goose does: in plan `string-update`'s measurements (2026-11-23, gcc 13.3 and clang 18.1), equality gained at most 9% with clang and 2% with gcc at `-O2`. A short copy inside `append` cost gcc its inlining.
- A 16-byte vector test for ASCII in `utf8::validate`'s portable path: it was faster on long ASCII, but it tests 16 bytes before every character. On Cyrillic it measured 1.9 times as slow as the old `validate` in plan `std-simd-pass-text`'s measurements (2026-12-05, Ryzen 9 7900). The portable path now tests words 32 bytes a step instead, and only where its first word is ASCII, which costs a non-ASCII character one 8-byte test, as before.
- An SSE2 Keiser–Lemire validator for x86-64 processors without SSSE3: SSE2 has no byte shuffle, which the lookups need, and simdutf has no such kernel either. With run-time choice, only processors from before 2006 would run it, and the SSE2 ASCII blocks already serve them for ASCII. On them, mixed text is estimated to validate up to half again as slowly, since the decoder asks `valid_prefix` at each ASCII byte and that call now tests the processor's features. It could not be measured here.
- Keiser–Lemire in portable vectors, with no target file: its three tables are looked up by an index known only at run time, which portable vector types cannot express. So it needs `pshufb` or `tbl`.
- Vectors alone for `Str::find`: 5.4 times slower than `memchr` when the needle's first byte is rare, in plan `std-simd-pass-text`'s measurements (2026-12-05, Ryzen 9 7900), as glibc's `memchr` reads 32 or 64 bytes a step.
- Two-Way for `Str::find`, which memchr's `memmem` uses for needles above 32 bytes and when its prefilter stops paying: it bounds the worst case to linear time, but it is about 150 lines. No measured row needs it, so `find`'s worst case stays `len * needle.len` (deferred by the user, 2026-12-06).
- Two-Way or Rabin–Karp for `Str::rfind`, as memchr's reverse finder `FinderRev` runs them: it has no prefilter, and took 15 to 68 times `rfind`'s time on the needles measured in plan `std-string-additions`'s measurements (2026-12-06, Ryzen 9 7900).
- `pcmpistri` for `Str::find_any`, as glibc's `strcspn` uses it: it stops at a zero byte, so it needs a terminated text, which a `Str` is not. `pcmpestri` past 31 bytes of text or 16 bytes of set: it reads 16 bytes a step where the nibble tables read 32 to 128, and holds no more than 16 bytes of set.
- `find_any`'s nibble tables written to an array and loaded as vectors: byte stores read back by one 16-byte load cannot be forwarded, so the load waits for the cache. A call on a 72-byte text took 41 cycles against about 10 with the tables built in four 64-bit integers, in the same measurements.
- A keyed `string::sort` for `String` arrays, sorting 8-byte prefixes with views and indexes and then moving the strings: in the same measurements, it was 2.3 times as fast as Rust's `sort_unstable` on random strings with its buffers reused. But it ran at 0.86 of its speed on identifiers that share prefixes with a fresh allocation per call, whose 5.6 MB cost about 2 ms in page faults. It cost about 45 more lines.

### Numbers as text

**Why.** `std::fmt` writes a float as the shortest decimal that reads back, through a port of Żmij. Żmij takes one multiply by a power of ten per conversion where Schubfach takes two or three, and its author has formally verified it. The port keeps its arithmetic exactly, since a slip would print wrong digits for values only an exhaustive check finds. Every float is checked, opt-in, against the C library's own conversions.

The functions of `std::fmt` write into the caller's buffer of `fmt::BUFFER_SIZE` bytes, which every value's text fits, so they allocate nothing and check nothing. Appending to a `String` goes through such a buffer and `append`'s doubling. Integers are written four digits per step once their digits are counted, as Rust's itoa does. Decimal texts of up to 19 digits are read eight digits a step.

Reading numbers back ports fast_float's Eisel–Lemire conversion: one 128-bit multiply by a power of ten, which a published proof shows needs no fallback for up to 19 significant digits. It shares the table of powers with formatting. Some longer texts the first 19 digits cannot decide. For those, `std::fmt` compares the digits with the point halfway between the results for the first 19 digits and the next number up, as fast_float's digit comparison does, but it reads only the digits down to that point's last. That makes it faster than `strtod` on long texts.

Integer arithmetic alone, with no Clinger fast path, makes the result independent of the rounding mode a program sets. A parser reads a whole `Str`, so the common call tests one `Error` rather than an error and a length. A tokenizer finds a number's end before parsing it.

| Work | std | Other | Measured in |
| --- | --- | --- | --- |
| `format_int` | 4.88 ns | `snprintf`'s `%lld`: 26.10 | [How std compares](performance.md#results), default flags, each pair together |
| `format_double` | 16.48 ns | `%.17g`, which writes more digits: 312.14 | the same |
| `parse_double` | 15.72 ns | `strtod`: 94.07 | [How std compares](performance.md#results), default flags, each pair together |
| 781-digit texts at a halfway point | 0.49 µs | `strtod`: 1.04 | `tests/std`'s `against_strto` benchmark, in plan `std-parsing-follow-ups`'s measurements, 2026-12-05 |

**Cost.** `fmt::format_double` is two 64×64→128-bit multiplies against a 10,672-byte table of powers of ten, one by 10 and a few compares. A program that imports `std::fmt` holds that table, unless link-time optimization, on by default in release builds, drops it unused.

`fmt::parse_double` is one pass over the text and usually one such multiply. A text past 19 significant digits near a halfway point takes the exact path: about 700 bytes of stack, and about 0.5 µs at 781 digits, where `strtod` took 1.0 in plan `std-parsing-follow-ups`'s measurements (2026-12-05).

**Not chosen.**

- A capacity parameter on `fmt::format_double` and its siblings: every value's text fits in `fmt::BUFFER_SIZE` bytes. A capacity would either be checked, a compare that no caller with such an array needs, or be trusted, and say nothing more.
- Ryu and Dragonbox: Dragonbox overtook Ryu, and Żmij, a Schubfach-family algorithm with yyjson's single multiply, overtook Dragonbox, which is also larger. Its author measured Żmij 68% faster on dtoa-benchmark.
- JavaScript's and Rust's layouts of a float, fixed up to 10^21 (`100000000000000000000`) or never scientific (`1e300` in 301 characters): they give long texts for nothing. `std::fmt` takes {fmt}'s and Python's bounds and C's `e+16` exponent.
- `100.0` for an integer value, as Python writes it: it marks a float for a reader at a byte's cost. A caller who needs a float literal can test the text for `.` and `e`.
- `strtod` behind a facade for parsing: it reads the program's `LC_NUMERIC` locale, so after a `setlocale` it may read `1.5` as 1. It needs a null-terminated copy of a `Str`, and it reports through `errno`.
- Clinger's fast path, one floating-point multiply or divide for short significands: its result depends on the rounding mode, which fast_float probes on every call. Eisel–Lemire is correct for those texts too.
- A parser that returns how much of the text it read: every number the compiler reads is a whole string, and the common call would test a length besides the `Error`.
- A leading `+`, whitespace, digit separators and hexadecimal floats: each is a decision about input std reads nowhere, and a form can be added later without breaking a caller.
- fast_float's digit comparison as written: it computes its candidate again and reads up to 769 digits whatever the value. On the 781-digit halfway texts the design was first measured on, it took 0.85 µs where `strtod` took 0.63, in plan `std-parsing-follow-ups`'s measurements (2026-12-05).
- An exact division of big integers, a quotient bit at a time, the first version: 4.4 µs on the benchmark's texts, where `strtod` took 1.0, in plan `std-parsing-follow-ups`'s measurements (2026-12-05).
- Simple Decimal Conversion, as in Wuffs and Rust's `dec2flt`: it needs a decimal shifter and two generated tables, where the digit comparison needs neither.

### Builders and writers

**Why.** `std::string`'s `Builder` builds text in a block of its own, five words with the failure, rather than wrapping a `String`. A `String`'s fast paths test the heap bit and expect the inline layout, which suits short strings. A builder's text is usually longer, and a builder that wrapped a `String` was 1.63 to 1.71 times slower, in plan `std-string-builder`'s measurements (2026-12-06, Ryzen 9 7900).

The appends of `Builder` return nothing. The first failure is kept in the builder, later appends do nothing, and `finish()` or `error()` reports it once. So a long run of appends is a compare and a `memcpy` each, with no test between them, and `finish()` hands its block to a `String` without a copy. `mem::failing` makes it a fixed buffer, which keeps a piece that does not fit as `OUT_OF_MEMORY`.

`std::fmt` adds methods to the builder: numbers formatted straight into its spare room, and `printf`. `printf` copies literal bytes as it scans them, writes `%d`, `%u`, `%s`, `%.*s` and `%c` itself, and hands any other conversion, with the rest of the format, to `vsnprintf`.

| Work | std | Other | Measured in |
| --- | --- | --- | --- |
| a diagnostic line by eight appends | 11.5 to 11.7 ns | Rust's `push_str` with `itoa`: 13.52 | [How std compares](performance.md#results), default flags, each pair together |
| the same | 11.5 to 11.7 ns | `std::string` with `std::to_string`: 19.03 | the same |
| the same line by one `printf` | 29.8 to 30.1 ns | `snprintf`: 60.35 | the same |
| the same | 29.8 to 30.1 ns | {fmt}'s `format_to`: 68.67 | the same |
| the same | 29.8 to 30.1 ns | Rust's `write!`: 44.22 | the same |
| the same | 29.84 ns | Zig's `print`, whose format is parsed at compile time: 18.53 | the same |

The appends are std's faster path. `string::Writer` is a context and a table of one function, `Allocator`'s shape. It serves code that writes to a sink it does not know: a `Builder` or an `io::FileWriter`, each keeping its own first failure.

**Cost.** A `Builder` is 40 bytes on 64-bit targets. An append is a compare and a `memcpy`, and a number append a compare and the number's formatting. `printf` is a scan of its format, with one call of `vsnprintf` for a conversion it does not write, and two when the text does not fit. A program that imports `std::string` holds `Builder`'s growth function, and a write through a `Writer` is an indirect call.

**Not chosen.**

- A format-string engine of std's own for every conversion, or `{}` placeholders: it would reimplement C's `printf`, floats in `%f`, `%e` and `%g` included, which `std::fmt` does not write. `Builder::printf` writes the conversions of diagnostics and generated code itself, and hands the rest to `vsnprintf`.
- A buffer inside `Writer`, as Zig's `std.Io.Writer` and {fmt}'s internal `buffer` keep, so that most writes skip the indirect call: code that knows its sink calls it directly. Eight writes through `Writer` built the diagnostic line in 30.94 ns, against 9.75 for the builder's own appends, in plan `std-string-builder`'s measurements (2026-12-06, Ryzen 9 7900).
- `printf` on `Writer`: `vsnprintf`'s output cannot be streamed, so its tail would still need a buffer of the text's size. One engine written against `Writer` took 41 to 46 ns where the builder's own took 25.58, in the same measurements.
- Formats parsed at compile time, as Zig's `print` and {fmt}'s `FMT_COMPILE` do: Cove would have to lower a literal format to appends itself, a compiler feature, recorded in the roadmap.
- A `Builder` that wraps `String`: 1.63 to 1.71 times slower, in the same measurements.

### Files and paths

**Why.** `std::io` gives `stdio.h` readable names and methods, such as `file.write_line(s)` and `io::open_file(path, io::READ)`. It returns errors as values: an `Error` after the results, made from `errno` only when the C call failed. End of file stays C's `EOF`, `NULL` or short count.

The text of `std::io` is a `Str`, written by `fwrite` with its length, as `std::string` takes text everywhere. A literal's length is counted at compile time, and a `String`'s length is known. Only a C string pays the `strlen` that `fputs` paid inside. Every `fwrite` still costs a call and stdio's checks, about 6 ns. glibc's lock does not explain that, since glibc skips the lock in a process of one thread. Only a buffer of std's own removes them. `io::FileWriter` keeps one in the caller's array, as Zig's `File.Writer` does, so it allocates nothing, and a write is a compare and a `memcpy` into it.

| Work | std | Other | Measured in |
| --- | --- | --- | --- |
| eight writes a line | `fwrite`: 46.28 ns | `fputs`: 48.98 | plan `std-io-str`'s measurements, 2026-12-06, Ryzen 9 7900 |
| a diagnostic line as eight pieces, through a `FileWriter` over 64 KiB | 11.40 ns | Rust's `BufWriter::write_all`: 11.23 | [How std compares](performance.md#results), default flags, each pair together |
| the same | 11.36 ns | an `fwrite` per piece: 42.09 | the same |
| a line and its newline | 3.53 ns | `BufWriter`: 3.27 | the same |
| the same | 3.46 ns | `fputs` and `fputc`: 10.07 | the same |
| `File::write_line` | 8.93 ns | `fputs` and `fputc`: 10.41 | the same |
| a line formatted through `Builder::printf`, then `write` | 31.26 ns | `fprintf`: 66.49 | the same |
| the same | 31.29 ns | `write!` on a `BufWriter`: 40.49 | the same |
| the same | 31.61 ns | Zig's `print`, whose format is parsed at compile time: 19.77 | the same |

A path is a `Str` too, as Zig's and Go's are. A function that takes one copies it with a null byte into a 4,096-byte `io::PathBuffer` on its own stack. That is Linux's own limit, so every path the system takes fits and nothing allocates. The function refuses a path that holds a null byte, which C would read cut short as another file's name. The copy took 5.6 to 6.4 ns on paths of 15 to 235 bytes, where a `stat` of a missing file took 1,068 ns, in plan `std-path-conventions`'s measurements (2026-12-06, Ryzen 9 7900, WSL2).

`io::File` stays C's stream, shared with C code in the same process. Whole files are for descriptors, which read them 19 to 26% faster than stdio in the same measurements. `open_file` opens its streams close-on-exec, as Rust, Go and Zig open their files, so a program the process starts does not inherit them. `remove` and `rename`, which name files by path and touch no stream, are `std::fs`'s.

**Cost.** A path costs a `memchr` and a `memcpy` of its bytes, about 6 ns, and 4 KiB of stack in the frame of the function that takes it. That function is not `inline`, so that its callers' frames stay small. A write tests the text's length, which the C compiler drops for a literal, and `read_line` adds a `strlen`.

A `FileWriter` is 40 bytes on 64-bit targets, with the caller's buffer beside it. Its write is a compare and a `memcpy`, and its byte a compare and a store, with a call of an out-of-line function when the buffer must drain. A drain is one `write(2)` per buffer, after an `fflush` and a lock of the stream, which cost no system call when nothing else wrote to it. `std::io` reads `unistd.h` for it: about 30 to 40 ms of a cold build's first header read, and nothing once the header cache holds it (plan `std-filewriter-drain`'s measurements).

**Not chosen.**

- `const char *` text in `std::io`'s writes, its first form, or a second write for C strings beside the `Str` one: Cove has no overloading, so every write would have two names. `string::view(p)` costs what `fputs` paid.
- A path type, always null-terminated as `String` is: the C call would be free, but every path built from a `Str`, such as a slice of another path or a join, would pay the same copy to become one. Every API would convert between the two.
- `const char *` paths, or a second function for them: Cove has no overloading, so each operation would have two names. The copy is under 1% of the cheapest system call that takes a path.
- A small stack buffer with a copy on the heap above it, as Rust's 384 bytes: in C, a 4 KiB buffer cost what a 384-byte one did, since clang adds no stack probes. `malloc`, a copy and `free` took 10.8 ns where the stack copy took 5.6.
- A `File` over descriptors in place of C's stream, as Rust's and Zig's are: `stdout.printf` and C code's `printf` would write through stdio's buffer while std's writes went straight to the descriptor. Mixed output would come out of order, and every C library that takes a `FILE *` would need a second type.
- Aliases in `std::io` for `remove` and `rename`, which moved to `std::fs`: one operation would have two names in two modules, and code would have a name to change later.
- A buffer in `File`'s own writes: they keep stdio's order with every other stdio call on the stream, which a second buffer would break.
- A `FileWriter` that flushes by itself, on every newline or when it goes out of scope as Rust's `BufWriter` does on `Drop`: Cove has no destructors. A flush per newline costs a system call a line, which is what makes Rust's `writeln!` to standard output slow. As with Zig's `File.Writer`, the program calls `flush()`.
- Draining a `FileWriter` with `fwrite`, its first form: glibc's `fwrite` through a buffered stream fills the stream's buffer first. A drain of 64 KiB through the default 4 KiB buffer was two `write` calls and a 4 KiB copy. Writing a line and its newline took, in plan `std-filewriter-drain`'s measurements (2026-12-09, Ryzen 9 7900, WSL2):

    | Drain | A line and its newline |
    | --- | --- |
    | `fwrite` | 4.06 to 4.19 ns |
    | one `write` | 3.51 to 3.56 ns |
    | Rust's `BufWriter` | 3.65 to 3.94 ns |

- Telling programs to give a `FileWriter` an unbuffered stream with `setvbuf`: as fast, but every program would need the step, and `stdout`'s buffer is shared with the rest of the program.
- Writing into the C library's `FILE` buffer through its fields, as {fmt} 11 and later do: the fields are glibc's private ones, musl's differ, and std's target files are chosen by architecture, not by C library.
- `io::printf` and `File::printf` formatting through `std::fmt`'s `Builder::printf` over a stack array: a diagnostic line took 37.67 ns against `vfprintf`'s 73.54 in plan `std-io-str`'s measurements (2026-12-06, Ryzen 9 7900). But every program that imports `std::io` would compile `std::fmt`, which added 0.11 s to a cold build of a one-line program. `Builder::printf` with a `FileWriter` is faster still for code that formats a lot.
- Re-exporting all of `stdio.h` from `std::io`: `std::io` is an API of its own, so it passes on only the six names that its functions and methods need with no other import (`FILE`, `stdout`, `EOF`, `size_t`, …).
- End of file as an error for every read: every loop would handle an error at the end of every file. Only `read_exact`, which asks for a fixed number of bytes, treats an early end as one, as Rust's `read_exact` does.

### The simdutf binding

**Why.** `std::text::simdutf` is std's first binding, after `std::io`'s style: a facade over simdutf's C API. Its `validate` and `count` keep `std::text::utf8`'s names, signatures and results, and it passes on utf8's other names. So `import std::text::simdutf as utf8;` switches a program to it with one line. Its failures are `std::error`'s codes, not simdutf's kinds.

Its raw C names stay reachable through `std::text::simdutf::raw`, a module that only imports the header. That module also links the C++ runtime, on a second `import c` line naming the same header, so that `-lstdc++` comes after `-lsimdutf`. A static `libsimdutf.a` is C++, and simdutf's pkg-config file does not list the runtime. The binding is opt-in, since it needs a library that Ubuntu 24.04 does not package, and nothing else in std imports it.

**Cost.** A call of a `std::text::simdutf` function is its C call, inlined. A program that imports the module links simdutf's one object, about 660 KB of code with a static library, and the shared C++ runtime.

**Not chosen.**

- simdutf as the target files of `std::text::utf8`, so that every program validates with it: every program that touches UTF-8 would need the library and the C++ runtime. The SIMD pass gave `std::text::utf8` Cove's own vector code instead, Keiser–Lemire in the target files of `std::text::utf8::scan`.
- simdutf's own error kinds (`SURROGATE`, `TOO_LARGE`, …) in `std::text::simdutf`'s results: the one-import switch needs the accelerator and its portable partner to report the same errors, and `std::text::simdutf::raw` gives them to the code that acts on them.

### Element access and iteration

**Why.** A container's accessors give read-only pointers from const methods under their plain names (`v.at(i)`, `v.data()`, `m.get(k)`, `v.as_slice()`). Writable ones come from `_mut` twins (`v.at_mut(i)`, `m.get_mut(k)`), as Rust's `get` and `get_mut` do, since Cove has no overloading for C++'s const overloads (spec 3.2). So a `const List<T> *` parameter keeps the callee from changing the elements, and the C compiler reports a write through one at its Cove line. A view's accessors give its element type's pointer, as C++'s `std::span<T>` does: a `Slice<const T>` is the read-only slice.

Every container is walked the same way. `iter()` returns a walk, a struct of a few words. Its `next()` returns each element's address, then null, as Zig's iterators return an optional pointer. A `BitSet`'s elements are integers with no address, so its `next(&i)` writes each one to `i` and returns true, then false. A walk keeps no pointer to its container, and `next()` tells the C compiler that an address it returns is not null. So at `-O2` a map walk is Abseil's and hashbrown's loop over a group's mask, and a slice walk is an index loop, vectorized.

**Cost.** The read-only accessors compile to the same instructions as the writable ones they replaced, since `const` is dropped when the C compiler lowers. Five functions over `List`, `Map`, `Pool` and `String` were compared at clang 20 `-O2` (2026-12-07). A generic container's `_mut` twin has a copy only in the modules that call it, while `String::data_mut`, `inline` in the header, costs nothing where it is not called.

A walk costs its copy. A map walk loads each group of control bytes once, 16 on x86-64 and 8 elsewhere. With 2,500 entries left by removals in a table of 16,384 slots, in plan std-iteration-convention's prototype, that took 0.64 ns an entry, against 1.70 for the walk a byte at a time it replaced (2026-12-06, Ryzen 9 7900).

**Not chosen.**

- Const accessors that return `T *`, std's first version: a `const` container did not protect its elements, so a function taking a `const List<int> *` could change them.
- A result qualifier that follows the receiver's, as D's `inout` or C++23's explicit object parameter allow: a language feature for a handful of one-line pairs. C's `const` does not reach through a struct's pointer field.
- The writable accessor under the plain name, with a `const_` or `c` name for reads: reads are most calls, so they would get the longer name.
- Zig's shallow constness, where a `const` container's elements stay writable: that is std's first version.
- A cursor passed by address (`m.next(&at)`), std's first form: a `size_t` cannot carry a group's mask, nor an ordered map's node and index.
- A walk that keeps a pointer to its container: a write through an element makes the loop reload the container's fields.
- Callbacks (`m.each(f)`), as Go's range-over-func: without closures, the loop's state would go through a `void *`.
- Iteration for `Pool`: a bit per slot cost every `add` and `remove` 30 to 55% in a C model (2026-12-06), for a walk that most pools never take.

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
