# std::cli

[The standard library](README.md)

`std::cli` gives a program its command-line arguments one at a time. `Args` walks `main`'s arguments, and
`args.next(&arg)` gives each one as an `Arg`: its text as a `Str`, whether it is an option, and its index in `argv`.
`value()` takes an option's value, and `rest()` takes the arguments left. The program decides which options exist, in
its own `if` chain, and words its own messages.

[`std::cli::parser`](#stdcliparser) is a module of its own on top of it. A program declares its options and arguments in
an array, and `Parser` stores the values, words the messages and prints the help. Which to choose:

- `Args` for one or two options, or for rules of the program's own.
- `Parser` for the rest: several options, subcommands or a help text.

The references of [`std::cli`](../api/std/cli.md) and [`std::cli::parser`](../api/std/cli/parser.md) give each
declaration with its cost.

```cove
// launch.cove
import std::io;
import std::fmt;
import std::cli { Args, Arg, Str, Slice };

/**
 * Reports a misuse of the command line on the standard error.
 *
 * Parameters:
 * - `before`: the message's text before `text`.
 * - `text`: the argument or value the message quotes.
 * - `after`: the message's text after it.
 *
 * Returns:
 * - `int`: 2, the exit status for misuse that getopt-based tools give.
 */
static int misuse(const char *before, Str text, const char *after) {
    stderr.printf("launch: %s%.*s%s\n", before, (int)text.len, text.data, after);

    return 2;
}

int main(int argc, char **argv) {
    Args args = Args::make(argc, argv);
    Arg arg;
    bool quiet = false;
    int64_t times = 1;

    while (args.next(&arg)) {
        if (!arg.is_option) {
            Slice<char *> rest = args.rest();    // the program's own arguments, options or not

            if (!quiet) {
                io::printf("%.*s with %zu arguments, %lld times\n", (int)arg.text.len, arg.text.data, rest.len,
                           (long long)times);
            }

            return 0;
        } else if (arg.text == "--") {
            continue;    // the options end: the next argument is the program, even one that starts with '-'
        } else if (arg.text == "--quiet") {
            quiet = true;
        } else if (arg.text == "-n") {
            Str value, bool given = args.value();

            if (!given) {
                return misuse("option '", arg.text, "' needs a value");
            }

            int64_t n, fmt::Error e = fmt::parse_int(value);

            if (e.failed() || n < 1) {
                return misuse("'-n' needs a positive number, not '", value, "'");
            }

            times = n;
        } else {
            return misuse("unknown option '", arg.text, "'");
        }
    }

    stderr.write_line("launch: needs a program to run");

    return 2;
}
```

`launch -n 3 make -j 4 all` prints `make with 3 arguments, 3 times`. `launch -n` prints
`launch: option '-n' needs a value` on the standard error and exits with 2.

## Options and other arguments

An argument is an option when it starts with `-`, is longer than that one byte, and no `--` has come before it.
`arg.text` is the whole argument, dashes included: `--release`, `-j` and `-Werror` are each one option. A lone `-` is
no option, so a program can read it as a file name, often the standard input. `arg.index` is the argument's index in
`argv`, 1 for the first after the program's name.

| Arguments after the program's name | `next()` gives, in order (`text`, `is_option`, `index`) |
|---|---|
| `build --release -j 4 main.cove`, with `value()` called after `-j` | `build` no 1; `--release` yes 2; `-j` yes 3 (value `4`); `main.cove` no 5 |
| `-Werror - ""` | `-Werror` yes 1; `-` no 2; the empty argument no 3 |
| `-- -v --` | `--` yes 1; `-v` no 2; `--` no 3 |

`Args::make(argc, argv)` takes `main`'s parameters as they are and skips `argv[0]`, the program's name. An `argc` of 0
walks nothing, and so does the zero `Args`, `{}`. An `Arg`'s text points into `argv`, so it stays valid as long as
`argv` does: the whole run, for `main`'s.

## Values

`value()` takes the next argument as the value of the option that `next()` just gave. It takes the argument whatever
it holds: `-O2`, `--` or an empty argument. Taking `--` this way does not end the options.

`value()` returns the value and true. With no argument left, it returns an empty `Str` and false, and the program
writes its own message, such as `option '-n' needs a value` in the example.

| Arguments | Calls | Results |
|---|---|---|
| `--cflag -O2 --cflag -- -v` | `next`, `value`, `next`, `value`, `next` | `--cflag`; `-O2` true; `--cflag`; `--` true; `-v`, still an option |
| `-j` | `next`, `value`, `next` | `-j`; empty and false; false |

## The end of the options

`next()` gives `--` like any option, with `is_option` true. Every argument after it is no option. The program decides
what `--` means: it can skip it, as the example does, or take the arguments after it with `rest()`. Since `--` is
given, a program can tell `build -- x` from `build x`.

`rest()` returns the arguments not yet walked, options or not, as a `Slice<char *>` that points into `argv`. It ends
the walk, so `next()` then returns false. With nothing left, it returns an empty slice with a null `data`. This is how
a program passes everything after a file name on to another program, as `cove run FILE args` does: with
`run tool.cove -v -- x`, after `next()` gives `tool.cove`, `rest()` holds `-v`, `--` and `x`.

To run what `rest()` gives with [`os::run`](os.md), append it to a `List<Str>`:
`Error e = command.extend_args(args.rest());`. The `Str`s still point into `argv`. `extend_args` is a method that
`std::cli` adds to `List<Str>`. It also takes the slice that `Item::rest` sets, as `repeat.cove`
[below](#stdcliparser) shows.

## What the program keeps

`Args` holds no list of options and writes no text, unlike [`Parser`](#stdcliparser). With `Args`, these stay the
program's:

- **Messages.** The program words each one, so it can name the option and what it means: `'-n' needs a positive
  number`. `Args`'s one failure, a missing value, is the `false` of `value()`, not an `Error`.
- **Help text.** The program prints its own usage, since only the program knows its options. `Parser` writes it from
  the declarations ([Messages and help](#messages-and-help)).
- **Numbers.** `fmt::parse_int` and `fmt::parse_uint` of [std::fmt](fmt.md) read a value as a number, and report text
  that is no number.
- **No option table.** A program's `if` chain already says which options take a value, by calling `value()`, so a
  table would say it twice. A program that wants a table declares [items](#kinds-of-items).
- **No clustered short options.** Clustering would read `-Werror` as six one-letter options.
- **No attached values or `--name=value`.** Every value is a separate argument; a program that wants `--name=value`
  splits `arg.text` with `Str::cut("=")`. `Parser` accepts it.

## std::cli::parser

`std::cli::parser` reads a command line that the program declares. The program fills an array of `Item`s. Each names
an option or an argument and points to the variable it sets. `Parser`'s `parse` takes `main`'s parameters. It returns
an exit status and whether to go on.

```cove
// repeat.cove
import std::cli;
import std::cli::parser { Error, Item, Parser, Slice, Str };
import std::io;
import std::list { List };
import std::os;
import std::types { int64_t };

int main(int argc, char **argv) {
    bool quiet = false;
    int64_t times = 1;
    Slice<char *> program = {};
    Item items[] = {
        Item::option("-n --times", &times, .value = "N", .help = "how many times to run it"),
        Item::flag("-q --quiet", &quiet, .help = "print only the program's output"),
        Item::rest("program", &program, .help = "the program and its arguments", .required = true),
    };
    Parser repeat = { .name = "repeat", .about = "Runs a program several times.", .items = items };
    int status, bool run = repeat.parse(argc, argv);

    if (!run) {
        return status;
    }

    List<Str> command = {};
    defer command.free();
    Error e = command.extend_args(program);

    for (int64_t i = 1; i <= times && !e.failed(); i++) {
        if (!quiet) {
            io::printf("run %lld\n", (long long)i);
        }

        _, e = os::run(command[:]);    // how the program ended does not matter here
    }

    if (e.failed()) {
        stderr.printf("repeat: %s: %s\n", program[0], e.message());

        return 1;
    }

    return 0;
}
```

`repeat -n 3 make -j 4 all` runs `make -j 4 all` three times, and prints `run 1`, `run 2` and `run 3` before the runs.
`repeat --help` prints this:

```text
usage: repeat [options] <program>...

Runs a program several times.

arguments:
  program           the program and its arguments

options:
  -n, --times N     how many times to run it
  -q, --quiet       print only the program's output
  -h, --help        print this help
```

The array and the variables belong to the program, so there is no limit on their number and nothing to free. The array
must not be `const`, since `parse` notes in each item whether it was given. `parse` borrows the texts and the
variables until it returns. A `Str` that it stores points into `argv`.

### Kinds of items

| Function | Declares | Sets |
|---|---|---|
| `Item::command` | a subcommand | `Parser`'s `command`, to its name |
| `Item::flag` | an option without a value | a `bool`, to true |
| `Item::option` | an option with a value | a variable |
| `Item::repeated` | an option that may be given many times | a `List`, to which each value is appended |
| `Item::positional` | one argument that is no option, required unless `.required = false` | a variable |
| `Item::positionals` | one or more such arguments, or none with `.required = false` | a `List`, likewise |
| `Item::rest` | everything left, options included | a `Slice<char *>` into `argv` |

A list belongs to the program, which chooses its allocator and frees it. Several names of an option are one text with
spaces between them, `"-n --times"`, and so are several commands and choices. The arguments fill the positionals in the
order of the array, with options between them where the user likes. So `positionals` and `rest` come last.

An option's value is the next argument, whatever it holds: `-n -5` gives -5. A name with two dashes also takes it after
an equals sign, `--times=3`. A name with one dash is never split, so `-Werror` is one option, and `-n3` and `-n=3` are
none.

### Values and choices

A variable is a `Str`, an `int`, an `int64_t`, a `size_t`, a `double`, or a struct of the program's that implements the
trait `Value`. Its value before `parse` is the default. Of an option given twice, the last value stays.

`Value` has one function, `Error read(Str text)`, which stores the value or returns why it cannot. A message then
quotes the `Error`'s text. `.needs` words the message instead:

| Declared with | `-n many` reports |
|---|---|
| `.needs = "a number above 0"` | `'-n' needs a number above 0, not 'many'` |
| no `.needs` | `'-n' cannot take 'many': invalid number` |

Declare `.needs` for a type whose `read` returns codes of the program's own domain, since those have no text.

`.choices = "strict transitive"` takes only those words. An enum cannot implement `Value`, so a choice is read into a
`Str`, which the program compares.

### Subcommands

A program with `command` items takes its first argument that is no option as the command. `.commands` ties an item to
the commands it names. An item without it belongs to all of them:

```cove
// tool.cove
import std::io;
import std::cli::parser { Item, Parser };

int main(int argc, char **argv) {
    bool quiet = false;
    bool release = false;
    Item items[] = {
        Item::command("build", "compile the program"),
        Item::command("clean", "remove what build wrote"),
        Item::flag("--quiet", &quiet, "print nothing"),
        Item::flag("--release", &release, "optimize", .commands = "build"),
    };
    Parser tool = { .name = "tool", .about = "Builds programs.", .items = items };
    int status, bool run = tool.parse(argc, argv);

    if (!run) {
        return status;
    }

    if (quiet) {
        return 0;
    }

    if (tool.command == "clean") {
        io::write_line("cleaning");
    } else {
        io::write_line(release ? "building, optimized" : "building");
    }

    return 0;
}
```

| Command line | Result |
|---|---|
| `tool build --release` | `tool.command` is `build`, and `release` is true |
| `tool --quiet build` | the same command; `--quiet` belongs to all, so it may come first |
| `tool clean --release`, `tool --release build` | `'--release' belongs to: build` |
| `tool` | `'command' is missing` |

Two commands may declare an option of the same name, each with its own variable.

### The rest and `--`

`rest` is for a program that passes arguments on to another. It starts at the first argument that is no option and that
no positional before it takes. When a positional before it has just been filled, it starts directly after. From there
on, options belong to the other program.

`--` ends the options. If the command has a `rest`, `--` also ends the positionals: after it, each one that is
required and has no argument yet takes one, and the rest starts:

| Declared | Arguments | Result |
|---|---|---|
| `[file] [arguments]...` | `a.cove -v -- x` | `file` is `a.cove`; the rest is `-v`, `--` and `x` |
| `[file] [arguments]...` | `-- a b` | `file` keeps its default; the rest is `a` and `b` |
| `<file> [arguments]...` | `-- -tool x` | `file` is `-tool`; the rest is `x` |
| `<files>... [command]...` | `a b -- make -j` | `files` are `a` and `b`; the rest is `make` and `-j` |

### Messages and help

`parse` stops at the first problem and never ends the process:

| Outcome | Prints | Returns |
|---|---|---|
| a good command line | nothing | `0, true` |
| `--help` or `-h` | the help, on the standard output | `0, false` |
| a misuse | the message, on the standard error | `2, false` |
| a list that cannot grow | the message, on the standard error | `1, false` |

A message names the program and the argument. For a misuse, a second line points to the help:

```text
tool: '-j' cannot take 'x': invalid number
try 'tool build --help'
```

`--help` after a command prints that command's help. `-h` does the same, unless the program declares a `-h` of its own.

A mistake in the declarations, such as a name declared twice, stops a debug build: a line on the standard error names
the item, and an `assert` fails.

### What it leaves out

- Clustered short options, `-xvf` for `-x -v -f`.
- Subcommands below subcommands, such as `git remote add`.
- Shortened long options, `--rel` for `--release`.
- Rules between options, such as two that exclude each other. The program checks them after `parse`.
- A `--version`. A program that takes a required argument or a command tests `argv[1]` for it before `parse`.
- Defaults in the help. The program writes them into its own text: `"how many lines (default: 10)"`.

