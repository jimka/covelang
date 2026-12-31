# TOML

**Why.** Configuration files are written by people, and many of them are TOML. A program reads such a file once, at its
start, and takes settings from any place in it. When a setting is wrong, somebody must find it. So `std::toml` holds a
whole document as a tree, and every value knows its place in the text. [The guide](../std/toml.md) shows how.

**There is only a tree.** `std::json` also has a reader that steps through a text without memory. TOML's rules do not
allow one that finds every error. A table may get keys from several places, in any order:

```toml
[a]
x = 1

[b]

[a.c]
```

Whether the last line is allowed depends on everything before it. A program that steps through the text cannot know, and
would accept documents that other tools refuse.

**The nodes are one array, and linked.** In JSON's tree the nodes stand in the order of the text. TOML's cannot, since
`[a.c]` adds to `a` after `b`. So each node holds the distance to its next sibling, and a table the distances to its
first and last key. A distance stays true when the array moves to grow. A document is therefore two blocks of memory,
like one of JSON: a copy of the text, and 24 bytes for each key and value.

**One table of rules decides what is defined twice.** Each table and array remembers how it was made: by a header, as
a part of a header, as a part of a dotted key, or as a value. Whether a later line may add to it follows from that and
from what the line does. Every breach is one error, `DUPLICATE_KEY`, with two places: the second definition and the
first. The tests hold a document for each case.

**Values have places, and errors have lines.** `parse` finds only what is no TOML. That `port = "8080"` should have been
a number, the program finds. `value.offset` then names the line. It costs no memory: without it, the same 4 bytes of a
node would be padding.

**Local times stay local.** `2027-01-04T09:00:00` names no moment, since it does not say where. `as_date_time()` refuses
it, and `as_local()` gives its fields. So a program cannot take it for UTC without a decision. Both use
`time::DateTime`, and the value's kind tells which fields were written.

**Integers and floats differ, but not for `as_double()`.** `timeout = 5` is an integer to TOML and a number of seconds
to the person who wrote it. The other way round, `as_int()` refuses `5.0`. An integer beyond 64 bits is an error, never
a rounded number.

**The version is 1.1.** A valid 1.0 document means the same in 1.1. A choice of version would only let a program refuse
a file that an older tool could not read.

**Cost.** These times are from `bench/compare` on 2026-12-31, on a Ryzen 9 7900, with clang 20 and no target flags. Two
documents are real: `uv.lock`, a lock file of 300 KB, and `Cargo.web-sys.toml`, a manifest of 50 KB with many short
arrays. `items` is 1.2 MB of an array of tables with every kind of value but the three local dates and times, and
`tables` holds 20,000 tables in one. tomlc17 is a C library, and `toml` the usual crate of Rust.

| Parse and free, in microseconds | uv.lock | Cargo.web-sys.toml | items | tables |
| --- | --- | --- | --- | --- |
| `Document::parse` | 310 | 116 | 1,640 | 3,020 |
| tomlc17 | 968 | 649 | 5,960 | – |
| `toml` 1.1 | 1,550 | 648 | 12,500 | 25,400 |

tomlc17 refuses the last document, since it limits the keys of one table. Three things make the difference:

- Two blocks of memory for a document, and none for each table, key or text.
- Strings are decoded in place, in the document's own copy.
- A table with up to 32 keys is walked to find a repeated key. A larger one gets a hash index, with a secret that a
  sender cannot know, so many keys never take time in the square of their number.

**Not chosen.**

- Binding tomlc17 or another library: std's own parser is faster, and a binding would need the library installed
  wherever a program is built.
- One tree type for JSON and TOML. The nodes stand in another order, TOML has dates, and JSON has `null`. The two share
  the code that converts numbers, and the names of their functions.
- A public reader of steps. It can come later, with the warning that it accepts documents that are not valid.
- A writer. Programs mostly read TOML. One that changes a file must keep the comments, which takes a tree of another
  kind.
- Types for a date alone and for a time alone. `DateTime` holds both.
- Quotes in the path of `find`. `get` takes any key.
- SIMD. The parser reads byte by byte. The names and values of a configuration are short.
- Filling a struct from a document. Cove has no reflection, and one call of `find` for each setting does the same.
