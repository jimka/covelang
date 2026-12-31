# std::toml — Implementation Plan

## Overview

A new standard library module reads TOML, the format of many configuration files. `toml::Document` parses a whole text into a tree from the caller's allocator, and `toml::Value` gives what is in it. The names and rules are those of [lib/std/json/tree.cove](../lib/std/json/tree.cove), so a user of one knows the other. The module is written in Cove and uses nothing outside std.

It is one file, `lib/std/toml.cove`. It uses the number code of [lib/std/json/scan.cove](../lib/std/json/scan.cove) and `DateTime::parse` of [lib/std/time.cove](../lib/std/time.cove). Neither changes its behaviour. Nothing under `src/` changes. This is part of tier 3 in [ROADMAP.md](../ROADMAP.md).

**Size budget:** `lib/` grows by at most 900 lines of code net, counted by the formula in `## Verification`, and by at most 2,600 lines with doc comments. A working prototype of the whole module has 839 lines of code.[^prototype] Tests, benchmarks and documents are outside the budget.

---

## Architecture Decisions

Decided by the user for all parsers (2026-12-30 and 2026-12-31): the shared convention is a suggestion, a tree is opt-in and takes the caller's allocator, the whole input is in memory, performance comes first and memory second, and std binds nothing here. For this plan the user decided (2026-12-31): TOML 1.1, no writer in the first version, and `make bench-deps` may download the comparison parser and test files at pinned versions. Everything else below is a plan choice and open to change.

### The version is TOML 1.1

TOML 1.1.0 was released on 2025-12-24. The roadmap says 1.0; the user chose 1.1 (2026-12-31). A valid 1.0 document is valid 1.1 and means the same. These texts are new:

| Text | 1.0 | 1.1 |
|---|---|---|
| `p = {` newline `x = 1,` newline `}` | error | an inline table may span lines, hold comments and end with a comma |
| `"\e"` | error | the escape character, U+001B |
| `"\xE9"` | error | `é`, U+00E9, two bytes in UTF-8 |
| `07:32`, `1979-05-27T07:32Z` | error | seconds may be left out, and are 0 |

There is no option to choose a version.[^version]

### The tree is the only interface

`std::toml` holds the tree directly. There is no public reader and no submodule.

Only a tree can say whether a TOML document is valid, because tables may be extended from several places. A reader would accept broken documents. Its gain, reading without memory, matters little for configuration files. The name `toml::Reader` stays free for later.

### Nothing is shared with the type of the JSON tree

`toml::Value` and `json::tree::Value` are two types with the same method names. JSON's nodes stand in the order of the text, which TOML's cannot. TOML also has four kinds of dates and no `null`.

What is shared is code: `scan::Number`, `scan::read_number`, `scan::value_of` and `scan::PADDING`. They stay in `std::json::scan`. TOML's strings have their own function, since a tab is allowed in them, a DEL is not, and the escapes differ.

### Departures from the convention

| The convention | Here | Why |
|---|---|---|
| A reader is the base, and a tree sits on top | Only a tree | Only a tree can find an invalid document |
| The first error is kept until `finish()` | `parse` returns it | There are no steps between which it could be kept |
| `position()` | `doc.offset` and `Str::line_and_column` | As `std::json::tree` |
| The tree gives no places | Every `Value` has a public `offset` | People write the file, so a wrong type must be shown at its line |

### The tree is an array of linked nodes

`parse` makes two blocks, as JSON's tree does: a copy of the text with 32 zero bytes after it, and an array of 24-byte nodes. A member is two neighbouring nodes, its key and its value. An item of an array is one node.

Children are linked, because `[a]`, `[b]`, `[a.c]` adds to `a` after `b` was built. A link is a distance in nodes from the node that holds it. So the array can move when it grows, and a `const Value *` can walk without the document. Nodes are only ever added at the end, so every distance is positive and 0 means none.

`[a]`, `x = 1`, `[b]`, `[a.c]` becomes:

| Node | What | Next | First and last child |
|---|---|---|---|
| 0 | `TABLE`, the root, 2 members | – | +1, +5 |
| 1, 2 | key `a`; `TABLE`, 2 members | +4 on node 1 | +1, +5 on node 2 |
| 3, 4 | key `x`; `INTEGER` 1 | +4 on node 3 | – |
| 5, 6 | key `b`; `TABLE`, empty | 0 | – |
| 7, 8 | key `c`; `TABLE`, empty | 0 | – |

So `members()` gives them in the order of their first mention in the text.

Lengths and distances have 32 bits. A text of `UINT32_MAX` bytes or more is refused with `OUT_OF_RANGE`.

### Which tables and keys may be written to again

Each table and array remembers how it was made, in a `_Form`:

| Form | Made by |
|---|---|
| `_IMPLICIT` | a part of a header before the last: `a` in `[a.b]` |
| `_DOTTED` | a part of a key before the last: `a` in `a.b = 1` |
| `_HEADER` | the last part of a header: `[a]`, or the array and each item of `[[a]]`; also the root |
| `_CLOSED` | a value: `{…}` or `[…]` |

A path is walked part by part. A part that does not exist is made. For one that exists, this table decides:

| What is there | A header goes through it | A dotted key goes through it | `[name]` ends at it | `[[name]]` ends at it | `name =` ends at it |
|---|---|---|---|---|---|
| table, `_IMPLICIT` | enter | error | enter, now `_HEADER` | error | error |
| table, `_DOTTED` | enter | enter | error | error | error |
| table, `_HEADER` | enter | error | error | error | error |
| array, `_HEADER` | enter its last item | error | error | add an item | error |
| `_CLOSED`, or any other value | error | error | error | error | error |

Every error in this table is `DUPLICATE_KEY` at the part's first byte. A `_DOTTED` table can be reached by a dotted key only from the header that made it, so no node needs to remember its header.

The keys inside an inline table follow the same rules, with the inline table as the start of their paths. Its `}` makes it `_CLOSED`.

The cases as documents. Each is a test:

| Document (`;` is a line break) | Result |
|---|---|
| `[a.b]; [a]; x=1` | valid: `a` is defined after its sub-table |
| `[a]; [b]; [a.c]` | valid, out of order |
| `[a]; b.c=1; [a.b.d]; y=1` | valid: `a.b` holds `c` and `d` |
| `a.x=1; a.y=2` | valid: one table |
| `a={b.x=1, b.y=2}` | valid |
| `[[a]]; [a.b]; x=1; [[a]]; [a.b]; x=2` | valid: two items, each with its own `b` |
| `[[a.b]]; [a]; x=1` | valid |
| `a=1; a=2` and `a=1; "a"=2` | error at line 2, column 1 |
| `[a]; [a.b]; [a]` | error at 3:2 |
| `[a]; b.c=1; [a.b]` | error at 3:4 |
| `a.x=1; [a]` | error at 2:2 |
| `[a.b]; [a]; b.x=1` | error at 3:1 |
| `[a.b.c]; [a]; b.x=1` | error at 3:1 |
| `[[a.b]]; [a]; b.x=1` | error at 3:1 |
| `a={x=1}; a.y=2` | error at 2:1 |
| `a={x=1}; [a.b]` | error at 2:2 |
| `a=[]; [[a]]` | error at 2:3 |
| `a=[{}]; [a.b]` | error at 2:2 |
| `[[a]]; [a]` | error at 2:2 |
| `[a]; [[a]]` and `[a.b]; [[a]]` | error at 2:3 |
| `a=1; [a.b]` | error at 2:2 |

### Finding a key that exists

Every key that is read is looked up in its table first. A table with up to `FEW_KEYS`, 32, members is walked. When a table gets its 33rd member, all its keys go into one hash index for the document, and later lookups in that table use the index.

The index is a `Map<_Place, uint32_t>` from the document's allocator, made only when needed and freed at the end of `parse`. A `_Place` is a table's node, a key and their hash. The hash is SipHash-1-3 with a random secret, so a sender cannot choose keys that all collide. A document with no large table asks for no random bytes.

`get` after `parse` is a walk, as in JSON. The guide shows how to put a large table's members into a `Map`.

### Numbers

| Text | Result |
|---|---|
| `+99`, `-17`, `0`, `-0`, `1_000` | `INTEGER` |
| `0xDEAD_BEEF`, `0o755`, `0b1101` | `INTEGER`; no sign, lowercase prefix |
| `9223372036854775807`, `-9223372036854775808` | `INTEGER` |
| `9223372036854775808`, `0x8000000000000000` | `OUT_OF_RANGE` at the number |
| `01`, `1__0`, `_1`, `1_`, `0x`, `0X1`, `+0x1`, `+-1` | `INVALID_SYNTAX` at the number |
| `1.5`, `5e+22`, `6.626e-34`, `1e06`, `9_224.5` | `FLOAT` |
| `1.`, `.5`, `1.e2`, `1._5` | `INVALID_SYNTAX` at the number |
| `inf`, `+inf`, `-inf`, `nan`, `+nan`, `-nan` | `FLOAT` |
| `1e999` | `OUT_OF_RANGE` at the number, as in JSON's tree |

`as_int()` takes only an `INTEGER`. `as_double()` takes a `FLOAT` or an `INTEGER`, since people write `timeout = 5`. `as_uint()` refuses a number below 0 with `OUT_OF_RANGE`.

### Strings

| Form | Escapes | Line breaks |
|---|---|---|
| `"…"` | yes | no |
| `'…'` | no | no |
| `"""…"""` | yes | yes |
| `'''…'''` | no | yes |

- Escapes: `\b \t \n \f \r \e \" \\ \xHH \uHHHH \UHHHHHHHH`. Any other is `INVALID_ESCAPE` at the backslash. So is a code above U+10FFFF or in U+D800 to U+DFFF.
- A line break directly after the opening `"""` or `'''` is dropped.
- In `"""`, a backslash at the end of a line, with spaces or tabs after it allowed, drops itself and all spaces and line breaks up to the next other character.
- One or two quotes may stand just inside the closing three: `""""a""""` is `"a"`.
- CR LF in a multi-line string becomes LF, so a file reads the same after a checkout on Windows.
- Control characters except the tab are `INVALID_SYNTAX`, in comments too. A CR counts as a line break only before LF.

The input must be UTF-8, and one byte order mark at its start is skipped. So every text the tree gives is valid UTF-8.

### Dates and times

The four kinds give a `time::DateTime`:

| Text | Kind | Read by | Fields |
|---|---|---|---|
| `1979-05-27T07:32:00-07:00` | `OFFSET_DATE_TIME` | `as_date_time()` | all |
| `1979-05-27T07:32:00` | `LOCAL_DATE_TIME` | `as_local()` | `offset` is 0 |
| `1979-05-27` | `LOCAL_DATE` | `as_local()` | the time and `offset` are 0 |
| `07:32:00` | `LOCAL_TIME` | `as_local()` | the date and `offset` are 0 |

Two methods keep the difference visible. An offset date-time is a moment, and `Time::from` converts it. A local one is not a moment, and `as_date_time()` refuses it with `WRONG_TYPE`. A program that calls `as_local()` decides what zone is meant and sets `offset` itself. `kind()` tells which fields the text had. A `LOCAL_TIME` has month 0, so `Time::from` refuses it.

A space may stand for the `T`. Digits after the ninth of a fraction are dropped. A day that does not exist is `INVALID_TIME` at the value. A second of 60 is allowed where `std::time` allows it, and in a `LOCAL_TIME` only as `23:59:60`.

### Errors have a place

`parse` returns std's codes. No code is new:

| Code | For |
|---|---|
| `INVALID_ENCODING` | not UTF-8 |
| `INVALID_SYNTAX`, `UNEXPECTED_END`, `INVALID_ESCAPE` | the grammar |
| `INVALID_TIME` | a date or time that is damaged or does not exist |
| `OUT_OF_RANGE` | a number too large; a text of 4 GiB |
| `DUPLICATE_KEY` | a key or table defined twice, or extended where TOML forbids it |
| `TOO_DEEP` | more than `MAX_DEPTH` levels |
| `OUT_OF_MEMORY`, or what `random::fill_entropy` gives | the system |

`doc.offset` is the byte of the error. For `DUPLICATE_KEY`, `doc.earlier` is the byte of the key that was there first, so a program can name both lines. It is 0 for any other error.

A value of a wrong type is found by the program, not by `parse`. `value.offset` is the byte where the value starts, and a key has one too, for reporting an unknown key:

```cove
/** Prints what is wrong with a place in a configuration. */
static void report(Str text, size_t offset, const char *what) {
    size_t line, size_t column = text.line_and_column(offset);
    io::stderr.printf("config.toml:%zu:%zu: %s\n", line, column, what);
}

const Value *value = doc.root()?.find("server.port");

if (value != nullptr) {
    port, e = value.as_int();

    if (e.failed()) {
        report(text, value.offset, "server.port must be an integer");    // config.toml:2:8: …
    }
}
```

### A dotted path finds a value

`find("server.port")` is `get("server")` and then `get("port")`. It splits at every point and knows no quotes. For a key that holds a point, `get` is used.

### Nesting stops at 512

`MAX_DEPTH` is 512 tables and arrays inside each other, the root included, as in JSON. So a tree can always be written by `json::Writer`. `[[a]]` is two levels, the array and its item. Without the limit, one long header could make a tree too deep for a program that walks it by recursion.

### There is no writer

Programs mostly read TOML that people wrote. A program that writes a first configuration appends its text to a `Builder`. Changing a file while keeping its comments needs a tree of another kind.

### Speed comes from doing little

The parser reads byte by byte, with no vectors and no jump tables. It was still 3.8 to 5.8 times as fast as tomlc17, a C parser, and 4.7 to 7.2 times as fast as Rust's `toml` crate on the files of [the benchmark](#the-benchmark-and-its-target).[^measured] So no more code is worth it.

---

## Public API

```cove
// module std::toml
export { Str, Error, Allocator, DateTime, size_t, uint32_t, int64_t, uint64_t };

enum : uint32_t { MAX_DEPTH = 512 };

enum Kind : uint8_t {
    TABLE,
    ARRAY,
    STRING,
    INTEGER,
    FLOAT,
    BOOLEAN,
    OFFSET_DATE_TIME,
    LOCAL_DATE_TIME,
    LOCAL_DATE,
    LOCAL_TIME,
    KEY,                 // a Member's key
}

struct Value {
    uint32_t offset;     // the byte of the text where it starts
    /* private fields; 24 bytes in all */
}

impl Value {
    Kind kind() const;
    size_t len() const;                         // members, items or a string's bytes; 0 for any other kind
    const Value *get(Str key) const;            // null without the key, or when this is no table
    const Value *find(Str path) const;          // get for each part between points
    const Value *at(size_t i) const;            // null past the end, or when this is no array; O(i)
    Items items() const;
    Members members() const;                    // in the order of first mention
    (Str, Error) as_str() const;                // each gives a zero value and WRONG_TYPE for another kind
    (int64_t, Error) as_int() const;
    (uint64_t, Error) as_uint() const;
    (double, Error) as_double() const;
    (bool, Error) as_bool() const;
    (DateTime, Error) as_date_time() const;     // an OFFSET_DATE_TIME
    (DateTime, Error) as_local() const;         // the three local kinds
}

struct Member { Value key; Value value; }
impl Items { const Value *next(); }             // null at the end
impl Members { const Member *next(); }

struct Document {
    size_t offset;       // after a failed parse, the error's byte, else 0
    size_t earlier;      // after DUPLICATE_KEY, the byte of the key that was there first, else 0
    /* private fields */
}

impl Document {
    static (Self, Error) parse(Str text, const Allocator *alloc = nullptr);
    const Value *root() const;                  // a TABLE; null for a zero or failed Document
    void free();                                // safe on those too
}
```

An empty text is a valid document with an empty table. A failed `parse` holds no memory. A `Value` and its texts are valid until `free`.

What a user of `json::tree` finds different: no `keep_duplicates`, no `write_to`, no `null`, two kinds of numbers instead of one, and `find`, `offset`, `earlier` and the dates added.

---

## Internal Structure

### The node

```cove
struct _Children { uint32_t _first; uint32_t _last; }    // in nodes from the table or array

union _Payload {
    int64_t _integer;       // INTEGER, and BOOLEAN as 0 or 1
    double _real;           // FLOAT
    const char *_text;      // STRING, KEY and the dates, in the document's copy
    _Children _children;    // TABLE and ARRAY; nothing in it holds while `_len` is 0
}

struct Value {
    _Payload _payload;
    uint32_t _len;          // bytes, members or items
    uint32_t _next;         // nodes to the next item, or from a key to the next key; 0 for the last
    uint32_t offset;
    Kind _kind;
    _Form _form;
    bool _indexed;          // while parsing: its keys are in the index
}
```

`static_assert(sizeof(Value) == 24)`. A date keeps its text, and `_len` its length, so `len()` answers `_len` only for the first three kinds. `as_date_time()` and `as_local()` read the text again with the function that checked it.

### The parser

An internal `struct _Parser` holds the document, the place `_p`, `_end`, the count of nodes, the index and its secret. Its methods return an `Error`. `_fail(code, at)` stores `doc.offset` and returns the error. `_unexpected()` is `UNEXPECTED_END` when `_p >= _end`, else `INVALID_SYNTAX`.

The 32 zero bytes after the copy end every loop, since a zero byte is valid nowhere. So only `_unexpected()` compares with `_end`.

| Method | Work |
|---|---|
| `_read_document` | skip a byte order mark; then for each line: skip blank lines and comments, read a header or a pair, then `_end_line` |
| `_read_header` | `[` or `[[`, a path, `]` or `]]` with nothing between; then the table of rules |
| `_read_pair(table, depth)` | a path, `=`, a value; used by lines and inline tables |
| `_read_path(table, depth, header)` | reads parts, enters each one before the last, and returns the table, the last key and its place |
| `_enter(table, key, at, header)` | one part of a path: find it or make it, and the levels it adds: 2 for the last item of an array, else 1 |
| `_find`, `_add_member`, `_add_item`, `_link`, `_reserve`, `_index_table` | the nodes and the index |
| `_read_value(node, depth)` | by the first byte; arrays and inline tables recurse |
| `_read_string` | all four forms, decoded in place |
| `_read_scalar` | the bytes up to a blank, `,`, `]`, `}`, `#` or a control character; then a word, a date or a number |

Rules that are easy to miss:

- **Nodes move.** `_reserve` may move the array. Between two calls that add nodes, keep an index and not a pointer.
- **`_find` returns 0 for no key.** Node 0 is the root, which is nobody's member.
- **A date may hold a space.** When the scalar's 10 bytes have `-` at index 4 and the next bytes are one space and a digit, the scalar goes on to the next end.
- **A scalar is a date** when its first byte is a digit, it has at least 5 bytes, and byte 2 is `:` or byte 4 is `-`.
- **A key is never multi-line.** `"""` where a key starts is `INVALID_SYNTAX` at its third quote. `""` alone is an empty key.
- **A run of quotes** in a multi-line string is counted up to 5. Three or more end the string and the rest belong to it. Fewer than three are text.

A number is made ready for JSON's code in place: skip a `+`, which no `-` may follow; check that each `_` stands between two digits of its base and drop it. A decimal number then goes to `scan::read_number(first, end, false, &n)`, which must stop exactly at `end`. An integer is out of range when `n.many`, or when `n.digits > (uint64_t)INT64_MAX + n.negative`. A float is `scan::value_of(&n, text)`. For the other bases use `fmt::parse_uint(text, base)`.

### One function reads the dates

`static (DateTime, Kind, bool) read_date_time(Str text)` fills a buffer that starts as `2000-12-31T00:00:00` and gives it to `DateTime::parse`:

1. With `-` at index 4, copy the 10 bytes of the date. Nothing left: `LOCAL_DATE`. Else the next byte must be `T`, `t` or a space.
2. Copy `hh:mm`, or `hh:mm:ss` when byte 5 is `:`. After seconds, copy a point and at most 9 of its digits, and skip the rest.
3. What is left, after a date only, must have 1 or 6 bytes: the offset. Copy it. With nothing left, append `Z`.

`DateTime::parse` checks the digits, the ranges and the days. The start date is a month's last day so that `23:59:60` is accepted as a local time. For a `LOCAL_TIME`, set the date's fields to 0 afterwards. The 1 or 6 bytes keep out the offsets with seconds that `DateTime::parse` accepts.

| Text | Given to `DateTime::parse` |
|---|---|
| `07:32` | `2000-12-31T07:32:00Z` |
| `1979-05-27` | `1979-05-27T00:00:00Z` |
| `1979-05-27 07:32:00.1234567891-07:00` | `1979-05-27 07:32:00.123456789-07:00` |

### `Document::parse`

Check the UTF-8 and the length, copy the text, allocate one node per 16 bytes and 16 more, make node 0 the root with the form `_HEADER`, run the parser, free the index. The array doubles when fewer than two nodes are left. On failure free both blocks and return a `Document` with `offset` and `earlier` only. `_allocate` and `free` follow `json::tree`'s ([lib/std/json/tree.cove:1137](../lib/std/json/tree.cove#L1137)).

---

## Ordered Implementation Steps

Each of steps 1 to 5 is one commit with its tests. Write a step's tests first, from the tables above and `## Expected Behaviour`. Run `make PROFILE=release` once at the start. After every step run the checks listed first in `## Verification`.

1. **The tree and its scalars.** Create `lib/std/toml.cove`: `Kind`, `Value`, `Items`, `Members`, `Document`, and the parser for pairs with bare and quoted keys, strings, numbers, booleans and comments. Read dates, arrays, inline tables, headers and dotted keys as `INVALID_SYNTAX` for now. Create `tests/std/source/toml_test.cove` and `tests/std/source/toml/cases.cove`.
2. **Dates.** Add `read_date_time`, the four kinds and the two methods.
3. **Tables.** Add dotted keys, headers, arrays, inline tables, the forms, `find`, `earlier` and `MAX_DEPTH`.
4. **The index.** Add `_Place` with its `hash::Hash` and `ops::Eq`, `_index_table`, and the test with 32, 33 and 5,000 keys.
5. **The conformance run.** Add `toml_test_suite` to `toml_test.cove`, as `## Expected Behaviour` describes, and run it once against the clone.
6. **Comments of shared files.** In [lib/std/error.cove:92](../lib/std/error.cove#L92), the comments of the codes 15 to 20 name `std::toml` too, and `DUPLICATE_KEY` is "a key or table that is defined twice". The doc comment of `std::json::scan` says that `std::toml` uses its numbers. Check: `git diff main -- lib/std/json lib/std/error.cove` shows comments only.
7. **Benchmark,** as `## Verification` describes.
8. **Documents,** as listed in `## Documentation Impact`, then `make PROFILE=release api-docs`. Check: `make docs`.
9. **Records:** `.agents/ssot/toml.md` with its index line, `.agents/ssot/parsers.md`, `ROADMAP.md`, `docs/releases.md`.

The full `make test` and the published benchmark rows belong to the coordinator, at the end of the chain.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Create | `lib/std/toml.cove` |
| Create | `tests/std/source/toml_test.cove` |
| Create | `tests/std/source/toml/cases.cove` |
| Create | `bench/compare/source/toml_test.cove` |
| Create | `bench/compare/cxx/toml.cpp` |
| Create | `bench/compare/toml.sha256` |
| Create | `docs/std/toml.md` |
| Create | `docs/rationale/toml.md` |
| Create | `.agents/ssot/toml.md` |
| Create, generated | `docs/api/std/toml.md` |
| Modify, generated | `docs/api/README.md`, `docs/api/std/error.md`, `docs/api/std/json/scan.md` |
| Modify, comments only | `lib/std/error.cove`, `lib/std/json/scan.cove` |
| Modify | `Makefile`, `bench/compare/run.py`, `bench/compare/source/foreign.h`, `bench/compare/rust/Cargo.toml`, `bench/compare/rust/Cargo.lock`, `bench/compare/rust/src/lib.rs`, `bench/CLAUDE.md` |
| Modify | `docs/performance/contenders.md`, `docs/performance/how-it-measures.md` |
| Modify | `docs/std/README.md`, `docs/std/error.md`, `docs/rationale.md`, `mkdocs.yml`, `README.md`, `docs/releases.md` |
| Modify | `docs/tour/input-output-and-text.md`, `docs/from-c/text-memory-and-containers.md` |
| Modify | `ROADMAP.md`, `.agents/ssot/README.md`, `.agents/ssot/parsers.md`, `.agents/ssot/errors.md` |

---

## Expected Behaviour

All cases are unit tests in `tests/std/source/`, unless marked otherwise. The tables of the version, the documents that define tables, the numbers, the strings and the dates are test tables too.

**The table of cases.** `toml/cases.cove` holds about 150 rows of our own, in the form of `tests/std/source/json/cases.cove`: a text, its code (0 when valid) and its offset. They cover each group of toml-test. These places are fixed:

| Text | Error | Offset |
|---|---|---|
| `a` | `UNEXPECTED_END` | 1 |
| `a=` | `UNEXPECTED_END` | 2 |
| `a=1 b=2` | `INVALID_SYNTAX` | 4 |
| `a = tru`, `a = yes`, `a = 01` | `INVALID_SYNTAX` | 4, the value's start |
| `a = "x` | `UNEXPECTED_END` | 6 |
| `a = "x`, line break, `y"` | `INVALID_SYNTAX` | 6, the line break |
| `a = "\x4"` | `INVALID_ESCAPE` | 5, the backslash |
| `[a` | `UNEXPECTED_END` | 2 |
| `[[a] ]` | `INVALID_SYNTAX` | 4 |
| `a=[1`, line break, `2]` | `INVALID_SYNTAX` | 5, the `2` |
| `a = {` | `UNEXPECTED_END` | 5 |
| `a = 2023-02-29` | `INVALID_TIME` | 4 |
| `a="x"`, line break, `a=1` | `DUPLICATE_KEY` | 6; `earlier` is 0 |
| `b=0`, line break, `a=1`, line break, `a=2` | `DUPLICATE_KEY` | 8; `earlier` is 4 |

**The typed reads.** One test goes through this grid. Each empty cell is `WRONG_TYPE` and a zero value:

| Kind | `as_str` | `as_int` | `as_uint` | `as_double` | `as_bool` | `as_date_time` | `as_local` | `len` |
|---|---|---|---|---|---|---|---|---|
| `TABLE`, `ARRAY` | | | | | | | | count |
| `STRING` | text | | | | | | | bytes |
| `INTEGER` 5 | | 5 | 5 | 5.0 | | | | 0 |
| `INTEGER` -5 | | -5 | `OUT_OF_RANGE` | -5.0 | | | | 0 |
| `FLOAT` | | | | value | | | | 0 |
| `BOOLEAN` | | | | | value | | | 0 |
| `OFFSET_DATE_TIME` | | | | | | value | | 0 |
| the three local kinds | | | | | | | value | 0 |
| `KEY` | text | | | | | | | 0 |

**The tree:**

| Case | Expected |
|---|---|
| Empty text; only comments; a byte order mark alone | an empty `TABLE` |
| `get`, `find`, `items`, `members`, `at` on a value of another kind | null, or an empty walk |
| `find("a.b.c")`; with a missing part; with a part that is no table; `find("")` | the value; null; null; the member with the empty key, or null |
| `at(i)` for each item and one past the end | the item; null |
| The node table's document | members in the order `a`, `b`; in `a`, `x`, `c` |
| `value.offset` of every kind; `key.offset` in `[a.b]` and `a.b = 1` | the first byte of each |
| `root()` of a zero and of a failed `Document`; `free` twice | null; nothing happens |
| A duplicate as the first and last pair of 2, 32, 33 and 5,000 keys; the same keys in two tables | `DUPLICATE_KEY`; valid |
| 40 keys, then a header that enters that table | found through the index |
| 511 `[` in a value; 512 of them | valid; `TOO_DEEP` at the last |
| A key of 512 parts; of 513 | valid; `TOO_DEEP` |
| `[…]` of 511 parts; of 512; `[[…]]` of 510; of 511 | valid; `TOO_DEEP`; valid; `TOO_DEEP` |
| More nodes than the first estimate, on `mem::heap` and on an `Arena` | the same tree |
| An allocator that fails at its first, second, third, … call | `OUT_OF_MEMORY`, nothing leaked |
| The input freed after `parse` | every text still readable |

**Damaged texts.** For five sample documents of up to 400 bytes that hold every construct, take every truncation, and every text with one byte replaced by each of ``"'\{}[]=,.#-_`` a space, a line feed, `0rex:TZ`, `0x01` and `0x7F`. Each text is a heap block of its exact size. `parse` returns, `offset` is at most the length, and ASan reports nothing.

**Opt-in: toml-test.** `[[bench]] void toml_test_suite()` follows `json_test_suite` in [tests/std/source/json_test.cove:1017](../tests/std/source/json_test.cove#L1017). The environment variable `TOML_TEST_SUITE` names the `tests/` directory of a clone. Without it the function prints a line and does nothing. It reads the list `files-toml-1.1.0`. A file under `invalid/` must be refused. A file under `valid/` must be accepted and equal the `.json` file beside it, which `std::json::tree` reads.

In those JSON files a value is `{"type": "integer", "value": "5"}`. The types are `string`, `integer`, `float`, `bool`, `datetime`, `datetime-local`, `date-local` and `time-local`. Compare numbers after `fmt::parse_int` and `fmt::parse_double`, two NaNs as equal, and dates by reading the text as TOML. The suite is not vendored.[^suite]

**By hand:** hover on `Document` and `Value` in VS Code, and the site's pages.

---

## Verification

After every step:

- `make test ONLY='std debug'`
- `build/release/cove fmt --check lib/std/toml.cove`
- `python3 tools/style_check.py lib`
- `python3 tools/docs/gen_api.py --doc-format build/release/cove std::toml`
- **ASan:** in `tests/std`, `../../build/release/cove test --filter toml --cflag -fsanitize=address` passes.
- **Size:** `git diff main -- lib | grep -E '^\+[^+]' | sed 's/^+//' | grep -cvE '^\s*(//.*|/\*\*.*|\*|\* .*|\*/)?$'`, less the same count for the removed lines (`^-[^-]`), is at most 900.

After step 4 and at the end:

- `make test ONLY='std*'`, which includes AArch64 and RISC-V under QEMU; `make test ONLY='api*'`.
- `git diff --stat main -- src` prints nothing. `make test-checked` is not needed.

After step 5, one run of `toml_test_suite` reports no wrong file: 218 accepted and 502 refused for version 1.1.0 at toml-test commit `96fd088448ec0f4d9f061c730ed7854399c46faf`.

### The benchmark and its target

`make bench-deps` also fetches, at pinned commits and in the form of the yyjson rules ([Makefile:277](../Makefile#L277)):

- tomlc17, `93f6a3eedeaeba594cd6b8831222e1e036823142` (MIT), one C file. `run.py` compiles it as it does yyjson. Its functions take the text's length as an `int`.
- `uv.lock` of jiter at `930f1c5f28f2869d7de39655b6d51f1ea1803fa1`, 307 KB, a real file of many small tables.
- `crates/benchmarks/src/Cargo.web-sys.toml` of toml-rs at `8868c40c12de70362a292f840c0577971b2b55ee`, 51 KB, whose one table has over a thousand keys.

`bench/compare/toml.sha256` holds the sums of the two documents. `toml_test.cove` generates two more: `items`, 4,000 `[[item]]` tables with every kind of value, and `tables`, 20,000 `[packages.pN]` tables. The Rust contender is the crate `toml` 1.1.5, which is in cargo's cache with what it needs. If its dependencies conflict with the pinned crates offline, leave it out and say so in the plan's notes.

The work is parse and free. The same-answer test compares the count of values and the sum of string lengths.

**Target:** faster than both on every file. The prototype reached:[^measured]

| MB/s | example, 0.5 KB | uv.lock | web-sys | items | tables |
|---|---|---|---|---|---|
| std | 897 | 1,195 | 489 | 785 | 291 |
| tomlc17 | 234 | 316 | 85 | 143 | refuses the file |
| Rust `toml::Table` | 125 | 207 | 81 | 110 | 62 |

tomlc17 refuses tables with more than about 16,000 keys. Leave its `tables` row out, and say why in `docs/performance/contenders.md`.

If the target is missed, compare the machine code of `_read_string` and `_read_scalar` with the prototype's before adding any code. Record a gap that stays in `.agents/ssot/toml.md`.

---

## Documentation Impact

- **`docs/std/toml.md`,** new: a whole-file example that reads a configuration and reports a wrong type with its line; then tables and paths, arrays of tables, numbers, strings, dates with a section on what a local time means, errors with both places of a duplicate, unknown keys, large tables with a `Map`, and what is left out. It says that the version is 1.1, and which texts older tools refuse.
- **`docs/rationale/toml.md`,** new, with a line in `docs/rationale.md`: a tree alone, linked nodes, one table of rules, offsets on values; what was not chosen.
- **`mkdocs.yml`:** both pages in `nav`. **`docs/std/README.md`:** an index line after `std::json`. **`README.md`:** `std::toml` in the list of modules.
- **`docs/std/error.md`:** the codes that `std::toml` gives.
- **`docs/tour/input-output-and-text.md`:** a short entry after JSON's. **`docs/from-c/text-memory-and-containers.md`:** a row for tomlc99 and tomlc17.
- **`docs/performance/`:** the contenders and the fetched inputs. **`bench/CLAUDE.md`:** the new dependencies.
- **`docs/releases.md`,** under Unreleased: the module.
- **`ROADMAP.md`:** `std::toml` is done, with the version the user confirmed.
- **`.agents/ssot/toml.md`,** new: the plan's choices, the measurements and the gaps. **`.agents/ssot/parsers.md`:** the departures above. **`.agents/ssot/errors.md`:** the wider meaning of `DUPLICATE_KEY`.

Every function of `lib/` has a `Cost:` section and every public one an `Example:` that `make test` runs. Write all prose by [WRITING.md](../WRITING.md).

---

## Potential Challenges

- **Shared files.** The plans for CSV and XML also change `error.cove`'s comments, `Makefile`, `run.py`, `parsers.md`, `mkdocs.yml`, `ROADMAP.md` and the index pages. Keep each change to its own lines, so that the branches stack.
- **`value, Error e = f()` does not compile** when `value` exists already. Declare both or neither.
- **A pointer kept over `_reserve`** is the likeliest bug. The arena test and ASan find it.
- **`std::string` and `std::libc::string`** bind the same name. Import the second `as cstring`, as the JSON tree does.
- **Strings are decoded in place,** over text that was read already. No escape is longer decoded than written, so `out` never passes `_p`.

---

## Critical Files

- [lib/std/json/tree.cove](../lib/std/json/tree.cove): the precedent for the API, the doc comments, `_allocate`, `parse` and `free`.
- [lib/std/json/scan.cove:843](../lib/std/json/scan.cove#L843): `read_number`, and `value_of` at line 922.
- [lib/std/time.cove:649](../lib/std/time.cove#L649): `DateTime::parse`, and `is_valid` at line 566.
- [lib/std/map.cove:629](../lib/std/map.cove#L629): `Map`, `make`, `put` and `get_or`.
- [tests/std/source/json/tree_test.cove](../tests/std/source/json/tree_test.cove) and [tests/std/source/json/cases.cove](../tests/std/source/json/cases.cove): the form of the tests.
- [bench/compare/source/json_test.cove](../bench/compare/source/json_test.cove) and `bench/compare/cxx/json.cpp`: the form of the comparison.
- `.agents/ssot/parsers.md` and `.agents/ssot/json.md`.
- [docs/conventions/doc-comments.md](../docs/conventions/doc-comments.md).

---

## Non-Goals

- **A public reader.** It would accept documents that are not valid. It can come later.
- **A writer,** and changing a file while keeping its comments.
- **An option for TOML 1.0.** Accepting more than an old tool does is no wrong answer about the document.
- **Types for a date alone and a time alone.** `DateTime` holds both, and the kind says which fields count.
- **Integers beyond 64 bits.** TOML does not ask for them. They are an error, never a rounded number.
- **Merging files, defaults and filling a struct.** Each is a loop in the program.
- **Quotes in `find`'s path.** `get` takes any key.
- **Vectors.** See _Speed comes from doing little_.

---

## Notes

[^version]: The release and its changes were checked on GitHub's release page, <https://github.com/toml-lang/toml/releases>, and against both specifications in the toml-test clone. toml-test lists files per version. All its valid 1.0 files were read rightly by the prototype for 1.1. The nine files that are invalid in 1.0 and accepted here hold only the texts of the table. The `toml` crate and tomlc17 at the versions used here read 1.1 too.
    An option would be checked in five places of the parser and would double the test table. A program gains only that it can refuse a file that an older tool could not read.

[^prototype]: A full prototype was written for this plan, without doc comments: `toml.cove` in `/tmp/claude-1000/s/748794610763/scratchpad/plan-toml`, if it still exists. It has 839 lines by the budget's formula. The rest of the budget is for named constants and the asserts. The JSON tree has 2.8 lines in all per line of code and `scan` 2.4, which gives 2,000 to 2,350 here. The plan does not depend on the file.
    The prototype agreed with all 720 files that toml-test lists for 1.1.0, values included. It read 853,325 truncated or changed documents under ASan and UBSan without a report.

[^measured]: Measured on 2026-12-31 on an AMD Ryzen 9 7900 under WSL2, best of 25 rounds on one core, clang 20 at `-O3` with LTO for Cove and tomlc17, and Rust's release profile with `lto = "fat"`. Two runs of the prototype agreed within 3%, except that web-sys once measured 320 MB/s. The first column is `spec-example-1.toml` of toml-test.
    `Table` is the crate's usual tree. Its tree of borrowed texts, `DeTable`, reached 215, 294, 146, 195 and 112 MB/s, so std was still 2.6 to 4.2 times as fast.
    A flat table of 60,000 keys ran at 147 MB/s, against 53 for Rust. There each key costs a SipHash and a place in the map. Limits of 8, 16, 32 and 64 for `FEW_KEYS` measured the same within the noise, and 4 was three times as slow on `items`. 32 is the choice because hardly any configuration then needs random bytes.

[^suite]: toml-test has 785 TOML files, 4.4 MB on disk with the JSON files, under the MIT licence. Its own runner is a Go program. The comparison above needs no Go, since `std::json::tree` reads the expected values.

## Implementation Notes

- **The rule for dates changed.** The plan said that a scalar is a date when its fifth byte is `-`. That took `1.5e-3`, `1.0e-5` and `120e-1` for dates, `INVALID_TIME`. The prototype had the fault, and toml-test does not find it. The tests `floats_and_their_words` and `every_case` do. The rule is now: a date starts with four digits and a `-`, and a time with two digits and a `:`. So the mistake `version = 1.20-rc1` is a syntax error and no wrong date (audit, round 1; test `what_looks_like_a_date_is_a_damaged_number`).
- **The rule for offsets changed (audit, round 1).** The plan took 1 or 6 bytes after the clock for an offset. That accepted `07:32.1234Z`, a fraction without seconds. The 6 bytes must now start with a sign. A single byte other than `Z` is refused by `DateTime::parse`. The invariant: what `read_date_time` puts after the seconds it filled in is `Z` or a signed offset. Test: `damaged_dates`.
- **`docs/performance/results.md` is unchanged.** The full `make bench-compare` run and the full `make test` are the coordinator's, as this run's rules say. The rationale page and `.agents/ssot/toml.md` hold the TOML rows, measured by the TOML benchmarks of `bench/compare` alone, with the default flags.
- **The target holds.** std was 3.1 to 6.4 times as fast as tomlc17, and 4.9 to 10.4 times as fast as Rust's `toml`.
- **The size.** `lib/std/toml.cove` has 869 code lines net of 900, and 2,352 lines in all of 2,600.
- **The nodes start with room for one per 8 bytes of text,** not the 16 of `std::json::tree`. Dense manifests of 45 to 80 KB parse 12 to 24% faster in a new process, and no real file that was tried grows. `.agents/ssot/toml.md` has the figures.
- **Arrays and inline tables share `_read_list`,** which holds the rule for commas. `_Path` holds the results of `_read_path`.
- **`_add_member` takes its table, key and place by value.** With a pointer to a `_Path` it was about 10% slower.
- **tomlc17 is fetched by its commit,** since no tag names it. The directory of the TOML files is named by the two commits they come from.
- **The `items` and `tables` documents are made in `toml_test.cove`,** from fixed generators. `tables` has no tomlc17 row, since that library refuses so many keys in one table.
- **Small choices that the plan left open:**
    - The length is checked before UTF-8, so a text of 4 GiB is refused before a byte is read.
    - An escape that the end of the text cuts off is `UNEXPECTED_END` at the end.
    - A backslash before a space or line break, outside `"""`, is `INVALID_ESCAPE`.
    - The `=` after a key is checked before the key is looked up, so `a = 1` followed by `a` alone is a syntax error.
    - The secret of the index is drawn when the first large table needs it.
