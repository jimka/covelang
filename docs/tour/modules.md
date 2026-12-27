# Modules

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
- **Imports are not transitive,** unless passed on. If `main` uses something from `util::mathx`, it imports it directly. A module can pass one on instead, with an export line after its imports: with `import util::mathx;` and `export util::mathx;` in `geo`, a file that imports `geo` reaches mathx's names as `geo::name`, can call its methods, and sees the C names mathx passes on. An export list passes on only the names it lists: with `import geo { Vec2, distance };` and `export { Vec2, distance };` in a module `shapes`, a file that imports `shapes` reaches `shapes::Vec2` and `shapes::distance`, and can still call Vec2's methods, but no other name of `geo`; `shapes` uses the two unqualified, as its list binds them ([spec 2.2](../spec/2-modules.md#22-visibility)).
- **No macros of your own.** A Cove file has no `#define`: write a constant as `constexpr` or an `enum`, a function-like macro as an `inline` function or a generic, a type as a `typedef`. Macros belong in C headers, which you bring in with `import c` ([spec 2.4](../spec/2-modules.md#24-c-headers-and-the-preprocessor)).
- **A module can have a version per architecture.** Beside `geo.cove`, a `geo.x86_64.cove` replaces it when the build targets x86-64, so it can use that architecture's intrinsics while other targets keep `geo.cove` ([spec 2.7](../spec/2-modules.md#27-target-files)).

Under the hood, `geo::distance` is an ordinary C function named `geo__distance`.

Next: [Structs and methods](structs-and-methods.md)
