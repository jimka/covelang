# Reading input

When a program asks a question, any answer can come back. This one asks for your age, and copes with an answer that isn't a number:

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
    Str line, Error read_error = stdin.read_line_slice(buffer);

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

`echo 41 |` types the answer for you, so that you can try the program again quickly. Run `cove run birthday.cove` on its own as well, and type an answer.

Two things about the imports. After `import std::text::ascii;` you write only the last name, as in `ascii::trim`. And `import std::error { Error };` gives you both `Error` as it is and the module's other names, such as `error::message`.

## Reading a line

`stdin` is what the user types. It comes with `std::io`, but needs no `io::` in front. `read_line_slice` reads one line of it, and needs a place to put the text. `char buffer[64];` makes an array with room for 64 bytes. It gets no value first, because `read_line_slice` fills it.

The function takes a slice, as its name says, and Cove makes one of the array. A slice is a view and not a copy, so the text ends up in `buffer` itself. The slice also knows its length, so the function never puts in more than fits. A longer line comes in pieces, one for each call.

## Two results

Reading can fail, so `read_line_slice` has two results: the line, and an `Error` that says how it went. You take them apart by giving each a type and a name:

```cove
Str line, Error read_error = stdin.read_line_slice(buffer);
```

`read_error.failed()` is true when something went wrong, and `error::message(read_error)` is a text that says what. That text is of the older kind, so `%s` prints it.

A failure is an ordinary value. Cove has no exceptions: nothing jumps out of the function, and you decide what happens next. This program says what is wrong and ends with `return 1;`. A result other than 0 tells the system that it did not work.

Look at the `Error` before you use the value beside it. If you forget, Cove says nothing unless you build with `-Wall`, and you may go on with an empty line or a 0.

`stderr` is a second place to print, meant for messages about problems. They show up in the terminal too, but they stay apart if someone saves the program's output to a file.

## From text to number

The line you typed still ends with the newline from the Enter key. `ascii::trim` gives a view without the spaces and newlines at either end.

`fmt::parse_int` then reads the text as a whole number. It also has two results: an `int64_t` and an `Error`. All of the text must be the number, so `41 years` fails as `forty` does.

A number can still make no sense, so the program tests the range. After that test, `age` is at most 150, and `(int)age` is safe.

## What happens underneath

`line` is a view of the bytes in `buffer`, not a copy. If you read a second line into the same buffer, the first text is overwritten, and `line` shows the new bytes. Finish with one line before you read the next, or give each its own buffer.

## Exercises

1. Ask for a height in metres, such as 1.75, and print it in centimetres. `fmt::parse_double` reads a `double`, and `%.0f` prints one without decimals.

[std::io](../std/io.md), [std::error](../std/error.md) and [std::fmt](../std/fmt.md) have the details of reading, errors and numbers.

Next: [A guessing game](a-guessing-game.md)
