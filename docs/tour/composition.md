# Composition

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

The initializer uses the promoted names `.pos` and `.vel` directly. You could also write `.body = { … }`, but not both for the same field. The `Measure` impls from [Traits and extension methods](traits-and-extension-methods.md) need no changes: `self.r` was always `Circle`'s own field.

## Shadowing, not overriding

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

## A few more rules

- **Nearest wins.** The struct's own members shadow promoted ones, which shadow members promoted from deeper down.
- **Ties are errors when used.** If a struct composes two structs that both have `pos`, then `x.pos` is an error, but `x.a.pos` and `x.b.pos` are fine.
- **No automatic conversions.** A function taking `Body *` doesn't accept a `Circle *`; pass `&c.body`.
- **Static functions and trait impls don't carry over.** `Circle::new()` does not find a `Body::new()`, and `Circle` doesn't implement a trait just because `Body` does.
- **Promotion works with `.`.** On a `Circle *p`, write `p.pos` or `p->body.pos`; `p->pos` is an error, because `->` keeps its C meaning.

Next: [Return values](return-values.md)
