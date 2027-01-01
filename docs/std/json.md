# std::json

[The standard library](README.md)

`std::json` reads and writes JSON, as RFC 8259 defines it. It has three parts:

- `json::Reader` steps through a text once and allocates nothing.
- `json::Writer` writes JSON into a [`string::Builder`](string.md#builder).
- `Document`, in the submodule `std::json::tree`, holds a whole document in memory, to be asked in any order.

This program reads a configuration with the reader:

```cove
// serve.cove
import std::io;
import std::json { Reader };
import std::mem::arena { Arena };
import std::string { Str };

/** What the program is told by its configuration. */
struct Config {
    Str host;
    int64_t port;
    bool verbose;
}

/**
 * Reads a configuration. A key that it does not know is skipped, and one that is missing keeps its default.
 *
 * Parameters:
 * - `text`: the JSON text, which must outlive the configuration.
 * - `arena`: where a host name with escapes is decoded; it needs room for twice the bytes of `text`.
 *
 * Returns:
 * - `Config`: the configuration; not to be used on failure.
 * - `json::Error`: what is wrong with the text, or success.
 */
(Config, json::Error) read_config(Str text, Arena *arena) {
    Config config = { .host = "localhost", .port = 80 };
    Reader r = Reader::over(text);
    size_t top = r.enter_object();

    while (r.key(top)) {
        if (r.is("host")) {
            config.host = r.take_text(arena);
        } else if (r.is("port")) {
            config.port = r.take_int();
        } else if (r.is("verbose")) {
            config.verbose = r.take_bool();
        }
    }

    json::Error e = r.finish();

    if (e.failed()) {
        size_t line, size_t column = text.line_and_column(r.offset());
        io::printf("line %zu, column %zu: %s\n", line, column, e.message());
    }

    return config, e;
}

int main() {
    Arena arena, json::Error e = Arena::reserve(1 << 20);    // 1 MiB of addresses, used only for escapes

    if (e.failed()) {
        return 1;
    }

    defer arena.release();

    Config config;
    config, e = read_config("{\"port\": 8080, \"tags\": [1, 2], \"host\": \"example.org\"}", &arena);
    io::printf("%s:%lld\n", config.host, (long long)config.port);

    _, e = read_config("{\n  \"port\": \"8080\"\n}", &arena);

    return e.failed() ? 0 : 1;    // the second text is wrong on purpose
}
```

It prints:

```console
example.org:8080
line 2, column 11: a value of another type
```

The program has no test after each step. The reader keeps its first error, and `finish()` returns it. The one thing it
does not keep is a full arena, which ends the program ([Text and escapes](#text-and-escapes)).

## The same with the tree

`Document::parse` reads the whole text first. The program then asks for each value by its place:

```cove
// ports.cove
import std::io;
import std::json::tree { Document, Value };

int main() {
    Document doc, tree::Error e = Document::parse("{\"server\": {\"host\": \"example.org\", \"ports\": [80, 443]}}");

    if (e.failed()) {
        io::printf("%s at byte %zu\n", e.message(), doc.offset);

        return 1;
    }

    defer doc.free();

    const Value *server = doc.root()?.get("server");
    const Value *host = server?.get("host");

    if (host != nullptr) {
        tree::Str name, _ = host.as_str();    // empty for a value that is no string
        io::printf("%s\n", name);
    }

    tree::Items ports = server?.get("ports")?.items() ?? (tree::Items){};

    for (const Value *port = ports.next(); port != nullptr; port = ports.next()) {
        tree::int64_t number, _ = port.as_int();
        io::printf("%lld\n", (long long)number);
    }

    return 0;
}
```

It prints:

```console
example.org
80
443
```

`get` gives null without the key, and `at` without the item. So a chain of `?.` needs one test, at its end.

## Which to choose

| | `Reader` | `Document` |
| --- | --- | --- |
| Memory | 144 bytes, on the stack | a copy of the text, and 16 bytes for each key and value |
| Order | the order of the text, once | any order, as often as needed |
| A key that an object has twice | not found: the program sees both | an error, unless the program allows it |
| Text with escapes | decoded when asked for, into an arena or a builder | decoded already |
| Numbers | converted when asked for | converted already |
| The input | must outlive the reader and its views | may be freed at once |

- Take the `Reader` to fill the program's own structs, and for documents that should not be in memory twice.
- Take the `Document` when one part decides how another is read, and when a repeated key must be an error.
- The reader saves memory, not time. On the documents that std is measured with, `Document::parse` takes 0.70 to 0.93 of
  the time that the reader takes to step through everything and convert each number. When a program skips most of a
  document with [`skip_unchecked()`](#skipping), the two are about level.

## Reading in steps

Everything rests on `r.next()`. It reads the next piece and returns its `Kind`:

| Kind | What was read | `r.raw` |
| --- | --- | --- |
| `END` | nothing: the text has ended, or an error is kept | no meaning |
| `OBJECT`, `ARRAY` | an opening bracket | no meaning |
| `OBJECT_END`, `ARRAY_END` | a closing bracket | no meaning |
| `KEY` | a key and its colon | the text between the quotes, still escaped |
| `STRING` | a string | the text between the quotes, still escaped |
| `NUMBER`, `BOOLEAN`, `NULL_VALUE` | that value | its text |

Commas and colons are checked and not reported. `r.kind`, `r.raw` and `r.escaped` describe the last step until the next
one.

Most programs know what they expect, and use the functions on top of `next()`:

| Function | What it does |
| --- | --- |
| `enter_object()`, `enter_array()` | reads an opening bracket and gives its level; any other value is `WRONG_TYPE`, and gives 0 |
| `key(level)` | reads the next key of the object at that level; false at its end |
| `item(level)` | says whether the array at that level has another item; false at its end |
| `is(text)` | compares the last key or string, decoded |
| `take_int()`, `take_uint()`, `take_double()`, `take_bool()`, `take_text(&arena)` | reads a value of that type; any other is `WRONG_TYPE` |
| `take_null()` | reads the next value if it is `null`, and else leaves it |
| `skip()`, `skip_unchecked()` | reads the next value, whatever it is, and gives its text |

Each loop keeps the level of its object or array in a variable. A `for` keeps the name inside the loop:
`for (size_t row = r.enter_object(); r.key(row);) { … }`.

`key()` and `item()` first skip the value before, if the program did not read it. So a loop needs no `else` for the keys
that it does not know. They also read the rest of an inner object or array whose loop was
[left early](#leaving-a-loop-early).

Three rules keep a program right:

- **Call `finish()`.** After an error, `key()` and `item()` give false and each `take_` function gives a zero value. So
  a broken document looks like a short one until the program asks. `finish()` also reads what is left, and finds an
  error there. A program that does not want to read the rest calls `error()` instead.
- **Look for repeated keys yourself, if they matter.** The reader does not find them: `{"port": 1, "port": 2}` gives
  both, and the loop above keeps the last. `Document` finds them.
- **Keep the text.** Every view that the reader gives points into it.

## Leaving a loop early

A program may leave the loop over an object or array at any time, with a `break` or without reading anything. The loop
around it goes on with its own next key or item. This program stops at the tag that it looks for:

```cove
// first_open.cove
import std::io;
import std::json { Reader };

int main() {
    Reader r = Reader::over("[{\"tags\": [\"old\", \"open\", \"big\"], \"id\": 4}, {\"tags\": [], \"id\": 5}]");
    size_t issues = r.enter_array();

    while (r.item(issues)) {
        json::int64_t id = 0;
        bool open = false;
        size_t issue = r.enter_object();

        while (r.key(issue)) {
            if (r.is("id")) {
                id = r.take_int();
            } else if (r.is("tags")) {
                size_t tags = r.enter_array();

                while (r.item(tags)) {
                    if (r.next() == json::STRING && r.is("open")) {
                        open = true;
                        break;    // the next key(issue) reads the rest of the tags
                    }
                }
            }
        }

        io::printf("%lld is %s\n", (long long)id, open ? "open" : "closed");
    }

    return r.finish().failed();
}
```

It prints:

```console
4 is open
5 is closed
```

A reader has one place in the text, and does not know which loop asks. The level tells it. A level is the number of
objects and arrays that are open, the new one included: here the outer array is at level 1, each object at 2 and its
tags at 3. `key(level)` and `item(level)` compare it with what is open:

| The level | What happens |
| --- | --- |
| the innermost open one | the next key or item is looked for |
| open, with deeper ones inside | the rest of the deeper ones is read and checked first |
| not open, or 0 | false; nothing is read, and no error is added |
| an array's for `key()`, an object's for `item()` | an `assert` fails; without asserts, `WRONG_TYPE` is kept |

- An error in a part that the program left is kept, and `finish()` returns it.
- A failed `enter_object()` or `enter_array()` keeps its error and gives 0, so the loop over it ends at once.
- Use a level only in the loop over its own object or array. A later one at the same depth has the same level.
- After a step of `next()` that gave `OBJECT` or `ARRAY`, `r.depth` is the level: `size_t level = r.depth;`. Keep it in
  a variable. `r.key(r.depth)` always asks for the innermost object, also when the program has left that object's loop.

Reading the rest of a large array takes as long as its length. To stop reading the whole document, call `finish()`,
which reads what is left once, or `error()`, which reads nothing.

## Text and escapes

The input must be UTF-8. `Reader::over` and `Document::parse` check all of it first. `Reader::over_utf8` takes a
[`Utf8`](text.md), which is known to be valid, and leaves the check out.

A string's escapes are checked by the step that reads it, whether or not the program decodes them:

| In the text | Decoded |
| --- | --- |
| `\"` `\\` `\/` `\b` `\f` `\n` `\r` `\t` | the one byte |
| `\u00e9` | `é`, in UTF-8 |
| `\ud83d\ude00` | one character, U+1F600 |
| `\u0000` | a zero byte, which a `Str` can hold |
| `\ud83d` alone, `\x` | `INVALID_ESCAPE` |

So every decoded text is valid UTF-8. A `Reader` gives it in three ways:

- `r.is(text)` compares without memory.
- `r.text(&arena)` gives a `Str`. Without escapes it is a view of the input, and else a copy in the arena.
- `r.append_to(&builder)` appends it.

An arena that has no room for a text ends the program, as every `Arena::alloc` does. An arena with twice the bytes
of the document always has room for each of its texts once: the shortest text with an escape, `"\n"`, takes 4 bytes in
the document and 8 in the arena. An arena reserves addresses, and only the pages that are used take memory. With
`append_to`, a builder that cannot grow keeps `OUT_OF_MEMORY` instead.

A `Document` decodes each string while it parses, into its own copy of the text.

## Numbers

JSON has one type of number. Here a number with neither a point nor an exponent is an integer:

| Text | `as_int` | `as_uint` | `as_double` |
| --- | --- | --- | --- |
| `80` | 80 | 80 | 80.0 |
| `-5` | -5 | `OUT_OF_RANGE` | -5.0 |
| `18446744073709551615` | `OUT_OF_RANGE` | the value | the nearest `double` |
| `1.0`, `1e3` | `WRONG_TYPE` | `WRONG_TYPE` | 1.0, 1000.0 |
| `1e999` | `WRONG_TYPE` | `WRONG_TYPE` | `OUT_OF_RANGE` |

`Reader` and `Value` have these three functions, and each returns an `Error` beside its value. The reader does not keep
that error, so a program can try one type after another. `take_int()` and its siblings keep it.

The reader converts a number only when it is asked to. `r.raw` is its exact text, for an integer beyond 64 bits or a
decimal type of the program's own. The tree keeps only the value, and rejects a number that is too large for a `double`.

## Errors and places

The codes are [std::error](error.md)'s, in the domain `STD`:

| Code | When |
| --- | --- |
| `INVALID_ENCODING` | the text is not UTF-8 |
| `INVALID_SYNTAX` | a byte that the grammar does not allow there |
| `INVALID_ESCAPE` | an escape that does not exist, or half a surrogate pair |
| `UNEXPECTED_END` | the text ends too early, or is empty |
| `TOO_DEEP` | more than `json::MAX_DEPTH` levels, which is 512 |
| `DUPLICATE_KEY` | an object has a key twice; the tree only |
| `WRONG_TYPE`, `OUT_OF_RANGE` | the value is not what the program asked for |

The place of an error is a byte index, `r.offset()` or `doc.offset`. `text.line_and_column(offset)` counts the lines up
to it, so only a program that reports the place pays for that. A program may also report an error of its own at the
reader's place: `r.offset()` without an error is the next byte to read.

## Skipping

`skip()` reads the next value and gives its text, brackets and quotes included. Another `Reader` can read that text
later, or `Writer::write_raw` can copy it into another document.

`skip()` checks all that it skips. `skip_unchecked()` looks only for the end of the object or array, 64 bytes at a time.
It is faster, and accepts a document that is broken inside the skipped part:

| Text | `skip()` | `skip_unchecked()` |
| --- | --- | --- |
| `[1, 2]` | `[1, 2]` | `[1, 2]` |
| `[1 2]` | `INVALID_SYNTAX` | `[1 2]` |
| `[1, 2` | `UNEXPECTED_END` | `UNEXPECTED_END` |

Taking four fields of each status in `twitter.json` was about 1.3 times as fast with `skip_unchecked()`. Use it for
documents that the program's own side wrote. `key()` and `item()` skip as `skip()` does.

## Large objects

`Value::get` walks over the members and compares each key. That is the fastest way for a few keys. A program that looks
up many keys of a large object puts them into a [`Map`](map.md) first:

```cove
// prices.cove
import std::io;
import std::json::tree { Document, Member, Value };
import std::map { Map };
import std::string { Str };

int main() {
    Document doc, tree::Error e = Document::parse("{\"milk\": 12, \"bread\": 30, \"eggs\": 25}");

    if (e.failed()) {
        return 1;
    }

    defer doc.free();

    Map<Str, const Value *> prices = {};
    defer prices.free();
    auto members = doc.root().members();

    for (const Member *m = members.next(); m != nullptr; m = members.next()) {
        Str name, _ = m.key.as_str();    // valid until the document is freed

        if (prices.put(name, &m.value).failed()) {
            return 1;
        }
    }

    const Value *const *bread = prices.get("bread");

    if (bread != nullptr) {
        tree::int64_t price, _ = (*bread).as_int();
        io::printf("bread: %lld\n", (long long)price);
    }

    return 0;
}
```

It prints:

```console
bread: 30
```

## Writing

A `Writer` appends one document to a `Builder`. It writes the commas, colons, quotes and line breaks:

```cove
// report.cove
import std::io;
import std::json { Writer };
import std::string { Builder };

int main() {
    Builder text = {};
    defer text.free();

    Writer w = Writer::over(&text, .indent = 2);
    w.begin_object();
    w.key("name");
    w.write_str("say \"hi\"");
    w.key("sizes");
    w.begin_array();
    w.write_int(3);
    w.write_double(2.5);
    w.end_array();
    w.key("parent");
    w.write_null();
    w.end_object();

    if (w.finish().failed()) {
        return 1;
    }

    io::write_line(text.as_str());

    return 0;
}
```

It prints:

```console
{
  "name": "say \"hi\"",
  "sizes": [
    3,
    2.5
  ],
  "parent": null
}
```

- Without `.indent`, everything is on one line, without spaces.
- The builder keeps the first failure, and `w.finish()` returns it: a text that is not UTF-8, a NaN or an infinity, or
  no memory. After a failure nothing more is written.
- A wrong order of calls, such as a value in an object without a key, fails an `assert`. So does a `w.finish()` with
  something open or nothing written. Without asserts, as in a release build, such a call fails the builder with
  `INVALID_SYNTAX`, and `w.finish()` returns that.
- The writer does not look for a key that an object gets twice.
- `value.write_to(&w)` writes a value of a tree, and all in it.
- A text that is written may not lie in the writer's own builder, whose memory the write changes. It fails an `assert`,
  or without asserts the builder, with `EINVAL` in `error::ERRNO`.

### Writing to a file in pieces

The writer keeps no place in the builder. So a program can empty the builder between any two calls, and write a document
of any length with little memory:

```cove
// squares.cove
import std::io;
import std::json { Writer };
import std::string { Builder };

enum { PIECE = 65536 };    // the bytes to gather before a write: 64 KiB, few system calls and little memory

int main() {
    Builder out = {};
    defer out.free();
    Writer w = Writer::over(&out);
    w.begin_array();

    for (int64_t i = 0; i < 5; i++) {
        w.write_int(i * i);

        if (out.len() >= PIECE) {
            if (out.error().failed() || stdout.write(out.as_str()).failed()) {    // clear() forgets a failure
                return 1;
            }

            out.clear();
        }
    }

    w.end_array();

    return w.finish().failed() || io::write_line(out.as_str()).failed();
}
```

It prints:

```console
[0,1,4,9,16]
```

## JSON lines

Some logs and protocols hold one document per line. [`io::LineReader`](io.md#lines-from-a-descriptor-linereader) gives
the lines, and each gets a reader of its own:

```cove
char buffer[65536];    // the longest line
io::LineReader lines = io::LineReader::over(from, buffer);    // an io::Fd

while (true) {
    Str line, io::Error e = lines.read_line();

    if (e.failed() || line.len == 0) {
        return e;
    }

    Reader r = Reader::over(line);    // the line's newline is a space of JSON
    read_event(&r);
}
```

To write such lines, give each document a `Writer` of its own over one builder, and append a newline between them.

## What is left out

- **Input in pieces.** The whole text is in memory. Read a file with [`fs::read_file`](fs.md).
- **Comments, trailing commas, `NaN` and single quotes.** They are not JSON, and are errors.
- **A byte order mark.** It is `INVALID_SYNTAX` at the first byte.
- **Changing a tree.** A program writes changed output with `Writer`.
- **Filling a struct by its fields' names.** The loop over `key(level)` is that code.

[The rationale](../rationale/json.md) gives the reasons and the measurements.
[The reference](../api/std/json.md) lists every function with its cost, and
[the tree's](../api/std/json/tree.md) those of `Document` and `Value`.
