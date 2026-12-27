# Variables and numbers

A variable is a named place for a value. In Cove, each variable also has a type, which says what kind of value it holds. This program turns a travel time in minutes into hours and minutes:

```cove
// trip.cove
import std::io;

constexpr int MINUTES_PER_HOUR = 60;

int main() {
    int minutes = 200;
    int hours = minutes / MINUTES_PER_HOUR;
    int left_over = minutes % MINUTES_PER_HOUR;
    double exact_hours = (double)minutes / MINUTES_PER_HOUR;

    io::printf("%d minutes is %d h %d min\n", minutes, hours, left_over);
    io::printf("That is %.2f hours\n", exact_hours);

    minutes = minutes + 45;
    io::printf("With a break: %d minutes\n", minutes);

    return 0;
}
```

```console
$ cove run trip.cove
200 minutes is 3 h 20 min
That is 3.33 hours
With a break: 245 minutes
```

The type comes first, then the name: `int minutes = 200;` makes a variable called `minutes` that holds a whole number. Later, `minutes = minutes + 45;` gives it a new value. The type never changes.

A value that never changes is a constant. `constexpr` makes one, and constants are written in capitals.

## Whole numbers and fractions

You need only a few number types to begin with:

| Type | Holds | Example |
| --- | --- | --- |
| `int` | a whole number, up to about two billion either way | `200` |
| `int64_t` | a whole number, up to about nine quintillion either way | `5000000000` |
| `size_t` | a count or a position, never negative | `12` |
| `double` | a number with a fraction, to about 15 digits | `3.25` |

`int64_t` and `size_t` come from the standard library, so a file that uses them starts with `import std::types { int64_t, size_t };`.

Dividing two whole numbers gives a whole number, and the rest is dropped: `200 / 60` is 3. The `%` operator gives that rest, 20.

To keep the fraction, make one side a `double` first. That is what `(double)minutes` does. A type in parentheses before a value is a **cast**: it converts the value to that type. It reaches only the value right after it, here `minutes`, and not the whole division.

## Printing numbers

`io::printf` prints a text with gaps in it. Each `%` marks a gap, and the values after the text fill the gaps in order. The letters say what kind of value to expect:

| Write | For |
| --- | --- |
| `%d` | an `int` |
| `%zu` | a `size_t` |
| `%f`, or `%.2f` for two decimals | a `double` |
| `%lld` | an `int64_t`, cast to `long long` |

`long long` is another 64-bit type, the one that `%lld` expects. For an `int64_t` called `big`, pass `(long long)big`.

`\n` ends the line, and `%%` prints a percent sign. If a letter and its value don't match, Cove warns you when it builds the program. The warning may call the function `std__io__printf`. Cove translates your program to another language, C, on the way to machine code, and that is its name there.

## What happens underneath

A **bit** is the smallest piece of memory, a 0 or a 1. An `int` is 32 bits, and an `int64_t` is 64. The processor works on them directly, which makes them fast. It also leaves three things for you to watch:

- **Give every variable a value when you make it.** `int minutes;` alone is allowed, but the variable then holds whatever was in that memory before.
- **Stay within the type's range.** Cove does not check that a sum fits, and one that doesn't can give a wrong number. If a number may pass two billion, use `int64_t`.
- **Take care when you convert to a smaller type.** `int whole = 7.9;` gives 7, with a warning. Putting a large `int64_t` into an `int` gives a wrong number, and no warning.

The build can warn about the first of these too. Write `cove run --cflag -Wall trip.cove`, with the file's name last, or put `-Wall` in your project as [A first project](a-first-project.md) shows.

## Exercises

1. Print how many days, hours and minutes there are in 10000 minutes.
2. Change `(double)minutes / MINUTES_PER_HOUR` to `minutes / MINUTES_PER_HOUR`. What does the program print now, and why?

[std::types](../std/types.md) lists the other number types, and [std::io](../std/io.md) says more about `printf`.

Next: [Functions](functions.md)
