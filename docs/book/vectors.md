# Vectors

A colour on a screen is three numbers: how much red, green and blue. To go from the sky of the day to that of the evening, you do the same calculation with each of them. This program writes it only once:

```cove
// sunset.cove
import std::io;

typedef float<3> Color;    // red, green and blue, each from 0 to 255

void print_color(Color color) {
    io::printf("red %3.0f, green %3.0f, blue %3.0f\n", color.x, color.y,
               color.z);
}

int main() {
    Color day = { 80, 160, 240 };
    Color evening = { 240, 80, 40 };

    for (int step = 0; step <= 4; step++) {
        float share = (float)step / 4;
        Color sky = day + (evening - day) * share;
        print_color(sky);
    }

    return 0;
}
```

```console
$ cove run sunset.cove
red  80, green 160, blue 240
red 120, green 140, blue 190
red 160, green 120, blue 140
red 200, green 100, blue  90
red 240, green  80, blue  40
```

`float<3>` is a **vector**, one value that holds three numbers. Each of them is a **lane**. The 3 belongs to the type. It can also be 2, 4, 8 or 16.

A `float` is a smaller `double`. It takes four bytes instead of eight, and keeps about 7 digits. Colours and positions need no more. `%f` prints both types.

`typedef` gives a type a second name. `Color` says what the three numbers mean.

## Calculating

`+`, `-`, `*` and `/` work lane by lane. With a single number, as in `* share`, every lane is multiplied by it.

So you can read the line aloud: start with the day, and go a share of the way to the evening. For red, when `share` is 0.25, that is `80 + (240 - 80) * 0.25`, which is 120.

The single number must be a `float` too. With `double share = (double)step / 4;`, Cove stops you, and shows the cast that helps:

```text
sunset.cove:17:43: error: '*' does not convert the 'double' to the lane type of 'float<3>' by itself, as its value may change; a cast converts it, as in '(float)share' (spec 7.11)
   17 |         Color sky = day + (evening - day) * share;
      |                                           ^
```

You can also write out a number that a `float` holds exactly, such as `2` or `0.5`. It can't hold 0.1 exactly, so write `0.1f`. The `f` makes it a `float`.

## The lanes

`.x`, `.y` and `.z` are the three lanes, and a fourth is `.w`. The letters come from positions, but they are the same for a colour.

Several letters make a new vector. `color.zyx` is the colour with red and blue swapped.

## Comparing

`a == b` is true if all lanes are equal. `a < b` is not a `bool` but a vector, with an answer for each lane. So compare the lanes that you mean, as in `a.x < b.x`.

## What a vector is not

Its size is fixed, and two vectors of different sizes can't be added. For any number of values, use a `List`.

`import std::math;` adds methods to the vectors of up to four lanes. `(evening - day).length()` is how far apart the two colours are, about 268.

## What happens underneath

A processor can calculate with four or more numbers in one step. A vector tells it which numbers belong together. In the next chapter, that makes a program faster.

## Exercises

1. Swap red and blue in every step, with `.zyx`.
2. Make a sky that is half as bright.

[Vector types](../spec/7-11-vector-types.md) has the exact rules, and [std::math](../std/math.md) lists the methods.

Next: [Many numbers at once](many-numbers-at-once.md)
