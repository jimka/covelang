# std::cli

[The standard library](README.md)

`std::cli` gives a program its command-line arguments one at a time. `Args` walks `main`'s arguments, and
`args.next(&arg)` gives each one as an `Arg`: its text as a `Str`, whether it is an option, and its index in `argv`.
`value()` takes an option's value, and `rest()` takes the arguments left. The program decides which options exist, in
its own `if` chain, and words its own messages.

[The `std::cli` reference](../api/std/cli.md) gives each declaration with its cost.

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
        } else if (arg.text.equals("--")) {
            continue;    // the options end: the next argument is the program, even one that starts with '-'
        } else if (arg.text.equals("--quiet")) {
            quiet = true;
        } else if (arg.text.equals("-n")) {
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

## What the program keeps

`std::cli` holds no list of options and writes no text. These stay the program's:

- **Messages.** The program words each one, so it can name the option and what it means: `'-n' needs a positive
  number`. `std::cli`'s one failure, a missing value, is the `false` of `value()`, not an `Error`.
- **Help text.** The program prints its own usage, since only the program knows its options.
- **Numbers.** `fmt::parse_int` and `fmt::parse_uint` of [std::fmt](fmt.md) read a value as a number, and report text
  that is no number.
- **No option table.** A program's `if` chain already says which options take a value, by calling `value()`, so a
  table would say it twice.
- **No clustered short options.** Clustering would read `-Werror` as six one-letter options.
- **No attached values or `--name=value`.** Every value is a separate argument; a program that wants `--name=value`
  splits `arg.text` with `Str::cut("=")`.
