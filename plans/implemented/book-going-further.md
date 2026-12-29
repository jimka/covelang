---
depends-on: [vector-operand-errors]
---

# The Book of Cove, Part 6: Going further — Implementation Plan

## Overview

Part 6 of The Book of Cove follows [docs/book/a-key-value-server.md](docs/book/a-key-value-server.md) and ends the book. It takes a reader who knows Parts 1 to 5 through calling C, vectors and matrices, and measuring, and makes the log analyser of Part 4 about 3.5 times as fast. This plan holds every program with its real output, one finished chapter as the model, and for each other chapter what it explains and in what order. The implementer writes the prose.

It adds nine pages to `docs/book/`, the last a short farewell, and changes a few sentences elsewhere.

It also adds a check to `make test`, which follows the two pages that change the log analyser as a reader would, and zlib to the test image, so that every program of Part 6 is checked.

**Budget.** `src/` and `lib/`: 0 lines. `tests/`: a new script of 83 lines, 65 of them code, and 23 more lines in `tests/run.sh`; 1 line and one sentence in the `Dockerfile`. Text: at most 3,820 words over the nine pages, counted by `python3 tools/docs/prose_check.py`, which leaves out code blocks. The other changed pages of the book together may grow by at most 30 words.

---

## Architecture Decisions

### The form of Parts 1 to 5 is kept

The precedent is [plans/implemented/book-systems.md](plans/implemented/book-systems.md), and behind it [plans/implemented/book-of-cove-pilot.md](plans/implemented/book-of-cove-pilot.md), whose sections "The shape of a chapter" and "The tone" apply word for word. One page per chapter, one idea per page. A `console` block is run by `make test` and compared; a `text` block is not. Programs use full names such as `io::printf`, and code lines have at most 80 characters.

### The three pages on speed come last, in one line

Calling C, then vectors and matrices, stand on their own. The last three chapters are one story about one program: measure it, find the slow part, share the work. Nothing comes between them.

### C is taught through one function, then one library

The first page calls `fnmatch`, which is in C's own library, so nothing has to be installed and `make test` can run it. The second uses zlib through pkg-config. Wrapping a C file of one's own is only a link, as Cove doesn't compile C files itself.

### zlib's page is checked where zlib is installed

`zlib1g-dev` goes into the Dockerfile's test stage, so CI checks the page on x86-64 and on Arm. On a machine where `pkg-config --exists zlib` fails, `tests/run.sh` prints a `SKIP` line for each of the page's two checks, with the package to install.[^skip]

The size of packed data differs between versions of zlib and with zlib-ng. So the program says only whether packing makes a file smaller. That is the same everywhere for the page's two files: one repeats a word 16 times, and the other has 6 bytes, and zlib's frame alone takes 6, so with any content the packed form is larger.

### Messages of the branch `vector-operand-errors` are copied, never quoted from here

That branch gives Cove its own words for three mistakes that the pages show: a `Str` passed to a C text, a library that isn't linked, and a `double` beside a `float` vector. Wherever this plan says **copy the message**, make the mistake with the compiler of that branch's result, and paste what it prints.

### The slow part is found with `time::Instant`, not with a profiler

The reader times three steps, then leaves out one table at a time and measures again. perf needs its own installation, a setting of the system and a viewer.[^perf] The page links to [Profiling](docs/profiling.md).

### The changes to `logstats` are shown as fragments, and a script follows them

The reader has the project from Part 4. Pages 7 and 8 show only what changes, never a whole old file again. The new script `tests/book_logstats.py` does what the pages say, and `make test` runs it as `docs/book/logstats`.[^base]

The sentence before each `cove` block of these two pages says where the block goes, in one of four forms. Reader and script both follow them, so **use these words exactly**, each as a paragraph of its own right before the block:

| Sentence | Then | What the script does |
| --- | --- | --- |
| ``Save this as `source/parts.cove`:`` | one block | writes the file |
| ``In `source/main.cove`, change this:`` | a block, `to this:`, a block | replaces the first block, which the file must hold exactly once |
| ``In `source/main.cove`, add this above `<line>`:`` | one block | puts the block above that line, which the file must hold exactly once |
| ``For a moment, in `source/report.cove`, change this:`` | a block, `to this:`, a block | replaces, builds, and takes the change back |

`<line>` is the whole line without its indentation. Other sentences may stand before these. A `cove` block without such a sentence is an error, so what only explains goes into the prose or a `text` block. New files carry no `// parts.cove` line, as the page's own check would then compile them alone.

A `text` block whose first line begins with `$ cove` is a stage that the reader builds. There, and at the end of each page, the script builds the program with warnings as errors, runs its tests, and compares its report on a small log with that of Part 4's program. So a page shows such a block only where the program is whole.

### No vectors in the log analyser

Its time goes to looking up texts, not to arithmetic. `Map` and `cut` already use vector instructions inside. The page says so in one sentence, so that nobody misses them.

### What depends on the machine

All times are in prose, tables and `text` blocks, each page saying once that they come from one computer. The `console` blocks print nothing that depends on speed, load or the number of cores. All vector and matrix output is of values that a `float` holds exactly, so it is the same on x86-64 and Arm.

---

## The chapters

A cap is a hard maximum by `prose_check.py`. The page order is the order of the `Next:` links.

| # | Page `docs/book/…` | Title | The one idea | Program | Cap |
| --- | --- | --- | --- | --- | --- |
| 1 | `calling-c.md` | Calling C | C's functions are yours too | `pick.cove` | 430 |
| 2 | `a-c-library.md` | A C library | install it, name it, wrap it | `squeeze.cove` | 400 |
| 3 | `vectors.md` | Vectors | one value that holds several numbers | `sunset.cove` | 430 |
| 4 | `many-numbers-at-once.md` | Many numbers at once | vectors for speed, and when they don't help | project `numbers` | 430 |
| 5 | `matrices.md` | Matrices | a matrix moves points | `turn.cove` | 400 |
| 6 | `the-release-build.md` | The release build | measure the whole program | `big_log.cove` | 330 |
| 7 | `finding-the-slow-part.md` | Finding the slow part | measure, change one thing, measure again | `logstats`, fragments | 550 |
| 8 | `a-faster-log-analyser.md` | A faster log analyser | share the work between threads | `logstats`, fragments and two new files | 650 |
| 9 | `where-to-go-next.md` | Where to go next | the end of the book | – | 200 |

### 1. Calling C

[The sample chapter](#sample-chapter-docsbookcalling-cmd) is complete.

### 2. A C library

First the installation, in an `sh` block:

```sh
sudo apt install pkg-config zlib1g-dev
```

Then the program and its runs:

```cove
// squeeze.cove
import c "zlib.h" pkg "zlib";
import std::cli { Arg, Args };
import std::error { Error };
import std::fs;
import std::io;
import std::list { List };
import std::string { Str, String };
import std::types { size_t, uint8_t };

// How many bytes a text takes when zlib has packed it.
(size_t, Error) packed_size(Str text) {
    size_t size = compressBound(text.len);
    List<uint8_t> room = {};
    defer room.free();
    Error e = room.resize(size, 0);

    if (e.failed()) {
        return 0, e;
    }

    int result = compress(room.data_mut(), &size, (const uint8_t *)text.data,
                          text.len);

    if (result != Z_OK) {
        return 0, error::from_std(error::OUT_OF_MEMORY);
    }

    return size, e;
}

int main(int argc, char **argv) {
    Args args = Args::make(argc, argv);
    Arg arg = {};

    if (!args.next(&arg)) {
        stderr.write_line("usage: squeeze file");

        return 2;
    }

    String text, Error e = fs::read_file(arg.text);
    defer text.free();
    size_t size = 0;

    if (!e.failed()) {
        size, e = packed_size(text);
    }

    if (e.failed()) {
        stderr.printf("squeeze: %s\n", error::message(e));

        return 1;
    }

    io::write_line(size < text.len() ? "worth packing" : "leave it as it is");

    return 0;
}
```

```console
$ printf 'na na na na na na na na na na na na na na na\n' > song.txt
$ cove run squeeze.cove song.txt
worth packing
$ echo hello > note.txt
$ cove run squeeze.cove note.txt
leave it as it is
```

New, in this order:

- zlib packs data so that it takes less room, mostly by not writing the same thing twice. It is behind `.zip` and `.png` files. It isn't part of C's own library, so it is installed first. A package whose name ends in `-dev` brings the header, which you need to build a program.
- A C library has two halves: the header, which lists the functions, and the machine code. Putting the machine code into your program is called **linking**.
- `pkg "zlib"` does both. `pkg-config` is a small program that knows where installed libraries are. Cove asks it.
- Without `pkg "zlib"`, the header is found but the code isn't. **Copy the message** from that change into a `text` block, and leave out the lines that a reader can't use.
- `packed_size` is a **wrapper**: a Cove function around the C one. Only it knows the C rules. The rest of the program sees a `Str` and an `Error`.
- What the wrapper has to do for C, line by line:
    - `compressBound` says how much room the packed data may need. C functions rarely get memory for you, so the list `room` is that memory. `resize(size, 0)` gives it that many zeroes, and `data_mut()` is a pointer to the first that C may write through.
    - `&size` goes in as the room there is, and comes back as the room that was used.
    - zlib calls a byte `unsigned char`, which is `uint8_t`, a number from 0 to 255. `(const uint8_t *)text.data` is a cast of a pointer: the same bytes, read as that type.
    - `text.len` goes along, so this text needs no zero byte at its end.
    - `Z_OK` is one of zlib's own codes. The room is always large enough here, so the only failure left is too little memory, and the wrapper returns that as an `Error`.
- For a larger program: put the `import c` line and the wrappers in a module of their own. Then no other file has to know about C.

No "underneath" section. Exercise: print both sizes. On our machine, `/usr/share/common-licenses/GPL-3`, a text of 35149 bytes, packs into 12118; another version of zlib may give another number.

Links: [Packages](docs/build/projects.md#packages) for libraries without pkg-config; [Calling C from Cove](docs/from-c/calling-c-from-cove.md).

### 3. Vectors

```cove
// sunset.cove
import std::io;

typedef float<3> Color;    // red, green and blue, each from 0 to 255

void print_color(Color color) {
    io::printf("red %3.0f, green %3.0f, blue %3.0f\n", color.x, color.y,
               color.z);
}

int main() {
    Color day = { 80, 160, 240 };
    Color evening = { 240, 80, 40 };

    for (int step = 0; step <= 4; step++) {
        float share = (float)step / 4;
        Color sky = day + (evening - day) * share;
        print_color(sky);
    }

    return 0;
}
```

```console
$ cove run sunset.cove
red  80, green 160, blue 240
red 120, green 140, blue 190
red 160, green 120, blue 140
red 200, green 100, blue  90
red 240, green  80, blue  40
```


New, in this order:

- The problem: the sky's colour from day to evening. A colour on a screen is three numbers: red, green, blue. Moving from one to the other is the same calculation three times.
- `float<3>` is a **vector**: one value that holds three `float`s. Each of them is a **lane**. The number is part of the type, and may be 2, 3, 4, 8 or 16 for `float`.
- `float` is new too: a smaller `double`, with about 7 digits. Four bytes instead of eight. It is the usual type here, because twice as many fit. Colours and positions need no more digits.
- `typedef` gives a type a second name. `Color` says what the three numbers mean.
- `+`, `-` and `*` work lane by lane. `(evening - day) * share` multiplies every lane by the one number. So the line reads as one says it: start at day, and go that share of the way to evening. Show one step by hand, for `share` 0.25: `80 + 160 * 0.25 = 120`.
- **The number must be a `float`.** A literal such as `0.25` is fine. A variable of type `double` or `int` isn't. **Copy the message** from the change `double share = (double)step / 4;` into a `text` block. If the message shows the remedy, don't repeat it in the prose.
- `.x`, `.y`, `.z` and `.w` are the lanes, also for colours. Several letters give a new vector: `color.zyx` is the colour with red and blue swapped.
- `==` compares all lanes and gives one `bool`. `<` doesn't: it gives an answer for each lane, so compare lanes, as in `a.x < b.x`.
- Two vectors of different sizes don't mix. A vector isn't a list either: for an unknown number of values, use a `List`.
- `import std::math;` adds methods such as `length()` and `dot()`. `(evening - day).length()` is how far the two colours are apart, 268.3.

"Underneath": a processor can calculate with four or more numbers in one step. A vector says which ones belong together. The next chapter uses that.

Exercises: swap red and blue in every step with `.zyx`; make a sky that is half as bright.

Links: [Vector types](docs/spec/7-11-vector-types.md), [std::math](docs/std/math.md).

### 4. Many numbers at once

```console
$ cove init numbers
created project 'numbers'
$ cd numbers
```

```cove
// average.cove
import std::slice { Slice };
import std::types { size_t };

// Adds the values one by one.
float one_by_one(Slice<const float> values) {
    float sum = 0;

    for (size_t i = 0; i < values.len; i++) {
        sum += values[i];
    }

    return sum / (float)values.len;
}

// Adds the values four at a time.
float by_four(Slice<const float> values) {
    float<4> sums = {};
    size_t i = 0;

    while (i + 4 <= values.len) {
        float<4> next = { values[i], values[i + 1], values[i + 2],
                          values[i + 3] };
        sums += next;
        i += 4;
    }

    float sum = sums.x + sums.y + sums.z + sums.w;

    while (i < values.len) {
        sum += values[i];
        i++;
    }

    return sum / (float)values.len;
}
```

```cove
// average_test.cove
import average;
import std::bench;
import std::test;
import std::types { size_t };

[[test]] void both_give_the_average() {
    float values[] = { 4, 8, 6, 2, 9, 7, 6 };

    test::equal<float>(average::one_by_one(values), 6);
    test::equal<float>(average::by_four(values), 6);
}

[[bench]] void add_one_by_one() {
    float values[1000] = {};
    bench::Bench bench = bench::start("one by one");

    for (size_t n = bench.next(); n > 0; n = bench.next()) {
        for (size_t i = 0; i < n; i++) {
            bench::keep(&values);
            float result = average::one_by_one(values);
            bench::keep(&result);
        }
    }
}

[[bench]] void add_by_four() {
    float values[1000] = {};
    bench::Bench bench = bench::start("four at a time");

    for (size_t n = bench.next(); n > 0; n = bench.next()) {
        for (size_t i = 0; i < n; i++) {
            bench::keep(&values);
            float result = average::by_four(values);
            bench::keep(&result);
        }
    }
}
```

```console
$ cove test -j 1
ok   average_test::both_give_the_average (2 ms)
1 passed, 0 failed, 0 skipped
```


Then the benchmark, in a `text` block. Paste the implementer's own numbers:

```text
$ cove test --bench -j 1
ok   average_test::add_one_by_one (261 ms)
one by one                     695.66 ns/op  ±0.9%
ok   average_test::add_by_four (241 ms)
four at a time                 153.97 ns/op  ±2.2%
2 passed, 0 failed, 0 skipped
```

New, in this order:

- The problem: the average of many measurements. `one_by_one` is the loop that everybody writes.
- `by_four` keeps four sums. A picture in a `text` block, with the first eight values of the test's kind:

    ```text
    values   4 8 6 2 | 9 7 6 5
    sums     4 8 6 2
    then    13 15 12 7
    ```

- The loop takes four values while four are left. Then the four sums become one. The last loop takes the values that are over, at most three. The test has seven values, so that both loops run.
- The benchmark is that of [Tests and benchmarks](docs/book/tests-and-benchmarks.md). A thousand values take about 154 ns instead of 696, so 4.5 times as fast.
- **Why the compiler doesn't do this itself.** Adding `float`s in another order can round differently, so the last digit may change. The compiler doesn't reorder them without being told to. You may decide that it doesn't matter. The test uses small whole numbers, which are exact.
- **When it doesn't help.** Whole numbers have no such rounding. Change every `float` to `int`, and the compiler works with many at a time on its own. On our machine, `one_by_one`, the plain loop, then takes 25 ns, and `by_four`, the one with the vector, 41. So the vector makes it slower. So write the plain loop first, measure, and keep the vector only if it wins.
- Many of `std`'s functions, such as `cut` and the lookup in a `Map`, work this way inside.

No "underneath" section. Exercise: use `float<8>`, and measure. `sums[i]` is a lane by its number, for vectors with more than four lanes.

Links: [Vector types](docs/spec/7-11-vector-types.md); [Copies per instruction set](docs/spec/7-18-copies-per-instruction-set.md) for processors with wider vectors.

### 5. Matrices

```cove
// turn.cove
import std::io;
import std::slice { Slice };
import std::types { size_t };

typedef float<2> Point;    // x to the right, y upwards
typedef float<2,2> Matrix;

// Whether one of the points, moved by the matrix, is at this place.
bool is_drawn(Slice<const Point> points, Matrix matrix, Point place) {
    for (size_t i = 0; i < points.len; i++) {
        if (matrix * points[i] == place) {
            return true;
        }
    }

    return false;
}

// Draws points, moved by a matrix. The middle of the picture is 0, 0.
void draw(Slice<const Point> points, Matrix matrix) {
    for (int y = 2; y >= -2; y--) {
        for (int x = -2; x <= 2; x++) {
            Point place = { (float)x, (float)y };
            io::write(is_drawn(points, matrix, place) ? " #" : " .");
        }

        io::write_line("");
    }
}

int main() {
    Point arrow[] = {
        { -2, 0 }, { -1, 0 }, { 0, 0 }, { 1, 0 }, { 2, 0 }, { 1, 1 }, { 1, -1 }
    };
    Matrix same = { { 1, 0 }, { 0, 1 } };
    Matrix left = { { 0, 1 }, { -1, 0 } };

    draw(arrow, same);
    io::write_line("Turned left:");
    draw(arrow, left);
    io::write_line("Turned left twice:");
    draw(arrow, left * left);

    return 0;
}
```

```console
$ cove run turn.cove
 . . . . .
 . . . # .
 # # # # #
 . . . # .
 . . . . .
Turned left:
 . . # . .
 . # # # .
 . . # . .
 . . # . .
 . . # . .
Turned left twice:
 . . . . .
 . # . . .
 # # # # #
 . # . . .
 . . . . .
```


New, in this order:

- The problem: turn a picture. The arrow is seven points, each a `float<2>`: how far right, how far up. The middle is 0, 0.
- A **matrix** says where points go. `float<2,2>` has two columns, each a `float<2>`. The first is where the point one step to the right goes, the second where the point one step up goes. All other points follow from these two.
- Read `left` that way: right goes to `{ 0, 1 }`, which is up. Up goes to `{ -1, 0 }`, which is left. That is a quarter turn. And `same` leaves both where they are.
- `matrix * point` moves a point. Show it once with numbers: `{ 1, 1 }` is one right and one up, so it goes to `{ 0, 1 } + { -1, 0 }`, which is `{ -1, 1 }`.
- `left * left` is one matrix that does both. A program can join many steps into one matrix, and then move each point only once. The one on the right happens first, so the order matters.
- Each column has braces of its own. The matrix comes first in `matrix * point`; the other way round is allowed too, and means something else.
- `is_drawn` compares with `==`, which is safe as all these numbers are whole. After a turn by another angle, the numbers are rounded, so compare with some room.
- Games and 3D pictures use `float<4,4>`. `std::math` has functions that make such matrices, for turning, moving and looking through a camera.

No "underneath" section. Exercises: a matrix that mirrors the arrow, so that it points left while up stays up; multiply it with `left` in both orders and draw both.

Links: [std::math](docs/std/math.md), [Matrix types](docs/spec/7-17-matrix-types.md).

### 6. The release build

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


Then the measurement, in a `text` block. `big_log.cove` lies beside the folder `logstats`:

```text
$ cove run big_log.cove 3000000 > big.log
$ cd logstats
$ cove build
$ time build/debug/logstats ../big.log > report.txt

real	0m1.754s
$ cove build --release
$ time build/release/logstats ../big.log > report.txt

real	0m0.412s
```

The real output of `time` has two more lines, `user` and `sys`. Replace the figures by the implementer's.

New, in this order:

- Back to `logstats` from [A log analyser](docs/book/a-log-analyser.md). A log of seven lines takes no time. To see what is slow, you need a large one. `big_log.cove` makes three million lines, 100 MB. Delete it when you are done with Part 6.
- `random::Rng::make(1)` starts from a number that you give, so the log is the same each time. That matters: two measurements can only be compared if the work was the same.
- `%02d` fills up with zeroes. `rng.below(50) == 0 ? 500 : 200` makes about every fiftieth request fail.
- `time` in front of a command says how long it took. Look at `real`. `cove build` makes the program and doesn't run it; the program lies in `build/debug/` or `build/release/`. `cove run` would count Cove's own work too.
- Four times as fast, without a change. In the debug build, the machine code follows your lines one by one, so that a debugger can show them. In the release build, the compiler takes its time: it puts small functions into their callers, keeps values where the processor reaches them fastest, and leaves out what isn't needed.
- What stays: square brackets on a slice, a `Str` or a list check the position in both builds.
- So always measure the release build, and give others that one. Work with the debug build.
- Measure several times. Here the runs were between 0.39 and 0.45 s. The first is often slower, as the file has to come from the disk. A difference that is smaller than that spread is no difference.

No "underneath" section. Exercise: measure your `minigrep` from [A small grep](docs/book/a-small-grep.md) on `big.log`, in both builds. The implementer checks the project's name on that page.

Link: [cove.project](docs/build/projects.md#coveproject) for the settings of the two builds.

### 7. Finding the slow part

The page opens with a question: `logstats` takes 0.4 s. It reads a file, cuts lines, reads numbers, fills three tables, sorts and prints. Which of these would you make faster? Write down your guess.

The blocks and the sentences before them, in the order of the page. The prose goes between them.

**First step: time the three parts.** Every build from here on prints the times.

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

```text
$ cove build --release
$ build/release/logstats ../big.log > report.txt
read 0.048 s
add_log 0.358 s
print 0.001 s
```

**Second step: leave out one table at a time.** `add_log` does several things for each line, too short to time one by one.

For a moment, in `source/report.cove`, change this:

```cove
        Error e = self.pages.add(request.page, request);
```

to this:

```cove
        Error e = {};    // self.pages.add(request.page, request);
```

The other two tables are left out in the same way, each with its own line of `add_request` behind `//`. The page says so in words, without blocks. The results:

| Left out | `add_log` |
| --- | --- |
| nothing | 0.36 s |
| the pages | 0.12 s |
| the statuses | 0.35 s |
| the visitors | 0.29 s |
| all three | 0.06 s |

**Third step: another container.**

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

```text
$ cove test
$ cove build --release
$ build/release/logstats ../big.log > with_map.txt
read 0.047 s
add_log 0.154 s
print 0.001 s
$ cmp report.txt with_map.txt
```

The page ends with this table:

| | `add_log` | the whole program |
| --- | --- | --- |
| `OrderedMap` | 0.36 s | 0.41 s |
| `Map` | 0.15 s | 0.21 s |

What to say, in this order:

- `print_step` writes to `stderr`, so the report stays clean. It takes a pointer to `start`, as it starts the clock again for the next part.
- Sorting and printing take a thousandth of a second. A faster sort would gain nothing. Reading is 0.05 s.
- What the table of the second step says: cutting three million lines and reading their numbers takes 0.06 s together. The pages alone cost 0.24 s, twice as much as all the rest of `add_log`. After measuring, put each line back.
- Why the pages: an `OrderedMap` compares a key with several others on the way, as [Ordered maps](docs/book/ordered-maps.md) said. There are 3,000 pages, and all begin with `/page/`, so each comparison looks at many letters. The three million requests do that again and again. The statuses have only two keys, and numbers.
- Does the program need the order of the keys? `ranking` sorts the groups anyway. So a `Map` will do. `K` still needs `ops::Ord`, for groups with equally many requests.
- If you forget a bound, Cove names it. Quote the first line of the message in a `text` block, copied from the change without the new bounds:

    ```text
    source/groups.cove:58:5: error: 'K' does not satisfy the bound 'Hash' of type parameter 'K' of 'Map' (spec 8.7)
    ```

- Check that nothing else changed: `cove test` passes, and the report is the same file as before. `cmp` prints nothing when two files are equal.
- The habit, as a short list: measure; change one thing; measure again; compare the results; if it isn't faster, take the change back.
- The numbers are from one machine. With another log, they differ: with 30 pages instead of 3,000, the gain was only 0.23 to 0.20 s.

No "underneath" section. Exercises: make a log with 30 pages, and measure both containers; measure what leaving out the statuses gains now.

Links: [Choosing a container](docs/book/choosing-a-container.md); [Profiling](docs/profiling.md), whose tool names the slow lines without changing the program.

### 8. A faster log analyser

The page opens with the state of things: 0.21 s, most of it in `add_log`, on one core. The log can be cut into parts, and each part be read by a thread of its own. Then the parts are added together.

The blocks and the sentences before them, in the order of the page. The prose goes between them.

**Adding up:**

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

**The parts:**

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

**The program:**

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

**The test:**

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

```text
$ cove test -j 1
ok   parts_test::cuts_only_between_lines (2 ms)
ok   parts_test::adds_the_parts_together (2 ms)
ok   report_test::puts_the_busiest_page_first (2 ms)
ok   report_test::counts_the_lines_it_cannot_read (2 ms)
4 passed, 0 failed, 0 skipped
```

**The result,**[^times] with `PARTS` changed and the program built again each time:

| Threads | The whole program |
| --- | --- |
| no `parts.cove` | 0.21 s |
| 1 | 0.22 s |
| 2 | 0.15 s |
| 4 | 0.12 s |
| 8 | 0.12 s |
| 16 | 0.13 s |

And the whole way:

| Change | Time |
| --- | --- |
| the debug build | 1.76 s |
| the release build | 0.41 s |
| a `Map` for the pages | 0.21 s |
| four threads | 0.12 s |

What to say, in this order:

- **No shared table.** With one `Report` and a mutex, the threads would wait for each other at every line. So each has a report of its own, and nobody waits. No lock is needed: until the join, only the thread uses its part, and after it, only `main`.
- **`merge`** adds a whole report to another. The order of the parts doesn't matter for sums, or for the largest value.
- **`cut_log`** cuts at about the right place, and then goes on to the end of that line. Otherwise a line would be split between two threads, and both would count it as bad. The parts are views, so nothing is copied. `rest.len / (parts.len - i)` divides what is left by the parts that are left.
- **`add_log`** is the pattern of [Threads](docs/book/threads.md): tasks in an array, started, joined. If a thread can't start, the ones that run are joined first, as they use `parts`. Then every part's own report is freed, whatever happened.
- `parts::cut_log` is `static`, and the test can call it all the same.
- **Why not four times as fast.** The parts themselves take 0.06 s instead of 0.15. But the file is still read by one thread, 0.05 s, and that doesn't get shorter. Whatever can't be shared sets the limit.
- **More threads didn't help.** Eight were no faster than four on a machine with 12 cores, and sixteen were slower: more reports to fill and to add up. So the page keeps four.
- Vectors have no place here: the time goes to finding texts, not to arithmetic, and `Map` and `cut` use them inside already.
- **Was it worth it?** The first change was a few words, and saved 0.2 s. The threads are a new file of about 80 lines, and three methods, and saved 0.09. For a log of 100 MB, nobody notices. Stop when it is fast enough: each change makes a program harder to read.
- Run it once with ThreadSanitizer, as in [Sharing between threads](docs/book/sharing-between-threads.md), on a shorter log. It reports nothing.

Exercises: let `main` take one of the parts itself, so that it needs one thread less; take the calls of `print_step` out again, now that they have done their work.

Links: [std::thread](docs/std/thread.md), [How std compares](docs/performance.md).

### 9. Where to go next

A page without a program. It says, in this order:

- What the reader can do now, in two or three plain sentences: programs of several files, with tests; memory; threads; the network; C.
- Write something of your own. Three ideas of a fitting size: a program that finds files that are there twice (directories, a map, `std::hash`); a feed of the day's weather or bus times from a file; a second version of a program from this book with what you know now.
- Where to look things up, as a list: [the standard library](docs/std/README.md); [the API reference](docs/api/README.md); [the specification](docs/spec.md) for the exact rules; [the rationale](docs/rationale.md) for why Cove is as it is; [the code conventions](docs/conventions.md), whose doc comments the book left out; [From C to Cove](docs/from-c.md) for reading C.
- [Editors and debugging](docs/editors.md), for those who still use a plain editor.
- Where to report a mistake in the book or in Cove: the repository on GitHub.
- One closing sentence. No praise of the language or of the reader.

The implementer checks that each linked page exists under that path.

---

## Sample chapter: `docs/book/calling-c.md`

Copy this text as it is, but for the line `COPY THE MESSAGE`: put there what the compiler prints for that change. Its links to other chapters need those pages to exist.

````markdown
# Calling C

C is an older language than Cove, and your computer has thousands of functions written in it. A Cove program can call them like its own. This one prints the names that end in `.txt`, and leaves the work to a C function, `fnmatch`:

```cove
// pick.cove
import c "fnmatch.h";
import std::cli { Arg, Args };
import std::error { Error };
import std::io;
import std::string { Str, String };

// Whether a file name matches a pattern such as "*.txt".
(bool, Error) matches(Str name, const char *pattern) {
    String copy, Error e = String::from(name);
    defer copy.free();

    if (e.failed()) {
        return false, e;
    }

    return fnmatch(pattern, copy.data(), FNM_PERIOD) == 0, e;
}

int main(int argc, char **argv) {
    Args args = Args::make(argc, argv);
    Arg arg = {};

    while (args.next(&arg)) {
        bool found, Error e = matches(arg.text, "*.txt");

        if (e.failed()) {
            stderr.printf("pick: %s\n", error::message(e));

            return 1;
        }

        if (found) {
            io::write_line(arg.text);
        }
    }

    return 0;
}
```

```console
$ cove run pick.cove notes.txt photo.jpg .old.txt list.txt
notes.txt
list.txt
```

## Finding out what it does

C has no modules. A C function is listed in a **header**, a file whose name ends in `.h`. `import c "fnmatch.h";` reads that file. After that, you call `fnmatch` by its plain name, without `::`.

Most C functions have a page in the system's manual. Install it with `sudo apt install manpages-dev`, and type `man 3 fnmatch`. The 3 stands for the part about functions. The page begins with the header to import and this line:

```c
int fnmatch(const char *pattern, const char *string, int flags);
```

You can read it already: three parameters, and an `int` as the result. Further down, the page says that the result is 0 when the name matches, and another number when it doesn't.

## Texts for C

`const char *` is C's kind of text, the one that `%s` prints. It is only a pointer to the first byte. The text goes on until a zero byte.

- **A text in quotes** has that byte, so `"*.txt"` can be passed as it is.
- **A `String`** has it too. `copy.data()` gives the pointer.
- **A `Str`** may lack it, as it can be a piece of a longer text. So `matches` copies `name` to a `String` first.

If you pass `name` itself, Cove stops you:

```text
COPY THE MESSAGE: from the change of `copy.data()` to `name`
```

`name.data` would get past Cove. But then `fnmatch` reads on until it happens to find a zero byte.

## Names in capitals

`FNM_PERIOD` is a **macro**, C's way to give a value a name. The header brings it along. It says that `*` must not match a dot at the beginning, so `.old.txt` is left out. Pass 0 if you want no such rule.

## What Cove can't check

Cove checks the number of arguments and their types. The rest is only in the manual:

- A C function returns no `Error`. It has its own way to say that it failed, and Cove doesn't warn you if you drop the result.
- Some functions give you memory that you must free. The manual says how.

So look in `std` first. Much of it calls C for you, with an `Error` where one is due.

## Exercises

1. Take the pattern from the command line, as the first word. It is a `Str` then. Put it in single quotes when you run the program, `'*.txt'`, or the terminal replaces it with the names of files.

[Calling C from Cove](../from-c/calling-c-from-cove.md) has the details, and [std::libc](../std/libc.md) lists the headers of C's own library.

Next: [A C library](a-c-library.md)
````

---

## Changes to other pages

| File | Now | Becomes |
| --- | --- | --- |
| `docs/book/a-key-value-server.md:461` | "That is the end of Part 5. Part 6, which is not written yet, is about going further: calling C, measuring speed, and vectors and matrices. There you will make the log analyser faster." | "That is the end of Part 5. Part 6 is about going further: calling C, vectors and matrices, and measuring speed. There you will make the log analyser faster.", a blank line, and `Next: [Calling C](calling-c.md)` |
| `docs/book/tests-and-benchmarks.md:138` | "Part 6 will say more." | "[Finding the slow part](finding-the-slow-part.md) says more." |
| `docs/book.md:28` | "The book is being written. Chapters with a link are ready; the others are planned and may change." | "The book has six parts. Each ends with a larger program that uses what you have learned." |
| `docs/book.md:94`, Part 6 | the heading with "(not written yet)" and its paragraph | the heading `### Part 6: Going further` and a numbered list of the nine chapters, from 1 |

`docs/book/a-log-analyser.md:452` already promises Part 6 in words that stay true. `mkdocs.yml` gets a new group after `Systems:`, named `Going further:`, with the nine pages in order.

---

## Ordered Implementation Steps

Run `make PROFILE=release` first.

1. **`docs/book/calling-c.md`:** the sample text, with the message copied. Check: `make test ONLY='docs/book/calling-c.md*'` passes.
2. **zlib in the test image, and chapter 2.** Add the package to the `Dockerfile` and the `SKIP` lines to `tests/run.sh`, as [The checks](#the-checks) shows, then write the page. Check: `make test ONLY='docs/book/a-c-library.md*'` passes, and prints two `SKIP` lines with a `pkg-config` first on `PATH` that only exits with 1. Copy the message for the missing `pkg "zlib"`.
3. **Chapters 3 to 5,** in order, with programs and `console` blocks as given. Check each page: `python3 tools/docs/prose_check.py docs/book/<page>.md` shows at most its cap, no paragraph over 150 words and no sentence over 40; `make test ONLY='docs/book/<page>.md*'` passes. For each claim about a mistake, make the change by hand and see it happen.
4. **Chapter 6,** in the same way. Make `big.log` and measure both builds five times.
5. **Chapter 7,** with the blocks and the sentences before them as given. Measure five times for each row of the tables and write down the middle one. With `cmp`, compare the report on `big.log` after each lasting change with the first one.
6. **Chapter 8,** in the same way. Then add `tests/book_logstats.py` and its check to `tests/run.sh`, as [The checks](#the-checks) shows. Check: `make test ONLY='docs/book/logstats'` passes. It must fail, naming the page and the line, for each row of the table under [Expected Behaviour](#expected-behaviour). Run the finished program with `--cflag -fsanitize=thread` on the first 3 MB of the log: no report.
7. **Chapter 9, the other pages, the index and `mkdocs.yml`.** Check: `grep -rn 'not written yet\|being written' docs/book docs/book.md` prints nothing, and `make docs` succeeds. It fails before this step, as pages link to pages not written yet. Delete `big.log`.
8. **Solve every exercise once,** from the book alone. One that needs something the book has not shown gets a hint or goes.
9. **AddressSanitizer:** run every program of Part 6 with `--cflag -fsanitize=address` and `LSAN_OPTIONS=use_stacks=0:use_registers=0`. Expect no report.
10. **First reading.** A fresh agent plays a reader who knows only Python. It gets the pages of Parts 1 to 6 and nothing else. It reads Part 6 in order and lists every term used before it is explained, every step it could not follow, and every claim it would misread. After chapters 1, 4, 5 and 8 it writes down, in its own words, why `matches` copies the name, why the compiler doesn't add four at a time itself, how to read the two columns of `left`, and why four threads aren't four times as fast. A wrong answer is a finding about the page.
11. **Fix what it found,** within the caps. Then a **second reading** by a new agent with the same brief that is not told of the first, and fix again.
12. **The notes,** as [Documentation Impact](#documentation-impact) lists them, and the final checks.

Commits: calling C (chapters 1 and 2, with zlib in the test image and the `SKIP` lines); vectors and matrices (3 to 5); measuring and the faster log analyser (6 to 8); the check that follows those pages; the last page with the other pages, the index and the navigation; the notes. Fixes from the readings fold into the commit of their page. Messages have no prefix such as `docs:` and no co-author line.

---

## The checks

`tests/book_logstats.py`, whole:

```python
# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""Follows the book's pages that change the log analyser: python3 tests/book_logstats.py COVE DIR FLAG...

The program of FIRST is made in DIR/logstats. Each cove block of NEXT's pages goes where the sentence before it says
(STEP). At each text block that begins with a cove command, and at a page's end, the program must build with the FLAGs,
pass its tests and print the first program's report. A change `For a moment` only has to build, and is taken back."""

import pathlib
import re
import subprocess
import sys

FIRST = "docs/book/a-log-analyser.md"
NEXT = ["docs/book/finding-the-slow-part.md", "docs/book/a-faster-log-analyser.md"]
STEP = re.compile(r"""
    (?P<moment>For\ a\ moment,\ i|I)n\ `(?P<file>\S+)`,\ (?:
        change\ this:\n\n```cove\n(?P<old>[^`]*)```\n\nto\ this:\n\n```cove\n(?P<new>[^`]*)```\n
        | add\ this\ above\ `(?P<line>[^`]+)`:\n\n```cove\n(?P<added>[^`]*)```\n)
    | Save\ this\ as\ `(?P<path>\S+)`:\n\n```cove\n(?P<whole>[^`]*)```\n
    | (?P<lost>```cove\n.*?\n) | ```text\n\$\ cove\  | \Z""", re.S | re.X)
# Many visitors and pages, some pages visited equally often, and lines that can't be read.
LOG = "".join(f"08:{i % 60:02} user{i % 37} /page/{i * i % 23} {500 if i % 9 == 0 else 200} {i * 7 % 100}\n"
              + "hello\n" * (i % 50 == 0) for i in range(400))

cove, project, flags = sys.argv[1], pathlib.Path(sys.argv[2]) / "logstats", sys.argv[3:]
place, changes = FIRST, []    # the step now, and the changes since the last one that passed


def since():
    """Names the changes that a failure can come from."""
    return "".join(f"\n  after the change at {change}" for change in changes)


def run(*command):
    """Runs a command in the project and returns its output; one that fails ends the check."""
    result = subprocess.run(command, cwd=project, capture_output=True, text=True)
    if result.returncode != 0:
        sys.exit(f"{place}: {' '.join(command[:2])} fails{since()}:\n{result.stdout}{result.stderr}")
    return result.stdout


def report():
    """Builds the program and returns what it prints for LOG."""
    run(cove, "build", *flags)
    return run("build/debug/logstats", "small.log")


project.mkdir()
run(cove, "init", ".")
(project / "small.log").write_text(LOG)
for name, text in re.findall(r"```cove\n// (\S+)\n(.*?)```", pathlib.Path(FIRST).read_text(), re.S):
    (project / "source" / name).write_text(text)
first_report = report()

for page in NEXT:
    text = pathlib.Path(page).read_text()
    for step in STEP.finditer(text):
        place = f"{page}:{text.count(chr(10), 0, step.start()) + 1}"
        if step["lost"]:
            sys.exit(f"{place}: the words before this block don't say where it goes (STEP):\n{step['lost']}")
        if not (step["whole"] or step["file"]):
            run(cove, "test", *flags)
            if report() != first_report:
                sys.exit(f"{place}: the report is not the first program's{since()}")
            changes = []
            continue
        changes.append(place)
        file = project / (step["path"] or step["file"])
        if step["whole"]:
            file.write_text(step["whole"])
            continue
        before = file.read_text()
        old = step["old"] or "".join(re.findall(rf"^ *{re.escape(step['line'])}\n", before, re.M))
        if not old or before.count(old) != 1:
            sys.exit(f"{place}: {step['file']} doesn't hold this exactly once:\n{step['old'] or step['line']}")
        file.write_text(before.replace(old, step["new"] or step["added"] + old))
        if step["moment"].startswith("For"):
            run(cove, "build", *flags)
            file.write_text(before)
            changes.pop()
```

The changes to `Dockerfile` and `tests/run.sh`:

```diff
diff --git a/Dockerfile b/Dockerfile
index 492daf137..d58bda1f8 100644
--- a/Dockerfile
+++ b/Dockerfile
@@ -57,11 +57,12 @@ FROM runtime AS test
 # The cross linkers, C libraries and libgcc of AArch64 and RISC-V 64, so that tests/run.sh runs std's tests for them,
 # the host's architecture apart, under QEMU's user mode. That needs QEMU registered with binfmt_misc's fix-binary
 # flag on the host, as CI's docker/setup-qemu-action does; elsewhere tests/run.sh prints a SKIP line per run of each
-# target.
+# target. And zlib, which a page of The Book of Cove uses.
 RUN apt-get update \
     && apt-get install -y --no-install-recommends \
         binutils-aarch64-linux-gnu binutils-riscv64-linux-gnu \
         libc6-dev-arm64-cross libc6-dev-riscv64-cross libgcc-13-dev-arm64-cross libgcc-13-dev-riscv64-cross \
+        zlib1g-dev \
     && rm -rf /var/lib/apt/lists/*
 
 # python3, from the runtime image, runs the profile converter's test, the check of std::fmt's generated table, the prose
diff --git a/tests/run.sh b/tests/run.sh
index ba8861a43..7557af363 100755
--- a/tests/run.sh
+++ b/tests/run.sh
@@ -56,7 +56,10 @@
 #                          its docstrings' examples (python3 -m doctest)
 #   tools/tests/cache_audit.py  with python3, must pass its docstrings' examples (python3 -m doctest)
 #   README.md, docs/*.md, docs/*/*.md  every fence names its language, and each whole-file ```cove block compiles
-#   docs/book/*.md  also followed as a reader would: its files saved, its ```console commands run, their output compared
+#   docs/book/*.md  also followed as a reader would: its files saved, its ```console commands run, their output compared;
+#                   a SKIP line instead for the page on C libraries where pkg-config finds no zlib, which it uses
+#   docs/book/logstats  with python3, the log analyser of the book's Part 4, changed as the pages of Part 6 say, must
+#                       build, pass its tests and print the same report after each step (tests/book_logstats.py)
 #   mkdocs.yml   `mkdocs build --strict` must succeed, a SKIP line instead without MKDOCS (make test sets it once
 #                `make docs` has run)
 #
@@ -789,6 +792,15 @@ check_transcript() {
     fi
 }
 
+# The log analyser of the book, changed as its later pages say (tests/book_logstats.py), keeps working.
+check_book_logstats() {
+    if python3 tests/book_logstats.py "$COVE" "$work" -Werror "${STRICT_C[@]}" >"$work/stderr" 2>&1; then
+        report_pass "$check"
+    else
+        report_failure "$check"
+    fi
+}
+
 # The profile converter (docs/profiling.md) on a recorded `perf script` text, so it needs no perf; started with python3
 # only, as the converter is Python. The recorded executable's path becomes $work/bin/hello, beside which its names file
 # is. Then std::fmt's table of powers of ten, also written by Python, the documents' prose checker on its fixtures,
@@ -1355,12 +1367,23 @@ for doc in README.md docs/*.md docs/*/*.md; do
     class=light
     [[ $doc == docs/std/* ]] && class=wide
     base=
+
+    if [[ $doc == docs/book/a-c-library.md ]] && ! pkg-config --exists zlib; then
+        for name in "$doc" "$doc:console"; do
+            start_check light "$name" "$doc" report_skip "$name" "pkg-config finds no zlib; its package is zlib1g-dev"
+        done
+        continue
+    fi
+
     # The tour's pages build one program, whose geo.cove the page Modules shows.
     [[ $doc == docs/tour/* && $doc != docs/tour/modules.md ]] && base=docs/tour/modules.md
     start_check "$class" "$doc" "$doc $base lib" check_doc "$doc" $base
     [[ $doc != docs/book/* ]] || start_check light "$doc:console" "$doc lib" check_transcript "$doc"
 done
 
+command -v python3 >/dev/null && start_check light docs/book/logstats "tests/book_logstats.py docs/book/a-log-analyser.md \
+    docs/book/finding-the-slow-part.md docs/book/a-faster-log-analyser.md lib" check_book_logstats
+
 # gen_api.py's doctests look up the guide pages in docs/, and prose_check.py's documents are README.md and docs/.
 command -v python3 >/dev/null && start_check light tools "tests/profile tests/docs tests/style tools lib docs README.md" \
     check_profile
```

- **Class:** `light`, as the script runs one cove at a time on a small program. It took 6.5 to 8.5 s on this plan's machine.
- **Name:** `docs/book/logstats`, so that `ONLY='docs/book*'` selects it with the pages.
- **Inputs for the result cache:** the script, the three pages and `lib`. zlib needs none: the run stamp holds the system's package list. A `SKIP` line is never kept.

`tests/CLAUDE.md` gets, after the sentence on `docs/book/` and `check_transcript`: that `docs/book/logstats` (`tests/book_logstats.py`) makes the program of A log analyser and changes it as Finding the slow part and A faster log analyser say; that a `cove` block there needs one of the four sentences; that the program must build, pass its tests and print the same report at each `$ cove` block; and that the two checks of `a-c-library.md` are `SKIP` lines where pkg-config finds no zlib. The list of names for `ONLY` gets `docs/book/logstats`. The section on the container image names `zlib1g-dev`.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Create | `docs/book/calling-c.md`, `a-c-library.md`, `vectors.md`, `many-numbers-at-once.md`, `matrices.md`, `the-release-build.md`, `finding-the-slow-part.md`, `a-faster-log-analyser.md`, `where-to-go-next.md` |
| Create | `tests/book_logstats.py` |
| Modify | `docs/book/a-key-value-server.md`, `docs/book/tests-and-benchmarks.md`, `docs/book.md`, `mkdocs.yml` |
| Modify | `tests/run.sh`, `tests/CLAUDE.md`, `Dockerfile` |
| Modify | `.agents/ssot/docs-writing.md`, `.agents/ssot/README.md` |

---

## Expected Behaviour

The programs exist and pass. The cases of `cut_log`, for a check by hand after any change to it:

| Log | Parts | Result | In the test |
| --- | --- | --- | --- |
| `first line\nb\nc\nd\n` | 3 | `first line\n`, `b\nc\n`, `d\n` | yes |
| four lines, the last without a newline | 4 | every line counted once | yes |
| empty | 4 | four empty parts, an empty report | by hand |
| one line | 4 | the line in one part, the others empty | by hand |

The cases of `docs/book/logstats`. Each was tried for this plan, and each failed as the last column says:

| Change to a page | The check fails with |
| --- | --- |
| none | nothing, it passes |
| in A log analyser, `report.add_log(log)` becomes `report.add_log(log.as_str())` | `finding-the-slow-part.md:34: source/main.cove doesn't hold this exactly once:` and the block |
| "add this above" becomes "put this before" | `a-faster-log-analyser.md:45: the words before this block don't say where it goes` |
| "to this:" becomes "to that:" | the same, for that block |
| the line to add above is `return e;`, which the file holds several times | `source/report.cove doesn't hold this exactly once:` |
| `other.requests` becomes `other.count` | `cove test fails`, the changes since the last stage, and Cove's error |
| `self.failed += other.failed` becomes `+= other.requests` | `the report is not the first program's`, and the changes since the last stage |
| the "For a moment" block doesn't compile | `cove build fails`, that change, and Cove's error |
| a test of `parts_test.cove` expects another number | `cove test fails`, the changes since the last stage, and the test's output |

The line numbers are those of the trial pages, which held only headings and blocks.

---

## Verification

- `make test ONLY='docs/book* site'` passes, with no `SKIP` line where zlib and MkDocs are installed.
- The `:console` checks of the new pages pass 20 times in a row while another build runs.[^stable]
- `python3 tools/docs/prose_check.py docs/book/<the nine new pages>` adds up to at most 3,820 words, and each page is within its cap.
- This prints nothing for the new pages but messages and output in `text` blocks:

    ```sh
    awk '/^ *```/{c=!c;next} c&&length>80{print FILENAME": "FNR": "$0}' docs/book/*.md
    ```
- `git diff --stat <base> -- src lib` prints nothing.
- `docker build --target test .` where Docker is at hand; else CI is the first to run the page on zlib in the image and on Arm.
- By eye, with `make docs-serve`: the index, Matrices and A faster log analyser.

A stack that changes nothing under `src/` needs no `make test-checked`.

---

## Documentation Impact

- **`.agents/ssot/docs-writing.md`:** under Decisions, the user's of 2026-12-29: the log analyser's changes and the zlib page are both checked by `make test`, the first by a script that follows the pages' fragments. Under Plan choices, those of this plan: the nine chapters and their caps; C taught through `fnmatch` and then zlib, whose page is skipped where zlib is missing and prints no size, as sizes differ between versions; vectors first as values and then for speed, with a case where they lose; the slow part found with `time::Instant` and by leaving steps out, perf only as a link; the four sentences that say where a fragment of `logstats` goes; four threads, each with a report of its own.
- **`.agents/ssot/README.md`:** the file's line says that all six parts are written.
- `tests/CLAUDE.md`: see [The checks](#the-checks). `README.md`, `CLAUDE.md` and `WRITING.md` name the book as a whole and stay as they are.

---

## Potential Challenges

- **The numbers will differ on another day.** Keep the tables consistent: measure all rows of one table in one session, and don't mix them with this plan's.
- **On WSL, the clock that `date` reads can jump back.** Measure with `time` or a `time::Instant`.
- **`cove run --release big_log.cove` is an error,** as a single file has no profiles. The page uses plain `cove run`, which takes about a second.
- **A sentence before a block that is reworded for style breaks the check.** Its message says so. Vary the prose around it instead.

## Critical Files

- [plans/implemented/book-systems.md](plans/implemented/book-systems.md) and [plans/implemented/book-of-cove-pilot.md](plans/implemented/book-of-cove-pilot.md), with their Implementation Notes.
- [docs/book/a-log-analyser.md](docs/book/a-log-analyser.md), [docs/book/tests-and-benchmarks.md](docs/book/tests-and-benchmarks.md), [docs/book/threads.md](docs/book/threads.md), [docs/book/ordered-maps.md](docs/book/ordered-maps.md): what Part 6 builds on, and the voice.
- [WRITING.md](WRITING.md) and [docs/conventions.md](docs/conventions.md).
- [tests/run.sh](tests/run.sh): `check_doc`, `check_transcript` and `start_check`; [tests/CLAUDE.md](tests/CLAUDE.md).
- [docs/from-c/calling-c-from-cove.md](docs/from-c/calling-c-from-cove.md), [docs/spec/7-11-vector-types.md](docs/spec/7-11-vector-types.md), [docs/spec/7-17-matrix-types.md](docs/spec/7-17-matrix-types.md), [docs/std/math.md](docs/std/math.md): the facts.

## Non-Goals

- **A C file of one's own, callbacks, C structs, `[[export]]`.** Links to From C to Cove.
- **`[[cpu]]`, target files, compiler flags for wider vectors.** A link.
- **perf.** A link, see the decision above.
- **Comparing std's containers with those of other languages.** Another session's subject.
- **Reading the file faster, or a faster way to split lines.** Splitting and reading numbers take 0.06 s of 0.41.

## Addendum: Awkward spots found

Fixed before the book, on the user's word, by `vector-operand-errors`:

- errors of Cove's own for a `double` or `int` variable beside a `float` vector, for `day = 5;` and for `bool b = day > 5;`;
- hints for a `Str` passed to a `const char *`, for a C library that isn't linked, and for `--release` on a single file.

## Implementation Notes

- **A number written out beside a vector:** the plan says that a literal is fine. `0.5` is, but `0.1` is an error, as a `float` doesn't hold it exactly. The page says so, and shows `0.1f`.
- **The three messages were copied** once the branch was rebased on `vector-operand-errors`. The page on zlib shows only Cove's note, and tells of the linker's lines before it.
- **The measured times are new,** and close to the plan's. Each table was measured in one session. The tables of one version can differ by 0.01 s between pages.
- **Adding up the reports was timed too:** 0.007 s with four threads, 0.019 with eight and 0.039 with sixteen. The page gives it as the reason why more threads don't help.
- **The four forms of a sentence before a block are unchanged.** The prose around them says more than the plan's, after two readings: that the experiments must not overwrite `report.txt`, that the project is the one of Part 4 without its exercises, that a test file imports `std::map` and `std::set` for their methods, and that a walk through a `Set` gives pointers.
- **The script and the test image have a commit of their own,** as the coordinator asked, where the plan has zlib's part with the chapters on C.
- **The exercise with `float<8>`** asks for more values in the test, as seven never reach the loop over eight.

## Notes

[^perf]: On the author's WSL, `perf` needs the path of an installed version, `kernel.perf_event_paranoid` may need a change, and the readable view needs `cove-perf2cpuprofile` and VS Code. Its flat text report, tried on 2026-12-29, says that `memcmp` takes 49% of the analyser's time and `main` 45%, as the release build puts everything into `main`. Leaving out one table at a time gives a newcomer the answer more directly.

[^base]: The user decided on 2026-12-29 that both programs are checked. Showing `groups.cove` and `report.cove` whole again, with Part 4's page as a base for `check_doc`, would add about 300 lines of code to a page. Taking the four sentences from the prose needs no marks that a reader would see.

[^skip]: The check asks `pkg-config` itself rather than looking for cove's error about a package. So a wrong package name in the page still fails wherever zlib is installed.

[^stable]: Done for this plan on 2026-12-29, with a release build of main at 243e29e46: `check_transcript` on five of the pages with `console` blocks, 20 times, all pages at the same time, with six busy loops beside them. All 100 runs passed. The page on zlib was added later: 24 runs, 4 of them under load, all passed; it was not run on Arm, for which this machine has no zlib. The programs were also built for `aarch64-linux-gnu` and run under QEMU, with the same output, and with AddressSanitizer, without a report. The Docker image was not tried.

[^times]: All times were measured on 2026-12-29 on a Ryzen 9 7900 (12 cores) under WSL2, with a load of about 2 from other work, on a log of 3,000,000 lines and 103 MB. Eleven runs of each version, taking turns, in milliseconds from the fastest to the slowest: debug 1740–1884; release with `OrderedMap` 391–450; `Map` 206–230; `parts.cove` with 1 thread 212–244, 2 threads 139–153, 4 threads 111–136, 8 threads 110–121, 16 threads 126–137. All printed the same report. The times of `print_step` and of `add_log` with a table left out were measured apart, with the program as the pages build it, eleven runs each, taking turns. The middle ones for `add_log`: nothing left out 0.358 s (0.348–0.395), the pages 0.115, the statuses 0.349, the visitors 0.286, all three 0.062; with a `Map` 0.154; with four threads 0.058. Reading took 0.048 s.
