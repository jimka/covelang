# std::ini — Implementation Plan

## Overview

`std::ini` reads INI files: sections in brackets, and `name = value` lines. `Reader` steps through a text in memory and gives each section and each entry as views into it. It allocates nothing. There is no tree, no lookup and no writer in this version.

The module is one file, `lib/std/ini.cove`. It follows `std::csv` ([lib/std/csv.cove](../lib/std/csv.cove)) and finds its line ends with the shared [std::text::marks](../lib/std/text/marks.cove). INI has no standard, so the reader has a strict default dialect, and one argument for each thing that some real dialect needs beyond it.

**Size budget:** `lib/` grows by at most 400 lines of code net, and by at most 1,400 lines in all. `src/` does not change. The estimate is 345 and 1,200.[^budget] If the code passes 400 lines, stop and report.

---

## Architecture Decisions

Decided by the user: the settled core of the parser convention ([.agents/ssot/parsers.md](../.agents/ssot/parsers.md)); that `std::ini` is a small reader built in Cove; performance first, memory second. The user also accepted these recommendations on 2026-12-31: `;` and `#` behind a value are data by default; a deeper-indented line is an error by default; UTF-8 is checked by default; this version has no lookup and no writer; and `make bench-deps` may download inih and the two test files at pinned commits. Everything else below is a plan choice.

### Where it belongs

The precedent is `std::csv`'s `Reader` ([lib/std/csv.cove](../lib/std/csv.cove)): a value made over a `Str` by `over`, options as named arguments, a kept first error, `finish()`, and typed reads that keep their error. `next()` returns a `Kind`, as `json::Reader` and `xml::Reader` do.

These existing pieces are used as they are:

- `marks::of` and `marks::of_any` find line ends and `=` in 64 bytes.
- `scan::find_stop` finds a comment behind a value.
- `fmt::parse_int`, `parse_uint` and `parse_double` read numbers.
- `utf8::validate` checks the encoding, and `Str::line_and_column` gives an error's line.

### One loop over sections and entries

`next()` gives `SECTION`, `ENTRY`, `CONTINUATION` or `END`. The reader keeps the current section's name in `section`, so a program that fills a struct needs one loop and no nesting:

```cove
ini::Reader r = ini::Reader::over(text);

while (r.next() != ini::END) {
    if (r.kind == ini::SECTION) {
        continue;
    }

    if (r.section == "server" && r.name == "host") {
        settings.host = r.value;
    } else if (r.section == "server" && r.name == "port") {
        settings.port = r.uint_value();
    } else {
        size_t line, _ = text.line_and_column(r.offset());
        io::printf("line %zu: unknown setting %s\n", line, r.name);
    }
}

ini::Error e = r.finish();
```

A program that walks every section starts something new at each `SECTION`. It sees an empty section, and two sections of the same name, such as WireGuard's `[Peer]`:

```cove
while (r.next() != ini::END) {
    if (r.kind == ini::SECTION) {
        start_group(r.section);
    } else {
        add_entry(r.name, r.value);
    }
}
```

Both programs were written and compiled against the prototype.

### Values are plain texts

`name`, `value` and `section` are `Str` views without the spaces and tabs around them. Nothing in this dialect needs decoding. So there is no `raw`, no `escaped`, and no `is`, `text` or `append_to`: the program writes `r.value == "red"`. The views live as long as the text.

### The default dialect

| In the text | What the reader does |
|---|---|
| `[name]` | A section. Its name runs to the last `]` of the line, which must end the line. |
| `name = value` | An entry. The name ends at the first `=`. |
| A line whose first byte after spaces is `;` or `#` | A comment, skipped. |
| `;` or `#` later in a line | Data. |
| `:` | Data, also in a name. |
| Quotes and backslashes | Data. |
| Spaces and tabs around a section's name, a name or a value | Dropped. |
| Entries before the first section | Given, with `section` empty. `[]` is an error, so an empty `section` always means this. |
| `name =` | An entry with an empty value. |
| `name` alone, `= value`, `[]`, `[name` | `INVALID_SYNTAX` |
| A line indented deeper than the entry before it | `INVALID_SYNTAX`; see below. |
| Repeated names and sections | Each is given. The program decides. |
| Upper and lower case | Different, everywhere. |
| Lines that end in LF, CRLF or a lone CR, also mixed | Each ends the line. |
| No line end after the last line | The line counts. |
| A UTF-8 byte order mark at the start | Skipped. |
| Text that is not UTF-8 | `INVALID_ENCODING` at the first wrong byte, before any step. |
| A null byte | `INVALID_SYNTAX`, also in a comment. This finds UTF-16 without a mark. |

Read this way, the default reads all `.desktop`, `.editorconfig`, git and SDL files on the planning machine, and 440 of 441 systemd units.[^survey]

### Options for the dialects that need more

These are named arguments of `over`. All are off by default but `utf8`:

| Argument | Meaning |
|---|---|
| `inline_comments` | `;` or `#` after a space or tab, or at the start of a value, starts a comment. |
| `quotes` | A value that starts with `"` or `'` ends at the next one, and the pair is dropped. Comment characters inside it are data. |
| `colons` | `:` separates a name from its value too, whichever comes first. |
| `bare_names` | A name may stand alone. `bare` is then set, which tells `name` from `name =`. |
| `indented` | A line indented deeper than the entry before it goes on with that entry's value. |
| `backslashes` | A value whose line ends in `\` goes on in the next line. |
| `utf8` | True by default. False takes any bytes, as `std::csv` does. A UTF-16 byte order mark is still `INVALID_ENCODING`. |

The guide has this table of what to pass:[^dialects]

| Files | Arguments |
|---|---|
| Desktop Entry, EditorConfig, WireGuard | none |
| systemd units | `.backslashes` |
| Python's `configparser`, `setup.cfg`, `tox.ini` | `.colons`, `.indented`; `.bare_names` for `allow_no_value` |
| `GetPrivateProfileString` | `.quotes` |
| `php.ini` | `.inline_comments`, `.quotes` |
| `my.cnf` | `.inline_comments`, `.quotes`, `.bare_names` |
| inih's defaults | `.colons`, `.inline_comments`, `.indented` |

Git's own files read with `.inline_comments`, `.quotes`, `.bare_names` and `.backslashes`, but git also has escapes, quotes inside a value and comments without a space before them. The guide says that a program should ask `git config` instead.

### A deeper-indented line is an error, not a guess

In `setup.cfg` this is one entry with two values:

```text
install_requires =
    numpy>=1.0
```

In a file that is only laid out loosely, the second line is an entry of its own. A reader that does not know gives a name `numpy>` and says nothing. So by default the reader fails at the `n` of `numpy`, and `.indented = true` reads the line as a continuation.

The rule is `configparser`'s: the line's count of leading spaces and tabs is larger than that of the last entry. A section header forgets the last entry, so entries may be indented below their header, as git writes them. Comments and empty lines change nothing.

| Text | Default | `.indented = true` |
|---|---|---|
| `a=1\n  b=2` | error at the `b` | `a` is `1`, then a continuation `b=2` |
| `  a=1\n  b=2` | two entries | two entries |
| `[s]\n  a=1` | an entry in `s` | the same |
| `  a=1\nb=2` | two entries | two entries |

### Continuations are steps

A value in several lines is not one view, and joining it would need memory. So each further line is a step of the kind `CONTINUATION`, with `name` unchanged and the line in `value`. The program joins them as its format says: `configparser` with a line break, systemd with a space, git with nothing. A program that passes neither `indented` nor `backslashes` never sees this kind.

With `backslashes`, comment lines between the lines are skipped, as systemd does, and an empty line ends the value. Only an odd number of `\` at the end counts. The last one is not part of `value`.

### Quotes without escapes

With `quotes`, `\` inside quotes is data, as Windows has it: `"C:\dir\"` is `C:\dir\`. After the closing quote only spaces may follow, or a comment with `inline_comments`. Anything else is `INVALID_SYNTAX` at that byte, and so `"a\"b"` is an error, not a wrong value. A value without its closing quote is `INVALID_SYNTAX` at the opening one.

### Typed reads

`int_value()`, `uint_value()`, `double_value()` and `bool_value()` read `value`, keep an error at the value's place, and give 0 or false. An error leaves `name` and `value` readable, and the next `next()` gives `END`. There are no functions that return a value and an `Error`, since `value` is a `Str`: `fmt::parse_int(r.value)` does that.

`bool_value()` takes `true`, `yes`, `on` and `1`, and `false`, `no`, `off` and `0`, in any case. Those are the words that `configparser`, git and systemd share. Any other text is `WRONG_TYPE`, and a number that does not parse is `INVALID_NUMBER` or `OUT_OF_RANGE`.

### Places

`offset()` is the error's byte after an error. Before one it is where the current section's name, the entry's name or the continuation starts, its opening quote included. `text.line_and_column(r.offset())` turns it into a line and a column.

### Hostile input

The reader stores nothing, so a file with a million equal names costs what any file of its size costs. Each byte is looked at a fixed number of times. There is no limit to configure.

### No error code is new

The reader gives `INVALID_ENCODING`, `INVALID_SYNTAX`, `INVALID_NUMBER`, `OUT_OF_RANGE` and `WRONG_TYPE`. In `error.cove` only the comment of `WRONG_TYPE` changes, which names the modules.

### `std::ini` or `std::toml`

The guide says: for a program's own new configuration file, use `std::toml`. It has types, arrays, nesting and dates, one standard, and it finds a repeated key. `std::ini` is for files that already exist in the format, or that other programs also read.

### Departures from the convention

None from the settled core. The rule about loops over nested values does not apply: `section` takes the place of a nested loop.

From the rest of the convention, which is open, one: no `raw`, `escaped`, `is`, `text` or `append_to`, since no value needs decoding.

---

## Public API

```cove
export { Str, Error, size_t, int64_t, uint64_t };

enum Kind : uint8_t {
    END,             // the end of the text, or a failure
    SECTION,         // a section's header; `section` is its name
    ENTRY,           // a name and its value
    CONTINUATION,    // a further line of the last entry's value
}

struct Reader {
    Str section;    // the current section's name; empty before the first header
    Str name;       // the entry's name, also at its continuations; else empty
    Str value;      // the value, or this line of it; else empty
    Kind kind;      // what was read last
    bool quoted;    // whether the value stood in quotes
    bool bare;      // whether the name stood alone, without a `=`
    // private fields: Internal Structure
}

impl Reader {
    static Self over(Str text, bool inline_comments = false, bool quotes = false, bool colons = false,
                     bool bare_names = false, bool indented = false, bool backslashes = false, bool utf8 = true);
    [[discardable]] Kind next();
    int64_t int_value();
    uint64_t uint_value();
    double double_value();
    bool bool_value();
    Error error() const;
    size_t offset() const;
    [[discardable]] Error finish();
}
```

Contracts that the signatures do not show:

- `next()` gives `END` at the end of the text and from the first error on. `name` and `value` are then empty, and `section` stays.
- `finish()` reads the rest of the text, which checks it, and returns the first error.
- A typed read of a bare name, of a section or after `END` fails as an empty text does. Its place is `offset()`.
- `double_value()` gives 0 on every error, also for a number too large. It reads `nan` and `inf`.

---

## Internal Structure

A prototype with this whole API agreed with a reader that goes byte by byte on 1.65 million random texts, under ASan and UBSan, with all options at random. Keep its logic and add comments.

`Reader`'s private fields, after `bare`, 128 bytes in all:

| Field | Meaning |
|---|---|
| `bool _inline_comments`, `_quotes`, `_colons`, `_bare_names`, `_indented`, `_backslashes` | the arguments |
| `bool _joined` | whether the last value ended in a `\` that joins the next line |
| `size_t _indent` | the last entry's indentation; `NO_ENTRY`, which is `SIZE_MAX`, when no entry can go on |
| `const char *_at`, `*_end`, `*_text` | the next line's start, or the place of the error; the text's end, after an error `_at`; its start |
| `_Block _block` | the marks around `_at` |
| `Error _error` | the first error |

`_Block` is `{ const char *start; uint64_t ends; uint64_t equals; }`. `_load(p, end, colons)` fills it as `std::csv`'s `_load` does: `ends` is `marks::of_any(from, '\n', '\r', '\0')`, and `equals` is `marks::of(from, '=')`, or-ed with that of `':'` when `colons` is set. The end of the text is filled up with null bytes, so its first one marks the end.

`_line_end(b, end, colons)` loads blocks until `ends` has a bit, and returns the place and the block. The step and what it calls on the hot path:

```cove
    [[discardable]] Kind next() {
        const char *end = self._end;
        const char *p = self._at;
        bool colons = self._colons;
        _Block b = { self._block.start, self._block.ends, self._block.equals };
        const char *line;

        while (true) {
            line = p;
            p = _skip_blanks(p, end);

            if (p - b.start >= 64) {
                b = _load(p, end, colons);
            }

            if (p >= end) {
                self._at = p;
                self._block = b;

                return self._clear(END);
            }

            uint64_t from = ~(uint64_t)0 << (p - b.start);
            b.ends &= from;
            b.equals &= from;

            if (*p != ';' && *p != '#') {
                if (*p != '\n' && *p != '\r') {
                    break;
                }

                if (self._joined && !(*p == '\n' && p[-1] == '\r')) {
                    self._joined = false;
                }

                p++;
                continue;
            }

            [[inline]] p, b = _line_end(b, end, colons);

            if (p < end && *p++ == '\0') {
                return self._refuse(error::INVALID_SYNTAX, p - 1);
            }
        }

        self._block = b;
        const char *name = p;
        size_t indent = (size_t)(p - line);

        if (__builtin_expect(self._joined || indent > self._indent, 0)) {
            return self._continue(p);
        }

        if (*p == '[') {
            return self._header(p);
        }

        self._indent = indent;

        while ((b.ends | b.equals) == 0 && end - b.start > 64) {
            b = _load(b.start + 64, end, colons);
        }

        uint64_t found = b.ends | b.equals;
        p = found != 0 ? b.start + __builtin_ctzll(found) : end;

        if (p >= end || (b.ends & found & -found) != 0) {
            self._block = b;

            return self._bare(name, p);
        }

        if (p == name) {
            return self._refuse(error::INVALID_SYNTAX, p);
        }

        self.name = _trimmed(name, p);
        self.bare = false;

        [[inline]] return self._read_value(p + 1, b, ENTRY);
    }
    [[discardable]] inline Kind _read_value(const char *p, _Block b, Kind kind) {
        const char *end = self._end;
        const char *q;
        [[inline]] q, b = _line_end(b, end, self._colons);

        if (q < end && *q == '\0') {
            return self._refuse(error::INVALID_SYNTAX, q);
        }

        p = _skip_blanks(p, q);
        self.value = _trimmed(p, q);
        self.quoted = false;
        self.kind = kind;
        self._at = q + (q < end);
        self._block = b;

        if (__builtin_expect(self._inline_comments | self._quotes | self._backslashes, 0)) {
            return self._refine(p, q);
        }

        return kind;
    }
    [[discardable, gnu::noinline]] Kind _refine(const char *p, const char *q) {
        if (self._quotes && p < q && (*p == '"' || *p == '\'')) {
            return self._unquote(p, q);
        }

        const char *last = self._inline_comments ? comment_start(p, q) : q;

        if (self._backslashes && last == q) {
            const char *slash = q;

            while (slash > p && slash[-1] == '\\') {
                slash--;
            }

            self._joined = (q - slash) % 2 == 1;
            last -= self._joined;
        }

        self.value = _trimmed(p, last);

        return self.kind;
    }
```

Details that are easy to break:

- **The block is loaded field by field.** `_Block b = self._block;` compiles to one 16-byte load of two values that were stored one at a time, and the processor must wait for the stores. The three fields in braces made the reader 1.4 times as fast on `settings` and 1.7 on `short`. The comment must say why.
- **The functions that are not inlined take no `_Block`.** They read `self._block`, which is why it is stored before each such call. A `_Block` as their argument would lie in memory on the hot path.
- **The line feed of a CRLF is an empty line,** which the loop skips. It must not clear `_joined`, hence the test of `p[-1]`. `_joined` is only true after a line, so `p[-1]` exists.
- **A null byte comes before a missing `=`.** `_bare` tests for it first, and gives its place.
- **`from` is a shift below 64,** since the load above it guarantees that `p` lies in the block.

`next()` is longer than the conventions like. It is one function so that the place and the marks stay in registers, as `csv::Reader::_read_row` is, and its comment says so.

The other functions:

- `_unquote(p, q)`: `Str::find_byte` finds the closing quote in the line `p` to `q`. It skips blanks behind it, and accepts the line's end or, with `inline_comments`, a `;` or `#`.
- `_header(p)`: finds the line's end and a null byte, cuts a comment with `inline_comments`, and requires the last byte to be `]` and the trimmed name not to be empty. It sets `_indent = NO_ENTRY`. An error is placed at the `[`.
- `_bare(name, q)`: `INVALID_SYNTAX` at the name without `bare_names`. Else it cuts a comment with `inline_comments`, and sets `bare`.
- `_continue(p)`: `INVALID_SYNTAX` at `p` unless `_joined` or `_indented`. Else it clears `_joined` and `bare`, and reads the line with `_read_value(p, self._block, CONTINUATION)`.
- `comment_start(p, end)`: the first `;` or `#` that stands at `p` or after a space or tab, by `scan::find_stop`.
- `_fail(code, p)`: keeps the first error and its place, and sets `_end = _at`. It leaves `name` and `value` alone, for typed reads. `_refuse(code, p)` calls it, clears the step's fields and returns `END`. Both are cold and not inlined.
- `_keep(e)`: `_fail` at the value's start, its opening quote included. For a bare name or no entry, whose `value` is no part of the text, at `offset()`.
- `over`: with `utf8`, an error at the end of the prefix that `utf8::validate` returns. Without it, one at byte 0 for a UTF-16 byte order mark.

---

## Ordered Implementation Steps

Work on a branch from `main`. Steps 1 to 3 are one commit each with their tests, and the tests are written first, from `## Expected Behaviour`. Run `make PROFILE=release` once at the start.

After each of steps 1 to 3 run the following, called "the usual checks" below:

- `python3 tools/style_check.py lib`
- `build/release/cove fmt --check <each .cove file changed>`
- `python3 tools/docs/gen_api.py --doc-format build/release/cove lib/std/ini.cove`
- `make test ONLY='std debug'`

1. **The default dialect.** Create `lib/std/ini.cove` with `Kind`, `Reader`, `over(text)` with `utf8` alone, `next`, `error`, `offset` and `finish`. A deeper-indented line and a bare name are always errors. Check: the usual checks, and the tests under ASan (`## Verification`).
2. **The options.** Add the other six arguments, `_refine`, `_unquote`, `_continue` and `comment_start`, and the random test against the reader that goes byte by byte. Check: as step 1.
3. **Typed reads.** Add the four functions, and name `std::ini` in `WRONG_TYPE`'s comment in `lib/std/error.cove`. Check: as step 1, then `make test ONLY='std*'`, which includes AArch64 and RISC-V under QEMU.
4. **Benchmark,** as `## Verification` describes. Check: `make bench-deps`, then the INI works alone.
5. **Documents,** as `## Documentation Impact` lists, then `make PROFILE=release api-docs`. Check: `make docs`, and `make test ONLY='api*'`.
6. **Records:** `.agents/ssot/ini.md` with its index line, `parsers.md`, `benchmarks.md`, `ROADMAP.md`, `docs/releases.md`.

The full `make test` and the published rows of `docs/performance/results.md` belong to the coordinator, once at the end of the chain. `make test-checked` is not needed, since `src/` does not change.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Create | `lib/std/ini.cove` |
| Create | `tests/std/source/ini_test.cove` |
| Create | `bench/compare/source/ini_test.cove`, `bench/compare/cxx/ini.cpp`, `bench/compare/ini.sha256` |
| Create | `docs/std/ini.md`, `docs/rationale/ini.md`, `.agents/ssot/ini.md` |
| Create, generated | `docs/api/std/ini.md` |
| Modify, generated | `docs/api/README.md`, `docs/api/std/error.md` |
| Modify | `lib/std/error.cove` (one comment) |
| Modify | `Makefile`, `bench/compare/run.py`, `bench/compare/source/foreign.h`, `bench/CLAUDE.md` |
| Modify | `docs/performance.md`, `docs/performance/contenders.md`, `docs/performance/how-it-measures.md` |
| Modify | `README.md`, `mkdocs.yml`, `docs/std/README.md`, `docs/std/error.md`, `docs/rationale.md`, `docs/releases.md` |
| Modify | `docs/tour/input-output-and-text.md`, `docs/tour/tests-and-benchmarks.md`, `docs/from-c/text-memory-and-containers.md` |
| Modify | `ROADMAP.md`, `.agents/ssot/README.md`, `.agents/ssot/parsers.md`, `.agents/ssot/benchmarks.md` |

---

## Expected Behaviour

All cases are unit tests in `tests/std/source/ini_test.cove`. In the tables `\n`, `\r`, `\t` and `\0` are control characters, and `[s] a=1` stands for a section step `s` and then an entry.

### Texts that are read

| Text | Arguments | Steps |
|---|---|---|
| empty; `\n`; `; x`; ` # x\r\n` | | none |
| `a=1\n[s]\nb = 2` | | `a=1` with an empty `section`, `[s]`, `b=2` |
| `[ s ]\n\n[s]` | | `[s]`, `[s]` |
| `[remote "x"]`, `[a]b]` | | sections `remote "x"` and `a]b` |
| `\ta b \t=\t c d \t` | | name `a b`, value `c d` |
| `a=\nb==c` | | `a` empty and not `bare`, `b` is `=c` |
| `a=1\r\nb=2\rc=3\n` | | three entries |
| byte order mark, then `a=1` | | `a=1` at offset 3 |
| `a=x ;y`, `a=x #y`, `u=http://h/#f` | | the values as they stand |
| `a=x ;y`, `a=x;y`, `a=;y`, `[s] ; y` | `.inline_comments` | `x`; `x;y`; empty; section `s` |
| `a="x ; y" ; z` | both of `.inline_comments`, `.quotes` | `x ; y`, `quoted` |
| `a="C:\d\"`, `a='x'`, `a=""` | `.quotes` | `C:\d\`; `x`; empty, all `quoted` |
| `a="x"` | | `"x"` with its quotes, not `quoted` |
| `a:1=2` | | name `a:1`; with `.colons` name `a`, value `1=2` |
| `a\nb ; x\nc=` | `.bare_names`, `.inline_comments` | `a` and `b` are `bare`, `c` is not |
| `a=\n  x>=1\n\n  # c\n  y\nb=2` | `.indented` | `a` empty, continuations `x>=1` and `y`, `b=2` |
| `a=x \\\n; c\n y\n` (one `\` at the end) | `.backslashes` | `a` is `x`, continuation `y` |
| the same with `\r\n` | `.backslashes` | the same |
| `a=x\\\\\nb=1` (two `\`) | `.backslashes` | `a` is `x\\`, `b=1` |
| `a=x\\\n\nb=1` | `.backslashes` | `a` is `x`, `b=1` |
| `a=\xE5` | `.utf8 = false` | one byte |

The table of "A deeper-indented line is an error, not a guess" is part of the test.

### Errors

| Text | Arguments | Code | Offset |
|---|---|---|---|
| `a=1\nb\n` | | `INVALID_SYNTAX` | 4 |
| `a=1\n =2` | | `INVALID_SYNTAX` | 5 |
| `=1` | | `INVALID_SYNTAX` | 0 |
| `[s`, `[]`, `[ ]`, `[s] x`, `[` | | `INVALID_SYNTAX` | 0 |
| `a=1\n  b=2` | | `INVALID_SYNTAX` | 6 |
| `a="x` and `a="x\n"` | `.quotes` | `INVALID_SYNTAX` | 2 |
| `a="x" y` | `.quotes` | `INVALID_SYNTAX` | 6 |
| `a="x\"y"` | `.quotes` | `INVALID_SYNTAX` | 6 |
| `a\0=1`, `a=\0`, `#\0`, `[\0]` | | `INVALID_SYNTAX` | the null byte |
| `a=1\nb=\xE5` | | `INVALID_ENCODING`, before any step | 6 |
| `\xFF\xFEa\0` | with and without `.utf8 = false` | `INVALID_ENCODING` | 0 |

After each error `next()` gives `END` again, and a second `finish()` returns the same error at the same place. Each text of both tables is run three ways: by steps, by steps with typed reads left out, and by `finish()` alone.

### Typed reads

- `8080` reads as 8080 by all three number functions. ` 1` cannot occur. An empty value, `+1`, `10k` and `0x10` are `INVALID_NUMBER`, and `9223372036854775808` is `OUT_OF_RANGE` for `int_value()`.
- `bool_value()` takes each of the eight words, also as `Yes` and `TRUE`. `maybe` and an empty value are `WRONG_TYPE`.
- `[a]\ny = maybe\nz=1`: `bool_value()` is false, `offset()` is 8, `value` is still `maybe`, and the next step is `END`.
- `y = "maybe"` with `.quotes`: the place is the opening quote.
- A bare name read with `bool_value()`: `WRONG_TYPE` at the name. `int_value()` on an empty text: `INVALID_NUMBER` at 0.

### Against a reader that goes byte by byte

The test file has a reference reader of about 80 lines that follows the two dialect tables one byte at a time. 200,000 random texts of up to 260 bytes, made of `a`, `b`, a space, a tab, `=`, `:`, `[`, `]`, `;`, `#`, `"`, `'`, `\`, `\n` and `\r`, are read by both, with the seven arguments at random. Three quarters of the bytes come from that list and the rest are `a`. A third of the texts start with up to 20 lines `k=v`, so that the special bytes meet every place of a block. One text in 20 gets a null byte or a byte that is not UTF-8.

Kinds, `section`, `name`, `value`, `quoted`, `bare`, `offset()`, the error and its place must agree. Each text is copied into an allocation of exactly its size, so that ASan reports a read past its end.

### Other tests

- Every truncation of a sample that holds every construct, with all options on, gives the same as the reference.
- `=`, `:`, `\n`, `\r`, `;` and a null byte at every offset from 0 to 130 of a long line.
- 1 MB of each of these is read in a time that grows with its length: `;` in a value with `.inline_comments`, `\` in a value with `.backslashes`, and one entry repeated.

---

## Verification

- **Size:** `git diff main -- lib | grep -E '^\+[^+]' | sed 's/^+//' | grep -cvE '^\s*(//.*|/\*\*.*|\*|\* .*|\*/)?$'`, less the same count for the removed lines (`^-[^-]`), is at most 400.
- **ASan:** in `tests/std`, `../../build/release/cove test --filter ini --cflag -fsanitize=address` passes.
- `git diff --stat main -- src` prints nothing.

### The benchmark and its target

`make bench-deps` also fetches, each checked and in a directory named by its commit, as pugixml and the XML documents are:

- **inih** r63 (`https://github.com/benhoyt/inih.git`, commit `611ab51f8dd7ec583543815b0de693495045fbf8`, BSD-3-Clause), one C file with its header. `run.py` compiles `ini.c` with `-O2 -DNDEBUG`, the run's flags, and `-DINI_ALLOW_MULTILINE=0 -DINI_ALLOW_INLINE_COMMENTS=0 -DINI_USE_STACK=0 -DINI_ALLOW_REALLOC=1 -DINI_MAX_LINE=100000`. With these it reads the reader's default dialect.
- **Two files,** checked by `bench/compare/ini.sha256`:
    - `php.ini-development` of `php/php-src` at commit `dd6e76cce27aaa0ed9f7520648ed1081dfb6af36` (8.5.9), 70 KB and mostly comments, SHA-256 `218f8422b9343f049a41a75d6a22490da1e4d18537498bcb7b2ccacf920a1c19`.
    - `runtime/vim.desktop` of `vim/vim` at commit `e7e21018fc0b60c153c8e668f696d95e574cc5a4` (9.2), 6 KB and mostly translations, SHA-256 `a939e1dac612cdde36d7ca3ee02282e16274cbaa2da0041cf1ebc569f08e9c86`.

`ini_test.cove` makes two more texts of about 4 MB, with `Rng::make(2026)`. `settings` has sections of 2 to 12 entries with numbers, booleans, paths and texts of 1 to 10 words, some comments, and spaces around `=` in 70% of the entries. `short` has sections of 20 entries such as `k7=512`. Neither has a `:` in a name, which inih would take as a separator.

The one work is to read every entry and sum the lengths of names and values, by `next()` and by a handler of `ini_parse_string_length`. The same-answer test compares the entries, those bytes and the sections of both sides. `foreign.h` gets `inih_read(Inputs *in, size_t n)`, defined in `cxx/ini.cpp`.

**Target:** at least 3 times inih's speed on `php.ini-development`, `vim.desktop` and `settings`, and at least 2.5 times on `short`. The prototype reached:[^measured]

| GB/s | php.ini | vim.desktop | settings | settings, CRLF | short | long values |
|---|---|---|---|---|---|---|
| the prototype | 9.7 | 4.9 | 2.5 | 2.3 | 1.2 | 9.7 |
| inih, as above | 1.2 | 1.0 | 0.70 | 0.72 | 0.37 | 1.8 |
| a search per piece, no marks | 5.1 | 2.4 | 1.1 | 1.1 | 0.90 | 7.6 |

If a figure falls below its target, first compare `next()` with `## Internal Structure`. Then record the figures and the gap in `.agents/ssot/ini.md`, and go on.

---

## Documentation Impact

- **`docs/std/ini.md`,** new. It starts with a whole-file example that fills a settings struct and reports an unknown name with its line. Then: sections and entries, when to use `std::toml` instead, what the reader accepts (the table), other dialects (both tables of options), values in several lines, numbers and booleans, repeated names, errors and places, speed, and what is left out. It says plainly that a program must call `finish()`, that names differ by case (with `ascii::equals_ignore_case` for files where they do not), that comments behind a value are data by default, and that the last of two equal names wins only because the program assigns twice. It shows a `Set` for a program that must refuse a repeated name.
- INI text in the documents stands in `text` blocks, since `make test` knows no language `ini`.
- **`docs/rationale/ini.md`,** new, with a line in `docs/rationale.md`: why a strict default with options, why a deeper-indented line is an error, why continuations are steps, why no tree and no writer, the cost table, and what was not chosen.
- **`mkdocs.yml`:** both pages in `nav`, after TOML's. **`docs/std/README.md`:** an index line after `std::toml`'s. **`README.md`** and **`docs/tour/tests-and-benchmarks.md`:** `std::ini` in the lists of modules.
- **`docs/std/error.md`:** `std::ini` among the parsers.
- **`docs/tour/input-output-and-text.md`:** a short example. **`docs/from-c/text-memory-and-containers.md`:** a row for `ini_parse` and `GetPrivateProfileString`.
- **`docs/performance.md`, `contenders.md`, `how-it-measures.md`, `bench/CLAUDE.md`:** inih and the documents.
- **`docs/releases.md`,** under Unreleased: the module. **`ROADMAP.md`:** `std::ini` is done, in the status table, the module table and the order of work.
- **`.agents/ssot/ini.md`,** new, with an index line: the user's answers, this plan's choices, the figures, and gaps. The gaps: lines are counted by LF only, as in `std::csv`; a comment without a space before it, which git and PHP take, is data; no Neon file.
- **`.agents/ssot/parsers.md`:** `std::ini` in the table and in the opening line. Under "What makes them fast": a struct of marks is loaded field by field where it was stored so. The same change gave `std::csv` nothing.

Every function of `lib/` has a `Cost:` section, and every public one an `Example:` that `make test` runs. Write all prose by [WRITING.md](../WRITING.md).

---

## Potential Challenges

- **`int_value()` must be used,** since Cove warns about an unused result. Do not mark it `[[discardable]]`.
- **`value` is not in the text** when it is empty after `_clear`: it is the literal `""`. Never compute a place from it without testing `bare` and `kind`. The prototype first did so.
- **`_unquote` and the line's end:** `rest` may equal `q`, which may be the text's end, so test `rest < q` before reading it.
- **The plan for `std::protobuf`** is written at the same time and touches `error.cove`, the `Makefile`, `run.py`, `parsers.md`, `mkdocs.yml` and the index pages too. Keep each change to its own lines. Its error codes start at 30, and this plan adds none.

---

## Critical Files

- [lib/std/csv.cove](../lib/std/csv.cove): the precedent for `Reader`, `_load`, `_fail`, the typed reads and the doc comments.
- [lib/std/xml.cove](../lib/std/xml.cove): `Kind`, `next()` and `finish()` of a reader of steps.
- [lib/std/text/marks.cove](../lib/std/text/marks.cove), [lib/std/text/scan.cove](../lib/std/text/scan.cove).
- [tests/std/source/csv_test.cove](../tests/std/source/csv_test.cove): the form of the tests, and a reference reader.
- [bench/compare/source/toml_test.cove](../bench/compare/source/toml_test.cove), [bench/compare/cxx/toml.cpp](../bench/compare/cxx/toml.cpp), [bench/compare/run.py](../bench/compare/run.py), [Makefile](../Makefile): how a C contender and two documents are added.
- [.agents/ssot/parsers.md](../.agents/ssot/parsers.md), [.agents/ssot/csv.md](../.agents/ssot/csv.md), [docs/conventions.md](../docs/conventions.md).

---

## Non-Goals

- **A tree or a lookup by section and name.** Both programs above need neither. It would need an allocator, a `free` and a rule for repeated names, which differs between dialects.[^tree] It can come later as `std::ini::tree`.
- **A writer.** A program writes an INI file with a few `append` calls. The guide shows them, and says that a value must hold no line break. A writer that keeps comments and order, which editing a file needs, is another design.
- **Finding repeated names.** A reader without memory cannot, as for JSON. The guide says so.
- **Escapes in values, interpolation (`%(name)s`, `${NAME}`), `include`, arrays (`name[]`), and git's subsections as parts.** They differ in every dialect. Each is given as it stands.
- **Names that ignore case.** The program compares with `ascii::equals_ignore_case`.
- **Numbers with a unit or a base,** such as `10k` and `0x10`. They are `INVALID_NUMBER`.
- **Reading from a descriptor.** INI files are small. `fs::read_file` reads one.
- **UTF-16.** It is recognised and refused.

---

## Notes

[^budget]: Counted from the prototype, function by function. It has the whole API and 329 lines of code after `cove fmt`: the module's head and types 44, `_skip_blanks`, `_trimmed`, `_is_blank`, `_load` and `_line_end` 35, `next` and `_read_value` 79, `_refine` and `_unquote` 29, `_header` 20, `_bare` 13, `_continue` 8, `over` 22, the two error functions, `_clear` and `_keep` 25, `comment_start` 10, `parse_bool` 9, the typed reads 20, and `offset`, `error` and `finish` 15. Review adds some: 345. `std::csv` has 3.4 lines in all for each line of code, which gives 1,200.

[^survey]: The prototype read every such file on the planning machine, 2026-12-31. With the default: 20 desktop entries, 37 `.editorconfig` and 54 git files without an error. Of 441 systemd units it refused one, whose `ExecStart` goes on after a `\`; with `.backslashes` it read all. Of 280 files named `.ini` it refused 4: two PlatformIO files with indented lists, a script of the editor vi and a note that is no INI file. Of 51 files of Python tools it refused 14, all with indented lists. With `.colons` and `.indented` it read all 51, and gave the same sections, names and values as `configparser`, continuation lines included. All 897 files looked at first were UTF-8. 140 of 451 units repeat a name in a section, so repeating a name cannot be an error.

[^dialects]: From the sources and manuals, read on 2026-12-31. Comments behind a value: git (`#` and `;` anywhere outside quotes) and PHP (`;`) have them, inih has them for `;` after a space, `configparser` has them off by default, and systemd, Desktop Entry and `GetPrivateProfileString` have none. Quotes: git and PHP remove them with escapes, Windows removes one pair, and `configparser`, inih, Desktop Entry and systemd's general syntax keep them. `:` separates in `configparser` and inih only. Entries before a section: PHP, inih and EditorConfig allow them, git, Desktop Entry and `configparser` do not by default. Continuations: by indentation in `configparser` and inih, by `\` in git and systemd. Case: ignored by Windows, for names by `configparser`, for sections and names by git. A repeated name: an error in `configparser`, forbidden by Desktop Entry, a list in git and systemd. The option `inline_comments` asks for a space before the mark, as `configparser` and inih do, since `http://host/#part` would lose its end otherwise.

[^measured]: Ryzen 9 7900, clang 20, `-O2` with LTO, default target flags, the best of 15 rounds, pinned to one core, with the machine at most 6% busy, 2026-12-31. `-O3` gave the same within 3%. With inline comments on, as inih has by default, it ran at 0.32 on `settings`, and the prototype with `.inline_comments`, `.quotes` and `.backslashes` at 1.36. Checking UTF-8 takes 14% of the time on `settings`. SimpleIni at commit `2b09bcb4`, which builds a tree, read between 0.02 and 1.7 GB/s and is not worth a row. The prototype is in `plan-std-ini/p/ini3.cove` of the planning session's scratch directory, which may be gone.

[^tree]: In `configparser` a repeated name is an error, in git and PHP the last value counts, and in systemd all of them do. For `GetPrivateProfileString` the manual does not say. A lookup must choose one, and is silently wrong for the files of the others. In the reader's loop the program's own code makes that choice.

---

## Implementation Notes

- **The benchmark has a second function of inih.** The plan named `inih_read` alone and asked that the same-answer test also compare the sections. `inih_sums` counts them too, once, so that the timed loops do no more than the plan says.
- **`docs/performance/results.md` is unchanged.** The coordinator runs the whole benchmark once, at the end of the chain. The figures of the INI works alone are in `docs/rationale/ini.md` and `.agents/ssot/ini.md`.
- **The guide's table of dialects departs from the plan's in four rows.** WireGuard's files are not plain: `wg` and `wg-quick` drop everything after any `#`, and a `;` separates commands in `PostUp`. Its row passes `.inline_comments = "#"`. PHP has only `;` behind a value and MySQL only `#`, both also without a space before it, and the guide says so. inih has only `;` behind a value, and takes any indented line as a continuation. The sources read are `wg.8` and `config.c` of wireguard-tools, `zend_ini_scanner.l`, MySQL's `my_default.cc`, and `ini.c`.
- **`_header` differs from the prototype.** It takes the name only where the line ends in `]`, so that `[` alone makes no text of a negative length.
- **`comment_start` is as in the plan,** and quotes, headers and bare names are all cut by it, so `[s];x` with `.inline_comments` is an error, as `[s] x` is.
- **The three ways of reading in the tests** are by steps, by one step and `finish()`, and by `finish()` alone. A typed read of a text that is no number would itself be an error, so the tables leave typed reads out, and tests of their own cover them.
- **A separator in a comment separates nothing** (audit, round 1). The plan's `next()` takes the first `=` of a line, so with `.inline_comments` the line `a ; b=c` gave the name `a ; b`. The rule is now that a comment ends its line for names, as for values and headers. `comment_start` answers it for names, values and headers (`_refine`, `_bare`, `_header`). Behind a closing quote, `_unquote` takes a mark without a space too, as the plan says. The check is in `_refine`, which hands such a line to `_bare`: one in `next()` cost 8% to 20% on `short`. The reference reader of the tests had the same fault. `a_separator_in_a_comment_separates_nothing` covers it.
- **`.inline_comments` names the marks** (user decision, 2026-12-31, after the first audit). The plan has a truth value for both marks. It is now a text: `";"`, `"#"` or `";#"`, empty by default. The reader keeps two bytes, `_mark` and `_other`, and `_comment` is the one place that asks whether there is a mark. `_refined` says whether values are read again, one byte for the default path to test. Another text is asserted, as in `std::csv`, and without asserts gives `EINVAL`. `one_mark_leaves_the_other_as_data` and `other_marks_are_refused` cover it, and the comparison with the reader by bytes runs over all four forms.
