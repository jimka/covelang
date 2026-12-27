# Freeing it all at once

Sometimes you need many texts for the same time, and then none of them. An **arena** lets you free them together. This program prints the lines you type in reverse order:

```cove
// backwards.cove
import std::error { Error };
import std::io;
import std::list { List };
import std::mem::arena { Arena };
import std::string { Str };
import std::types { size_t };

constexpr size_t ROOM = 1024 * 1024;

int main() {
    Arena arena, Error arena_error = Arena::reserve(ROOM);
    defer arena.release();

    if (arena_error.failed()) {
        stderr.printf("No memory: %s\n", error::message(arena_error));

        return 1;
    }

    List<Str> lines = {};
    defer lines.free();
    char buffer[200];

    while (true) {
        Str line, Error e = stdin.read_line_slice(buffer);

        if (e.failed() || line.len == 0) {
            break;
        }

        Str kept = arena.copy_str(line);

        if (lines.push(kept).failed()) {
            stderr.write_line("Cannot add a line.");

            return 1;
        }
    }

    for (size_t i = lines.len(); i > 0; i--) {
        io::write(lines[i - 1]);
    }

    return 0;
}
```

```console
$ printf 'one\ntwo\nthree\n' | cove run backwards.cove
three
two
one
```

## One piece of memory for all

The program can print nothing until it has read the last line. So each line must outlive `buffer`, which the next line overwrites. With a `List<String>`, you would free every line on its own.

An arena is one large piece of memory that hands out small pieces of itself. `arena.copy_str(line)` copies a text into it and gives you a `Str`. The arena owns the bytes, and `lines` holds only views of them. `arena.release()` frees everything at once.

The `defer`s run last first: the list goes, and then the arena. If making the arena fails, there is nothing in it, and releasing it does nothing.

## How large?

`Arena::reserve(ROOM)` sets the most that the arena can hold, here 1024 times 1024 bytes, a megabyte. If it gets full, the program stops with a message. Choose the number generously. Reserving takes only addresses. The system puts memory behind them as the program first writes there, so what you never use costs almost nothing.

## Two details

- `if (lines.push(kept).failed())` tests an error without giving it a name. That is enough when you don't print the reason.
- The last loop counts down, and `i--` takes one from `i`. It goes from the length to 1, and the position is `i - 1`. The condition `i >= 0` would never be false, since a `size_t` can't go below 0. Taking one from 0 gives a huge number instead.

`io::write` prints without ending the line. Each line still has its own newline from the input.

## Which one to use

Use an arena when everything in it can go at the same time. Use `String`s when texts come and go one by one, as in a to-do list.

## Exercises

1. Leave out the empty lines, and number the others as you print them. Remember that an empty line still holds its newline.

[std::mem](../std/mem.md) says more about arenas. A `String` or a `List` can use one too.

Next: [Finding memory mistakes](finding-memory-mistakes.md)
