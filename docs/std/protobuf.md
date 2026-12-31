# std::protobuf

[The standard library](README.md)

`std::protobuf` reads and writes the binary format of Protocol Buffers without a schema. `Reader` steps through a
message field by field and allocates no memory. `Writer` writes fields into a [`string::Builder`](string.md#builder).

The program names each field's number and type itself, as the `.proto` file gives them. Messages generated from a
`.proto` file are planned.

This program writes an order and reads it back:

```cove
// order.cove
import std::io;
import std::protobuf { Reader, Writer };
import std::string { Builder };

// message Item { string name = 1; int32 count = 2; }
// message Order { int32 id = 1; repeated Item items = 2; }

/** Writes one item of an order, as the order's field 2. */
static void write_item(Writer *w, protobuf::Str name, int count) {
    w.begin_message(2);
    w.write_string(1, name);
    w.write_int32(2, count);
    w.end_message();
}

/** Prints an order. Returns false, after a report, when the bytes are no right message. */
static bool print_order(protobuf::Str bytes) {
    Reader r = Reader::over(bytes);

    while (r.field(0)) {
        if (r.number == 1) {
            io::printf("order %d\n", r.take_int32());
        } else if (r.number == 2) {
            protobuf::Str name = "";
            int count = 0;
            size_t item = r.enter();

            while (r.field(item)) {
                if (r.number == 1) {
                    name = r.take_string();
                } else if (r.number == 2) {
                    count = r.take_int32();
                }
            }

            io::printf("  %d %s\n", count, name);
        }
    }

    protobuf::Error e = r.finish();

    if (e.failed()) {
        io::printf("byte %zu: %s\n", r.offset(), e.message());
    }

    return !e.failed();
}

int main() {
    Builder out = {};
    defer out.free();
    Writer w = Writer::over(&out);
    w.write_int32(1, 4711);
    write_item(&w, "pears", 3);
    write_item(&w, "plums", 12);

    if (w.finish().failed()) {
        return 1;
    }

    protobuf::Str bytes = out.as_str();
    bool whole = print_order(bytes);
    bool broken = print_order(bytes[:bytes.len - 4]);

    return !whole || broken;    // the second message is cut short on purpose
}
```

It prints:

```console
order 4711
  3 pears
  12 plums
order 4711
  3 pears
byte 21: the text ends too early
```

The last lines show how a reader fails. It keeps its first error, and `field` then says that there is nothing more. So
the loops end by themselves, and **the program must call `finish()`**. Without that call it cannot tell a broken message
from a short one. A program that must not act on half a message collects what it reads, and uses it after `finish()`.

The bytes must outlive the reader, and every view that the reader gives points into them. To read a file, take its bytes
from [`fs::read_file`](fs.md) first.

## Fields

A message is a run of fields. Each has a *tag*, which holds the field's number and its *wire type*, and a value. The
wire type says how the value is stored:

| Wire type | The value | Types in the `.proto` file |
| --- | --- | --- |
| `VARINT` | 1 to 10 bytes, fewer for smaller numbers | `int32`, `int64`, `uint32`, `uint64`, `sint32`, `sint64`, `bool`, enums |
| `I64` | 8 bytes | `fixed64`, `sfixed64`, `double` |
| `LEN` | a length, then that many bytes | `string`, `bytes`, messages, packed numbers |
| `SGROUP`, `EGROUP` | fields between a start and an end tag | groups, and `DELIMITED` messages |
| `I32` | 4 bytes | `fixed32`, `sfixed32`, `float` |

`field(level)` reads a whole field, and `r.number` and `r.type` describe it. A field that the program does not need
takes no further call, since `field` has already passed it.

The order of the fields is the sender's choice, and any of them may be missing. A field that is not repeated may still
come twice. For a number, a string or bytes the last one counts, which an assignment in the loop does by itself. Nested
messages are merged: keep what the first one set, and let the second change only the fields that it has.

## Taking a value

There is a function for each type of the `.proto` file. `Writer` has the same names with `write_`:

| `.proto` | Reader | Writer | In Cove |
| --- | --- | --- | --- |
| `int32`, an enum | `take_int32()` | `write_int32(n, v)` | `int32_t` |
| `int64` | `take_int64()` | `write_int64(n, v)` | `int64_t` |
| `uint32`, `uint64` | `take_uint32()`, `take_uint64()` | `write_uint32(n, v)`, `write_uint64(n, v)` | `uint32_t`, `uint64_t` |
| `sint32`, `sint64` | `take_sint32()`, `take_sint64()` | `write_sint32(n, v)`, `write_sint64(n, v)` | `int32_t`, `int64_t` |
| `bool` | `take_bool()` | `write_bool(n, v)` | `bool` |
| `fixed32`, `fixed64` | `take_fixed32()`, `take_fixed64()` | `write_fixed32(n, v)`, `write_fixed64(n, v)` | `uint32_t`, `uint64_t` |
| `sfixed32`, `sfixed64` | `take_sfixed32()`, `take_sfixed64()` | `write_sfixed32(n, v)`, `write_sfixed64(n, v)` | `int32_t`, `int64_t` |
| `float`, `double` | `take_float()`, `take_double()` | `write_float(n, v)`, `write_double(n, v)` | `float`, `double` |
| `string` | `take_string()` | `write_string(n, v)` | `Str`, checked to be UTF-8 |
| `bytes` | `take_bytes()` | `write_bytes(n, v)` | `Str` |

**Name the right type.** The bytes cannot tell `int32` from `sint32`, or `fixed32` from `float`. A function for another
type of the same wire type gives a wrong number and no error.

A function for another wire type is an error, `WRONG_TYPE`, and gives zero or an empty text.

Three rules come from the protocol:

- `take_int32()` and `take_uint32()` take the low 32 bits of a longer number. So a program that was built before a field
  became an `int64` can still read it.
- `take_sint32()` does the same before it undoes the coding of the sign.
- `take_bool()` is true for any number but 0.

A `take_` function leaves the field as it is, so it may be called twice.

## Messages in messages

`enter()` opens the message in the `LEN` field just read, or the group just read. It returns the *level*, which the loop
over the inner fields gives to `field`. The outermost message is level 0.

The level lets a program leave a loop at any time:

```cove
while (r.field(0)) {
    if (r.number == 2) {
        size_t item = r.enter();

        while (r.field(item)) {
            if (r.number == 1) {
                name = r.take_string();
                break;    // the next field(0) passes the rest of this item
            }
        }
    }
}
```

A `break` inside a `switch` leaves only the `switch`. So write the test as an `if` where the program should leave the
loop.

At most `protobuf::MAX_DEPTH` messages and groups may be open, which is 100. That is also the limit of Google's C++ and
Java libraries.

## Repeated numbers

A sender may write repeated numbers one field each, or *packed*, as one `LEN` field with the numbers in a row. A reader
must take both, whatever the `.proto` file says. `item(type)` gives them alike:

```cove
while (r.field(0)) {
    if (r.number == 4) {    // repeated int32 tags = 4;
        while (r.item(protobuf::VARINT)) {
            e = tags.push(r.take_int32());
            // …
        }
    }
}
```

It takes the numbers' wire type, since a packed run does not say which it holds. A run holds no fields, so `item` needs
no level.

Strings, bytes and messages are never packed. Each one comes as a field of its own.

## Fields that the program does not know

A newer sender may add fields. A program that only reads passes over them without a call. One that hands messages on
should keep them. `skip()` gives the whole field just read, and `write_raw` writes it:

```cove
while (r.field(0)) {
    if (r.number == 3) {
        w.write_int32(3, r.take_int32() + 1);
    } else {
        w.write_raw(r.skip());
    }
}
```

## Streams of messages

A message does not say where it ends. So a file or a socket that holds several puts the length before each.
`cut_delimited(stream)` takes the first one off:

```cove
protobuf::Str rest = stream;
protobuf::Str message = "";
protobuf::Error e = {};

while (rest.len > 0 && !e.failed()) {
    message, rest, e = protobuf::cut_delimited(rest);

    if (!e.failed()) {
        read_message(message);
    }
}
```

The error `UNEXPECTED_END` means that the message is not all there yet. `rest` is then still all of it, so read
more bytes behind it and try again.

`w.begin_delimited()` starts such a message, and `w.end_message()` ends it.

## Errors and places

The codes are [std::error](error.md)'s, in the domain `STD`. `r.offset()` is the place, a byte index from the start of
the outermost message.

| Code | When | The place |
| --- | --- | --- |
| `INVALID_SYNTAX` | a field with the number 0, a wire type that does not exist, a tag of more than 32 bits, or the end of a group without a start | the tag |
| `INVALID_SYNTAX` | a varint of more than 10 bytes or 64 bits | the varint |
| `UNEXPECTED_END` | a value, or a group, that does not end before the message or packed run around it | the end of that message or run |
| `MISMATCHED_TAG` | the end of a group with another number than its start | the end's tag |
| `TOO_DEEP` | more than `protobuf::MAX_DEPTH` levels | the tag of the one too many |
| `WRONG_TYPE` | a `take_` function, `enter()` or `item()` for a field of another wire type, or without a field | the tag of the field read last |
| `INVALID_ENCODING` | `take_string()` on a text that is not UTF-8 | its first wrong byte |
| `OUT_OF_RANGE` | a message of 2 GiB or more, which the format does not allow | the start |

## What is not checked

The bytes of a message say little about what they mean. So the reader does not find these mistakes:

- **Damage inside a `LEN` field that the program neither enters nor takes.** It may be a text, a message or packed
  numbers, and only its length is checked. To check a message, enter it.
- **Damage in the part of a packed run that the program does not read.**
- **A text that is not UTF-8,** when the program takes it with `take_bytes()`.
- **What a schema would say:** a missing field, an unknown value of an enum, or a field that is there twice.

## Writing

`Writer` appends to a builder that the program keeps.

- `begin_message(number)` and `end_message()` go around the fields of a nested message.
- `begin_packed(number)` and `end_packed()` go around the values of a packed run. The `write_` functions of numbers then
  write a value alone: `w.begin_packed(4); w.write_int32(4, 300); w.write_int32(4, 7); w.end_packed();`.
- An array of `fixed32`, `fixed64`, `float` or `double` can be written packed in one copy, as
  `w.write_bytes(4, string::bytes_of(prices))`.
- `begin_group(number)` and `end_group()` write a group.
- A value of 0 is written like any other. In most schemas it may be left out, which the program decides.
- A builder over a [fixed buffer](string.md#builder) can be filled to its last byte.

The calls return nothing. `finish()` gives the first error:

| Mistake | Result |
| --- | --- |
| a number that is 0 or above `protobuf::MAX_NUMBER`, 2^29 − 1 | `INVALID_SYNTAX` |
| `write_string` of a text that is not UTF-8 | `INVALID_ENCODING` |
| more than `protobuf::MAX_DEPTH` levels | `TOO_DEEP` |
| a text or message of 2 GiB or more | `OUT_OF_RANGE` |
| an `end_` function with nothing open, or `end_message()` with a builder that was cleared inside one and holds fewer bytes than before it | an `assert` in debug builds, else `INVALID_SYNTAX` |
| a message, group or packed run left open, or ended with another kind's `end_` function | an `assert` in debug builds, else `INVALID_SYNTAX` |
| anything but numbers inside a packed run, or `begin_delimited()` inside a message | an `assert` in debug builds, else `INVALID_SYNTAX` |
| a text that lies in the builder's own memory | an `assert` in debug builds, else possibly a read of freed memory |

The writer leaves one byte for a message's length, and fills it in at the end. So do not clear the builder while a
message is open. Between messages it may be cleared. That forgets a failure too, so test the builder's `error()` first.
A message of 128 bytes or more needs a longer length, and its bytes are then moved.

## Varints alone

[`std::protobuf::wire`](../api/std/protobuf/wire.md) reads and writes a single varint in memory. It is meant for code
that knows its schema and wants the last bit of speed, such as generated code. It checks no room when it writes.

## What is left out

- **Generated messages.** They are planned, with a plugin for `protoc`.
- **JSON.** The mapping of messages to JSON needs their schema, so it comes with the generated messages.
- **The text format.**
- **A message in pieces.** The whole message must be in memory. `cut_delimited` splits a stream into messages.
- **Numbers of fields that the protocol reserves,** 19000 to 19999. They are read and written like any other.
