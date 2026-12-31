# std::csv — Implementation Plan

## Overview

`std::csv` reads and writes comma-separated values by RFC 4180. `Reader` gives a row at a time, as views into the text, in an array of fields that the caller owns. It allocates nothing. It reads a text in memory, or a file, pipe or socket through a buffer of the caller's. `Writer` writes into a `string::Builder` and quotes only where it must.

The module is one file, `lib/std/csv.cove`. It follows `std::json` ([lib/std/json.cove](../lib/std/json.cove)) wherever CSV has the same question. Its search for separators becomes a small shared module, `std::text::marks`, which `std::json` then uses too, in place of its own.

**Size budget:** `lib/` grows by at most 680 lines of code net, and by at most 2,300 lines in all. `src/` does not change. The estimate is 580.[^budget] If the code passes 680 lines, stop and report.

---

## Architecture Decisions

Decided by the user (2026-12-31): UTF-8 is not checked; a row of another length and a stray `"` are errors by default, each with an option; reading a file or pipe by row is in the first version; spreadsheet formulas are only documented; and `make bench-deps` may download zsv and the test files at pinned versions, and Cargo the crate `csv`. Everything else below is a plan choice and open to change.

### Where it belongs

The precedent is `std::json`'s `Reader` and `Writer`: a value made over a `Str`, a kept first error, `finish()`, fields decoded on request, and a writer over a `Builder`. [.agents/ssot/parsers.md](../.agents/ssot/parsers.md) holds that convention. `std::csv` answers the same questions the same way, and departs only where the table in "Departures from the convention" says so.

Three existing pieces are reused, not copied:

- `fmt::parse_int`, `parse_uint` and `parse_double` read numbers. A CSV field is a whole text, which is what they take.
- `Str::line_and_column` gives the place of an error.
- `io::Fd::read_some` fills the buffer when the input is a file.

### The marks of 64 bytes move to a shared module

The reader needs to know where some bytes stand in the next 64: a bit per byte. `std::json::stop::marks` finds the same for JSON's quotes, backslashes and brackets, but has those bytes built in.

A new module, `std::text::marks`, has two functions that take the bytes to look for:

```cove
uint64_t of(const char *p, char wanted);
uint64_t of_any(const char *p, char a, char b, char c);
```

`std::json::stop` loses `Marks`, `marks` and `_marks_of`, in both of its files. `Reader::_closing_bracket` in `json.cove`, their only caller, calls the new module. `first_stop` and `_stops` stay in `std::json::stop`, since only JSON strings need them. JSON's `skip_unchecked()` became 4 to 7% faster with this change in the prototype.[^json-marks]

### A row at a time, in the caller's array

`next_row()` reads one row. The reader's field `row` then holds a `Slice<const Field>` of exactly that row's length, over the array the caller gave to `over`:

```cove
csv::Field fields[16];
csv::Reader r = csv::Reader::over(text, fields);
r.next_row();                          // the header
size_t price = r.column("price");
double total = 0;

while (r.next_row()) {
    total += r.double_at(price);
}

csv::Error e = r.finish();
```

`row` is a slice, so `r.row[i]` is checked in every build, and `r.row.len` is the number of fields.[^slice-row]

### How a row is read

The reader holds the marks of one block of 64 bytes: `ends`, the delimiters and line ends, and `quotes`. Marks before the place it has reached are cleared.

- An unquoted field ends at the lowest bit of `ends`, or in a later block when there is none.
- A quoted field goes from quote to quote through `quotes` alone. Delimiters and line breaks inside it cost nothing.
- Each field checks that the grammar allows its quotes. This costs one test of a mask.

A search for the next separator from the start of each field, 16 bytes at a time, was the study's prototype. The marks are 1.3 to 2 times as fast on every file but one, a file of long texts, where they are level.[^measured]

### The dialect

One reader accepts all of the following, without options:

| In the text | What the reader does |
|---|---|
| Rows that end in LF, CRLF or a lone CR, also mixed | Each ends the row. |
| No line break after the last row | The row counts. |
| Empty lines | Skipped. A row of one empty field is written `""`. |
| A UTF-8 byte order mark at the start | Skipped. |
| A UTF-16 byte order mark at the start | `INVALID_ENCODING` at byte 0. |
| Spaces around a field | Part of the field, as RFC 4180 says. |
| Other bytes, also null bytes and invalid UTF-8 | Data. |

The CRLF rule needs no code of its own: the CR ends the row, and the LF after it is an empty line, which is skipped.

These are named arguments of `over` and `from`:

| Argument | Default | Meaning |
|---|---|---|
| `delimiter` | `','` | The byte between fields: any ASCII byte but a quote, CR, LF or null. An `assert` checks it. |
| `quotes` | `true` | False makes `"` an ordinary byte, as in most tab-separated files. |
| `uneven` | `false` | True allows rows of different lengths. |
| `stray_quotes` | `false` | True keeps a `"` inside an unquoted field as data. |
| `columns` | `0` | The number of fields that each row must have. 0 means as many as the first row has. |

The quote is always `"`, and the only escape is `""`.[^quote-byte]

### Broken quoting is an error

| Text | Result |
|---|---|
| `5" pipe,2` | `INVALID_SYNTAX` at the `"`. With `stray_quotes`, the fields `5" pipe` and `2`. |
| `a, "b,c"` | `INVALID_SYNTAX` at the first `"`. With `stray_quotes`, the fields `a`, ` "b` and `c"`. |
| `"a"b,c` | `INVALID_SYNTAX` at the `b`, also with `stray_quotes`. |
| `x,"abc` and then the end | `UNEXPECTED_END` at the opening quote, also with `stray_quotes`. |

The second row is why the default is strict: a reader that takes the quote as data splits the field in two and says nothing. The place of an unclosed quote is its start, since the end of the text says nothing about where to look.

### Rows of another length

By default every row must have as many fields as the first. A row with more or fewer fails with a new code, `WRONG_COUNT`, at the row's start. A program that knows its columns passes `.columns = 3`, and then the first row is checked too.

With `.uneven = true`, `row.len` says how many fields a row has. `columns` then holds the longest row so far.

A row with more fields than the array fails with a new code, `NO_ROOM`. The reader still counts its fields, so `r.columns` says how large the array must be. A program that must read any file allocates that many and starts again.

### Columns by name

- `column(name)` searches the current row, which is the header when it was just read. It returns the index. A name that is missing keeps the new error `MISSING_KEY`, and a name that is there twice keeps `DUPLICATE_KEY`. Both give 0, and the loop over the rows then ends at once.
- `find_column(name)` returns the first index, or `string::NOT_FOUND`, and keeps no error. It is for columns that a file may lack.

The reader does not treat the first row as a header by itself.

### Quoted fields are views, decoded on request

`Field` holds `raw`, the bytes between the quotes, and `escaped`, which says whether they hold `""`. It has std::json's three ways to the text:

- `is(text)` compares without memory.
- `append_to(&builder)` decodes into a `Builder`.
- `text(&arena)` gives `raw` itself, or a decoded copy when it is escaped.

`quoted` says whether the field stood in quotes. Some programs write a missing value as nothing and an empty text as `""`, and only this tells them apart.

### Numbers

`Field::as_int()`, `as_uint()` and `as_double()` return a value and an `Error`. `Reader::int_at(i)`, `uint_at(i)`, `double_at(i)` and `text_at(i, &arena)` keep the error and give a zero value, as `std::json`'s `take_` functions do. A column that the row does not have keeps `WRONG_COUNT`.

The whole field must be the number, so an empty field, ` 42`, `+42` and `1,5` are `INVALID_NUMBER`. A program that allows empty fields tests `raw.len` first. A program that allows spaces calls `ascii::trim`.

An error that a typed read keeps does not clear `row`, since the program's loop may still be reading other fields of it. The next `next_row()` gives false.

### The place of an error

`offset()` gives the byte, and `line_and_column()` the line and the column in bytes. After an error both give the error's place. Before one they give the start of the current row, so a program can say where a value it refuses stands.

`line_and_column()` is on the reader, unlike JSON's, because the text that came before is gone when the input is a file. Lines are counted as `Str::line_and_column` counts them, at each LF, so a file that uses lone CRs is one line. The doc comment says so.

### Reading a file by row is in the first version

`Reader::from(source, buffer, fields)` reads from an `io::Fd` through a buffer of the caller's, such as 64 KiB. Everything else about the reader is the same, but the row's views are valid only until the next `next_row()`.

CSV files larger than memory are common, and so are CSV streams in a pipe.[^streaming] It costs about 45 lines of code, because the row is read by the same function:

1. When the bytes in the buffer end inside a row, `_read_row()` says that the row was cut.
2. `_refill()` moves the row's start to the start of the buffer and reads more behind it.
3. `_read_row()` reads the row again from its start.

A row longer than the buffer fails with `NO_ROOM` at the row's start. Reading through 64 KiB ran at 0.7 to 0.8 of the speed of reading the whole file first.

`io::LineReader` does not fit, since it ends a piece at every LF, also inside quotes. Its buffer handling is the model for `_refill()`.

### UTF-8 is not checked

`std::json` rejects invalid UTF-8. `std::csv` does not look. Many CSV files are in Windows-1252 or Latin-1, and every byte that the reader looks for means the same there.[^utf8] The doc comments of `Reader` and `Field` say so, and show `utf8::validate(text)` before `over` for a program that needs UTF-8.

### The writer

`Writer::over(&builder)` writes fields and rows. It takes `delimiter`, and `crlf` for rows that end in CRLF instead of LF.

A text is quoted when it holds the delimiter, a `"`, CR or LF. Two more cases are quoted, so that the reader gives back what was written:

- a row whose only field is empty, which would otherwise be an empty line;
- a first field of the output that starts with a byte order mark.

Numbers are written without that search. The `assert` on the writer's delimiter therefore also refuses letters, digits, `+`, `-` and `.`.

### Formulas in spreadsheets are documented, not changed

A spreadsheet runs a field that starts with `=`, `+`, `-` or `@` as a formula. Quoting does not prevent it. The writer writes such a text as it is, since any change would damage it for every other reader.[^formulas] The writer's doc comment and the guide warn about it, and the guide shows the usual remedy, a `'` in front, as a function of the program's own.

### Error codes

`std::error` gets three codes, named for every parser:

| Code | Name | Text |
|---|---|---|
| 21 | `NO_ROOM` | `"no room for all of it"` |
| 22 | `WRONG_COUNT` | `"a wrong number of values"` |
| 23 | `MISSING_KEY` | `"a missing key"` |

If another branch of the stack has taken 21 to 23, take the next free numbers.

### Departures from the convention

| The convention | `std::csv` | Why |
|---|---|---|
| `next()` returns a kind | `next_row()` returns a `bool` | A row is the only kind. |
| What was read is in the reader's fields | `row`, in the caller's array | A row has many fields. |
| `over()` checks UTF-8 | It does not | CSV files in other encodings are common. |
| `Str::line_and_column(offset)` | `line_and_column()` on the reader | The text may be gone. |
| The whole input is in memory | `from()` reads a descriptor by row | Large files and pipes are common. |

---

## Public API

```cove
// std::error
enum : int32_t { …, NO_ROOM = 21, WRONG_COUNT = 22, MISSING_KEY = 23 };

// std::text::marks: 64 readable bytes at p; the first byte's bit is the lowest
inline uint64_t of(const char *p, char wanted);
inline uint64_t of_any(const char *p, char a, char b, char c);

// std::csv
export { Str, Error, Arena, Builder, Slice, size_t, int64_t, uint64_t };

struct Field {
    Str raw;         // the field as it stands in the text, without its quotes
    bool quoted;     // whether it stood in quotes
    bool escaped;    // whether `raw` holds `""`, each of which means one `"`
}

impl Field {
    bool is(Str text) const;
    Str text(Arena *arena) const;
    void append_to(Builder *out) const;
    (int64_t, Error) as_int() const;
    (uint64_t, Error) as_uint() const;
    (double, Error) as_double() const;
}

struct Reader {
    Slice<const Field> row;    // the fields of the last row; empty before the first and after the last
    size_t columns;            // the fields a row must have; when uneven, the most that one has had
    // private fields: Internal Structure
}

impl Reader {
    static Self over(Str text, Slice<Field> fields, char delimiter = ',', bool quotes = true, bool uneven = false,
                     bool stray_quotes = false, size_t columns = 0);
    static Self from(io::Fd source, Slice<char> buffer, Slice<Field> fields, char delimiter = ',', bool quotes = true,
                     bool uneven = false, bool stray_quotes = false, size_t columns = 0);
    [[discardable]] bool next_row();
    size_t column(Str name);
    size_t find_column(Str name) const;
    int64_t int_at(size_t column);
    uint64_t uint_at(size_t column);
    double double_at(size_t column);
    Str text_at(size_t column, Arena *arena);
    Error error() const;
    size_t offset() const;
    (size_t, size_t) line_and_column() const;
    [[discardable]] Error finish();
}

struct Writer { /* private fields */ }

impl Writer {
    static inline Self over(Builder *out, char delimiter = ',', bool crlf = false);
    void write_str(Str text);
    void write_int(int64_t value);
    void write_uint(uint64_t value);
    void write_double(double value);
    void end_row();
    void write_row(Slice<const Str> texts);    // each text, then end_row()
    Error finish();
}
```

Contracts that the signatures do not show:

- `next_row()` gives false at the end of the text and from the first error on. `row` is then empty.
- `finish()` reads the rows that are left, which checks them, and returns the first error.
- `uneven` and `columns` together fail an `assert`, since they contradict each other.
- `from()` asserts that the buffer holds at least 64 bytes. It borrows the descriptor and never closes it. An error of the system keeps errno's `Error`.
- `double_at()` gives 0 for a number too large, with `OUT_OF_RANGE`. `as_double()` gives infinity, as `fmt::parse_double` does. Both read `nan` and `inf`.
- `text()` and `text_at()` abort when the arena is full, as every `Arena` allocation does. `text()` needs no more than `raw.len` bytes.
- `end_row()` asserts that the row has a field. `Writer::finish()` asserts that the last row was ended.
- `Writer::finish()` returns the builder's error, and the text stays in the builder. A write into a builder that has failed does nothing.
- A text given to the writer may not lie in its builder's memory. The doc comment says so.

---

## Internal Structure

### `std::text::marks`

Three files, as `std::json::stop` has: `marks.cove` passes on `marks/portable.cove`, and `marks.x86_64.cove` stands in for it with SSE2.

- **SSE2:** for each of four 16-byte blocks, the byte compares, or-ed together before one `movemask`, shifted into place.
- **Portable:** `_marks_of` of `lib/std/json/stop/portable.cove`, moved. For each byte wanted, `n = ((x & ~HIGH_BITS) + ~HIGH_BITS) | x` has bit 7 set in each byte that does not match, where `x` is the word xor the wanted byte. `of_any` ands the three before it inverts.

In `_closing_bracket`, `opens` is `marks::of_any(block, '{', '[', '[')` and `closes` is `marks::of_any(block, '}', ']', ']')`.

There is no AVX2 file: it was level on seven of the eight files.[^avx2]

### `Reader`

```cove
struct _Block {
    const char *start;    // the first of the 64 bytes
    uint64_t ends;        // the delimiters and line ends not passed yet
    uint64_t quotes;      // the quotes not passed yet; none when quotes are data
}
```

`Reader`'s private fields, after `row` and `columns`:

| Field | Meaning |
|---|---|
| `Slice<Field> _fields` | the caller's array |
| `const char *_at`, `*_end`, `*_text` | the next row's start, or the place of the error; the end of the bytes in memory; their start |
| `_Block _block` | the marks around `_at` |
| `char _delimiter`, `bool _quotes`, `_uneven`, `_stray` | the arguments |
| `bool _more` | whether the source may have more bytes; false for a text |
| `io::Fd _source`, `Slice<char> _buffer` | the source and its buffer |
| `size_t _dropped`, `_lines` | the bytes and line breaks that have left the buffer |
| `Error _error` | the first error |

`_load` finds the marks of a block. It is exported, with an underscore, because the inline `_read_row` uses it (spec 7.5):

```cove
inline _Block _load(const char *p, const char *end, char delimiter, bool quotes) {
    char last[64];
    const char *from = p;

    if (__builtin_expect(end - p < 64, 0)) {
        memset(last, 0, sizeof(last));
        memcpy(last, p, (size_t)(end - p));
        from = last;
    }

    uint64_t ends = marks::of_any(from, delimiter, '\n', '\r');
    uint64_t quoted = marks::of(from, '"');

    return (_Block){ p, ends, quotes ? quoted : 0 };
}
```

A null byte in the filled-up end matches nothing, since the delimiter is never null.

`_read_row` returns whether the bytes ended before the row did. This version passed 3 million random texts against a reader that goes byte by byte, under ASan and UBSan. Add comments; keep the logic:

```cove
inline bool _read_row() {
    const char *end = self._end;
    const char *p = self._at;
    char delimiter = self._delimiter;
    bool quoting = self._quotes;
    _Block b = self._block;
    Field *fields = self._fields.data;
    size_t room = self._fields.len;
    size_t n = 0;
    self.row.len = 0;

    for (; p < end && (*p == '\n' || *p == '\r'); p++) {}

    if (p - b.start >= 64) {
        b = _load(p, end, delimiter, quoting);
    }

    const char *row = p;

    if (p >= end) {
        self._at = p;
        self._block = b;

        return true;
    }

    b.ends &= ~(uint64_t)0 << (p - b.start);

    while (true) {
        const char *from = p;
        const char *to;
        bool quoted = false;
        bool escaped = false;

        if (__builtin_expect(b.quotes != 0, 0) && *p == '"') {
            quoted = true;
            from = p + 1;
            b.quotes &= b.quotes - 1;

            while (true) {
                while (b.quotes == 0) {
                    if (end - b.start <= 64) {
                        if (self._more) {
                            self._at = row;

                            return true;
                        }

                        return self._fail(error::UNEXPECTED_END, p);
                    }

                    b = _load(b.start + 64, end, delimiter, true);
                }

                const char *q = b.start + __builtin_ctzll(b.quotes);
                b.quotes &= b.quotes - 1;

                if (q + 1 >= end || q[1] != '"') {
                    p = q;
                    break;
                }

                escaped = true;

                if (q + 1 - b.start == 64) {
                    b = _load(q + 1, end, delimiter, true);
                }

                b.quotes &= b.quotes - 1;
            }

            to = p;
            p++;

            if (p - b.start == 64) {
                b = _load(p, end, delimiter, true);
            }

            b.ends &= ~(uint64_t)0 << (p - b.start);

            if (p < end && (b.ends >> (p - b.start) & 1) == 0) {
                return self._fail(error::INVALID_SYNTAX, p);
            }
        } else {
            uint64_t stray = 0;

            while (b.ends == 0 && end - b.start > 64) {
                stray |= b.quotes;
                b = _load(b.start + 64, end, delimiter, quoting);
            }

            p = b.ends != 0 ? b.start + __builtin_ctzll(b.ends) : end;
            uint64_t before = b.ends ^ (b.ends - 1);
            stray |= b.quotes & before;
            b.quotes &= ~before;
            to = p;

            if (__builtin_expect(stray != 0, 0) && !self._stray) {
                return self._fail(error::INVALID_SYNTAX, from + (Str){ from, (size_t)(p - from) }.find_byte('"'));
            }
        }

        if (n < room) {
            fields[n] = (Field){ .raw = { from, (size_t)(to - from) }, .quoted = quoted, .escaped = escaped };
        }

        n++;

        if (p >= end) {
            if (self._more) {
                self._at = row;

                return true;
            }

            break;
        }

        b.ends &= b.ends - 1;
        bool last = *p != delimiter;
        p++;

        if (b.ends == 0 && p - b.start == 64) {
            b = _load(p, end, delimiter, quoting);
        }

        if (last) {
            break;
        }
    }

    if (n != self.columns) {
        if (self.columns != 0 && !self._uneven) {
            return self._fail(error::WRONG_COUNT, row);
        }

        self.columns = n > self.columns ? n : self.columns;
    }

    if (n > room) {
        return self._fail(error::NO_ROOM, row);
    }

    self._at = p;
    self._block = b;
    self.row = (Slice<const Field>){ fields, n };

    return false;
}
```

Three details that are easy to break:

- The test `b.ends == 0 &&` before the reload looks redundant. Without it every field pays for the compare.
- `b.quotes != 0` comes before `*p == '"'`. A quote that is left stands at `p` or later, so `p` is then inside the text.
- `last` is read before `p++`.

`next_row` puts the two together:

```cove
[[discardable]] bool next_row() {
    [[inline]] bool cut = self._read_row();

    while (cut && self._more && self._refill()) {
        cut = self._read_row();
    }

    return self.row.len > 0;
}
```

`_refill` makes room and reads once:

```cove
[[discardable]] bool _refill() {
    size_t kept = (size_t)(self._end - self._at);
    size_t dropped = (size_t)(self._at - self._text);

    if (kept == self._buffer.len) {
        return self._fail(error::NO_ROOM, self._at);
    }

    size_t lines, _ = (Str){ self._text, dropped }.line_and_column(dropped);
    self._lines += lines - 1;
    self._dropped += dropped;
    memmove(self._buffer.data, self._at, kept);
    self._at = self._buffer.data;
    size_t n, Error e = self._from.read_some(self._buffer.slice_from(kept));

    if (e.failed()) {
        self._error = e;
        self._end = self._at;
        self._more = false;

        return false;
    }

    self._more = n != 0;
    self._end = self._at + kept + n;
    self._block = _load(self._at, self._end, self._delimiter, self._quotes);

    return true;
}
```

`_fail(code, p)` is JSON's: cold and not inlined. It keeps the first error and sets `_at = p`. It sets `_end = _at` and `_more = false`, so that every later step ends, and returns false. It does not touch `row`, which `_read_row` has emptied already and a typed read must keep.

`_start()` skips the byte order mark or fails on a UTF-16 one, then loads the first block. `over` calls it. `from` calls `_refill()` until it has 3 bytes or the source ends, and then `_start()`.

The place that `offset()` and `line_and_column()` give is `_at` after an error or when `row` is empty. Otherwise it is `row[0].raw.data`, less 1 when that field is quoted.

### `Field`

`_decode(raw, out)` copies up to and including each `"` that `Str::find_byte` finds, then skips the second one. `is()` walks both texts byte by byte when the field is escaped, and compares with `==` when it is not.

### `Writer`

```cove
struct Writer {
    Builder *_out;      // where the text goes
    size_t _row;        // where the row starts in the text
    char _delimiter;
    bool _crlf;
    bool _open;         // whether the row has a field
}
```

`needs_quotes(text, delimiter)` ors what it finds and tests once at the end:

- **64 bytes and more:** `marks::of_any` and `marks::of` per block, the last block overlapping the one before.
- **8 to 63 bytes:** `fmt::_read_eight` words, the last one overlapping, each tested for the four bytes with the zero-byte test of `portable::_stops`.
- **4 to 7 bytes:** the first 4 and the last 4 in one word.
- **Fewer:** the bytes shifted into a word that starts as all ones.

`write_str` then asks `spare` once for the delimiter and the text. It copies 4 to 16 bytes as two overlapping words of 4 or 8 bytes, which made the writer 5 to 14% faster than two `append` calls. A longer text takes `memcpy`. A text to quote goes to `_quote`, not inlined, which counts the quotes, asks `spare` for the exact size and doubles each quote.

`end_row` writes `""` when nothing was written since `_row`.

---

## Ordered Implementation Steps

Work on a branch from `main`. Each of steps 1 to 5 is one commit with its tests, and the tests are written first, from `## Expected Behaviour`. Run `make PROFILE=release` once at the start.

After every step run the following, called "the usual checks" below:

- `python3 tools/style_check.py lib`
- `build/release/cove fmt --check <each .cove file changed>`
- `python3 tools/docs/gen_api.py --doc-format build/release/cove <each lib module changed>`
- the step's own `make test ONLY=…`

1. **`std::text::marks`.** Create `lib/std/text/marks.cove`, `marks.x86_64.cove` and `marks/portable.cove`, and `tests/std/source/text/marks_test.cove`. Remove `Marks`, `marks` and `_marks_of` from `lib/std/json/stop.x86_64.cove` and `lib/std/json/stop/portable.cove`, and their tests from `tests/std/source/json/stop_test.cove`. Change `_closing_bracket` in `lib/std/json.cove`. Correct the doc comments of `std::json::stop` that name `marks`. Check: `grep -rn 'stop::marks\|_marks_of' lib tests/std` prints nothing, and `make test ONLY='std*'` passes, which includes AArch64 and RISC-V under QEMU.
2. **Error codes.** In `lib/std/error.cove` add the three codes, their texts in `_message` and in the doc comment of `Error::message`. Name `std::csv` in the comments of the codes that it gives. Extend `tests/std/source/error_test.cove`. Check: `make test ONLY='std debug'`.
3. **`Field` and `Reader::over`.** Create `lib/std/csv.cove` with everything of the reader but `from` and `_refill`. `_more` is then always false. Check: the reader tests pass, also under ASan (`## Verification`).
4. **`Reader::from`.** Add `from` and `_refill`. Check: the stream tests pass, also under ASan.
5. **`Writer`.** Check: the writer tests and the round trip pass, also under ASan. Then run `make test ONLY='std*'`.
6. **Benchmark,** as `## Verification` describes. Tune against the target.
7. **Documents,** as `## Documentation Impact` lists, then `make PROFILE=release api-docs`. Check: `make docs`, and `make test ONLY='api*'`.
8. **Records:** `.agents/ssot/csv.md` with its index line, `parsers.md`, `json.md`, `errors.md`, `benchmarks.md`, `ROADMAP.md`, `docs/releases.md`.

The full `make test` and the published rows of `docs/performance/results.md` belong to the coordinator, once at the end of the chain.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Create | `lib/std/csv.cove` |
| Create | `lib/std/text/marks.cove`, `lib/std/text/marks.x86_64.cove`, `lib/std/text/marks/portable.cove` |
| Create | `tests/std/source/csv_test.cove`, `tests/std/source/text/marks_test.cove` |
| Create | `bench/compare/source/csv_test.cove`, `bench/compare/cxx/csv.cpp`, `bench/compare/csv.sha256` |
| Create | `docs/std/csv.md`, `docs/rationale/csv.md`, `.agents/ssot/csv.md` |
| Create, generated | `docs/api/std/csv.md`, `docs/api/std/text/marks.md`, `docs/api/std/text/marks/portable.md` |
| Modify, generated | `docs/api/README.md`, `docs/api/std/error.md`, `docs/api/std/json.md`, `docs/api/std/json/stop.md`, `docs/api/std/json/stop/portable.md` |
| Modify | `lib/std/json.cove`, `lib/std/json/stop.cove`, `lib/std/json/stop.x86_64.cove`, `lib/std/json/stop/portable.cove`, `lib/std/error.cove` |
| Modify | `tests/std/source/json/stop_test.cove`, `tests/std/source/error_test.cove` |
| Modify | `Makefile`, `bench/compare/run.py`, `bench/compare/source/foreign.h`, `bench/compare/rust/Cargo.toml`, `bench/compare/rust/Cargo.lock`, `bench/compare/rust/src/lib.rs`, `bench/CLAUDE.md` |
| Modify | `docs/performance/contenders.md`, `docs/performance/how-it-measures.md` |
| Modify | `docs/std/README.md`, `docs/std/error.md`, `docs/rationale.md`, `mkdocs.yml`, `README.md` |
| Modify | `docs/tour/input-output-and-text.md`, `docs/from-c/text-memory-and-containers.md`, `docs/releases.md` |
| Modify | `ROADMAP.md`, `.agents/ssot/README.md`, `.agents/ssot/parsers.md`, `.agents/ssot/json.md`, `.agents/ssot/errors.md`, `.agents/ssot/benchmarks.md` |

---

## Expected Behaviour

All cases are unit tests in `tests/std/source/csv_test.cove`, unless a heading says otherwise. In the tables, `\n`, `\r` and `\t` are the control characters, and `|` separates the fields of a row.

### Rows

| Text | Rows |
|---|---|
| empty; `\n`; `\r\n\r\n` | none, success |
| `a,b\n1,2\n` | `a\|b`, `1\|2` |
| `a,b\n1,2` | the same |
| `a,b\r\n1,2\r\n` and `a,b\r1,2\r` | the same |
| `a\n\n\nb\n` | `a`, `b` |
| `a,\n` | `a` and an empty field |
| `,` | two empty fields |
| `""\n` | one empty field, `quoted` |
| ` a , b \n` | ` a ` and ` b ` |
| `"a,b","c\nd"\n` | `a,b` and `c\nd` |
| `"say ""hi"""\n` | `raw` is `say ""hi""`, `escaped`; decoded, `say "hi"` |
| `""""\n` | `raw` is `""`; decoded, `"` |
| byte order mark, then `"a",b\n` | `a\|b`, the first `quoted` |
| `a\tb"c\n`, with `.delimiter = '\t', .quotes = false` | `a` and `b"c` |

### Errors

| Text and arguments | Code | Offset | Line and column |
|---|---|---|---|
| `a,b\n5" x,2\n` | `INVALID_SYNTAX` | 5 | 2, 2 |
| the same, `.stray_quotes = true` | success | | |
| `"a"b\n` | `INVALID_SYNTAX` | 3 | 1, 4 |
| `"a" ,b\n` | `INVALID_SYNTAX` | 3 | 1, 4 |
| `a,"b\nc` | `UNEXPECTED_END` | 2 | 1, 3 |
| `a,b\n1\n` | `WRONG_COUNT` | 4 | 2, 1 |
| `a,b\n1,2,3\n` | `WRONG_COUNT` | 4 | 2, 1 |
| the last two, `.uneven = true` | success; `columns` is 2, then 3 | | |
| `a,b\n`, `.columns = 3` | `WRONG_COUNT` | 0 | 1, 1 |
| `a,b,c\n` into an array of 2 | `NO_ROOM`; `columns` is 3 | 0 | 1, 1 |
| `\xFF\xFEa\0` | `INVALID_ENCODING` | 0 | 1, 1 |

After each error `next_row()` gives false again, `row` is empty, and a second `finish()` returns the same error. The rows before the error were given.

### Columns and typed reads

- With the header `id,name,id`: `column("name")` is 1. `column("id")` keeps `DUPLICATE_KEY`, and `find_column("id")` is 0. `column("x")` keeps `MISSING_KEY` at the header's start, and `find_column("x")` is `NOT_FOUND`.
- `column` finds a quoted name that holds `""`.
- `a;b\n1;x\n` with `;`: in the second row `int_at(0)` is 1. `int_at(1)` is 0 and keeps `INVALID_NUMBER` at line 2, column 3. `row[0]` can still be read, and `next_row()` then gives false.
- `int_at(5)` in a row of 2 keeps `WRONG_COUNT` at the row's start.
- `"12"` in quotes reads as 12. An empty field, ` 1` and `+1` are `INVALID_NUMBER`. `9223372036854775808` is `OUT_OF_RANGE` for `int_at`.
- `text_at` gives a view of the text for a plain field, and a decoded copy in the arena for an escaped one.
- Before an error, `offset()` is the start of the current row, its opening quote included.

### Against a reader that goes byte by byte

The test file has a reference reader of about 45 lines that follows the dialect's table one byte at a time. 200,000 random texts of up to 300 bytes, made of `x`, `"`, `,`, `\n` and `\r`, are read by both. Half of them start with up to 130 plain bytes, so that every special byte meets every place in a block. Rows, `raw`, `quoted`, `escaped`, the error's code and its offset must agree, with and without `stray_quotes`.

Each text is copied into an allocation of exactly its size, so that ASan reports a read past its end.

### From a descriptor

- A file of 5,000 rows, a tenth of them with a line break in a quoted field, gives the same rows through buffers of 64 bytes, 1,000 bytes and 64 KiB as in memory. Errors have the same offset, line and column.
- Texts of the random test, written into a pipe, give the same rows.
- A CRLF, a `""` and a byte order mark that are split between two reads are read correctly. The test writes into the pipe one byte at a time from a thread.
- A row longer than the buffer: `NO_ROOM` at the row's start, after the rows before it. A row that fits the buffer exactly, with more text after it, is given when its line break is in the buffer.
- A closed descriptor keeps `EBADF` in errno's domain.

### Writer

| Fields | Text |
|---|---|
| `a`, `b c`, `1` | `a,b c,1\n` |
| `a,b`, `say "hi"`, `x\ny` | `"a,b","say ""hi""","x\ny"\n` |
| one empty field | `""\n` |
| two empty fields | `,\n` |
| `a,b`, with `.delimiter = ';'` | `a,b\n`; the field `a;b` gives `"a;b"\n` |
| `write_int(-5)`, `write_double(0.1)` | `-5,0.1\n` |
| `a`, with `.crlf = true` | `a\r\n` |
| `=1+2` | `=1+2\n`, unchanged |

- The four special bytes are found at every place of texts of 1 to 200 bytes, and no other byte value causes quotes.
- **Round trip:** 20,000 random tables with special bytes, null bytes and byte order marks read back as they were written.
- A builder over a fixed buffer that is too small keeps `OUT_OF_MEMORY`, and `finish()` returns it.

### `std::text::marks`, in `marks_test.cove`

The build's `of` and `of_any`, and the portable ones, equal a loop over the bytes, for random blocks and for each byte value from 0 to 255 next to its neighbours. `stop_test.cove`'s check of `marks` moves here.

---

## Verification

- **Size:** `git diff main -- lib | grep -E '^\+[^+]' | sed 's/^+//' | grep -cvE '^\s*(//.*|/\*\*.*|\*|\* .*|\*/)?$'`, less the same count for the removed lines (`^-[^-]`), is at most 680.
- **While working:** the usual checks, and `make test ONLY='std debug'`. After steps 1 and 5, `make test ONLY='std*'`.
- **ASan:** in `tests/std`, `../../build/release/cove test --filter csv --cflag -fsanitize=address` passes. The same with `--filter marks` and `--filter json`.
- `git diff --stat main -- src` prints nothing.

### The benchmark and its target

`make bench-deps` also fetches, each checked and in a directory named by its commit:

- **zsv** (`https://github.com/liquidaty/zsv.git`, commit `ad23296a86f2b000e5699cb79e1f9d5480f9e9d1`, MIT), a C reader that uses SIMD. `run.py` compiles `src/zsv.c` with `-O3 -DNDEBUG -DZSV_VERSION='"x"' -Iinclude` and the run's flags. It needs `include/zsv.h`, which the Makefile's rule makes from `include/zsv.h.in` by deleting the line `__ZSV_EXTRAS__DEFINE__`.
- **Three files** of rust-csv's `examples/data/bench` at commit `05612e87e6e92910d40d7214b70952b8434fef9b`: `nfl.csv`, `worldcitiespop.csv` and `gtfs-mbta-stop-times.csv`, checked by `bench/compare/csv.sha256`.

The crate `csv` 1.4.0 joins `Cargo.toml`. It is not in cargo's cache, so run `cargo fetch` in `bench/compare/rust` once, with the network. Nothing is vendored.

`csv_test.cove` makes two more texts of about 4 MB each: `mixed`, six columns with a fifth of the rows quoted, and `quoted`, five columns that are all quoted, a tenth of the rows with `""`.

| Work | Std | Against |
|---|---|---|
| Read every row, sum the fields' lengths | `next_row()`, `.uneven = true` | zsv with `ZSV_SCAN_ENGINE_FAST` and a row handler; `csv`'s `read_byte_record` into one `ByteRecord` |
| Sum two columns of numbers in `worldcitiespop.csv` | `double_at` | `csv`, with `parse::<f64>` |
| Read through a 64 KiB buffer | `Reader::from` | std's own `over`, no foreign side |
| Write the rows of each text | `write_row` | `csv`'s `write_byte_record` |

The same-answer test compares the rows and the fields of all sides. It compares the sum of the decoded lengths with the crate's, and the writers' output byte by byte. zsv's lengths are not compared, since its fast engine keeps quotes and `""` in place.

**Target:** at least zsv's speed on every file, and at least 1.5 times the crate's. Writing: at least the crate's speed. The prototype reached:[^measured]

| GB/s | mixed | quoted | numbers | nfl | worldcitiespop | gtfs |
|---|---|---|---|---|---|---|
| the prototype, all checks | 2.75 | 3.20 | 2.35 | 3.56 | 2.29 | 2.50 |
| zsv, fast engine | 2.33 | 2.82 | 1.89 | 2.69 | 1.93 | 2.15 |
| `csv` crate | 1.09 | 1.14 | 0.59 | 1.38 | 0.93 | 1.21 |
| the study's prototype | 1.77 | 2.54 | 1.27 | 1.96 | 1.28 | 1.55 |
| the prototype, through 64 KiB | 2.08 | 2.15 | 1.77 | 2.70 | 1.74 | – |
| writing, the prototype | 1.53 | 2.02 | 1.04 | 2.05 | 1.28 | – |
| writing, `csv` crate | 1.20 | 1.55 | 0.69 | 1.52 | 0.98 | – |

The typed reads were not measured before this plan, so their row has no target. Record it.

If a reading falls below zsv's speed, first compare the row loop with `## Internal Structure`. Then record the figures and the gap in `.agents/ssot/csv.md`, and go on.

---

## Documentation Impact

- **`docs/std/csv.md`,** new. It starts with a whole-file example that reads a header, finds two columns and sums one. Then: rows and fields, text and `""`, numbers and empty fields, errors and places, options with a table, files larger than memory, encodings, any number of columns, writing, tab-separated files, formulas in spreadsheets, and what is left out. It says plainly that a program must call `finish()`, that empty lines are skipped, and that UTF-8 is not checked.
- **`docs/rationale/csv.md`,** new, with a line in `docs/rationale.md`: why a row at a time, strict quoting, equal rows, no UTF-8 check, no change to formulas; what was not chosen.
- **`mkdocs.yml`:** both pages in `nav`. **`docs/std/README.md`:** an index line beside `std::json`'s. **`README.md`:** `std::csv` in the list of modules.
- **`docs/std/error.md`:** the three codes.
- **`docs/tour/input-output-and-text.md`:** a short example. **`docs/from-c/text-memory-and-containers.md`:** a row for `strtok(line, ",")` and `libcsv`.
- **`docs/performance/`:** contenders, and how the inputs are fetched. **`bench/CLAUDE.md`:** the new dependencies.
- **`docs/releases.md`,** under Unreleased: the module and the error codes.
- **`ROADMAP.md`:** `std::csv` is done.
- **`.agents/ssot/csv.md`,** new, with an index line: the user's decisions, this plan's choices, the figures, and gaps. The gaps: lines are counted by LF only; no Neon file, so the portable code is not measured on Arm hardware.
- **`.agents/ssot/parsers.md`:** the departures, and what CSV found: marks of 64 bytes beat a search per field when fields are short, and `std::text::marks` holds them. **`.agents/ssot/json.md`:** `marks` has moved.

`std::text::marks` is not for programs. Its module doc comment says so, as `std::json::stop`'s does, and it gets no guide page. Every function of `lib/` has a `Cost:` section, and every public one an `Example:` that `make test` runs. Write all prose by [WRITING.md](../WRITING.md).

---

## Potential Challenges

- **`row` is a view of the caller's array.** The next `next_row()` overwrites it. The doc comment says so, and says to copy a `Field` that must live longer. With `over` a copied field stays valid as long as the text.
- **`int_at` must be used,** since Cove warns about an unused result. Do not mark it `[[discardable]]`.
- **A source that gives a few bytes at a time.** Each read makes the reader read the cut row again from its start. With a row of 64 KiB that comes byte by byte this is slow. The doc comment of `from` says that a larger buffer does not help there.
- **Shifts.** `<< (p - b.start)` is only defined below 64. Each such shift comes after the reload that guarantees it.
- **Names.** `csv::Writer`, `json::Writer` and `string::Writer` are three types. Import `std::string { Str, Builder, NOT_FOUND }` by list.
- **The plans for TOML and XML** are written side by side with this one and touch `error.cove`, the `Makefile`, `run.py`, `parsers.md`, `mkdocs.yml` and the index pages too. Keep each change to its own lines.

---

## Critical Files

- [lib/std/json.cove](../lib/std/json.cove): the precedent for `Reader`, `Writer`, `_fail`, the doc comments and `_closing_bracket`.
- [lib/std/json/stop/portable.cove](../lib/std/json/stop/portable.cove) and [stop.x86_64.cove](../lib/std/json/stop.x86_64.cove): the code that moves.
- [lib/std/io.cove](../lib/std/io.cove): `LineReader::read_line`, the model for `_refill`, and `Fd::read_some`.
- [lib/std/string.cove](../lib/std/string.cove): `Builder::spare` and `commit`, `Str::line_and_column`.
- [lib/std/error.cove](../lib/std/error.cove), [lib/std/fmt.cove](../lib/std/fmt.cove).
- [tests/std/source/json_test.cove](../tests/std/source/json_test.cove) and [tests/std/source/json/stop_test.cove](../tests/std/source/json/stop_test.cove): the form of the tests.
- [bench/compare/source/json_test.cove](../bench/compare/source/json_test.cove), [bench/compare/cxx/json.cpp](../bench/compare/cxx/json.cpp), [bench/compare/run.py](../bench/compare/run.py).
- [.agents/ssot/parsers.md](../.agents/ssot/parsers.md), [.agents/ssot/json.md](../.agents/ssot/json.md), [docs/conventions.md](../docs/conventions.md).

---

## Non-Goals

- **Other quote bytes, and `\"` as an escape.** Such files give an error, not wrong fields.
- **Guessing the delimiter,** comment lines, and trimming spaces. A program can do each in a line or two.
- **Numbers with a decimal comma.** `1,5` is `INVALID_NUMBER`.
- **Rows into structs by field names.** Cove has no reflection that would carry it.
- **A table in memory.** A program that wants one copies fields into a `List`.
- **A writer without quotes** for tab-separated files. Programs that read them accept quoted fields, and a field with a tab could not be written.
- **Converting other encodings.** UTF-16 is recognised by its byte order mark and refused.
- **Reading on several threads.**

---

## Notes

[^budget]: Counted from the prototype, not guessed. Its `csv.cove` has the whole API and 506 code lines after `cove fmt`. Writing its one-line functions out, the asserts and the byte order mark in the writer add about 40. `std::text::marks` needs about 70, `error.cove` 6, and `std::json` loses about 43. That makes 580, and the budget leaves 100 for what the prototype did not meet. `std::json` has 3.3 lines in all for each line of code, which gives the second limit.

[^json-marks]: `skip_unchecked()` over every member of the root object, in GB/s, before and after: twitter.json 7.8 and 8.3, citm_catalog.json 7.6 and 7.9, canada.json 7.3 and 7.8. Leaving `std::json` as it is would keep two copies of the same code.

[^slice-row]: The study gave the array to each call and returned a count. A C array is not checked when it is indexed by a value known only at run time, such as a column found by name, so `fields[price]` could read past it. A count that is larger than the array would also have to be tested by every program. A reader that allocates the array itself would need an allocator and a `free`.

[^measured]: Ryzen 9 7900, clang 20, `-O3`, default flags, the best of 200 to 400 passes, 2026-12-31. `numbers` is a generated file of 80,000 rows of eight short numbers. On a file of texts of 100 to 400 bytes the prototype read 10.7 GB/s, the study's 10.7, zsv 7.2 and the crate 2.1. zsv copies its input into a buffer of its own, as its interface asks. The prototype is in `plan-std-csv/p15` of the planning session's scratch directory, which may be gone.

[^avx2]: With `x86-64-v3`, 32-byte steps gave between 0.98 and 1.05 of SSE2's speed on seven files, and 1.28 on the one of long texts. The portable code ran at 0.56 to 0.78 of SSE2's speed on the seven, and at 0.31 on the long texts. It stayed above the crate everywhere.

[^quote-byte]: Go's reader fixes the quote as well. A quote of the program's choice would need a byte in each `Field`, since decoding must know it. Files that use `'` or `\"` are rare next to those without quotes at all.

[^streaming]: The alternative was to leave it out and add it later, which the API would allow. A program could then map a large file into memory with `std::posix::mman` and use `over`, but not read a pipe. A row that is cut could also be continued instead of read again, but every step of the row loop would then need a state to continue from. Reading it again costs at most one row per buffer.

[^utf8]: Rust's `csv` offers both, `ByteRecord` and `StringRecord`. Go does not check either. Checking by default would make the common files from older Excel versions fail for programs that only read the numbers. Checking costs a call of `utf8::validate`, which the program can make itself.

[^formulas]: OWASP's advice is a `'` in front of such a field. Python's, Go's and Rust's writers do nothing. An option was considered and left out: it would also change a phone number such as `+4670…`, and a program that turns it on has written data that no longer reads back.

## Implementation Notes

Size: `lib/` grows by 554 code lines net and 1,949 lines in all, within the limits of 680 and 2,300. `src/` is unchanged.

What differs from the plan, each a small choice and no user decision:

- **The writer's state.** The plan kept the row's start in the builder (`_row`). `Writer` keeps `_blank` instead, whether its row has one empty text. So a program can clear the builder between rows, and write a file of any length.
- **The line and column of what left the buffer.** The plan kept `_lines` alone. `Reader` keeps `_line` and `_column`, since a row can start in the middle of a line: after a lone carriage return, or behind a byte order mark.
- **Places.** `DUPLICATE_KEY` is at the second column. The error of a typed read is at the field's start, its opening quote included.
- **`write_str` asserts** that its text does not lie in the builder's memory. The plan only documented it.
- **Byte order marks.** The writer quotes a first field that starts with UTF-16's mark too, since the reader refuses one.
- **Names.** `_source` and `_begin`, where the plan also wrote `_from` and `_start`. `Field::_start` is where a field starts.
- **Tests.** The splits between reads are tested with a `SOCK_SEQPACKET` socket pair, a packet a byte, instead of a thread that writes into a pipe. Each read then ends where the test says. The random texts through a descriptor are 20,000.
- **Benchmark.** `cxx/csv.cpp` includes `zsv.h` inside `extern "C"` with `restrict` defined, since the header is C alone.

`docs/performance/results.md` is unchanged. Its CSV rows come with the coordinator's full run of `make bench-compare` at the end of the chain. The figures of the CSV works alone are in `.agents/ssot/csv.md`; every target is met.
