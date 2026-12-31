---
depends-on: [std-encoding, std-json]
---

# Portable-Vector Base64 in std::encoding — Implementation Plan

## Overview

`to_base64` and `from_base64` in [lib/std/encoding.cove](../lib/std/encoding.cove) go over to clang's portable 16-byte vectors, as the module's hexadecimal and URL code already does. They take 12 bytes or 16 digits a step, where today they take 6 bytes or 8 digits through a table. No name, signature or result changes. There are no target files and no run-time check of the processor.

**Start point:** the tip of the chain `std-encoding`, `std-json`. The module exists on `feature/std-encoding` only until that chain is merged. Line numbers below are those of `feature/std-encoding` at `309041a47`. Find a place by its name if the numbers have moved.

**Size budget:** `lib/` shrinks by at least 20 lines of code net, counted by the formula in `## Verification`. The new code replaces the scalar loops and all four lookup tables. A tested prototype went from 413 to 385 lines, or from 1,322 to 1,273 with comments and blank lines.[^prototype]

---

## Architecture Decisions

The user decided (2026-12-31):

- Base64 gets portable vectors, as a small follow-up to `std-encoding`. This replaces the earlier decision that base64 stays scalar for now.
- Decoding stays exactly as lenient as simdutf's: padding is optional, the five whitespace characters are skipped anywhere, unused bits are ignored, and the alphabets do not mix.
- simdutf's own code stays the advice for programs that handle much base64.
- Two slowdowns are accepted: a few nanoseconds for texts under about 20 bytes, and builds for RISC-V without its vector extension. Both are recorded as known gaps.

Everything else below is a choice of this plan and open to change.

### One vector function each way replaces the scalar code

The precedent is `hex_values` and `_from_hex` in the same file ([lib/std/encoding.cove:369](../lib/std/encoding.cove#L369)): a static function turns one vector into another with range tests and constant shuffles, and the loop loads, calls it and stores.

- `to_digits` encodes 12 bytes as 16 digits.
- `from_digits` decodes 16 digits to 12 bytes and says whether all 16 were digits.

Short texts and the ends of long ones go through the same two functions, over a block filled up in advance. So these go away: `DIGITS`, `URL_DIGITS`, `VALUES`, `URL_VALUES`, `SKIPPED`, `write_digits`, `read_eight`, `read_group` and `is_base64_end`.[^one-path]

### The alphabets differ in two characters

`to_digits` and `from_digits` take a `bool url`, the answer of `is_url_alphabet`. It picks the characters of the values 62 and 63: `+` and `/`, or `-` and `_`. Everything else is shared. Padding stays outside both functions.

### What the decoder does with a vector that is not all digits

The decoder first takes whitespace and `=` off the text's end and counts the `=`. After that a `=` is a character like any other that is no digit. Then, for each 16 characters:

| The 16 characters | What happens |
|---|---|
| all digits | 12 bytes are written |
| whitespace first | the whitespace is skipped, and the next vector starts after it |
| anything else, or fewer than 16 are left | the next 16 digits are collected one character at a time, without the whitespace among them, and decoded as one block |

A block that then holds a character that is no digit gives `INVALID_BASE64`. Any such character is an error, wherever it stands.

For example, 76 digits, CR, LF and more digits go like this: four vectors take 64 digits, the fifth holds the line's end, and one block takes the last 12 digits and the first 4 of the next line. In lines of 64 digits, the fifth vector starts with the line's end, which is skipped.

### No back-off

`from_url` waits 64 characters before it tries a vector again. The base64 decoder needs no such rule, because a block takes 16 digits after each failed try. One failed try costs about 4 ns, so whitespace between any two digits is still faster than today.[^whitespace]

### Nothing is written past the least room

The decoder writes 12 bytes for 16 digits and only the bytes that count for the last block. `from_base64_length` gives at least three bytes for every four digits, also after it has taken the padding off, so no step needs a test of the room.[^room]

In place, a step writes at most as many bytes as it has read characters. No write reaches a character that is not yet read. The end of the text is examined before the first write.

The encoder writes 16 digits for 12 bytes and copies only the digits that count at the end.

### Lanes are little-endian

Both functions shift 32-bit lanes and rely on the first byte being the lowest. The module's `static_assert` on the byte order stays, with a new message.

---

## Internal Structure

This is the prototype's code, which passed the tests of `## Expected Behaviour`. Use it as it is, unless a check fails.

`to_digits`, in the place of `write_digits`:

```cove
static inline Vec16u8 to_digits(Vec16u8 v, bool url) {
    // Three bytes in each 32-bit lane, the first of them highest: bits 18 to 23 are the first digit's.
    Vec4u32 bits = (Vec4u32)__builtin_shufflevector(v, v, 2, 1, 0, 0, 5, 4, 3, 3, 8, 7, 6, 6, 11, 10, 9, 9);
    // The value of each digit, 6 bits, in a byte of its own, the first digit's in the lane's lowest byte.
    Vec16u8 value = (Vec16u8)((bits >> 18 & 0x3F) | (bits >> 4 & 0x3F00) | (bits << 10 & 0x3F0000) |
                              (bits << 24 & 0x3F000000));
    char digit62 = url ? '-' : '+';
    char digit63 = url ? '_' : '/';

    // From one range of digits to the next, the step between their characters; adding wraps.
    return value + 'A' + ((Vec16u8)(value > 25) & (uint8_t)('a' - ('Z' + 1))) +
           ((Vec16u8)(value > 51) & (uint8_t)('0' - ('z' + 1))) +
           ((Vec16u8)(value > 61) & (uint8_t)(digit62 - ('9' + 1))) +
           ((Vec16u8)(value > 62) & (uint8_t)(digit63 - (digit62 + 1)));
}
```

`_to_base64`, from `const char *digits = …` up to `size_t written = …`:

```cove
    bool url = is_url_alphabet(alphabet);
    char *to = out.data;    // a pointer that moves on: indexing `out.data` was 15 % slower
    size_t i = 0;

    for (; data.len - i >= 16; i += 12) {    // a vector is read whole, and its first 12 bytes fill 16 digits
        Vec16u8 digits = to_digits(load(data.data + i), url);
        memcpy(to, &digits, sizeof(digits));
        to += 16;
    }

    while (i < data.len) {    // the last 1 to 15 bytes, 12 and then the rest
        size_t left = data.len - i < 12 ? data.len - i : 12;
        Vec16u8 bytes = {};
        memcpy(&bytes, data.data + i, left);
        Vec16u8 digits = to_digits(bytes, url);
        size_t count = (left * 4 + 2) / 3;    // four digits for three bytes, two for one left over, three for two
        memcpy(to, &digits, count);
        to += count;
        i += left;
    }
```

`is_skipped` and `from_digits`, in the place of `is_base64_end`, `read_eight` and `read_group`:

```cove
static inline bool is_skipped(char c) {
    return c == ' ' || c == '\n' || c == '\r' || c == '\t' || c == '\f';
}

static inline (Vec16u8, bool) from_digits(Vec16u8 v, bool url) {
    char digit62 = url ? '-' : '+';
    char digit63 = url ? '_' : '/';
    // Subtracting wraps, so a character below the range becomes a large value, and one compare tests both ends.
    Vec16u8 upper = (Vec16u8)(v - 'A' <= 25);
    Vec16u8 lower = (Vec16u8)(v - 'a' <= 25);
    Vec16u8 number = (Vec16u8)(v - '0' <= 9);
    Vec16u8 is62 = equal_lanes(v, digit62);
    Vec16u8 is63 = equal_lanes(v, digit63);
    bool valid = (upper | lower | number | is62 | is63) == 0xFF;

    // From each character to its value: the first of its range has 0, 26, 52, 62 or 63.
    v += (upper & (uint8_t)(0 - 'A')) | (lower & (uint8_t)(26 - 'a')) | (number & (uint8_t)(52 - '0')) |
         (is62 & (uint8_t)(62 - digit62)) | (is63 & (uint8_t)(63 - digit63));
    // The four values of each 32-bit lane as 24 bits, the first value highest.
    Vec4u32 values = (Vec4u32)v;
    Vec16u8 bits = (Vec16u8)((values << 18) | (values << 4 & 0x3F000) | (values >> 10 & 0xFC0) | (values >> 24));

    // Each lane's three bytes, highest first; the fourth byte of each comes last and is not used.
    return __builtin_shufflevector(bits, bits, 2, 1, 0, 6, 5, 4, 10, 9, 8, 14, 13, 12, 3, 7, 11, 15), valid;
}
```

`_from_base64`, everything after `check_overlap(text, out, true, file, line);`:

```cove
    // Whitespace and `=` at the end are taken off first, so that a `=` before the last digit is a character like any
    // other that is no digit.
    const char *in = text.data;
    size_t end = text.len;
    size_t padding = 0;

    for (; end > 0 && (in[end - 1] == '=' || is_skipped(in[end - 1])); end--) {
        padding += in[end - 1] == '=';
    }

    // No write needs a check against `room`: it has three bytes for every four digits before `end`, also after
    // `from_base64_length` took the padding off. In place, no write reaches a character that is not read yet.
    bool url = is_url_alphabet(alphabet);
    size_t i = 0;
    size_t n = 0;
    size_t count = 0;    // the digits of the last block; only the text's last block has fewer than 16

    while (i < end) {
        while (end - i >= 16) {
            Vec16u8 bytes, bool valid = from_digits(load(in + i), url);

            if (valid) {
                memcpy(out.data + n, &bytes, 12);
                i += 16;
                n += 12;
            } else if (is_skipped(in[i])) {    // a line's end: the next line starts a vector
                while (is_skipped(in[i])) {    // ends before `end`, which has a character before it that stays
                    i++;
                }
            } else {
                break;
            }
        }

        // The next 16 digits without the whitespace among them, or the text's last ones, filled up with a digit.
        char block[16];
        memset(block, 'A', sizeof(block));

        for (count = 0; count < 16 && i < end; i++) {
            if (!is_skipped(in[i])) {
                block[count++] = in[i];
            }
        }

        Vec16u8 bytes, bool valid = from_digits(load(block), url);

        if (!valid || count % 4 == 1) {    // one digit left over holds no whole byte
            return 0, error::from_std(error::INVALID_BASE64);
        }

        memcpy(out.data + n, &bytes, count * 3 / 4);
        n += count * 3 / 4;
    }

    if (padding != 0 && (count % 4 == 0 || count % 4 + padding != 4)) {    // `=` fill a last group of two or three
        return 0, error::from_std(error::INVALID_BASE64);
    }

    return n, (Error){};
```

Each of the three new functions needs a doc comment with `Parameters:`, `Returns:` and `Cost:`, as `hex_values` has. The costs are about 25 vector operations for `to_digits`, about 35 for `from_digits` and at most five compares for `is_skipped`.

---

## Ordered Implementation Steps

Steps 1 to 4 are one commit, step 5 the second, step 6 the third.

1. **Measure today's speed.** Put the program of `## Addendum: The speed test` in a scratch directory outside the repo and run it on the unchanged library, both ways it shows. Keep the figures.

2. **Write the tests first,** in `tests/std/source/encoding_test.cove`:
    - Replace `from_base64_finds_a_bad_character_anywhere` with `from_base64_knows_its_digits_everywhere`: every value of a byte, at every place of a text of 40 characters, in all four alphabets. The other 39 characters are `Q`.
    - Extend `from_base64_skips_line_breaks`: 150 random bytes, in lines of every width from 1 to 80, broken by `"\n"`, `"\r\n"` and `"\n    "`. Decode each text into another buffer, check with `check_untouched` that nothing is written past `from_base64_length`, and then decode it in place. Build each text with `Builder::over`. Do not name a constant `LINE_MAX`, which is a macro of C.
    - Add to `empty_views_need_no_memory`: `from_base64` of `"Y"` into `(Slice<char>){}` gives 0 bytes and `INVALID_BASE64`.
    - Change "16-byte and 8-character steps" in the comment at the file's top to "16-byte steps".
    - 14 tests further down expect a line number of this file in `test::expect_abort`. Move each number by as many lines as the file grew above it. A wrong one fails and prints the right line.

    In `tests/simdutf/source/simdutf_test.cove`, in `std_encoding_reads_base64_alike`, give one text in eight whitespace all over. After `digits[i]` is set, for `t % 8 == 1` and with odds of one in six, put one of the five whitespace characters there.

    - Check: `make test ONLY='std* simdutf'`. All of it passes on the old code too, since no result changes. The check `simdutf` prints `SKIP` until `make simdutf SIMDUTF_REPO=~/cpp/external_repos/simdutf` has built the library in the worktree, so run that first.

3. **Change `lib/std/encoding.cove`** as `## Internal Structure` shows.
    - Delete the nine names that _One vector function each way replaces the scalar code_ lists.
    - Import `Vec4u32` beside `Vec16u8`. Drop `uint32_t` and `uint64_t` from the import of `std::types`. The comment of the `cstring` import becomes ``memcpy and memset; …``.
    - The `static_assert`'s message becomes `"std::encoding's base64 orders the bytes of 32-bit lanes"`.
    - The comment above the imports says that the hexadecimal and URL code uses vectors: make that "the code".
    - `is_url_alphabet`'s doc comment names `URL_DIGITS`: say "has `-` and `_` as its last two digits, not `+` and `/`".
    - The **Cost** of `to_base64`: 12 bytes a step in portable vectors. The **Cost** of `from_base64`: 16 digits a step in portable vectors, and up to 16 digits one character at a time around whitespace. Both keep the sentence that points to simdutf.
    - Check: `build/release/cove fmt lib/std/encoding.cove` changes nothing, and `grep -nE 'VALUES|DIGITS|SKIPPED|read_eight|read_group|write_digits|is_base64_end|bswap' lib/std/encoding.cove` finds nothing.

4. **Run the tests and the speed test,** and write the API reference with `make PROFILE=release api-docs`.
    - Check: `make test ONLY='std* simdutf api/*'`. `std*` includes the runs for AArch64 and RISC-V 64 under QEMU. Then compare the speed with `### Speed` under `## Verification`.

5. **Add a benchmark of base64 in lines** to `bench/compare/source/encoding_test.cove`: the bench `reads_base64_in_lines`, over the text of `reads_base64` with CR and LF after every 76 digits.
    - Measure `std_from_base64` against `simdutf_from_base64` and `cxx_from_base64`, under the name `"from_base64 to 4 KiB, in lines"`. Abseil's `Base64Unescape` skips whitespace too. Rust's and Zig's decoders, as the file calls them, refuse it.
    - The text needs a buffer of its own of `2 * harness::BYTE_COUNT` bytes. One static function fills it, for the bench and the test alike.
    - Add the test `reads_base64_in_lines_alike`, which passes the text and these three loops to `check_alike`.
    - Check: `make PROFILE=release bench-compare`, alone on a quiet machine. It runs the new test first and takes about an hour. If the benchmark of `std-encoding` has not been run yet, one run covers both plans.

6. **Update the documents** as `## Documentation Impact` lists.
    - Check: `make docs`, and `grep -rniE 'scalar' .agents/ssot/std-encoding.md .agents/ssot/parsers.md docs/std/encoding.md ROADMAP.md | grep -i base64`. The only hits left say that the scalar form was replaced.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `lib/std/encoding.cove` |
| Modify | `tests/std/source/encoding_test.cove` |
| Modify | `tests/simdutf/source/simdutf_test.cove` |
| Modify | `bench/compare/source/encoding_test.cove` |
| Modify | `docs/api/std/encoding.md` and any other page `make api-docs` changes (generated) |
| Modify | `docs/std/encoding.md` |
| Modify | `docs/rationale/the-standard-library.md` |
| Modify | `docs/releases.md` |
| Modify | `docs/performance/results.md` (with the full benchmark run) |
| Modify | `ROADMAP.md` |
| Modify | `.agents/ssot/std-encoding.md`, `.agents/ssot/parsers.md`, `.agents/ssot/README.md` |

---

## Expected Behaviour

All of it can be unit-tested, and all of it holds today. A test that fails after step 3 shows a fault in the new code.

`from_base64` of 40 characters, 39 of them `Q` and one other, at every place:

| The other character | Result |
|---|---|
| a digit of the alphabet | 30 bytes |
| space, tab, line feed, form feed, carriage return | 29 bytes, from 39 digits |
| `=` at the last place | 29 bytes |
| `=` at any other place | `INVALID_BASE64`, 0 bytes |
| vertical tab, null byte, 0x80 to 0xFF, the other alphabet's two digits, all others | `INVALID_BASE64`, 0 bytes |

These cases already stand in the tests, and the new order of work must keep them:

| Text, with `BASE64` | Result | What it guards |
|---|---|---|
| `====`, `YWJj====`, `YWJj=` | `INVALID_BASE64` | padding where no group is open |
| `Y===` | `INVALID_BASE64` | one digit holds no byte, even when the `=` fill the group |
| `YQ==YQ==`, `YQ=a` | `INVALID_BASE64` | `=` before the last digit |
| `YQ= =`, `"YQ== \n"` | `a` | whitespace among and after the padding |
| whitespace alone, an empty text | 0 bytes, no error | nothing to decode |

Further cases:

- `Y` with a zero `Slice` as `out`, whose `data` is null, gives `INVALID_BASE64`. The room of `Y` is 0, and `memcpy` must not get the null pointer. Step 2 adds this case.
- Every length from 0 to 100 bytes comes back in every alphabet, into another buffer and in place, and the 32 bytes after the least room stay as they were (`every_length_comes_back`).
- Lines of every width from 1 to 80 digits, with three kinds of line break, give the same bytes, also in place.
- 200,000 random texts give the same bytes and the same error as simdutf, in every alphabet.

---

## Verification

- `make test ONLY='std* simdutf api/*'` while working, and `make test` once at the end. `make test-checked` is not needed, since nothing under `src/` changes.
- UBSan runs std's tests as part of `make test`. It would report a null pointer given to `memcpy`.
- **Size:** `git diff` of `lib/` removes at least 20 lines of code net. Count each version of the file with:

```sh
awk '/^ *\/\*\*/ { c = 1 } !c && NF && $1 !~ /^\/\// { n++ } /\*\// { c = 0 } END { print n }' lib/std/encoding.cove
```

It prints 413 for the file at the start point.

### Speed

Each target is the new time as a share of the time that step 1 measured on the same machine:

| Work, 4 KiB | Default flags | `-march=x86-64-v3` | The prototype |
|---|---|---|---|
| `to_base64` | at most 0.80 | at most 0.55 | 0.74 and 0.48 |
| `from_base64` | at most 0.75 | at most 0.55 | 0.66 and 0.43 |
| `from_base64`, lines of 76 | at most 0.95 | at most 0.75 | 0.87 and 0.60 |

Run a program that misses a target twice more, on a quiet machine, before believing it. If a target is still missed, stop and report the figures to the user. Do not add target files, a processor check or a second path for one kind of text.

---

## Documentation Impact

No declaration changes, so no page changes its structure.

- **`docs/std/encoding.md`, "When to use simdutf":** it says simdutf is about 20 times faster on 4 KiB. Write the new ratio for each direction from the benchmark. By the figures so far they are about 17 for encoding and 11 for decoding. Keep the advice to use simdutf in a program that handles much base64.
- **`docs/rationale/the-standard-library.md:69`,** under "Not chosen": the entry "SIMD base64 in `std::encoding`" becomes "Base64 in target files": the module's portable vectors run on every target, and `std::text::simdutf` has the faster code for each processor. Drop its last sentence.
- **`docs/releases.md`:** if `std::encoding` is still under Unreleased, its line needs no change. Otherwise add a line that base64 is faster and that no result changes.
- **`ROADMAP.md:126`:** "scalar base64 where simdutf is not wanted" becomes "base64 where simdutf is not wanted". Name this plan beside `std-encoding.md`.
- **`docs/performance/results.md`:** the base64 rows and the new one, from the full run.
- **`.agents/ssot/std-encoding.md`:**
    - In the user's decisions, "Base64 stays scalar for now" becomes: base64 uses portable vectors, with no target files (2026-12-31, plan `encoding-vector-base64`, replacing the scalar form); heavy users are still pointed to simdutf.
    - In the plan choices, replace the bullet "Base64 goes six bytes or eight digits a step" with this plan's: one function each way, no tables, a block of 16 digits around whitespace, no back-off, and the figures of step 4.
    - Under known gaps, add the two costs that `## Potential Challenges` names: short texts, and RISC-V without its vector extension.
- **`.agents/ssot/parsers.md:26`:** the same change of the user's decision. Keep the sentence on leniency.
- **`.agents/ssot/README.md:67`:** "base64 scalar for now and as lenient as simdutf's" becomes "base64 in portable vectors, as lenient as simdutf's".

---

## Potential Challenges

- **Short texts get slower by a few nanoseconds.** A text of 3 or 8 bytes took 12 to 13 ns to encode where today it takes 8 to 10, and 14 to 15 ns to decode where today it takes 8 to 11. From 12 bytes on, encoding is level or faster but for one length measured, 20 bytes, at 14 ns against 12. Decoding is level from about 32 bytes. Accept this; a scalar path for short texts would bring the tables back.[^short]
- **RISC-V without its vector extension gets slower.** clang takes the vectors apart into single bytes there. Under QEMU, encoding took 2.8 times and decoding 5.9 times as long as today. Such figures are only a hint, since QEMU does not time a processor. The module's hexadecimal and URL code has the same property. Record it as a known gap.
- **AArch64 speed is not measured.** QEMU emulates each vector instruction with a call, so its times say nothing about Neon. The runs under QEMU check the results alone.
- **Random single spaces between digits,** one in eight, measured 4% slower than today with default flags and 5% faster with `x86-64-v3`. No common format writes such text, so it has no target.
- **`ssot` files and `docs/releases.md` may have changed in the chain.** Keep both sides' lines in a conflict.

---

## Critical Files

- `lib/std/encoding.cove`: `hex_values`, `_to_hex` and `_from_hex` are the precedent, `equal_lanes` and `load` are reused, and `from_base64_length` gives the room.
- `tests/std/source/encoding_test.cove`: `base64_round_trip`, `check_untouched`, and `from_hex_finds_a_bad_digit_anywhere`, whose shape the new test follows.
- `bench/compare/source/encoding_test.cove` and `bench/CLAUDE.md`.
- `docs/conventions.md` for the code and doc comments, `WRITING.md` for the prose.

---

## Non-Goals

- Target files, wider vectors or a check of the processor: the user ruled them out, and simdutf has them.
- Strict base64, base64 written with line breaks, or decoding in pieces.
- Changes to the hexadecimal and URL code.
- A new module or function for whitespace: `is_skipped` stays a static of this file, since base64's five characters differ from C's `isspace`.

---

## Addendum: The speed test

`cove.project` in the scratch directory holds `[project]` and `name = "speed"`. This is `source/speed_test.cove`:

```cove
import std::bench;
import std::encoding { BASE64 };
import std::random { Rng };
import std::string { Str };
import std::types { size_t };

enum : size_t { BYTES = 4096, DIGITS = 5464 };    // the longest text: 5,461 digits and three `=`

static char data[BYTES];
static char text[DIGITS];
static char lines[2 * DIGITS];
static char out[2 * DIGITS];

static void write(const char *name, Str bytes) {
    bench::Bench b = bench::start(name);

    for (size_t n = b.next(); n > 0; n = b.next()) {
        for (size_t i = 0; i < n; i++) {
            bench::keep(bytes.data);
            size_t len = encoding::to_base64(bytes, out, BASE64);
            bench::keep(&len);
            bench::keep(out);
        }
    }
}

static void read(const char *name, Str digits) {
    bench::Bench b = bench::start(name);

    for (size_t n = b.next(); n > 0; n = b.next()) {
        for (size_t i = 0; i < n; i++) {
            bench::keep(digits.data);
            size_t len, encoding::Error e = encoding::from_base64(digits, out, BASE64);
            bench::keep(&len);
            bench::keep(&e);
            bench::keep(out);
        }
    }
}

[[bench]] void base64() {
    Rng rng = Rng::make(1);
    rng.fill(data);
    Str digits = { text, encoding::to_base64((Str){ data, BYTES }, text, BASE64) };
    size_t len = 0;

    for (size_t i = 0; i < digits.len; i++) {
        lines[len++] = text[i];

        if (i % 76 == 75) {    // the longest line that MIME allows
            lines[len++] = '\r';
            lines[len++] = '\n';
        }
    }

    write("to_base64, 4 KiB", (Str){ data, BYTES });
    read("from_base64, 4 KiB", digits);
    read("from_base64, 4 KiB in lines", (Str){ lines, len });
}
```

Run it from the scratch directory, with nothing else running on the machine. `REPO` is the worktree:

```sh
$REPO/build/release/cove test --bench --release
$REPO/build/release/cove test --bench --release --cflag -march=x86-64-v3
```

---

## Notes

[^prototype]: The prototype is the module at `309041a47` with the code of `## Internal Structure`, built with clang 20 on a Ryzen 9 7900. It passed all 33 tests of `encoding_test.cove`, the two changed ones included, in debug, in release, with ASan and UBSan, and in release under QEMU for AArch64 and RISC-V 64. It also passed the 16 tests of `tests/simdutf` with whitespace added to the random texts. The same changed tests pass on today's code.
    The speed test measured, in ns, today against the prototype: with default flags 1133 and 841 to encode, 1728 and 1139 to decode, 2002 and 1749 to decode lines of 76; with `-march=x86-64-v3` 1141 and 549, 1618 and 702, 2018 and 1220. A loop that keeps the best sample gave 5 to 10% lower times throughout. Lines of 64 digits, as PEM files have, took half of today's time with default flags and a third with `x86-64-v3`.
    If they still exist, the files are in `/tmp/claude-1000/s/748794610763/scratchpad/plan-vector64`: `final/std/encoding.cove`, `t.cove` (the tests) and `tsu/source/simdutf_test.cove`. The plan does not depend on them.

[^one-path]: A form that kept `read_group`, `write_digits` and their tables for the ends of a text and for whitespace was measured too. It was slower for most short texts: 8 bytes took 21 ns to encode where the chosen form takes 13, and 17 ns to decode against 15. In lines of 76 it was no faster with default flags and about 20% slower with `x86-64-v3`. It also kept the 640 bytes of tables and their lines.
    Shuffles that keep each group's bytes in order, with six shifts instead of four, were slower for encoding with all three flag sets. For decoding they gained 2% with default flags and lost 30% with `x86-64-v2` and `v3`.

[^whitespace]: Best times in ns for 4 KiB with default flags, today against the prototype. A space after every digit: 9895 and 8057. A line break after every four digits: 8214 and 6491. With no skip of leading whitespace, lines of 64 took 1911 instead of 1124.
    A second vector form for a line's end, which joined the digits before and after it with two loads, gained about another 10% on lines of 76 and lost about 20% on random spaces. It added about 20 lines and a third path, so it was left out.

[^room]: Let `len` be the text's length and `D` the number of its digits. The function writes at most `D * 3 / 4` bytes, rounded down. The room is `len * 3 / 4`, rounded down, and `D` is at most `len`. Only a text whose length is a multiple of four and that ends in `=` has less: one byte less for one `=`, two for two. There `D` is at most `len - 1` or `len - 2`, and `D * 3 / 4` rounded down is at most `len * 3 / 4 - 1` or `- 2`. So the bytes always fit.

[^short]: Best times in ns with default flags, today against the prototype. Encoding 3, 8, 12, 16, 20, 32, 48 and 100 bytes: 8.3 and 11.7, 10.2 and 13.2, 16.0 and 11.9, 16.4 and 14.2, 12.3 and 14.3, 16.8 and 14.8, 24.2 and 15.7, 43.2 and 28.1. Decoding the texts of as many bytes: 7.9 and 14.3, 11.0 and 15.3, 14.0 and 9.7, 15.9 and 17.1, 14.4 and 17.4, 18.7 and 19.4, 27.3 and 18.8, 46.5 and 37.5.

---

## Implementation Notes

- **`docs/performance/results.md` is unchanged.** The full `make bench-compare` run and the full `make test` are the coordinator's, as this run's rules say. The guide's figures for simdutf come from the base64 benchmarks of `bench/compare` alone, built with clang 20.
- **The speed targets are met.** Each figure is a share of the old library's time, from two runs of the speed test with old and new in turn:

    | Work, 4 KiB | Default flags | `-march=x86-64-v3` |
    |---|---|---|
    | `to_base64` | 0.71, 0.69 | 0.46, 0.54 |
    | `from_base64` | 0.70, 0.67 | 0.44, 0.42 |
    | `from_base64`, lines of 76 | 0.89, 0.89 | 0.62, 0.62 |

- **Size:** `lib/std/encoding.cove` went from 413 to 385 lines of code.
- **One comment more than the plan lists changed.** `base64_has_four_alphabets` spoke of "eight-digit steps", which no longer exist.
- **simdutf's prefix was the main checkout's,** through `PKG_CONFIG_PATH`, so `make simdutf` was not run in the worktree.
