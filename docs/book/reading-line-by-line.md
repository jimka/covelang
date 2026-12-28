# Reading line by line

You read a file as you read the keyboard, one line at a time. This program prints a file with a number in front of each line:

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

The `>` puts what `printf` prints into a file instead of the terminal, and replaces what the file held. The last command misspells the name, and the message comes from the system.

## One line after another

`file.read_line(buffer)` works as `stdin.read_line(buffer)` does in [Reading input](reading-input.md), since `stdin` is an open file too.

Each call gives the next line, with its newline. That is why `io::write` prints it here, which adds none. An empty line in the file still holds its newline, so its length is 1. A length of 0 means that the file has ended.

The loop has one way out, for two reasons: reading failed, or the file ended. At the end of the file, `read_error` says that all went well. So `return read_error;` is right for both.

A line longer than the buffer comes in pieces, and this program would give each piece a number.

## Closing with defer

In [Writing files](writing-files.md), the program tested the close, since a text could get lost there. This program only reads, so a failed close loses nothing. It closes the file with `defer`, whichever way the function ends, and `(void)` says that it drops the result on purpose.

The `defer` stands after the test of the error. If opening failed, `file` is null, and there is nothing to close. For a `String` you can write it before the test, because freeing an empty `String` does nothing.

## When there is no file

A missing file is not always a problem. The first time a program runs, the file that it keeps its data in isn't there yet. `is_not_found` tests for that:

```cove
if (e.is_not_found()) {
    io::write_line("Nothing written yet.");
}
```

## What happens underneath

The file can be larger than the computer's memory. The program holds one line of it at a time, and a small part that the open file has read ahead.

## Exercises

1. Print the empty lines without a number, and don't count them.
2. Let [the to-do list](a-to-do-list.md) keep its tasks. Write `save`, which writes each task on a line of its own, with an `x` or a `-` in front. Then write `load`, which reads them back. Call `load` when the program starts, and `save` at `quit`. What should `load` do the first time, when there is no file?

[std::io](../std/io.md) lists what else you can read from a file.

Next: [Reading a whole file](reading-a-whole-file.md)
