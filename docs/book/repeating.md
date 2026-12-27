# Repeating

A **loop** runs the same code again and again until it is time to stop. This one counts how many times you can halve 100 before you reach 1:

```cove
// halving.cove
import std::io;

int main() {
    int n = 100;
    int steps = 0;

    while (n > 1) {
        n = n / 2;
        steps++;
    }

    io::printf("%d steps\n", steps);

    return 0;
}
```

```console
$ cove run halving.cove
6 steps
```

`while` looks at its condition first. While the condition is true, it runs the code in the braces and then looks again. When the condition is false, the program goes on after the closing brace.

Here `n` goes 100, 50, 25, 12, 6, 3, 1, since dividing whole numbers drops the rest. `steps++` adds one to `steps`. To add another number, write `steps += 5`, which is short for `steps = steps + 5`.

A loop whose condition never becomes false never stops. If that happens to you, press Ctrl-C in the terminal to end the program.

## Counting with for

Many loops count something. `for` is a `while` that keeps its counter in one place. This program plays FizzBuzz, a counting game where you say "Fizz" for numbers that 3 divides, "Buzz" for 5, and "FizzBuzz" for both:

```cove
// fizzbuzz.cove
import std::io;

int main() {
    for (int i = 1; i <= 15; i++) {
        if (i % 15 == 0) {
            io::write_line("FizzBuzz");
        } else if (i % 3 == 0) {
            io::write_line("Fizz");
        } else if (i % 5 == 0) {
            io::write_line("Buzz");
        } else {
            io::printf("%d\n", i);
        }
    }

    return 0;
}
```

```console
$ cove run fizzbuzz.cove
1
2
Fizz
4
Buzz
Fizz
7
8
Fizz
Buzz
11
Fizz
13
14
FizzBuzz
```

The parentheses after `for` hold three parts:

1. `int i = 1` makes the counter, once, before the loop starts.
2. `i <= 15` is the condition, which is looked at before each round.
3. `i++` runs after each round.

The counter lives only inside the loop. After the closing brace, there is no `i`. Use `for` when you count, and `while` when you wait for something to happen.

`i % 3 == 0` asks whether 3 divides `i` with nothing left over. The test for 15 has to come first, because the first branch that holds is the only one that runs.

## Leaving early

`break` ends the loop at once. `continue` skips the rest of this round and goes on with the next:

```cove
if (i == 13) { break; }       // stop before 13
if (i == 13) { continue; }    // leave out 13 and go on with 14
```

## Exercises

1. Print a multiplication table from 1 to 9, with a loop inside a loop. A text without `\n` stays on the same line, and `%4d` fills up to four characters.

[Supported C](../spec/7-1-supported-c.md) lists the kinds of loop.

Next: [Arrays and slices](arrays-and-slices.md)
