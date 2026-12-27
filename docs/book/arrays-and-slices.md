# Arrays and slices

An **array** holds many values of one type, side by side. A **slice** is a view of such values that knows how many there are. This program looks at how far someone walked on five days:

```cove
// steps.cove
import std::io;
import std::slice { Slice };
import std::types { size_t };

int largest(Slice<const int> values) {
    int best = values[0];

    for (size_t i = 1; i < values.len; i++) {
        if (values[i] > best) {
            best = values[i];
        }
    }

    return best;
}

int main() {
    int steps[] = { 4200, 8100, 3900, 10250, 7600 };
    steps[2] = 5000;

    io::printf("First day: %d\n", steps[0]);
    io::printf("Best day: %d\n", largest(steps));
    io::printf("Best of the first two: %d\n", largest(steps[0:2]));

    return 0;
}
```

```console
$ cove run steps.cove
First day: 4200
Best day: 10250
Best of the first two: 8100
```

## An array

`int steps[] = { … };` makes an array of `int`s with the values in the braces. Its length is five, and stays five.

You reach a value by its position in square brackets. Positions count from 0, so `steps[0]` is the first value and `steps[4]` the last. `steps[2] = 5000;` changes the third.

## A slice

The program lists `Slice` and `size_t` in braces after their imports, so it can write `Slice` instead of `slice::Slice`.

`largest` has to work for any number of values, so it takes a slice. `Slice<const int>` is a slice of `int`s: the type of the values goes between `<` and `>`. The `const` promises that the function only reads them. Without it, the function could change them.

`values.len` is the number of values. The `.` reaches a part of `values`. A length is a `size_t`, so the counter `i` is one too. The loop starts at 1, because `best` already holds the value at 0.

`largest(steps)` passes an array where a slice is wanted, and Cove makes the slice for you. An array has no `.len` of its own.

`steps[0:2]` is a slice of a part of the array, from position 0 up to but not including 2.

## Reading past the end

The last position is one less than the length, and that is easy to get wrong. Change `i < values.len` to `i <= values.len`, and the loop goes one step too far:

```text
steps.cove:10: index 5 is past the end of a slice of length 5
```

The program stops there and names the line. Your terminal may add a line of its own, such as `Aborted`. A slice checks every position, in the debug build and in the release build.

## What happens underneath

A slice does not copy the values. It holds two things: the place where the first value is, and how many there are. That is why passing a slice takes no longer for a million values than for five. It also means that a function which changes values through a `Slice<int>` changes the caller's array.

An array on its own is not checked in the same way. Cove warns about `steps[7]`, where it can see the mistake. If the position is a variable, nothing checks it, and the program reads or changes whatever memory is there. So pass a slice to a function, and use positions on the slice.

Take care when you calculate with a length. If you compare or calculate with an `int` and a `size_t` together, a negative `int` first becomes a huge positive number, as a `size_t` can't be negative, and Cove doesn't warn. Cast both to the type you want.

## Exercises

1. Write `average`, which takes a slice of `int`s and returns a `double`. Cast the sum and the length to `double` before you divide. What should it do with an empty slice, such as `steps[0:0]`?

[Arrays as slices](../spec/7-14-arrays-as-slices.md) has the exact rules, and [std::slice](../std/slice.md) says what else a slice can do.

Next: [Text](text.md)
