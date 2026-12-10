---
depends-on: [std-licence-notes]
---

# Faster Integer Parsing and Formatting — Implementation Plan

## Overview

`std::fmt`'s integer parsing and formatting trail their fastest contenders in `bench/compare`. `parse_int` takes 10.39 ns where Rust's `str::parse` takes 6.52 (0.627), and `format_int` takes 5.54 ns where Rust's `itoa` takes 4.46 (0.804), at default flags ([docs/performance.md:105-108](docs/performance.md#L105), [line 97](docs/performance.md#L97)). This plan makes two changes in [lib/std/fmt.cove](lib/std/fmt.cove), both of which the user chose on 2026-12-09:

1. **`parse_digits`** ([lib/std/fmt.cove:846](lib/std/fmt.cove#L846)), which `parse_int` and `parse_uint` share, gets a base-10 path for texts of 1 to 19 digits. It reads eight digits a step with the helpers the float parser already has, then one digit a step, with no range check per digit and one compare against the limit at the end.
2. **`write_digits`** ([lib/std/fmt.cove:82](lib/std/fmt.cove#L82)), which `format_uint` and `format_int` share, writes four digits a step instead of two.

In the prototypes, `parse_int` went from 11.3 to 5.7 ns (1.22 against `str::parse`) and `format_int` from 5.9 to 4.95 ns (0.95 to 0.97 against `itoa`) ([Addendum: Measurements](#addendum-measurements)). Every result and error code stays as it is today.

**This plan is written against commit `e25d0d90`**, the tip of the unmerged stack (branch `feature/std-licence-notes`), whose `lib/std/fmt.cove`, `docs/std/fmt.md`, `tests/std/source/fmt_test.cove` and `docs/performance.md` differ from `main`'s. Every line number below is that commit's.

**Budget: 30 lines of code in `lib/std/fmt.cove`**, counted by the formula in `## Verification`: non-blank lines that are not comment-only, closing-brace lines included. The estimate is 26: 18 for the parse path and 8 for the four-digit loop. With comments and blank lines it is about 40. Tests and documents are outside the budget.

---

## Decisions Made by the User (2026-12-09)

- **Both fixes**, as the study of the rows where std trails proposed them: the base-10 parse path with the eight-digit step, and four digits a step in `write_digits`.
- **Behaviour stays exactly as today:** other bases, signedness, `INVALID_NUMBER`, `OUT_OF_RANGE` and `INVALID_RADIX`, and every edge (an empty text, a sign alone, 19 and 20 digits, `INT64_MIN`, overflow by one). `tests/std`'s fmt tests keep passing and gain cases at the new paths' edges.
- **Benchmark figures:** this plan adds no rows to `docs/performance.md`. One full refresh runs at the end of the stack. The plan checks the figures that documents quote.

---

## Architecture Decisions

### The base-10 path sits in `parse_digits`, after the base check

The new path is a block at the top of `parse_digits`, after the `INVALID_RADIX` check and before today's loop. It runs when `base == 10` and `text.len` is from 1 to 19. Any other text, and every other base, takes today's loop, unchanged.[^why-19]

The path's precedent is the float parser's scan of the integer part, [lib/std/fmt.cove:1033](lib/std/fmt.cove#L1033): eight digits a step while `is_eight_digits` holds, then one digit a step. Its loop shape, an index `i` stepping by 8, follows `has_nonzero_digit` at [lib/std/fmt.cove:1264](lib/std/fmt.cove#L1264).

| Text | Base | Path | Result |
| --- | --- | --- | --- |
| `"42"` | 10 | new: two single digits | 42 |
| `"9999999999999999999"` (19 digits), `parse_uint` | 10 | new: two steps of eight, three single digits | 9999999999999999999 |
| the same text, `parse_int` | 10 | new: the compare at the end | `OUT_OF_RANGE` |
| `"1234567x9"` | 10 | new: the eight-byte test fails, single digits find `x` | `INVALID_NUMBER` |
| `""`, and `"-"` (empty after the sign) | 10 | today's loop: length 0 | `INVALID_NUMBER` |
| `"18446744073709551616"` (20 digits) | 10 | today's loop | `OUT_OF_RANGE` |
| `"12345678"` | 8 | today's loop | `INVALID_NUMBER` (`8` is no digit of base 8) |

### `INVALID_NUMBER` still wins over `OUT_OF_RANGE`

The path returns `INVALID_NUMBER` at the first byte that is not a digit. It compares the value with `limit` only after every byte has been read. So a text that has a bad byte is `INVALID_NUMBER` whatever its digits spell, as `parse_digits`'s doc comment promises. Both failures give the value 0, as today.

### `write_digits` writes four digits a step while `v >= 10000`

Each step divides by 10,000 once and splits the remainder, below 10,000, into two pairs with a multiply and a shift: `high = quad * 5243 >> 19` is `quad / 100` for every `quad` below 10,000.[^5243] The two pairs come from `DIGIT_PAIRS`, as today. After the loop, `v` is below 10,000, so one pair is written while `v >= 100`, then today's last one or two digits. The precedent is today's loop, with Rust's `itoa`'s step size.[^itoa]

| `v` | Steps | Text |
| --- | --- | --- |
| 7 | the last digit | `7` |
| 12345 | one step (`2345`), then the last digit (`1`) | `12345` |
| 18446744073709551615 | four steps (`1615`, `0955`, `7370`, `4467`), one pair (`44`), the last pair (`18`) | `18446744073709551615` |

In the step that writes `4467`, `high` is `4467 * 5243 >> 19` = 44, and the low pair is `4467 - 4400` = 67.

### The eight-digit helpers stay where they are

`read_eight`, `is_eight_digits` and `parse_eight_digits` stay at [lib/std/fmt.cove:949-975](lib/std/fmt.cove#L949), below `parse_digits`. Cove resolves module-level names in any order, and the prototype compiled with them there. The comment that opens the parsers ([lib/std/fmt.cove:828-831](lib/std/fmt.cove#L828)) says that the integers are Cove's own code. It now names the eight-digit step as fast_float's, since that code is under the Boost notice at the top of the file.

---

## Public API

No signature changes. `parse_int`, `parse_uint`, `format_int` and `format_uint` keep their signatures, results and error codes. The changed functions are `static`.

---

## Internal Structure

### `parse_digits`'s new block

It goes between the `INVALID_RADIX` check ([lib/std/fmt.cove:847-849](lib/std/fmt.cove#L847)) and `uint32_t digits = (uint32_t)base;` ([line 851](lib/std/fmt.cove#L851)), with a blank line on each side:

```cove
    if (base == 10 && text.len > 0 && text.len <= 19) {    // 19 decimal digits cannot pass UINT64_MAX
        uint64_t value = 0;
        size_t i = 0;

        for (; text.len - i >= 8 && is_eight_digits(read_eight(text.data + i)); i += 8) {    // 8: read_eight's bytes
            value = value * 100000000 + parse_eight_digits(read_eight(text.data + i));    // 10^8: eight digits
        }

        for (; i < text.len; i++) {
            uint32_t digit = (uint32_t)(unsigned char)text.data[i] - '0';

            if (digit >= 10) {
                return 0, (Error){ error::INVALID_NUMBER, error::STD };
            }

            value = value * 10 + digit;
        }

        if (value > limit) {
            return 0, (Error){ error::OUT_OF_RANGE, error::STD };
        }

        return value, (Error){};
    }
```

A byte below `'0'` wraps around in `uint32_t` and fails `digit >= 10`, as in `digit_value`.

### `write_digits`'s new loop

Today's `while (v >= 100)` ([lib/std/fmt.cove:83](lib/std/fmt.cove#L83)) becomes `if (v >= 100)`, with the same body. The new loop goes before it:

```cove
    while (v >= 10000) {    // four digits a step: one division by 10^4 in the chain, then two pairs from 32 bits
        uint32_t quad = (uint32_t)(v % 10000);
        v /= 10000;
        uint32_t high = quad * 5243 >> 19;    // quad / 100 for quad below 10^4: 5243 = 2^19 / 100 + 1
        end -= 4;
        memcpy(end, DIGIT_PAIRS + high * 2, 2);
        memcpy(end + 2, DIGIT_PAIRS + (quad - high * 100) * 2, 2);
    }

    if (v >= 100) {
        end -= 2;
        memcpy(end, DIGIT_PAIRS + v % 100 * 2, 2);
        v /= 100;
    }
```

The rest of the function, the last one or two digits, is unchanged.

---

## Ordered Implementation Steps

The prototypes are in `/tmp/claude-1000/s/900594461387/scratchpad/fmtint/`: `lib/std/fmt.cove` with both changes and `tests-std/source/fmt_test.cove` with step 3's tests. That is scratch space and may be gone; the snippets above and in step 3 are complete without it.

1. **`lib/std/fmt.cove`, formatting.**
   - Add the loop of `## Internal Structure` to `write_digits` and turn its `while (v >= 100)` into `if (v >= 100)`.
   - Rewrite `write_digits`'s doc comment ([line 81](lib/std/fmt.cove#L81)): "Writes the digits of `v` backwards, ending just before `end`: four at a time while at least five are left, as two pairs from `DIGIT_PAIRS`, then a pair and the last one or two."
   - Rewrite `DIGIT_PAIRS`'s doc comment ([line 59](lib/std/fmt.cove#L59)): "The two digits of each number from 0 to 99, at twice the number: integers are written a pair at a time."
   - Check: `grep -n 'two digits per step' lib/std/fmt.cove` finds nothing.
2. **`lib/std/fmt.cove`, parsing.**
   - Add the block of `## Internal Structure` to `parse_digits`.
   - Add to `parse_digits`'s doc comment ([lines 841-845](lib/std/fmt.cove#L841)), as its last sentence: "Base 10 with 1 to 19 digits, which cannot pass `UINT64_MAX`, reads eight digits a step and compares with `limit` once, at the end."
   - In the comment at [line 830-831](lib/std/fmt.cove#L830), replace "The integers are Cove's own code." with "The integers are Cove's own code, but for base 10's eight-digit step, fast_float's `is_eight_digits` and `parse_eight_digits` below."
   - Check: `flock /tmp/claude-1000/s/900594461387/scratchpad/heavy.lock cove test --filter fmt_test` in `tests/std` passes, before step 3's tests are added.
3. **`tests/std/source/fmt_test.cove`, new tests.** Add the two tests below. Then check that `flock … cove test --filter fmt_test` in `tests/std` passes. Also check, once, that the new tests pass on a copy of `lib/` without steps 1 and 2 (`COVE_HOME=<that copy>`): the tests pin today's behaviour, so they pass before and after.
   - After `formats_integers_at_every_length` (it ends at [line 70](tests/std/source/fmt_test.cove#L70)), add `check_like_printf` and `formats_every_group_of_four_digits`:

     ```cove
     /** Checks that format_uint writes `value` as snprintf's `%llu` does, and format_int `-value` as `%lld`. */
     static void check_like_printf(uint64_t value) {
         char expected[fmt::BUFFER_SIZE];
         snprintf(expected, sizeof(expected), "%llu", (unsigned long long)value);
         check_uint(value, expected);

         if (value <= INT64_MAX) {
             snprintf(expected, sizeof(expected), "%lld", -(long long)value);
             check_int(-(int64_t)value, expected);
         }
     }

     // Each group of four digits from 0000 to 9999, as the last group, and in three places of a 13-digit number.
     [[test]] void formats_every_group_of_four_digits() {
         for (uint64_t q = 0; q < 10000; q++) {    // 10^4: the values of one group
             check_like_printf(10000 + q);
             check_like_printf(1000000000000 + q * 100000000 + q * 10000 + q);    // 1, then q three times
         }
     }
     ```

   - After `parses_integers` (it ends at [line 663](tests/std/source/fmt_test.cove#L663)), add `parses_decimal_at_the_edges_of_its_steps`:

     ```cove
     [[test]] void parses_decimal_at_the_edges_of_its_steps() {
         check_parse_uint("12345678", 10, 12345678, 0);
         check_parse_uint("123456789", 10, 123456789, 0);
         check_parse_uint("1234567890123456", 10, 1234567890123456, 0);
         check_parse_uint("12345678901234567", 10, 12345678901234567, 0);
         check_parse_uint("9999999999999999999", 10, 9999999999999999999u, 0);    // the most 19 digits hold
         check_parse_uint("0000000000000000001", 10, 1, 0);
         check_parse_uint("00000000000000000001", 10, 1, 0);
         check_parse_int("9999999999999999999", 10, 0, OUT_OF_RANGE);
         check_parse_int("-9999999999999999999", 10, 0, OUT_OF_RANGE);
         check_parse_int("09223372036854775807", 10, INT64_MAX, 0);
         check_parse_int("-09223372036854775808", 10, INT64_MIN, 0);
         check_parse_int("-09223372036854775809", 10, 0, OUT_OF_RANGE);
         check_parse_uint("12345678", 8, 0, INVALID_NUMBER);    // '8' is no digit of base 8
         check_parse_uint("1234567812345678", 16, 0x1234567812345678, 0);

         // One byte that is no digit, at every place of every length from 1 to 20 digits: '/' and ':' are the bytes
         // either side of the digits, and 0xB0 is '0' with its top bit set.
         const char *bad = "/:a\xB0";
         char text[24];    // room for the 20 digits

         for (size_t len = 1; len <= 20; len++) {
             for (size_t at = 0; at < len; at++) {
                 memcpy(text, "98765432109876543210", len);
                 text[at] = bad[at % 4];    // 4: the bytes of bad
                 check_parse_uint((Str){ text, len }, 10, 0, INVALID_NUMBER);
                 check_parse_int((Str){ text, len }, 10, 0, INVALID_NUMBER);

                 if (at > 0) {    // a sign, then the byte among the digits
                     text[0] = '-';
                     check_parse_int((Str){ text, len }, 10, 0, INVALID_NUMBER);
                 }
             }
         }
     }
     ```

4. **Measure once.** Build the default archives as `run.py`'s `build_foreign` does, from `bench/compare`: `python3 -c 'import run, sys; run.build_foreign(run.FlagSet("default", [], "", "baseline"), sys.argv[1])' "$(llvm-config-20 --bindir)/clang++"`, the C++ compiler `make bench-compare` passes. Then, in `bench/compare`, under the lock, with `PKG_CONFIG_PATH` naming `build/simdutf/lib/pkgconfig`, run `cove test --bench --filter fmt_test::parses_integers` and `cove test --bench --filter fmt_test::formats_integers`, one run each. Record the figures in `## Implementation Notes`. They should be near the prototype's ([Addendum: Measurements](#addendum-measurements)); a figure more than 10% slower is a finding to report, not to tune. Do not run `make bench-compare`, and do not paste the figures into `docs/performance.md`.
5. **Documents.** Make every change in `## Documentation Impact`.
6. **Build and test.** `make`, then `make test` through the guard (CLAUDE.md, and the user's guarded-test rule).

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `lib/std/fmt.cove` |
| Modify | `tests/std/source/fmt_test.cove` |
| Modify | `docs/std/fmt.md` |
| Modify | `.agents/ssot/std-fmt.md` |
| Modify | `.agents/ssot/README.md` |
| Modify | `ROADMAP.md` |

---

## Expected Behaviour

All of these are unit tests in `tests/std`. Every case already in `fmt_test` keeps its result.

**Parsing, base 10:**

- Every length from 1 to 20 digits: a byte that is not a digit at any place, `/`, `:`, `a` or `0xB0`, gives `INVALID_NUMBER` and 0, from `parse_uint`, from `parse_int`, and from `parse_int` after a `-`.
- 8, 9, 16 and 17 digits read their value: the edges of the eight-digit steps.
- `"9999999999999999999"`, the largest 19-digit text, is that value for `parse_uint` and `OUT_OF_RANGE` for `parse_int`, with or without `-`.
- Leading zeros at 19 and 20 digits read their value: `"0000000000000000001"` and `"00000000000000000001"` are 1, `"09223372036854775807"` is `INT64_MAX`, and `"-09223372036854775808"` is `INT64_MIN`. `"-09223372036854775809"` is `OUT_OF_RANGE`.
- Unchanged edges, already tested: `""`, `"-"` and a zero `Str` are `INVALID_NUMBER`; `"-9223372036854775808"` is `INT64_MIN`; `"9223372036854775808"` and `"-9223372036854775809"` are `OUT_OF_RANGE`; `"18446744073709551616"` is `OUT_OF_RANGE` for `parse_uint`; `"99999999999999999999x"` is `INVALID_NUMBER`; `"+1"`, `" 1"` and `"1 "` are `INVALID_NUMBER`; `integers_match_strtoll` agrees with `strtoll` and `strtoull` at every power of ten, one each side of it, and on 4,096 random values.

**Parsing, other bases:** `"12345678"` in base 8 is `INVALID_NUMBER`; `"1234567812345678"` in base 16 is `0x1234567812345678`. `a_base_must_be_2_to_36` is unchanged.

**Formatting:** every value from 10,000 to 19,999, and `1` followed by `q` three times for every `q` from 0000 to 9999, both signs, is the text of `snprintf`'s `%llu` and `%lld`, with the length returned. `formats_integers_at_every_length` keeps covering 0, `UINT64_MAX`, `INT64_MIN`, `INT64_MAX` and each power of ten and its neighbours.

**Manual (step 4):** `parse_int` near 5.7 ns and `format_int` near 4.95 ns at default flags, one run each.

---

## Verification

- `make` builds with clang-tidy clean.
- **Size.** Count non-blank lines of `lib/std/fmt.cove` that are not comment-only, before and after: `grep -cvE '^\s*(//|/\*|\*|$)' lib/std/fmt.cove`. The difference is at most 30.
- `cove test --filter fmt_test` passes in `tests/std` in debug and with `--release --cflag -UNDEBUG`, and the new tests pass on a `lib/` without the code changes (step 3).
- `make test` passes, through the guard. Its UBSan run of `tests/std` checks the new shifts and multiplies, and its AArch64 and RISC-V 64 runs under QEMU check both paths there.
- `grep -rn 'two digits per step\|per two digits' docs/std/fmt.md .agents/ssot lib/std/fmt.cove` finds one line: the 2026-11-26 decision in `.agents/ssot/std-fmt.md`, with its "(four since 2026-12-09, below)". `ROADMAP.md`'s first sentence of the `std::fmt` row, the plan as it was written in 2026-11, keeps its words.
- The figures `docs/std/fmt.md` quotes from `docs/performance.md` still match its rows: `format_int` 5.40 and `snprintf` 24.58 at [docs/performance.md:95](docs/performance.md#L95), and `parse_int` 10.41 and `strtoll` 11.56 at [line 105](docs/performance.md#L105).
- `make docs` builds with `--strict`.

---

## Documentation Impact

- **[docs/std/fmt.md:110](docs/std/fmt.md#L110)**, `format_uint`'s cost: "a `clz`, a multiply, a table compare, then per four digits a divide by 10,000 (a multiply and a shift), a multiply and a shift that split them into two pairs, and two 2-byte copies; then at most one pair and the last one or two digits; no allocation, locale or check".
- **[docs/std/fmt.md:332](docs/std/fmt.md#L332)**, `parse_uint`'s cost: "one pass; in base 10 with 1 to 19 digits, eight digits per step while eight are left and all are digits (SWAR: a test and three multiplies), then per digit a test, a multiply and an add, and one compare with the limit at the end; in other bases and longer texts, per digit a digit test and a 64×64→128-bit multiply-add; no allocation or locale; a compare of the base, and the base `assert` in builds with asserts". `parse_int`'s row ([line 333](docs/std/fmt.md#L333)) stays.
- **[docs/std/fmt.md:120](docs/std/fmt.md#L120) and [line 339](docs/std/fmt.md#L339)**, the figures quoted from `docs/performance.md`: unchanged. They match its rows, which this plan does not touch; the refresh at the end of the stack updates both together.
- **[docs/std/fmt.md](docs/std/fmt.md#how-parsing-is-checked)**, How parsing is checked: after the sentence that lists what the tests compare with glibc's functions ([line 356](docs/std/fmt.md#L356)), add: "The integer tests also put a byte that is no digit at every place of every decimal length to 20 digits."
- **[.agents/ssot/std-fmt.md](.agents/ssot/std-fmt.md):**
    - Line 3: "integers two digits per step after counting them" becomes "integers four digits per step after counting them"; "as an integer in a base" becomes "as an integer in a base, base 10 eight digits a step".
    - Line 7, the 2026-11-26 decisions: after "integers two digits per step as {fmt} does", add "(four since 2026-12-09, below)". At the paragraph's end, add: "Integer speed (user decisions, 2026-12-09, from the study of the rows where std trails `bench/compare`'s contenders): base-10 parsing of 1 to 19 digits with no check per digit, eight digits a step, and one range compare at the end; formatting four digits a step. Results and error codes stay as they were."
    - A new plan-choices paragraph after the `std-parsing-follow-ups` one: "Plan choices, not the user's and open to change (plan `std-fmt-int-speed`): the base-10 path is a block of `parse_digits`, after the base check, for 1 to 19 digits; it reuses the float parser's `read_eight`, `is_eight_digits` and `parse_eight_digits`, and returns `INVALID_NUMBER` at the first byte that is no digit, so that code still wins over `OUT_OF_RANGE`. `write_digits` writes four digits a step while `v >= 10000`, splitting each group by `quad * 5243 >> 19`, then one pair and the last one or two digits, as Rust's `itoa` does. Measured in the prototypes (2026-12-09, Ryzen 9 7900, default flags): `parse_int` 11.3 to 5.7 ns, 1.22 against `str::parse`; `format_int` 5.9 to 4.95 ns, 0.95 against `itoa`."
- **[.agents/ssot/README.md:53](.agents/ssot/README.md#L53):** "integers two digits per step" becomes "integers four digits per step"; "integers in a base" becomes "integers in a base, base 10 eight digits a step".
- **[ROADMAP.md:36](ROADMAP.md#L36)**, the `std::fmt` row's status: "and integers as {fmt} writes them" becomes "and integers four digits per step, as Rust's itoa writes them (`plans/implemented/std-fmt-int-speed.md`)"; "integers in a base" becomes "integers in a base, base 10 eight digits a step".

No spec, tour, `from-c.md`, rationale or README change: no language rule, public signature or feature list moves. No `docs/performance.md` change (the user's rule).

---

## Potential Challenges

- **Reading past the text.** `read_eight` reads eight bytes. Call it only while `text.len - i >= 8`, which the loop condition tests first.
- **Overflow in the eight-digit step.** With at most 19 digits, `value` is below 10^11 before a step that has eight digits left, so `value * 100000000` stays below 10^19 and fits `uint64_t`.
- **UBSan.** `quad * 5243` is at most 9999 × 5243 = 52,424,757, within `uint32_t`; every operation is unsigned, so nothing can overflow undefined.
- **Noisy timings on WSL2.** One run each is enough for step 4. The final refresh at the end of the stack gives the published figures.

---

## Critical Files

- [lib/std/fmt.cove:59-93](lib/std/fmt.cove#L59): `DIGIT_PAIRS`, `count_digits` and `write_digits`.
- [lib/std/fmt.cove:828-901](lib/std/fmt.cove#L828): the parsers' comment, `digit_value`, `parse_digits`, `parse_uint` and `parse_int`.
- [lib/std/fmt.cove:948-976](lib/std/fmt.cove#L948): `read_eight`, `is_eight_digits` and `parse_eight_digits`.
- [lib/std/fmt.cove:1033](lib/std/fmt.cove#L1033) and [line 1264](lib/std/fmt.cove#L1264): the eight-digit loops this plan follows.
- [tests/std/source/fmt_test.cove:26-70](tests/std/source/fmt_test.cove#L26) and [lines 623-744](tests/std/source/fmt_test.cove#L623): the integer tests and their helpers.
- [bench/compare/source/fmt_test.cove:135](bench/compare/source/fmt_test.cove#L135) and [line 153](bench/compare/source/fmt_test.cove#L153): the two benchmarks.
- [.agents/ssot/std-fmt.md](.agents/ssot/std-fmt.md).

---

## Non-Goals

- **Other bases.** Base 16 and the rest keep today's loop. The benchmark and the study cover base 10 only.
- **Texts of 20 digits.** They keep today's loop: only some of them fit `uint64_t`, so they need the check per digit.
- **itoa's handling of the top digits with fewer branches.** The rest of the gap to `itoa` (about 5%) is there; the study did not port it.
- **`docs/performance.md`.** The refresh at the end of the stack measures every row again.

---

## Addendum: Measurements

These come from the study of the rows where std trails (2026-12-09, Ryzen 9 7900 under WSL2, clang 20). Each is a `std::bench` median of `bench/compare`'s benchmark, in the release profile of a copy of `bench/compare` at commit `5f60820b`. `lib/std/fmt.cove` there is the same as at `e25d0d90`. The inputs are 1,024 integers of every length from 1 to 19 digits, half negative. Each figure is the range over the four pairs of one run, in which std is measured once beside each contender.

`parse_int`, ns:

| Build | Today | Base-10 path, one digit a step | With the eight-digit step (this plan) | `str::parse` | `from_chars` | Zig `fmt.parseInt` |
| --- | --- | --- | --- | --- | --- | --- |
| default | 11.27–11.62 | 7.15–7.22 | 5.68–5.69 | 6.93–7.09 | 8.50–8.64 | 9.18–9.34 |
| `x86-64-v3` | 10.31–10.44 | 7.00–7.27 | 5.65–5.70 | 6.91–6.92 | 8.43–8.50 | 9.17–9.44 |

With the eight-digit step, std's ratio against `str::parse` is 1.21 to 1.22, against `from_chars` 1.49 to 1.52, and against Zig 1.61 to 1.62. Both variants passed `tests/std`'s 29 `fmt_test` tests in debug.

`format_int`, ns:

| Build | Today | Four digits a step (this plan) | `itoa` | `to_chars` | Zig `fmt.printInt` |
| --- | --- | --- | --- | --- | --- |
| default | 5.88–6.21 | 4.91–5.02 | 4.69–4.73 | 6.41–6.68 | 7.22–7.68 |
| `x86-64-v3` | 5.86–6.04 | 4.95–5.06 | 4.76–4.83 | 6.42–6.58 | 7.04–7.26 |

The ratio against `itoa` went from 0.80 to 0.954 at default flags and from 0.81 to 0.973 with `x86-64-v3`.

While planning (2026-12-09), `fmt_test` with step 3's two tests, 31 tests, passed on the combined prototype (both changes in one `lib/`, written as `## Internal Structure` gives them) in debug and with `--release --cflag -UNDEBUG`, and in debug on `e25d0d90`'s own `lib/`. So the new tests pin today's behaviour.

---

## Notes

[^why-19]: A decimal text of at most 19 digits is at most 9,999,999,999,999,999,999, below `UINT64_MAX` (18,446,744,073,709,551,615), so `value * 10 + digit` cannot wrap and one compare with `limit` at the end gives `OUT_OF_RANGE` exactly. At 20 digits a text may pass `UINT64_MAX`, and today's 128-bit check per digit is what tells. Today's loop pays one 64×64→128-bit multiply per digit, which sits in the chain of each digit; Rust's `u64::from_str` takes the same unchecked path for texts too short to overflow. The path alone took the time from 11.3 to 7.2 ns; the eight-digit step took it to 5.7.

[^5243]: 5243 is 2^19 / 100 rounded up (524,288 / 100 = 5,242.88). `n * 5243 >> 19` equals `n / 100` for every `n` below 43,699, which covers every group below 10,000. The test `formats_every_group_of_four_digits` checks all 10,000 groups.

[^itoa]: Rust's `itoa` writes four digits a step: one division by 10,000 in the chain, then two pairs from the 32-bit remainder. Today's loop divides by 100 per pair, so a 19-digit number takes nine dependent divisions where four digits a step takes four, plus at most one pair.

---

## Implementation Notes

- **Size.** `lib/std/fmt.cove` went from 854 to 880 counted lines (the formula of `## Verification`): 26 of the 30 budgeted, as estimated.
- **Tests before the code.** The two new tests and their helper `check_like_printf` were written first and passed on the unchanged `lib/` (31 of 31 `fmt_test` tests), as step 3 expects: they pin today's behaviour. After both changes they pass in debug and with `--release --cflag -UNDEBUG`.
- **One more test case than the plan gives (deviation).** A mutation check, run on the new code, showed that no planned test catches the eight-digit step reading past the text's end (the loop's `text.len - i >= 8` weakened to `>= 1` still passed every test), the plan's first Potential Challenge. `parses_decimal_at_the_edges_of_its_steps` therefore also parses every prefix of 1 to 19 digits of a longer run of digits, `"1234567890123456789012345678"`, so a step that read past the end would take the digits after it; that mutant then fails. Mutants of `5243` (to `5242`) and of `digit >= 10` (to `> 10`) fail the planned tests.
- **`check_like_printf` reused (deviation).** The plan adds the helper after `formats_integers_at_every_length`; it sits before it instead, and that test's inner loop calls it, since the loop held the same eight lines.
- **`write_digits`'s doc comment.** The plan's wording, "then a pair and the last one or two", reads as though a pair is always written; the comment says "then a pair if three or four are left, and the last one or two", which is what the code does.
- **Commits.** The two changes are separate code commits, formatting then parsing, each with its tests, as two functionalities that would stand on their own. `docs/std/fmt.md` is the documentation commit; `.agents/ssot/` and `ROADMAP.md` are one more commit beside it, as the branches before this one record decisions apart from user documents.
- **Measuring (step 4).** Zig is not on `PATH` here; `ZIG=/opt/zig/build/stage3/bin/zig` (0.17.1, the version `run.py` pins) built the archives. The before and after figures come from one hold of the heavy lock, the same build of cove and the same archives, through `COVE_HOME` on two copies of `lib/`, one without the changes and one with them, `build/release-test` removed before each run.
- **Measured (step 4, 2026-12-09, default flags, release profile of `bench/compare`, one run each of before and after; each range is std's four or five measurements of the run, one beside each contender).** The figures are near the prototype's; none is more than 10% slower than it. `format_int` is 6.7% above the prototype's 4.95 at its slowest.

    | Benchmark | Before | After | Contender, after's run | After / contender |
    | --- | --- | --- | --- | --- |
    | `parse_int` | 11.29–11.75 ns | 5.71–6.03 ns | `str::parse` 7.45 ns | 1.23 (before: 0.632) |
    | `parse_int` | | | `from_chars` 8.68 ns | 1.52 |
    | `parse_int` | | | `strtoll` 13.85 ns | 2.39 |
    | `format_int` | 5.88–6.14 ns | 5.07–5.28 ns | `itoa` 4.96 ns | 0.94 (before: 0.837) |
    | `format_int` | | | `to_chars` 6.78 ns | 1.3 |
    | `format_int` | | | `snprintf` 29.67 ns | 5.65 |
- **Audit round 1, `docs/rationale.md` (deviation from `## Documentation Impact`, which named no rationale change).** The `std::fmt` passage of the rationale's standard library section still said "Integers are written two digits per step once their digits are counted, as {fmt} does." It now says four digits per step, as Rust's itoa does, and that decimal texts of up to 19 digits are read eight digits a step. The rule restored: every user document that states how `std::fmt` writes or reads integers states the current algorithm; `grep -rn 'two digits per step' docs/` finds nothing, and the cost tables of `docs/std/fmt.md` already said the same.
- **`make test` (step 6, through the guard).** 578 passed, 1 failed, 1 skipped. The skip is `SKIP simdutf`: this worktree has no `build/simdutf`. The failure is `project/test_vscode`, and it comes from the base: its simdutf probe writes `simdutf-probe.cove`, which `cove check` refuses as a module name ("'simdutf-probe' is not a valid module name segment") before it reads the import. So the probe's error never names the package, the doc-comment check takes the library as present and imports the binding's modules, and `cove check --index` then fails on pkg-config. Run alone with `PKG_CONFIG_PATH` naming the main tree's `build/simdutf/lib/pkgconfig`, `test_vscode.sh` passes on this branch. Neither the test nor `src/` is touched here; the fix, a probe name that is a valid module name such as `simdutf_probe.cove`, belongs to its own change.
