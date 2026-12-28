# Reading a whole file

Some work needs all of a file at once. You can't sort a list of guests before you have seen the last one. This program reads the whole file, and prints its lines in order:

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

`fs::read_file` opens the file, reads all of it, and closes it. It gives you a `String`, which you own and free.

## A list of views

`split_lines` fills `lines` with one `Str` for each line. They are views of `text`, so no line is copied. It adds to the list, so it takes a pointer to it.

You know `cut` from the to-do list. Here, `rest.cut("\n")` takes one line off the front each round. `line` is the text before the newline, and `after` is what follows. The loop ends when nothing is left.

The views are good only as long as `text` is. The `defer`s run in the opposite order, so the list goes first, and then the text. The other way round would work here too, but this is the safe habit: no view is ever left that looks at freed memory.

## Two steps, one message

Reading can fail, and so can splitting. The message is the same for both, so `main` prints it in one place:

```cove
if (!e.failed()) {
    e = split_lines(text, &lines);
}

if (e.failed()) {
```

The second step runs only if the first went well, and puts its own result in `e`. After that, `e` holds the failure of whichever step failed. The shape works for any number of steps.

## Sorting

`sort::sort` puts the values of a slice in order, so the list is passed as `lines[:]`. The values change places in the list itself.

Texts are compared byte by byte. So all capitals come before the small letters: `Zoe` before `ada`. Letters such as `Å` come after both.

## Which way to read?

- Read the whole file when you need all of it at once, or when you know that it is small.
- Read line by line when one line at a time is enough, or when the file may be huge.

## What happens underneath

`read_file` asks the system how large the file is, and gets memory for all of it once. Each `Str` in the list takes 16 bytes, however long its line is. Sorting moves those, and never the text.

## Exercises

1. If a name is in the file twice, print it once. After sorting, equal names stand next to each other. In `a || b`, Cove looks at `b` only when `a` is false, so `i == 0` can stand first and guard `lines[i - 1]`.
2. Write the sorted names back to the file. Test each write, as [Writing files](writing-files.md) says.

[std::fs](../std/fs.md) has more about files, and [std::sort](../std/sort.md) says how to sort by something else.

Next: [Directories](directories.md)
