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
- `make bench-deps` may download yyjson and three JSON files at pinned commits. Nothing is vendored.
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
- Duplicate keys: up to 8 keys are compared with each other, up to 64 go into a table on the stack by a quick hash, and more into an allocated table by SipHash with a random key.
- A text that is given to the writer may lie in its builder's memory only while the builder need not grow. An `assert` checks it, since the length is measured before the bytes are written. `append_to` follows `Builder::append`'s rule.
- `std::json::stop` has an SSE2 file for x86-64 and portable code for the rest. AVX2 gained nothing. It finds only the end of plain text in a string; the marks of 64 bytes that `skip_unchecked()` uses are `std::text::marks`, shared with `std::csv` (plan `std-csv`, 2026-12-31).

## Measured

`bench/compare` on 2026-12-31, at the end of the chain of three branches, Ryzen 9 7900, clang 20, default flags, yyjson 0.13.0, the middle of three passes ([results](../../docs/performance/results.md)). The figures are yyjson's time divided by std's, so above 1 std is faster. Runs differ by about 5%.

| Work | twitter.json | citm_catalog.json | canada.json | records |
| --- | --- | --- | --- | --- |
| parse, duplicate keys kept (target 0.9) | 1.01 | 1.12 | 0.89 | 0.85 |
| parse, the default (target 0.8) | 0.87 | 1.04 | 0.87 | 0.80 |
| write, compact (goal 0.5) | 0.61 | 0.50 | 0.81 | 0.74 |
| four fields of each status, `skip()` | 0.65 | | | |
| the same, `skip_unchecked()` | 0.84 | | | |

Tried without a gain: AVX2, Clinger's fast path, inlining `eisel_lemire` into `decimal_to_double`, and reading an integer's digits eight at a time.

## Known gaps

- With duplicate keys kept, `records`, 4 MB of random objects, parses at 0.85 to 0.90 of yyjson's speed and canada.json at 0.88 to 0.90, below the target of 0.9.
- The writer is at 0.48 to 0.50 of yyjson's speed on citm_catalog.json, at the edge of its goal.
- There is no Neon file, and the portable code is not measured on Arm hardware. It is tested under QEMU.
- Stepping through a whole document with the `Reader` and converting its numbers takes longer than `Document::parse`, 1.1 to 1.6 times. The reader saves memory, not time.
