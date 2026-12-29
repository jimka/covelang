# Running other programs

A program on your computer may already do what you need. `diff` finds out how two files differ, here two shopping lists:

```text
$ diff old.txt new.txt
2d1
< bread
3a3,4
> tea
> rice
```

A line with `<` is only in the first file, and one with `>` only in the second. This program runs `diff`, and counts those lines:

```cove
// changes.cove
import std::error { Error };
import std::io;
import std::os;
import std::string { Str, String };
import std::types { size_t };

int main() {
    Str command[] = { "diff", "old.txt", "new.txt" };
    String text, os::Status status, Error e = os::output(command);
    defer text.free();

    if (e.failed()) {
        stderr.printf("Cannot run diff: %s\n", error::message(e));

        return 1;
    }

    if (status.code() > 1) {
        return 1;    // diff has said what is wrong
    }

    size_t gone = 0;
    size_t fresh = 0;
    Str rest = text.as_str();

    while (rest.len > 0) {
        Str line, Str after, _ = rest.cut("\n");
        rest = after;

        if (line.starts_with("<")) {
            gone++;
        } else if (line.starts_with(">")) {
            fresh++;
        }
    }

    io::printf("Lines gone: %zu, new: %zu\n", gone, fresh);

    return 0;
}
```

```console
$ printf 'milk\nbread\neggs\n' > old.txt
$ printf 'milk\neggs\ntea\nrice\n' > new.txt
$ cove run changes.cove
Lines gone: 1, new: 2
```

## A process

A program that is running is a **process**. It has memory of its own, and other processes can't touch it. A process can start another one, which is called its **child**. Here `diff` is the child of your program.

## Starting it and reading its answer

`os::output` takes a slice of texts. The first is the program, and the others are the words that you would type after its name. It waits until the child has ended, and has three results:

- what the child printed, a `String` that you free;
- an `os::Status`, which says how the child ended;
- an `Error`.

The text is what the child printed in the normal way, on `stdout`. Its messages on `stderr` go to the terminal, as yours do. So if `new.txt` is missing, `diff` tells the user, and your program doesn't have to.

## Two ways to fail

The `Error` says that you have no answer, for instance because there is no such program. If it ran, the status has the rest. `status.code()` is its exit status, from [The command line](the-command-line.md).

Anything but 0 often means a failure, but not always. `diff` ends with 0 if the files are the same, 1 if they differ, and 2 if something went wrong. So look up the numbers for the program you run.

## Other ways to run one

| Write | What it does |
| --- | --- |
| `os::output(command)` | waits, and gives you what the child printed |
| `os::run(command)` | waits, and lets the child print to the terminal |
| `os::spawn(command)` | returns at once, while the child still runs |

`os::run` gives an `os::Status` and an `Error`. `os::spawn` gives an `os::Child` and an `Error`. Your program and the child then run at the same time. Later, `child.wait()` waits for its end, and gives the status and an `Error`. Wait once for each child.

## No terminal in between

The words go to the child as they are. A `|`, a `>` or a `*` means nothing special, because it is the terminal that gives those a meaning. If you need them, run `sh`, a program that understands them, with two words: `-c`, and the whole line as one text.

Never build such a line from something that a user typed. It could hold a command of its own, and `sh` would run it. With a list of words, no `sh` is there to do that.

## Exercises

1. Run `ls`, and print each name with a number in front.
2. Start `sleep 2` with `os::spawn`, print a line while it runs, and then wait for it.

[std::os](../std/os.md) has the details, and [Stopping a child](../std/os.md#stopping-a-child) shows how to end one that takes too long.

Next: [Threads](threads.md)
