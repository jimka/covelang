# std::json — Implementation Plan

## Overview

A new standard library module reads and writes JSON (RFC 8259). It has three parts, written in Cove, and depends on nothing outside std:

- `json::Reader` steps through a text and allocates nothing.
- `json::Writer` writes JSON into a `string::Builder`.
- `Document`, in the submodule `std::json::tree`, holds a whole document as a tree from the caller's allocator.

The plan also adds what these parts need elsewhere: error codes in [lib/std/error.cove](../lib/std/error.cove), `Str::line_and_column` in [lib/std/string.cove](../lib/std/string.cove), and `decimal_to_double` in [lib/std/fmt.cove](../lib/std/fmt.cove). Nothing under `src/` changes. This is phase 1 of tier 3 ([ROADMAP.md](../ROADMAP.md)). ProtoJSON is built on it later.

**Size budget:** `lib/` grows by at most 1,250 lines of code net, counted by the formula in `## Verification`, and by at most 4,300 lines with license headers and doc comments. The estimate is 1,130: about 460 for `Reader` and `Writer`, 340 for the tree, 295 for the scanning code and 35 for the additions to `error`, `string` and `fmt`. Tests, benchmarks and documents are outside the budget.

---

## Architecture Decisions

Decided by the user (2026-12-30 and 2026-12-31):

- The reader keeps its first error, and `finish()` returns it.
- The tree rejects duplicate keys, with an option to keep them.
- `skip()` checks what it skips, and `skip_unchecked()` does not.
- The whole input is in memory.
- The parsers' shared convention is a suggestion.
- Performance comes first and memory second. If std cannot come close to yyjson, std binds yyjson.
- Below 0.7 of yyjson's speed on any file, the work stops and the user is asked about binding yyjson.
- Invalid UTF-8 and lone surrogate escapes are rejected.
- `make bench-deps` may download yyjson and the three JSON files at pinned commits. Nothing is vendored.

Everything else below is a plan choice and open to change.

The convention is in `.agents/ssot/parsers.md`, from the study `research/parser-conventions.md`. [Departures from the convention](#departures-from-the-convention) lists where this plan differs.

### Where it belongs

`std::json` is a new top-level module. The precedents:

- [lib/std/cli/parser.cove](../lib/std/cli/parser.cove), for a submodule that a program imports only when it wants more. The tree is `std::json::tree` for that reason.
- [lib/std/map/group.cove](../lib/std/map/group.cove) with its `portable` and `x86_64` files, for the small part that differs by processor.
- `string::Builder`, for a sink that keeps its first failure.

| Module | File | Holds |
|---|---|---|
| `std::json` | `lib/std/json.cove` | `Kind`, `Reader`, `Writer`, `MAX_DEPTH` |
| `std::json::tree` | `lib/std/json/tree.cove` | `Document`, `Value`, `Member`, `Items`, `Members` |
| `std::json::scan` | `lib/std/json/scan.cove` | strings, numbers, spaces and escapes, shared by the reader and the tree |
| `std::json::stop` | `lib/std/json/stop.cove`, `stop/portable.cove`, `stop.x86_64.cove` | two functions that search 16 and 64 bytes at once |

`std::json::scan` and `std::json::stop` are not for programs. Their module doc comments say so.

### The tree is built directly, not over the reader

The reader and the tree share all code that reads strings, numbers, spaces and escapes. Each has its own code for what may follow what: `Reader::next()`, and a loop in `std::json::tree`.

The direct tree was 1.2 to 1.7 times as fast as one over the reader.[^direct] The direct loop keeps its place in local variables, and it reads a copy of the text that ends in zero bytes, so it needs few tests for the end.

Two pieces of code that know the grammar could come to disagree. One test compares them, code and offset, on every truncation and every one-byte change of its sample texts.

### How the scanning gets its speed

Three rules decide the speed. They matter more than the instruction set.

1. **Jump to the end of a string, do not add to reach it.** `first_stop` gives the number of plain bytes at the start of 16. Adding that number to the pointer makes every later load wait for it. A `switch` with one `case` per number lets the processor guess the branch and go on. With the next two rules, it made twitter.json 1.8 times as fast.[^jump]
2. **Skip spaces 8 at a time, by a compare and a branch,** for the same reason.
3. **Read a run of digits by its length.** After whole groups of eight digits, a `switch` on the number of digits left takes them in one step.

The other rules: keep the place in a local variable during a step and store it once; force the shared scanning functions into their callers with `[[inline]]`.

### Text rules

| Subject | Rule |
|---|---|
| Encoding | The input must be UTF-8. `Reader::over(text)` and `Document::parse(text)` check all of it first, about 1 to 7% of the time. `Reader::over_utf8(text)` takes a `Utf8`, which is already checked. |
| Byte order mark | Not accepted: `INVALID_SYNTAX` at offset 0. |
| Control characters | A byte below `0x20` in a string is `INVALID_SYNTAX`. |
| Escapes | Checked by the step that reads the string, also when nobody decodes it. Only `\" \\ \/ \b \f \n \r \t` and `\uXXXX` exist. |
| Surrogates | `\ud83d\ude00` is one character. A half without its partner is `INVALID_ESCAPE`, since no UTF-8 text can hold it. |
| `\u0000` | Accepted. It decodes to a zero byte, which a `Str` can hold. |

So every decoded text is valid UTF-8.

### Number rules

The grammar is RFC 8259's: `2.e3`, `.5`, `+1`, `01`, `NaN` and `0x10` are errors. A number with neither a point nor an exponent is an *integer* here.

| Text | `as_int` | `as_uint` | `as_double` |
|---|---|---|---|
| `80` | 80 | 80 | 80.0 |
| `-0` | 0 | 0 | -0.0 |
| `-5` | -5 | `OUT_OF_RANGE` | -5.0 |
| `18446744073709551615` | `OUT_OF_RANGE` | the value | the nearest double |
| `18446744073709551616` | `OUT_OF_RANGE` | `OUT_OF_RANGE` | the nearest double |
| `1.0`, `1e3` | `WRONG_TYPE` | `WRONG_TYPE` | 1.0, 1000.0 |
| `1e-999` | `WRONG_TYPE` | `WRONG_TYPE` | 0.0 |
| `1e999` | `WRONG_TYPE` | `WRONG_TYPE` | infinity and `OUT_OF_RANGE` |

- The `Reader` accepts `1e999` as syntax and converts a number only when asked. A number that is skipped costs no conversion.
- The tree converts while it parses. It rejects a number too large for a `double`, `OUT_OF_RANGE` at the number, so that no infinity hides in it.
- The exact text of any number is `Reader`'s field `raw`. The tree keeps only the value, so an integer beyond 64 bits is there as the nearest double.

### A step gives a kind, and the reader holds the rest

`next()` returns a `Kind`. The reader's public fields `kind`, `raw` and `escaped` describe what was read, until the next step. `raw` is the text between the quotes, still escaped, or the text of a number, `true`, `false` or `null`.

After the first error, `next()` gives `END`, `key()` and `item()` give false, and every typed read gives a zero value.

### Values that a loop does not read are skipped

`key()` and `item()` first skip the value of the key or item before, if the program has not read it. A program can therefore leave out the last `else { r.skip(); }`:

```cove
r.enter_object();

while (r.key()) {
    if (r.is("port")) {
        port = r.take_int();
    }
}
```

This skipping is checked, as `skip()` is. A program that wants `skip_unchecked()` calls it. An object or array that the program has entered must be read to its end: `key()` cannot know that the program meant the outer one.

### `finish()` reads what is left

`finish()` steps to the end of the text and returns the first error. A program that stops early still learns whether the document is valid. One that does not want to pay for that calls `error()` instead.

### Nesting stops at 512

`MAX_DEPTH` is 512, one bit per level in the reader, 64 bytes in all. Level 513 is `TOO_DEEP`. The tree and the writer have the same limit, so what one part accepts the others can hold. A recursive program over the tree is bounded by it too.

### Errors are std's codes, with a place

New codes in the domain `STD`, named generally so that the later parsers use them too:

| Code | Text of `message()` | Meaning |
|---|---|---|
| `INVALID_ESCAPE` | `invalid escape` | an escape that does not exist, or half a surrogate pair |
| `INVALID_SYNTAX` | `invalid syntax` | a byte that the grammar does not allow there |
| `UNEXPECTED_END` | `the text ends too early` | the text ends inside a value |
| `TOO_DEEP` | `nested too deeply` | more than `MAX_DEPTH` levels |
| `DUPLICATE_KEY` | `duplicate key` | an object has a key twice |
| `WRONG_TYPE` | `a value of another type` | the value is not what the program asked for |

`plans/std-encoding.md` adds `INVALID_HEX` and `INVALID_ESCAPE`. Take the next free numbers from 14, without gaps. Add `INVALID_ESCAPE` only if it is not there yet. `INVALID_ENCODING` and `OUT_OF_RANGE` exist.

The place of an error is a byte offset. `Str::line_and_column(offset)` turns it into a line and a column, by counting line feeds, only when asked for.

| Text | Error | Offset |
|---|---|---|
| empty, or spaces only | `UNEXPECTED_END` | the text's length |
| `[1,]` | `INVALID_SYNTAX` | 3 |
| `{"a" 1}` | `INVALID_SYNTAX` | 5 |
| `1 2` | `INVALID_SYNTAX` | 2 |
| `01` | `INVALID_SYNTAX` | 1 |
| `2.e3` | `INVALID_SYNTAX` | 2 |
| `-` | `UNEXPECTED_END` | 1 |
| `tru` | `INVALID_SYNTAX` | 0, the word's start |
| `"ab` | `UNEXPECTED_END` | 3 |
| `"a\x"` | `INVALID_ESCAPE` | 2, the backslash |
| `"\ud800"` | `INVALID_ESCAPE` | 1 |
| `"\u12` | `UNEXPECTED_END` | 5 |
| 513 times `[` | `TOO_DEEP` | 512 |
| `{"a":1,"a":2}`, tree | `DUPLICATE_KEY` | 7, the later key's quote |
| `[1e999]`, tree | `OUT_OF_RANGE` | 1 |
| `"x"`, read by `take_int()` | `WRONG_TYPE` | 0, the value's start |

A text that is not UTF-8 fails at its first invalid byte, before any other error in it.

### The tree is one array of 16-byte nodes

`Document::parse` makes two blocks from the allocator:

- a copy of the text, with 32 zero bytes after it;
- an array of `Value`s in the order of the text.

A string's node points into the copy, where its escapes are decoded in place. So the caller may free the input at once. A key is a node of its own, directly before its value's node.

A node has two words. The first holds the kind in bits 0 to 3, a number's form or a boolean's value in bits 4 and 5, and a length from bit 8: a string's bytes, an array's items or an object's members. The second holds the number, the text's address, or for an object or array the count of nodes to its end.

`[1,{"a":"b"}]` becomes:

| Node | Kind | Length | Second word |
|---|---|---|---|
| 0 | `ARRAY` | 2 | 5 |
| 1 | `NUMBER`, unsigned form | 0 | 1 |
| 2 | `OBJECT` | 1 | 3 |
| 3 | `KEY` | 1 | address of `a` |
| 4 | `STRING` | 1 | address of `b` |

A number's form is one of four: `_UNSIGNED`; `_NEGATIVE`, an `int64_t`, where 0 stands for `-0`; `_BIG`, an integer beyond 64 bits as a double; `_REAL`, any other number.

The array starts at one node per 16 bytes of text plus 16, and doubles when fewer than two nodes are left. At the end it is resized to what is used. A resize that fails then is not an error.

### Looking up a key is a walk

`get(key)` compares the length first, then the bytes, key by key. `at(i)` steps over `i` items, but goes straight to the item when every item is one node, which the array's two counts show. A program with many lookups in a large object puts the members into a `Map` itself; the guide shows how.

### Duplicate keys are found when an object ends

| Keys in the object | Method |
|---|---|
| 0 or 1 | nothing to do |
| 2 to 8 | each key against those before it, the first word compared first |
| 9 to 64 | an open-addressing table on the stack, 128 slots, hashed by `Str`'s `hash(0)` |
| more | the same table from the document's allocator, at least twice the keys, hashed by `hash::siphash13` |

A slot is a `size_t`: 0 when empty, else one more than the key's node index in the object. The SipHash key comes from `random::fill_entropy`, once per document and only when an object has more than 64 keys. A sender can then not choose keys that all collide.[^siphash]

The check costs 0 to 21% of the parse. `.keep_duplicates = true` leaves it out. `get` then finds the first of them, and `members()` gives them all.

### The writer writes into a `Builder`

`Writer::over(&out, .indent = 2)` borrows a `string::Builder`. There is no new sink. The builder grows from its allocator, or fills a fixed array when made with `Builder::over(buffer, &mem::failing)`. It keeps the first failure, and `out.error()` gives it.

The writer keeps no position in the builder. So a program that writes a long document to a file may empty the builder between any two calls:

```cove
if (out.len() > 65536) {
    e = file.write(out.as_str());
    out.clear();
}
```

| Subject | Rule |
|---|---|
| Commas, colons, line breaks | Written by the writer. |
| Layout | Compact when `indent` is 0, the default. Otherwise that many spaces per level, one member or item per line, `"key": value`, and `{}` and `[]` for empty ones. No line feed after the last byte. |
| Escapes | `\" \\ \b \f \n \r \t`, and `\u00xx` in lowercase for other bytes below `0x20`. Nothing else, so `/` and `é` stay as they are. |
| Text that is not UTF-8 | The builder fails with `INVALID_ENCODING`. |
| A NaN or an infinity | The builder fails with `OUT_OF_RANGE`, since JSON has no such number. |
| Doubles | `Builder::append_double`: the shortest text that reads back, so 100.0 is `100`. |
| Nesting | `begin_…` at level 513 fails the builder with `TOO_DEEP`. |
| Calls in a wrong order | An `assert`: a value in an object without a key, a key outside an object, an `end_…` that does not match, a second value at the top, `finish()` with something open. |

A failed write writes nothing of its value, and later writes write nothing, as for every kept error.

### Departures from the convention

| The convention | Here | Why |
|---|---|---|
| The tree is built over the reader | Built directly, over shared scanning code | Measured 1.2 to 1.7 times as fast |
| `enter(kind)` | `enter_object()` and `enter_array()` | Only two kinds can be entered |
| The program skips what it does not want | `key()` and `item()` skip it | A forgotten `skip()` would otherwise misread the document |
| `finish()` checks that nothing is left | It reads the rest | Unread values are not an error of the document |
| A number's value is a field | `as_int()`, `as_uint()`, `as_double()` convert on request | Reading without conversion was up to 1.27 times as fast on canada.json |
| `position()` on the reader only | `Str::line_and_column(offset)`, for every parser | The tree, CSV, TOML and XML need the same |

### `fmt` gets a conversion, not a prefix reader

The study asked for a function that reads a number from the start of a longer text. JSON must check its own grammar anyway, and that pass collects the digits. What it lacks is the correctly rounded conversion, which `fmt` has as the static `eisel_lemire`. So `fmt` gains `decimal_to_double(digits, exponent)`. A number with more than 19 digits goes to `fmt::parse_double`, whose exact path needs the text.

`scan` also needs `fmt`'s `read_eight`, `is_eight_digits` and `parse_eight_digits`. They become `_read_eight`, `_is_eight_digits` and `_parse_eight_digits`, no longer `static`, by the rule for names that another std module uses.

---

## Public API

```cove
// module std::error: the codes above
// module std::string, impl Str
(size_t, size_t) line_and_column(size_t offset) const;    // both from 1; the column in bytes; past the end means the end

// module std::fmt
double decimal_to_double(uint64_t digits, int64_t exponent);    // nearest to digits × 10^exponent, ties to even;
                                                                // digits below 10^19 (assert); infinity when too large
```

```cove
// module std::json
export { Str, Error, … };    // the types the API returns

enum : size_t { MAX_DEPTH = 512 };

enum Kind : uint8_t {
    END,           // the end of the text, or a failure
    KEY,
    OBJECT_END,
    ARRAY_END,
    OBJECT,        // from here on, the start of a value
    ARRAY,
    STRING,
    NUMBER,
    BOOLEAN,
    NULL_VALUE,
}

struct Reader {
    Str raw;         // what the last step read, as it stands in the text, without quotes
    Kind kind;       // what the last step returned
    bool escaped;    // whether `raw` holds escapes
    /* private fields */
}

impl Reader {
    static Self over(Str text);
    static Self over_utf8(Utf8 text);

    [[discardable]] Kind next();

    [[discardable]] bool enter_object();    // the next value must be an object
    [[discardable]] bool enter_array();
    bool key();                             // the next key of this object; false at its end, which it reads
    bool item();                            // whether this array has another item; false at its end, which it reads
    bool take_null();                       // reads the next value if it is null; asked after key() or item()

    int64_t take_int();                     // the next value, which must be an integer in range
    uint64_t take_uint();
    double take_double();
    bool take_bool();
    Str take_text(Arena *arena);            // the next value, a string, as text() gives it

    [[discardable]] Str skip();             // the next value's text in the input, checked
    [[discardable]] Str skip_unchecked();   // likewise, matching only brackets and quotes

    bool is(Str text) const;                // the last key or string, decoded, equals `text`; no memory
    Str text(Arena *arena) const;           // the last key or string: a view when not escaped, else decoded in the arena
    void append_to(Builder *out) const;     // decodes it into a builder

    (int64_t, Error) as_int() const;        // the last number; WRONG_TYPE after anything else
    (uint64_t, Error) as_uint() const;
    (double, Error) as_double() const;
    (bool, Error) as_bool() const;

    Error error() const;
    size_t offset() const;                  // the first error's byte, else how far it has read
    [[discardable]] Error finish();
}

struct Writer { /* private fields */ }

impl Writer {
    static Self over(Builder *out, uint32_t indent = 0);
    void begin_object();
    void end_object();
    void begin_array();
    void end_array();
    void key(Str name);
    void write_str(Str text);
    void write_int(int64_t value);
    void write_uint(uint64_t value);
    void write_double(double value);
    void write_float(float value);         // the shortest text that reads back as a float
    void write_bool(bool value);
    void write_null();
    void write_raw(Str json);              // JSON written as it is; not checked
    Error finish();                        // the builder's error; asserts that nothing is open
}
```

```cove
// module std::json::tree
struct Value { /* private: _tag, _payload; 16 bytes */ }

impl Value {
    Kind kind() const;
    size_t len() const;                        // items, members or a string's bytes; 0 for any other kind
    const Value *get(Str key) const;           // null without the key, or when this is no object
    const Value *at(size_t i) const;           // null past the end, or when this is no array
    Items items() const;                       // a walk; empty when this is no array
    Members members() const;                   // a walk; empty when this is no object
    (Str, Error) as_str() const;               // each gives a zero value and WRONG_TYPE for another kind
    (int64_t, Error) as_int() const;
    (uint64_t, Error) as_uint() const;
    (double, Error) as_double() const;
    (bool, Error) as_bool() const;
    void write_to(Writer *out) const;          // this value and all in it
}

struct Member { Value key; Value value; }      // two neighbours in the array of nodes
impl Items { const Value *next(); }            // null at the end, as std's walks
impl Members { const Member *next(); }

struct Document { size_t offset; /* private fields */ }    // offset: the error's byte after a failed parse, else 0

impl Document {
    static (Self, Error) parse(Str text, bool keep_duplicates = false, const Allocator *alloc = nullptr);
    const Value *root() const;                 // null for a zero or failed Document
    void free();                               // safe on those too
}
```

A `Value` and every text it gives are valid until the `Document` is freed. A failed `parse` holds no memory.

The use, whose form was compiled against stubs:

```cove
Document doc, Error e = Document::parse(text);
defer doc.free();

if (e.failed()) {
    size_t line, size_t column = text.line_and_column(doc.offset);
    stderr.printf("config.json:%zu:%zu: %s\n", line, column, e.message());

    return 1;
}

const Value *port = doc.root()?.get("server")?.get("port");
```

---

## Internal Structure

### `std::json::stop`

`portable.cove` and `stop.x86_64.cove` declare the same names:

```cove
struct Marks { uint64_t quotes; uint64_t slashes; uint64_t opens; uint64_t closes; }    // one bit per byte, the first lowest

inline size_t first_stop(const char *p);    // of 16 bytes: the index of the first `"`, `\` or byte below 0x20; 16 for none
inline Marks marks(const char *p);          // of 64 bytes; opens are `{` and `[`, closes `}` and `]`
```

- **x86-64:** SSE2 alone, from `emmintrin.h`, with no check of the processor. `-march=x86-64-v3` gained nothing measurable in the tree. `first_stop` is `ctz(movemask | 0x10000)` of three compares.
- **Portable:** two 8-byte words for `first_stop`, tested one after the other, and eight for `marks`. For `marks`, a zero byte of `x` is found exactly by `~(((x & 0x7F…7F) + 0x7F…7F) | x) & 0x80…80`. The bits are then gathered by a multiply. For `first_stop` the cheaper `(x - 0x01…01) & ~x & 0x80…80` is enough, since it is wrong only above a true match.
- `byte | 0x20` turns `[` into `{` and `]` into `}`, and nothing else into either.

### `std::json::scan`

Every function takes `p`, `end` and a `bool padded`, which each caller passes as a constant. `padded` says that 32 zero bytes follow `end`, so `padded || end - p >= 16` costs nothing in the tree. Failures return a code, 0 for success, and the place.

The end of a string, `q` after its opening quote:

```cove
while (padded || end - q >= 16) {
    // One case per count, not `q += k`: the next load then depends on a predicted branch, not on this count.
    switch (stop::first_stop(q)) {
    case 0: break;
    case 1: q += 1; break;
    // … up to 15
    default: q += 16; continue;    // 16: none
    }

    break;
}
```

After it, an unpadded text's last 15 bytes are read one at a time. A `"` ends the string. A `\` goes to the cold path, `check_escapes`. Any other byte is a control character, or the end when `q >= end`.

- `check_escapes(p, end)`, never inlined, steps from the first backslash to the closing quote and checks each escape. It never uses `padded`. It tests the end before each byte it needs: a missing byte is `UNEXPECTED_END` and a wrong one `INVALID_ESCAPE`.
- `decode_escape(p, out)` decodes one checked escape into at most 4 bytes and returns how many it read and wrote.
- `decode(raw, out)` decodes a checked text and returns its length. `out` may be `raw.data`, since a text never grows, so it copies plain runs with `memmove` of the run's own length.[^overlap]

The tree calls `check_escapes`, then `decode` in place. `Reader::is` compares run by run with `decode_escape`.

A number becomes:

```cove
struct Number {
    uint64_t digits;     // its digits as one number, when !many
    int64_t exponent;    // of ten, for the last digit
    bool negative;
    bool integer;        // neither a point nor an exponent
    bool many;           // more than 19 digits, except an integer of 20 that fits uint64_t
}
```

- An integer of 20 digits fits when its first digit is 1 and the wrapped `digits` is at least 10^19.
- The exponent's digits stop counting once the value is 100,000 or more, which is far past every double.
- The digits after the point: while all of the next 8 bytes are digits, take 8. Then `switch` on how many of the 8 are digits. For 3, for example: `digits = digits * 1000 + _parse_eight_digits(v << 40 | 0x3030303030303030 >> 24); p += 3;`. For 0 there is nothing to add. An unpadded text with fewer than 8 bytes left is read a digit at a time.
- `double value_of(const Number *n, Str raw)` gives `fmt::parse_double(raw)`'s value when `many`, `(double)digits` when the exponent is 0, and else `fmt::decimal_to_double`, each with the sign. It may be infinite.

### `Reader`

Private fields: `_at`, `_end`, `_text` (the whole input), `_number` (a `scan::Number`), `_error`, `_depth`, `_state`, `_in_object`, and `uint64_t _objects[MAX_DEPTH / 64]`, a bit per open level that is an object.

`_state` says what may come next: `_VALUE`; `_FIRST_VALUE`, a value or `]`; `_FIRST_KEY`, a key or `}`; `_AFTER`, a comma or the end of the object, array or text.

- `next()` loads `_at` and `_end`, works on locals, and stores `_at` once. After a key it also reads the `:` and one space.
- `_fail(code, p)`, cold and `[[discardable]]`, keeps the first error, sets `_at` and `_end` to `p`, and returns `END`. With `_end` at `_at`, every later step finds the end at once.
- `item()` reads the comma and leaves `_state` at `_VALUE`, so `take_null()` and the next `item()` see that a value is waiting.
- `skip()` calls `next()`. If that gave a kind below `OBJECT`, it fails with `WRONG_TYPE`. If it opened something, it steps until `_depth` is back.
- `skip_unchecked()` does the same for anything but an object or array. For those it reads 64 bytes a step with `marks`: it drops quotes that a backslash escapes, turns the quotes left into a mask of what is inside strings, and counts the brackets outside. The last, shorter block is copied into 64 spaces first.

```cove
uint64_t escaped = carry;    // carry: the block before ended in a backslash that escapes this one's first byte
carry = 0;

for (uint64_t s = m.slashes & ~escaped; s != 0;) {
    uint64_t bit = s & -s;
    escaped |= bit << 1;
    carry |= bit >> 63;
    s &= ~(bit | bit << 1);
}

uint64_t inside = m.quotes & ~escaped;    // then each bit becomes the xor of those up to it, by six shifts and xors
inside ^= inside << 1;                    // … 2, 4, 8, 16, 32
inside ^= in_string;                      // all ones when the block before ended inside a string
in_string = (uint64_t)((int64_t)inside >> 63);
```

When a block has fewer closing brackets than the depth, their counts are enough. Otherwise its closing brackets are taken one by one.

### `Document::parse`

```text
check the UTF-8; copy the text and its 32 zero bytes; allocate the nodes
value:   string, number, word → one node, go to after
         { or [ → a node that holds, in its second word, how far back the open node is; go to first key, first item or close
key:     a string node, `:`, then value; the open node's length grows by one
after:   `,` → key or item;   `}` or `]` → close;   at depth 0 → end
close:   second word = nodes since the open one; look for duplicate keys; go back to the outer node; go to after
end:     spaces, then nothing may be left; shrink the nodes
```

Write it as one function with `goto`, as above: a shape like this gave the measured speed. The place, the next node, the open node, the depth and `in_object` are locals. The parts named in the table of duplicate keys, the growth of the array and each kind of scalar are functions of their own. Growth moves the block, so it returns the new array, and the loop derives its two node pointers again.

A zero byte is no valid start of anything. So the loop tests `p >= end` only on its error path, to choose between `UNEXPECTED_END` and `INVALID_SYNTAX`.

### `Writer`

Private fields: `_out`, `_indent`, `_depth`, `_comma` (a value was written at this level), `_after_key`, and the same bits per level as the reader, which only the asserts read.

A string takes at most 6 bytes per byte. When the builder has that much room, `write_str` writes into `spare` 16 bytes at a time with `first_stop`, then calls `commit`. Otherwise it appends run by run, so that a fixed buffer can fill to its last byte.

It checks UTF-8 only when the text has a byte from `0x80` up, which it learns by an `or` over the text in 8-byte words. `Value::write_to` skips the check through an internal method, since a tree's texts are valid.

---

## Ordered Implementation Steps

Each step from 1 to 6 is one commit with its tests. Write the tests of a step first, from `## Expected Behaviour`. Run `make PROFILE=release` once at the start.

1. **Shared additions.** In `lib/std/error.cove`, add the codes, their texts in `_message` and in the doc comment of `Error::message`, and widen `INVALID_ENCODING`'s comment to UTF-8. In `lib/std/string.cove`, add `Str::line_and_column`. Extend `error_test.cove` and `string_test.cove`. Check: `make test ONLY='std debug'`.
2. **`fmt`.** Add `decimal_to_double` below `parse_float`, and rename the three digit helpers. Check: `grep -nE '[^_](read_eight|is_eight_digits|parse_eight_digits)\(' lib/std/fmt.cove` prints nothing, and `fmt_test.cove`'s new test compares 100,000 random pairs with `strtod`.
3. **`std::json::stop` and `std::json::scan`.** Create the four files. The tests compare the build's `first_stop` and `marks` with the portable ones and with a byte loop. Check: `make test ONLY='std*'`, which includes AArch64 and RISC-V under QEMU.
4. **`Reader`.** Create `lib/std/json.cove` with `Kind`, `MAX_DEPTH` and `Reader`. Check: the grammar and reader tests pass, also under ASan (`## Verification`).
5. **`Writer`,** in the same file. Check: the writer tests pass.
6. **The tree.** Create `lib/std/json/tree.cove`. Check: the tree tests and the comparison with the reader pass, also under ASan.
7. **Benchmark,** as `## Verification` describes: `yyjson` and the three JSON files in `make bench-deps`, `json_test.cove` in `bench/compare`, the contenders, the measured rows. Tune against the target. Then add the rows to `docs/performance/results.md`.
8. **Documents,** as listed in `## Documentation Impact`, then `make PROFILE=release api-docs`. Check: `make docs`.
9. **Records:** `.agents/ssot/json.md`, the index line, `parsers.md`, `ROADMAP.md`, `docs/releases.md`.
10. **Full run:** `make test`.

Every function of `lib/` has a `Cost:` section and every public one an `Example:` that `make test` runs. After each of steps 1 to 6: `python3 tools/docs/gen_api.py --doc-format build/release/cove <module>` and `build/release/cove fmt --check <file>`.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Create | `lib/std/json.cove` |
| Create | `lib/std/json/tree.cove` |
| Create | `lib/std/json/scan.cove` |
| Create | `lib/std/json/stop.cove` |
| Create | `lib/std/json/stop.x86_64.cove` |
| Create | `lib/std/json/stop/portable.cove` |
| Create | `tests/std/source/json_test.cove` |
| Create | `tests/std/source/json/cases.cove` |
| Create | `tests/std/source/json/stop_test.cove` |
| Create | `tests/std/source/json/tree_test.cove` |
| Create | `bench/compare/source/json_test.cove` |
| Create | `docs/std/json.md` |
| Create | `docs/rationale/json.md` |
| Create | `.agents/ssot/json.md` |
| Create, generated | `docs/api/std/json.md` and the pages of its submodules |
| Modify, generated | `docs/api/README.md`, `docs/api/std/error.md`, `docs/api/std/string.md`, `docs/api/std/fmt.md` |
| Modify | `lib/std/error.cove`, `lib/std/string.cove`, `lib/std/fmt.cove` |
| Modify | `tests/std/source/error_test.cove`, `tests/std/source/string_test.cove`, `tests/std/source/fmt_test.cove` |
| Modify | `Makefile`, `bench/compare/run.py`, `bench/compare/source/foreign.h`, `bench/compare/source/foreign.cove`, `bench/compare/source/harness.cove` |
| Modify | `bench/compare/rust/Cargo.toml`, `bench/compare/rust/Cargo.lock`, `bench/compare/rust/src/lib.rs`, `bench/compare/zig/compare.zig` |
| Modify | `docs/performance/contenders.md`, `docs/performance/how-it-measures.md`, `docs/performance/results.md`, `bench/CLAUDE.md` |
| Modify | `docs/std/README.md`, `docs/std/error.md`, `docs/std/string.md`, `docs/std/fmt.md`, `docs/rationale.md`, `mkdocs.yml`, `README.md` |
| Modify | `docs/tour/input-output-and-text.md`, `docs/from-c/text-memory-and-containers.md`, `docs/releases.md` |
| Modify | `ROADMAP.md`, `.agents/ssot/README.md`, `.agents/ssot/parsers.md`, `.agents/ssot/errors.md`, `.agents/ssot/std-fmt.md`, `.agents/ssot/benchmarks.md` |

---

## Expected Behaviour

All cases are unit tests in `tests/std/source/`, unless marked otherwise. The tables of `## Architecture Decisions` are test tables too: errors with offsets, numbers, text rules and writer rules.

**Conformance.** `json/cases.cove` holds one table of about 120 rows: a text, whether it is valid, and for an invalid one its code and offset. The rows are our own, one or more for each group that JSONTestSuite tests:

| Group | Accepted, among others | Rejected, among others |
|---|---|---|
| Structure | `[]`, `{}`, `[[]]`, `null` alone, spaces around, 512 levels | `[1,,2]`, `[,1]`, `{,}`, `{"a":1,}`, `{a:1}`, `[1`, `]`, `[}`, `[]]`, `//`, a form feed as space |
| Numbers | `0`, `-0`, `0e1`, `1E+2`, `1.5e-3`, 40 digits, `0.000…1` with 30 zeros | `2.e3`, `0.e1`, `1e`, `1e+`, `.5`, `-`, `--1`, `+1`, `-01`, `1.2.3`, `1a`, `Infinity` |
| Strings | every escape, `\u0000`, a pair, `é`, U+10FFFF, DEL | `\x`, `\a`, `\u12G4`, `\U0041`, a lone high half, a lone low half, two high halves, a tab, an unclosed string |
| Words | `true`, `false`, `null` | `True`, `nul`, `truex` |
| Encoding | multi-byte keys and values | a lone `0x80`, an overlong `/`, a UTF-8 surrogate, UTF-16, a byte order mark |

Every row goes through four paths, the test's grid:

| Path | Valid row | Invalid row |
|---|---|---|
| `next()` until `END`, `finish()` | success, `offset()` is the length | the row's code and offset |
| `skip()`, `finish()` | the same | the same |
| `finish()` alone | the same | the same |
| `Document::parse(text, .keep_duplicates = true)` | success | the same code and offset |

**The two grammars agree.** For six sample texts of up to 300 bytes that hold every construct, take every truncation, and every text with one byte replaced by each of ``"\{}[]:,0-.eu`` a space, `0x01` and `0x80`. The reader and `Document::parse(.keep_duplicates = true)` give the same code and offset. The samples hold no exponent that a replaced byte could make overflow a double, since only the tree rejects that. Each text is a heap block of its exact size, so ASan sees a read past it.

**The reader:**

| Case | Expected |
|---|---|
| A string that ends 0 to 40 bytes before the end of the text, each length 0 to 40 | `raw` exact, nothing read past the text |
| `is("a\"b")` on `"a\"b"`, and on `"a\u0022b"` | true on both; false for a prefix and for a longer text |
| `text(&arena)` | the view itself without escapes; decoded in the arena with them |
| A loop that reads no value, one value, all values | the same keys each time |
| `item()` over `[]`, `[1]`, `[[],{}]` without reading | false; one; two |
| `take_null()` on `null`, on `1` | true and past it; false, then `take_int()` gives 1 |
| `skip()` and `skip_unchecked()` on `{"a":[1,"]"]}`, a string, a number | the value's whole text, quotes included, and the same next step |
| `skip_unchecked()` with strings full of `\\` and `\"` at each offset 0 to 64 | what `skip()` gives |
| `skip_unchecked()` on `[1 2]`; on `[1` | accepted; `UNEXPECTED_END` |
| `take_int()` on `"x"`, then more calls | `WRONG_TYPE` at the value; zero values; `finish()` gives the first error |
| `over("")`, `over({})` | `UNEXPECTED_END` at 0 |

**The tree:**

| Case | Expected |
|---|---|
| The node table of `[1,{"a":"b"}]` | `kind`, `len`, `get`, `at` and both walks agree with it |
| `at(i)` in a flat array and in one with nested items | every item, null past the end |
| `get` on an array; `as_int` on a string; `root()` of a zero `Document` | null; `WRONG_TYPE`; null |
| Duplicate keys in objects of 2, 8, 9, 64, 65 and 5,000 keys, as the first and last pair | `DUPLICATE_KEY` at the later one; none without a pair |
| `{"a":1,"\u0061":2}` | `DUPLICATE_KEY`, since keys are compared decoded |
| The same with `.keep_duplicates = true` | both members; `get` gives the first |
| A text with more nodes than the first estimate, on `mem::heap` and on an `Arena` | the same tree |
| `mem::failing`; an allocator that fails at its second, third, … call | `OUT_OF_MEMORY`, nothing leaked |
| The input freed after `parse` | every text still readable |

**The writer:**

| Case | Expected |
|---|---|
| `{"a":[1,true,null],"b":{}}`, compact | that text |
| The same with `.indent = 2` | `{\n  "a": [\n    1,\n    true,\n    null\n  ],\n  "b": {}\n}` |
| Each byte 0 to 127 in a string; texts of 0 to 40 bytes with an escape at each place | reads back equal |
| Every case that parses, written by `write_to` and parsed again | an equal tree |
| A fixed buffer exactly large enough, and one byte short | the text; `OUT_OF_MEMORY` |
| Builder emptied between calls | the pieces join to the same text |
| NaN; invalid UTF-8; level 513 | the errors of the writer's table |

**Opt-in.** `[[bench]] void json_test_suite()` in `json_test.cove` reads the directory that the environment variable `JSON_TEST_SUITE` names, such as a clone's `test_parsing/`. Files named `y_` must be accepted and `n_` rejected, with duplicates kept. It prints a line and does nothing when the variable is not set. The suite is not vendored.[^suite]

**By hand:** hover on `Reader` and `Document` in VS Code, and the site's page.

---

## Verification

- **Size:** `git diff main -- lib | grep -E '^\+[^+]' | sed 's/^+//' | grep -cvE '^\s*(//.*|/\*\*.*|\*|\* .*|\*/)?$'`, less the same count for the removed lines (`^-[^-]`), is at most 1,250.
- **While working:** `make test ONLY='std debug'`; after step 3 and once at the end, `make test ONLY='std*'`; after doc comments, `make test ONLY='api*'`; `make test` last. `make test-checked` is not needed, since nothing under `src/` changes.
- **ASan:** in `tests/std`, `../../build/release/cove test --filter json --cflag -fsanitize=address` passes. This checks what a normal run does not: reads past the text.
- **The suite:** one run of `json_test_suite` against a clone of JSONTestSuite reports no wrong file.
- `git diff --stat main -- src` prints nothing.

### The benchmark and its target

`make bench-deps` also fetches, at pinned commits: yyjson 0.13.0 (`6447536015f3d600f3d65323b10976103b337ca7`, MIT), and `twitter.json`, `citm_catalog.json` and `canada.json` from nativejson-benchmark (`478d5727c2a4048e835a29c65adecc7d795360d5`). `run.py --check` names what is missing. The harness generates a fourth text, `records`, of about 4 MB: random objects with strings, numbers and arrays of random lengths. The three files are small enough for the processor to learn their branches in repeated runs, and `records` is not.

| Work | Std | Against |
|---|---|---|
| Parse, keep duplicates | `Document::parse(text, .keep_duplicates = true)` and `free` | yyjson; serde_json's `Value` (Rust); `std.json` (Zig) |
| Parse, the default | `Document::parse(text)` and `free` | yyjson |
| Read | `next()` to the end, numbers converted | none; compared with the row above |
| Take four fields of each status in `twitter.json` | the reader, with `skip()`; with `skip_unchecked()` | yyjson, parse and look up |
| Write compact | `write_to` into a cleared builder | yyjson |

Both sides use `malloc`. The same-answer test compares the count of values, the sum of string lengths and the sum of numbers. serde_json 1.0.151 is in cargo's cache. If its dependencies conflict with the pinned crates offline, leave it out and say so in the plan's notes.

**Target:** with duplicates kept, at least 0.9 of yyjson's speed on every file; by default, at least 0.8. The prototype reached:[^measured]

| GB/s | twitter | citm | canada | random records |
|---|---|---|---|---|
| yyjson | 4.98 | 4.91 | 1.87 | 1.41 |
| tree, duplicates kept, UTF-8 checked | 5.39 | 5.36 | 1.77 | 1.68 |
| tree, the default | 4.25 | 5.06 | 1.78 | 1.45 |
| reader, numbers converted | 3.56 | 3.91 | 1.50 | 1.56 |

**If it is missed:**

- First check the machine code: `objdump -d` of the parse loop must show an indirect jump after the string's `movemask`. If clang has turned the `switch` back into an addition, that is the loss.
- Between 0.7 and the target: record the figures and the gap in `.agents/ssot/json.md`, and go on.
- Below 0.7 on any file: stop after step 7 and ask the user whether to bind yyjson.

The writer has no such rule. Its goal is at least half of yyjson's speed; the untuned prototype wrote at 0.52 to 0.80. `skip_unchecked()` must be faster than `skip()` on the four fields; the prototype's was 1.35 times as fast.

---

## Documentation Impact

- **`docs/std/json.md`,** new: a whole-file example that reads a configuration with the reader; the same with the tree; which to choose. Then steps and helpers, text and escapes, numbers, errors and places, skipping, large objects with a `Map`, writing, writing to a file in pieces, JSON lines through `io::LineReader`, and what is left out. It says plainly that a reader does not find duplicate keys, and that a program must call `finish()`.
- **`docs/rationale/json.md`,** new, with a line in `docs/rationale.md`: why a kind per step, a kept error, a tree beside the reader, duplicates rejected, no lone surrogates; what was not chosen.
- **`mkdocs.yml`:** both pages in `nav`. **`docs/std/README.md`:** an index line, and `json` where "Rules for every module" names sinks and errors, if the text needs it. **`README.md`:** `std::json` in the list of modules.
- **`docs/std/error.md`, `docs/std/string.md`, `docs/std/fmt.md`:** the new codes and functions.
- **`docs/tour/input-output-and-text.md`:** a short example. **`docs/from-c/text-memory-and-containers.md`:** a row for a C JSON library.
- **`docs/performance/`:** contenders, how the inputs are fetched, the new rows. **`bench/CLAUDE.md`:** the new dependencies.
- **`docs/releases.md`,** under Unreleased: the module, and the new functions of `fmt` and `Str`.
- **`ROADMAP.md`:** `std::json` is done; tier 3 is partly done.
- **`.agents/ssot/json.md`,** new, with an index line: the user's decisions, this plan's choices, and gaps: no Neon file, so the portable code is unmeasured on Arm hardware.
- **`.agents/ssot/parsers.md`:** the departures above, and the three speed rules, which hold for the other parsers. This file and `research/parser-conventions.md` were not committed when this plan was written. If they are not on `main`, stop and ask.

Write all prose by [WRITING.md](../WRITING.md).

---

## Potential Challenges

- **An exported `inline` function cannot use a `static` one** (spec 7.5). `scan`'s helpers are therefore exported. Only `static constexpr` objects may be shared.
- **`q += k` looks simpler than the `switch`.** A reader of the code will want to simplify it. The comment says why not, and the benchmark shows it.
- **Overlapping copies in `decode`.** Copying 16 bytes at a time destroys bytes not read yet, once the output is behind the input. Copy the run's length only.
- **The `Builder` of a failed writer.** `spare` returns null after a failure. Test it before writing.
- **Growth of the node array** moves every node. Node pointers kept across it are the likeliest bug; the arena test and ASan find it.
- **Names.** `json::Writer` and `string::Writer` are two types. Import `std::string { Str, Builder }` by list.

---

## Critical Files

- `.agents/ssot/parsers.md` and `research/parser-conventions.md`: the convention and its measurements.
- [lib/std/fmt.cove:2162](../lib/std/fmt.cove#L2162): `scan_decimal`, `eisel_lemire` and `parse_bits`, which the number code follows.
- [lib/std/string.cove:1956](../lib/std/string.cove#L1956): `Builder`, `spare` and `commit`.
- [lib/std/map/group.x86_64.cove](../lib/std/map/group.x86_64.cove): the form of a target file, and its `portable.cove`.
- [lib/std/cli/parser.cove](../lib/std/cli/parser.cove): the form of a module and its doc comments.
- [lib/std/hash.cove:942](../lib/std/hash.cove#L942): `siphash13`, and `SipKey`'s example with `fill_entropy`.
- [bench/compare/source/random_test.cove](../bench/compare/source/random_test.cove): the form of a comparison.
- [docs/conventions/doc-comments.md](../docs/conventions/doc-comments.md) and [docs/conventions/libraries-and-documents.md](../docs/conventions/libraries-and-documents.md).

---

## Non-Goals

- **Input in pieces.** Decided by the user for the first version.
- **Comments, trailing commas, `NaN`, single quotes.** They are not JSON. A program with such files needs another format.
- **Changing a tree.** A program writes changed output with `Writer`.
- **Filling a struct by its fields.** Cove has no reflection; the loop over `key()` is that code.
- **JSON Pointer, JSON Path, schemas.** Each can be a module on top.
- **Parsing in the caller's own buffer.** It would save the copy, 1 to 3% of the time, for a rule about 32 writable bytes after the text.
- **A Neon target file.** It cannot be measured here. The portable code is correct on Arm.
- **Integers written `1.0` or `1e3`.** `as_int` refuses them. ProtoJSON, which allows them, converts from `raw`.
- **The exact text of a number in the tree.** The reader gives it.

---

## Notes

[^direct]: Measured on 2026-12-31 on an AMD Ryzen 9 7900 under WSL2, clang 20, `-O2` with LTO, best of many runs on one core. Both trees used the same scanning code. Over the reader: 3.39 GB/s on twitter.json, 3.79 on citm_catalog.json, 1.46 on canada.json. Directly: 5.79, 5.56 and 1.80, all without the UTF-8 check.
    The study had measured a difference of at most 10%. Its scanning code was the limit then, for both.

[^jump]: The same machine and flags, tree without UTF-8 check. With `q += k`: 3.20 GB/s on twitter.json and 3.07 on citm_catalog.json. With the `switch`, the space rule and the digit rule: 5.79 and 5.56. The digit rule alone took canada.json from 1.55 to 1.80.
    A processor predicts a branch, but not the result of an addition. The string's length came from a load, three compares, a `movemask` and a `ctz`, about a dozen cycles that nothing after it could overlap.
    The gain depends on lengths that repeat. On 36 MB of random records the `switch` was level with the addition or a little faster (1.68 to 1.75 GB/s against 1.69 to 1.73), so it costs nothing where it cannot help.
    A loop over single bytes with a table, yyjson's way, reached 4.65 on twitter.json. AVX2 (`-march=x86-64-v3`) and Clinger's fast path for short decimals gained nothing worth their code.

[^siphash]: With one fixed hash, a sender can prepare thousands of keys for one chain of slots, and the check becomes quadratic. Up to 64 keys the worst case is 2,016 compares, which needs no protection. Sorting the keys was considered: it needs no secret, but costs O(n log n) string compares on every large object.
    A hash of the first and last eight bytes was 4% faster on twitter.json than `Str`'s `hash`, for a second hash function to maintain. A bit filter before the exact check was not faster at all.

[^overlap]: The prototype copied 16 bytes at a time and corrupted the text after the first `\"` of twitter.json.

[^suite]: JSONTestSuite has 318 files, 1.6 MB, under the MIT licence. Most of its size is two files of 100,000 brackets. The groups above cover its cases in one table, which also states the code and offset that the suite does not.
    The prototype's tree and reader agreed with all 283 files that must be accepted or rejected, apart from two valid files with duplicate keys, which the default refuses by the user's decision, and eight with a single value at the top, which the prototype's tree had left out.
    For the 35 files that a parser may treat as it likes, this plan accepts the numbers, except that the tree refuses those too large for a double, and rejects bad encodings, lone halves and the byte order mark.

[^measured]: The machine and flags of the other notes. The rows are single runs' best times, and two runs agreed within about 3%, except that the default on citm_catalog.json once measured 3.74 in a build that differed only in the order of its flags. The random records were 36 MB, not the 4 MB of the benchmark. yyjson was commit `2c91a2b5` and used a block allocated in advance, which was at most 3% faster than `malloc`; the prototype's blocks were allocated in advance too, and it did not test for room before each node.
    If they still exist, the prototypes are in `/tmp/claude-1000/s/748794610763/scratchpad/plan-json`: `js.cove` (the tree), `rd.cove` (the reader), `ex.cove` (skipping) and `w.cove` (the writer), built with `-DJUMP -DWS -DPART`. The plan does not depend on them.

## Implementation Notes

- **The size limit is 1,850 code lines net and 5,400 lines in all (user decision, 2026-12-31).** It replaces the budget of 1,250 and 4,300. The estimate was too low for an API of many small functions, each with a doc comment, a cost and an example. `skip_unchecked()`, the writer's copy of a text's last bytes by words, and the stack table for duplicate keys stay. `lib/` grew by 1,831 code lines and 5,397 lines in all.
- **`docs/performance/results.md` is unchanged.** The full `make bench-compare` run and the full `make test` are the coordinator's, as this run's rules say. The rationale page holds the JSON rows, measured by the JSON benchmarks of `bench/compare` alone.
- **The target.** With duplicates kept, std ran at 0.99, 1.12, 0.90 and 0.89 of yyjson's speed on twitter, citm, canada and records. The last is just below 0.9, and nothing is below 0.7. By default it ran at 0.87, 1.04, 0.90 and 0.81. The writer ran at 0.62, 0.49, 0.81 and 0.76, so citm is at the edge of its goal of 0.5. `.agents/ssot/json.md` records the two gaps.
- **The four fields.** `skip_unchecked()` was 1.4 times as fast as `skip()`. Against yyjson's parse and lookup the reader ran at 0.59 and 0.81.
- **The reader is slower than the tree** on these documents when it steps through everything: `Document::parse` takes 0.63 to 0.86 of its time. The guide says that the reader saves memory, not time.
- **`make bench-deps` deletes nothing.** yyjson and the JSON files go into directories named by their commits, unlike cglm and glm. A `fetched` file marks each as checked.
- **The records are made in `json_test.cove`,** not in the harness, since only that file reads them. So `harness.cove` and `foreign.cove` did not change. `cxx/json.cpp` is a new file.
- **serde_json is built with `float_roundtrip`,** without which its doubles differ from the others' in the last bit.
- **The JSON works keep freed memory in the process.** Without it, the page faults of each parse's fresh blocks took much of every side's time.
- **The tree checks and decodes a string in one pass** (`scan::decode_in_place`). `scan::end_of_string` stops at the first backslash, and the reader goes on with `scan::check_escapes`.
- **The two grammars differ in one code.** The comparison of reader and tree allows the tree an `OUT_OF_RANGE` that the reader does not give, since a replaced byte can make a sample's number too large.
- **Texts in the builder's own memory.** `Writer` measures a text before it writes it. When the text lies in the builder's memory, growth can move it, and a write into the room after the builder's text changes it. Both could pass the measured room. An `assert` now refuses both, and the doc comment gives the rule. The first form of the `assert` came after an indented writer's line break, which could itself grow the builder (audit, round 1). `_quote` now makes room for the comma, the line break, the indent and the string at once, and the rule is: nothing grows the builder between the `assert` and the reading of the text. `write_raw` has the same `assert`. `_size_before` is the only place that says what comes before a key or value. A text that the builder holds already is fine while the builder need not grow. `append_to` follows `Builder::append`'s rule.
- **Small choices that the plan left open:**
    - `take_double()` gives 0 for a number too large, since the reader keeps the error. `as_double()` gives infinity.
    - `END` has no text in `raw`.
    - A first half of a surrogate pair with a wrong second half is `INVALID_ESCAPE` at the first half.
    - A failed call of the writer writes nothing of its value, but the comma before it may stand.
    - `key()` outside an object and `item()` outside an array fail an `assert`. A build without asserts keeps `WRONG_TYPE`.
    - Objects of 9 to 64 keys use a quick hash of their own. The plan named `Str`'s `hash(0)`.
- **A full arena aborts (audit, round 1).** `text()` and `take_text()` allocate from an `Arena`, whose `alloc` aborts without room. The doc comments say so, and the guide gives the size that always has room. Returning an error would depart from `Arena`'s own rule.
- **The test for a byte that ends a string is in one place,** `portable::_stops`, which the writer uses too.
- **Tried and left out:** inlining `eisel_lemire` into `decimal_to_double`, and reading an integer's digits eight at a time. Both were slower.
