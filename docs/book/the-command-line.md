# The command line

A program can get its input from the words you type after its name when you start it. This one repeats words, as many times as you ask:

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

## Words for the program

Everything after the file's name goes to your program. An option for `cove` itself, such as `--cflag`, stands before the file's name.

In a project there is no file name to mark the place. A lone `--` does it instead: `cove run -- -n 2 hip`.

## Taking the words

`main` can take two parameters. `int argc` is how many words there are, the program's own name included, and `char **argv` is where they are. You only hand both to `Args::make`, which makes a value that goes through the words after the name.

`args.next(&arg)` puts the next word in `arg`. It returns false when there are no more, so the loop ends. It gets a pointer because it changes `arg`, which then has two fields to look at:

- `arg.text` is the word, a `Str`.
- `arg.is_option` is true for a word such as `-n`, which starts with `-` and goes on after it. An **option** changes how the program works.

The program goes through the words from left to right, so `-n` counts only for the words after it.

## An option with a value

`-n` needs a number after it. `args.value()` takes the next word as that value, so the loop doesn't see it again. Its second result says whether there was a word. The program drops that with `_`, since a missing value gives an empty text, which is no number either.

The words are always text, also `2`. `fmt::parse_int` turns the value into a number, and fails for `many`, as it does for an answer from the keyboard.

## Telling the caller how it went

`usage` prints how to use the program, on `stderr` since it is a message about a problem. It also returns 2, so `return usage();` prints the message and ends the program with that number.

The number that `main` returns is the program's **exit status**. The terminal and other programs can read it. 0 means that all went well, and anything else that it didn't. Many programs use 2 when the command line was wrong.

The terminal keeps the exit status of the last command, and `echo $?` prints it. The `;` lets you write two commands on one line.

## Exercises

1. Add an option `-u`, which prints the words in capitals. `ascii::to_upper` from `std::text::ascii` works on one `char`, and `%c` in `io::printf` prints one.
2. Print the usage when there is no word to repeat.

A larger program can declare its options in an array instead, and let `std::cli::parser` read them and print the help.

[std::cli](../std/cli.md) lists what else `Args` can do.

Next: [Writing files](writing-files.md)
