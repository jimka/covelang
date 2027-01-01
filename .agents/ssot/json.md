# JSON

`std::json`'s `Reader` and `Writer`, and `std::json::tree`'s `Document`: written in Cove, from plan `std-json` (2026-12-31). The convention shared with the other parsers is in [Parsers](parsers.md). The guide is `docs/std/json.md`, the reasons `docs/rationale/json.md`.

## Decisions

User decisions, 2026-12-30 and 2026-12-31:

- The reader keeps its first error, and `finish()` returns it.
- The tree rejects duplicate keys, with an option to keep them. The reader does not find them.
- `skip()` checks what it skips, and `skip_unchecked()` does not.
- The whole input is in memory, for the first version.
- Invalid UTF-8 and lone surrogate escapes are rejected.
- Performance first, memory second. Below 0.7 of yyjson's speed on any file, the user decides about binding yyjson. The tree stayed above, so std binds nothing.
- `key(level)` and `item(level)` require the level. With an optional one, a program that forgot it would still get a wrong value without an error.
- The tree's first estimate of nodes stays at one per 16 bytes of text (figures under Measured).
- `make bench-deps` may download yyjson and three JSON files at pinned commits. Nothing is vendored.
- A call of the writer in a wrong order fails an `assert`, and without asserts the builder with `INVALID_SYNTAX`, by a check that keeps what the innermost level is in a field of its own (2027-01-01). It is the rule for all writers ([Parsers](parsers.md)).
- `lib/` grows by at most 1,850 code lines and 5,400 lines in all for this module. The plan's estimate of 1,250 was too low for an API of many small functions. `skip_unchecked()`, the writer's copy of a text's last bytes by words, and the stack table for duplicate keys stay.

## Plan choices

Not the user's, and open to change:

- The tree is built directly, not over the reader, since that measured 1.2 to 1.7 times as fast. The two share `std::json::scan`. `tests/std/source/json/tree_test.cove` compares them on every truncation and one-byte change of its samples.
- `key()` and `item()` skip a value that the program did not read. `finish()` reads the rest of the text.
- `enter_object()` and `enter_array()` return a level, the count of open objects and arrays, or 0 on an error. `key(level)` and `item(level)` first read and check what is left of deeper ones, so a loop may be left early (plan `json-loop-levels`, 2026-12-31). A level that is not open gives false without an error.
- A level is a number, not an identity: one that is used after its object ended may name a later object at the same depth. Nothing finds that.
- `depth` is public, for the level after a step of `next()`. It is a `uint32_t`, since a `size_t` measured about 2% slower.
- `MAX_DEPTH` is 512, a bit per level.
- An integer is a number with neither a point nor an exponent. `as_int` refuses `1.0` and `1e3`.
- `take_double()` gives 0 for a number too large, and `as_double()` infinity, each with `OUT_OF_RANGE`. The tree rejects such a number. The reader accepts it as syntax, so there the two grammars differ.
- The second half of a surrogate pair that does not fit is `INVALID_ESCAPE` at the first half.
- `key()` with an array's level and `item()` with an object's fail an `assert`, and keep `WRONG_TYPE` without asserts.
- A failed call of the writer writes nothing of its value, though its comma may stand.
- The writer keeps what may come next, `_next`, and what may come after each value of the innermost level, `_level`. The levels around it take a byte each, which was up to 4% faster than a bit each and makes the writer 544 bytes, not 88.
- `finish()` with nothing written is a wrong order too, since an empty text is no JSON.
- After a refused call, or a level past `MAX_DEPTH`, or a `finish()` too early, the writer refuses every call, also when the program clears the builder. The asserts then stay quiet.
- Duplicate keys: up to 8 keys are compared with each other, up to 64 go into a table on the stack by a quick hash, and more into an allocated table by SipHash with a random key.
- A text that is given to the writer may not lie in its builder's memory ([Parsers](parsers.md)), also when the builder need not grow: allowing it there would make a call right or wrong by the room left. `append_to` follows `Builder::append`'s rule.
- A text of ASCII passes the UTF-8 check without a call: `utf8::is_valid` tests it 8 bytes at a time in place. The test was `std::json`'s own, and `std::protobuf` shares it (plan `std-protobuf-wire`, 2026-12-31).
- The search for the end of plain text in a string is `std::text::stop` and `std::text::scan`, shared with `std::xml` (plan `std-xml`, 2026-12-31): an SSE2 file for x86-64 and portable code for the rest. AVX2 gained nothing. The marks of 64 bytes that `skip_unchecked()` uses are `std::text::marks`, shared with `std::csv` (plan `std-csv`, 2026-12-31).

## Measured

`bench/compare` on 2026-12-31, at the end of the chain of three branches, Ryzen 9 7900, clang 20, default flags, yyjson 0.13.0, the middle of three passes ([results](../../docs/performance/results.md)). The figures are yyjson's time divided by std's, so above 1 std is faster. Runs differ by about 5%.

| Work | twitter.json | citm_catalog.json | canada.json | records |
| --- | --- | --- | --- | --- |
| parse, duplicate keys kept (target 0.9) | 1.01 | 1.12 | 0.89 | 0.85 |
| parse, the default (target 0.8) | 0.87 | 1.04 | 0.87 | 0.80 |
| write, compact (goal 0.5) | 0.61 | 0.50 | 0.81 | 0.74 |
| four fields of each status, `skip()` | 0.65 | | | |
| the same, `skip_unchecked()` | 0.84 | | | |

The search for a string's end moved to `std::text::scan` with plan `std-xml`. By their best times, none of 16 works became more than 2% slower, with the default placement of code or with functions aligned to 64 bytes, and some became up to 4% faster.

The first estimate of nodes, one per 16 bytes of text, was measured against one per 12 and 8 on the same day, at `-O2` with aligned functions, since `std::toml` gained by 8 ([TOML](toml.md)). The figures are the time with 16 divided by the time. Two copies of 16 differed by up to 2% on most files, 4% at the worst.

| Document | First parse, 12 | First parse, 8 | Repeated, 12 | Repeated, 8 |
| --- | --- | --- | --- | --- |
| canada.json | 1.00 | 1.00 | 1.10 | 1.09 |
| citm_catalog.json | 1.00 | 1.01 | 1.84 | 1.84 |
| twitter.json | 0.99 | 0.99 | 1.54 | 1.57 |
| records, 4 MB | 0.99 | 0.99 | 0.98 | 1.03 |
| small objects, 24 KB | 0.73 | 1.00 | 1.05 | 1.01 |
| small numbers, 31 KB | 1.01 | 1.00 | 0.62 | 1.00 |
| a configuration, 17 KB | 1.06 | 1.03 | 1.03 | 1.01 |
| prose, 80 KB | 1.00 | 0.86 | 1.01 | 0.65 |

- It stays at 16. The parser itself gains nothing: when freed memory stays in the process, the three are within 5%. The large differences come from when `malloc` gives memory back between parses.
- So their sign depends on the size. Over four kinds of generated documents of 8 KB to 4 MB, repeated parses with 8 ran at 0.4 to 2.7 times the speed of 16. Prose gained from 192 KB and lost from 48 to 128 KB. First parses gained up to 1.5 for dense documents of 48 to 96 KB, and were otherwise mostly within 5%.
- 8 would ask the allocator for 3 bytes per byte of text, not 1.5. The peak of resident memory was the same within 4% for the four large documents, since the array is trimmed after the parse.
- A program that parses many documents avoids the effect by raising `M_TRIM_THRESHOLD` and `M_MMAP_THRESHOLD` with `mallopt`, as the runs with kept memory did.

The check of the writer's order of calls, on 2027-01-01, at `cove build --release`, the median of five runs in µs. Prototype: a separate test per call, with the level's kind in a field.

| Work | Without the check | Prototype | Now |
| --- | --- | --- | --- |
| 2,000 objects of 5 members | 72.7 | 80.7 | 73.7 |
| the same, with an indent | 99.4 | 104.8 | 98.9 |
| 2,000 documents of one member | 19.2 | 24.0 | 21.0 |
| 20,000 strings | 78.6 | 82.4 | 74.9 |
| 20,000 booleans | 73.1 | 75.3 | 69.3 |
| 20,000 numbers of one digit | 65.3 | 71.3 | 70.3 |
| 20,000 empty arrays in 10,000 | 56.7 | 87.9 | 77.9 |
| twitter.json from the tree | 148.9 | 155.7 | 148.5 |
| citm_catalog.json from the tree | 300.1 | 333.1 | 300.5 |

Tried without a gain: AVX2, Clinger's fast path, inlining `eisel_lemire` into `decimal_to_double`, and reading an integer's digits eight at a time.

## Known gaps

- With duplicate keys kept, `records`, 4 MB of random objects, parses at 0.85 to 0.90 of yyjson's speed and canada.json at 0.88 to 0.90, below the target of 0.9.
- The writer is at 0.48 to 0.50 of yyjson's speed on citm_catalog.json, at the edge of its goal.
- There is no Neon file, and the portable code is not measured on Arm hardware. It is tested under QEMU.
- Stepping through a whole document with the `Reader` and converting its numbers takes longer than `Document::parse`, 1.1 to 1.6 times. The reader saves memory, not time.
