# A small grep

`grep` is a program that prints the lines of a file that hold a certain text. In this chapter you build a small one, `minigrep`, which puts Part 3 together: three files, a command line, errors, reading and tests.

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
        if (ascii::equals_ignore_case(line[start:start + pattern.len], pattern)) {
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

### The module

`contains_ignore_case` is `static`, so only this file uses it, and it can change without a thought for the others.

`Match` and `Search` have fields of the types `Str` and `size_t`. Whoever uses them may need those names too, so the module passes them on with `export`, as [Modules](modules.md) explains. This program would work without that line.

### The search as a struct

A `Search` remembers where the search has come to: `rest` is the text that is left, and `number` the last line it looked at. So each call of `next` goes on from there.

`next` is a [method](methods.md) with two things to hand back. It writes the match through the [pointer](pointers.md) `match`, and returns whether there was one.

### One line at a time

`self.rest.cut("\n")` takes the first line off the text that is left. The third result says whether there was a newline, and `_` drops it.

`? :` picks how to compare. `line.contains` finds an exact match, and `contains_ignore_case` tries every position in the line, taking `A` and `a` as the same.

## Testing it

The search needs no file, so it is easy to test. Save this as `source/search_test.cove`:

```cove
// search_test.cove
import search { Match, Search };
import std::test;
import std::types { size_t };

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

`next` returns a `bool`, and `test::check` takes one. `test::require` does too, but ends the test when it fails. Use it when the next lines need the result: without a match, there is no line to look at.

```console
$ cove test -j 1
ok   search_test::finds_the_lines_that_hold_the_pattern (1 ms)
ok   search_test::ignores_case_only_when_asked (1 ms)
ok   search_test::finds_nothing_in_an_empty_text (1 ms)
3 passed, 0 failed, 0 skipped
```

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

`main` reads the options first, then the pattern. The rest are file names, which `search_files` goes through. It gets `&args`, a pointer, so it goes on where `main` stopped.

### Reading a file

`search_file` has two results, the number of matches and an `Error`. It doesn't print the error itself, as it can't know whether the program should go on. `search_files` decides that: it names the file that failed, and searches the others. The number is 0 after a failure, so it can be added before the test.

The `defer` stands before the test of the error, as in [Reading a whole file](reading-a-whole-file.md). So the text is freed at both `return`s.

### How it ends

`minigrep` uses its exit status as `grep` does: 0 for a match, 1 for none and 2 for a problem. Another program can then ask whether a file holds a word.

## Running it

After the `--`, everything goes to the program. This looks for "search" in the program's own source, with line numbers and in capitals or not:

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

The file is read into memory once. After that, no line is copied. `rest`, `line` and `match.line` are all `Str`s, views of the one `String`. That makes the search fast, and saves memory.

It also means that the views are good only as long as the `String` is. If the program freed the text first and printed a match after, it would read memory that is no longer its own. Cove doesn't catch that. Here `defer` takes care of it: the text is freed when `search_file` ends, after the last line is printed.

## Exercises

1. Add an option `-c`, which prints only the number of matches in each file.
2. Let the program take a directory, and search every file in it. [Directories](directories.md) has what you need. `fs::metadata(path)` gives you an `fs::Metadata` and an `Error` for any path, and the field `kind` says whether that is a directory.
3. Write a test for a pattern that is longer than the line.

The library's parts have their own pages: [std::cli](../std/cli.md), [std::fs](../std/fs.md), [std::error](../std/error.md), [std::string](../std/string.md), [std::text](../std/text.md) and [std::test](../std/test.md).

That is the end of Part 3. Part 4 is about code that works for many types.

Next: [Comparing your own types](comparing-your-own-types.md)
