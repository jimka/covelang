# Putting it together

With everything so far in `geo.cove` and `util/mathx.cove`, here is the finished `main.cove`:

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

Next: [Tests and benchmarks](tests-and-benchmarks.md)
