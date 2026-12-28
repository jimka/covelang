---
depends-on: [macro-item-count, std-error-and-dir-helpers]
---

# The Book of Cove, Part 3: Larger programs — Implementation Plan

## Overview

Part 3 of The Book of Cove follows [docs/book/a-to-do-list.md](docs/book/a-to-do-list.md). It takes a reader who knows Parts 1 and 2 through modules, errors, the command line, files, directories and tests, and ends with the small `grep`, whose page exists since the pilot. This plan holds every program, one finished chapter as the model, the new text of the `grep` page, and for each other chapter what it explains and in what order. The implementer writes the prose.

It adds eight pages to `docs/book/`, shortens [docs/book/a-small-grep.md](docs/book/a-small-grep.md), and changes a few sentences elsewhere. Two of those sentences give the leak checker a better setting. The check that follows each page, `check_transcript` in [tests/run.sh](tests/run.sh), covers new pages of `docs/book/` and stays as it is.

**Budget.** `src/`, `lib/` and `tests/`: 0 lines. Text: at most 3,730 words over the eight new chapters, counted by `python3 tools/docs/prose_check.py`, which leaves out code blocks. The `grep` page shrinks from 895 words to at most 640. The other changed pages together may grow by at most 40 words.

---

## Architecture Decisions

### The form of Parts 1 and 2 is kept

The precedent is [plans/implemented/book-data-and-memory.md](plans/implemented/book-data-and-memory.md), and behind it [plans/implemented/book-of-cove-pilot.md](plans/implemented/book-of-cove-pilot.md). The pilot's sections "The shape of a chapter" and "The tone" apply word for word: one page per chapter, one idea per page, each file shown once and whole, `console` blocks run and compared, `text` blocks not run. Programs use full names such as `io::printf`, and code lines have at most 80 characters.

### Each chapter prepares one part of the `grep` program

| What the `grep` program needs | Chapter that teaches it |
| --- | --- |
| three files, `static`, `export` | Modules |
| `(size_t, Error)`, handing an error on, deciding at the top | Errors |
| `Args`, options, exit status, `--` | The command line |
| `fs::read_file`, views into one `String` | Reading a whole file |
| `search_test.cove`, `cove test -j 1` | Tests and benchmarks |

Writing files, Reading line by line and Directories are not used by `grep`. The first two keep a promise of the to-do list, that Part 3 shows how to save tasks. Directories makes the harder `grep` exercise solvable.

### Reading a file gets two chapters

Reading line by line needs little memory and has one line at a time. Reading a whole file has all lines at once, which sorting needs. Each chapter has a program that suits its way, and the second says how to choose.

### Tests and benchmarks share one page of their own

The user decided that they have a page of their own. It teaches tests first, with a benchmark as its last section. Part 6 goes further into measuring speed.

### Errors: report below, decide at the top

Part 2 taught how to test an `Error` and hand it on. Errors adds how to make one, with `error::from_std` and `std`'s list of codes, how to ask for one reason with `e.is(code, domain)`, and who decides what to do. A list of codes of one's own is a link to [std::error](docs/std/error.md).[^own-domain]

### A written file is closed with a test, a read one with `defer`

A write may wait in memory until `close()`, so its failure shows up there. A function that writes ends with `return file.close();`. A function that only reads has nothing to lose, so it uses `defer (void)file.close();`.

### The leak setting is typed once with `export`

`LSAN_OPTIONS=use_stacks=0:use_registers=0` in front of the command makes a line of 88 characters, wider than the code box. So the book sets it on a line of its own, and the command stays the one the reader knows. [The trials](#the-leak-setting-tried) show what it found.

---

## The chapters

A cap is a hard maximum by `prose_check.py`. The page order is the order of the `Next:` links.

| # | Page `docs/book/…` | Title | The one idea | Program | New in `std` | Cap |
| --- | --- | --- | --- | --- | --- | --- |
| 1 | `modules.md` | Modules | a file is a module, and decides what others may use | project `recipe` | – | 450 |
| 2 | `errors.md` | Errors | report below, decide at the top | `bus.cove` | `error::from_std` and its codes | 480 |
| 3 | `the-command-line.md` | The command line | a program gets words from whoever starts it, and gives back a number | `repeat.cove` | `cli` | 450 |
| 4 | `writing-files.md` | Writing files | open, write, close, and look at the close | `diary.cove` | `io::open_file`, `fs::write_file` | 400 |
| 5 | `reading-line-by-line.md` | Reading line by line | a file is read like the keyboard | `number.cove` | – | 450 |
| 6 | `reading-a-whole-file.md` | Reading a whole file | with all lines at hand, you can sort them | `sorted.cove` | `fs::read_file`, `sort` | 450 |
| 7 | `directories.md` | Directories | a directory is a list to walk through | `total.cove` | `fs::Dir`, `path` | 400 |
| 8 | `tests-and-benchmarks.md` | Tests and benchmarks | code that checks your code | project `words` | `test`, `bench` | 650 |
| 9 | `a-small-grep.md` | A small grep | putting Part 3 together | project `minigrep`, unchanged | `ascii::equals_ignore_case` | 640 |

### 1. Modules

```console
$ cove init recipe
created project 'recipe'
$ cd recipe
```

```cove
// amounts.cove
import std::string { Str };

// Some of an ingredient, such as 250 g of flour.
struct Amount {
    Str ingredient;
    int grams;
}

static int round_to_five(int grams) {
    return (grams + 2) / 5 * 5;
}

// Changes an amount for one number of people into the amount for another.
Amount scale(Amount amount, int people, int new_people) {
    amount.grams = round_to_five(amount.grams * new_people / people);

    return amount;
}
```

```cove
// main.cove
import amounts { Amount };
import std::io;

int main() {
    Amount flour = { .ingredient = "flour", .grams = 250 };
    Amount more = amounts::scale(flour, 4, 6);
    Amount less = amounts::scale(flour, 4, 3);

    io::write_line(flour.ingredient);
    io::printf("For 4: %d g\n", flour.grams);
    io::printf("For 6: %d g\n", more.grams);
    io::printf("For 3: %d g\n", less.grams);

    return 0;
}
```

```console
$ cove run
flour
For 4: 250 g
For 6: 375 g
For 3: 185 g
```

New, in this order:

- Each `.cove` file is a **module**, named after the file. The reader has imported `std`'s modules since the first page; this one is their own. `import amounts { Amount };` gives `Amount` by its own name, and everything else as `amounts::scale`.
- `main.cove` knows what the kitchen needs, and `amounts.cove` how to calculate. Say why that helps: each file can be read, changed and tested without the other.
- A module shares its functions, types and variables, unless `static` stands in front. `round_to_five` is a detail, so it is `static`. Using it in `main.cove` is an error, in a `text` block:

    ```text
    source/main.cove:8:28: error: 'round_to_five' is static in module 'amounts'
        8 |     Amount less = amounts::round_to_five(187);
          |                            ^
    ```

    In an `impl`, `static` means something else, as [Methods](docs/book/methods.md) said: the function has no `self`.
- `constexpr` constants outside a function belong to their file alone, too. One sentence.
- An import works only in the file that writes it. `main.cove` would import `std::string` itself to write `Str`. A module can pass a name on, with `export { Str };` right after its imports. Then `main.cove` can write `amounts::Str`. `std` does so: `fs::Error` and `error::Error` are one type.
- A directory in `source/` becomes part of the name: `source/kitchen/amounts.cove` is imported with `import kitchen::amounts;`, and used as `amounts::scale`.

Underneath: Cove translates and compiles each module on its own, and after a change only the modules that the change reaches. That is why a large project builds quickly the second time.

Exercises: let `main.cove` import `scale` by name too; move `amounts.cove` into `source/kitchen/`, and change what has to change.

Rules link: [Modules](docs/spec/2-modules.md).

### 2. Errors

[The sample chapter](#sample-chapter-docsbookerrorsmd) is complete.

### 3. The command line

```cove
// repeat.cove
import std::cli { Arg, Args };
import std::error { Error };
import std::fmt;
import std::io;
import std::string { Str };
import std::types { int64_t };

int usage() {
    stderr.write_line("usage: repeat [-n times] word...");

    return 2;
}

int main(int argc, char **argv) {
    Args args = Args::make(argc, argv);
    Arg arg = {};
    int64_t times = 1;

    while (args.next(&arg)) {
        if (!arg.is_option) {
            for (int64_t i = 0; i < times; i++) {
                io::write_line(arg.text);
            }
        } else if (arg.text == "-n") {
            Str value, _ = args.value();
            int64_t number, Error e = fmt::parse_int(value);

            if (e.failed() || number < 1) {
                return usage();
            }

            times = number;
        } else {
            return usage();
        }
    }

    return 0;
}
```

```console
$ cove run repeat.cove hip
hip
$ cove run repeat.cove -n 2 hip hurrah
hip
hip
hurrah
hurrah
$ cove run repeat.cove -n many hip; echo $?
usage: repeat [-n times] word...
2
```

New:

- Everything after the file's name goes to the program. An option for `cove` itself, such as `--cflag`, stands before it. In a project there is no file name, so a lone `--` takes its place: `cove run -- -n 2 hip`.
- `main` can take the words. `int argc` is how many there are, the program's own name included, and `char **argv` is where they are. `Args::make(argc, argv)` walks through them, so the reader never handles them.
- `args.next(&arg)` puts the next word in `arg`, and gives false when there are no more. It gets a pointer, since it changes `arg`. `arg.text` is the word, and `arg.is_option` is true for a word that starts with `-`.
- `args.value()` takes the word after an option. Its second result says whether there was one. Here `_` drops it, since a missing value gives an empty text, which is no number either.
- The words are text. `-n many` fails in `fmt::parse_int`, as an answer from the keyboard would.
- `usage` prints on `stderr` and returns 2, so `return usage();` does both.
- The number that `main` returns is the program's **exit status**. `echo $?` prints that of the last command. 0 means that all went well; by custom, 2 means that the command line was wrong.

Say in one sentence that `-n` counts only for the words after it, as the program reads from left to right.

No "underneath" section. Exercises: add an option `-u` that prints the words in capitals (`ascii::to_upper` works on one `char`, and `io::printf` with `%c` prints it); print the usage when there is no word at all.

Link: [std::cli](docs/std/cli.md).

### 4. Writing files

```cove
// diary.cove
import std::cli { Arg, Args };
import std::error { Error };
import std::io;
import std::string { Str };

// Adds a line at the end of a file. Makes the file if there is none.
Error add_line(Str path, Str text) {
    io::File *file, Error e = io::open_file(path, io::APPEND);

    if (e.failed()) {
        return e;
    }

    file.write_line(text);

    return file.close();
}

int main(int argc, char **argv) {
    Args args = Args::make(argc, argv);
    Arg arg = {};

    while (args.next(&arg)) {
        Error e = add_line("diary.txt", arg.text);

        if (e.failed()) {
            stderr.printf("Cannot write diary.txt: %s\n", error::message(e));

            return 1;
        }
    }

    return 0;
}
```

```console
$ cove run diary.cove "Rained all day."
$ cove run diary.cove "Baked bread." "Read a book."
$ cat diary.txt
Rained all day.
Baked bread.
Read a book.
```

New:

- `io::open_file(path, io::APPEND)` opens a file, and has two results. The first is an `io::File *`, a pointer to an open file. It is null when the second says that it failed.
- `file.write_line(text)` is `io::write_line`, aimed at the file. `file.write` and `file.printf` exist too. The reader has met this with `stderr.write_line`: `stderr`, `stdin` and `io`'s functions work on files that are already open.
- `io::APPEND` is a **mode**. A table: `io::APPEND` adds at the end; `io::WRITE` starts anew, and what the file held is lost; `io::WRITE_NEW` makes a new file, and fails if there is one; `io::READ` reads.
- Why nobody tests the writes: a write may wait in memory until there is more to write. If one fails, for instance on a full disk, `close()` tells. So `return file.close();` is the one test that matters, and Cove warns if you drop its result.
- `cat` prints a file in the terminal. The file lies in the directory where you ran the command.
- For one text, `fs::write_file("note.txt", text)` opens, writes and closes in one call, and replaces what was there. Show it as a line of code.

Underneath: asking the system to write is slow compared with copying a few bytes. So a file collects small writes and hands them over together.

Exercises: put the number of characters in front of each entry with `file.printf`; change the mode to `io::WRITE`, and say what happens before you run it twice.

Link: [std::io](docs/std/io.md).

### 5. Reading line by line

```cove
// number.cove
import std::cli { Arg, Args };
import std::error { Error };
import std::io;
import std::string { Str };
import std::types { size_t };

// Prints the lines of a file, each with its number.
Error print_numbered(Str path) {
    io::File *file, Error e = io::open_file(path, io::READ);

    if (e.failed()) {
        return e;
    }

    defer (void)file.close();
    char buffer[200];
    size_t number = 0;

    while (true) {
        Str line, Error read_error = file.read_line(buffer);

        if (read_error.failed() || line.len == 0) {
            return read_error;
        }

        number++;
        io::printf("%zu: ", number);
        io::write(line);
    }
}

int main(int argc, char **argv) {
    Args args = Args::make(argc, argv);
    Arg arg = {};

    if (!args.next(&arg)) {
        stderr.write_line("usage: number file");

        return 2;
    }

    Error e = print_numbered(arg.text);

    if (e.failed()) {
        stderr.printf("Cannot read the file: %s\n", error::message(e));

        return 1;
    }

    return 0;
}
```

```console
$ printf 'Rained all day.\nBaked bread.\n' > diary.txt
$ cove run number.cove diary.txt
1: Rained all day.
2: Baked bread.
$ cove run number.cove dairy.txt
Cannot read the file: No such file or directory
```

New:

- `file.read_line(buffer)` is the `stdin.read_line(buffer)` of Reading input. `stdin` is an open file too. An empty line means the end of the file; an empty line of the file still holds its newline.
- `return read_error;` serves both ways out of the loop: at the end of the file, the error is the one that means success.
- `defer (void)file.close();`: the program has only read, so a failed close loses nothing. `(void)` says that the result is dropped on purpose. The `defer` stands after the test, since there is no file to close when opening failed. This differs from a `String`, whose `defer` may stand before; say so.
- `dairy.txt` is a misspelling that the reader may make. The message comes from the system.
- Sometimes a missing file is no problem, as the first time a program runs. A fragment:

    ```cove
    if (e.is_not_found()) {
        io::write_line("Nothing written yet.");
    }
    ```

- A line longer than the buffer comes in pieces, so here it would get two numbers.

Underneath: however large the file, the program holds one line of it.

Exercises:

1. Leave out the empty lines when you count.
2. Let the to-do list keep its tasks. Write `save`, which writes one line for each task, with an `x` or a `-` in front, and `load`, which reads them back. Call `load` at the start and `save` at `quit`. What should `load` do the first time, when there is no file?

Link: [std::io](docs/std/io.md).

### 6. Reading a whole file

```cove
// sorted.cove
import std::error { Error };
import std::fs;
import std::io;
import std::list { List };
import std::sort;
import std::string { Str, String };
import std::types { size_t };

// Adds a view of each line of the text to the list.
Error split_lines(Str text, List<Str> *lines) {
    Str rest = text;

    while (rest.len > 0) {
        Str line, Str after, _ = rest.cut("\n");
        Error e = lines.push(line);

        if (e.failed()) {
            return e;
        }

        rest = after;
    }

    return (Error){};
}

int main() {
    String text, Error e = fs::read_file("guests.txt");
    defer text.free();
    List<Str> lines = {};
    defer lines.free();

    if (!e.failed()) {
        e = split_lines(text, &lines);
    }

    if (e.failed()) {
        stderr.printf("guests.txt: %s\n", error::message(e));

        return 1;
    }

    sort::sort(lines[:]);

    for (size_t i = 0; i < lines.len(); i++) {
        io::write_line(lines[i]);
    }

    return 0;
}
```

```console
$ printf 'Linus\nAda\nGrace\n' > guests.txt
$ cove run sorted.cove
Ada
Grace
Linus
```

New:

- `fs::read_file` opens, reads and closes, and gives a `String` that you own.
- To sort, the program needs every line at once. `lines` holds views of `text`, so no line is copied.
- `split_lines` takes a pointer to the list, as [Lists](docs/book/lists.md) said, since it adds to it. `text` is passed where a `Str` is wanted.
- `rest.cut("\n")` takes one line at a time off the front, as `cut(" ")` took a word in the to-do list.
- `if (!e.failed()) { e = split_lines(…); }` followed by one test: two steps share one message. This is a shape the reader hasn't seen; explain it.
- `sort::sort(lines[:])` puts the values of a slice in order. It compares bytes, so capitals come before small letters, and `Å` after both.
- The `defer`s run last first: the list goes, then the text that its views look at.
- Which way to read: a whole file when you need all of it at once, or when it is small; line by line when it may be huge, or when one line at a time is enough.

Underneath: `read_file` asks how large the file is, and gets memory for it once. A `Str` in the list takes 16 bytes, however long its line is.

Exercises: print each name once, when a name stands there twice; write the sorted names back to the file with `io::open_file`.

Links: [std::fs](docs/std/fs.md), [std::sort](docs/std/sort.md).

### 7. Directories

```cove
// total.cove
import std::cli { Arg, Args };
import std::error { Error };
import std::fs;
import std::io;
import std::string { Str };
import std::types { int64_t };

// Adds up the sizes of the files in a directory.
(int64_t, Error) total_size(Str dir) {
    fs::Dir entries, Error e = fs::open_dir(dir);

    if (e.failed()) {
        return 0, e;
    }

    fs::Entry entry = {};
    int64_t total = 0;

    while (entries.next(&entry)) {
        if (entry.kind != fs::REGULAR) {
            continue;
        }

        fs::Metadata found, Error found_error = entries.metadata(&entry);

        if (found_error.failed()) {
            (void)entries.close();

            return 0, found_error;
        }

        total += (int64_t)found.size;
    }

    return total, entries.close();
}

int main(int argc, char **argv) {
    Args args = Args::make(argc, argv);
    Arg arg = {};

    if (!args.next(&arg)) {
        stderr.write_line("usage: total directory");

        return 2;
    }

    int64_t total, Error e = total_size(arg.text);

    if (e.failed()) {
        stderr.printf("Cannot add up: %s\n", error::message(e));

        return 1;
    }

    io::printf("%lld bytes\n", (long long)total);

    return 0;
}
```

```console
$ mkdir recipes
$ echo 'Flour, water, salt' > recipes/bread.txt
$ echo 'Eggs, flour, milk' > recipes/pancakes.txt
$ cove run total.cove recipes
37 bytes
$ cove run total.cove cakes
Cannot add up: No such file or directory
```

New:

- `fs::open_dir` begins a walk through a directory, and `entries.next(&entry)` gives one entry at a time, as `args.next(&arg)` gives words. The order is the system's own.
- An `fs::Entry` has a `name` and a `kind`. The kind tells a file, `fs::REGULAR`, from a directory, `fs::DIRECTORY`. `continue` skips what isn't a file.
- `entries.metadata(&entry)` tells about the entry without opening it; here its size. The size has a type that is never negative, so the cast makes it an `int64_t`.
- `entry.name` is a view that is good until the next `next`. Copy it to keep it. For the same reason, ask for the metadata before the next `next`.
- `entry.name` is only the name, `bread.txt`. To open the file, a program needs its **path**, `recipes/bread.txt`. `path::join`, from `std::path`, adds a name to a path, with a `/` between if there is none. The program doesn't need it, but the exercises do, so show a fragment:

    ```cove
    String path, Error e = String::from(dir);
    defer path.free();

    if (!e.failed()) {
        e = path::join(&path, entry.name);
    }
    ```

- A walk can fail halfway. Then `next` gives false, and `close()` tells why. So `return total, entries.close();` hands on either failure.

No "underneath" section. Exercises: print the name of each file with its size; go into the directories too, by calling `total_size` from itself, and leave the names alone that begin with a dot.

Links: [std::fs](docs/std/fs.md), [std::path](docs/std/path.md).

### 8. Tests and benchmarks

```console
$ cove init words
created project 'words'
$ cd words
```

```cove
// words.cove
import std::string { Str };
import std::text::ascii;
import std::types { size_t };

// Counts the words of a text. Any number of spaces may stand between two.
size_t count(Str text) {
    size_t words = 0;
    bool in_word = false;

    for (size_t i = 0; i < text.len; i++) {
        bool is_space = ascii::is_space(text[i]);

        if (!is_space && !in_word) {
            words++;
        }

        in_word = !is_space;
    }

    return words;
}
```

```cove
// words_test.cove
import std::bench;
import std::string { Str };
import std::test;
import std::types { size_t };
import words;

[[test]] void counts_the_words_of_a_sentence() {
    test::equal<size_t>(words::count("the cat sat"), 3);
}

[[test]] void counts_nothing_in_an_empty_text() {
    test::equal<size_t>(words::count(""), 0);
}

[[test]] void skips_extra_spaces() {
    test::equal<size_t>(words::count("  the  cat\n"), 2);
}

[[bench]] void count_a_sentence() {
    Str text = "the quick brown fox jumps over the lazy dog";
    bench::Bench bench = bench::start("count a sentence");

    for (size_t n = bench.next(); n > 0; n = bench.next()) {
        for (size_t i = 0; i < n; i++) {
            bench::keep(&text);
            size_t count = words::count(text);
            bench::keep(&count);
        }
    }
}
```

```console
$ cove test -j 1
ok   words_test::counts_the_words_of_a_sentence (2 ms)
ok   words_test::counts_nothing_in_an_empty_text (2 ms)
ok   words_test::skips_extra_spaces (2 ms)
3 passed, 0 failed, 0 skipped
```

New:

- A **test** is a function that runs a piece of the program and checks what it did. It stays with the program, so it checks again after every change. Tests live beside the code, in a file whose name ends in `_test.cove`, and only in a project. `cove run` leaves them out.
- `ascii::is_space` is true for spaces and newlines. `count` counts the places where a word begins.
- `[[test]]` marks a test. Its name says what should hold.
- `test::equal<size_t>(value, expected)` compares two values, and prints both when they differ. The type stands between `<` and `>`. `test::equal_text` compares texts, and `test::check` takes a condition.
- `-j 1` runs one test at a time, in order. Without it, several run at once, and their order can change. The time in parentheses differs from run to run.
- A test that fails. A simpler `count` adds one for each space: change `if (!is_space && !in_word)` to `if (is_space)`. In a `text` block:

    ```text
    FAIL words_test::counts_the_words_of_a_sentence (2 ms): a check failed
    source/words_test.cove:9: check failed: test::equal<size_t>(words::count("the cat sat"), 3);
           got: 2
      expected: 3
    ok   words_test::counts_nothing_in_an_empty_text (2 ms)
    FAIL words_test::skips_extra_spaces (2 ms): a check failed
    source/words_test.cove:17: check failed: test::equal<size_t>(words::count("  the  cat\n"), 2);
           got: 5
      expected: 2
    1 passed, 2 failed, 0 skipped
    ```

    Each test runs on its own, so one that fails, or crashes, does not stop the others. Read the line, then `got` and `expected`.
- What to test: the usual case, the empty one, and the one that nearly fooled you.
- A test file can use the `static` functions of a module, so `round_to_five` from Modules could have a test too.
- **Benchmarks**, a section of its own. A **benchmark** measures how long something takes. `cove test --bench` runs those, in the release build. In a `text` block, as the times differ:

    ```text
    $ cove test --bench
    ok   words_test::count_a_sentence (244 ms)
    count a sentence                19.76 ns/op  ±0.4%
    1 passed, 0 failed, 0 skipped
    ```

    One count takes about 20 **nanoseconds**, billionths of a second. The outer loop asks how many rounds to run, and the inner one runs them. `bench::keep` tells the compiler that the value may change, or is needed. Without it, the compiler would work out the answer once, and you would measure nothing. Copy the loop as it is, and change what stands between the two lines of `bench::keep`.
- Measure before you make something faster. Part 6 says more.

No "underneath" section. Exercises: write a test for a text of spaces only; move `parse_time` from [Errors](docs/book/errors.md) to a module of its own and test it, with the times that must fail as well.

Links: [Tests](docs/spec/7-8-tests.md), [std::test](docs/std/test.md), [std::bench](docs/std/bench.md).

### 9. A small grep

Its programs and `console` blocks stay as they are. [The new text](#the-new-text-of-a-small-grep) replaces what earlier chapters now teach.

---

## Sample chapter: `docs/book/errors.md`

Copy this text as it is. An earlier version passed `check_transcript` and `check_doc` with 449 words; this one uses `error::from_std`, so run both checks and count again (at most 480). Its links need the other pages to exist.

````markdown
# Errors

You have handled errors that `std` gave you. Your own functions can fail too, and should say so in the same way. This program works out how long a bus trip takes, and three of the four times it gets are wrong:

```cove
// bus.cove
import std::error { Error };
import std::fmt;
import std::io;
import std::string { Str };
import std::types { int64_t, size_t };

// Reads a time such as "7:45". Gives the minutes since midnight.
(int64_t, Error) parse_time(Str text) {
    Str before, Str after, bool has_colon = text.cut(":");

    if (!has_colon) {
        return 0, error::from_std(error::INVALID_TIME);
    }

    int64_t hour, Error hour_error = fmt::parse_int(before);

    if (hour_error.failed()) {
        return 0, hour_error;
    }

    int64_t minute, Error minute_error = fmt::parse_int(after);

    if (minute_error.failed()) {
        return 0, minute_error;
    }

    if (hour < 0 || hour > 23 || minute < 0 || minute > 59) {
        return 0, error::from_std(error::OUT_OF_RANGE);
    }

    return hour * 60 + minute, (Error){};
}

// Gives the minutes from one time to a later one on the same day.
(int64_t, Error) minutes_between(Str from, Str to) {
    int64_t start, Error start_error = parse_time(from);

    if (start_error.failed()) {
        return 0, start_error;
    }

    int64_t end, Error end_error = parse_time(to);

    return end - start, end_error;
}

int main() {
    Str arrivals[] = { "8:20", "8.20", "8:2o", "8:75" };

    for (size_t i = 0; i < 4; i++) {
        int64_t minutes, Error e = minutes_between("7:45", arrivals[i]);

        if (e.failed()) {
            io::printf("Trip %zu: %s\n", i + 1, error::message(e));
            continue;
        }

        io::printf("Trip %zu: %lld minutes\n", i + 1, (long long)minutes);
    }

    return 0;
}
```

```console
$ cove run bus.cove
Trip 1: 35 minutes
Trip 2: invalid date or time
Trip 3: invalid number
Trip 4: out of range
```

## Making an error

`std` has a list of codes for what can go wrong, and `error::from_std` makes an error from one of them. `parse_time` needs a colon in the text. If there is none, it returns this:

```cove
return 0, error::from_std(error::INVALID_TIME);
```

The caller must not use the first result when there is an error, so any number will do. By custom it is 0.

If all went well, the error is `(Error){}`. Its code is 0, and `failed()` is false.

[The list of codes](../api/std/error.md#STD) has a few more, such as `error::OUT_OF_RANGE`. A code brings its message along, which `error::message` gives you. The message knows nothing of your program, so print beside it what you were doing, as `Trip 2:` does here.

## Handing an error on

`parse_time` calls `fmt::parse_int`, which can fail as well. `parse_time` can't repair that, so it stops and returns the same error to its own caller. `minutes_between` does so too.

Its last line needs no test. It returns the error of the second time whether that failed or not. If it did, `end - start` is a useless number, but nobody may look at it.

## Deciding what to do

Only `main` knows what the times are for, so only `main` decides. Here it prints a message and goes on with the next trip. Another program might stop, or ask again. If `parse_time` printed the message itself, no caller could choose.

That is a good division for most programs: the functions at the bottom report, and the one at the top decides.

Sometimes the reason matters, and `e.is` tests for one. The system has a list of codes too, so you also say whose list you mean, here `error::STD`:

```cove
if (e.is(error::OUT_OF_RANGE, error::STD)) {
    io::write_line("There is no such time.");
}
```

## An error or a mistake?

An error is something that can happen to a program without a fault in it: a user types nonsense, or a file is missing. Return an `Error` for that.

A position past the end of a list is different. There, the program itself is wrong, and no caller could do anything sensible. So `std` stops the program and names the line.

## What happens underneath

An `Error` is 8 bytes, and returning one costs almost nothing. Nothing is written down or searched for when a function fails. The price is the `if` after each call, which you can see.

## Exercises

1. Let `minutes_between` fail when the second time is before the first.
2. Print the text that was wrong as well, as in `8.20: invalid date or time`.

[std::error](../std/error.md) says more, also how a library makes a list of codes of its own.

Next: [The command line](the-command-line.md)
````

---

## The new text of A small grep

Each entry replaces the text it names. The result has 611 words and passed both checks.

**The opening sentence and the quoted note under it:** becomes

````markdown
`grep` is a program that prints the lines of a file that hold a certain text. In this chapter you build a small one, `minigrep`, which puts Part 3 together: three files, a command line, errors, reading and tests.
````

**"### Modules", heading and text:** becomes

````markdown
### The module

`contains_ignore_case` is `static`, so only this file uses it, and it can change without a thought for the others.

`Match` and `Search` have fields of the types `Str` and `size_t`. Whoever uses them may need those names too, so the module passes them on with `export`, as [Modules](modules.md) explains.
````

**"### One line at a time", its text:** becomes

````markdown
`self.rest.cut("\n")` takes the first line off the text that is left. The third result says whether there was a newline, and `_` drops it.

`? :` picks how to compare. `line.contains` finds an exact match, and `contains_ignore_case` tries every position in the line, taking `A` and `a` as the same.
````

**"## Testing it", the text before the test file:** becomes

````markdown
The search needs no file, so it is easy to test. Save this as `source/search_test.cove`:
````

**"## Testing it", the text between the test file and its `console` block:** becomes

````markdown
`next` returns a `bool`, and `test::check` takes one. `test::require` does too, but ends the test when it fails. Use it when the lines after it make no sense otherwise: without a match, there is no line to look at.
````

**"## Testing it", the paragraph after the `console` block:** removed.

**"### The words of the command line" and "### Reading a file":** becomes

````markdown
### The words of the command line

`main` reads the options first, then the pattern. The rest are file names, which `search_files` goes through. It gets `&args`, a pointer, so it goes on where `main` stopped.

### Reading a file

`search_file` has two results, the number of matches and an `Error`. It doesn't print the error itself, as it can't know whether the program should go on. `search_files` decides that: it names the file that failed, and searches the others.

The `defer` stands before the test of the error, as in [Reading a whole file](reading-a-whole-file.md). So the text is freed at both `return`s.
````

**"### How it ends", its text:** becomes

````markdown
`minigrep` uses its exit status as `grep` does: 0 for a match, 1 for none and 2 for a problem. A script can then ask whether a file holds a word, without reading the output.
````

**"## Running it", the text before the `console` block:** becomes

````markdown
After the `--`, everything goes to the program. This looks for "search" in the program's own source, with line numbers and in capitals or not:
````

**Exercise 2:** becomes

````markdown
2. Let the program take a directory, and search every file in it. [Directories](directories.md) has what you need. `fs::metadata` tells you what kind of thing a path is.
3. Write a test for a pattern that is longer than the line.
````

**The last paragraph:** becomes

````markdown
The library's parts have their own pages: [std::cli](../std/cli.md), [std::fs](../std/fs.md), [std::error](../std/error.md), [std::string](../std/string.md), [std::text](../std/text.md) and [std::test](../std/test.md).
````

**At the end of the page,** a new paragraph:

````markdown
That is the end of Part 3. Part 4, which is not written yet, is about code that works for many types.
````

---

## Changes to other pages

| File | Now | Becomes |
| --- | --- | --- |
| `docs/book/a-to-do-list.md:228` | "Part 3 will show how to save them in a file." | "[Reading line by line](reading-line-by-line.md) has an exercise that saves them in a file." |
| `docs/book/a-to-do-list.md`, exercise 3 | "and find the leak with the longer command from [Finding memory mistakes](finding-memory-mistakes.md), without a file name. Add three tasks with texts of more than 22 letters, as the tool can miss one, and type `quit`." | "and find the leak as [Finding memory mistakes](finding-memory-mistakes.md) shows, without a file name. Add a task with a text of more than 22 letters, and type `quit`." |
| `docs/book/a-to-do-list.md:240` | "Part 3 is not finished yet. The next chapter that is ready is its program, and it explains what it needs on the way." and `Next: [A small grep](a-small-grep.md)` | "That is the end of Part 2. Part 3 is about programs in several files, which read and write files of their own." and `Next: [Modules](modules.md)` |
| `docs/book/text-that-grows.md:71` | "Part 3 will have a chapter on errors." | "[Errors](errors.md) says more about who decides." |
| `docs/book/finding-memory-mistakes.md`, the table's last row | "often missed; the command below finds more" | "often missed; the setting below helps" |
| `docs/book/finding-memory-mistakes.md`, "Finding a leak" | the first two paragraphs and the `text` block between them | the text below |
| `docs/profiling.md:74` | "It misses a block when an old copy of its pointer is still somewhere on the stack, so no report is no proof. `LSAN_OPTIONS=use_stacks=0 cove run --cflag -fsanitize=address` ignores the stack and finds those too, but it also reports" | "It misses a block when an old copy of its pointer is still somewhere on the stack or in a register, so no report is no proof. `LSAN_OPTIONS=use_stacks=0:use_registers=0 cove run --cflag -fsanitize=address` ignores both and finds those too, but it also reports" |
| `docs/book.md`, Part 3 | the heading with "(partly written)", the paragraph and the list of one | the heading `### Part 3: Larger programs` and a numbered list of the nine chapters, from 1 |

The new start of "Finding a leak"; its last paragraph, "To try it, …", stays:

````markdown
The option also reports memory that you never freed, but alone it misses many cases. A setting makes it look more closely. Type it once in your terminal, and then run the program as before:

```text
export LSAN_OPTIONS=use_stacks=0:use_registers=0
cove run --cflag -fsanitize=address greeting.cove
```

The setting holds until you close the terminal. With it, the tool found every leak that we put into the programs of this book. [Optimized code, debug builds and sanitizers](../profiling.md#optimized-code-debug-builds-and-sanitizers) explains what it does.
````

`mkdocs.yml` gets the eight new pages, in order, before `book/a-small-grep.md` under `Larger programs:`.

### The leak setting, tried

Tried on 2026-12-28 with the release `cove` of `feature/macro-item-count` and clang 20 on x86-64 Linux. The `free()` was taken out of each program, and each text was longer than 22 bytes.

| Program | The option alone | `use_stacks=0` | `use_stacks=0:use_registers=0` |
| --- | --- | --- | --- |
| `greeting.cove`, three runs | 2 of 3 runs | 3 of 3 | 3 of 3 |
| to-do list, 1 task | 0 of 1 leaks | 0 of 1 | 1 of 1 |
| to-do list, 2 tasks | 1 of 2 | 1 of 2 | 2 of 2 |
| to-do list, 3 tasks | 2 of 3 | 2 of 3 | 3 of 3 |
| to-do list, 5 tasks | 1 or 2 of 5 | 1 or 2 of 5 | 5 of 5 |
| `postcard`, `guests`, `prices`, `backwards`, `sorted` | not tried | not tried | every leak |

The to-do list gave the same with and without `quit`, but for the 5 tasks. The correct versions of all these programs, and of `number`, `diary`, `total` and `minigrep`, gave no report with the setting. `total` has changed since, so run it again.

---

## Ordered Implementation Steps

1. **`docs/book/errors.md`:** the sample text. Check: `make test ONLY='docs/book/errors.md*'` passes the build and the `:console` check.
2. **Chapters 1 and 3 to 5,** in order, each by its notes, with programs and `console` blocks as given. Check each page: `python3 tools/docs/prose_check.py docs/book/<page>.md` shows at most its cap, no paragraph over 150 words and no sentence over 40; `make test ONLY='docs/book/<page>.md*'` passes.
3. **Chapters 6 to 8,** in the same way. For each `text` block and each claim about a mistake, make the change by hand and see it happen.
4. **`docs/book/a-small-grep.md`,** by the list above. Check as in step 2.
5. **The other pages, the index and `mkdocs.yml`.** Check: `grep -rn 'Part 3 will\|Part 3 is not' docs/book` prints nothing, and `make docs` succeeds. It fails before this step, as pages link to pages not written yet.
6. **Solve every exercise once,** from the book alone. One that needs something the book has not shown gets a hint or goes. The to-do list's `save` and `load` were solved for this plan with what Part 3 teaches.
7. **First reading.** A fresh agent plays a reader who knows only Python. It gets the pages of Parts 1 to 3 and nothing else. It reads Part 3 in order and lists every term used before it is explained, every step it could not follow, every place too short to understand, and every claim it would misread. After Errors, Writing files and Reading a whole file it writes down, in its own words, who should print a message, why `close()` is tested, and why the list goes before the text. A wrong answer is a finding about the page.
8. **Fix what it found,** within the caps. Where a cap stands in the way, cut something less useful.
9. **Second reading,** by a new agent with the same brief that is not told of the first. Fix again.
10. **The notes,** as [Documentation Impact](#documentation-impact) lists them, and the final checks.

Commits: Modules to The command line; the four chapters on files and directories; tests; the `grep` page; the other pages with the index and the navigation; the leak setting; the notes. Fixes from the readings fold into the commit of their page.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Create | `docs/book/modules.md`, `errors.md`, `the-command-line.md`, `writing-files.md`, `reading-line-by-line.md`, `reading-a-whole-file.md`, `directories.md`, `tests-and-benchmarks.md` |
| Modify | `docs/book/a-small-grep.md`, `docs/book/a-to-do-list.md`, `docs/book/text-that-grows.md`, `docs/book/finding-memory-mistakes.md` |
| Modify | `docs/book.md`, `docs/profiling.md`, `mkdocs.yml` |
| Modify | `.agents/ssot/docs-writing.md`, `.agents/ssot/README.md` |

---

## Verification

- `make test ONLY='docs/book* site'` passes: each program builds with `-Werror -Wall -Wextra`, and each `console` block prints what the page shows.
- `python3 tools/docs/prose_check.py docs/book/<the eight new pages>` adds up to at most 3,730 words, and each page is within its cap.
- This prints nothing for the new pages:

    ```sh
    awk '/^ *```/{c=!c;next} c&&length>80{print FILENAME": "FNR}' docs/book/*.md
    ```

    Three kinds of line may remain: those of the older pages, the `check failed` lines of Tests and benchmarks, and the programs of A small grep.
- `git diff --stat <base> -- src lib tests` prints nothing.
- By eye, with `make docs-serve`: the index, Modules, and Tests and benchmarks.

A stack that changes nothing under `src/` needs no `make test-checked`.

---

## Documentation Impact

- **`.agents/ssot/docs-writing.md`:** under Plan choices, those of this plan: the nine chapters and their caps, two chapters for reading, one page for tests and benchmarks, a written file closed with a test and a read one with `defer`, codes of one's own only as a link, the leak setting typed with `export`. The awkward spots below go nowhere until the user has judged them.
- **`.agents/ssot/README.md`:** the file's line says that Part 3 is written.
- `README.md`, `CLAUDE.md`, `WRITING.md` and `tests/CLAUDE.md` name the book as a whole and stay as they are.

---

## Potential Challenges

- **`console` blocks run with an empty input,** in one new directory per page. A page makes the files it reads, with `printf … >` or `echo … >`.
- **A failing test can't stand in a `console` block,** as the check hides a test's time only at the end of a line. It is a `text` block.
- **A benchmark that measures nothing.** Without the first `bench::keep(&text)`, the compiler works out the count beforehand, and the result was 0.42 ns.
- **`static` has two meanings.** Modules names both, and links to Methods.

## Critical Files

- [plans/implemented/book-of-cove-pilot.md](plans/implemented/book-of-cove-pilot.md) and [plans/implemented/book-data-and-memory.md](plans/implemented/book-data-and-memory.md), with their Implementation Notes.
- [docs/book/reading-input.md](docs/book/reading-input.md), [docs/book/lists.md](docs/book/lists.md) and [docs/book/a-to-do-list.md](docs/book/a-to-do-list.md): the voice, and what Part 3 builds on.
- [WRITING.md](WRITING.md) and [docs/conventions.md](docs/conventions.md).
- [tests/run.sh](tests/run.sh): `check_doc` and `check_transcript`.
- [docs/std/error.md](docs/std/error.md), [docs/std/cli.md](docs/std/cli.md), [docs/std/io.md](docs/std/io.md), [docs/std/fs.md](docs/std/fs.md), [docs/std/test.md](docs/std/test.md), [docs/std/bench.md](docs/std/bench.md): the facts.

## Non-Goals

- **Traits, generics, maps and choosing a container.** Part 4.
- **Processes, threads, time and the network.** Part 5.
- **C headers, `pkg` and profiling.** Part 6.
- **Mocks, `expect_abort` and debugging a test.** [std::test](docs/std/test.md) has them.
- **A second to-do list on a page.** Saving it is an exercise, as the program would be shown again for some forty new lines.
- **Fixing the awkward spots.** The addendum lists them.
- **Making the wide lines of the `grep` programs narrower.**

## Addendum: Awkward spots found

1. **Reading lines of any length has no simple form.** `read_line(buffer)` cuts a long line in pieces, in `number.cove` as in the to-do list. Proposal: a `File` method that reads one whole line into a `String` and uses it again for the next.
2. **`sort::sort(lines)` with a list says `cannot infer type parameter 'T' of 'sort'`,** and does not mention `lines[:]`. Proposal: a note that names the slice, as for other calls with a `List`.
3. **Handing an error on takes four lines each time.** `bus.cove` has four such places. It is the price of errors that can be seen, and Part 2's list named it too. No proposal: a short form would be a language decision.

## Implementation Notes

- **`close()` is not the one test that matters.** The plan says that `close()` tells of a write that failed. It does so only while the text fits in the stream's buffer, 4,096 bytes in the trial. Written to `/dev/full`, a text of 4,096 bytes and its newline failed at the write, and `close()` returned success; so did 129 lines of 32 bytes. `File::close` returns what `fclose` returns, and that forgets an earlier failure. So Writing files says that a write in a longer file needs a test too, and shows one. `diary.cove` stays as planned, since it writes one line and closes. The exercise of Reading a whole file asks for a test of each write.
- **`search_test.cove` imports `size_t`.** The plan keeps the `grep` programs as they were. The file wrote `size_t` without an import, which works because `std::test` passes the C name on, but by the book's own rules it should not build. One reader was stopped there, and the other guessed. The import is shorter than the explanation.
- **The sample chapter changed in five places** after the readings: the four times of arrival, why the message goes to the normal output, "return the error" instead of "report", "the caller must not use it", and a sentence about what does not happen underneath, which said nothing to a reader without exceptions in mind.
- **Modules names `enum { STEP = 5 };`** as the way to share a whole number, as `constexpr` cannot, and `io::Error` instead of `fs::Error`, which the reader has not met.
- **`main.cove` can write `Str` without importing `std::string`,** as `io::Str`. So Modules says that it needs an import of its own, not which one.
- **The path fragment of Directories calls its error `path_error`,** as the exercise puts it into a function that has an `e`.

## Notes

[^own-domain]: A list of one's own needs a number picked at random for the domain, an `enum` with a type, and a `message` function that falls back on `std`'s. That is three new things for a program that no other code uses.
