# Finding the slow part

`logstats` takes about 0.4 seconds for the big log. It reads a file, cuts it into lines, reads numbers, fills three tables, sorts them and prints them. Which of these would you make faster? Write down your guess, and then measure.

## Timing the steps

First find out how long each step of `main` takes, with the clock of [Measuring time](measuring-time.md).

In `source/main.cove`, change this:

```cove
import std::string { String };
```

to this:

```cove
import std::string { Str, String };
import std::time;
```

In `source/main.cove`, add this above `int main(int argc, char **argv) {`:

```cove
// Prints how long a step took, and starts the clock again.
static void print_step(Str name, time::Instant *start) {
    stderr.printf("%.*s %.3f s\n", (int)name.len, name.data,
                  (double)start.elapsed() / time::SECOND);
    *start = time::Instant::now();
}

```

In `source/main.cove`, add this above `String log, Error e = fs::read_file(arg.text);`:

```cove
    time::Instant start = time::Instant::now();
```

In `source/main.cove`, change this:

```cove
    if (!e.failed()) {
        e = report.add_log(log);
    }

    if (!e.failed()) {
        e = report.print();
    }
```

to this:

```cove
    print_step("read", &start);

    if (!e.failed()) {
        e = report.add_log(log);
        print_step("add_log", &start);
    }

    if (!e.failed()) {
        e = report.print();
        print_step("print", &start);
    }
```

`print_step` prints the time since `start`. Then it starts the clock again for the next step, so it needs a pointer. It writes to `stderr`, which keeps the report clean.

```text
$ cove build --release
$ build/release/logstats ../big.log > report.txt
read 0.048 s
add_log 0.357 s
print 0.001 s
```

Sorting and printing take a thousandth of a second. However fast you make them, nobody will notice. The time is in `add_log`.

## Leaving something out

`add_log` does a little work for each of three million lines. One line is too short to time. So leave out one table at a time, and see how much faster the rest is.

For a moment, in `source/report.cove`, change this:

```cove
        Error e = self.pages.add(request.page, request);
```

to this:

```cove
        Error e = {};    // self.pages.add(request.page, request);
```

Build and measure, but send this report to another file, as you need `report.txt` later. Then put the line back.

Next, leave out the statuses, and then the visitors. For them, it is enough to put `//` before their line in `add_request`. At last, leave out all three. We got this:

| Left out | `add_log` |
| --- | --- |
| nothing | 0.37 s |
| the pages | 0.11 s |
| the statuses | 0.36 s |
| the visitors | 0.28 s |
| all three | 0.06 s |

With no table at all, `add_log` still cuts the lines and reads the numbers. That takes only 0.06 seconds. The table of the pages costs 0.26, more than all the rest together.

## Why the pages?

An `OrderedMap` finds a key by comparing it with some of the others, as [Ordered maps](ordered-maps.md) said. Among 3,000 pages, that takes many comparisons for each request. And all pages begin with `/page/`, so each comparison has to read past that first. There are only two statuses, and they are numbers.

Do we need the keys in order? No, `ranking` sorts the groups anyway. So a `Map` will do.

## Changing the container

In `source/groups.cove`, change this:

```cove
import std::list { List };
import std::ops;
import std::ordered { Entry, OrderedMap };
```

to this:

```cove
import std::hash;
import std::list { List };
import std::map { Entry, Map };
import std::ops;
```

In `source/groups.cove`, change this:

```cove
struct Groups<K: ops::Ord> {
    OrderedMap<K, Stats> by_key;
}

impl<K: ops::Ord> Groups<K> {
```

to this:

```cove
struct Groups<K: hash::Hash + ops::Eq + ops::Ord> {
    Map<K, Stats> by_key;
}

impl<K: hash::Hash + ops::Eq + ops::Ord> Groups<K> {
```

In `source/report.cove`, change this:

```cove
import std::error { Error };
```

to this:

```cove
import std::error { Error };
import std::hash;
```

In `source/report.cove`, change this:

```cove
static Error print_groups<K: ops::Ord + Label>(Str title,
                                               const Groups<K> *groups) {
```

to this:

```cove
static Error print_groups<K: hash::Hash + ops::Eq + ops::Ord + Label>(
    Str title, const Groups<K> *groups) {
```

A `Map` needs a hash for its keys, and `==`. So `K` gets two more bounds, here and in `print_groups`. It keeps `ops::Ord`, as `busiest_first` still compares two keys. If you forget the new bounds, Cove names them, beginning with this one:

```text
source/groups.cove:58:5: error: 'K' does not satisfy the bound 'Hash' of type parameter 'K' of 'Map' (spec 8.7)
   58 |     Map<K, Stats> by_key;
      |     ^
```

Now check that the tests still pass, and that the report is the same. `cmp` compares two files, and prints nothing if they are equal:

```text
$ cove test
$ cove build --release
$ build/release/logstats ../big.log > with_map.txt
read 0.050 s
add_log 0.156 s
print 0.001 s
$ cmp report.txt with_map.txt
```

| | `add_log` | the whole program |
| --- | --- | --- |
| `OrderedMap` | 0.36 s | 0.42 s |
| `Map` | 0.16 s | 0.21 s |

The program is twice as fast, for a few changed words.

## The habit

1. Measure.
2. Change one thing.
3. Measure again, and compare the results.
4. If it isn't faster, take the change back.

A log is only one example. With 30 pages instead of 3,000, the whole program went only from 0.25 to 0.21 seconds. So measure with data like your own.

## Exercises

1. Make a log with 30 pages, and measure both containers.
2. What does leaving out the statuses save now?

[Choosing a container](choosing-a-container.md) helps with the first choice. [Profiling](../profiling.md) shows a tool that finds the slow lines without a change to the program.

Next: [A faster log analyser](a-faster-log-analyser.md)
