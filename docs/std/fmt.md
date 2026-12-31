# std::fmt

[The standard library](README.md)

`std::fmt` writes numbers as text: integers in decimal, and floats and doubles as the shortest decimal that reads back
as the same value. It writes into a buffer the caller gives, appends to a [`String`](string.md) or a
[`Builder`](string.md#builder), or writes to a [`Writer`](string.md#writer). It gives `Builder` a `printf` too
([Builders and writers](#builders-and-writers)). It also reads numbers back from a [`Str`](string.md): integers in a
base, and floats correctly rounded ([Parsing numbers](#parsing-numbers)). Nothing allocates but a `String`'s or a
`Builder`'s growth, and nothing reads the locale but the conversions `printf` leaves to `vsnprintf`. `import std::fmt;` gives the functions below as `fmt::name`, and passes on `size_t`, `int64_t` and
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

    if (s.append_int(-42).failed() || s.append_float(0.5f).failed()) {
        return 1;
    }

    io::printf("%s\n", s);
    s.free();

    return 0;
}
```

It prints:

```console
0.30000000000000004, 19 bytes
-420.5
```

To write a number to a stream, format it into a buffer and write that as a `Str`,
`stdout.write((io::Str){ text, len })`, or append it to a [`Builder`](#builders-and-writers) or write it through a
writer.

[The `std::fmt` reference](../api/std/fmt.md) gives each function and method with what it does and costs.

An `int` or `unsigned` argument converts to `int64_t` or `uint64_t` implicitly; there are no narrower versions.

## The buffer

`out` is a `Slice<char>` of at least `fmt::BUFFER_SIZE` bytes, 32, also for a number whose text is shorter. A `char`
array converts to it and brings its length. A buffer that is too short prints the line of the call and aborts, in every
build: `main.cove:9: the buffer has length 16 and needs at least 32`. For an array, clang removes the check from a
release build. For a slice whose length it cannot see, the check costs 6 or 7 instructions.

The text is at most 24 bytes, so with its null it ends by `out[24]`. The bytes after the null may change, since the
float functions copy their digits in fixed-size blocks, which the C compiler turns into a few moves; those copies stay
below `out[24]` today, and the contract keeps the bytes up to `out[31]` free for wider ones. The null lets the text go
straight to `io::printf("%s")` or any C function, and the length to `io::write((io::Str){ text, len })`.

`buffer[used:]` is the part of a buffer after `used` bytes, with `import std::slice;`, so several numbers can go into
one buffer:

```cove
char line[2 * fmt::BUFFER_SIZE];
size_t used = fmt::format_int(line, x);
line[used] = ' ';
used++;
used += fmt::format_int(line[used:], y);
```

The part must hold `BUFFER_SIZE` bytes too. For a line of several parts, a [`Builder`](#builders-and-writers) is the
better tool, since it fills a fixed buffer to its last byte.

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

[The reference](../api/std/fmt.md) gives each function's cost. Importing `std::fmt` links its table of powers of ten
into the executable unless link-time optimization drops it unused, as the release profile's default `lto = true` does;
nothing runs at startup.

At default flags in [How std compares](../performance/results.md), `format_int` takes 4.88 ns where `snprintf`'s
`%lld` takes 26.10, and `format_double` 16.48 ns where `%.17g` takes 312.14, each pair measured together.

`%.17g` is the shortest format with which C's `printf` can promise that the text reads back, and it often writes more
digits than needed: `0.10000000000000001` for `0.1`.

## Builders and writers

`std::fmt` holds inherent impls of [`string::String`](string.md), [`string::Builder`](string.md#builder) and
[`string::Writer`](string.md#writer), so their methods are called where `std::fmt` is imported (spec 3.5): `std::fmt`
imports `std::string`, which cannot import it back. They take the `int64_t`, `uint64_t`, `double` or `float` that the
`format_` functions take.

The number appends of a `String` each return the `Error` of `String::append`, which the caller must use. A `Builder`
keeps its first failure instead, so it is checked once, at the end.

The reference gives each method of [`String`](../api/std/fmt.md#impl-String),
[`Builder`](../api/std/fmt.md#impl-Builder) and [`Writer`](../api/std/fmt.md#impl-Writer).

```cove
// report.cove
import std::io;
import std::fmt;
import std::string { Builder, String };

int main() {
    Builder b = {};
    b.append("total: ");
    b.append_int(-42);
    b.printf(" of %u, %s\n", 7u, "done");
    String text, fmt::Error e = b.finish();

    if (e.failed()) {
        return 1;
    }

    io::write(text);
    text.free();

    return 0;
}
```

It prints:

```console
total: -42 of 7, done
```

A number is formatted straight into the builder's room, through `spare`, while the room holds
`BUFFER_SIZE` bytes; nearer the end of the room, its exact text is appended, so that a fixed buffer
(`Builder::over(buffer, &mem::failing)`) fills to its last byte. `Writer` has no `printf`: a formatted write
through a writer would need a buffer of the text's size, whose failure would belong to no sink. Format into a
`Builder` you own and write `b.as_str()`.

### Formatted appends

`b.printf(format, ...)` takes C's format, which Cove checks at every call as it does `File::printf`'s
([std::io](io.md)), and appends the bytes `vsnprintf` writes for it. It writes these conversions itself, with no
flag, width or precision but the `.*` of `%.*s`, and copies literal text into the builder while it scans for `%`:

| Conversion | Argument | Written as |
| --- | --- | --- |
| `%d`, `%i`, `%ld`, `%li`, `%lld`, `%lli`, `%zd`, `%zi` | `int`, `long`, `long long`, `ptrdiff_t` | `append_int` |
| `%u`, `%lu`, `%llu`, `%zu` | `unsigned`, `unsigned long`, `unsigned long long`, `size_t` | `append_uint` |
| `%c` | `int`, as `unsigned char` | `append_byte` |
| `%s` | `const char *`; null writes `(null)`, as glibc does | its bytes up to the null |
| `%.*s` | `int` precision, then `const char *`: at most precision bytes, stopping at a null; a negative precision means none; null writes `(null)` when the precision is negative or at least 6, else nothing, as glibc does | those bytes |
| `%%` | none | `%` |

`%s` also takes a `Str`, a `String` or another string type: Cove passes it as `%.*s` with its length and data. `%.3s`
with one becomes `%.*s` too, so `printf` writes both itself
([spec 7.6](../spec/7-6-named-variadic-parameters.md#a-str-under-s)). `append` copies a text with zero bytes in it whole.

At any other conversion it hands the rest of the format, from that `%`, and the arguments not read yet to `vsnprintf`,
which writes into the builder's room and is called a second time, after a growth, only when the text does not fit. A
`va_list` passed on continues from the next argument (C23 7.16), so `vsnprintf` reads exactly the rest.

| Format | Written by |
| --- | --- |
| `"%s:%d: %.*s\n"` | `printf` alone |
| `"%5d|%s"` | `vsnprintf`, from `%5d` to the end |
| `"%s=%x"` | `printf` for `%s`, then `vsnprintf` from `%x` |
| `"%1$s"` | `vsnprintf` for all of it: no argument has been read |
| `"%g"` | `vsnprintf`: a float's `%g` is not `format_double`'s text |

- Each piece, a literal run or a conversion, is appended whole or not at all: on a fixed buffer, the piece that does not
  fit keeps `OUT_OF_MEMORY` and the text before it stays. `vsnprintf`'s own failure, `EOVERFLOW` or `EILSEQ`, is kept
  as `errno`'s `Error`, and a failure kept before the call means nothing is appended.
- C leaves `%s` with a null pointer undefined; `printf` writes what glibc writes, and another C library may write
  otherwise in the conversions `vsnprintf` takes.
- The conversions `printf` reads itself do not read the locale; those `vsnprintf` writes read it as C's `printf` does.

On a diagnostic line, `path:line:column: error: unknown name 'name'\n`, one `printf` takes 29.8 to 30.1 ns at default
flags in [How std compares](../performance/results.md), against 68.67 for {fmt}'s `format_to`, 44.22 for Rust's
`write!` and 60.35 for `snprintf`, each pair measured together, and the same line by eight appends 11.5 to 11.7 ns. A
format parsed at compile time is faster than one read at run time, as Zig's
`print` and {fmt}'s `FMT_COMPILE` are; Cove does not do that, and the direct appends are the faster path.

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

Four functions read a whole `Str` as a number and return the value, then an `Error`. A string literal or a `String`
converts to `Str` where the parameter is declared `Str`, so `fmt::parse_int("42")` and `fmt::parse_int(s)` work.
`parse_int` and `parse_uint` read base 10 unless a base from 2 to 36 is passed, as in `fmt::parse_int("ff", 16)`.

```cove
// parsing.cove
import std::fmt;
import std::io;
import std::types;

int main() {
    int64_t count, fmt::Error e = fmt::parse_int("16");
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

[The reference](../api/std/fmt.md#parse_uint) gives each parsing function.

The whole `Str` must be the number: anything before or after it is an error, and the functions do not report how much
they read. A tokenizer finds a number's end first, then parses that slice. No prefix is read (`0x`, `0b`, `0`), so the
caller strips it and passes the base. A base outside 2 to 36 fails an `assert` in builds with asserts; without them,
it gives `INVALID_RADIX` (an invalid radix, the base) and 0, whatever the text.

A parser with a grammar of its own reads the digits itself. `fmt::decimal_to_double(digits, exponent)` is then the
conversion alone: the double nearest to `digits` × 10^`exponent`, for up to 19 digits. [std::json](json.md) reads its
numbers this way.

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

[The reference](../api/std/fmt.md#parse_uint) gives each function's cost. The table of powers of ten holds 667 powers,
from 10^-342 to 10^324, 10,672 bytes, which parsing shares with formatting.

At default flags in [How std compares](../performance/results.md), `parse_double` takes 15.72 ns where `strtod` takes
94.07, and `parse_int` 5.74 ns where `strtoll` takes 12.21, each pair measured together. On 64 texts of 781 digits,
each the exact halfway point between two doubles from 1e-300 to 1e270, `cove test --bench --filter against_strto` in
the repository's `tests/std` gave `parse_double` 489.17 ns against `strtod`'s 1036.64 in plan
`std-parsing-follow-ups`'s measurements (2026-12-05, clang 20).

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
benchmark's 64 long texts, and `parse_double(format_double(x))` on the formatting samples. The integer tests also put a
byte that is no digit at every place of every decimal length to 20 digits. The opt-in checks above also parse every
formatted text back, so all 2^32 floats are checked in both directions.
