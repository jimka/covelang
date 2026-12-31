# std::protobuf, the wire format — Implementation Plan

## Overview

A new standard library module reads and writes the binary format of Protocol Buffers, without a schema. It is written in Cove and depends on nothing outside std:

- `protobuf::Reader` steps through a message field by field and allocates nothing.
- `protobuf::Writer` writes fields into a `string::Builder`.
- `std::protobuf::wire` holds the varint functions, which the runtime for generated messages will share.

This is the first of four links. A runtime for generated messages, the protoc plugin `protoc-gen-cove`, and `import generate proto a::b::c;` follow, each with a plan of its own. A sketch of generated code was built on `std::protobuf::wire` and works, so the next link adds to this module and rewrites nothing.

**Hard budget:** `lib/` grows by at most **720 lines of code net**, and by at most **3,100 lines in all** with doc comments and blank lines. The prototype has 607 lines of code.[^size] Nothing under `src/` changes.

---

## Architecture Decisions

Decided by the user, and not open here:

- `std::protobuf` is built in Cove. The binary format comes first, ProtoJSON later, and there is no text format.
- The settled core of [.agents/ssot/parsers.md](../.agents/ssot/parsers.md): the text is in memory; the reader allocates nothing, keeps its first error, and `finish()` reads and checks the rest; loops over nested values require the level; error codes are shared and places are byte offsets; a writer appends to a `Builder`; what a hostile text can cost has a limit.
- Performance comes first, memory second.

- Accepted from this plan's recommendations on 2026-12-31: a typed read of a field with another wire type is an error, `WRONG_TYPE`; the inside of a `LEN` field that the program never opens is not checked, and the guide says so; `make bench-deps` may download protozero and one map tile at pinned commits, with nothing vendored.

This plan keeps all of the core. Everything else below is a plan choice.

### Where it belongs

`std::protobuf` is a new top-level module. Its precedent is [lib/std/json.cove:132](../lib/std/json.cove#L132): a reader that is a value over a `Str`, a writer over a `Builder`, and a module beneath for the scanning code.

| Module | File | Holds |
|---|---|---|
| `std::protobuf` | `lib/std/protobuf.cove` | `Reader`, `Writer`, `WireType`, `cut_delimited`, `MAX_DEPTH`, `MAX_NUMBER` |
| `std::protobuf::wire` | `lib/std/protobuf/wire.cove` | varints and zigzag |

Two existing modules change first, so that nothing is written twice:

- **`std::text::utf8` gets `is_valid(text)`.** It is the static `is_utf8` of [lib/std/json.cove:1797](../lib/std/json.cove#L1797), moved. `std::json` calls the shared one, and its own goes away.
- **`Builder` gets `as_slice_mut()`,** as [`String` has](../lib/std/string.cove#L1219). The writer needs it to fill in a length after the message's body.

### The words of the format

A *message* is a run of *fields* with nothing around them. A field is a *tag* and a value. The tag is a *varint*, a number written 7 bits a byte, lowest first, with the top bit set in every byte but the last. Its low 3 bits are the *wire type*, and the rest is the field's number.

| Wire type | Value | Used by the `.proto` types |
|---|---|---|
| `VARINT` 0 | a varint | `int32`, `int64`, `uint32`, `uint64`, `sint32`, `sint64`, `bool`, enums |
| `I64` 1 | 8 bytes | `fixed64`, `sfixed64`, `double` |
| `LEN` 2 | a varint length, then that many bytes | `string`, `bytes`, messages, packed repeated numbers |
| `SGROUP` 3, `EGROUP` 4 | fields between a start and an end tag | groups, and `DELIMITED` messages of editions |
| `I32` 5 | 4 bytes | `fixed32`, `sfixed32`, `float` |

The bytes do not say more than that. Whether a `LEN` field is a text, a message or packed numbers is known only to the program.

### `field(level)` reads a whole field at once

`field(level)` reads the next field's tag and value directly inside the message open at `level`, and gives false at that message's end. The message itself is level 0. `number` and `type` describe the field. A `take_` function then gives its value.

```cove
protobuf::Reader r = protobuf::Reader::over(bytes);

while (r.field(0)) {
    switch (r.number) {
    case 1: id = r.take_int32(); break;
    case 2: name = r.take_string(); break;
    case 3: {
        size_t part = r.enter();

        while (r.field(part)) {
            if (r.number == 1) {
                weight = r.take_double();
                break;             // the next field(0) passes the rest of the part
            }
        }

        break;
    }
    default: break;                // an unknown field needs nothing
    }
}

protobuf::Error e = r.finish();
```

- A field that the program does not take needs no call and no second pass: `field` has already moved past it.[^eager]
- A `take_` function may be called twice; it gives the same value.
- `enter()` opens the `LEN` field or group just read, and returns its level.
- When the program left a deeper loop early, `field(level)` first reads and checks what is left of the deeper messages.
- Before the first `field`, after `enter()`, after a loop's end and after an error there is no current field. `type` is then `EGROUP`, and `take_`, `enter`, `item` and `skip` are refused.

### The `take_` functions follow the `.proto` types

There is one for each scalar type: `take_int32`, `take_sint32`, `take_fixed32`, and so on. An enum is read by `take_int32`, as the format says. The program must name the right one, since the bytes cannot tell `int32` from `sint32`.

| Case | Result |
|---|---|
| The field has another wire type | zero or an empty text, and the reader keeps `WRONG_TYPE` at the field's tag[^wrong-type] |
| A 64-bit varint read by `take_int32`, `take_uint32` | its low 32 bits |
| The same by `take_sint32` | zigzag undone on the low 32 bits: the varint `0x100000002` gives 1 |
| Any varint but 0 by `take_bool` | true |

Taking the low 32 bits is the protocol's rule, so that a program built before a field grew to `int64` still reads it. It is the one place where a typed read converts silently.

### Repeated numbers: `item(type)`

A writer may send repeated numbers one field each, or *packed*, as one `LEN` field with the values in a row. The protocol requires a reader to take both, whichever the schema says, and several packed runs for one field. `item` hides the difference:

```cove
case 4:
    while (r.item(protobuf::VARINT)) {
        (void)tags.push(r.take_int32());
    }

    break;
```

- For a field of the wire type asked for, `item` gives true once. For a `LEN` field, it gives true for each value of the run. For any other, the reader keeps `WRONG_TYPE`.
- It takes the wire type because a run does not say which of the three it holds.
- It needs no level. A run holds no fields, so the next `field` always goes on after it, wherever the program left the loop.
- Repeated strings, bytes and messages are never packed. They come as one field each, and need no `item`.

### Unknown fields: `skip()` and `write_raw()`

`skip()` gives the whole field just read, tag included, as a view of the input. A group is read and checked to its end. `w.write_raw(r.skip())` copies it. So a program that passes messages on keeps the fields it does not know.

### What is checked

| Rule | Code | Example, in hexadecimal | Offset |
|---|---|---|---|
| A field's number is 1 or more | `INVALID_SYNTAX` | `00 01` | 0, the tag |
| Wire types 6 and 7 do not exist | `INVALID_SYNTAX` | `0E` | 0 |
| A tag has at most 5 bytes and 32 bits | `INVALID_SYNTAX` | `88 80 80 80 80 00 01` | 0 |
| A varint has at most 10 bytes and 64 bits | `INVALID_SYNTAX` | `08`, nine `FF`, `02` | 1, the varint |
| A value ends before its message does | `UNEXPECTED_END` | `0A 02 61` | 3, the message's end |
| A group's end has its start's number | `MISMATCHED_TAG` | `0B 14` | 1, the end's tag |
| A group's end has a start | `INVALID_SYNTAX` | `0C` | 0 |
| A group ends before the message around it | `UNEXPECTED_END` | `0B` | 1 |
| At most `MAX_DEPTH`, 100, messages and groups are open | `TOO_DEEP` | | the tag of the one too many |
| `take_string`: the text is UTF-8 | `INVALID_ENCODING` | | the first wrong byte |
| The input is shorter than 2 GiB | `OUT_OF_RANGE` | | 0 |

A varint longer than it need be is right: `88 80 80 80 00 01` is field 1 with the value 1. All codes exist in [lib/std/error.cove:77](../lib/std/error.cove#L77), so none is added. 100 levels is the limit of protobuf's C++ and Java, and 2 GiB is the format's own.

### What is not checked

The bytes alone do not say that these are wrong, so the module's doc comment and its guide say plainly that they are not found:

- **The inside of a `LEN` field that the program neither enters nor takes.** It may be a text, a message or a run. Only its length is checked.
- **The values of a packed run that the program does not ask for.**
- **UTF-8 in `take_bytes`.** A program that wants a text calls `take_string`.
- **Anything a schema would say:** missing required fields, unknown enum values, a field given twice. For a number, a string or bytes that is not repeated the last one counts, which an assignment in the loop does by itself. A nested message is merged with the one before it.

### Streams of messages

A message does not hold its own length, so files and sockets put a varint length before each. `cut_delimited(stream)` takes one off: it gives the message, the rest, and an error. `UNEXPECTED_END` means that more bytes are needed, and `rest` is then the whole stream. `Writer::begin_delimited()` writes one.

### The writer closes the gap when the length is known

A `LEN` field starts with its length, which the writer does not know when a message begins. `begin_message` leaves one byte for it. `end_message` fills it in. A body of 128 bytes or more needs a longer length, and is then moved by 1 to 4 bytes.[^gap]

| Way to write 98,875 bytes in 2,000 messages | Time |
|---|---|
| Leave one byte, move the longer bodies | 36.8 µs |
| Compute all sizes first | 30.0 µs |
| Write from the end backwards, then copy | 20.6 µs |
| protozero | 112 µs |

The two faster ways need the whole message in memory or its fields in reverse, which only generated code can give. The next link chooses between them. Its choice does not touch this writer.

### The writer's rules

- The functions mirror the reader's: `write_int32(number, value)` and its like, `begin_message(number)` and `end_message()`, `begin_group(number)` and `end_group()`.
- In a packed run the same functions write the value alone: `begin_packed(4)`, `write_int32(4, 300)`, `write_int32(4, 7)`, `end_packed()`.
- A value that is 0 is written like any other. Leaving out defaults is a rule of the schema, so it is the program's.
- `write_string` checks UTF-8. `write_bytes` does not.
- A builder over a fixed buffer can be filled to its last byte.
- An array of `fixed32`, `fixed64`, `float` or `double` can be written packed in one copy, `w.write_bytes(4, string::bytes_of(prices))`, since Cove's targets store numbers as the format does.

| Mistake | Result |
|---|---|
| A number that is 0 or above `MAX_NUMBER`, 2^29 − 1 | the builder fails with `INVALID_SYNTAX` |
| A string that is not UTF-8 | `INVALID_ENCODING` |
| Level 101 | `TOO_DEEP` |
| A text or a body of 2 GiB or more | `OUT_OF_RANGE` |
| `end_message` with none open, or with a group open | an `assert`; without asserts the builder fails with `INVALID_SYNTAX`, and no memory is written wrongly |
| The builder cleared inside a message | the same |
| `finish` with one open; `end_group` for a message; a text, message or group in a packed run | an `assert`; without asserts the bytes are wrong, but no memory is |
| A text that lies in the builder's own memory | an `assert`; without asserts it may be read after the builder has moved, as in `std::json` |

### The reader's hot functions are always inlined

`field`, `_read`, `item` and `wire::read_varint` are declared `[[gnu::always_inline]] inline`. They are std's first. `inline` alone is a hint, and clang declines it here: the functions are large, but nearly all of each folds away or predicts well where it is called. Reading the catalog then takes 75 µs instead of 54. The caller cannot ask for it either, since `[[inline]]` does not go before the condition of a `while`. A comment at each says so, and `.agents/ssot/inlining.md` records it.

The writer uses plain `inline`, with `[[inline]]` at the calls inside it that the snippets below mark.

### Differences from the other parsers

None is from the settled core.

| `std::json` and `std::xml` | Here | Why |
|---|---|---|
| `next()` gives a `Kind` | only `field(level)` | the bytes hold no other kind of step |
| `raw`, `text()`, `is()` | `take_` functions | nothing is escaped, and a type must be named |
| all of the text is checked | not the inside of a `LEN` field | only the program knows what it is |
| a typed read never converts | 32-bit reads take the low 32 bits | the protocol requires it |
| the piece stays readable after a wrong typed read | there is no current field after an error | one state for all errors; `number` stays |
| a loop over nested values takes a level | `item` takes the wire type | a run is not nesting |

---

## Public API

`lib/std/protobuf/wire.cove`:

```cove
enum : size_t { MAX_VARINT = 10 };

[[gnu::always_inline]] inline (const char *, uint64_t) read_varint(const char *p, const char *end);
inline size_t varint_size(uint64_t value);
inline char *write_varint(char *out, uint64_t value);
inline uint64_t zigzag(int64_t value);
inline int64_t unzigzag(uint64_t value);
```

`read_varint` gives the place after the varint, or null when it is cut off or wrong.

`lib/std/protobuf.cove`, which passes on `Error` from `std::error` and `Str` as `std::json` does:

```cove
enum : size_t { MAX_DEPTH = 100 };
enum : uint32_t { MAX_NUMBER = (1 << 29) - 1 };
enum WireType : uint8_t { VARINT, I64, LEN, SGROUP, EGROUP, I32 }

struct Reader { uint32_t number; WireType type; uint32_t depth; /* private fields */ }

impl Reader {
    static inline Self over(Str text);
    [[discardable, gnu::always_inline]] inline bool field(size_t level);
    inline size_t enter();
    [[discardable, gnu::always_inline]] inline bool item(WireType type);
    inline int32_t take_int32();
    inline int64_t take_int64();
    inline uint32_t take_uint32();
    inline uint64_t take_uint64();
    inline int32_t take_sint32();
    inline int64_t take_sint64();
    inline bool take_bool();
    inline uint32_t take_fixed32();
    inline uint64_t take_fixed64();
    inline int32_t take_sfixed32();
    inline int64_t take_sfixed64();
    inline float take_float();
    inline double take_double();
    inline Str take_bytes();
    inline Str take_string();
    [[discardable]] Str skip();
    Error error() const;
    size_t offset() const;
    [[discardable]] Error finish();
}

(Str, Str, Error) cut_delimited(Str stream);    // the message, the rest, the error

struct Writer { /* private fields */ }

impl Writer {
    static inline Self over(Builder *out);
    inline void write_int32(uint32_t number, int32_t value);
    inline void write_int64(uint32_t number, int64_t value);
    inline void write_uint32(uint32_t number, uint32_t value);
    inline void write_uint64(uint32_t number, uint64_t value);
    inline void write_sint32(uint32_t number, int32_t value);
    inline void write_sint64(uint32_t number, int64_t value);
    inline void write_bool(uint32_t number, bool value);
    inline void write_fixed32(uint32_t number, uint32_t value);
    inline void write_fixed64(uint32_t number, uint64_t value);
    inline void write_sfixed32(uint32_t number, int32_t value);
    inline void write_sfixed64(uint32_t number, int64_t value);
    inline void write_float(uint32_t number, float value);
    inline void write_double(uint32_t number, double value);
    inline void write_bytes(uint32_t number, Str bytes);
    inline void write_string(uint32_t number, Str text);
    void write_raw(Str fields);
    inline void begin_message(uint32_t number);
    inline void end_message();
    inline void begin_packed(uint32_t number);
    inline void end_packed();
    void begin_group(uint32_t number);
    void end_group();
    void begin_delimited();    // ended by end_message()
    Error finish();
}
```

`lib/std/text/utf8.cove` and `lib/std/string.cove`:

```cove
inline bool is_valid(Str text);          // std::text::utf8
inline Slice<char> as_slice_mut();       // impl Builder
```

---

## Internal Structure

**`read_varint`.** The path for one byte comes first, and the loop starts at the second byte. Both matter. Unrolled forms and a form that reads 8 bytes at a time were slower on real messages.

```cove
if (__builtin_expect(p < end && (unsigned char)*p < 0x80, 1)) {
    return p + 1, (uint64_t)*p;
}

if (p >= end) {
    return nullptr, 0;
}

uint64_t value = *p & 0x7F;
p++;

for (uint32_t shift = 7; p < end && shift < 70; shift += 7) {    // 70: 10 bytes of 7 bits
    uint64_t byte = (unsigned char)*p;
    p++;
    value |= (byte & 0x7F) << shift;

    if (byte < 0x80) {
        if (shift == 63 && byte > 1) {    // the tenth byte holds only the 64th bit
            break;
        }

        return p, value;
    }
}

return nullptr, 0;
```

`varint_size` is `((63 - __builtin_clzll(value | 1)) * 9 + 73) / 64`, which has no branch.

**`Reader`'s fields.** About 480 bytes, of which `over` leaves `_outer` unset. Clearing it cost 4 ns, a sixth of the time for a 29-byte message.

```cove
struct Reader {
    uint32_t number;
    WireType type;             // EGROUP: no current field
    _Items _items;             // _ONE: item() has not been asked; _RUN: in a packed run; _NONE: item() has given all
    uint32_t depth;
    Error _error;
    uint64_t _value;           // the number, or the length of a LEN field
    const char *_bytes;        // a LEN field's bytes; in a run, the next value
    const char *_at;           // after the current field; after an error, its place
    const char *_end;          // the end of the innermost message
    const char *_field;        // the current field's tag
    const char *_text;
    uint32_t _outer[MAX_DEPTH];    // for each open level: a message's outer end as an offset, or GROUP | number
}
```

`GROUP` is the top bit, `0x80000000`. An offset never has it, because `over` refuses 2 GiB.

**`_read`,** which `field` calls once the level is right:

1. At `_end`, call `_close`: for a message, restore the outer end from `_outer` and lower `depth`; for a group, `UNEXPECTED_END`; at level 0, only give false.
2. Read the tag, by hand for one byte and by `read_varint` for more. Refuse a tag below 8, above `UINT32_MAX`, or longer than 5 bytes.
3. For `VARINT` and `LEN`, read the varint into `_value`. For `LEN`, set `_bytes` and move `_at` past the bytes.
4. For `I64` and `I32`, copy the bytes into `_value`, which was set to 0.
5. For the rest, call `_group`, `gnu::noinline`. A start pushes the level at once. So when the program does not enter the group, the next `field` finds `depth` too great and reads the group through. An end pops the level and gives false. Types 6 and 7 are refused.

`over` and `_close` set `_items` to `_ONE`, so that `item` without a current field meets `EGROUP` and is refused, rather than giving a silent false.

`_leave(level)`, `gnu::noinline`, calls `_read` until `depth` is `level`. It does not recurse, so a deep message uses no stack.

`_fail(code, place)`, `gnu::cold`, keeps the first error, sets `_at` to its place and `_end` to `_at`, and clears the current field. Every later `_read` then stops at step 1. `_refuse_varint(p, end)` finds out why `read_varint` gave null: `UNEXPECTED_END` at `end` when the varint has fewer than 10 bytes and all have the top bit, else `INVALID_SYNTAX` at `p`.

**`Writer`.** `_begin` makes room and writes the tag; `_end` commits. When less than the most a field can take is left, it asks for the exact size, so that a fixed buffer can be filled.

```cove
inline char *_begin(uint32_t number, WireType type, size_t most, size_t size) {
    Builder *out = self._out;

    if (__builtin_expect(number - 1 >= MAX_NUMBER, 0)) {
        out.fail(error::from_std(error::INVALID_SYNTAX));
    }

    uint32_t tag = number << 3 | type;
    size_t room = most + 5;    // 5: the longest tag

    if (__builtin_expect(out.capacity() - out.len() < room, 0)) {
        room = size + (self._packed ? 0 : wire::varint_size(tag));
    }

    [[inline]] char *p = out.spare(room);

    return p == nullptr || self._packed ? p : wire::write_varint(p, tag);
}
```

`_open[MAX_DEPTH]` holds where each open body starts, or bit 63 with the number for a group. `_push` stores 0 when the builder had already failed. `end_message` sends 0, and every body of 128 bytes or more, to `_end_long`, `gnu::noinline`:

```cove
inline void end_message() {
    [[inline]] size_t start = self._pop();
    size_t len = self._out.len() - start;

    if (__builtin_expect(start == 0 || len >= 0x80, 0)) {    // 0x80: the first length of two bytes
        self._end_long(start, len);

        return;
    }

    self._out.as_slice_mut()[start - 1] = (char)len;
}
```

`_end_long` returns when the builder has failed. It refuses a `start` that is no place in the builder, which covers a group's mark, a cleared builder and no open message, all by `start - 1 >= len()`. Then it takes `varint_size(len) - 1` more bytes, moves the body with `memmove`, and writes the length.

**How the next link builds on this.** Generated code is a `switch` over whole tags that calls `wire::read_varint` with the place in a local variable. It passes unknown fields through `Reader::over(rest)`, `field(0)` and `skip()`. When it fails, it runs a `Reader` over the innermost message to find the code and the place. In the prototype this shape read the catalog at 3.5 GB/s, 1.9 times `Reader`'s speed.

---

## Ordered Implementation Steps

Steps 1 to 6 are one commit each, with their tests. Write a step's tests first, from `## Expected Behaviour`. Run `make PROFILE=release` once at the start.

After each of steps 1 to 5, `python3 tools/style_check.py lib`, `build/release/cove fmt --check <file>` and `python3 tools/docs/gen_api.py --doc-format build/release/cove <module>` pass. Every public declaration gets the doc comment that [docs/conventions/doc-comments.md](../docs/conventions/doc-comments.md) asks for, with `Cost:` and `Example:`.

1. **`utf8::is_valid`.** Move `is_utf8` from `lib/std/json.cove` to `lib/std/text/utf8.cove`, under its new name and `inline`. Read the 8 bytes with `memcpy`, since `std::text::utf8` does not import `std::fmt`. Call it at [json.cove:2278](../lib/std/json.cove#L2278) and [json.cove:2325](../lib/std/json.cove#L2325). Checks: `grep -rn is_utf8 lib` prints nothing; the JSON tests pass; the JSON write rows of `bench/compare`, before and after in turn, differ by at most 3%.
2. **`Builder::as_slice_mut`** in `lib/std/string.cove`, after `Builder::as_str` ([string.cove:2169](../lib/std/string.cove#L2169)). It returns the bytes written so far, without the spare ones. Check: `string_test.cove` passes.
3. **`std::protobuf::wire`,** with `wire_test.cove`.
4. **`Reader` and `cut_delimited`,** with the table of cases and the judge. In `lib/std/error.cove`, name `std::protobuf` in the comments of `TOO_DEEP`, `WRONG_TYPE` and `MISMATCHED_TAG`; the messages stay as they are. Check: the tests pass, also under ASan and UBSan.
5. **`Writer`.** Check: the tests pass, also under ASan and UBSan.
6. **Benchmark,** as `## Verification` describes. Tune against the target.
7. **Documents,** as in `## Documentation Impact`, then `make PROFILE=release api-docs`. Check: `make docs`.
8. **Records:** the files under `.agents/ssot/`, `ROADMAP.md` and `docs/releases.md`.

The full `make test` and the published benchmark rows belong to the coordinator, once at the end.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Create | `lib/std/protobuf.cove`, `lib/std/protobuf/wire.cove` |
| Modify | `lib/std/text/utf8.cove`, `lib/std/json.cove`, `lib/std/string.cove`, `lib/std/error.cove` |
| Create | `tests/std/source/protobuf_test.cove`, `tests/std/source/protobuf/cases.cove`, `tests/std/source/protobuf/wire_test.cove` |
| Modify | `tests/std/source/text/utf8_test.cove`, `tests/std/source/string_test.cove` |
| Create | `bench/compare/source/protobuf_test.cove`, `bench/compare/cxx/protobuf.cpp`, `bench/compare/protobuf.sha256` |
| Modify | `Makefile`, `bench/compare/run.py`, `bench/compare/source/foreign.h`, `bench/CLAUDE.md` |
| Create | `docs/std/protobuf.md`, `docs/rationale/protobuf.md` |
| Modify | `docs/std/README.md`, `docs/std/error.md`, `docs/std/string.md`, `docs/std/text.md`, `docs/rationale.md`, `mkdocs.yml`, `README.md` |
| Modify | `docs/tour/input-output-and-text.md`, `docs/tour/tests-and-benchmarks.md`, `docs/from-c/text-memory-and-containers.md`, `docs/releases.md` |
| Modify | `docs/performance.md`, `docs/performance/contenders.md`, `docs/performance/how-it-measures.md` |
| Create, generated | `docs/api/std/protobuf.md`, `docs/api/std/protobuf/wire.md` |
| Modify, generated | `docs/api/README.md` and the pages of `std::error`, `std::json`, `std::string` and `std::text::utf8` |
| Modify | `ROADMAP.md`, `.agents/ssot/README.md`, `.agents/ssot/protobuf.md`, `.agents/ssot/parsers.md`, `.agents/ssot/json.md`, `.agents/ssot/inlining.md`, `.agents/ssot/benchmarks.md`, `.agents/ssot/errors.md` |

---

## Expected Behaviour

All cases are unit tests in `tests/std/source/`.

**The table of cases,** `protobuf/cases.cove`: a text, its code (0 for a right one) and the offset. Every example in "What is checked" is a row, and these, among about 40:

| Bytes | Code | Offset |
|---|---|---|
| none | 0 | 0 |
| `08 96 01` | 0 | 3 |
| `08` | `UNEXPECTED_END` | 1 |
| `08 80` | `UNEXPECTED_END` | 2 |
| `09`, 7 bytes | `UNEXPECTED_END` | 8 |
| `0D`, 3 bytes | `UNEXPECTED_END` | 4 |
| `88 80 80 80 40 01`, a tag above 32 bits | `INVALID_SYNTAX` | 0 |
| `F8 FF FF FF 0F 01`, the greatest number | 0 | 6 |
| `08`, nine `FF`, `01` | 0 | 11 |
| `08`, nine `FF` | `UNEXPECTED_END` | 10 |
| `08`, nine `FF`, `81 01` | `INVALID_SYNTAX` | 1 |
| `0A 80 80 80 80 10`, a length of 4 GiB | `UNEXPECTED_END` | 6 |
| `0B 08 01 0C` | 0 | 4 |
| `0B 0B 0C` | `UNEXPECTED_END` | 3 |
| 100 groups in each other | 0 | 200 |
| 101 | `TOO_DEEP` | 100 |

Every row goes through four ways, each with the row's code and offset. Each text is a heap block of its exact size, so that ASan sees a read past it.

1. `finish()` alone.
2. `field`, the matching `take_`, and `enter` for groups.
3. `field` and `skip()`. The views lie end to end and cover the text.
4. `field`, `enter` for groups, one `field` inside, and out again.

**The judge.** A second, recursive reader in the test, which shares no code with the module, must agree with `finish()` on what is right. Its texts are one sample that holds every construct: each truncation, and at each place a byte removed, and a byte replaced by and preceded by each of the 256 values. At least a tenth of the texts must be right, and a tenth wrong.

**The reader:**

| Case | Expected |
|---|---|
| Two messages deep, leaving the inner loop at each of its fields | the outer loop sees every one of its fields |
| `field(1)` after it gave false | false; the outer loop goes on |
| A message whose inside is wrong, not entered; entered | no error; the error, at its place in the whole text |
| A value that runs past its message, though not past the text | `UNEXPECTED_END` at the message's end |
| `take_int32` on -5, 10 bytes; on 2^32 + 7 | -5; 7 |
| `take_sint32` on the varint `0x100000002` | 1 |
| `take_bool` on 2^33 | true |
| `take_float`, `take_double` on a NaN with a payload, -0.0, infinity | the same bits |
| `take_int32` on a `LEN` field in the middle | 0, `WRONG_TYPE` at that field's tag, then no more fields |
| A `take_`, `enter`, `item` or `skip` before `field`, after `enter`, after the end | `WRONG_TYPE` |
| `take_string` on `a\xFFb`; `take_bytes` on it | `INVALID_ENCODING` at the `\xFF`; the three bytes |
| `item(VARINT)` on one value; a run of 3; an empty run; two runs and one value for one number | 1; 3; none; all in order |
| `item` again, after it gave false at the end of a field or a run | false, no error |
| A run left after its first value | the next `field` gives the next field |
| `item(I32)` on a run of 6 bytes | one value, then `UNEXPECTED_END` at the run's end |
| `item(VARINT)` on an `I32` field | `WRONG_TYPE` |
| 100 messages entered; 101 | read; `TOO_DEEP` at the tag of the last |
| `over((Str){})` | no fields, no error |

`OUT_OF_RANGE` for 2 GiB is tested with a `Str` whose length is 2^31 over a short array, since `over` refuses it before it reads a byte.

**`cut_delimited`:**

| Stream | Message, rest, error |
|---|---|
| `02 08 01 00` | `08 01`, `00`, none |
| `00` | empty, empty, none |
| empty; `80`; `02 08` | empty, the whole stream, `UNEXPECTED_END` |
| ten `FF` | empty, the whole stream, `INVALID_SYNTAX` |
| `80 80 80 80 08`, 2 GiB | empty, the whole stream, `OUT_OF_RANGE` |

**The writer:**

| Case | Expected |
|---|---|
| Each `write_` with 0, 1, -1 and the type's limits, for the numbers 1, 15, 16 and `MAX_NUMBER` | reads back equal; the bytes of `write_int32(1, 150)` are `08 96 01` |
| Bodies of 0 to 300, and around 16,384 and 2^21 bytes, one and three levels deep | read back equal; each length in its shortest form |
| Packed runs of 0, 1 and 1,000 values of each wire type | read back by `item`; the empty run is a `LEN` field of length 0 |
| Groups in messages and messages in groups | read back equal |
| `write_raw(r.skip())` for every field of the sample | the sample again |
| A fixed buffer of every capacity from 0 to 64 for one message | the same bytes when it fits; else `OUT_OF_MEMORY`, nothing written past it, and `end_message` writes nothing |
| Numbers 0 and 2^29; a string that is not UTF-8; level 101 | the codes of "The writer's rules" |
| `begin_delimited`, twice | `cut_delimited` gives both |

The rows of asserts are tested with `test::expect_abort` when `test::debug_checks()` holds. In the run `--release`, the same cases check that the builder has failed, for the rows that say so.

**`utf8::is_valid`:** texts of 0 to 40 bytes with a two-byte character, or half of one, at each place. **`Builder::as_slice_mut`:** empty, on the heap, and over a fixed buffer; its length leaves out the spare bytes.

**By hand:** hover on `Reader` in VS Code, and the site's page.

---

## Verification

- **Size:** `git diff main -- lib | grep -E '^\+[^+]' | sed 's/^+//' | grep -cvE '^\s*(//.*|/\*\*.*|\*|\* .*|\*/)?$'`, less the same count for the removed lines (`^-[^-]`), is at most 720.
- **While working:** `make test ONLY='std debug'`; after step 5, `make test ONLY='std*'`; after doc comments, `make test ONLY='api*'`. `make test-checked` is not needed, since nothing under `src/` changes.
- **ASan and UBSan:** in `tests/std`, `../../build/release/cove test --filter protobuf --cflag -fsanitize=address,undefined` passes.
- `git diff --stat main -- src` prints nothing.

### The benchmark and its target

The contender is protozero, Mapbox's C++ reader and writer. It is the only common library of this layer: without a schema, field by field.[^contenders] `make bench-deps` fetches it and one test file at pinned commits. Nothing is vendored.

| What | Pin | Licence |
|---|---|---|
| protozero 1.8.2, headers only, `https://github.com/mapbox/protozero.git` | tag `v1.8.2`, commit `af2f6e274e0a873a00e34d8c9ab99fca76898047` | BSD-2-Clause, a part Apache-2.0 |
| `mapbox/mvt-fixtures/<commit>/real-world/osm-qa-astana/12-2860-1368.mvt` from `raw.githubusercontent.com`, 1,046,582 bytes, a vector tile of OpenStreetMap data | commit `54e216ce6bb52c8ceee97b2b9f65438d8eb67b34`, SHA-256 `aab8ef3a432d9a08dbef92a4f75956087a45fe1a6dfc610974306af42f3d7386` | no licence file; OpenStreetMap's data is ODbL. Only downloaded |

- **`Makefile`:** `PROTOZERO_VERSION`, `PROTOZERO_COMMIT`, `PROTOZERO_REPO`, `PROTOZERO_DIR` and `PROTOZERO_STAMP` after pugixml's form ([Makefile:370](../Makefile#L370)); `MVT_COMMIT`, `PROTOBUF_DATA_URL`, `PROTOBUF_FILES`, `PROTOBUF_SUMS`, `PROTOBUF_DIR` and `PROTOBUF_STAMP` after the XML documents' ([Makefile:375](../Makefile#L375)). Both stamps go into `bench-deps`, and both directories into `BENCH_ENV`.
- **`run.py`:** the two directories, their check for `fetched`, `protobuf.o` compiled as `xml.o` is with `-I<PROTOZERO_DIR>/include`, and protozero's version in the list of libraries, read from `include/protozero/version.hpp`.

`protobuf_test.cove` makes `items` itself: 2,000 messages with ids, names, prices, packed and nested fields, 98,875 bytes.

| Work | Std | protozero |
|---|---|---|
| Read, `items` and the tile | every field by its type, `take_string` | the same, without a check of UTF-8, which it has not |
| Packed varints, 20,000 of 1 to 10 bytes | `item` | `get_packed_uint64` |
| Write `items` | `Writer` over a builder that keeps its memory | `pbf_writer` over a `std::string` that keeps its memory |
| Copy the tile | read and write each field | the same |
| One message of 29 bytes | read | read |

The same-answer test compares the count of fields, the bytes of texts, the sum of numbers, and the written bytes. A second test takes the judge's changed texts, without groups, which protozero does not read, and requires the same answer to whether each is right.

**Target:** read at least as fast as protozero on `items` and the tile; write at least 2 times and copy at least 1.2 times as fast. The prototype:[^measured]

| Work | Prototype | protozero |
|---|---|---|
| read, `items` | 54 µs | 62 to 68 µs |
| read, tile | 1.2 to 1.3 ms | 1.2 to 1.4 ms |
| packed varints, 1 to 10 bytes | 48 to 71 µs | 122 to 132 µs |
| write, `items` | 37 µs | 112 µs |
| copy, tile | 1.9 to 2.0 ms | 2.5 to 2.7 ms |
| one message of 29 bytes | 24 ns | 17 to 19 ns |

The last row is not a target. The 5 ns are the reader's larger state, which pays from the second message on.

**If the target is missed:** compare `read_varint` and `_read` with the forms above first. Within 10% of protozero, record the figures in `.agents/ssot/protobuf.md` and go on. Further behind, stop after step 6 and report.

---

## Documentation Impact

- **`docs/std/protobuf.md`,** new: a whole-file example that writes a message and reads it back; which `take_` for which `.proto` type, as a table; levels and leaving a loop; repeated numbers; unknown fields; streams; errors and places; the two lists of what is and is not checked; writing; what is left out. It says that a program must call `finish()`, and that generated messages are planned.
- **`docs/rationale/protobuf.md`,** new, with a line in `docs/rationale.md`: why a field is read whole, why `item` takes a wire type, why the writer moves long bodies, and the cost beside protozero.
- **`mkdocs.yml`:** both pages in `nav`, after XML's ([mkdocs.yml:267](../mkdocs.yml#L267), [mkdocs.yml:338](../mkdocs.yml#L338)). **`docs/std/README.md`, `README.md`, `docs/tour/tests-and-benchmarks.md`:** `std::protobuf` in the lists of modules.
- **`docs/std/error.md`:** `MISMATCHED_TAG` also comes from `std::protobuf`. **`docs/std/string.md`:** `Builder::as_slice_mut`. **`docs/std/text.md`:** `utf8::is_valid`.
- **`docs/tour/input-output-and-text.md`:** a short example. **`docs/from-c/text-memory-and-containers.md`:** a row for nanopb's and protobuf-c's hand-written decoding.
- **`docs/performance.md`, `docs/performance/contenders.md`, `docs/performance/how-it-measures.md`, `bench/CLAUDE.md`:** protozero, the tile and `items`.
- **`docs/releases.md`,** under Unreleased: `std::protobuf`, `utf8::is_valid`, `Builder::as_slice_mut`.
- **`ROADMAP.md`:** `std::protobuf` is in progress, its reader and writer done.
- **`.agents/ssot/protobuf.md`:** the choices above, the figures, and what the next link must know: generated code shares `wire`, the fast ways to write lengths, and that `finish()` does not look inside `LEN` fields. **`.agents/ssot/README.md`:** its line.
- **`.agents/ssot/parsers.md`:** a column for `std::protobuf`, the differences, and that `utf8::is_valid` is shared. **`.agents/ssot/json.md`:** where the check now is. **`.agents/ssot/inlining.md`:** the four functions that are always inlined, and why. **`.agents/ssot/errors.md`** and **`.agents/ssot/benchmarks.md`:** one line each.

Write all prose by [WRITING.md](../WRITING.md).

---

## Potential Challenges

- **Shared files.** The plan for `std::ini` also changes `error.cove`, `mkdocs.yml`, `ROADMAP.md`, `parsers.md` and the index pages. Keep each change to its own lines. This plan adds no error code, so the two do not compete for numbers.
- **Speed depends on inlining.** Without `gnu::always_inline` on `field`, `_read`, `item` and `read_varint`, reading `items` is 1.4 times slower. Do not remove it as a clean-up.
- **A `break` inside a `switch` leaves the `switch`, not the loop.** The guide's example of leaving a loop early uses `if`, as the one above does.
- **`std::libc::string` and `std::string` bind the same name.** Import the first `as cstring`, as `std::json` does.
- **`Reader` takes about 480 bytes and `Writer` about 820.** A program keeps one and passes a pointer.
- **Two builds of the same code differ by 2 to 4%.** Compare forms with `-falign-functions=64` before acting on less, and time each work alone.

---

## Critical Files

- [lib/std/json.cove:132](../lib/std/json.cove#L132) and [lib/std/json.cove:1850](../lib/std/json.cove#L1850): the reader and the writer to follow.
- [lib/std/string.cove:2010](../lib/std/string.cove#L2010): `Builder`, above all `spare` ([:2475](../lib/std/string.cove#L2475)) and `commit`.
- [lib/std/csv.cove:1587](../lib/std/csv.cove#L1587): the assert that a text is not in the builder's memory, for `write_bytes`.
- [lib/std/text/utf8.cove:226](../lib/std/text/utf8.cove#L226): `validate`, whose result gives the place of the first wrong byte.
- [tests/std/source/xml_test.cove](../tests/std/source/xml_test.cove) and [tests/std/source/xml/cases.cove](../tests/std/source/xml/cases.cove): the form of the tests.
- [bench/compare/source/xml_test.cove](../bench/compare/source/xml_test.cove) and [bench/compare/cxx/xml.cpp](../bench/compare/cxx/xml.cpp): the form of the benchmark.
- `.agents/ssot/parsers.md`, `.agents/ssot/protobuf.md`, `.agents/ssot/inlining.md` and `research/protobuf.md`.
- The format: <https://protobuf.dev/programming-guides/encoding/>.

---

## Non-Goals

- **Generated messages, `protoc-gen-cove`, `import generate`, ProtoJSON.** The later links.
- **The text format.** Decided by the user.
- **A tree of unknown fields.** `skip()` gives their bytes.
- **Input in pieces.** `cut_delimited` splits a stream into messages, and each must be in memory.
- **A typed read that treats a wrong wire type as an unknown field.** Generated code will do so, since it knows the schema. In hand-written code it is far more often a mistake.
- **Messages nested deeper than 100, or of 2 GiB and more.** Other implementations refuse them too.
- **Google's conformance suite.** It tests generated messages and needs protoc. Its cases for this layer are rows of the table.

---

## Notes

[^size]: The prototype has 56 lines in `wire` and 551 in the module. 17 of them are the check for ASCII, which moves from `std::json` and so nets to almost nothing.
    About 620 lines are added and 20 removed. The budget leaves 20% for what the prototype lacks: asserts, the wording of private helpers, and changes from tuning.
    About 68 functions with 26 lines of doc comment each, plus the code and blank lines, give some 2,800 lines in all.
    Earlier plans for std modules were up to 43% too low, but had no complete prototype to count.

[^eager]: A reader that only notes where the value starts, and decodes it in `take_`, was 10 to 20% slower. It decodes the varint twice, once to take it and once to pass it.

[^wrong-type]: The settled convention says that a typed read never converts silently. Generated code in every language treats such a field as unknown instead. The reader cannot, because the program has already asked for the value.

[^gap]: With 60 levels around the same 98,875 bytes, so that each level moves them again, writing took 53 µs.
    protozero reserves 5 bytes for each length and always moves the body. Leaving a length of 5 bytes unmoved would be valid too, but makes small messages larger and their bytes differ from other writers'.

[^contenders]: upb, protobuf C++ and prost read into generated structs, so they are contenders for the next link. nanopb can read without a schema, but through a callback per read, and is made for small memory rather than speed. Zig's standard library has no protobuf.

[^measured]: On a Ryzen 9 7900 with clang 20 at `-O2`, whole-program optimization, no asserts, each work alone, the best of 600 rounds, on 2026-12-31. `bench/compare` interleaves the two sides, which made both slower in a trial, so its figures may be lower.
    A reader with a separate value for each nested message, without levels, was 7 to 14% faster. That is too little to leave the convention, and a loop left early would then need care from the program.
    The prototype agreed with the judge on all texts, also under ASan and UBSan. If it still exists, it is in `/tmp/claude-1000/s/748794610763/scratchpad/plan-protobuf/p`: `source/fin/` and its tests. The plan does not depend on it.


---

## Implementation Notes

- **The targets hold.** Against protozero, by `bench/compare` with the default flags over seven rounds: reading `items` 1.26 to 1.31 times as fast and the tile 1.52 to 1.55, where 1 was wanted; writing 2.2 to 3.0, where 2 was; copying 1.67 to 1.74, where 1.2 was. Reading one item alone is at 0.67 to 0.73, which had no target. `.agents/ssot/protobuf.md` has the table.
- **`docs/performance/results.md` is unchanged.** The full `make bench-compare` and the full `make test` are the coordinator's, as this run's rules say.
- **`std::json` after the move** of its test for ASCII: writing its four documents took 0.2% and 0.3% less, 1.8% more and 2.3% less time, within the 3% allowed.
- **The size.** `lib/` grows by 621 lines of code net, of 720 allowed, and 2,594 in all, of 3,100 allowed. Nothing under `src/` changes.
- **The sketch of generated code** from the plan's prototype compiles against the finished modules without a change of their API, and passes its test. On `items`, its `switch` over whole tags takes 27 µs, `Reader` 57 µs and protozero 70 µs, in the prototype's own timing program.
- **What differs from the snippets above,** none in what a caller sees:
    - `_read` and `item` share one function, `_number`, for a varint or a fixed number. The snippets had the code twice.
    - `item` asserts that its type is one of the three that can be packed, and sets `type` for every value of a run.
    - `cut_delimited` accepts a stream without data.
    - `end_message` and `end_packed` share `_end_body`. Ending a run with `end_message` fails an `assert`, as does `begin_group` in a run.
- **After a failure inside a message,** `end_message` appends nothing, but may still fill in the length of a body that fit. The plan's own snippet does so, though its rules say that nothing is written. The builder has failed by then, and `finish()` says so.
- **Calls of the writer in a wrong order.** The table above lets some leave wrong bytes without asserts. They now all fail the builder with `INVALID_SYNTAX`, as the coordinator asked afterwards: `finish` with one open, any `end_` function for another kind or for none, `begin_delimited` inside a message, and anything but numbers in a packed run. An open run has a mark in `_open`, as a group has, and an `end_` function takes its own mark away, so that any other is found by the check for long bodies. A single field for what is open innermost, in place of the flag `_packed`, was tried: writing `items` took 82 µs instead of 48, since the compiler no longer knew when a field needs a tag. With the flag, writing took 45 µs where it took 46 before, and copying the tile 2.00 ms where it took 2.01, the middle of six rounds. The tests of the mistakes cover each case, and eleven of them failed before.
- **A cleared builder** is found by `end_message` only while it holds fewer bytes than the message's start. The guide says so, and `.agents/ssot/protobuf.md` lists the gap.
- **The assert that a text lies outside the builder's memory** follows `std::csv` and `std::xml`, as the plan says. With `std::json`, that makes four copies. One method of `Builder` could replace them, which is a change to modules outside this plan.
- **A field given twice.** The plan first said that the last one counts for every field. The audit found that nested messages are merged, and the sentence above is corrected.
- **The audit** found nothing blocking in its first round. It corrected seven texts and one comment, on a level that is no longer open. The test `a_loop_that_has_ended_stays_ended` now covers that case.
- **Not done by hand:** the hover on `Reader` in VS Code. The API reference, which shows the same text, was read instead.
