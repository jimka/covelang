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

**Why.** A trait is a contract the compiler checks. The impl defines exactly the functions the trait declares, with the declared types, and `Self` names the implementing type. The orphan rule keeps traits predictable: an impl of a trait for a type must be in the module of the trait or of the type. So two libraries cannot give the same type conflicting implementations. A C struct, a built-in type or a pointer type belongs to no module, so any module may implement a trait for one. The program may hold only one impl of each trait for such a type. Two libraries that implement one trait for `int` cannot be linked together, which the compiler reports. Inherent impls have no such rule, so any module can add methods to a type, as an extension method.

**Cost.** None: a trait call resolves at compile time to one direct call. A trait is not a type, so there is no table of function pointers and no indirect call.

**Not chosen.**

- Trait objects (`dyn Trait`): a call through one is dynamic dispatch, which v0 leaves out ([spec 1](../spec.md#1-overview)).
