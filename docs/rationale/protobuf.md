# Protocol Buffers

**Why.** Services, logs, map tiles and machine learning models all come as Protocol Buffers. Their binary format is
small enough to write in Cove, so a program needs no C library. This module reads and writes that format without a
schema. Messages generated from a `.proto` file will be built on it. [The guide](../std/protobuf.md) shows both the
reader and the writer.

**A field is read whole.** `field(level)` reads the tag and the value, and a `take_` function then only looks at what
was read. So a field that the program does not know needs no call, and a program cannot forget to skip one. A reader
that notes where the value starts, and decodes it when it is asked for, was 10 to 20% slower. It has to go through each
number twice, once to take it and once to pass it.

**The program names the type.** The bytes say how a value is stored, not what it is. A field with the wire type `VARINT`
may be an `int32` or a `sint32`, which mean different numbers. So there is a function for each type of a `.proto` file,
and the program picks the one that the file says.

**Another wire type is an error.** When the program asks a text for its `int32`, one of the two is wrong. `take_int32()`
gives 0, and the reader keeps `WRONG_TYPE`. Generated code in other languages treats such a field as unknown. That is
right for code that knows the whole schema, but in a loop written by hand it is nearly always a mistake.

**A loop names its level.** This is the rule of [JSON](json.md) and [XML](xml.md) too. A program may leave the loop over
a nested message at any time. The loop around it asks for its own level, and the reader first passes what is left.

**`item` takes a wire type.** The protocol requires a reader to accept repeated numbers both packed and one by one.
Many readers written by hand handle only one form, and fail when the sender changes. `item(type)` hides the difference.
It needs the wire type, because a packed run is only bytes: `01 02 03 04` may be four varints or one `fixed32`.

**What is not known is not checked.** A `LEN` field may be a text, a message or packed numbers. The reader cannot tell
damage in a message from a text that happens to look strange. So it checks the inside once the program says what it is,
by entering or taking it. The guide says so plainly.

**The writer moves long messages.** The length of a message stands before it, but is known only after it. The writer
leaves one byte, which is enough for most. When a message turns out to have 128 bytes or more, the writer moves it by 1
to 4 bytes. There are faster ways. One computes all sizes first, and one writes from the end backwards. Both need the
whole message at once, or its fields in reverse. Generated code has that, and a program that calls `write_int32` does
not.

**Cost.** These times are from `bench/compare` on 2026-12-31, on a Ryzen 9 7900, with clang 20 and no target flags. The
items are a generated catalog of 2,000 messages, 99 KB. The map tile is a file of 1 MB. protozero is a C++ library that
also reads and writes without a schema.

| Work | `std::protobuf` | protozero | Ratio |
| --- | --- | --- | --- |
| read the items | 95 µs | 121 µs | 1.3 |
| read the map tile | 1.29 ms | 1.99 ms | 1.5 |
| read 20,000 packed varints | 97 µs | 162 µs | 1.7 |
| read one item alone | 28 ns | 20 ns | 0.7 |
| write the items | 53 µs | 139 µs | 2.7 |
| copy the map tile, field by field | 2.06 ms | 3.53 ms | 1.7 |

- Each time and each ratio is the middle of seven rounds, so a ratio need not be the quotient of its row.
- Most tags, lengths and numbers fit in one byte, so a varint of one byte has a path of its own.
- The reader's functions are always inlined, so most of each folds away in the program's loop.
- Making a reader and calling `finish()` has a price that a single small message shows. protozero has no kept error. It
  throws exceptions.
- `Reader` takes about 470 bytes and `Writer` about 820, for their 100 levels. So pass a pointer to one.
- Code that knows the schema can be faster. A `switch` over whole tags, written by hand over `std::protobuf::wire`, read
  the items in half the time. Generated messages will use that.

**Not chosen.**

- Binding upb, Google's C library. It has no releases and no stable interface, and it needs a schema.
- A reader of its own for each nested message, instead of levels. It was 7 to 14% faster. A program that leaves such a
  loop early would have to take care of the rest itself.
- Treating a wrong wire type as an unknown field. A mistake in a program would then look like a missing field.
- Reserving 5 bytes for each length and not moving anything. That is allowed, but makes small messages larger, and their
  bytes differ from what other writers produce.
