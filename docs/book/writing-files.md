# Writing files

What a program keeps in memory is gone when it ends. What it writes to a file stays. This program adds what you type to a diary:

```cove
// diary.cove
import std::cli { Arg, Args };
import std::error { Error };
import std::io;
import std::string { Str };

// Adds a line at the end of a file. Makes the file if there is none.
Error add_line(Str path, Str text) {
    io::File *file, Error e = io::open_file(path, io::APPEND);

    if (e.failed()) {
        return e;
    }

    file.write_line(text);

    return file.close();
}

int main(int argc, char **argv) {
    Args args = Args::make(argc, argv);
    Arg arg = {};

    while (args.next(&arg)) {
        Error e = add_line("diary.txt", arg.text);

        if (e.failed()) {
            stderr.printf("Cannot write diary.txt: %s\n", error::message(e));

            return 1;
        }
    }

    return 0;
}
```

```console
$ cove run diary.cove "Rained all day."
$ cove run diary.cove "Baked bread." "Read a book."
$ cat diary.txt
Rained all day.
Baked bread.
Read a book.
```

`cat` prints a file in the terminal. The double quotes keep several words together as one. `diary.txt` lies in the directory where you ran the command.

## Opening a file

`io::open_file` opens a file and has two results: an `io::File *`, which is a pointer to the open file, and an `Error`. The pointer is null if the file couldn't be opened, so test the error first.

`io::APPEND` is the **mode**, which says what you want to do with the file:

| Mode | What it does |
| --- | --- |
| `io::READ` | reads the file |
| `io::WRITE` | starts anew; what the file held is lost |
| `io::WRITE_NEW` | makes a new file, and fails if there is one already |
| `io::APPEND` | adds at the end |

All but `io::READ` make the file if there is none.

`file.write_line(text)` does what `io::write_line` does, but writes to the file. `file.write` leaves out the newline, and `file.printf` works like `io::printf`. You have used `write_line` and `printf` on `stderr`, which is a file that is open from the start.

## Closing it

`file.close()` says that you are done. Never use `file` after that.

`add_line` doesn't test the write, only the close. A text of up to a few thousand bytes waits in memory at first, and `close()` hands it to the system. If the disk is full, that is when it shows. So end with `return file.close();`, and the caller hears of it. Cove warns if you drop that result.

If you write more than that, some of it is handed over before the close. Then one of the writes can fail, and `close()` may not know of it. A write returns an `Error` too, but there Cove doesn't warn. So test each write when the text may be long:

```cove
e = file.write_line(text);

if (e.failed()) {
    (void)file.close();

    return e;
}
```

The file still has to be closed. The first error is the one to return, so `(void)` drops the second.

## A whole file at once

If you have the whole text, one call opens the file, writes and closes:

```cove
Error e = fs::write_file("note.txt", text);
```

It replaces what the file held, and its `Error` covers all three steps. It comes from `std::fs`.

## What happens underneath

Asking the system to write takes much longer than copying a few bytes. So an open file collects small writes in memory, and hands them over together.

## Exercises

1. Put the length of each entry in front of it, with `file.printf`.
2. Change the mode to `io::WRITE`. What will `diary.txt` hold after both commands? Decide before you run them.

[std::io](../std/io.md) has the details of files.

Next: [Reading line by line](reading-line-by-line.md)
