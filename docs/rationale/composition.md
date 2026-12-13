# Composition

`compose T name;` in a struct makes it contain a `T` whose members and methods can be used on the outer struct directly. Rules: [spec 5](../spec/5-composition.md).

```cove
// composed.cove
struct Shape {
    float x;
    float y;
}

impl Shape {
    float norm1() {
        return self.x + self.y;
    }
}

struct Circle {
    compose Shape base;
    float r;
}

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
