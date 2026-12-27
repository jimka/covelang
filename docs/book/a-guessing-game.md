# A guessing game

This chapter puts the first nine together in one program. The computer picks a number, and you guess it. After each guess, you hear whether it was too low or too high. A game can go like this, where every second line is typed by the player:

```text
I picked a number from 1 to 100. Guess it.
50
Too high.
25
Too low.
37
Too low.
43
Too low.
46
Too high.
44
Correct! You needed 6 guesses.
```

Make a project for it:

```console
$ cove init guess
created project 'guess'
$ cd guess
```

Then replace `source/main.cove` with this:

```cove
// main.cove
import std::error { Error };
import std::fmt;
import std::io;
import std::random;
import std::string { Str };
import std::text::ascii;
import std::types { int64_t };

constexpr int HIGHEST = 100;

// Prints how the guess compares with the secret. Returns true when they are equal.
bool check_guess(int64_t guess, int64_t secret) {
    if (guess < secret) {
        io::write_line("Too low.");

        return false;
    }

    if (guess > secret) {
        io::write_line("Too high.");

        return false;
    }

    return true;
}

int main() {
    random::Rng rng, Error rng_error = random::Rng::from_entropy();

    if (rng_error.failed()) {
        stderr.write_line("No random numbers available.");

        return 1;
    }

    int64_t secret = (int64_t)rng.below(HIGHEST) + 1;
    int tries = 0;
    char buffer[64];

    io::printf("I picked a number from 1 to %d. Guess it.\n", HIGHEST);

    while (true) {
        Str line, Error read_error = stdin.read_line(buffer, sizeof buffer);

        if (read_error.failed() || line.len == 0) {
            io::write_line("Goodbye.");

            return 1;
        }

        int64_t guess, Error guess_error = fmt::parse_int(ascii::trim(line));

        if (guess_error.failed()) {
            io::write_line("Please type a whole number.");
            continue;
        }

        tries++;

        if (check_guess(guess, secret)) {
            io::printf("Correct! You needed %d guesses.\n", tries);

            return 0;
        }
    }
}
```

Try it with one bad answer before you play:

```console
$ echo hello | cove run
I picked a number from 1 to 100. Guess it.
Please type a whole number.
Goodbye.
```

After `hello`, the input has ended, so the program says goodbye. Now start it with `cove run` and play.

## Picking the number

A **random number** comes up by chance, like the roll of a die. `random::Rng` is a type for a source of them. `random::Rng::from_entropy()` makes a source that starts differently each time, so you can't learn the answers by heart. **Entropy** is a word for randomness, here collected by the system. The function belongs to the type, so its name comes after the type's, with `::` between.

Making the source can fail, so there is an `Error` to look at, as when you read a line.

`rng.below(HIGHEST)` gives a number from 0 to 99. Adding 1 makes that 1 to 100. Its type is one for whole numbers that are never negative, and the cast turns it into the `int64_t` that the guesses have. A cast before a call converts the result of the whole call.

`HIGHEST` is a constant outside every function, so all of them can use it. To make the game harder, you change one line.

## One turn

`while (true)` has a condition that never becomes false, so only a `return` ends this loop. That is also why `main` needs no `return` after it. Each round reads a line, turns it into a number and compares it with the secret.

`check_guess` does the comparing. It prints the hint and says whether the guess was right. `main` doesn't have to know how the hints are worded, and `check_guess` doesn't have to know about loops or input.

`tries` and `buffer` are made before the loop, because they have to last from round to round. `line` and `guess` are made anew in each round.

## When the answer is no number

There are two ways for a turn to go wrong, and the program treats them differently:

- **There is nothing more to read.** `read_line` failed, or the line is empty. An empty line here doesn't mean that the player pressed only Enter, since that gives a line with a newline in it. It means that the input has ended. You can end it yourself by pressing Ctrl-D. The program can't go on, so it says goodbye and returns 1.
- **The line isn't a whole number.** The player can try again, so `continue` starts the next round. It comes before `tries++`, so a slip of the finger doesn't count as a guess.

## Winning

When `check_guess` returns true, the program prints the number of tries. `return 0;` then ends the loop, `main` and the program, all at once.

## What happens underneath

The program needs little memory: the 64 bytes of `buffer`, a few numbers, and the source of random numbers. However long you play, it uses no more, because every line goes into the same buffer. The number is read out of `line` before the next line replaces it.

## Exercises

1. Let the player give up after ten guesses, and tell them the number. To print an `int64_t`, use `%lld` and cast the value to `long long`.
2. Say "Close!" when the guess is within three of the secret. It can be off in either direction.

[std::random](../std/random.md) says more about random numbers, and when not to use them.

That is the end of Part 1. Part 2 is about data that belongs together, and data that grows.

Next: [Structs](structs.md)
