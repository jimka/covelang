# Exact parameters

`[[exact]]` on a parameter makes an argument that C would convert a Cove error at that argument, while a constant passes when the parameter's type holds its value. `std::test`'s `equal`, `equal_text` and `equal_c_text` use it. Rules: [spec 7.13](../spec/7-13-exact-parameters.md).

```cove
static bool same([[exact]] long a, [[exact]] long b) {
    return a == b;
}

bool five(long l) {
    return same(l, 5);    // 5 is an int that a long holds; same(l, i) for an int i is an error
}
```
```c
// generated C, abridged
static bool lengths__same(long a, long b) {
    return a == b;
}
bool lengths__five(long l) {
    return lengths__same(l, 5);
}
```

**Why.** A compare after a silent conversion can pass by accident: `equal<int>(n, 0)` for a `size_t n` of 4294967296 compares 0 with 0. The checker already sees every argument meet its parameter, so it can refuse the conversion there. It does so for every call, in every module and copy, where the C compiler's warnings see only the code they are asked to warn about. The attribute records the information where it exists, at the parameter, so a test's own helper can opt in as std's checks do.

A constant says its value. Its type is an accident of spelling (C has no literal of type `uint8_t`) or of a header (`UINT8_MAX` is an `int`), so Cove judges a constant by its value. An enum's arithmetic follows its underlying type: `w + 0` is an `unsigned long` for `enum Wide : unsigned long`. For an enum without a fixed type, only the compiler the build uses knows that type, since flags such as `-fshort-enums` change it. So Cove asks libclang, its front end, as it asks about `#if` lines ([spec 7.4](../spec/7-4-lowering.md)).

**Cost.** None at run time: the attribute changes no C. At compile time, Cove makes one comparison per marked argument, and one libclang evaluation per object-like macro of integer type, kept in the header cache. It asks libclang one question per Cove enum without a fixed type, with the enum's definition as C writes it, when its type is first needed, and keeps the answer in the answers cache ([The C header cache](../build/compiling.md#the-c-header-cache)). It reads a header enum's type with its declaration.

**Not chosen.**

- `-Wconversion` pragmas around test code, as before: they missed `bool`, signedness, copies and helper modules. They also made every narrowing conversion in test code an error.
- A rule for `std::test`'s checks only: the compiler would need a list of which parameters of which check are compared values.
- A rule on every parameter of type `T` in a generic: it would change every generic call, `v.push(i)` on a `List<long>` included.
- Allowing conversions that keep every value, as `int` to `long`: the check would then depend on which values can reach it, and `equal<long>(l, i)` reads as a compare of two `long`s.
- Judging named constants by type: `equal<uint8_t>(b, UINT8_MAX)` would be an error.
- Asking the C compiler for constant values through `constexpr` compound literals: the answer would be a C error rather than a Cove one at the argument.
- `int` for every enum without a fixed type: `paint(f ? k : RED)` would convert, where clang gives the `?:` `unsigned int`. And `take_ulong(w + 0)` would be an error naming `int`.
- Cannot tell for every enum without a fixed type: the common `enum Color { RED, GREEN }` would make every arithmetic on its values one Cove cannot judge.
