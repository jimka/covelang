# Generic functions

Turning a row of values around is the same work for numbers and for texts. A **generic function** does it for both, so you write it once:

```cove
// reverse.cove
import std::io;
import std::slice { Slice };
import std::string { Str };
import std::types { size_t };

// Turns the values of a slice around, the last one first.
void reverse<T>(Slice<T> values) {
    for (size_t i = 0; i < values.len / 2; i++) {
        T kept = values[i];
        values[i] = values[values.len - 1 - i];
        values[values.len - 1 - i] = kept;
    }
}

int main() {
    int steps[] = { 4200, 8100, 3900 };
    Str days[] = { "Monday", "Tuesday", "Wednesday", "Thursday" };

    reverse(steps);
    reverse(days);

    io::printf("%d %d %d\n", steps[0], steps[1], steps[2]);
    io::write_line(days[0]);

    return 0;
}
```

```console
$ cove run reverse.cove
3900 8100 4200
Thursday
```

## A name for a type

The `<T>` after the name `reverse` makes `T` a **type parameter**. It stands for a type, and each call fills it in. By custom, its name is one capital letter.

In the function, you use `T` like any other type. `Slice<T>` is a slice of such values, and `T kept` is a variable that holds one of them.

The slice has no `const`, because `reverse` changes the values. Each round makes two of them trade places, so the loop needs only half as many rounds as there are values. With three values, the middle one stays where it is.

## Filling it in

In `reverse(steps)`, Cove sees an array of `int`s, so `T` is `int`. In `reverse(days)`, it is `Str`.

You can also write the type yourself: `reverse<int>(steps)`. You did that with `test::equal<size_t>` in [Tests and benchmarks](tests-and-benchmarks.md). `sort::sort` is generic too, and found its type by itself.

## What you can do with a T

`T` can be any type, so the function may only do what works for all of them. You can copy a `T`, pass it on and take its address.

You can't write `kept == values[0]`, as not every type has `==`. Cove reports an error in the function itself, even if you only ever call it with numbers:

```text
'==' on type parameter 'T' needs the bound 'Eq' from std::ops, as in '<T: ops::Eq>'
```

The next chapter shows what a bound is, and how to ask for more.

## What happens underneath

Cove makes one copy of the function for each type that you call it with. Here there is one for `int` and one for `Str`. So a call is as fast as if you had written the function for that type, and the program grows a little with each new type.

The copy goes into the file with the call, and a `static` function of another file can't be seen from there. So a generic function that other files use can't call a `static` function of its own file.

## Exercises

1. Make `swap` from the exercises of [Pointers](pointers.md) generic, so that two texts can trade places too.
2. Write `T last_or<T>(…)`, which takes a slice and one more value. It returns the last value of the slice, or the other one if the slice is empty.

[Generics](../spec/8-generics.md) has the exact rules.

Next: [Traits of your own](traits-of-your-own.md)
