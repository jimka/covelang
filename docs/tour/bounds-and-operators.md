# Bounds and operators

A bound, `<T: Tr>`, lets a generic body use what the trait `Tr` declares. The standard module `std::ops` declares the operator traits `Eq`, `Ord`, `Add`, `Sub`, `Mul` and `Div`, so with `T: ops::Ord` the body of `max` compares with `<` and needs no `less` function:

```cove
import std::ops;

T max<T: ops::Ord>(T a, T b) {
    return a < b ? b : a;
}

T sum<T: ops::Add>(const T *items, size_t n, T start) {
    T total = start;

    for (size_t i = 0; i < n; i++) {
        total = total + items[i];
    }

    return total;
}
```

Built-in types satisfy the operator traits as C defines their operators, so `max<int>` keeps C's `<`. A struct satisfies one through an impl, and then its operators call the impl, in generic code and in ordinary code alike:

```cove
import std::ops;

struct Point {
    int x;
    int y;
}

/** By `x`, then `y`. */
impl ops::Ord for Point {
    int compare(const Self *other) const {
        if (self.x != other.x) {
            return ops::compare(self.x, other.x);
        }

        return ops::compare(self.y, other.y);
    }
}
```

`ops::compare(a, b)` orders two values of any type with `Ord`, here two `int`s.

```cove
geo::Point m = box::max<geo::Point>(p, q);    // compare(&a, &b) < 0 in the copy
bool before = p < q;                          // (geo__Point__std__ops__Ord__compare(&p, &q) < 0)
```

An operator may also be between two types. The impl names the right operand's type after the trait:

```cove
struct Money {
    long cents;
}

impl ops::Mul<long> for Money {
    [[commutative]] Self mul(const long *count) const {
        return (Self){ self.cents * *count };
    }
}
```

```cove
Money price = { 250 };
Money three = price * 3;    // the 3 becomes a long
Money same = 3 * price;     // allowed by [[commutative]]
Money half = price * 0.5;   // error: a double may lose its value as a long
```

Without `[[commutative]]`, only `price * 3` works. Such an impl serves the operator only: it satisfies no bound, and there is no `price.mul(3)`. If the result has another type, the impl names it second, as in `impl ops::Sub<Instant, Duration> for Instant`.

Any trait can be a bound, and `+` joins several. A body calls a bound's methods on a `T` as on a struct, and in each copy the call goes straight to that type's impl:

```cove
void show_twice<T: show::Show>(T x) {
    x.show();
    x.show();
}
```

Of the operator traits' functions, only `Ord`'s `compare` can be called this way, since it gives what no operator does: negative, zero or positive in one comparison, which a search of sorted items uses to stop at an equal key. For a built-in type the copy compares with `<` and `>`:

```cove
size_t find<T: ops::Ord>(const T *items, size_t n, T key) {
    for (size_t i = 0; i < n; i++) {
        int order = key.compare(&items[i]);    // -1, 0 or 1 for an int

        if (order <= 0) {
            return order == 0 ? i : n;
        }
    }

    return n;
}
```

`std::ops` also declares `Float`, which only `float` and `double` satisfy. With `T: ops::Float`, a body uses `T` as a real floating type: arithmetic and comparisons with C's rules, number literals as `T`, and `T<4>` and `T<4,4>` as its vectors and matrices. One body then serves both types, and the copy for `float` writes `0.5f` where the body wrote `0.5`:

```cove
T lerp<T: ops::Float>(T a, T b, T t) {
    return a + (b - a) * t;
}

T<3> midpoint<T: ops::Float>(T<3> p, T<3> q) {
    return (p + q) * 0.5;
}
```

A literal must be one `float` holds, so `16777217` and `1e300` are errors, and any other value of another type converts by a cast, `(T)n`. The rules are in [spec 8.4](../spec/8-generics.md#84-checking-generic-bodies).

An impl can do the same for the vector and matrix types themselves: `impl<T: ops::Float> T<3>` gives its functions to `float<3>` and `double<3>`, so `v.dot(w)` works on either. An impl on one of them hides just the functions it defines, and the family's other functions, in their copies for that type too, call it:

```cove
impl<T: ops::Float> T<3> {
    T dot(const Self *o) const {
        Self p = *self * *o;

        return p[0] + p[1] + p[2];
    }

    T length_squared() const { return self.dot(self); }
}

impl double<3> {
    double dot(const Self *o) const { … }    // used by double<3>'s length_squared too
}
```

The rules are in [spec 8.6](../spec/8-generics.md#86-generic-impls).

A generic struct may have bounds too, which whatever names it with a type parameter repeats, and a trait impl may cover every instance whose arguments satisfy its bounds. An instance's own impl of the trait wins over it:

```cove
struct Sorted<T: ops::Ord> {
    T items[8];
    size_t count;
}

impl<T: ops::Ord> Sorted<T> {
    T first() {
        return self.items[0];
    }
}

impl<T: ops::Eq> ops::Eq for Stack<T> {
    bool equals(const Self *other) const {
        if (self.count != other.count) {
            return false;
        }

        for (size_t i = 0; i < self.count; i++) {
            if (self.items[i] != other.items[i]) {
                return false;
            }
        }

        return true;
    }
}

impl show::Show for Stack<int> {
    void show() {
        io::printf("<%zu ints>", self.count);
    }
}
```

Now `a == b` works on two `Stack<int>`, since `int` is `Eq`, and `Sorted<Vec2>` is an error when `Vec2` has no `Ord` impl.

A trait may take type parameters, for what differs between its impls, such as the type a measurement comes in. Each impl gives the arguments, a type implements the trait once, but for an operator between two types, and a bound states them, `X: Measure<float>`. A call reads a type parameter that only a bound names, as `T` of `total` here, from the impl of the type the call's arguments decided:

```cove
trait Measure<T> {
    T size() const;
}

impl Measure<float> for Cup {
    float size() const {
        return self.litres;
    }
}

T total<X: Measure<T>, T>(const X *x) {
    return x.size();
}

float litres = total(&c);    // X = Cup, then T = float from its impl
float same = Measure<float>::size(&c);    // the arguments, stated, must be Cup's impl's
```

An impl reads such a parameter the same way. After the struct's parameters, its head may list one that a bound names, and each instance takes it from its type's impl: with `impl<K: Measure<T>, T> Crate<K>`, a `Crate<Cup>` has `T = float`, so its `T total() const` returns a `float`.

The rules are in [spec 8.7](../spec/8-generics.md#87-bounds), [spec 3.3](../spec/3-impl-blocks-and-traits.md#33-traits) and [spec 8.8](../spec/8-generics.md#88-operator-traits), and the operator traits in [std::ops](../std/ops.md).

Next: [Putting it together](putting-it-together.md)
