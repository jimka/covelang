# A log analyser

A web server writes a line in its log for each page that somebody asks for:

```text
08:12 ada /home 200 21
```

That is the time, the visitor, the page, a status and how many milliseconds the answer took. The status 200 means that all went well, 404 that there is no such page, and 500 that the server failed. In this chapter you build `logstats`, which finds out which pages are popular, slow or broken.

```console
$ cove init logstats
created project 'logstats'
$ cd logstats
```

## One line of the log

Save this as `source/request.cove`:

```cove
// request.cove
import std::error { Error };
import std::fmt;
import std::string { Str };
import std::types { int64_t };

// One line of the log. The texts are views of that line.
struct Request {
    Str time;
    Str visitor;
    Str page;
    int64_t status;    // 200 when all went well, 400 or more when not
    int64_t ms;        // how long the answer took, in milliseconds
}

// Takes the first word off the front of a line.
static Str take_word(Str *line) {
    Str word, Str rest, _ = line.cut(" ");
    *line = rest;

    return word;
}

// Reads a line such as "08:12 ada /home 200 21".
(Request, Error) parse(Str line) {
    Str rest = line;
    Request request = {};
    request.time = take_word(&rest);
    request.visitor = take_word(&rest);
    request.page = take_word(&rest);

    int64_t status, Error status_error = fmt::parse_int(take_word(&rest));

    if (status_error.failed()) {
        return request, status_error;
    }

    int64_t ms, Error ms_error = fmt::parse_int(rest);
    request.status = status;
    request.ms = ms;

    return request, ms_error;
}
```

`take_word` takes a word off the front of the caller's `rest`, so it needs a pointer to it.

`parse` returns an error for a line that it can't read. A line with too few words needs no test of its own: the missing word is an empty text, which isn't a number, so `parse_int` fails.

## Groups of requests

The report has a table for the pages and one for the statuses. Pages are texts and statuses are numbers, so `source/groups.cove` is generic:

```cove
// groups.cove
import request { Request };
import std::error { Error };
import std::list { List };
import std::ops;
import std::ordered { Entry, OrderedMap };
import std::sort;
import std::types { int64_t, size_t };

// The numbers of some requests.
struct Stats {
    size_t requests;
    size_t failed;
    int64_t total_ms;
    int64_t slowest_ms;
}

impl Stats {
    void add(Request request) {
        self.requests++;
        self.total_ms += request.ms;

        if (request.status >= 400) {
            self.failed++;
        }

        if (request.ms > self.slowest_ms) {
            self.slowest_ms = request.ms;
        }
    }

    int64_t average_ms() const {
        if (self.requests == 0) {
            return 0;
        }

        return self.total_ms / (int64_t)self.requests;
    }
}

// The numbers of the requests with one key, such as one page.
struct Group<K> {
    K key;
    compose Stats stats;
}

int busiest_first<K: ops::Ord>(const Group<K> *a, const Group<K> *b) {
    if (a.requests != b.requests) {
        return ops::compare(b.requests, a.requests);
    }

    return ops::compare(a.key, b.key);
}

// Requests in groups, one for each key.
struct Groups<K: ops::Ord> {
    OrderedMap<K, Stats> by_key;
}

impl<K: ops::Ord> Groups<K> {
    Error add(K key, Request request) {
        Stats *stats, _, Error e = self.by_key.insert(key);

        if (!e.failed()) {
            stats.add(request);
        }

        return e;
    }

    // Lists the groups, the one with the most requests first.
    (List<Group<K>>, Error) ranking() const {
        List<Group<K>> groups = {};
        auto walk = self.by_key.iter();
        const Entry<K, Stats> *entry = walk.next();

        while (entry != nullptr) {
            Group<K> group = { .key = entry.key, .stats = entry.value };
            Error e = groups.push(group);

            if (e.failed()) {
                return groups, e;
            }

            entry = walk.next();
        }

        sort::sort_with(groups[:], busiest_first<K>);

        return groups, (Error){};
    }

    void free() {
        self.by_key.free();
    }
}
```

- **`Stats`** counts, and knows nothing of keys.
- **`Group<K>`** is a key with its numbers. It composes `Stats`, so `busiest_first` can write `a.requests`. In `ranking`, `.stats = entry.value` fills the whole composed part at once.
- **`Groups<K>`** has a `Stats` for each key. `add` finds the right one, or a new one with zeroes, and adds the request to it.

`K` needs an order, both for the map and for two groups with equally many requests. `Group` compares nothing itself, so it has no bound.

`busiest_first<K>` is passed and not called, so there are no values to find its type by, and you write it. It isn't `static`, because `ranking` is copied into other files and calls it from there, as [Generic functions](generic-functions.md) said.

## The report

Save this as `source/report.cove`:

```cove
// report.cove
import groups { Group, Groups };
import request { Request };
import std::error { Error };
import std::io;
import std::list { List };
import std::ops;
import std::set { Set };
import std::string { Str };
import std::types { int64_t, size_t };

// A key that can stand first on a line of the report, 10 letters wide.
trait Label {
    void print_label() const;
}

impl Label for Str {
    void print_label() const {
        io::printf("%-10.*s", (int)self.len, self.data);
    }
}

impl Label for int64_t {
    void print_label() const {
        io::printf("%-10lld", (long long)*self);
    }
}

// Prints a line for each group, with a title above the keys.
static Error print_groups<K: ops::Ord + Label>(Str title,
                                               const Groups<K> *groups) {
    List<Group<K>> ranking, Error e = groups.ranking();
    defer ranking.free();

    if (e.failed()) {
        return e;
    }

    title.print_label();
    io::write_line("requests failed average slowest");

    for (size_t i = 0; i < ranking.len(); i++) {
        const Group<K> *group = &ranking[i];

        group.key.print_label();
        io::printf("%8zu %6zu %7lld %7lld\n", group.requests, group.failed,
                   (long long)group.average_ms(), (long long)group.slowest_ms);
    }

    return (Error){};
}

// Everything the program finds out about a log.
struct Report {
    Groups<Str> pages;
    Groups<int64_t> statuses;
    Set<Str> visitors;
    size_t bad_lines;
}

impl Report {
    Error add_request(Request request) {
        Error e = self.pages.add(request.page, request);

        if (!e.failed()) {
            e = self.statuses.add(request.status, request);
        }

        if (!e.failed()) {
            _, e = self.visitors.insert(request.visitor);
        }

        return e;
    }

    // Adds every line of a log. Counts the lines that it can't read.
    Error add_log(Str log) {
        Str rest = log;

        while (rest.len > 0) {
            Str line, Str after, _ = rest.cut("\n");
            rest = after;
            Request request, Error parse_error = request::parse(line);

            if (parse_error.failed()) {
                self.bad_lines++;
                continue;
            }

            Error e = self.add_request(request);

            if (e.failed()) {
                return e;
            }
        }

        return (Error){};
    }

    Error print() const {
        io::printf("%zu visitors, lines left out: %zu\n", self.visitors.len(),
                   self.bad_lines);
        Error e = print_groups("page", &self.pages);

        if (e.failed()) {
            return e;
        }

        return print_groups("status", &self.statuses);
    }

    void free() {
        self.pages.free();
        self.statuses.free();
        self.visitors.free();
    }
}
```

### A trait for the labels

`print_groups` prints both tables, but a text and a number are printed in different ways. So a key has to have the trait `Label` as well. In `impl Label for int64_t`, `self` is a pointer, and the number is `*self`.

`%-10.*s` adds spaces after a text that is shorter than 10 bytes. A longer one is printed whole. `%8zu` fills up a number, as `%4d` did in [Repeating](repeating.md).

### Adding a log

`add_request` has the shape of [Reading a whole file](reading-a-whole-file.md): each step runs only if the one before went well. In `_, e = …`, no type stands before `e`, so the result goes into the `e` that is already there.

`add_log` only counts a line that it can't read. One bad line shouldn't stop the report.

## Testing it

The report takes a text and not a file name, so a test needs no file. Save this as `source/report_test.cove`:

```cove
// report_test.cove
import groups { Group };
import report { Report };
import std::error { Error };
import std::list { List };
import std::string { Str };
import std::test;
import std::types { int64_t, size_t };

[[test]] void puts_the_busiest_page_first() {
    Report report = {};
    defer report.free();
    Error e = report.add_log("08:12 ada /a 200 10\n"
                             "08:13 bo /b 200 20\n"
                             "08:14 ada /b 500 40\n");
    test::require(!e.failed());

    List<Group<Str>> pages, Error ranking_error = report.pages.ranking();
    defer pages.free();
    test::require(!ranking_error.failed() && pages.len() == 2);

    test::equal_text(pages[0].key, "/b");
    test::equal<size_t>(pages[0].requests, 2);
    test::equal<size_t>(pages[0].failed, 1);
    test::equal<int64_t>(pages[0].average_ms(), 30);
}

[[test]] void counts_the_lines_it_cannot_read() {
    Report report = {};
    defer report.free();

    test::require(!report.add_log("hello\n08:12 ada /home\n").failed());
    test::equal<size_t>(report.bad_lines, 2);
}
```

Texts in quotes that follow each other are one text.

```console
$ cove test -j 1
ok   report_test::puts_the_busiest_page_first (2 ms)
ok   report_test::counts_the_lines_it_cannot_read (2 ms)
2 passed, 0 failed, 0 skipped
```

## The program

Now replace `source/main.cove`:

```cove
// main.cove
import report { Report };
import std::cli { Arg, Args };
import std::error { Error };
import std::fs;
import std::io;
import std::string { String };

int main(int argc, char **argv) {
    Args args = Args::make(argc, argv);
    Arg arg = {};

    if (!args.next(&arg)) {
        stderr.write_line("usage: logstats file");

        return 2;
    }

    String log, Error e = fs::read_file(arg.text);
    defer log.free();
    Report report = {};
    defer report.free();

    if (!e.failed()) {
        e = report.add_log(log);
    }

    if (!e.failed()) {
        e = report.print();
    }

    if (e.failed()) {
        stderr.printf("logstats: %s\n", error::message(e));

        return 1;
    }

    return 0;
}
```

The `defer`s run in the opposite order, so the report goes before the text that it looks at.

## Running it

`printf` writes a small log. `>` begins a new file, and `>>` adds to it:

```console
$ printf '08:12 ada /home 200 21\n08:12 ada /search 200 340\n' > access.log
$ printf '08:13 bo /home 200 18\n08:15 bo /old 404 9\nhello\n' >> access.log
$ printf '09:01 cy /search 500 912\n09:02 cy /home 200 24\n' >> access.log
$ cove run -- access.log
3 visitors, lines left out: 1
page      requests failed average slowest
/home            3      0      21      24
/search          2      1     626     912
/old             1      1       9       9
status    requests failed average slowest
200              4      0     100     340
404              1      1       9       9
500              1      1     912     912
$ cove run -- missing.log
logstats: No such file or directory
$ cove run
usage: logstats file
```

## What happens underneath

The log is read into memory once. Each page and each visitor is a view of it, so no text is copied. That is why the log must live as long as the report.

## Exercises

1. Add a third table, by hour. The hour is `request.time[0:2]`. A shorter time would stop the program there, so let `parse` refuse such a line.
2. Sort both tables by the slowest answer instead.
3. `Groups` could use a `Map`. Try it. What does `K` need then, and where?

[std::ordered](../std/ordered.md), [std::set](../std/set.md) and [std::sort](../std/sort.md) list what else the library's parts can do, and [Generics](../spec/8-generics.md) has the exact rules.

That is the end of Part 4. Part 5 is about programs that work with the system: time, other programs, threads and the network. In Part 6, you will come back to this log analyser and make it faster.

Next: [Dates and times](dates-and-times.md)
