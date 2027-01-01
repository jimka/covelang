# std::protobuf

[The standard library](README.md)

`std::protobuf` reads and writes the binary format of Protocol Buffers without a schema. `Reader` steps through a
message field by field and allocates no memory. `Writer` writes fields into a [`string::Builder`](string.md#builder).

The program names each field's number and type itself, as the `.proto` file gives them.
`std::protobuf::message` is the runtime for code generated from a `.proto` file, where each message is a struct
([Generated messages](#generated-messages)). The generator itself is still to come.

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
| a text that lies in the builder's own memory | an `assert` in debug builds, else `EINVAL` in `error::ERRNO` |

The writer leaves one byte for a message's length, and fills it in at the end. So do not clear the builder while a
message is open. Between messages it may be cleared. That forgets a failure too, so test the builder's `error()` first.
A message of 128 bytes or more needs a longer length, and its bytes are then moved.

## Generated messages

A generated module holds a struct for each message of a `.proto` file, with a `decode` and an `encode`. Cove's generator,
`protoc-gen-cove`, is the next step and does not exist yet. What its modules look like, and the module that they stand
on, `std::protobuf::message`, are done. This section describes them by this schema, `shop.proto`:

```text
syntax = "proto3";

message Order {
  int64 id = 1;
  string customer = 2;
  repeated Line lines = 3;
  optional string note = 4;
  map<string, string> labels = 5;
  oneof payment {
    string card = 6;
    Invoice invoice = 7;
  }
}
message Line { string name = 1; int32 count = 2; repeated int32 sizes = 3; }
message Invoice { int32 days = 1; }
```

This program decodes an order, changes it and encodes it again. `bytes` is a `Str`, `arena` an
[`Arena`](mem.md) and `out` a [`Builder`](string.md#builder):

```cove
Order *order, message::Error e, size_t at = Order::decode(bytes, &arena);

if (order == nullptr) {
    io::printf("byte %zu: %s\n", at, e.message());

    return 1;
}

for (size_t i = 0; i < order.lines.len; i++) {
    io::printf("%d %s\n", order.lines[i].count, order.lines[i].name);
}

if (order.has_note()) {
    io::printf("note: %s\n", order.note());
}

switch (order.payment()) {
case Order_CARD_CASE:
    io::printf("card %s\n", order.card());
    break;
case Order_INVOICE_CASE:
    io::printf("invoice, %d days\n", order.invoice().days);
    break;
case Order_PAYMENT_NOT_SET:
    break;
}

Invoice invoice = { .days = 30 };
order.set_invoice(&invoice);    // the card is gone
order.lines[0].count++;
order.clear_note();
e = order.encode(&out);
```

A message can also be made from nothing. What is left out is unset:

```cove
Line lines[] = { { .name = "pears", .count = 3 }, { .name = "plums", .count = 12 } };
Order order = { .id = 4711, .customer = "Zoë", .lines = lines };
order.set_note("ring twice");
```

### Fields and accessors

Some fields have *presence*: a field that was sent as 0 then differs from one that was not sent. Those have accessors,
since a program that set the value alone could forget to say that it is there. The others are plain fields.

| Field in the `.proto` file | In the struct | When it is unset |
| --- | --- | --- |
| a number, `bool`, enum, `string` or `bytes` without presence, as in proto3 | a plain field | 0, false or empty |
| the same with presence: `optional`, and any such field of proto2 | `x()`, `has_x()`, `set_x(v)`, `clear_x()` | `has_x()` is false, and `x()` gives the schema's default |
| a message | a plain pointer | null |
| `repeated` | a plain [`Slice`](slice.md) | empty |
| `map` | a plain `Slice` of `message::Entry<K, V>` | empty |
| a member of a `oneof` | `x()` and `set_x(v)`; the `oneof`'s own name gives the case | `x()` gives the default, or null |

- A name that starts with `_` is not for programs. The value behind an accessor is such a field.
- To add to a repeated field, fill a [`List`](list.md) and assign its slice.
- An enum is a number of 32 bits. An *open* one, as in proto3, keeps a number that has no name. For a *closed* one, as in
  proto2, such a number leaves the field unset and goes to the unknown fields.

### Two paths

Each `.proto` file is generated in one of two ways:

- **Direct,** the default: two functions for each message name its fields one by one.
- **Tables:** the two functions hand the message's table to one walk that all messages share.

Direct code is faster, and tables are smaller. On a Ryzen 9 7900 with clang 20:

| | Direct | Tables |
| --- | --- | --- |
| decode 99 KB of small messages | 63 µs | 78 µs |
| encode them | 31 µs | 79 µs |
| decode a map tile of 1 MB | 1.04 ms | 1.28 ms |
| encode it | 0.88 ms | 1.21 ms |
| code and tables for `descriptor.proto`, 35 messages | 113 KB | 34 KB |

The struct, the calls, the bytes and the errors are the same on both. **So changing the path changes nothing in a
program.** A message may hold messages of a file on the other path. A direct message inside one on tables is then walked
by its table too.

### Memory and lifetime

`decode` puts all that it makes into the arena. Nothing is freed one by one: `arena.reset(mark)` or `arena.release()`
ends the message and everything in it.

**A `string` or `bytes` field is a view of the input.** So the input must outlive the message. If the buffer is reused or
freed before that, ask for a copy. It is made once, of the whole input, in the arena:

```cove
Order *order, message::Error e, size_t at = Order::decode(buffer, &arena, .copy = true);
```

**The arena is the limit for hostile input.** An empty message takes 2 bytes in the input and a whole struct in memory,
so a small input can ask for much. A full arena gives `OUT_OF_MEMORY`, and never aborts. So a program that reads what
strangers send reserves no more than it accepts to lose.

`encode` appends to a `Builder`, and after an error the builder holds the text that it held before. The message must not
hold views of that builder's own memory. Debug builds `assert` it. Without asserts, `encode` gives `EINVAL` in
`error::ERRNO`.

### Maps

A map is a slice of its entries in the order received, each with a `key` and a `value`:

```cove
Str *color = message::get(order.labels, "color");    // null without that key
```

- `get` searches from the end, since the last of two equal keys counts. It takes time in proportion to the map. A program
  that looks up many keys in a large map puts the entries into a [`Map`](map.md).
- A value that is a message is a pointer, and null stands for an empty message.
- Encoding keeps the order, and equal keys too.

### Unknown, repeated and missing fields

- **Unknown fields are kept.** `encode` writes them after the known ones. So a program that changes a message and passes it
  on loses nothing that a newer sender added. A known number with another wire type counts as unknown.
- **A field that is not repeated may come twice.** The last number or text counts. A message is merged: the second sets
  its fields in the first and adds to its repeated ones. Of a `oneof`, the last member counts.
- **Required fields,** which only proto2 has, must be there. Both `decode` and `encode` give `MISSING_KEY` without one.

### What can fail

`decode` gives null, an error and its place, and leaves the arena as it was. The codes and places are
[the reader's](#errors-and-places), but for `WRONG_TYPE`, which it never gives, and with two more:

| Code | When | The place |
| --- | --- | --- |
| `MISSING_KEY` | a required field is missing | the end of the input |
| `OUT_OF_MEMORY` | the arena is full | 0 |

`encode` gives the builder's own error if that had failed before. Else it gives `INVALID_ENCODING` for a `string` that is
not UTF-8, `TOO_DEEP` past 100 levels, which a message that holds itself also reaches, `MISSING_KEY`, `OUT_OF_RANGE` from
2 GiB on, or `OUT_OF_MEMORY`.

[The reference](../api/std/protobuf/message.md) lists the types that a program passes.

## Varints alone

[`std::protobuf::wire`](../api/std/protobuf/wire.md) reads and writes a single varint in memory. It is meant for code
that knows its schema and wants the last bit of speed, such as generated code. It checks no room when it writes.

## What is left out

- **The generator.** It is planned as a plugin for `protoc`.
- **JSON.** The mapping of messages to JSON needs their schema, so it comes after the generator.
- **Extensions.** Generated messages keep them as unknown fields, without access to them by name.
- **Reflection:** the description of a message while the program runs, and access to a field by its name.
- **The text format.**
- **A message in pieces.** The whole message must be in memory. `cut_delimited` splits a stream into messages.
- **Numbers of fields that the protocol reserves,** 19000 to 19999. They are read and written like any other.
