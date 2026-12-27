# A Tour of Cove

This guide walks through Cove by building a small program, one feature at a time. It assumes you know C. For exact rules and edge cases, see the [Cove Language Specification](spec.md); this guide shows how the pieces feel in use.

Cove is a fixed list of C23 with a handful of additions: modules, methods and traits, automatic dereferencing with `.`, struct composition, multiple return values, must-use return values, and generic functions and structs. Everything compiles to plain C function calls and field accesses, with no runtime and no hidden costs. If you can picture the C a construct turns into, you understand it.

## 1. Getting started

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

- **`import` instead of `#include`.** `std::io` is a module of Cove's standard library, and its names are reached as `io::name`. C headers come in with `import c` ([section 7](#7-working-with-c)); `#include` is an error in a Cove file.
- **`main()` takes `()`, not `(void)`.** In C23 an empty parameter list means no parameters, so the old idiom is unnecessary.
- **`io::printf`'s ignored result is fine.** It returns an `Error`, but is marked `[[discardable]]`, as a print usually goes unchecked. Cove's other functions are stricter, as section 6 shows.

## 2. Modules

Every `.cove` file is a module, named by its path from the source root. The running example is a small 2D shapes program:

```text
shapes/
  main.cove          // module main
  geo.cove           // module geo
  util/mathx.cove    // module util::mathx
```

Start with a vector type and a function in `geo`:

```cove
// geo.cove
import std::io;
import std::libc::math;

struct Vec2 {
    float x;
    float y;
}

static float sq(float v) {    // private to geo
    return v * v;
}

float distance(Vec2 a, Vec2 b) {
    return sqrtf(sq(a.x - b.x) + sq(a.y - b.y));
}
```

Note that `struct Vec2 { … }` needs no trailing semicolon, and the type is usable as plain `Vec2` with no typedef. Each declaration declares one name, so the fields are `float x; float y;` rather than C's `float x, y;`.

Use it from `main` with a qualified name:

```cove
// main.cove
import geo;
import std::io;

int main() {
    geo::Vec2 a = { 0, 0 };
    geo::Vec2 b = { 3, 4 };
    io::printf("%.1f\n", geo::distance(a, b));    // 5.0

    return 0;
}
```

Writing `geo::` everywhere gets tiresome, so list the names you use often:

```cove
import geo { Vec2, distance as dist };    // geo::Vec2 still works too
import util::mathx as mx;                 // short alias for a long path
```

`as` inside the braces renames one name: `dist(a, b)` calls `geo::distance`, and a plain `distance` is not bound.

`import geo { * };` makes every name geo exports usable unqualified, except those starting with `_`, which are internal by convention, as if you had listed them all. Your own declarations and the names another import lists win over it without complaint; if `*` brings two different declarations of one name, from two imports or from two modules one of them passes on, using it unqualified is an error, so write `geo::name` there.

The rules worth remembering:

- **Imports go at the top,** before any other declaration. The compiler reads them in a quick pre-pass to work out build order.
- **Everything not `static` is exported.** `sq` above is invisible outside `geo`.
- **Each module is its own namespace.** Two modules can both export a `distance`; you tell them apart by qualification.
- **A module name only counts before `::`.** After `import util::io;` you can still have a variable, function or local called `io`; `io::answer()` always means the module.
- **No forward declarations or headers.** Modules can even import each other in a cycle; the compiler gathers all declarations before checking bodies.
- **Imports are not transitive,** unless passed on. If `main` uses something from `util::mathx`, it imports it directly. A module can pass one on instead, with an export line after its imports: with `import util::mathx;` and `export util::mathx;` in `geo`, a file that imports `geo` reaches mathx's names as `geo::name`, can call its methods, and sees the C names mathx passes on. An export list passes on only the names it lists: with `import geo { Vec2, distance };` and `export { Vec2, distance };` in a module `shapes`, a file that imports `shapes` reaches `shapes::Vec2` and `shapes::distance`, and can still call Vec2's methods, but no other name of `geo`; `shapes` uses the two unqualified, as its list binds them ([spec 2.2](spec/2-modules.md#22-visibility)).
- **No macros of your own.** A Cove file has no `#define`: write a constant as `constexpr` or an `enum`, a function-like macro as an `inline` function or a generic, a type as a `typedef`. Macros belong in C headers, which you bring in with `import c` ([spec 2.4](spec/2-modules.md#24-c-headers-and-the-preprocessor)).
- **A module can have a version per architecture.** Beside `geo.cove`, a `geo.x86_64.cove` replaces it when the build targets x86-64, so it can use that architecture's intrinsics while other targets keep `geo.cove` ([spec 2.7](spec/2-modules.md#27-target-files)).

Under the hood, `geo::distance` is an ordinary C function named `geo__distance`.

## 3. Structs and methods

An `impl` block attaches functions to a struct. Add one to `geo.cove`:

```cove
impl Vec2 {
    static Vec2 new(float x, float y) {
        return (Vec2){ x, y };
    }

    float length() const {
        return sqrtf(self.x * self.x + self.y * self.y);
    }

    [[discardable]] Vec2 *scale(float k) {
        self.x *= k;
        self.y *= k;

        return self;
    }
}
```

- **Methods get `self` for free.** Inside `scale`, `self` is a `Vec2 *` pointing at the receiver. You never declare it.
- **`const` after the parameter list** makes `self` a `const Vec2 *`: `length` only reads the vector, so it can be called on a `const Vec2`, and calling `scale` on one is an error.
- **`static` means no `self`.** `new` is a static function, called on the type rather than a value. (Inside an impl, `static` does not mean private.)
- **`[[discardable]]`** lets callers ignore `scale`'s return value, which exists only for chaining. Section 6 explains why that matters.

Calling them:

```cove
Vec2 v = Vec2::new(3, 4);       // Vec2__new(3, 4)
float len = v.length();         // Vec2__length(&v)          5.0
v.scale(2);                     // Vec2__scale(&v, 2)
v.scale(2).scale(0.25f);        // chains: scale returns Vec2 *
float l2 = Vec2::new(1, 1).length();    // a temporary is made for you
```

The comments show what each line compiles to. A method call is just a C function call with the receiver's address passed first.

### Default and named arguments

A parameter can have a default, which a call that leaves the argument out passes:

```cove
int indent(int depth, int width = 8, bool tabs = false) {
    return tabs ? depth : depth * width;
}

int a = indent(2);        // indent(2, 8, false)      16
int b = indent(2, 3);     // indent(2, 3, false)      6
```

Any parameter can have one, and a call fills the parameters in order, so the ones you leave out come after the last argument you write. A default is a constant, checked where you declare it ([spec 7.15](spec/7-15-default-arguments.md)). std's allocator parameters default to `nullptr`, the heap, so `String::from("name")` needs no allocator argument.

An argument can also name its parameter, which skips the defaults before it:

```cove
indent(2, .tabs = true);   // indent(2, 8, true)
sort::sort_stable_with<Person>(people, n, .compare = by_name);
```

Named arguments come after the positional ones, in the order the parameters are declared ([spec 7.16](spec/7-16-named-arguments.md)).

### Dot works on pointers

In Cove you can use `.` on pointers as well as values; the compiler dereferences for you. That is why `self.x` works above even though `self` is a pointer. It also tidies up pointer-heavy code:

```cove
struct Node {
    int value;
    struct Node *next;
}

int sum(Node *n) {
    int total = 0;

    for (; n; n = n.next) {    // n->next
        total += n.value;      // n->value
    }

    return total;
}
```

It works through any number of pointer levels, and for method calls too: `p.length()` on a `Vec2 *p` passes `p` straight through without copying. `->` still works if you prefer it, and existing C code using it compiles unchanged. Like `->`, auto-deref does no null checks.

### Null-safe access

`?.` is `.` with a null test at every pointer it goes through, and `??` gives a fallback for a null pointer:

```cove
const char *title(Doc *doc) {
    return doc?.meta?.title ?? "untitled";    // "untitled" if doc, doc->meta or the title is null
}

int pages(Doc *doc) {
    return doc?.meta?.pages ?? 0;            // an int needs a default
}

void finish(Doc *doc) {
    int *count = &doc?.meta?.pages;          // the address, or null
    doc?.close();                            // calls close only when doc is not null
}
```

- When a test fails, the rest of the chain is skipped, call arguments included. Parentheses end a chain.
- `.` still never tests: `doc?.meta.title` tests `doc` but not `meta`.
- A chain that gives an `int` needs `??` or `&`: `int n = doc?.meta?.pages;` is an error, because there is no `int` to give when a test fails.

Each tested value is stored once in a temporary, so a call in the chain runs once, and the C is the `if` you would have written. The rules are in [spec 4.4](spec/4-member-access-and-auto-deref.md#44-null-safe-access).

## 4. Traits and extension methods

A trait names a set of functions a type promises to provide. Add two shapes and a trait to `geo.cove`:

```cove
trait Measure {
    float area();
    float perimeter();
}

struct Circle {
    Vec2 pos;
    float r;
}

struct Rect {
    Vec2 pos;
    float w;
    float h;
}

impl Measure for Circle {
    float area() {
        return 3.14159f * self.r * self.r;
    }

    float perimeter() {
        return 2 * 3.14159f * self.r;
    }
}

impl Measure for Rect {
    float area() {
        return self.w * self.h;
    }

    float perimeter() {
        return 2 * (self.w + self.h);
    }
}
```

The compiler checks that each impl defines exactly what the trait declares. Calls look like any other method:

```cove
Circle c = { .pos = Vec2::new(0, 0), .r = 2 };
float a = c.area();     // Circle__Measure__area(&c)
```

Traits can also require static functions, using `Self` for the implementing type:

```cove
trait Default {
    static Self zero();
}

impl Default for Vec2 {
    static Self zero() {
        return (Vec2){ 0, 0 };
    }
}

Vec2 z = Vec2::zero();          // or Vec2::Default::zero()
```

If two traits implemented by one type both define a method with the same name, plain `x.m()` is ambiguous; call it as `Measure::area(&c)` instead.

> Traits are compile-time contracts for now. You cannot yet write a function that accepts "anything that implements `Measure`"; trait objects are an open question in the spec. A generic function (section 8) can require a trait with a bound.

### Extension methods

You can add methods to a type from a different module. Put a dot product in `util/mathx.cove`:

```cove
// util/mathx.cove
import geo { Vec2 };

impl Vec2 {
    float dot(Vec2 o) {
        return self.x * o.x + self.y * o.y;
    }
}
```

`dot` is available only in files that import `util::mathx`; elsewhere, `Vec2` has just the methods `geo` gave it. Two limits keep this orderly:

- A method name can be defined only once across all of a type's inherent impls, program-wide.
- **Orphan rule:** a trait impl must live in the module of the type or of the trait. `impl Measure for Vec2` would be allowed in `geo`, but not in `util::mathx`, which declares neither. A C struct, a built-in type or a pointer type belongs to no module, so any module may implement a trait for one, once per trait in the whole program.

### Methods on built-in and pointer types

An impl can also attach to a built-in arithmetic type such as `int` or `size_t`, or to a pointer type such as `char *`. `self` points to the value, so it is an `int *` in `impl int` and a `char **` in `impl char *`:

```cove
impl int {
    int squared() {
        return *self * *self;
    }
}

impl char * {
    size_t len() {
        return strlen(*self);
    }
}

int n = 6;
char *s = "a1b";
n.squared();            // main__int__squared(&n): 36
(2 + 3).squared();      // a copy of the value: 25
s.len();                // main__char_ptr__len(&s): 3
```

A method call tries the impls of the pointer type itself before auto-deref looks through it, so `s.len()` finds `impl char *`; a method only `impl char` defines would be called with `s`. The receiver must have the impl's type exactly: `impl char *` does not apply to a `const char *`.

A static function of such an impl is called through a typedef of the type, one declared in a block too, `Index::zero()` with `typedef int Index;`, or as `Self::zero()` inside the impl; `int::zero()` is no name. Typedefs are transparent: on LP64 `size_t` and `uint64_t` are one type, so `uint64_t::make()` calls `impl size_t`'s `make`.

These types take trait impls too, so they meet the bounds of generic functions (section 8):

```cove
trait Hash {
    size_t hash();
}

impl Hash for const char * {
    size_t hash() {
        size_t h = 5381;

        for (const char *c = *self; *c != '\0'; c++) {
            h = h * 33 + (unsigned char)*c;
        }

        return h;
    }
}
```

An impl of a `std::ops` trait for one is an error, since C already defines their operators. The rules are in [spec 3.8](spec/3-impl-blocks-and-traits.md#38-impls-on-built-in-and-pointer-types).

## 5. Composition

Both shapes have a position, and soon they will move. Rather than duplicating that, pull it into a `Body` and compose it into each shape:

```cove
struct Body {
    Vec2 pos;
    Vec2 vel;
}

impl Body {
    void step(float dt) {
        self.pos.x += self.vel.x * dt;
        self.pos.y += self.vel.y * dt;
    }

    void describe() {
        io::printf("body at %.1f, %.1f\n", self.pos.x, self.pos.y);
    }

    void report() {
        self.describe();
    }
}

struct Circle {
    compose Body body;
    float r;
}

struct Rect {
    compose Body body;
    float w;
    float h;
}
```

`compose` declares an ordinary field, `body`, whose fields and methods are *promoted*: you can reach them directly on the shape.

```cove
Circle c = { .pos = Vec2::new(0, 0), .vel = Vec2::new(1, 2), .r = 1 };

c.step(0.5f);           // Body__step(&c.body, 0.5f)
float x = c.pos.x;      // c.body.pos.x
c.body.step(0.5f);      // the explicit path still works
```

The initializer uses the promoted names `.pos` and `.vel` directly. You could also write `.body = { … }`, but not both for the same field. The `Measure` impls from section 4 need no changes: `self.r` was always `Circle`'s own field.

### Shadowing, not overriding

A shape can define a method with the same name as a promoted one, and its own version wins:

```cove
impl Circle {
    void describe() {
        io::printf("circle r=%.1f\n", self.r);
    }
}

c.describe();    // Circle__describe(&c)        "circle r=1.0"
c.report();      // Body__report(&c.body)       "body at 1.0, 2.0"
```

The second line surprises people coming from C++ or Java. `report` is a `Body` method, so inside it `self` is a `Body *`, and `self.describe()` always means `Body`'s `describe`. Composition never redirects calls; every call is decided at compile time by the type you call it on.

### A few more rules

- **Nearest wins.** The struct's own members shadow promoted ones, which shadow members promoted from deeper down.
- **Ties are errors when used.** If a struct composes two structs that both have `pos`, then `x.pos` is an error, but `x.a.pos` and `x.b.pos` are fine.
- **No automatic conversions.** A function taking `Body *` doesn't accept a `Circle *`; pass `&c.body`.
- **Static functions and trait impls don't carry over.** `Circle::new()` does not find a `Body::new()`, and `Circle` doesn't implement a trait just because `Body` does.
- **Promotion works with `.`.** On a `Circle *p`, write `p.pos` or `p->body.pos`; `p->pos` is an error, because `->` keeps its C meaning.

## 6. Return values

If a Cove function returns something, ignoring it is a warning:

```cove
int parse(const char *s);

parse("42");             // warning: result of parse() is unused
int n = parse("42");     // fine
(void)parse("42");       // fine: discarded on purpose
```

This catches dropped error codes, the most common silent bug in C. Mark functions whose result is optional with `[[discardable]]`, as `Vec2::scale` did in section 3. Functions from C headers are exempt, so `memcpy` stays quiet. Build with `-Werror` to make the warning an error.

### Returning several values

A function can return several values instead of filling in an out-parameter. List the types in parentheses, and separate the values with commas in `return`:

```cove
// digits.cove
import std::io;

struct Error {
    int code;
}

(int, Error) parse_digit(char c) {
    if (c < '0' || c > '9') {
        return 0, (Error){ 1 };
    }

    return c - '0', (Error){ 0 };
}

int main() {
    int n, Error err = parse_digit('7');     // declares n and err
    io::printf("%d %d\n", n, err.code);

    n, err = parse_digit('x');               // assigns both
    io::printf("%d %d\n", n, err.code);

    _, Error last = parse_digit('3');        // _ skips a value
    io::printf("%d\n", last.code);

    return 0;
}
```

This prints `7 0`, `0 1` and `0`. Each element of the declaration is a type and a name, like a declaration of its own. A `_` may keep its type, as in `int d, Error _ = parse_digit('5');`: the value is still converted to `Error`, then dropped, and no name is declared. Under the hood each such function returns a small struct, so there is no allocation. A call that returns several values must be taken apart like this, returned with `return parse_digit(c);` from a function with the same types, or called as a statement, where ignoring it warns as usual.

The standard library's error type works this way, an `Error` of a code and a domain: `int port, Error e = parse_port(text);`, then `e.failed()`. [std::error](std/error.md) has the details.

### Cleaning up with defer

`defer` puts the cleanup next to what it cleans up, and it runs however the block is left. Several run in reverse order, and the value of a `return` is taken first, before they run.

```cove
// lines.cove
import std::io;

/**
 * Counts the lines of a file.
 *
 * Parameters:
 * - `path`: the file's path.
 *
 * Returns:
 * - `int`: the number of lines, or -1 when the file cannot be opened or read.
 */
int count_lines(io::Str path) {
    io::File *file, io::Error e = io::open_file(path, io::READ);

    if (e.failed()) {
        return -1;
    }

    defer (void)file.close();            // runs at each return below

    char line[256];
    int count = 0;

    while (true) {
        io::Str got, io::Error error = file.read_line(line, sizeof line);

        if (error.failed()) {
            return -1;
        }

        if (got.len == 0) {
            return count;
        }

        count++;
    }
}

int main() {
    return count_lines("lines.cove") < 0;
}
```

The rules for jumps and names are in [spec 7.12](spec/7-12-deferred-statements.md).

## 7. Working with C

- **Calling C from Cove:** `import c "header.h";`. In your own modules a header makes visible what it declares itself, not what the other headers it includes declare: `import c "stdio.h";` gives `printf` and `FILE` but not `size_t`, which comes with `import c "stddef.h";` or `import std::libc;`. Its functions, types and macros become available, unqualified and unchanged, in the module; `export c "header.h";` after the imports passes them on to the modules that import it. A module that uses a name the header's module does not pass on still gets it, typed, with a warning that says what to write. A macro that stands for a value has that value's type, so `INT_MAX` is an `int` and `stdout` a `FILE *` to Cove, and `.` auto-derefs it like any pointer. A macro that expands to a loop's head takes a body, `LIST_FOREACH(p, &list, link) { … }`. [From C to Cove](from-c.md#calling-c-from-cove) covers qualified C names, names starting with `__`, linking libraries and pkg-config.
- **Methods on C structs:** an impl block can attach to a struct from a header, named by its typedef or by its tag, and `compose` can take one (any module may implement a trait for a C struct, `std::ops` traits included, since a C struct belongs to no module):

```cove
impl FILE {
    void line(const char *text) {
        fputs(text, self);
        fputc('\n', self);
    }
}

stdout.line("hello");    // calls FILE's method: stdout is a FILE *
```

- **Documenting C names:** a module that imports a header can give its names your own text, which hover, completion and the API reference then show in place of the header's comment. Write a doc comment, then `[[doc(…)]];` naming them ([spec 2.8](spec/2-modules.md#28-documenting-c-names)):

```cove
import c "kit.h";

export c "kit.h";

/**
 * Doubles `x`.
 *
 * Parameters:
 * - `x`: the number.
 *
 * Returns:
 * - `int`: twice `x`.
 *
 * Cost:
 * One addition.
 *
 * See: kit.h.
 */
[[doc(kit_twice)]];
```

- **The C standard library:** `import std::libc;` imports the common headers (`stdio.h`, `stdlib.h`, `string.h`, `math.h` and the rest listed on [its page](std/libc.md)) and links `libm`. Write it in each module that calls libc. For fewer names, import a topic instead, such as `import std::libc::io;` for `stdio.h` or `import std::libc::string;` for `string.h`; its names are then also reachable as `io::printf`.
- **Cove-shaped I/O:** `import std::io;` gives files and the standard streams with readable names, `io::File` and methods on it, and the modes of `io::open_file` as an enum, so a typo in a mode is a compile error. Its own functions and types are `io::name`, and [its reference](std/io.md) lists them and the `stdio.h` names it passes on:

```cove
// notes.cove
import std::io;

int main() {
    io::File *file, io::Error e = io::open_file("notes.txt", io::WRITE_NEW);    // fails if notes.txt exists

    if (e.failed()) {
        return 1;
    }

    file.printf("%d %d\n", 1, 2);        // fprintf, through vfprintf
    io::write_line("done");              // fwrite of 4 bytes, then fputc of the newline
    stdout.write("bye\n");               // fwrite to the standard output

    return file.close().failed();
}
```

Each function that can fail returns its values, then an `io::Error` ([std::error](std/error.md)'s `Error`), tested with `e.failed()`. End of file stays C's `EOF`, an empty line or a short count and is not an error. The writes may be called as statements, dropping their `Error`. Text is a `Str` (below), so a literal is written with its length known; a C string `p` is written as `io::write(string::view(p))`, and `file.read_line(buffer, sizeof buffer)` returns the line as an `io::Str`. A path is a `Str` too: `"notes.txt"` converts, and a C string is passed as `argv[1].to_str()`. `import std::fs;` removes and renames files, with `fs::remove(path)` and `fs::rename(old_path, new_path)`. `fs::read_file(path)` reads a whole file into a `String`, and `std::path` splits and joins paths. `import std::os;` starts programs and waits for them, as `os::run(args)` does, and reads the environment with `os::env(name)`. `import std::net;` connects over TCP, as `net::TcpStream::connect(address)` does, and resolves host names with `net::resolve`. Many small writes go faster through `io::FileWriter`, which copies them into a buffer of yours and writes the stream when it fills, or at `flush()`.

- **Strings:** `import std::string;` gives `Str`, a view of bytes, and `String`, which owns them and is null-terminated; growth returns an `Error` of `std::error` when memory runs out, and `String::make(&alloc)` takes an allocator of `std::mem`. `std::text::utf8` and `std::text::ascii` work on `Str`. [The reference](std/string.md) has the details. A string literal becomes a `Str` wherever a `Str` is wanted, with its length counted at compile time: `Str key, Str value, bool found = line.cut("=");`, and in a comparison with a `Str`, `String` or `Utf8`, `line == "quit"`. Elsewhere it stays a C string ([spec 7.7](spec/7-7-string-literals-as-str.md)); a C string becomes a view with `argv[1].to_str()`. Comparisons work between any two string types, `s < got`, by their bytes. A `String` or `Utf8` passes where a function takes a `Str`, `io::write_line(s)`, as its view; a function that only reads text takes a `Str`. To build text from many pieces, a `Builder` appends with nothing to check after each piece: it keeps its first failure, and you check `b.error()`, or the `Error` of `b.finish()`, which hands the text to a `String`, once at the end.

- **Memory:** `import std::mem::arena;` gives `Arena`, which allocates by moving a pointer through one large reservation: `Node *n = arena.make<Node>();`, and `arena.reset(mark)` frees everything allocated after `arena.mark()` at once. `Str name = arena.copy_str(s);` keeps a string's bytes in the arena. `Ref<Node>` is a 4-byte link into an arena: `n.next = arena.ref(m);` makes one and `arena.at(n.next)` follows it. `std::mem`'s `Allocator` is what std's containers take to allocate. [The reference](std/mem.md) has the details.

- **Containers:** `import std::list;` gives `List<T>`, a growable array, and `SmallList<T, C>`, which keeps `sizeof(C)` elements inline first (`SmallList<int, list::Cap8>`). `List<int> v = {};` is empty and allocates from the heap; `v.push(x)` returns an `Error` you must use, `v.len()` is the length and `v.data()[i]` an element, and `*v.at_mut(i) = x` changes one: the plain accessors are read-only, their `_mut` twins writable. `v.insert(i, x)`, `v.remove(i)`, `v.extend(s)` with a `Slice`, `v.truncate(n)`, `v.resize(n, x)` and `v.last()` edit it. `v.as_slice()` gives the elements as a read-only `Slice<const int>`, a pointer and a length, and `v.as_slice_mut()` as a `Slice<int>`, the way std passes arrays ([std::slice](std/slice.md)). An array converts to a `Slice` where one is wanted, `total(counts)`, a `Slice<int>` to a `Slice<const int>`, and `s[i]` reads element `i`, checked in every build, and `counts[1:3]` is a slice of elements 1 and 2 ([spec 7.14](spec/7-14-arrays-as-slices.md)). `v.iter()` walks it the same way as a map, below. `SegmentedList<T>` never moves its elements, so `push` returns an address you can keep. [The reference](std/list.md) has the details.

- **Pools:** `import std::pool;` gives `Pool<T>` and `Handle<T>`, a 4-byte link to an item in the pool that copies freely: a list node holds `Handle<Node> next;` instead of `Node *next;`. `Handle<Node> h, Error e = p.add(node);` adds an item, `p.at(h)` reads its item and `p.at_mut(h)` changes it, and `p.remove(h)` frees its slot for reuse. `Pool<Node, uint64_t>` takes 8-byte handles for a pool past 4G items. [The reference](std/pool.md) has the details.
- **Priority queues:** `import std::heap;` gives `Heap<T>`, which gives the least element first by the element's `ops::Ord`: `Heap<int> h = {};` is empty, `h.push(x)` returns an `Error` you must use, `int x, bool any = h.pop();` takes the least element out, and `h.peek()` reads it, null when the heap is empty. `Heap<heap::Reverse<int>>` gives the greatest first. [The reference](std/heap.md) has the details.
- **Deques:** `import std::deque;` gives `Deque<T>`, a double-ended queue in one ring buffer: `q.push_back(x)` and `q.push_front(x)` return an `Error` you must use, `int x, bool any = q.pop_front();` takes the front off, and `q.at(i)` is an element counted from the front. [The reference](std/deque.md) has the details.
- **Hashing:** `import std::hash;` gives the trait `Hash`, which the integer types, `void *`, `Str` and `String` have, so `s.hash(0)` hashes a string's bytes and a map's generic code hashes any key bounded on `hash::Hash`. `hash::rapidhash(data, size, seed)` hashes bytes, and `crc32::update(crc, data, size)`, from `import std::hash::crc32;`, is zlib's CRC-32. [The reference](std/hash.md) has the details.
- **Sorting:** `import std::sort;` gives `sort::sort<int>(a, n)`, which sorts any type with `<` (a struct through its `impl ops::Ord`) with the comparison inlined, and `size_t i, bool found = sort::search<int>(a, n, key);`, or `v.as_slice_mut().sort()` with no type argument. `sort::sort_with<Person>(people, n, by_age)` sorts by a comparator, inlined too where the C compiler sees its body (in the calling module, or with link-time optimization, the release default), and `sort::search_with<Person, int>(people, n, 42, age_is)` searches by a key of any type, such as a field. `sort::sort_stable<int>(a, n)` keeps equal elements in order, taking its buffer from the heap, or from an allocator passed last, and returns an `Error`. [The reference](std/sort.md) has the details.
- **Maps:** `import std::map;` gives the hash map `Map<K, V>` for keys with `hash::Hash` and `ops::Eq`, which integers, `Str` and `String` have. `Map<Str, int> m = {};` is empty; `Error e = m.put("x", 1);` sets a value, `const int *v = m.get("x");` finds it (null when absent), `m.get_mut("x")` gives a value to change, `int *v, bool found, Error e = m.insert("x");` finds or adds it with one hash, and `m.remove("x");` removes it. A `Map<String, V>`, which owns its keys, is looked up by what you have in hand, `m.get(word)` with a `Str word`, `m.get(name)` with a `String name` or `m.get("x")`, with no `String` made: each converts to the key's form, `Str`, which `String`'s impl of `ops::Key` names ([the reference](std/ops.md#key)). `std::set`'s `Set<K>` is the same table with keys only. `auto it = m.iter();` walks the entries: `it.next()` gives each one's address, then null. [The reference](std/map.md) has the details. `std::ordered`'s `OrderedMap<K, V>` and `OrderedSet<K>` keep their keys in order, for keys with `ops::Ord`: `m.iter()` walks them in order and `m.iter_from(k)` from the first key not less than `k`. [The reference](std/ordered.md) has the details.
- **Bit sets:** `import std::bitset;` gives `BitSet`, a set of the integers below its size. `s.resize(n)` returns an `Error` you must use; `s.insert(i)`, `s.contains(i)` and `s.count()` work on it, and `auto it = s.iter(); size_t i; while (it.next(&i))` walks its elements. [The reference](std/bitset.md) has the details.
- **Numbers as text:** `import std::fmt;` gives `fmt::format_double(buf, x)`, which writes the shortest text that reads back as `x` into a `char buf[fmt::BUFFER_SIZE]`, null-terminated, and returns its length: `0.30000000000000004` for `0.1 + 0.2`, `100` for `100.0`. `fmt::format_int` and `fmt::format_uint` write integers, and `fmt::append_double(&s, x)` and its siblings append to a `String`. On a `Builder`, `b.append_int(n)` appends a number and `b.printf("%s:%d\n", path, line)` a formatted line, reading the common conversions itself and leaving the rest to `vsnprintf`. `double x, fmt::Error e = fmt::parse_double(text);` reads a `Str` back, correctly rounded, and `fmt::parse_int(text)` an integer, in base 10 unless you pass another. [The reference](std/fmt.md) has the details.
- **Command-line arguments:** `import std::cli { Args, Arg };` gives `Args`, a walk over `main`'s arguments: `Args args = Args::make(argc, argv); Arg arg; while (args.next(&arg))` gives each one, `arg.is_option` tells `-v` or `--release` from a file name, and `Str value, bool given = args.value();` takes an option's value. [The reference](std/cli.md) has the details.

- **Variadic functions:** name the variable arguments, and Cove calls `va_start` and `va_end` for you. Inside, `args` is a `va_list`, which `vprintf` takes and `va_arg` reads, and `...args` as the last argument passes it on to another Cove function that names its own:

```cove
// tagged.cove
import std::io;

/**
 * `printf` with a prefix.
 *
 * Parameters:
 * - `tag`: the prefix, written in brackets.
 * - `fmt`: the format, as `printf` reads it.
 * - `...args`: the arguments after `fmt`.
 *
 * Returns:
 * - `io::Error`: the failure of the formatted write, or success.
 */
[[gnu::format(printf, 2, 3)]] io::Error tagged(const char *tag, const char *fmt, ...args) {
    stdout.printf("[%s] ", tag);

    return stdout.printf(fmt, ...args);    // forwards args to std::io's printf
}
```

Forwarding does not copy `args`, so to pass it on twice, forward a `va_copy` the first time. A function with plain `...` stays C.

- **Inlining across modules:** each module compiles to its own C file, so a call into another module is a real call unless the C compiler sees the body. Mark a small function `inline` to let every caller's C compiler see it, or put `[[inline]]` before a statement to inline every Cove call in it, marked or not:

```cove
// twice.cove
import std::io;

inline int twice(int x) {
    return 2 * x;
}

int main() {
    int n = 0;
    [[inline]] n = twice(twice(3));      // both calls inlined
    stdout.write_line("done");           // std::io's methods are inline
    io::printf("%d\n", n);

    return 0;
}
```

`[[inline]]` reports a call it cannot inline, such as one of the variadic `stdout.printf`. It forces a generic's call too, as in `[[inline]] list::Error e = v.push(x);`; [From C to Cove](from-c.md#inlining-where-it-pays) shows where that pays.

- **Instruction sets chosen at run time:** `[[cpu("avx2")]]` before a function compiles it once more for AVX2, and each call runs that copy where the processor has AVX2, the copy for the build's flags elsewhere. Mark the function that holds the hot loop; the functions it calls inline into its copies. A release build warns where a copy gains nothing ([spec 7.18](spec/7-18-copies-per-instruction-set.md)).

- **Vector types:** a lane type with a lane count, `float<4>`, gives the C compiler's SIMD vectors, also without a typedef, which a header's `__m128` already is once its import lists it (`import c "immintrin.h" { __m128 };`), with C's operators lane by lane, swizzles, and methods and static functions through `impl Vec3` as for `int`, such as `Vec3::zero()`. `std::types` names the common ones, `types::Vec3f` and `types::Vec16u8` among them. A 3-lane vector takes 16 bytes, so keep packed data in `float[3]`. A cast such as `(float<4>)n` keeps an `int<4>`'s bits, and `__builtin_convertvector(n, float<4>)` converts its values; without either, mixing lane types is an error. The rules are in [spec 7.11](spec/7-11-vector-types.md).

```cove
typedef float<2> Vec2;
typedef float<3> Vec3;
typedef float<4> Vec4;

Vec4 v = { 1, 2, 3, 4 };
Vec3 p = v.xyz;              // a swizzle: 1, 2, 3
v.zx = (Vec2){ 9, 8 };       // writes v.z and v.x
Vec4 h = { p, 1 };           // a spread: 1, 2, 3, 1
Vec4 s = v * 2 + h;          // lane by lane; the 2 applies to each lane
bool same = h == v;          // one bool: every lane equal
```

- **Matrix types:** `float<4,4>` is four columns of `float<4>`, as GLSL's `mat4`. `*` multiplies matrices and a matrix by a vector, and `v * m` is GLSL's row-vector product. `m[3]` is a column, with its swizzles, and `m[3][0]` an element; `std::types` names every shape, `types::Mat4f` and `types::Mat3x4f` among them. Static functions of `impl Mat4` are called as `Mat4::identity()`; the rules are in [spec 7.17](spec/7-17-matrix-types.md).

```cove
typedef float<4,4> Mat4;
Mat4 model = { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 }, { 0, 0, 0, 1 } };   // columns, in order
model[3].xyz = (float<3>){ 4, 5, 6 };    // the translation column
float<4> p = model * v;
float<4> q = v * model;                  // lane c is dot(v, model[c])
```

- **Math:** `import std::math;` gives `v.dot(w)`, `v.normalize()`, `a.cross(b)`, `m.inverse()`, `Mat4f::perspective(…)`, `Mat4f::look_at(…)` and `math::Quatf` with `*`, `rotate` and `slerp`, each also for `double`; [std::math](std/math.md) has the rest.

- **Calling Cove from C:** every module gets a generated C header; [From C to Cove](from-c.md#calling-cove-from-c) shows how C calls it, and how `[[export]]` gives a function a C name of your choice.
- **Porting C code:** most C pastes in unchanged; [From C to Cove](from-c.md#c-that-cove-rejects) lists the exceptions.

## 8. Generics

A generic function or struct takes type parameters in angle brackets after its name, and a use names the types it is for, or, for a call, leaves out those its arguments decide. In place of a container written as a macro, or a function that takes `void *` and a size, write it once:

```cove
// box.cove
import std::types;

struct Stack<T> {
    T items[4];
    size_t count;
}

void push<T>(Stack<T> *s, T value) {
    s->items[s->count] = value;
    s->count++;
}

T top<T>(const Stack<T> *s) {
    return s->items[s->count - 1];
}

T max<T>(T a, T b, inline bool (*less)(T, T)) {
    return less(a, b) ? b : a;
}
```

```cove
import box { Stack };

Stack<int> s = {};
box::push(&s, 7);                                        // push<int>
int n = box::top(&s);                                    // top<int>: 7
const char *word = box::max("pear", "apple", less_str);  // max<const char *>
```

Cove makes one copy of `push` for each type it is used with, `box__push__int` here, and one struct per instance, `struct box__Stack__int`, so `Stack<int>` costs what a hand-written stack of `int` costs. A generic body is checked once, for every type at once: it can copy, assign, take the address of and take the size of a `T`, but not add or compare two of them, which is why `max` takes a `less` function; a bound lifts that, as [Bounds and operators](#bounds-and-operators) shows. A type argument keeps its qualifiers, so `push<const int>(&s, 3)` is an error at the call, since `push` assigns to a `T`. `inline` on `less` gives each function passed there a copy of `max` of its own, `box__max__const_char_ptr__fn__main__less_str` here, so the C compiler can inline it however many functions a module passes; a variable passed there calls the shared copy. The rules are in [spec 8](spec/8-generics.md).

These calls leave out their type arguments, which the arguments decide: `&s` is a `Stack<int> *`, so `T` is `int`, and the call is `box::push<int>(&s, 7)`, the same copy. A constant decides only where nothing else does, so `box::push(&s, 7)` takes its `T` from `&s`, and the constant must then keep its value in the type chosen: with `unsigned int u`, `box::max(u, -1, less_uint)` is an error, while `box::max<unsigned int>(u, -1, less_uint)` converts `-1` to `UINT_MAX` as C does. A call where no argument decides a type parameter, or where two arguments disagree, is an error that shows the call with its type arguments written. The rules are in [spec 8.3](spec/8-generics.md#83-type-arguments).

A trailing type parameter may have a default, which a use that leaves it out takes. A pool whose count is 32 bits unless a use asks for more:

```cove
struct Pool<T, I = uint32_t> {
    T items[64];
    I count;
}

Pool<Item> small;               // Pool<Item, uint32_t>
Pool<Item, uint64_t> large;
```

A generic function's trailing type parameters take defaults the same way: with `size_t width<T, I = uint32_t>()`, `width<char>()` is `width<char, uint32_t>()`. The rules are in [spec 8.2](spec/8-generics.md#82-generic-structs).

### Methods on generic structs

`impl<T> Stack<T>` gives every instance of a generic struct its methods. Its functions are generic too, and may take type parameters of their own, as `map` and `from` do:

```cove
// stack.cove
import std::types;

struct Stack<T> {
    T items[8];
    size_t count;
}

impl<T> Stack<T> {
    static Stack<T> new() {
        Stack<T> s = {};

        return s;
    }

    /**
     * A stack of one item. It calls the generic's own static function and a method, which an instance's impl may
     * hide.
     *
     * Parameters:
     * - `x`: the item.
     *
     * Returns:
     * - `Stack<T>`: the stack.
     */
    static Stack<T> of(T x) {
        Stack<T> s = Self::new();
        s.push(x);

        return s;
    }

    static Stack<T> from<U>(const U *items, size_t n, T (*conv)(U)) {
        Stack<T> s = Self::new();

        for (size_t i = 0; i < n; i++) {
            s.push(conv(items[i]));
        }

        return s;
    }

    void push(T x) {
        self.items[self.count++] = x;
    }

    T pop() {
        return self.items[--self.count];
    }

    /**
     * Takes the top item off the stack.
     *
     * Returns:
     * - `T`: the top item, or a zeroed item when the stack is empty.
     * - `bool`: true, or false when the stack is empty.
     */
    (T, bool) try_pop() {
        if (self.count == 0) {
            T none = {};

            return none, false;
        }

        return self.pop(), true;
    }

    Stack<U> map<U>(U (*f)(T)) {
        Stack<U> out = Stack<U>::new();

        for (size_t i = 0; i < self.count; i++) {
            out.push(f(self.items[i]));
        }

        return out;
    }
}
```

A method takes the impl's `T` from its receiver, a static function from the type arguments before `::`, and a function's own type arguments follow its name:

```cove
import stack { Stack };

Stack<int> s = Stack<int>::new();
s.push(4);
s.push(9);
Stack<double> h = s.map<double>(half);                    // h.items[1] is 4.5
Stack<char> c = Stack<char>::of('a');
int top, bool ok = s.try_pop();                           // 9, true
```

A typedef of an instance names the same static functions without the arguments: with `typedef Stack<int> IntStack;`, `IntStack::new()` is `Stack<int>::new()`.

A generic function may return several values like any other (section 6), as `try_pop` does.

An impl may also name one instance. Its functions belong to that instance only, and one named like a function of the generic impl takes its place for that instance, also inside the generic's own bodies and in every module, so with this impl in the program `Stack<char>::of('a')` above pushes twice:

```cove
impl Stack<int> {
    int total() {
        int sum = 0;

        for (size_t i = 0; i < self.count; i++) {
            sum += self.items[i];
        }

        return sum;
    }
}

impl Stack<char> {
    void push(char x) {
        self.items[self.count++] = x;
        self.items[self.count++] = x;
    }
}
```

`s.push(4)` calls the copy `stack__Stack__push__int`, and `s.total()` the one function of `impl Stack<int>`. The rules, including the signature a replacing function must keep, are in [spec 8.6](spec/8-generics.md#86-generic-impls).

### Bounds and operators

A bound, `<T: Tr>`, lets a generic body use what the trait `Tr` declares. The standard module `std::ops` declares the operator traits `Eq`, `Ord`, `Add`, `Sub`, `Mul` and `Div`, so with `T: ops::Ord` the body of `max` compares with `<` and needs no `less` function:

```cove
import std::ops;

T max<T: ops::Ord>(T a, T b) {
    return a < b ? b : a;
}

T sum<T: ops::Add>(const T *items, size_t n, T start) {
    T total = start;

    for (size_t i = 0; i < n; i++) {
        total = total + items[i];
    }

    return total;
}
```

Built-in types satisfy the operator traits as C defines their operators, so `max<int>` keeps C's `<`. A struct satisfies one through an impl, and then its operators call the impl, in generic code and in ordinary code alike:

```cove
import std::ops;

struct Point {
    int x;
    int y;
}

/** By `x`, then `y`. */
impl ops::Ord for Point {
    int compare(const Self *other) const {
        if (self.x != other.x) {
            return self.x < other.x ? -1 : 1;
        }

        return self.y < other.y ? -1 : self.y > other.y ? 1 : 0;
    }
}
```

```cove
geo::Point m = box::max<geo::Point>(p, q);    // compare(&a, &b) < 0 in the copy
bool before = p < q;                          // (geo__Point__std__ops__Ord__compare(&p, &q) < 0)
```

Any trait can be a bound, and `+` joins several. A body calls a bound's methods on a `T` as on a struct, and in each copy the call goes straight to that type's impl:

```cove
void show_twice<T: show::Show>(T x) {
    x.show();
    x.show();
}
```

Of the operator traits' functions, only `Ord`'s `compare` can be called this way, since it gives what no operator does: negative, zero or positive in one comparison, which a search of sorted items uses to stop at an equal key. For a built-in type the copy compares with `<` and `>`:

```cove
size_t find<T: ops::Ord>(const T *items, size_t n, T key) {
    for (size_t i = 0; i < n; i++) {
        int order = key.compare(&items[i]);    // -1, 0 or 1 for an int

        if (order <= 0) {
            return order == 0 ? i : n;
        }
    }

    return n;
}
```

`std::ops` also declares `Float`, which only `float` and `double` satisfy. With `T: ops::Float`, a body uses `T` as a real floating type: arithmetic and comparisons with C's rules, number literals as `T`, and `T<4>` and `T<4,4>` as its vectors and matrices. One body then serves both types, and the copy for `float` writes `0.5f` where the body wrote `0.5`:

```cove
T lerp<T: ops::Float>(T a, T b, T t) {
    return a + (b - a) * t;
}

T<3> midpoint<T: ops::Float>(T<3> p, T<3> q) {
    return (p + q) * 0.5;
}
```

A literal must be one `float` holds, so `16777217` and `1e300` are errors, and any other value of another type converts by a cast, `(T)n`. The rules are in [spec 8.4](spec/8-generics.md#84-checking-generic-bodies).

An impl can do the same for the vector and matrix types themselves: `impl<T: ops::Float> T<3>` gives its functions to `float<3>` and `double<3>`, so `v.dot(w)` works on either. An impl on one of them hides just the functions it defines, and the family's other functions, in their copies for that type too, call it:

```cove
impl<T: ops::Float> T<3> {
    T dot(const Self *o) const {
        Self p = *self * *o;

        return p[0] + p[1] + p[2];
    }

    T length_squared() const { return self.dot(self); }
}

impl double<3> {
    double dot(const Self *o) const { … }    // used by double<3>'s length_squared too
}
```

The rules are in [spec 8.6](spec/8-generics.md#86-generic-impls).

A generic struct may have bounds too, which whatever names it with a type parameter repeats, and a trait impl may cover every instance whose arguments satisfy its bounds. An instance's own impl of the trait wins over it:

```cove
struct Sorted<T: ops::Ord> {
    T items[8];
    size_t count;
}

impl<T: ops::Ord> Sorted<T> {
    T first() {
        return self.items[0];
    }
}

impl<T: ops::Eq> ops::Eq for Stack<T> {
    bool equals(const Self *other) const {
        if (self.count != other.count) {
            return false;
        }

        for (size_t i = 0; i < self.count; i++) {
            if (self.items[i] != other.items[i]) {
                return false;
            }
        }

        return true;
    }
}

impl show::Show for Stack<int> {
    void show() {
        io::printf("<%zu ints>", self.count);
    }
}
```

Now `a == b` works on two `Stack<int>`, since `int` is `Eq`, and `Sorted<Vec2>` is an error when `Vec2` has no `Ord` impl.

A trait may take type parameters, for what differs between its impls, such as the type a measurement comes in. Each impl gives the arguments, a type implements the trait once, and a bound states them, `X: Measure<float>`. A call reads a type parameter that only a bound names, as `T` of `total` here, from the impl of the type the call's arguments decided:

```cove
trait Measure<T> {
    T size() const;
}

impl Measure<float> for Cup {
    float size() const {
        return self.litres;
    }
}

T total<X: Measure<T>, T>(const X *x) {
    return x.size();
}

float litres = total(&c);    // X = Cup, then T = float from its impl
float same = Measure<float>::size(&c);    // the arguments, stated, must be Cup's impl's
```

An impl reads such a parameter the same way. After the struct's parameters, its head may list one that a bound names, and each instance takes it from its type's impl: with `impl<K: Measure<T>, T> Crate<K>`, a `Crate<Cup>` has `T = float`, so its `T total() const` returns a `float`.

The rules are in [spec 8.7](spec/8-generics.md#87-bounds), [spec 3.3](spec/3-impl-blocks-and-traits.md#33-traits) and [spec 8.8](spec/8-generics.md#88-operator-traits), and the operator traits in [std::ops](std/ops.md).

## 9. Putting it together

With everything above in `geo.cove` and `util/mathx.cove`, here is the finished `main.cove`:

```cove
import geo { Vec2, Circle, Rect };
import util::mathx;                       // brings in Vec2::dot
import std::io;

int main() {
    Circle c = { .pos = Vec2::new(0, 0), .vel = Vec2::new(1, 2), .r = 1 };
    Rect   r = { .pos = Vec2::new(5, 5), .vel = Vec2::zero(), .w = 2, .h = 3 };

    for (int i = 0; i < 3; i++) {
        c.step(1.0f);                     // promoted from Body
        r.step(1.0f);
    }

    io::printf("circle area %.2f\n", c.area());          // trait method
    io::printf("rect area   %.2f\n", r.area());
    io::printf("dot         %.1f\n", c.pos.dot(r.pos));    // extension method
    c.describe();                                    // Circle's own method

    return 0;
}
```

```console
$ cove run main.cove
circle area 3.14
rect area   6.00
dot         45.0
circle r=1.0
```

After three steps the circle is at (3, 6) and the rectangle hasn't moved from (5, 5), so the dot product is 3·5 + 6·5 = 45.

### Testing it

A test is a function marked `[[test]]` in a `*_test.cove` file beside the code. In a project with `geo.cove` in `source/`, this is `source/geo_test.cove`:

```cove
// geo_test.cove
import geo { Vec2, distance };
import std::test;

[[test]] void distance_of_a_3_4_5_triangle() {
    Vec2 a = { 0, 0 };
    Vec2 b = { 3, 4 };
    test::equal<float>(distance(a, b), 5);
}
```

`cove test` runs each test in a process of its own and shows a failed check's file, line, text and values ([std::test](std/test.md), [Testing](build/testing.md#testing)).

A test can replace a function for the rest of its process, and reach a module's statics. If `geo.cove` has
`long uptime() { return time(nullptr) - 100; }`, this test fixes the clock:

```cove
static time_t at_200([[maybe_unused]] time_t *t) {
    return 200;
}

[[test]] void reads_the_clock() {
    test::mock(time, at_200);    // every call of time in Cove code calls at_200
    test::equal<long>(geo::uptime(), 100);
}
```

Under `cove test --release` such a test is skipped ([std::test](std/test.md#mocks)).

A `[[bench]]` function in the same file is a benchmark: `cove test` only compiles it, and `cove test --bench` runs it
optimized and prints how long its loop takes per iteration ([std::bench](std/bench.md)).

## 10. Where next

- [From C to Cove](from-c.md): adopting Cove in a C project, calling C and being called from it, and a table of C patterns with their Cove form.
- [The design rationale](rationale.md): why each feature is shaped as it is, with the C it lowers to and what it costs.
- [The specification](spec.md): the rules, exactly.
- [The standard library](std/README.md): `std::libc`, `std::math`, `std::io`, `std::cli`, `std::string`, `std::text`, `std::error`, `std::mem`, `std::slice`, `std::list`, `std::pool`, `std::heap`, `std::deque`, `std::hash`, `std::sort`, `std::map`, `std::set`, `std::ordered`, `std::bitset`, `std::fmt` and `std::test`.
- [Building programs](build.md): projects, `cove.project`, packages and the commands.
- [Editors and debugging](editors.md): the VS Code extension, diagnostics as you type, navigation, and debugging in gdb and LLDB.
