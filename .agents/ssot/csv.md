# CSV

`std::csv`'s `Reader` and `Writer`: written in Cove, from plan `std-csv` (2026-12-31). The convention shared with the other parsers is in [Parsers](parsers.md). The guide is `docs/std/csv.md`, the reasons `docs/rationale/csv.md`.

## Decisions

User decisions, 2026-12-31:

- UTF-8 is not checked, which the documentation says.
- A row of another length and a stray `"` in an unquoted field are errors by default, each with an option that allows it.
- The first version reads a file or pipe by row.
- Spreadsheet formulas are documented, not changed.
- `make bench-deps` may download zsv and three CSV files at pinned commits, and Cargo the crate `csv`. Nothing is vendored.

## Plan choices

Not the user's, and open to change:

- `next_row()` reads a row into an array of the program's, and `row` is a slice of it. A row with more fields is `NO_ROOM`, and `columns` then says how many it has.
- The reader keeps the marks of 64 bytes, from `std::text::marks`, which `std::json`'s `skip_unchecked()` uses too. A search for each field was 1.3 to 2 times slower.
- `_read_row` is one long function, so that the marks and the place stay in registers.
- `from` reads a cut row again from its start, rather than keep a state to go on from.
- `from` keeps the line and the column of what has left the buffer, so `line_and_column()` is right also when a line began there. A lone carriage return ends a row and no line, so a row may start in the middle of a line.
- `DUPLICATE_KEY` is placed at the second column, and the error of a typed read at its field, the opening quote included.
- A call of the writer in a wrong order fails an `assert`, and without asserts the builder with `INVALID_SYNTAX`, the user's rule for all writers of 2027-01-01 ([Parsers](parsers.md)). The wrong orders are an `end_row()` without a field, as in `write_row` of no texts, and a `finish()` in the middle of a row. The check is in those two alone, so a field costs nothing more. Writing the five texts of `bench/compare` took from 5% less to 2% more time, rows of three numbers 12 to 16% less, and rows of one text of two letters 13% more. Joining it to the test for an empty row gained nothing.
- A delimiter that is not allowed fails an `assert`, and without asserts it is `INVALID_SYNTAX` in the reader, at byte 0, and in the writer's builder (user decision, 2027-01-01). It is tested once, when the reader or writer is made. The writer's test goes away for a constant.
- The writer keeps no place in the builder, only whether its row is still empty, so a program may clear the builder between rows.
- No text may lie in the builder's memory ([Parsers](parsers.md)). `write_row` tests all its texts before it writes the first, which can move that memory.
- The writer quotes a first field that starts with a byte order mark of UTF-8 or UTF-16, since the reader would skip or refuse it.
- `nan` and `inf` are written and read, as `std::fmt` does.
- The writer tests eight bytes of a field at a time with `std::text::stop::portable`, which it shares with `std::json` (plan `std-xml`, 2026-12-31).

## Measured

`bench/compare` on 2027-01-01, Ryzen 9 7900, clang 20, default flags, the middle of three passes ([results](../../docs/performance/results.md)). The figures are the other side's time divided by std's, so above 1 std is faster.

| Work | nfl | worldcitiespop | gtfs | mixed | quoted |
| --- | --- | --- | --- | --- | --- |
| read, against zsv's fast engine (target 1) | 1.29 | 1.19 | 1.18 | 1.23 | 1.12 |
| read, against the crate `csv` (target 1.5) | 2.64 | 2.57 | 2.15 | 2.65 | 2.73 |
| write, against `csv` (target 1) | 1.22 | 1.16 | 0.98 | 1.36 | 1.41 |
| `from` through 64 KiB, against `over` | 0.75 | 0.74 | 0.79 | 0.72 | 0.71 |

Two columns of numbers of worldcitiespop.csv with `double_at`: 1.65 against `csv`. The plan set no target for it.

Two figures miss their target. Writing gtfs-mbta-stop-times.csv takes 2% longer than `csv`. With `x86-64-v3`, where zsv uses AVX2, zsv reads `quoted` 3% faster.

`skip_unchecked()` of `std::json` went from 7.2 to 7.6 GB/s on canada.json, 7.6 to 8.0 on citm_catalog.json and 7.7 to 8.3 on twitter.json when it moved to `std::text::marks`.

Tried without a gain: AVX2, except on texts of 100 to 400 bytes a field, where it was 1.28 times as fast.

## Known gaps

- Lines are counted at line feeds alone, as `Str::line_and_column` does. A file whose rows end in lone carriage returns is one line, and its errors are found by the column or `offset()`.
- There is no Neon file, and the portable code is not measured on Arm hardware. It is tested under QEMU. On x86-64 it ran at 0.56 to 0.78 of SSE2's speed, and at 0.31 on long texts.
- A source that gives a few bytes at a time makes a long row slow, since each read reads it again from its start.
