---
depends-on: [doc-examples-groundwork]
---

# Examples for Text, Hashing and Small Modules — Implementation Plan

## Overview

Strings, formatting, paths, encodings and four small modules get their examples: 166 of them.

This is a group plan of phase 2. It is carried out as [How a group plan is carried out](implemented/doc-examples-groundwork.md#how-a-group-plan-is-carried-out) says; that section moves with its plan to `plans/implemented/` and is required reading. This plan adds the worklist, the hazards and the budget.

**Budget:** 3,200 lines added under `lib/std`, a hard limit, for 166 examples. The pilot's examples took 17.4 lines each, the three lines around the code included. No line of code changes, and `docs/api/` is generated and not counted.

---

## Architecture Decisions

The precedent is the pilot, [implemented/doc-example-section.md](implemented/doc-example-section.md).

### A trait function is called on a type of std

`ops::Eq::equals`, `Ord::compare`, `Key::key` and `AsStr::as_str` are called on `Str` or `String`. The four arithmetic traits and `Hash::hash` are called in a small generic function with a bound, which is what they are for, so they have the program form.

### `portable` modules and tables

The examples of `std::string::search::portable`, `std::text::utf8::scan::portable`, `std::hash::crc32::portable` and `std::fmt::pow10` import that module by its path. A table's example looks up one entry and says what the entry means, as its doc comment does.

### `std::cli` gets its arguments from an array

The example makes an `argv` of its own, so it does not depend on how the test is started.

### What sets near-identical functions apart

| Family | What each example shows |
| --- | --- |
| `append_int`, `Builder::append_int`, `Writer::write_int`, `format_int` | where the text goes: a `String` that grows, a fixed buffer, any sink, or the caller's array |
| The `int`, `uint`, `double` and `float` forms of each | `int`: a negative number; `uint`: one above `INT64_MAX`; `double`: the shortest text that reads back; `float`: 0.1f, which as a `double` has more digits |
| `find`, `rfind`, `find_byte`, `rfind_byte`, `find_any`, `contains`, `cut` | one path or line each: the extension after the last dot, the first of several separators, both halves around `=` |
| `parent`, `file_name`, `stem`, `extension`, `without_extension` | the same path, `/srv/notes.tar.gz`, in each |
| `to_utf16`, `from_utf16`, `from_utf16_slice`, and the UTF-32 and Base64 forms | the length asked for first, then the conversion, with text beyond ASCII |
| `is_digit`, `is_alpha` and their siblings | a character that only this one, or its nearest neighbour, accepts |

### Examples that do not run

None. Every example of this group runs.

---

## Worklist

Counted from the index on 2026-12-24. `--doc-format` prints the names of a module once it is in `EXAMPLE_MODULES`.

| Module | Functions | Types and variables | Examples |
| --- | --- | --- | --- |
| `std::string` | 48 | 5 | 53 |
| `std::string::search::portable` | 6 | 0 | 6 |
| `std::fmt` | 21 | 0 | 21 |
| `std::fmt::pow10` | 0 | 2 | 2 |
| `std::path` | 9 | 0 | 9 |
| `std::text::ascii` | 11 | 0 | 11 |
| `std::text::utf8` | 4 | 1 | 5 |
| `std::text::utf8::scan::portable` | 3 | 3 | 6 |
| `std::text::simdutf` | 15 | 1 | 16 |
| `std::hash` | 5 | 1 | 6 |
| `std::hash::crc32::portable` | 1 | 0 | 1 |
| `std::error` | 5 | 1 | 6 |
| `std::ops` | 8 | 0 | 8 |
| `std::cli` | 4 | 2 | 6 |
| `std::random` | 9 | 1 | 10 |
| **Total** | 149 | 17 | **166** |

## Ordered Implementation Steps

1. Take the modules in the order of the worklist. For each: add it to `EXAMPLE_MODULES`, write its examples, and run `make test ONLY='api/examples'`. Check: `python3 -B tools/docs/gen_api.py --doc-format build/release/cove <module>` prints nothing.
2. Do the comment review over all of them.
3. Run `make PROFILE=release api-docs` and commit `docs/api/` alone.
4. Write the Implementation Notes: the comments read and changed, names added to the list above, findings in std.

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `lib/std/cli.cove` |
| Modify | `lib/std/error.cove` |
| Modify | `lib/std/fmt.cove` |
| Modify | `lib/std/fmt/pow10.cove` |
| Modify | `lib/std/hash.cove` |
| Modify | `lib/std/hash/crc32/portable.cove` |
| Modify | `lib/std/ops.cove` |
| Modify | `lib/std/path.cove` |
| Modify | `lib/std/random.cove` |
| Modify | `lib/std/string.cove` |
| Modify | `lib/std/string/search/portable.cove` |
| Modify | `lib/std/text/ascii.cove` |
| Modify | `lib/std/text/simdutf.cove` |
| Modify | `lib/std/text/utf8.cove` |
| Modify | `lib/std/text/utf8/scan/portable.cove` |
| Modify | `tools/docs/gen_api.py`: lines of `EXAMPLE_MODULES`, and of `NO_EXAMPLE` if one is needed |
| Modify | `docs/api/`, by `make api-docs` |

## Verification

- `make test ONLY='api* tools project/test_vscode'` passes.
- `git diff -U0 <start> -- lib | grep '^[-+][^-+]' | grep -v '^+ *\*'` prints nothing but the opening and closing lines of one-line comments that became blocks, so no code changed.
- `git diff --numstat <start> -- lib` against the budget.
- `grep -c 'Example (not run):'` over the files gives 0.

## Potential Challenges

- **simdutf.** Build it once with `make simdutf`. Without it the whole of `api/examples` is skipped, so make sure that the last line of `make test` says passed.
- **`make api-docs` changes other modules' pages** through `std::ops`, `std::hash` and `std::string`, since a trait impl's entry repeats its trait function's text. The conflict rule for `docs/api/` covers it.
- **Hash values.** Assert that equal inputs give equal hashes. Assert a value only where a standard fixes it: CRC-32 of `123456789` is `0xCBF43926`.
- **Random values.** Assert the range, and that the same seed gives the same sequence, which the doc comment promises. `from_entropy` and `fill_entropy` promise no value.
- **`error::message`:** assert that it is not null or empty.
- **`Str` borrows.** A view of a `String` ends with the next change of the string.
- **Short strings.** LeakSanitizer does not see a forgotten `free` of a `String` that needs no block. Check each `defer` by eye.

## Critical Files

- [doc-examples-groundwork.md](implemented/doc-examples-groundwork.md): the common part.
- [docs/conventions.md](../docs/conventions.md#examples-and-markdown).
- The pilot: [lib/std/pool.cove](../lib/std/pool.cove), [lib/std/os.cove](../lib/std/os.cove), [lib/std/posix/wait.cove](../lib/std/posix/wait.cove).

## Non-Goals

- Changes to std's behaviour, and changes to other sections of a doc comment.
- Changes to documents other than this plan: `doc-examples-required` updates them once.
- Examples for the modules' C types, constants and trait impls, which need none.
