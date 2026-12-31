# std::ini

[The standard library](README.md)

`std::ini` reads INI files: sections in brackets, and `name = value` lines. `ini::Reader` steps through a text in memory
and gives each section and each entry as views into it. It allocates nothing. There is no tree, no lookup by name and no
writer.

This program fills a struct with its settings. A setting that the text leaves out keeps its default, and a name that the
program does not know is reported with its line:

```cove
// settings.cove
import std::ini { Reader };
import std::io;

/** What the program can be told. */
struct Settings {
    ini::Str host;
    ini::uint64_t port;
    bool verbose;
}

/**
 * Reads the settings that a text gives. The others stay as they are.
 *
 * Parameters:
 * - `settings`: the defaults, which the text's values replace; not to be used on failure.
 * - `text`: the text, which must outlive the settings.
 *
 * Returns:
 * - `ini::Error`: what is wrong with the text, or success.
 */
static ini::Error read_settings(Settings *settings, ini::Str text) {
    Reader r = Reader::over(text);

    while (r.next() != ini::END) {
        if (r.kind == ini::SECTION) {
            continue;
        }

        if (r.section == "server" && r.name == "host") {
            settings.host = r.value;
        } else if (r.section == "server" && r.name == "port") {
            settings.port = r.uint_value();
        } else if (r.section == "" && r.name == "verbose") {
            settings.verbose = r.bool_value();
        } else {
            size_t line, _ = text.line_and_column(r.offset());
            io::printf("line %zu: unknown setting %s\n", line, r.name);
        }
    }

    ini::Error e = r.finish();

    if (e.failed()) {
        size_t line, size_t column = text.line_and_column(r.offset());
        io::printf("line %zu, column %zu: %s\n", line, column, e.message());
    }

    return e;
}

int main() {
    Settings settings = { .host = "localhost", .port = 80 };
    ini::Error e = read_settings(&settings, "verbose = yes\n\n[server]\nport = 8080\nprot = 1\n");

    if (e.failed()) {
        return 1;
    }

    io::printf("%s:%llu\n", settings.host, (unsigned long long)settings.port);
    e = read_settings(&settings, "[server]\nport = many\n");

    return e.failed() ? 0 : 1;    // the second text is wrong on purpose
}
```

It prints:

```console
line 5: unknown setting prot
localhost:8080
line 2, column 8: invalid number
```

The reader keeps its first error, so no step needs a test of its own.

**Call `finish()`.** After an error `next()` gives `END`. So a broken file looks like a short one until the program
asks. `finish()` also reads the rest of the text, which checks it. A program that does not want to read it calls
`error()` instead.

To read a file, take its text from [`fs::read_file`](fs.md) first. The text must live as long as the views into it, here
`settings.host`.

**For a new configuration file, use [`std::toml`](toml.md).** TOML has one standard, types, lists and dates, and its
parser finds a name that is there twice. `std::ini` is for files that already exist in this format, or that other
programs read too.

## Sections and entries

`next()` reads the next step and gives its kind, which stays in `r.kind`:

| Kind | What was read | `r.name` | `r.value` |
| --- | --- | --- | --- |
| `SECTION` | a header such as `[server]` | empty | empty |
| `ENTRY` | `name = value` | the name | the value |
| `CONTINUATION` | a further line of the last value ([below](#values-in-several-lines)) | the same name | that line |
| `END` | the end of the text, or an error | empty | empty |

- `r.section` is the current section's name at every step. It is empty for entries before the first header, and only
  there, since `[]` is an error.
- The three are `Str` views without the spaces and tabs around them. They stay valid as long as the text.
- Names and sections differ by upper and lower case. For files where they do not, such as those of Windows, compare with
  [`ascii::equals_ignore_case(r.name, "port")`](text.md).

A program that looks at each section by itself starts something new at each `SECTION`. It then also sees an empty
section, and two sections of the same name:

```cove
// peers.cove
import std::ini { Reader };
import std::io;

int main() {
    Reader r = Reader::over("[Interface]\nPort = 51820\n\n[Peer]\nKey = xTIB\n\n[Peer]\nKey = TrMv\n");
    size_t peers = 0;

    while (r.next() != ini::END) {
        if (r.kind == ini::SECTION) {
            peers += r.section == "Peer";
        } else if (r.section == "Peer" && r.name == "Key") {
            io::printf("peer %zu has the key %s\n", peers, r.value);
        }
    }

    return r.finish().failed();
}
```

It prints:

```console
peer 1 has the key xTIB
peer 2 has the key TrMv
```

## What the reader accepts

INI has no standard. By default the reader takes what most programs agree on:

| In the text | What the reader does |
| --- | --- |
| `[name]` | A section. The name runs to the last `]` of the line, which must end the line. |
| `name = value` | An entry. The name ends at the first `=`. |
| `name =` | An entry with an empty value |
| A line that starts with `;` or `#`, after any spaces | A comment, skipped |
| `;` or `#` later in a line | Data |
| `:`, quotes and backslashes | Data |
| Empty lines | Skipped |
| Lines that end in a line feed, a carriage return or both, also mixed | Each ends the line |
| No line end after the last line | The line counts |
| A UTF-8 byte order mark at the start | Skipped |
| A name alone, `= value`, `[]` or `[name` | `INVALID_SYNTAX` |
| A line indented deeper than the entry before it | `INVALID_SYNTAX` |
| A null byte, also in a comment | `INVALID_SYNTAX` |
| Text that is not UTF-8 | `INVALID_ENCODING`, before the first step |

**A comment behind a value is data.** `port = 80 ; the default` gives the value `80 ; the default`. Many programs read
it so, and a password or an address may hold a `;` or `#`. A typed read of such a value fails, so the mistake shows. A
text does not show it, so for files that have such comments pass their marks: `.inline_comments = ";"`, `"#"` or `";#"`.
A line that starts with either mark is a comment in any case.

**A deeper-indented line is an error.** In `setup.cfg` this is one name with a value in the next line:

```text
install_requires =
    numpy>=1.0
```

In another file the second line may be an entry of its own, with a careless indentation. A reader that took it so would
give the name `numpy>` and say nothing. So the program must say which it is, with `.indented`. Entries may be indented
below their section's header, as git writes them, and the whole file may be indented alike.

## Other dialects

These are named arguments of `Reader::over`. By default `.inline_comments` is empty, `.utf8` is true and the others are
false:

| Argument | Meaning |
| --- | --- |
| `.inline_comments` | The marks, `";"`, `"#"` or `";#"`, that start a comment behind a name, a value or a section: after a space or tab, at the start of a value, or directly behind a closing quote. |
| `.quotes` | A value that starts with `"` or `'` ends at the next one, and the two are dropped. A mark of a comment in it is data. |
| `.colons` | `:` separates a name from its value too, whichever of `:` and `=` comes first. |
| `.bare_names` | A name may stand alone. `r.bare` then tells `name` from `name =`. |
| `.indented` | A line indented deeper than the entry before it goes on with that entry's value. |
| `.backslashes` | A value whose line ends in a backslash goes on in the next line. |
| `.utf8` | False takes any bytes, for files in Windows-1252 or Latin-1. |

Another text than these marks is a mistake in the program, which debug builds assert. In a release build the reader then
gives no step, and `finish()` returns `EINVAL`.

What to pass for some known files, in the order of the parameters. For the rows with a star, the list below says what
the reader does differently:

| Files | Arguments |
| --- | --- |
| Desktop entries, EditorConfig | none |
| systemd's units | `.backslashes` |
| Python's `configparser`, `setup.cfg`, `tox.ini` | `.colons`, `.indented`; for `allow_no_value` `.colons`, `.bare_names`, `.indented` |
| Files that Windows reads with `GetPrivateProfileString` | `.quotes` |
| `php.ini` \* | `.inline_comments = ";"`, `.quotes` |
| MySQL's `my.cnf` \* | `.inline_comments = "#"`, `.quotes`, `.bare_names` |
| WireGuard's files \* | `.inline_comments = "#"` |
| Files for the C library inih, with its defaults \* | `.inline_comments = ";"`, `.colons`, `.indented` |

- **PHP, MySQL and WireGuard** take their mark as a comment also without a space before it. The reader needs the space:
  to it, `a = 1;x` in `php.ini` has the value `1;x`, and `a = 1#x` in the other two `1#x`. In WireGuard's files a `;`
  behind a value separates commands, and is data here too. Without the argument, a comment behind a value there is a
  part of it.
- **A line that starts with `#`** is a comment here, but not to PHP, and one that starts with `;` is none to WireGuard.
- **To inih,** every indented line below an entry goes on with the value, also one that is indented no deeper than the
  entry.
- **Quotes have no escapes.** A backslash in them is data, as on Windows: `"C:\dir\"` is `C:\dir\`. So `"a\"b"` is an
  error at the `b`, not a wrong value. `r.quoted` says whether a value stood in quotes.
- **Git's own files** also have escapes, quotes inside a value, and comments without a space before them. A program
  should ask `git config` instead of reading them.
- **`%(name)s`, `${NAME}`, `include` and `name[]`** differ in every dialect. The reader gives each as it stands.

## Values in several lines

With `.indented` or `.backslashes`, a value may go on in further lines. The reader gives each line as a step of the kind
`CONTINUATION`, whose `r.name` is still the entry's. The program joins them as its format says: `configparser` with a
line break, systemd with a space, git with nothing.

```cove
// requires.cove
import std::ini { Reader };
import std::io;
import std::string { Builder };

int main() {
    Reader r = Reader::over("[options]\ninstall_requires =\n    numpy>=1.0\n    requests\nzip_safe = no\n",
                            .colons = true, .indented = true);
    Builder requires = {};
    defer requires.free();

    while (r.next() != ini::END) {
        if (r.kind != ini::SECTION && r.name == "install_requires" && r.value.len > 0) {
            requires.append(requires.len() == 0 ? "" : ", ");
            requires.append(r.value);
        }
    }

    if (r.finish().failed() || requires.error().failed()) {
        return 1;
    }

    io::printf("%s\n", requires.as_str());

    return 0;
}
```

It prints:

```console
numpy>=1.0, requests
```

- Comments between the lines are skipped.
- With `.backslashes` an empty line ends the value. Only an odd number of backslashes at the line's end joins the next
  one, and the last of them is no part of `r.value`.
- A program that passes neither argument never sees this kind.

## Numbers and truth values

`r.int_value()`, `r.uint_value()`, `r.double_value()` and `r.bool_value()` read `r.value`. On an error they give 0 or
false, and the reader keeps the error at the value's place. `r.name` and `r.value` stay as they are, and the next
`next()` gives `END`.

| Value | `int_value` | `double_value` | `bool_value` |
| --- | --- | --- | --- |
| `42` | 42 | 42.0 | `WRONG_TYPE` |
| `1.5` | `INVALID_NUMBER` | 1.5 | `WRONG_TYPE` |
| `1`, `0` | 1, 0 | 1.0, 0.0 | true, false |
| `true`, `yes`, `on` and `false`, `no`, `off`, in any case | `INVALID_NUMBER` | `INVALID_NUMBER` | true and false |
| empty, `+42`, `10k`, `0x10` | `INVALID_NUMBER` | `INVALID_NUMBER` | `WRONG_TYPE` |
| `9223372036854775808` | `OUT_OF_RANGE` | the nearest `double` | `WRONG_TYPE` |

To try one type after another, call [`fmt::parse_int(r.value)`](fmt.md) and its like. They return the `Error` beside the
value, and the reader keeps nothing.

## Repeated names

The reader gives a name or a section as often as it is there. What that means depends on the format:

- In the first program above the last value wins, but only because the program assigns twice.
- systemd's units repeat a name to make a list. A program appends each value.
- `configparser` refuses it. A program that wants that keeps the names in a [`Set`](set.md):

```cove
// repeated.cove
import std::ini { Reader };
import std::io;
import std::set { Set };

int main() {
    ini::Str text = "[server]\nport = 80\nhost = example.org\nport = 8080\n";
    Reader r = Reader::over(text);
    Set<ini::Str> names = {};    // of the current section
    defer names.free();

    while (r.next() != ini::END) {
        if (r.kind == ini::SECTION) {
            names.clear();
            continue;
        }

        bool found, ini::Error e = names.insert(r.name);

        if (e.failed()) {
            return 1;
        }

        if (found) {
            size_t line, _ = text.line_and_column(r.offset());
            io::printf("line %zu: %s is there twice\n", line, r.name);
        }
    }

    return r.finish().failed();
}
```

It prints:

```console
line 4: port is there twice
```

A section that comes back later starts with an empty set here. A program that must see those too keeps the sections'
names in a second set.

## Errors and places

The codes are [std::error](error.md)'s, in the domain `STD`, but for `EINVAL`, which is in `ERRNO`:

| Code | When | Its place |
| --- | --- | --- |
| `INVALID_SYNTAX` | a line that is none of the above | the line's first byte that is no space |
| | something behind a closing quote, or a null byte | that byte |
| | a quote that is never closed | the opening quote |
| `INVALID_ENCODING` | a byte that is not UTF-8, or a UTF-16 byte order mark | that byte |
| `EINVAL` | a wrong text for `.inline_comments`, in a build without asserts | the start of the text |
| `INVALID_NUMBER`, `OUT_OF_RANGE`, `WRONG_TYPE` | a typed read of another text | the value, its opening quote included |

`r.offset()` gives the place as a byte index, and `text.line_and_column(r.offset())` its line and column. Without an
error it is where the last section's name, entry or continuation starts. So a program can also say where a name that it
does not know stands.

Lines are counted at line feeds. A file whose lines end in carriage returns alone is one line.

## Speed

The reader finds the line ends and `=` of 64 bytes at once. On the texts that std is measured with, it reads 1.0 to 8.6
GB a second, 2.9 to 7.7 times as fast as inih, a small C library. [The rationale](../rationale/ini.md) has the table. A
file with a million equal names costs no more than any other of its size, since the reader stores nothing.

## Writing a file

A program appends the lines to a [`string::Builder`](string.md#builder):

```cove
// save.cove
import std::fmt;
import std::io;
import std::string { Builder };

int main() {
    Builder text = {};
    defer text.free();

    text.append("[server]\nhost = ");
    text.append("example.org");
    text.append("\nport = ");
    text.append_uint(8080);
    text.append("\n");

    if (text.error().failed()) {
        return 1;
    }

    io::write(text.as_str());

    return 0;
}
```

Nothing escapes a value here, since INI has no escapes. A value may hold no line break, and none that starts or ends
with a space reads back whole.

## What is left out

- **A lookup by section and name.** It must choose one of two equal names, and each dialect chooses another.
- **A writer,** and changing a file with its comments and order kept.
- **Escapes in values.** No two dialects have the same.
- **Reading from a descriptor.** INI files are small, so `fs::read_file` serves.
- **UTF-16.** The reader refuses it.

[The API reference](../api/std/ini.md) lists every declaration. [The rationale](../rationale/ini.md) says why it is as
it is.
