# A small grep

`grep` is a program that prints the lines of a file that hold a certain text. In this chapter you build a small one, `minigrep`, in three files.

> The program uses ideas that Parts 2 and 3 will explain in full. You get the short version of each here, enough to follow the code.

```console
$ cove init minigrep
created project 'minigrep'
$ cd minigrep
```

## The search

The first file finds the lines. It knows nothing of files or the command line. Save it as `source/search.cove`:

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

### Modules

Each `.cove` file is a **module**, and other files can import it. Another file of this project writes `import search;`, as it writes `import std::io;`. The word `static` keeps a function inside its own module, so `contains_ignore_case` can be changed without a thought for other files.

An import works only in the file that writes it. `export { Str, size_t };` passes two of the imported names on, so another file can write `search::Str`. This program would work without the line. It is there because the types below are made of `Str` and `size_t`, and whoever uses them may need those names too.

### Structs and methods

A `struct` groups several values under one name. A `Match` is a line and its number, and each part, called a **field**, is reached with a `.`, as in `match.number`.

`impl Search` gives the type `Search` a method, `next`. Inside a method, `self` is the value that it was called on. In `search.next(…)`, `self` is `search`, so `self.number++` changes the number in `search`.

### Pointers

A function gets copies of the values it is given, so it can't change the caller's variable. `next` has to, as it hands back a match. So it asks for the place where the variable lives. Such a place is a **pointer**.

`Match *match` is a pointer to a `Match`. The caller writes `&match` to give the place of its variable `match`. When `next` then writes to `match.line`, the caller's variable changes.

`self` is a pointer too, which Cove passes for you. That is why a method can change the value that it was called on.

### One line at a time

`self.rest.cut("\n")` splits the text at the first newline. It has three results: the part before, the part after, and whether there was a newline. The program doesn't need the last one, and `_` drops it.

`a ? b : c` picks one of two values: `b` when `a` is true, else `c`. Here it picks how to compare. `line.contains` finds an exact match, and `contains_ignore_case` tries every position in the line, taking `A` and `a` as the same.

## Testing it

A **test** is a function that runs a piece of the program and checks what it did. Tests live in a file whose name ends in `_test.cove`. Save this as `source/search_test.cove`:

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

`[[test]]` marks each function that is a test. There are two kinds of check:

- `test::check` notes a failure and goes on. `test::equal` and `test::equal_text` do the same, and print both values when they differ. The `<size_t>` in `test::equal<size_t>` is the type of the values it compares.
- `test::require` ends the test when it fails. Use it when the lines after it make no sense otherwise: without a match, there is no line to look at.

`{ .rest = "Red", .pattern = "red" }` fills in the fields of a struct by name. A field that you leave out becomes zero, or `false` for a `bool`. `{}` leaves out all of them.

`cove test` finds the tests and runs them:

```console
$ cove test -j 1
ok   search_test::finds_the_lines_that_hold_the_pattern (1 ms)
ok   search_test::ignores_case_only_when_asked (1 ms)
ok   search_test::finds_nothing_in_an_empty_text (1 ms)
3 passed, 0 failed, 0 skipped
```

Each test runs on its own, so one that fails does not stop the others. The number in parentheses is the time it took. By default, `cove` runs several at once and prints each as it ends, so their order can change. `-j 1` runs one at a time, in order.

## The program

Now replace `source/main.cove`:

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

### The words of the command line

`main` can take the words of the command line. `int argc` is how many there are, the program's own name included, and `char **argv` is where they are. You don't have to handle them yourself, as `Args` walks through those after the name. Each call of `args.next(&arg)` puts the next word in `arg`, and gives false when there are no more. `arg.is_option` is true for a word such as `-i`.

`main` reads the options first, then the pattern. The rest are file names, which `search_files` goes through. It gets `&args`, a pointer, so it goes on where `main` stopped.

### Reading a file

`fs::read_file` reads a whole file. It returns a `String`, a text that owns its memory, where a `Str` only looks at a text that is somewhere else. `text.as_str()` gives a `Str` of it.

Memory that a `String` owns has to be given back when you're done with it. Cove doesn't do it for you, and a program that forgets uses more and more. `defer text.free();` gives it back. `defer` puts off a statement until the program leaves the braces that it stands in, whichever way it leaves. Here those are the braces of the whole function, so you write it once, next to the line that got the memory, and both `return`s are covered. If the file couldn't be read, `text` is empty, and freeing an empty `String` does no harm.

`search_file` has two results of its own, so their types stand in parentheses, and `return` gives two values. `(Error){}` is an `Error` with every field zero, which means that all went well.

### How it ends

The number that `main` returns is the program's **exit status**. Other programs and scripts can read it. `minigrep` does as `grep` does: 0 for a match, 1 for none and 2 for a problem. A file that can't be read is a problem, but the other files are still searched.

## Running it

Words after `cove run` could be meant for `cove` or for your program. A lone `--` settles it: everything after it goes to the program. This looks for "search" in the program's own source, with line numbers and in capitals or not:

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

## What happens underneath

The file is read into memory once. After that, no line is copied. `rest`, `line` and `match.line` are all `Str`s, views of the one `String`. That makes the search fast, and it needs little memory beyond the file itself.

It also means that the views are good only as long as the `String` is. If the program freed the text first and printed a match after, it would read memory that is no longer its own. Cove doesn't catch that. Here `defer` takes care of it: the text is freed when `search_file` ends, after the last line is printed.

## Exercises

1. Add an option `-c`, which prints only the number of matches in each file.
2. This one is harder, as you need to look things up. Let the program take a directory and search every file in it. [std::fs](../std/fs.md) lists a directory's files, and [std::path](../std/path.md) joins a directory and a name into a path.

The exact rules are in the specification, under [Modules](../spec/2-modules.md) and [Tests](../spec/7-8-tests.md). The library's parts have their own pages: [std::cli](../std/cli.md), [std::fs](../std/fs.md), [std::error](../std/error.md), [std::string](../std/string.md), [std::text](../std/text.md) and [std::test](../std/test.md).
