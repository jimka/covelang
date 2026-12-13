# Methods and impl blocks

An `impl` block attaches functions to a struct, and `x.m()` calls them. Inside a method, `self` is a pointer to the receiver. Rules: [spec 3](../spec/3-impl-blocks-and-traits.md).

```cove
// meters.cove
struct Meter {
    int ticks;
}

impl Meter {
    void tick() {
        self.ticks++;
    }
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
