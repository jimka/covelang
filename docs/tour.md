# A Tour of Cove

This guide walks through Cove by building a small program, one feature at a time. It assumes you know C. For exact rules and edge cases, see the [Cove Language Specification](spec.md); this guide shows how the pieces feel in use.

Cove is C23 with a handful of additions: modules, methods and traits, automatic dereferencing with `.`, struct composition, multiple return values, and must-use return values. Everything compiles to plain C function calls and field accesses, with no runtime and no hidden costs. If you can picture the C a construct turns into, you understand it.

> The `cove` toolchain is an early scaffold. Plain C and modules (sections 1 and 2), impl blocks and `.` on pointers (section 3), traits and extension methods (section 4), composition (section 5), must-use warnings and multiple return values (section 6) and working with C (section 7) work today, and the program in section 8 compiles and runs. The command-line usage may still change.

## 1. Hello, Cove

```cove
// hello.cove
import c "stdio.h";

int main() {
    printf("Hello, Cove\n");
    return 0;
}
```

```console
$ cove run hello.cove
Hello, Cove
```

A program with several files is easier to build as a project: `cove init hello` creates one, and `cove run` inside it builds and runs it. See [Building Cove Programs](build.md).

Three things already differ from C:

- **`import c` instead of `#include`.** It reads the header's declarations through Clang. `#include` still works for C headers, but `import c` is the Cove way.
- **`main()` takes `()`, not `(void)`.** In C23 an empty parameter list means no parameters, so the old idiom is unnecessary.
- **`printf`'s ignored return value is fine.** Functions from C headers keep C rules. Cove's own functions are stricter, as section 6 shows.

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
import c "math.h";
import c "stdio.h";

struct Vec2 { float x; float y; }

static float sq(float v) { return v * v; }      // private to geo

float distance(Vec2 a, Vec2 b) {
    return sqrtf(sq(a.x - b.x) + sq(a.y - b.y));
}
```

Note that `struct Vec2 { … }` needs no trailing semicolon, and the type is usable as plain `Vec2` with no typedef. Each declaration declares one name, so the fields are `float x; float y;` rather than C's `float x, y;`.

Use it from `main` with a qualified name:

```cove
// main.cove
import geo;
import c "stdio.h";

int main() {
    geo::Vec2 a = { 0, 0 };
    geo::Vec2 b = { 3, 4 };
    printf("%.1f\n", geo::distance(a, b));    // 5.0
    return 0;
}
```

Writing `geo::` everywhere gets tiresome, so list the names you use often:

```cove
import geo { Vec2, distance as dist };  // geo::Vec2 still works too
import util::mathx as mx;               // short alias for a long path
```

`as` inside the braces renames one name: `dist(a, b)` calls `geo::distance`, and a plain `distance` is not bound.

The rules worth remembering:

- **Imports go at the top,** before any other declaration. The compiler reads them in a quick pre-pass to work out build order.
- **Everything not `static` is exported.** `sq` above is invisible outside `geo`.
- **Each module is its own namespace.** Two modules can both export a `distance`; you tell them apart by qualification.
- **A module name only counts before `::`.** After `import util::io;` you can still have a variable, function or local called `io`; `io::answer()` always means the module.
- **No forward declarations or headers.** Modules can even import each other in a cycle; the compiler gathers all declarations before checking bodies.
- **Imports are not transitive,** unless re-exported. If `main` uses something from `util::mathx`, it imports it directly. A module can pass one on instead: with `export import util::mathx;` in `geo`, a file that imports `geo` reaches mathx's names as `geo::name`, can call its methods, and sees its C names. With a list, only the listed names pass on: with `export import geo { Vec2, distance };` in a module `shapes`, a file that imports `shapes` reaches `shapes::Vec2` and `shapes::distance`, and can still call Vec2's methods, but no other name of `geo`; `shapes` can use the two unqualified.
- **Macros stay in their file.** A `#define` in `geo.cove` is not visible in `main.cove`; export constants as `enum` or `const` instead.

Under the hood, `geo::distance` is an ordinary C function named `geo__distance`.

## 3. Structs and methods

An `impl` block attaches functions to a struct. Add one to `geo.cove`:

```cove
impl Vec2 {
    static Vec2 new(float x, float y) { return (Vec2){ x, y }; }

    float length() { return sqrtf(self.x * self.x + self.y * self.y); }

    [[discardable]] Vec2 *scale(float k) {
        self.x *= k;
        self.y *= k;
        return self;
    }
}
```

- **Methods get `self` for free.** Inside `length`, `self` is a `Vec2 *` pointing at the receiver. You never declare it.
- **`static` means no `self`.** `new` is a static function, called on the type rather than a value. (Inside an impl, `static` does not mean private.)
- **`[[discardable]]`** lets callers ignore `scale`'s return value, which exists only for chaining. Section 6 explains why that matters.

Calling them:

```cove
Vec2 v = Vec2::new(3, 4);       // Vec2__new(3, 4)
float len = v.length();         // Vec2__length(&v)          5.0
v.scale(2);                     // Vec2__scale(&v, 2)
v.scale(2).scale(0.25f);        // chains: scale returns Vec2 *
float l2 = Vec2::new(1, 1).length();   // a temporary is made for you
```

The comments show what each line compiles to. A method call is just a C function call with the receiver's address passed first.

### Dot works on pointers

In Cove you can use `.` on pointers as well as values; the compiler dereferences for you. That is why `self.x` works above even though `self` is a pointer. It also tidies up pointer-heavy code:

```cove
struct Node { int value; struct Node *next; }

int sum(Node *n) {
    int total = 0;
    for (; n; n = n.next)        // n->next
        total += n.value;        // n->value
    return total;
}
```

It works through any number of pointer levels, and for method calls too: `p.length()` on a `Vec2 *p` passes `p` straight through without copying. `->` still works if you prefer it, and existing C code using it compiles unchanged. Like `->`, auto-deref does no null checks.

## 4. Traits and extension methods

A trait names a set of functions a type promises to provide. Add two shapes and a trait to `geo.cove`:

```cove
trait Measure {
    float area();
    float perimeter();
}

struct Circle { Vec2 pos; float r; }
struct Rect   { Vec2 pos; float w; float h; }

impl Measure for Circle {
    float area()      { return 3.14159f * self.r * self.r; }
    float perimeter() { return 2 * 3.14159f * self.r; }
}

impl Measure for Rect {
    float area()      { return self.w * self.h; }
    float perimeter() { return 2 * (self.w + self.h); }
}
```

The compiler checks that each impl defines exactly what the trait declares. Calls look like any other method:

```cove
Circle c = { .pos = Vec2::new(0, 0), .r = 2 };
float a = c.area();     // Circle__Measure__area(&c)
```

Traits can also require static functions, using `Self` for the implementing type:

```cove
trait Default { static Self zero(); }

impl Default for Vec2 {
    static Self zero() { return (Vec2){ 0, 0 }; }
}

Vec2 z = Vec2::zero();          // or Vec2::Default::zero()
```

If two traits implemented by one type both define a method with the same name, plain `x.m()` is ambiguous; call it as `Measure::area(&c)` instead.

> Traits are compile-time contracts for now. You cannot yet write a function that accepts "anything that implements `Measure`"; trait objects and generics are open questions in the spec.

### Extension methods

You can add methods to a type from a different module. Put a dot product in `util/mathx.cove`:

```cove
// util/mathx.cove
import geo { Vec2 };

impl Vec2 {
    float dot(Vec2 o) { return self.x * o.x + self.y * o.y; }
}
```

`dot` is available only in files that import `util::mathx`; elsewhere, `Vec2` has just the methods `geo` gave it. Two limits keep this orderly:

- A method name can be defined only once across all of a type's inherent impls, program-wide.
- **Orphan rule:** a trait impl must live in the module of the type or of the trait. `impl Measure for Vec2` would be allowed in `geo`, but not in `util::mathx`, which declares neither.

## 5. Composition

Both shapes have a position, and soon they will move. Rather than duplicating that, pull it into a `Body` and compose it into each shape:

```cove
struct Body { Vec2 pos; Vec2 vel; }

impl Body {
    void step(float dt) {
        self.pos.x += self.vel.x * dt;
        self.pos.y += self.vel.y * dt;
    }
    void describe() { printf("body at %.1f, %.1f\n", self.pos.x, self.pos.y); }
    void report()   { self.describe(); }
}

struct Circle { compose Body body; float r; }
struct Rect   { compose Body body; float w; float h; }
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
    void describe() { printf("circle r=%.1f\n", self.r); }
}

c.describe();   // Circle__describe(&c)        "circle r=1.0"
c.report();     // Body__report(&c.body)       "body at 1.0, 2.0"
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

This catches dropped error codes, the most common silent bug in C. Mark functions whose result is optional with `[[discardable]]`, as `Vec2::scale` did in section 3. Functions from C headers are exempt, so `printf` and `memcpy` stay quiet. Build with `-Werror` to make the warning an error.

### Returning several values

A function can return several values instead of filling in an out-parameter. List the types in parentheses, and separate the values with commas in `return`:

```cove
// digits.cove
import c "stdio.h";

struct Error { int code; }

(int, Error) parse_digit(char c) {
    if (c < '0' || c > '9') {
        return 0, (Error){ 1 };
    }

    return c - '0', (Error){ 0 };
}

int main() {
    int n, Error err = parse_digit('7');     // declares n and err
    printf("%d %d\n", n, err.code);

    n, err = parse_digit('x');               // assigns both
    printf("%d %d\n", n, err.code);

    _, Error last = parse_digit('3');        // _ skips a value
    printf("%d\n", last.code);
    return 0;
}
```

This prints `7 0`, `0 1` and `0`. Each element of the declaration is a type and a name, like a declaration of its own. Under the hood each such function returns a small struct, so there is no allocation. A call that returns several values must be taken apart like this, returned with `return parse_digit(c);` from a function with the same types, or called as a statement, where ignoring it warns as usual.

## 7. Working with C

Cove compiles to C, so the two mix freely.

- **Calling C from Cove:** `import c "header.h";`. In your own modules a header makes visible what it declares itself, not what the other headers it includes declare: `import c "stdio.h";` gives `printf` and `FILE` but not `size_t`, which comes with `import c "stddef.h";` or `import std::libc;` (`c_visibility = "transitive"` in `cove.project` gives C's meaning). Its functions, types and macros become available, unqualified and unchanged, in the module and in the modules that import it directly. A macro that stands for a value has that value's type, so `INT_MAX` is an `int` and `stdout` a `FILE *` to Cove, and `.` auto-derefs it like any pointer. Through such a module they can also be qualified: with `import std::libc;`, `libc::remove(path)` reaches C's `remove` even where a Cove function of that name hides it. Names starting with `__` are left out, as C reserves them for the implementation; list one to expose it: `import c "lw.h" { __lw_word };`. `import c "zlib.h" link "z";` also links the library, so a module holding that line is all its users need to import. `import c "png.h" pkg "libpng";` gets the include directories and libraries from pkg-config instead, and a project can give them in `cove.project`. Macros are used as in C, including those that take a type or expand to a string: `va_arg(args, int)`, `offsetof(Circle, base.x)`, `printf("%" PRId64 "\n", n)`.
- **Methods on C structs:** an impl block can attach to a struct from a header, named by its typedef or by its tag, and `compose` can take one:

```cove
impl FILE {
    void line(const char *text) { fputs(text, self); fputc('\n', self); }
}

stdout.line("hello");    // calls FILE's method: stdout is a FILE *
```

  A trait impl for a C struct must live in the trait's module, since a C struct belongs to no module.
- **The C standard library:** `import std::libc;` imports the common headers (`stdio.h`, `stdlib.h`, `string.h`, `math.h` and the rest listed in `lib/std/README.md`) and links `libm`. Write it in each module that calls libc. For fewer names, import a topic instead, such as `import std::libc::io;` for `stdio.h` or `import std::libc::string;` for `string.h`; its names are then also reachable as `io::printf`.
- **Cove-shaped I/O:** `import std::io;` gives files and the standard streams with readable names, `io::File` and methods on it, and the modes of `io::open_file` as an enum, so a typo in a mode is a compile error. Of `stdio.h` it passes on only the names it lists, `FILE`, `stdin`, `stdout`, `stderr`, `EOF` and `size_t`; its own functions and types are `io::name`:

```cove
// notes.cove
import std::io;

int main() {
    io::File *file = io::open_file("notes.txt", io::WRITE);

    if (file == nullptr) {
        return 1;
    }

    file.printf("%d %d\n", 1, 2);        // fprintf, through vfprintf
    io::write_line("done");              // puts
    stdout.write("bye\n");               // fputs to the standard output

    return file.close() == EOF;
}
```

  Errors work as in C: `NULL` or `EOF`, and `errno` says why. `lib/std/README.md` lists the functions. The writes are `[[discardable]]`; check `file.error()` instead, or the result of `flush()` or `close()`, where buffered output is written. For `stdio.h` itself, also `import std::libc::io as stdio;`.
- **Variadic functions:** name the variable arguments, and Cove calls `va_start` and `va_end` for you. Inside, `args` is a `va_list`, which `vprintf` takes and `va_arg` reads, and `...args` as the last argument passes it on to another Cove function that names its own:

```cove
// tagged.cove
import std::io;

/** printf with a prefix: args holds the arguments after fmt. */
[[gnu::format(printf, 2, 3)]] int tagged(const char *tag, const char *fmt, ...args) {
    stdout.printf("[%s] ", tag);

    return stdout.printf(fmt, ...args);    // forwards args to std::io's printf
}
```

  Forwarding does not copy `args`, so to pass it on twice, forward a `va_copy` the first time. A function with plain `...` stays C.
- **Inlining across modules:** each module compiles to its own C file, so a call into another module is a real call unless the C compiler sees the body. Mark a small function `inline` to let every caller's C compiler see it, or put `[[inline]]` before a statement to inline every Cove call in it, marked or not:

```cove
// twice.cove
import std::io;

inline int twice(int x) { return 2 * x; }

int main() {
    int n = 0;
    [[inline]] n = twice(twice(3));      // both calls inlined
    stdout.write_line("done");           // std::io's methods are inline
    io::printf("%d\n", n);
    return 0;
}
```

  `[[inline]]` reports a call it cannot inline, such as one of the variadic `stdout.printf`.
- **Calling Cove from C:** each module produces a generated header, and a `.c` file when it defines anything. C code includes the header (`geo.cove.h`) and calls the mangled names, such as `geo__distance` or `geo__Vec2__length`.
- **Friendlier names for C:** give a function or method a stable C name with `[[export]]`:

```cove
impl Vec2 {
    [[export("vec2_length")]]
    float length() { return sqrtf(self.x * self.x + self.y * self.y); }
}
```

```c
// legacy.c
#include "geo.cove.h" // generated by cove
float l = vec2_length(&v);   // self is the first argument
```

- **Debugging:** the generated C carries `#line` directives, so gdb, lldb and compiler errors point at your `.cove` lines.
- **Porting C code:** most C pastes in unchanged. The exceptions are identifiers named after new keywords (`import`, `impl`, `trait`, `compose`, `self`, `Self`), `struct A { … } a;` declarations, declarations of several names at once (`int a, b;`), declared names containing `__`, and calls that ignore results. See the differences table in the spec.

## 8. Putting it together

With everything above in `geo.cove` and `util/mathx.cove`, here is the finished `main.cove`:

```cove
import geo { Vec2, Circle, Rect };
import util::mathx;                       // brings in Vec2::dot
import c "stdio.h";

int main() {
    Circle c = { .pos = Vec2::new(0, 0), .vel = Vec2::new(1, 2), .r = 1 };
    Rect   r = { .pos = Vec2::new(5, 5), .vel = Vec2::zero(), .w = 2, .h = 3 };

    for (int i = 0; i < 3; i++) {
        c.step(1.0f);                     // promoted from Body
        r.step(1.0f);
    }

    printf("circle area %.2f\n", c.area());          // trait method
    printf("rect area   %.2f\n", r.area());
    printf("dot         %.1f\n", c.pos.dot(r.pos));   // extension method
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

## 9. Cheat sheet

| In C | In Cove |
| --- | --- |
| `#include "geo.h"` | `import geo;` |
| `#include <stdio.h>` | `import c "stdio.h";` |
| `#include <stdio.h>`, `<stdlib.h>`, `<string.h>` … | `import std::libc;` |
| `#include <string.h>` alone | `import std::libc::string;` |
| `fprintf(stdout, "%d\n", n)` | `stdout.printf("%d\n", n)` with `import std::io;` |
| `fopen(path, "r")` | `io::open_file(path, io::READ)` with `import std::io;` |
| `#include "geo.h"` in `shapes.h`, so that `shapes.h`'s includers get geo too | `export import geo;` in `shapes.cove` |
| `geo_distance(a, b)` | `geo::distance(a, b)` |
| `typedef struct Vec2 Vec2;` | Not needed: `Vec2 v;` just works |
| `struct Vec2 { … };` | `struct Vec2 { … }` |
| `int a, b;` | `int a; int b;` |
| `vec2_length(&v)` | `v.length()` |
| `vec2_new(1, 2)` | `Vec2::new(1, 2)` |
| `p->next->value` | `p.next.value` |
| `c.body.pos.x` with a plain field | `c.pos.x` with `compose Body body;` |
| `__attribute__((warn_unused_result))` | The default; opt out with `[[discardable]]` |
| `int parse(const char *s, Error *err)` | `(int, Error) parse(const char *s)` |
| Forward declarations and header files | Not needed |
| `static inline` function in a header | `inline` on the function, in any module |
| `__attribute__((always_inline))` | `[[inline]]` before the calling statement |
