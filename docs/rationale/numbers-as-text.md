# Numbers as text

**Why.** `std::fmt` writes a float as the shortest decimal that reads back, through a port of Żmij. Żmij takes one multiply by a power of ten per conversion where Schubfach takes two or three, and its author has formally verified it. The port keeps its arithmetic exactly, since a slip would print wrong digits for values only an exhaustive check finds. Every float is checked, opt-in, against the C library's own conversions.

The functions of `std::fmt` write into the caller's buffer of `fmt::BUFFER_SIZE` bytes, which every value's text fits. So they allocate nothing, and check only that the buffer has that size. Appending to a `String` goes through such a buffer and `append`'s doubling. Integers are written four digits per step once their digits are counted, as Rust's itoa does. Decimal texts of up to 19 digits are read eight digits a step.

Reading numbers back ports fast_float's Eisel–Lemire conversion: one 128-bit multiply by a power of ten, which a published proof shows needs no fallback for up to 19 significant digits. It shares the table of powers with formatting. Some longer texts the first 19 digits cannot decide. For those, `std::fmt` compares the digits with the point halfway between the results for the first 19 digits and the next number up, as fast_float's digit comparison does, but it reads only the digits down to that point's last. That makes it faster than `strtod` on long texts.

Integer arithmetic alone, with no Clinger fast path, makes the result independent of the rounding mode a program sets. A parser reads a whole `Str`, so the common call tests one `Error` rather than an error and a length. A tokenizer finds a number's end before parsing it.

| Work | std | Other | Measured in |
| --- | --- | --- | --- |
| `format_int` | 4.88 ns | `snprintf`'s `%lld`: 26.10 | [How std compares](../performance/results.md), default flags, each pair together |
| `format_double` | 16.48 ns | `%.17g`, which writes more digits: 312.14 | the same |
| `parse_double` | 15.72 ns | `strtod`: 94.07 | [How std compares](../performance/results.md), default flags, each pair together |
| 781-digit texts at a halfway point | 0.49 µs | `strtod`: 1.04 | `tests/std`'s `against_strto` benchmark, in plan `std-parsing-follow-ups`'s measurements, 2026-12-05 |

**Cost.** `fmt::format_double` is two 64×64→128-bit multiplies against a 10,672-byte table of powers of ten, one by 10 and a few compares. A program that imports `std::fmt` holds that table, unless link-time optimization, on by default in release builds, drops it unused.

The check of the buffer's length runs in every build. In a release build it is free for an array, whose length clang knows. For a slice of unknown length it is 6 instructions in `format_int` and 7 in `format_double`.

`fmt::parse_double` is one pass over the text and usually one such multiply. A text past 19 significant digits near a halfway point takes the exact path: about 700 bytes of stack, and about 0.5 µs at 781 digits, where `strtod` took 1.0 in plan `std-parsing-follow-ups`'s measurements (2026-12-05).

**Not chosen.**

- Ryu and Dragonbox: Dragonbox overtook Ryu, and Żmij, a Schubfach-family algorithm with yyjson's single multiply, overtook Dragonbox, which is also larger. Its author measured Żmij 68% faster on dtoa-benchmark.
- JavaScript's and Rust's layouts of a float, fixed up to 10^21 (`100000000000000000000`) or never scientific (`1e300` in 301 characters): they give long texts for nothing. `std::fmt` takes {fmt}'s and Python's bounds and C's `e+16` exponent.
- `100.0` for an integer value, as Python writes it: it marks a float for a reader at a byte's cost. A caller who needs a float literal can test the text for `.` and `e`.
- `strtod` behind a facade for parsing: it reads the program's `LC_NUMERIC` locale, so after a `setlocale` it may read `1.5` as 1. It needs a null-terminated copy of a `Str`, and it reports through `errno`.
- Clinger's fast path, one floating-point multiply or divide for short significands: its result depends on the rounding mode, which fast_float probes on every call. Eisel–Lemire is correct for those texts too.
- A parser that returns how much of the text it read: every number the compiler reads is a whole string, and the common call would test a length besides the `Error`.
- A leading `+`, whitespace, digit separators and hexadecimal floats: each is a decision about input std reads nowhere, and a form can be added later without breaking a caller.
- fast_float's digit comparison as written: it computes its candidate again and reads up to 769 digits whatever the value. On the 781-digit halfway texts the design was first measured on, it took 0.85 µs where `strtod` took 0.63, in plan `std-parsing-follow-ups`'s measurements (2026-12-05).
- An exact division of big integers, a quotient bit at a time, the first version: 4.4 µs on the benchmark's texts, where `strtod` took 1.0, in plan `std-parsing-follow-ups`'s measurements (2026-12-05).
- Simple Decimal Conversion, as in Wuffs and Rust's `dec2flt`: it needs a decimal shifter and two generated tables, where the digit comparison needs neither.
