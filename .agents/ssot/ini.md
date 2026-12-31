# INI

`std::ini`'s `Reader`, a reader of steps over a text in memory: written in Cove, from plan `std-ini` (2026-12-31). The convention shared with the other parsers is in [Parsers](parsers.md). The guide is `docs/std/ini.md`, the reasons `docs/rationale/ini.md`.

## Decisions

User decisions, 2026-12-31:

- `;` and `#` behind a value are data by default. The program names the marks that start a comment there: `.inline_comments = ";"`, `"#"` or `";#"`. This replaced a truth value for both marks on the same day, since that read PHP's `highlight.string = #DD0000` as an empty value.
- A line indented deeper than the entry before it is an error by default. `.indented = true` reads it as a further line of the value.
- UTF-8 is checked by default. `.utf8 = false` takes any bytes.
- The first version has no lookup by section and name, and no writer.
- `make bench-deps` may download inih and two test files, of PHP and Vim, at pinned commits. Nothing is vendored.

## Plan choices

Not the user's, and open to change:

- `next()` gives `SECTION`, `ENTRY`, `CONTINUATION` or `END`, and `section` keeps the current section's name, so a program needs one loop.
- An argument for each thing that some dialect has beyond the default, not a name per dialect.
- `name`, `value` and `section` are plain `Str` views. No value needs decoding, so there is no `raw`, `escaped`, `is`, `text` or `append_to`.
- Each further line of a value is a step. Joining them would need memory, and every format joins them in another way.
- `[]` is an error, so an empty `section` always means that no header has come.
- With `quotes`, a backslash is data and anything behind the closing quote is an error, so `"a\"b"` is never read as a wrong value.
- Another text for `inline_comments` is asserted, as a wrong delimiter of `std::csv` is. Without asserts the reader fails at once with `EINVAL` in `error::ERRNO`, as `std::os` does for a wrong argument, so it is never ignored. `"#;"` is taken too.
- `inline_comments` asks for a space before the mark, as `configparser` and inih do, since `http://host/#part` would lose its end otherwise.
- An error is placed at the line's first byte, except for a null byte, a quote and what follows a quote. A typed read's error is at the value, its opening quote included.
- A null byte is `INVALID_SYNTAX`, also in a comment. This finds UTF-16 without a byte order mark.
- `bool_value()` takes the words that `configparser`, git and systemd share.
- `next()` is one long function, so that the marks and the place stay in registers. The functions that are not inlined read the block from the reader, since a block as an argument would lie in memory.
- `_refined` keeps whether a value needs `_refine`. Three fields tested for each value cost 7% on `short` in the planner's harness, and one costs nothing.
- The block is loaded field by field. A copy of the struct made the reader wait for two stores, and cost 1.4 times the time on `settings` and 1.7 on `short`.
- No error code is new.

## Measured

`bench/compare`, the INI works alone, on 2026-12-31, Ryzen 9 7900, clang 20, default flags, against inih at commit `611ab51f` set to the reader's default dialect. The published tables ([results](../../docs/performance/results.md)) do not have these rows until the next full run.

| | php.ini-development | vim.desktop | settings | short |
| --- | --- | --- | --- | --- |
| `Reader`, GB/s | 8.6 | 4.4 | 2.1 | 1.0 |
| inih, GB/s | 1.1 | 0.95 | 0.61 | 0.36 |
| ratio | 7.7 | 4.7 | 3.4 | 2.9 |
| the plan's target | 3 | 3 | 3 | 2.5 |

The planner's harness, the best of 15 rounds over texts of its own, gives the finished reader 9.7, 4.9, 2.5 and 1.2 GB/s, the same as the prototype. The figures below are from that harness. With a search for each piece in place of the marks, the prototype ran at 0.44 to 0.75 of its speed. Checking UTF-8 took 14% of the time on `settings`. With `.inline_comments = ";"` the finished reader gives 8.7 on `php.ini-development`, 2.2 on `vim.desktop`, 1.05 on `settings` and 0.57 on `short`, and with both marks, `.quotes` and `.backslashes` 8.7, 2.1, 1.03 and 0.54. The prototype's 1.36 for these on `settings` did not look for a comment behind the name.

Real files on one machine, read by the finished code: 20 desktop entries, 37 `.editorconfig` and 66 git files without an error, 440 of 441 systemd units, and all 441 with `.backslashes`. Of 51 files of Python tools it refuses 14 by default, all with indented lists. With `.colons` and `.indented` it reads all 51 and gives the sections, names and values that `configparser` gives.

## Known gaps

- Lines are counted at line feeds alone, as `Str::line_and_column` does. A file whose lines end in lone carriage returns is one line, and its errors are found by `offset()`.
- A comment without a space before it, which git, PHP, MySQL and WireGuard take, is data. A line that starts with either mark is a comment, though `#` starts none in PHP and `;` none in WireGuard's files. The guide says so for each.
- inih takes any indented line below an entry as a further line of the value, `.indented` only a deeper one.
- `[s] ; see [x]` is the section `s] ; see [x` unless `.inline_comments` names that mark, since a header ends at the line's last `]`, as in `configparser`.
- There is no Neon file, and the portable code of `std::text::marks` is not measured on Arm hardware. It is tested under QEMU.
