---
depends-on: [std-number-parsing]
---

# std::fmt parsing follow-ups: a long-input path faster than strtod, and an error code for a bad base — Implementation Plan

## Overview

Two follow-ups to `std::fmt`'s number parsing, both in [lib/std/fmt.cove](../lib/std/fmt.cove), which exists only on
the unmerged branch `feature/std-number-parsing`. Start the implementation branch from that branch's tip, not from
`main`; the stack is rebased from time to time, so name the branch, not a commit.

1. **The exact path becomes a digit comparison.** When a text has more than 19 significant digits and Eisel–Lemire's
   results for its first 19 digits (`w`) and for `w + 1` differ, `exact_bits` today divides big integers one quotient
   bit at a time ([lib/std/fmt.cove:986](../lib/std/fmt.cove#L986)). That takes 2.5 µs on the existing benchmark's
   781-digit texts, where glibc's `strtod` takes 0.63 µs. The new `exact_bits` compares the text's digits with the
   point halfway between the two results, reading only the digits down to that point's last digit. A prototype of
   this design, built by `cove`, takes 0.34 µs on the same texts, against `strtod`'s 0.63 µs.[^prototype] A new
   `[[bench]]` in `tests/std/source/fmt_test.cove` holds those texts. It is the success criterion: `parse_double`
   must be at least as fast as `strtod` there, with every correctness test passing, the opt-in exhaustive check
   included.
2. **A bad base gets its own code.** `parse_int` and `parse_uint` with a base outside 2 to 36, in a build without
   asserts, return a new code, `INVALID_RADIX = 8` in [lib/std/error.cove:30](../lib/std/error.cove#L30), text
   `"invalid radix"`, instead of `INVALID_NUMBER`, which blames the text. The debug `assert` stays.

The existing documents are amended: `docs/std/fmt.md`, `docs/std/error.md`, `docs/rationale.md`, the ssot files, the
ROADMAP row and NOTES.md. No page is added and no compiler source changes.

**Budget.** Hard limits. Code lines are counted by the formula in `## Verification`, which counts lines holding only
a brace. The prototype of step 2 to 4 adds 80 code lines and removes 83.

| File | Code lines added | Lines added in all | Code lines net |
| --- | --- | --- | --- |
| `lib/std/fmt.cove` | 90 | 115 | at most +5 |
| `lib/std/error.cove` | 2 | 2 | +2 |

The tests (about 90 lines) and the documents are not budgeted.

---

## Architecture Decisions

### Compare the digits with the halfway point between Eisel–Lemire's two results

`parse_bits` already runs Eisel–Lemire for `w` and for `w + 1` ([lib/std/fmt.cove:1073](../lib/std/fmt.cove#L1073)
and [1077](../lib/std/fmt.cove#L1077)); call their bits `bits` and `next`. When they differ, `next` is always
`bits + 1`, and the true value rounds to one of the two.[^adjacent] So `exact_bits` takes `bits` as `below` and answers one question: is the value above, on,
or below the halfway point `H` between `below` and `below + 1`?

- `H = (2m + 1) × 2^(e - 1)`, where `m` is `below`'s significand with its hidden bit and `e` the power of two of
  `m`'s last bit.
- Above `H`: `below + 1`. Below: `below`. On `H` with a dropped digit that is not 0: `below + 1`. On `H` exactly: the
  even one of the two.
- One rule covers zero, subnormals, the step from subnormal to normal, and the step from the largest finite value to
  infinity, whose bits are `below + 1` of `DBL_MAX`'s.

| `below` | `m` | `e` | `H` |
| --- | --- | --- | --- |
| `0x0000000000000000` (0) | 0 | -1074 | 2^-1075, half the smallest subnormal |
| `0x3FF0000000000000` (1.0) | 2^52 | -52 | 1 + 2^-53 |
| `0x4340000000000000` (2^53) | 2^52 | 1 | 2^53 + 1 |
| `0x7FEFFFFFFFFFFFFF` (`DBL_MAX`) | 2^53 - 1 | 971 | 2^1024 - 2^970 |

The precedent is fast_float's `digit_comp` (`digit_comparison.h` at `7b54629`), which compares the digits with the
halfway point the same way, and the existing exact path's `Big` and its helpers, which stay. It diverges from
`digit_comp` in three ways, each measured: it takes the candidate from the two Eisel–Lemire results instead of
computing it again with `compute_error`; one comparison serves positive and negative exponents; and it reads the
digits down to `H`'s last digit instead of a fixed 769 (next decision). fast_float's own `from_chars` takes 0.85 µs
on the benchmark texts, slower than `strtod`, so a straight port would not meet the criterion.[^ff-measured]
`exact_bits` is new code under Cove's licence, as the division was.

### Read the digits down to the halfway point's last digit, not 769 of them

`H` is a multiple of `10^cut`, with `cut = min(e - 1, 0)`: for `e - 1 < 0`, `2^(e-1) = 5^(1-e) / 10^(1-e)`. So
`exact_bits` reads the text's digits at `10^cut` and above as a big integer `n`, and a digit below `10^cut` only says
whether the value is above `H` (`truncated`).[^cut-proof] The number of characters to read is
`keep = exp_number + integer.len - cut`, clamped to 0 and to the digits the text has.

| Value near | `e` | `cut` | Digits read at most |
| --- | --- | --- | --- |
| 2.2e-308, the smallest normal double | -1074 | -1075 | 768 |
| 1.0 | -52 | -53 | 54 |
| 1e268 | 838 | 0 | 269 |

This is exact for every value, and much cheaper for most: the work is quadratic in the digits read. It replaces
`FloatFormat`'s `max_digits` (769 and 114), which is removed with its column in both constants.

### Scale by powers of five, 27 per step

`n × 10^p` is compared with `(2m + 1) × 2^(e - 1)` as two integers. The power of ten splits into `5^p × 2^p`: the
power of five multiplies `n` when `p >= 0`, else `half = 2m + 1`; the powers of two meet in one shift by
`k = p - (e - 1)`, of `n` when `k >= 0`, else of `half`. Multiply by `5^27`, the largest power of five a limb holds,
then once by the rest, from a new table `POWERS_OF_FIVE[28]` beside `POWERS_OF_TEN`.[^pow5]

### Read eight digits per step

`read_digits` collects digits into a 19-digit chunk, as today, but takes eight at a time with the scanner's
`read_eight` and `parse_eight_digits` where eight remain and the chunk has room. `has_nonzero_digit` tests the
dropped digits eight at a time against eight `'0'` bytes.[^swar] Leading zeros need no skipping: they leave the chunk
0, and multiplying an empty `Big` costs nothing.

### `Big` shrinks to 41 limbs

The largest operand is below 2,553 bits, 40 limbs: 768 digits at most, and `(2^54 - 1) × 5^1075` on the other
side. `big_shift_left` writes one limb past the result, so `BIG_LIMBS` becomes 41.[^limbs] Two `Big`s are 672 bytes of
stack instead of 1 KB.

### `parse_bits` compares bits, and asserts the two are one apart

Today `parse_bits` compares the `(mantissa, power2)` pairs of `w` and `w + 1`. Two different pairs can give the same
bits: the subnormal branch of `eisel_lemire` returns `(2^23, 1)` where the normal branch returns `(0, 1)`, both
`0x00800000`, `FLT_MIN`. Such a text took the exact path for nothing.[^pairs] `parse_bits` now builds `next` as it
builds `bits` and calls `exact_bits` only when `next != bits`, after `assert(next == bits + 1)`.

### A benchmark of long halfway texts is the success criterion

`fmt_test.cove` gains `[[bench]] parse_long_texts_against_strtod`, `bench::compare("parse_double", "strtod")` over
the 64 texts of the earlier measurement: for `i` from 0 to 63, the point halfway between
`x = (i + 1) × 1.2345e-300 × 10^(9i)` and the next double up, exact in a `long double`, written with `%.780Le`, 781
significant digits.[^bench-inputs] A test, `long_texts_match_strtod`, checks the same texts against `strtod`, so the
benchmark measures correct results. The texts come from one helper, `long_halfway_texts`, into a `LongTexts` record,
as `generated_texts` fills `RoundTexts` ([tests/std/source/fmt_test.cove:791](../tests/std/source/fmt_test.cove#L791)).

### `INVALID_RADIX`, std's code 8, checked before the text is read

- The name `INVALID_RADIX` is the user's decision (2026-12-05).[^name] It follows `INVALID_ENCODING`, `INVALID_BASE64`
  and `INVALID_NUMBER`: `INVALID_` and what is invalid. The text is `"invalid radix"`, as short as std's other texts;
  the doc comments and `docs/std/fmt.md` say once that the radix is the `base` argument.
- `parse_digits` checks the base first, so `INVALID_RADIX` wins over `INVALID_NUMBER` and `OUT_OF_RANGE`: the base is
  wrong whatever the text.[^precedence]
- A base below 2 and one above 36 both give it. The old behaviour, a base above 36 reading its 36 digits, is gone.
- The `assert(base >= 2 && base <= 36)` in `parse_uint` and `parse_int` stays, as std's other preconditions are
  debug asserts (`mem.cove:85`, `list.cove:84`), and it names the public function the caller called.[^assert]

| Call, without asserts | Value | Error |
| --- | --- | --- |
| `parse_uint("z", 37)` | 0 | `INVALID_RADIX` (was 35 and success) |
| `parse_uint("", 1)` | 0 | `INVALID_RADIX`, not `INVALID_NUMBER` |
| `parse_int("99999999999999999999", 0)` | 0 | `INVALID_RADIX`, not `OUT_OF_RANGE` |
| `parse_uint("z", 36)` | 35 | none |

---

## Public API

Only `std::error` gains a name. The parsers' signatures do not change; their doc comments do.

```cove
// lib/std/error.cove, after OUT_OF_RANGE = 7
    INVALID_RADIX = 8,       // a number base (radix) outside the ones the function reads

// in message's std_messages, after [OUT_OF_RANGE]
        [INVALID_RADIX] = "invalid radix",
```

```cove
/**
 * The integer that all of `text` spells in `base`, 2 to 36, the digits past 9 letters in either case, with no sign
 * and no prefix. INVALID_NUMBER for any other text, OUT_OF_RANGE for a number above `UINT64_MAX`; the value is 0 on
 * failure. A base outside 2 to 36 fails an assert; without asserts it gives INVALID_RADIX (the radix is the
 * base), whatever the text.
 */
(uint64_t, Error) parse_uint(Str text, int base);

/**
 * The integer that all of `text` spells in `base`, 2 to 36: an optional `-`, then digits, the letters in either case.
 * INVALID_NUMBER for any other text, OUT_OF_RANGE for a number outside int64_t; the value is 0 on failure. A base
 * outside 2 to 36 is as for parse_uint.
 */
(int64_t, Error) parse_int(Str text, int base);
```

Internal, reached by the white-box test as `fmt::exact_bits`:

```cove
[[gnu::cold, gnu::noinline]] static uint64_t exact_bits(const DecimalText *d, uint64_t below, const FloatFormat *f);
```

---

## Internal Structure

The new exact path, as the prototype compiled it under the strict flags. It replaces
[lib/std/fmt.cove:892-899](../lib/std/fmt.cove#L892) (`big_mul_pow10`) and
[919-1050](../lib/std/fmt.cove#L919) (`big_at_least`, `big_subtract`, `big_bit_length`, `read_digits`,
`round_quotient`, `exact_bits`). `big_trim`, `big_mul_add` and `big_shift_left` stay as they are.

```cove
/** 5^k at k, for k from 0 to 27, every power of five a `uint64_t` holds. */
static const uint64_t POWERS_OF_FIVE[28] = { 1, 5, 25, /* … */ 1490116119384765625, 7450580596923828125u };

/** Sets `b` to `b × 5^k`, `k >= 0`, 27 powers per step. */
static void big_mul_pow5(Big *b, int64_t k) {
    for (; k >= 27; k -= 27) {    // 5^27, the largest power of five a limb holds
        big_mul_add(b, POWERS_OF_FIVE[27], 0);
    }

    big_mul_add(b, POWERS_OF_FIVE[k], 0);
}

/** -1, 0 or 1 as `a` is below, equal to or above `b`. */
static int big_compare(const Big *a, const Big *b);    // big_at_least's loop, returning the order

/** Whether a digit of `digits` is not 0, eight at a time where it can. */
static bool has_nonzero_digit(Str digits);    // compares read_eight(...) with 0x3030303030303030, then one at a time

/**
 * Sets `n` to the number the first `taken` digits of `d` spell, its integer digits followed by its fraction digits,
 * 19 per step into `n` and eight at a time where it can. Returns whether a digit after them is not 0.
 */
static bool read_digits(Big *n, const DecimalText *d, size_t taken) {
    size_t from_integer = taken < d.integer.len ? taken : d.integer.len;
    Str parts[2] = { d.integer.slice(0, from_integer), d.fraction.slice(0, taken - from_integer) };
    uint64_t chunk = 0;
    int64_t chunk_len = 0;    // the digits in chunk, not yet in n

    for (size_t k = 0; k < 2; k++) {
        const char *p = parts[k].data;
        const char *end = p + parts[k].len;

        while (p != end) {
            if (end - p >= 8 && chunk_len <= MAX_MANTISSA_DIGITS - 8) {
                chunk = chunk * 100000000 + parse_eight_digits(read_eight(p));    // 10^8: room for the eight digits
                p += 8;
                chunk_len += 8;
            } else {
                chunk = chunk * 10 + (uint64_t)(*p - '0');
                p++;
                chunk_len++;
            }

            if (chunk_len == MAX_MANTISSA_DIGITS) {
                big_mul_add(n, POWERS_OF_TEN[MAX_MANTISSA_DIGITS], chunk);
                chunk = 0;
                chunk_len = 0;
            }
        }
    }

    big_mul_add(n, POWERS_OF_TEN[chunk_len], chunk);

    return has_nonzero_digit(d.integer.slice(from_integer, d.integer.len)) ||
           has_nonzero_digit(d.fraction.slice(taken - from_integer, d.fraction.len));
}

/**
 * `d`'s value rounded to the type `f` describes, half to even, exactly, as its bits without the sign, for a value that
 * rounds to `below` or to the next value up, `below + 1`: its digits compared with the halfway point between the two,
 * the comparison fast_float's digit_comp makes, written anew.
 */
[[gnu::cold, gnu::noinline]] static uint64_t exact_bits(const DecimalText *d, uint64_t below, const FloatFormat *f) {
    // The halfway point is (2m + 1) × 2^(e - 1): m is below's significand with its hidden bit, e its last bit's power.
    int64_t biased = (int64_t)(below >> f.mantissa_bits);
    uint64_t stored = below & (((uint64_t)1 << f.mantissa_bits) - 1);
    uint64_t m = biased == 0 ? stored : stored | (uint64_t)1 << f.mantissa_bits;
    int64_t e = f.minimum_exponent + 1 - f.mantissa_bits + (biased == 0 ? 0 : biased - 1);

    // It is a multiple of 10^cut, so the digits below 10^cut only say whether the value is above it.
    int64_t cut = e - 1 < 0 ? e - 1 : 0;
    int64_t keep = d.exp_number + (int64_t)d.integer.len - cut;    // the digits at 10^cut and above
    size_t total = d.integer.len + d.fraction.len;
    size_t taken = keep <= 0 ? 0 : keep < (int64_t)total ? (size_t)keep : total;
    Big n = {};
    bool truncated = read_digits(&n, d, taken);
    int64_t p = d.exp_number + (int64_t)d.integer.len - (int64_t)taken;    // the power of ten of the last digit read

    // n × 5^p × 2^p against (2m + 1) × 2^(e - 1), as integers: 5^|p| on the side it belongs to, one shift between.
    Big half = {};
    big_mul_add(&half, 1, 2 * m + 1);
    big_mul_pow5(p >= 0 ? &n : &half, p >= 0 ? p : -p);
    int64_t k = p - (e - 1);
    big_shift_left(k >= 0 ? &n : &half, k >= 0 ? k : -k);
    int order = big_compare(&n, &half);

    if (order == 0) {    // on the halfway point: above it if a dropped digit is not 0, else the even one of the two
        order = truncated || (below & 1) != 0 ? 1 : -1;
    }

    return order > 0 ? below + 1 : below;
}
```

How the comparison runs on three texts:

| Text | `below` | Digits read, `p`, `k` | Order | Result |
| --- | --- | --- | --- | --- |
| `"1.00000000000000011102230246251565404236316680908203125"` (1 + 2^-53) | `0x3FF0000000000000` | all 54, -53, 0 | equal, nothing dropped | `below`, 1.0, the even one |
| the same with `"0000001"` after its digits | `0x3FF0000000000000` | 54 of 61, -53, 0 | equal, a dropped `1` | `below + 1`, `0x3FF0000000000001` |
| `"9007199254740995"` (2^53 + 3) | `0x4340000000000001` (2^53 + 2) | all 16, 0, 0 | equal, nothing dropped | `below + 1` (2^53 + 4), the even one |

`parse_bits`' block for many digits ([lib/std/fmt.cove:1076-1082](../lib/std/fmt.cove#L1076)) becomes:

```cove
    if (d.many_digits) {    // the true value lies between those of mantissa and mantissa + 1
        uint64_t next_mantissa, int32_t next_power2 = eisel_lemire(d.exponent, d.mantissa + 1, f);
        uint64_t next = next_mantissa | (uint64_t)next_power2 << f.mantissa_bits;

        if (next != bits) {
            assert(next == bits + 1);    // w and w + 1 are less than a unit in the last place apart
            bits = exact_bits(&d, bits, f);
        }
    }
```

`parse_digits`' first lines ([lib/std/fmt.cove:534-536](../lib/std/fmt.cove#L534)) become:

```cove
static (uint64_t, Error) parse_digits(Str text, int base, uint64_t limit) {
    if (base < 2 || base > 36) {
        return 0, (Error){ error::INVALID_RADIX, error::STD };
    }

    uint32_t digits = (uint32_t)base;
    uint64_t value = 0;
```

---

## Ordered Implementation Steps

1. **The code.** In `lib/std/error.cove`, add `INVALID_RADIX = 8` after `OUT_OF_RANGE = 7` (line 37) and
   `[INVALID_RADIX] = "invalid radix"` after `[OUT_OF_RANGE]` (line 62), as `## Public API` shows. In
   `tests/std/source/error_test.cove`:
    - add `INVALID_RADIX` to the import list of lines 9-11, wrapping it at 120 columns;
    - in `messages_of_std_codes`, add `test::equal_c_text(error::message((Error){ INVALID_RADIX, STD }), "invalid radix");`;
    - in `codes_outside_the_table_get_the_generic_text`, change the code-8 row (line 96) to code 9,
      `"error 9 in domain 2"`.

    Check: `grep -rn '"error 8 in domain' tests lib docs` finds nothing.
2. **The base check, test first.** In `fmt_test.cove`, add `INVALID_RADIX` to the `std::error` import (line 9) and
   change the branch without asserts of `a_base_must_be_2_to_36` (lines 554-563) to the rows of `## Expected
   Behaviour`, _A bad base_. Run `cove test --release --filter fmt_test::a_base` in `tests/std`: it fails. Then in
   `lib/std/fmt.cove`:
    - change `parse_digits` as `## Internal Structure` shows, and its doc comment (lines 529-533): start it with
      "INVALID_RADIX for a base outside 2 to 36, before the text is read." and drop the clause "which every character
      is for a base below 2";
    - change the doc comments of `parse_uint` and `parse_int` to the ones of `## Public API`;
    - in the comment at lines 517-519, add after the codes: "; the integer parsers give error::INVALID_RADIX for a base
      outside 2 to 36".

    Check: `cove test --filter fmt_test` and `cove test --release --filter fmt_test` pass in `tests/std`.
3. **The white-box tests, first.** In `fmt_test.cove`:
    - rewrite `exact_path_matches_strtod` (lines 880-905) as `## Expected Behaviour`, _The exact path alone_,
      describes, calling `fmt::exact_bits(&d, below, &fmt::DOUBLE_FORMAT)` and the same for `FLOAT_FORMAT`;
    - add `exact_path_decides_ties`, the three rows of the table in `## Internal Structure`;
    - add to `HARD_CASES` (before line 705) `{ "1.1754943508222875079687365372222456778187e-38", 0, 0 }`, with the
      comment "FLT_MIN to 41 digits: its first 19 digits and the next number up give FLT_MIN's bits through the
      subnormal and the normal branch of eisel_lemire".

    These fail to compile until step 4, which is expected.
4. **The exact path.** In `lib/std/fmt.cove`:
    - remove `max_digits` from `FloatFormat` (line 612) and the last value, `769` and `114`, from `DOUBLE_FORMAT` and
      `FLOAT_FORMAT` (lines 616 and 619);
    - set `BIG_LIMBS = 41` (line 860), its comment
      `// internal: a Big's limbs; exact_bits' operands stay below 2,553 bits, 40 limbs, and a shift writes one more`;
    - add `POWERS_OF_FIVE` after `Big`, written out in full (5^0 to 5^27, the last with a `u` suffix, as
      `POWERS_OF_TEN`'s last entry has);
    - replace `big_mul_pow10` with `big_mul_pow5`, `big_at_least` with `big_compare`, and remove `big_subtract`,
      `big_bit_length` and `round_quotient`;
    - add `has_nonzero_digit`, and replace `read_digits` and `exact_bits` with the versions of `## Internal
      Structure`;
    - change `parse_bits`' block for many digits as `## Internal Structure` shows;
    - in the comment at lines 588-591, replace "divides big integers" with "compares the digits with the point halfway
      between the two results, as fast_float's digit_comp does".

    Checks: `grep -n 'round_quotient\|big_subtract\|big_at_least\|big_bit_length\|big_mul_pow10\|max_digits' lib/std/fmt.cove`
    finds only the `max_digits10` comment at line 444; `cove test --filter fmt_test` passes in `tests/std`, in debug
    and in `--release --cflag -UNDEBUG`, so the `Big` asserts and the new `parse_bits` assert run.
5. **The benchmark texts.** In `fmt_test.cove`, after `generated_texts`, add `LONG_TEXTS = 64` to the enum of line
   786 with the comment `// the texts of long_halfway_texts, the 64 of the measurement the exact path was designed by`,
   the record `LongTexts { char text[LONG_TEXTS][TEXT_SIZE]; size_t len[LONG_TEXTS]; }` and
   `static void long_halfway_texts(LongTexts *texts)`, which writes text `i` with
   `snprintf(texts.text[i], TEXT_SIZE, "%.780Le", h)` for `h` the halfway point of _A benchmark of long halfway
   texts_, computed as `generated_texts` computes its own (line 813), and sets `len[i]`. Add the test
   `long_texts_match_strtod` and, after `parse_double_against_strtod`, the benchmark
   `parse_long_texts_against_strtod`, shaped as `parse_double_against_strtod` with `i % LONG_TEXTS` and each text's
   `len`. Check: `cove test --filter fmt_test::long_texts` passes.
6. **Measure.** With nothing heavy running, in `tests/std`, run `cove test --bench --filter against_strto` three
   times and keep the lines. Each run's `strtod` line of the long texts must show a factor of at least `1.00x
   parse_double`. Then run the opt-in check, `cove test --bench --filter fmt_test::check_`, alone: it passes.
7. **Decisions.** Follow `## Documentation Impact` for `.agents/ssot/std-fmt.md`, `.agents/ssot/errors.md` and
   `.agents/ssot/README.md`.
8. **Docs.** Follow the rest of `## Documentation Impact`, with the step 6 numbers. Check: `make docs` builds with
   `--strict`.
9. **The whole suite.** Run `make test` through the memory-guarded wrapper, one heavy run at a time.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `lib/std/fmt.cove` |
| Modify | `lib/std/error.cove` |
| Modify | `tests/std/source/fmt_test.cove` |
| Modify | `tests/std/source/error_test.cove` |
| Modify | `docs/std/fmt.md` |
| Modify | `docs/std/error.md` |
| Modify | `docs/rationale.md` |
| Modify | `ROADMAP.md` |
| Modify | `NOTES.md` |
| Modify | `.agents/ssot/std-fmt.md` |
| Modify | `.agents/ssot/errors.md` |
| Modify | `.agents/ssot/README.md` |

---

## Expected Behaviour

All of these are unit tests in `tests/std`; "none" means `(Error){}`.

**A bad base** (`a_base_must_be_2_to_36`, the branch without asserts; with asserts it still expects the abort printing
`base >= 2 && base <= 36`):

| Call | Value | Error |
| --- | --- | --- |
| `parse_uint("0", 1)` | 0 | `INVALID_RADIX` |
| `parse_uint("1", -3)` | 0 | `INVALID_RADIX` |
| `parse_uint("z", 37)`, `parse_uint("!", 37)` | 0 | `INVALID_RADIX` |
| `parse_uint("", 1)` | 0 | `INVALID_RADIX`, over `INVALID_NUMBER` |
| `parse_uint("99999999999999999999", 0)` | 0 | `INVALID_RADIX`, over `OUT_OF_RANGE` |
| `parse_int("0", 1)`, `parse_int("1", -3)` | 0 | `INVALID_RADIX` |
| `parse_int("-z", 37)` | 0 | `INVALID_RADIX` |
| `parse_uint("z", 36)`, `parse_int("-z", 36)` | 35, -35 | none |

The base 36 rows pass today; they show the edge of the check.

**Error texts** (`error_test`): `message((Error){ INVALID_RADIX, STD })` is `"invalid radix"`; code 9 in `STD` gives
`"error 9 in domain 2"`.

**The exact path alone** (`exact_path_matches_strtod`, white-box). For every text of `generated_texts` over
`GENERATED_ROUNDS` rounds, with `want` the bits of `strtod`'s result without the sign, and `d` from
`fmt::scan_decimal`:

- when `want > 0`: `exact_bits(&d, want - 1, &DOUBLE_FORMAT) == want`;
- when `want` is below infinity's bits: `exact_bits(&d, want, &DOUBLE_FORMAT) == want`;
- the same for `strtof`, `FLOAT_FORMAT` and its infinity.

Zero, the subnormals and infinity are included; the old test's range limit goes.

**Ties** (`exact_path_decides_ties`, white-box): the three rows of the table in `## Internal Structure`, each with its
`below` and the result shown, for `DOUBLE_FORMAT`.

**The hard-case corpus** (`parses_hard_cases`): its new row, `1.1754943508222875079687365372222456778187e-38`,
parses as `FLT_MIN` and as the double `strtod` gives, with no error. In a build with asserts it passes the new
`assert(next == bits + 1)`.

**Long texts** (`long_texts_match_strtod`): each of the 64 texts of `long_halfway_texts` parses to `strtod`'s bits
with no error.

**Unchanged:** every other test of `fmt_test` passes as it is, `long_inputs_round_exactly` and
`generated_texts_match_strtod` included.

**Measured by hand** (step 6): `parse_long_texts_against_strtod` shows `parse_double` at least as fast as `strtod`;
the opt-in `check_every_float` and `check_random_doubles` pass.

---

## Verification

- Size, against the commit the implementation branch starts from (`START`, the tip of `feature/std-number-parsing`
  then):
    - `git diff START -- lib/std/fmt.cove | grep '^+[^+]' | sed 's/^+//' | grep -cvE '^\s*($|//|/\*|\*)'` gives at
      most 90;
    - `git diff --numstat START -- lib/std/fmt.cove` shows at most 115 added lines;
    - `git show HEAD:lib/std/fmt.cove | grep -cvE '^\s*($|//|/\*|\*)'` is at most 5 more than the same for `START`;
    - `lib/std/error.cove`: 2 added lines.
- `grep -n 'Ported from fast_float' lib/std/fmt.cove` still lists the ten functions it listed; `exact_bits` is not
  among them.
- `tests/std`: `cove test`, `cove test --release` and `cove test --release --cflag -UNDEBUG` pass, each with `-Werror`
  and the strict flags of [tests/run.sh:42](../tests/run.sh#L42), one at a time.
- The success criterion: in `tests/std`, three runs of `cove test --bench --filter parse_long_texts_against_strtod`
  each show the `strtod` line at `1.00x parse_double` or more. The prototype expects about 0.35 µs against 0.63.
- The opt-in exhaustive check, alone: `cove test --bench --filter fmt_test::check_` in `tests/std` passes.
- `bash tests/project/test_vscode.sh` (through `make test`) finds a doc comment on every new declaration.
- `make docs`, then `make test` through the guarded wrapper.

---

## Documentation Impact

- **`docs/std/fmt.md`:**
    - lines 190-191: replace "without them, a base below 2 reads no text, and one above 36 reads the 36 digits in that
      base" with "without them, it gives `INVALID_RADIX` (an invalid radix, the base) and 0,
      whatever the text";
    - _Results and errors_ (line 219): "The three codes are"; a row `| a base outside 2 to 36: INVALID_RADIX | 0 | (no
      base) |` after the success row; and before "`INVALID_NUMBER` wins", the sentence "`INVALID_RADIX` wins over
      both, since the base is checked before the text is read.";
    - _Cost of parsing_: in the `parse_uint` row, "the base `assert` in builds with asserts, a compare of the base
      without"; in the `parse_double` row, replace from "the exact path:" to the end with "the exact path: about 700
      bytes of stack and big-integer arithmetic over the digits down to the halfway point's last, at most 768, about
      <step 6> µs for 781-digit texts near a halfway point, where glibc's `strtod` takes <step 6> µs"; the
      `parse_float` row: "as `parse_double`, with at most 113 digits on the exact path";
    - the benchmark paragraph (line 244) and its console block: add the long texts, "and 64 texts of 781 digits, each
      the exact halfway point between two doubles from 1e-300 to 1e270", and their two lines;
    - _How parsing is checked_ (line 255): replace "an exact division of big integers decides, reading at most 769
      significant digits for a `double` and 114 for a `float`: every point halfway between two values has fewer, so
      the digits after them only say whether the value is above such a point" with "the digits decide against the
      point halfway between the two results: the digits down to that point's last are read as a big integer and
      compared with it, scaled by a power of five, as fast_float's digit comparison does, and the digits after only
      say whether the value is above it"; and in the list of tests, "the exact path alone on the same texts, with
      each value's neighbour below as its candidate".
- **`docs/std/error.md`:** after line 97, `| INVALID_RADIX | std's code 8: a number base (radix) outside the ones the function
  reads ([std::fmt](fmt.md#parsing-numbers)) |`, with the backticks of the rows above.
- **`docs/rationale.md`:**
    - line 1406: replace "an exact division of big integers takes over, new code whose correctness is its arithmetic
      and a bound on the digits that can matter; fast_float's own fallback is several times its size" with "the digits
      are compared with the point halfway between the results for the first 19 digits and the next number up, as
      fast_float's digit comparison does, but reading only the digits down to that point's last, which makes it
      faster than `strtod` on long texts";
    - line 1408: the cost sentence's "1 KB of stack and about 2.5 µs at 781 digits, where `strtod` takes 0.6" becomes
      the step 6 numbers with "about 700 bytes of stack";
    - line 1455: replace the bullet with two: "fast_float's digit comparison as written: it computes its candidate
      again and reads up to 769 digits whatever the value, 0.85 µs on 781-digit halfway texts where `strtod` takes
      0.63"; and "an exact division of big integers, a quotient bit at a time, the first version: 2.5 µs on the same
      texts".
- **`ROADMAP.md`** line 36: "a port of fast_float with an exact big-integer path, integers in a base." becomes "a port
  of fast_float with an exact big-integer path, faster than `strtod` on long texts
  (`plans/implemented/std-parsing-follow-ups.md`), integers in a base."
- **`NOTES.md`:** a row after line 41, `| std::fmt parsing follow-ups: a digit comparison for long texts, faster than
  strtod, and INVALID_RADIX | [std-parsing-follow-ups.md](plans/implemented/std-parsing-follow-ups.md) |
  feature/std-parsing-follow-ups |`, with the backticks of the rows above.
- **`.agents/ssot/std-fmt.md`:**
    - _Decisions_: add "Parsing follow-ups (user decisions, 2026-12-05): the long-input path is the fastest correct
      one, at least as fast as glibc's `strtod` on long texts near a halfway point, which a benchmark checks; a
      misused base gets its own std error code, `INVALID_RADIX`, since `INVALID_NUMBER` blamed the text and
      `INVALID_BASE` would be too easy to confuse with `INVALID_BASE64`.";
    - _Plan choices_, the `std-number-parsing` paragraph: "(an `assert`; without asserts a base below 2 reads no text
      and one above 36 reads the 36 digits)" becomes "(an `assert`; without asserts `INVALID_RADIX`)", and the sentence
      on `exact_bits` ("When more than 19 significant digits … since every halfway point has fewer.") becomes
      "When more than 19 significant digits leave Eisel–Lemire's results for `w` and `w + 1` apart, `exact_bits`
      decides between them (plan `std-parsing-follow-ups`).";
    - a new paragraph, "Plan choices, not the user's and open to change (plan `std-parsing-follow-ups`)": the
      comparison with the halfway point between the two results, which are one apart (asserted); the digits read down
      to that point's last digit, at most 768, `FloatFormat` without `max_digits`; powers of five 27 per step from
      `POWERS_OF_FIVE`; eight digits per step; `Big` of 41 limbs; `parse_bits` compares bits; the benchmark of 64
      781-digit halfway texts; `INVALID_RADIX` (8) checked before the text, its text `"invalid radix"`, the assert kept;
    - _Known gaps_: remove the line "The exact path is slower than glibc's `strtod` …".
- **`.agents/ssot/errors.md`**, _Plan choices_: add "`INVALID_RADIX` (8) in `STD`, from the parsing follow-ups plan
  (2026-12-05): a number base (radix) outside what a parser reads. That a misused base has a code of its own, and its
  name `INVALID_RADIX`, which keeps it apart from `INVALID_BASE64`, are the user's decisions (2026-12-05); its text
  `"invalid radix"` is a plan choice."
- **`.agents/ssot/README.md`** line 44: "`INVALID_NUMBER` and `OUT_OF_RANGE`" becomes "`INVALID_NUMBER`,
  `OUT_OF_RANGE` and `INVALID_RADIX`".
- No change to the spec, the tour, `docs/from-c.md`, the README, `docs/std/README.md` or `ARCHITECTURE.md`: what
  they say stays true.

---

## Potential Challenges

- **A wrong cut passes the samples.** Keep `cut = min(e - 1, 0)` exactly: a prototype with `min(e, 0)` failed 11,000
  of 110,000 checks, and so did one three digits higher.[^prototype]
- **The tie at `DBL_MAX`.** `below + 1` is infinity's bits and `H = 2^1024 - 2^970`; the corpus's tie above `DBL_MAX`
  already checks it, through the same comparison.
- **The `Big` asserts.** They run only with asserts, so run the `--release --cflag -UNDEBUG` pass of `tests/std` after
  step 4, not only the debug one.
- **A noisy benchmark.** Run step 6 with nothing else heavy running, as the opt-in check is run, and record all three
  runs if they differ.
- **`Str parts[2] = { … }`.** Two `Str` values in braces are not brace elision; the prototype compiled it under the
  strict flags with `-Werror`.

---

## Critical Files

- [lib/std/fmt.cove](../lib/std/fmt.cove): `parse_digits` (534), `FloatFormat` (603), the scanner helpers
  `read_eight` and `parse_eight_digits` (633, 650), `eisel_lemire` (803), `Big` and its helpers (858-950), the
  current exact path (952-1050), `parse_bits` (1057).
- fast_float at `7b546290044a3ad1f44ca7a36f42356048cc4f57`, `include/fast_float/digit_comparison.h`:
  `negative_digit_comp`, `positive_digit_comp` and `digit_comp`, the precedent for the comparison.
- [plans/implemented/std-number-parsing.md](implemented/std-number-parsing.md) on the branch: the port map, the digit
  cut footnote and the Implementation Notes (`BIG_LIMBS` is an enum, not a `constexpr`).
- [tests/std/source/fmt_test.cove](../tests/std/source/fmt_test.cove): `generated_texts` (804), `RoundTexts` (791),
  `exact_path_matches_strtod` (880), `parse_double_against_strtod` (1063), `a_base_must_be_2_to_36` (553).
- [lib/std/error.cove:30](../lib/std/error.cove#L30) and
  [tests/std/source/error_test.cove:83](../tests/std/source/error_test.cove#L83).
- [lib/std/bench.cove](../lib/std/bench.cove): how `compare` prints the factor the criterion reads.

---

## Non-Goals

- **A table of large powers of five.** A 600-byte table of `5^(64 × 2^j)` with a big-by-big multiply measured no
  faster: with the cut, the powers of five are rarely the larger cost.[^table-rejected]
- **Karatsuba or other sub-quadratic multiplication.** The operands are at most 40 limbs, where schoolbook wins.
- **A faster float exact path of its own.** Floats take the same code with their constants; at most 113 digits.
- **Changing the grammar, the other codes or the fast path.** `scan_decimal`, `truncate_mantissa` and `eisel_lemire`
  stay as ported.
- **Dropping the base assert.** The brief's proposal to keep it is kept; see _`INVALID_RADIX`_.

---

## Addendum: Measurements

Measured on 2026-12-05 on this machine, with clang 20 at `-O2`, `-flto=auto` and `-DNDEBUG`, as cove's release profile
builds, on the 64 texts of _A benchmark of long halfway texts_, 2,000 rounds each, beside a test run that shared the
machine. Times are per text. Variants 2 to 7 are the generated C of the branch's `lib/std/fmt.cove` with `exact_bits`
replaced; variant 8 is the Cove code of `## Internal Structure`, built by `cove build` with the strict flags.

| # | Variant | parse | `strtod` |
| --- | --- | --- | --- |
| 1 | fast_float `7b54629`, its own `from_chars` (C++20) | 0.82 to 0.89 µs | 0.61 to 0.70 µs |
| 2 | the branch's exact division | 2.53 to 2.58 µs | 0.65 to 0.70 µs |
| 3 | comparison with `H`, 769 digits read one at a time | 1.05 to 1.08 µs | 0.63 to 0.64 µs |
| 4 | 3, eight digits per step | 0.70 to 0.73 µs | 0.62 to 0.66 µs |
| 5 | 4, digits cut at `H`'s last digit (chosen) | 0.36 µs | 0.61 to 0.63 µs |
| 6 | 5, with a table of `5^(64 × 2^j)` | 0.38 to 0.41 µs | 0.67 to 0.70 µs |
| 7 | 5, one digit per step | 0.40 to 0.42 µs | 0.63 to 0.66 µs |
| 8 | 5 in Cove, built by `cove` | 0.33 to 0.35 µs | 0.63 to 0.66 µs |

Without any exact path (wrong results), the same texts take 0.10 µs: scanning 781 digits and two Eisel–Lemire
conversions. Correctness of variant 8, against glibc's `strtod` and `strtof`: 11.0 million texts through
`parse_double` and `parse_float` and 36.9 million white-box calls with `below` at the answer and one below, with
asserts on, no failure; 440,000 texts under ASan and UBSan, no report. The texts: random doubles at 17 and 26 digits,
halfway points between doubles at 800 digits and floats at 121, each also with a `1` after its digits and with its
last digit lowered and 300 `9`s, halfway points below doubles at 781 digits, random digit strings of 1 to 40 digits
with exponents from -370 to 349, powers of two at 41 digits, the 2^-1075 tie, the ties at `DBL_MAX` and at the
largest subnormal, and the 64 benchmark texts. The largest operand seen was 2,550 bits.

---

## Implementation Notes

- **Measurements differ from the plan's, the criterion holds.** On the 64 texts of `long_halfway_texts`, three runs of `cove test --bench --filter against_strto` in `tests/std`, with nothing else heavy running, gave `parse_double` 483.65, 487.48 and 505.30 ns against `strtod`'s 1021.63, 1022.84 and 1086.55, the `strtod` line at 2.11x, 2.1x and 2.15x `parse_double`; three more after the audit's fixes (the benchmark's labels changed, the library did not) gave 488.10, 489.17 and 514.20 ns against 1043.87, 1036.64 and 1084.60, at 2.14x, 2.12x and 2.11x. The plan's 0.34 µs against 0.63 came from the planner's scratch texts, which did not survive; the same benchmark with the start point's `exact_bits` (a scratch copy of `lib` and `tests/std`, its white-box tests removed) gave 4.40 µs against `strtod`'s 1.03, where the plan's texts gave 2.5 against 0.63, so these texts are harder for both parsers, by about the same factor. The documents give the second of the later runs: about 0.5 µs against 1.0 for the exact path, 4.4 against 1.0 for the old division; fast_float's 0.85 against 0.63 stays as the plan measured it, beside its own `strtod` time.
- **The benchmark texts' powers of ten.** `long_halfway_texts` multiplies a `long double` scale by 10^9 per text instead of calling `pow(10, 9i)`, which overflows a double from `i = 35`; the doubles are the plan's formula rounded once more in a `long double`, and each text is still the exact halfway point of its double.
- **The console block is one run.** `## Documentation Impact` asks to add the long texts' two lines; the block now holds all six lines of one run, rather than two new lines beside the start point's older four, and the rationale's 18.4 ns against 87.9 becomes that run's 19.6 against 96.4, so the page and the rationale quote the same run. The rationale's Simple Decimal Conversion bullet compared it with "the division"; it now names the digit comparison.
- **Small departures from `## Internal Structure`.** `BIG_LIMBS`'s comment, the plan's text, is a `/** … */` block on the line above the enumerator, since beside it the line passes 120 columns. The base check's `36` has a comment (ten digits and 26 letters, as `digit_value` reads them), as the conventions ask of a literal. `has_nonzero_digit` loops while `digits.len - i >= 8`.
- **Extra test rows.** `a_base_must_be_2_to_36` also checks `parse_int("99999999999999999999", 0)`, the row of `### INVALID_RADIX`'s table that `## Expected Behaviour` leaves out.
- **Commits.** The two follow-ups are independent functionalities, so each has its code commit and its documentation commit; the decision files, ROADMAP.md and NOTES.md are one record commit, as the number parsing plan's were.
- **Test-first.** The error and base tests failed before the code (a missing `INVALID_RADIX`, then the old codes for each bad base). The white-box tests were written before the new `exact_bits`, against its new signature. A mutated copy that cut at `min(e, 0)` failed 4,282 checks of `fmt_test`.
- **Size.** Against the start point `477eb8f8`, `lib/std/fmt.cove` adds 80 code lines (budget 90) and 110 lines in all (115), net -3 code lines (at most +5); `lib/std/error.cove` adds 2 (2). `grep 'Ported from fast_float'` still finds the ten functions.
- **Opt-in run.** Alone, in a scratch copy of `tests/std`: `cove test --bench --filter fmt_test::check_` passed before the audit, `check_every_float` in 207 s and `check_random_doubles` in 94 s on 24 CPUs, and again on the final code, after the last audit fixes, in 208 s and 88 s; the page's timing paragraph gives the final run's times.

- **Audit round 1, the precedence over OUT_OF_RANGE.** The plan's row `parse_uint("99999999999999999999", 0)` could not show `INVALID_RADIX` winning over `OUT_OF_RANGE`: with base 0 the old code failed on the first character with `INVALID_NUMBER`. Invariant restored: the base is checked before any character, so a bad base gives `INVALID_RADIX` whatever the text, and a test pins it for each code it wins over. Only a base above 36 reads far enough to overflow (`digit_value` reads up to 35), so `a_base_must_be_2_to_36` adds `parse_uint("zzzzzzzzzzzzzzzzzzzz", 37)` and `parse_int("-zzzzzzzzzzzzzzzzzzzz", 37)`, which the start point's code reads as `OUT_OF_RANGE`; the base-0 rows stay, without the comment that claimed the precedence.
- **Audit round 1, the edges of the halfway point.** No test reached `exact_bits` at the 2^-1075 tie, at the step from subnormal to normal, or at a step to the next power of two, the cases the design's one rule claims to cover; random texts almost never land there. Invariant pinned: `H = (2m + 1) × 2^(e - 1)` from `below`'s own significand and exponent, for every `below` from 0 to infinity's neighbour. The new test `exact_path_crosses_the_edges` writes the halfway point from 0, the smallest and the largest subnormal, and the values below 1.0 and 2^53 (for floats 2^24) to their next values up, that text with a `1` after its digits, and a value just below the halfway point (its last digit that is not 0 lowered, the zeros after it made 9s), and checks the exact path from both candidates and both parsers against `strtod` and `strtof`. The text just below is what catches a halfway point taken from `below + 1`'s significand, `(2m' - 1) × 2^(e' - 1)`, which agrees everywhere but at a step to a power of two, and there only rounds such a value the wrong way: a mutated copy built that way passed the three exact-path tests with the halfway and the `1` texts alone, and with the text just below fails `exact_path_crosses_the_edges`, and `parses_hard_cases`, whose corpus already reached such a value through `parse_double`. The halfway texts come from one helper, `write_halfway`, which `generated_texts` now uses too, its float texts written as `%.120Le`, the same digits.
- **Audit round 1, advisory fixes (pending the user's review).** The long-text benchmark's labels say `781 digits`, as `std::bench`'s page and `map_test` name their inputs, so its lines differ from the random doubles' in the output and on the page; the page's console block and the three criterion runs below come from the run after that change. `docs/std/fmt.md` states the precedence after the codes it wins over and says the exact-path test uses each value and its neighbour below as candidates; the rationale says fast_float's 0.85 µs was measured on the texts the design was first measured on; `error_test.cove`'s import list is wrapped within 120 columns. Left as is: `exact_bits`' doc comment does not bound how far from the halfway point a value may lie, though a text such as `1e-2000` with `below` 0 would pass `Big`'s limbs (a debug assert stops it); `parse_bits` only passes values within a factor of `1 + 10^-18` of the halfway point, and the white-box tests stay within e-360 to e339, as the start point's division had the same kind of limit.

- **Audit round 2.** Both round 1 findings closed, nothing blocking. Advisory fixes made (pending the user's review): `docs/std/fmt.md`'s list of checks names the edge texts; `generated_texts`' doc comment says `%.120Le`, as `write_halfway` now writes the float texts; the edge test's comment names 2^24 for floats.
- **Audit round 3 (final).** One BLOCKING item, of round 1's tree: `BIG_LIMBS`' comment was a `//` line above the enumerator, which the compiler takes as its doc comment but `docs/std/README.md`'s rule does not allow (a `/** … */` block above, or a `//` at the end of the line); it is now a `/** … */` block, the rule restored with no change to what the index shows. Advisory fix made (pending the user's review): `parse_uint`'s cost row says the base is compared in every build and asserted in builds with asserts. Left as is: `exact_bits`' doc comment states no bound on how far from the halfway point a value may lie (round 1's note); `long_texts_match_strtod` checks `parse_double` only, as the plan asks. The cap of three rounds was reached, so these fixes had no further review round; `tests/std` passed in all three builds and the opt-in check ran again after them.

## Notes

[^prototype]: The prototype lives in the planner's scratch directory, which will not last; the Addendum gives its
    numbers. It was built in two forms: a copy of the generated C of the branch's `std::fmt` with `exact_bits`
    replaced, to compare variants, and a copy of the branch's `lib/std` with the code of `## Internal Structure`, built
    by `cove build` with `-Werror` and the strict flags, then run with a C harness. It also changed `parse_bits` and
    `parse_digits` as this plan does. Mutations: cutting at `min(e, 0)` failed 11,483 of 110,846 checks, ignoring
    `truncated` failed 5,942, and cutting three digits higher failed 11,680.

[^adjacent]: The scanner keeps the first 19 significant digits as `w`, so `w >= 10^18`, and the true value lies in
    `[w × 10^q, (w + 1) × 10^q)`. The two ends differ by a factor below `1 + 10^-18`, while neighbouring doubles
    differ by at least `2^-53` relative (floats by more, subnormals by more still). So at most one rounding boundary
    lies between the ends, and rounding is monotonic: the result is `bits` or `next`, and bits of positive values
    count up with the value, through the subnormals, the step to normal and the step to infinity. Hence
    `next == bits + 1` when they differ, which the new `assert` states.

[^ff-measured]: fast_float at `7b54629`, compiled with clang++ 20 at `-O2`, parsed the 64 texts in 0.82 to 0.89 µs
    each against `strtod`'s 0.61 to 0.70 µs, with no wrong result. Its `digit_comp` reads up to 769 digits for every
    value, builds the candidate again with `compute_error` and a second scaled form, and multiplies by large powers
    of five from a table. Porting `digit_comparison.h` and the half of `bigint.h` it needs is about 150 more lines in
    Cove and would land near fast_float's own time.

[^cut-proof]: Let `V_t` be the value of the digits at `10^cut` and above, a multiple of `10^cut`, and `H` a multiple
    of `10^cut` too. The value lies in `[V_t, V_t + 10^cut)`. If `V_t < H`, then `V_t + 10^cut <= H`, so the value is
    below `H`. If `V_t > H`, so is the value. If `V_t == H`, the value is `H` exactly when every dropped digit is 0,
    else above it. For `e - 1 >= 0`, `H` is an integer and `cut = 0` works. The digits read are at most
    `first digit's power - cut + 1`, largest at the smallest normal double: `-308 + 1075 + 1 = 768`. This is the
    same bound as the old 769-digit cut, which was the worst case for every value.

[^pow5]: `5^27` is about `2^62.7`, so each step uses nearly a whole limb; `10^19` in the old `big_mul_pow10` is
    `2^63.1` but carries the factor `2^19` the shift can supply instead, so the operands are smaller by
    `|p|` bits. A loop computing `5^r` would save the 28-entry table at about 26 multiplies per call; the table
    follows `POWERS_OF_TEN`.

[^swar]: Variant 7 of the Addendum, one digit per step, took 0.40 to 0.42 µs against 0.36 to 0.38 for eight per step.
    The helpers exist already for the scanner, so the step adds one branch.

[^limbs]: The other side is `(2m + 1) × 5^-p` with `2m + 1 < 2^54` and `-p <= 1075`, below 2,552 bits; `n`, scaled,
    is within one bit of it, and 768 nines are 2,552 bits. Every intermediate value is smaller than the final one,
    since the numbers only grow. The prototype's largest was 2,550 bits over 1.1 million texts. `big_mul_add` asserts
    `len < BIG_LIMBS` before it adds a limb and `big_shift_left` asserts `len + words < BIG_LIMBS`, so 40 limbs of
    operand need 41.

[^pairs]: Found by the prototype's assert on `1.1754943508222875079687365372222456778187e-38`. The old code gave the
    right answer, since the division is exact, but spent the exact path on it. Comparing bits is what the result
    depends on, and it makes the `assert` hold.

[^bench-inputs]: These are the 64 texts of the scratch program behind the number parsing plan's Implementation Notes
    ("2.47 µs each against `strtod`'s 0.62"), which were not in the repository. The values run from about 1e-300
    to 1e270, so the digits that decide range from about 750 to 54 and back up to 269; `%.780Le` pads the halfway
    point's digits with zeros to 781. Every text is an exact tie, the hardest case: the comparison runs to the last
    limb.

[^name]: The user chose `INVALID_RADIX` over `INVALID_BASE`, which is too easy to confuse with `INVALID_BASE64`.

[^precedence]: Checking the base after the text would report `INVALID_NUMBER` for `parse_uint("z", 37)` and
    `OUT_OF_RANGE` for a long text, both about the text, while the call is wrong whatever the text holds. The check is
    one compare per call, before the loop.

[^assert]: The brief proposed keeping it. The alternative, no assert and `INVALID_RADIX` in every build, would make the
    test the same in every run, but a misused base is a bug in the caller, and std's precedent stops such a bug in
    debug builds. The assert stays in the public functions rather than moving into `parse_digits`, because a failed
    Cove assert prints the function it is in.

[^table-rejected]: Variant 6 of the Addendum. With the cut, a value near 1e-300 needs about 750 digits and `5^1075`,
    both quadratic, while most values need far fewer digits and a small power or none; the table only shortens the
    power's side, by about 700 limb multiplies at the extreme.
