# Conventions for the parsers of tier 3

Date: 2026-12-30. Scope: what the readers of `std::json`, `std::csv`, `std::toml`, `std::ini`, `std::xml` and `std::protobuf` should have in common, before any of them is planned. The user asked for it that day, as the start of tier 3.

**This is a suggestion, not a decision.** The plans may depart from it where they learn something better, and say why. The report stays as it was written. The convention in force lives in `.agents/ssot/`, once the questions of section 8 are answered.

Section 1 lists what std has already decided. Section 2 surveys how other parsers work. Section 3 gives the measurements and section 4 the suggested convention. Section 5 shows it in use, section 6 goes through each format, section 7 lists what was not chosen, and section 8 holds the questions for the user.

## Summary

- **Share rules, not an interface.** The formats differ too much for one trait or one token type. They can share how a reader steps, fails, gives text, nests and ends.
- **`next()` returns only the kind of what it read.** The text and the number are fields of the reader. In the prototypes this cost at most 10% against typed reads and against building a tree directly. Returning a token and an `Error` at each step cost 20 to 30% against a reader that keeps its error.
- **The reader keeps its first error, and `finish()` gives it.** `string::Builder` and `io::FileWriter` already work this way.
- **The roadmap's "pull layer that never allocates" holds, with one limit.** A reader can check syntax without memory. It cannot find duplicate keys without memory, which TOML forbids. That check belongs to the tree.
- **The convention does not decide whether we match yyjson.** The prototype's tree is 1.4 to 1.7 times slower than yyjson's, whether it is built over the reader or directly. The gap is in the scanning code, which is the JSON plan's work.
- **Text is given as it stands in the input, with a flag when it holds escapes.** The reader checks escapes as it scans, and decodes them only when asked.

## 1. What is already decided

- Each parser has a pull layer that never allocates, and an opt-in tree from the caller's allocator (ROADMAP.md, Tier 3).
- A function that can fail returns its values, then an `Error`. A sink that keeps its first failure may return nothing from each write, and gives the failure once (`docs/std/error.md`, The convention).
- Text is a `Str`, and a buffer to fill is a `Slice<char>`. An `Error` holds a 32-bit code and a domain, so it has no room for a position.
- A new module starts from the fastest strategy known and is measured against the common implementations (ROADMAP.md, principle 1).
- Accurate information for the developer comes first (`CLAUDE.md`).

## 2. How other parsers work

Sources are shallow clones of 2026-12-30, except Zig's files, which are from 0.15.2.

| Parser | A step gives | Text | Position of an error | Nesting |
| --- | --- | --- | --- | --- |
| Zig `std.json.Scanner` | a tagged union, or an error | a view, or parts when input arrives in pieces | line and column, if enabled first | a bit per level, allocated |
| Go `jsontext.Decoder` | a token and an error | valid until the next read | byte offset and JSON Pointer | at most 10,000 levels |
| jiter (Rust) | typed reads: `peek`, `next_bool`, … | a view, or decoded into a reusable buffer | byte index; line and column computed on request | at most 200 levels |
| simdjson On-Demand | typed reads over an index of the whole input | decoded into the parser's buffer | - | - |
| yyjson | a whole tree | decoded, in a copy or in place | byte position; line and column computed on request | no limit by default |
| quick-xml (Rust) | an event, or an error | a view, still escaped | byte offset | open names, allocated |
| expat | callbacks | decoded, in pieces | line and column | - |
| toml_parser (Rust) | callbacks | spans and how they are encoded | span | at most 80 levels, by a guard |
| csv-core (Rust) | a field or a record | copied into the caller's buffer | line | none |
| inih | a callback per value | null-terminated strings | line | none |

A dash means that the study did not look it up.

What they agree on:

- **Position is computed late.** jiter and yyjson keep an offset, and count lines only when a caller asks.
- **Views come first, and decoding is separate.** jiter, quick-xml and toml_parser all give the input's own bytes where they can.
- **Meaning sits above syntax.** toml_parser describes three phases: tokens, the physical layout, and the logical layout. Duplicate keys are found in the `toml` crate above it. go-toml has a separate tracker for them.
- **Finding duplicates takes memory.** Go's decoder rejects duplicate names by default, and keeps every name of each open object to do so.

Where they differ, simdjson's design document argues against callbacks: the program loses track of where in the document it is, and must rebuild that itself.

## 3. Measurements

### 3.1 Method

The prototypes are Cove programs built with `-O2` by `build/release/cove` at 8dd572ac, with clang 20.1.2, on an AMD Ryzen 9 7900 under WSL2. Each figure is the best of many runs on one core, with nothing else running. Two runs of one binary agreed within about 1%. A rebuild after unrelated changes moved one figure by 7%, so smaller differences between variants mean little.

Inputs:

- **twitter.json**, 632 KB: text, much of it Japanese.
- **citm_catalog.json**, 1.7 MB: many small objects.
- **canada.json**, 2.3 MB: almost all floating-point numbers.
- **freedesktop.org.xml**, 2.5 MB, from this machine's `shared-mime-info`.
- **A generated CSV file** of 60,001 rows, a fifth of them with a quoted field.

The counts of tokens, nodes and extracted values agreed between the prototypes and the libraries.

### 3.2 What the interface of a step costs

Each row reads the whole of a JSON document, adds up the lengths of its strings and converts its numbers. Figures are GB/s, and higher is better.

| Interface | twitter | citm | canada |
| --- | --- | --- | --- |
| Token and `Error` returned at each step | 2.08 | 1.89 | 0.48 |
| Token filled in, error kept by the reader | 2.72 | 2.70 | 0.60 |
| Typed reads | 2.95 | 3.02 | 0.63 |
| Typed reads, numbers in one pass | 2.94 | 3.11 | 1.12 |
| Kind returned, text and number in the reader, numbers in one pass | 3.38 | 3.07 | 1.03 |

- **Returning an `Error` with each token costs 20 to 30%** against the same token with a kept error.
- **Returning only the kind costs little or nothing** against typed reads: 1% on citm and 8% on canada. It is faster on twitter, but there it also has a shortcut for the `:` after a key that the typed reader lacks.
- **Reading each number once matters more than any interface.** The first three rows scan a number to find its end, then again to convert it. One pass is 1.8 times as fast on canada.

### 3.3 Trees

| Tree | twitter | citm | canada |
| --- | --- | --- | --- |
| Cove, over the kind-only reader | 2.81 to 3.01 | 2.92 | 1.00 |
| Cove, built directly with the same scanning code | 2.89 | 3.23 | 1.07 |
| yyjson | 4.68 | 4.46 | 1.73 |
| simdjson DOM | 5.49 | 5.76 | 1.64 |

Building over the reader costs up to 10%. Both Cove trees are well behind yyjson, so the reader's interface does not explain the gap. The prototype had one round of tuning.

yyjson and simdjson also validate UTF-8, which the prototype's figures leave out. `utf8::validate` ran at 69 GB/s or more on these files, so adding it would cost about 5% or less.

### 3.4 Taking a few values from a large document

The task is the one in simdjson's design document: four fields of each of twitter.json's 100 statuses.

| Reader | GB/s |
| --- | --- |
| Tokens, the program tracking its place by depth | 2.80 |
| Kind-only reader with helpers, skipped values checked | 3.43 |
| Kind-only reader with helpers, skipped containers matched by brackets and strings only | 3.88 |
| simdjson On-Demand | 11.58 |

simdjson indexes the whole input first, with vector instructions. That needs memory in proportion to the input, so it does not fit a reader that never allocates. It could be a separate layer later.

### 3.5 XML and CSV

| Reader | GB/s |
| --- | --- |
| Cove XML, tags and text | 2.36 |
| Cove XML, attributes too | 1.81 |
| quick-xml, tags and text | 0.64 |
| quick-xml, attributes too | 0.57 |
| pugixml, tree | 1.92 |
| expat, callbacks | 0.26 |
| Cove CSV, a kind for each field and row end | 1.69 |
| Cove CSV, a row at a time | 1.69 |
| csv-core, a record at a time | 1.14 |

**The XML figures flatter Cove.** The prototype checks that tags match, but not entity names, the characters of names or repeated attributes. expat checks and decodes far more. The figures show only that the convention leaves room to compete. csv-core copies fields into a buffer, where the CSV prototype gives views.

### 3.6 Correctness

The JSON prototype read the 283 files of JSONTestSuite that must be accepted or rejected, and was wrong on 19:

- 4 are numbers such as `2.e3`, a mistake in the prototype's number check.
- 15 are invalid escapes, such as `"\x"`. The prototype found where a string ends and left its escapes for the decoder.

The second group is a lesson for the convention. If decoding is optional, checking must not wait for it, or a program that never decodes accepts a broken document.

A build with ASan and UBSan read all 318 files and the three large ones without a report.

## 4. The suggested convention

1. **A reader is a value made over a `Str`:** `json::Reader r = json::Reader::over(text);`. It copies nothing and allocates nothing, so it needs no `free`. The input must outlive it and every view it gives.
2. **`next()` returns the kind of what it read,** an enum of the module. `END` is 0 and means the end of the input or a failure.
3. **What was read is in the reader's fields,** valid until the next step: `raw`, the bytes in the input, `escaped`, whether they need decoding, and a number's value.
4. **The first error is kept.** Every later step gives `END`, and every typed read a zero value. The helpers are `[[discardable]]`, so a call that ignores its result does not warn.
5. **`finish()` ends a reading.** It checks that nothing is left and returns the first `Error`. `error()` gives it earlier.
6. **`position()` gives the line and column,** counted from the start only when asked for. `offset()` gives the byte. The `Error`'s code says what was wrong.
7. **Escapes are checked by the step and decoded on request:**
    - `r.is("name")` compares without memory, whether or not the text holds escapes.
    - `r.append_to(&builder)` decodes into a `Builder`.
    - `r.text(&arena)` gives the view itself, or a decoded copy in the arena when it holds escapes.
    - The field is called `raw`, so that `r.raw == "name"` looks as risky as it is.
8. **Helpers sit on top of `next()`** for the common shapes: `enter(kind)`, `key()`, `item()`, typed reads such as `take_int()`, and `skip()`.
9. **Nesting has a fixed limit,** held in the reader, and passing it is an error of its own. JSON needs a bit per level: 512 levels take 64 bytes. XML needs 4 bytes per level, the offset of the open tag's name.
10. **The reader checks syntax, and the tree checks meaning.** Whatever needs memory in proportion to the input, such as duplicate keys, belongs to the tree. Each reader's documentation says what it does not check.
11. **The tree takes a `const Allocator *`,** null or left out meaning the heap, and is built over the reader unless a plan measures that building it directly is worth a second parser.

The weak point is rule 5. A program that forgets `finish()` takes a broken document for a short one, and Cove has no warning for it today. A `Builder` or a `FileWriter` whose error is never read has the same weakness.

## 5. The convention in use

The JSON and XML loops below were run as prototypes, under slightly other names. The TOML and INI loops were compiled against stubs.

JSON, with helpers:

```cove
json::Reader r = json::Reader::over(text);
r.enter(json::OBJECT);

while (r.key()) {
    if (r.is("port")) {
        port = r.take_int();
    } else {
        r.skip();
    }
}

Error e = r.finish();
```

XML, by kind:

```cove
for (xml::Kind k = r.next(); k != xml::END; k = r.next()) {
    if (k == xml::START && r.is("glob")) {
        while (r.next_attribute()) { … }
    }
}
```

TOML, by kind, where a header line sets the table:

```cove
for (toml::Kind k = r.next(); k != toml::END; k = r.next()) {
    if (k == toml::TABLE) {
        in_server = r.is("server");
    } else if (k == toml::KEY && in_server && r.is("port")) {
        port = r.take_int();
    } else if (k == toml::KEY) {
        r.skip();
    }
}
```

CSV and INI have one shape of item, so they need no kinds:

```cove
while (r.next_row(fields, &count)) { … }

while (r.next()) {
    if (r.section == "server" && r.key == "port") { … }
}
```

## 6. Each format

- **JSON** fits every rule. Its plan must close the gap to yyjson, or bind it, as the roadmap says. It also needs `std::fmt` to read a number from the start of a longer text and say where it ended. `fmt` has all the parts, but takes only a text that is one whole number.
- **CSV** fits rules 1 and 3 to 7. A row at a time is as fast as a field at a time and simpler to use. The caller gives the array of fields, and the count tells when a row had more.
- **TOML** fits least. A reader can give headers, keys and values in the order they are written, but only a tree can say whether the document is valid. Most programs want the tree, so it is the module's main interface and the reader its lower layer.
- **INI** has no standard. Its plan must choose a dialect, and its reader needs one step per value.
- **XML** fits every rule. Attributes are read by a second, inner step, only when asked for. The reader checks that end tags match from the offsets of rule 9.
- **Protobuf** has no text, escapes or line numbers. Rules 1, 4, 5, 10 and 11 apply to its schema-free reader. The generated decoders need their own design ([protobuf.md](protobuf.md)).
- **`std::encoding`** is not a parser, and nothing here binds it.

## 7. Not chosen

- **One trait or token type for all formats.** No program reads both XML and CSV through one loop, and a shared token would carry fields that most formats leave empty.
- **Callbacks.** They are fast, but the program must keep track of its own place. Cove has no closures, so each callback would also need a context struct.
- **A token and an `Error` at each step.** It is std's usual form and cannot be forgotten, but it costs 20 to 30% and a test at every call.
- **Typed reads alone,** as simdjson and jiter have. They need no nesting stack at all, but a program that does not know the document's shape needs kinds anyway.
- **Always decoded text.** It needs memory for each escaped string, or a writable input to decode in place.
- **Input in pieces.** Zig supports it, and its token type has eight extra variants for partial and allocated text. CSV rows and JSON lines can be read one at a time through `io::LineReader` or a buffer, which covers most large inputs. A quoted CSV field may hold a line break, so the CSV plan must look at that case.

## 8. Questions for the user

1. **Kept errors.** Is `finish()` acceptable, given that a program can forget it? Recommendation: yes, for the speed and the shorter loops. A later warning for a reader that is never finished would remove the weakness.
2. **Duplicate keys in JSON.** RFC 8259 says names should be unique, but does not require it. Should the tree reject them, or keep them all? Recommendation: reject by default, with an option to keep them, since a silent duplicate is usually a mistake.
3. **Skipping.** Should `skip()` check what it skips? Recommendation: yes. `skip_unchecked()`, 13% faster on the extraction above, can be asked for by name.
4. **Whole input only.** May the first version of each reader require the whole input in memory? Recommendation: yes, with CSV read by row from a file as the first exception to consider.
