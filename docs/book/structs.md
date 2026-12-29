# Structs

Some values belong together, like the length of a walk and the time it took. A **struct** puts them under one name, as a type of your own. This program works out how fast a walk went, with and without a break:

```cove
// walk.cove
import std::io;

struct Walk {
    double km;
    int minutes;
}

double speed(Walk walk) {
    return walk.km / walk.minutes * 60;
}

Walk with_break(Walk walk, int minutes) {
    walk.minutes += minutes;

    return walk;
}

int main() {
    Walk lake = { .km = 6.0, .minutes = 90 };
    Walk slow = with_break(lake, 30);

    io::printf("%d min: %.1f km/h\n", lake.minutes, speed(lake));
    io::printf("%d min: %.1f km/h\n", slow.minutes, speed(slow));

    return 0;
}
```

```console
$ cove run walk.cove
90 min: 4.0 km/h
120 min: 3.0 km/h
```

## Describing a walk

`struct Walk { … }` makes a type called `Walk`. It describes what every walk has: a length in kilometres and a time in minutes. Each part is a **field**, with a type, a name and a semicolon.

The description holds no numbers yet. Those come when you make a variable of the type:

```cove
Walk lake = { .km = 6.0, .minutes = 90 };
```

The braces fill the fields by name, with a `.` before each. A field that you leave out becomes zero, or `false` for a `bool`. `Walk empty = {};` leaves out all of them. Without the braces, the fields hold whatever was in that memory before.

## Using the fields

`lake.minutes` reads one field of `lake`, and `lake.minutes = 95;` changes it.

In `speed`, `walk.km / walk.minutes` keeps its fraction because `km` is a `double`. That gives kilometres per minute, and `* 60` turns it into kilometres per hour.

If you misspell a field, the program isn't built. For `lake.minute`, Cove says `'struct Walk' has no member named 'minute'`, and asks `did you mean 'minutes'?`. A **member** is another word for a field.

## A struct is a value

You can pass a struct to a function, return it, and copy it with `=`, as you do with a number.

As [Functions](functions.md) said, a function gets its own copies. So `with_break` adds 30 minutes to its own `walk`, and `lake` keeps its 90. `return walk;` hands the changed copy back, and `main` keeps it as `slow`. Now you have both walks, and can compare them.

`==` doesn't work on two structs, and Cove reports an error if you try. Compare the fields that matter to you. [Comparing your own types](comparing-your-own-types.md) shows how to tell Cove what `==` means for a type of your own.

## What happens underneath

The fields of a struct lie side by side in memory. Copying the struct copies every field.

## Exercises

1. Add a field `climb`, for the metres uphill. Give each walk one, and print it.
2. Write `longer`, which takes two walks and returns the one with more kilometres.

[Supported C](../spec/7-1-supported-c.md) lists what a struct can hold.

Next: [Methods](methods.md)
