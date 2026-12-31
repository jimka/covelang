# TOML

`std::toml`'s `Document`, a tree of a TOML 1.1 text: written in Cove, from plan `std-toml` (2026-12-31). The convention shared with the other parsers is in [Parsers](parsers.md). The guide is `docs/std/toml.md`, the reasons `docs/rationale/toml.md`.

## Decisions

User decisions, 2026-12-31:

- The version is 1.1, not the roadmap's 1.0.
- There is no writer in the first version.
- `make bench-deps` may download the comparison parser, tomlc17, and the test files at pinned versions. Nothing is vendored.

## Plan choices

Not the user's, and open to change:

- The tree is the only interface, in `std::toml` itself. Only a tree can say whether a document is valid. The name `toml::Reader` stays free.
- There is no option for TOML 1.0.
- `toml::Value` and `json::tree::Value` are two types with the same method names. TOML's nodes are linked, since a table may be added to after others. The number code of `std::json::scan` is shared.
- A link is a distance in nodes, so the array may move. A text of 4 GiB is refused with `OUT_OF_RANGE`, before a byte of it is read.
- `_Form` says how a table or array was made. It decides, by one table of rules, whether a later line may add to it. Every breach is `DUPLICATE_KEY`, with `offset` and `earlier`.
- `Value.offset` is public, since people write the files and a wrong type must be shown at its line.
- `as_double()` takes an integer. `as_date_time()` refuses the three local kinds, which `as_local()` gives.
- A date starts with four digits and a `-`, and a time with two digits and a `:`. The plan's rule looked at the `-` alone, so it took `1.5e-3` for a date, and toml-test has no such number.
- `find` splits at every point and knows no quotes.
- `MAX_DEPTH` is 512, the root included. `[[a]]` is two levels.
- A table with up to 32 keys is walked for a repeated key. A larger one goes into an index with SipHash-1-3 and a random secret.
- One function reads the items of arrays and of inline tables, so the rule for commas stands in one place.
- No vectors and no jump tables.
- The nodes start with room for one per 8 bytes of text, not 16 (measured below). An allocator gets asked for 3 bytes per byte of text, not 1.5.

## Checked against toml-test

`[[bench]] toml_test_suite` in `tests/std/source/toml_test.cove` compares the parser with a clone of toml-test, which `TOML_TEST_SUITE` names. At commit 96fd0884, for 1.1.0: 218 documents accepted with the expected values, 502 refused, none wrong.

## Measured

`bench/compare` on 2026-12-31, Ryzen 9 7900, clang 20, default flags. The figures are the other parser's time divided by std's, so above 1 std is faster. The plan's target was faster than both on every file. Four runs, the last with the present estimate of nodes.

| Document | tomlc17 at 93f6a3ee | Rust's `toml` 1.1.5 |
| --- | --- | --- |
| uv.lock, 300 KB | 3.1 to 3.5 | 4.9 to 5.2 |
| Cargo.web-sys.toml, 50 KB | 5.7 to 6.4 | 5.5 to 5.7 |
| items, 1.2 MB generated | 3.6 to 3.8 | 7.7 to 10.4 |
| tables, 20,000 tables in one | refused by tomlc17 | 8.4 to 9.2 |

The first estimate of nodes, one per 16, 12 or 8 bytes of text, on the same day at `-O2` with aligned functions. The figures are the time with 16 divided by the time. Two copies of 16 differed by at most 0.4% on the first parse.

| First parse of a new process | 12 | 8 |
| --- | --- | --- |
| Cargo.web-sys.toml | 1.18 | 1.12 |
| manifest of short dependencies, 45 KB | 1.08 | 1.24 |
| the same, 60 KB | 0.98 | 1.13 |
| uv.lock, items, tables | 0.99 to 1.01 | 1.00 to 1.01 |
| a lock file of 80 KB | 0.96 | 0.95 |

- When a parse is repeated and freed memory stays in the process, the three are within 2%. With `malloc`'s defaults, 8 was 2.2 times as fast on tables: with 16, `malloc` gives memory back after every parse, which then costs 2,133 page faults against 2.
- Peak resident memory was the same within 1%, but for uv.lock, which took 40 KB more. The allocated size of its nodes went from 461 KB to 922 KB, the rest of it untouched.
- Of 105 manifests and lock files in cargo's cache, 26 grew with 16, one with 12 and none with 8.
- 8 loses 5% on a lock file of 80 KB, whose nodes then come from `mmap`.

`docs/performance/results.md` has no TOML rows until the next full `make bench-compare`.

## Known gaps

- `make test` does not run toml-test, since it is not vendored. The cases of its kinds that matter are in `tests/std/source/toml/cases.cove`.
- `get` walks a table's members also in a large table. The guide shows how to put them into a `Map`.
- The speed is not measured on Arm hardware.
