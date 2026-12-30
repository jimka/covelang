# Traits

A trait names functions that a type promises to provide, and an `impl Trait for Type` supplies them. Rules: [spec 3.3](../spec/3-impl-blocks-and-traits.md#33-traits).

```cove
// speaker.cove
trait Speak {
    int volume();
}

struct Dog {
    int bark;
}

impl Speak for Dog {
    int volume() {
        return self.bark;
    }
}

int loud(Dog *d) {
    return d.volume();
}
```
```c
// generated C, abridged
int speaker__Dog__speaker__Speak__volume(struct speaker__Dog *self) {
    return self->bark;
}
int speaker__loud(struct speaker__Dog *d) {
    return speaker__Dog__speaker__Speak__volume(d);
}
```

A trait may take type parameters, for a type that differs between its impls, such as the type a measurement comes in. Each impl gives the arguments, and a bound states them. A call reads a type parameter that only a bound names from the impl of the type it decided:

```cove
// measure.cove
trait Measure<T> {
    T size() const;
}

struct Ruler {
    int marks;
}

struct Scale {
    double grams;
}

impl Measure<int> for Ruler {
    int size() const {
        return self.marks;
    }
}

impl Measure<double> for Scale {
    double size() const {
        return self.grams;
    }
}

T measured<X: Measure<T>, T>(const X *x) {
    return x.size();
}

double weigh(const Scale *s) {
    return measured(s);
}
```
```c
// generated C, abridged
double measure__Scale__measure__Measure__size(const struct measure__Scale *self) {
    return self->grams;
}
double measure__weigh(const struct measure__Scale *s) {
    return measure__measured__measure__Scale__double(s);
}
[[maybe_unused]] static double measure__measured__measure__Scale__double(const struct measure__Scale *x) {
    return measure__Scale__measure__Measure__size(x);
}
```

**Why.** A trait is a contract the compiler checks. The impl defines exactly the functions the trait declares, with the declared types, and `Self` names the implementing type. The orphan rule keeps traits predictable: an impl of a trait for a type must be in the module of the trait or of the type. So two libraries cannot give the same type conflicting implementations. A C struct, a built-in type or a pointer type belongs to no module, so any module may implement a trait for one. The program may hold only one impl of each trait for such a type. Two libraries that implement one trait for `int` cannot be linked together, which the compiler reports. Inherent impls have no such rule, so any module can add methods to a type, as an extension method.

A trait's type parameters let one trait stand for one concept, as `Matrix<T>` for the square matrices of `float` and of `double`, where one trait per element type would repeat every declaration and its documentation. A type still implements a trait once, whatever its arguments, but for an operator [between two types](generics.md#operators-between-two-types), so its arguments follow from the type: inference can read them, and calls and C names need not spell them. A call may still state them, `Measure<double>::size(&s)`, where a reader should see the element type; the arguments then check the impl's rather than pick one.

**Cost.** None: a trait call resolves at compile time to one direct call. A trait is not a type, so there is no table of function pointers and no indirect call. Type parameters change no call: the impl's functions have the names and types they would have in a trait without them.

**Not chosen.**

- Trait objects (`dyn Trait`): a call through one is dynamic dispatch, which v0 leaves out ([spec 1](../spec.md#1-overview)).
- Associated typedefs, as Rust's `type Elem;` in a trait, for a trait's element type (the user's choice, 2026-12-20): a bound would then name the element type through the trait, `X::Elem`, a new kind of name, where a type parameter is a type name a generic already has.
- Several impls of one trait per type, with different arguments, as Rust allows for `From<T>` (the user's choice, 2026-12-20): a call would then have to name the arguments to pick an impl, and inference could not read them from the type. The operator traits are the exception, since an operator's operands pick the impl ([Operators between two types](generics.md#operators-between-two-types)).
