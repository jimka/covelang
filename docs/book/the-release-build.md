# The release build

In [A log analyser](a-log-analyser.md) you built `logstats`. Now you make it faster. A log of seven lines takes no time, so you need a large one first. This program makes one up. Save it beside the folder `logstats`, not inside:

```cove
// big_log.cove
import std::cli { Arg, Args };
import std::error { Error };
import std::fmt;
import std::io;
import std::random;
import std::types { int64_t };

// Writes a made-up log with as many lines as you ask for.
int main(int argc, char **argv) {
    Args args = Args::make(argc, argv);
    Arg arg = {};

    if (!args.next(&arg)) {
        stderr.write_line("usage: big_log lines");

        return 2;
    }

    int64_t lines, Error e = fmt::parse_int(arg.text);

    if (e.failed()) {
        stderr.printf("big_log: %s\n", error::message(e));

        return 2;
    }

    random::Rng rng = random::Rng::make(1);

    for (int64_t i = 0; i < lines; i++) {
        int minute = (int)(i * 24 * 60 / lines);
        int visitor = (int)rng.below(50000);
        int page = (int)rng.below(3000);
        int status = rng.below(50) == 0 ? 500 : 200;
        int ms = (int)rng.below(1000);

        io::printf("%02d:%02d user%d /page/%d %d %d\n", minute / 60,
                   minute % 60, visitor, page, status, ms);
    }

    return 0;
}
```

```console
$ cove run big_log.cove 4
00:00 user40580 /page/2241 200 746
06:00 user9233 /page/1771 200 523
12:00 user4830 /page/402 200 343
18:00 user3621 /page/1183 200 156
```

`random::Rng::make(1)` starts from a number that you choose, so the log is the same each time. You can only compare two measurements if the work was the same.

`%02d` writes two digits, with a zero in front if needed.

## Measuring a whole program

Use `logstats` as its page shows it, without the exercises. Three million lines take about 100 MB, so delete the log after the book. `time` before a command tells how long it took:

```text
$ cove run big_log.cove 3000000 > big.log
$ cd logstats
$ cove build
$ time build/debug/logstats ../big.log > report.txt

real	0m1.794s
$ cove build --release
$ time build/release/logstats ../big.log > report.txt

real	0m0.407s
```

`cove build` makes the program, but doesn't start it. You find it in `build/debug` or `build/release`. With `cove run`, you would measure Cove's own work too. `time` prints three lines, and `real` is how long you waited.

## Two builds

More than four times as fast, and you changed nothing. The two builds have different aims:

- **The debug build** follows your code line by line, so that a debugger can show you each step.
- **The release build** is made to be fast. The compiler takes more time. It puts small functions right into the ones that call them, and leaves out what isn't needed.

Both check every position in a slice, a `Str` or a list.

Work with the debug build. Measure the release build, and give that one to others.

## Measure more than once

We ran the release build 13 times. It took from 0.40 to 0.44 seconds. So if a change seems to save 0.02 seconds, it may have saved nothing. Run each version several times, and take the time in the middle.

All times in this chapter and the next two are from one computer. Yours will differ.

## Exercises

1. Measure the `minigrep` of [A small grep](a-small-grep.md) on `big.log`, in both builds. Send what it finds to a file.

[cove.project](../build/projects.md#coveproject) has the settings of the two builds.

Next: [Finding the slow part](finding-the-slow-part.md)
