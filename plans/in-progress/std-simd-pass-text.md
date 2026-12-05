---
depends-on: [std-simd-pass-leaves]
---

# SIMD pass 2: UTF-8 validation, std::text's bulk loops and Str::find — Implementation Plan

## Overview

The second of two plans for the SIMD pass over tier 1 ([ROADMAP.md:184](ROADMAP.md#L184)); the first, `std-simd-pass-leaves`, gave `std::map::group` and `std::hash::crc32` their target files and added the wider test runs, the Arm CI job and `docs/build.md`'s instruction-set section. This plan does the ROADMAP's `std::text` and substring candidates, as the measurements chose:

- **UTF-8 validation** gets a leaf, `std::text::utf8::scan`, whose target files port the Keiser–Lemire validator (simdjson's and simdutf's lookup algorithm): SSSE3 and AVX2 on x86-64 under `#ifdef`, Neon on AArch64, as the user decided on 2026-12-04. Its portable file is an 8-byte ASCII fast path, which the x86-64 baseline (SSE2 only) also uses. [utf8::validate](lib/std/text/utf8.cove#L74) calls it.
- **Counting code points** ([utf8::count](lib/std/text/utf8.cove#L91)) and **comparing ignoring case** ([ascii::equals_ignore_case](lib/std/text/ascii.cove#L37)) get 16-byte portable vector loops in place, with no target file.
- **Substring search** ([Str::find](lib/std/string.cove#L99)) keeps `memchr` while its candidates are far apart and switches to a 16-byte portable vector search on first and last bytes when they come close.
- **Case conversion** has no bulk function to speed up: `std::text::ascii` converts one `char` at a time, and the pass adds no API.

The machine, compiler and method are plan 1's (AMD Ryzen 9 7900, Zen 4, WSL2, clang 20.1.2, release profile, `cove test --bench`); the numbers are in [Addendum: Measurements](#addendum-measurements). The AArch64 file is unmeasured, by the user's decision; its helpers were checked to pass Cove's checker and clang's `--target=aarch64-linux-gnu` compile.

**User decisions of 2026-12-05** that bear on this plan (plan 1's Overview lists all five): the `#ifdef` rule extends to `__SSSE3__` (Decision 6); `validate` keeps the portable 8-byte ASCII fast path, though non-ASCII text is 10 to 28% slower on default x86-64 builds (Decision 5); and the x86-64-v2 std run, like plan 1's v3 run and Arm job, is verified once the user pushes. Step 10 records them, dated, in `.agents/ssot/simd-in-std.md`.

**Budget (hard):** 260 lines of code (non-blank lines that are not only a comment, brace-only lines included) in `lib/std` and `tests/run.sh`; 480 lines in all with doc comments and blank lines. Tests under `tests/std/` and the documents are outside the budget. The estimate: `scan.cove` 2, `scan/portable.cove` 44 (the ASCII run, the boundary rule, the three tables), `scan.x86_64.cove` 76, `scan.aarch64.cove` 42, `utf8.cove` +24, `ascii.cove` +16, `string.cove` +34, `tests/run.sh` +1: 239.

---

## Architecture Decisions

### 1. Validation's SIMD lives in the leaf `std::text::utf8::scan`

The user's 2026-12-04 decision puts the Keiser–Lemire port into "Cove target files of `std::text::utf8`", and the 2026-11-26 decision puts SIMD into small leaf modules with a `portable` submodule. Both hold with a leaf under `std::text::utf8`, laid out as plan 1's leaves ([lib/std/types.cove:7-12](lib/std/types.cove#L7) is the re-export precedent):

| File | Module | Holds |
| --- | --- | --- |
| `lib/std/text/utf8/scan.cove` | `std::text::utf8::scan` where no target file replaces it | `import std::text::utf8::scan::portable;` and `export std::text::utf8::scan::portable;` |
| `lib/std/text/utf8/scan/portable.cove` | `std::text::utf8::scan::portable` | `valid_prefix` by 8-byte ASCII words, `boundary`, the validator's tables |
| `lib/std/text/utf8/scan.x86_64.cove` | the leaf on x86-64 | Keiser–Lemire in AVX2 under `#if defined(__AVX2__)`, in SSSE3 under `#elif defined(__SSSE3__)`, else the portable run |
| `lib/std/text/utf8/scan.aarch64.cove` | the leaf on AArch64 | Keiser–Lemire in Neon |

`std::text::utf8` itself stays one file, so `decode`, `encode`, `count` and `Utf8` are not repeated per architecture.[^leaf-not-utf8]

### 2. The leaf answers one question: how much of the text is known valid

Every file of the leaf has the same inline function:

```cove
inline size_t valid_prefix(Str s);
```

It returns a length `n <= s.len` such that `s.slice(0, n)` is valid UTF-8 and `n` is at a character boundary. It may stop early anywhere, at 0 too; `validate` decodes from there. The portable file returns the bytes of the leading 8-byte words that are all ASCII. A target file first runs Keiser–Lemire over whole 64-byte blocks when `s.len >= 64`, through an exported, non-inline `blocks(s)`, then adds the portable ASCII run from where the blocks stopped.[^why-inline]

| `s` | portable | x86-64 with SSSE3 or AVX2, and AArch64 |
| --- | --- | --- |
| 20 ASCII bytes | 16 | 16: shorter than 64, so no blocks, then the ASCII run |
| `é`, then 200 ASCII bytes (202) | 0 | 200: three whole blocks (192), then the run of the last 10 bytes stops at 8 |
| 127 ASCII bytes, `é`, 1 ASCII byte (130) | 120 | 127: `blocks` stops at 128 and moves back to 127, the start of the `é`; the run from there is 0 |
| 200 ASCII bytes but `0xFF` at offset 70 | 64 | 64: the second block fails, so `blocks` stops at 64; the run from 64 is 0 |

### 3. `blocks` stops at the first failing block and moves back to a character start

`blocks` keeps the previous 16 or 32 bytes in a register, as Keiser–Lemire does, so a sequence crossing a block edge is checked with the block that holds its last byte. After each 64-byte block it tests the block's error bits, and stops at the block's start when any is set. At the end it stops at the last whole block. Either way it returns `portable::boundary(s, i)`: `i`, or the start of the sequence that begins in the 3 bytes before `i` and does not end by `i`.

| Bytes before `i` | `boundary(s, i)` | Why |
| --- | --- | --- |
| `… 41` | `i` | an ASCII byte ends a sequence |
| `… C3 A9` | `i` | `é` ends at `i` |
| `… E4 B8` | `i - 2` | a 3-byte lead 2 bytes back: its last byte is past `i` |
| `… F0 9F 98` | `i - 3` | a 4-byte lead 3 bytes back |
| `… F8` | `i - 1` | an invalid lead byte; `decode` reports it |

An all-ASCII block is skipped without the lookups, as simdjson does, but the previous block's last three bytes may begin a sequence it does not finish. The *incomplete* bits (`saturating_sub(prev, MAX)`, where `MAX` is `0xFF` but for its last three bytes `0xEF`, `0xDF`, `0xBF`) are that block's error then.[^incomplete]

### 4. `validate` asks the leaf at the start and at each ASCII byte

```cove
(Utf8, bool) validate(Str s) {
    size_t i = scan::valid_prefix(s);

    while (i < s.len) {
        if ((unsigned char)s.data[i] < 0x80) {    // valid by itself, and perhaps the start of an ASCII run
            size_t run = scan::valid_prefix(s.slice(i, s.len));
            i += run != 0 ? run : 1;
            continue;
        }

        uint32_t c, size_t n = decode(s.slice(i, s.len));

        if (c == REPLACEMENT && n == 1) {
            return (Utf8){ .bytes = s.slice(0, i) }, false;
        }

        i += n;
    }

    return (Utf8){ .bytes = s }, true;
}
```

With the target files, the first call validates every whole block and the loop sees only the last 63 bytes, or the bytes from the failing block to the error. With the portable file, the loop is the decoder with an 8-byte ASCII test wherever an ASCII byte starts. Results are the same as today's for every input, the prefix length included.[^bounded]

### 5. The portable ASCII fast path stays, at 10 to 28% on non-ASCII text

On the x86-64 baseline (no SSSE3) and anywhere without a target file, the portable path ran 4.1 times as fast on 64 KiB of ASCII and 2.1 times on 24 bytes, and 10% slower on Cyrillic, 16% on CJK and 28% on 24 bytes of Cyrillic. The user decided on 2026-12-05 to keep this fast path at this measured cost on default x86-64 builds; `simd-in-std.md` records the decision with the numbers. A 16-byte vector fast path was faster on long ASCII but 1.9 times slower on Cyrillic and slower on short text, so it is not used.[^ascii-path]

### 6. Keiser–Lemire on x86-64 needs SSSE3; AVX2 doubles its width

`pshufb` (`_mm_shuffle_epi8`) is SSSE3, which `-march=x86-64-v2` and later define and the x86-64 baseline does not. The SSSE3 version sits under `#if defined(__SSSE3__)`, as the user decided on 2026-12-05 in extending the `#ifdef __AVX2__` rule to `__SSSE3__` and `__PCLMUL__`. AVX2 (`-march=x86-64-v3`) runs 32 bytes per lookup. On 64 KiB, against the same build's `validate`:

| Text | SSSE3, 16 bytes | AVX2, 32 bytes |
| --- | --- | --- |
| ASCII | 0.028x | 0.038x of a `validate` that the v3 flags made twice as fast (525 ns) |
| Cyrillic | 0.175x | 0.085x |
| CJK | 0.16x | 0.090x |

Below 64 bytes the target files do no block work, so short text costs what the portable path costs.[^kl-short]

### 7. `count` and `equals_ignore_case` use 16-byte portable vectors, no leaf

Both compile to SSE2 and Neon from portable vector types (spec 7.11), so they need no target file, which is the decision's "portable code in 16-byte vectors". `count` subtracts the lane mask of `(Vec16i8)bytes > -65` (a byte that is not `10xxxxxx`) from a byte accumulator, and sums the accumulator's lanes every 255 blocks, before a lane can wrap. `equals_ignore_case` sets bit `0x20` of each lane between `'A'` and `'Z'` in both views and compares with `!=`, which gives one `bool` for the 16 lanes. Both finish the last 0 to 15 bytes with today's loop.

| Function | 24 B or 8 B | 32 B | 4 to 64 KiB |
| --- | --- | --- | --- |
| `count` | 0.77x (24 B; 1.14x with `-march=x86-64-v3`) | | 0.10x (64 KiB; 0.25x with v3) |
| `equals_ignore_case` | 1.0x (8 B) | 0.079x | 0.065x (4 KiB) |

### 8. `Str::find` switches from `memchr` to vectors when candidates come close

`find` keeps today's loop of `memchr` for the needle's first byte while it skips ahead: a candidate is checked by its last byte, then `memcmp`. When a candidate fails within 16 bytes of the previous search start, the rest of the text goes to a 16-byte vector search: per 16 positions, the lanes where the text equals the needle's first byte at the position and its last byte at the position plus `needle.len - 1`, each such lane then checked with `memcmp`. Needles of one byte stay `find_byte`.[^find-switch]

| 64 KiB of English-like words | today's `find` | vectors only | hybrid |
| --- | --- | --- | --- |
| `"the end"`, a common first byte | 27.7 µs | 2.4 µs (0.088x) | 3.3 µs (0.12x) |
| `"zebra"`, a first byte that never occurs | 0.41 µs | 2.2 µs (5.4x) | 0.41 µs (1.0x) |
| `" thx "`, a space first | 69.4 µs | 13.1 µs (0.19x) | 14.2 µs (0.21x) |
| 64 B, `"the end"` | 37.9 ns | 6.6 ns | 10.4 ns (0.28x) |
| 64 B, `"zebra"` | 2.26 ns | | 3.74 ns (1.65x) |

The rare-first-byte case keeps glibc's `memchr` speed, which no 16-byte loop reaches; the cost is 1.5 ns on short texts whose first byte never occurs.

---

## Public API

No public name changes. New modules and internal names:

```cove
// std::text::utf8::scan (every file) and std::text::utf8::scan::portable
inline size_t valid_prefix(Str s);    // a valid prefix length at a character boundary; may stop early

// std::text::utf8::scan::portable only, internal to the target files
inline size_t boundary(Str s, size_t i);                         // Decision 3's rule
const uint8_t FIRST_HIGH[16], FIRST_LOW[16], SECOND_HIGH[16];    // Keiser–Lemire's tables, one declaration each

// std::text::utf8::scan on x86-64 and AArch64 only, internal
size_t blocks(Str s);    // Keiser–Lemire over whole 64-byte blocks, then boundary(); declared on x86-64 only
                         // under #if defined(__SSSE3__) (AVX2 implies SSSE3)
```

The tables are exported constants, not statics, because `blocks` in the target files reads them; every declaration gets a doc comment saying it is internal.

---

## Implementation

**The tables**, in `scan/portable.cove`, written with simdjson's names for the error bits (an anonymous `enum : uint8_t` in the same file):

```cove
enum : uint8_t {
    TOO_SHORT = 1 << 0,         // a lead byte followed by a byte that does not continue it
    TOO_LONG = 1 << 1,          // a continuation byte after an ASCII byte
    OVERLONG_3 = 1 << 2,        // E0 followed by 80 to 9F
    TOO_LARGE = 1 << 3,         // above U+10FFFF
    SURROGATE = 1 << 4,         // ED followed by A0 to BF
    OVERLONG_2 = 1 << 5,        // C0 or C1
    TOO_LARGE_1000 = 1 << 6,    // F5 and above, or F4 followed by 90 and above
    OVERLONG_4 = 1 << 6,        // F0 followed by 80 to 8F
    TWO_CONTS = 1 << 7,         // a continuation byte after a continuation byte
    CARRY = TOO_SHORT | TOO_LONG | TWO_CONTS,
};
```

`FIRST_HIGH` (by the high nibble of the previous byte), `FIRST_LOW` (by its low nibble) and `SECOND_HIGH` (by the high nibble of the byte) are, in hex, the values these expressions give, which the prototype's tests confirmed:

```text
FIRST_HIGH   02 02 02 02 02 02 02 02 80 80 80 80 21 01 15 49
FIRST_LOW    E7 A3 83 83 8B CB CB CB CB CB CB CB CB DB CB CB
SECOND_HIGH  01 01 01 01 01 01 01 01 E6 AE BA BA 01 01 01 01
```

Write them as the expressions, one entry per nibble with a comment per row, as simdjson's `lookup4` writes them: `FIRST_HIGH` is `TOO_LONG` × 8, `TWO_CONTS` × 4, `TOO_SHORT | OVERLONG_2`, `TOO_SHORT`, `TOO_SHORT | OVERLONG_3 | SURROGATE`, `TOO_SHORT | TOO_LARGE | TOO_LARGE_1000 | OVERLONG_4`; `FIRST_LOW` is `CARRY | OVERLONG_3 | OVERLONG_2 | OVERLONG_4`, `CARRY | OVERLONG_2`, `CARRY`, `CARRY`, `CARRY | TOO_LARGE`, then `CARRY | TOO_LARGE | TOO_LARGE_1000` for nibbles 5 to 15 but 13, which adds `SURROGATE`; `SECOND_HIGH` is `TOO_SHORT` × 8, `TOO_LONG | OVERLONG_2 | TWO_CONTS | OVERLONG_3 | TOO_LARGE_1000 | OVERLONG_4`, `TOO_LONG | OVERLONG_2 | TWO_CONTS | OVERLONG_3 | TOO_LARGE`, `TOO_LONG | OVERLONG_2 | TWO_CONTS | SURROGATE | TOO_LARGE` twice, `TOO_SHORT` × 4. Above them, the licence notice of simdjson (Apache-2.0 or MIT) as a `//` comment, as std's other ports carry theirs.

**One block's error bits**, the SSSE3 form (`static inline`, inside `#if defined(__SSSE3__)`; AVX2's is the same with `_mm256_` names, `_mm256_broadcastsi128_si256` of each table, and `before = _mm256_permute2x128_si256(prev, input, 0x21)` as the first operand of every `_mm256_alignr_epi8`, since AVX2 aligns within 128-bit lanes):

```cove
static inline __m128i check16(__m128i input, __m128i prev) {
    __m128i nibble = _mm_set1_epi8(0x0F);
    __m128i prev1 = _mm_alignr_epi8(input, prev, 15);    // each byte's predecessor
    __m128i high1 = _mm_and_si128(_mm_srli_epi16(prev1, 4), nibble);
    __m128i high2 = _mm_and_si128(_mm_srli_epi16(input, 4), nibble);
    __m128i special = _mm_and_si128(_mm_and_si128(
        _mm_shuffle_epi8(load(portable::FIRST_HIGH), high1),
        _mm_shuffle_epi8(load(portable::FIRST_LOW), _mm_and_si128(prev1, nibble))),
        _mm_shuffle_epi8(load(portable::SECOND_HIGH), high2));
    // A byte 2 or 3 after a 3- or 4-byte lead must be a continuation: 0x80 where one must be.
    __m128i third = _mm_subs_epu8(_mm_alignr_epi8(input, prev, 14), _mm_set1_epi8((char)(0xE0 - 0x80)));
    __m128i fourth = _mm_subs_epu8(_mm_alignr_epi8(input, prev, 13), _mm_set1_epi8((char)(0xF0 - 0x80)));
    __m128i must = _mm_and_si128(_mm_or_si128(third, fourth), _mm_set1_epi8((char)0x80));
    return _mm_xor_si128(must, special);
}
```

`load(t)` stands for `_mm_loadu_si128((const __m128i *)(const void *)t)`. The Neon form uses `vextq_u8(prev, input, 15)`, `vshrq_n_u8(x, 4)`, `vandq_u8`, `vqtbl1q_u8(vld1q_u8(table), index)`, `vqsubq_u8`, `vorrq_u8` and `veorq_u8`; "any bit set" is `vmaxvq_u8(v) != 0` and "all ASCII" is `vmaxvq_u8(v) < 0x80`.

**`blocks`**, the SSSE3 branch (the AVX2 branch has two 32-byte loads instead of four 16-byte ones, and `_mm256_testz_si256(error, error) == 0` for the test):

```cove
size_t blocks(Str s) {
    const unsigned char *p = (const unsigned char *)s.data;
    size_t i = 0;
    // prev = 0; incomplete = 0; MAX = 0xFF … 0xFF 0xEF 0xDF 0xBF
    for (; s.len - i >= 64; i += 64) {
        // a, b, c, d = the four 16-byte loads at p + i
        // all ASCII (movemask of a | b | c | d is 0):  error = incomplete; incomplete = 0
        // else: error = check16(a, prev) | check16(b, a) | check16(c, b) | check16(d, c); incomplete = subs(d, MAX)
        // prev = d
        // if movemask(cmpeq(error, 0)) != 0xFFFF: break    -- i stays at this block's start
    }
    return portable::boundary(s, i);
}
```

**The x86-64 `valid_prefix`**:

```cove
inline size_t valid_prefix(Str s) {
    size_t i = 0;
#if defined(__SSSE3__)
    i = s.len >= 64 ? blocks(s) : 0;
#endif
    return i + portable::valid_prefix(s.slice(i, s.len));
}
```

**The portable `valid_prefix`**: `n = 0`; while `s.len - n >= 8` and the 8 bytes at `n`, read with `memcpy` into a `uint64_t`, have no bit in `0x8080808080808080`, `n += 8`; return `n`.

**`count`**, from the prototype that the comparison test passed:

```cove
size_t count(Utf8 text) {
    size_t points = 0;
    size_t i = 0;

    while (text.len - i >= 16) {
        Vec16u8 sums = {};    // per lane, the code points of up to 255 blocks
        size_t end = i + (text.len - i >= 255 * 16 ? 255 * 16 : (text.len - i) / 16 * 16);

        for (; i < end; i += 16) {
            Vec16i8 bytes;
            memcpy(&bytes, text.data + i, 16);
            sums -= (Vec16u8)(bytes > -65);    // -1 in each lane that does not continue a sequence (not 10xxxxxx)
        }

        // The 16 lane sums: pairs of bytes into 16-bit sums, then a multiply adds the four of each half.
        Vec2u64 w = (Vec2u64)sums;
        Vec2u64 pairs = (w & 0x00FF00FF00FF00FF) + ((w >> 8) & 0x00FF00FF00FF00FF);
        points += (size_t)((pairs[0] * 0x0001000100010001) >> 48) + (size_t)((pairs[1] * 0x0001000100010001) >> 48);
    }

    for (; i < text.len; i++) {
        points += (text.data[i] & 0xC0) != 0x80;    // 10xxxxxx continues a sequence
    }

    return points;
}
```

**`find`**'s vector part, a `static` function of `std::string` that `find` calls with the rest of the text:

```cove
// first, last = the needle's first and last bytes as uint8_t; k = needle.len >= 2
for (size_t i = 0; s.len - i >= k - 1 + 16; i += 16) {    // both 16-byte loads stay inside s
    Vec16u8 a, Vec16u8 b loaded with memcpy from s.data + i and s.data + i + k - 1
    Vec16i8 both = (a <= first) & (a >= first) & (b <= last) & (b >= last);    // == per lane (spec 7.11)
    if (both == 0) continue;
    uint64_t mask = one bit per lane: per 8-byte half w of (Vec2u64)both & 0x8080808080808080, (w * 0x0002040810204081) >> 56
    for (; mask != 0; mask &= mask - 1):
        at = i + __builtin_ctzll(mask); if memcmp(s.data + at + 1, needle.data + 1, k - 2) == 0: return at
}
// then the last positions one at a time, first byte then memcmp
```

`find`: an empty needle is found at 0; a needle longer than the text is `NOT_FOUND`; one byte is `find_byte`. Otherwise loop: `memchr` for the first byte over the starts that leave room for the needle; none is `NOT_FOUND`; a candidate whose last byte and middle match is the answer; otherwise note whether it was within 16 bytes of the search start, move the start past it, and leave the loop for the vector part when it was (or when no room is left). The vector part's result is offset by where it started.

**`tests/run.sh`**: plan 1's `wide` list for `x86_64` gains a first entry, `"ssse3 sse4_2|-march=x86-64-v2"`, which compiles the SSSE3 branch; the v3 entry compiles the AVX2 one.

---

## Ordered Implementation Steps

1. **The portable leaf.** Create `lib/std/text/utf8/scan/portable.cove`: license header, module comment, `import std::libc::stddef { size_t };`, `import std::libc::stdint;`, `import std::libc::string as cstring;`, `import std::string { Str };`, the error-bit enum, the three tables with the simdjson notice, `boundary` and `valid_prefix`, each with a doc comment. Create `lib/std/text/utf8/scan.cove` re-exporting it. Check: `cove deps` in a copy of `tests/std` lists both once `utf8` imports the leaf (step 4).
2. **The x86-64 file.** Create `lib/std/text/utf8/scan.x86_64.cove`: `import c "immintrin.h" { __m128i, __m256i };`, `import std::text::utf8::scan::portable;`, the same `Str` and `size_t` imports and export as the portable file, `check16` and `blocks`' SSSE3 branch under `#if defined(__SSSE3__)`, `check32` under `#if defined(__AVX2__)`, `blocks` with `#if defined(__AVX2__)` / `#else` inside its body, and `valid_prefix`. Every intrinsic call stays inside a branch whose macro enables it.
3. **The AArch64 file.** Create `lib/std/text/utf8/scan.aarch64.cove` with `import c "arm_neon.h";`, a `static inline` `check` and `blocks`' loop (four 16-byte blocks per step, as the SSSE3 branch), `blocks` and `valid_prefix` without `#if`, since Neon is in every AArch64 build. Check as plan 1's step 4: a scratch copy with `import c "stddef.h"`, `import c "stdint.h"` and a local stand-in for `Str`, `cove emit --cflag --target=aarch64-linux-gnu --cflag -ffreestanding`, then clang's compile of each `.c`.
4. **`validate`.** In [lib/std/text/utf8.cove:70-88](lib/std/text/utf8.cove#L70) import `std::text::utf8::scan` and write `validate` as in Decision 4; its doc comment keeps its contract. Check: the existing `validate` tests pass.
5. **`count`.** Import `std::types::vector { Vec16u8, Vec16i8, Vec2u64 }` and `std::libc::string as cstring` in `utf8.cove`; write `count` as in Implementation. Its doc comment adds the cost.
6. **`equals_ignore_case`.** In [lib/std/text/ascii.cove:36-49](lib/std/text/ascii.cove#L36), the same two imports, and the 16-lane loop of Decision 7 before today's loop, which handles the rest.
7. **`find`.** In [lib/std/string.cove:98-121](lib/std/string.cove#L98), import `std::types::vector { Vec16u8, Vec16i8, Vec2u64 }`, add the static vector search and rewrite `find` as in Implementation. Update the comment above the `memchr` loop.
8. **Tests** (Expected Behaviour) in `tests/std/source/text/utf8_test.cove`, `text/ascii_test.cove`, `string_test.cove`, and a new `tests/std/source/text/utf8/scan_test.cove`. Turn `validates_4_kib_of_ascii` into benchmarks of 64 KiB of ASCII and of Cyrillic, and add one each for `count`, `equals_ignore_case` at 4 KiB and `find` with a common and a rare first byte.
9. **`tests/run.sh`**: the `x86-64-v2` entry. Check: `bash -n tests/run.sh`.
10. **Documents** and **records** (Documentation Impact; `.agents/ssot/simd-in-std.md`, with the 2026-12-05 decisions on `__SSSE3__` and the ASCII fast path, dated, `strings.md`, `std-simdutf.md`, `.agents/ssot/README.md`'s SIMD line, `ROADMAP.md`, `NOTES.md`, `CLAUDE.md`'s description of the std runs).

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Create | `lib/std/text/utf8/scan.cove` |
| Create | `lib/std/text/utf8/scan/portable.cove` |
| Create | `lib/std/text/utf8/scan.x86_64.cove` |
| Create | `lib/std/text/utf8/scan.aarch64.cove` |
| Modify | `lib/std/text/utf8.cove` |
| Modify | `lib/std/text/ascii.cove` |
| Modify | `lib/std/string.cove` |
| Create | `tests/std/source/text/utf8/scan_test.cove` |
| Modify | `tests/std/source/text/utf8_test.cove` |
| Modify | `tests/std/source/text/ascii_test.cove` |
| Modify | `tests/std/source/string_test.cove` |
| Modify | `tests/run.sh` |
| Modify | `docs/std/text.md` |
| Modify | `docs/std/string.md` |
| Modify | `docs/build.md` |
| Modify | `docs/rationale.md` |
| Modify | `.agents/ssot/simd-in-std.md` |
| Modify | `.agents/ssot/strings.md` |
| Modify | `.agents/ssot/std-simdutf.md` |
| Modify | `.agents/ssot/README.md` |
| Modify | `ROADMAP.md` |
| Modify | `NOTES.md` |
| Modify | `CLAUDE.md` |

---

## Expected Behaviour

Unit-testable in `tests/std`; the wider runs of `tests/run.sh` run the same tests through the SSSE3 and AVX2 branches.

**`validate` against a reference** (`utf8_test.cove`, `[[test]] void validate_agrees_with_decoding_one_at_a_time()`): the reference is today's loop (decode from 0, stop at the first `(REPLACEMENT, 1)`), written in the test. For 100,000 texts, each 0 to 300 bytes cut from a mix of ASCII, Cyrillic (2 bytes), CJK (3 bytes) and emoji (4 bytes), `validate` gives the reference's prefix length and flag after each of these changes, one per text:

- none (valid);
- a random byte replaced by a random value;
- a byte at offset 61 to 67 or 125 to 131 replaced by `0x80` to `0xFF`, so errors fall at and around block edges;
- the text cut so a multi-byte sequence straddles offset 64 or 128 (valid) or ends the text unfinished (invalid);
- a lead byte at offset 63 followed by 64 ASCII bytes (the incomplete-then-ASCII case: invalid at 63);
- `C0 80`, `E0 80 80`, `ED A0 80`, `F4 90 80 80`, `F8 88 80 80 80` placed at offset 62 (each invalid at 62).

**`valid_prefix`'s contract** (`scan_test.cove`, `[[test]] void each_valid_prefix_keeps_its_contract()`), for `scan::valid_prefix` and `portable::valid_prefix` on the same texts: the result `n` is at most the length, the reference finds `s.slice(0, n)` valid, and decoding from 0 lands exactly on `n`. The portable one returns the length for any text of whole 8-byte ASCII words. Where the leaf has blocks (`scan::valid_prefix` of 64 bytes of Cyrillic is not 0, which the portable one always gives), a valid text of 200 bytes of Cyrillic gives at least 189: three whole blocks, less at most 3 bytes of a straddling sequence.

**`boundary`** (`scan_test.cove`): the five rows of Decision 3's table, and `boundary(s, 0) == 0`.

**`count`** (`utf8_test.cove`): for valid texts of 0 to 5,000 bytes (past 4,080, where the lane sums are flushed), from each script, `count` equals a byte-by-byte reference; `count` of an empty `Utf8` is 0.

**`equals_ignore_case`** (`ascii_test.cove`): for lengths 0 to 100, a text against itself with random case flips is equal; with one byte changed at any offset it is not; `'@'` and `'`'`, `'['` and `'{'`, `0xC1` and `0xE1` (bytes 0x20 apart outside `A` to `Z`) are not equal; different lengths are not equal.

**`find` against a naive search** (`string_test.cove`): for 100,000 haystacks of 0 to 300 bytes of words in which `t` and space are frequent, and needles of 0 to 20 bytes cut from the haystack, from another haystack or fixed (`"the end"`, `"zebra"`, a needle equal to the haystack, one byte longer), `find` equals a naive left-to-right search, the first match when there are several and overlapping ones (`"aab"` in `"aaab"` at 1).

---

## Verification

- `cove test` in a copy of `tests/std` in debug, `--release`, `--release --cflag -UNDEBUG`, and `--release --cflag -UNDEBUG` with `--cflag -march=x86-64-v2` and with `--cflag -march=x86-64-v3 --cflag -mpclmul`, one at a time, each after checking `pgrep -af "make|cove |clang|run.sh"` and `MemAvailable`.
- The new benchmarks in that copy with no extra flags, with `-march=x86-64-v2` and with `-march=x86-64-v3`: validation of 64 KiB Cyrillic at about 0.17x of the old `validate` with v2 and 0.09x with v3; ASCII about 4x faster without flags; `count`, `equals_ignore_case` and `find` as in the Decisions.
- The AArch64 compile check of step 3; the Arm CI job runs the tests on AArch64 once the user pushes.
- `make test` only through the guarded wrapper, one heavy run at a time.
- `tests/project/test_vscode.sh` passes; it indexes the x86-64 file's lines that the default flags keep, so the doc comments inside `#if defined(__SSSE3__)` and `__AVX2__` regions are checked by reading (a known gap recorded in step 10).
- `make docs` with `--strict` when the venv exists; license headers on the four new `.cove` files and the test file.
- Size, against the budget, as plan 1 computes it, over `lib/std tests/run.sh`, adding the `#if`, `#elif`, `#else` and `#endif` lines by hand.

---

## Documentation Impact

- `docs/std/text.md`: the `validate` and `count` rows at [lines 53-54](docs/std/text.md#L53) give the new costs (validate: one pass, 64-byte blocks by Keiser–Lemire with SSSE3, AVX2 or Neon, else an 8-byte ASCII test; count: 16 bytes per step); the `equals_ignore_case` row at [line 145](docs/std/text.md#L145) likewise; a short paragraph names `std::text::utf8::scan` and `scan::portable` and links `docs/build.md#instruction-sets`. The comparison with `std::text::simdutf` stays: simdutf chooses at run time and covers UTF-16, UTF-32 and base64.
- `docs/std/string.md`: the `find` row at [line 68](docs/std/string.md#L68): `memchr` while candidates are far apart, then 16 bytes per step on first and last bytes; worst case still `len * needle.len`.
- `docs/build.md`'s `## Instruction sets` (plan 1): rows for UTF-8 validation (x86-64 baseline: 8-byte ASCII test; `-march=x86-64-v2`: Keiser–Lemire in 16 bytes; v3: 32 bytes; AArch64: Neon).
- `docs/rationale.md`, the standard library's "Not chosen": a 16-byte vector ASCII fast path (slower on non-ASCII and short text); Keiser–Lemire in portable vectors (no table lookup by a run-time index in vector types); vectors alone for `find` (5.4 times slower than `memchr` when the first byte is rare); the existing simdutf bullet at [docs/rationale.md:1442](docs/rationale.md#L1442) now says the SIMD pass did give `std::text::utf8` Cove's own vector code.
- No spec, tour, from-c or README change.

---

## Potential Challenges

- **Intrinsics outside their branch are clang errors, not Cove ones**: an SSSE3 or AVX2 call compiled without its flag fails with "requires target feature". Keep `check16`, `check32` and the branch bodies inside their `#if`, and run the v2 and v3 test runs; on hosts without the flags they print `SKIP`, and CI's coverage of them is verified once pushed (user decision, 2026-12-05).
- **An `inline` function may not use a `static`** (spec 7.5): the tables are exported constants and the helpers `static inline`, called only from `blocks`, an ordinary function.
- **The doc-comment check sees only the default flags' lines** of the x86-64 file; the declarations inside `#if` regions need their doc comments all the same.
- **`==` on vectors gives one `bool`** (spec 7.11): lane equality is `(a <= b) & (a >= b)`, which clang compiles to `pcmpeqb`.
- **Measured baselines moved with code layout**: the same `validate` measured 13 µs and 26 µs on 64 KiB of ASCII in two builds. Compare variants within one `bench::compare`, never across builds.
- **`str-empty-null`** (drafted alongside) lets `Str.data` be null when `len` is 0; every new loop reads `data` only when `len` is at least 8 or 16, so it holds either way.

---

## Critical Files

- Plan 1, `plans/std-simd-pass-leaves.md`: the leaf layout, the wider runs and the instruction-set section this plan extends.
- [lib/std/text/utf8.cove](lib/std/text/utf8.cove#L1), [lib/std/text/ascii.cove](lib/std/text/ascii.cove#L1), [lib/std/string.cove:91-121](lib/std/string.cove#L91).
- [lib/std/types/vector.cove](lib/std/types/vector.cove#L27): `Vec16u8`, `Vec16i8`, `Vec2u64`.
- [docs/spec.md section 7.11](docs/spec.md#711-vector-types) (operators, casts) and [section 7.5](docs/spec.md#75-inlining).
- [.agents/ssot/simd-in-std.md](.agents/ssot/simd-in-std.md), [.agents/ssot/std-simdutf.md](.agents/ssot/std-simdutf.md), [.agents/ssot/strings.md](.agents/ssot/strings.md).
- simdjson's `src/generic/stage1/utf8_lookup4_algorithm.h` and simdutf's `src/generic/utf8_validation/utf8_lookup4_algorithm.h`: the algorithm and its tables.

---

## Non-Goals

- **Bulk case conversion** (`to_upper` of a `Str` into a buffer): no such API exists, and the pass adds none.
- **A 32-byte vector `count` or `find` under `__AVX2__`**: 16-byte portable vectors already gave 4 to 15 times on long inputs; wider paths are a later measurement.
- **Run-time dispatch**, as `std::text::simdutf` has: decided against for tier 1; simdutf stays the opt-in for it.
- **Validating with AVX-512**: not measured; `-march=x86-64-v4` takes the AVX2 branch.
- **Measuring the AArch64 file**: no AArch64 machine.

---

## Addendum: Measurements

Same machine and method as plan 1's addendum. Every row compares two variants in one `bench::compare`, in one build.

**`validate`**, 64 KiB unless shown, against `utf8::validate` of the stack tip in the same build:

| Text | Flags | `validate` | Variant | Ratio |
| --- | --- | --- | --- | --- |
| ASCII | `-mssse3` | 25.9 µs | Keiser–Lemire 16 B | 0.719 µs (0.028x) |
| Cyrillic | `-mssse3` | 28.1 µs | Keiser–Lemire 16 B | 4.92 µs (0.175x) |
| CJK | `-mssse3` | 30.8 µs | Keiser–Lemire 16 B | 4.92 µs (0.16x) |
| ASCII, 24 B | `-mssse3` | 10.7 ns | Keiser–Lemire 16 B, the whole text padded to 64 | 11.7 ns (1.09x) |
| Cyrillic, 24 B | `-mssse3` | 10.6 ns | Keiser–Lemire 16 B, padded | 12.0 ns (1.14x) |
| ASCII | `-march=x86-64-v3` | 14.0 µs | Keiser–Lemire 32 B | 0.525 µs (0.038x) |
| Cyrillic | `-march=x86-64-v3` | 34.1 µs (±9%) | Keiser–Lemire 32 B | 2.91 µs (0.085x) |
| CJK | `-march=x86-64-v3` | 30.5 µs | Keiser–Lemire 32 B | 2.74 µs (0.090x) |
| ASCII | none | 13.0 µs | 8-byte ASCII test, in `utf8`'s module | 3.19 µs (0.245x) |
| Cyrillic | none | 30.7 µs | the same | 33.7 µs (1.10x) |
| CJK | none | 29.9 µs | the same | 34.5 µs (1.16x) |
| ASCII, 24 B | none | 5.96 ns | the same | 2.77 ns (0.46x) |
| Cyrillic, 24 B | none | 10.0 ns | the same | 12.8 ns (1.28x) |
| ASCII | `-mssse3` | 26.0 µs | 16-byte vector ASCII test, from another module | 1.50 µs (0.058x) |
| Cyrillic | `-mssse3` | 34.9 µs (±24%) | the same | 66.2 µs (1.9x) |
| ASCII, 24 B | `-mssse3` | 10.7 ns | the same | 6.37 ns (0.60x) |

The 8-byte test measured from another module was 2.1 times slower on Cyrillic, because `decode`'s inline copy compiled worse there; inside `utf8`'s own module it cost the 10 to 28% shown. The padded 24-byte rows are why the target files skip block work below 64 bytes. The validator prototypes agreed with `validate` on 200,000 random texts of 0 to 63 bytes with random and high-byte corruptions, in both the SSSE3 and the v3 build.

**`count`**, Cyrillic, against `utf8::count`:

| Size | Flags | `count` | 16-byte vectors |
| --- | --- | --- | --- |
| 64 KiB | none | 9.55 µs | 0.961 µs (0.101x) |
| 24 B | none | 3.81 ns | 2.92 ns (0.767x) |
| 64 KiB | `-march=x86-64-v3` | 3.52 µs | 0.882 µs (0.25x) |
| 24 B | `-march=x86-64-v3` | 2.96 ns | 3.36 ns (1.14x, ±5%) |

**`equals_ignore_case`**, a lower-case text against its upper-case copy:

| Size | `equals_ignore_case` | 16-byte vectors |
| --- | --- | --- |
| 8 B | 5.97 ns | 6.00 ns (1.01x) |
| 32 B | 24.3 ns | 1.91 ns (0.079x) |
| 4 KiB | 3,064 ns | 199 ns (0.065x) |

With `-march=x86-64-v3`: 6.10 against 6.21 ns, 25.9 against 1.86 ns, 3,034 against 177 ns.

**`Str::find`**, 64 KiB of words drawn from the 16 commonest English words unless shown: the table in Decision 8. The SSE2 intrinsic version of the vector search measured the same as the portable one (2.34 against 2.44 µs for `"the end"`, 2.19 against 2.25 µs for `"zebra"`), so no target file.

---

## Notes

[^leaf-not-utf8]: Target files for `std::text::utf8` itself would replace the whole module per architecture (spec 2.7: "A target file is the whole module"), so `Utf8`, `decode`, `encode`, `validate` and `count` would be written three times, and a change to any of them made three times. The leaf holds only what differs, as research/simd-selection.md section 5 recommends and the 2026-11-26 decision chose; the files are still Cove target files under `std::text::utf8`, which is what the 2026-12-04 decision asked for instead of simdutf.

[^why-inline]: `validate` calls `valid_prefix` at every ASCII byte of the part it decodes (Decision 4). With the portable file that is every ASCII byte of the text, so `valid_prefix` must inline into `validate`'s loop, as a call there costs more than the 8-byte test. An `inline` function may not use a `static` of its module (spec 7.5), so the block loop, which reads the tables, is the separate ordinary function `blocks`, and the tables are exported.

[^incomplete]: simdjson's `is_incomplete`: `saturating_sub(input, max_value)` with `max_value` 255 everywhere but the last three lanes, `0xF0 - 1`, `0xE0 - 1`, `0xC0 - 1`, is non-zero exactly when the last byte is a lead byte, or the second-last starts a 3- or 4-byte sequence, or the third-last a 4-byte one. A block that is not all ASCII checks these bytes as the next block's predecessors through `prev`; only the all-ASCII skip needs the incomplete bits. At the end of the blocks, `boundary` hands an unfinished sequence to `decode`, so the incomplete bits are not needed there.

[^bounded]: After `blocks` stops at a failing block, the loop calls `valid_prefix` again at each ASCII byte before the error; each call runs at most one block before failing again, and the error lies within the 64 bytes plus 3 of where the blocks stopped, so the extra work is bounded by about 67 blocks. Where the blocks reached the end, the loop sees at most 63 bytes plus 3.

[^ascii-path]: The 16-byte vector fast path loaded and tested 16 bytes before every character, and fell out of its loop at every non-ASCII byte; the 8-byte test runs only where an ASCII byte starts, which is what Decision 4's loop does, and on text without ASCII it costs the one comparison `decode` makes anyway, which still measured 16% on CJK. The cost on non-ASCII text applies only where no target file replaces the leaf: x86-64 builds without `-march=x86-64-v2` or later, and architectures other than x86-64 and AArch64.

[^kl-short]: The prototype padded every text to whole 64-byte blocks, which made 24-byte texts 9 to 14% slower than `validate`. `blocks` runs only when 64 bytes or more are left, so a short text pays one comparison of its length and then the portable path. Keiser–Lemire at 16 bytes also beat the 8-byte ASCII test on long ASCII (0.72 against 1.65 µs), so the target files use the blocks for ASCII too.

[^find-switch]: The 16-byte threshold is the vector loop's stride: a candidate closer than that means `memchr` returns before it has done a vector's worth of work. glibc's `memchr` reaches 160 bytes per ns here (AVX2 and EVEX, chosen at load time), which a 16-byte search at about 30 bytes per ns cannot match, so a rare first byte should stay with `memchr`; a frequent one costs `memchr` a call per occurrence, where the vector search handles 16 positions per step and checks two bytes before any `memcmp` (Wojciech Muła, "SIMD-friendly algorithms for substring searching", 2016, the generic SIMD variant). The switch is one-way, so a text that turns from frequent to rare first bytes stays in the vector part; it never loses more than the rare-byte row's ratio on what is left.

## Implementation Notes

- **Start point and drift.** Implemented on `feature/std-simd-pass-text`, started at 34f12fb5 (the tip of `feature/std-simd-pass-leaves`), with seven branches under it that the plan was not drafted against. None changed what the plan relies on: `utf8.cove`, `ascii.cove` and `string.cove`'s `find` were as the plan shows, line numbers apart. `tests/run.sh`'s wider runs are plan 1's `wide` list, which the plan's step 9 extends.
- **The tables' source and notice.** The plan named simdjson's notice; the tables and the algorithm were ported from simdutf's `src/generic/utf8_validation/utf8_lookup4_algorithm.h` at v9.5.1 (commit 9392cd2a), which is the copy on this machine (`~/cpp/external_repos/simdutf`) and has the same tables, so `scan/portable.cove` carries simdutf's MIT notice, names the commit and credits Keiser and Lemire's paper and simdjson.
- **Unfinished sequences before an all-ASCII block.** The plan's Decision 3 kept simdjson's *incomplete* bits, a saturating subtraction of a per-byte maximum from the last register. The blocks instead keep a flag, `checked`, set after each block they check: an all-ASCII block after one stops the blocks when `portable::boundary(s, i)` moves back from `i`, which is the same condition (a lead byte 1, 2 or 3 bytes back that starts a longer sequence) and needs no 32-byte table for AVX2 nor a third copy for Neon. An earlier form computed `boundary` after every checked block; testing it only before an all-ASCII block was 5% faster on 64 KiB of Cyrillic with AVX2 (2.80 against 2.94 µs) and 14% on ASCII.
- **Where the x86-64 branches sit.** Each branch's helpers (`table` and `check` for AVX2, `load` and `check` for SSSE3) sit in one file-scope `#if defined(__AVX2__)` / `#elif defined(__SSSE3__)`, both checks named `check`, so a build compiles only the helpers it calls; `blocks` is under `#if defined(__SSSE3__)` with the AVX2 and SSSE3 loops in an `#if` / `#else` inside, and `valid_prefix` calls it under `#if defined(__SSSE3__)`, as the plan's step 2 has it.
- **`count`.** The plan's loop ran 1.74 µs on 64 KiB of Cyrillic in one benchmark build and 0.95 µs in another, with the same instructions (one load, compare and subtract per 16 bytes): a code-layout effect. `#pragma clang loop unroll_count(2)` above the inner loop made it 0.80 to 0.87 µs in every build; 4 also gave 0.81 µs but made 24 bytes slower with `-march=x86-64-v3` (3.03 against 2.53 ns).
- **`find`.** The vector part is `find_by_vectors(s, from, needle)`, which takes the whole view and a start and returns an index into it, called from inside the `memchr` loop when a candidate falls within 16 bytes of where its search began; so `find` needs no flag or offset after the loop. A needle of 0 or 1 byte is handled in one test.
- **The AArch64 file** imports `std::libc::stdint` for `uint8_t`, which the plan's step 3 did not list: in the scratch project, `uint8_t` was not visible through `arm_neon.h` alone, so the file names its import as `crc32.aarch64.cove` does. The scratch check followed plan 1's: `import c` of `stddef.h` and `stdint.h`, a local `Str` with `slice`, the portable file with `memcpy` from a stand-in header, and `c_visibility = "transitive"`; `cove emit -Werror --cflag --target=aarch64-linux-gnu --cflag -ffreestanding` passed, chose `scan.aarch64.cove`, and clang 20 compiled every `.c` with `-std=c23 -O2 -Wall -Wextra` (24 `tbl` instructions in the scan module). No emulator is installed, so the Neon code has not run; the Arm CI job runs it.
- **Tests.** The texts are made by one helper module, `tests/std/source/text/utf8/texts.cove` (xorshift64, `fill` by script, `make` with the plan's six changes aimed at a random multiple of 8 from 8 to 288 rather than only 64 and 128, and the reference decoder), which `utf8_test`, `scan_test` and `ascii_test` import, so the two validator tests run on the same texts. Beside the plan's tests, `validate_agrees_at_every_edge` puts each of 17 sequences (valid ones, the plan's invalid ones, a lone continuation, sequences cut by ASCII or by a lead, `FF`) at every offset from 0 to 200 after ASCII and after Cyrillic, cut after each of its bytes (unfinished at the end, in the tail) and followed by 70 bytes of ASCII and of the script before, so every 8-byte word, 16- and 32-byte register and 64-byte block edge is crossed by every length and error. The boundary test has the plan's five rows and three more (whole 3- and 4-byte sequences, an empty view). The committed validate benchmarks use `bench::start`, not a comparison with the reference: `decode`'s inline copy compiles slower in a test module than in utf8's own (35.7 µs against 13.6 for the same loop on 64 KiB of ASCII), which would flatter validate. The `find` benchmark with a common first byte searches for `"the zebra"`, which the benchmark's words never contain, as `"the end"` occurs near the start of the test's word list.
- **Mutations.** Each of these made the tests fail in the build that compiles it: no stop for an unfinished sequence before an ASCII block (SSSE3 and AVX2), `checked` never set, the third `boundary` test at `0xF8`, the fourth-byte shift at 14 instead of 13 (SSSE3, AVX2), a wrong `permute2x128` (AVX2), `prev` not kept (SSSE3), `SURROGATE` dropped from `FIRST_LOW` or `OVERLONG_3` from `FIRST_HIGH`, `count`'s flush after 256 steps, a wrong shift in `lane_bits`, `find_by_vectors` starting one byte late, and `equals_ignore_case`'s range to `'['`. Switching `find` to the vectors at its first candidate left every test passing, as it should.
- **`test_vscode.sh`.** The first `make test` failed only `project/test_vscode`: `execFileSync` of `cove check --tests --index` in a project importing `std::test` stopped with `ENOBUFS`. That index was 1,041,081 bytes at the start point, 7 KB under `execFileSync`'s default buffer of 1 MB, and `std::string`'s import of `std::types::vector` made it 1,070,396. The extension itself streams `cove`'s output (`check.js`), so only the test was limited. The fix, its own tooling commit, gives every index read in the script the 64 MB the read of every std module already had, from one constant at the top; the test then passed alone.
- **Measurements** (this host, release, one benchmark at a time, a scratch project calling the public API, the start point's `lib/std` through `COVE_HOME` as the baseline, two rounds; the figures are the second, where both agree within a few per cent). Times are new against old in the same flags; 64 KiB unless shown.

    | | no flags | `-march=x86-64-v2` | `-march=x86-64-v3` |
    | --- | --- | --- | --- |
    | validate, ASCII | 1.70 against 13.6 µs (0.125x) | 0.87 against 13.5 µs (0.065x) | 0.75 against 13.6 µs (0.055x) |
    | validate, Cyrillic | 33.9 against 30.6 µs (1.11x) | 5.64 against 30.2 µs (0.19x; 5.24 to 5.43 in three other runs, 0.17x to 0.18x) | 2.86 against 26.9 µs (0.106x) |
    | validate, CJK | 32.2 against 33.0 µs (0.98x) | 5.43 against 32.6 µs (0.167x) | 2.86 against 31.9 µs (0.089x) |
    | validate, 24 B ASCII | 1.00 against 6.07 ns | 1.65 against 5.90 ns | 1.65 against 6.05 ns |
    | validate, 24 B Cyrillic | 12.97 against 11.22 ns (1.16x) | 13.54 against 11.06 ns (1.22x) | 13.22 against 10.61 ns (1.25x) |
    | count, Cyrillic | 0.80 against 13.6 µs (0.059x) | 0.80 against 9.54 µs (0.084x) | 0.87 against 3.64 µs (0.24x) |
    | count, 24 B Cyrillic | 3.87 against 5.30 ns (0.73x) | 3.44 against 3.95 ns | 2.52 against 2.26 ns (1.12x) |
    | equals_ignore_case, 8 B | 6.08 against 6.33 ns | 6.10 against 6.28 ns | 6.13 against 6.34 ns |
    | equals_ignore_case, 32 B | 2.99 against 25.3 ns (0.12x; 1.98 in the first round) | 2.10 against 24.9 ns | 1.75 against 25.2 ns |
    | equals_ignore_case, 4 KiB | 202 against 3,202 ns (0.063x) | 215 against 3,146 ns | 187 against 3,190 ns |
    | find `"the end"` in common words | 3.02 against 25.4 µs (0.119x) | 3.04 against 25.5 µs | 3.05 against 25.2 µs |
    | find `"zebra"` | 0.425 against 0.430 µs (1.0x) | 0.425 against 0.423 µs | 0.427 against 0.427 µs |
    | find `" thx "` | 17.6 against 79.6 µs (0.22x) | 19.0 against 78.6 µs | 18.8 against 77.3 µs |
    | find `"the end"`, 64 B | 9.25 against 16.97 ns (0.55x) | 9.35 against 17.21 ns | 9.02 against 18.15 ns |
    | find `"zebra"`, 64 B | 2.34 against 2.08 ns (1.12x) | 2.09 against 2.29 ns | 2.28 against 2.33 ns |

    Against the plan's Verification: Cyrillic with `-march=x86-64-v2` is 0.17x to 0.19x, as planned (about 0.17x); with `-march=x86-64-v3` it is 0.106x, short of the planned 0.09x, though 2.86 µs is the prototype's own 2.91: the start point's `validate` measured 26.9 µs with those flags here, where the plan's baseline was 34.1 µs (±9%). ASCII without flags is 8 times as fast (planned about 4). `count`, `equals_ignore_case` and `find` meet or beat the Decisions' ratios except `equals_ignore_case` at 32 bytes without flags in the second round (0.12x against 0.079x; 0.078x in the first) and `find` on 64 bytes with a common first byte (0.55x against 0.28x, on a different text whose old time was 17 ns, not 37.9). Cyrillic without flags is 11% slower and 24 bytes of it 16 to 25% slower with any flags, within the 10 to 28% the user accepted (Decision 5); below 64 bytes the target files do no block work, as Decision 6 says, so the 24-byte cost holds with SSSE3 and AVX2 too.
- **Size.** Against 34f12fb5, over `lib/std tests/run.sh`: 533 lines added and 19 removed (budget 480 in all); 297 code lines by plan 1's formula, plus 10 `#if`, `#elif`, `#else` and `#endif` lines and the `#pragma` line: 308 (budget 260), 18% over. By file (code lines added): `scan.x86_64.cove` 90 and 10 directives (planned 76), `scan/portable.cove` 69 (planned 44: the tables written one entry per nibble as the plan asks, the enum, and `boundary`'s three tests braced by the conventions), `scan.aarch64.cove` 47 (42), `string.cove` 48 against 8 removed (34), `utf8.cove` 24 and the pragma (24), `ascii.cove` 14 (16), `tests/run.sh` 3 (1), `scan.cove` 2. The overrun is spread over the estimates rather than one design choice; it is for the user's review.
- **Verification.** `make PROFILE=release`, `make` (clang-tidy, ASan, UBSan) and `make simdutf SIMDUTF_REPO=~/cpp/external_repos/simdutf` passed. Before the test fix, `make test` through the guard: 534 passed, 1 failed (`project/test_vscode`, above), 0 skipped, the passes including both wider std runs (`-march=x86-64-v2`, new, and `-march=x86-64-v3 -mpclmul`), the UBSan run and simdutf's tests; `test_vscode.sh` then passed alone with the fix, the doc-comment check included. In scratch copies of `tests/std` with the release `cove`: `--filter text` and `--filter string_test` passed with `--release --cflag -UNDEBUG -Werror` and no flags, `-march=x86-64-v2` and `-march=x86-64-v3`, a probe showing `scan::valid_prefix` of 64 bytes of Cyrillic 0 without flags and 64 with each; the committed benchmarks run. The `wide` block, sourced, adds both runs on this host and gives `SKIP std -march=x86-64-v2: this processor lacks nonsense` with a made-up feature. The worktree has no docs venv; `mkdocs build --strict` with the main tree's passed. After the audit, `make test` through the guard: 535 passed, 0 failed, 0 skipped, both wider std runs included. The x86-64-v2 run and the Arm job are verified once the user pushes (user decision, 2026-12-05). Under QEMU's user mode (`QEMU_LD_PREFIX=/usr/aarch64-linux-gnu`, `QEMU_CPU=max`), a scratch copy of `tests/std` with `--target=aarch64-linux-gnu` in its `[build]` cflags and ldflags passed all 191 tests in debug, in `--release --cflag -UNDEBUG` and with `-march=armv8-a+crc` added, the binary an AArch64 executable whose `scan` C file calls `vqtbl1q_u8`: the first runs of the Neon validator, whose blocks `scan_test` proves ran (64 valid bytes of Cyrillic), and of plan 1's Neon groups and CRC-32 instructions. The UBSan run was left out, as there is no AArch64 sanitizer runtime here; the QEMU runs are not in `tests/run.sh`, an opt-in cross-architecture run being a later plan.
- **Audit.** Round 1 found no validator bug and two blocking defects, both folded. The test that the blocks run passed silently when they did not, so a misspelt `__SSSE3__` or an unpicked target file left the wider runs green: `scan_test` now requires 64 valid bytes of Cyrillic under `#if defined(__SSSE3__) || defined(__aarch64__)` and the portable answer otherwise, and fails with `__SSSE3__` misspelt in a copy of std (invariant: every build that has blocks proves it runs them). `lane_bits` read lane j from byte j of each half, true only on little-endian targets, where `find` would return a later match on a big-endian one: round 1's fix swapped each half under `#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__`, and on round 2's advice, since no build here compiles that branch, `lane_bits` now keeps lane j as bit j mod 8 of its byte and sums each half's bytes by a multiply by `0x0101010101010101`, which no byte order changes and every build runs, a line shorter and as fast (`find` 64 KiB benchmarks unchanged within 2%); a weight swapped in a copy of std fails `find_agrees_with_a_naive_search` (invariant: a reinterpreting cast of a vector is read the same way on any byte order, with no `#if`, as `map::group::portable` reads its words). Round 2 found both closed and nothing new blocking; it noted that the v3 run cannot tell the AVX2 branch from the SSSE3 one, as both give the same answers, so the blocks test proves blocks run, not which width. The record's wording of the incomplete-sequence test and `tests/run.sh`'s comment were brought up to date, and the record now names the `#pragma`. The final round found no code defect and one blocking docs defect from the start: `docs/rationale.md`'s reason for not choosing the 16-byte ASCII test compared measurements across modules and builds, so it now says the test measured 1.9 times the old `validate` on Cyrillic, about the 8-byte test's 2.1 measured the same way, from another module (invariant: a figure in the documents names what it was measured against, in one build and one module); `lane_bits` got its blank line before `return`.
