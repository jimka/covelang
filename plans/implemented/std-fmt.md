# std::fmt: formatting integers and floats — Implementation Plan

## Overview

This plan adds `std::fmt`, the formatting half of the tier 1 row of [ROADMAP.md:36](../ROADMAP.md#L36). It formats
integers and floats into a caller's buffer, and appends them to a `String`. `format_double` and `format_float` write
the shortest decimal that reads back as the same value, with the closest such decimal chosen when several are
equally short. Their core is a port of Żmij's C code, a Schubfach-family conversion that took the yy algorithm's
single-multiply core from yyjson.[^why-zmij] Integers are written two digits per step from a table of digit pairs,
after the digits are counted, as {fmt} does. Number parsing is a later plan in the same module. The decision
_What the parsing plan shares_ says what it reuses.

The work is `lib/std/fmt.cove`, the module `std::fmt`. Beside it goes `lib/std/fmt/pow10.cove`, the module
`std::fmt::pow10`, a generated table of 618 powers of ten written by `tools/fmt/gen_pow10.py`. The tests go in
`tests/std/source/fmt_test.cove`: checks of samples that `make test` runs, plus four `[[bench]]` functions that only
`cove test --bench` runs. Two of them are benchmarks against `snprintf`. The other two are the opt-in checks: one
checks every one of the 2^32 floats, and the other checks 2^30 random doubles. The docs get a new page and the usual
index lines, and there is a new decision file under `.agents/ssot/`. No compiler source changes: every feature the
module needs already works in Cove.[^probe]

**Budget.** These are hard limits. Code lines are counted by the formula in `## Verification`, which counts lines
holding only a brace.

| File | Code lines | Total lines |
| --- | --- | --- |
| `lib/std/fmt.cove` | 340 | 600, with the 30-line licence notice and the doc comments |
| `tools/fmt/gen_pow10.py` | 45 | 80 |
| `tests/run.sh` | 6 | 9 |
| `lib/std/fmt/pow10.cove`, generated | not counted | about 645: 618 table rows, 9,888 bytes of data |

The tests (about 350 lines) and the docs are not budgeted.

---

## Architecture Decisions

### Port Żmij's conversion core; write the rest in std's own style

Port these functions of `zmij.c` from [vitaut/zmij](https://github.com/vitaut/zmij) at commit
`e7cb9e19858d70da1a777df094e9677135083c63` (2026-11-30). Port each one exactly, constants included:

- `to_decimal_double`
- `to_decimal_float`
- the special-value and subnormal part of `do_write`
- the scalar branch of `to_bcd8`
- `count_trailing_nonzeros`
- the helpers they call

`## Internal Structure` maps each one to its Cove name. Leave out everything else in `zmij.c`: the SIMD paths, the
fixed-precision and big-integer paths, the `fixed_layouts` and `exp_strings` tables and the `exp_shifts` table. The
layout of the text (fixed or scientific) and the integer functions are written new, in the style of
`lib/std/string.cove`.

Nothing in std is third-party code yet, so no precedent exists. That makes this a new pattern. It is justified
because the conversion is too subtle to re-derive safely.[^why-zmij] Żmij offers the MIT licence or the Boost
Software License 1.0. The port uses Boost.[^licence]

The ported code sits in `lib/std/fmt.cove`. A notice follows the file's three-line Cove header and its blank line: a
comment naming Żmij, its URL, the commit, `Copyright (c) 2025 - present, Victor Zverovich`, and the full Boost
licence text. Each ported function's doc comment ends with `Ported from Żmij's <name>.`

### Module layout: `std::fmt`, plus the generated `std::fmt::pow10`

`std::fmt` holds the public functions and every helper they share, as `static` functions. `std::fmt::pow10` holds
only generated data: the `Significand128` struct, the `POW10_MIN` and `POW10_MAX` constants, and the
`POW10_SIGNIFICANDS` table. `std::fmt` imports it. The layout of a parent file beside a directory of the same name
follows `lib/std/mem.cove` and `lib/std/mem/arena.cove`. The generated file and the check that keeps it current
follow `tools/vscode/gen_grammar.py`, which `tests/project/test_vscode.sh:11` compares against the committed grammar
with `cmp`.[^layout]

### The API: a caller's buffer first, then `String`

- **Into a buffer.** `size_t format_int(char *out, int64_t value)` and its siblings `format_uint`, `format_double` and
  `format_float` write the text, then a null byte, and return the text's length without the null.
    - `out` must have room for `fmt::BUFFER_SIZE` (32) bytes. Nothing is checked.
    - The text is at most 24 bytes, so with its null it ends by `out[24]`.
    - The bytes after the null, up to `out[31]`, may change: the float functions copy their digits in fixed-size
      blocks.

    The size is bounded for every value, so a capacity parameter would only add a compare.[^no-capacity] The null
    lets the text go straight to `io::write`, `io::printf("%s")` or any C call.
- **Into a `String`.** `Error append_int(String *s, int64_t value)` and its siblings format the value into a local
  `char[BUFFER_SIZE]`, then return `s.append((Str){ text, len })`. They are `inline` wrappers. Growth is
  `String::append`'s doubling, and it fails with `OUT_OF_MEMORY`, leaving the string unchanged.[^append-shape]
- **Into a stream.** There is no wrapper. The buffer function and `file.write_bytes(text, len)` or `io::write(text)`
  do it, as the page's example shows.
- Integers are 64-bit only. An `int` or `unsigned` argument converts to `int64_t` or `uint64_t` implicitly.
- `std::fmt` passes on `size_t` and `Error`, the types its functions return, with `export { size_t, Error };`. This
  follows [`.agents/ssot/memory.md`](../.agents/ssot/memory.md): a std module passes on the types its API returns.
  `String` comes from `std::string`, which the caller imports anyway.

### The text of a float

Shortest digits `d₁…dₙ` with exponent `E` mean the value `d₁.d₂…dₙ × 10^E`. `n` has no trailing zeros, and
`E` is the exponent of the first digit.

- **Fixed or scientific.** Fixed when `-4 <= E < 16` for `double` and `-4 <= E < 8` for `float`, otherwise
  scientific. This is {fmt}'s `{}` rule and Python's `repr` rule for doubles: every integer the type holds exactly
  prints without an exponent.[^layout-rule]
- **Fixed form.**
    - When `E < 0`, it is `0.`, then `-E-1` zeros, then the digits.
    - When `n <= E+1`, it is the digits, then `E+1-n` zeros, with no point. An integer value prints as `100`, not
      `100.0`.
    - Otherwise, the point follows digit `E+1`.
- **Scientific form.** `d₁`, then `.` and the other digits if `n > 1`, then `e`, a sign, and the exponent in at
  least two digits: `1e+16`, `1e-05`, `5e-324`. This is C's `%e` exponent.
- **Sign.** `-` for every value whose sign bit is set: `-0`, `-inf` and `-nan` included. This matches glibc's
  `printf`.
- **Special values.** `nan`, `inf` and `0`.

| Value | Type | Text | Why |
| --- | --- | --- | --- |
| `0.1 + 0.2` | `double` | `0.30000000000000004` | fixed; 17 digits are needed to read back |
| `100.0` | `double` | `100` | fixed, `n <= E+1`: zeros, no point |
| `9007199254740992.0` (2^53) | `double` | `9007199254740992` | `E = 15 < 16`: fixed |
| `1e16` | `double` | `1e+16` | `E = 16`: scientific |
| `0.0001` | `double` | `0.0001` | `E = -4`: fixed |
| `0.00001` | `double` | `1e-05` | `E = -5`: scientific, two exponent digits |
| `16777216.0f` (2^24) | `float` | `16777216` | `E = 7 < 8`: fixed |
| `1e8f` | `float` | `1e+08` | `E = 8`: scientific |

### Integers: count the digits, then write two per step

This is {fmt}'s method. `count_digits(v)` works as follows:

1. `bits = 64 - __builtin_clzll(v | 1)`.
2. `t = bits * 1233 >> 12`, the floor of `bits × log₁₀2`.
3. The count is `t + 1 - ((v | 1) < POWERS_OF_TEN[t])`.

`POWERS_OF_TEN` holds the 20 powers of ten from `1` to `10^19` as `uint64_t`. `write_digits(end, v)` then writes
backwards from `end`. While `v >= 100`, it copies the pair `DIGIT_PAIRS[v % 100 * 2]` and divides by 100. At the end
it writes the last one or two digits. `DIGIT_PAIRS` is the 200-character string `"000102…9899"`. The float exponent
uses `DIGIT_PAIRS` too.[^int-method]

| `v` | `bits` | `t` | `POWERS_OF_TEN[t]` | digits |
| --- | --- | --- | --- | --- |
| 0 (read as 1) | 1 | 0 | 1 | 1 - 0 = 1 |
| 99 | 7 | 2 | 100 | 3 - 1 = 2 |
| 100 | 7 | 2 | 100 | 3 - 0 = 3 |
| `UINT64_MAX` | 64 | 19 | 10^19 | 20 - 0 = 20 |

### The powers-of-ten table: generated from arithmetic, 9,888 bytes

`POW10_SIGNIFICANDS[k - POW10_MIN]` is the 128-bit significand of 10^k for `k` from `POW10_MIN = -293` to
`POW10_MAX = 324`, which is 618 entries. Each entry is normalized so that bit 127 is set, rounded down, and stored as
`{ hi, lo }` (no Cove literal has a 128-bit type, spec 7.10). This range is the one Żmij's shortest path
reaches.[^table-range]

`tools/fmt/gen_pow10.py` computes each entry with Python's integers:

- When `k >= 0`: `v = 10**k`, then `v << (128 - b)` or `v >> (b - 128)`, where `b = v.bit_length()`.
- When `k < 0`: `d = 10**-k`, then `(1 << (127 + d.bit_length())) // d`.

The output must match Żmij's own rows. These checks go in step 3:

| k | hi | lo |
| --- | --- | --- |
| -293 | `0xcc5fc196fefd7d0c` | `0x1e53ed49a96272c8` |
| -1 | `0xcccccccccccccccc` | `0xcccccccccccccccc` |
| 0 | `0x8000000000000000` | `0x0000000000000000` |
| 324 | `0x9e19db92b4e31ba9` | `0x6c07a2c26a8346d1` |

The table is mathematics computed by our own script, not copied, so its only licence is Cove's.

### Żmij's `exp_shifts` table becomes a computation

Żmij reads its 2 KB `exp_shifts[raw_exp]`. The port computes the same value instead:
`exp_shift(bin_exp, dec_exp + 1) + 6`, where `dec_exp = floor_log10_pow2(bin_exp, true)` and
`bin_exp = max(raw_exp, 1) - 1075`. That is one multiply and a shift.[^exp-shifts]

### Little-endian only, checked at compile time

`to_bcd8` builds eight ASCII digits in a `uint64_t`, and on a little-endian target `__builtin_bswap64` puts them in
order. `lib/std/fmt.cove` states `static_assert(__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__, "std::fmt writes digits in
little-endian order");`. So a big-endian build fails with that message, rather than writing digits in the wrong order.
Cove's targets, x86-64 and AArch64 Linux, are little-endian. The limit goes into the new decision file as a known gap.

### Checking: an oracle from the C library, with samples in `make test` and the whole float range opt-in

Each test checks the text that `format_double` or `format_float` writes for `x`, through `is_shortest`, a helper in
the test file. The checks use glibc's `strtof` and `strtod` and the exact decimal expansion in its
`printf`.[^oracle] Let `D` be the text's significant digits (n of them, no leading or trailing zeros), with exponent
`E` as above:

1. **Reads back.** The text read back with `strtof` (or `strtod`) has the bits of `x`.
2. **Shortest.** When `n > 1`, let `q = D / 10`, rounded down, an (n-1)-digit integer. Neither `q × 10^(E-n+2)` nor
   `(q+1) × 10^(E-n+2)` reads back as `x`. If any (n-1)-digit decimal read back as `x`, one of these two would, since
   the values that read back as `x` form one interval holding the text's value.
3. **Closest.** Let `R` be `snprintf("%.*e", n-1, x)`, the correctly rounded n-digit decimal. Either `R` has the
   digits and exponent of `D`, or `R` does not read back as `x` and `D` is `R`'s n-digit neighbour. In the second case
   the two differ by one unit in the last digit, compared as integers at a common exponent.

| `x` | Text | Check 1 | Check 2 | Check 3 |
| --- | --- | --- | --- | --- |
| `0.3` (double) | `0.3` | `strtod("0.3") == 0.3` | `n = 1`: skipped | `%.0e` gives `3e-01`: equal |
| `0.1 + 0.2` | `0.30000000000000004` | reads back | `3000000000000000e-16` and `3000000000000001e-16` both read as other doubles | `%.16e` gives the same 17 digits |

How each set of values is checked:

- **In `make test`.** The `[[test]]` functions check these values in all three runs of `tests/std`:
    - every float whose bits are a multiple of 65,521, about 65,000 values over both signs, the subnormals included;
    - all 277 positive float powers of two, which take the irregular path;
    - 65,536 doubles from a fixed-seed generator;
    - all 2,098 positive double powers of two, normal and subnormal.
- **Opt-in.** Two `[[bench]]` functions run with `cove test --bench --filter fmt_test::check_` in `tests/std`:
    - `check_every_float` checks all 2^32 bit patterns;
    - `check_random_doubles` checks 2^30 random doubles.

    `cove test --bench` already runs each benchmark in release, with no time limit, and judges it pass or fail like a
    test. Each function forks one worker per online CPU (`sysconf(_SC_NPROCESSORS_ONLN)`) over a slice of the values,
    then waits for all of them. The test runner counts the checks of every process a test starts
    ([`.agents/ssot/tests.md`](../.agents/ssot/tests.md)). On this machine a check costs about 0.4 µs, about 29
    minutes of CPU for all floats, under two minutes on 24 CPUs.[^bench-check]

### What the parsing plan shares

The parsing plan adds `parse_int`, `parse_uint`, `parse_double` and `parse_float` to `lib/std/fmt.cove` and reuses
its statics:

- `mul_high`, `mul_192_high`, `floor_log10_pow2` and `POWERS_OF_TEN`;
- the float bit constants and bit casts;
- the `is_shortest` helper of `fmt_test.cove`, whose `check_every_float` can add "parse(format(x)) == x".

**The table.** 10^q and 5^q have the same normalized significand, so `POW10_SIGNIFICANDS` can serve Eisel–Lemire if
its rounding does. The parsing plan checks that, and extends `POW10_MIN` to -342 in the generator. Eisel–Lemire needs
q from -342 to 308. fast_float's own table rounds negative powers up, and this table rounds every power
down.[^parse-table] If the rounding does not fit, the generator writes a second table into the same file.

---

## Public API

```cove
// lib/std/fmt.cove: std::fmt
import std::libc::stddef { size_t };
import std::libc::stdint { int64_t, uint64_t, uint32_t };
import std::libc::string as cstring;    // memcpy; `as` because std::string binds `string`
import std::error { Error };
import std::string { Str, String };
import std::fmt::pow10;
export { size_t, Error };

enum : size_t { BUFFER_SIZE = 32 };    // the bytes every format_ function needs at `out`

/** `value` in decimal, with `-` when negative: at most 20 bytes, then a null. Returns the length. */
size_t format_int(char *out, int64_t value);

/** `value` in decimal: at most 20 bytes, then a null. Returns the length. */
size_t format_uint(char *out, uint64_t value);

/** The shortest decimal that reads back as `value`, the closest such: at most 24 bytes, then a null. */
size_t format_double(char *out, double value);

/** As format_double for a float: at most 15 bytes, then a null. */
size_t format_float(char *out, float value);

/** Appends format_int's text to `s`; String::append's Error, `s` unchanged on failure. */
inline Error append_int(String *s, int64_t value);
inline Error append_uint(String *s, uint64_t value);
inline Error append_double(String *s, double value);
inline Error append_float(String *s, float value);
```

```cove
// lib/std/fmt/pow10.cove: std::fmt::pow10, written by tools/fmt/gen_pow10.py
import std::libc::stdint { uint64_t };
export { uint64_t };

struct Significand128 {
    uint64_t hi;    // bits 127 to 64; bit 63 of hi is always set
    uint64_t lo;    // bits 63 to 0
}

enum : int {
    POW10_MIN = -293,    // the smallest power of ten in the table
    POW10_MAX = 324,     // the largest
};

const Significand128 POW10_SIGNIFICANDS[POW10_MAX - POW10_MIN + 1] = {
    { 0xcc5fc196fefd7d0c, 0x1e53ed49a96272c8 },    // 10^-293
    // …
};
```

What each function costs (it goes on the docs page as a table, as `docs/std/string.md` has one):

| Function | Cost |
| --- | --- |
| `format_uint` | a `clz`, a multiply, a table compare, then a 2-byte copy and a divide by 100 (a multiply and shift) per two digits; no allocation, locale or check |
| `format_int` | `format_uint` plus a sign test and a store |
| `format_double` | the bit split; for a normal value, two 64×64→128 multiplies against the 9,888-byte table and a few compares; digits by `to_bcd8`, three multiplies per 8 digits; copies of at most 24 bytes; a subnormal adds up to 16 multiplies by 10 |
| `format_float` | as `format_double`, with one 64×64→128 multiply |
| `append_*` | the `format_` function into a stack buffer, then `String::append` (its cost, which allocates only to grow) |
| importing `std::fmt` | the table links into the executable unless link-time optimization drops it unused (the release profile's default `lto = true`); nothing runs at startup |

---

## Internal Structure

Port map. Line numbers are those of `zmij.c` at `e7cb9e1`. All Cove helpers are `static inline` in
`lib/std/fmt.cove`. Ported functions keep Żmij's arithmetic exactly. Write `uint128_t` where Żmij writes
`ZMIJ_USE_INT128` code, and leave out every `ZMIJ_ASM`, `ZMIJ_UNLIKELY` and `is_big_endian` branch.

| `zmij.c` | Lines | Cove | Note |
| --- | --- | --- | --- |
| `umul128`, `umul128_hi64` | 229–269 | `uint64_t mul_high(uint64_t x, uint64_t y)` | `(uint64_t)((uint128_t)x * y >> 64)` |
| `umul192_hi128` | 286–291 | `(uint64_t, uint64_t) mul_192_high(uint64_t x_hi, uint64_t x_lo, uint64_t y)` | returns hi, lo |
| `umul128_add_hi64` | 294–302 | `uint64_t mul_add_high(uint64_t x, uint64_t y, uint64_t c)` | |
| `div10` | 304 | none | write `x / 10`; clang emits the same multiply |
| `compute_dec_exp` | 405–413 | `int floor_log10_pow2(int bin_exp, bool regular)` | |
| `compute_exp_shift` | 425–433 | `int exp_shift(int bin_exp, int dec_exp)` | |
| `count_trailing_nonzeros` | 435–449 | `int count_trailing_nonzeros(uint64_t x)` | `__builtin_clzll` |
| `get_pow10_significand` | 1729 | `pow10::Significand128 pow10_significand(int k)` | indexes by `k - pow10::POW10_MIN` |
| `to_bcd8`, scalar branch | 1853–1875 | `(uint64_t, int) to_bcd8(uint64_t value)` | `__builtin_bswap64`; returns the BCD word and its length |
| `to_decimal_double`, `to_decimal_float` | 2148–2275 | `(int64_t, int, int, bool) to_decimal_double(uint64_t bin_sig, int raw_exp, bool regular)`, the same for `to_decimal_float(uint32_t …)` | returns `sig`, `exp`, `last_digit`, `has_last_digit` |
| their `!regular` branches | 2155–2177, 2221–2243 | `(int64_t, int, int, bool) to_decimal_irregular(uint64_t bin_sig, int bin_exp)` | the two branches are the same code; both callers call it |
| `do_write`, up to the digits | 2840–2897 | `size_t write_shortest(char *out, uint64_t bin_sig, int raw_exp, bool negative, int bits)` | `bits` is 64 or 32, constant at each call |
| `to_digits_double`, `to_digits_float` | 1913–1935 | inside `(int, int) significant_digits(char *digits, int64_t sig, int last_digit, bool has_last_digit, bool extra_digit, int bits)` | returns `start`, `n` |
| `write_exp` | 2031–2046 | `char *write_exponent(char *p, int exp10)` | `DIGIT_PAIRS` |
| (new) | | `size_t lay_out(char *out, bool negative, const char *digits, int n, int exp10, int fixed_limit)` | _The text of a float_ |

The constants Żmij keeps in `static_data` become the enum constants of `std::fmt`:

- `threshold`: `1e15` for double, `1e7` for float;
- `biased_half`: `(1 << 63) + 6`;
- `max_digits10`: 17 or 9;
- the BCD size: 16 or 8.

The flow of `write_shortest`, with the step that differs from `do_write`:

```cove
// 1. sign; 2. not normal: inf or nan, 0, or the subnormal branch (do_write 2853–2877, as written);
// 3. normal: to_decimal_double/float(bin_sig | implicit bit, raw_exp, bin_sig != 0);
// 4. extra_digit = sig >= threshold; exp10 = dec_exp + max_digits10 - 2 + extra_digit;
//    float: the `sig < 1e6` fold (do_write 2890–2894);
// 5. new: digits instead of do_write's two layout branches
char digits[24];    // 16 BCD bytes for a double, then the last digit; 8 for a float
int start, int n = significant_digits(digits, sig, last_digit, has_last_digit, extra_digit, bits);

return lay_out(out, negative, digits + start, n, exp10, bits == 64 ? 16 : 8);
```

`significant_digits` writes the BCD words into `digits`, adds `'0'` to each byte, and stores `'0' + last_digit` after
them. It returns `start = !extra_digit` and `n = (has_last_digit ? BCD size + 1 : BCD length) - start`. When
`extra_digit` is false, the sig has one digit fewer than the BCD word holds, so the first byte is a leading `'0'`.

---

## Ordered Implementation Steps

1. **The generator.** Create `tools/fmt/gen_pow10.py`. It has the license header, a docstring with its usage
   (`gen_pow10.py > lib/std/fmt/pow10.cove`), and `POW10_MIN = -293` and `POW10_MAX = 324` at the top. It writes all
   of `lib/std/fmt/pow10.cove` to stdout:
    - the three-line Cove header;
    - a module comment saying the file is generated and is to be regenerated, not edited;
    - the declarations of `## Public API`, each with its doc comment (`docs/std/README.md`, Rules for every module);
    - one row per power, `    { 0x%016x, 0x%016x },    // 10^k`.

    Check: `python3 tools/fmt/gen_pow10.py | grep -c '// 10^'` prints 618.
2. **The table.** Run `python3 tools/fmt/gen_pow10.py > lib/std/fmt/pow10.cove`. Check: the four rows of the table
   in _The powers-of-ten table_ appear exactly (`grep -n '10^-293$\|10^-1$\|10^0$\|10^324$'`).
3. **Integers.** In `lib/std/fmt.cove`, write:
    - the header;
    - the Żmij notice (written now, so the file starts as it ends);
    - the imports and exports of `## Public API`;
    - `BUFFER_SIZE`, `DIGIT_PAIRS`, `POWERS_OF_TEN`, `count_digits` and `write_digits`;
    - `format_uint`, then `format_int`. `format_int` writes `-` and passes `0 - (uint64_t)value` for a negative
      value, so `INT64_MIN` works.

    Then create `tests/std/source/fmt_test.cove` with `formats_integers_at_every_length`. Check:
    `cove test --filter fmt_test` in `tests/std` passes.
4. **The float core.** Port the helpers and `to_decimal_double`, `to_decimal_float` and `to_decimal_irregular` by the
   port map, with `exp_shift` in place of `exp_shifts`. Add the `static_assert` on the byte order. Check: `cove check`
   in `tests/std` reports nothing.
5. **Digits and layout.** Port `to_bcd8` and `count_trailing_nonzeros`, then write `significant_digits`,
   `write_exponent`, `lay_out`, `write_shortest`, `format_double` and `format_float`. The last two split the bits with
   `memcpy` into a `uint64_t` or `uint32_t`, as Żmij's `double_to_bits`, `double_get_sig` and `double_get_exp` do.
6. **Tests of floats.** Add these to `fmt_test.cove`:
    - `is_shortest` for both types;
    - `formats_documented_doubles` and `formats_documented_floats`, the tables of `## Expected Behaviour`;
    - `formats_special_values`;
    - `float_sample_is_shortest`;
    - `double_sample_is_shortest`;
    - `stays_in_its_buffer`.

    Check: the three runs of `tests/std` pass (debug, `--release`, `--release --cflag -UNDEBUG`).
7. **Appends.** Add the four `append_*` functions and `appends_to_a_string`, which uses a failing allocator as
   `tests/std/source/string_test.cove`'s `Counter` does.
8. **Opt-in checks and benchmarks.** Add four `[[bench]]` functions:
    - `check_every_float` and `check_random_doubles`;
    - `format_int_against_snprintf`: `bench::compare` over 1,024 values of mixed lengths against
      `snprintf("%lld")`;
    - `format_double_against_snprintf`: 1,024 random doubles against `snprintf("%.17g")`, the shortest text C's
      `printf` can promise reads back.

    Each check worker counts its failures, prints the first ten values that fail, ends with one
    `test::equal<uint64_t>(failures, 0)`, and calls `_exit(0)`. The parent flushes `stdout` before forking. Then it
    calls `wait(&status)` once per worker, with `test::check(WIFEXITED(status) && WEXITSTATUS(status) == 0)` each
    time, so a worker that crashes before its last check fails the run. Use `std::posix::unistd` for `fork`, `sysconf` and `_exit`, and
    `import c "sys/wait.h";` for `wait`. Check: run
    `cove test --bench --filter fmt_test::check_` and record its time; run
    `cove test --bench --filter against_snprintf` and record its lines for the docs page.
9. **Keep the table current.** In `tests/run.sh`, inside the `if command -v python3` block (line 223), add a check
   that `python3 tools/fmt/gen_pow10.py | cmp - lib/std/fmt/pow10.cove` succeeds, counted as `pass` or
   `report_failure "fmt pow10 table"`. Add a line about it to the header comment of `tests/run.sh` (lines 6–19).
10. **Decisions.** Create `.agents/ssot/std-fmt.md` and add its line to `.agents/ssot/README.md` after the
    `std::io` line (line 34). The file holds:
    - the user's decisions with this request: ROADMAP's row, the `uint128_t` multiply, no SIMD, zero cost;
    - the plan's choices: the Żmij port under Boost, the API and `BUFFER_SIZE`, the layout rule, the computed
      `exp_shifts`, the generated table, the opt-in checks as forking `[[bench]]` functions;
    - the known gaps: little-endian only; the oracle is as exact as the C library's conversions (glibc's are); doubles
      are checked by sample, and their correctness otherwise rests on Żmij's proof; the table stays in an executable
      built without link-time optimization.
11. **Docs.** Follow `## Documentation Impact`. Check: `make docs` builds with `--strict`.
12. **The whole suite.** Run `make test` through the memory-guarded wrapper, one heavy run at a time.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Create | `lib/std/fmt.cove` |
| Create | `lib/std/fmt/pow10.cove` (generated) |
| Create | `tools/fmt/gen_pow10.py` |
| Create | `tests/std/source/fmt_test.cove` |
| Create | `docs/std/fmt.md` |
| Create | `.agents/ssot/std-fmt.md` |
| Modify | `tests/run.sh` |
| Modify | `.agents/ssot/README.md` |
| Modify | `docs/std/README.md` |
| Modify | `mkdocs.yml` |
| Modify | `README.md` |
| Modify | `ROADMAP.md` |
| Modify | `docs/rationale.md` |
| Modify | `docs/from-c.md` |
| Modify | `CLAUDE.md` |

---

## Expected Behaviour

All of these can be unit-tested in `fmt_test.cove`. The text and the length come back together.

**Integers.**

| Call | Text | Length |
| --- | --- | --- |
| `format_uint(out, 0)` | `0` | 1 |
| `format_uint(out, 10)` | `10` | 2 |
| `format_uint(out, UINT64_MAX)` | `18446744073709551615` | 20 |
| `format_int(out, -1)` | `-1` | 2 |
| `format_int(out, INT64_MIN)` | `-9223372036854775808` | 20 |
| `format_int(out, INT64_MAX)` | `9223372036854775807` | 19 |

Also, for every `k` from 0 to 19, `10^k - 1`, `10^k` and `10^k + 1` match `snprintf("%llu")`, where they fit.

**Doubles** (`formats_documented_doubles`):

| Value | Text |
| --- | --- |
| `0.1` | `0.1` |
| `0.1 + 0.2` | `0.30000000000000004` |
| `1.0 / 3` | `0.3333333333333333` |
| `1.0` | `1` |
| `100.0` | `100` |
| `-2.5` | `-2.5` |
| `123.456` | `123.456` |
| `1e15` | `1000000000000000` |
| `9007199254740992.0` | `9007199254740992` |
| `1e16` | `1e+16` |
| `0.0001` | `0.0001` |
| `0.00001` | `1e-05` |
| `1e100` | `1e+100` |
| `5e-324` | `5e-324` |
| `2.2250738585072014e-308` | `2.2250738585072014e-308` |
| `1.7976931348623157e308` | `1.7976931348623157e+308` (24 bytes) |

**Floats** (`formats_documented_floats`):

| Value | Text |
| --- | --- |
| `0.1f` | `0.1` |
| `1.0f / 3` | `0.33333334` |
| `123456.7f` | `123456.7` |
| `1e7f` | `10000000` |
| `16777216.0f` | `16777216` |
| `1e8f` | `1e+08` |
| `FLT_MAX` | `3.4028235e+38` |
| `FLT_MIN` | `1.1754944e-38` |
| the smallest subnormal (bits `0x00000001`) | `1e-45` |

**Special values**, for both types (`formats_special_values`):

| Value | Text |
| --- | --- |
| `0.0` | `0` |
| `-0.0` | `-0` |
| `INFINITY` | `inf` |
| `-INFINITY` | `-inf` |
| `NAN` | `nan` |
| a NaN with its sign bit set | `-nan` |

**Samples.** Every sampled value of _Checking_ passes all three checks of `is_shortest`.

**Buffer** (`stays_in_its_buffer`). Fill a 64-byte array with `'#'` and format each documented value into it. Then
`out[len] == '\0'`, `len == strlen(out)`, and `out[32]` to `out[63]` are still `'#'`.

**Appends** (`appends_to_a_string`):

- In an empty `String`, `append_int(&s, -42)`, `append_uint(&s, 7)`, `append_double(&s, 0.5)` and
  `append_float(&s, 0.25f)` give `-4270.50.25`.
- Appends that take the length past 22 bytes move the string to the heap with every byte kept.
- With an allocator that fails, an append that must grow returns `OUT_OF_MEMORY` in `STD`. The string keeps its
  length and bytes.

**Opt-in, checked by hand** (step 8): `check_every_float` and `check_random_doubles` pass, and each prints its time.

---

## Verification

- Size. The count must be within the budget:
    - `grep -cvE '^\s*($|//|/\*|\*)' lib/std/fmt.cove` gives at most 340;
    - `wc -l lib/std/fmt.cove` gives at most 600;
    - `grep -cvE '^\s*($|#)' tools/fmt/gen_pow10.py` (docstring lines included) gives at most 45.
- `python3 tools/fmt/gen_pow10.py | cmp - lib/std/fmt/pow10.cove`.
- `tests/std`: `cove test`, `cove test --release` and `cove test --release --cflag -UNDEBUG` pass with the
  `fmt_test` tests. Run them one at a time.
- Opt-in, CPU-heavy, so with nothing else running: in `tests/std`, `cove test --bench --filter fmt_test::check_`
  passes. Its time goes on the docs page.
- `cove test --bench --filter against_snprintf` prints both comparisons, and their lines go on the docs page.
- `bash tests/project/test_vscode.sh` (through `make test`) finds a doc comment on every new declaration, those of
  `pow10.cove` included.
- `make docs`, then `make test` through the guarded wrapper.

---

## Documentation Impact

- **`docs/std/fmt.md`** is a new page, in the shape of `docs/std/string.md`:
    - a whole-file example, `// numbers.cove`, that defines `main`, formats `0.1 + 0.2` into a
      `char text[fmt::BUFFER_SIZE]`, prints it with `io::printf("%s")`, and appends `-42` to a `String` with
      `fmt::append_int`;
    - the name table and the cost table of `## Public API`;
    - _The text of a float_ with its examples;
    - the buffer contract;
    - how the conversion is checked, and the command for the opt-in checks with its measured time;
    - the benchmark lines against `snprintf`;
    - the Żmij credit;
    - what parsing will add (one sentence).
- **`docs/std/README.md`**: after the `std::text` line (line 17), add `[`std::fmt`](fmt.md), numbers as text: integers
  and the shortest round-trip text of floats, into a buffer or a `String`.`
- **`mkdocs.yml`**: `- std/fmt.md` after `- std/text.md` (line 70).
- **`README.md:84`**: add `std::fmt` after `std::text` in the standard library list.
- **`ROADMAP.md`**:
    - line 5's "Today std holds": add `std::fmt` (formatting numbers);
    - line 36's row: add "Formatting planned in `plans/std-fmt.md`; parsing in a later plan".
- **`docs/rationale.md`, The standard library (line 1382)**:
    - add `std::fmt` to the opening list;
    - add a short "Why" for Żmij's core and the caller's buffer;
    - add Not chosen bullets: a format-string engine; a capacity parameter; Ryu and Dragonbox; JavaScript's and Rust's
      layouts; `100.0` for an integer value.
- **`docs/from-c.md`**, the C-patterns table after line 183: add
  `| snprintf(buf, sizeof buf, "%.17g", x) | fmt::format_double(buf, x), shortest and exact, with import std::fmt; | [The standard library](rationale.md#the-standard-library) |`.
- **`CLAUDE.md`, Building and testing**: in the `make test` bullet, add that with `python3`, `tools/fmt/gen_pow10.py`
  must reproduce `lib/std/fmt/pow10.cove`. Add one sentence giving the opt-in check's command, which `make test`
  does not run.
- No spec, tour or `ARCHITECTURE.md` change: the language and the compiler do not change.

---

## Potential Challenges

- **A port slip in the double path passes the float check.** The float and double paths share only the irregular
  branch and the helpers. Port `to_decimal_double` line by line, and run `check_random_doubles`, with its powers of
  two, before declaring it done.
- **Implicit conversions under `-Wall -Wextra`.** Żmij mixes `int`, `long long` and `uint64_t`. Keep its casts, since
  `tests/std` builds with `-Werror` and the strict flags of `tests/run.sh:42`.
- **`std::libc::string` and `std::string` both bind `string`.** Import the first `as cstring` (`docs/std/string.md`).
- **Forked workers and buffered output.** Flush `stdout` before `fork`, and end each child with `_exit(0)`, so that no
  output is written twice and no child returns into the test runner's code.
- **Right shift of a negative `int`.** `floor_log10_pow2` and `exp_shift` rely on an arithmetic shift, as Żmij does.
  It is implementation-defined in C23, and arithmetic in clang, Cove's only compiler.

---

## Critical Files

- `zmij.c` at commit `e7cb9e19858d70da1a777df094e9677135083c63`, the code being ported
  (`https://raw.githubusercontent.com/vitaut/zmij/e7cb9e19858d70da1a777df094e9677135083c63/zmij.c`), and `test/float-check.cc`
  beside it, Żmij's own exhaustive check.
- [lib/std/string.cove:207](../lib/std/string.cove#L207), `String::append`, which `append_*` call, and the file's
  style for `inline` thin functions and out-of-line bodies.
- [lib/std/io.cove:10](../lib/std/io.cove#L10), imports and the export list that passes on `Error`.
- [lib/std/mem.cove:77](../lib/std/mem.cove#L77), an exported module-level `const` table.
- [tools/vscode/gen_grammar.py](../tools/vscode/gen_grammar.py) and
  [tests/project/test_vscode.sh:11](../tests/project/test_vscode.sh#L11), the generator precedent and its check.
- [tests/run.sh:223](../tests/run.sh#L223), the `python3` block the table check joins.
- [tests/std/source/text/utf8_test.cove:98](../tests/std/source/text/utf8_test.cove#L98) and
  [docs/std/bench.md](../docs/std/bench.md), the `[[bench]]` precedent.
- [docs/std/README.md](../docs/std/README.md), Rules for every module, for doc comments and names.

---

## Non-Goals

- **A format-string engine** (`printf`-like, `{}` placeholders). The roadmap row asks for numbers into a buffer.
- **Precision and fixed-digit forms** (`%.2f`, `%e` with a precision, hexadecimal floats). These need Żmij's
  big-integer path. A later plan can add them.
- **`long double`, `uint128_t`, other bases and digit grouping.**
- **SIMD.** The SIMD pass lists `std::fmt` as low value, and the SSE and Neon paths of `zmij.c` are left out.
- **Number parsing.** It is the next plan. The decision _What the parsing plan shares_ is its starting point.
- **`test::equal` printing non-built-in values through `std::fmt`.** `std::test` is unchanged.
- **The opt-in checks in CI or in `make test`.** They take minutes of every CPU.

---

## Implementation Notes

- **Placement after `std::set`.** As the earlier tier 1 plans did, `std::fmt` follows `std::set` in the index, `nav`, README, tour, rationale, From C, NOTES.md, ROADMAP.md and the ssot index, rather than after `std::text` and the `std::io` line as `## Documentation Impact` and step 10 say. The tour gets a bullet and its closing list names the module, as each earlier plan's did, though `## Documentation Impact` lists no tour change. ROADMAP.md's row says formatting is in place (`plans/implemented/std-fmt.md`), as `std::map`'s row does, rather than "planned".
- **Żmij's constants are local values, not enumerators (pending the user's review).** `## Internal Structure` says the constants of Żmij's `static_data` become enum constants of `std::fmt`, but an enumerator of a module is a public name (`fmt::BIASED_HALF`), and `## Public API` lists only `BUFFER_SIZE`. The threshold, the biased half, `max_digits10`, the BCD size and `to_bcd8`'s multipliers are written where they are used, each with its comment, as Żmij writes its `log10_2_sig` and the like.
- **Two helpers the port map does not name.** A Cove destructuring declares new names and a multi-value call cannot be an operand of `?:` (`.agents/ssot/multiple-return-values.md`), so `do_write`'s choice between `to_decimal_double` and `to_decimal_float`, and its subnormal branch, which reassigns the four results, are `to_decimal_of` and `to_decimal`, each returning the four values; `write_shortest` calls `to_decimal` once. The special values are tested first, by the exponent field, which is `do_write`'s `is_normal` test split in two.
- **`lay_out` takes no `negative`.** `write_shortest` writes the sign once, as `do_write` does, before the special values as well as the digits, so `lay_out(out, digits, n, exp10, fixed_limit)` lays out only the digits.
- **The digits buffer ends in `'0'`s.** `significant_digits` stores the zeros word at `digits + 8` and `digits + 16` before the BCD bytes and masks the last digit by `has_last_digit`, so every byte after the `n` significant digits up to `digits[23]` is `'0'`. Every copy `lay_out` makes then reads defined bytes, and the integer form (`100`) is one 16-byte copy with no zero fill. The form with a point inside the digits moves the digits after the point with one `memmove` of their length, since a fixed 16-byte move would reach past `out[31]` when `E` is 15. `to_digits_double`'s skip of the second `to_bcd8` when the low eight digits are 0 is left out: the length is the same either way.
- **Where the licence notice sits (pending the user's review).** The plan says no third-party code was in std yet, but `lib/std/hash.cove` holds the rapidhash port (from `std-hash`, earlier in this series), with its MIT notice directly above the ported code. `lib/std/fmt.cove` follows the plan instead: the Żmij notice right after the three-line header, its first line saying it covers the float conversion below, above the integer code that is Cove's own.
- **The test helpers.** `is_shortest(x, bits, is_float, text)` serves both types, `x` holding the float's or double's exact value; the sign is read from `bits`. The random doubles are `random_bits(i)`, splitmix64's `i`-th output from a fixed seed, so the 65,536 of `double_sample_is_shortest` are the first of `check_random_doubles` and each worker computes its own slice. `check_in_workers(count, bits_of, check)` prints the bits of a worker's first ten failing values, and a failed `fork` stops the test with `test::require`.
- **Test-first.** The integer test failed on the missing module, then passed with the integer functions. The float tests were written before the float code, and first ran with it: a sign test of the oracle's own (`text[0] != sign[0]`, wrong for positive values) failed every float check until it compared the two minus signs. `appends_to_a_string` failed on the missing `append_*` functions. Mutated copies failed as they should: a `write_shortest` that always kept the last digit failed the documented and sampled tests of both types, and a biased half of 0.75 instead of 0.5 in `to_decimal_double` failed the documented doubles and `double_sample_is_shortest` (check 3, closeness) and passed the float tests, whose path does not use it. With that mutation and `check_random_doubles` cut to 2^16 values, the workers printed failing bits and the benchmark failed.
- **Opt-in runs.** Run once, alone, with about 11.7 GB available and nothing else running: `cove test --bench --filter fmt_test::check_` in `tests/std` passed, `check_every_float` in 161 s and `check_random_doubles` in 80 s on 24 CPUs (81 minutes of CPU in all). `cove test --bench --filter against_snprintf` printed 5.08 ns for `format_int` against 27.07 for `%lld`, and 16.53 ns for `format_double` against 323.68 for `%.17g`; the page shows these lines.
- **The cost table.** `## Public API` gives `format_double` two 64×64→128-bit multiplies; the digit after them takes a third, by 10 (`mul_add_high`), and the page says so. `format_float` takes one against the table and a 64-bit multiply by 10. A subnormal costs one multiply by 10 per digit it lacks, rather than "up to 16".
- **Size.** `lib/std/fmt.cove` has 279 code lines (budget 340) and 504 in all (600); `tools/fmt/gen_pow10.py` 45 (45) and 70 (80); `tests/run.sh` gains 5 code lines (6) and 8 in all (9); the generated `lib/std/fmt/pow10.cove` has 643 lines; the test file 558. `src/`, `docs/spec.md` and `ARCHITECTURE.md` are unchanged.
- **Audit round 1, the layout's coverage.** `is_shortest` checked a text's value, not its form, and dropped trailing zeros before its shortest check, so it would have passed `0.50`, `100.0` or a wrong form at any bound; the layout rested on the documented rows, which held no negative scientific value, no float at `E = -4` and no point after 16 digits. Invariant restored: every text the tests check, sampled or opt-in, is compared byte for byte with the layout of its own significant digits by the rules of _The text of a float_. `is_shortest` now builds that text with `snprintf` in `lay_out_expected`, an implementation of the rules independent of `lay_out`, and compares it with the output. Mutated copies that a value-only oracle passes now fail: a trailing `'0'` after the point form failed both sample tests, and a float fixed limit of 7 failed the float sample. The rows gained `-2.2250738585072014e-308` (the longest text, 24 bytes, the only one whose null is at `out[24]`, so `stays_in_its_buffer` reaches it), `0.0001234`, `1234567890123456.8` (`E = 15`, a point after 16 digits), `0.0001f`, `1e-05` for `0.00001f`, and `-1234567.8f`. The opt-in check ran once, before this change, as the run rules allow, so the layout comparison over every float has not run; the samples and the rows have.
- **Audit round 1, the longest text.** The plan's Expected Behaviour labels `1.7976931348623157e+308` "24 bytes"; it is 23, and only a negative value with 17 digits and a three-digit exponent reaches 24. The page's table now shows `-2.2250738585072014e-308` as the longest text.
- **Audit round 1, the digit buffer.** For a float, `significant_digits` stored the zeros word only at `digits + 8`, so `digits[16..23]` were never written, while its doc comment and this note said every byte after the digits up to `digits[23]` is `'0'`, and `lay_out`'s fixed copies carried those indeterminate bytes into `out` after the null. Invariant restored: every byte of `digits` after the `n` significant digits is `'0'`, which `lay_out`'s copies rely on. A second store at `digits + 16` makes it hold for both types; `lay_out` reads its `digits` through `digits[16]`, the caller's `digits[17]` when the leading `'0'` is skipped, which its doc comment now says.
- **Audit round 1, the generator's budget.** It had 48 code lines against the hard 45, and this note said fewer would cost a docstring. A non-negative power's significand is now one exact expression, `(10**k << 128) >> (10**k).bit_length()`, and the module docstring drops its second paragraph, which the function's docstring and `tests/run.sh` say; 45 lines, with the same output byte for byte.
- **Audit round 1, advisory fixes made (pending the user's review).** Each small: `write_exponent`'s doc comment ends "Ported from Żmij's write_exp."; code names in doc comments are in backticks; `tests/run.sh` sends the generator's errors to the failure report too, not only `cmp`'s; the page's two long lines are wrapped; From C's row says the buffer is a `char buf[fmt::BUFFER_SIZE]`; the page says a `cove test --bench` without a filter in `tests/std` runs the opt-in checks; `BUFFER_SIZE`'s comment, the page and the ssot file no longer give fixed-size copies as the reason for 32 bytes, since today's copies stay below `out[24]`, but keep the plan's contract, the bytes up to `out[31]` free to change. Left as is: the notice's place (above), and `write_shortest`'s reliance on clang inlining it for its `bits` branches, which the measured 16.5 ns shows it does.
- **Audit round 2.** `lay_out`'s rewritten doc comment named `digits[17]` as the last byte a copy reads; in `lay_out`'s own frame it is `digits[16]`, the caller's `digits[17]` when `start` is 1. Invariant restored: the buffer comments state exactly the bytes the copies read. Advisory, done: the ssot file lists the layout comparison among the oracle's checks, and the page's cost table says copies of at most 17 bytes, the largest copy, rather than 24.
- **Audit round 3 (final), fixes made.** CI's container test stage runs `tests/run.sh` with `python3` but held neither `tools/fmt/gen_pow10.py` nor `lib/std/fmt/pow10.cove`, so the table check would have failed every CI run; the plan's file table left out `Dockerfile` and `.dockerignore`, which the grammar check's precedent shows (the stage copies `src/lex/lexer.cpp` and `tools/vscode` for it). Invariant restored: the test stage holds every file `tests/run.sh` reads. `.dockerignore` lets `tools/fmt/` in, the stage copies it and `lib/std/fmt/pow10.cove`, and the stage's comment and CLAUDE.md's Dockerfile bullet name the check; the image was not built here. The page said `Error` is passed on unqualified; a passed-on Cove declaration is reached only as `fmt::Error` (spec 2.2), as `docs/std/io.md` says, and the page now does. Advisory, done: the ssot file records the user's rapidhash decision as what it was, that a port with its notice is acceptable, and the notice's place stays a plan choice; the float bound is credited to {fmt} alone, Python's `repr` having no float; `to_bcd8`'s doc comment says bytes holding 0 to 9; `check_in_workers` stops with `test::require` when `sysconf` cannot count the CPUs. Left as is: the lane masks of `to_bcd8` keep Żmij's form under the step comment; the opt-in check was not run again after round 1's layout comparison, as the run rules allow one run; the cap of three rounds was reached, so these fixes had no further review round.
- **Verification run.** `make` (debug_checked, clang-tidy gate) passed, and `make test` through the guarded wrapper ran 525 cases, all passed, before the audit and again at the final tree after its fixes: `tests/std` in its three builds with equal counts, the page's whole-file block with the strict C flags, the table check, `mkdocs build --strict` and `test_vscode.sh`'s doc-comment check among them. NOTES.md's count of cases is now 525.

## Notes

[^why-zmij]: Żmij (Victor Zverovich, 2025–2026) began as a Schubfach port and now uses the yy algorithm from yyjson's
    `yy_double.c` (MIT). That means one multiply by a power of ten per conversion where Schubfach needs two or three,
    and the half-ulp band comes from the same product. Its author reports it 68% faster than Dragonbox and twice his
    own Schubfach on dtoa-benchmark, and it is formally verified in Lean (README at `e7cb9e1`).
    It is what the roadmap row asks for: a Schubfach core with Żmij's and yyjson's speed-ups.
    Re-deriving the core from the papers was rejected. The exhaustive check covers floats only, and doubles would
    rest on an unproven derivation. Porting Dragonbox (Apache-2.0 WITH LLVM-exception, Boost) was also rejected: it
    is the slower, larger algorithm the row wants overtaken, and its exhaustive float check and proof do not carry
    over to a port with Żmij's speed-ups.

[^licence]: Licences, checked on 2026-12-04:
    - `zmij.c`'s header says "Distributed under the MIT license (see LICENSE) or alternatively the Boost Software
      License, Version 1.0".
    - yyjson is MIT; Żmij credits its ideas, and no yyjson code is ported.
    - Dragonbox is Apache-2.0 WITH LLVM-exception or Boost.
    - Giulietti's original Schubfach repository was not reachable (its old GitHub URL returns 404). OpenJDK's copy is
      GPL-2.0 with the Classpath exception, so nothing is taken from either. The Schubfach in Drachennest (Bolz) is
      Boost.

    Boost is chosen over MIT because it asks for its notice only in copies of the source: "unless such copies or
    derivative works are solely in the form of machine-executable object code". So a Cove user's executable carries
    no notice, as the LLVM exception gives for Cove's own code. MIT would ask for the notice in every program that
    links the code. Putting the notice in the ported file keeps it with the code wherever `lib/std` is copied,
    installed included (`make install` copies `lib/` whole).

[^probe]: A probe file built with `cove run` on 2026-12-04 checked these:
    - a module-level `const` array of a two-word struct;
    - `(uint128_t)x * y >> 64`;
    - `__builtin_clzll` and `__builtin_bswap64`;
    - `static_assert(__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__)`;
    - `memcpy` from a `double`.

    Static functions returning several values are allowed at file scope (`.agents/ssot/multiple-return-values.md`).
    Nothing the design needs is missing from the language. The one limit, no 128-bit literals (spec 7.10), is met by
    storing the table as two `uint64_t` words.

[^layout]: A table in `lib/std/fmt.cove` itself was rejected. The freshness check compares the generator's whole
    output with a file, which only works when the generated text is a file of its own. Splitting the integer and
    float functions into submodules was rejected too. Release builds use link-time optimization by default, which
    drops the unused table and functions, and a program that imports `std::fmt` should get every number function.

[^no-capacity]: The largest texts are a double in scientific form (sign, 17 digits, point, `e`, sign, three digits:
    24 bytes, for example `-2.2250738585072014e-308`) and a 20-digit integer. `BUFFER_SIZE` is 32, not 25, so that the
    float functions can copy their digits with fixed-size `memcpy`, which clang emits as a few moves, rather than
    variable-length copies. Żmij's buffer contract makes the same trade. A `(char *, size_t capacity)` form would
    either check (a compare per call that no caller with a `BUFFER_SIZE` array needs) or trust the capacity, which
    says nothing more than `BUFFER_SIZE`.

[^append-shape]: The appends go through a local buffer and `String::append`, not straight into the string's bytes
    after a `reserve`. `reserve(n)` allocates exactly `n + 1` bytes, so appending numbers one by one would grow the
    string by a few bytes each time and copy it each time. `append` doubles. The extra copy is at most 24 bytes.
    The appends are free functions taking `String *`, not methods. An impl on `String` in `std::fmt` would put four
    method names on `String` in every program that holds `std::fmt` (spec 3.2), from a module that does not own the
    type.

[^layout-rule]: {fmt}'s `{}` switches to scientific form when the exponent is below -4 or at least 16, or at least
    `digits10 + 2 = 8` for float. Python's `repr` for doubles uses the same bounds, and 2^53 (9.007e15) and 2^24
    (1.68e7) both fall below them. Żmij's own layout uses 7 for float. This layout is written new, so it takes
    {fmt}'s bound, under which `16777216` stays an integer. Rejected:
    - JavaScript's bounds (fixed up to 1e21, so `100000000000000000000`) and Rust's `Display` (never scientific, so
      1e300 is 301 characters): long texts with nothing gained;
    - always scientific: `1e+00` for one;
    - Python's `100.0`: it marks a float for a reader, at a byte's cost, and a caller who needs a C or Cove float
      literal can test for `.` and `e`;
    - Rust's `1e16` exponent without a sign: C's `%e` form, `e+16`, is what C programmers read and what `strtod`
      and every JSON parser accept.

[^int-method]: jeaiii's itoa peels digit pairs off the top with magic multipliers and is faster on 64-bit values, but
    it is a branch tree per length, several times the code. The roadmap names both methods, and {fmt}'s fits the
    budget. The digit-count formula is Kendall Willets's and Lemire's, also in Hacker's Delight.

[^table-range]: Żmij's comment at `zmij.c:609–611`: "The shortest path only reaches 10\*\*-293 to 10\*\*324". Żmij's
    table runs from -307 to 341 for its precision paths, which this plan leaves out. The float path uses only the
    `hi` word of entries between about -32 and 44.

[^exp-shifts]: Checked on 2026-12-04. Every one of the 2,048 entries of Żmij's `exp_shifts` equals
    `exp_shift(bin_exp, floor_log10_pow2(bin_exp, true) + 1) + 6` with `bin_exp = max(raw_exp, 1) - 1075`. The float
    path indexes the same table with its own `bin_exp + 1075`, so the same formula serves it. Keeping the table
    would save two multiplies per conversion at the cost of 2 KB and a second generated table, and the benchmark can
    show whether that pays.

[^oracle]: glibc's `printf` expands a double exactly and rounds half to even. Its `strtod` and `strtof` round
    correctly. A test using them is exact on glibc, the C library of Cove's Linux targets. With another C library
    the checks are as exact as its conversions, which goes into the known gaps.
    Comparing with a second implementation, as Żmij's `float-check.cc` compares with Dragonbox, was rejected: std
    has none, and porting one would double the code under test. The neighbour argument of check 2 is exact because
    the values that round to `x` form an interval that holds both `x` and the text's value. Check 3 covers the
    interval around a power of two, which is lopsided, where the correctly rounded n-digit decimal can fall outside
    while the other neighbour reads back.

[^bench-check]: Measured on 2026-12-04 with a C loop of one `snprintf("%.*e")` and three `strtof` calls per float:
    408 ns per float at `-O2` on this machine, so about 4.3 × 10^9 × 0.41 µs ≈ 29 minutes on one CPU. `nproc` is 24
    here.
    Folding the check into `make test` was rejected: the rule that every run of `tests/std` runs as many tests as
    the debug run (`tests/run.sh:144`) forbids a test that skips unless asked. A separate script was rejected too:
    it would be a new kind of test entry point, while a `[[bench]]` is already opt-in, compiled by every
    `cove test`, run in release with no time limit, and judged.
    Forking costs about fifteen lines of test code, and the runner already counts checks from every process of a
    test. A worker killed by a signal records nothing after its death, so the parent checks each worker's exit
    status, which says whether the worker reached its end.

[^parse-table]: fast_float's generator stores `5^q` truncated for `q >= 0`, and `floor(2^b / 5^-q) + 1`, truncated
    to 128 bits, for `q < 0`. That rounds negative powers up, and its error analysis assumes so. Żmij's table rounds
    every power down. Whether Eisel–Lemire's bounds hold with values rounded down is the parsing plan's question;
    this plan does not claim it.
