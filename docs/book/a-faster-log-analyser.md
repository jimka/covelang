# A faster log analyser

`logstats` now takes 0.21 seconds, and most of that is still `add_log`. It runs on one core, while the others have nothing to do. In this chapter you cut the log into four parts, and give each to a thread.

## No shared table

All threads could fill one `Report`, with a mutex around it. But then they would wait for each other at every line. So each thread gets a report of its own, and nobody waits. At the end, `main` adds the four together.

## Adding up

Start with the numbers of one page. The order of the parts doesn't matter for a sum, nor for the slowest answer.

In `source/groups.cove`, add this above `int64_t average_ms() const {`:

```cove
    // Adds the numbers of other requests to these.
    void merge(const Stats *other) {
        self.requests += other.requests;
        self.failed += other.failed;
        self.total_ms += other.total_ms;

        if (other.slowest_ms > self.slowest_ms) {
            self.slowest_ms = other.slowest_ms;
        }
    }

```

A table takes each key of another table, and adds its numbers. `insert` finds the group, or makes a new one with zeroes.

In `source/groups.cove`, add this above `// Lists the groups, the one with the most requests first.`:

```cove
    // Adds the numbers of other groups to these.
    Error merge(const Groups<K> *other) {
        auto walk = other.by_key.iter();
        const Entry<K, Stats> *entry = walk.next();

        while (entry != nullptr) {
            Stats *stats, _, Error e = self.by_key.insert(entry.key);

            if (e.failed()) {
                return e;
            }

            stats.merge(&entry.value);
            entry = walk.next();
        }

        return (Error){};
    }

```

A report does that for each of its tables. The walk through a `Set` gives a pointer to each value.

In `source/report.cove`, add this above `Error print() const {`:

```cove
    // Adds what another report has found out.
    Error merge(const Report *other) {
        self.bad_lines += other.bad_lines;
        Error e = self.pages.merge(&other.pages);

        if (!e.failed()) {
            e = self.statuses.merge(&other.statuses);
        }

        auto walk = other.visitors.iter();
        const Str *visitor = walk.next();

        while (visitor != nullptr && !e.failed()) {
            _, e = self.visitors.insert(*visitor);
            visitor = walk.next();
        }

        return e;
    }

```

## The parts

Save this as `source/parts.cove`:

```cove
import report { Report };
import std::error { Error };
import std::slice { Slice };
import std::string { Str };
import std::thread;
import std::types { size_t };

constexpr size_t PARTS = 4;

// One part of the log, and what a thread finds out about it.
struct Part {
    Str log;
    Report report;
    Error error;
}

impl thread::Task for Part {
    void run() {
        self.error = self.report.add_log(self.log);
    }
}

// Cuts a log into parts of about the same size, at the ends of lines.
static void cut_log(Str log, Slice<Part> parts) {
    Str rest = log;

    for (size_t i = 0; i < parts.len; i++) {
        size_t end = rest.len / (parts.len - i);

        while (end < rest.len && rest[end] != '\n') {
            end++;
        }

        if (end < rest.len) {
            end++;    // the newline belongs to the line
        }

        parts[i].log = rest[0:end];
        rest = rest[end:];
    }
}

// Adds every line of a log to a report, with a thread for each part.
Error add_log(Str log, Report *report) {
    Part parts[PARTS] = {};
    thread::Thread threads[PARTS] = {};
    cut_log(log, parts);

    Error e = {};
    size_t started = 0;

    while (started < PARTS && !e.failed()) {
        threads[started], e = thread::spawn(&parts[started]);

        if (!e.failed()) {
            started++;
        }
    }

    for (size_t i = 0; i < started; i++) {
        threads[i].join();
    }

    for (size_t i = 0; i < PARTS; i++) {
        if (!e.failed()) {
            e = parts[i].error;
        }

        if (!e.failed()) {
            e = report.merge(&parts[i].report);
        }

        parts[i].report.free();
    }

    return e;
}
```

- **`Part`** is a task, as in [Threads](threads.md). `log` tells the thread what to do, and `report` and `error` are its answer. Until the join, only the thread uses them, and after it, only `main`. So no lock is needed.
- **`cut_log`** goes to about the right place, and then on to the end of that line. Otherwise two threads would get half a line each. They would count it as bad, or read a wrong number from it. `rest.len / (parts.len - i)` shares what is left among the parts that are left. The parts are views, so nothing is copied.
- **`add_log`** starts the threads, joins them, and adds up their reports. If a thread can't start, it still joins the others first, since they use `parts`. And it frees every part's report, whatever happened.

## The program

`main` calls the new `add_log` instead of the old one.

In `source/main.cove`, change this:

```cove
import report { Report };
```

to this:

```cove
import parts;
import report { Report };
```

In `source/main.cove`, change this:

```cove
        e = report.add_log(log);
```

to this:

```cove
        e = parts::add_log(log, &report);
```

## Testing it

Save this as `source/parts_test.cove`:

```cove
import parts { Part };
import report { Report };
import std::map;
import std::set;
import std::string { Str };
import std::test;
import std::types { int64_t, size_t };

[[test]] void cuts_only_between_lines() {
    Part three[3] = {};
    parts::cut_log("first line\nb\nc\nd\n", three);

    test::equal_text(three[0].log, "first line\n");
    test::equal_text(three[1].log, "b\nc\n");
    test::equal_text(three[2].log, "d\n");
}

[[test]] void adds_the_parts_together() {
    Report report = {};
    defer report.free();
    Str log = "08:12 ada /a 200 10\n08:13 bo /a 500 30\n"
              "08:14 ada /a 200 20\nhello\n08:15 cy /a 200 40";
    test::require(!parts::add_log(log, &report).failed());

    test::equal<size_t>(report.bad_lines, 1);
    test::equal<size_t>(report.visitors.len(), 3);
    test::equal<size_t>(report.statuses.by_key.len(), 2);
}
```

No line here writes `map::` or `set::`. But to call the methods of a type, a file should import the type's module, and `len()` is a method of both.

```text
$ cove test -j 1
ok   parts_test::cuts_only_between_lines (2 ms)
ok   parts_test::adds_the_parts_together (2 ms)
ok   report_test::puts_the_busiest_page_first (2 ms)
ok   report_test::counts_the_lines_it_cannot_read (2 ms)
4 passed, 0 failed, 0 skipped
$ cove build --release
$ build/release/logstats ../big.log > with_threads.txt
read 0.048 s
add_log 0.059 s
print 0.001 s
$ cmp report.txt with_threads.txt
```

The report is still the same. Also look for races, as in [Sharing between threads](sharing-between-threads.md). The small log of Part 4 is enough: `cove run --cflag -fsanitize=thread -- access.log`. ThreadSanitizer had nothing to report.

## Is it faster?

Change `PARTS`, and build again each time:

| Threads | The whole program |
| --- | --- |
| no `parts.cove` | 0.21 s |
| 1 | 0.23 s |
| 2 | 0.15 s |
| 4 | 0.12 s |
| 8 | 0.11 s |
| 16 | 0.13 s |

**Why isn't it four times as fast with four?** One thread still reads the file, and that takes 0.05 seconds, however many threads come after it. That is nearly half of the new time. The part that you can't share sets the limit.

**Why don't more threads help?** Nearly every page and visitor is in every part. So with more threads, there are more reports to add up, and one thread does that. It took 0.007 seconds with four, and 0.039 with sixteen. Our processor has 12 cores, and yet eight threads were hardly faster than four. So four it is.

Vectors wouldn't help here. The time goes into finding texts, not into arithmetic, and `Map` and `cut` use them already.

## The whole way

Measured again, one after the other:

| Change | Time |
| --- | --- |
| the debug build | 1.85 s |
| the release build | 0.42 s |
| a `Map` for the groups | 0.21 s |
| four threads | 0.12 s |

Was it worth it? The `Map` was a few words, and saved 0.2 seconds. The threads were a new file and three methods, and saved 0.09. Each change also makes a program harder to read. So stop when it is fast enough.

## Exercises

1. Let `main` do one of the parts itself, so that it needs one thread less. It can only begin on it when the others have started.
2. Take `print_step` and its calls out again. They have done their work.

[std::thread](../std/thread.md) has the details, and [How std compares](../performance.md) measures the library itself.

Next: [Where to go next](where-to-go-next.md)
