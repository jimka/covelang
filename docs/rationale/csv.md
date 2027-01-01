# CSV

**Why.** CSV is the format that every spreadsheet, database and script can write. The usual C program splits a line with
`strtok(line, ",")`. That is wrong for a field in quotes, which may hold a comma or a line break, and it drops empty
fields. `std::csv` has a `Reader` and a `Writer` that follow RFC 4180. [The guide](../std/csv.md) shows both.

**A row at a time.** A program wants the third field of this row, not a stream of fields and line ends. So `next_row()`
reads a whole row, and `r.row` is a slice of exactly its length. The fields go into an array of the program's. So the
reader allocates nothing, and `r.row[i]` is checked in every build. The price is that the program chooses the array's
size. A row that does not fit is an error, and `r.columns` then says how much is needed.

**The error is kept.** A test after each field would hide what the program reads. So the reader keeps its first error,
as `json::Reader` does, and `finish()` returns it. A program can forget to call it, and then a broken file looks like a
short one.

**A stray quote is an error.** In `a, "b,c"` the space makes the second field an unquoted one that holds a quote.
A reader that keeps the quote as data gives three fields where the author meant two, and says nothing. Such rows come
from people who write CSV by hand. `.stray_quotes = true` reads them for programs whose files are full of `5" pipe`.

**Rows have one length.** A comma that is missing, or one too many, moves every later field of the row into its
neighbour's column. The count of fields shows it at once. `.uneven = true` allows such rows.

**Fields are views.** Few fields hold a `""`, and a program often reads only some of the columns. So a field is the
bytes in the text, and `is`, `text` and `append_to` decode it when the program asks.

**UTF-8 is not checked.** `std::json` rejects a text that is not UTF-8, since JSON must be. CSV has no such rule, and
many files are in Windows-1252. Every byte that the reader looks for means the same there. A check by default would fail
for programs that only read the numbers. A program that needs UTF-8 asks `utf8::validate`.

**A file is read by row.** A CSV file is often larger than memory, or comes through a pipe. `Reader::from` keeps only
the current row. When the buffer ends inside a row, the reader moves the row to the buffer's start, reads more and reads
the row again. With reads that fill the buffer, that is at most one row per buffer. To go on inside a row instead, the
loop would need a state for every place where a buffer can end.

**Formulas are written as they are.** A spreadsheet runs `=1+1` as a formula, also from a quoted field. A writer that
put a `'` in front would also change a phone number such as `+46…`, for every reader that is no spreadsheet. So the
guide warns, and shows the function that a program needs.

**Cost.** These figures are from `bench/compare` on 2027-01-01, on a Ryzen 9 7900, with clang 20 and no target flags, in
GB of text a second. The first three texts are files that CSV benchmarks share. `mixed` and `quoted` are 4 MB of random
rows, with a fifth of the rows and all of the fields in quotes. zsv is a reader in C that uses SIMD, here with its fast
engine. `csv` is Rust's crate, version 1.4.0.

| Work | nfl.csv | worldcitiespop.csv | gtfs-mbta-stop-times.csv | mixed | quoted |
| --- | --- | --- | --- | --- | --- |
| `Reader::over` | 3.39 | 2.18 | 2.37 | 2.36 | 2.81 |
| zsv | 2.63 | 1.84 | 2.01 | 1.92 | 2.52 |
| `csv` | 1.28 | 0.85 | 1.11 | 0.89 | 1.04 |
| `Reader::from`, through 64 KiB | 2.52 | 1.56 | 1.88 | 1.71 | 2.01 |
| `Writer` | 1.72 | 1.08 | 1.48 | 1.30 | 1.92 |
| `csv`'s writer | 1.42 | 0.93 | 1.51 | 0.95 | 1.37 |

zsv copies its input into a buffer of its own, as its interface asks. Summing two columns of numbers of
worldcitiespop.csv takes the crate 1.6 times as long as `double_at`. The writer is faster than the crate's on four texts
and 2% slower on the fifth, gtfs-mbta-stop-times.csv.

The speed comes from the search. The reader compares 64 bytes at once, and keeps a bit for each that is a delimiter or a
line end, and one for each quote. The end of a field is then the next bit. A search of its own for each field was 1.3 to
2 times slower on short fields, since most fields are shorter than the 16 bytes that one step of such a search reads.
Inside quotes only the quotes' bits count, so a delimiter there costs nothing.

A reader is 152 bytes and a field 24, both the program's.

**Not chosen.**

- Binding zsv or libcsv: std's own reader is faster than zsv on every text above. Built for `x86-64-v3`, zsv uses AVX2
  and std does not. There zsv reads `quoted` 3% faster, and std the others 8 to 23% faster.
- A field at a time, as a `next()` that returns a kind. Every program would collect the fields of a row itself.
- An array that the reader allocates. It would need an allocator and a `free`, for a size that most programs know.
- A table in memory with rows and columns. It would copy what most programs read once.
- A header that the reader reads by itself. Many files have none, and `column` costs the program one line.
- A quote or an escape of the program's choice. Files that use `'` or `\"` are rare, and each field would have to carry
  its quote for the decoding.
- Guessing the delimiter. A guess is wrong without a word, and the program can look at the first line itself.
- AVX2 or Neon files. AVX2 measured no gain on short fields. Neon could not be measured. Arm runs the portable code.
