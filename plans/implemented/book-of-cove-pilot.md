---
depends-on: [guides-split-into-pages]
---

# The Book of Cove, Pilot — Implementation Plan

## Overview

The Book of Cove takes a reader who can program, but may not know C, from a first program to the end of the standard library. This plan writes its pilot: an index, `docs/book.md`, and eleven chapters in `docs/book/`, ten of Part 1 and the `grep` chapter of Part 3. The user judges the pilot's tone before the rest is written.

The plan holds every program, one finished chapter as the model for the others, and the index's text. The implementer writes the other ten chapters around the given programs.

`make test` gets one new check, which follows each chapter as a reader would: it saves the files, runs the commands and compares what they print with the page. Nothing under `src/` or `lib/` changes.

**Budget.** `src/` and `lib/`: 0 lines. `tests/run.sh`: at most 50 added lines, comments included; the function below and its call take about 42. Text: at most 6,200 words over the index and the eleven chapters, as `tools/docs/prose_check.py` counts them, which leaves out code blocks. Each chapter has its own target below.

---

## Architecture Decisions

### An index at `docs/book.md`, a page per chapter in `docs/book/`

The layout follows the tour, [docs/tour.md](docs/tour.md) and `docs/tour/`: the index stays beside the other guides, file names carry no numbers, and each page but the last ends with a `Next: [...]` line. The index numbers the chapters. The site shows the book before the tour, with a heading per part.

### The page is the project

A chapter shows each file of its program once, whole, labelled `// <path>.cove`. There is no second copy of a program under `tests/` or `docs/`, so there are no excerpts to compare.[^one-copy] The text after a file explains it, quoting a line or two in backticks where needed.

`check_doc` in [tests/run.sh:704](tests/run.sh#L704) already compiles these files: it writes a document's labelled files into one directory in order, builds a file with `main` with `-Werror`, and checks a `_test.cove` file in a project. A multi-file project shown on one page therefore needs no change there. The label stays `// main.cove` in a project too, as `docs/tour/` and `docs/std/test.md` write it; the text says that the file is `source/main.cove`.

### Each chapter's commands are run and compared

`check_doc` runs nothing, so a new function beside it, `check_transcript`, does. It reads a page of `docs/book/` from top to bottom:

| On the page | What the check does |
| --- | --- |
| A labelled `cove` block | saves it: into `source/` when the current directory is a project, else into the current directory |
| A line starting `$ ` in a `console` block | runs it in the shell; `cd` stays in effect for the lines after it |
| Every line of the `console` blocks | must equal the commands and what they printed, errors included |
| A test's time, `(2 ms)` | may differ |
| A `text` block | nothing: it is for output that cannot be repeated |

So the rule for authors is: **in the book, `console` is run, and `text` is not.** `text` is for the played guessing game, whose numbers are random, and for messages about a deliberately broken program. Only these four blocks of the pilot are `text`: [the list](#the-unchecked-text-blocks).

### The book is the beginner's tutorial, the tour the quick route

The tour assumes C and stays as it is, apart from one sentence that points newcomers to the book. This changes the decision of 2026-11-21 that the tour doubles as the tutorial. The README's table, `CLAUDE.md` and `.agents/ssot/docs-writing.md` follow.

### `Error` and `Str` are imported by name

The programs write `import std::error { Error };` and `import std::string { Str };`, then `Error` and `Str` everywhere. `io::Error`, `fmt::Error`, `fs::Error` and `random::Error` are all that one type, but a newcomer would read them as four.

### Comments in the programs are plain `//` lines

The code follows [docs/conventions.md](docs/conventions.md) in names, layout and constants. Its functions have a short `//` comment or none, not the sectioned doc comments, which would be longer than the functions they describe.

---

## The chapters

Targets are words of text by `prose_check.py`; stay within 15% of each. "New" lists what the chapter must explain, in the order to explain it. Nothing else may be used without an explanation.

| # | Page `docs/book/…` | Title | The one idea | Program | `std` | Words |
| --- | --- | --- | --- | --- | --- | --- |
| – | `../book.md` | The Book of Cove | what the book is | – | – | 350 |
| 1 | `hello-cove.md` | Hello, Cove | a program is a `main` function in a file | `hello.cove` | `io` | 300 |
| 2 | `a-first-project.md` | A first project | a project is a directory that `cove` knows how to build | project `hello` | `io` | 400 |
| 3 | `variables-and-numbers.md` | Variables and numbers | every value has a type | `trip.cove` | `io`, `types` | 420 |
| 4 | `functions.md` | Functions | name a piece of work and reuse it | `temperature.cove` | `io` | 350 |
| 5 | `making-choices.md` | Making choices | run code only when something holds | `ticket.cove` | `io` | 350 |
| 6 | `repeating.md` | Repeating | run code again until something holds | `fizzbuzz.cove`, `halving.cove` | `io` | 350 |
| 7 | `arrays-and-slices.md` | Arrays and slices | many values side by side, and a view of them that knows its length | `steps.cove` | `slice`, `types` | 450 |
| 8 | `text.md` | Text | a text is a view of bytes | `vowels.cove` | `string` | 450 |
| 9 | `reading-input.md` | Reading input | a call that can fail says so, and you look | `birthday.cove` | `io`, `error`, `fmt`, `text::ascii` | 550 |
| 10 | `a-guessing-game.md` | A guessing game | putting Part 1 together | project `guess` | `random` and the above | 600 |
| – | `a-small-grep.md` | A small grep | putting Part 3 together | project `minigrep` | `cli`, `fs`, `error`, `test`, `string` | 1,200 |

### The shape of a chapter

1. One or two sentences: what the chapter is about, in everyday words.
2. The program, whole, and what it prints.
3. An explanation of what is new, in the order the program shows it. A `##` heading per topic where there is more than one.
4. `## What happens underneath`: what the machine does, and what Cove does not check for you. Leave it out of chapters 1, 2, 5 and 6 if there is nothing worth saying.
5. `## Exercises`: one or two, solvable with what the book has explained so far.
6. One line of links to the exact rules, then `Next: [...]`.

### The tone

The sample chapter below is the model. In addition to [WRITING.md](WRITING.md):

- Speak to the reader as "you". Use contractions where speech would.
- Say what a thing is for before how it is written.
- Explain a term where it first appears, once, in bold. Never compare with C; the reader may not know it.
- No jokes for their own sake, no "simply" or "just", no praise of the language, no "in this chapter we will".
- When Cove does not catch a mistake, say so plainly, and say what to do instead.

### Sample chapter: `docs/book/variables-and-numbers.md`

Copy this text as it is. Its links to other chapters need those pages to exist.

````markdown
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

To keep the fraction, make one side a `double` first. That is what `(double)minutes` does. A type in parentheses before a value is a **cast**: it converts the value to that type.

## Printing numbers

`io::printf` prints a text with gaps in it. Each `%` marks a gap, and the values after the text fill the gaps in order. The letters say what kind of value to expect:

| Write | For |
| --- | --- |
| `%d` | an `int` |
| `%zu` | a `size_t` |
| `%f`, or `%.2f` for two decimals | a `double` |
| `%lld` | an `int64_t`, cast to `long long` |

`\n` ends the line. If a letter and its value don't match, Cove warns you when it builds the program.

## What happens underneath

An `int` is 32 bits of memory, and an `int64_t` is 64. The processor works on them directly, which makes them fast. It also leaves three things for you to watch:

- **Give every variable a value when you make it.** `int minutes;` alone is allowed, but the variable then holds whatever was in that memory before.
- **Stay within the type's range.** Cove does not check that a sum fits. If a number may pass two billion, use `int64_t`.
- **Take care when you convert to a smaller type.** `int whole = 7.9;` gives 7, with a warning. Putting a large `int64_t` into an `int` gives a wrong number, without one.

The build can warn about the first of these too. Add `--cflag -Wall` to `cove run`, or put it in your project as [A first project](a-first-project.md) shows.

## Exercises

1. Print how many days, hours and minutes there are in 10,000 minutes.
2. Change `(double)minutes / MINUTES_PER_HOUR` to `minutes / MINUTES_PER_HOUR`. What does the program print now, and why?

[std::types](../std/types.md) lists the other number types, and [std::io](../std/io.md) says more about `printf`.

Next: [Functions](functions.md)
````

### Index: `docs/book.md`

Copy this text as it is. The package names are those of the build stage of the [Dockerfile](Dockerfile); compare them before committing.

````markdown
# The Book of Cove

This book teaches Cove from the beginning. You should have written small programs in some language before, in Python or JavaScript for example. You don't need to know C, or anything about memory or pointers. The book explains those when you meet them.

Each chapter has one idea, a small program and what it prints. Type the programs in and change them, as that is how the ideas stick. Most chapters end with an exercise or two.

If you already write C, [A Tour of Cove](tour.md) is the quicker way in.

## Before you start

You need a Linux machine, a terminal and a text editor. On Ubuntu 24.04 or later, these commands install Cove:

```sh
sudo apt install git make clang-20 libclang-20-dev llvm-20-dev
git clone https://github.com/jimka/covelang.git
cd covelang
make PROFILE=release
sudo make PROFILE=release install
```

Then check that your terminal finds it. `cove help` lists its commands. The [README](../README.md#install) says more about what Cove needs.

[Editors and debugging](editors.md) shows how to set up VS Code, which then marks mistakes as you type.

## The chapters

The book is being written. Chapters with a link are ready; the others are planned and may change.

### Part 1: First steps

1. [Hello, Cove](book/hello-cove.md)
2. [A first project](book/a-first-project.md)
3. [Variables and numbers](book/variables-and-numbers.md)
4. [Functions](book/functions.md)
5. [Making choices](book/making-choices.md)
6. [Repeating](book/repeating.md)
7. [Arrays and slices](book/arrays-and-slices.md)
8. [Text](book/text.md)
9. [Reading input](book/reading-input.md)
10. [A guessing game](book/a-guessing-game.md)

### Part 2: Data and memory (not written yet)

Structs and methods, pointers, memory and `defer`, strings that grow, and lists. You will build a to-do list.

### Part 3: Larger programs (partly written)

Modules, errors, files and tests, which are not written yet. The part's program is ready, and explains what it needs from the missing chapters:

- [A small grep](book/a-small-grep.md)

### Part 4: Abstractions (not written yet)

Traits, composition, generics, and how to choose a container. You will build a log analyser.

### Part 5: Systems (not written yet)

Processes, time, threads and networking. You will build a key-value server.

### Part 6: Going further (not written yet)

Calling C, measuring speed, and vectors and matrices. You will make the log analyser faster.

Next: [Hello, Cove](book/hello-cove.md)
````

### 1. Hello, Cove

- **New:** saving a file and running it; `import std::io;` (the standard library's part for input and output); `int main()`, where the program starts; braces and `;`; `io::write_line` and text in quotes; `return 0;`, which tells the system that all went well; `//` comments, with the file's name on the first line as the example.
- **Say:** `cove run` translates the program to machine code, then starts it.
- **Exercise:** print a second line with your name.

```cove
// hello.cove
import std::io;

int main() {
    io::write_line("Hello, Cove");

    return 0;
}
```

```console
$ cove run hello.cove
Hello, Cove
```

### 2. A first project

- **New:** `cove init`, which writes `cove.project` and `source/main.cove`; replacing the program it wrote, which calls C's `printf`, with the one below; `cove run` anywhere in the project; `[build] cflags = ["-Wall"]`, which asks for more warnings; `--release`; reading an error message; `cove fmt`.
- **Say:** the debug build is for finding mistakes and the release build is the fast one. The error message names the file, the line and the column. For a missing `;` it points at the next line, where Cove noticed.
- **Exercise:** remove a quote, a brace and an `import` in turn, and read each message.

```console
$ cove init hello
created project 'hello'
$ cd hello
```

```cove
// main.cove
import std::io;

int main() {
    io::write_line("Hello from a project");
    io::write_line("It lives in source/main.cove");

    return 0;
}
```

```toml
[project]
name = "hello"

[build]
cflags = ["-Wall"]
```

```console
$ cove run
Hello from a project
It lives in source/main.cove
$ cove run --release
Hello from a project
It lives in source/main.cove
```

The `toml` block is what the reader adds to `cove.project`; the check does not save it, and the output is the same without it.

### 3. Variables and numbers

The sample chapter above.

### 4. Functions

- **New:** a function's result type, name, parameters and body; `return` with a value; `void`; calling one function from another; `%5.1f`, which pads to five characters so that the rows line up; a result must be used.
- **Say:** each call gets its own copy of the values it is given. Functions may be written in any order in a file. A call that ignores a result gives a warning, since a dropped result is most often a mistake; `(void)` in front says that you meant it.
- **Exercise:** write `to_celsius`, and print a row that converts there and back.

```cove
// temperature.cove
import std::io;

double to_fahrenheit(double celsius) {
    return celsius * 9 / 5 + 32;
}

void print_row(double celsius) {
    io::printf("%5.1f C is %5.1f F\n", celsius, to_fahrenheit(celsius));
}

int main() {
    print_row(0);
    print_row(21.5);
    print_row(100);

    return 0;
}
```

```console
$ cove run temperature.cove
  0.0 C is  32.0 F
 21.5 C is  70.7 F
100.0 C is 212.0 F
```

### 5. Making choices

- **New:** `bool`, `true` and `false`; the comparisons `==`, `!=`, `<`, `<=`, `>`, `>=`; `if`, `else if`, `else`; `&&`, `||` and `!`; returning early.
- **Say:** `=` gives a value and `==` compares. The first branch that holds is the only one that runs.
- **Exercise:** add a student price for ages 18 to 25.

```cove
// ticket.cove
import std::io;

int ticket_price(int age, bool is_member) {
    if (age < 0) {
        return 0;
    }

    int price = 120;

    if (age < 7) {
        price = 0;
    } else if (age < 18 || age >= 65) {
        price = 60;
    }

    if (is_member && price > 0) {
        price = price - 10;
    }

    return price;
}

int main() {
    io::printf("Age 5: %d\n", ticket_price(5, true));
    io::printf("Age 16, member: %d\n", ticket_price(16, true));
    io::printf("Age 40: %d\n", ticket_price(40, false));

    return 0;
}
```

```console
$ cove run ticket.cove
Age 5: 0
Age 16, member: 50
Age 40: 120
```

### 6. Repeating

- **New:** `while`; `steps++`; `for` with its three parts; `break` and `continue`, each in a one-line fragment. Show `halving.cove` first, then `fizzbuzz.cove`, since `for` is a `while` with its counter in one place.
- **Say:** the counter lives only inside the loop. A loop whose condition never turns false runs until you press Ctrl-C.
- **Exercise:** print a multiplication table with a loop inside a loop.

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

### 7. Arrays and slices

- **New:** an array and its `{ … }` list; positions count from 0; changing an element; `Slice<int>`, a view of values that knows how many there are, where the type of the values goes between `<` and `>`; `const int`, which promises not to change them; `values.len`, a `size_t`; an array becomes a slice when a function asks for one; `steps[0:2]`, from 0 up to but not including 2.
- **Say:** a slice does not copy the values. Reading past a slice's end stops the program with a message, in every build. An array on its own is not checked when the position is only known while the program runs, so pass a slice to a function.
- **Exercise:** write `average`, which returns a `double`.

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

### 8. Text

- **New:** `char`, one byte, written `'a'`; `Str`, a view of bytes with a `len`; `text.data[i]`, the byte at a position; `switch` with several `case`s to one result, and `default`; `==`, `starts_with` and `slice` on a text, where a function called with a `.` after a value is a **method**; `%.*s` with its two values.
- **Say:** `text.data[i]` and `slice` are not checked, so keep `i` below `text.len`. A letter outside English, such as `å`, takes more than one byte in UTF-8, so `len` counts bytes, not letters. To print a text alone, `io::write_line` is easier than `%.*s`.
- **Exercise:** count the words in a sentence by its spaces.

```cove
// vowels.cove
import std::io;
import std::string { Str };
import std::types { size_t };

bool is_vowel(char c) {
    switch (c) {
    case 'a':
    case 'e':
    case 'i':
    case 'o':
    case 'u':
        return true;
    default:
        return false;
    }
}

size_t count_vowels(Str text) {
    size_t count = 0;

    for (size_t i = 0; i < text.len; i++) {
        if (is_vowel(text.data[i])) {
            count++;
        }
    }

    return count;
}

int main() {
    Str word = "banana";

    io::printf("%.*s has %zu bytes and %zu vowels\n", (int)word.len, word.data, word.len, count_vowels(word));

    if (word.starts_with("ban") && word != "band") {
        io::write_line(word.slice(0, 3));
    }

    return 0;
}
```

```console
$ cove run vowels.cove
banana has 6 bytes and 3 vowels
ban
```

### 9. Reading input

- **New:** `char buffer[64]`, room for a line, which `read_line` fills, so it needs no value first; `sizeof buffer`, its size in bytes; a function with two results, taken apart with `Str line, Error read_error = …;`; `stdin`, what the user types; `failed()` and `error::message`, whose text `%s` prints; `stderr`, where messages about problems go; `ascii::trim`, since the line still holds its newline; `fmt::parse_int`; `return 1;` for "it did not work"; `(int)age`, safe here because the range was tested first.
- **Say:** `echo 41 |` types the answer for you, so that you can run the program again quickly; run it without that and type. A failure is an ordinary value: nothing jumps out of the function, and you decide what happens.
- **Exercise:** ask for a height in metres with `fmt::parse_double`.

```cove
// birthday.cove
import std::error { Error };
import std::fmt;
import std::io;
import std::string { Str };
import std::text::ascii;
import std::types { int64_t };

int main() {
    char buffer[64];

    io::write_line("How old are you?");
    Str line, Error read_error = stdin.read_line(buffer, sizeof buffer);

    if (read_error.failed()) {
        stderr.printf("Cannot read: %s\n", error::message(read_error));

        return 1;
    }

    int64_t age, Error age_error = fmt::parse_int(ascii::trim(line));

    if (age_error.failed()) {
        io::printf("That is not a whole number: %s\n", error::message(age_error));

        return 1;
    }

    if (age < 0 || age > 150) {
        io::write_line("I don't believe that.");

        return 1;
    }

    io::printf("Next year you will be %d.\n", (int)age + 1);

    return 0;
}
```

```console
$ echo 41 | cove run birthday.cove
How old are you?
Next year you will be 42.
$ echo forty | cove run birthday.cove
How old are you?
That is not a whole number: invalid number
```

### 10. A guessing game

- **New:** `random::Rng::from_entropy()`, a source of random numbers that starts differently each time; `rng.below(100)`, from 0 to 99; `while (true)`; an empty line, which means that the input has ended.
- **Order of the text:** what the game does, with a played game in a `text` block; the project; the whole file; then a walk through it: picking the number, one turn, bad input, winning.
- **Exercises:** give up after ten guesses; say "Close!" when the guess is within three.
- **End:** *Parts 2 and 3 are not finished yet. The next chapter that is ready builds a larger program, and explains what it needs on the way.* Then `Next: [A small grep](a-small-grep.md)`.

```console
$ cove init guess
created project 'guess'
$ cd guess
```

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

```console
$ echo hello | cove run
I picked a number from 1 to 100. Guess it.
Please type a whole number.
Goodbye.
```

### A small grep

- **Opening:** `grep` prints the lines of a file that hold a text. A note says that Parts 2 and 3 will explain these ideas in full, and that the chapter gives the short version.
- **Explained briefly, each in two to four sentences, where the program first needs it:**
    1. In `search.cove`: a second file is a **module**, and `static` keeps a function inside it; `export { … }` passes on names that its users need; a `struct` groups values under one name; `impl` gives it methods, and `self` is the value that the method was called on; `Match *match` is a **pointer**, the place where a value lives, and `&match` at the call gives that place, so that `next` can write to it; `_` drops a result; `a ? b : c` picks one of two values.
    2. In `search_test.cove`: `[[test]]`; `check` goes on after a failure and `require` stops; a field left out of `{ .rest = … }` is zero or false, and `{}` leaves out all of them.
    3. In `main.cove`: `int argc, char **argv`, the words of the command line, which `Args` walks; the lone `--` in `cove run -- …`, after which the words go to the program; `fs::read_file` returns a `String`, a text that owns its memory, and `as_str()` gives a view of it; `defer text.free();` gives the memory back when the function ends, whichever way it ends; exit status 0 for a match, 1 for none and 2 for a problem, as `grep` gives.
- **Order of the text:** `search.cove`, its tests, `cove test`, `main.cove`, running it on its own source. The last run needs no extra file.
- **What happens underneath:** the file is read once, and each `Str` is a view into it. No line is copied, which is why the text may be freed only after the last match is printed.
- **Exercises:** add `-c`, which prints only the number of matches; search every file of a directory with [std::fs](../std/fs.md) and [std::path](../std/path.md).
- **End:** links to the spec pages of modules and tests and to the `std` pages used; no `Next` line, as it is the last chapter written.

```console
$ cove init minigrep
created project 'minigrep'
$ cd minigrep
```

```cove
// search.cove
import std::string { Str };
import std::text::ascii;
import std::types { size_t };

export { Str, size_t };

// A line that holds the pattern.
struct Match {
    size_t number;    // the line's number, from 1
    Str line;         // the line, without its newline
}

// A search through a text, one line at a time.
struct Search {
    Str rest;            // the text not yet searched
    Str pattern;         // the text to find
    bool ignore_case;    // whether 'a' matches 'A'
    size_t number;       // the number of the last line searched
}

static bool contains_ignore_case(Str line, Str pattern) {
    for (size_t start = 0; start + pattern.len <= line.len; start++) {
        if (ascii::equals_ignore_case(line.slice(start, start + pattern.len), pattern)) {
            return true;
        }
    }

    return false;
}

impl Search {
    // Finds the next line that holds the pattern and writes it to match. Returns false when no line is left.
    bool next(Match *match) {
        while (self.rest.len > 0) {
            Str line, Str rest, _ = self.rest.cut("\n");
            self.rest = rest;
            self.number++;

            bool found = self.ignore_case ? contains_ignore_case(line, self.pattern) : line.contains(self.pattern);

            if (found) {
                match.number = self.number;
                match.line = line;

                return true;
            }
        }

        return false;
    }
}
```

```cove
// search_test.cove
import search { Match, Search };
import std::test;

[[test]] void finds_the_lines_that_hold_the_pattern() {
    Search search = { .rest = "red\ngreen\nblue\n", .pattern = "re" };
    Match match = {};

    test::require(search.next(&match));
    test::equal<size_t>(match.number, 1);
    test::equal_text(match.line, "red");

    test::require(search.next(&match));
    test::equal<size_t>(match.number, 2);
    test::equal_text(match.line, "green");

    test::check(!search.next(&match));
}

[[test]] void ignores_case_only_when_asked() {
    Match match = {};
    Search exact = { .rest = "Red", .pattern = "red" };
    test::check(!exact.next(&match));

    Search relaxed = { .rest = "Red", .pattern = "red", .ignore_case = true };
    test::check(relaxed.next(&match));
}

[[test]] void finds_nothing_in_an_empty_text() {
    Search search = { .rest = "", .pattern = "a" };
    Match match = {};

    test::check(!search.next(&match));
}
```

```console
$ cove test
ok   search_test::finds_the_lines_that_hold_the_pattern (1 ms)
ok   search_test::ignores_case_only_when_asked (1 ms)
ok   search_test::finds_nothing_in_an_empty_text (1 ms)
3 passed, 0 failed, 0 skipped
```

```cove
// main.cove
import search { Match, Search };
import std::cli { Arg, Args };
import std::error { Error };
import std::fs;
import std::io;
import std::string { Str, String };
import std::types { size_t };

// What the command line asks for.
struct Options {
    Str pattern;
    bool ignore_case;
    bool line_numbers;
}

// Prints the lines of one file that match. Returns how many there were.
static (size_t, Error) search_file(Str path, Options options) {
    String text, Error e = fs::read_file(path);
    defer text.free();

    if (e.failed()) {
        return 0, e;
    }

    Search search = { .rest = text.as_str(), .pattern = options.pattern, .ignore_case = options.ignore_case };
    Match match = {};
    size_t count = 0;

    while (search.next(&match)) {
        count++;

        if (options.line_numbers) {
            io::printf("%zu:", match.number);
        }

        io::write_line(match.line);
    }

    return count, (Error){};
}

static int usage() {
    stderr.write_line("usage: minigrep [-i] [-n] pattern file...");

    return 2;
}

// Searches each file left in args. Returns the program's exit status.
static int search_files(Args *args, Options options) {
    Arg arg = {};
    size_t files = 0;
    size_t matches = 0;
    bool failed = false;

    while (args.next(&arg)) {
        size_t count, Error e = search_file(arg.text, options);
        files++;
        matches += count;

        if (e.failed()) {
            stderr.printf("minigrep: %.*s: %s\n", (int)arg.text.len, arg.text.data, error::message(e));
            failed = true;
        }
    }

    if (files == 0) {
        return usage();
    }

    if (failed) {
        return 2;
    }

    return matches > 0 ? 0 : 1;
}

int main(int argc, char **argv) {
    Args args = Args::make(argc, argv);
    Arg arg = {};
    Options options = {};
    bool more = args.next(&arg);

    while (more && arg.is_option) {
        if (arg.text == "-i") {
            options.ignore_case = true;
        } else if (arg.text == "-n") {
            options.line_numbers = true;
        } else {
            return usage();
        }

        more = args.next(&arg);
    }

    if (!more) {
        return usage();
    }

    options.pattern = arg.text;

    return search_files(&args, options);
}
```

```console
$ cove run -- -n -i SEARCH source/search.cove
1:// search.cove
14:// A search through a text, one line at a time.
15:struct Search {
16:    Str rest;            // the text not yet searched
19:    size_t number;       // the number of the last line searched
32:impl Search {
$ cove run -- boat missing.txt
minigrep: missing.txt: No such file or directory
$ cove run -- boat
usage: minigrep [-i] [-n] pattern file...
```

### The unchecked `text` blocks

The implementer makes each change by hand, runs the command and pastes what it prints. This is what they gave on 2026-12-27:

| Page | Change to the program | Output |
| --- | --- | --- |
| `a-first-project.md` | remove the `;` after `"Hello from a project")` | first block below |
| `functions.md` | in `main`, `to_fahrenheit(0);` in place of `print_row(0);` | second block; the rows follow it |
| `arrays-and-slices.md` | `i <= values.len` in `largest` | third block; the shell adds a line of its own, which the page leaves out |
| `a-guessing-game.md` | none: play one game | – |

```text
source/main.cove:6:5: error: expected ';' after expression, found 'io'
    6 |     io::write_line("It lives in source/main.cove");
      |     ^
```

```text
temperature.cove:13:5: warning: result of 'to_fahrenheit()' is unused; cast it to (void) to discard it (spec 6)
   13 |     to_fahrenheit(0);
      |     ^
```

```text
steps.cove:10: index 5 is past the end of a slice of length 5
```

---

## Implementation

`check_transcript` goes into `tests/run.sh` right after `check_doc`. It passed on drafts of all eleven pages, with the programs and outputs above. This is its whole text:

```sh
# What a page of the book, $1, shows is what a reader who follows it gets. From its first line to its last, each whole
# file is saved, into source/ inside a project, and each command of a ```console block runs; the commands with their
# output must be the blocks' lines. A test's time may differ. A block that is not to be run is a ```text one.
check_transcript() {
    local doc=$1 step value path times='s/\([0-9]+ ms\)$/(time)/'

    mkdir "$work/reader"
    : >"$work/expected"
    extract_whole_files "$doc" >"$work/blocks"
    awk -v expected="$work/expected" '
        FILENAME == ARGV[1] { file[$1] = $2; next }
        FNR in file { print "save " FNR " " file[FNR] }
        /^```/ { console = $0 == "```console"; next }
        console { print >>expected }
        console && sub(/^\$ /, "") { print "run " $0 }
    ' "$work/blocks" "$doc" >"$work/steps"

    (
        cove() { "$COVE" "$@"; }
        cd "$work/reader" || exit

        while read -r step value; do
            if [ "$step" == save ]; then
                path=${value#* }
                [ ! -f cove.project ] || path=source/$path
                cp "$work/block${value%% *}" "$path"
            else
                echo "\$ $value"
                eval "$value" </dev/null
            fi
        done <"$work/steps"
    ) >"$work/actual" 2>&1

    if diff <(sed -E "$times" "$work/expected") <(sed -E "$times" "$work/actual") >"$work/stderr"; then
        report_pass "$check"
    else
        report_failure "$check"
    fi
}
```

Its call goes into the loop over the documents, after the line that starts `check_doc`:

```sh
    [[ $doc != docs/book/* ]] || start_check light "$doc:console" "$doc lib" check_transcript "$doc"
```

The navigation, before `- A Tour of Cove:` in [mkdocs.yml](mkdocs.yml):

```yaml
  - The Book of Cove:
      - book.md
      - First steps:
          - book/hello-cove.md
          - book/a-first-project.md
          - book/variables-and-numbers.md
          - book/functions.md
          - book/making-choices.md
          - book/repeating.md
          - book/arrays-and-slices.md
          - book/text.md
          - book/reading-input.md
          - book/a-guessing-game.md
      - Larger programs:
          - book/a-small-grep.md
```

---

## Ordered Implementation Steps

1. **`tests/run.sh`:** add `check_transcript` and its call as given. In the header comment's entry for `README.md, docs/*.md, docs/*/*.md`, add that each page of `docs/book/` is also followed as a reader would. Check: `bash -n tests/run.sh`.
2. **`docs/book/variables-and-numbers.md`:** the sample text. Check: `make test ONLY='docs/book/*'` passes two checks. Change one digit of its output, see the `:console` check fail, and change it back.
3. **Chapters 1, 2 and 4 to 10,** in order: the programs and `console` blocks as given, the text by the chapter's notes. Check each: `python3 tools/docs/prose_check.py docs/book/<page>.md` shows its words near the target, no paragraph over 150 words and no sentence over 40.
4. **`docs/book/a-small-grep.md`,** in the same way.
5. **`docs/book.md`** and the navigation. Check: `make docs` succeeds. Until this step the strict site build fails, as pages link to chapters not written yet and are missing from the navigation; do not run it earlier.
6. **Read the book in order** as someone who has never seen C. For each program, every construct must be in the "New" list of its chapter or an earlier one. The grep chapter explains the rest itself.
7. **The other documents,** as [Documentation Impact](#documentation-impact) lists them.
8. **Final checks,** as [Verification](#verification) lists them.

Commits: the check with the sample chapter; chapters 1 to 6; chapters 7 to 10; the grep chapter; the index with the navigation and the README; the notes.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Create | `docs/book.md` |
| Create | `docs/book/hello-cove.md`, `a-first-project.md`, `variables-and-numbers.md`, `functions.md`, `making-choices.md`, `repeating.md`, `arrays-and-slices.md`, `text.md`, `reading-input.md`, `a-guessing-game.md`, `a-small-grep.md` |
| Modify | `tests/run.sh` |
| Modify | `mkdocs.yml` |
| Modify | `README.md` |
| Modify | `docs/tour.md` |
| Modify | `WRITING.md` |
| Modify | `CLAUDE.md` |
| Modify | `tests/CLAUDE.md` |
| Modify | `.agents/ssot/docs-writing.md`, `.agents/ssot/README.md` |

---

## Expected Behaviour

The check, tried by hand on a page and then reverted:

| Page | `docs/book/<page>.md:console` |
| --- | --- |
| Each page as given | `ok` |
| One digit of an output changed | `FAIL`, with the two lines that differ |
| `(1 ms)` where the run took 3 ms | `ok` |
| A labelled block changed so that it prints something else | `FAIL` |
| A labelled block after `$ cd guess` | saved as `source/main.cove`, so `cove run` builds it |
| A `text` block with any content | not read |

Each labelled file also builds under `check_doc` with `-Werror -Wall -Wextra`.

---

## Verification

- `make test ONLY='docs/book* README.md docs/tour.md site'` passes. The full `make test` runs once at the end of the chain, not here.
- `make docs` succeeds. Look at the index, the sample chapter and the grep chapter with `make docs-serve`.
- `python3 tools/docs/prose_check.py docs/book.md docs/book/*.md` adds up to at most 6,200 words.
- `git diff --stat <base> -- src lib` prints nothing, and `git diff --numstat <base> -- tests/run.sh` shows at most 50 added lines.

---

## Documentation Impact

- **`README.md`,** the documentation table: replace the row `Learn Cove` with two: `Learn Cove from the beginning` → `[The Book of Cove](docs/book.md)`, and `Learn Cove quickly, knowing C` → `[A Tour of Cove](docs/tour.md)`.
- **`docs/tour.md`,** after "It assumes you know C.": `If you don't, start with [The Book of Cove](book.md).`
- **`WRITING.md`,** Rules per document: *The Book of Cove speaks to the reader as "you" and assumes no C. A `console` block there is run by `make test`, and its output compared; a `text` block is not.*
- **`CLAUDE.md`,** the user documentation bullet: `docs/book.md` is the tutorial for readers who may not know C, its chapters in `docs/book/`, and `docs/tour.md` the quick route for C programmers; add `docs/book.md` to the list of index pages. In the `make test` bullet, add the book's commands after the documents' whole-file blocks.
- **`tests/CLAUDE.md`:** after the sentence part on whole-file blocks, what `check_transcript` does, and the name `docs/book/<page>.md:console` for `ONLY`.
- **`.agents/ssot/docs-writing.md`,** Decisions: the book (user decisions, 2026-12-27): readers are not assumed to know C; the six-part outline and its programs, the latter for now; it starts before ROADMAP tier 3; succinct but approachable; the pilot is Part 1 and the grep chapter, judged by the user before the rest. Include the outline, one line per part. Plan choices: the page as the project, `console` run and `text` not, the chapter list, the word targets, `Error` and `Str` by name, the tour as the quick route. Extend the file's line in `.agents/ssot/README.md`.

---

## Potential Challenges

- **An `=` line or a stray space in an output.** The comparison is exact, so paste outputs from a run rather than typing them.
- **A program that waits for input.** The check gives every command an empty input, so a page must feed one with `echo … |`.
- **A missing explanation.** Step 6 exists for it; the "New" lists are the reference.

## Critical Files

- [WRITING.md](WRITING.md) and [docs/conventions.md](docs/conventions.md): the prose and the code.
- [docs/tour.md](docs/tour.md) and [docs/tour/modules.md](docs/tour/modules.md): the precedent for the index, the labels and the `Next` lines.
- [tests/run.sh](tests/run.sh): `extract_whole_files` and `check_doc`, which `check_transcript` stands beside.
- [docs/std/io.md](docs/std/io.md), [docs/std/error.md](docs/std/error.md), [docs/std/cli.md](docs/std/cli.md) and [docs/std/test.md](docs/std/test.md): the facts behind chapters 9, 10 and the grep.

## Non-Goals

- **Parts 2, 4, 5 and 6, and Part 3's other chapters.** They follow once the user has judged the pilot.
- **Changes to the language, `std` or the tools.** [The addendum](#addendum-awkward-spots-found) lists what the programs ran into.
- **Running the `text` blocks.** Three of them show messages of broken programs, which a labelled file may not be.
- **Answers to the exercises.**

## Addendum: Awkward spots found

Writing the programs showed these. None is fixed here, and the book tells the reader the truth about each that it meets.

1. **`cove init` writes a C program.** Its `main.cove` has `import c "stdio.h";` and calls `printf`, so a newcomer's first project shows C before `std::io`.
2. **A `Str` does not work like a slice.** `word[i]` and `word[0:3]` are errors, though `Slice` has both, checked. What remains, `word.data[i]` and `word.slice(0, 3)`, is not checked.
3. **Printing a `Str` with other values takes `%.*s` and `(int)s.len, s.data`.** Passing a `Str` to `%s` is only a warning, and the program then crashed.
4. **Printing an `int64_t` takes `%lld` and a cast to `long long`,** and `fmt::parse_int` returns an `int64_t`, so a beginner meets this with the first number read.
5. **Reading an uninitialized `int` gives no warning by default.** `--cflag -Wall` gives one.
6. **`int small = big;` from an `int64_t` cuts the value without a warning,** with `-Wall -Wextra` too.
7. **One `Error` type has many names:** `io::Error`, `fmt::Error`, `fs::Error`, `random::Error`.
8. **Warnings from the C compiler show the generated C,** such as `std__io__printf("%d\n", …)`, under the Cove file's name.
9. **A plain array's index is not checked while the program runs,** where a slice's is.
10. **`cove test` in a project without tests fails** with `no *_test.cove files in source/`, exit status 1.

## Notes

[^one-copy]: The outline shown to the user had the larger programs as projects in the repository, with a check that
    the book's excerpts match them. The intent was that the programs are built, tested and the same as the text. With
    each file whole on the page, that holds with one copy, and the check needs no marks that tie an excerpt to a file.
    The pilot's largest program is about 190 lines in three files, which a page can show. A later program that is too
    long to show whole can become a project under `tests/` then.

## Implementation Notes

- **The sample chapter differs from the plan's text in a few sentences.** The plan says to add `--cflag -Wall` to
  `cove run`, but after the file's name the option goes to the program, without a word, so the page shows
  `cove run --cflag -Wall trip.cove`. The reader round below also led to sentences on how far a cast reaches, on
  `long long`, on what a bit is, on `%%` and on the name `std__io__printf` in a warning.
- **The grep chapter runs `cove test -j 1`, not `cove test`.** Without it, `cove test` runs tests at once and prints each
  as it ends, in no fixed order (`docs/build/testing.md`), so the page and its check could differ from run to run. The
  page explains `-j 1`.
- **A reader round before the audit.** A reviewer who had only the pages read them in order as someone who knows only
  Python. Its findings led to additions in most chapters.
- **`check_transcript` differs from the plan's text** (audit round 1). The plan's version read fences by a rule of its
  own, which missed a `console` block indented in a list, so a wrong one passed, and it passed when its awk failed. Now
  `extract_whole_files` alone decides what a fence is: it also writes the lines of the `console` blocks, which the check
  runs and compares. Nothing else reads that file, and what the function prints is unchanged, so `check_doc` is as it was.
- **`tests/run.sh`** grew by 40 lines net, of the 50 budgeted.
