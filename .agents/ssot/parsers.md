# Parsers

The convention that std's format readers share (`std::json`, `std::csv`, `std::toml`, `std::xml`, `std::ini`, the schema-free reader of `std::protobuf`): shared rules, not a shared trait or token type. **Provisional**: a suggestion from a study, not a law, to be settled after the phase with CSV, TOML and XML. Nothing is implemented yet. The study, with its measurements, is [research/parser-conventions.md](../../research/parser-conventions.md), kept as written; this file is the one to change.

## Decisions

How tier 3 is worked (user decisions, 2026-12-30):

- The study's result is a suggestion, and planning and implementing may depart from it. Each plan says where it departs and why.
- The phases: `std::json` and `std::encoding`; `std::csv`, `std::toml` and `std::xml`; `std::protobuf`'s binary format and `std::ini`; ProtoJSON.
- When a later phase finds something an earlier module needs, that module's plan or code is updated. A finding counts when it changes a public API, fixes something wrong or gives a measured gain. Such findings are done between phases unless they block.
- 0.4.0 isn't tagged until the parsers have settled.

The study's four questions (user decisions, 2026-12-31, accepting the recommendations):

- A reader keeps its first error, and `finish()` returns it, although a program can forget to call it. A later warning for a reader that is never finished could remove that weakness; none is planned.
- The JSON tree rejects duplicate keys by default, with an option to keep them.
- `skip()` checks what it skips; `skip_unchecked()` doesn't, and is asked for by name.
- The first version of each reader takes the whole input in memory. The CSV plan considers reading by row from a file as the first exception.

`std::json` and `std::encoding` (user decisions, 2026-12-31), for the plans `std-json` and `std-encoding`:

- JSON readers and trees reject invalid UTF-8 and lone surrogate escapes, so every text they give is valid UTF-8.
- If the JSON tree falls below 0.7 of yyjson's speed on any benchmark file, work stops and the user decides about binding yyjson.
- `make bench-deps` may download yyjson and JSON test files at pinned commits; nothing is vendored.
- Base64 in `std::encoding` is scalar for now, since simdutf has the SIMD kernels; a later plan may add them without changing the API. Decoding is as lenient as simdutf's.

## Suggested convention

From the study, not the user's decisions one by one and open to change:

- A reader is a value made over a `Str` (`json::Reader::over(text)`). It allocates nothing and needs no `free`; the input outlives it and its views.
- `next()` returns only the kind of what it read. `END` is 0: the end of the input or a failure.
- What was read is in the reader's fields, valid until the next step: `raw`, the bytes in the input; `escaped`, whether they need decoding; a number's value.
- After the first error every step gives `END` and every typed read a zero value. The helpers are `[[discardable]]`.
- `finish()` also checks that nothing is left. `error()` gives the error earlier, `offset()` the byte, and `position()` the line and column, counted only when asked for.
- Escapes are checked by the step and decoded on request: `r.is("name")`, `r.append_to(&builder)`, `r.text(&arena)`.
- Helpers sit on top of `next()`: `enter(kind)`, `key()`, `item()`, typed reads such as `take_int()`, and `skip()`.
- Nesting has a fixed limit held in the reader, and passing it is an error of its own.
- The reader checks syntax, and the tree checks what needs memory, such as duplicate keys. Each reader's documentation says what it doesn't check.
- A tree takes a `const Allocator *`, null or left out meaning the heap, and is built over the reader unless a plan measures that building it directly is worth a second parser.

TOML fits least: only a tree can tell whether a document is valid, so the tree is its main interface.
