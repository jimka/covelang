---
depends-on: [constant-placement-and-simd-checks]
---

# Faster CRC-32 — Implementation Plan

## Overview

`crc32::update` gets faster on every target, measured against zlib 1.3, libdeflate 1.19 and Rust's `crc32fast` 1.5.2 at 64 B, 1 KiB, 4 KiB and 1 MiB ([Addendum: Measurements](#addendum-measurements)). Two files of the leaf `std::hash::crc32` change:

- **The portable code** ([lib/std/hash/crc32/portable.cove](lib/std/hash/crc32/portable.cove)) replaces slice-by-8 with braided tables over three lanes, zlib's method with fewer lanes. It is 2.1 times as fast at 1 KiB and above, as fast as zlib or faster, and 10% faster at 64 B. AArch64 without `+crc`, RISC-V and x86-64 processors without PCLMULQDQ run it.
- **The x86-64 file** ([lib/std/hash/crc32.x86_64.cove](lib/std/hash/crc32.x86_64.cove)) folds with carry-less multiplies 128, 256 or 512 bits wide, the widest the processor runs. Every x86-64 build has all three, and `update` asks the processor at run time which one to use. When the build's flags enable VPCLMULQDQ and AVX-512 (`-march=znver4`, `-march=sapphirerapids`, `-march=x86-64-v4 -mvpclmulqdq`, `-march=native` on such a processor), the choice is a constant and nothing is asked. A default x86-64 build then checksums 4 KiB in 62 ns, where std takes 1,608 today, crc32fast 76, libdeflate 224 and zlib 873.

**Run-time CPU detection is new in std.** It replaces, for CRC-32 on x86-64, the user's 2026-11-26 decision that std's SIMD is chosen at compile time only. `### Earlier choices this plan replaces` lists every decision and plan choice that changes, so the user can confirm each. The `.agents/ssot/` files record them.

**Budget (hard):** `lib/std` code lines as `## Verification` counts them: non-blank lines that are not only a comment, brace-only lines included, rows of table literals excluded. `crc32.x86_64.cove` at most 165 (the prototype has 159; about 48 after plan `constant-placement-and-simd-checks`). `crc32/portable.cove` at most 85 (the prototype has 82, of which 36 are the tables' brace lines; 34 today, of which 18). The table rows go from 256 to exactly 512: the slice-by-8 tables stay and the braid tables are new. With doc comments the x86-64 file is about 250 lines in all and the portable file about 650. `crc32.cove` and `crc32.aarch64.cove` do not change. Tests, `tests/run.sh` (one line) and documents are outside the budget.

---

## Architecture Decisions

### User decisions (2026-12-05)

The user answered the plan's questions on 2026-12-05, after it was written. These are decisions made by the user:

1. **Run-time CPU detection for CRC-32 on x86-64, the first in std: yes.** 128-, 256- and 512-bit carry-less-multiply folds, chosen per call with `__builtin_cpu_supports`, and a compile-time constant when the flags enable VPCLMULQDQ and AVX-512. The rest of std's SIMD keeps compile-time choice until it is decided case by case from measurements.
2. **Braided 3-lane tables replacing slice-by-8: yes.** The tables double from 8 to 16 KiB.
3. **Arm stays as it is: yes.** The CRC32 instructions stay a compile-time choice behind `+crc`; run-time detection on Arm is a follow-up for when real Arm hardware is available.

The user's general ruling of the same day applies to every earlier choice this plan replaces: "Don't treat those as 'fixed'. As long as we have good and performant results for the operations, it's fine."

### The portable code braids three lanes

Slice-by-8 reads 8 bytes a step, and each step's eight table loads wait for the previous step's result. That makes it one chain of dependent loads. A braid reads three 8-byte words side by side, one per lane, and each lane has its own chain. A lane's word is followed in the data by the other two lanes' words, so its bytes go through tables that carry them 16 to 23 bytes forward: `BRAID[k][i]` is the CRC-32 step of byte `i` followed by `23 - k` zero bytes. The last block joins the three lanes through slice-by-8 steps, which also take the tail of 8-byte words, and single bytes finish with `TABLES[0]`.[^braid-lanes]

| Bytes | What reads them |
| --- | --- |
| 0 to 47 | slice-by-8 steps, then single bytes |
| 48 or more | braid blocks of 24 bytes while at least 48 remain, then the last block's three words by slice-by-8 steps, joining the lanes, then slice-by-8 steps and single bytes for the rest |

The loops follow `rapidhash`'s lanes in [lib/std/hash.cove:161-167](lib/std/hash.cove#L161): an array of lane states and loops over lanes and bytes, which clang unrolls. The code needs no `#pragma`.[^braid-pragma] Words are read little-endian by shifts, as `read64` in [lib/std/hash.cove:119-120](lib/std/hash.cove#L119) does, so the code gives zlib's results on every target. `BRAID` is a literal beside `TABLES`, recomputed bit by bit by the test, as `TABLES` is ([portable.cove:14-15](lib/std/hash/crc32/portable.cove#L14)).

### x86-64 asks the processor which fold to run

`crc32.x86_64.cove` defines `fold_128`, `fold_256` and `fold_512`, each with a `[[gnu::target("…")]]` attribute naming the instructions it uses, so every x86-64 build compiles all three whatever its flags. `update` calls the one `fold_kind()` names. `fold_kind` is a constant `FOLD_512` when the flags define `__VPCLMULQDQ__` and `__AVX512F__`. Otherwise it reads the processor's features with `__builtin_cpu_supports`:

| Build flags | Processor | `fold_kind()` | Asked at run time |
| --- | --- | --- | --- |
| default | Zen 4, Ice Lake and later (VPCLMULQDQ, AVX-512) | `FOLD_512` | yes |
| default | Zen 3, Alder Lake (VPCLMULQDQ, AVX2, no AVX-512) | `FOLD_256` | yes |
| default or `-march=haswell` | Haswell to Comet Lake, Zen 1 and 2 | `FOLD_128` | yes |
| default | no PCLMULQDQ (before 2010) | `NO_FOLD`: the portable code | yes |
| `-march=znver4`, `-march=x86-64-v4 -mvpclmulqdq` | one that has them | `FOLD_512` | no |

`__builtin_cpu_supports` reads `__cpu_model` and `__cpu_features2`, which libgcc's constructor `__cpu_indicator_init` fills once at startup, including the operating system's support for AVX-512 state. A call costs two or three loads and tests of those globals: 0.4 ns at 8 to 48 bytes and nothing measurable from 64 bytes up.[^dispatch-cost] The check happens on every call. A function pointer chosen at the first call, or an `ifunc`, was measured or considered and not chosen.[^dispatch-forms]

**This is a new pattern in std.** `lib/` has no `__builtin_cpu_supports` and no `[[gnu::target]]`. The existing pattern, `#ifdef` on the flags' macros, cannot carry this case: no `-march=x86-64-vN` level enables VPCLMULQDQ or even PCLMULQDQ, so every build with default or level flags would run the portable code, 12 times as slow as the run-time choice at 4 KiB even braided.[^why-runtime] `fold_kind`'s `#if` keeps the existing pattern where it can: a build whose flags enable the widest fold pays nothing for the choice and links no `__cpu_indicator_init`.

### Each fold has four accumulators, then one, then a Barrett reduction

The three folds have the shape of crc32fast's and of Intel's paper, which the current `fold_blocks` already follows ([crc32.x86_64.cove:38-67](lib/std/hash/crc32.x86_64.cove#L38)). Each starts with one register of the width, xors the complemented `crc` into its first 4 bytes, and steps by one register. From four registers' worth of bytes on, it steps by four registers, folds them into one, and goes on with one register. A 256- or 512-bit register then folds its 16-byte lanes into one 128-bit value, and `finish` does the rest for all three:

1. the remaining 16-byte blocks, one 128-bit fold each;
2. a Barrett reduction of the 128 bits to the 32-bit CRC, as crc32fast's `reduce_128_to_crc` does;
3. `portable::update` for the last 0 to 15 bytes.

| Fold | One register from | Four registers from | Below its start |
| --- | --- | --- | --- |
| `fold_128` (PCLMULQDQ) | 16 bytes | 64 | — (`update` calls the portable code below 16) |
| `fold_256` (VPCLMULQDQ, AVX2) | 32 | 128 | calls `fold_128` |
| `fold_512` (VPCLMULQDQ, AVX-512F) | 64 | 256 | calls `fold_256` |

The 128-bit fold runs as fast as PCLMULQDQ's throughput allows, so eight accumulators or a different finish do not speed up large inputs. The width does: 19, 36 and 66 bytes per ns at 4 KiB for 128, 256 and 512 bits. The Barrett reduction replaces today's table pass over the 16 folded bytes, which saves 1.2 ns at 64 bytes.[^fold-findings]

The fold constants are `x^(D+32) mod P` and `x^(D-32) mod P`, bit-reflected and shifted left by 1, for each distance `D` a fold carries 16 bytes. The table in `## Internal Structure` gives them, checked against Linux's and crc32fast's.

### The tests run every fold the processor has, and `make test` says which it could not

Every x86-64 build defines every fold, so the test of plan `constant-placement-and-simd-checks` that names `fold_blocks` becomes a test that calls each fold the processor runs and compares it with the tables, at every length from 16 to 999, at 8 offsets, and on 1 MiB. In a build whose flags enable VPCLMULQDQ and AVX-512, the test also expects `fold_kind()` to be `FOLD_512`, the constant branch. The test exists in every build and on every architecture, its checks chosen in its body, as that plan requires.

A processor without AVX-512 cannot run `fold_512`, so the test cannot compare it there. `tests/run.sh` gets one more wider-flags run, `-march=x86-64-v4 -mvpclmulqdq`, needing the `/proc/cpuinfo` flags `avx512f avx512bw avx512cd avx512dq avx512vl pclmulqdq vpclmulqdq` beside x86-64-v3's. On a processor that lacks them, its existing `SKIP` line names the missing flags, which tells the developer that the 512-bit fold went untested. On one that has them, it runs the constant branch of `fold_kind`.[^v4-run]

### Earlier choices this plan replaces

The user said on 2026-12-05 that the earlier choices are not fixed, as long as the results are good and fast. This plan replaces the following, and the implementer records each in the named file in the same change:

| Earlier choice | Where | Replaced by |
| --- | --- | --- |
| "CRC32 by slice-by-8 tables" (user decision, 2026-11-26) | `.agents/ssot/hashing.md` Decisions; ROADMAP.md's `std::hash` row | braided tables over three lanes, slice-by-8 joining the lanes and taking the tail |
| "Code per instruction-set level is chosen at compile time only, with no run-time CPU detection in tier 1" (user decision, 2026-11-26) | `.agents/ssot/simd-in-std.md` Decisions; ROADMAP.md's SIMD bullet; `docs/std/README.md:60`; `docs/build.md:813` | still the rule, except CRC-32 on x86-64, which asks the processor unless the flags enable VPCLMULQDQ and AVX-512 |
| "hot functions `inline` without target attributes" (same decision) | the same | the fold functions carry `[[gnu::target]]` and are not `inline`; `update` is not `inline`, as today |
| the `#ifdef` rule covers `__PCLMUL__` (user decision, 2026-12-05) | `.agents/ssot/simd-in-std.md` | no longer used by CRC-32; `__SSSE3__` and `__AVX2__` keep it |
| four-lane folding with Linux's constants, handing the folded 16 bytes to the portable tables; folding from 64 bytes under `#ifdef __PCLMUL__`; "no VPCLMULQDQ folding of 256 or 512 bits yet" (plan `std-simd-pass-leaves`) | `.agents/ssot/hashing.md` and `simd-in-std.md` Plan choices | three folds, a Barrett reduction, the tables only for the last 0 to 15 bytes |
| "the CRC-32 tables are a 274-line literal" (plan `std-hash`) | `.agents/ssot/hashing.md` Plan choices | two literals of 274 lines each |
| `crc32.x86_64.cove` defines both `update`s in one `#ifdef … #else … #endif`, the wider branch holding `fold_blocks` (plan `constant-placement-and-simd-checks`) | `.agents/ssot/simd-in-std.md` Plan choices | one `update` that calls the fold `fold_kind` names; the test calls each fold; AArch64's `WORD` stays |
| "Run-time detection of PCLMULQDQ for CRC-32" under not chosen | `docs/rationale.md:1438` | removed; new not-chosen bullets for a function pointer, `ifunc` and slice-by-16 |

---

## Public API

Unchanged: `crc32::update` and `crc32::portable::update` keep their signature, results and chaining.

```cove
uint32_t update(uint32_t crc, const void *data, size_t size);
```

New file-own names, not part of the leaf's API, which the test reaches:

```cove
// lib/std/hash/crc32/portable.cove
static const uint32_t BRAID[8][256];

// lib/std/hash/crc32.x86_64.cove
enum Fold { NO_FOLD, FOLD_128, FOLD_256, FOLD_512 }
static inline Fold fold_kind();
static uint32_t fold_128(uint32_t crc, const unsigned char *p, size_t size);    // size >= 16
static uint32_t fold_256(uint32_t crc, const unsigned char *p, size_t size);    // size >= 16
static uint32_t fold_512(uint32_t crc, const unsigned char *p, size_t size);    // size >= 16
```

---

## Internal Structure

A prototype of both files, measured and tested as `## Verification` describes, is in the scratch directory named in [Addendum: Measurements](#addendum-measurements). The snippets below are the parts that need exact values.

**The constants** (`enum : int64_t`, each with its comment). `LOW` is multiplied by a lane's low 64 bits (selector `0x00`) and `HIGH` by its high 64 bits (`0x11`):

| Distance `D` | `LOW` = x^(D+32) | `HIGH` = x^(D-32) | Used by |
| --- | --- | --- | --- |
| 128 | `0x1751997d0` | `0x0ccaa009e` | every 16-byte fold, `finish`, folding lanes |
| 256 | `0x0f1da05aa` | `0x15a546366` | `fold_256`'s one-register step and its 4-to-1 fold; `fold_512`'s lane fold |
| 384 | `0x03db1ecdc` | `0x174359406` | `fold_512`'s lane fold |
| 512 | `0x154442bd4` | `0x1c6e41596` | `fold_128`'s four-lane step; `fold_512`'s one-register step and 4-to-1 fold |
| 1024 | `0x1e88ef372` | `0x14a7fe880` | `fold_256`'s four-register step |
| 2048 | `0x11542778a` | `0x1322d1430` | `fold_512`'s four-register step |

Also `K64 = 0x163cd6124` (x^64 mod P, the 96-to-64-bit step), `P_X = 0x1DB710641` (P, reflected) and `U_PRIME = 0x1F7011641` (Barrett's multiplier, floor(x^64 / P) reflected). The values for 128, 512, 1024, 2048 and `K64` are Linux's and crc32fast's; 256 and 384 come from the same formula, which a 40-line C program checked against those four.

**`fold_kind`**:

```cove
static inline Fold fold_kind() {
#if defined(__VPCLMULQDQ__) && defined(__AVX512F__)
    return FOLD_512;
#else
    if (__builtin_cpu_supports("vpclmulqdq") && __builtin_cpu_supports("avx512f")) {
        return FOLD_512;
    }

    if (__builtin_cpu_supports("vpclmulqdq") && __builtin_cpu_supports("avx2")) {
        return FOLD_256;
    }

    return __builtin_cpu_supports("pclmul") ? FOLD_128 : NO_FOLD;
#endif
}
```

**`finish`**, the shared end (`[[gnu::target("pclmul,sse4.1")]]`, `sse4.1` for `_mm_extract_epi32`):

```cove
    for (; size >= 16; p += 16, size -= 16) {
        x = fold16(x, load16(p), k128);
    }

    x = _mm_xor_si128(_mm_clmulepi64_si128(x, k128, 0x10), _mm_srli_si128(x, 8));
    x = _mm_xor_si128(_mm_clmulepi64_si128(_mm_and_si128(x, low32), _mm_set_epi64x(0, K64), 0x00), _mm_srli_si128(x, 4));
    __m128i t1 = _mm_clmulepi64_si128(_mm_and_si128(x, low32), pu, 0x10);
    __m128i t2 = _mm_clmulepi64_si128(_mm_and_si128(t1, low32), pu, 0x00);

    return portable::update(~(uint32_t)_mm_extract_epi32(_mm_xor_si128(x, t2), 1), p, size);
```

with `k128 = _mm_set_epi64x(K128_HIGH, K128_LOW)`, `low32 = _mm_set_epi32(0, 0, 0, ~0)` and `pu = _mm_set_epi64x(U_PRIME, P_X)`.

**The first register** of every fold takes the state with a zero-extending cast. `_mm256_castsi128_si256` and `_mm512_castsi128_si512` leave the upper bits undefined:

```cove
    __m512i v = _mm512_xor_si512(load64(p), _mm512_zextsi128_si512(_mm_cvtsi32_si128((int)~crc)));
```

**`fold_512`'s lanes into one**: lane 0 holds the earliest bytes, so lanes 0, 1 and 2 are carried 384, 256 and 128 bits onto lane 3, which stays as it is. `_mm512_set_epi64` takes its arguments from the highest element down:

```cove
    __m512i k = _mm512_set_epi64(0, 0, K128_HIGH, K128_LOW, K256_HIGH, K256_LOW, K384_HIGH, K384_LOW);
    __m512i t = _mm512_xor_si512(_mm512_clmulepi64_epi128(v, k, 0x00), _mm512_clmulepi64_epi128(v, k, 0x11));
    __m128i x = _mm_xor_si128(_mm_xor_si128(_mm512_castsi512_si128(t), _mm512_extracti32x4_epi32(t, 1)),
                              _mm_xor_si128(_mm512_extracti32x4_epi32(t, 2), _mm512_extracti32x4_epi32(v, 3)));
```

`fold64(a, b, k)` is `_mm512_ternarylogic_epi64(_mm512_clmulepi64_epi128(a, k, 0x00), _mm512_clmulepi64_epi128(a, k, 0x11), b, 0x96)`, `0x96` being the truth table of a three-way XOR. `fold_256` folds its two lanes with `fold16(_mm256_castsi256_si128(v), _mm256_extracti128_si256(v, 1), k128)`.

**`update`**:

```cove
uint32_t update(uint32_t crc, const void *data, size_t size) {
    // 16: one block, the least a fold reads
    if (size >= 16) {
        switch (fold_kind()) {
        case FOLD_512: return fold_512(crc, data, size);
        case FOLD_256: return fold_256(crc, data, size);
        case FOLD_128: return fold_128(crc, data, size);
        case NO_FOLD: break;
        }
    }

    return portable::update(crc, data, size);
}
```

**The portable `update`**, with `LANES = 3` and `BLOCK = 8 * LANES` in an `enum : size_t`, `read64` as in `std::hash`, and `step(word)` the slice-by-8 step `crc ^= TABLES[7 - k][(word >> 8 * k) & 0xFF]` over `k` from 0 to 7, from 0:

```cove
    if (size >= 2 * BLOCK) {
        uint32_t lanes[LANES] = { crc };

        for (; size >= 2 * BLOCK; p += BLOCK, size -= BLOCK) {
            for (size_t j = 0; j < LANES; j++) {
                uint64_t word = read64(p + 8 * j) ^ lanes[j];
                uint32_t next = 0;

                for (int k = 0; k < 8; k++) {
                    next ^= BRAID[k][(word >> 8 * k) & 0xFF];
                }

                lanes[j] = next;
            }
        }

        crc = 0;

        for (size_t j = 0; j < LANES; j++, p += 8, size -= 8) {
            crc = step(read64(p) ^ lanes[j] ^ crc);
        }
    }

    for (; size >= 8; p += 8, size -= 8) {
        crc = step(read64(p) ^ crc);
    }
```

then the existing single-byte loop and `return ~crc;`. `crc` is complemented on entry, as today.

---

## Ordered Implementation Steps

Start from the branch of plan `constant-placement-and-simd-checks`, after its item 3: `crc32.x86_64.cove` then has one `#ifdef __PCLMUL__ … #else … #endif` and `crc32_test.cove` names `crc32::fold_blocks` under `#if defined(__PCLMUL__)`.

1. **The braid tables.** In `lib/std/hash/crc32/portable.cove`, after `TABLES`, add `BRAID`: a doc comment ("`BRAID[k][i]` is the CRC-32 step of the byte `i` followed by `23 - k` zero bytes: the bytes after it up to its lane's next word"), then `static const uint32_t BRAID[8][256]` in `TABLES`' layout, 8 values a row. Generate the values with a throwaway script: `BRAID[k][i]` is `i` stepped `8 * (24 - k)` times by `c = c & 1 ? c >> 1 ^ 0xEDB88320 : c >> 1`. Extend the comment above `TABLES` (lines 14-15) to say both literals are recomputed by the test. Check: `grep -cE '^\s+0x[0-9A-F]{8}, ' lib/std/hash/crc32/portable.cove` gives 512; `BRAID[0][1]` is `0x81256527` and `BRAID[7][255]` is `0x18BA364E`.
2. **The braided `update`.** In the same file, add `enum : size_t { LANES = 3, BLOCK = 8 * LANES }` with one comment per enumerator, the `read64` helper (copied from [lib/std/hash.cove:114-120](lib/std/hash.cove#L114), its 4-byte half inlined or kept as `read32`, each with its doc comment), and `step`. Replace `update`'s body with the one in `## Internal Structure`, keeping its doc comment. Rewrite the module comment (lines 5-8): "by braided tables, three 8-byte words a step, each through its own chain of loads, then slice-by-8". Check: a copy of `tests/std` passes `cove test` (the existing tests compare with zlib's values).
3. **The x86-64 file.** Rewrite `lib/std/hash/crc32.x86_64.cove` below its imports. Delete `#ifdef __PCLMUL__`, `fold_blocks`, `fold`, `load_block`, `#else`, the second `update` and `#endif`. Add, in this order, each with a doc comment: the constants enum; `enum Fold` with a comment per enumerator in `std::io`'s `Mode` style ([lib/std/io.cove:19-23](lib/std/io.cove#L19)); `fold_kind`; `load16` and `fold16` (`[[gnu::target("pclmul,sse4.1")]] static inline`); `finish`; `fold_128`; `load32` and `fold32` (`[[gnu::target("avx2,vpclmulqdq")]] static inline`); `fold_256` (`[[gnu::target("pclmul,sse4.1,avx2,vpclmulqdq")]]`); `load64`, `lanes4` (a constant's two halves in each of four lanes) and `fold64` (`[[gnu::target("avx512f,vpclmulqdq")]] static inline`); `fold_512` (`[[gnu::target("pclmul,sse4.1,avx2,avx512f,vpclmulqdq")]]`); `update`. Extend the `import c "immintrin.h"` list to `{ __m128i, __m256i, __m512i }`. Rewrite the module comment: the three folds, the run-time choice, the constant choice under VPCLMULQDQ and AVX-512 flags, Intel's paper and crc32fast as sources. `update`'s doc comment ends: "The same as std::hash::crc32::portable's, folded with carry-less multiplies 128, 256 or 512 bits wide, the widest this processor runs, from 16 bytes." Check: `grep -c '^#' lib/std/hash/crc32.x86_64.cove` gives 3 (`#if`, `#else`, `#endif`, all in `fold_kind`); `grep -c 'gnu::target' lib/std/hash/crc32.x86_64.cove` gives 11.
4. **The tests.** In `tests/std/source/hash/crc32_test.cove`:
    - `lengths_reach_both_loops` becomes `lengths_reach_every_loop`, with these rows added in order of size (zlib's CRC-32 of bytes `i & 0xFF`, from Python's `zlib.crc32`): 23 `0x92382767`, 24 `0x8295A696`, 31 `0x4D786D77`, 32 `0x91267E8A`, 47 `0x2F1C12CE`, 48 `0x05202171`, 49 `0xD3DCBEAA`, 63 `0xDBDEA683`, 71 `0x58AEE371`, 72 `0x1DE0D4F7`, 127 `0xDEC481AA`, 128 `0x24650D57`, 255 `0xD32F9BA0`, 256 `0x29058C73`.
    - `the_tables_are_the_polynomials` also recomputes `portable::BRAID[k][i]` with `8 * (24 - k)` one-bit steps, and checks `BRAID[0][1] == 0x81256527` and `BRAID[7][255] == 0x18BA364E`.
    - A new test `the_portable_one_is_a_bit_at_a_time_crc`, after `fill_random` and before `update_agrees_with_the_portable_one`, so that `SEED` and `OFFSETS` are declared above it: for offsets 0 to 7 and every length below 300, `portable::update(SEED, …)` equals a CRC computed one bit at a time in the test from the complemented `SEED` and complemented at the end. It returns after its first failure, with a `checkf` naming the length and offset, as `update_agrees_with_the_portable_one` does.
    - In `update_agrees_with_the_portable_one`, replace the `#if defined(__PCLMUL__)` branch with the block in `## Expected Behaviour`. Keep the `#elif defined(__ARM_FEATURE_CRC32)` branch.

    Check: `cove test` in a copy of `tests/std` passes in debug, `--release --cflag -UNDEBUG`, and that with `--cflag -march=x86-64-v4 --cflag -mvpclmulqdq` where the processor has it.
5. **`tests/run.sh`.** In the `x86_64)` line of the wider-flags list ([tests/run.sh:173](tests/run.sh#L173)), add a third entry, `"$v3 pclmulqdq vpclmulqdq avx512f avx512bw avx512cd avx512dq avx512vl|-march=x86-64-v4 -mvpclmulqdq"`. Extend the comment above it (lines 165-168): x86-64-v4's AVX-512 features and VPCLMULQDQ, the constant branch of CRC-32's `fold_kind`, and the `SKIP` line that tells which folds the processor could not test. Extend the header comment's std paragraph (lines 13-16) the same way. Check: `bash -n tests/run.sh`; on this machine `make test` (through the guard) prints no `SKIP std` line for the new entry and one more `std --release --cflag -UNDEBUG …` run passes.
6. **Documents and decisions**, as `## Documentation Impact` lists. Check: `grep -rn 'never asks the processor\|never at run time\|Run-time detection of PCLMULQDQ' docs/ README.md ROADMAP.md .agents/ssot/` gives nothing; `make docs` builds with `--strict`.
7. **Measure.** Run `cove test --bench --filter checksums` in a copy of `tests/std` at default flags. Check: `crc32 4 KiB` is at most 0.1 times `crc32::portable 4 KiB` (0.083 in the prototype), and `crc32::portable 4 KiB` is at most 0.55 times today's figure measured the same way on the same machine before step 2.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `lib/std/hash/crc32/portable.cove` |
| Modify | `lib/std/hash/crc32.x86_64.cove` |
| Modify | `tests/std/source/hash/crc32_test.cove` |
| Modify | `tests/run.sh` |
| Modify | `docs/std/hash.md` |
| Modify | `docs/build.md` |
| Modify | `docs/std/README.md` |
| Modify | `docs/rationale.md` |
| Modify | `ROADMAP.md` |
| Modify | `CLAUDE.md` |
| Modify | `.agents/ssot/hashing.md` |
| Modify | `.agents/ssot/simd-in-std.md` |
| Modify | `.agents/ssot/README.md` |

---

## Expected Behaviour

Every result is zlib's `crc32(crc, data, size)`, on every target and with any flags.

| Input | `portable::update` reads | x86-64 `update` (VPCLMULQDQ, AVX-512 processor) |
| --- | --- | --- |
| 0 bytes, `data` null | nothing; returns `crc` | the portable code |
| 15 bytes | one slice-by-8 step, 7 single bytes | the portable code |
| 16 bytes | 2 slice-by-8 steps | `fold_512` → `fold_256` → `fold_128`: one register, then `finish` |
| 47 bytes | 5 steps, 7 single bytes | `fold_256`: one register, its two lanes folded into one, Barrett, 15 bytes by the tables |
| 48 bytes | 1 braid block, then the join | `fold_256`: one register, its lanes folded, one 16-byte block, Barrett |
| 72 bytes | 2 braid blocks, then the join | `fold_512`: one register, `finish` with 8 bytes left |
| 4096 bytes | 169 braid blocks, the join, 2 steps | `fold_512`: four registers from 256, Barrett |

Unit-testable: all of the table above, through step 4's tests. The x86-64 block of `update_agrees_with_the_portable_one`:

```cove
#if defined(__x86_64__)
    // crc32.x86_64.cove compiles every fold into every build, and update calls the one fold_kind names. Each fold this
    // processor runs must agree with the tables; a build whose flags enable VPCLMULQDQ and AVX-512 names the widest
    // without asking the processor. tests/run.sh says when the processor lacks the 512-bit fold's instructions.
    crc32::Fold widest = crc32::fold_kind();

#if defined(__VPCLMULQDQ__) && defined(__AVX512F__)
    test::equal<int>((int)widest, (int)crc32::FOLD_512);
#endif

    for (size_t offset = 0; offset < OFFSETS; offset++) {
        for (size_t n = 16; n < SHORT_MAX; n++) {
            const unsigned char *at = data + offset;
            uint32_t want = portable::update(SEED, at, n);

            if ((widest >= crc32::FOLD_128 && crc32::fold_128(SEED, at, n) != want)
                || (widest >= crc32::FOLD_256 && crc32::fold_256(SEED, at, n) != want)
                || (widest >= crc32::FOLD_512 && crc32::fold_512(SEED, at, n) != want)) {
                test::checkf(false, "a fold of %zu bytes at %zu", n, offset);

                return;
            }
        }
    }

    uint32_t whole = portable::update(SEED, data, sizeof(data));
    test::check(widest < crc32::FOLD_128 || crc32::fold_128(SEED, data, sizeof(data)) == whole);
    test::check(widest < crc32::FOLD_256 || crc32::fold_256(SEED, data, sizeof(data)) == whole);
    test::check(widest < crc32::FOLD_512 || crc32::fold_512(SEED, data, sizeof(data)) == whole);
#elif defined(__ARM_FEATURE_CRC32)
```

| Build | Processor | Folds compared | `fold_kind` checked |
| --- | --- | --- | --- |
| x86-64 default or `-march=x86-64-v3 -mpclmul` | Zen 4 (this machine) | 128, 256, 512 | no |
| x86-64 `-march=x86-64-v4 -mvpclmulqdq` | Zen 4 | 128, 256, 512 | `FOLD_512` |
| x86-64 default | Zen 3 (CI, if its runner has one) | 128, 256 | no; the v4 run prints `SKIP std -march=x86-64-v4 -mvpclmulqdq: this processor lacks avx512f …` |
| AArch64, RISC-V | — | none | none; AArch64 `+crc` checks `WORD` |

Needs manual checks: the figures of step 7 and of `## Verification`, on this machine.

---

## Verification

- **Size.** `grep -cvE '^\s*($|//|/\*|\*)|^\s+0x[0-9A-F]{8}, ' lib/std/hash/crc32.x86_64.cove` gives at most 165, the same for `lib/std/hash/crc32/portable.cove` at most 85, and `grep -cE '^\s+0x[0-9A-F]{8}, ' lib/std/hash/crc32/portable.cove` gives 512.
- **Tests.** `make test` through the guard. It runs `tests/std` in debug, release, `-UNDEBUG`, UBSan, the three wider-flags runs, and the AArch64 and RISC-V runs of plan `cross-arch-std-tests` once that plan has landed. Every run runs as many tests as the debug run.
- **Debug catches the upper bits.** The debug run must pass: an `_mm512_castsi128_si512` in place of the zero-extending cast passed at `-O2` and failed at `-O0` in the prototype.
- **Cross targets by hand**, until plan `cross-arch-std-tests` lands: a copy of `tests/std` with `--target=aarch64-linux-gnu` in `[build]`'s `cflags` and `ldflags` passes `cove test --release --cflag -UNDEBUG` with `QEMU_LD_PREFIX=/usr/aarch64-linux-gnu QEMU_CPU=max`, and the same for `riscv64-linux-gnu`. The prototype's braid passed this against slice-by-8 for every length below 4,000 at 8 offsets.
- **Doc comments.** `tests/project/test_vscode.sh` checks every new declaration's doc comment, as the default flags now keep all of them.
- **Figures.** Step 7.
- **Docs.** `make docs`.

---

## Documentation Impact

- **`docs/std/hash.md`**: `crc32::update`'s cost cell (line 69) describes, on x86-64, the run-time choice of a 512-, 256- or 128-bit fold from 16 bytes, with the per-call test of the processor's features (none when the flags enable VPCLMULQDQ and AVX-512), four registers a step, a Barrett reduction and the tables for the last 15 bytes at most; on AArch64 the CRC32 instructions as today; otherwise the braid: per 24 bytes three 8-byte loads and 24 table loads in three independent chains, then slice-by-8 for the last block and the tail; 16 KiB of read-only tables. Line 78: `immintrin.h` stays. Line 81: "`std::hash::crc32::portable` is the braided code on every target".
- **`docs/build.md`** (Instruction sets, lines 811-842): the opening paragraph says std chooses its code from the build's flags, except `crc32::update` on x86-64, which asks the processor at run time. The PCLMULQDQ row (824) becomes "x86-64, any flags | carry-less multiplication for `crc32::update`, 512, 256 or 128 bits wide as the processor has VPCLMULQDQ with AVX-512, VPCLMULQDQ with AVX2, or PCLMULQDQ, chosen at run time; 12 times as fast as the portable tables at 4 KiB on a Zen 4". A new row: "x86-64 with flags that enable VPCLMULQDQ and AVX-512 (`-march=znver4`, `-march=sapphirerapids`, `-march=x86-64-v4 -mvpclmulqdq`) | the 512-bit fold without asking". The paragraph at 829-830 about PCLMULQDQ and the levels becomes: no `-march=x86-64-vN` level enables VPCLMULQDQ, so only the flags above make the choice a constant. The profile example drops `-mpclmul`. The `SIGILL` paragraph says `crc32::update` runs only instructions the processor has, whatever the flags.
- **`docs/std/README.md:60`**: "SIMD code is chosen at compile time from the build's flags, except CRC-32's folds on x86-64, which `crc32::update` chooses at run time …".
- **`docs/rationale.md`**: in the std section's Why (line 1408), the sentence on `crc32::update` gives the braid (2.1 times as fast as slice-by-8 at 1 KiB and above) and the run-time fold (62 ns at 4 KiB against crc32fast's 76 and libdeflate's 224); "chosen at compile time, as all of std's SIMD code is" gets "except CRC-32's x86-64 folds". The Cost paragraph (line 1410) gives the braid's loads, 16 KiB of tables, the per-call test (0.4 ns below 64 bytes), libgcc's `__cpu_indicator_init` (4.3 KiB of code, up to 13 `CPUID` instructions once at startup), and none of that when the flags enable VPCLMULQDQ and AVX-512. Under not chosen, line 1438 goes, and three bullets come: slice-by-16 (16 KiB of tables like the braid, 1.7 times as slow at 4 KiB); a function pointer set at the first call (no faster from 32 bytes up, and a mutable global); an `ifunc` resolver (needs `[[export]]`, which a test build refuses in a test file, `.agents/ssot/simd-in-std.md`).
- **`ROADMAP.md`**: the `std::hash` row (line 39) and the SIMD bullet (line 234) as the table in `### Earlier choices this plan replaces` says.
- **`CLAUDE.md`**: in `make test`'s description, "once with `-march=x86-64-v2` and once with `-march=x86-64-v3 -mpclmul` on x86-64" gets "and once with `-march=x86-64-v4 -mvpclmulqdq`".
- **`.agents/ssot/hashing.md`**: the summary line, the Decisions paragraph and the Plan choices, as the table in `### Earlier choices this plan replaces` says, with the user's 2026-12-05 words ("As long as we have good and performant results for the operations, it's fine") and this plan's name; a Plan choices paragraph for this plan: three lanes, the three folds and their starts, the Barrett reduction, the per-call `__builtin_cpu_supports`, the constant under VPCLMULQDQ and AVX-512 flags.
- **`.agents/ssot/simd-in-std.md`**: the summary line and Decisions get the CRC-32 exception; Plan choices get this plan's paragraph and lose the `fold_blocks` clause of plan `constant-placement-and-simd-checks`; the known gap on doc comments loses "the `#ifdef __PCLMUL__` region of `crc32.x86_64.cove`"; a new known gap: a fold whose instructions the processor lacks is not tested there, which `tests/run.sh`'s `SKIP` line for the v4 run reports.
- **`.agents/ssot/README.md`**: the lines of SIMD in std (27) and Hashing (41).

---

## Potential Challenges

- **The branch this plan starts from.** Plan `constant-placement-and-simd-checks` is being implemented first. Its x86-64 proof name `fold_blocks` goes, and the test's x86-64 branch becomes the fold comparison, which names all three folds and `fold_kind`. A future fold or path must be named by that test too, and its instructions added to a wider-flags run's needs in `tests/run.sh`. AArch64's `WORD` proof stays as that plan writes it.
- **Undefined upper bits.** `_mm256_castsi128_si256` and `_mm512_castsi128_si512` leave the upper bits undefined, which `-O2` happened to zero. Use the `zext` forms; the debug run catches the mistake.
- **Constructors that run before libgcc's.** A constructor that calls `crc32::update` before `__cpu_indicator_init` has run sees no features and gets the portable code: the right result, only slower. Nothing to do; `docs/std/hash.md` need not say it.
- **Intel's AVX-512 clock.** Every processor with VPCLMULQDQ is Ice Lake or later, or Zen 4 or later, where 512-bit instructions lower the clock little or not at all. Skylake-X, where they did, lacks VPCLMULQDQ and gets `FOLD_128`.
- **Feature names.** `__builtin_cpu_supports` takes `"pclmul"` (not `"pclmulqdq"`), `"vpclmulqdq"`, `"avx2"` and `"avx512f"`; `/proc/cpuinfo` spells PCLMULQDQ `pclmulqdq`. clang does not fold `__builtin_cpu_supports` to a constant under `-march`, which is why `fold_kind` has its `#if`.
- **Machine load.** The machine is shared and WSL2 has crashed under heavy jobs. Run each build, test and benchmark alone, behind the lock or guard the developer uses.

---

## Critical Files

- [lib/std/hash/crc32.x86_64.cove](lib/std/hash/crc32.x86_64.cove), as plan `constant-placement-and-simd-checks` leaves it: the fold this plan generalizes.
- [lib/std/hash/crc32/portable.cove](lib/std/hash/crc32/portable.cove): `TABLES`' literal and comment, the layout `BRAID` follows.
- [lib/std/hash.cove:114-170](lib/std/hash.cove#L114): `read32`, `read64` and rapidhash's lanes loop, the precedent for the braid's loops.
- [tests/std/source/hash/crc32_test.cove](tests/std/source/hash/crc32_test.cove) and [tests/run.sh:163-192](tests/run.sh#L163): the tests and the wider-flags list.
- `~/.cargo/registry/src/index.crates.io-1949cf8c6b5b557f/crc32fast-1.5.2/src/specialized/pclmulqdq.rs`: crc32fast's folds and Barrett reduction, the source of the constants and of `finish`.
- [plans/constant-placement-and-simd-checks.md](plans/constant-placement-and-simd-checks.md), item 3: the structure this plan replaces on x86-64.

---

## Non-Goals

- **Run-time detection anywhere else in std.** This plan sets the pattern for CRC-32 on x86-64 only. `utf8::validate`'s SSSE3 and AVX2 paths and the map groups keep the `#ifdef` rule until the user decides each.
- **AArch64.** Its CRC32 instructions stay behind `__ARM_FEATURE_CRC32`, and PMULL folding is not added. Both are measurable only under QEMU here, and run-time detection there needs `getauxval`, a second mechanism.
- **crc32fast's shuffle for the last 1 to 15 bytes.** The tables take them in 1.7 to 3.5 ns, and the fold is already faster than crc32fast at 64 bytes.
- **Dropping `-mpclmul` from the x86-64-v3 run.** It no longer changes std's CRC-32, but the run still covers the AVX2 branches, and removing the flag would touch `CLAUDE.md` and two `.agents/ssot/` files for no gain.
- **A script that writes the tables.** Both literals stay checked by the test, as `TABLES` is today.
- **`crc32::combine`** and other APIs.

---

## Addendum: Measurements

**Machine and method.** AMD Ryzen 9 7900 (Zen 4: AVX-512, VPCLMULQDQ) under WSL2, Ubuntu 24.04, clang 20 (Cove's), each run alone behind the shared lock and pinned to CPU 4 with `taskset -c 4`. Cove figures: `cove test --bench` in the release profile (`-O2`, LTO, no asserts), `std::bench`'s median of 21 samples, each pair's two loops interleaved, ± half the interquartile range in percent. C figures: one C file of variants built with `clang-20 -O2`, each SIMD variant under `__attribute__((target(…)))`, the median of 21 interleaved samples of at least 2 ms each, called directly from a `noinline` loop. Inputs: Marsaglia's xorshift32 bytes from a 64-byte-aligned buffer, offset 0. zlib 1.3 (Ubuntu `1:1.3.dfsg-3.1ubuntu2.3`), libdeflate 1.19, crc32fast 1.5.2 and zlib-rs 0.6.8 built with rustc 1.97.1 (`opt-level = 3`, fat LTO, one codegen unit, default target, so both choose instructions at run time); the Rust loops run inside Rust with `black_box`. Before timing, every variant matched zlib's `crc32` at every length below 2,100 at offsets 0 to 15 and on 1 MiB, and the Cove prototype passed its tests in debug, `--release --cflag -UNDEBUG`, `-march=x86-64-v4 -mvpclmulqdq`, under UBSan and with `tests/run.sh`'s strict C flags. Work files: `/tmp/claude-1000/s/900594461387/scratchpad/plan-std-crc32-speed-work/` (`crc.c`, `bench.c`, `cp/` the Cove prototype, `bench-*.txt` the raw output).

**Default flags, Cove, ns per call.** The proposed `update` was measured in each pair; its figure is the one from the pair on the same row.

| Bytes | std today | proposed | zlib | libdeflate | crc32fast |
| --- | --- | --- | --- | --- | --- |
| 64 | 17.63 (proposed 5.19) | 5.19 to 5.29 | 84.32 (5.29) | 5.60 (5.24) | 8.57 (5.25) |
| 1,024 | 402.55 (19.45) | 19.19 to 19.55 | 271.20 (19.19) | 57.65 (26.84) | 34.24 (19.55) |
| 4,096 | 1,608.35 (61.50) | 60.66 to 62.23 | 872.95 (60.66) | 224.26 (61.88) | 75.63 (61.98) |
| 1,048,576 | 414,828 (14,625) | 14,332 to 14,625 | 193,379 (14,523) | 57,626 (14,380) | 14,420 (14,332) |

**The portable code, Cove, default flags.**

| Bytes | slice-by-8 today | braid, 3 lanes | zlib (braid in the same pair) |
| --- | --- | --- | --- |
| 64 | 17.12 | 15.38 | 83.88 (15.55) |
| 1,024 | 400.89 | 190.58 | 265.83 (187.71) |
| 4,096 | 1,586.61 | 743.85 | 816.00 (763.25) |
| 1,048,576 | 419,763 | 193,404 | 192,628 (196,288) |

**Each fold called directly, Cove, default flags.** `fold_128` and `fold_256` in one pair, `fold_512` in its pair with `update`.

| Bytes | `fold_128` | `fold_256` | `fold_512` | `update` |
| --- | --- | --- | --- | --- |
| 64 | 6.47 | 5.52 | 4.77 | 5.22 |
| 1,024 | 59.34 | 30.98 | 19.29 | 19.34 |
| 4,096 | 232.92 | 117.24 | 62.42 | 62.23 |
| 1,048,576 | 57,817 | 28,895 | 14,700 | 14,363 |

**With wider flags, Cove.** `-march=znver4` makes `fold_kind` a constant: `update` 5.20 ns against `fold_512` called directly 5.16 at 64 bytes. std today against the proposed `update`:

| Bytes | `-march=x86-64-v3 -mpclmul`: std today | proposed | `-march=znver4`: std today | proposed |
| --- | --- | --- | --- | --- |
| 64 | 7.85 | 5.26 | 7.63 | 5.20 |
| 1,024 | 58.95 | 26.32 ±1.2% | 67.93 ±7.6% | 22.06 ±7.9% |
| 4,096 | 226.25 | 62.09 | 226.53 | 61.28 |
| 1,048,576 | 57,916 | 14,904 | 58,935 | 14,861 |

**Gap 1, the portable code (C, ns per call).** One chain of loads against several:

| Variant | 64 B | 256 B | 1 KiB | 4 KiB | 1 MiB |
| --- | --- | --- | --- | --- | --- |
| slice-by-8 (std today) | 17.0 | 90.4 | 387.9 | 1,573.5 | 405,197 |
| slice-by-16 (crc32fast's fallback) | 14.2 | 69.4 | 294.8 | 1,209.1 | 309,167 |
| braid, 2 lanes | 12.9 | 53.2 | 219.1 | 875.0 | 225,471 |
| braid, 3 lanes (proposed) | 14.8 | 47.7 | 179.5 | 708.7 | 182,125 |
| braid, 4 lanes | 14.8 | 49.9 | 191.7 | 753.9 | 191,953 |
| braid, 5 lanes, loops (zlib's lane count) | 18.0 | 62.8 | 232.9 | 900.5 | 229,548 |
| braid, 5 lanes, written out | 19.1 | 56.5 | 201.3 | 781.5 | 198,586 |
| braid, 6 lanes, unrolled by `#pragma` | 18.7 | 54.2 | 184.6 | 696.0 | 177,498 |
| zlib 1.3 (5 lanes) | 79.6 | 115.9 | 260.6 | 784.8 | 184,449 |

**Gap 2, the folds (C, ns per call).**

| Variant | 64 B | 1 KiB | 4 KiB | 1 MiB |
| --- | --- | --- | --- | --- |
| std's 128-bit fold, tables for the 16 folded bytes | 6.7 | 55.8 | 217.2 | 54,096 |
| the same with a Barrett reduction | 5.5 | 54.9 | 218.9 | 55,092 |
| one lane from 16 bytes, four from 64, Barrett | 5.6 | 55.6 | 221.8 | 55,509 |
| eight 128-bit lanes | 5.6 | 58.4 | 230.4 | 58,220 |
| 256-bit, four registers | 4.7 | 29.4 | 112.3 | 28,020 |
| 512-bit, one register | 4.6 | 22.2 | 89.6 | 23,940 |
| 512-bit, two registers | 4.6 | 18.8 | 61.6 | 15,306 |
| 512-bit, four registers (proposed) | 4.6 | 19.6 | 62.4 | 14,029 |
| libdeflate 1.19 | 5.3 | 55.4 | 214.9 | 54,608 |
| zlib-rs 0.6.8 | 10.9 | 62.9 | 233.1 | 57,627 |
| crc32fast 1.5.2 | 8.4 | 33.6 | 74.8 | 14,145 |

**Gap 3, the run-time choice (C, ns per call).** The 512-bit fold called directly, through the per-call `__builtin_cpu_supports` test, and through a function pointer set at the first call:

| Bytes | 8 | 16 | 32 | 48 | 64 | 128 |
| --- | --- | --- | --- | --- | --- | --- |
| direct | 1.9 | 3.5 | 4.3 | 5.1 | 4.4 | 5.9 |
| per-call test | 2.3 | 3.9 | 4.7 | 5.5 | 4.5 | 5.9 |
| function pointer | 2.1 | 3.7 | 4.3 | 5.2 | 4.5 | 5.9 |

At 8 bytes all three run the tables; the 256-bit fold took 3.7 ns at 32 bytes and 4.5 at 48, against 4.3 and 5.1 for the 512-bit one falling back to 128 bits, so `fold_512` falls back to `fold_256`.

**Code and data size** (clang 20 `-O2`, no LTO, x86-64, from the generated C). Today: the portable `update` 324 bytes and 8 KiB of tables; `-mpclmul` adds 408 bytes. Proposed: the portable `update` 1,174 bytes and 16 KiB of tables; the x86-64 file 3,581 bytes (`fold_512` 1,515, `fold_256` 1,195, `fold_128` 749, `update` 61, `fold_kind` 48) and 368 bytes of constants; libgcc's `__cpu_indicator_init` 4,313 bytes and 28 bytes of zeroed data, linked only when `fold_kind` asks the processor. `__cpu_indicator_init` has 13 `CPUID` or `XGETBV` instructions, at most that many run once at startup; under WSL2 one `CPUID` took 455 ns (it traps to the hypervisor), so at most about 6 µs per process here.

---

## Notes

[^braid-lanes]: Three lanes measured fastest at every size from 256 bytes up, among 2 to 8 lanes written as loops (Addendum: Measurements, Gap 1). zlib's five lanes, chosen for older processors, measured 900 ns at 4 KiB written as loops and 782 written out, against 709 for three. At 64 bytes three lanes took 14.8 ns against slice-by-8's 17.0, while zlib took 79.6, as it joins its lanes and takes its tail one byte at a time. Slice-by-16, crc32fast's fallback, has as many tables as the braid with slice-by-8 (16 KiB) and took 1,209 ns at 4 KiB.

[^braid-pragma]: With loops over lanes, clang 20 unrolled three lanes fully at `-O2` and ran as fast as the lanes written out. Five and six lanes needed `#pragma clang loop unroll(full)` to match, and then gained 2% at 4 KiB over three lanes while losing 25% at 64 bytes.

[^dispatch-cost]: The per-call test is two or three loads of libgcc's globals and their tests: `update` took 5.22 ns at 64 bytes in Cove against 4.77 for `fold_512` called directly, and in C 0.4 ns more than the direct call at 8 to 48 bytes and no measurable difference from 64 bytes up. The startup cost, `__cpu_indicator_init`'s `CPUID` instructions, is once per process and only when `fold_kind` asks.

[^dispatch-forms]: A function pointer set by the first call measured 0.2 ns faster than the per-call test at 8 and 16 bytes and the same from 32 bytes up, but needs a mutable global, an atomic store and a resolver function. An `ifunc` resolver needs `[[export]]`, which a test build refuses in a test file, and clang rejects `target_clones` on the inline copies Cove emits (`.agents/ssot/simd-in-std.md`, known gaps). glibc's `<sys/platform/x86.h>` (`CPU_FEATURE_ACTIVE`) reads features glibc has already computed, with no constructor of its own, but exists only in glibc 2.33 and later; `__builtin_cpu_supports` works with any C library clang links.

[^why-runtime]: At default flags std takes 1,608 ns at 4 KiB today. With compile-time choice only, the braid would bring that to 744; with the run-time choice it is 62, against crc32fast's 76. `clang-20 -march=x86-64-v4 -dM -E` defines `__AVX512F__` but neither `__VPCLMULQDQ__` nor `__PCLMUL__`; `-march=x86-64-v3` defines neither. If the user keeps compile-time choice only, `fold_kind`'s `#else` becomes `#elif defined(__VPCLMULQDQ__) && defined(__AVX2__)` returning `FOLD_256`, `#elif defined(__PCLMUL__)` returning `FOLD_128`, and `#else` returning `NO_FOLD`, with the fold functions under the same macros, and the default-flags figures are the portable column of the addendum.

[^fold-findings]: At 4 KiB the 128-bit variants took 217 to 230 ns: four lanes with the table finish, four with Barrett, one lane from 16 bytes, and eight lanes. libdeflate took 215 and zlib-rs 233, both choosing 128-bit PCLMULQDQ at run time on this machine. Since eight independent lanes did not help, the loop is bound by PCLMULQDQ's throughput, not by the latency of a lane's chain. VPCLMULQDQ multiplies two or four 128-bit lanes per instruction, and the measured speed rose with it: 113 ns for 256 bits, 62 for 512 bits with four registers. crc32fast's 75 ns at 4 KiB is its 512-bit fold, which it starts at 2 KiB; below that it uses 256 bits, hence its 34 ns at 1 KiB against our 19.5. The whole threefold gap between std's 128-bit fold and crc32fast is therefore the instruction's width, which `-march=x86-64-v3 -mpclmul` cannot enable.

[^v4-run]: `-march=x86-64-v4 -mvpclmulqdq` is the smallest flag set that defines both `__AVX512F__` and `__VPCLMULQDQ__` (`-mvpclmulqdq` implies PCLMULQDQ), so the run tests the branch users of `-march=znver4` and `-march=sapphirerapids` get. It also builds the rest of std with AVX-512 enabled, which `-march=native` on such a processor does. Its `/proc/cpuinfo` needs are x86-64-v4's features as the psABI lists them, PCLMULQDQ and VPCLMULQDQ.

---

## Implementation Notes

- **Target attributes of the two wide folds.** The plan gave `fold_256` `[[gnu::target("pclmul,sse4.1,avx2,vpclmulqdq")]]` and `fold_512` `[[gnu::target("pclmul,sse4.1,avx2,avx512f,vpclmulqdq")]]`. They carry `"avx2,vpclmulqdq"` and `"avx512f,vpclmulqdq"`, the strings of their own helpers: VPCLMULQDQ implies PCLMULQDQ and AVX, AVX SSE4.1, and AVX-512F AVX2, so the 128-bit helpers they call still inline (`crc32 4 KiB` measured 61.84 ns, the prototype's figure). A comment above `fold_256` says so. The shorter strings keep each signature on one line, which the budget needed.
- **`lanes4` is not a function.** The plan named a helper `lanes4` for a constant's halves in each of four lanes; `fold_512` writes `_mm512_broadcast_i32x4(_mm_set_epi64x(HIGH, LOW))` in its place, one AVX-512F intrinsic, which saves the helper's three code lines. `grep -c 'gnu::target'` therefore gives 10, not 11.
- **The constants enum** has one line per distance, its `LOW` and `HIGH` together with one comment, as the prototype had them, rather than a line and a comment per enumerator; a trailing comment documents every declaration on its line, so `test_vscode.sh`'s doc-comment check is met. With the two items above this brings `crc32.x86_64.cove` to 165 code lines, the budget exactly; one enumerator a line had made it 176.
- **The bit-at-a-time test's bound** is an enumerator, `BITWISE_MAX = 300`, beside `SHORT_MAX`, with its comment, and the bit-at-a-time CRC a helper, `crc_by_bits`, with its doc comment.
- **docs/performance.md**, not in the plan's file table, said that std chooses at compile time only, so at default flags its CRC-32 ran portable code; its two sentences now say that `crc32::update` chooses at run time. Its results block is replaced by a run of `make bench-compare` at the code commit, in a commit of its own, as the orchestrator asked.
- **The user's answers** of 2026-12-05 were added to the plan as `### User decisions (2026-12-05)` in the start commit, as the orchestrator asked, since the plan was written before them.
- **Line numbers** in `tests/run.sh` had moved since the plan (the std paragraph of the header is lines 12-21, the wider-flags list line 177, both after plan `cross-arch-std-tests`); the edits are the ones the plan describes.
- **Measurements, step 7** (`cove test --bench --filter checksums` in a copy of `tests/std`, default flags, pinned to CPU 4, alone behind the lock, Ryzen 9 7900): before step 2, `crc32 4 KiB` 1,594.58 ns ±0.9% and `crc32::portable 4 KiB` 1,605.24 ±1.9%; after step 2, `crc32::portable 4 KiB` 738.72 ±1.9% (0.46 times the figure before, at most 0.55 required); after step 3, `crc32 4 KiB` 61.84 ±1.9% and `crc32::portable 4 KiB` 743.72 ±2.3% (0.083 times, at most 0.1 required).
- **Audit round 1, the constant branch's proof.** The plan's test expected `fold_kind()` to be `FOLD_512` in a build whose flags enable VPCLMULQDQ and AVX-512, which the run-time branch also returns on the only processors that run such a build, so a misspelt macro passed; and it took the folds to compare from `fold_kind()` itself, so a wrong run-time choice compared none and passed. The invariant restored is the one of plan `constant-placement-and-simd-checks`: each wider path has a test that fails when the path does not run. The file's one `#if` now stands at file scope and defines, in the constant branch, the file-own `static constexpr Fold FIXED_FOLD = FOLD_512` and a one-line `fold_kind` returning it, and in the other branch the `fold_kind` that asks the processor; the test names `FIXED_FOLD` under the same `#if`, as AArch64's test names `WORD`, so a misspelt macro fails the build (checked by misspelling it in a copy of `lib`), and it reads the processor's features itself with `__builtin_cpu_supports`, expects `fold_kind()` to equal the widest fold they allow in every build, and compares the folds up to that one. Only the test and `fold_kind` read the choice; `update` still calls the fold `fold_kind()` names. To pay for the line this costs, `update` switches on `size >= 16 ? fold_kind() : NO_FOLD`, which still asks the processor only from 16 bytes, in place of an `if` around the switch; the file has 164 code lines.
- **Audit round 1, the other fixes.** The note on `fold_256`'s target attribute moved into its body, so hover shows its doc comment; `docs/build.md` says that the fold `crc32::update` runs is the processor's, not that every instruction it runs is; `docs/rationale.md` gives an `ifunc`'s real cost, unmangled `[[export]]` names in every program, in place of the test-build refusal, which applies only in test files; and `crc32.cove`'s module comment says that on x86-64 the processor decides.
- **Audit round 2.** The `ifunc` bullet of `docs/rationale.md` now gives the costs `research/simd-selection.md` gave: only the resolver needs an `[[export]]` name, since the attribute's string is not mangled, calls go through the PLT, and musl has no `ifunc`. The known gaps of `.agents/ssot/simd-in-std.md` follow the file-scope `#if`: its constant branch's doc comments are checked only by reading, and the test compares the folds its own reading of the features allows. Both restore the rule that the decisions and documents state what the code does; nothing else reads those lines.
- **Review fixes (2026-12-06)**, one line each, folded into the commits they change:
    - *`docs/build.md`'s rule for target files* names its exception: CRC-32's folds on x86-64, which every build compiles and `crc32::update` runs only where the processor has them.
    - *`docs/build.md`'s sentence on the fold that runs* says it is the widest the processor runs, unless the flags enable VPCLMULQDQ and AVX-512, which make it the 512-bit one, and its paragraph is wrapped at 120 columns, as the one above it now is.
    - *The constants' and `Fold`'s comments* say that they are this file's own, not part of the leaf's API, as `WORD`'s does; each constant's trailing comment, which hover shows, gives its value, `x^160 and x^96 mod P` for one block's, and the uses move into the comment above the enum. No code line changed: the file keeps its 164.
    - *The round-2 note* says the costs `research/simd-selection.md` gave, not measured: its table states them.
    - *The ssot gap on `ifunc`* gives the reason the rationale gives, a global `[[export]]` name in every program that imports the module, beside the fact that a test file cannot declare one.
    - *A test that the processor's reading found PCLMULQDQ:* under `#if defined(__PCLMUL__)`, the test checks `widest >= crc32::FOLD_128`, as only a processor with PCLMULQDQ runs such a build, so a `__builtin_cpu_supports` that read nothing fails it on any host, not only where AVX-512 is.
    - *CRC-32 figures (user decision, 2026-12-06: every figure quotes the performance page or names its own benchmark, date and machine):* the rationale's comparison with crc32fast and libdeflate quotes the performance page's default-flags rows, linked; the braid's 743.72 ns names std's `checksums_4_kib` benchmark (2026-12-06, Ryzen 9 7900, step 7 above), as does `docs/build.md`'s "12 times"; the rationale's "2.1 times" over slice-by-8, "about 0.4 ns" per test and slice-by-16's "1.7 times" name this plan's measurements (2026-12-05, Ryzen 9 7900), whose tables give them.
