# Traits and extension methods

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

> Traits are compile-time contracts for now. You cannot yet write a function that accepts "anything that implements `Measure`"; trait objects are an open question in the spec. A generic function ([Bounds and operators](bounds-and-operators.md)) can require a trait with a bound.

## Extension methods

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

## Methods on built-in and pointer types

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

These types take trait impls too, so they meet the bounds of generic functions ([Bounds and operators](bounds-and-operators.md)):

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

An impl of a `std::ops` trait for one is an error, since C already defines their operators. The rules are in [spec 3.8](../spec/3-impl-blocks-and-traits.md#38-impls-on-built-in-and-pointer-types).

Next: [Composition](composition.md)
