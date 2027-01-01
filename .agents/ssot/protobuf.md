# Protocol Buffers

`std::protobuf`, a tier 3 format written in Cove: a schema-free pull reader and writer of the binary format, a runtime for generated messages, and `protoc-gen-cove`, a protoc plugin written in Cove. The reader and the writer are implemented, from plan `std-protobuf-wire` (2026-12-31), the first of four; the rest is decided and not planned. The convention shared with the other parsers is in [Parsers](parsers.md). The guide is `docs/std/protobuf.md`, the reasons `docs/rationale/protobuf.md`.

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

## What the runtime for generated messages must know

- It builds on `std::protobuf::wire`. A `switch` on whole tags over `wire::read_varint` read `items` at 3.6 GB/s, 2.1 times as fast as `Reader`. The sketch passes unknown fields with a `Reader` over the rest and `skip()`.
- There are two faster ways to write lengths than the writer's. For 98,875 bytes in 2,000 messages, the plan's prototype took 30.0 µs when it computed all sizes first, and 20.6 µs when it wrote from the end backwards and copied the result. The writer took 36.8 µs, and protozero 112 µs. The runtime chooses; its choice does not touch the writer.
- `finish()` does not look inside a `LEN` field that nobody entered. Generated code must decode every message that its schema names, or it passes damage on.
- A nested message that is not repeated and comes twice is merged, as the protocol says. The last one counts only for numbers, strings and bytes.
- A wrong wire type is an unknown field there, not `WRONG_TYPE`.
- `wire::write_varint` checks no room.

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

## Known gaps

- A builder that is cleared inside a message and then filled past the message's start is not found. Without that, `end_message` finds it.
- The test that a text lies outside the builder's memory has four copies: `std::protobuf`, `std::xml`, `std::json` and `std::csv`. One method of `Builder` could replace them.
- protozero reads no groups, so the benchmark's test of damaged messages leaves them out. The recursive reader in `tests/std/source/protobuf_test.cove` covers them.
- Google's conformance suite is not run. It tests generated messages and needs protoc.
- The speed is not measured on Arm hardware. The code has no target files, and std's tests run under QEMU.

## Open

- How a `.proto` file's path is chosen: in the file, on the `import generate` line or in the project. The plan of `protoc-gen-cove` decides it.
- Whether std's own tests need protoc, or check in their generated code.
