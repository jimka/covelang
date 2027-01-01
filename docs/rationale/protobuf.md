# Protocol Buffers

**Why.** Services, logs, map tiles and machine learning models all come as Protocol Buffers. Their binary format is
small enough to write in Cove, so a program needs no C library. This module reads and writes that format without a
schema, and holds the runtime for messages [generated from a `.proto` file](#generated-messages). [The
guide](../std/protobuf.md) shows all three.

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

**Cost.** These times are from `bench/compare` on 2027-01-01, on a Ryzen 9 7900, with clang 20 and no target flags. The
items are a generated catalog of 2,000 messages, 99 KB. The map tile is a file of 1 MB. protozero is a C++ library that
also reads and writes without a schema.

| Work | `std::protobuf` | protozero | Ratio |
| --- | --- | --- | --- |
| read the items | 73 µs | 110 µs | 1.5 |
| read the map tile | 1.23 ms | 1.92 ms | 1.6 |
| read 20,000 packed varints | 58 µs | 155 µs | 2.7 |
| read one item alone | 27 ns | 20 ns | 0.7 |
| write the items | 46 µs | 134 µs | 2.9 |
| copy the map tile, field by field | 1.93 ms | 3.29 ms | 1.7 |

- Each time and each ratio is from the pass with the middle ratio, of three.
- Most tags, lengths and numbers fit in one byte, so a varint of one byte has a path of its own.
- The reader's functions are always inlined, so most of each folds away in the program's loop.
- Making a reader and calling `finish()` has a price that a single small message shows. protozero has no kept error. It
  throws exceptions.
- `Reader` takes about 470 bytes and `Writer` about 820, for their 100 levels. So pass a pointer to one.
- Code that knows the schema can be faster. A `switch` over whole tags, written by hand over `std::protobuf::wire`, read
  the items in half the time. [Generated messages](#generated-messages) do that.

**Not chosen.**

- Binding upb, Google's C library. It has no releases and no stable interface, and it needs a schema.
- A reader of its own for each nested message, instead of levels. It was 7 to 14% faster. A program that leaves such a
  loop early would have to take care of the rest itself.
- Treating a wrong wire type as an unknown field. A mistake in a program would then look like a missing field.
- Reserving 5 bytes for each length and not moving anything. That is allowed, but makes small messages larger, and their
  bytes differ from what other writers produce.

## Generated messages

`protoc-gen-cove`, a plugin of `protoc`, writes a module for each `.proto` file. `std::protobuf::message` is what these
modules stand on. [The guide](../std/protobuf.md#generated-messages) shows a schema and the program that uses it.

For the field `Invoice invoice = 7;` in a `oneof payment`, the plugin writes this method among others:

```cove
inline void set_invoice(Invoice *value) {
    self._invoice = value;
    self._payment = value != nullptr ? Order_INVOICE_CASE : Order_PAYMENT_NOT_SET;
}
```

Cove turns it into this C, in the header of the module `shop`, and the C compiler inlines it:

```c
[[maybe_unused]] static inline void shop__Order__set_invoice__inline__(
        [[maybe_unused]] struct shop__Order *self, struct shop__Invoice *value) {
    self->_invoice = value;
    self->_payment = value != nullptr ? shop__Order_INVOICE_CASE : shop__Order_PAYMENT_NOT_SET;
}
```

**Why two paths.** A function that names the fields of its message is the fastest way to read one. It is also large. A
walk over a table is small, and every message shares it. Neither suits every program, so each `.proto` file chooses.
Speed is the usual reason to take Protocol Buffers, so direct code is the default. A program with hundreds of messages
that it rarely reads takes tables.

**The file says which path it takes.** `option optimize_for = CODE_SIZE;` is a standard option, and Google's C++ plugin
reads it in the same sense. So the schema needs no import, and other languages' plugins accept it. Every program that
uses the schema gets the same module.

**A direct message has its table too.** The direct functions hold no code for what is rare: an unknown field, a group, a
map to a closed enum, a repeated number in the form that its schema does not name. They give such a field to the walk
over the table. The search for a missing required field uses the table as well. So every rule stands in std once, and the
two paths cannot drift apart. Both give the same values, bytes, errors and places.

**Accessors only where they are needed.** A field with presence needs a bit beside its value. If both were plain fields,
a program could set the value and forget the bit, and `encode` would leave the field out without a word. `set_x` does
both. A field without presence has no such trap, so it is plain.

**A null makes a `oneof` unset.** A case that names a message which is not there would mislead: the program reads
`INVOICE`, while `encode` has nothing to write. The test disappears when the argument is the address of a variable.
Google's C++ does the same.

**An arena holds the message.** With an allocator, each message would need a generated function that frees it. A program
that replaced a decoded text by one of its own would have to say who frees which. In the prototype, `malloc` and `free`
took 1.5 to 1.9 times as long as an arena.

**Texts are views.** Copying each one costs time and room that most programs do not need. `.copy = true` copies the whole
input at once instead, so there is one decoder and not two.

**Maps are slices.** That is what the bytes hold: a repeated message of a key and a value. Decoding hashes nothing, and
the same message always gives the same bytes. A program that wants a hash table builds it from the entries.

**The encoder writes backwards.** The length of a nested message stands before it, and is known once it is written. So
the encoder starts with the last field, at the far end of the builder's free room, and moves the result into place once.
No pass computes sizes, and no message stores its own.

**The plugin is a program in Cove.** It decodes its own request with a module that it generated. That module takes
tables, as a program that reads one message and ends gains nothing from more code. `protoc` is needed only to generate.

**Tested against Google's conformance suite.** `make conformance` runs the suite's tests of the binary format on both
paths. Every required test passes. One recommended test does not. It expects the text in an extension to be checked for
UTF-8, and Cove keeps an extension as unknown bytes.

**Cost.** These times are from `bench/compare` on 2027-01-01, on a Ryzen 9 7900, with clang 20 and no target flags. The
items and the tile are those of the table above. upb is Google's C runtime, which walks tables. prost is the common Rust
library, which generates code. Both are set to what suits them best: upb has its fast decoder and, as std, texts that are
views.

| | Direct | Tables | upb | prost |
| --- | --- | --- | --- | --- |
| decode the items | 63 µs | 78 µs | 116 µs | 286 µs |
| decode the tile | 1.04 ms | 1.28 ms | 2.56 ms | 3.88 ms |
| decode one item | 15.6 ns | 22.4 ns | 36.4 ns | 50.4 ns |
| encode the items | 31 µs | 79 µs | 102 µs | 65 µs |
| encode the tile | 0.88 ms | 1.21 ms | 1.64 ms | 2.72 ms |
| encode one item | 12.6 ns | 25.1 ns | 37.7 ns | 13.2 ns |

Direct code is 1.8 to 2.5 times as fast as the faster of the two, but for one work: it encodes one small item in about
0.95 of prost's time. Tables are faster than upb on every work. prost encodes the items, and one alone, faster than
tables do.

Direct code takes more room. These are the sizes of the object files with their tables, compiled at `-O2`:

| | Direct | Tables |
| --- | --- | --- |
| `descriptor.proto`, 35 messages | 113 KB | 34 KB |
| the map tile's schema, 4 messages | 11 KB | 4 KB |

The runtime takes 26 KB once.

**Not chosen.**

- A parameter of the plugin for the path. Everyone who calls `protoc` would have to repeat it, and two programs could
  disagree over one schema. A key in `cove.project` does not reach a single file or a library.
- Keeping the case when `set_x` gets a null, or writing an empty message for it. The second would send something that the
  program did not make.
- Functions that direct code calls instead of holding a copy. Each one that was tried made the code 6 to 19% smaller, and
  some work 4 to 27% slower.
- Direct code without tables. It would need its own code for groups, unknown enums and required fields, and a second
  description of each message for JSON.
- Pointers to the direct functions in the tables, so that a walk could use them. Each nested message would cost a test
  more on the table path.
- An array of pointers for repeated messages, as other libraries have. Messages that lie in one array by value were up to
  5% faster and took less memory.
