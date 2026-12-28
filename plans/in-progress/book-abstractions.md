---
depends-on: [map-get-or-and-compare, beginner-error-notes]
---

# The Book of Cove, Part 4: Abstractions — Implementation Plan

## Overview

Part 4 of The Book of Cove follows [docs/book/a-small-grep.md](docs/book/a-small-grep.md). It takes a reader who knows Parts 1 to 3 through traits, generic functions, composition, generic structs and the containers, and ends with a tested log analyser. This plan holds every program with its real output, one finished chapter as the model, and for each other chapter what it explains and in what order. The implementer writes the prose.

It adds eleven pages to `docs/book/`, and changes a few sentences elsewhere. The check that follows each page, `check_transcript` in [tests/run.sh](tests/run.sh), covers new pages of `docs/book/` and stays as it is.

**Budget.** `src/`, `lib/` and `tests/`: 0 lines. Text: at most 4,910 words over the eleven pages, counted by `python3 tools/docs/prose_check.py`, which leaves out code blocks. The other changed pages together may grow by at most 40 words.

---

## Architecture Decisions

### The form of Parts 1 to 3 is kept

The precedent is [plans/implemented/book-larger-programs.md](plans/implemented/book-larger-programs.md), and behind it [plans/implemented/book-of-cove-pilot.md](plans/implemented/book-of-cove-pilot.md). The pilot's sections "The shape of a chapter" and "The tone" apply word for word: one page per chapter, one idea per page, each file shown once and whole, `console` blocks run and compared, `text` blocks not run. Programs use full names such as `io::printf`, and code lines have at most 80 characters.

### Each chapter prepares one part of the log analyser

| What the log analyser needs | Chapter that teaches it |
| --- | --- |
| `K: ops::Ord`, `compare` | Comparing your own types |
| `print_groups<K>`, one function for two kinds of key | Generic functions |
| the trait `Label` for texts and numbers, bounds | Traits of your own |
| `compose Stats stats;` in `Group` | Composition |
| `Group<K>` and `Groups<K>` | Generic structs |
| `insert`, and a change through the pointer it gives | Maps |
| a walk, a list of entries, `sort::sort_with` | Sorting by a rule |
| `Set<Str>` of the visitors | Sets |
| `OrderedMap<K, Stats>` | Ordered maps |

Choosing a container is not used by the analyser. It is there because the user's outline asks for it, and it introduces `Deque` and names `Heap`.

### Traits are met in use first, then written

The first chapter gives a type two of `std`'s traits, since that has a result at once: `==`, `<` and `sort::sort` work. It also keeps the promise that [Structs](docs/book/structs.md) makes about `==`. A trait of one's own is of use only as a bound, so it comes after generic functions and shares its page with bounds.

### A walk is a `while` loop over a pointer

The programs write `auto walk = map.iter();`, take the first entry before the loop, and the next one as the loop's last statement. The reader knows every part of that but `auto`. No walk of the book uses `continue`, which would skip the last statement.

### The analyser groups with an `OrderedMap`

`Groups<K>` needs `<` between its keys anyway, to put groups with equally many requests in a fixed order. So an `OrderedMap` asks for one trait, where a `Map` would ask for two more. It is also the slower choice for a large log, which leaves Part 6 a real improvement to find by measuring.[^room] The page says nothing about speed.

### Fields are compared with `ops::compare`

Every `compare` and every rule for `sort::sort_with` calls `ops::compare(a, b)`, for numbers and for texts alike. A rule that wants the largest first swaps the two. No program or exercise compares two texts in quotes with each other: `ops::compare("a", "b")` compares their addresses, not their letters.

### Three error messages come from `beginner-error-notes`

That plan changes what Cove says when a struct is passed for one that it composes, when a type lacks a trait, and when a list is passed for a slice. Where a page quotes one of these, the plan says **copy the message**: run the mistake with the compiler of that plan's result, and paste what it prints. Don't write it from this plan or from memory. Composition, Sets and the sample chapter quote one each. No page quotes the one about a list.

---

## The chapters

A cap is a hard maximum by `prose_check.py`. The page order is the order of the `Next:` links.

| # | Page `docs/book/…` | Title | The one idea | Program | New in `std` | Cap |
| --- | --- | --- | --- | --- | --- | --- |
| 1 | `comparing-your-own-types.md` | Comparing your own types | a trait is a promise that others can build on | `versions.cove` | `ops::Eq`, `ops::Ord`, `ops::compare` | 430 |
| 2 | `generic-functions.md` | Generic functions | write a function once, for any type | `reverse.cove` | – | 400 |
| 3 | `traits-of-your-own.md` | Traits of your own | a function says what it needs of a type | `prices.cove` | – | 500 |
| 4 | `composition.md` | Composition | a struct inside a struct, without the detour | `post.cove` | – | 400 |
| 5 | `generic-structs.md` | Generic structs | a type that holds any type | `extremes.cove` | – | 400 |
| 6 | `maps.md` | Maps | look a value up by its key | `words.cove` | `Map` | 420 |
| 7 | `sorting-by-a-rule.md` | Sorting by a rule | a function decides the order | `votes.cove` | `iter`, `sort_with` | 430 |
| 8 | `sets.md` | Sets | remember what you have seen | `robot.cove` | `Set`, `hash::Hash` | 430 |
| 9 | `ordered-maps.md` | Ordered maps | a map that keeps its keys in order | `buses.cove` | `OrderedMap` | 400 |
| 10 | `choosing-a-container.md` | Choosing a container | ask what you will do with the values | `average.cove` | `Deque` | 450 |
| 11 | `a-log-analyser.md` | A log analyser | putting Part 4 together | project `logstats` | – | 650 |

### 1. Comparing your own types

```cove
// versions.cove
import std::io;
import std::ops;
import std::sort;
import std::types { size_t };

// The version of a program, such as 2.10.
struct Version {
    int major;
    int minor;
}

impl ops::Eq for Version {
    bool equals(const Version *other) const {
        return self.major == other.major && self.minor == other.minor;
    }
}

impl ops::Ord for Version {
    int compare(const Version *other) const {
        if (self.major != other.major) {
            return ops::compare(self.major, other.major);
        }

        return ops::compare(self.minor, other.minor);
    }
}

int main() {
    Version versions[] = {
        { .major = 2, .minor = 10 },
        { .major = 1, .minor = 4 },
        { .major = 2, .minor = 9 },
    };
    Version installed = { .major = 2, .minor = 9 };

    sort::sort(versions);

    for (size_t i = 0; i < 3; i++) {
        Version version = versions[i];
        io::printf("%d.%d ", version.major, version.minor);

        if (version == installed) {
            io::write_line("is the one you have");
        } else if (version < installed) {
            io::write_line("is older");
        } else {
            io::write_line("is newer");
        }
    }

    return 0;
}
```

```console
$ cove run versions.cove
1.4 is older
2.9 is the one you have
2.10 is newer
```

New, in this order:

- The problem: Cove can't know what `==` and `<` mean for a struct of yours. As a number, 2.10 is less than 2.9, but as a version it is newer. So you say it.
- A **trait** is a list of functions that a type promises to have. `ops::Eq` asks for `equals`, and `ops::Ord` for `compare`. `impl ops::Eq for Version { … }` keeps the promise. It is an `impl` as in [Methods](docs/book/methods.md), with the name of the trait in front.
- `equals` gives `==` and `!=`. `self` is the left value, and `other` a pointer to the right one. Cove passes both, so the program writes `version == installed`.
- `compare` gives `<`, `<=`, `>` and `>=`. It returns a number below 0 if `self` comes first, above 0 if `other` does, and 0 if neither does. `ops::compare(a, b)` gives that number for two values that have an order already, such as two `int`s. Walk through 2.9 and 2.10: the majors are equal, so the minors decide.
- What a promise is good for: `sort::sort` was written long before `Version`, and sorts it, as it needs only `compare`.
- Without `impl ops::Eq`, in a `text` block:

    ```text
    versions.cove:37:21: error: '==' on 'struct Version' needs an impl of 'Eq' from std::ops that applies to it (spec 8.8)
       37 |         if (version == installed) {
          |                     ^
    ```

- The two traits are separate, and Cove doesn't check that they agree. `equals` should say yes exactly when `compare` gives 0. One sentence.

No "underneath" section. Exercises: add a third number, `patch`, to `Version`; give the `Walk` of [Structs](docs/book/structs.md) an order by speed.

Links: [std::ops](docs/std/ops.md), which also has `+`, `-`, `*` and `/`, and [Impl blocks and traits](docs/spec/3-impl-blocks-and-traits.md).

### 2. Generic functions

```cove
// reverse.cove
import std::io;
import std::slice { Slice };
import std::string { Str };
import std::types { size_t };

// Turns the values of a slice around, the last one first.
void reverse<T>(Slice<T> values) {
    for (size_t i = 0; i < values.len / 2; i++) {
        T kept = values[i];
        values[i] = values[values.len - 1 - i];
        values[values.len - 1 - i] = kept;
    }
}

int main() {
    int steps[] = { 4200, 8100, 3900 };
    Str days[] = { "Monday", "Tuesday", "Wednesday", "Thursday" };

    reverse(steps);
    reverse(days);

    io::printf("%d %d %d\n", steps[0], steps[1], steps[2]);
    io::write_line(days[0]);

    return 0;
}
```

```console
$ cove run reverse.cove
3900 8100 4200
Thursday
```

New:

- Turning an array around is the same work for numbers and for texts. Without a generic function, you would write it once for `int` and once for `Str`.
- `<T>` after the name makes `T` a **type parameter**: a name for a type that each call fills in. In the body, `T kept` is a variable of that type. By custom it is one capital letter.
- In `reverse(steps)`, Cove sees an array of `int`s, so `T` is `int`. You can write it too, `reverse<int>(steps)`. You have done that already with `test::equal<size_t>` in [Tests and benchmarks](docs/book/tests-and-benchmarks.md), and `sort::sort` found its type by itself.
- `reverse` takes a slice that it may change, so there is no `const`.
- How far a `T` goes: you can copy it, pass it and take its address, whatever the type is. You can't write `kept == values[0]` or `kept + 1`, as not every type has those. Cove says so at the function, not at some call far away. The next chapter shows how to ask for more. In a `text` block, only the message: `'==' on type parameter 'T' needs the bound 'Eq' from std::ops, as in '<T: ops::Eq>'`.
- The loop runs to `values.len / 2`, as each round puts two values in place. With three values, the middle one stays.

Underneath: Cove makes one copy of the function for each type that the program uses it with. So a call is as fast as one of a function written for that type. The program grows a little with each type. Because of the copies, a generic function that other files use can't use a `static` function of its own file. One sentence, as the log analyser meets it.

Exercises: make `swap` from [Pointers](docs/book/pointers.md) generic; write `last_or`, which returns the last value of a slice, or a value that the caller gives when the slice is empty.

Link: [Generics](docs/spec/8-generics.md).

### 3. Traits of your own

[The sample chapter](#sample-chapter-docsbooktraits-of-your-ownmd) is complete.

### 4. Composition

```cove
// post.cove
import std::io;
import std::string { Str };

struct Address {
    Str name;
    Str town;
}

impl Address {
    void print() const {
        io::printf("%.*s, ", (int)self.name.len, self.name.data);
        io::write_line(self.town);
    }
}

struct Letter {
    compose Address to;
    bool express;
}

struct Parcel {
    compose Address to;
    int grams;
}

int main() {
    Letter letter = { .name = "Ada", .town = "Lund", .express = true };
    Parcel parcel = { .name = "Grace", .town = "Visby", .grams = 1400 };

    letter.print();
    parcel.print();

    parcel.town = "Kiruna";
    parcel.print();
    io::printf("Still %d grams\n", parcel.grams);

    return 0;
}
```

```console
$ cove run post.cove
Ada, Lund
Grace, Visby
Grace, Kiruna
Still 1400 grams
```

New:

- A letter and a parcel both have an address. You could give each a `name` and a `town`, and write `print` twice. Or a field `Address to`, and then write `letter.to.town` everywhere.
- `compose Address to;` is a field, as any other. With `compose`, the fields and methods of the `Address` can be reached as if they were the letter's own: `letter.town`, `letter.print()`. `letter.to.town` works as well. Building a struct from smaller ones in this way is called **composition**.
- The braces fill the inner fields by name too.
- In `letter.print()`, `self` is the address inside the letter. `print` knows nothing of letters, so it can't print `express`.
- If `Parcel` gets a `print` of its own, `parcel.print()` means that one, and `parcel.to.print()` is still the address's. A fragment:

    ```cove
    impl Parcel {
        void print() const {
            io::printf("%d g to ", self.grams);
            self.to.print();
        }
    }
    ```

- A parcel has an address, but it isn't one. A function that takes a `const Address *` gets `&parcel.to`. Passing `&parcel` is an error, and the message shows what to write. Quote it in a `text` block. **Copy the message** from this change: give `post.cove` a function `void greet(const Address *address)`, and call `greet(&parcel)`.
- The traits of `Address` don't come along. One sentence.

Underneath: the inner struct lies inside the outer one. `letter.town` and `letter.to.town` are the same place in memory, so the short way costs nothing.

Exercises: give `Letter` a `print` that adds "express" for a letter that is; write `move_to`, a method of `Address` that takes a new town, and call it on a parcel.

Link: [Struct composition](docs/spec/5-composition.md).

### 5. Generic structs

```cove
// extremes.cove
import std::io;
import std::ops;
import std::string { Str };
import std::types { size_t };

// The smallest and the largest of the values it has seen.
struct Extremes<T: ops::Ord> {
    T least;
    T most;
    size_t count;
}

impl<T: ops::Ord> Extremes<T> {
    void add(T value) {
        if (self.count == 0 || value < self.least) {
            self.least = value;
        }

        if (self.count == 0 || value > self.most) {
            self.most = value;
        }

        self.count++;
    }
}

int main() {
    double degrees[] = { 14.5, 11.0, 19.5, 16.0 };
    Str towns[] = { "Lund", "Kiruna", "Visby", "Falun" };
    Extremes<double> temperatures = {};
    Extremes<Str> names = {};

    for (size_t i = 0; i < 4; i++) {
        temperatures.add(degrees[i]);
        names.add(towns[i]);
    }

    io::printf("From %.1f to %.1f\n", temperatures.least, temperatures.most);
    io::write_line(names.least);
    io::write_line(names.most);

    return 0;
}
```

```console
$ cove run extremes.cove
From 11.0 to 19.5
Falun
Visby
```

New:

- `List<int64_t>` is a type of `std` that holds any type. Your structs can do the same. `struct Extremes<T: ops::Ord>` has fields of the type `T`, and `Extremes<double>` is the struct with `double` in their place.
- The bound is the one from the last chapters: `add` compares, so the values must have an order.
- `impl<T: ops::Ord> Extremes<T>` says it again: for any such `T`, these are the methods of `Extremes<T>`. The first `<…>` introduces `T`, and the second uses it.
- For a variable, you always write the type, `Extremes<double>`. Without it, Cove reports `'Extremes' is generic; write its type arguments, as in 'Extremes<int>'`.
- `Extremes<double> temperatures = {};` starts with zeroes, which are no temperatures anyone has measured. That is why `add` looks at `count` first. In `a || b`, `b` is looked at only when `a` is false.
- `Extremes<double>` and `Extremes<Str>` are two different types. You can't assign one to the other.
- A `Str` in it is a view, as always. The text must live as long.

No "underneath" section. Exercises: use `Extremes` with the `Version` of the first chapter; write a generic struct `Last<T>` that remembers the last two values that it was given.

Link: [Generic structs](docs/spec/8-generics.md#82-generic-structs).

### 6. Maps

```cove
// words.cove
import std::error { Error };
import std::io;
import std::map { Map };
import std::string { Str };
import std::types { size_t };

// Counts each word of a text whose words have one space between them.
Error count_words(Map<Str, int> *counts, Str text) {
    Str rest = text;

    while (rest.len > 0) {
        Str word, Str after, _ = rest.cut(" ");
        int *count, _, Error e = counts.insert(word);

        if (e.failed()) {
            return e;
        }

        *count += 1;
        rest = after;
    }

    return (Error){};
}

int main() {
    Map<Str, int> counts = {};
    defer counts.free();
    Error e = count_words(&counts, "the cat saw the dog and the dog ran");

    if (e.failed()) {
        stderr.printf("Cannot count: %s\n", error::message(e));

        return 1;
    }

    Str wanted[] = { "the", "dog", "bird" };

    for (size_t i = 0; i < 3; i++) {
        io::printf("%d ", counts.get_or(wanted[i], 0));
        io::write_line(wanted[i]);
    }

    io::printf("%zu different words\n", counts.len());

    return 0;
}
```

```console
$ cove run words.cove
3 the
2 dog
0 bird
6 different words
```

New:

- In a list, you find a value by its position. A **map** finds it by a **key**, any value you choose. `Map<Str, int>` has texts for keys and an `int` for each. Each key is there once. A telephone book is the everyday picture.
- `counts.insert(word)` has three results: a pointer to the value of that key, whether the key was there before, and an `Error`, as the map may need more memory. A new key gets the value 0. So the program needs no test of its own: it adds one to whatever is there, through the pointer. `_` drops the second result.
- `counts.get_or(word, 0)` gives the value of a key, or the 0 when the key isn't there. It adds nothing, so the map still has six words after the question about `bird`.
- Sometimes a missing key is something else than a 0. `counts.get(word)` gives a pointer to the value, or null when there is no such key, as `find` did in [Null pointers](docs/book/null-pointers.md). The `const` says that you only read. A fragment:

    ```cove
    const int *count = counts.get("bird");

    if (count == nullptr) {
        io::write_line("The text has no birds.");
    }
    ```

- A table: `map.put(key, value)` sets a value, whatever was there; `map.get_or(key, otherwise)`; `map.get(key)`; `map.insert(key)`; `map.remove(key)` takes a key out; `map.len()`. `put` returns an `Error`.
- The keys are views of the text. The map holds no copy, so the text must live as long as the map. A map frees only its own memory, as a list does.
- An `insert` can move the values, as `push` can in a list. Use the pointer at once, and don't keep it.

Underneath: the map works out a number from the key, its **hash**, and the number says where in the map to look. So it doesn't go through all keys, however many there are.

Exercises, neither of which needs a walk: count the letters of a text with a `Map<char, int>`; let the program count the words of a file that it gets on the command line, where a newline ends a word too.

Link: [std::map](docs/std/map.md).

### 7. Sorting by a rule

```cove
// votes.cove
import std::error { Error };
import std::io;
import std::list { List };
import std::map { Entry, Map };
import std::ops;
import std::slice { Slice };
import std::sort;
import std::string { Str };
import std::types { size_t };

// Most votes first, and by name where two have as many.
int by_votes(const Entry<Str, int> *a, const Entry<Str, int> *b) {
    if (a.value != b.value) {
        return ops::compare(b.value, a.value);
    }

    return ops::compare(a.key, b.key);
}

// Counts the votes, and gives an entry for each name, sorted by votes.
(List<Entry<Str, int>>, Error) ranking(Slice<const Str> votes) {
    Map<Str, int> counts = {};
    defer counts.free();
    List<Entry<Str, int>> entries = {};

    for (size_t i = 0; i < votes.len; i++) {
        int *count, _, Error e = counts.insert(votes[i]);

        if (e.failed()) {
            return entries, e;
        }

        *count += 1;
    }

    auto walk = counts.iter();
    const Entry<Str, int> *entry = walk.next();

    while (entry != nullptr) {
        Error e = entries.push(*entry);

        if (e.failed()) {
            return entries, e;
        }

        entry = walk.next();
    }

    sort::sort_with(entries[:], by_votes);

    return entries, (Error){};
}

int main() {
    Str votes[] = { "red", "blue", "green", "blue", "white", "red", "blue" };
    List<Entry<Str, int>> entries, Error e = ranking(votes);
    defer entries.free();

    if (e.failed()) {
        stderr.printf("Cannot count: %s\n", error::message(e));

        return 1;
    }

    for (size_t i = 0; i < entries.len(); i++) {
        io::printf("%d ", entries[i].value);
        io::write_line(entries[i].key);
    }

    return 0;
}
```

```console
$ cove run votes.cove
3 blue
2 red
1 green
1 white
```

New:

- A map has no order that you can count on. To show the winner first, put its entries in a list and sort that.
- `counts.iter()` begins a walk through the map, and `walk.next()` gives a pointer to the next entry, or null at the end. An `Entry` has a `key` and a `value`. `auto` lets Cove fill in the type of `walk`, which is long and of no interest.
- The walk's shape, as [the decision above](#a-walk-is-a-while-loop-over-a-pointer) gives it. `*entry` is the entry itself, so `push` copies it. The copy stays when the map is freed at the end of `ranking`; the texts belong to `votes`.
- `sort::sort` needs an `ops::Ord`, and an entry has none. There may also be several orders that make sense. `sort::sort_with` takes the rule as its second argument: a function. `by_votes` without parentheses is the function itself, and the sort calls it, many times.
- The rule gets pointers to two entries, and answers as `compare` does: below 0 when `a` comes first. `ops::compare(a.value, b.value)` would put the fewest votes first. The program wants the most first, so it swaps the two.
- Two colours have one vote. Without the last line of `by_votes`, either could come first. A rule that always decides gives the same output every time.
- The names are compared in the usual way, `a` before `b`. `ops::compare` takes texts as well as numbers.

No "underneath" section. Exercises: sort by name only; print only the first two, also when there are fewer.

Link: [std::sort](docs/std/sort.md).

### 8. Sets

```cove
// robot.cove
import std::error { Error };
import std::hash;
import std::io;
import std::ops;
import std::set { Set };
import std::string { Str };
import std::types { size_t, uint64_t };

// A square of the floor.
struct Square {
    int x;
    int y;
}

impl ops::Eq for Square {
    bool equals(const Square *other) const {
        return self.x == other.x && self.y == other.y;
    }
}

impl hash::Hash for Square {
    uint64_t hash(uint64_t seed) const {
        return self.y.hash(self.x.hash(seed));
    }
}

int main() {
    Str moves = "RRULLDRU";
    Square robot = {};
    Set<Square> cleaned = {};
    defer cleaned.free();

    for (size_t i = 0; i < moves.len; i++) {
        switch (moves[i]) {
        case 'R':
            robot.x++;
            break;
        case 'L':
            robot.x--;
            break;
        case 'U':
            robot.y++;
            break;
        case 'D':
            robot.y--;
            break;
        }

        bool been_here, Error e = cleaned.insert(robot);

        if (e.failed()) {
            stderr.printf("Cannot add: %s\n", error::message(e));

            return 1;
        }

        if (been_here) {
            io::printf("Again at %d, %d\n", robot.x, robot.y);
        }
    }

    io::printf("%zu squares cleaned\n", cleaned.len());

    return 0;
}
```

```console
$ cove run robot.cove
Again at 1, 0
Again at 1, 1
6 squares cleaned
```

New:

- A **set** holds each value once, and tells whether it has one. It is a map with keys and no values. Say what the letters of `moves` mean: right, left, up and down.
- `cleaned.insert(robot)` has two results: whether the value was there before, and an `Error`. So one call asks and adds. `cleaned.contains(square)` only asks.
- A set of numbers or texts needs nothing more. A type of your own needs two traits: `ops::Eq`, and `hash::Hash`. A hash is the number from [Maps](docs/book/maps.md). `hash` makes it from the fields: the hash of `x` goes into that of `y`. `seed` is a number to start from, and `std` passes it. `uint64_t` is a whole number of 64 bits that is never negative. Copy the shape for your own structs, one field after the other.
- The rule: use the same fields in `equals` and in `hash`. If two values are equal but have different hashes, the set may keep both, and Cove doesn't notice.
- The same two traits make a type a key of a `Map`.
- Without `impl hash::Hash`, Cove reports that `Square` lacks it. In a `text` block; **copy the message** from `robot.cove` without that `impl`.
- Each `case` ends with `break;`, as [Text](docs/book/text.md) said. This `break` leaves the `switch`, not the loop.

No "underneath" section. Exercises: the square where the robot starts isn't counted until it comes back; count it from the beginning; print each vote of [Sorting by a rule](docs/book/sorting-by-a-rule.md) only the first time it comes.

Links: [std::set](docs/std/set.md), [std::hash](docs/std/hash.md).

### 9. Ordered maps

```cove
// buses.cove
import std::error { Error };
import std::io;
import std::ordered { Entry, OrderedMap };
import std::string { Str };
import std::types { size_t };

// A bus and when it leaves.
struct Bus {
    Str time;
    Str town;
}

int main() {
    Bus buses[] = {
        { .time = "09:40", .town = "Lund" },
        { .time = "07:15", .town = "Visby" },
        { .time = "12:05", .town = "Falun" },
        { .time = "08:30", .town = "Kiruna" },
    };
    OrderedMap<Str, Str> table = {};
    defer table.free();

    for (size_t i = 0; i < 4; i++) {
        Error e = table.put(buses[i].time, buses[i].town);

        if (e.failed()) {
            stderr.printf("Cannot add: %s\n", error::message(e));

            return 1;
        }
    }

    io::write_line("From 08:00:");
    auto walk = table.iter_from("08:00");
    const Entry<Str, Str> *entry = walk.next();

    while (entry != nullptr) {
        io::printf("%.*s ", (int)entry.key.len, entry.key.data);
        io::write_line(entry.value);
        entry = walk.next();
    }

    return 0;
}
```

```console
$ cove run buses.cove
From 08:00:
08:30 Kiruna
09:40 Lund
12:05 Falun
```

New:

- An **ordered map** is used like a map, with `put`, `get`, `get_or`, `insert` and `remove`, but keeps its keys in order. A walk gives the smallest key first. The buses went in out of order.
- `iter_from("08:00")` begins at the first key that isn't less than the one you give. That key need not be there. `iter()` begins at the first of all.
- Times written with two digits for the hour sort right as texts. `9:40` would come after `12:05`.
- The keys need `ops::Ord`, and no hash. So `Version` could be a key as it is.
- An `insert` of a new key, a `put` of one, or a `remove` ends a walk. Don't change the map in the middle of one. A plain map has the same rule in a milder form; don't explain the difference.
- Two buses at one time: a key is there once, so the second would replace the first. Name it, since the reader will think of it.

Underneath: an ordered map finds a key by comparing it with others, a few at each step. So it takes some more steps than a map. Use it when you need the order.

Exercises: print only the next bus after a time from the command line, or that there is none today; print the buses that leave before 10:00.

Link: [std::ordered](docs/std/ordered.md).

### 10. Choosing a container

The page begins with the question, and then the table:

| What you do with the values | Container |
| --- | --- |
| you know how many there are | an array |
| add at the end, go through them, use positions | `List` |
| add at one end and take out at the other | `Deque` |
| find a value by its key | `Map` |
| ask whether you have seen it | `Set` |
| find by key, and go through the keys in order | `OrderedMap`, `OrderedSet` |
| always take out the smallest one next | `Heap` |

A **container** is a type that holds other values. Then the program, which needs one that the reader hasn't met:

```cove
// average.cove
import std::deque { Deque };
import std::error { Error };
import std::io;
import std::types { size_t };

constexpr size_t DAYS = 3;

int main() {
    double degrees[] = { 14, 17, 20, 11, 8 };
    Deque<double> recent = {};
    defer recent.free();
    double sum = 0;

    for (size_t i = 0; i < 5; i++) {
        Error e = recent.push_back(degrees[i]);

        if (e.failed()) {
            stderr.printf("Cannot add: %s\n", error::message(e));

            return 1;
        }

        sum += degrees[i];

        if (recent.len() > DAYS) {
            double oldest, _ = recent.pop_front();
            sum -= oldest;
        }

        io::printf("Day %zu: %.1f\n", i + 1, sum / (double)recent.len());
    }

    return 0;
}
```

```console
$ cove run average.cove
Day 1: 14.0
Day 2: 15.5
Day 3: 17.0
Day 4: 16.0
Day 5: 13.0
```

New:

- The program prints the average of the last three days. Each day, a new number comes in at one end, and the oldest goes out at the other. That is the third row: a **deque**, said like "deck", short for double-ended queue.
- `push_back` adds at the end, and `pop_front` takes the first out, with a `bool` that is false if there was none. There are `push_front` and `pop_back` too.
- Why not a list: `list.remove(0)` works, but moves every later value one step down, as [Lists](docs/book/lists.md) said. For three values that doesn't matter. For a long queue it does.
- When in doubt, begin with a `List`, or with a `Map` if you look things up. Change it when you know more.
- What they have in common: `{}` is empty, `free()` gives the memory back, adding returns an `Error`, and `len()` is the number of values. A container frees only its own memory.
- Pointers into any of them are good only until the next change. That rule is safe for all of them.
- [std](docs/std/README.md) has more: [Pool](docs/std/pool.md) and [BitSet](docs/std/bitset.md) as links in one sentence.

No "underneath" section, and no claim about which is faster beyond the one on `remove(0)`. Exercises: print the highest of the last three days as well, by going through `recent[i]`; for each, say which container: the players of a game by name, the last ten commands you typed, the prizes of a raffle that are left, the patients at a clinic with the most urgent first.

### 11. A log analyser

The page opens with what a log is: a web server writes a line for each page that somebody asks for. A line holds the time, the visitor, the page, a status and the milliseconds that the answer took. 200 means that all went well, 404 that there is no such page, and 500 that the server failed.

```console
$ cove init logstats
created project 'logstats'
$ cd logstats
```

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

```console
$ cove test -j 1
ok   report_test::puts_the_busiest_page_first (2 ms)
ok   report_test::counts_the_lines_it_cannot_read (2 ms)
2 passed, 0 failed, 0 skipped
```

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

The page has a heading per file, in the order above: `## One line of the log`, `## Groups of requests`, `## The report`, `## Testing it`, `## The program`, `## Running it`. A short text follows each file, with only what is new:

- **`request.cove`.** `take_word` changes the caller's `rest`, so it takes a pointer. `parse` returns an error for a line that it can't read. An empty text is no number, so a line with too few words fails by itself.
- **`groups.cove`.** Pages are texts and statuses are numbers, so `Groups<K>` is written once for both. `Stats` knows how to count, and nothing of keys. `Group` composes it, so `a.requests` works in `busiest_first`. `K` must have an order, for the map and for groups with equally many requests. `busiest_first<K>` is written with its type, as it is passed and not called. It has no `static`, since `ranking` is copied into other files and has to find it there.
- **`report.cove`.** `Label` is a trait of its own because a text and a number are printed in different ways. `%-10.*s` fills a text up to 10 letters, and the `-` puts it to the left; `%8zu` fills up a number from the left, as `%4d` did in [Repeating](docs/book/repeating.md). In `impl Label for int64_t`, the number is `*self`. `add_request` uses the shape of [Reading a whole file](docs/book/reading-a-whole-file.md): each step runs only if the last one went well. `_, e = …` puts a result in the `e` that is there already, as no type stands before it. A line that can't be read is counted, not an error, since one bad line shouldn't stop the rest.
- **`report_test.cove`.** Texts in quotes that follow each other are one text. The report takes a text and not a file name, so a test needs no file.
- **`main.cove`.** Nothing new but the order of the two `defer`s: the report goes before the text that its views look at.
- **Running it.** `>>` adds to a file, where `>` begins anew.

`## What happens underneath`: the log is read into memory once, and each page and visitor is a view of it. No text is copied. So the log must live as long as the report.

Exercises:

1. Add a third table, by hour. The hour is `request.time[0:2]`. What if a line's time is shorter than that? Let `parse` refuse it.
2. Sort the pages by their slowest answer instead.
3. `Groups` could use a `Map`. Try it: what does `K` need then?

The links: [std::ordered](docs/std/ordered.md), [std::set](docs/std/set.md), [std::sort](docs/std/sort.md) and [Generics](docs/spec/8-generics.md). The page ends with:

````markdown
That is the end of Part 4. Part 5, which is not written yet, is about programs that work with the system: processes, time, threads and the network. In Part 6, you will come back to this log analyser and make it faster.
````

---

## Sample chapter: `docs/book/traits-of-your-own.md`

Copy this text as it is, but for the `text` block: **copy the message** from `prices.cove` without `impl Priced for Book`, as `beginner-error-notes` may have changed it. The chapter passed `check_transcript` and `check_doc` with 480 words. Its links need the other pages to exist.

````markdown
# Traits of your own

A generic function that needs more than a copy has to say what it needs. You can put that in a trait of your own. This program adds up prices, of fruit and of books:

```cove
// prices.cove
import std::io;
import std::slice { Slice };
import std::string { Str };
import std::types { size_t };

// Something with a price, in cents.
trait Priced {
    int price() const;
}

struct Fruit {
    int grams;
    int cents_per_kilo;
}

struct Book {
    Str title;
    int cents;
}

impl Priced for Fruit {
    int price() const {
        return self.grams * self.cents_per_kilo / 1000;
    }
}

impl Priced for Book {
    int price() const {
        return self.cents;
    }
}

// Adds up the prices of things of one type.
int total<T: Priced>(Slice<const T> things) {
    int cents = 0;

    for (size_t i = 0; i < things.len; i++) {
        cents += things[i].price();
    }

    return cents;
}

int main() {
    Fruit fruit[] = {
        { .grams = 500, .cents_per_kilo = 320 },
        { .grams = 1200, .cents_per_kilo = 250 },
    };
    Book books[] = { { .title = "Emma", .cents = 990 } };

    io::printf("Fruit: %d cents\n", total(fruit));
    io::printf("Books: %d cents\n", total(books));

    return 0;
}
```

```console
$ cove run prices.cove
Fruit: 460 cents
Books: 990 cents
```

## Writing a trait

A trait is a list of functions, each with a semicolon where its body would be:

```cove
trait Priced {
    int price() const;
}
```

It says what a type must be able to do, and not how. Each type answers in its own `impl`. A book has a fixed price, and the price of fruit follows from its weight.

If an `impl` leaves `price` out, or gives it another result, Cove reports an error. `price` is a method like any other, so `books[0].price()` works too.

## Asking for a trait

In `total<T: Priced>`, the part after the colon is a **bound**. Read it as "for any type `T` that has the trait `Priced`". It works in both directions:

- **Inside `total`,** you can call `price()` on a `T`. Without the bound, Cove knows nothing about `T`, and reports an error at the call.
- **Outside,** you can pass only types that keep the promise. If `Book` had no `impl Priced`, the call would be the error:

```text
prices.cove:47:37: error: 'struct Book' does not satisfy the bound 'Priced' of type parameter 'T' of 'total' (spec 8.7)
   47 |     io::printf("Books: %d cents\n", total(books));
      |                                     ^
```

So you learn of a missing piece when you build the program, not when it runs.

## The traits of std as bounds

A bound can name any trait. With `ops::Ord`, a function may compare its values:

```cove
T largest<T: ops::Ord>(Slice<const T> values) {
    T best = values[0];

    for (size_t i = 1; i < values.len; i++) {
        if (values[i] > best) {
            best = values[i];
        }
    }

    return best;
}
```

This is `largest` from [Arrays and slices](arrays-and-slices.md), but it now takes numbers, texts and your own `Version`. Numbers and texts have `ops::Ord` already. `sort::sort` has the same bound, and that is why it could sort your versions.

If a function needs two traits, join them with a `+`, as in `<T: Priced + ops::Ord>`.

## One type at a time

`T` stands for one type in each call. So `total` takes a slice of fruit or a slice of books, but there is no slice that holds both. To add up a whole basket, call `total` twice and add the results.

## Traits for types you didn't write

You can give your own trait to a type of `std`, or to a number. After `impl Priced for int`, `total` takes an array of `int`s too. In that `impl`, `self` is a pointer to the number, so the number itself is `*self`.

What you can't do is give a trait of `std` to a type of `std`: `impl ops::Ord for Str` is an error in your program. One of the two has to be yours, and in the same file as the `impl`.

## What happens underneath

Cove makes one copy of `total` for `Fruit` and one for `Book`. Each copy calls its own `price` directly, so nothing has to be looked up while the program runs.

## Exercises

1. Add a struct `Ticket` with a price for adults and a number of children who pay half. Give it the trait, and add up some tickets.
2. Write `cheapest`, which returns the lowest price in a slice of any type that has the trait.

[Impl blocks and traits](../spec/3-impl-blocks-and-traits.md#33-traits) and [Bounds](../spec/8-generics.md#87-bounds) have the exact rules.

Next: [Composition](composition.md)
````

---

## Changes to other pages

| File | Now | Becomes |
| --- | --- | --- |
| `docs/book/structs.md:67` | "Part 4 will show how to tell Cove what `==` means for a type of your own." | "[Comparing your own types](comparing-your-own-types.md) shows how to tell Cove what `==` means for a type of your own." |
| `docs/book/a-small-grep.md:296` | "That is the end of Part 3. Part 4, which is not written yet, is about code that works for many types." | "That is the end of Part 3. Part 4 is about code that works for many types.", a blank line, and `Next: [Comparing your own types](comparing-your-own-types.md)` |
| `docs/book.md:69`, Part 4 | the heading with "(not written yet)" and its paragraph | the heading `### Part 4: Abstractions` and a numbered list of the eleven chapters, from 1 |

`mkdocs.yml` gets a new group after `Larger programs:`, named `Abstractions:`, with the eleven pages in order.

---

## Ordered Implementation Steps

1. **`docs/book/traits-of-your-own.md`:** the sample text, with its error message copied anew. Check: `make test ONLY='docs/book/traits-of-your-own.md*'` passes the build and the `:console` check.
2. **Chapters 1, 2, 4 and 5,** in order, each by its notes, with programs and `console` blocks as given. Check each page: `python3 tools/docs/prose_check.py docs/book/<page>.md` shows at most its cap, no paragraph over 150 words and no sentence over 40; `make test ONLY='docs/book/<page>.md*'` passes. In every chapter, for each error message and each claim about a mistake, make the change by hand and see it happen.
3. **Chapters 6 to 10,** in the same way.
4. **`docs/book/a-log-analyser.md`,** in the same way.
5. **The other pages, the index and `mkdocs.yml`.** Check: `grep -rn 'Part 4 will\|Part 4, which' docs/book` prints nothing, and `make docs` succeeds. It fails before this step, as pages link to pages not written yet.
6. **Solve every exercise once,** from the book alone. One that needs something the book has not shown gets a hint or goes.
7. **First reading.** A fresh agent plays a reader who knows only Python. It gets the pages of Parts 1 to 4 and nothing else. It reads Part 4 in order and lists every term used before it is explained, every step it could not follow, every place too short to understand, and every claim it would misread. After Traits of your own, Maps and Sets it writes down, in its own words, what a bound promises to each side, why `insert` needs no test for a new word, and why `equals` and `hash` use the same fields. A wrong answer is a finding about the page.
8. **Fix what it found,** within the caps. Where a cap stands in the way, cut something less useful.
9. **Second reading,** by a new agent with the same brief that is not told of the first. Fix again.
10. **The notes,** as [Documentation Impact](#documentation-impact) lists them, and the final checks.

Commits: traits and generic functions (chapters 1 to 3); composition and generic structs; the containers (6 to 10); the log analyser; the other pages with the index and the navigation; the notes. Fixes from the readings fold into the commit of their page.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Create | `docs/book/comparing-your-own-types.md`, `generic-functions.md`, `traits-of-your-own.md`, `composition.md`, `generic-structs.md`, `maps.md`, `sorting-by-a-rule.md`, `sets.md`, `ordered-maps.md`, `choosing-a-container.md`, `a-log-analyser.md` |
| Modify | `docs/book/structs.md`, `docs/book/a-small-grep.md`, `docs/book.md`, `mkdocs.yml` |
| Modify | `.agents/ssot/docs-writing.md`, `.agents/ssot/README.md` |

---

## Verification

- `make test ONLY='docs/book* site'` passes: each program builds with `-Werror -Wall -Wextra`, and each `console` block prints what the page shows.
- `python3 tools/docs/prose_check.py docs/book/<the eleven new pages>` adds up to at most 4,910 words, and each page is within its cap.
- This prints nothing for the new pages but error messages in `text` blocks, which stay as Cove prints them:

    ```sh
    awk '/^ *```/{c=!c;next} c&&length>80{print FILENAME": "FNR": "$0}' docs/book/*.md
    ```
- `git diff --stat <base> -- src lib tests` prints nothing.
- By eye, with `make docs-serve`: the index, Choosing a container and A log analyser.

A stack that changes nothing under `src/` needs no `make test-checked`.

---

## Documentation Impact

- **`.agents/ssot/docs-writing.md`:** under Plan choices, those of this plan: the eleven chapters and their caps; `std`'s traits met in use before a trait of one's own; traits of one's own and bounds on one page; a walk as a `while` loop over a pointer; fields compared with `ops::compare`; `get_or` before `get`; the analyser's `OrderedMap`, which leaves Part 6 the change to a `Map`.
- **`.agents/ssot/README.md`:** the file's line says that Parts 1 to 4 are written.
- `README.md`, `CLAUDE.md`, `WRITING.md` and `tests/CLAUDE.md` name the book as a whole and stay as they are.

---

## Potential Challenges

- **A map's order must not reach a `console` block.** Every program that walks a `Map` sorts first, with a rule that decides between equals. Keep it so when changing a program.
- **A page's whole files share one directory,** and in a project they go to `source/`. The `cove init` block stands before the first file.
- **`ops::compare` and the method `compare` share a name.** The first takes two values, and an `impl ops::Ord` holds the second. Comparing your own types says so in one sentence.
- **The word "hash" comes in two chapters.** Maps explains it, and Sets uses it.

## Critical Files

- [plans/implemented/book-larger-programs.md](plans/implemented/book-larger-programs.md) and [plans/implemented/book-of-cove-pilot.md](plans/implemented/book-of-cove-pilot.md), with their Implementation Notes.
- [docs/book/methods.md](docs/book/methods.md), [docs/book/pointers.md](docs/book/pointers.md), [docs/book/null-pointers.md](docs/book/null-pointers.md), [docs/book/lists.md](docs/book/lists.md) and [docs/book/a-small-grep.md](docs/book/a-small-grep.md): the voice, and what Part 4 builds on.
- [WRITING.md](WRITING.md) and [docs/conventions.md](docs/conventions.md).
- [tests/run.sh](tests/run.sh): `check_doc` and `check_transcript`.
- [docs/std/ops.md](docs/std/ops.md), [docs/std/map.md](docs/std/map.md), [docs/std/set.md](docs/std/set.md), [docs/std/ordered.md](docs/std/ordered.md), [docs/std/deque.md](docs/std/deque.md), [docs/std/sort.md](docs/std/sort.md), [docs/spec/3-impl-blocks-and-traits.md](docs/spec/3-impl-blocks-and-traits.md), [docs/spec/5-composition.md](docs/spec/5-composition.md): the facts.

## Non-Goals

- **Processes, time, threads and the network.** Part 5. The log's time stays a text.
- **Making the analyser faster, or measuring it.** Part 6.
- **Traits with type parameters, default type arguments, `ops::Key` and `ops::Float`.** The specification has them.
- **A program for `Heap`, `Pool` or `BitSet`.** Choosing a container names them.
- **Allocators for containers.** The arena chapter links to them.
- **Fixing the awkward spots.** The addendum lists them.

## Addendum: Awkward spots found

Five spots found while writing were fixed before the book, on the user's word: `get_or` and `ops::compare` by `map-get-or-and-compare`, and the messages for a composed part and for a missing `impl` by `beginner-error-notes`, which also lets the errors for a list passed to `sort::sort` show `list[:]`. These are left:

1. **A method of a field's type needs that type's module imported,** as in `report.visitors.len()` without `import std::set;`. The message says so. The programs avoid it.
2. **A generic function that other modules use can't call a `static` one** of its own file. The message says so, and Generic functions has a sentence on it.
3. **`_ = f();` says `'_' is not declared`,** with no hint at `(void)f();`.
4. **`ops::compare("a", "b")` compares addresses,** without a warning. Its doc comment says so, and no program does it.

## Implementation Notes

- **The sample chapter changed in four sentences** after the readings: a result "of another type", `<` and `>` instead of "compare its values", the trait or the type that has to be yours, and `Ticket` as one adult with children.
- **The branch was rebased on `beginner-error-notes`,** and the messages of Composition, Sets and the sample chapter compared with what its compiler prints for each mistake. They match line for line.
- **The exercises of Maps ask for one count each.** As planned, they left the reader with a map to print and no walk to do it with. The page now says that the next chapter shows one.
- **The table of Choosing a container says "the one that comes first in an order" for `Heap`,** not "the smallest", since the clinic of the exercise wants the most urgent. The raffle of the exercise asks for the tickets that have won, as the prizes left could be a list as well.
- **The analyser's exercise sorts both tables by the slowest answer,** as `ranking` has one rule for both, and a rule as a parameter is not shown.
- **Sorting by a rule says why `ranking` returns its list after a failure too,** and that `const` in `const Entry<…> *entry` leaves the pointer free to move. Both readers stopped there.

## Notes

[^room]: Measured on 2026-12-28 with the release build of the plan's program before it used `ops::compare`, on a log of 3,000,000 lines and 97 MB, with 3,000 pages and 50,000 visitors. The program as given took 0.40 to 0.43 s in three runs, and the same with a `Map` in `Groups` 0.20 to 0.23 s, with the same output. Threads and a faster way to split the lines are left as well.
