# Text that grows

A `String` can grow after you have made it, so you can build a text piece by piece. This program puts names in a line, with commas between them:

```cove
// guests.cove
import std::error { Error };
import std::io;
import std::string { Str, String };
import std::types { size_t };

Error add_name(String *line, Str name) {
    if (line.len() > 0) {
        Error e = line.append(", ");

        if (e.failed()) {
            return e;
        }
    }

    return line.append(name);
}

int main() {
    Str names[] = { "Ada", "Grace", "Katherine" };
    String line = {};
    defer line.free();

    for (size_t i = 0; i < 3; i++) {
        Error e = add_name(&line, names[i]);

        if (e.failed()) {
            stderr.printf("Cannot add: %s\n", error::message(e));

            return 1;
        }
    }

    io::printf("Guests: %s\n", line.data());

    return 0;
}
```

```console
$ cove run guests.cove
Guests: Ada, Grace, Katherine
```

## Adding to the end

`String line = {};` is an empty text. `line.append(name)` adds `name` at its end, and gets more memory when it needs it. The `defer` runs at the end, so it frees whatever `line` owns by then.

`add_name` changes a text that belongs to `main`, so it takes a pointer, `String *line`. The `.` works through the pointer, as it did for `Player *`.

The loop writes `i < 3`, since an array has no `.len`.

Four more things you can do with a `String`:

- `add_name(&line, other)`, with a `String` called `other`, works too: you can pass a `String` where a `Str` is wanted.
- `line == "Ada"` compares it with another text.
- `line.clear()` makes it empty, and keeps the memory for the next text.
- `line.as_str()[0]` is its first byte. `line[0]` is an error, as a `String` has no square brackets of its own.

## When there is no more memory

Getting memory can fail, so `append` returns an `Error`. It almost never happens. Cove shows it to you all the same, and warns you if you drop the result.

`add_name` can't know what the program should do about it. So it hands the error to its caller with `return e;`, and stops there. Its last line, `return line.append(name);`, hands on the result of the last `append`, whether it failed or not.

`main` calls `failed()` on what comes back, and decides: it prints a message and ends. [Errors](errors.md) says more about who decides.

## Growing can move the text

To grow in place, a text needs the bytes right after its end, and something else may be using those. Then `append` gets a larger piece somewhere else, copies the text there, and frees the old piece. The `String` knows about the move. A `Str` that you took before doesn't. With a longer guest list, it can look like this:

```text
before    line  --->  Ada, Grace, Katherine, Dorothy          (at 5000)
          view  --->  the same text                           (at 5000)

after     line  --->  Ada, Grace, Katherine, Dorothy, Mary    (at 9000)
          view  --->  freed memory                            (at 5000)
```

If you print `view` now, you use memory after it was freed. You may see nonsense, or the old text, and Cove doesn't warn. So take a new view after each change: call `line.as_str()` again.

## What happens underneath

Moving a text for every added letter would be slow. So when a `String` grows, it takes about twice the room it had. Most calls of `append` then find room, and nothing moves.

## Exercises

1. Write "and" instead of a comma before the last name. `add_name` needs to know which name is the last.
2. Build a line of 40 dashes in a loop, and print it.

[std::string](../std/string.md) lists what else a `String` can do. Its [`Builder`](../std/string.md#builder) remembers the first failure, so that you test once at the end.

Next: [Lists](lists.md)
