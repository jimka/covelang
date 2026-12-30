# More Example Programs: topwords, route, primes and mandelbrot — Implementation Plan

## Overview

The section Example programs has two pages, `dups` and `timeit`. This plan adds the four that were left, one page each: `topwords`, `route`, `primes` and `mandelbrot`. It is implemented on the branch `feature/example-programs`, which has the first two.

The four programs are in the addenda, written, compiled and run with the release compiler of that branch. The implementer copies them and writes the prose around them.

**Budget.** `src/`, `lib/` and `tests/`: 0 lines. Prose: at most 400 words on each new page, counted by `python3 tools/docs/prose_check.py`, which leaves out code blocks. All other changed documents together grow by at most 200 words.

---

## Architecture Decisions

### The pages follow the pilot

The precedent is [docs/examples/dups.md](docs/examples/dups.md). Each new page has its parts, in its order: a title and one or two sentences, the whole program, `## Running it`, `## Why it is built this way` with three to five notes, and `## Main modules used`. The program exists only on its page.

`make test` already compiles the programs and runs the transcripts of every page in `docs/examples/`, so [tests/run.sh](tests/run.sh) stays as it is.

### Each program meets the rule for inclusion

The rule is in [.agents/ssot/docs-writing.md:54](.agents/ssot/docs-writing.md#L54): a tool someone would run, at least three modules of `std`, a combination that neither the book nor another example shows, and at most 300 lines.

| Program | A reader runs it to | The combination that is new | Lines of code | All lines |
| --- | --- | --- | --- | --- |
| `topwords` | see which words a text uses most | `text::utf8`, `map` and a `heap` of the best few | 155 | 216 |
| `route` | find the shortest way through a file of roads | `map` for names, `list` for the network, `heap` as the queue | 189 | 265 |
| `primes` | list or count the primes between two numbers | `bitset`, `fmt` and a buffered `io::FileWriter` | 144 | 198 |
| `mandelbrot` | draw a picture of the Mandelbrot set | vectors, `[[cpu]]`, `thread` and a binary file | 169 | 229 |

Three modules' own pages show a small part of these already.[^overlap]

### `topwords` works in the text itself

`topwords [-n words] [file]` reads the file whole, or standard input when no file is given. It turns `A` to `Z` into small letters in place. Each key of the map is a view into that text, so no word is copied.

A word is a run of ASCII letters and digits, and of characters outside ASCII. The rule in cases:

| Text | Words | Why |
| --- | --- | --- |
| `The cat's hat` | `the`, `cat's`, `hat` | an apostrophe between a word and a letter is part of the word |
| `dogs' “quote”` | `dogs`, `quote` | no letter follows the apostrophe; U+2000 to U+206F are signs |
| `Åsa Привет привет` | `Åsa`, `Привет`, `привет` | only ASCII letters change case |
| `Åsa’s` | `Åsa`, `s` | the curly apostrophe is one of the signs |

A heap holds at most as many words as are asked for, the worst of them first. A better word takes the place of the worst. Words with equal counts come in the order of their bytes.

### `route` numbers the towns

`route file from to` reads lines such as `Oslo, Bergen, 463`, and every road leads both ways. A map gives each name its place in the list of towns. The roads of one town are chained by their places in the list of roads. The search is Dijkstra's: a heap gives the nearest town that is not done, and an outdated entry is skipped when it comes up.

A length is a whole number of at most 4294967295, so that a sum cannot grow too large for 64 bits. A line that is not a road ends the program with the line's number.

### `primes` sieves in parts

A plain sieve needs memory for all numbers up to the last. `primes [-c] from to` first finds the primes up to the square root of the last number. With them, it sieves the range in parts of 262144 odd numbers, so it needs little memory and can start anywhere. That makes it a tool: `primes 1000000000000 1000000000100` answers at once.[^primes-shape]

`-c` prints the number of primes instead. The largest number is that of `int64_t`.

### `mandelbrot` gives the same file on every machine

`mandelbrot [-w width] [-x middle] [-y middle] [-z zoom] file` writes a color image in the PPM format, whose height is two thirds of its width. Threads take the next free row from an atomic counter. A vector holds eight points.

Some processors can do a product and a sum in one instruction, which rounds once instead of twice. Clang uses it where both stand in one expression, and the picture then differs between machines. So no expression of the program has both.[^contraction] The colors are computed in whole numbers. Thus the transcript can compare the checksum that `cksum` prints.

---

## Ordered Implementation Steps

1. **Create the four pages.** Copy each program and its transcript from the addendum as they are: the program goes into the `cove` block at the top, the transcript into the `console` block of `## Running it`. Titles: `# topwords: find the most frequent words`, `# route: find the shortest way`, `# primes: list prime numbers`, `# mandelbrot: draw a picture`. Check: `make test ONLY='docs/examples/*'` lists each new page twice, as `:3` or a line near it and as `:console`.
2. **`docs/examples/topwords.md`, the prose.** Below the transcript, say that a pipe works too, and that without `-n` it prints ten words. Notes to make:
    - the keys are views into the text, so the text must outlive the map, and no word is copied;
    - the small letters are written into the text itself, which is why it is read whole;
    - the heap: least first, so one look tells whether a word belongs among the best, and it never holds more than asked for. `top.sort()` gives the least first, so the loop runs backwards;
    - what counts as a word, and its limits: only `A` to `Z` change case, a curly apostrophe ends a word, and a language written without spaces does not work;
    - `utf8::decode` gives a mark for a broken byte, which ends a word, so a file in another encoding does no harm.

    Main modules: `std::text` (`utf8` and `ascii`), `std::map`, `std::heap`, `std::fs`, `std::cli`.
3. **`docs/examples/route.md`, the prose.** Say below the transcript that names may contain spaces, that lengths are whole numbers of any unit, and that the exit status is 1 when there is no way. Notes to make:
    - places in a list instead of pointers: a `List` moves its elements when it grows, and a place stays right;
    - the chain of roads, which saves a list for each town;
    - the heap, and why a town may be in it twice: `Heap` cannot change the place of an element, so the shorter way is pushed too and the longer one is skipped;
    - each town remembers the one before it, so the way is collected from its end;
    - names are looked up only while reading and at the start. The search uses numbers alone.

    Main modules: `std::heap`, `std::map`, `std::list`, `std::ops`, `std::fmt`, `std::fs`.
4. **`docs/examples/primes.md`, the prose.** Notes to make:
    - why small primes are enough: a number that is not prime has a prime factor up to its square root;
    - parts of 32 KiB. Counting the primes up to 1000000000 took 1.1 seconds on our machine, built with `--cflag -O2`, and 2.6 with one part for all numbers;
    - only odd numbers have a bit, so 2 is handled alone;
    - each part starts as a copy of a full set, made by `union_with`, which sets 64 bits at a time or more. `count` and the walk read whole words too;
    - `FileWriter` collects 64 KiB before it writes, and keeps the first failure, so one test at `flush` is enough.

    Main modules: `std::bitset`, `std::io` (link `../std/io.md#buffered-writes-filewriter`), `std::fmt`, `std::cli`, `std::libc::math`.
5. **`docs/examples/mandelbrot.md`, the prose.** The introduction says in one sentence what the set is: the points that stay near the middle however often a simple formula is applied. Below the transcript, say that most image viewers open a PPM file, and that the checksum is the same on every machine. Notes to make:
    - eight points at once. On one core, a picture 1200 wide took 0.10 seconds on our machine, built with `--cflag -O2`, and 0.57 when computed point by point;
    - `[[cpu]]` compiles `draw_row` for newer x86-64 processors too, and the program picks the copy when it runs. Without these copies it took 0.19 seconds. Link [Copies per instruction set](../spec/7-18-copies-per-instruction-set.md);
    - rows are handed out one by one, since a row through the set takes far longer than one beside it. All threads share one task, and a thread that cannot start leaves its rows to the others;
    - no lock: every thread writes its own rows, and only the counter is shared;
    - no expression has both a product and a sum, with the reason above.

    Main modules: `std::thread`, `std::os` (`cpu_count`), `std::io`, `std::string` (`bytes_of`), `std::fmt`, `std::cli`.
6. **[docs/examples.md:5](docs/examples.md#L5).** List all six pages in the order of the alphabet, one line each, in the form of the two that are there.
7. **[mkdocs.yml:146](mkdocs.yml#L146).** Under "Example programs", after `examples.md`, list `dups`, `mandelbrot`, `primes`, `route`, `timeit`, `topwords`. Check: `make docs` succeeds.
8. **[.agents/ssot/docs-writing.md:38](.agents/ssot/docs-writing.md#L38).** Replace the sentence that begins "The user approved a pilot of two" by: the user approved a pilot of `dups` and `timeit`, found its pages good, and asked for the other four, `topwords`, `route`, `primes` and `mandelbrot`. Below line 54, add a paragraph of plan choices of `plans/implemented/more-example-programs.md`, not the user's and open to change: `primes` as a sieve in parts over a range, so that it is a tool; `topwords`' rule for a word; the checksum in `mandelbrot`'s transcript, which holds because no expression has both a product and a sum; and the pages listed by the alphabet.
9. **[.agents/ssot/README.md:115](.agents/ssot/README.md#L115).** Replace "a pilot of `dups` and `timeit` (2026-12-30)" by "`dups`, `mandelbrot`, `primes`, `route`, `timeit` and `topwords` (2026-12-30)".
10. **Checks.** Run those of Verification.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Create | `docs/examples/topwords.md` |
| Create | `docs/examples/route.md` |
| Create | `docs/examples/primes.md` |
| Create | `docs/examples/mandelbrot.md` |
| Modify | `docs/examples.md` |
| Modify | `mkdocs.yml` |
| Modify | `.agents/ssot/docs-writing.md` |
| Modify | `.agents/ssot/README.md` |

---

## Expected Behaviour

`make test` checks the rows marked "page", since they are in the transcripts. The others were run by hand while this plan was written, with AddressSanitizer and UBSan and without a report. Run them again only if a program changes.

Every program prints its usage on stderr and exits with 2 when its arguments are wrong.

### `topwords [-n words] [file]`

| Case | Output | Exit status | Checked by |
| --- | --- | --- | --- |
| `-n 4 rhyme.txt` | four lines, the most frequent word first | 0 | page |
| text on standard input | the same for that text | 0 | page |
| an empty file | nothing | 0 | hand |
| a missing file `none` | `topwords: none: No such file or directory` on stderr | 1 | hand |
| `-n 0`, `-n`, `-x`, two files | the usage | 2 | hand |

### `route file from to`

| Case | Output | Exit status | Checked by |
| --- | --- | --- | --- |
| `roads.txt Bergen Stockholm` | a line for each town with the distance so far | 0 | page |
| a town that is in no line | `route: no road leads to Rome` on stderr | 1 | page |
| two towns with no way between them | `route: no way from Oslo to Akureyri` on stderr | 1 | hand |
| from a town to itself | one line, distance 0 | 0 | hand |
| line 3 is `b,c` | `route: bad.txt:3: not a road, such as: Oslo, Bergen, 463` on stderr | 1 | hand |
| empty lines, `\r\n`, two roads between the same towns | read; the shorter road counts | 0 | hand |

### `primes [-c] from to`

| Case | Output | Exit status | Checked by |
| --- | --- | --- | --- |
| `1000000000000 1000000000100` | four primes, one on each line | 0 | page |
| `-c 1 1000000` | `78498` | 0 | page |
| `0 30`, `2 2`, `3 3` | ten primes from 2 to 29, `2`, `3` | 0 | hand |
| `4 4`, `10 5` | nothing | 0 | hand |
| `9223372036854775700 9223372036854775807` | `9223372036854775783` | 0 | hand |
| `-1 5`, `1`, `1 2 3`, `a 2` | the usage | 2 | hand |
| output to `/dev/full` | `primes: No space left on device` on stderr | 1 | hand |

### `mandelbrot [-w width] [-x middle] [-y middle] [-z zoom] file`

| Case | Output | Exit status | Checked by |
| --- | --- | --- | --- |
| `-w 300 set.ppm` | a file of 180015 bytes with the checksum 4274285708 | 0 | page |
| `-x -0.7435 -y 0.1314 -z 800 spiral.ppm` | a picture of a spiral, 1200 wide | 0 | page, that it succeeds |
| `/nodir/x` | `mandelbrot: /nodir/x: No such file or directory` on stderr | 1 | hand |
| no file, two files, `-w 2`, `-w 30001`, `-z 0`, `-q 1 x` | the usage | 2 | hand |

---

## Verification

- `make docs`, then `make test ONLY='docs/examples* site tools'`. The four new pages must be `ok`, each with its program and its `:console`.
- `python3 tools/docs/prose_check.py docs/examples.md docs/examples/*.md` for the word limits: at most 400 for each new page, and no paragraph over 150 or sentence over 40.
- `cove fmt --check` on each program, saved from its page, prints nothing.
- Each program on its page equals the addendum, and has at most 300 lines and no line over 80 characters.
- `git diff bd59fbd51 --stat -- src lib tests` prints nothing.
- `make test` once at the end.

---

## Potential Challenges

- **The checksum depends on every product standing alone.** A change of `draw_row`, of the options or of `color_of` changes it. After such a change, compare an x86-64 build with an AArch64 one under QEMU before writing the new number down.
- **`cove run` builds without optimization.** The transcripts are quick all the same, at most 1.6 seconds per page with the compiling. The figures in the notes come from builds with `--cflag -O2`, and the pages must say so.

---

## Critical Files

- [docs/examples/dups.md](docs/examples/dups.md) and [docs/examples/timeit.md](docs/examples/timeit.md): the form and the tone.
- [WRITING.md](WRITING.md): the rules for the prose.
- [docs/std/heap.md](docs/std/heap.md), [docs/std/map.md](docs/std/map.md), [docs/std/bitset.md](docs/std/bitset.md), [docs/std/thread.md](docs/std/thread.md) and [docs/std/text.md](docs/std/text.md): what the notes must agree with.

---

## Non-Goals

- Changes to `std`, even where a program shows an awkward spot.
- `std::cli::parser`, which another branch adds. The programs use `Args`, or `argv` where there are no options.
- A picture on `mandelbrot`'s page. The documentation has no image so far, and the user decides whether it gets its first.
- Words by the rules of each language, one-way roads, a sieve with threads, and other image formats.
- A lone `--` on the command line (user decision, 2026-12-30).

---

## Implementation Notes

- **The page of `mandelbrot` shows a picture** (user decision, 2026-12-30, made during the implementation). The plan had this as a non-goal and an open question. `docs/examples/mandelbrot.png` is the output of the unchanged program with `-w 900`, converted to PNG with a palette of its 127 colors, without loss. It stands below the opening sentences, with the command that drew it.
- **The times in the notes are processor time.** Measured again with the programs of the pages, `--cflag -O2` and `taskset` for `mandelbrot`, the times of the plan match the processor time, and the elapsed time was up to 0.3 seconds longer. The pages now say "of processor time". The time of `primes` with one part for all numbers is 2.8 seconds, median of eight runs, where the plan has 2.6.
- **`cross_off` stands before `impl Sieve`** in `primes`, where Addendum C has it after. The conventions put a helper before the impl that calls it. The change is the move alone, found in the review.

---

## Addendum A: topwords.cove and its transcript

```cove
// topwords.cove
import std::cli { Arg, Args };
import std::error { Error };
import std::fmt;
import std::fs;
import std::heap { Heap };
import std::io;
import std::map { Entry, Map };
import std::ops;
import std::slice { Slice };
import std::string { Str, String };
import std::text::ascii;
import std::text::utf8;
import std::types { int64_t, size_t, uint32_t };

// As many as you take in at a glance.
static constexpr int64_t DEFAULT_WORDS = 10;

// A word and how often it occurs.
struct Word {
    Str text;
    size_t count;
}

impl ops::Ord for Word {
    // The rarer word first, and of two as frequent, the later in the alphabet.
    int compare(const Word *other) const {
        if (self.count != other.count) {
            return ops::compare(self.count, other.count);
        }

        return ops::compare(other.text, self.text);
    }
}

// Whether a character can be part of a word. Outside ASCII, all are but
// those in two blocks of signs, which hold « and “ for example.
static inline bool in_word(uint32_t c) {
    if (c < 0x80) {
        return ascii::is_alnum((char)c);
    }

    bool sign = c <= 0xBF || (c >= 0x2000 && c <= 0x206F);

    return !sign && c != utf8::REPLACEMENT;
}

// A walk through the words of a text, which turns A to Z into a to z.
struct Words {
    Slice<char> text;
    size_t at;    // the first byte not read yet
}

impl Words {
    // Finds the next word, or returns false at the end of the text.
    bool next(Str *word) {
        Slice<char> text = self.text;
        size_t start = self.at;
        size_t end = start;

        while (end < text.len) {
            Str rest = { text.data + end, text.len - end };
            uint32_t c, size_t len = utf8::decode(rest);
            bool inside = in_word(c);

            if (c < 0x80) {
                text[end] = ascii::to_lower(text[end]);
            }

            // An apostrophe belongs to a word that goes on after it.
            if (c == '\'' && end > start && rest.len > 1) {
                inside = ascii::is_alpha(rest[1]);
            }

            if (!inside && end > start) {
                break;
            }

            end += len;

            if (!inside) {
                start = end;
            }
        }

        self.at = end;
        *word = (Str){ text.data + start, end - start };

        return end > start;
    }
}

// Counts the words of a text. The keys are views into it.
static Error count_words(Slice<char> text, Map<Str, size_t> *counts) {
    Words words = { .text = text };
    Str word = {};

    while (words.next(&word)) {
        size_t *count, _, Error e = counts.insert(word);

        if (e.failed()) {
            return e;
        }

        *count += 1;    // a new word starts at 0
    }

    return (Error){};
}

// Keeps the most frequent words. The least of them is first in the heap,
// where a better one takes its place.
static Error choose(const Map<Str, size_t> *counts, size_t most,
                    Heap<Word> *top) {
    auto walk = counts.iter();
    const Entry<Str, size_t> *entry = walk.next();

    while (entry != nullptr) {
        Word word = { .text = entry.key, .count = entry.value };

        if (top.len() == most && *top.peek() < word) {
            _, _ = top.pop();
        }

        if (top.len() < most) {
            Error e = top.push(word);

            if (e.failed()) {
                return e;
            }
        }

        entry = walk.next();
    }

    return (Error){};
}

// Prints the most frequent words of a text.
static Error print_top(String *text, size_t most) {
    Map<Str, size_t> counts = {};
    defer counts.free();
    Heap<Word> top = {};
    defer top.free();
    Slice<char> bytes = { text.data_mut(), text.len() };
    Error e = count_words(bytes, &counts);

    if (!e.failed()) {
        e = choose(&counts, most, &top);
    }

    if (e.failed()) {
        return e;
    }

    Slice<const Word> words = top.sort();

    for (size_t i = words.len; i-- > 0;) {
        Word word = words[i];
        io::printf("%7zu %.*s\n",
                   word.count, (int)word.text.len, word.text.data);
    }

    return e;
}

static int usage() {
    stderr.write_line("usage: topwords [-n words] [file]");

    return 2;
}

int main(int argc, char **argv) {
    Args args = Args::make(argc, argv);
    Arg arg = {};
    int64_t most = DEFAULT_WORDS;
    Str path = "/dev/stdin";
    bool more = args.next(&arg);

    if (more && arg.text == "-n") {
        Str value, _ = args.value();
        Error e = {};
        most, e = fmt::parse_int(value);

        if (e.failed() || most < 1) {
            return usage();
        }

        more = args.next(&arg);
    }

    if (more) {
        path = arg.text;
        more = arg.is_option || args.next(&arg);
    }

    if (more) {
        return usage();
    }

    String text, Error e = fs::read_file(path);
    defer text.free();

    if (!e.failed()) {
        e = print_top(&text, (size_t)most);
    }

    if (e.failed()) {
        stderr.printf("topwords: %.*s: %s\n",
                      (int)path.len, path.data, e.message());

        return 1;
    }

    return 0;
}
```

```console
$ echo "Humpty Dumpty sat on a wall," > rhyme.txt
$ echo "Humpty Dumpty had a great fall." >> rhyme.txt
$ echo "All the king's horses and all the king's men" >> rhyme.txt
$ echo "Couldn't put Humpty together again." >> rhyme.txt
$ cove run topwords.cove -n 4 rhyme.txt
      3 humpty
      2 a
      2 all
      2 dumpty
$ echo 'To be, or not to be' | cove run topwords.cove -n 2
      2 be
      2 to
```

## Addendum B: route.cove and its transcript

```cove
// route.cove
import std::error { Error };
import std::fmt;
import std::fs;
import std::heap { Heap };
import std::io;
import std::list { List };
import std::map { Map };
import std::ops;
import std::string { Str, String };
import std::text::ascii;
import std::types { SIZE_MAX, UINT32_MAX, UINT64_MAX, size_t, uint64_t };

// Stands for no road and no town.
static constexpr size_t NONE = SIZE_MAX;

// A road as seen from one of its ends.
struct Road {
    size_t to;      // the town at the other end
    size_t next;    // another road from the same town
    uint64_t length;
}

struct Town {
    Str name;
    size_t roads;         // the first road from here
    uint64_t distance;    // of the shortest way from the start found so far
    size_t before;        // the town before this one on that way
}

// A town that can be reached, and how far it is that way.
struct Stop {
    uint64_t distance;
    size_t town;
}

impl ops::Ord for Stop {
    // The nearest first.
    int compare(const Stop *other) const {
        return ops::compare(self.distance, other.distance);
    }
}

// The towns and roads refer to each other by their places in the lists.
struct Network {
    List<Town> towns;
    List<Road> roads;
    Map<Str, size_t> by_name;
}

impl Network {
    void free() {
        self.towns.free();
        self.roads.free();
        self.by_name.free();
    }

    // Finds a town by its name, or adds it.
    (size_t, Error) town(Str name) {
        size_t *town, bool found, Error e = self.by_name.insert(name);

        if (e.failed() || found) {
            return e.failed() ? NONE : *town, e;
        }

        *town = self.towns.len();
        Town new = { .name = name, .roads = NONE,
                     .distance = UINT64_MAX, .before = NONE };

        return *town, self.towns.push(new);
    }

    // Adds a road to those that start in one town.
    Error add_road(size_t from, size_t to, uint64_t length) {
        Town *town = &self.towns[from];
        Road road = { .to = to, .next = town.roads, .length = length };
        town.roads = self.roads.len();

        return self.roads.push(road);
    }

    // Reads one line, such as "Oslo, Bergen, 463".
    // Returns false when it isn't one.
    (bool, Error) add_line(Str line) {
        Str first, Str rest, _ = line.cut(",");
        Str second, Str last, _ = rest.cut(",");
        Str from = ascii::trim(first);
        Str to = ascii::trim(second);
        uint64_t length, Error bad = fmt::parse_uint(ascii::trim(last));

        // With this limit, no sum of lengths grows too large for its type.
        if (from == "" || to == "" || bad.failed() || length > UINT32_MAX) {
            return false, (Error){};
        }

        size_t a, Error e = self.town(from);
        size_t b = NONE;

        if (!e.failed()) {
            b, e = self.town(to);
        }

        if (!e.failed()) {
            e = self.add_road(a, b, length);
        }

        if (!e.failed()) {
            e = self.add_road(b, a, length);
        }

        return true, e;
    }

    // Finds the shortest way from one town to another, by Dijkstra's method:
    // of all towns in the queue, no shorter way to the nearest can turn up.
    Error search(size_t start, size_t goal) {
        Heap<Stop> queue = {};
        defer queue.free();
        self.towns[start].distance = 0;
        Error e = queue.push((Stop){ .distance = 0, .town = start });
        Stop stop, bool any = queue.pop();

        while (any && stop.town != goal && !e.failed()) {
            Town here = self.towns[stop.town];
            size_t next = here.roads;

            // A longer way to the same town may have been queued before.
            if (stop.distance > here.distance) {
                next = NONE;
            }

            while (next != NONE && !e.failed()) {
                Road road = self.roads[next];
                Town *there = &self.towns[road.to];
                uint64_t distance = here.distance + road.length;

                if (distance < there.distance) {
                    there.distance = distance;
                    there.before = stop.town;
                    e = queue.push((Stop){ distance, road.to });
                }

                next = road.next;
            }

            stop, any = queue.pop();
        }

        return e;
    }

    // Prints the way to a town. Each town knows only the one before it.
    Error print_way(size_t goal) const {
        List<size_t> way = {};
        defer way.free();

        for (size_t at = goal; at != NONE; at = self.towns[at].before) {
            Error e = way.push(at);

            if (e.failed()) {
                return e;
            }
        }

        for (size_t i = way.len(); i-- > 0;) {
            Town town = self.towns[way[i]];
            io::printf("%6llu %.*s\n", (unsigned long long)town.distance,
                       (int)town.name.len, town.name.data);
        }

        return (Error){};
    }
}

// Reads the roads of a file, one on each line.
// Returns the number of the first line that isn't one, or 0.
static (size_t, Error) read_roads(Str text, Network *network) {
    Str rest = text;

    for (size_t number = 1; rest.len > 0; number++) {
        Str line, Str after, _ = rest.cut("\n");
        rest = after;

        if (ascii::trim(line) == "") {
            continue;
        }

        bool good, Error e = network.add_line(line);

        if (!good || e.failed()) {
            return good ? 0 : number, e;
        }
    }

    return 0, (Error){};
}

// Prints the shortest way between two towns, or returns false after
// a message when there is none.
static (bool, Error) print_route(Network *network, Str from, Str to) {
    Str names[] = { from, to };
    size_t towns[2] = {};

    for (size_t i = 0; i < 2; i++) {
        towns[i] = network.by_name.get_or(names[i], NONE);

        if (towns[i] == NONE) {
            stderr.printf("route: no road leads to %.*s\n",
                          (int)names[i].len, names[i].data);

            return false, (Error){};
        }
    }

    Error e = network.search(towns[0], towns[1]);

    if (e.failed()) {
        return false, e;
    }

    if (network.towns[towns[1]].distance == UINT64_MAX) {
        stderr.printf("route: no way from %.*s to %.*s\n", (int)from.len,
                      from.data, (int)to.len, to.data);

        return false, e;
    }

    return true, network.print_way(towns[1]);
}

int main(int argc, char **argv) {
    if (argc != 4) {
        stderr.write_line("usage: route file from to");

        return 2;
    }

    String text, Error e = fs::read_file(argv[1].to_str());
    defer text.free();
    Network network = {};
    defer network.free();
    size_t bad_line = 0;
    bool found = false;

    if (!e.failed()) {
        bad_line, e = read_roads(text, &network);
    }

    if (bad_line > 0) {
        stderr.printf("route: %s:%zu: not a road, such as: Oslo, Bergen, 463\n",
                      argv[1], bad_line);

        return 1;
    }

    if (!e.failed()) {
        found, e = print_route(&network, argv[2].to_str(), argv[3].to_str());
    }

    if (e.failed()) {
        stderr.printf("route: %s: %s\n", argv[1], e.message());
    }

    return found && !e.failed() ? 0 : 1;
}
```

```console
$ echo 'Oslo, Bergen, 463' > roads.txt
$ echo 'Oslo, Karlstad, 220' >> roads.txt
$ echo 'Oslo, Gothenburg, 293' >> roads.txt
$ echo 'Karlstad, Stockholm, 307' >> roads.txt
$ echo 'Gothenburg, Stockholm, 470' >> roads.txt
$ cove run route.cove roads.txt Bergen Stockholm
     0 Bergen
   463 Oslo
   683 Karlstad
   990 Stockholm
$ cove run route.cove roads.txt Bergen Rome; echo $?
route: no road leads to Rome
1
```

## Addendum C: primes.cove and its transcript

```cove
// primes.cove
import std::bitset { BitSet };
import std::cli { Arg, Args };
import std::error { Error };
import std::fmt;
import std::io;
import std::libc::math { sqrt };
import std::types { int64_t, size_t, uint64_t };

// The odd numbers in one part of the sieve. Their bits take 32 KiB, which
// stay close to the processor while they are crossed off.
static constexpr size_t PART = (size_t)1 << 18;

// Takes many numbers before it is written to the output.
static constexpr size_t BUFFER_SIZE = (size_t)1 << 16;

// Bit i stands for the number 2 * i + 1 in small, and for low + 2 * i in part.
struct Sieve {
    BitSet small;    // the odd primes up to the square root of the last number
    BitSet all;      // every bit set, to begin a part with
    BitSet part;
}

impl Sieve {
    // Finds the small primes, which are enough to sieve up to a number.
    Error prepare(uint64_t to) {
        // The last bit stands for the root, or for the odd number after it.
        size_t size = (size_t)sqrt((double)to) / 2 + 1;
        Error e = self.small.resize(size);

        if (!e.failed()) {
            e = self.all.resize(PART);
        }

        if (!e.failed()) {
            e = self.part.resize(PART);
        }

        if (e.failed()) {
            return e;
        }

        for (size_t i = 0; i < PART; i++) {
            self.all.insert(i);
        }

        for (size_t i = 1; i < size; i++) {
            self.small.insert(i);
        }

        // The square of 2 * i + 1 is the number of this bit.
        for (size_t i = 1; 2 * i * (i + 1) < size; i++) {
            if (self.small.contains(i)) {
                cross_off(&self.small, 2 * i * (i + 1), 2 * i + 1);
            }
        }

        return e;
    }

    void free() {
        self.small.free();
        self.all.free();
        self.part.free();
    }

    // Finds the primes among some odd numbers, of which low is the first.
    Error fill(uint64_t low, size_t size) {
        Error e = self.all.resize(size);

        if (!e.failed()) {
            e = self.part.resize(size);
        }

        if (e.failed()) {
            return e;
        }

        self.part.union_with(&self.all);
        uint64_t high = low + 2 * (uint64_t)size;
        auto walk = self.small.iter();
        size_t i = 0;

        while (walk.next(&i)) {
            uint64_t prime = 2 * (uint64_t)i + 1;
            uint64_t first = prime * prime;

            if (first >= high) {
                break;
            }

            // Smaller multiples have a smaller prime factor too.
            if (first < low) {
                first = (low + prime - 1) / prime * prime;
                first += first % 2 == 0 ? prime : 0;
            }

            cross_off(&self.part, (first - low) / 2, prime);
        }

        return e;
    }
}

// Removes every step-th bit, from a first one on.
static void cross_off(BitSet *numbers, size_t first, size_t step) {
    for (size_t i = first; i < numbers.size(); i += step) {
        numbers.remove(i);
    }
}

// Prints the primes from one number to another, or only counts them.
static Error run(uint64_t from, uint64_t to, bool count_only) {
    Sieve sieve = {};
    defer sieve.free();
    Error e = sieve.prepare(to);
    char buffer[BUFFER_SIZE];
    io::FileWriter file = io::FileWriter::over(stdout, buffer);
    io::Writer out = file.writer();
    size_t count = 0;

    // The only even prime
    if (from <= 2 && to >= 2) {
        count = 1;

        if (!count_only) {
            out.write("2\n");
        }
    }

    uint64_t low = from < 3 ? 3 : from | 1;

    while (low <= to && !e.failed()) {
        uint64_t left = (to - low) / 2 + 1;
        size_t size = left < PART ? left : PART;
        e = sieve.fill(low, size);

        if (count_only) {
            count += sieve.part.count();
        } else {
            auto walk = sieve.part.iter();
            size_t i = 0;

            while (walk.next(&i)) {
                out.write_uint(low + 2 * i);
                out.write_byte('\n');
            }
        }

        low += 2 * (uint64_t)size;
    }

    if (count_only) {
        out.write_uint(count);
        out.write_byte('\n');
    }

    return e.failed() ? e : file.flush();
}

int main(int argc, char **argv) {
    Args args = Args::make(argc, argv);
    Arg arg = {};
    uint64_t limits[2] = {};
    size_t given = 0;
    bool count_only = false;
    bool good = true;

    while (good && args.next(&arg)) {
        if (arg.text == "-c") {
            count_only = true;
        } else if (given < 2) {
            // parse_int leaves room to add to the largest number.
            int64_t number, Error e = fmt::parse_int(arg.text);
            good = !e.failed() && number >= 0;
            limits[given] = (uint64_t)number;
            given++;
        } else {
            good = false;
        }
    }

    if (!good || given != 2) {
        stderr.write_line("usage: primes [-c] from to");

        return 2;
    }

    Error e = run(limits[0], limits[1], count_only);

    if (e.failed()) {
        stderr.printf("primes: %s\n", e.message());

        return 1;
    }

    return 0;
}
```

```console
$ cove run primes.cove 1000000000000 1000000000100
1000000000039
1000000000061
1000000000063
1000000000091
$ cove run primes.cove -c 1 1000000
78498
```

## Addendum D: mandelbrot.cove and its transcript

```cove
// mandelbrot.cove
import std::cli { Arg, Args };
import std::error { Error };
import std::fmt;
import std::io;
import std::list { List };
import std::os;
import std::slice { Slice };
import std::string { Str, bytes_of };
import std::thread;
import std::types { int64_t, size_t, uint8_t };

// After this many steps, a point counts as part of the set.
static constexpr int64_t MOST_STEPS = 1000;

// Points that are computed together, one in each lane of a vector.
static constexpr size_t LANES = 8;

static constexpr int64_t DEFAULT_WIDTH = 1200;
static constexpr int64_t MOST_WIDTH = 30000;    // 1.8 GB of pixels

// A pixel of the image file.
struct Color {
    uint8_t red;
    uint8_t green;
    uint8_t blue;
}

// What to draw, and where. All threads share it, and each takes the next
// row that nobody has.
struct Picture {
    double left;
    double top;
    double step;    // from one pixel to the next
    size_t width;
    size_t height;
    Slice<Color> pixels;
    atomic size_t next_row;
}

// The set is black. The longer a point outside took, the lighter it is.
static inline Color color_of(int64_t steps) {
    if (steps == MOST_STEPS) {
        return (Color){};
    }

    // From 0 to almost 256, and half of that at 24 steps
    int64_t light = steps * 256 / (steps + 24);

    return (Color){
        .red = (uint8_t)(light * light / 256),
        .green = (uint8_t)(light * light / 256 * light / 256),
        .blue = (uint8_t)(64 + light * 3 / 4),
    };
}

// Draws one row. No expression has both a product and a sum, which some
// processors would round once and others twice: the picture would differ.
[[cpu("x86-64-v4", "x86-64-v3")]]
static void draw_row(const Picture *picture, double top, Slice<Color> row) {
    double<8> lanes = { 0, 1, 2, 3, 4, 5, 6, 7 };
    double<8> offsets = lanes * picture.step;

    for (size_t start = 0; start < row.len; start += LANES) {
        double across = (double)start * picture.step;
        double<8> left = offsets + across + picture.left;
        double<8> x = {};
        double<8> y = {};
        int64_t<8> steps = {};

        for (int64_t i = 0; i < MOST_STEPS; i++) {
            double<8> xx = x * x;
            double<8> yy = y * y;
            double<8> xy = x * y;

            // -1 in each lane whose point is still within 2 of the middle
            int64_t<8> inside = xx + yy <= 4;

            if (inside == 0) {
                break;
            }

            steps -= inside;
            x = xx - yy + left;
            y = xy + xy + top;
        }

        for (size_t i = 0; i < LANES && start + i < row.len; i++) {
            row[start + i] = color_of(steps[i]);
        }
    }
}

impl thread::Task for Picture {
    // Draws rows until none is left.
    void run() {
        size_t width = self.width;
        size_t row = thread::fetch_add(&self.next_row, 1, thread::RELAXED);

        while (row < self.height) {
            double down = (double)row * self.step;
            Slice<Color> pixels = self.pixels[row * width:(row + 1) * width];
            draw_row(self, self.top - down, pixels);
            row = thread::fetch_add(&self.next_row, 1, thread::RELAXED);
        }
    }
}

// Draws the picture with a thread for each processor.
static Error draw(Picture *picture) {
    List<thread::Thread> helpers = {};
    defer helpers.free();
    size_t count = os::cpu_count();
    Error e = helpers.reserve(count);

    if (e.failed()) {
        return e;
    }

    // This thread is one of them. If another can't start, the rest do its work.
    for (size_t i = 1; i < count && !e.failed(); i++) {
        thread::Thread helper = {};
        helper, e = thread::spawn(picture);

        if (!e.failed()) {
            e = helpers.push(helper);
        }
    }

    picture.run();

    for (size_t i = 0; i < helpers.len(); i++) {
        helpers[i].join();
    }

    return (Error){};
}

// Writes the picture in the PPM format: a short text, then the pixels.
static Error save(const Picture *picture, Str path) {
    io::File *file, Error e = io::open_file(path, io::WRITE_BINARY);

    if (e.failed()) {
        return e;
    }

    file.printf("P6\n%zu %zu\n255\n", picture.width, picture.height);
    file.write(bytes_of<Color>(picture.pixels));

    return file.close();
}

static int usage() {
    stderr.write_line("usage: mandelbrot [-w width] [-x middle] [-y middle] "
                      "[-z zoom] file");

    return 2;
}

int main(int argc, char **argv) {
    Args args = Args::make(argc, argv);
    Arg arg = {};
    int64_t width = DEFAULT_WIDTH;
    double x = -0.75;
    double y = 0;
    double zoom = 1;
    bool more = args.next(&arg);

    while (more && arg.is_option) {
        Str value, _ = args.value();
        Error e = {};

        if (arg.text == "-w") {
            width, e = fmt::parse_int(value);
        } else if (arg.text == "-x") {
            x, e = fmt::parse_double(value);
        } else if (arg.text == "-y") {
            y, e = fmt::parse_double(value);
        } else if (arg.text == "-z") {
            zoom, e = fmt::parse_double(value);
        } else {
            return usage();
        }

        if (e.failed()) {
            return usage();
        }

        more = args.next(&arg);
    }

    bool drawable = width >= 3 && width <= MOST_WIDTH && zoom > 0;

    if (!more || !drawable || args.rest().len > 0) {
        return usage();
    }

    // Without zoom, the picture is 3 wide and 2 high.
    double across = 3 / zoom;
    Picture picture = {
        .left = x - across / 2,
        .top = y + across / 3,
        .step = across / (double)width,
        .width = (size_t)width,
        .height = (size_t)width * 2 / 3,
    };

    List<Color> pixels = {};
    defer pixels.free();
    Error e = pixels.resize(picture.width * picture.height, (Color){});

    if (!e.failed()) {
        picture.pixels = pixels[:];
        e = draw(&picture);
    }

    if (!e.failed()) {
        e = save(&picture, arg.text);
    }

    if (e.failed()) {
        stderr.printf("mandelbrot: %.*s: %s\n",
                      (int)arg.text.len, arg.text.data, e.message());

        return 1;
    }

    return 0;
}
```

```console
$ cove run mandelbrot.cove -w 300 set.ppm
$ head -n 2 set.ppm
P6
300 200
$ cksum set.ppm
4274285708 180015 set.ppm
$ cove run mandelbrot.cove -x -0.7435 -y 0.1314 -z 800 spiral.ppm
```

---

## Notes

[^overlap]: `docs/std/map.md` counts the words of a literal, `docs/std/heap.md` finds shortest distances between five
    towns in an array, and `docs/book/threads.md` counts primes by dividing. Each shows one module on fixed data. The
    programs here read real input, combine the modules and print an answer that the small ones leave out: the best few
    words, the way itself, and the primes of a range far from 0.

[^primes-shape]: A sieve from 0 to N was the first idea. It uses little more than `BitSet`, which
    `docs/std/bitset.md` covers, and few people need such a list. BSD systems have a `primes` command that takes a
    range, so the need is real. The unchecked methods of `BitSet` are not used, because they gained nothing here: a
    version with `insert` and one with `insert_unchecked` both took 1.23 to 1.25 seconds up to 1000000000. Parts of
    2^17 to 2^21 numbers differed by less than 5 percent.

[^contraction]: Tried with `-w 300`. The program gives the checksum 4274285708 on x86-64 with AVX-512, with
    `-march=x86-64-v3`, with neither, without optimization, and for AArch64 under QEMU. A version with
    `x * x - y * y + left` gives 311278606 on AArch64 and in the AVX-512 copy, but 4274285708 where only the plain
    x86-64 instructions are used.
