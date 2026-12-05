# std::fmt

[The standard library](README.md)

`std::fmt` writes numbers as text: integers in decimal, and floats and doubles as the shortest decimal that reads back
as the same value. It writes into a buffer the caller gives, or appends to a [`String`](string.md). It also reads
numbers back from a [`Str`](string.md): integers in a base, and floats correctly rounded ([Parsing
numbers](#parsing-numbers)). Nothing allocates but a `String`'s growth, nothing reads the locale, and no format string
is parsed. `import std::fmt;` gives the functions below as `fmt::name`, and passes on `size_t`, `int64_t` and
`uint64_t`, unqualified and as `fmt::size_t` and so on, and `std::error`'s `Error` as `fmt::Error`, with its methods.

```cove
// numbers.cove
import std::io;
import std::fmt;
import std::string { String };

int main() {
    char text[fmt::BUFFER_SIZE];
    size_t len = fmt::format_double(text, 0.1 + 0.2);
    io::printf("%s, %zu bytes\n", text, len);

    String s = {};

    if (fmt::append_int(&s, -42).failed() || fmt::append_float(&s, 0.5f).failed()) {
        return 1;
    }

    io::printf("%s\n", s.data());
    s.free();

    return 0;
}
```

It prints:

```console
0.30000000000000004, 19 bytes
-420.5
```

To write a number to a stream, format it into a buffer and write that: `stdout.write_bytes(text, len)`, or
`io::write(text)`, since the text ends in a null byte.

| Function | Does |
| --- | --- |
| `format_int(out, value)` | writes the `int64_t` `value` in decimal, with `-` when negative: at most 20 bytes, then a null; returns the length without the null |
| `format_uint(out, value)` | writes the `uint64_t` `value` in decimal: at most 20 bytes, then a null; returns the length |
| `format_double(out, value)` | writes the shortest decimal that reads back as `value`, the closest such: at most 24 bytes, then a null; returns the length |
| `format_float(out, value)` | as `format_double`, for a `float`: at most 15 bytes, then a null; returns the length |
| `append_int(s, value)` | appends `format_int`'s text to the `String` at `s`; `String::append`'s `Error`, with the string unchanged on failure |
| `append_uint(s, value)` | appends `format_uint`'s text, as `append_int` does |
| `append_double(s, value)` | appends `format_double`'s text, as `append_int` does |
| `append_float(s, value)` | appends `format_float`'s text, as `append_int` does |
| `BUFFER_SIZE` | 32, the bytes every `format_` function may write at `out` |

An `int` or `unsigned` argument converts to `int64_t` or `uint64_t` implicitly; there are no narrower versions.

## The buffer

`out` must have room for `fmt::BUFFER_SIZE` bytes, 32, and nothing checks that it does. The text is at most 24 bytes,
so with its null it ends by `out[24]`. The bytes after the null may change, since the float functions copy their
digits in fixed-size blocks, which the C compiler turns into a few moves; those copies stay below `out[24]` today, and
the contract keeps the bytes up to `out[31]` free for wider ones. Every value has a bounded text, so
there is no capacity parameter: it would be a compare in every call for callers who already pass a `BUFFER_SIZE`
array. The null lets the text go straight to `io::write`, `io::printf("%s")` or any C function.

## The text of a float

A float's shortest digits `d₁…dₙ`, with no trailing zeros, mean `d₁.d₂…dₙ × 10^E`, `E` being the exponent of the first
digit. Of all the decimals that read back as the value, they are the shortest, and of those the closest to it.

- **Fixed or scientific.** Fixed when `-4 <= E < 16` for a `double` and `-4 <= E < 8` for a `float`, else scientific.
  These are the bounds of {fmt}'s `{}`, and for a `double` those of Python's `repr`: every integer the type holds
  exactly, up to 2^53 or 2^24, is written without an exponent.
- **Fixed form.** When `E < 0`, `0.`, then `-E-1` zeros, then the digits. When `n <= E+1`, the digits, then `E+1-n`
  zeros, with no point: an integer value is `100`, not `100.0`. Otherwise the point follows digit `E+1`.
- **Scientific form.** `d₁`, then `.` and the other digits when `n > 1`, then `e`, a sign and the exponent in at least
  two digits: `1e+16`, `1e-05`, `5e-324`, as C's `%e` writes it, which `strtod` and every JSON parser read.
- **Sign.** `-` for every value whose sign bit is set, `-0`, `-inf` and `-nan` included, as glibc's `printf` writes
  them.
- **Special values.** `nan`, `inf` and `0`.

| Value | Type | Text | Why |
| --- | --- | --- | --- |
| `0.1 + 0.2` | `double` | `0.30000000000000004` | fixed; 17 digits are needed to read back |
| `100.0` | `double` | `100` | fixed, `n <= E+1`: zeros, no point |
| `9007199254740992.0` (2^53) | `double` | `9007199254740992` | `E = 15 < 16`: fixed |
| `1e16` | `double` | `1e+16` | `E = 16`: scientific |
| `0.0001` | `double` | `0.0001` | `E = -4`: fixed |
| `0.00001` | `double` | `1e-05` | `E = -5`: scientific, two exponent digits |
| `-2.2250738585072014e-308` | `double` | `-2.2250738585072014e-308` | the longest text, 24 bytes: a sign, 17 digits and a three-digit exponent |
| `16777216.0f` (2^24) | `float` | `16777216` | `E = 7 < 8`: fixed |
| `1e8f` | `float` | `1e+08` | `E = 8`: scientific |
| `1.0f / 3` | `float` | `0.33333334` | 8 digits are needed to read back as the float |

A caller who needs a C or Cove float literal, where `100` would be an integer, can test the text for `.` and `e`.

## Cost

| Function | Cost |
| --- | --- |
| `format_uint` | a `clz`, a multiply, a table compare, then a 2-byte copy and a divide by 100 (a multiply and a shift) per two digits; no allocation, locale or check |
| `format_int` | `format_uint` plus a sign test and a store |
| `format_double` | the bit split; for a normal value, two 64×64→128-bit multiplies against a 10,672-byte table of powers of ten, one more by 10, and a few compares; the digits by three multiplies per 8 of them; copies of at most 17 bytes; a subnormal adds a multiply by 10 per digit it lacks |
| `format_float` | as `format_double`, with one 64×64→128-bit multiply against the table and a 64-bit one by 10 |
| `append_*` | the `format_` function into a buffer on the stack, then `String::append`, which allocates only to grow, doubling |
| importing `std::fmt` | the table links into the executable unless link-time optimization drops it unused, as the release profile's default `lto = true` does; nothing runs at startup |

Against `snprintf`, `cove test --bench --filter against_snprintf` in the repository's `tests/std` printed, with clang
20 on one machine, for 1,024 integers of every length and 1,024 doubles of random bits:

```console
format_int                       5.08 ns/op  ±0.3%
snprintf %lld                   27.07 ns/op  ±0.2%  5.33x format_int
format_double                   16.53 ns/op  ±0.7%
snprintf %.17g                 323.68 ns/op  ±1.7%  19.6x format_double
```

`%.17g` is the shortest format with which C's `printf` can promise that the text reads back, and it often writes more
digits than needed: `0.10000000000000001` for `0.1`.

## How the conversion is checked

The float conversion is a port of [Żmij](https://github.com/vitaut/zmij) by Victor Zverovich, a Schubfach-family
algorithm with the single multiply of yyjson's yy algorithm, which its author has formally verified in Lean. It is
ported from `zmij.c` at commit `e7cb9e1`, under the Boost Software License 1.0, whose notice heads `lib/std/fmt.cove`;
Boost asks for the notice in copies of the source only, so a program built with `std::fmt` carries none. Its powers of
ten are computed by the repository's `tools/fmt/gen_pow10.py`, which `make test` checks against the committed
`lib/std/fmt/pow10.cove`.

The tests check each text against the C library: it reads back with `strtod` or `strtof` as the same bits; it is its
digits laid out by the rules above; neither decimal one digit shorter that neighbours its value reads back, so none of
that length does; and it is the correctly rounded decimal of its length that `printf("%.*e")` writes, or, when that one
does not read back, its neighbour. On glibc, whose `strtod` rounds correctly and whose `printf` expands a double
exactly, the checks are exact. `make test` checks about 65,000 floats spread over every exponent and both signs, every
positive power of two of both types, and 65,536 random doubles. Two opt-in checks cover every one of the 2^32 floats
and 2^30 random doubles, forking one worker per CPU:

```sh
cd tests/std && cove test --bench --filter fmt_test::check_
```

On a machine with 24 CPUs, with each text also parsed back ([How parsing is checked](#how-parsing-is-checked)), every
float took 3 minutes 28 seconds and the doubles 1 minute 28 seconds; a `cove test
--bench` without a filter in `tests/std` runs them too. The conversion assumes a little-endian target, as x86-64 and
AArch64 are; a big-endian build stops with an error that says so.

## Parsing numbers

Four functions read a whole `Str` as a number and return the value, then an `Error`. A string literal converts to
`Str` where the call wants one, so `fmt::parse_int("42", 10)` works; a `String` passes `s.as_str()`.

```cove
// parsing.cove
import std::fmt;
import std::io;
import std::types;

int main() {
    int64_t count, fmt::Error e = fmt::parse_int("16", 10);
    double avogadro, fmt::Error f = fmt::parse_double("6.02e23");

    if (e.failed() || f.failed()) {
        return 1;
    }

    io::printf("%lld %g\n", (long long)count, avogadro);

    return 0;
}
```

It prints:

```console
16 6.02e+23
```

| Function | Does |
| --- | --- |
| `parse_int(text, base)` | the `int64_t` that all of `text` spells in `base`, 2 to 36: an optional `-`, then digits, the letters past 9 in either case |
| `parse_uint(text, base)` | as `parse_int`, for `uint64_t`, with no sign |
| `parse_double(text)` | the `double` nearest the decimal number all of `text` spells, half to even |
| `parse_float(text)` | as `parse_double`, for a `float`, rounded once, straight to `float` |

The whole `Str` must be the number: anything before or after it is an error, and the functions do not report how much
they read. A tokenizer finds a number's end first, then parses that slice. No prefix is read (`0x`, `0b`, `0`), so the
caller strips it and passes the base. A base outside 2 to 36 fails an `assert` in builds with asserts; without them,
it gives `INVALID_RADIX` (an invalid radix, the base) and 0, whatever the text.

### The grammar of a float

The grammar is C's decimal floating constant without a suffix, with a leading `-`, and every text `format_double` and
`format_float` write, so parsing a formatted value gives the value back:

```text
float    = ["-"] ( digits ["." [digits]] | "." digits ) [ ("e" | "E") ["+" | "-"] digits ]
         | ["-"] ( "inf" | "nan" )
digits   = "0".."9" { "0".."9" }
```

| Text | `parse_double` | Why |
| --- | --- | --- |
| `"1.5"`, `".5"`, `"5."` | 1.5, 0.5, 5 | C's forms: digits on either side of the point |
| `"1e+16"`, `"1E16"` | 1e16 | an exponent sign, either case of `e` |
| `"-0"` | -0.0 | the sign stays |
| `"inf"`, `"-nan"` | infinity, a NaN with its sign bit set | what `format_double` writes |
| `"+1"`, `" 1"`, `"1 "` | `INVALID_NUMBER` | no `+`, no whitespace |
| `"1_000"`, `"1'000"`, `"0x1p3"` | `INVALID_NUMBER` | no separators, no hexadecimal floats |
| `"INF"`, `"infinity"`, `"nan(1)"` | `INVALID_NUMBER` | only the two lowercase words `format_double` writes |
| `""`, `"-"`, `"."`, `"e5"`, `"1e"`, `"1e+"` | `INVALID_NUMBER` | a significand needs a digit; an exponent needs a digit |

Leading zeros are read (`"007"` is 7, `"0.0010"` is 0.001). An exponent of any length is read; its value stops growing
at 2^59, which still sends every such text to zero or infinity. `nan` is the default quiet NaN, the one
`__builtin_nan("")` gives.

### Results and errors

The three codes are `std::error`'s, in its domain `STD` ([std::error](error.md)):

| Case | Integers | Floats |
| --- | --- | --- |
| success | the value, `(Error){}` | the value, `(Error){}` |
| a base outside 2 to 36: `INVALID_RADIX` | 0 | (no base) |
| not a number: `INVALID_NUMBER` | 0 | 0.0 |
| too large: `OUT_OF_RANGE` | 0 | infinity, with the text's sign |
| not 0 but rounds to zero: `OUT_OF_RANGE` | (cannot happen) | zero, with the text's sign |

`INVALID_NUMBER` wins over `OUT_OF_RANGE`: `"99999999999999999999x"` is `INVALID_NUMBER`. `INVALID_RADIX` wins over
both, since the base is checked before the text is read. A float's value on `OUT_OF_RANGE` is the one IEEE rounding
gives, as `strtod` returns it. A subnormal result is a value, not an error, and a text of zeros, as `"0e999999"`, is
zero with no error.

### Cost of parsing

| Function | Cost |
| --- | --- |
| `parse_uint` | one pass; per digit a digit test and a 64×64→128-bit multiply-add; no allocation or locale; a compare of the base, and the base `assert` in builds with asserts |
| `parse_int` | `parse_uint`'s, plus a sign test |
| `parse_double` | one pass over the text, eight digits per step after the point (SWAR: a test and three multiplies); one 64×64→128-bit multiply against the table of powers of ten, a second when the first's low bits are all ones; no allocation, locale or floating-point instruction. More than 19 significant digits: a second such conversion, and when the two differ, the exact path: about 700 bytes of stack and big-integer arithmetic over the digits down to the halfway point's last, at most 768, about 0.5 µs for 781-digit texts near a halfway point, where glibc's `strtod` takes 1.0 µs |
| `parse_float` | as `parse_double`, with at most 113 digits on the exact path |
| importing `std::fmt` | the table of powers of ten holds 667 powers, from 10^-342 to 10^324, 10,672 bytes, which parsing shares with formatting |

Against `strtod` and `strtoll`, `cove test --bench --filter against_strto` in the repository's `tests/std` printed,
with clang 20 on one machine, for 1,024 doubles of random bits written by `format_double`, 64 texts of 781 digits,
each the exact halfway point between two doubles from 1e-300 to 1e270, and 1,024 integers of every length:

```console
parse_double                    19.63 ns/op  ±4.1%
strtod                          96.37 ns/op  ±8.8%  4.91x parse_double
parse_double 781 digits        489.17 ns/op  ±1.7%
strtod 781 digits             1036.64 ns/op  ±2.4%  2.12x parse_double 781 digits
parse_int                        9.63 ns/op  ±1.9%
strtoll                         12.04 ns/op  ±2.3%  1.25x parse_int
```

### How parsing is checked

The float conversion is a port of [fast_float](https://github.com/fastfloat/fast_float) by Daniel Lemire and its other
authors: its scanner and its Eisel–Lemire conversion, which multiplies the significand by a 128-bit power of ten and
needs no fallback for up to 19 significant digits (Noble Mushtak and Daniel Lemire, "Fast Number Parsing Without
Fallback", 2023). It is ported from commit `7b54629` under the Boost Software License 1.0, whose notice heads
`lib/std/fmt.cove` beside Żmij's. fast_float's Clinger fast path is left out, so the result never depends on the
floating-point rounding mode. A text with more than 19 significant digits is read as its first 19, and when those and
the next number up round apart, the digits decide against the point halfway between the two results: the digits down
to that point's last are read as a big integer and compared with it, scaled by a power of five, as fast_float's digit
comparison does, and the digits after only say whether the value is above it.

The tests compare every result with glibc's `strtod`, `strtof`, `strtoll` and `strtoull`, bit for bit: the tables above,
hard cases from fast_float's and Rust's tests, about 28,000 generated texts (random doubles at 17 and 26 digits, the
exact halfway points between neighbouring doubles and floats, those points with a `1` after their digits, and random
digit strings), with their errors, the exact path alone on the same texts, with each value and its neighbour below as
its candidate, the halfway points from zero, from the smallest and the largest subnormal and from the values below
powers of two, each also with a `1` after its digits and just below it, through the exact path and both parsers, the
benchmark's 64 long texts, and `parse_double(format_double(x))` on the formatting samples. The opt-in checks above also
parse every formatted text back, so all 2^32 floats are checked in both directions.
