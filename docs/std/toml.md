# std::toml

[The standard library](README.md)

`std::toml` reads TOML 1.1, the format of many configuration files. `Document::parse` reads a whole text into a tree,
and the program then asks for each setting by its name. Every value knows its place in the text, so a program can name
the line of a wrong setting. There is no writer.

This program reads a configuration. A missing setting keeps its default, and one of a wrong type is reported:

```cove
// server.cove
import std::io;
import std::toml { Document, Value };

/** Prints what is wrong with a place in the configuration. */
static void report(toml::Str text, size_t offset, const char *what) {
    size_t line, size_t column = text.line_and_column(offset);
    io::printf("config.toml:%zu:%zu: %s\n", line, column, what);
}

/** Reads the port of a configuration. Returns false, after a report, when the text or the port is wrong. */
static bool read_port(toml::Str text, toml::int64_t *port) {
    Document doc, toml::Error e = Document::parse(text);

    if (e.failed()) {
        report(text, doc.offset, e.message());

        return false;
    }

    defer doc.free();

    const Value *value = doc.root()?.find("server.port");

    if (value == nullptr) {
        return true;    // the default stays
    }

    *port, e = value.as_int();

    if (e.failed()) {
        report(text, value.offset, "server.port must be an integer");
    }

    return !e.failed();
}

int main() {
    toml::int64_t port = 80;

    if (read_port("[server]\nport = 8080\n", &port)) {
        io::printf("port %lld\n", (long long)port);
    }

    bool typed = read_port("[server]\nport = \"8080\"\n", &port);
    bool complete = read_port("[server]\nport =\n", &port);

    return typed || complete;    // both texts are wrong on purpose
}
```

It prints:

```console
port 8080
config.toml:2:8: server.port must be an integer
config.toml:2:7: invalid syntax
```

To read a file, take its text from [`fs::read_file`](fs.md) first. The document holds a copy of the text. So the program
may free its own after `parse`, unless a report still counts the lines in it.

A `Value`, and each text that it gives, is valid until `doc.free()`.

## Tables and paths

A table is a set of keys with their values. These three texts mean the same:

| Header | Dotted keys | Inline table |
| --- | --- | --- |
| `[server]`, then `port = 80` and `tls.cert = "a.pem"` | `server.port = 80` and `server.tls.cert = "a.pem"` | `server = { port = 80, tls.cert = "a.pem" }` |

A program reads all three in the same way:

- `value.get(key)` gives the value of one key, or null without it.
- `value.find("server.tls.cert")` calls `get` for each part between the points. It knows no quotes. For a key that
  holds a point itself, such as `"example.org"`, use `get`.
- Both give null on a value that is no table. So a chain of `?.` needs one test, at its end.

`doc.root()` is the table of the whole document. An empty text is a valid document, with an empty root.

## Arrays of tables

Each `[[name]]` adds a table to the array `name`. `items()` walks over the items of any array, and `members()` over the
keys of any table:

```cove
// packages.cove
import std::io;
import std::toml { Document, Value };

int main() {
    Document doc, toml::Error e = Document::parse(
        "[[package]]\nname = \"zlib\"\ntags = [\"c\", \"small\"]\n"
        "[[package]]\nname = \"curl\"\n");

    if (e.failed()) {
        return 1;
    }

    defer doc.free();

    toml::Items packages = doc.root()?.get("package")?.items() ?? (toml::Items){};

    for (const Value *package = packages.next(); package != nullptr; package = packages.next()) {
        const Value *name = package.get("name");
        toml::size_t tags = package.get("tags")?.len() ?? 0;

        if (name != nullptr) {
            toml::Str text, _ = name.as_str();    // empty for a value that is no string
            io::printf("%.*s has %zu tags\n", (int)text.len, text.data, tags);
        }
    }

    return 0;
}
```

It prints:

```console
zlib has 2 tags
curl has 0 tags
```

`at(i)` gives one item of an array. It walks from the first item, so use `items()` for a loop.

## Numbers

TOML has integers and floats, and `value.kind()` tells which one was written:

| Text | Kind | `as_int` | `as_uint` | `as_double` |
| --- | --- | --- | --- | --- |
| `80`, `+80`, `1_000`, `0xFF`, `0o755`, `0b11` | `INTEGER` | the value | the value | the value |
| `-5` | `INTEGER` | -5 | `OUT_OF_RANGE` | -5.0 |
| `1.5`, `1e3`, `inf`, `nan` | `FLOAT` | `WRONG_TYPE` | `WRONG_TYPE` | the value |

- `as_double()` takes an integer too, since people write `timeout = 5` for a number of seconds.
- An integer has 64 bits with a sign. A larger one, such as `9223372036854775808`, is an error of `parse`,
  `OUT_OF_RANGE`. So is `1e999`, which no `double` holds.
- `01`, `1.` and `.5` are not TOML, and give `INVALID_SYNTAX`.

## Strings

| Form | Escapes | Line breaks |
| --- | --- | --- |
| `"…"` | yes | no |
| `'…'` | no | no |
| `"""…"""` | yes | yes |
| `'''…'''` | no | yes |

Every text is decoded and is valid UTF-8, since `parse` rejects an input that is not. A string may hold a zero byte,
written `"\u0000"`.

A line break of a file from Windows, CR LF, becomes one LF inside a string. So a configuration reads the same after a
checkout on another system.

## Dates and times

TOML has four kinds of dates and times. Each gives a [`time::DateTime`](time.md):

| Text | Kind | Read by | Fields that are 0 |
| --- | --- | --- | --- |
| `2026-12-31T18:30:00+01:00` | `OFFSET_DATE_TIME` | `as_date_time()` | none |
| `2026-12-31T18:30:00` | `LOCAL_DATE_TIME` | `as_local()` | the offset |
| `2026-12-31` | `LOCAL_DATE` | `as_local()` | the time and the offset |
| `18:30:00` | `LOCAL_TIME` | `as_local()` | the date and the offset |

Only the first is a moment. The others say what a clock or calendar shows, and not where. So `as_date_time()` refuses
them with `WRONG_TYPE`. A program that calls `as_local()` decides which zone is meant, and sets the offset itself:

```cove
// opening.cove
import std::io;
import std::time { DateTime, Time };
import std::toml { Document };

int main() {
    Document doc, toml::Error e = Document::parse("opens = 2027-01-04T09:00:00");

    if (e.failed()) {
        return 1;
    }

    defer doc.free();

    DateTime opens, toml::Error wrong_kind = doc.root().get("opens").as_local();
    opens.offset = 3600;    // the shop's clock is one hour ahead of UTC
    Time moment, toml::Error no_moment = Time::from(opens);

    if (wrong_kind.failed() || no_moment.failed()) {
        return 1;
    }

    char buf[time::BUFFER_SIZE];
    toml::Str utc = DateTime::from(moment).format(buf);
    io::printf("%.*s\n", (int)utc.len, utc.data);

    return 0;
}
```

It prints:

```console
2027-01-04T08:00:00Z
```

- A space may stand for the `T`, and the seconds may be left out.
- A day that does not exist, such as `2027-02-29`, is an error of `parse`, `INVALID_TIME`.
- Digits after the ninth of a fraction are dropped, since a `DateTime` counts nanoseconds.

## Errors and places

`parse` stops at the first error. The codes are [std::error](error.md)'s, in the domain `STD`:

| Code | When |
| --- | --- |
| `INVALID_ENCODING` | the text is not UTF-8 |
| `INVALID_SYNTAX` | a byte that the grammar does not allow there |
| `INVALID_ESCAPE` | an escape that does not exist, or names no character |
| `UNEXPECTED_END` | the text ends too early |
| `INVALID_TIME` | a damaged date or time, or one that does not exist |
| `OUT_OF_RANGE` | a number that is too large, or a text of 4 GiB |
| `DUPLICATE_KEY` | a key or table that is defined twice |
| `TOO_DEEP` | more than `toml::MAX_DEPTH` levels, which is 512 |

`OUT_OF_MEMORY` and the errors of the system's random numbers, which a large table needs, are possible too. The `as_`
functions give `WRONG_TYPE`, and `as_uint()` also `OUT_OF_RANGE`.

The place of an error is a byte index, `doc.offset`. For `DUPLICATE_KEY`, `doc.earlier` is the place of the key that was
there first, so a report can name both:

```cove
// twice.cove
import std::error;
import std::io;
import std::toml { Document };

int main() {
    toml::Str text = "[server]\nport = 80\nhost = \"example.org\"\nport = 8080\n";
    Document doc, toml::Error e = Document::parse(text);
    defer doc.free();

    if (e.is(error::DUPLICATE_KEY, error::STD)) {
        size_t line, _ = text.line_and_column(doc.offset);
        size_t first, _ = text.line_and_column(doc.earlier);
        io::printf("line %zu repeats line %zu\n", line, first);
    }

    return !e.failed();
}
```

It prints:

```console
line 4 repeats line 2
```

TOML also forbids a second definition of a table. `[a]` twice is an error, and so is `a.y = 2` after `a = { x = 1 }`: an
inline table is complete at its `}`. A header may still add a new table to an earlier one, in any order: `[a]`, `[b]`,
then `[a.c]`.

## Unknown keys

A misspelled setting is a common mistake, and `get` does not see it. A walk over the members finds each key that the
program does not know. A key has an `offset` too:

```cove
// unknown.cove
import std::io;
import std::toml { Document, Member };

int main() {
    toml::Str text = "port = 80\nhots = \"example.org\"\n";
    Document doc, toml::Error e = Document::parse(text);

    if (e.failed()) {
        return 1;
    }

    defer doc.free();

    auto members = doc.root().members();

    for (const Member *m = members.next(); m != nullptr; m = members.next()) {
        toml::Str name, _ = m.key.as_str();

        if (name != "port" && name != "host") {
            size_t line, _ = text.line_and_column(m.key.offset);
            io::printf("line %zu: unknown setting %.*s\n", line, (int)name.len, name.data);
        }
    }

    return 0;
}
```

It prints:

```console
line 2: unknown setting hots
```

The members come in the order in which the text first names them.

## Large tables

`get` walks over the members and compares each key. That is the fastest way for a few keys. A program that looks up many
keys of a large table puts them into a [`Map`](map.md) first:

```cove
Map<Str, const Value *> settings = {};
defer settings.free();
auto members = table.members();

for (const Member *m = members.next(); m != nullptr; m = members.next()) {
    Str name, _ = m.key.as_str();    // valid until the document is freed

    if (settings.put(name, &m.value).failed()) {
        return false;
    }
}
```

`parse` itself finds repeated keys with a hash index as soon as a table has more than 32 keys. So a document of many
keys takes time in proportion to its length, also when a hostile sender wrote it.

## Versions of TOML

The version is 1.1, from December 2025. Every valid 1.0 document means the same in it. Tools that read only 1.0 refuse
these texts, which `std::toml` accepts:

| Text | Meaning |
| --- | --- |
| an inline table over several lines, with comments or a comma at its end | as on one line |
| `"\e"` | the escape character, U+001B |
| `"\xE9"` | `é`, U+00E9 |
| `07:32`, `1979-05-27T07:32Z` | seconds of 0 |

## What is left out

- **A writer.** Most TOML is written by people. A program that writes a first configuration appends the text to a
  [`string::Builder`](string.md#builder).
- **Changing a file.** The tree does not keep comments and spaces.
- **A reader without memory,** as `std::json` has. Tables may be added to from anywhere in a text, so only a tree can
  say whether a document is valid.
- **Filling a struct.** The program reads each setting with `find`, as above.
