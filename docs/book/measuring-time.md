# Measuring time

Another program is making a report, and yours needs the file. It should wait, but not forever. This program gives up after half a second:

```cove
// await.cove
import std::cli { Arg, Args };
import std::fs;
import std::io;
import std::string { Str };
import std::time;

constexpr time::Duration LIMIT = 500 * time::MILLISECOND;

// Waits until there is a file. Returns false when the limit has passed.
bool wait_for_file(Str path) {
    time::Instant start = time::Instant::now();

    while (!fs::exists(path)) {
        if (start.elapsed() >= LIMIT) {
            return false;
        }

        time::sleep(10, time::MILLISECOND);
    }

    return true;
}

int main(int argc, char **argv) {
    Args args = Args::make(argc, argv);
    Arg arg = {};

    if (!args.next(&arg)) {
        stderr.write_line("usage: await file");

        return 2;
    }

    if (!wait_for_file(arg.text)) {
        io::printf("Still missing after %lld ms\n",
                   (long long)(LIMIT / time::MILLISECOND));

        return 1;
    }

    io::write_line("The file is there");

    return 0;
}
```

```console
$ cove run await.cove report.txt
Still missing after 500 ms
$ echo done > report.txt
$ cove run await.cove report.txt
The file is there
```

`fs::exists` tells whether there is something with that name, a file or a directory. It also says no when your program isn't allowed to look. And it can't tell whether the other program is done writing.

## A clock that only goes forward

The clock of [Dates and times](dates-and-times.md) can be set while your program runs, by a person or over the network. If you subtract two of its times, the answer can then be wrong, or even below zero.

`time::Instant` reads another clock, which only goes forward. It can't tell you the date. It is for one question: how long has it been?

Take the start with `time::Instant::now()`. After that, `start.elapsed()` is the time since then, a `Duration`. Compare it with a limit, as `wait_for_file` does.

## Sleeping

`time::sleep` stops the program for a while. Without it, the loop would ask for the file hundreds of times each millisecond. The computer would work hard, and the file wouldn't come any sooner.

A sleep lasts at least as long as you ask, and often a little longer.

**Always write the unit.** `time::sleep(250, time::MILLISECOND)` sleeps for a quarter of a second. If you forget the unit, Cove reports an error. It doesn't when you compare: `start.elapsed() >= 500` compiles, and means 500 nanoseconds, which is nearly nothing. Write `500 * time::MILLISECOND` there, as `LIMIT` does.

## Printing a duration

To print seconds with decimals, make a `double` of the duration, and divide:

```cove
io::printf("%.3f s\n", (double)start.elapsed() / time::SECOND);
```

After a sleep of 250 milliseconds, this printed:

```text
0.250 s
```

## Exercises

1. Take the limit from the command line, as a whole number of seconds.
2. When the file is there, print how long the program waited for it.

[std::time](../std/time.md) has the details. To measure a small piece of code, use a benchmark, as in [Tests and benchmarks](tests-and-benchmarks.md).

Next: [Running other programs](running-other-programs.md)
