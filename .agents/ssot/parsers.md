# Parsers

The convention that std's format readers share (`std::json`, `std::csv`, `std::toml`, `std::xml`, `std::ini`, the schema-free reader of `std::protobuf`): shared rules, not a shared trait or token type. **Provisional**: a suggestion from a study, not a law, to be settled after the phase with CSV, TOML and XML. `std::json` ([JSON](json.md)), `std::csv` ([CSV](csv.md)) and `std::toml` ([TOML](toml.md)) are implemented. The study, with its measurements, is [research/parser-conventions.md](../../research/parser-conventions.md), kept as written; this file is the one to change.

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
- Base64 in `std::encoding` uses portable vectors, with no target files (plan `encoding-vector-base64`, replacing the scalar form); heavy users are still pointed to simdutf. Decoding is as lenient as simdutf's.

Phase 2 (user decisions, 2026-12-31, accepting the recommendations), for the plans `json-loop-levels`, `std-csv`, `std-toml` and `std-xml`:

- **JSON:** `key(level)` and `item(level)` require the level, so a loop may be left early. An optional level would keep the silent wrong value.
- **CSV:** UTF-8 is not checked, which the documentation says. A row of another length and a stray `"` in an unquoted field are errors by default, each with an option that allows it. The first version reads a file or pipe by row. Spreadsheet formulas are documented, not changed.
- **TOML:** version 1.1, not the roadmap's 1.0, and no writer in the first version.
- **XML:** a DOCTYPE is stepped over and reported as a step of its own; nothing in it is loaded or expanded. The first version has a writer.
- `make bench-deps` may download the comparison libraries and test files of all three at pinned versions, and Cargo the crate `csv`; nothing is vendored.
- The order: `json-loop-levels`, then CSV and TOML at the same time, then XML.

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

## What std::json found

Departures from the convention in plan `std-json` (2026-12-31), not the user's and open to change:

| The convention | `std::json` | Why |
| --- | --- | --- |
| The tree is built over the reader | Built directly, over shared scanning code | Measured 1.2 to 1.7 times as fast |
| `enter(kind)` | `enter_object()` and `enter_array()` | Only two kinds can be entered |
| The program skips what it does not want | `key()` and `item()` skip it | A forgotten `skip()` would misread the document |
| `key()` and `item()` | `key(level)` and `item(level)`, with the level that `enter_object()` or `enter_array()` gave | A loop that is left early would else go on inside the nested value (plan `json-loop-levels`; that the level is required is the user's decision) |
| `finish()` checks that nothing is left | It reads the rest | Unread values are not an error of the document |
| A number's value is a field | `as_int()`, `as_uint()`, `as_double()` convert on request | Up to 1.27 times as fast on canada.json |
| `position()` on the reader | `Str::line_and_column(offset)`, for every parser | A tree and the other parsers need the same |

Speed rules that hold for the other parsers:

- Jump to the end of a run of plain bytes with a `switch` on its length, rather than add the length to the pointer. The processor then guesses a branch and need not wait for the compare. The comment must say why, since the addition looks simpler.
- Skip spaces by a compare and a branch, for the same reason.
- Read a run of digits by its length, eight at a time, then the rest in one step.
- Keep the place in a local variable during a step, and write `[[inline]]` at the calls of the shared scanning functions.
- For texts below 16 bytes, two overlapping words of 8 or 4 bytes beat a loop over bytes.
- Check and decode a tree's text in one pass over its own copy. Checking first and decoding after was slower.
- A tree that converts everything can be faster than stepping through the same document with the reader.
- When a vector step fails, take a fixed amount one byte at a time before the next vector, or back off, so that a text full of special characters is not slower than a plain loop (`std::encoding`).
- Send the end of a text through the same vector code over a filled-up block, rather than keep a second loop for it. It measured faster for most short texts, though not for the shortest (`std::encoding`).
- Portable vectors are slow on RISC-V without its vector extension.

Other findings:

- A program that leaves the loop of a nested value early would go on inside it. So a reader of nested values takes the level in a loop's call, and reads the rest of the deeper values first (plan `json-loop-levels`). Mark the function that reads the rest `gnu::cold`, and keep its test to one compare.
- A writer that measures a text and then writes it must say what holds when the text lies in its output's memory.
- Error codes for the grammar are shared: `INVALID_SYNTAX`, `INVALID_ESCAPE`, `UNEXPECTED_END`, `TOO_DEEP`, `DUPLICATE_KEY`, `WRONG_TYPE` ([Errors](errors.md)).
- A chain of `?.` cannot end in a method with several results, so a tree's typed reads need a test for null before them.

## What std::csv found

Departures from the convention in plan `std-csv` (2026-12-31), not the user's unless said so, and open to change:

| The convention | `std::csv` | Why |
| --- | --- | --- |
| `next()` returns a kind | `next_row()` returns a `bool` | A row is the only kind |
| What was read is in the reader's fields | `row`, a slice of the program's array | A row has many fields |
| `over()` checks UTF-8 | It does not (user decision) | Files in other encodings are common |
| `Str::line_and_column(offset)` | `line_and_column()` on the reader | The text before may have left the buffer |
| The whole input is in memory | `from()` reads a descriptor by row (user decision) | Large files and pipes are common |

For the other parsers:

- Marks of 64 bytes beat a search per piece when the pieces are short. `std::text::marks` finds one byte or any of three.
- A reader of a descriptor must carry the line and also the column of what left its buffer.
- A writer that keeps no place in its builder lets a program clear the builder between two pieces.
- Test every split of the input with a `SOCK_SEQPACKET` socket pair: each packet of one byte is one read, without a thread.
- An error that a typed read keeps should leave the current piece readable, since the program is still in its loop's body.

## What std::toml found

Departures from the convention in plan `std-toml` (2026-12-31), not the user's and open to change:

| The convention | `std::toml` | Why |
| --- | --- | --- |
| A reader is the base, and a tree sits on top | Only a tree | Only a tree can find an invalid document |
| The first error is kept until `finish()` | `parse` returns it | There are no steps between which it could be kept |
| `position()` | `doc.offset`, with `doc.earlier` for a repeated key, and `Str::line_and_column` | As `std::json::tree` |
| The tree gives no places | Every `Value` has a public `offset` | People write the file, so a wrong type must be shown at its line |

Findings for the other parsers:

- A conformance suite misses common texts. toml-test has no float such as `1.5e-3`, which the plan's rule for dates misread. Test ordinary values of every kind beside the suite.
- Pass the parts of a place by value on the hot path. A pointer to a struct of them cost about 10%, since the values then lie in memory.
- Few allocations matter more than vectors for short texts: a copy of the text, one array of nodes and decoding in place made the tree 3 to 6 times as fast as tomlc17 with a byte-by-byte parser.
- One function that reads the items of arrays and inline tables keeps the rule for commas in one place.
- A sender may choose the keys, so a walk to find a repeated key needs a limit, and an index above it a secret.
