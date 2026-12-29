# Builders and writers

**Why.** `std::string`'s `Builder` builds text in a block of its own, five words with the failure, rather than wrapping a `String`. A `String`'s fast paths test the heap bit and expect the inline layout, which suits short strings. A builder's text is usually longer, and a builder that wrapped a `String` was 1.63 to 1.71 times slower, in plan `std-string-builder`'s measurements (2026-12-06, Ryzen 9 7900).

The appends of `Builder` return nothing. The first failure is kept in the builder, later appends do nothing, and `finish()` or `error()` reports it once. So a long run of appends is a compare and a `memcpy` each, with no test between them, and `finish()` hands its block to a `String` without a copy. `mem::failing` makes it a fixed buffer, which keeps a piece that does not fit as `OUT_OF_MEMORY`.

`std::fmt` adds methods to the builder: numbers formatted straight into its spare room, and `printf`. `printf` copies literal bytes as it scans them, writes `%d`, `%u`, `%s`, `%.*s` and `%c` itself, and hands any other conversion, with the rest of the format, to `vsnprintf`.

| Work | std | Other | Measured in |
| --- | --- | --- | --- |
| a diagnostic line by eight appends | 11.5 to 11.7 ns | Rust's `push_str` with `itoa`: 13.52 | [How std compares](../performance/results.md), default flags, each pair together |
| the same | 11.5 to 11.7 ns | `std::string` with `std::to_string`: 19.03 | the same |
| the same line by one `printf` | 29.8 to 30.1 ns | `snprintf`: 60.35 | the same |
| the same | 29.8 to 30.1 ns | {fmt}'s `format_to`: 68.67 | the same |
| the same | 29.8 to 30.1 ns | Rust's `write!`: 44.22 | the same |
| the same | 29.84 ns | Zig's `print`, whose format is parsed at compile time: 18.53 | the same |

The appends are std's faster path. `string::Writer` is a context and a table of one function, `Allocator`'s shape. It serves code that writes to a sink it does not know: a `Builder` or an `io::FileWriter`, each keeping its own first failure.

**Cost.** A `Builder` is 40 bytes on 64-bit targets. An append is a compare and a `memcpy`, and a number append a compare and the number's formatting. `printf` is a scan of its format, with one call of `vsnprintf` for a conversion it does not write, and two when the text does not fit. A program that imports `std::string` holds `Builder`'s growth function, and a write through a `Writer` is an indirect call.

`commit` is a compare and an add: every build checks the count against the room, since one too large would make later calls read and write outside the block. The number appends add to the length without `commit`. They have already tested that the room holds the longest number, and with the check clang no longer inlines `append_int`, which made a line of eight appends take about a quarter longer in plan `string-length-checks`'s measurements (2026-12-27, Ryzen 9 7900).

**Not chosen.**

- A format-string engine of std's own for every conversion, or `{}` placeholders: it would reimplement C's `printf`, floats in `%f`, `%e` and `%g` included, which `std::fmt` does not write. `Builder::printf` writes the conversions of diagnostics and generated code itself, and hands the rest to `vsnprintf`.
- A buffer inside `Writer`, as Zig's `std.Io.Writer` and {fmt}'s internal `buffer` keep, so that most writes skip the indirect call: code that knows its sink calls it directly. Eight writes through `Writer` built the diagnostic line in 30.94 ns, against 9.75 for the builder's own appends, in plan `std-string-builder`'s measurements (2026-12-06, Ryzen 9 7900).
- `printf` on `Writer`: `vsnprintf`'s output cannot be streamed, so its tail would still need a buffer of the text's size. One engine written against `Writer` took 41 to 46 ns where the builder's own took 25.58, in the same measurements.
- Formats parsed at compile time, as Zig's `print` and {fmt}'s `FMT_COMPILE` do: Cove would have to lower a literal format to appends itself, a compiler feature, recorded in the roadmap.
- Free functions for a `String`'s number appends, such as `fmt::append_int(&s, n)`, beside `Builder`'s methods: one operation would have two forms.
- A `Builder` that wraps `String`: 1.63 to 1.71 times slower, in the same measurements.
