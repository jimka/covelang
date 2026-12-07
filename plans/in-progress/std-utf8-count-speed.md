# Faster Code-Point Counting — Implementation Plan

## Overview

`utf8::count` counts 64 KiB of Cyrillic in 765 ns at default flags and in 822 ns with `-march=x86-64-v3`, against simdutf's 428 and 425 ([docs/performance.md:72](docs/performance.md#L72), [line 131](docs/performance.md#L131)). That is 0.52 to 0.56 times simdutf's speed. This plan moves the counting loop from [lib/std/text/utf8.cove:106](lib/std/text/utf8.cove#L106) into the leaf `std::text::utf8::scan`. There it gets an AVX2 kernel on x86-64, chosen by the leaf's `kernel_kind()`, and a faster tail for short texts in the portable code. In the prototype, 64 KiB took 443 to 448 ns against simdutf's 468 to 471, and every length from 7 bytes up was at or close to simdutf ([Addendum: Measurements](#addendum-measurements)).

**This plan depends on plan `std-text-speed`, which must be merged first.** That plan gives `scan.x86_64.cove` its `enum Kernel`, `FLAGS_KERNEL` and `kernel_kind()`, chosen by the user's rule of 2026-12-06: compile time where the flags decide, run time otherwise, and off when `COVE_STD_NO_RUNTIME_SIMD` is defined. It also adds the `tests/run.sh` runs that cover each choice. This plan reuses all of that and adds no selection code of its own. Line numbers in `scan.x86_64.cove` are not cited, since `std-text-speed` rewrites that file. The plan names symbols there instead.

**Budget: 70 lines of code in `lib/std`, plus the rows of `TAIL_MASK`'s initializer.** It is counted by `std-text-speed`'s size formula: non-blank lines that are not comments, closing-brace lines included. The prototype has 64: `utf8.cove` −22, `scan/portable.cove` +38 (24 of them moved from `utf8.cove`), `scan.x86_64.cove` +48, `scan.aarch64.cove` 0. With doc comments it is about 110 lines in all. Tests and documents are outside the budget.

---

## Decisions Made by the User (2026-12-06)

The user answered this plan's questions on 2026-12-06 ("go with the recommendations"); where a section below still asks, this section decides.

- **Benchmark figures:** each plan adds only its own rows to `docs/performance.md` and checks the figures it quotes against them; one full refresh of `docs/performance.md` runs at the end of the implementation stack, so no plan pastes a whole run.
- **Zig rows:** plan bench-compare-zig lands first; a plan that adds a `bench/compare` work also adds the Zig row where Zig's standard library has a counterpart, the fastest one by that plan's rule.

## Architecture Decisions

### `count` moves into the leaf `std::text::utf8::scan`

`scan` already holds `utf8::validate`'s SIMD code: a `portable` submodule that `scan.cove` passes on, and target files with the same names ([lib/std/text/utf8/scan.cove](lib/std/text/utf8/scan.cove)). `count` joins it in the same shape:

| File | `count` |
| --- | --- |
| `scan/portable.cove` | `size_t count(Str text)`: today's loop, moved, plus the tail below |
| `scan.cove` | passes portable's on, as it passes on everything of portable's |
| `scan.x86_64.cove` | `size_t count(Str s)`: the AVX2 kernel from 32 bytes when `kernel_kind() == KERNEL_AVX2`, else `portable::count(s)` |
| `scan.aarch64.cove` | passes portable's on: `export { size_t, Str, portable::count };` |
| `utf8.cove` | `size_t count(Utf8 text) { return scan::count(text.bytes); }` |

The leaf takes a `Str` and not a `Utf8`, as `valid_prefix` does. `Utf8` is defined in `utf8.cove`, which imports the leaf.

### The AVX2 kernel runs where `kernel_kind()` names AVX2

`count` has no SSSE3 kernel. SSSE3 adds nothing to counting, and the portable code compiles to SSE2. `KERNEL_SSSE3` and `NO_KERNEL` both take the portable code.[^sse2-bound] Under the user's rule this gives, on a processor with AVX2:

| Flags | `COVE_STD_NO_RUNTIME_SIMD` | `count` from 32 bytes |
| --- | --- | --- |
| none or `-march=x86-64-v2` | no | AVX2, asked |
| none or `-march=x86-64-v2` | yes | portable |
| `-march=x86-64-v3` | either | AVX2, constant: a direct call the compiler may inline |

The precedent is `std-text-speed`'s `blocks` and `find_pair`: an exported function that switches on `kernel_kind()`, with each kernel `static` under `[[gnu::target("avx2")]]`.

### The AVX2 kernel reads 128 bytes a step, then 32, then one masked register

A byte starts a code point unless it is `10xxxxxx`. As a signed byte, that means it is greater than −65 (`0xBF`). `_mm256_cmpgt_epi8(bytes, -65)` gives −1 in each lane that starts a code point. Subtracting it adds 1.

1. **128 bytes a step.** Four compares, two adds, one add and one subtract into `sums`, a register of 32 byte-wide counts. A lane gains at most 4 a step, so after 63 steps, at most 252, `_mm256_sad_epu8` against zero adds the lanes into four 64-bit sums. They are added to `points`, and `sums` starts again from zero.
2. **32 bytes a step**, at most three times, into a fresh `sums`.
3. **The last 1 to 31 bytes.** The kernel loads the register that ends at the text's end, `s.data + s.len - 32`, and ANDs its compare with a mask that keeps only its last `r` lanes, `r = s.len - i`. The mask is read from `TAIL_MASK`, 32 zero bytes then 32 bytes of `0xFF`, at offset `r`.

The kernel needs `s.len >= 32`, so the last register never starts before the text. Examples:

| `s.len` | Steps of 128 | Steps of 32 | Last register | Lanes kept |
| --- | --- | --- | --- | --- |
| 32 | 0 | 1 | none | — |
| 40 | 0 | 1 | bytes 8 to 39 | the last 8 (bytes 32 to 39) |
| 200 | 1 | 2 | bytes 168 to 199 | the last 8 |
| 8,064 | 63, then a flush | 0 | none | — |

Every 128-byte step uses one register for `sums`, so the four compares of a step do not wait for each other.[^unroll]

### Short texts take the portable code, which gains 8-byte words and a masked last word

`scan.x86_64.cove`'s `count` calls the kernel only from 32 bytes. Below that, and on every processor or build without the AVX2 kernel, `portable::count` runs. It keeps today's loop of 16-byte portable vectors, unrolled twice, which the current comments explain. After that loop, it now does this:

1. **8-byte words.** A byte starts a code point when its bit 7 is clear or its bit 6 is set. `(~w >> 7 | w >> 6) & 0x0101010101010101` leaves a 1 in the low bit of each such byte. A multiply by `0x0101010101010101` adds the eight bits into the top byte.
2. **The last 1 to 7 bytes**, when the text has 8 bytes or more. One overlapping word, `s.data + s.len - 8`, is ANDed with a mask read from `LAST_BYTES`, 8 zero bytes then 8 bytes of `0xFF`, at offset `r`. The mask is read from memory in the same byte order as the word, so the code works on either byte order.
3. **A text shorter than 8 bytes** keeps today's loop of one byte at a time.

| Byte | Bit 7 | Bit 6 | Starts a code point |
| --- | --- | --- | --- |
| `0x41` (`A`) | 0 | 1 | yes |
| `0xD0` (a 2-byte lead) | 1 | 1 | yes |
| `0x80`, `0xBF` (continuations) | 1 | 0 | no |
| `0xFF` (never valid) | 1 | 1 | yes, as today's rule `(b & 0xC0) != 0x80` says |

### Tests compare every implementation with the byte-at-a-time count

[tests/std/source/text/utf8_test.cove:199](tests/std/source/text/utf8_test.cove#L199) already compares `utf8::count` with `count_bytes` for every length up to `COUNT_MAX`. It now also compares `scan::portable::count`, and `scan::count_avx2` on a processor with AVX2. `COUNT_MAX` rises to 8,400, past the kernel's first flush at 8,064 bytes. `std-text-speed`'s `scan_test` checks which kernel `kernel_kind()` names. `tests/run.sh`'s runs with and without `COVE_STD_NO_RUNTIME_SIMD` send `utf8::count` down each path.

---

## Public API

No public signature changes. `utf8::count(Utf8 text)` keeps its signature and results. The leaf gains one function, internal to `utf8::count`:

```cove
// lib/std/text/utf8/scan/portable.cove, and scan.x86_64.cove with the same signature
/** The code points of `text`: its bytes that are not 10xxxxxx, right only for valid UTF-8. */
size_t count(Str text);
```

---

## Internal Structure

### `scan.x86_64.cove`

These go after `std-text-speed`'s `blocks`:

```cove
/** 32 zero bytes, then 32 bytes of 0xFF: read at offset r, a mask of a register's last r lanes. */
static const char TAIL_MASK[64] = { /* 32 × 0, then 32 × -1 */ };

/** The sum of the 32 byte lanes of `sums`. */
[[gnu::target("avx2")]] static inline size_t lane_total(__m256i sums) {
    __m256i t = _mm256_sad_epu8(sums, _mm256_setzero_si256());
    return (size_t)(_mm256_extract_epi64(t, 0) + _mm256_extract_epi64(t, 1) + _mm256_extract_epi64(t, 2) +
                    _mm256_extract_epi64(t, 3));
}

/** The code points of `s`, 128 bytes a step in AVX2; needs s.len >= 32. */
[[gnu::target("avx2")]] static size_t count_avx2(Str s) {
    // while 128 bytes are left: up to 63 steps into sums, then points += lane_total(sums)
    // sums = 0; while 32 bytes are left: one step
    // if bytes are left: the register ending at s.len, ANDed with TAIL_MASK + (s.len - i)
    // return points + lane_total(sums);
}

/** The code points of `s`: the AVX2 kernel from 32 bytes where kernel_kind() names it, else the portable count. */
size_t count(Str s) {
    if (s.len >= 32 && kernel_kind() == KERNEL_AVX2) {
        return count_avx2(s);
    }

    return portable::count(s);
}
```

One 128-byte step:

```cove
__m256i a = _mm256_cmpgt_epi8(_mm256_loadu_si256((const __m256i *)(const void *)(p + i)), lead);    // lead: -65
// … b, c, d at i + 32, i + 64, i + 96
sums = _mm256_sub_epi8(sums, _mm256_add_epi8(_mm256_add_epi8(a, b), _mm256_add_epi8(c, d)));
```

### `scan/portable.cove`'s tail

```cove
/** 8 zero bytes, then 8 bytes of 0xFF: read at offset r, a mask of a word's last r bytes. */
static const unsigned char LAST_BYTES[16] = { 0, 0, 0, 0, 0, 0, 0, 0, 255, 255, 255, 255, 255, 255, 255, 255 };

// in count, after the loop of 16-byte steps:
for (; text.len - i >= 8; i += 8) {
    uint64_t w;
    memcpy(&w, text.data + i, sizeof(w));
    uint64_t starts = (~w >> 7 | w >> 6) & 0x0101010101010101;    // bit 7 clear or bit 6 set
    points += (size_t)((starts * 0x0101010101010101) >> 56);       // the eight bits, added in the top byte
}

if (i < text.len && text.len >= 8) {
    // the word ending at text.len, masked by LAST_BYTES + (text.len - i), counted the same way; return
}

for (; i < text.len; i++) { points += (text.data[i] & 0xC0) != 0x80; }    // a text shorter than 8 bytes
```

---

## Ordered Implementation Steps

Start from `main` after plan `std-text-speed` has been merged. The prototype is in `/tmp/claude-1000/s/900594461387/scratchpad/plan-std-utf8-count-speed-work/lib/std/text/`. It is scratch space and may be gone. It was built on `main` before `std-text-speed`, so it calls `__builtin_cpu_supports` where this plan calls `kernel_kind()`, and its doc comments are placeholders.

1. **`lib/std/text/utf8/scan/portable.cove`.** Add `import std::types::vector { Vec16u8, Vec16i8, Vec2u64 };` after the `std::string` import. At the end of the file, add `LAST_BYTES` and `size_t count(Str text)`. Its body is [lib/std/text/utf8.cove:107-136](lib/std/text/utf8.cove#L107), moved with its comments, with `Utf8 text` changed to `Str text` and the tail of `## Internal Structure` in place of the final byte loop. Update the file's module comment (lines 26-28) to say that it also counts code points.
2. **`lib/std/text/utf8.cove`.** Replace `count` (lines 102-137) with the one-line call to `scan::count(text.bytes)`. Keep the doc comment's first sentence, and drop "16 bytes a step, in portable vectors". Delete the vector import at [line 11](lib/std/text/utf8.cove#L11). Check: `grep -n 'Vec16\|Vec2u64' lib/std/text/utf8.cove` finds nothing.
3. **`lib/std/text/utf8/scan.x86_64.cove`.** Add `TAIL_MASK`, `lane_total`, `count_avx2` and `count` after `blocks`, as `## Internal Structure` shows. Add `count` to the header comment.
4. **`lib/std/text/utf8/scan.aarch64.cove`.** Change [line 15](lib/std/text/utf8/scan.aarch64.cove#L15) to `export { size_t, Str, portable::count };`, and say in the comment above it that `count` is portable's. Check: `flock … cove build --cflag --target=aarch64-linux-gnu` of a file that calls `utf8::count` builds. The prototype's such program printed the right count under QEMU.
5. **`tests/std/source/text/utf8_test.cove`.** Raise `COUNT_MAX` ([line 17](tests/std/source/text/utf8_test.cove#L17)) to 8,400 and rewrite its comment: past 4,080, the portable loop's 255 steps of 16 bytes, and past 8,064, the AVX2 kernel's 63 steps of 128 bytes. Import `std::text::utf8::scan` and `std::text::utf8::scan::portable`. In `count_agrees_with_counting_one_byte_at_a_time` (line 199), compare `portable::count` too, and under `#if defined(__x86_64__)`, `scan::count_avx2` when `__builtin_cpu_supports("avx2")`. Name the implementation in the failure message. Check: `flock … cove test --filter utf8_test` passes, with and without `--cflag -DCOVE_STD_NO_RUNTIME_SIMD`.
6. **Build and test everything.** Run `make`, then `make test`. Then run `make PROFILE=release bench-compare` alone under the lock, and paste its output into [docs/performance.md](docs/performance.md) whole.
7. **Documents.** Make every change in `## Documentation Impact`, with figures from step 6's run or from `## Addendum: Measurements`, each with its source and date as the documents give them.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `lib/std/text/utf8.cove` |
| Modify | `lib/std/text/utf8/scan/portable.cove` |
| Modify | `lib/std/text/utf8/scan.x86_64.cove` |
| Modify | `lib/std/text/utf8/scan.aarch64.cove` |
| Modify | `tests/std/source/text/utf8_test.cove` |
| Modify | `docs/performance.md` |
| Modify | `docs/std/text.md` |
| Modify | `docs/build.md` |
| Modify | `docs/rationale.md` |
| Modify | `ROADMAP.md` |
| Modify | `.agents/ssot/simd-in-std.md` |

---

## Expected Behaviour

All of these are unit-testable in `tests/std`.

- For every length from 0 to 8,400, in every script of `texts`, `utf8::count`, `portable::count` and, on a processor with AVX2, `scan::count_avx2` equal `count_bytes`.
- The lengths that pin the kernel's stages: 31 (portable), 32 (one 32-byte step), 33 and 40 (a masked last register), 127, 128 and 129, 8,064 (a flush, nothing left) and 8,065. The portable tail: 7 (one byte at a time), 8 (one word), 15 (one word, then a masked word), 24 (a 16-byte step and one word), 31 (a 16-byte step, one word, then a masked word). The length loop covers them all.
- `utf8::count((utf8::Utf8){})` is 0, as today.
- `utf8::count` of `"приве́т, world"` is 14 on x86-64 and under QEMU on AArch64.

**Manual (step 6):** `make PROFILE=release bench-compare`'s "count 64 KiB Cyrillic" row shows std at or faster than simdutf at default flags and with `x86-64-v3`, and about 4 times as fast as `chars().count()`.

---

## Verification

- `make` builds with clang-tidy clean.
- `std-text-speed`'s size formula on the four `lib/std` files, before and after: the sum of the differences is at most 70, plus `TAIL_MASK`'s rows.
- `make test` passes. Its runs without flags take the AVX2 kernel, asked, on a processor with AVX2. Its `-march=x86-64-v3 -mpclmul` and `-march=x86-64-v4 -mvpclmulqdq` runs take it as a constant. Its `-DCOVE_STD_NO_RUNTIME_SIMD` runs take the portable code. Its AArch64 and RISC-V 64 runs under QEMU take the portable code, which also checks that the masked last word works there. `tests/project/test_vscode.sh` finds a doc comment on every new declaration.
- `grep -rn '16 bytes a step in portable vectors' docs/std/text.md` finds nothing.
- `make docs` builds with `--strict`.
- `make PROFILE=release bench-compare` (step 6).

---

## Documentation Impact

- **[docs/std/text.md:54](docs/std/text.md#L54):** `count`'s cost: "one pass: on x86-64 from 32 bytes, 128 bytes a step in AVX2 where the processor has it ([Instruction sets](../build.md#instruction-sets)); otherwise 16 bytes a step in portable vectors, then 8-byte words". In the scan paragraph (rewritten by `std-text-speed`), say that `count` is the leaf's too.
- **[docs/build.md](docs/build.md#instruction-sets), Instruction sets:** add `utf8::count` to the x86-64 row of run-time choices that `std-text-speed` writes, and to its constant-with-AVX2 row. In the sentence on portable 16-byte vectors ([line 847](docs/build.md#L847) before `std-text-speed`), keep `utf8::count`, which still uses them where AVX2 does not run.
- **[docs/rationale.md:1408](docs/rationale.md#L1408)** (the standard library's Why): replace the `utf8::count` part of the sentence on portable vectors with the AVX2 kernel and its figures against simdutf and `chars().count()`. **[Line 1410](docs/rationale.md#L1410)** (Cost): `count` tests the processor's features once per call from 32 bytes, unless the flags or `COVE_STD_NO_RUNTIME_SIMD` decide.
- **[docs/performance.md](docs/performance.md):** the new run (step 6).
- **[ROADMAP.md:253](ROADMAP.md#L253):** the SIMD pass summary names this plan after `std-text-speed`.
- **[.agents/ssot/simd-in-std.md](.agents/ssot/simd-in-std.md):** a plan-choices paragraph for this plan: `count` in the leaf; the AVX2 kernel at 128 bytes a step with `_mm256_sad_epu8` every 63 steps, from 32 bytes; `TAIL_MASK` and `LAST_BYTES`; no SSSE3 kernel. In the `std-simd-pass-text` paragraph (line 21), mark "with no leaf" for `count` as "replaced by plan `std-utf8-count-speed`"; its portable loop stays. Add `count_avx2` to the known gap on kernels the processor lacks.

No spec, tour, `from-c.md` or README change: no language rule or public signature moves.

---

## Potential Challenges

- **An `inline` function cannot call a module static (spec 7.5).** `count` is not inline, so it may call `count_avx2` and `kernel_kind`.
- **Reading before the text.** The masked last register and the masked last word start at `s.len - 32` and `s.len - 8`. Only take those paths when `s.len >= 32` and `s.len >= 8`, as the structure above does.
- **Short texts.** A kernel that passed its remainder to `portable::count` measured slower than today on 100 and 200 bytes (4.59 and 7.04 ns against 3.81 and 5.48). Keep the masked last register, and keep the kernel's threshold at 32 bytes.
- **Noisy runs on WSL2.** Report the run as printed.

---

## Critical Files

- `std-text-speed`'s `lib/std/text/utf8/scan.x86_64.cove`: `enum Kernel`, `FLAGS_KERNEL`, `kernel_kind`, `blocks`, the precedent for `count`.
- [lib/std/text/utf8.cove:102-137](lib/std/text/utf8.cove#L102): today's `count`.
- [lib/std/text/utf8/scan/portable.cove](lib/std/text/utf8/scan/portable.cove), [lib/std/text/utf8/scan.aarch64.cove](lib/std/text/utf8/scan.aarch64.cove), [lib/std/text/utf8/scan.cove](lib/std/text/utf8/scan.cove).
- [tests/std/source/text/utf8_test.cove:189-214](tests/std/source/text/utf8_test.cove#L189).
- [.agents/ssot/simd-in-std.md](.agents/ssot/simd-in-std.md).

---

## Non-Goals

- **An AVX-512 kernel.** AVX2 already matches simdutf, which runs its AVX-512 kernel on this processor, from 100 bytes up.
- **A faster portable or SSE2 loop for long texts.** It is limited to about half of AVX2's speed.[^sse2-bound]
- **A Neon kernel, or run-time detection on AArch64.** That waits for real Arm hardware (user decision, 2026-12-05).
- **Counting invalid text differently.** `count` keeps counting the bytes that are not `10xxxxxx`.

---

## Addendum: Measurements

These were measured on 2026-12-06 on a Ryzen 9 7900 under WSL2. All figures are ns per operation, `std::bench` medians, against simdutf 9.5.1 and Rust's `chars().count()`, in the release profile of a trimmed copy of `bench/compare`, with Cyrillic text from its `harness`. "Main" is std at commit 6b455c06. Each figure is a range over the default, `-O3` and `x86-64-v3 -mpclmul` builds of the final prototype. The runs were noisier than `docs/performance.md`'s: simdutf took 468 to 501 ns here against 428 there.

| Length | Main | Prototype | simdutf | Ratio |
| --- | --- | --- | --- | --- |
| 64 KiB | 780–903 | 443–448 | 468–471 | 1.05–1.06 |
| 64 KiB ASCII | 783–981 | 441–457 | 471–476 | 1.04–1.07 |
| 4 KiB | 48.6–56.2 | 25.2–25.7 | 27.0–29.0 | 1.06–1.13 |
| 1,000 bytes | 16.8 | 7.4–8.3 | 8.7–11.2 | 1.12–1.35 |
| 200 bytes | 5.48 | 3.35–3.54 | 4.30–4.58 | 1.26–1.29 |
| 100 bytes | 3.64–3.81 | 2.25–3.04 | 3.86–4.01 | 1.28–1.75 |
| 40 bytes | 4.04 | 3.50–3.73 | 3.24–3.47 | 0.91–0.98 |
| 31 bytes | 5.41 | 3.68–3.93 | 3.27–3.49 | 0.87–0.92 |
| 24 bytes | 3.84–4.01 | 3.30–3.50 | 3.25–3.57 | 0.98–1.03 |
| 12 bytes | 3.75 | 2.21–2.25 | 3.26–3.44 | 1.45–1.54 |
| 7 bytes | — | 2.82–3.23 | 3.26–3.55 | 1.01–1.22 |

`chars().count()` took 1,724 to 1,915 ns on 64 KiB, 3.8 to 4.1 times the prototype's time.

The variants tried, on 64 KiB of Cyrillic and on 4 KiB:

| Variant | 64 KiB | 4 KiB |
| --- | --- | --- |
| today's loop: 16 bytes a step, unrolled twice | 780 | 48.6 |
| portable, 2 × 16 bytes a step, one add | 837–859 | 53.0 |
| portable, 4 × 16 bytes a step, an add tree | 769–771 | 48.5 |
| AVX2, 2 × 32 bytes a step | 451–454 | 27.1 |
| AVX2, 4 × 32 bytes a step (chosen) | 445–448 | 25.4 |
| AVX2, 8 × 32 bytes a step | 444–446 | 24.9 |

## Implementation Notes

- **`count` chooses by `?:`, as `find_pair` does.** The plan's `## Internal Structure` writes `count` with an `if`; std-text-speed's audit made `find_pair` choose its kernel by one `?:`, and std-string-additions' `rfind_pair` and `find_any` follow it, so `count` is `return s.len >= 32 && kernel_kind() == KERNEL_AVX2 ? count_avx2(s) : portable::count(s);`.
- **`utf8.cove` also drops its `std::libc::string` import**, whose only use, `memcpy`, moved with the loop into `scan/portable.cove`. Step 2 named only the vector import.
- **`scan.cove` is not in the plan's file table, but its comment changes**: it said the target files stand in for it "with the same valid_prefix", and they now have the same `count` too. Only comments change there.
- **The test checks each implementation through one helper, `count_agrees`**, after `validate_agrees`' shape in the same file, so a failure names the implementation (`utf8`, `portable` or `avx2`) and the length. `scan::count_avx2` runs from 32 bytes, its least text, wherever `__builtin_cpu_supports("avx2")` says yes. Mutations checked by hand on 2026-12-07: 64 steps of 128 bytes between flushes fail at 8,193 bytes of ASCII, a mask read one byte early at 33 bytes, and `LAST_BYTES` read one byte early at 9 bytes.
- **The `## Verification` grep for "16 bytes a step in portable vectors" in `docs/std/text.md` still finds two lines**: `count`'s new cell says "otherwise 16 bytes a step in portable vectors, then 8-byte words", as `## Documentation Impact` gives it, and `ascii::equals_ignore_case`'s cell, which this plan does not touch. The cell the grep was meant to catch, "one pass, 16 bytes a step in portable vectors", is gone.
- **AArch64 and RISC-V 64.** `cove build --cflag --target=aarch64-linux-gnu` and `--target=riscv64-linux-gnu` of a file that counts "приве́т, world" and a 46-code-point text built, and both printed 14 and 46 under QEMU, as on x86-64.
- **The comparison.** `make PROFILE=release bench-compare` (2026-12-07, commit ecbb7c8b with only documents uncommitted, Ryzen 9 7900, WSL2, Zig column included); only the six `count 64 KiB Cyrillic` rows went into `docs/performance.md`, as the user decided, with the paragraph comparing Rust LLVM 20 with the 1.97.1 archive moved to this run's `chars().count()` figures, since the rows it quoted were replaced. std took 456 to 477 ns in every column of both flag sets, against simdutf's 473 to 487 (ratios 1.01 to 1.06), `chars().count()`'s 1,819 to 1,965 (3.84 to 4.2 times) and Zig's `utf8CountCodepoints`' 25,311 to 34,466 (55 to 74 times). The Manual row of `## Expected Behaviour` holds: at or faster than simdutf at default flags and with `x86-64-v3`, and about 4 times as fast as `chars().count()`. The std, std -O3 and std clang 22 columns agree within 3%. The short-text figures of `## Addendum: Measurements` were not measured again: `bench/compare` has no short-text count row.
- **Size.** By std-text-speed's formula, `lib/std` gains 57 lines of code against the budget of 70 plus `TAIL_MASK`'s rows: `utf8.cove` −23, `scan/portable.cove` +37, `scan.x86_64.cove` +43, 3 of them `TAIL_MASK`'s rows, and `scan.aarch64.cove` 0.

---

## Notes

[^sse2-bound]: Counting takes two vector operations per register: a compare and an add into the sums. On the Zen 4 test machine, these byte operations ran two per cycle, so 16-byte registers give about 16 bytes a cycle and 32-byte registers about 32. Unrolling the portable loop to four registers a step, with an add tree, gave 769 to 771 ns against today's 780: the loop is already limited by its operations, not by their order. The same loop in AVX2 took 445 to 448. SSSE3's byte shuffle does not help a count, so a build with SSSE3 but not AVX2 gains nothing from a kernel of its own.

[^unroll]: Four registers a step measured 445 to 448 ns on 64 KiB and 25.4 on 4 KiB, two registers 451 to 454 and 27.1, and eight 444 to 446 and 24.9. Four is within noise of eight on long texts, and a smaller step leaves fewer bytes to the 32-byte steps and the masked register on short ones.
