# std::ops

[The standard library](README.md)

`std::ops` declares the operator traits (spec 8.8), `Float`, a bound for `float` and `double` ([below](#float)), and
`Key`, the form a map or set is looked up by ([below](#key)). A
bound on an operator trait lets a generic body use its operators on a `T`, and an impl of one for a struct makes its
operators on that struct direct calls of the impl's function, in generic and in ordinary code. `compare` orders two
values of any type with `Ord` ([below](#compare)). The module has no C file: `compare` is generic, so the modules that
use it hold its copies.

```cove
// money.cove
import std::io;
import std::ops;

struct Money {
    long cents;
}

impl ops::Ord for Money {
    int compare(const Self *other) const {
        return ops::compare(self.cents, other.cents);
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
| `ops::Eq<Other>` | `bool equals(const Other *other) const` | `==`, `!=` (`!equals`) | arithmetic types, enums and pointers |
| `ops::Ord<Other>` | `int compare(const Other *other) const`, below, equal or above 0 | `<`, `<=`, `>`, `>=` (`compare(…) < 0` …) | arithmetic types, enums and pointers to objects |
| `ops::Add<Other, Result>` | `Result add(const Other *other) const` | `+` | arithmetic built-in types |
| `ops::Sub<Other, Result>` | `Result sub(const Other *other) const` | `-` | arithmetic built-in types |
| `ops::Mul<Other, Result>` | `Result mul(const Other *other) const` | `*` | arithmetic built-in types |
| `ops::Div<Other, Result>` | `Result div(const Other *other) const` | `/` | arithmetic built-in types |
| `ops::Key<L>` | `L key() const`, `int compare_key(const L *form) const` | none: a lookup's argument converts to `L` | every type, as its own key `L` |

`Other` and `Result` are `Self` where an impl leaves them out, so `impl ops::Add for Money` declares
`Self add(const Self *other) const`. An impl that names them is for [two types](#two-types).

- A copy for a built-in type keeps C's operator, so `max<int>` compares with `<` itself. The result of `+`, `-`, `*` and `/` is a `T` also for a small type such as `uint8_t`, where C alone would give an `int`.
- A struct's impl lives in the struct's own module, as the orphan rule requires (spec 3.5); a C struct's may live in any
  module, once per trait program-wide (spec 3.7). A built-in or pointer type takes an impl of these traits only
  with a struct as the other type, since C defines its other operators (spec 3.8).
- An operator with a struct operand calls that struct's impl, the left one's when both are structs. The other operand
  converts to that struct as an argument does, so `got == "quit"` converts the literal. A comparison of std's string
  types, or of one and a literal, compares their `Str` views, as `s == "quit"` with a `String s` does
  ([std::string](string.md)). Each operand goes by address when it is an lvalue qualified at most `const` and is copied
  otherwise (spec 8.8). Any other operator with a structure or union operand is an error (spec 7.1).
- A generic body reaches `Eq`, `Add`, `Sub`, `Mul` and `Div` only through their operators. With `T: ops::Ord` it may
  also call `a.compare(&b)`: the impl's function for a struct, and `-1`, `0` or `1` from `<` and `>` for a built-in
  type, each operand read once (spec 8.8).

## Two types

An impl that names another type is for an operator between the two. The trait's first argument is the right operand's
type, and the second the result's, `Self` if left out:

```cove
// price.cove
import std::io;
import std::ops;

struct Money {
    long cents;
}

impl ops::Mul<long> for Money {
    [[commutative]] Self mul(const long *count) const {
        return (Self){ self.cents * *count };
    }
}

/** An amount in whole cents. */
impl ops::Ord<long> for Money {
    int compare(const long *cents) const {
        return ops::compare(self.cents, *cents);
    }
}

int main() {
    Money price = { 250 };
    Money three = price * 3;
    Money four = 4 * price;

    io::printf("%ld %ld\n", three.cents, four.cents);

    return 500 < three ? 0 : 1;
}
```

- **Both orders.** `[[commutative]]` makes one impl of `Add` or `Mul` serve `price * 4` and `4 * price`. Without it, the
  other order is an error. A comparison always serves both.
- **Conversions.** A number converts to the impl's type only without loss, as beside a vector: `price * 3` works, and
  `price * 2.5` is an error that shows the cast. A string literal becomes a `Str`.
- **The operator only.** Such an impl satisfies no bound and has no function to call by name, `price.mul(3)`. It cannot
  be generic, and `price *= 3` does not call it.

The rules are in [spec 8.8](../spec/8-generics.md#88-operator-traits).

## compare

`ops::compare(a, b)` is negative, 0 or positive as `a` orders before, with or after `b`, for any type with `Ord`. A
number has no `compare` of its own to call, so this is how an impl of `Ord` compares its fields:

```cove
// version.cove
import std::ops;

struct Version {
    int major;
    int minor;
}

impl ops::Ord for Version {
    int compare(const Self *other) const {
        if (self.major != other.major) {
            return ops::compare(self.major, other.major);
        }

        return ops::compare(self.minor, other.minor);
    }
}

int main() {
    Version installed = { 1, 9 };
    Version offered = { 1, 10 };

    return installed < offered ? 0 : 1;
}
```

- For two `int`s it compiles to the same instructions as `(a > b) - (a < b)`. `a - b` is not a comparison: it overflows
  for ints far apart.
- Both values are passed by value and must have one type, which the call infers. For a large struct, `a.compare(&b)`
  copies nothing.
- `ops::compare(name, "ada")` with a `Str name` compares bytes, and a `String` beside a literal passes its view,
  `name.as_str()`. Two literals are an error, as they would compare by address
  ([spec 8.3](../spec/8-generics.md#83-type-arguments)): write `ops::compare<Str>("ada", "bo")`.
- A NaN is neither less nor greater than any number, so comparing one gives 0.

## Float

`ops::Float` has no function. Only `float` and `double`, unqualified, satisfy it, with no impl, and an impl of it is an
error. A body over `T: ops::Float` uses `T` as a real floating type, with C's arithmetic, comparisons and casts, number
literals as `T`, and `T<N>` and `T<C,R>` as its vectors and matrices (spec 8.4, 8.8). So one body replaces a `float`
and a `double` twin, and each copy is the function you would write for its type:

```cove
// scale.cove
import std::io;
import std::ops;

T<3> scaled<T: ops::Float>(T<3> v, T k) {
    return v * k * 0.5;
}

int main() {
    float<3> f = scaled<float>((float<3>){ 1, 2, 3 }, 4);
    double<3> d = scaled<double>((double<3>){ 1, 2, 3 }, 4);
    io::printf("%g %g\n", (double)f.z, d.z);

    return 0;
}
```

- A literal beside a `T` becomes a `T` that `float` must hold: `16777217` and `1e300` are errors. Any other value of
  another type converts by a cast, `(T)n`.
- `T<N>` counts each lane as `double`'s 8 bytes, so `T<8>` is the widest. Its comparisons are errors, since their lane
  mask differs between the copies.

## Key

`ops::Key<L>` names the form `L` a key is looked up by in a `Map`, `Set`, `OrderedMap` or `OrderedSet`. `String` and
`Utf8` implement `Key<Str>`; a type with no impl is its own key, with no impl needed, so an `int`, an enum or a struct
key is looked up by itself, as before. A lookup's argument converts to the form (spec 7.7): with `Map<String, int> m`,
`m.get(name)` with a `String name` passes its view, and `m.get("ada")` and `m.get(view)` pass a `Str`, with no `String`
made. A key type of your own states its form with one impl:

```cove
// names.cove
import std::hash;
import std::ops;
import std::map { Map };
import std::string { Str };

struct Name {
    Str text;
    int length;
}

impl hash::Hash for Name {
    uint64_t hash(uint64_t seed) const {
        return self.text.hash(seed);
    }
}

impl ops::Eq for Name {
    bool equals(const Self *other) const {
        return self.text == other.text;
    }
}

impl ops::Ord for Name {
    int compare(const Self *other) const {
        return self.text.compare(other.text);
    }
}

impl ops::Key<Str> for Name {
    Str key() const {
        return self.text;
    }

    int compare_key(const Str *form) const {
        return self.text.compare(*form);
    }
}

int main() {
    Map<Name, int> ages = {};
    Name ada = { "Ada", 3 };
    (void)ages.put(ada, 36);
    const int *age = ages.get("Ada");
    int found = age != nullptr && *age == 36;
    ages.free();

    return found ? 0 : 1;
}
```

- A key and its form hash alike, compare equal alike and order alike: `Name` hashes, compares and orders by `text`, as a
  `Str` does. A debug build's insert into a `Map` or `Set` asserts that the key's hash is its form's; nothing checks the
  order.
- The form needs what the container needs of a key: `hash::Hash` and `ops::Eq` for a `Map` or `Set`, `ops::Ord` for an
  ordered one. A form without them makes the container's impl not apply, and the lookup reports the unmet bound.
- `key()` should read what the key holds and copy no bytes; a hash lookup calls it per tag match. `compare_key` orders
  the key against a form, as the form's `compare` would; an ordered lookup calls it per compare, so `String`'s reads
  8-byte words where `Str`'s `compare` calls `memcmp`.
- A generic body bounded by `K: ops::Key<L>` may call `k.key()` and `k.compare_key(f)`. In a copy where the key is its
  own form, `key()` is the value and `compare_key` is `L`'s `compare`, so `compare_key` needs `L: ops::Ord` (spec 8.8).
