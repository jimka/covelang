# Const methods

A method declared with `const` after its parameter list only reads its receiver: its `self` is a pointer to `const`, so it can be called on a `const` value. Rules: [spec 3.1](../spec/3-impl-blocks-and-traits.md#31-methods-and-static-functions).

```cove
// gauge.cove
struct Gauge {
    int level;
}

impl Gauge {
    int read() const {
        return self.level;
    }

    void fill() {
        self.level++;
    }
}

int peek(const Gauge *g) {
    return g.read();
}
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

- Const by default, with a mark on methods that change `self`: see [What Cove leaves out](../rationale.md#what-cove-leaves-out-for-now).
- Writing `self` out, `int read(const self)`: every method would have one parameter with a syntax of its own.
- Inferring constness from the body: a method's signature would change with its body, and a trait could not state it.
- Overloading on constness, as C++ allows: a name is one function per type in Cove.
