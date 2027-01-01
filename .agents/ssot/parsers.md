# Parsers

The convention that std's format readers share (`std::json`, `std::csv`, `std::toml`, `std::xml`, `std::ini`, the schema-free reader of `std::protobuf`): shared rules, not a shared trait or token type. Its core is **settled** (user decision, 2026-12-31), and the rest is what the four parsers made of it, open to change. `std::json` ([JSON](json.md)), `std::csv` ([CSV](csv.md)), `std::toml` ([TOML](toml.md)), `std::xml` ([XML](xml.md)), `std::ini` ([INI](ini.md)) and the reader and writer of `std::protobuf` ([Protocol Buffers](protobuf.md)) are implemented. The study, with its measurements, is [research/parser-conventions.md](../../research/parser-conventions.md), kept as written; this file is the one to change.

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

`std::ini` (user decisions, 2026-12-31, accepting the recommendations), for the plan `std-ini`:

- `;` and `#` behind a value are data by default, since dropping a part of a password or a URL would be silent. The program names the marks that start a comment there: `.inline_comments = ";"`, `"#"` or `";#"` (user decision, 2026-12-31, in place of a truth value for both).
- A line indented deeper than the entry before it is an error by default. `.indented = true` reads it as a further line of the value.
- UTF-8 is checked by default. `.utf8 = false` takes any bytes.
- The first version has no lookup by section and name, and no writer.
- `make bench-deps` may download inih and two test files, of PHP and Vim, at pinned commits; nothing is vendored.

The core of the convention, settled after four parsers (user decisions, 2026-12-31, accepting the recommendations). A new parser follows it, and its plan asks the user before departing from it:

- A reader works on a text in memory and allocates nothing. A reader of a file or a pipe, as in `std::csv`, needs a buffer and is the exception.
- The first error is kept, and `finish()` reads and checks the rest.
- Loops over nested values require the level.
- Error codes are shared, and places are byte offsets.
- A writer appends to a `Builder`.
- What a hostile text can cost has a limit.

A writer's wrong orders (user decision, 2027-01-01), for every writer: a call in a wrong order fails an `assert`, and without asserts it fails the builder with `INVALID_SYNTAX`. Nothing is written after that, and `finish()` returns the error. All four writers do this. So broken output never comes with success, unless the program clears the builder without testing `error()` first, which forgets the failure. Only `std::json` refuses further calls then too. On a builder that has failed already, `finish()` asserts nothing, since the document need not be whole then; only that of `std::protobuf` still asserts that nothing is open.

A text in the builder's own memory (the user asked for the check in every build, 2027-01-01; how it is made is not the user's): `Builder::refuse_own(text)` is the test, which each writer calls before it writes anything; the encoder of `std::protobuf::message` has its own, below. It fails an `assert`, and without asserts the builder with `EINVAL` in `error::ERRNO`, since none of std's own codes says it.

- The test must come first. A step before it, such as a comma or a line break, can move the builder's memory, and the text then lies in a freed block that no test recognises. Until 2027-01-01 `std::xml` and `std::csv::Writer::write_row` tested too late, so that even debug builds read freed memory.
- `std::protobuf::message` writes many texts in one call, so its encoder keeps the memory that the builder had at the start and tests each text against that with `Str::overlaps`.
- A text that begins before the builder's memory and reaches into it is refused too, as a builder over the middle of a caller's array allows.
- `csv::Field::append_to` does the same with its field, which it decodes into the builder. `Builder::append` itself keeps its rule: a text of its own is right while it need not grow, and nothing tests that.
- Not chosen: to follow the text when the builder moves it. Only the text of the current call can be followed. A value of an XML attribute, a later text of a CSV row and a later text of a message would still point at the freed block, and so would the program's own view in its next call.
- Cost, against a test in debug builds alone, at `-O3`: rows, records and whole messages take 1 to 7% more time, a JSON string of two letters 15% (0.6 ns), two raw bytes of `std::protobuf` 27% (0.13 ns), a raw JSON value 21% less. A cold function for the failure made some works faster and others slower, so there is none.

What the study suggested and the parsers changed, decided with it:

- A tree is built over the shared scanning code, not over the reader.
- A format may offer only a tree, as TOML does.
- Each format decides whether it checks UTF-8.
- `enter(kind)` and `position()` are not part of the convention.

## The convention, after four parsers

What the plans `std-json`, `std-csv`, `std-toml` and `std-xml` (2026-12-31) made of the study's suggestion. Beyond the settled core above, these are not the user's decisions unless marked, and are open to change.

These points hold for all:

- The program calls a value or a tree; nothing calls the program back.
- The whole text is checked against the format's grammar. What is not checked, the guide says.
- The first error ends the reading, and its place is a byte offset. `Str::line_and_column` turns it into a line and a column, except for a `csv::Reader` over a descriptor, which has its own.
- The codes are shared ([Errors](errors.md)): `INVALID_SYNTAX`, `INVALID_ESCAPE`, `UNEXPECTED_END`, `TOO_DEEP`, `DUPLICATE_KEY`, `WRONG_TYPE`. A format adds one only where a shared code would not say what is wrong.
- A typed read says that a value is of another type; it never converts silently.
- What a hostile text can cost has a limit: nesting, keys or attributes, and the time to find a repeated one.

These hold for the readers of steps, `std::json`, `std::csv` and `std::xml`, and for `std::ini` but where the table says otherwise:

- A reader is a value made over a `Str` (`json::Reader::over(text)`). It allocates nothing and needs no `free`; the input outlives it and its views.
- What was read is in the reader's fields, valid until the next step: `raw`, the bytes in the input, and `escaped`, whether decoding changes them. `is(text)`, `text(&arena)` and `append_to(&builder)` decode on request.
- After the first error every step gives `END` or false, and every typed read a zero value. The helpers are `[[discardable]]`, and `finish()` returns the error (user decision). `error()` gives it earlier.
- `finish()` reads and checks the rest of the text.
- What the program does not read is passed over and checked. A program never has to skip by hand.
- A writer appends to a `Builder` of the program's, whose calls return nothing and whose errors the builder keeps. `finish()` returns the first.

Where they differ:

| Point | `std::json` | `std::csv` | `std::toml` | `std::xml` | `std::ini` |
| --- | --- | --- | --- | --- | --- |
| Interface | reader, writer, tree | reader, writer | tree | reader, writer | reader (user decision) |
| A step | `next()` gives a `Kind`, `END` is 0 | `next_row()` gives a `bool`: a row is the only kind | none | as JSON | as JSON |
| What a step read | the fields | `row`, a slice of the program's array | – | the fields, with `name` | `section`, `name` and `value`, plain texts: nothing needs decoding, so no `raw`, `escaped`, `is`, `text` or `append_to` |
| Nested values | `key(level)`, `item(level)`, level required (user decision), from `enter_object()` and `enter_array()` | none | – | `child(level)` alone: an element is open once it is read | none: `section` takes the place of a nested loop |
| UTF-8 | checked | not checked (user decision): files in other encodings are common | checked | checked, and each character | checked, with an argument that takes any bytes (user decision) |
| Repeated names | the tree finds them; the reader would need memory | `column()` finds a repeated heading | always found | always found, by 256 bits per tag | given as they stand: many files repeat names on purpose |
| Input | in memory | also by row from a descriptor (user decision) | in memory | in memory | in memory |
| Places | `offset()` | `offset()`, `line_and_column()` | `doc.offset`, `doc.earlier`, and each `Value.offset`, since people write the file | `offset()` | `offset()` |
| Numbers | `as_int()` and `take_int()` with their like | `int_at(i)` and its like | `as_int()` and its like | none: XML has no numbers | `int_value()` and its like, and `bool_value()` |
| Deepest nesting | 512 levels, a bit each | – | 512 | 256, 8 bytes each | – |

`std::protobuf` (plan `std-protobuf-wire`, 2026-12-31) follows the settled core. It is the first format of bytes and not of text, and differs in these points:

| Point | `std::protobuf` |
| --- | --- |
| Interface | reader, writer |
| A step | `field(level)` gives a `bool`: a field is the only kind |
| What a step read | `number` and `type`; the value through a `take_` function for each type of the `.proto` file, since the bytes do not name the type |
| Nested values | `field(level)`, from `enter()`; `item(type)` gives repeated numbers and needs no level |
| What is checked | not the inside of a length-delimited field that the program neither enters nor takes (user decision) |
| UTF-8 | checked by `take_string()`, not by `take_bytes()` |
| Repeated names | allowed: the protocol gives them a meaning |
| Typed reads | 32-bit reads take the low 32 bits of a longer number, as the protocol requires |
| After a wrong typed read | no current field |
| Places | `offset()`, a byte of the outermost message |
| Deepest nesting | 100 levels, 4 bytes each |

`std::protobuf::message`, the runtime for generated messages (plan `std-protobuf-messages`, 2027-01-01), is its tree. It departs from what trees share in two points:

- It allocates from an `Arena` only, and takes no `const Allocator *` (user decision, 2027-01-01). A full arena is an error.
- The place of an error is a result of `decode`, as there is no reader that could keep it.

A tree:

- It is the only interface when only a tree can say whether a document is valid, as for TOML. It is an extra module when it only needs memory to be convenient, as for JSON. XML has none yet.
- JSON's is built directly over the shared scanning code, not over the reader, which measured 1.2 to 1.7 times as fast.
- It takes a `const Allocator *`, holds one array of nodes and one copy of the text, and decodes in that copy.
- A chain of `?.` cannot end in a method with several results, so a tree's typed reads need a test for null before them.

## Shared code

- `utf8::is_valid`: whether a text is UTF-8, with a test for ASCII in place, for the strings of JSON and Protocol Buffers.
- `std::text::stop`: the first of 16 bytes that is one of four, or a control character. An SSE2 file and a portable one. Its test of a word, `_stops`, also serves the writers of `std::json` and `std::csv`.
- `std::text::scan`: `find_stop`, the loop over it, for the strings of JSON, the texts and values of XML and the comments behind a value of INI.
- `std::text::marks`: marks of 64 bytes, for `std::csv`, `std::ini` and `std::json`'s `skip_unchecked()`.
- `std::json::scan`: digits to numbers, for `std::toml` too.

## What makes them fast

For running through text:

- Jump to the end of a run of plain bytes with a `switch` on its length, rather than add the length to the pointer. The processor then guesses a branch and need not wait for the compare. The comment must say why, since the addition looks simpler.
- Leave the function from the `switch`, with `return q;`, not by a `break` into a loop over the last bytes. That gained 4 to 9% for XML. JSON needs a `__builtin_expect` after it to keep its speed.
- Skip spaces by a compare and a branch, for the same reason.
- Read a run of digits by its length, eight at a time, then the rest in one step.
- For texts below 16 bytes, two overlapping words of 8 or 4 bytes beat a loop over bytes.
- Marks of 64 bytes beat a search per piece when the pieces are short and end at one of a few bytes, as in CSV.
- When a vector step fails, take a fixed amount one byte at a time before the next vector, or back off, so that a text full of special characters is not slower than a plain loop (`std::encoding`).
- Send the end of a text through the same vector code over a filled-up block, rather than keep a second loop for it. It measured faster for most short texts, though not for the shortest (`std::encoding`).
- AVX2 gained nothing over SSE2 in any parser but on long plain fields. Portable vectors are slow on RISC-V without its vector extension.
- Vectors do not help for names: a search for the end of a name gained nothing in XML, and TOML's parser has none at all.

For the parser around it:

- Keep the place in a local variable during a step, and write `[[inline]]` at the calls of the shared scanning functions.
- Pass the parts of a place by value on the hot path. A pointer to a struct of them cost about 10%, since the values then lie in memory.
- Load a struct of marks field by field (`{ self._block.start, … }`) where it was stored field by field. A copy of the struct loads two fields at once, and the processor waits for both stores. That made `std::ini` 1.4 to 1.7 times as fast, and gave `std::csv` nothing.
- Join a check that nearly always passes to a test that is there already. `std::json::Writer` tests the order of calls together with whether lines are asked for, `(indent | (next ^ wanted)) != 0`. A test of its own made writing small objects about 10% slower, and the joined one 1 to 3%. Empty arrays still take 37% longer, documents of one member 9% and numbers of one digit 8% ([JSON](json.md)).
- Move what is rare out of the hot function and mark it `gnu::cold` or `gnu::noinline`: errors, references, the reading of what a loop left behind.
- Check in one pass at the start what no step then needs to check. For XML's characters and UTF-8 that is 8 to 20% of the time.
- Few allocations matter more than vectors for short texts: a copy of the text, one array of nodes and decoding in place made TOML's tree 3 to 6 times as fast as tomlc17 with a byte-by-byte parser.
- Check and decode a tree's text in one pass over its own copy. Checking first and decoding after was slower.
- A tree that converts everything can be faster than stepping through the same document with the reader.
- A small function that folds away where it is called may still look too large to clang, which then ignores `inline`. `gnu::always_inline` made `std::protobuf`'s reader 1.4 times as fast ([Inlining](inlining.md)).
- Two builds of the same code differ by 2 to 4% from where the code lies in memory. Compare builds with `-falign-functions=64` before acting on such a difference.

## What goes wrong

- A program that leaves the loop of a nested value early would go on inside it. So a reader of nested values takes the level in a loop's call, and reads the rest of the deeper values first.
- An error that a typed read keeps should leave the current piece readable, since the program is still in its loop's body.
- A writer that measures a text and then writes it must say what holds when the text lies in its output's memory. One that keeps no place in its builder lets a program clear the builder between two pieces.
- `Builder::clear` forgets a failure with the text. A program that empties a writer's builder between two pieces must test `error()` first, or `finish()` reports no loss.
- Two checks that run one after the other keep the first error found, not the first in the text. XML's prototype read the declaration before it checked the bytes, and gave the wrong error for a wrong byte in it. Read only what is checked.
- A sender may choose the keys, so a walk to find a repeated key needs a limit, and an index above it a secret.
- Code that looks at a name's bytes takes another path near the text's end. XML's prototype missed a repeated attribute there. Test at each distance from the end, in a block of the text's exact size under ASan.
- A fast path accepts what the slow one would refuse. XML's prototype compared an end tag with all of the start tag, and took `</a b='1'>` for the end of `<a b='1'>`. Compare only the bytes that the rule is about.
- What to pass for another program's files is a claim about that program. The plan of `std::ini` listed WireGuard's files as plain, but they have comments after any `#`. Check each in the program's source.
- A reader of a descriptor must carry the line and also the column of what left its buffer.
- A format of bytes has no way to see some mistakes, such as a number read as another type of the same size. The guide must say which.

## How to test one

- A table of texts with their code and offset, each run through every way of reading: by steps, by helpers, by skipping, and by `finish()` alone.
- Every truncation of a few samples that hold every construct.
- Another parser as judge, on every change of one byte of the samples: JSON's tree against its reader, expat against `std::xml`. The two must agree on what is valid. One-byte changes do not find a fault that needs two, such as the end tag above.
- Where no other parser is at hand, a second reader in the test, written straight from the grammar and sharing no code. That of `std::protobuf` takes some 60 lines.
- A conformance suite, opt-in, since none is vendored. It misses common texts: toml-test has no float such as `1.5e-3`, which the plan's rule for dates misread. Test ordinary values of every kind beside it.
- Every split of the input, for a reader of a descriptor, with a `SOCK_SEQPACKET` socket pair: each packet of one byte is one read, without a thread.
