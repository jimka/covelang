# Generic structs

A `List` can hold numbers, texts or anything else. Your own structs can do the same. This one remembers the smallest and the largest value that it has seen:

```cove
// extremes.cove
import std::io;
import std::ops;
import std::string { Str };
import std::types { size_t };

// The smallest and the largest of the values it has seen.
struct Extremes<T: ops::Ord> {
    T least;
    T most;
    size_t count;
}

impl<T: ops::Ord> Extremes<T> {
    void add(T value) {
        if (self.count == 0 || value < self.least) {
            self.least = value;
        }

        if (self.count == 0 || value > self.most) {
            self.most = value;
        }

        self.count++;
    }
}

int main() {
    double degrees[] = { 14.5, 11.0, 19.5, 16.0 };
    Str towns[] = { "Lund", "Kiruna", "Visby", "Falun" };
    Extremes<double> temperatures = {};
    Extremes<Str> names = {};

    for (size_t i = 0; i < 4; i++) {
        temperatures.add(degrees[i]);
        names.add(towns[i]);
    }

    io::printf("From %.1f to %.1f\n", temperatures.least, temperatures.most);
    io::write_line(names.least);
    io::write_line(names.most);

    return 0;
}
```

```console
$ cove run extremes.cove
From 11.0 to 19.5
Falun
Visby
```

## A struct with a gap

`struct Extremes<T: ops::Ord>` leaves the type of its fields open. `Extremes<double>` fills it in: there, `least` and `most` are `double`s. In `Extremes<Str>`, they are texts, and "least" means the one that sorting puts first.

`T: ops::Ord` is a bound, as in [Traits of your own](traits-of-your-own.md). `add` compares values with `<` and `>`, so they need an order.

## Its methods

`impl<T: ops::Ord> Extremes<T>` reads: for any type `T` with an order, these are the methods of `Extremes<T>`. The first pair of `<` and `>` introduces the name `T`, and the second uses it. The `impl` has to repeat the bound of the struct.

In `add`, `value` is a `T`. So `temperatures.add` takes a `double`, and `names.add` a text.

## Making one

For a generic function, Cove can find the type by looking at the values you pass. Here there are no values yet, so you write the type: `Extremes<double>`. If you leave it out, Cove tells you:

```text
'Extremes' is generic; write its type arguments, as in 'Extremes<int>'
```

`Extremes<double>` and `Extremes<Str>` are two different types. You can't assign one to the other.

## The first value

`Extremes<double> temperatures = {};` starts with zeroes. But nobody measured 0 degrees, and no measured value is below it. Without a test, the program would print `From 0.0 to 19.5`.

So `add` looks at `count` first. In `a || b`, `b` is looked at only when `a` is false. For the first value, `self.count == 0` is true, and the value is kept without comparing it.

An `Extremes<Str>` holds views, as always with `Str`. The texts must live at least as long.

## Exercises

1. Use `Extremes` with the `Version` of [Comparing your own types](comparing-your-own-types.md).
2. Write a generic struct `Last<T>`, which remembers the last two values that it was given. Does its `T` need a bound?

[Generic structs](../spec/8-generics.md#82-generic-structs) has the exact rules.

Next: [Maps](maps.md)
