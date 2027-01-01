# Protocol Buffers

`std::protobuf`, a tier 3 format written in Cove: a schema-free pull reader and writer of the binary format, a runtime for generated messages, and `protoc-gen-cove`, a protoc plugin written in Cove. The reader and the writer are implemented, from plan `std-protobuf-wire` (2026-12-31), the runtime, from plan `std-protobuf-messages`, and the plugin, from plan `protoc-gen-cove` (both 2027-01-01), the first three of four; `import generate proto` and ProtoJSON are decided and not planned. The convention shared with the other parsers is in [Parsers](parsers.md). The guide is `docs/std/protobuf.md`, the reasons `docs/rationale/protobuf.md`.

## Decisions

User decisions (2026-12-22, [research/protobuf.md](../../research/protobuf.md), its follow-up discussion):

- Built in Cove, not bound: the binary format is small, and upb, the fastest C runtime, has no releases and no stable C API. A probe in Cove decoded at 2.2 to 2.5 GB/s against upb's fast path at 1.3 to 1.4 GB/s, on one schema (the report's section 5.3).
- The module is `std::protobuf`.
- Generated modules come from `import generate proto <module path>;` ([generated-modules.md](generated-modules.md)).
- protoc is a build-time dependency to start with, through the plugin; a `.proto` parser of Cove's own may replace it later. Programs never need protoc to run.
- Formats: the binary format first, then ProtoJSON over `std::json`; no text format.
- Order: after `std::json` (ROADMAP.md, Recommended order, item 9).

User decisions (2026-12-31, accepting the recommendations), for the plan `std-protobuf-wire`, the first of four: the wire format, the runtime for generated messages, `protoc-gen-cove`, and `import generate proto`:

- A typed read of a field with another wire type is an error, `WRONG_TYPE`. Generated code treats such a field as unknown, as the protocol says.
- Damage inside a length-delimited field that the program never opens is not found, and the guide says so. The bytes do not say whether the field is a text, a message or numbers.
- `make bench-deps` may download protozero and one map tile at pinned commits. Nothing is vendored: no licence was found for the tile's repository.

User decisions (2027-01-01), for the plan `std-protobuf-messages`, the runtime for generated messages:

- Two paths, chosen for each `.proto` file: code generated for each message, the default, and tables that std walks. The struct and the calls are the same, so changing the path changes no user code.
- Plain fields where a plain value says everything, and accessors where presence or a `oneof` needs them.
- Texts are views of the input. `.copy = true` copies the whole input into the arena first.
- A message always lives in an `Arena`. Decoding onto the heap and freeing it took 1.5 to 1.9 times as long in the prototype.
- Maps are entries in the order received, searched with `message::get`.
- The benchmark may download protobuf 37.1's release archive and use the crate prost 0.14.6, both pinned.

User decisions (2027-01-01), accepting the recommendations of the plan `protoc-gen-cove`:

- A file's path stands in the file: `option optimize_for = CODE_SIZE;` chooses tables, and every other value, or none, direct code. The plugin has no parameter.
- `set_x(nullptr)` of a message in a `oneof` makes the `oneof` unset, as `set_allocated_x(nullptr)` does in Google's C++.
- The well-known types wait for the ProtoJSON plan. Until then they are ordinary messages, whose files a program names for protoc.
- `make conformance` is an opt-in target. It may download protobuf's 37.1 archive, whose checksum is pinned, and through CMake Abseil and jsoncpp, pinned by tag.

## Plan choices

Of plan `std-protobuf-wire`, not the user's, and open to change:

- `field(level)` reads a tag and its value at once. A reader that notes where the value starts, and decodes it on request, was 10 to 20% slower.
- There is no `next()`. The bytes hold no other kind of step than a field.
- `item(type)` takes the wire type of the numbers, since a packed run does not say which it holds.
- After an error there is no current field, and `number` stays. `item` with a type that is not a number's fails an `assert`.
- A 32-bit read takes the low 32 bits of a longer varint, as the protocol says. It is the only typed read of std's parsers that converts silently.
- `MAX_DEPTH` is 100, as in protobuf's C++ and Java. A level takes 4 bytes in the reader and 8 in the writer.
- The writer leaves one byte for a message's length and moves a body of 128 bytes or more.
- A call of the writer in a wrong order fails an `assert`, and without asserts it fails the builder with `INVALID_SYNTAX`, since output is right or says that it is not. An open run has a mark in `_open`, as a group has. An `end_` function takes its own mark away, so another kind's leaves a place past the builder's end, which the check for long bodies finds at no cost. The flag `_packed` stays beside the marks: reading the innermost level's mark instead made writing `items` 1.7 times slower, since the compiler no longer knew when a field needs a tag.
- `std::json::Writer`, `std::xml::Writer` and `std::csv::Writer` do the same since 2027-01-01, when the user made it the rule for all writers ([Parsers](parsers.md)).
- `end_message` after a failure inside the message adds no bytes, but may still fill in the length of a body that fit.
- `std::protobuf::wire` holds the varints and zigzag alone, public, for generated code.
- `Builder::as_slice_mut` is a method of its own, as `String`'s is, and not the trait's: a text does not pass for a writable `Slice<char>` by itself.

Of plan `std-protobuf-messages` (2027-01-01), the second of four, not the user's, and open to change:

- The runtime is a module of its own, `std::protobuf::message`, beside the reader as `std::json::tree` is. A table row's kind is the number that `descriptor.proto` gives the type, so that ProtoJSON needs only names beside it.
- **What a generated module promises** is the comment at the top of `lib/std/protobuf/message.cove`. `protoc-gen-cove` must keep to it, and the generated fixtures `tests/std/source/protobuf/{shop,old,kinds,awkward,switch_}.cove` show it: every kind of field, both paths, and messages of other files.
- A direct message has its table too. What is rare goes to the walk over the rows (`_read_other`), so every rule stands once. The direct path adds two functions per message and no rule.
- `_X_read`, `_X_write` and `_X_table` are exported on both paths. A direct message calls the functions of a nested one, and a walk uses the nested one's rows. So no module knows another's path.
- Encoding goes from the last field to the first, into the builder's free room, and moves the result once. The prototype took 20.6 µs for `items` so, and 30.0 µs when it computed all sizes first.
- Repeated messages lie in one array by value. An array of pointers was up to 5% slower. An array's capacity lies in the 8 bytes before its elements, so a `Slice` is all that the struct holds.
- **An array has a capacity when its pointer is not null,** even at length 0. A map entry of a closed enum without a name is taken out again, and its array may then be empty. Judged by the length, each such entry would count and take room for all that follow it.
- A tag of 32 set bits, `_NO_TAG`, ends the rows, so no reader of tags may let it through. `_read_long_tag` refuses it.
- The row of a map entry's value has `_REQUIRED` when its message type has a required field of its own, since a null value is an empty message and lacks it. Without it, `encode` would write a message that no reader takes.
- A required message or group has no bit in `_has`. Its pointer says whether it is there.
- A tag is written `N << 3 | type`, with `NU` for a field number of 2^28 or more, whose tag passes `int`.
- std refuses a varint of more than 64 bits and a tag of more than 32, as the reader does. upb gave the same answer on all 19,000 changed messages of the benchmark's test. protobuf's C++ cuts them (the plan's prototype).
- `Builder::truncate` asserts that its length is not past the text. Without asserts such a length is the builder's failure `OUT_OF_RANGE`, and the text stays.

Of plan `protoc-gen-cove` (2027-01-01), the third of four, not the user's, and open to change. The guide states the rules for names:

- The plugin is a Cove project in `tools/`, and reads its request by the runtime, with a module that it generated from `schema.proto`, our own words for the parts of Google's descriptors that it needs. Google's files are not copied.
- **Names are a promise.** A name depends on its own file alone, never on which files a request asks for. Only a keyword changes a module's name, not the names that a generated module imports: `message.proto` is the module `message`.
- **What the plugin does not know is an error,** never passed over: an edition, a feature's value, a field's type, a file that the request does not describe. It looks at the features that change bytes or code. Others, such as the style of names, are protoc's own, and a feature that is newer than edition 2026 is stopped by `maximum_edition`.
- A `double`'s or `float`'s default is written with a point, and a `float`'s with an `f`: an integer `-0` has lost its sign.
- A carriage return in a comment becomes a blank, since Cove takes none.
- A module's rows take a field's offset by `__builtin_offsetof`, not by the macro `offsetof`. Cove asks libclang for the type of each call of a macro with another text, which the builtin does not need: with an empty header cache, `cove check` of a module of 200 messages took 3 s of processor time instead of 51 s (2027-01-01).
- Tests replay protoc's recorded requests, so CI needs no protoc.

## Measured

`bench/compare` on 2026-12-31, Ryzen 9 7900, clang 20, default flags, protozero 1.8.2, the middle of seven rounds. The ratio is protozero's time divided by std's, so above 1 std is faster.

| Work | `std::protobuf` | protozero | Ratio | Target |
| --- | --- | --- | --- | --- |
| read `items` | 95 µs | 121 µs | 1.26 to 1.31 | 1 |
| read the tile | 1.29 ms | 1.99 ms | 1.52 to 1.55 | 1 |
| read 20,000 packed varints | 97 µs | 162 µs | 1.58 to 1.71 | |
| read one item | 28 ns | 20 ns | 0.67 to 0.73 | |
| write `items` | 53 µs | 139 µs | 2.2 to 3.0 | 2 |
| copy the tile | 2.06 ms | 3.53 ms | 1.67 to 1.74 | 1.2 |

- `items` is a generated catalog of 2,000 messages, 98,875 bytes. The tile is a map tile of 1 MB.
- For one small message, making the reader and `finish()` count. protozero has neither a kept error nor levels, and throws an exception instead. There was no target.
- `docs/performance/results.md` has a later run's figures, of 2027-01-01 on the merged code: 1.5, 1.6, 2.7, 0.72, 2.9 and 1.7, in the table's order.

Generated messages, `bench/compare/source/messages_test.cove` on 2027-01-01, the same machine and flags, upb 37.1 with its fast decoder and prost 0.14.6:

| | Direct | Tables | upb | prost |
| --- | --- | --- | --- | --- |
| decode the items | 63 µs | 78 µs | 116 µs | 286 µs |
| decode the tile | 1.04 ms | 1.28 ms | 2.56 ms | 3.88 ms |
| decode one item | 15.6 ns | 22.4 ns | 36.4 ns | 50.4 ns |
| encode the items | 31 µs | 79 µs | 102 µs | 65 µs |
| encode the tile | 0.88 ms | 1.21 ms | 1.64 ms | 2.72 ms |
| encode one item | 12.6 ns | 25.1 ns | 37.7 ns | 13.2 ns |

- The target was 0.8 of the time of the faster of both for direct code, a ratio of 1.25, and the same against upb alone for tables. Every row meets it but one: direct code encodes one small item of 45 bytes in 12.6 ns and prost in 13.2, about 0.95 of prost's time. The user accepted that (user decision, 2027-01-01), so it is not tuned further. Leaving out the last move, the check for UTF-8 or both, copying the short text inline and inlining `_write_repeated` did not change that.
- `docs/performance/results.md` does not have these works yet. The next full run adds them.

## Known gaps

- A builder that is cleared inside a message and then filled past the message's start is not found. Without that, `end_message` finds it.
- protozero reads no groups, so the benchmark's test of damaged messages leaves them out. The recursive reader in `tests/std/source/protobuf_test.cove` covers them.
- `encode` finds a message of 2 GiB or more only once it is written, so the builder takes that memory first.
- `encode` copies unknown fields as they are, without counting the levels of groups in them. A message moved below another by the program can so be written deeper than 100 levels, which a reader refuses.
- An extension stays among the unknown fields, so a text in one is not checked to be UTF-8. That is the one test of Google's conformance suite for the binary format that fails, a recommended one (`tests/conformance/failures.txt`).
- A plain field named like a C macro in capitals, such as `EOF`, is refused by `cove`, not by the plugin: a list of such names would depend on the C library.
- A `.proto` file's comments that stand apart from every declaration, such as one at its top, are not in the module.
- The speed is not measured on Arm hardware. The code has no target files, and std's tests run under QEMU.
