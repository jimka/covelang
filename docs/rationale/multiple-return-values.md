# Multiple return values

A function can list several result types, `(int, int) divmod(…)`, and a caller takes them apart with `int q, int r = divmod(…);`. Rules: [spec 6.2](../spec/6-return-values.md#62-multiple-return-values).

```cove
// pairs.cove
(int, int) divmod(int a, int b) {
    return a / b, a % b;
}

int main() {
    int q, int r = divmod(7, 2);

    return q + r - 4;
}
```
```c
// generated C, abridged
struct pairs__divmod__ret { int _0; int _1; };
struct pairs__divmod__ret pairs__divmod(int a, int b) {
    { int cove_v0__ = a / b; int cove_v1__ = a % b; return (struct pairs__divmod__ret){ cove_v0__, cove_v1__ }; }
}
int main(void) {
    auto cove_r7_5__ = pairs__divmod(7, 2); int q = cove_r7_5__._0; int r = cove_r7_5__._1;
    return q + r - 4;
}
```

**Why.** C returns one value, so a second one goes through an out-parameter. The call site then no longer says what is an input and what is an output. A struct return is the C way to return two values. A small one is passed in registers on common ABIs, and a large one through a hidden pointer, as in hand-written C. Cove writes that struct for you and takes it apart at the call. Each function gets a struct of its own, so there is no shared tuple type to name, and C code can call the function and read `_0` and `_1`. The temporaries convert each value to its declared type, so the meaning is C23's own ([spec 7.4](../spec/7-4-lowering.md)).

Generic functions and the functions of generic impls may return several values too, each copy through a struct of its own. So a container's growth path can take and return its buffer and capacity as values: `(T *, size_t) grow<T>(T *data, size_t cap)`. The C compiler keeps those values in registers on common ABIs. A function that takes the container's address instead makes the C compiler keep them in memory.

**Cost.** One struct return, as in hand-written C, and no allocation. The generated C needs `auto`, from C23, which clang 20 has.

**Not chosen.**

- A shared struct per list of types, a tuple type: it needs a registry and an encoding of the element types in a tag name. Sharing matters only where tuple values flow between functions, which Cove does not allow.
- For a generic function, one struct named after the generic, its element types spelled per copy: two copies in one translation unit would define one tag twice with different members, so each copy names its struct after itself.
