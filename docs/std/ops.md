# std::ops

[The standard library](README.md)

`std::ops` declares the operator traits (spec 8.8). A bound on one lets a generic body use its operators on a `T`, and
an impl of one for a struct makes its operators on that struct direct calls of the impl's function, in generic and in
ordinary code. The module has no code and no C file.

```cove
// money.cove
import std::io;
import std::ops;

struct Money {
    long cents;
}

impl ops::Ord for Money {
    int compare(const Self *other) const {
        return (self.cents > other.cents) - (self.cents < other.cents);
    }
}

impl ops::Add for Money {
    Self add(const Self *other) const {
        Self sum = { self.cents + other.cents };

        return sum;
    }
}

T max<T: ops::Ord>(T a, T b) {
    return a < b ? b : a;
}

int main() {
    Money rent = { 90000 };
    Money food = { 30000 };
    Money total = rent + food;

    io::printf("%ld %ld %d\n", total.cents, max<Money>(rent, food).cents, max<int>(3, 5));

    return food < rent ? 0 : 1;
}
```

| Trait | Function | Operators | Built-in types that satisfy it with no impl |
| --- | --- | --- | --- |
| `ops::Eq` | `bool equals(const Self *other) const` | `==`, `!=` (`!equals`) | arithmetic types, enums and pointers |
| `ops::Ord` | `int compare(const Self *other) const`, below, equal or above 0 | `<`, `<=`, `>`, `>=` (`compare(…) < 0` …) | arithmetic types, enums and pointers to objects |
| `ops::Add` | `Self add(const Self *other) const` | `+` | arithmetic built-in types |
| `ops::Sub` | `Self sub(const Self *other) const` | `-` | arithmetic built-in types |
| `ops::Mul` | `Self mul(const Self *other) const` | `*` | arithmetic built-in types |
| `ops::Div` | `Self div(const Self *other) const` | `/` | arithmetic built-in types |

- A copy for a built-in type keeps C's operator, so `max<int>` compares with `<` itself.
- A struct's impl lives in the struct's own module, as the orphan rule requires (spec 3.5); a C struct's may live in any
  module, once per trait program-wide (spec 3.7). A built-in or pointer type takes no impl of these traits, since C
  defines its operators (spec 3.8).
- An operator calls the impl with both operands of the struct's type, each by address when it is an lvalue qualified at
  most `const` and copied otherwise (spec 8.8). Any other mix, such as `p < 3`, is C's.
- A generic body reaches `Eq`, `Add`, `Sub`, `Mul` and `Div` only through their operators. With `T: ops::Ord` it may
  also call `a.compare(&b)`: the impl's function for a struct, and `-1`, `0` or `1` from `<` and `>` for a built-in
  type, each operand read once (spec 8.8).
