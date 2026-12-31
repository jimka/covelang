# Protocol Buffers

`std::protobuf`, a tier 3 format written in Cove: a schema-free pull reader and writer of the binary format, a runtime for generated messages, and `protoc-gen-cove`, a protoc plugin written in Cove. Decided, not planned or implemented.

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

## Open

- Tables with tail-called handlers, as upb and protobuf C++ use, or a `switch` per generated message: the report recommends tables, to be confirmed by a benchmark on a large schema.
- Strings aliased into the input or copied into the arena by default; repeated messages stored as values or pointers.
- Whether std's own tests need protoc, or check in their generated code.
