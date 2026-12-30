# Example Programs, Pilot: dups and timeit — Implementation Plan

## Overview

The documentation gets a new section, Example programs: complete, small tools that show how modules of `std` work together. Its readers already know the language. This pilot adds the index `docs/examples.md` and two pages, `docs/examples/dups.md` and `docs/examples/timeit.md`. The user reads them, and then decides whether the section grows.

`dups` finds files with the same contents. `timeit` runs a command several times and prints statistics. Both programs are in the addenda, compiled and run on main at e581dac46. The implementer copies them and writes the prose around them.

`make test` already compiles every whole-file `cove` block, and follows the pages of the book. Two lines of [tests/run.sh](tests/run.sh) change so that it follows the new pages too.

**Budget.** `src/` and `lib/`: 0 lines. `tests/run.sh`: 0 lines of net growth. Prose: at most 400 words on each program page and 120 on the index, counted by `python3 tools/docs/prose_check.py`, which leaves out code blocks. The other changed documents together grow by at most 350 words.

---

## Architecture Decisions

### The section follows the form of the other sections

The precedent is the book: an index page at `docs/book.md`, and its pages in `docs/book/`. The new section has its index at `docs/examples.md` and its pages in `docs/examples/`. A program exists only on its page, as in [docs/book/a-small-grep.md](docs/book/a-small-grep.md), so there is no top-level `examples/` directory.[^one-copy]

### A rule says which programs belong

A program is included when it meets all four conditions:

1. It is a tool that someone would run.
2. It combines at least three modules of `std`.
3. It shows a combination that neither the book nor another example shows.
4. It is one file of at most 300 lines, blank lines and comments included (user decision, 2026-12-30).[^size]

| Program | Modules it combines | Lines of code | All lines |
| --- | --- | --- | --- |
| `dups` | `fs`, `path`, `set`, `mem::arena`, `hash`, `sort` | 159 | 219 |
| `timeit` | `cli`, `os`, `fs`, `time`, `sort`, `libc::math` | 123 | 162 |

The rule goes into [.agents/ssot/docs-writing.md](.agents/ssot/docs-writing.md), for whoever adds a program. The index page tells readers only what the section holds.

### A page is a program and a few notes

Each page has these parts, in this order:

1. The title, and one or two sentences on what the tool does.
2. The whole program, in one `cove` block labelled `// dups.cove` or `// timeit.cove`.
3. `## Running it`: a `console` block, which `make test` runs, and at most two sentences.
4. `## Why it is built this way`: a list of three to five notes.
5. `## Modules used`: a list of links to the modules' pages in `docs/std/`, a few words each.

The page does not teach the language or walk through the code line by line. It uses "you", as the tour does.

### The programs carry plain comments

Functions and types have short `//` comments, as the programs of the book do. Code lines have at most 80 characters, the width of the website's code box.

### `dups` compares the bytes, not only the hashes

`dups` narrows the files down in three steps:

1. Files of different sizes cannot be equal. A file that shares its size with no other is never read.
2. Files of one size are read and hashed with `hash::rapidhash`. Sorting by hash puts likely copies side by side.
3. Two neighbours with the same hash are read again and compared, byte by byte.

People delete files because of this output, and a 64-bit hash that is not cryptographic proves nothing. So every pair that is printed has been compared. A hash collision can at worst hide a copy, never print a wrong one.[^collision]

`dups` reads whole files with `fs::read_file`, so it needs memory for two files of one size at a time (user decision, 2026-12-30). The page says so.[^streaming]

### `dups` lists each file once

A `Set` of device and inode numbers holds every file seen. Without it, `dups photos photos` would call each file a copy of itself, and a hard link would look like a wasted copy. Links are not followed.

### `timeit` measures the whole life of a process

A run is timed around `os::run`, so the time includes starting the process and waiting for its end. The page says so, and gives no shell: `timeit` runs a program with its arguments, and a pipeline needs `sh -c`.

Input and output are both `/dev/null`, so that a command neither waits for the keyboard nor fills the terminal. The command's error messages stay visible. `timeit` stops at the first run that fails, since the time of a failure is rarely the time that was asked for.

The square root comes from `std::libc::math`. `std::math` has only vectors, matrices and quaternions.

### Times with decimals count as equal in a transcript

`check_transcript` compares a page's `console` blocks with what the commands print. It already replaces the time of a `cove test` line, `(12 ms)`, by a fixed word on both sides. The same expression gets one more alternative, for a number with decimals and the spaces before it:

| On the page | Printed by the run | Both become |
| --- | --- | --- |
| `median      51.860 ms` | `median      50.911 ms` | `median(time)` |
| `max         99.120 ms` | `max        101.300 ms` | `max(time)` |
| `ok   a::b (1 ms)` | `ok   a::b (2 ms)` | `ok   a::b (time)` |

So `timeit`'s page shows a real run, and its shape is still checked. No page of the book prints a decimal time in milliseconds, so the book's checks keep their strength.

### The book's exercise links to the page

[docs/book/where-to-go-next.md:9](docs/book/where-to-go-next.md#L9) suggests "A finder of copies" as a program to write. The exercise stays, and gets a link to `dups` as one solution to compare with.[^exercise]

---

## Ordered Implementation Steps

1. **`tests/run.sh`, the times.** In `check_transcript` (line 762), change the value of `times` to `'s/\([0-9]+ ms\)$| *[0-9]+\.[0-9]+ ms/(time)/g'`. In the comment above the function (lines 758 to 760), write "a page of the book or of the example programs" for "a page of the book", and "A test's time, and a time in milliseconds with decimals, may differ" for "A test's time may differ".
2. **`tests/run.sh`, the pages.** In the loop over the documents (line 1381), change the condition to `[[ $doc != docs/book/* && $doc != docs/examples/* ]] ||`. In the header comment (line 59), write `docs/book/*.md, docs/examples/*.md`. Check: `bash -n tests/run.sh`.
3. **`docs/examples/dups.md`.** Write the page in the form above, with the program of Addendum A as it is and the transcript below it. The notes to make, in any order:
    - size first, hash second, bytes last, and why the hash is not enough;
    - each file once, by device and inode;
    - the paths live in one arena, freed in one call, whose 4 GiB are address space and not memory;
    - one `String` holds the path of the walk: each name is joined on, and `set_len` takes it off;
    - an unreadable file is reported and skipped, and makes the exit status 1. Files are read whole, and `crc32::update` can take a file block by block if yours are too large.
4. **`docs/examples/timeit.md`.** Write the page with the program and transcript of Addendum B. The notes to make:
    - `time::Instant` only goes forward, so setting the clock does no harm;
    - what a run's time includes, and that very short commands measure mostly the start of a process;
    - the median beside the mean, since one slow run moves the mean and hardly the median;
    - the command is a list of words with no shell in between; for a pipeline, `timeit sh -c '…'`;
    - `/dev/null` for input and output, and a failed run ends it.

    Link [Benchmarks](../rationale/benchmarks.md) for timing a function rather than a program.
5. **`docs/examples.md`.** The title is `# Example programs`. Say who the section is for, that each page is one file to save and run with `cove run`, and list the two pages with one line each. Send readers new to the language to the tour and the book.
6. **`mkdocs.yml`.** Add to `nav`, between "A Tour of Cove" and "From C to Cove" (line 146):

    ```yaml
      - Example programs:
          - examples.md
          - examples/dups.md
          - examples/timeit.md
    ```

7. **Links to the section.**
    - [README.md:110](README.md#L110): a new row below the tour's, `| See small, complete programs | [Example programs](docs/examples.md) |`.
    - [docs/std/README.md](docs/std/README.md): one sentence after the one on How std compares (below the list of modules), saying that Example programs shows modules working together.
    - [docs/tour/tests-and-benchmarks.md](docs/tour/tests-and-benchmarks.md): an item in the closing list of links, above the specification.
    - [docs/book/where-to-go-next.md](docs/book/where-to-go-next.md): on line 9, add "[dups](../examples/dups.md) is one solution, to compare with yours." Under "Look things up", add an item for the section.
8. **Internal documents.**
    - [CLAUDE.md:7](CLAUDE.md#L7): add `docs/examples.md`, complete small programs that combine std modules, to the list of user documentation, and to the list of index pages in the same item. In the `make test` item, write "the commands that The Book of Cove and the example programs show".
    - [tests/CLAUDE.md:7](tests/CLAUDE.md#L7): where it describes `check_transcript`, name `docs/examples/` beside `docs/book/`, and a time in milliseconds with decimals beside a test's time.
    - [WRITING.md:28](WRITING.md#L28): below the book's rule, add one for the example programs: for readers who know the language, notes instead of teaching, and `console` blocks run as the book's are.
    - `.agents/ssot/docs-writing.md`: under Decisions, that the user asked for the section and approved a pilot of `dups` and `timeit`, the other four candidates (top-words, route, primes, mandelbrot) being decided after the pilot is read; that a program is at most 300 lines, blank lines and comments included; and that `dups` reads whole files, which its page says (user decisions, 2026-12-30). Under Plan choices, not the user's and open to change: the location, the rest of the rule for inclusion, the form of a page, plain comments, the byte comparison, and the times in a transcript.
    - [.agents/ssot/README.md:115](.agents/ssot/README.md#L115): add the section to the line on documentation writing.
9. **Checks.** Run those of Verification.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Create | `docs/examples.md` |
| Create | `docs/examples/dups.md` |
| Create | `docs/examples/timeit.md` |
| Modify | `tests/run.sh` |
| Modify | `mkdocs.yml` |
| Modify | `README.md` |
| Modify | `docs/std/README.md` |
| Modify | `docs/tour/tests-and-benchmarks.md` |
| Modify | `docs/book/where-to-go-next.md` |
| Modify | `CLAUDE.md` |
| Modify | `tests/CLAUDE.md` |
| Modify | `WRITING.md` |
| Modify | `.agents/ssot/docs-writing.md` |
| Modify | `.agents/ssot/README.md` |

---

## Expected Behaviour

`make test` checks the rows marked "page", since they are in the transcripts. The others are checked once by hand.

### `dups directory...`

| Case | Output | Exit status | Checked by |
| --- | --- | --- | --- |
| two files with the same bytes, one of the same size with others | the group: `6 bytes each:`, then a path per line, indented by two spaces | 0 | page |
| the same directory twice | each file once | 0 | page |
| a directory that is missing, beside one that is there | `dups: missing: No such file or directory` on stderr, and the copies in the other | 1 | page |
| no argument | `usage: dups directory...` on stderr | 2 | hand |
| an empty directory, or no copies | nothing | 0 | hand |
| a hard link beside its file | the file under one of its names | 0 | hand |
| a symbolic link | passed over | 0 | hand |
| a file that cannot be read, of the same size as another | its path and `Permission denied` on stderr, and the search goes on | 1 | hand |
| empty files | a group, `0 bytes each:` | 0 | hand |

Groups come with the largest files first, and the paths of a group in the order of their bytes.

### `timeit [-n runs] command [argument...]`

| Case | Output | Exit status | Checked by |
| --- | --- | --- | --- |
| `-n 5 sleep 0.05` | five lines: the runs, mean with deviation, min, median, max | 0 | page |
| `false` | `timeit: run 1 ended with status 1` on stderr | 1 | page |
| `true` | ten runs, the default | 0 | hand |
| `nosuch` | `timeit: nosuch: No such file or directory` on stderr | 1 | hand |
| `-n 1 ls`, `-n many ls`, `-x ls`, or no command | the usage, two lines on stderr | 2 | hand |
| `-n 3 ls -l` | `-l` goes to `ls` | 0 | hand |
| `-n 3 cat` | ends at once, since its input is `/dev/null` | 0 | hand |

The deviation is the sample's, which divides by one less than the number of runs. That is why `runs` is at least 2. With an even count, the median is halfway between the two times in the middle.

---

## Verification

- `make test ONLY='docs/* README.md site tools'`, with `make docs` run once before so that the `site` check is not skipped. It must list `docs/examples/dups.md:console` and `docs/examples/timeit.md:console` as `ok`, and the pages of the book as before.
- The transcript check still finds a difference: change `5 runs` to `6 runs` on `timeit`'s page, run `make test ONLY='docs/examples/timeit*'`, expect a failure, and change it back.
- The rows marked "hand", with each program built with `--cflag -fsanitize=address,undefined`. Expect no report.
- `python3 tools/docs/prose_check.py docs/examples.md docs/examples/*.md` for the word limits.
- `cove fmt --check` on each program, saved from its page, prints nothing.
- `git diff main --stat -- src lib` prints nothing.
- `make test` once at the end.

---

## Potential Challenges

- **Order of output in the transcript.** Standard output goes to a file there, so C holds it back until the program ends, and the messages on stderr come first. Both transcripts below come from such a run. Keep each command to one kind of failure, as they do.
- **`Set::insert` returns whether the key was there before,** the opposite of Rust and C++. The program names the result `found`.

---

## Critical Files

- [docs/book/a-small-grep.md](docs/book/a-small-grep.md): the precedent for a page around one program.
- [tests/run.sh:758](tests/run.sh#L758): `check_transcript`.
- [WRITING.md](WRITING.md): the rules for the prose.
- [docs/std/fs.md](docs/std/fs.md), [docs/std/os.md](docs/std/os.md) and [docs/std/hash.md](docs/std/hash.md): what the notes must agree with.

---

## Non-Goals

- The other four candidates, top-words, route, primes and mandelbrot. The user decides on them after reading the pilot.
- Changes to `std`, even where a program shows an awkward spot.
- Links from each module's page to the examples that use it. They are worth adding if the section grows.
- Options for `dups`, such as a least size or deleting, and warm-up runs or a comparison of two commands for `timeit`.

---

## Addendum A: dups.cove and its transcript

```cove
// dups.cove
import std::cli { Arg, Args };
import std::error { Error };
import std::fs;
import std::hash;
import std::io;
import std::list { List };
import std::mem::arena { Arena };
import std::ops;
import std::path;
import std::set { Set };
import std::slice { Slice };
import std::sort;
import std::string { Str, String };
import std::types { size_t, uint64_t };

// Address space for the paths. Only what they fill takes memory.
static constexpr size_t PATHS_SIZE = (size_t)1 << 32;

// A file that the walk found.
struct File {
    Str path;    // in the search's arena
    uint64_t size;
    uint64_t hash;    // of its bytes, once another file has its size
}

// What the program has found so far.
struct Search {
    Arena paths;
    List<File> files;
    Set<uint128_t> seen;    // the device and inode of each file
    bool failed;            // whether something could not be read
}

// The largest files first, and those with the same hash side by side.
static int by_size_and_hash(const File *a, const File *b) {
    if (a.size != b.size) {
        return ops::compare(b.size, a.size);
    }

    if (a.hash != b.hash) {
        return ops::compare(a.hash, b.hash);
    }

    return ops::compare(a.path, b.path);
}

impl Search {
    // Says what went wrong with a path. The search goes on without it.
    void report(Str path, Error e) {
        stderr.printf("dups: %.*s: %s\n",
                      (int)path.len, path.data, e.message());
        self.failed = true;
    }

    // Adds a file, unless it is there already by another name.
    Error add(Str path) {
        fs::Metadata info, Error e = fs::metadata(path);

        if (e.failed()) {
            return e;
        }

        bool found = false;
        found, e = self.seen.insert((uint128_t)info.device << 64 | info.inode);

        if (e.failed() || found) {
            return e;
        }

        Str kept = self.paths.copy_str(path);

        return self.files.push((File){ .path = kept, .size = info.size });
    }

    // Adds the files under a directory, but follows no links.
    // Each name is joined onto the path, and taken off again after it.
    Error walk(String *path) {
        fs::Dir entries, Error e = fs::open_dir(path.as_str());

        if (e.failed()) {
            return e;
        }

        size_t len = path.len();
        fs::Entry entry = {};

        while (entries.next(&entry)) {
            e = path::join(path, entry.name);

            if (!e.failed() && entry.kind == fs::DIRECTORY) {
                e = self.walk(path);
            } else if (!e.failed() && entry.kind == fs::REGULAR) {
                e = self.add(path.as_str());
            }

            if (e.failed()) {
                self.report(path.as_str(), e);
            }

            path.set_len(len);
        }

        return entries.close();
    }

    // Reads a file, or reports why it can't.
    (String, bool) read(Str path) {
        String bytes, Error e = fs::read_file(path);

        if (e.failed()) {
            self.report(path, e);
        }

        return bytes, !e.failed();
    }

    // Whether two files with the same hash have the same bytes too.
    bool same_bytes(Str a, Str b) {
        String left, bool left_read = self.read(a);
        defer left.free();
        String right, bool right_read = self.read(b);
        defer right.free();

        return left_read && right_read && left == right;
    }

    // Prints the copies among some files of one size.
    void print_copies(Slice<File> files) {
        size_t count = 0;    // the files read so far, kept at the front

        for (size_t i = 0; files.len > 1 && i < files.len; i++) {
            File file = files[i];
            String bytes, bool read = self.read(file.path);

            if (read) {
                file.hash = hash::rapidhash(bytes, 0);
                files[count] = file;
                count++;
            }

            bytes.free();
        }

        sort::sort_with(files[:count], by_size_and_hash);
        bool in_group = false;

        for (size_t i = 1; i < count; i++) {
            File last = files[i - 1];
            File file = files[i];
            bool same = last.hash == file.hash
                        && self.same_bytes(last.path, file.path);

            if (same && !in_group) {
                io::printf("%llu bytes each:\n", (unsigned long long)file.size);
                io::printf("  %.*s\n", (int)last.path.len, last.path.data);
            }

            if (same) {
                io::printf("  %.*s\n", (int)file.path.len, file.path.data);
            }

            in_group = same;
        }
    }
}

int main(int argc, char **argv) {
    if (argc < 2) {
        stderr.write_line("usage: dups directory...");

        return 2;
    }

    Search search = {};
    Error e = {};
    search.paths, e = Arena::reserve(PATHS_SIZE);

    if (e.failed()) {
        stderr.printf("dups: %s\n", e.message());

        return 1;
    }

    defer search.paths.release();
    defer search.files.free();
    defer search.seen.free();

    Args args = Args::make(argc, argv);
    Arg arg = {};
    String path = {};
    defer path.free();

    while (args.next(&arg)) {
        path.clear();
        e = path.append(arg.text);

        if (!e.failed()) {
            e = search.walk(&path);
        }

        if (e.failed()) {
            search.report(arg.text, e);
        }
    }

    Slice<File> files = search.files[:];
    sort::sort_with(files, by_size_and_hash);
    size_t start = 0;

    for (size_t i = 1; i <= files.len; i++) {
        if (i == files.len || files[i].size != files[start].size) {
            search.print_copies(files[start:i]);
            start = i;
        }
    }

    return search.failed ? 1 : 0;
}
```

```console
$ mkdir -p photos/old
$ echo 'a cat' > photos/cat.txt
$ echo 'a dog' > photos/dog.txt
$ cp photos/cat.txt photos/old/tom.txt
$ cove run dups.cove photos
6 bytes each:
  photos/cat.txt
  photos/old/tom.txt
$ cove run dups.cove photos photos missing; echo $?
dups: missing: No such file or directory
6 bytes each:
  photos/cat.txt
  photos/old/tom.txt
1
```

## Addendum B: timeit.cove and its transcript

```cove
// timeit.cove
import std::cli { Arg, Args };
import std::error { Error };
import std::fmt;
import std::fs;
import std::io;
import std::libc::math { sqrt };
import std::list { List };
import std::os;
import std::slice { Slice };
import std::sort;
import std::string { Str };
import std::time;
import std::types { int64_t, size_t };

// Enough for a first impression of a short command.
static constexpr int64_t DEFAULT_RUNS = 10;

// What the runs of a command took, in milliseconds.
struct Summary {
    double mean;
    double deviation;    // the standard deviation of a sample
    double min;
    double median;
    double max;
}

static int usage() {
    stderr.write_line("usage: timeit [-n runs] command [argument...]");
    stderr.write_line("runs is 2 or more, and 10 when left out");

    return 2;
}

// Sums up at least two times. Leaves them sorted.
static Summary summarize(Slice<time::Duration> times) {
    sort::sort(times);
    double sum = 0;

    for (size_t i = 0; i < times.len; i++) {
        sum += (double)times[i];
    }

    double mean = sum / (double)times.len;
    double squares = 0;

    for (size_t i = 0; i < times.len; i++) {
        double distance = (double)times[i] - mean;
        squares += distance * distance;
    }

    // With an even count, the median lies between the two in the middle.
    size_t middle = times.len / 2;
    double low = (double)times[(times.len - 1) / 2];
    double median = (low + (double)times[middle]) / 2;
    double unit = time::MILLISECOND;

    return (Summary){
        .mean = mean / unit,
        .deviation = sqrt(squares / (double)(times.len - 1)) / unit,
        .min = (double)times[0] / unit,
        .median = median / unit,
        .max = (double)times[times.len - 1] / unit,
    };
}

// Runs the command once for each time, without input or output.
// Returns false, after a message, when a run fails.
static (bool, Error) time_runs(Slice<const Str> command,
                               Slice<time::Duration> times) {
    io::Fd null, Error e = fs::open("/dev/null", io::READ_UPDATE);

    if (e.failed()) {
        return false, e;
    }

    defer (void)null.close();    // it holds nothing that could be lost
    os::Redirects quiet = { .input = null, .output = null };

    for (size_t i = 0; i < times.len; i++) {
        time::Instant start = time::Instant::now();
        os::Status status = {};
        status, e = os::run(command, &quiet);
        times[i] = start.elapsed();

        if (e.failed()) {
            return false, e;
        }

        if (!status.success()) {
            stderr.printf("timeit: run %zu ended with status %d\n",
                          i + 1, status.code());

            return false, e;
        }
    }

    return true, e;
}

int main(int argc, char **argv) {
    Args args = Args::make(argc, argv);
    Arg arg = {};
    int64_t runs = DEFAULT_RUNS;
    bool more = args.next(&arg);

    if (more && arg.text == "-n") {
        Str value, _ = args.value();
        int64_t number, Error e = fmt::parse_int(value);

        if (e.failed() || number < 2) {
            return usage();
        }

        runs = number;
        more = args.next(&arg);
    }

    if (!more || arg.is_option) {
        return usage();
    }

    List<Str> command = {};
    defer command.free();
    List<time::Duration> times = {};
    defer times.free();
    Error e = command.push(arg.text);
    Slice<char *> rest = args.rest();

    for (size_t i = 0; i < rest.len && !e.failed(); i++) {
        e = command.push(rest[i].to_str());
    }

    if (!e.failed()) {
        e = times.resize((size_t)runs, 0);
    }

    bool done = false;

    if (!e.failed()) {
        done, e = time_runs(command[:], times[:]);
    }

    if (e.failed()) {
        stderr.printf("timeit: %.*s: %s\n",
                      (int)arg.text.len, arg.text.data, e.message());
    }

    if (!done) {
        return 1;
    }

    Summary took = summarize(times[:]);
    io::printf("%zu runs\n", times.len());
    io::printf("mean    %10.3f ms, deviation %.3f ms\n",
               took.mean, took.deviation);
    io::printf("min     %10.3f ms\n", took.min);
    io::printf("median  %10.3f ms\n", took.median);
    io::printf("max     %10.3f ms\n", took.max);

    return 0;
}
```

```console
$ cove run timeit.cove -n 5 sleep 0.05
5 runs
mean        51.836 ms, deviation 0.832 ms
min         50.895 ms
median      51.860 ms
max         52.768 ms
$ cove run timeit.cove false; echo $?
timeit: run 1 ended with status 1
1
```

---

## Notes

[^one-copy]: A second copy of a program in `examples/` would need a check that both are equal, or a build step that
    puts the file into the page. A reader can copy the block from the page with one click.

[^size]: The first outline said about 150 lines in all; the user set 300. Cove's conventions ask for braces around every body and blank
    lines around every block, so 159 lines of code take 219 lines in `dups`. Leaving out the set, the byte comparison or
    the error reports would make it shorter, and wrong in a case that a user meets.

[^collision]: Comparing neighbours only means that a collision can hide a copy: if A, B and A' share a hash and B sorts
    between the other two, A and A' are not compared. That needs two different files with equal sizes and equal 64-bit
    hashes. Comparing every pair would close it, at the price of a second loop. No wrong copy is ever printed.

[^streaming]: `crc32::update` can hash a file block by block, and a second loop could compare two files that way. Both
    together add about 35 lines for reading, which hide the steps that the page is about. `std` has no other hash that
    takes its input in blocks.

[^exercise]: Swapping the exercise for another was the alternative. The reader of the book loses nothing by the link,
    and gains a solution. The exercise asks for one directory, so `dups` goes further than it.
