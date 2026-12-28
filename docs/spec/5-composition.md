# 5. Composition

A field declared with `compose` has its members, both fields and methods, promoted into the enclosing struct. This is composition, not inheritance: it is resolved entirely at compile time, lowers to plain field access, and does not change layout or ABI.

```cove
struct Shape {
    float x;
    float y;
}

impl Shape {
    void move(float dx, float dy) {
        self->x += dx;
        self->y += dy;
    }

    float area() {
        return 0;
    }

    void describe() {
        printf("area %f\n", self.area());
    }
}

struct Circle {
    compose Shape base;
    float r;
}

impl Circle {
    float area() {
        return 3.14159f * self->r * self->r;
    }
}

Circle c = { .x = 0, .y = 0, .r = 2 };

c.move(1, 1);                // Shape__move(&c.base, 1, 1)   promoted method
float x  = c.x;              // c.base.x                      promoted field
float a1 = c.area();         // Circle__area(&c)              own method shadows
float a2 = c.base.area();    // Shape__area(&c.base)          explicit path
c.describe();                // Shape__describe(&c.base)      prints "area 0"
```

## 5.1 Syntax

`compose T name;` inside a struct body, where `T` is a struct type, possibly qualified (`compose geo::Shape base;`) or named by its tag (`compose struct tm when;`), which a header of the module's C file must declare (2.4).

- The field name is required. The composed field is an ordinary field: `c.base` and `&c.base` work, and C code sees a normal struct member.
- A struct may compose several structs, and composed structs may themselves compose others.
- `T` is a type name, possibly qualified or a typedef, or `struct` and a tag, that denotes an unqualified struct with a definition in a Cove module or in an `import c` header (2.4). Unions, enums, other types and structs whose members the compiler cannot see, such as an opaque C struct, are rejected.
- `compose` declares exactly one field, by value: no array, bit-field, initializer or second declarator. It may appear in any struct body, including a block-scope struct and a C11 anonymous struct member, but not in a union.
- Macros see the C layout, as C code does: write `offsetof(Circle, base.x)`, not `offsetof(Circle, x)`, which is an error that names `base.x` (2.4).
- A member that a header reaches through a macro, such as POSIX's `sa_handler`, is not promoted, because the macro expands to a path of its own: write `s.act.sa_handler`.
- v0 composes by value only. Composing through a pointer is an open question (section 9).

## 5.2 Lookup rules

Member lookup searches by depth: depth 0 is the struct's own members, depth 1 the members of the structs it composes, and so on. At each depth, fields come first, then inherent methods, then trait methods, as in 3.4.

- **Shallowest wins.** A member at a lower depth shadows any member of the same name further down, including a field shadowing a method.
- **Same-depth clashes are errors on use.** If two composed structs at the same depth both provide `m`, then `expr.m` is an error. The struct definition itself is legal, and the explicit path (`expr.a.m`) resolves it.
- Diamonds, where one struct is reached through two composed structs, are same-depth clashes and follow the same rule.
- The fields of a C11 anonymous struct or union member are the struct's own fields (depth 0), as in C, and `const` where the member is declared `const`. A `compose` field inside an anonymous struct member promotes into the enclosing struct like one declared directly.
- Promoted methods are found only where their impl is in scope (3.5). An impl function out of scope is not a candidate, so the search continues.

## 5.3 Promoted methods

- A promoted method receives the address of the composed field as `self`: `c.move(1, 1)` becomes `Shape__move(&c.base, 1, 1)`.
- Through auto-deref the address is computed without a copy: with `Circle *p`, `p.move(1, 1)` becomes `Shape__move(&p->base, 1, 1)`. For a receiver that is not an lvalue only the composed field is copied: `make().move(1, 1)` becomes `Shape__move((struct Shape[1]){ make().base }, 1, 1)`.
- The composed field of a `const` object is `const`, so with `const Circle c`, `c.move(1, 1)` is an error unless `move` is const (3.4).
- Static functions are not promoted. `Circle::new()` does not find `Shape::new()`.
- Trait impls do not transfer. Promoted trait methods can be called through `.`, but `Circle` does not count as implementing a trait because `Shape` does.

## 5.4 No overriding

A struct can shadow a promoted method for its own callers, but cannot change what the composed struct's methods call. Inside a `Shape` method, `self` is a `Shape *`, so `self.area()` always resolves to `Shape__area`. In the example above, `c.describe()` prints `area 0`. There is no virtual dispatch.

## 5.5 Initializers

Designated initializers may use promoted field names, resolved by the same lookup rules: `(Circle){ .x = 1, .r = 2 }` lowers to `{ .base.x = 1, .r = 2 }`. Each field designator is looked up in the type the previous one reached, and nested brace lists in the type they initialize, so `.pos.x = 1` and fields promoted from deeper structs work too.

- Initializing the composed field as a whole (`.base = { … }`) also works. Using both forms for the same composed field in one brace list is an error. This covers every composed field on the promoted path: `.outer = { … }` together with a `.y` promoted through `outer.base` is an error. Writing the path out (`.base = { … }, .base.x = 1`) keeps its C meaning.
- A designator that names a method, or no member, is an error.
- A positional item directly after a promoted designator is an error, because C would continue inside the composed field: write `{ .x = 1, .y = 2 }`, not `{ .x = 1, 2 }`.
- Each nested aggregate has its own braces. An item, positional or designated, that initializes a struct, union, array, vector or matrix member or element is a brace list, or an expression that initializes it whole: a value of its type, a string literal for an array of characters (C23 6.7.11), or a literal for a `Str` (7.7). Brace elision, where C gives an item without braces to the aggregate's first member or element and the items after it to the rest (C23 6.7.11), is an error that names the member or element and shows its braces: with `struct Entry { Str key; int value; }` and `struct Outer { Entry e; int x; }`, `Outer o = { "one", 1, 2 };` is an error that says to write `{ "one", 1 }` for `e`. An anonymous struct or union member is one member and takes its own braces too. Not elision, and valid: `{}`; `{0}`, C's zero initializer for any object, also one whose first member is an aggregate; a vector's own list (7.11); a designator that names a nested member, `.in.b = 1`.
- Positional items follow C's current-object rule (C23 6.7.11): each fills the next member or element of the list's object, and of a union its first member. A designator moves the place, and the positional items after it continue from the next member or element, past the end of the aggregate the designator went into to the member after it. Cove places every item this way, a C struct's members included, and checks it against its member or element. With `struct In { int a; int b; }`:

    | List | Where the items go |
    | --- | --- |
    | `R r = { { 1, 2 }, "abc" };`, `struct R { In in; Str s; }` | `r.in.a`, `r.in.b`, and `r.s`, a `Str` of length 3 (7.7) |
    | `D d = { .in.b = 5, "abc" };`, `struct D { In in; Str s; }` | `d.in.b`, then `d.s` |
    | `W w = { { { 1, 2 }, { 3 }, 4 }, "abc" };`, `struct W { struct c_rec r; Str s; }`, a header defining `struct c_rec { int a[2]; union { int i; float f; }; int z; };` | `w.r.a[0]`, `w.r.a[1]`, `w.r.i`, `w.r.z`, `w.s` |

- A C macro that C takes as the initializer of the member or element, as one that expands to a brace list (2.4), fills it: with `struct Guard { pthread_mutex_t lock; Str name; }`, `Guard g = { PTHREAD_MUTEX_INITIALIZER, "abc" };` gives `g.name` a `Str`.
- Where Cove cannot tell whether an item without braces needs them, because the member or element has a type it cannot see (2.4) that libclang does not read as a scalar, or a type parameter, opaque in a generic body (8.4), or the item has such a type in an aggregate, or an item for a struct's or union's member is several to C, by a macro whose expansion has a comma that nothing encloses, the items from there pass to C as written, which places them by its own rule. The same holds where the place depends on what Cove cannot see: the type of the list's object, a member or element designated inside an element whose index it cannot compute, as in `[i].x`, or a designator into a member whose type it cannot see or an array whose length it cannot compute. The first of those items whose meaning depends on its place gets a warning that says why: a brace list, an array, a string literal among them, or a pointer, where the list's object has a member or element that is no scalar, as a `Str` (7.7) or a slice (7.14), whose first field C would give the pointer. The elements of an array have one type, so an index alone that Cove cannot compute, as in `[i] = "a", "b"`, loses no place. A scalar type Cove does not model, as `_Float16`, takes an item without braces. With `struct W { wide w; Str s; }`, `wide` a typedef of `char __attribute__((vector_size(128)))`, a vector wider than Cove's (7.11), `W w = { 1, "lost" };` warns at `"lost"` that the item before it may fill `w` or need braces of its own, while with `struct H { half h; Str s; }`, `half` a typedef of `_Float16`, `H h = { 1, "kept" };` converts `"kept"`. With `#define PAIR 1, 2` in a header and `struct S { int a; int b; Str c; }`, `S s = { PAIR, "y" };` warns at `"y"` that `PAIR` may be more than one item. A designated item that Cove can follow puts the place back on its path.

## 5.6 Conversions

Composition adds no implicit conversions in v0. To pass a `Circle` where a `Shape *` is expected, write `&c.base`. The error of such a conversion (7.1) has a note that shows what to write, `&c.base`, or `c.base` where the struct itself is wanted. It names every composed struct of the wanted type, at any depth, as `&t.from` or `&t.to`, and prefers none. There is no note where `&c.base` would not convert either, because `c` is `const` and the target is not, or because the value has no address. Implicit upcasting and downcasting are open questions (section 9).
