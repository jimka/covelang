---
depends-on: [cflags-reach-project-link]
---

# The Book of Cove, Part 2: Data and memory — Implementation Plan

## Overview

Part 2 of The Book of Cove follows [docs/book/a-guessing-game.md](docs/book/a-guessing-game.md). It takes a reader who knows Part 1 through structs, methods, pointers, memory, `defer`, `String` and `List`, and ends with a to-do list. This plan holds every program, the hardest chapter complete as the model, and for each other chapter what it explains and in what order. The implementer writes the prose.

It adds eleven pages to `docs/book/` and changes four pages, the index and the navigation. The check that follows each page, `check_transcript` in [tests/run.sh](tests/run.sh), already covers new pages of `docs/book/` and stays as it is.

**Budget.** `src/`, `lib/` and `tests/`: 0 lines. Text: at most 5,950 words over the eleven chapters, counted by `tools/docs/prose_check.py`, which leaves out code blocks. Each chapter has its own cap below. The changed pages together may grow by at most 60 words.

---

## Architecture Decisions

### The pilot's form is kept

The precedent is the pilot, [plans/implemented/book-of-cove-pilot.md](plans/implemented/book-of-cove-pilot.md): one page per chapter, one idea per page, each file shown once and whole, `console` blocks run and compared, `text` blocks not run. Its sections "The shape of a chapter" and "The tone" apply here word for word.

### Memory is taught through what owns it, never through raw allocation

The reader meets the heap as the place where a `String` keeps its bytes. The book does not show `malloc` or `mem::heap`. The rule it teaches is short: whoever owns memory frees it, once, after the last use.[^raw]

### Pointers come before memory

The order is: a struct groups values; a method changes one; a pointer explains how it could; a pointer may be null; variables end with their function, so some data must live elsewhere; `defer` frees it on every way out; `String` and `List` grow, which moves their memory. Each chapter uses only what came before.

### Errors: three patterns, and an honest reason

Part 2 builds on Reading input, where a failure is an ordinary value. It adds only this:

| Pattern | First used in |
| --- | --- |
| Name the `Error`, test `failed()`, print and return 1 | known from Reading input |
| Hand it on: `return e;` from a function that returns an `Error`, or an `Error` as its second result | Memory |
| Test it in the condition, `if (lines.push(kept).failed())`, when the reason is not needed | Freeing it all at once |

The reason is given once, in Text that grows: more memory may not be there. That is rare, but Cove shows it instead of hiding it. The same place says that Part 3 has a whole chapter on errors. No program drops an `Error` with `(void)`.

### A list is read with `list[i]`, and handed on as `list[:]`

`list[i]` reads and changes a value, checked in every build, as on a slice. A function that works on many values takes a slice, so a caller with a list writes `sum(prices[:])`. `at(i)` and `at_mut(i)` say the same as `list[i]` and are not shown.

No function in the book takes a pointer to a `List`. On such a pointer, `p[0]` means the list itself, as in C, and not its first value. Lists warns of it in one sentence and gives the right form, `(*p)[0]`.

### An arena gets one short chapter, and allocator arguments none

Freeing it all at once shows the one case where another place than the heap makes a beginner's program simpler: many texts with one lifetime. It also makes ownership clearer by contrast. That `String` and `List` can take their memory from an arena is one sentence with a link to [std::mem](docs/std/mem.md).[^arena]

### AddressSanitizer is the one tool shown

It is one option, `--cflag -fsanitize=address`, for a single file and a project alike, and names the reader's own lines. [What catches what](#what-catches-what) holds the facts it was tried on. For leaks, the page gives one longer command with `LSAN_OPTIONS=use_stacks=0` in front, as the option alone misses many.[^leaks]

### Code lines are at most 80 characters

That is what the site's code box holds at desktop width.[^width] All programs below fit. A message too long for the box is quoted in the text, in backticks, by its telling part.

---

## The chapters

A cap is a hard maximum by `prose_check.py`. The page order is the order of `Next:` links.

| # | Page `docs/book/…` | Title | The one idea | Program | New in `std` | Cap |
| --- | --- | --- | --- | --- | --- | --- |
| 1 | `structs.md` | Structs | values that belong together get one name | `walk.cove` | – | 400 |
| 2 | `methods.md` | Methods | a type can have functions of its own | `account.cove` | – | 450 |
| 3 | `pointers.md` | Pointers | a pointer says where a variable is | `score.cove` | – | 800 |
| 4 | `null-pointers.md` | Null pointers | a pointer may lead nowhere, so look first | `contacts.cove` | – | 450 |
| 5 | `memory.md` | Memory | a variable ends with its function; a `String` lasts until you free it | `greeting.cove` | `string::String` | 600 |
| 6 | `cleaning-up.md` | Cleaning up with defer | write the cleanup once, beside what needs it | `postcard.cove` | – | 400 |
| 7 | `text-that-grows.md` | Text that grows | growing can fail, and can move the text | `guests.cove` | `String::append` | 500 |
| 8 | `lists.md` | Lists | an array whose length you don't know beforehand | `prices.cove` | `list` | 550 |
| 9 | `freeing-all-at-once.md` | Freeing it all at once | many things with one lifetime need one free | `backwards.cove` | `mem::arena` | 350 |
| 10 | `finding-memory-mistakes.md` | Finding memory mistakes | an option makes hidden mistakes visible | `broken.cove` | – | 450 |
| 11 | `a-to-do-list.md` | A to-do list | putting Part 2 together | project `todo` | all of the above | 1,000 |

### 1. Structs

```cove
// walk.cove
import std::io;

struct Walk {
    double km;
    int minutes;
}

double speed(Walk walk) {
    return walk.km / walk.minutes * 60;
}

Walk with_break(Walk walk, int minutes) {
    walk.minutes += minutes;

    return walk;
}

int main() {
    Walk lake = { .km = 6.0, .minutes = 90 };
    Walk slow = with_break(lake, 30);

    io::printf("%d min: %.1f km/h\n", lake.minutes, speed(lake));
    io::printf("%d min: %.1f km/h\n", slow.minutes, speed(slow));

    return 0;
}
```

```console
$ cove run walk.cove
90 min: 4.0 km/h
120 min: 3.0 km/h
```

New, in this order:

- `struct Walk { … }` makes a type. Each part is a **field**, with a type and a name, and ends with a semicolon.
- `{ .km = 6.0, .minutes = 90 }` fills the fields by name. A field left out becomes zero, or `false`. `{}` leaves out all of them.
- `.` reaches a field, to read it or to change it.
- A struct is a value like any other: a parameter, a result, or copied by `=`. `with_break` changes its own copy, so `lake` keeps its 90 minutes. Point back to Functions. Show why returning the changed copy is useful.
- `walk.km / walk.minutes` keeps its fraction as `km` is a `double`.
- A misspelt field is an error, with a suggestion: `'struct Walk' has no member named 'minute'`, and `did you mean 'minutes'?`.
- `==` does not compare two structs. It is an error; compare the fields. Cove can be taught to, which Part 4 shows.

Underneath: the fields lie side by side in memory, so a copy of a struct copies every field.

Exercises: add a `climb` in metres and print it; write `longer`, which takes two walks and returns the one with more kilometres.

Rules link: [Supported C](docs/spec/7-1-supported-c.md).

### 2. Methods

```cove
// account.cove
import std::io;

struct Account {
    int balance;
    int payments;
}

impl Account {
    static Account open(int balance) {
        return (Account){ .balance = balance };
    }

    bool can_pay(int amount) const {
        return amount <= self.balance;
    }

    bool pay(int amount) {
        if (!self.can_pay(amount)) {
            return false;
        }

        self.balance -= amount;
        self.payments++;

        return true;
    }
}

int main() {
    Account account = Account::open(500);

    if (account.pay(200)) {
        io::printf("Paid 200, %d left\n", account.balance);
    }

    if (!account.pay(400)) {
        io::write_line("Not enough for 400");
    }

    io::printf("Payments: %d\n", account.payments);

    return 0;
}
```

```console
$ cove run account.cove
Paid 200, 300 left
Not enough for 400
Payments: 1
```

New:

- `impl Account { … }` holds the functions that belong to the type. Such a function is a method. The reader has called methods since Text; now they write one.
- `self` is the value before the `.`. It is that value and not a copy, so `self.balance -= amount` changes `account`. Say that the next chapter explains how this works when other parameters are copies.
- `const` after the parentheses: the method only reads `self`. Cove checks it. `can_pay` has it, `pay` cannot.
- `static` before a function in an `impl`: it has no `self`, and is called on the type, `Account::open(500)`. The reader has seen `random::Rng::from_entropy()`.
- `(Account){ .balance = balance }` is a struct value written in place, here to return it. The type stands in parentheses in front.
- `if (!account.pay(400))`: the `bool` result says whether it went well. Ignoring it gives the warning known from Functions.

Say plainly: Cove doesn't stop other code from writing `account.balance = 1000000;`. The methods are the agreed way to change an account, and keeping to them is up to you.

No "underneath" section. Exercises: `deposit`, which refuses an amount of zero or less; `is_empty`, which only reads, with `const`.

Rules link: [Impl blocks and traits](docs/spec/3-impl-blocks-and-traits.md).

### 3. Pointers

[The sample chapter](#sample-chapter-docsbookpointersmd) is complete.

### 4. Null pointers

```cove
// contacts.cove
import std::io;
import std::slice { Slice };
import std::string { Str };
import std::types { size_t };

struct Contact {
    Str name;
    int phone;
}

const Contact *find(Slice<const Contact> contacts, Str name) {
    for (size_t i = 0; i < contacts.len; i++) {
        if (contacts[i].name == name) {
            return &contacts[i];
        }
    }

    return nullptr;
}

int main() {
    Contact contacts[] = {
        { .name = "Ada", .phone = 5512 },
        { .name = "Grace", .phone = 5540 },
    };

    const Contact *grace = find(contacts, "Grace");

    if (grace != nullptr) {
        io::printf("Grace: %d\n", grace.phone);
    }

    int phone = find(contacts, "Linus")?.phone ?? 0;
    io::printf("Linus: %d\n", phone);

    return 0;
}
```

```console
$ cove run contacts.cove
Grace: 5540
Linus: 0
```

New:

- An array of structs: braces inside braces, and `contacts[i].name`.
- `find` returns a pointer to the contact in the caller's array, not a copy. The array belongs to `main`, so it outlives the call. This answers the question that Pointers told the reader to ask.
- `nullptr` is a pointer that leads nowhere. It is the usual way to say "not found".
- `if (grace != nullptr)` before the first use.
- What happens without the test, in a `text` block:

    ```text
    Segmentation fault
    ```

    The system stops the program as it reads where nothing is. Cove doesn't warn, and the message names no line. [Finding memory mistakes](docs/book/finding-memory-mistakes.md) shows how to get the line. The implementer checks this by asking for `Linus` without the test; the shell adds text around these words, which the page leaves out, saying so.
- `?.` is `.` with a test: `find(…)?.phone` looks at `phone` only when there is a contact. `??` gives the value to use otherwise. A number needs the `??`: without it there would be no number to give, so Cove reports an error.
- When to use which: `if` when the two cases do different things, `?.` with `??` when a stand-in value will do.

Underneath: a null pointer holds the address 0, where no variable ever is.

Exercises: print "Linus is not in the list" instead of 0; write `find_by_phone`.

Rules link: [Null-safe access](docs/spec/4-member-access-and-auto-deref.md#44-null-safe-access).

### 5. Memory

```cove
// greeting.cove
import std::error { Error };
import std::io;
import std::string { Str, String };
import std::text::ascii;

(String, Error) ask(Str question) {
    char buffer[200];

    io::write_line(question);
    Str line, Error e = stdin.read_line(buffer, sizeof buffer);

    if (e.failed()) {
        return (String){}, e;
    }

    return String::from(ascii::trim(line));
}

int main() {
    String name, Error e = ask("What is your name?");

    if (e.failed()) {
        stderr.printf("No name: %s\n", error::message(e));

        return 1;
    }

    io::printf("Hello, %s!\n", name.data());
    name.free();

    return 0;
}
```

```console
$ echo Ada | cove run greeting.cove
What is your name?
Hello, Ada!
```

New:

- The problem first. `line` is a view of `buffer`, and `buffer` is a variable of `ask`. When `ask` ends, `buffer` is gone. A returned `line` would be a view of memory that is used for something else. Cove does not warn about a returned `Str`; say so.
- The **stack**: where functions keep their variables. A call puts its variables on top, and its end takes them off. Fast, and nothing to clean up, but nothing there outlives the call.
- The **heap**: memory that a program asks for and keeps until it gives it back.
- `String` is a text that **owns** its bytes. `String::from(…)` copies a `Str` into memory of its own.
- This diagram, once `ask` has returned, with a long name typed in. The page says that the name is long, for the reason under "Underneath":

    ```text
    stack                              heap
    main
      name   address, length   --->    "Augusta Ada King, Countess of Lovelace"
    ask      (gone, with its buffer)
    ```

- `(String, Error)`: a function can have two results. The types stand in parentheses, and `return (String){}, e;` gives both. `return String::from(…);` hands on both results of that call, the error too.
- `name.data()` is for `%s`: a `String` keeps a zero byte at its end. `name.as_str()` gives a `Str` of it.
- `name.free();` gives the memory back. **Whoever owns the memory frees it, once, after the last use.** Returning the `String` made `main` the owner.
- The three ways to break the rule, one sentence each: never freeing is a **leak**, and the program uses more and more; using it after freeing reads memory that may hold something else; freeing twice stops the program or damages its memory. Cove catches none of them when it builds.
- `String other = name;` copies the address, not the text. Then two variables lead to one text, and only one of them may free it. For a second text, use `String::from(name)`.

Underneath: a text of up to 22 bytes lies inside the `String` itself, with no heap at all, which is faster. "Ada" does. Free it all the same: you rarely know how long a text will be.

Exercises: call `ask` for a second question and free both texts; make `ask` treat an empty answer as "stranger".

Links: [std::string](docs/std/string.md), [Return values](docs/spec/6-return-values.md).

### 6. Cleaning up with defer

```cove
// postcard.cove
import std::error { Error };
import std::io;
import std::string { Str, String };
import std::text::ascii;

(String, Error) ask(Str question) {
    char buffer[200];

    io::write_line(question);
    Str line, Error e = stdin.read_line(buffer, sizeof buffer);

    if (e.failed()) {
        return (String){}, e;
    }

    return String::from(ascii::trim(line));
}

int main() {
    String name, Error name_error = ask("Who is it for?");
    defer name.free();

    if (name_error.failed() || name.len() == 0) {
        io::write_line("No name, no postcard.");

        return 1;
    }

    String place, Error place_error = ask("Where are you?");
    defer place.free();

    if (place_error.failed() || place.len() == 0) {
        io::write_line("No place, no postcard.");

        return 1;
    }

    io::printf("Dear %s, greetings from %s!\n", name.data(), place.data());

    return 0;
}
```

```console
$ printf 'Grace\nParis\n' | cove run postcard.cove
Who is it for?
Where are you?
Dear Grace, greetings from Paris!
$ echo Grace | cove run postcard.cove
Who is it for?
Where are you?
No place, no postcard.
```

New:

- The problem first. `main` has three ways out. Without `defer`, each would need the right calls of `free()`, and the one that is forgotten leaks.
- `defer name.free();` puts the statement off until the program leaves the braces it stands in, whichever way it leaves: `return`, `break`, `continue` or the closing brace.
- Several run in the opposite order, the last first. What is made last may use what was made before it.
- In a loop body it runs at the end of each round.
- Where to write it: directly after the line that got the memory, before the test of the error. If `ask` failed, `name` is empty, and freeing an empty `String` does nothing.
- Don't free by hand as well, and don't `defer` a free for something that you return: the caller owns it then. `ask` has no `defer` for this reason.

No "underneath" section. Exercises: add a third question; put `defer io::write_line("Goodbye.");` first in `main`, and predict where the line comes for each way out.

Rules link: [Deferred statements](docs/spec/7-12-deferred-statements.md).

### 7. Text that grows

```cove
// guests.cove
import std::error { Error };
import std::io;
import std::string { Str, String };
import std::types { size_t };

Error add_name(String *line, Str name) {
    if (line.len() > 0) {
        Error e = line.append(", ");

        if (e.failed()) {
            return e;
        }
    }

    return line.append(name);
}

int main() {
    Str names[] = { "Ada", "Grace", "Katherine" };
    String line = {};
    defer line.free();

    for (size_t i = 0; i < 3; i++) {
        Error e = add_name(&line, names[i]);

        if (e.failed()) {
            stderr.printf("Cannot add: %s\n", error::message(e));

            return 1;
        }
    }

    io::printf("Guests: %s\n", line.data());

    return 0;
}
```

```console
$ cove run guests.cove
Guests: Ada, Grace, Katherine
```

New:

- `String line = {};` is an empty text that owns nothing yet.
- `line.append(name)` adds at the end, and takes more memory when it needs it.
- `append` returns an `Error`, as more memory may not be there. That is rare, but Cove shows it. The error must be used, like any result.
- `add_name` can't know what to do about a failure, so it hands the error on with `return e;`. `return line.append(name);` hands on whichever it was. `main` decides. An `Error` that didn't fail is returned the same way.
- `String *line`: the function changes the caller's text, so it needs its address. `line.append` works on the pointer with a `.`, as in Pointers.
- `i < 3`: an array has no `.len`; point back to Arrays and slices.
- `line == "Ada"` compares; `line.clear()` empties it and keeps the memory for reuse. A `String` has no square brackets: write `line.as_str()[0]`.
- **Growing can move the text.** With this diagram:

    ```text
    before    view  --->  Ada, Grace                  (at 5000)

    after     view  --->  (freed)                     (at 5000)
              line  --->  Ada, Grace, Katherine       (at 9000)
    ```

    When there is no room behind the text, `append` copies it to a larger place and frees the old one. A `Str` taken before still leads to the old place. So take the view again after each change. Cove doesn't warn.

Underneath: `append` takes about twice the room it needs, so that most calls find room and copy nothing.

Exercises: write "and" before the last name; build a text of 40 dashes in a loop.

Links: [std::string](docs/std/string.md), and its [`Builder`](docs/std/string.md#builder), which remembers the first failure so that you test once at the end.

### 8. Lists

```cove
// prices.cove
import std::error { Error };
import std::fmt;
import std::io;
import std::list { List };
import std::slice { Slice };
import std::string { Str };
import std::text::ascii;
import std::types { int64_t, size_t };

int64_t sum(Slice<const int64_t> values) {
    int64_t total = 0;

    for (size_t i = 0; i < values.len; i++) {
        total += values[i];
    }

    return total;
}

int main() {
    List<int64_t> prices = {};
    defer prices.free();
    char buffer[64];

    while (true) {
        Str line, Error read_error = stdin.read_line(buffer, sizeof buffer);

        if (read_error.failed() || line.len == 0) {
            break;
        }

        int64_t price, Error price_error = fmt::parse_int(ascii::trim(line));

        if (price_error.failed()) {
            io::write_line("Not a whole number, left out.");
            continue;
        }

        Error push_error = prices.push(price);

        if (push_error.failed()) {
            stderr.printf("Cannot add: %s\n", error::message(push_error));

            return 1;
        }
    }

    int64_t total = sum(prices[:]);
    io::printf("%zu prices, %lld in all\n", prices.len(), (long long)total);

    return 0;
}
```

```console
$ printf '120\n45\ncheap\n80\n' | cove run prices.cove
Not a whole number, left out.
3 prices, 245 in all
```

New:

- `List<int64_t>` is a list of `int64_t`: the type goes between `<` and `>`, as for a slice. An array has a fixed length; a list grows.
- `prices.push(price)` adds at the end. It returns an `Error` for the reason that `append` does.
- `break` leaves the loop, and the `defer` waits, since it stands outside the loop's braces.
- `prices[:]` is a slice of the whole list. `sum` takes a slice, so it works for a list and an array alike. An array becomes a slice by itself, and a list needs the `[:]`. `prices[1:3]` is a part, as on an array.
- This table:

    | Write | What it does |
    | --- | --- |
    | `list.len()` | the number of values, a `size_t` |
    | `list[i]` | the value at `i`, to read |
    | `list[i] = 5` | changes it |
    | `list.remove(i)` | takes the value at `i` out and moves the later ones down |
    | `int64_t last, bool found = list.pop();` | takes the last value out; `found` is false when the list was empty |
    | `list.clear()` | takes out all values |

- A list checks each position, in the release build too. With `int64_t total = prices[3];` in place of the sum, after three prices, in a `text` block:

    ```text
    prices.cove:49: index 3 is past the end of a List of length 3
    ```

- One sentence of warning: if a function gets a pointer `p` to a list, write `(*p)[i]`, as `p[i]` means something else. Say that a slice is the better parameter unless the function has to `push`.
- Growing moves a list's values too, like a `String`'s. Take a slice again after a `push`, and don't keep a pointer to a value in the list. Cove doesn't warn.
- **A list frees only its own memory.** If the values are `String`s, free each of them first, then the list. The to-do list does this.

Underneath: `remove` moves every later value one step, so it takes longer the more there are. `push` and `pop` work at the end and are quick.

Exercises: print the highest price; print the prices in reverse.

Links: [std::list](docs/std/list.md).

### 9. Freeing it all at once

```cove
// backwards.cove
import std::error { Error };
import std::io;
import std::list { List };
import std::mem::arena { Arena };
import std::string { Str };
import std::types { size_t };

constexpr size_t ROOM = 1024 * 1024;

int main() {
    Arena arena, Error arena_error = Arena::reserve(ROOM);
    defer arena.release();

    if (arena_error.failed()) {
        stderr.printf("No memory: %s\n", error::message(arena_error));

        return 1;
    }

    List<Str> lines = {};
    defer lines.free();
    char buffer[200];

    while (true) {
        Str line, Error e = stdin.read_line(buffer, sizeof buffer);

        if (e.failed() || line.len == 0) {
            break;
        }

        Str kept = arena.copy_str(line);

        if (lines.push(kept).failed()) {
            stderr.write_line("Cannot add a line.");

            return 1;
        }
    }

    for (size_t i = lines.len(); i > 0; i--) {
        io::write(lines[i - 1]);
    }

    return 0;
}
```

```console
$ printf 'one\ntwo\nthree\n' | cove run backwards.cove
three
two
one
```

New:

- The problem first. The lines must outlive `buffer`, so each needs memory of its own. As a `List<String>`, that is one `free()` per line. Yet they are all needed for the same time.
- An **arena** is one large piece of memory that hands out small pieces. `arena.release()` frees everything at once.
- `Arena::reserve(ROOM)` sets how much there is, here a megabyte. `ROOM` is a limit: when the arena is full, the program stops with a message. Choose it generously, as memory that isn't touched costs nothing.
- `arena.copy_str(line)` copies the text into the arena and gives a `Str`. The arena owns the bytes, and the list holds only views.
- `if (lines.push(kept).failed())` tests an error without giving it a name.
- The two `defer`s run last first: the list goes, then the arena.
- `i` counts down from the length, and the position is `i - 1`. A `size_t` can't go below 0, so `i >= 0` would always be true.
- `io::write` prints without ending the line, as each line still has its newline.

When to choose which: an arena when all of it can go together; `String`s when they come and go on their own, as in the to-do list.

No "underneath" section. Exercise: skip empty lines and number the others.

Links: [std::mem](docs/std/mem.md), which also shows how a `String` or a `List` takes its memory from an arena.

### 10. Finding memory mistakes

```cove
// broken.cove
import std::error { Error };
import std::io;
import std::string { Str, String };

int main() {
    String text, Error e = String::from("Remember to water the plants.");

    if (e.failed()) {
        return 1;
    }

    Str view = text.as_str();
    text.free();
    io::write_line(view);

    return 0;
}
```

This program is wrong: it prints `view` after freeing the text. It has no `console` block, as its output is different each time. Say in words what a normal run does: it builds without a warning, and prints a line that begins with nonsense, or that may even look right.

Then the option, before the file's name, and the lines of the report that matter, in a `text` block:

```text
$ cove run --cflag -fsanitize=address broken.cove
ERROR: AddressSanitizer: heap-use-after-free on address 0x742e567e0040 …
READ of size 29 …
    #3 … in main broken.cove:15
freed by thread T0 here:
    #4 … in main broken.cove:14
previously allocated by thread T0 here:
    #6 … in main broken.cove:7
```

New:

- The report is long, and most lines are about `std`. Read the first line, which names the mistake, and then look for the name of your own file. Here: used on line 15, freed on line 14, made on line 7. "Heap use after free" says it in English. The page says that it leaves out parts and shortens the paths.
- The remedy for this program: `defer text.free();`.
- The table from [What catches what](#what-catches-what), in the reader's words.
- What it can't do: it sees only what the program does in that run, so try the odd cases too; it misses a mistake with a text short enough to lie inside its `String`; no report is not a promise. The program is slower with it, so leave it out of the release build.
- Forgotten `free()`s are listed when the program ends, but the option alone misses many of them. This command finds more, and the page gives it as the one to use for leaks:

    ```text
    LSAN_OPTIONS=use_stacks=0 cove run --cflag -fsanitize=address greeting.cove
    ```

    The report begins with `ERROR: LeakSanitizer: detected memory leaks`, and names the line that got the memory, not the one that should have freed it. To try it, the reader takes `name.free();` out of `greeting.cove` and types a name of more than 22 letters. What the setting in front means is one link: [Optimized code, debug builds and sanitizers](docs/profiling.md#optimized-code-debug-builds-and-sanitizers).
- In a project it is the same command without a file name.
- If the build says that it cannot find `libclang_rt.asan`: `sudo apt install libclang-rt-20-dev`.

Exercises: repair `broken.cove` and run it with the option again; take a null pointer's `if` out of `contacts.cove`, ask for someone who isn't there, and find the line in the report.

Links: [Testing](docs/build/testing.md) for sanitizers in tests.

### 11. A to-do list

```console
$ cove init todo
created project 'todo'
$ cd todo
```

```cove
// main.cove
import std::error { Error };
import std::fmt;
import std::io;
import std::list { List };
import std::string { Str, String };
import std::text::ascii;
import std::types { int64_t, size_t };

// One thing to do. It owns its text.
struct Task {
    String text;
    bool done;
}

// Every task, in the order they were added. It owns them all.
struct TodoList {
    List<Task> tasks;
}

impl TodoList {
    // Adds a task with its own copy of the text.
    Error add(Str text) {
        String copy, Error e = String::from(text);

        if (e.failed()) {
            return e;
        }

        e = self.tasks.push((Task){ .text = copy });

        if (e.failed()) {
            copy.free();
        }

        return e;
    }

    // Finds a task by its number, from 1. Returns null when there is none.
    Task *find(int64_t number) {
        if (number < 1 || number > (int64_t)self.tasks.len()) {
            return nullptr;
        }

        return &self.tasks[number - 1];
    }

    // Removes the tasks that are done, and frees their texts.
    void remove_done() {
        size_t i = 0;

        while (i < self.tasks.len()) {
            if (self.tasks[i].done) {
                Task removed = self.tasks.remove(i);
                removed.text.free();
            } else {
                i++;
            }
        }
    }

    void print() const {
        for (size_t i = 0; i < self.tasks.len(); i++) {
            char mark = self.tasks[i].done ? 'x' : ' ';
            io::printf("%zu [%c] %s\n", i + 1, mark, self.tasks[i].text.data());
        }
    }

    // Frees the text of every task, and then the list.
    void free() {
        for (size_t i = 0; i < self.tasks.len(); i++) {
            self.tasks[i].text.free();
        }

        self.tasks.free();
    }
}

// Marks the task whose number the user typed.
void mark_done(TodoList *todo, Str typed) {
    int64_t number, Error e = fmt::parse_int(typed);
    Task *task = e.failed() ? nullptr : todo.find(number);

    if (task == nullptr) {
        io::write_line("There is no such task.");

        return;
    }

    task.done = true;
}

int main() {
    TodoList todo = {};
    defer todo.free();
    char buffer[200];

    while (true) {
        Str line, Error read_error = stdin.read_line(buffer, sizeof buffer);

        if (read_error.failed() || line.len == 0) {
            return 0;
        }

        Str command, Str rest, _ = ascii::trim(line).cut(" ");

        if (command == "add" && rest.len > 0) {
            Error e = todo.add(rest);

            if (e.failed()) {
                stderr.printf("Cannot add: %s\n", error::message(e));

                return 1;
            }
        } else if (command == "done") {
            mark_done(&todo, rest);
        } else if (command == "clean") {
            todo.remove_done();
        } else if (command == "list") {
            todo.print();
        } else if (command == "quit") {
            return 0;
        } else {
            io::write_line("Use: add <text>, done <number>, clean, list, quit");
        }
    }
}
```

```console
$ printf 'add Buy milk\nadd Call Ada\ndone 1\nlist\n' | cove run
1 [x] Buy milk
2 [ ] Call Ada
$ printf 'add Buy milk\nadd Call Ada\ndone 1\nclean\nlist\n' | cove run
1 [ ] Call Ada
$ printf 'done 7\nadd\n' | cove run
There is no such task.
Use: add <text>, done <number>, clean, list, quit
```

The page opens with a played session in a `text` block, commands and answers alternating. The text goes in this order:

- **Who owns what.** `TodoList` owns the list, the list owns the tasks, and each `Task` owns its text. A small diagram:

    ```text
    todo  --->  tasks:  [ text, done ]  [ text, done ]
                           |               |
                           v               v
                        "Buy milk"      "Call Ada"
    ```

- **Adding.** `rest` is a view of `buffer`, which the next line overwrites, so `add` makes a copy. `push` copies the `Task` into the list, and with it the ownership of the text. So `add` must not free `copy` after a successful `push`, and must free it after a failed one. This is why `add` has no `defer`.
- **Choosing a value.** `a ? b : c` is `b` when `a` is true, else `c`. `mark_done` uses it to get null for a text that is no number, and `print` to choose the mark.
- **Finding.** People count from 1, the list from 0. `find` returns null for a number that doesn't exist, and otherwise the address of the task in the list, so that `mark_done` changes the task itself. The pointer is used at once, before the list can change. `&self.tasks[number - 1]` is the address of that value.
- **Removing.** `remove(i)` moves the next task to `i`, so `i` goes up only when nothing was removed. The removed task comes back as a value, and its text must still be freed.
- **Printing.** `%c` prints one `char`.
- **Freeing.** Texts first, then the list, as Lists said. `free` is an ordinary method that this program writes; `defer todo.free();` calls it on every way out.
- **Reading a command.** `cut(" ")` splits at the first space, and gives the part before, the part after, and whether there was a space. `_` drops the third. For `list`, `rest` is empty.

Underneath: the tasks are gone when the program ends. Part 3 will show how to save them to a file. A line longer than the buffer arrives in pieces, and the second piece is taken for a command; say so in one sentence.

Exercises: `undo <number>`; show how many tasks are left after `list`; leave out one of the calls of `free()` and find it with the command from Finding memory mistakes.

Links: [std::list](docs/std/list.md), [std::string](docs/std/string.md). The page ends like the guessing game does now: *Part 3 is not finished yet. The next chapter that is ready is its program, and it explains what it needs on the way.* Then `Next: [A small grep](a-small-grep.md)`.

---

## What catches what

Tried on 2026-12-27 with the release `cove` of `feature/cflags-reach-project-link`, clang 20, on x86-64 Linux. The chapters may claim no more than this.

| Mistake | Building | A normal run, debug build | With `-fsanitize=address` |
| --- | --- | --- | --- |
| Reading a text after freeing it | no warning | nonsense, or looks right | stops; names the use, the free and the allocation |
| The same with a text of up to 22 bytes | no warning | blanks or nonsense | not found |
| Freeing one text through two copies | no warning | stops: `free(): double free detected in tcache 2` | stops; names both frees |
| Calling `free()` twice on the same `String` | – | harmless | harmless |
| A pointer to a value in a list that has grown since | no warning | often looks right | stops; names the line |
| Returning `&local` | warning | may look right | stops: `stack-use-after-return`; names the line |
| Returning a `Str` of a local buffer | no warning | nonsense | stops: `stack-use-after-return` |
| Using a null pointer | no warning | `Segmentation fault`, no line | stops; names the line |
| Forgetting `free()` | no warning | nothing | often missed; found in every trial with `LSAN_OPTIONS=use_stacks=0` in front |
| A position past the end of a slice, a `Str` or a `List` | – | stops; names the line, in the release build too | the same |

---

## Sample chapter: `docs/book/pointers.md`

Copy this text as it is. It passed `check_transcript` and has 763 words. Its links need the other pages to exist.

````markdown
# Pointers

A variable lives somewhere in the computer's memory. A **pointer** is a value that says where. With it, a function can change a variable that belongs to someone else:

```cove
// score.cove
import std::io;

struct Player {
    int score;
    int lives;
}

void add_to_copy(int score) {
    score = score + 5;
}

void add_five(int *score) {
    *score = *score + 5;
}

void lose_life(Player *player) {
    player.lives--;
}

int main() {
    int score = 10;

    add_to_copy(score);
    io::printf("After add_to_copy: %d\n", score);

    add_five(&score);
    io::printf("After add_five: %d\n", score);

    Player ada = { .score = 20, .lives = 3 };

    lose_life(&ada);
    add_five(&ada.score);
    io::printf("Ada: %d points, %d lives\n", ada.score, ada.lives);

    return 0;
}
```

```console
$ cove run score.cove
After add_to_copy: 10
After add_five: 15
Ada: 25 points, 2 lives
```

`add_to_copy` changed nothing in `main`, and `add_five` did. The rest of this chapter is about that difference.

## Why the copy didn't help

A function gets its own copies of the values it is given. During the call `add_to_copy(score)`, there are two variables called `score`:

```text
main           score   10
add_to_copy    score   10  →  15
```

The function adds 5 to its own `score`. Then it ends, and its `score` is gone. The one in `main` was never touched.

To change the variable in `main`, a function has to know where that variable is.

## An address

Memory is one long row of bytes, and each byte has a number, its **address**. Think of the numbers on the houses of a street. The address of a variable is the address of its first byte.

`&score` is the address of `score`. Read the `&` as "the address of". A pointer is a variable or a parameter that holds such an address:

```text
             address   value
main  score  5000      10     <--+
                                 |
add_five  score        5000   ---+
```

The 5000 is made up. Real addresses are much larger, and differ from run to run. You never need to know the number, only what it leads to.

## Following a pointer

`int *score` in `add_five` says that `score` is a pointer to an `int`. The `*` belongs to the type here: `int` is a number, and `int *` is the address of one.

In front of a pointer that you already have, `*` means "the variable it points to". So this line reads the number in `main`, adds 5 and puts the result back in `main`:

```cove
*score = *score + 5;
```

Three forms are all you need to begin with:

| Write | Meaning |
| --- | --- |
| `int *p` | `p` is a pointer to an `int` |
| `&x` | the address of `x` |
| `*p` | the variable that `p` points to |

The two signs undo each other: after `int *p = &x;`, `*p` is `x`.

Without the `*`, `score = score + 5` moves the pointer to some other place in memory, and the number stays as it was. Cove doesn't warn about that, so look for a missing `*` when a change doesn't arrive.

## Pointers to structs

`lose_life` takes a `Player *`, a pointer to a struct. You reach the fields with a `.`, as you would without a pointer. `player.lives--` takes one from the `lives` of `ada` in `main`.

`&ada.score` is the address of one field. `add_five` doesn't know that its number is part of a player, and doesn't need to.

You have used a pointer already. In a method, `self` is a pointer to the value before the `.`, and Cove passes it for you. That is how `account.pay(200)` could change `account`.

## Only looking

A pointer also saves work. Passing a large struct copies all of it, and passing its address copies only one number.

If a function gets a pointer but only reads, say so with `const`. With `const Player *player`, the function can read `player.lives`, but `player.lives--` is an error. It is a promise to the caller, like the one in `Slice<const int>`.

## A pointer that outlives its variable

A function's variables are gone when it ends, and their memory is used again for something else. An address of one of them is then of no use:

```cove
int *best_score() {
    int best = 90;

    return &best;    // wrong: best is gone after this line
}
```

Cove warns about this one: `address of stack memory associated with local variable 'best' returned`. The **stack** is the memory where functions keep their variables, and [the chapter on memory](memory.md) says more about it.

The program still runs, and may even print 90, because nothing has used the memory again yet. Tomorrow it may print something else. Cove sees only simple cases like this, so ask yourself each time: does the variable live at least as long as the pointer?

Passing `&score` to a function is safe in this way. `score` belongs to `main`, and `main` is still waiting while the function runs.

## What happens underneath

A pointer is a whole number of 64 bits, the same size for a small variable as for a large one. A slice is a pointer to the first value and a length. A `Str` is the same for bytes, and its `data` is the pointer.

A slice checks each position against its length. A pointer has no length and checks nothing: following a wrong one reads or changes whatever is there. So use a slice for many values, and a pointer for one.

## Exercises

1. Write `swap`, which takes two `int *` and makes the two variables trade values. You need a third variable to hold one of them for a moment.
2. Print an address with `io::printf("%p\n", (void *)&score);`. `%p` is for a pointer, and `void *` is the type of a pointer to anything. Run the program a few times. Is the address the same?

[Member access](../spec/4-member-access-and-auto-deref.md) has the exact rules for `.` on a pointer.

Next: [Null pointers](null-pointers.md)
````

---

## Changes to existing pages

| File | Now | Becomes |
| --- | --- | --- |
| `docs/book/a-guessing-game.md` | "Parts 2 and 3 are not finished yet. The next chapter that is ready builds a larger program, and explains what it needs on the way." and `Next: [A small grep](a-small-grep.md)` | "That is the end of Part 1. Part 2 is about data that belongs together, and data that grows." and `Next: [Structs](structs.md)` |
| `docs/book/text.md:71` | "`+` doesn't join two texts; Part 2 will show how to build longer ones." | "`+` doesn't join two texts; [Text that grows](text-that-grows.md) shows how to build longer ones." |
| `docs/book/a-small-grep.md:5` | "The program uses ideas that Parts 2 and 3 will explain in full. You get the short version of each here, enough to follow the code." | "The program uses ideas that Part 3 will explain in full: modules, files and tests. You get the short version of each here, enough to follow the code." |
| `docs/book/a-small-grep.md`, "Structs and methods" and "Pointers" | explain structs, `self` and pointers from nothing | one section, "The search as a struct", at most 80 words: `Search` remembers where the search has come to, so each call of `next` goes on from there; `next` writes the match through the pointer it is given and returns whether there was one; links to Methods and Pointers |
| `docs/book/a-small-grep.md`, "Reading a file" | explains `String`, freeing and `defer` | keep what is about `fs::read_file` and `return count, (Error){}`; the rest becomes one sentence with a link to Cleaning up with defer |
| `docs/book/a-small-grep.md`, "Testing it" | explains `{ .rest = … }` and `{}` | remove the paragraph; Structs explains it |
| `docs/book.md`, Part 2 | "(not written yet)" and a paragraph | the heading `### Part 2: Data and memory` and a numbered list of the eleven chapters, from 1, as the site numbers every list from 1 |

`mkdocs.yml` gets a group `Data and memory:` with the eleven pages in order, between `First steps:` and `Larger programs:`.

The programs and `console` blocks of the existing pages stay as they are.

---

## Ordered Implementation Steps

1. **`docs/book/pointers.md`:** the sample text. Check: `make test ONLY='docs/book/pointers.md*'` passes both checks, the build and the `:console` one.
2. **Chapters 1, 2 and 4 to 6,** in order, each by its notes, with programs and `console` blocks as given. Check each page: `python3 tools/docs/prose_check.py docs/book/<page>.md` shows at most its cap, no paragraph over 150 words and no sentence over 40; `make test ONLY='docs/book/<page>.md*'` passes.
3. **Chapters 7 to 10,** in the same way. For each `text` block and each claim about a mistake, make the change by hand and see it happen.
4. **`docs/book/a-to-do-list.md`,** in the same way.
5. **The existing pages, the index and `mkdocs.yml`,** as the section above lists them. Check: `grep -rn 'Parts 2 and 3\|Part 2 will' docs/book` prints nothing, and `make docs` succeeds. It fails before this step, as pages link to pages not written yet.
6. **First reading.** A fresh agent plays a reader who knows only Python. It gets the pages of Part 1 and Part 2 and nothing else: no repository, no other documents. It reads in order and lists every term used before it is explained, every step it could not follow, every place that is too short to understand, and every claim it would misread. It also writes down, after chapters 3, 5 and 7, in its own words, what an address is, who frees a text, and why a view goes bad. A wrong answer is a finding about the page.
7. **Fix what it found,** within the caps. Where a cap stands in the way, cut something less useful.
8. **Second reading,** by a new agent with the same brief that is not told of the first. Fix again.
9. **The notes,** as [Documentation Impact](#documentation-impact) lists them, and the final checks.

Commits: pointers with chapters 1 and 2; null pointers to defer; growing text to finding mistakes; the to-do list; the existing pages with the index and the navigation; the notes. Fixes from the readings fold into the commit of their page.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Create | `docs/book/structs.md`, `methods.md`, `pointers.md`, `null-pointers.md`, `memory.md`, `cleaning-up.md`, `text-that-grows.md`, `lists.md`, `freeing-all-at-once.md`, `finding-memory-mistakes.md`, `a-to-do-list.md` |
| Modify | `docs/book/a-guessing-game.md`, `docs/book/text.md`, `docs/book/a-small-grep.md` |
| Modify | `docs/book.md` |
| Modify | `mkdocs.yml` |
| Modify | `.agents/ssot/docs-writing.md`, `.agents/ssot/README.md` |

---

## Verification

- `make test ONLY='docs/book* site'` passes: each program builds with `-Werror -Wall -Wextra`, and each `console` block prints what the page shows.
- `python3 tools/docs/prose_check.py docs/book/<the eleven pages>` adds up to at most 5,950 words, and each page is within its cap.
- This prints nothing for the new pages, so no code line is wider than the box:

    ```sh
    awk '/^ *```/{c=!c;next} c&&length>80{print FILENAME": "FNR}' docs/book/*.md
    ```

    Nine lines of the existing pages remain, as the pilot left them.
- `git diff --stat <base> -- src lib tests` prints nothing.
- By eye, with `make docs-serve`: the index, Pointers, Memory and the to-do list. The diagrams must line up.

---

## Documentation Impact

- **`.agents/ssot/docs-writing.md`:** under Plan choices, those of this plan: the eleven chapters and their caps, memory taught through its owner, a list handed on as `list[:]`, the arena as one short chapter, AddressSanitizer as the one tool, 80 characters as the widest code line. The awkward spots below go nowhere until the user has judged them.
- **`.agents/ssot/README.md`:** the file's line says that Part 2 is written.
- `README.md`, `CLAUDE.md`, `WRITING.md` and `tests/CLAUDE.md` name the book as a whole and stay as they are.

---

## Potential Challenges

- **A term used too early.** "Stack" appears in Pointers, in Cove's warning, with one sentence and a link. "Heap" first appears in Memory. The two readings look for others.
- **A short text in an example of the heap.** Texts of up to 22 bytes never reach it. Every example that shows a use after free or a diagram of the heap needs a longer one.
- **`console` blocks run with an empty input.** Feed a program with `echo … |` or `printf '…' |`.
- **AddressSanitizer's output.** Addresses change, so it is always a `text` block.

## Critical Files

- [plans/implemented/book-of-cove-pilot.md](plans/implemented/book-of-cove-pilot.md): the shape of a chapter and the tone.
- [docs/book/arrays-and-slices.md](docs/book/arrays-and-slices.md) and [docs/book/reading-input.md](docs/book/reading-input.md): the voice, and what Part 2 builds on.
- [WRITING.md](WRITING.md) and [docs/conventions.md](docs/conventions.md).
- [tests/run.sh](tests/run.sh): `check_doc` and `check_transcript`.
- [docs/std/string.md](docs/std/string.md), [docs/std/list.md](docs/std/list.md), [docs/std/mem.md](docs/std/mem.md): the facts.

## Non-Goals

- **Saving the to-do list to a file.** It belongs to Part 3, with files and errors.
- **Raw allocation, pointer arithmetic, `->`, `at()` and `SmallList`.** A beginner doesn't need them yet.
- **Maps, sets and choosing a container.** Part 4.
- **Fixing the awkward spots.** The addendum lists them.
- **Making the wide lines of the existing pages narrower.**

## Addendum: Awkward spots found

1. **Passing a `List` where a slice is wanted is an error,** though an array converts by itself. `list[:]` is short, but the book must explain why one needs it and the other doesn't.
2. **`p[0]` on a pointer to a `List` means the list,** while `.` works through the same pointer. `p[0]` used as a number is an error, but the message speaks of converting a structure and does not name `(*p)[0]`.
3. **Returning a `Str` of a local buffer or of a `String` that is freed gives no warning,** while returning `&local` does.
4. **Finding leaks reliably takes a setting in front of the command,** `LSAN_OPTIONS=use_stacks=0`, which a beginner can only copy.
5. **A use after free of a short `String` is invisible to AddressSanitizer,** as the bytes lie in the `String` itself.
6. **Passing `score` where `&score` is wanted** is reported by the C compiler, in terms of the generated code (`c__add(score)`), though with a good hint.
7. **Every `append` and `push` in a row needs its own test,** which makes up a third of the lines in small programs. `Builder` avoids it for text, and there is nothing like it for a `List`.

## Notes

[^raw]: `mem::heap` hands out bytes that a caller casts and sizes by hand. That teaches C's way first, and the reader would then unlearn it for `String` and `List`. Part 6, which calls C, is where `malloc` belongs.

[^arena]: The user's outline names allocators. Two other shapes were considered: a section in Lists, which would have given that page two ideas, and nothing at all, which would leave a beginner with one `free()` per text as the only way. Passing an `Allocator` to `List::make` was left out, as it solves no problem the reader has yet.

[^leaks]: The option alone looks for pointers in the stack's memory too, where an old copy of a freed variable's pointer hides the leak. The setting ignores the stack. It can then report memory that `main` still holds when a program ends by calling `exit`. No program of Part 2 does, so the page leaves that to the link.

[^width]: Worked out from the stylesheet of the built site, not measured in a browser. The content column is 61 − 2 × 12.1 − 2 × 1.2 = 34.4 rem, or 688 px at 20 px per rem. The code's padding takes 32 px of it. A character of Roboto Mono at 13.6 px is about 8.16 px wide, which gives 80.

## Implementation Notes

- **Two chapters pass their cap:** Pointers has 809 words of 800 and Memory 613 of 600. Both additions answer the two readers. The eleven chapters have 5,264 words of 5,950.
- **The sample chapter changed in five places** after the readings: an array passes its place without a `&`, the result type of `best_score`, where the `*` stands, why `self` looked like the value itself, and "makes the pointer lead to some other place".
- **The diagram of Text that grows has a longer text.** The plan's `Ada, Grace, Katherine` is 21 bytes, which a `String` keeps inside itself, so by the book's own rule nothing would move or be freed.
- **The leak command does not find every leak.** The plan says that it was found in every trial. In the to-do list, `LSAN_OPTIONS=use_stacks=0` missed the one text that a list of one task leaked when the input ended without `quit`, and one of two or three. With `:use_registers=0` added to the setting, it found the one text, and both of two. The page says that the command finds more, though not always all, and the exercise asks for three tasks.
- **Six pages of Part 1 changed by a few words** beyond the plan's table, where a reader who knows only Python had to guess: Reading input, Variables and numbers, Making choices, Arrays and slices, Text and A guessing game. A small grep also says that `static` means something else outside an `impl`. The changed pages together are shorter than before.
- **Lists says that `remove(i)` is checked only in the debug build.** The plan let "a list checks each position" stand for it too, but only square brackets are checked in every build (`lib/std/list.cove`).
- **The book says which build a mistake was tried in.** The plan's table speaks of the debug build. In the release build, `contacts.cove` without its test ended without a message instead of a segmentation fault, and with AddressSanitizer added it printed wrong values and no report. Every mistake in the table was run again in both builds, with and without the option; the pages now say what holds for the debug build only.
- **The warning about a pointer to a list is four sentences instead of one,** as both readers stumbled on the short form.
