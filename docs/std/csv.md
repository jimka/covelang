# std::csv

[The standard library](README.md)

`std::csv` reads and writes comma-separated values, as RFC 4180 describes them. It has two parts:

- `csv::Reader` reads a row at a time, from a text in memory or from a file, pipe or socket. It allocates nothing.
- `csv::Writer` writes rows into a [`string::Builder`](string.md#builder), and quotes only where it must.

This program finds two columns by their names in the header, and sums one of them for each row that has a given text in
the other:

```cove
// revenue.cove
import std::csv { Field, Reader };
import std::io;
import std::string { Str };

/**
 * Sums the column `price` over the rows whose column `city` is a given one.
 *
 * Parameters:
 * - `text`: the table, whose first row names its columns.
 * - `city`: the city.
 *
 * Returns:
 * - `double`: the sum; not to be used on failure.
 * - `csv::Error`: what is wrong with the table, or success.
 */
(double, csv::Error) revenue(Str text, Str city) {
    Field fields[16];
    Reader r = Reader::over(text, fields);
    r.next_row();    // the header
    size_t city_column = r.column("city");
    size_t price_column = r.column("price");
    double sum = 0;

    while (r.next_row()) {
        if (r.row[city_column].is(city)) {
            sum += r.double_at(price_column);
        }
    }

    csv::Error e = r.finish();

    if (e.failed()) {
        size_t line, size_t column = r.line_and_column();
        io::printf("line %zu, column %zu: %s\n", line, column, e.message());
    }

    return sum, e;
}

int main() {
    double sum, csv::Error e = revenue("id,city,price\n1,Lund,12.5\n2,\"Malmö, C\",3\n3,Lund,7\n", "Lund");
    io::printf("%g\n", sum);

    _, e = revenue("id,city,price\n1,Lund,12.5\n2,Lund,free\n", "Lund");

    return e.failed() ? 0 : 1;    // the second table is wrong on purpose
}
```

It prints:

```console
19.5
line 3, column 8: invalid number
```

The program has no test after each step. The reader keeps its first error, and `finish()` returns it.

**Call `finish()`.** After an error `next_row()` gives false. So a broken file looks like a short one until the program
asks. `finish()` also reads the rows that are left, which checks them. A program that does not want to read them calls
`error()` instead.

## Rows and fields

`next_row()` reads one row and says whether there was one. `r.row` then holds the row's fields. It is a slice, so
`r.row.len` is their count, and `r.row[i]` is checked in every build.

The fields go into an array that the program owns and gives to the reader. The next `next_row()` writes over them.
`r.row` and its fields are views:

| | A `Field` that the program copied | The text it points at |
| --- | --- | --- |
| `Reader::over` | stays valid | lives as long as the program keeps the text |
| `Reader::from` | is wrong after the next `next_row()` | is in the buffer until the next `next_row()` |

Each `Field` has three parts:

- `raw`: the bytes in the text, without the quotes around them.
- `quoted`: whether the field stood in quotes. Some programs write a missing value as nothing and an empty text as
  `""`, and only this tells the two apart.
- `escaped`: whether `raw` holds a `""`, which means one `"`.

The reader does not treat the first row as a header by itself. A program that has one reads it first, as above.

- `r.column(name)` gives the index of a column by its name. A name that is missing is the error `MISSING_KEY`, and one
  that is there twice is `DUPLICATE_KEY`.
- `r.find_column(name)` gives the index of the first, or `string::NOT_FOUND`. It is for a column that a file may lack.

Both look in the current row, so call them before the next `next_row()`.

## Text and doubled quotes

A `Field` gives its text in three ways, which decode a `""` where there is one:

- `f.is(text)` compares without memory.
- `f.text(&arena)` gives a `Str`. Without a `""` it is `raw` itself, and else a copy in the arena.
- `f.append_to(&builder)` appends it.

`r.text_at(i, &arena)` is `r.row[i].text(&arena)` for a column that a row may lack: that is an error, and no `assert`.

Reading `f.raw` directly is right only for a field that cannot hold a quote, such as a number or a date.

## Numbers

`r.int_at(i)`, `r.uint_at(i)` and `r.double_at(i)` read a field of the current row. They keep an error in the reader and
give 0. `f.as_int()`, `f.as_uint()` and `f.as_double()` return the `Error` beside the value instead, so a program can
try one type after another.

The whole field must be the number:

| Field | `int_at` | `double_at` |
| --- | --- | --- |
| `42`, `"42"` | 42 | 42.0 |
| `1.5` | `INVALID_NUMBER` | 1.5 |
| empty, ` 42`, `+42`, `1,5` | `INVALID_NUMBER` | `INVALID_NUMBER` |
| `9223372036854775808` | `OUT_OF_RANGE` | the nearest `double` |
| `nan`, `inf` | `INVALID_NUMBER` | that value |

A file that leaves numbers out needs a test: `int64_t n = r.row[i].raw.len == 0 ? -1 : r.int_at(i);`. For numbers with
spaces around them, pass `ascii::trim(f.raw)` to [`fmt::parse_int`](fmt.md).

## What the reader accepts

The reader takes all of these without an option:

| In the text | What the reader does |
| --- | --- |
| Rows that end in a line feed, a carriage return or both, also mixed | Each ends the row |
| No line end after the last row | The row counts |
| Empty lines | Skipped |
| A UTF-8 byte order mark at the start | Skipped |
| Spaces around a field | Part of the field |
| A line break or a delimiter in quotes | Part of the field |

A row of one empty field looks like an empty line, so it is written `""`.

Other forms need an argument of `over` or `from`:

| Argument | Default | Meaning |
| --- | --- | --- |
| `.delimiter` | `','` | The byte between fields: any ASCII byte but a quote, a line end or null |
| `.quotes` | `true` | False makes `"` an ordinary byte |
| `.uneven` | `false` | True allows rows of different lengths |
| `.stray_quotes` | `false` | True keeps a `"` inside an unquoted field as data |
| `.columns` | 0 | The number of fields that each row must have; 0 for as many as the first row has |

A file from a spreadsheet in a country with a decimal comma often has `;` between its fields. A tab-separated file
mostly has no quotes: `Reader::over(text, fields, .delimiter = '\t', .quotes = false)`.

A delimiter that is not allowed is a mistake of the program and fails an `assert`. Without asserts, as in a release
build, the reader gives no row, and `r.finish()` returns `INVALID_SYNTAX`.

## Errors and places

The codes are [std::error](error.md)'s, in the domain `STD`:

| Code | When | Its place |
| --- | --- | --- |
| `INVALID_SYNTAX` | a `"` inside an unquoted field, or a byte after a closing quote | that byte |
| `INVALID_SYNTAX` | a `.delimiter` that is not allowed, without asserts | byte 0 |
| `UNEXPECTED_END` | a quote that is never closed | the opening quote |
| `WRONG_COUNT` | a row of another length, or a typed read of a column that the row lacks | the row's start |
| `NO_ROOM` | a row with more fields than the array, or longer than the buffer | the row's start |
| `INVALID_ENCODING` | a UTF-16 byte order mark | byte 0 |
| `MISSING_KEY` | `column` finds no such name | the row's start |
| `DUPLICATE_KEY` | `column` finds the name twice | the second one |
| `INVALID_NUMBER`, `OUT_OF_RANGE` | a typed read of another text | the field's start |

`r.line_and_column()` gives the place as a line and a column in bytes, and `r.offset()` as a byte index. Without an
error both give the start of the current row, so a program can also say where a value that it refuses stands.

Lines are counted at each line feed. A file whose rows end in carriage returns alone is one line.

**Stray quotes.** `5" pipe,2` is an error by default. In `a, "b,c"` the space before the quote makes the field unquoted.
A reader that kept the quote as data would split `b,c` in two and say nothing. With `.stray_quotes = true` both texts
are read, the second as three fields.

**Rows of another length.** A missing delimiter moves every later field of its row. So a row must have as many fields as
the first one. A program that knows its columns passes `.columns = 3`, which checks the first row too. With
`.uneven = true`, test `r.row.len` before `r.row[i]`.

## Files larger than memory

`Reader::from` reads a descriptor through a buffer of the program's. Only the current row is in memory:

```cove
// longest.cove
import std::csv { Field, Reader };
import std::fs;
import std::io;

enum : size_t { BUFFER = 65536 };    // 64 KiB: few system calls, and longer than any row should be

int main(int argc, char **argv) {
    if (argc != 2) {
        io::write_line("usage: longest FILE");

        return 2;
    }

    io::Fd file, fs::Error opened = fs::open(argv[1].to_str(), io::READ);

    if (opened.failed()) {
        io::printf("%s: %s\n", argv[1], opened.message());

        return 1;
    }

    defer (void)file.close();    // it is only read from

    static char buffer[BUFFER];
    Field fields[64];
    Reader r = Reader::from(file, buffer, fields);
    size_t rows = 0;
    size_t longest = 0;

    while (r.next_row()) {
        rows++;

        for (size_t i = 0; i < r.row.len; i++) {
            longest = r.row[i].raw.len > longest ? r.row[i].raw.len : longest;
        }
    }

    csv::Error e = r.finish();

    if (e.failed()) {
        size_t line, _ = r.line_and_column();
        io::printf("%s:%zu: %s\n", argv[1], line, e.message());

        return 1;
    }

    io::printf("%zu rows, the longest field %zu bytes\n", rows, longest);

    return 0;
}
```

- Everything else about the reader is the same, but `r.row` and its texts are valid only until the next `next_row()`.
- A row must fit in the buffer with its line end, or it is `NO_ROOM`. A quote that is never closed makes the rest of the
  file one row, so a large file with one may fail this way. An array that is too small is `NO_ROOM` as well, and then
  `r.columns` is larger than the array.
- The reader borrows the descriptor, and the program closes it. An error of the system is errno's `Error`.
- A program that has the text in memory already uses `Reader::over`, which ran 1.3 to 1.4 times as fast as
  `Reader::from` through 64 KiB on the same texts.

## Any number of columns

A row with more fields than the array is `NO_ROOM`. The reader still counts them, so `r.columns` then says how large the
array must be. A program that must read any text starts with a usual size, and starts again with that one. With
`Reader::from`, test `r.columns` against the array's size first, since a buffer that is too small gives `NO_ROOM` too:

```cove
// widest.cove
import std::csv { Field, Reader };
import std::error;
import std::io;
import std::list { List };
import std::string { Str };

/**
 * Counts the fields of a table's longest row, however many they are.
 *
 * Parameters:
 * - `text`: the table.
 *
 * Returns:
 * - `size_t`: the count; not to be used on failure.
 * - `csv::Error`: what is wrong with the table, `OUT_OF_MEMORY`, or success.
 */
(size_t, csv::Error) count_columns(Str text) {
    List<Field> fields = {};
    defer fields.free();
    size_t room = 4;    // a usual width; only a wider table starts again

    while (true) {
        csv::Error e = fields.resize(room, (Field){});

        if (e.failed()) {
            return 0, e;
        }

        Reader r = Reader::over(text, fields, .uneven = true);
        e = r.finish();

        if (!e.is(error::NO_ROOM, error::STD)) {
            return r.columns, e;
        }

        room = r.columns;
    }
}

int main() {
    size_t columns, csv::Error e = count_columns("a,b\n1,2,3,4,5,6\n");
    io::printf("%zu\n", columns);

    return e.failed();
}
```

It prints:

```console
6
```

## Encodings

The reader does not check that the text is UTF-8. Many files from older programs are in Windows-1252 or Latin-1, and
every byte that the reader looks for means the same there. So `raw` holds whatever the file holds. A program that needs
UTF-8 calls [`utf8::validate(text)`](text.md) before `Reader::over`, or on each field that it reads with `Reader::from`.

UTF-16 is another matter: each of its characters is two bytes. A file that says so with a byte order mark is
`INVALID_ENCODING`.

## Writing

A `Writer` appends rows to a `Builder`. It writes the delimiters, the quotes and the line ends:

```cove
// parts.cove
import std::csv { Writer };
import std::io;
import std::string { Builder, Str };

int main() {
    Builder text = {};
    defer text.free();

    Writer w = Writer::over(&text);
    Str header[] = { "id", "name", "weight" };
    w.write_row(header);

    w.write_int(7);
    w.write_str("pipe, 5\"");
    w.write_double(2.5);
    w.end_row();

    if (w.finish().failed()) {
        return 1;
    }

    io::write(text.as_str());

    return 0;
}
```

It prints:

```console
id,name,weight
7,"pipe, 5""",2.5
```

- A text is quoted when it holds the delimiter, a `"`, a line feed or a carriage return. So are an empty text that is a
  whole row, and a first field that starts with a byte order mark. The reader gives back every text as it was written.
- `.delimiter` chooses the byte between fields: one that a reader takes, and no letter, digit, `+`, `-` or `.`, which a
  number may hold. Another is refused as a row without a field is, below.
- `.crlf = true` ends rows in a carriage return and a line feed, as RFC 4180 says. A line feed alone is the default,
  since every common program reads it.
- The builder keeps the first failure, and `w.finish()` returns it.
- A row without a field, or a `finish()` in the middle of a row, fails an `assert`. Without asserts, as in a release
  build, it fails the builder with `INVALID_SYNTAX`, and `w.finish()` returns that.
- The writer does not compare the lengths of the rows.
- A text that is written may not lie in the writer's own builder, whose memory the write changes. It fails an `assert`,
  or without asserts the builder, with `EINVAL` in `error::ERRNO`.
- The writer keeps no place in the builder. A program that writes a large file can write the builder's text out and
  `clear()` it between two rows. It must test `out.error()` first, since `clear()` forgets a failure.

### Formulas in spreadsheets

A spreadsheet runs a field that starts with `=`, `+`, `-` or `@` as a formula, also when it stands in quotes. A text
that a stranger chose can so become a formula on the machine of whoever opens the file.

The writer writes such a text as it is, since any change would damage it for every other reader. A program whose files
are meant for a spreadsheet puts a `'` in front itself:

```cove
import std::csv { Writer };
import std::string { Builder, Str };

/**
 * Writes a text that no spreadsheet runs as a formula. Another reader sees the `'` in front of it.
 *
 * Parameters:
 * - `w`: the writer.
 * - `text`: the text.
 * - `scratch`: a builder to put the changed text together in; its old text is lost.
 */
void write_for_spreadsheet(Writer *w, Str text, Builder *scratch) {
    Str starts = "=+-@\t\r";    // the first bytes that OWASP warns about

    if (text.len == 0 || starts.find_byte(text[0]) == string::NOT_FOUND) {
        w.write_str(text);

        return;
    }

    scratch.clear();
    scratch.append("'");
    scratch.append(text);
    w.write_str(scratch.as_str());
}
```

## Speed

The reader finds the delimiters, line ends and quotes of 64 bytes at once. On the texts that std is measured with, it
reads 2.2 to 3.3 GB a second, 2.1 to 2.7 times as fast as Rust's crate `csv`. [The rationale](../rationale/csv.md) has
the table.

## What is left out

- Other quote bytes than `"`, and `\"` as an escape. Such files give an error, not wrong fields.
- Guessing the delimiter, comment lines, and trimming spaces.
- Numbers with a decimal comma.
- Rows into structs by the names of their fields.
- A whole table in memory. A program that wants one copies the fields into a [`List`](list.md).

[The API reference](../api/std/csv.md) lists every declaration. [The rationale](../rationale/csv.md) says why it is as
it is.
