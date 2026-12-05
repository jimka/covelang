---
depends-on: [std-fmt, std-simdutf]
---

# std::fmt number parsing: integers and correctly rounded floats from a Str — Implementation Plan

## Overview

This plan adds the parsing half of `std::fmt`, the tier 1 row of [ROADMAP.md:36](../ROADMAP.md#L36) ("Number
parsing that returns a value and an error, after fast_float (Eisel–Lemire)") and the item std::string's row leaves for
later ([ROADMAP.md:33](../ROADMAP.md#L33)). Four functions read a whole `Str` and return a value, then an `Error`:

- `parse_int` and `parse_uint` read 64-bit integers in a base from 2 to 36;
- `parse_double` and `parse_float` read decimal floats, correctly rounded, half to even.

The float core is a port of fast_float's Eisel–Lemire conversion and its number scanner. The rare inputs that
Eisel–Lemire cannot decide go to a new exact path, an integer division of big numbers. Correctness then rests on
three things: a published proof for Eisel–Lemire, exact arithmetic for the other path, and tests against glibc's
`strtod` and `strtof`.[^correctness]

The work goes into `lib/std/fmt.cove`, written by [plans/std-fmt.md](std-fmt.md), which must be implemented first.
That plan's table of powers of ten, `std::fmt::pow10`, grows from 618 to 667 entries and serves both directions
(decision _One table of powers for both directions_). Two codes join [std::error](../lib/std/error.cove#L29):
`INVALID_NUMBER = 6` and `OUT_OF_RANGE = 7`, after the simdutf plan's `INVALID_ENCODING = 4` and
`INVALID_BASE64 = 5`. That plan must land first too, since std's codes have no gaps (decision _Errors_). The tests
join `tests/std/source/fmt_test.cove`. No compiler source changes: every feature the code needs works in Cove
today.[^probe]

**Budget.** These are hard limits. Code lines are counted by the formula in `## Verification`, which counts lines
holding only a brace.

| File | Code lines added | Total lines added |
| --- | --- | --- |
| `lib/std/fmt.cove` | 385 | 680, with the notice's new lines and the doc comments |
| `lib/std/error.cove` | 4 | 4 |
| `tools/fmt/gen_pow10.py` | 3 | 5 |
| `lib/std/fmt/pow10.cove`, generated | not counted | 49 table rows, 784 bytes of data |

A Cove prototype of the design is 369 code lines for the same functions.[^prototype] The tests (about 400 lines) and
the documents are not budgeted.

---

## Architecture Decisions

### Port fast_float's conversion core; write the exact path new

Port these parts of [fast_float](https://github.com/fastfloat/fast_float) at commit
`7b546290044a3ad1f44ca7a36f42356048cc4f57` (2026-12-01), exactly, constants included:

- `compute_float` and `compute_product_approximation`, the Eisel–Lemire conversion, with `detail::power`;
- `parse_number_string_impl`, the scanner, for the plain decimal grammar only;
- the SWAR helpers `read8_to_u64`, `is_made_of_eight_digits_fast` and `parse_eight_digits_unrolled`, and the
  eight-digit loop of `loop_parse_if_eight_digits`;
- the flow of `from_chars_advanced(pns, value)` and `to_float`.

SWAR ("SIMD within a register") means treating eight bytes in one `uint64_t` as eight lanes; it is portable integer
code, not vector code. `## Internal Structure` maps each part to its Cove name. Leave out the Clinger fast path
(decision _No Clinger fast path_), `digit_comparison.h` and `bigint.h` (replaced by the exact path below), the SIMD
readers, the four-digit step, every format option (JSON, JavaScript, Fortran, a leading `+`, another decimal point),
the wide character types and `float16_t`.

The precedent is [plans/std-fmt.md](std-fmt.md), _Port Żmij's conversion core; write the rest in std's own style_:
the subtle core is ported, the rest is written new, and the notice sits in the same file. fast_float offers
Apache-2.0, MIT or the Boost Software License 1.0. The port takes Boost, for the reason std-fmt.md takes it for
Żmij: Boost asks for its notice only in copies of the source, not in executables.[^licence]

The notice: std-fmt.md's Żmij notice at the top of `lib/std/fmt.cove` becomes a notice for both ports. After the Żmij
lines and before the licence text, add the fast_float lines: its name and URL, the commit and its date,
`Copyright (c) 2021 The fast_float authors`, and that the port takes the Boost option of fast_float's three. The
sentence that introduces the licence text then covers both ports. The full Boost text stays once. Each ported
function's doc comment ends with `Ported from fast_float's <name>.`

### The API: the whole Str is the number, values then an Error

```cove
(int64_t, Error) parse_int(Str text, int base);
(uint64_t, Error) parse_uint(Str text, int base);
(double, Error) parse_double(Str text);
(float, Error) parse_float(Str text);
```

- **The whole `Str` must be the number.** Anything left over is `INVALID_NUMBER`. The functions do not report how
  much they read.[^whole]
- **A base for integers.** `base` is 2 to 36; digits past 9 are letters in either case. No prefix (`0x`, `0b`, `0`)
  is read: the caller strips it, as the compiler does today
  ([src/sema/types.cpp:390](../src/sema/types.cpp#L390)).[^base]
- **A base outside 2 to 36** fails an `assert` in builds with asserts. Without them, a base below 2 gives
  `INVALID_NUMBER` for every text, and a base above 36 reads the 36 digits in that base. Nothing is undefined.
- **`parse_float` rounds once,** straight to `float`. Rounding to `double` first and then to `float` would round twice
  and be wrong for some inputs: `"7.038531e-26"` becomes `0x1.5c87fap-84` as a float, while the nearest double,
  `0x1.5c87fbp-84`, narrows to `0x1.5c87fcp-84`.
- Strings are passed as `Str`. A literal converts to `Str` at the call (spec 7.7), so `fmt::parse_int("42", 10)` works.
  A `String` passes `s.as_str()`.
- `std::fmt`'s export list grows to `export { size_t, int64_t, uint64_t, Error };`. A std module passes on the types
  its API returns ([.agents/ssot/memory.md](../.agents/ssot/memory.md)), and the parsers return `int64_t` and
  `uint64_t`.

### The grammar accepted

The grammar is minimal: it is C's decimal floating constant without a suffix, plus a leading `-` and every text that
`format_double` and `format_float` write.[^grammar]

```text
integer  = ["-"] digit { digit }                      (digits of the base; "-" for parse_int only)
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

Leading zeros are read (`"007"` is 7, `"0.0010"` is 0.001). An exponent of any length is read; its value stops
growing at 2^59, as fast_float's does, which still sends every such text to zero or infinity.

### Errors: two new codes in STD, after simdutf's

Add to [lib/std/error.cove:30](../lib/std/error.cove#L30), after the simdutf plan's `INVALID_BASE64 = 5`:

- `INVALID_NUMBER = 6`, text `"invalid number"`: the text is not a number of the grammar.
- `OUT_OF_RANGE = 7`, text `"out of range"`: the number is well formed but the type cannot hold it.

The codes are in `STD`, as `OUT_OF_MEMORY` is, rather than `errno`'s `EINVAL` and `ERANGE`.[^codes] They follow
simdutf's two because std's codes are numbered without gaps ([error.cove:29](../lib/std/error.cove#L29)): `message`
indexes a table by code, and a gap would be a null text. So this plan depends on `std-simdutf` as well as on
`std-fmt`.

What each function returns:

| Case | Integers | Floats |
| --- | --- | --- |
| success | the value, `(Error){}` | the value, `(Error){}` |
| not a number (`INVALID_NUMBER`) | 0 | 0.0 |
| too large (`OUT_OF_RANGE`) | 0 | infinity, with the text's sign |
| nonzero but rounds to zero (`OUT_OF_RANGE`) | (cannot happen) | zero, with the text's sign |

`INVALID_NUMBER` wins over `OUT_OF_RANGE`: `"99999999999999999999x"` is `INVALID_NUMBER`. A float's value on
`OUT_OF_RANGE` is what IEEE rounding gives, as `strtod` and fast_float return it. The doc comments say so, as the
error convention allows ([docs/std/error.md](../docs/std/error.md#the-convention), "unless the function's
documentation says otherwise"). A subnormal result is a value, not an error. A text of zeros (`"0e999999"`) is zero
with no error.

### One table of powers for both directions

Eisel–Lemire multiplies by the 128-bit significand of 10^q for q from -342 to 308. fast_float's own table holds
exactly what std-fmt.md's `POW10_SIGNIFICANDS` holds, rounded down, except for the 27 powers 10^-27 to 10^-1. For
those, fast_float rounds up, one more in the low word.[^table-compare] The port therefore reads the shared table and
adds one to the low word when `-27 <= q <= -1`:

```cove
pow10::Significand128 s = pow10_significand((int)q);
uint64_t low_word = s.lo + (q >= -27 && q < 0);    // fast_float's table rounds these 27 powers up
```

That gives fast_float's table entry for every q, so fast_float's error analysis and proof hold unchanged. A
Python model of the port without the `+ 1` gave 88 wrong results in 600,000 inputs; with it, none.[^table-compare]

`tools/fmt/gen_pow10.py` changes in two ways:

- `POW10_MIN` goes from -293 to -342. The table then holds 667 entries, from 10^-342 to 10^324, 10,672 bytes.
- It asserts that no low word of 10^-27 to 10^-1 is `0xffffffffffffffff`, so the added one never carries into the
  high word.

| k | hi | lo in the table | fast_float's lo |
| --- | --- | --- | --- |
| -342 | `0xeef453d6923bd65a` | `0x113faa2906a13b3f` | the same |
| -28 | `0xfd87b5f28300ca0d` | `0x8bca9d6e188853fc` | the same |
| -27 | `0x9e74d1b791e07e48` | `0x775ea264cf55347d` | `…347e` |
| -1 | `0xcccccccccccccccc` | `0xcccccccccccccccc` | `…cccd` |
| 0 | `0x8000000000000000` | `0x0000000000000000` | the same |
| 308 | `0x8e679c2f5e44ff8f` | `0x570f09eaa7ea7648` | the same |

### No Clinger fast path

fast_float first tries Clinger's fast path: when the significand fits 53 bits and the exponent is within ±22, one
floating-point multiply or divide gives the answer. The port leaves it out, and every input goes through
Eisel–Lemire. Eisel–Lemire is correct for these inputs too. It uses only integer arithmetic, so the result does not
depend on the floating-point rounding mode a program may set with `fesetround`. No probe of the mode is needed, and
the probe, the branch and a table of 23 doubles go away.[^clinger] The prototype parses 17-digit texts in about 13 ns against
glibc `strtod`'s 61 ns.[^prototype]

### The exact path: an integer division of big numbers

When the text has more than 19 significant digits, the scanner keeps the first 19 as `w`, and the true value lies
between `w × 10^q` and `(w + 1) × 10^q`. As fast_float does, the parser rounds both. When they agree, that is the
answer. When they differ, it calls `exact_bits`, which computes the correctly rounded value with no approximation:

1. Read the text's significant digits into a big integer `S`: at most 769 of them for a double, 114 for a float. Note
   whether any digit after them is not `0` (`truncated`).
2. Write the value as a fraction `N / D`. With `p` the power of ten of the last digit read, `N = S × 10^p` and
   `D = 1` when `p >= 0`. Otherwise `N = S` and `D = 10^-p`.
3. Scale by a power of two so that the quotient has 54 bits for a double, 25 for a float: the significand and one
   more, the guard bit. In the subnormal range, scale less, so that the guard bit weighs half the smallest
   subnormal.
4. Divide by shift and subtract, one quotient bit per step.
5. Round half to even. The sticky flag is "the remainder is not 0, or `truncated`".
6. Assemble the bits. A carry out of the significand moves to the next binade. An exponent past the largest gives
   infinity.

The big integers are 64 limbs of 64 bits on the stack, 1 KB for the two. The largest operand any input reaches is
below 3,750 bits.[^big-size] `exact_bits` is `[[gnu::cold, gnu::noinline]]`, as
[lib/std/test.cove:107](../lib/std/test.cove#L107)'s cold path is, so its frame stays off the fast path.

The 769-digit cut is exact. A point halfway between two doubles has at most 768 significant digits (113 for
floats), so every halfway point near the value lies on the grid of the 769th digit, and the dropped digits cannot
cross one.[^cut] This path is new code under Cove's licence.[^exact-path]

### One constant table per float type

The constants the double and float paths differ in live in a `static const FloatFormat`, one for each type, passed by
pointer. Each value is fast_float's `binary_format<T>` value. The functions are static, and clang folds the constants
where it inlines them. This differs from std-fmt.md's `write_shortest`, which takes `int bits` and derives four
constants. Parsing needs nine, and a struct names each one where it is defined.

| Field | `DOUBLE_FORMAT` | `FLOAT_FORMAT` | fast_float's name |
| --- | --- | --- | --- |
| `mantissa_bits` | 52 | 23 | `mantissa_explicit_bits` |
| `minimum_exponent` | -1023 | -127 | `minimum_exponent` |
| `infinite_power` | `0x7FF` | `0xFF` | `infinite_power` |
| `sign_index` | 63 | 31 | `sign_index` |
| `smallest_power_of_ten` | -342 | -64 | `smallest_power_of_ten` |
| `largest_power_of_ten` | 308 | 38 | `largest_power_of_ten` |
| `min_round_to_even` | -4 | -17 | `min_exponent_round_to_even` |
| `max_round_to_even` | 23 | 10 | `max_exponent_round_to_even` |
| `max_digits` | 769 | 114 | `max_digits` |

### Checking: glibc as the oracle, samples in `make test`, the whole float range opt-in

Every float test compares bits with glibc's `strtod` or `strtof`, which round correctly. This is the oracle of
std-fmt.md's checks.[^oracle] `make test` runs, in all three runs of `tests/std`:

- the tables of `## Expected Behaviour`;
- a corpus of hard cases taken from fast_float's `tests/basictest.cpp` and Rust's
  `library/coretests/tests/num/dec2flt/mod.rs` (listed in `## Expected Behaviour`);
- 4,096 rounds of generated texts, each round giving: a random double as `%.17g` and `%.25e`; the exact halfway point
  between that double and the next, as `%.800Le` of a `long double`, and the same text with a `1` appended to its
  digits; the halfway point between a random float and the next, as `%.120e`; and a random string of 1 to 25 digits
  with an exponent from -360 to 339;
- the same texts through the exact path alone, a white-box test that calls the statics `fmt::scan_decimal` and
  `fmt::exact_bits` ([.agents/ssot/tests.md](../.agents/ssot/tests.md): every static is reachable from test files);
- the round trip `parse_double(format_double(x)) == x` on std-fmt.md's double sample, and the same for floats.

Opt-in: std-fmt.md's `check_every_float` and `check_random_doubles` also check that each formatted value parses back
to the same bits. So all 2^32 floats are checked in both directions.

---

## Public API

Added to `lib/std/fmt.cove` (`std::fmt`). The import and export lines show only what changes.

```cove
import std::libc::stdint { int32_t, int64_t, uint64_t, uint32_t, INT64_MAX, UINT64_MAX };
import std::libc::assert;
import std::text::ascii;
export { size_t, int64_t, uint64_t, Error };

/**
 * The integer that all of text spells in base, 2 to 36: an optional `-`, then digits, the letters in either case.
 * INVALID_NUMBER for any other text, OUT_OF_RANGE for a number outside int64_t; the value is 0 on failure.
 */
(int64_t, Error) parse_int(Str text, int base);

/** As parse_int for uint64_t, with no sign. */
(uint64_t, Error) parse_uint(Str text, int base);

/**
 * The double nearest the decimal number all of text spells, half to even (the grammar on the docs page).
 * INVALID_NUMBER and 0 for any other text; OUT_OF_RANGE with infinity, or with zero, when the number rounds to one
 * of them though it is not 0; both with the text's sign.
 */
(double, Error) parse_double(Str text);

/** As parse_double for float, rounded once, straight to float. */
(float, Error) parse_float(Str text);
```

```cove
// lib/std/error.cove, after simdutf's INVALID_BASE64 = 5
    INVALID_NUMBER = 6,    // a text that is not a number
    OUT_OF_RANGE = 7,      // a number the type cannot hold
```

What each function costs (it goes on the docs page as a table, beside std-fmt.md's):

| Function | Cost |
| --- | --- |
| `parse_uint` | one pass; per digit a digit test and a 64×64→128 multiply-add; no allocation or locale; the base `assert` in builds with asserts |
| `parse_int` | `parse_uint`'s, plus a sign test |
| `parse_double` | one pass over the text, eight digits per step after the point (SWAR: a test and three multiplies); one 64×64→128 multiply against the table, a second when the first's low bits are all ones; no allocation, locale or floating-point instruction. More than 19 significant digits: a second Eisel–Lemire. When the two differ, the exact path: 1 KB of stack and big-integer arithmetic over at most 769 digits, about 2.5 µs for 781-digit texts, where glibc `strtod` takes 0.6 µs |
| `parse_float` | as `parse_double`, with at most 114 digits on the exact path |
| importing `std::fmt` | the table grows by 784 bytes, to 10,672 |

---

## Internal Structure

Port map. Line numbers are those of fast_float at `7b54629`. All Cove functions are `static` in `lib/std/fmt.cove`,
`static inline` where marked. Write `uint128_t` where fast_float calls `full_multiplication`, `__builtin_clzll` where
it calls `leading_zeroes`, and `memcpy` where it reads bytes or bit-casts.

| fast_float | Lines | Cove | Note |
| --- | --- | --- | --- |
| `read8_to_u64`, char | `ascii_number.h` 57–75 | inline `uint64_t read_eight(const char *p)` | `memcpy`; little-endian, which std-fmt.md's `static_assert` already requires |
| `is_made_of_eight_digits_fast` | `ascii_number.h` 183–188 | inline `bool is_eight_digits(uint64_t v)` | |
| `parse_eight_digits_unrolled(uint64_t)` | `ascii_number.h` 148–158 | inline `uint32_t parse_eight_digits(uint64_t v)` | keep its `credit @aqrit` comment |
| `loop_parse_if_eight_digits`, its `while` loop | `ascii_number.h` 280–286 | inside `scan_decimal` | the four-digit step after it is left out |
| `parse_number_string_impl` | `ascii_number.h` 443–713 | `(DecimalText, bool) scan_decimal(Str text)` | the general format only; the integer part's unrolled loop is a plain loop |
| its `digit_count > 19` block | `ascii_number.h` 664–709 | `void truncate_mantissa(DecimalText *d)` | reads through `digit_at`, below |
| `detail::power` | `decimal_to_binary.h` 71–73 | inline `int32_t power(int32_t q)` | the biased form, as written |
| `compute_product_approximation` | `decimal_to_binary.h` 20–47 | inline `(uint64_t, uint64_t) product_approximation(int64_t q, uint64_t w, int precision_bits)` | the `+ 1` of _One table_; returns high, low |
| `compute_float` | `decimal_to_binary.h` 107–240 | `(uint64_t, int32_t) eisel_lemire(int64_t q, uint64_t w, const FloatFormat *f)` | returns mantissa, power2; the `subnormal_ties_possible` branch is left out (`float16_t` only) |
| `from_chars_advanced(pns, value)` | `parse_number.h` 488–525 | `(uint64_t, Error) parse_bits(Str text, const FloatFormat *f)` | no Clinger; `exact_bits` for `compute_error` and `digit_comp`; `inf` and `nan` |
| `to_float` | `float_common.h` 1263–1277 | inside `parse_bits` | `mantissa \| power2 << mantissa_bits \| sign` |
| `binary_format<double>`, `<float>` | `float_common.h` 765–857, 1202–1225 | `DOUBLE_FORMAT`, `FLOAT_FORMAT` | the table of _One constant table_ |

New code, under Cove's licence:

| Cove | What it does |
| --- | --- |
| inline `uint32_t digit_value(char c)` | `c`'s value as a digit of a base up to 36, or 36 for no digit |
| `(uint64_t, Error) parse_digits(Str text, uint32_t base, uint64_t limit)` | the integers' loop: `next = (uint128_t)value * base + digit`; `over |= next > limit`; a non-digit returns `INVALID_NUMBER` at once, so it wins over a range error; an empty text is `INVALID_NUMBER` |
| `parse_uint`, `parse_int` | `parse_int` skips a `-` and passes the limit `INT64_MAX + negative`; it returns `-(int64_t)(magnitude - 1) - 1` for a negative magnitude, so `INT64_MIN` needs no out-of-range conversion |
| inline `char digit_at(const DecimalText *d, size_t i)` | digit `i` of the integer digits followed by the fraction digits |
| `struct Big`, `big_trim`, `big_mul_add`, `big_mul_pow10`, `big_shift_left`, `big_at_least`, `big_subtract`, `big_bit_length` | natural numbers in `uint64_t limbs[BIG_LIMBS]` and `size_t len`, least significant limb first, the top limb never 0 |
| `(size_t, bool) read_digits(Big *n, const DecimalText *d, size_t max_digits)` | step 1 of the exact path; returns how many characters of `digit_at` it read, leading zeros included, and `truncated` |
| `uint64_t round_quotient(Big *n, Big *den, bool truncated, const FloatFormat *f)` | steps 3 to 6 |
| `[[gnu::cold, gnu::noinline]] uint64_t exact_bits(const DecimalText *d, const FloatFormat *f)` | steps 1 and 2, then `round_quotient`; the bits without the sign |
| `parse_double`, `parse_float` | `parse_bits`, then `memcpy` of the bits into the value |

`BIG_LIMBS` is 64. `big_mul_add` and `big_shift_left` `assert` that the result fits, in builds with asserts.

The scanner's record:

```cove
/** A decimal as scan_decimal reads it; while !many_digits, its value is mantissa × 10^exponent. */
struct DecimalText {
    uint64_t mantissa;     // the significand's digits, at most its first 19 significant ones
    int64_t exponent;      // the power of ten of mantissa's last digit
    int64_t exp_number;    // the exponent written after `e`, 0 without one
    Str integer;           // the digits before the point
    Str fraction;          // the digits after it
    bool negative;         // the text starts with `-`
    bool many_digits;      // more than 19 significant digits, so mantissa is truncated
}
```

`truncate_mantissa` and `exact_bits` share one formula. Let `i` be the number of characters of `digit_at` read,
leading zeros included. The last digit read then has the power of ten `exp_number + integer.len - i`.

| Text | `integer`, `fraction` | `i` | power of the last digit read |
| --- | --- | --- | --- |
| `"12.5e3"`, all 3 read | `"12"`, `"5"` | 3 | 3 + 2 - 3 = 2: 125 × 10^2 |
| `"0.00123"`, all read | `"0"`, `"00123"` | 6 | 0 + 1 - 6 = -5: 123 × 10^-5 |

`parse_bits`:

```cove
// 1. d, valid = scan_decimal(text); sign = d.negative << f.sign_index.
// 2. !valid: the rest after the sign equals "inf" or "nan": infinity, or infinity with the top mantissa bit (a quiet
//    NaN), with the sign; else 0 and INVALID_NUMBER.
// 3. mantissa, power2 = eisel_lemire(d.exponent, d.mantissa, f); bits = mantissa | power2 << f.mantissa_bits.
// 4. d.many_digits and eisel_lemire(d.exponent, d.mantissa + 1, f) differs: bits = exact_bits(&d, f).
// 5. OUT_OF_RANGE when bits is infinity, or bits is 0 and d.mantissa is not; return sign | bits.
```

`round_quotient` works with `P = mantissa_bits + 1` (53 or 24) and `E_MIN = minimum_exponent + 1 - mantissa_bits`
(-1074 or -149, the power of two of the smallest subnormal):

```cove
// s: the quotient is floor(N × 2^s / D)
int64_t s = P - (big_bit_length(n) - big_bit_length(den));
big_shift_left(s >= 0 ? n : den, s >= 0 ? s : -s);
big_shift_left(den, P);                       // den is D × 2^P from here on

if (!big_at_least(n, den)) {                  // make the quotient P + 1 bits: 2^P <= q < 2^(P+1)
    big_shift_left(n, 1);
    s++;
}

if (1 - s < E_MIN) {                          // subnormal: the guard bit weighs 2^(E_MIN - 1)
    big_shift_left(den, s - (1 - E_MIN));
    s = 1 - E_MIN;
}

uint64_t q = 0;

for (int64_t i = P; i >= 0; i--) {            // q, one bit per step; n doubles in place of den halving
    if (big_at_least(n, den)) {
        big_subtract(n, den);
        q |= (uint64_t)1 << i;
    }

    big_shift_left(n, 1);
}

// mantissa = q >> 1, guard = q & 1, sticky = n.len != 0 || truncated; round half to even;
// e = 1 - s; a mantissa of 2^P becomes 2^(P-1) with e + 1;
// bits = ((e - E_MIN) << (P - 1)) + mantissa, or infinity's bits when that reaches them.
```

The last line covers normal and subnormal values alike. A normal mantissa holds its hidden bit, which adds one to the
biased exponent `e - E_MIN`. A subnormal one does not, and its `e` is `E_MIN`.

| Value | `q` (P + 1 bits) | Rounding | Bits |
| --- | --- | --- | --- |
| 2^53 + 1 (`"9007199254740993"`) | `2^53 + 1`: mantissa `2^52`, guard 1, remainder 0 | tie, mantissa even: down | `0x4340000000000000`, 2^53 |
| 2^-1075 (752 digits, a tie) | 1: mantissa 0, guard 1, remainder 0 | tie, 0 is even: down | 0, `OUT_OF_RANGE` |
| the same with `000…0001` after its digits | 1, `truncated` | above the tie: up | 1, the smallest subnormal |

---

## Ordered Implementation Steps

1. **The table.** In `tools/fmt/gen_pow10.py`, set `POW10_MIN = -342`. After computing the rows, add
   `assert all(rows[k] & 0xFFFFFFFFFFFFFFFF != 0xFFFFFFFFFFFFFFFF for k in range(-27, 0))`, written over the
   generator's own row structure, with a comment that the parser adds one to these low words. Regenerate with
   `python3 tools/fmt/gen_pow10.py > lib/std/fmt/pow10.cove`. Checks:
    - `grep -c '// 10^' lib/std/fmt/pow10.cove` prints 667;
    - the rows for -342, -28, -27, -1, 0 and 308 of _One table of powers_ appear, with the table's `lo` column;
    - `python3 tools/fmt/gen_pow10.py | cmp - lib/std/fmt/pow10.cove`;
    - `cove test --filter fmt_test` in `tests/std` still passes: the formatter indexes by `k - POW10_MIN`.
2. **The codes.** In `lib/std/error.cove`, add `INVALID_NUMBER = 6` and `OUT_OF_RANGE = 7` after `INVALID_BASE64 = 5`,
   with the comments of `## Public API`, and `[INVALID_NUMBER] = "invalid number"` and
   `[OUT_OF_RANGE] = "out of range"` to `std_messages` after `[INVALID_BASE64]`. In
   `tests/std/source/error_test.cove`, add both texts to `messages_of_std_codes`. In
   `codes_outside_the_table_get_the_generic_text`, change the simdutf plan's code-6 row to code 8,
   `"error 8 in domain 2"`. Check: `cove test --filter error_test` passes.
3. **The notice and the imports.** In `lib/std/fmt.cove`, extend the notice as _Port fast_float's conversion core_
   says, and change the imports and the export list as `## Public API` shows.
4. **Integers.** Write `digit_value`, `parse_digits`, `parse_uint` and `parse_int`, with the doc comments of
   `## Public API`. In `fmt_test.cove`, add `parses_integers` (the integer table of `## Expected Behaviour`),
   `integers_match_strtoll` and `a_base_must_be_2_to_36`. The last one follows
   [mem_test.cove:39](../tests/std/source/mem_test.cove#L39): `test::skip` without debug checks, then
   `test::expect_abort("base >= 2 && base <= 36")`. Check: `cove test --filter fmt_test` passes in debug and
   `--release`.
5. **The scanner.** Write `FloatFormat` with `DOUBLE_FORMAT` and `FLOAT_FORMAT`, `DecimalText`, `read_eight`,
   `is_eight_digits`, `parse_eight_digits`, `digit_at`, `truncate_mantissa` and `scan_decimal`, by the port map. Use
   `ascii::is_digit` for fast_float's `is_integer`. Name the constants fast_float leaves inline: 19
   (`MAX_MANTISSA_DIGITS`, the digits a `uint64_t` always holds) and 2^59 (`EXPONENT_LIMIT`, where the exponent stops
   growing). Check: `cove check` in `tests/std` reports nothing.
6. **Eisel–Lemire.** Write `power`, `product_approximation` and `eisel_lemire`, by the port map.
7. **The exact path.** Write `Big`, its seven functions, `read_digits`, `round_quotient` and `exact_bits`, as
   `## Internal Structure` gives them. Give `BIG_LIMBS = 64` a comment saying why: the largest operand is below 3,750
   bits.
8. **The float functions.** Write `parse_bits`, `parse_double` and `parse_float`.
9. **Tests of floats.** Add these to `fmt_test.cove`, as `## Expected Behaviour` specifies:
    - `parses_documented_doubles` and `parses_documented_floats`;
    - `parses_hard_cases`, the corpus, with a comment naming both sources and fast_float's commit;
    - `rejects_what_is_not_a_number`;
    - `parses_special_values`;
    - `long_inputs_round_exactly`, the 2^-1075 rows, built at run time from `snprintf("%.1100Le", ldexpl(1.0L, -1075))`;
    - `generated_texts_match_strtod` and `exact_path_matches_strtod`, both over one helper that produces round `r`'s
      texts from a fixed-seed generator;
    - `parsing_reverses_formatting`.

    Check: the three runs of `tests/std` pass (debug, `--release`, `--release --cflag -UNDEBUG`), each with the strict
    flags of [tests/run.sh:42](../tests/run.sh#L42).
10. **Opt-in checks and benchmarks.** In `check_every_float` and `check_random_doubles`, after `is_shortest`, check
    that the text parses back to the same bits. For a NaN, check that the result is a NaN with the same sign bit.
    Add two `[[bench]]` functions, both with `bench::compare`:
    - `parse_double_against_strtod`: 1,024 random doubles written by `format_double`, then `parse_double` against
      `strtod`;
    - `parse_int_against_strtoll`: 1,024 integers of mixed lengths against `strtoll(…, 10)`.

    Check: run `cove test --bench --filter fmt_test::check_` and record its time; run
    `cove test --bench --filter against_strto` and record its lines for the docs page.
11. **Decisions.** In `.agents/ssot/std-fmt.md` (created by std-fmt.md), add:
    - the user's decisions with this request: ROADMAP's row, values then an `Error`, the Boost-licensed port with its
      notice, no SIMD, zero cost;
    - this plan's choices: the API and the whole-`Str` rule, the base argument, the grammar, the two codes and the
      values on `OUT_OF_RANGE`, the shared table with its `+ 1`, no Clinger fast path, the exact path and its digit
      cut, `FloatFormat`;
    - the known gaps: a NaN's payload is not read (`nan` is the default quiet NaN); hexadecimal floats are not read;
      the exact path is slower than glibc `strtod` on long texts near a halfway point; the oracle is as exact as the C
      library's conversions.

    Update its line in `.agents/ssot/README.md` to mention parsing. In `.agents/ssot/errors.md`, add one sentence:
    `INVALID_NUMBER` (6) and `OUT_OF_RANGE` (7) in `STD`, from the number-parsing plan, a plan choice.
12. **Docs.** Follow `## Documentation Impact`. Check: `make docs` builds with `--strict`.
13. **The whole suite.** Run `make test` through the memory-guarded wrapper, one heavy run at a time.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `lib/std/fmt.cove` (created by std-fmt.md) |
| Modify | `lib/std/fmt/pow10.cove` (generated) |
| Modify | `tools/fmt/gen_pow10.py` |
| Modify | `lib/std/error.cove` |
| Modify | `tests/std/source/fmt_test.cove` |
| Modify | `tests/std/source/error_test.cove` |
| Modify | `docs/std/fmt.md` |
| Modify | `docs/std/error.md` |
| Modify | `docs/std/README.md` |
| Modify | `docs/rationale.md` |
| Modify | `docs/from-c.md` |
| Modify | `ROADMAP.md` |
| Modify | `.agents/ssot/std-fmt.md` |
| Modify | `.agents/ssot/errors.md` |
| Modify | `.agents/ssot/README.md` |

---

## Expected Behaviour

All of these can be unit-tested in `fmt_test.cove`. The value and the `Error` come back together; "none" means
`(Error){}`.

**Integers** (`parses_integers`):

| Call | Value | Error |
| --- | --- | --- |
| `parse_int("42", 10)` | 42 | none |
| `parse_int("-0", 10)` | 0 | none |
| `parse_int("007", 10)` | 7 | none |
| `parse_int("-9223372036854775808", 10)` | `INT64_MIN` | none |
| `parse_int("9223372036854775807", 10)` | `INT64_MAX` | none |
| `parse_int("9223372036854775808", 10)` | 0 | `OUT_OF_RANGE` |
| `parse_int("-9223372036854775809", 10)` | 0 | `OUT_OF_RANGE` |
| `parse_uint("18446744073709551615", 10)` | `UINT64_MAX` | none |
| `parse_uint("18446744073709551616", 10)` | 0 | `OUT_OF_RANGE` |
| `parse_uint("FFffFFffFFffFFff", 16)` | `UINT64_MAX` | none |
| `parse_uint("101", 2)` | 5 | none |
| `parse_uint("z", 36)` | 35 | none |
| `parse_uint("2", 2)` | 0 | `INVALID_NUMBER` |
| `parse_uint("0x10", 16)` | 0 | `INVALID_NUMBER` |
| `parse_uint("-1", 10)`, `parse_uint("-0", 10)` | 0 | `INVALID_NUMBER` |
| `parse_int("+1", 10)`, `parse_int(" 1", 10)`, `parse_int("1 ", 10)` | 0 | `INVALID_NUMBER` |
| `parse_int("", 10)`, `parse_int("-", 10)` | 0 | `INVALID_NUMBER` |
| `parse_int("99999999999999999999x", 10)` | 0 | `INVALID_NUMBER` |

`integers_match_strtoll`: for each `k` from 0 to 19, `10^k - 1`, `10^k` and `10^k + 1` where they fit, and 4,096
random `int64_t` and `uint64_t` values, written with `snprintf` in decimal and in hexadecimal, parse to the value
`strtoll` or `strtoull` gives.

`a_base_must_be_2_to_36`: with asserts, `parse_uint("1", 1)` aborts printing `base >= 2 && base <= 36`; skipped
without them.

**Doubles** (`parses_documented_doubles`):

| Text | Value | Error |
| --- | --- | --- |
| `"0.1"` | 0.1 | none |
| `"0.30000000000000004"` | `0.1 + 0.2` | none |
| `"-2.5"` | -2.5 | none |
| `".5"`, `"5."` | 0.5, 5 | none |
| `"1E+16"` | 1e16 | none |
| `"9007199254740993"` | 2^53, the tie rounded to even | none |
| `"4.9406564584124654e-324"` | `0x0.0000000000001p-1022` | none |
| `"2.2250738585072014e-308"` | `0x1p-1022` (`DBL_MIN`) | none |
| `"1.7976931348623158e308"` | `DBL_MAX` | none |
| `"1.7976931348623159e308"`, `"1e400"` | infinity | `OUT_OF_RANGE` |
| `"-1e-400"` | -0.0 | `OUT_OF_RANGE` |
| `"2.4703282292062327e-324"` | 0.0 | `OUT_OF_RANGE` |
| `"2.4703282292062328e-324"` | `0x0.0000000000001p-1022` | none |
| `"0e999999"` | 0.0 | none |
| `"-0.0e-400"` | -0.0 | none |

**Floats** (`parses_documented_floats`):

| Text | Value | Error |
| --- | --- | --- |
| `"0.1"` | `0.1f` | none |
| `"7.038531e-26"` | `0x1.5c87fap-84` (rounded once; through `double` it would be `0x1.5c87fcp-84`) | none |
| `"3.4028234666e38"` | `FLT_MAX` | none |
| `"3.4028236e38"` | infinity | `OUT_OF_RANGE` |
| `"1.1754942807573642918e-38"` | `0x1p-126` (`FLT_MIN`) | none |
| `"1.1754942807573642917e-38"` | `0x1.fffffcp-127` | none |
| `"1e-46"` | 0.0 | `OUT_OF_RANGE` |
| `"1.7976931348623158e308"` | infinity | `OUT_OF_RANGE` |

**The hard-case corpus** (`parses_hard_cases`). Each text is checked against `strtod` and `strtof` bit for bit, and
the `Error` against the expected column. "range" means `OUT_OF_RANGE` for that type; every other row has no error.

| Texts | Source | double | float |
| --- | --- | --- | --- |
| `9007199254740993.0`, `1.1754942807573642917e-38`, `1.1754942807573642918e-38`, `1.1754947011469036e-38`, `3.4028234664e38`, `3.4028234665e38`, `3.4028234666e38` | fast_float | | |
| `36893488147419103229.0`, `101e-33`, `1e23`, `2075e23`, `8713e-23`, `1.448997445238699` | Rust | | |
| `1.7976931348623158e308`, `1.7976931348623158079e308`, `1.797693134862315700000000000000001e308`, `2.4703282292062328e-324`, `0.2470328229206232721e-323`, `3e-324`, `-2.2222222222223e-322`, `2.2250738585072013e-308`, `2.2250738585072009e-308`, `0.2225073858507201136e-307`, `0.2225073858507201137e-307`, `3.40282357e38`, `3.4028236e38` | fast_float | | range |
| `123456789.34567e250`, `943794359898089732078308743689303290943794359843568973207830874368930329.`, `91e-324`, `13245643e-320`, `2.22507385851e-308` | Rust | | range |
| `1.8e308`, `2e30000000000000000`, `1.7976931348623159e308`, `1.7976931348623158080e308`, `2.4703282292062327e-324`, `0.2470328229206232720e-323` | fast_float | range | range |
| `1e-325`, `1e-500`, `1.7976931348624e308` | Rust | range | range |

**Not numbers** (`rejects_what_is_not_a_number`): every text in the last four rows of the grammar table, and `"--1"`,
`"1.2.3"` and `"1e5.0"`, give 0 and `INVALID_NUMBER` from all four functions, the integer ones in base 10.

**Special values** (`parses_special_values`), for both types:

| Text | Value |
| --- | --- |
| `"inf"`, `"-inf"` | infinity, minus infinity |
| `"nan"` | a NaN, sign bit clear; its bits are those of `__builtin_nan("")` |
| `"-nan"` | a NaN, sign bit set |
| `"-0"`, `"0"` | -0.0, 0.0 |

**Long inputs** (`long_inputs_round_exactly`). `H` is the 752 significant digits of 2^-1075, half the smallest
subnormal double, without the trailing zeros `%.1100Le` prints:

| Text | double | Error |
| --- | --- | --- |
| `H` written as `d.ddd…e-324` | 0.0, a tie rounded to even | `OUT_OF_RANGE` |
| `H` with 1,000 `0`s and then a `1` after its digits | `0x0.0000000000001p-1022` | none |
| `H` with its last digit lowered by one, then 1,000 `9`s | 0.0 | `OUT_OF_RANGE` |
| `"0."`, 400 `0`s, `"1"` | 0.0 | `OUT_OF_RANGE` |
| `"1"`, 400 `0`s | infinity | `OUT_OF_RANGE` |

**Samples.** Every text of `generated_texts_match_strtod` parses to `strtod`'s bits as a double and to `strtof`'s as a
float. In `exact_path_matches_strtod`, `exact_bits` agrees with `strtod` and `strtof` for every generated text whose
value lies between 1e-330 and 1.7e308 (1e-46 and 3.4e38 for floats), the range the exact path is reached for. In
`parsing_reverses_formatting`, every sampled value formats and parses back to its own bits.

**Opt-in, checked by hand** (step 10): `check_every_float` and `check_random_doubles` pass with the round trip.

---

## Verification

- Size, counted on the change, so that std-fmt.md's own lines are not counted again:
    - `git diff main -- lib/std/fmt.cove | grep '^+[^+]' | sed 's/^+//' | grep -cvE '^\s*($|//|/\*|\*)'` gives at most
      385;
    - `git diff --numstat main -- lib/std/fmt.cove` shows at most 680 added lines;
    - `lib/std/error.cove`: at most 4 added lines; `tools/fmt/gen_pow10.py`: at most 3 added code lines, 5 in all.
- `python3 tools/fmt/gen_pow10.py | cmp - lib/std/fmt/pow10.cove` (also run by `make test`).
- `grep -n 'Ported from fast_float' lib/std/fmt.cove` lists `read_eight`, `is_eight_digits`, `parse_eight_digits`,
  `scan_decimal`, `truncate_mantissa`, `power`, `product_approximation`, `eisel_lemire`, `parse_bits` and `FloatFormat`.
- `tests/std`: `cove test`, `cove test --release` and `cove test --release --cflag -UNDEBUG` pass with the new tests,
  each with `-Werror` and the strict flags. Run them one at a time.
- Opt-in, with nothing else running: in `tests/std`, `cove test --bench --filter fmt_test::check_` passes. Its time
  goes on the docs page.
- `cove test --bench --filter against_strto` prints both comparisons; their lines go on the docs page.
- `bash tests/project/test_vscode.sh` (through `make test`) finds a doc comment on every new declaration.
- `make docs`, then `make test` through the guarded wrapper.

---

## Documentation Impact

- **`docs/std/fmt.md`** (created by std-fmt.md): replace its sentence about what parsing will add with a section
  "Parsing numbers" holding:
    - a whole-file example, `// parsing.cove`, that defines `main`, parses `"16"` with `fmt::parse_int(…, 10)` and
      `"6.02e23"` with `fmt::parse_double`, returns 1 when either `Error` failed, and prints both with `io::printf`;
      it imports `std::fmt`, `std::io` and `std::types`;
    - the grammar and its table, from _The grammar accepted_;
    - the table of results and errors, from _Errors_;
    - the cost table of `## Public API`;
    - how parsing is checked, with the opt-in command;
    - the benchmark lines against `strtod` and `strtoll`;
    - the fast_float credit, beside Żmij's.

    Update its cost line for importing `std::fmt` to the 10,672-byte table, and its table description to 667 powers
    from 10^-342.
- **`docs/std/error.md`**: in the table after line 93, two rows: `INVALID_NUMBER`, std's code 6, a text that is not a
  number; `OUT_OF_RANGE`, std's code 7, a number the type cannot hold.
- **`docs/std/README.md`**: the `std::fmt` line that std-fmt.md adds after line 17 ends "…, into a buffer or a
  `String`, and back from a `Str`: integers in a base, floats correctly rounded".
- **`docs/rationale.md`, The standard library (line 1382)**: in std-fmt.md's `std::fmt` part, a short "Why" for the
  fast_float port, the exact path and the whole-`Str` rule, and Not chosen bullets: `strtod` behind a facade (locale,
  a null terminator, `errno`); Clinger's fast path; a prefix parser that returns its length; a leading `+`,
  whitespace, digit separators and hexadecimal floats; fast_float's big-integer digit comparison; Simple Decimal
  Conversion.
- **`docs/from-c.md`**, the C-patterns table after line 189: add
  `| strtod(s, &end), then tests of errno and *end | double x, fmt::Error e = fmt::parse_double(text);, exact and locale-free, with import std::fmt; | [The standard library](rationale.md#the-standard-library) |`.
- **`ROADMAP.md`**:
    - line 5: std-fmt.md's "`std::fmt` (formatting numbers)" becomes "`std::fmt` (formatting and parsing numbers)";
    - line 33: "Number parsing that returns a value and an error comes later" becomes "Number parsing that returns a
      value and an error is in `std::fmt`";
    - line 36: std-fmt.md's "parsing in a later plan" becomes "parsing planned in `plans/std-number-parsing.md`".
- No change to the spec, the tour, the README's feature list (std-fmt.md adds `std::fmt` to it), `ARCHITECTURE.md`
  or `CLAUDE.md`: the language, the compiler and the test commands do not change.

---

## Potential Challenges

- **A port slip passes the samples.** Port `compute_float` line by line, and keep the order of its tests: the
  round-to-even test must come before the `mantissa += mantissa & 1` it guards.
- **Implicit conversions under the strict flags.** fast_float mixes `int`, `int32_t`, `int64_t` and `uint64_t`. Keep
  its casts. The prototype compiles cleanly with the flags of `tests/run.sh:42`.
- **`std::libc::stdint`'s macros in an import list.** `INT64_MAX` and `UINT64_MAX` are C names and can be listed; a
  probe on 2026-12-04 checked it.
- **The `long double` halfway texts.** `%.800Le` needs a 1,024-byte buffer. A `long double` holds every halfway point
  between doubles exactly on both targets: 64 significand bits on x86-64, 113 on AArch64 Linux.
- **The table's two users.** After step 1, run the formatter's tests before writing any parsing code, so that a
  broken table shows up as the formatter's failure, not the parser's.

---

## Critical Files

- fast_float at commit `7b546290044a3ad1f44ca7a36f42356048cc4f57`: `include/fast_float/decimal_to_binary.h`,
  `ascii_number.h`, `parse_number.h`, `float_common.h`, `script/table_generation.py` and `script/mushtak_lemire.py`,
  `tests/basictest.cpp` for the corpus, and `LICENSE-BOOST` and `LICENSE-MIT` for the notice
  (`https://github.com/fastfloat/fast_float/tree/7b546290044a3ad1f44ca7a36f42356048cc4f57`).
- Rust's `library/coretests/tests/num/dec2flt/mod.rs`, for the corpus.
- [plans/std-fmt.md](std-fmt.md): the module, its notice, `pow10_significand`, `POWERS_OF_TEN`, the generator, the
  test helpers and the opt-in checks this plan extends. It is the precedent for the port.
- [lib/std/error.cove:29](../lib/std/error.cove#L29) and
  [tests/std/source/error_test.cove:81](../tests/std/source/error_test.cove#L81), the codes and their tests;
  [plans/std-simdutf.md](std-simdutf.md), step 1, for codes 4 and 5.
- [lib/std/test.cove:107](../lib/std/test.cove#L107), `[[gnu::cold, gnu::noinline]]`.
- [lib/std/mem/arena.cove:12](../lib/std/mem/arena.cove#L12), an `assert` in std, and
  [tests/std/source/mem_test.cove:39](../tests/std/source/mem_test.cove#L39), its test.
- [lib/std/text/ascii.cove:10](../lib/std/text/ascii.cove#L10), `is_digit`.
- [docs/std/error.md](../docs/std/error.md#the-convention), the error convention.

---

## Non-Goals

- **Reporting how much was read.** A tokenizer that needs a number's length finds its end first, then parses the
  slice. A prefix form can be added for `std::json` if it needs one.[^whole]
- **Hexadecimal floats, `infinity`, `nan(…)`, uppercase words, `+`, whitespace and separators.** The compiler port's
  one hexadecimal-float use ([src/sema/check_exact.cpp:43](../src/sema/check_exact.cpp#L43)) can keep `strtod`,
  which reads them exactly in the C locale Cove runs in.
- **A NaN's payload.** `nan` gives the default quiet NaN; `format_double` writes every NaN as `nan`.
- **`long double`, 128-bit integers and `float16_t`.**
- **A faster hard path.** fast_float's digit comparison would bring long texts near a halfway point below `strtod`'s
  time, at about 150 more lines. Add it when a measured workload needs it.
- **Clinger's fast path.** See _No Clinger fast path_.
- **SIMD.** fast_float's SSE2 and Neon readers are for UTF-16 input only.
- **Methods on `Str`.** `text.parse_int()` would put names on `Str` from a module that does not own it, as std-fmt.md
  says of `String`.

---

## Implementation Notes

- **A base outside 2 to 36 without asserts (pending the user's review).** `## Internal Structure` has `digit_value` return 36 for a character that is no digit, and the prototype passed `(uint32_t)base` on. Then a base above 36 would read any character as the digit 36, and a negative base, converted, or base 1 would read text, against the plan's contract that a base below 2 reads no text and one above 36 reads the 36 digits. `digit_value` returns `UINT32_MAX`, above any base, for no digit, and `parse_uint` and `parse_int` pass 0 for a base below 2, one select per call. The plan's contract now holds.
- **Constants (pending the user's review).** `MAX_MANTISSA_DIGITS` and `EXPONENT_LIMIT` are file-scope `constexpr` objects, which are `static` (spec 2.2), rather than enumerators, since an enumerator of a module is a public name (`fmt::EXPONENT_LIMIT`), as the std-fmt plan's notes say; no std module had used `constexpr` yet. `BIG_LIMBS` is an enum: a file-scope `constexpr` used as the length of a struct member's array makes C that does not compile, since the generated C defines the struct before the constexpr (`constexpr size_t N = 4; struct S { int x[N]; }` gives `use of undeclared identifier 'a__N'`). That is a compiler gap outside this plan; a comment at `BIG_LIMBS` says why it is an enum, and `.agents/ssot/generated-c.md` records the gap.
- **`truncate_mantissa` keeps fast_float's loop.** It reads digits while the mantissa is below 10^18, as fast_float's block does, where the prototype counted significant digits; the two read the same digits. `power` is fast_float's biased form, as the port map says, where the prototype shifted a negative value.
- **The table's adjustment is pinned by five ties.** With the `+ 1` of `product_approximation` removed, every test passed: neither the corpus nor the 24,000 generated texts held a tie that needs it. A search with the planner's Python model, with and without the `+ 1`, over short exact halfway texts found such ties for both types; `parses_hard_cases` holds `49373572665466795e-1` (the plan's footnote), two more doubles and two floats, and fails without the `+ 1`.
- **The exact-path test's range.** `exact_path_matches_strtod` checks texts whose `strtod` value is nonzero and below 1.7e308 (3.4e38 for floats) rather than above 1e-330: the literal `1e-330` is below the smallest double, which clang's `-Wliteral-range` reports, and every nonzero double is above it, so the set is the same.
- **`generated_texts` skips infinite halfway points.** The halfway point above `DBL_MAX` or `FLT_MAX` is infinite and prints as `inf`, which has no exponent to put a `1` before and no digits for the exact path; a round gives no halfway text for it.
- **The tour (pending the user's review).** `## Documentation Impact` lists no tour change, but CLAUDE.md asks that a feature change update the tour where it covers the feature, and its bullet on numbers as text covers `std::fmt`; it gains one sentence on `parse_double` and `parse_int`, as the std-fmt plan's notes record for its own tour bullet. NOTES.md's `std::fmt` sentence and its table of plans gain parsing, as the std-fmt plan's record commit did.
- **The error test's import list.** With the two new codes, `error_test.cove`'s import list passed 120 columns and is wrapped as `std::types`'s long lists are. The tests/simdutf project holds no code-6 row; the generic-text row that moves to code 8 is `error_test`'s, as step 2 says.
- **Test-first.** The integer tests failed on the missing functions, then passed with the integer code. The float tests were written before the float code, failed on the missing functions, and passed on the first run with it. Mutated copies: removing the `truncated` sticky bit or rounding every guard bit up failed `generated_texts_match_strtod`, `exact_path_matches_strtod` and `long_inputs_round_exactly`; removing `eisel_lemire`'s round-to-even step failed the documented doubles, the corpus and the round trip; never taking the exact path failed the documented floats and the corpus; removing the table's `+ 1` failed the corpus once the five ties were in it.
- **Measurements.** `cove test --bench --filter against_strto` in `tests/std` printed 18.35 ns for `parse_double` against 87.91 for `strtod`, and 9.34 ns for `parse_int` against 11.44 for `strtoll`; the page shows these lines. A release build of a scratch program parsed the 64 781-digit halfway texts of the prototype's benchmark in 2.47 µs each against `strtod`'s 0.62, which the cost table states.
- **Size.** Against the start point, `lib/std/fmt.cove` adds 384 code lines (budget 385) and 617 lines in all (680), after the audit; `lib/std/error.cove` 4 (4); `tools/fmt/gen_pow10.py` 3 code lines (3) and 5 in all (5), its header line saying that parsing multiplies by the table too; `lib/std/fmt/pow10.cove` gains its 49 rows and the changed header and `POW10_MIN` lines. The tests add about 550 lines.
- **Verification run.** Before the audit, `make test` through the guarded wrapper, with `make simdutf` built so that `tests/simdutf` ran, gave 528 passed, 0 failed, 0 skipped, one more case than before, the page's `parsing.cove` block; `mkdocs build --strict` passed. After the audit's last fixes and the opt-in run, `make test` through the guarded wrapper, `tests/simdutf` included, again gave 528 passed, 0 failed, 0 skipped, and `mkdocs build --strict` passed.
- **Opt-in run.** Run once, alone, after the final code, with about 11.7 GB available and nothing else running: `cove test --bench --filter fmt_test::check_` in `tests/std` passed, `check_every_float` in 196 s and `check_random_doubles` in 87 s on 24 CPUs, every formatted text parsed back to its value's bits (a NaN to a NaN of its sign); the page's timing paragraph now gives these times.
- **Audit round 1, the behaviour without asserts.** `a_base_must_be_2_to_36` skipped without asserts, so nothing pinned the `UINT32_MAX` of `digit_value` or the select for a base below 2, and reverting either passed every test. Invariant restored: without asserts, a base below 2 reads no text and a base above 36 reads only its 36 digits, and a test says so. Without asserts the test now checks `parse_uint("0", 1)`, `("1", -3)`, `("z", 37)` and `("!", 37)`, and `parse_int("1", -3)` and `("-z", 37)`, and passes rather than skips; with asserts it still expects the abort. The `--release` run of `tests/std` still skips other tests, as `tests/run.sh` requires. Reverting `digit_value`'s `UINT32_MAX`, or the select of either function, now fails it (round 2 found `parse_int`'s select unpinned after round 1's fix, and `("1", 1)` pinning nothing, as 1 is no digit of base 1 either way). Both doc comments state the contract. After the final round, the select is one line in `parse_digits`, which takes the `int` base, rather than a copy in each caller, so `parse_int("0", 1)` pins it for both (the plan's port map gives `parse_digits` a `uint32_t` base).
- **Audit round 1, the compiler gap.** The constexpr gap of the note above is now a known-gap line in `.agents/ssot/generated-c.md`; fixing the compiler is a decision for the user.
- **Audit round 1, advisory fixes made (pending the user's review).** Each small: `BIG_LIMBS`'s comment starts `internal:`, as `std::map`'s internal enumerators' do; each fast_float attribution is one line, so the plan's `grep 'Ported from fast_float'` finds all ten; `generated_texts_match_strtod` checks each `Error` too, `OUT_OF_RANGE` for infinity or for zero from a nonzero significand; a round adds the float halfway text with a `1` after its digits, past the 114 digits the float path reads, so about 28,000 texts; the corpus gains 2^1024 - 2^970, the tie above `DBL_MAX` that rounds to infinity, and the number one below it. A mutated copy that dropped the zero case of `OUT_OF_RANGE` failed five tests. Left as is: an empty `Str` with a null `data` makes `scan_decimal` add 0 to a null pointer, as `Str::slice` does throughout std; and removing `round_quotient`'s clamp to infinity's bits fails no test, since `parse_bits` reaches the exact path only where `w` and `w + 1` round apart, which near the top is the tie whose bits are infinity's exactly, so only the white-box path could pass a larger value.

- **Audit round 3 (final).** It closed round 2's open item and found one BLOCKING item, the opt-in run above, which had not yet run: the page's timing was from before the parse-back. Advisory fixes made (pending the user's review): the base select moved into `parse_digits` (above); `FloatFormat`, `DecimalText` and `Big` say they are internal in their doc comments, as `std::pool`'s `Slot` and `std::map`'s `Table` do; the std-fmt plan's paragraph in `.agents/ssot/std-fmt.md` notes the 667 powers and the two passed-on integer types; `integers_match_strtoll` gives half its random values a minus sign; the exact-path test's comment no longer calls its range the one the exact path is reached for; the mask of `parse_eight_digits` and the 64 of `big_bit_length` have comments. `lib/std/fmt.cove` now adds 384 code lines (385). Left as is: a base below 2 without asserts is `INVALID_NUMBER`, the plan's contract, though it blames the text rather than the base (a decision for the user); the null-plus-zero of an empty `Str`, as in round 1. The cap of three rounds was reached, so these fixes had no further review round.

## Notes

[^correctness]: Eisel–Lemire is in Daniel Lemire, "Number Parsing at a Gigabyte per Second", Software: Practice and
    Experience 51(8), 2021. With fast_float's 128-bit table it never needs a fallback for a significand of up to 19
    digits: Noble Mushtak and Daniel Lemire, "Fast Number Parsing Without Fallback", Software: Practice and
    Experience, 2023, checked by fast_float's `script/mushtak_lemire.py`, and cited in `compute_float`'s comments. A
    longer significand is truncated to 19 digits, `w`. The true value lies in `[w × 10^q, (w + 1) × 10^q)`, and
    rounding is monotonic, so when both ends round to the same value, so does the true value. When they do not, the
    exact path decides with exact integers. The tests then check the port against glibc.

[^probe]: A probe built with `cove run` on 2026-12-04, and the prototype, checked these: functions returning several
    values, a `static const` struct passed by pointer, a struct of 64 `uint64_t` limbs on the stack, `uint128_t`
    multiplies, `__builtin_clzll`, `memcpy` bit casts, `long double` with `%Le`, `[[gnu::cold, gnu::noinline]]`, and
    an import list naming `INT64_MAX` and `UINT64_MAX`. Nothing the design needs is missing from the language.

[^prototype]: The prototype, written on 2026-12-04 in Cove with the table this plan generates, has the functions of
    `## Internal Structure` in 369 code lines. Results:
    - 1.2 million texts of the kinds `## Expected Behaviour` lists matched glibc's `strtod` and `strtof` bit for bit,
      and the exact path alone matched them on 1.18 million of those texts; the corpus matched too.
    - A debug build with UBSan and ASan ran 20,000 rounds without a report.
    - In release, 17-digit texts parsed in 13.3 ns against `strtod`'s 60.9 to 64.1 ns. The exact path took 2.5 µs on
      781-digit halfway texts, against `strtod`'s 0.62 µs.

    A Python model of the same design, compared with exact rational rounding on 600,000 inputs, agreed everywhere.

[^licence]: fast_float's `README.md` (at `7b54629`) says it is "Licensed under either of Apache License, Version 2.0
    or MIT license or BOOST license", and its credits say it once included code adapted from Google Wuffs (Apache-2.0).
    No file under `include/` mentions Wuffs or Nigel Tao now. That code was the old Simple Decimal Conversion
    fallback, which `digit_comparison.h` replaced, and this port takes none of either. `LICENSE-BOOST` has no
    copyright line, so the notice takes the one of `LICENSE-MIT`, `Copyright (c) 2021 The fast_float authors`. One
    licence text serves both ports, as the Boost terms ask only that the notice and the text be included in copies of
    the source.

[^whole]: Every number the compiler reads today is a whole string: `-j`, `--timeout`, test results, query offsets,
    literal digits and escape digits (`src/main.cpp:225`, `src/sema/types.cpp:390`, `src/sema/check_constant.cpp:246`,
    `src/sema/query.cpp:104`, `src/sema/extract.cpp:704`). Each checks that `from_chars` read everything. One call
    site reads a line number up to a marker (`src/backend/c_statements.cpp:461`); a port finds the marker and parses
    the slice. With a length result, the common call would be
    `int64_t n, size_t used, Error e = fmt::parse_int(text, 10); if (e.failed() || used != text.len) …`, against
    `int64_t n, Error e = fmt::parse_int(text, 10); if (e.failed()) …` here.

[^base]: The compiler port reads literals in bases 2, 8, 10 and 16 and escapes in 8 and 16. One function per type with
    a base keeps the API at four functions, and a decimal caller writes `10`, as with `strtol`. Separate decimal
    functions would add two names to save one argument. The base is a run-time value, so the digit test compares with
    it, and the multiply is by a variable. Both cost the same as with a constant 10 on x86-64 and AArch64 (one
    multiply per digit).

[^grammar]: The grammar accepts `format_double`'s and `format_float`'s every output, so parse(format(x)) is x for every
    value and the opt-in check covers both directions. It accepts C23's decimal floating constants (6.4.4.2) after
    the caller strips the suffix and separators, which serves the compiler port. `strtod` accepts more: whitespace,
    `+`, `infinity`, `nan(…)`, uppercase words and hexadecimal floats. Each extra form would be a decision about
    input this std reads nowhere. A form can be added later without breaking a caller, while one taken away would
    break callers.

[^codes]: `errno`'s codes were considered: `from_chars` reports `invalid_argument` and `result_out_of_range`, which
    are `EINVAL` and `ERANGE`. But `message` would print `strerror`'s "Invalid argument", which does not say that a
    number was expected. std already puts its own failures in `STD` rather than `errno`: allocation failure is
    `OUT_OF_MEMORY`, not `ENOMEM`. `OUT_OF_RANGE` is named generally so that later parsers, such as `std::time`'s, can
    use it.

[^table-compare]: Compared on 2026-12-04 with a script that reproduces fast_float's `script/table_generation.py` and
    matched all 651 entries of its committed `fast_table.h`. For q from -342 to 308, fast_float's entry equals the
    floor-rounded entry std-fmt.md's generator writes, except for q from -27 to -1, where it is exactly one more in
    the low word. For q at -28 and below, fast_float rounds `floor(2^b / 5^-q) + 1` with more bits, then truncates
    to 128 bits, which equals the floor. None of the 27 low words is all ones. With the floor-rounded entries left as
    they are, a Python model of the port rounded 88 of 600,000 inputs wrongly, all of them exact halfway cases such
    as `49373572665466795e-1`. With the `+ 1`, it rounded none wrongly. A second table (10,416 bytes, mostly a copy of
    the first) was the fallback the std-fmt plan left open, and is not needed.

[^clinger]: fast_float probes the rounding mode with a `volatile float` load and two adds on every call
    (`rounds_to_nearest`), and on x87 it skips the fast path. Without Clinger's path, the double result never depends
    on the floating-point environment. Eisel–Lemire costs one 64×64→128 multiply, and a second in rare cases, where
    the fast path costs an integer-to-double conversion and a multiply or a divide, whose latency on current x86-64
    is 13 to 15 cycles. The benchmark of step 10 shows the cost on real texts. Adding Clinger's path back later would
    be a local change.

[^big-size]: The largest operands come from texts with 769 significant digits near the smallest subnormal. `S` then
    has up to 2,555 bits, `D = 10^-p` with `-p` up to about 1,110 has about 3,690 bits, and `N` is scaled to
    `D × 2^54`. The prototype's check of 13,500 extreme texts, with every one routed through the exact path, peaked
    at 3,746 bits. 64 limbs are 4,096 bits.

[^cut]: The bound: a halfway point is `(2m + 1) × 2^(e-1)`, and its decimal digits are those of `(2m + 1) × 5^(1-e)`.
    The longest is `(2^54 - 1) × 5^1075`, at the bottom of the exponent range, with 768 digits; for floats,
    `(2^25 - 1) × 5^150`, 113 digits. Let the value's first digit be at 10^L. The 769 digits kept reach 10^(L-768).
    A halfway point near the value starts at 10^(L-1), 10^L or 10^(L+1), and its last digit is then at 10^(L-768)
    or above, so it is a multiple of 10^(L-768). The value lies in `[V_t, V_t + 10^(L-768))`, where `V_t` is the
    value of the digits kept, so no halfway point lies strictly inside. Comparing `V_t` with each halfway point
    therefore gives the same answer as comparing the value, except when `V_t` is a halfway point itself. Then a
    nonzero dropped digit puts the value above it, which `truncated` adds to the sticky flag. Representable values
    have fewer digits than halfway points, so the same holds for the guard bit's other boundaries. fast_float's
    `max_digits` is 769 and 114 for the same reason.

[^exact-path]: Three fallbacks were considered. fast_float's `digit_comparison.h` and `bigint.h` (about 1,100 lines of
    C++) compare the digits with the halfway point next to Eisel–Lemire's truncated result. It is faster, but needs
    big-integer multiplication by a table of large powers of five, and both of `compute_error`'s ways of rounding.
    Simple Decimal Conversion (Nigel Tao's, in Wuffs and Rust's `dec2flt`) needs a decimal shifter and two generated
    tables of 1,438 bytes. The division needs neither table and no candidate from Eisel–Lemire, so its correctness is
    the arithmetic and the digit cut alone. It takes about 140 code lines. Calling `strtod` for the hard cases was
    rejected: it reads the program's `LC_NUMERIC` locale, so a program that calls `setlocale` would read `1.5` as 1;
    it needs a null-terminated copy of unbounded size; and the output would depend on the C library.

[^oracle]: glibc's `strtod` and `strtof` round correctly in the default rounding mode, and its `printf` prints a
    `long double` exactly, so the generated halfway texts are exact. With another C library, the checks are as exact
    as its conversions, which goes into the known gaps. The tests run in the default rounding mode. The parser does
    not depend on the mode, but `strtod` does.
