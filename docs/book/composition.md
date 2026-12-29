# Composition

A letter has an address, and so has a parcel. You want to describe an address once, and use it in both. This program does that:

```cove
// post.cove
import std::io;
import std::string { Str };

struct Address {
    Str name;
    Str town;
}

impl Address {
    void print() const {
        io::printf("%.*s, ", (int)self.name.len, self.name.data);
        io::write_line(self.town);
    }
}

struct Letter {
    compose Address to;
    bool express;
}

struct Parcel {
    compose Address to;
    int grams;
}

int main() {
    Letter letter = { .name = "Ada", .town = "Lund", .express = true };
    Parcel parcel = { .name = "Grace", .town = "Visby", .grams = 1400 };

    letter.print();
    parcel.print();

    parcel.town = "Kiruna";
    parcel.print();
    io::printf("Still %d grams\n", parcel.grams);

    return 0;
}
```

```console
$ cove run post.cove
Ada, Lund
Grace, Visby
Grace, Kiruna
Still 1400 grams
```

## A struct inside a struct

A field can be a struct. With `Address to;` in `Letter`, you would write `letter.to.town`.

`compose` in front makes that shorter. The fields and methods of the address can then be used as if they were the letter's own: `letter.town` and `letter.print()`. The braces can fill `.town` in the same way. `letter.to.town` still works.

Building a type from smaller ones in this way is called **composition**.

## Whose method is it?

In `letter.print()`, `self` is the address inside the letter. `print` knows nothing of letters, so it can't print `express`.

If a parcel should print more, give `Parcel` a `print` of its own:

```cove
impl Parcel {
    void print() const {
        io::printf("%d g to ", self.grams);
        self.to.print();
    }
}
```

Now `parcel.print()` is this one, and `parcel.to.print()` is still that of the address. The same holds for a field with a name that the address uses too.

## Having is not being

A parcel has an address, but it isn't one. Say that you add a function `void greet(const Address *address)`. If you call it with `greet(&parcel)`, Cove reports an error, and says what to write instead:

```text
post.cove:35:11: error: cannot convert 'struct Parcel *' to 'const struct Address *': a pointer converts only to 'void *' or a pointer to a compatible type without a cast (C23 6.5.17.2)
   35 |     greet(&parcel);
      |           ^
post.cove:35:11: note: a struct does not convert to one that it composes; write its part, '&parcel.to' (spec 5.6)
   35 |     greet(&parcel);
      |           ^
```

Traits stay with the address too. If `Address` has `ops::Eq`, a `Parcel` doesn't get `==` from it, and doesn't satisfy a bound `ops::Eq` either.

## What happens underneath

The address lies inside the letter, beside its other fields. `letter.town` and `letter.to.town` are the same place in memory, so the short way costs nothing.

## Exercises

1. Give `Letter` a `print` of its own, which adds a line "express" if the letter is.
2. Write `move_to`, a method of `Address` that takes a new town. Call it on a parcel.

[Struct composition](../spec/5-composition.md) has the exact rules.

Next: [Generic structs](generic-structs.md)
