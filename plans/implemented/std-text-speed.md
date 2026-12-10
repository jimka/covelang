# Faster UTF-8 Validation and Substring Search — Implementation Plan

## Overview

This plan closes the two text gaps that [docs/performance.md](docs/performance.md#L68) shows. At default flags, `utf8::validate` of 64 KiB of ASCII takes 1,640 to 3,220 ns, depending on code layout, against 578 for simdutf and 818 to 1,640 for Rust's `str::from_utf8`. 64 KiB of Cyrillic takes 32,600 ns against simdutf's 3,370. `Str::find` of "the zebra" in 64 KiB of words takes 5,700 ns against 816 for Rust's `memchr::memmem`. On x86-64, the plan compiles a Keiser–Lemire kernel for SSSE3 and one for AVX2 into every build. Each call uses the widest kernel the build's flags enable, and asks the processor for a wider one only where the flags leave the choice open, as the user decided on 2026-12-06. A new macro, `COVE_STD_NO_RUNTIME_SIMD`, turns the asking off for UTF-8 validation, `find` and CRC-32's fold alike. The plan also adds an SSE2 path for ASCII. It rewrites `Str::find` around memchr's rare-byte pair, in a new leaf module `std::string::search` with a portable kernel and an AVX2 kernel. The prototype measures at or better than every contender on the rows of `make bench-compare` ([Addendum: Measurements](#addendum-measurements)).

The work lives in [lib/std/text/utf8/scan.x86_64.cove](lib/std/text/utf8/scan.x86_64.cove), [lib/std/text/utf8/scan/portable.cove:116](lib/std/text/utf8/scan/portable.cove#L116), [lib/std/string.cove:162](lib/std/string.cove#L162), three new files under `lib/std/string/`, and CRC-32's choice in [lib/std/hash/crc32.x86_64.cove:49-74](lib/std/hash/crc32.x86_64.cove#L49). It also touches std's tests, two more runs in [tests/run.sh:190](tests/run.sh#L190), two new rows in `bench/compare`, and the documents that describe how std chooses SIMD code. No public signature changes. `utf8::validate`, `utf8::count` and every `Str` method keep their results.

**Budget: 210 lines of code in `lib/std`, plus the 16 rows of memchr's rank table.** It is counted by `## Verification`'s formula: non-blank lines that are not comments, closing-brace lines included. The prototype has 185, and the compile-time rule and the macro add about 21: `scan.x86_64.cove` +50, `scan/portable.cove` +15, `string.cove` −22, `string/search.cove` 2, `string/search/portable.cove` 96 (rank table rows excluded), `string/search.x86_64.cove` 57, `crc32.x86_64.cove` +8. With doc comments, the third-party notice and blank lines, it is about 400 lines in all. Tests, `tests/run.sh`, `bench/compare` and documents are outside the budget.

---

## Decisions Made by the User (2026-12-06)

The user answered this plan's questions on 2026-12-06 ("go with the recommendations"); where a section below still asks, this section decides.

- Run-time selection follows the user's rule as this plan now writes it (compile time where the flags decide, run time otherwise, `COVE_STD_NO_RUNTIME_SIMD` to switch it off).
- Two-Way is deferred to a later plan.
- **Benchmark figures:** each plan adds only its own rows to `docs/performance.md` and checks the figures it quotes against them; one full refresh of `docs/performance.md` runs at the end of the implementation stack, so no plan pastes a whole run.
- **Zig rows:** plan bench-compare-zig lands first; a plan that adds a `bench/compare` work also adds the Zig row where Zig's standard library has a counterpart, the fastest one by that plan's rule.

## Architecture Decisions

### Kernels are chosen at compile time where the flags decide, else at run time (user decision, 2026-12-06)

The user decided, verbatim: "About run-time selection of instructions. We should try to do as much at compile time as possible. But if there are situations where that's not possible (AVX2?), then we allow run-time selection. There should be a flag to disable this behaviour though."

Each x86-64 leaf that has kernels follows one rule. A constant `FLAGS_KERNEL` (`FLAGS_FOLD` in CRC-32) names the widest kernel the build's flags enable, chosen by `#if` on the compiler's macros. `kernel_kind()` (`fold_kind()` in CRC-32) returns that constant in two cases: when it is already the widest kernel the file has, or when `COVE_STD_NO_RUNTIME_SIMD` is defined. Otherwise it asks `__builtin_cpu_supports`. A processor that runs the build always has at least the flags' kernel, so asking can only widen the choice.

| File | Kernels, narrowest first | `FLAGS_…` | Constant when | Otherwise asks for |
| --- | --- | --- | --- | --- |
| `scan.x86_64.cove` | `NO_KERNEL`, `KERNEL_SSSE3`, `KERNEL_AVX2` | `KERNEL_AVX2` under `__AVX2__`, `KERNEL_SSSE3` under `__SSSE3__`, else `NO_KERNEL` | `__AVX2__`, or the macro | `avx2`, then `ssse3` |
| `search.x86_64.cove` | `NO_KERNEL`, `KERNEL_AVX2` | `KERNEL_AVX2` under `__AVX2__`, else `NO_KERNEL` | `__AVX2__`, or the macro | `avx2` |
| `crc32.x86_64.cove` | `NO_FOLD`, `FOLD_128`, `FOLD_256`, `FOLD_512` | `FOLD_512` under `__VPCLMULQDQ__` and `__AVX512F__`, `FOLD_256` under `__VPCLMULQDQ__` and `__AVX2__`, `FOLD_128` under `__PCLMUL__`, else `NO_FOLD` | `FOLD_512`'s condition, or the macro | as today |

This table shows what a build runs on a processor with AVX2 and VPCLMULQDQ but without AVX-512, such as the Ryzen 9 7900:

| Flags | Macro | UTF-8 kernel | `find` kernel | CRC-32 fold |
| --- | --- | --- | --- | --- |
| none | no | AVX2, asked | AVX2, asked | 256, asked |
| none | yes | none: SSE2 ASCII blocks, then the decoder | portable | none: the tables |
| `-march=x86-64-v2 -mpclmul` | yes | SSSE3, constant | portable | 128, constant |
| `-march=x86-64-v3 -mpclmul` | no | AVX2, constant | AVX2, constant | 256, asked |
| `-march=x86-64-v3 -mpclmul` | yes | AVX2, constant | AVX2, constant | 128, constant |

When the choice is a constant, the `switch` on it in `blocks`, `find_pair` and `update` folds away. The one kernel left is a direct call, which the C compiler may inline. Every kernel is still compiled into every build under `[[gnu::target("…")]]`, as CRC-32's folds are today. The `switch` names every kernel, so no build has an unused function.[^runtime-why]

The precedent is [lib/std/hash/crc32.x86_64.cove:42-74](lib/std/hash/crc32.x86_64.cove#L42). It has `enum Fold`, a constant under the flags that enable the widest fold, a `fold_kind()` that asks `__builtin_cpu_supports` otherwise, and one exported function that switches on it. The plan departs from it in one way, and changes CRC-32 to match. The constant is now defined in every build, as the flags' kernel, so CRC-32's `FIXED_FOLD` is renamed `FLAGS_FOLD`.

### The macro `COVE_STD_NO_RUNTIME_SIMD` turns run-time selection off

A build that defines `COVE_STD_NO_RUNTIME_SIMD` runs only what its flags enable, with the portable or SSE2 code below that. Such a build calls no `__builtin_cpu_supports` in std, so std pulls in no `__cpu_indicator_init`, and the program runs the same code on every processor. Define the macro with `--cflag -DCOVE_STD_NO_RUNTIME_SIMD`, or in `cflags` under `[build]` or a profile:

```toml
[build]
cflags = ["-DCOVE_STD_NO_RUNTIME_SIMD"]
```

It is a macro rather than a profile key.[^macro-not-key] On AArch64 and RISC-V 64 it changes nothing, since std asks the processor nothing there.

### Test runs cover each choice

Every run of `tests/std` calls every kernel the processor has directly, since the `static` kernels are reachable from test files. The runs differ in the choice `kernel_kind()` and `fold_kind()` make. Each test computes its expected choice with its own `#if` on the same macros. The expected choice is the flags' kernel when the macro is defined or that kernel is the widest, and otherwise the widest the processor reports. A misspelt macro in a leaf therefore fails its test.

[tests/run.sh:190](tests/run.sh#L190) gains two x86-64 entries. The runs then cover the choices like this:

| Run | UTF-8 | `find` | CRC-32 |
| --- | --- | --- | --- |
| debug, `--release`, `-UNDEBUG`, UBSan (no flags) | asked | asked | asked |
| `-march=x86-64-v2` | asked, SSSE3 or wider | asked | asked |
| `-march=x86-64-v3 -mpclmul` | constant AVX2 | constant AVX2 | asked, 128 or wider |
| `-march=x86-64-v4 -mvpclmulqdq` | constant AVX2 | constant AVX2 | constant 512 |
| new: `-DCOVE_STD_NO_RUNTIME_SIMD` | constant none | constant portable | constant tables |
| new: `-march=x86-64-v2 -mpclmul -DCOVE_STD_NO_RUNTIME_SIMD` | constant SSSE3 | constant portable | constant 128 |

The first new entry needs nothing from `/proc/cpuinfo`. The second needs x86-64-v2's features and `pclmulqdq`.

### Every ASCII run is read 64 bytes a step

`scan.x86_64.cove`'s `valid_prefix` tests whole 64-byte blocks for ASCII with four SSE2 loads, an OR and one `_mm_movemask_epi8`. SSE2 is part of every x86-64 processor, so this needs no target attribute and no `#if`. At the first block that is not all ASCII, it calls `blocks`, which runs the kernel from that block. After a non-ASCII block, each kernel loop skips a run of ASCII blocks in a tight inner loop of its own.

This decision also fixes the code-layout swing. A *code-layout swing* is the same code running at two speeds in two builds because of where the linker happens to place its hot loop. The old ASCII loop handled one 8-byte word per iteration, and it ran at half speed whenever it crossed a 64-byte line.[^layout]

### No SSE2 validator for non-ASCII text

With run-time selection, only a processor without SSSE3 gets `NO_KERNEL`: AMD's K8 and K10, and Intel's before 2006. A build with `COVE_STD_NO_RUNTIME_SIMD` and flags below x86-64-v2 gets it too. In both cases, non-ASCII text goes to `utf8::validate`'s decoder, as it does today.[^no-sse2-validator]

### The portable ASCII test reads 32 bytes a step and the last word overlapping

[`portable::valid_prefix`](lib/std/text/utf8/scan/portable.cove#L116) keeps its contract: it returns a valid prefix length at a character boundary, and it may stop early. It returns 0 when `s` is shorter than 8 bytes or its first word is not all ASCII. Otherwise it steps 32 bytes at a time, as four words ORed together, while they are all ASCII. Then it steps 8 bytes at a time. Finally it tests the last 8 bytes of `s`, which may overlap words already tested. If they are all ASCII, it returns `s.len`.

| `s` | Old result | New result |
| --- | --- | --- |
| `"0123456789abcdef"` (16 bytes) | 16 | 16 |
| `"0123456789abcde"` (15 bytes) | 8 | 15 |
| `"0123456789abcd\xC3\xA9"` (16 bytes) | 8 | 8 |
| `"0123456\xC3\xA9" "bcdef"` | 0 | 0 |
| `"abc"` | 0 | 0 |

This portable code runs on the bytes after the last whole block on x86-64, and on AArch64. On RISC-V 64 and any other target, it is the whole leaf.[^portable-32]

### `Str::find` probes the first and last bytes, then searches for the rarest pair

`Str::find` with a needle of 2 bytes or more works in three stages. An *index pair* is two positions in the needle, `i1` and `i2`. A *candidate* is a start where the haystack's byte at `i1` equals the needle's.

1. **First probe.** The pair is the needle's first and last bytes: `i1 = 0`, `i2 = needle.len - 1`. `memchr` finds the first candidate. If its byte at `i2` matches too, `memcmp` compares the whole needle.
2. **Ranked pair.** If the first candidate is not a match, the pair becomes `search::rare_pair(needle)`: the two bytes that memchr's rank table rates rarest in typical text. `memchr` then skips from candidate to candidate on byte `i1`, comparing byte `i2` and then the whole needle.
3. **Pair kernel.** The search hands the rest of the haystack to `search::find_pair` once candidates come closer than 512 bytes apart on average. In code, the test is `i < misses * 512`, where `i` is the candidate's index and `misses` counts the candidates rejected since stage 2 began.

The first probe means a needle found at once, or a first byte that never occurs, costs no ranking.[^first-last-probe] The 512 is where the AVX2 kernel starts to beat `memchr` restarting at each candidate.[^gap-512]

`rare_pair` follows memchr 2.8.3's `Pair::with_ranker`. It reads at most the first 256 bytes of the needle. `i1` is the lowest-ranked byte, and the earliest one on a tie. `i2` is the lowest-ranked byte of the rest whose value differs from byte `i1`'s. If the needle has no such byte, `i2` is the next lowest-ranked position.

| Needle | Ranks | `rare_pair` | Why |
| --- | --- | --- | --- |
| `"the zebra"` | t 251, h 230, e 253, ' ' 255, z 152, b 216, r 245, a 249 | (4, 6) | `z` lowest, then `b` |
| `"zebra"` | z 152, e 253, b 216, r 245, a 249 | (0, 2) | `z`, then `b` |
| `"tehn"` | t 251, e 253, h 230, n 246 | (2, 3) | `h`, then `n` |
| `"aab"` | a 249, a 249, b 216 | (2, 0) | `b`; the first `a` was `i1` before `b` replaced it |
| `"aa"` | a 249, a 249 | (0, 1) | equal ranks keep the first two positions |

### The kernels live in a new leaf, `std::string::search`, with a pointer-and-length API

The leaf has the shape of [lib/std/text/utf8/scan.cove](lib/std/text/utf8/scan.cove) and [lib/std/hash/crc32.x86_64.cove](lib/std/hash/crc32.x86_64.cove). `search.cove` re-exports `search::portable`. `search/portable.cove` holds the rank table, `rare_pair`, `same_bytes`, `lane_bits` and the portable `find_pair`. `search.x86_64.cove` holds the AVX2 kernel and its own `find_pair`, and it passes on portable's `rare_pair`. AArch64 and RISC-V 64 get no target file. There, the portable kernel's 16-byte vectors compile to Neon or to scalar code.

The leaf takes `const char *` and `size_t` and does not import `std::string`. `std::string` imports the leaf, so a leaf that imported `Str` would make an import cycle, and std has none. `crc32::update` takes a pointer and a length for the same kind of reason.

### memchr's rank table is ported under its MIT license

`search/portable.cove` opens with a notice in the form of [lib/std/text/utf8/scan/portable.cove:5-24](lib/std/text/utf8/scan/portable.cove#L5). It names the source: memchr 2.8.3, <https://github.com/BurntSushi/memchr>, `src/arch/all/packedpair/default_rank.rs` at commit `5fdb40c054e1fff359a2f7bdf7f87a13b34b465d`. It says the author distributes it under the Unlicense or the MIT license, and that this port takes the MIT license. Then it quotes the MIT notice, `Copyright (c) 2015 Andrew Gallant`, word for word from the crate's `LICENSE-MIT`. The simdutf port took the MIT license of a dual license in the same way.

### Kernels compare candidates with an inline word compare, not `memcmp`

`portable::same_bytes(a, b, n)` compares 8-byte words and then the last 8 bytes, overlapping, when `n >= 8`. Below 8 it compares one byte at a time. Both kernels call it at each candidate. A `memcmp` call inside a vector loop made the loop's registers spill.[^same-bytes]

### The worst case stays `len * needle.len`

No Two-Way fallback is added. [docs/std/string.md:68](docs/std/string.md#L68) already states that worst case. `## Question for the User` asks the user to confirm.[^two-way]

### Tests follow `crc32_test`'s check of the kernel choice

[tests/std/source/hash/crc32_test.cove:181-215](tests/std/source/hash/crc32_test.cove#L181) is the model. Each test computes the expected choice as `### Test runs cover each choice` says, checks `kernel_kind()` and `FLAGS_KERNEL` against it, and runs every kernel the processor has against the reference.

### `bench/compare` gets two rows

The new rows are "validate 64 KiB ASCII, é every 1 KiB" and "find \"tehn\" 64 KiB". Each one has a same-answer case.[^bench-rows]

### Earlier choices this plan replaces

The user said on 2026-12-06 that earlier choices are not fixed as long as the results are good and fast.

| Earlier choice | Where it is recorded | Replaced by |
| --- | --- | --- |
| SIMD chosen at compile time, CRC-32 alone excepted | [.agents/ssot/simd-in-std.md:3](.agents/ssot/simd-in-std.md#L3), [ROADMAP.md:266](ROADMAP.md#L266), [docs/std/README.md:62](docs/std/README.md#L62), [docs/build.md:815](docs/build.md#L815) the user's rule of 2026-12-06: compile time where the flags decide, run time otherwise, off with `COVE_STD_NO_RUNTIME_SIMD`; CRC-32 follows it too |
| `validate` keeps its portable 8-byte ASCII path on default x86-64 builds (user decision, 2026-12-05) | [.agents/ssot/simd-in-std.md:9](.agents/ssot/simd-in-std.md#L9) | x86-64 runs SSE2 ASCII blocks and a Keiser–Lemire kernel at any flags; the portable path steps 32 bytes |
| SSSE3 under `#elif defined(__SSSE3__)`, AVX2 under `#if defined(__AVX2__)`, helpers in a file-scope `#if` | [.agents/ssot/simd-in-std.md:21](.agents/ssot/simd-in-std.md#L21) | both kernels in every build under `[[gnu::target]]` |
| `find` keeps `memchr` until a candidate is within 16 bytes, then tests first and last bytes 16 starts a step | [.agents/ssot/simd-in-std.md:21](.agents/ssot/simd-in-std.md#L21), [docs/std/string.md:68](docs/std/string.md#L68) | the three stages above |
| Hot functions inline, without target attributes, CRC-32 apart | [ROADMAP.md:266](ROADMAP.md#L266) | `valid_prefix` stays inline with SSE2 only; kernels carry `[[gnu::target]]` |
| CRC-32's `FIXED_FOLD`, defined only when the flags enable the 512-bit fold; flags below that always ask | [.agents/ssot/simd-in-std.md:19](.agents/ssot/simd-in-std.md#L19) | `FLAGS_FOLD` in every build; the macro makes it the choice |

---

## Question for the User

**Two-Way for a linear worst case?** Recommendation: defer it to a later plan. memchr uses Two-Way for needles above 32 bytes, and when its prefilter stops paying. Without it, an adversarial haystack such as `"aaaa…a"` searched for `"aa…ab"` still costs `len * needle.len`, which the documents say today. Two-Way would add about 150 lines and does not change any measured row.

---

## Public API

No existing signature changes. A build may define one new macro, `COVE_STD_NO_RUNTIME_SIMD` (`-DCOVE_STD_NO_RUNTIME_SIMD`), which `### The macro COVE_STD_NO_RUNTIME_SIMD turns run-time selection off` describes. The new leaf exports these:

```cove
// lib/std/string/search/portable.cove — std::string::search::portable
export { size_t };

/** (i1, i2): the two rarest bytes of the k bytes at needle, by memchr's ranks; needs k >= 2. */
(size_t, size_t) rare_pair(const char *needle, size_t k);

/** Whether the n bytes at a and b are equal; internal to the target files. */
inline bool same_bytes(const char *a, const char *b, size_t n);

/**
 * The first start in the len bytes at text where the k bytes at needle occur, or SIZE_MAX. Needs k >= 2 and
 * i1 != i2, both below k. len may be less than k.
 */
size_t find_pair(const char *text, size_t len, const char *needle, size_t k, size_t i1, size_t i2);
```

```cove
// lib/std/string/search.x86_64.cove — std::string::search on x86-64
export { size_t, portable::rare_pair };
size_t find_pair(const char *text, size_t len, const char *needle, size_t k, size_t i1, size_t i2);
```

`lib/std/string/search.cove` is two lines: `import std::string::search::portable;` and `export std::string::search::portable;`, as [lib/std/text/utf8/scan.cove](lib/std/text/utf8/scan.cove) is.

`scan.x86_64.cove` keeps `size_t blocks(Str s)` exported. It is internal to `valid_prefix` and exported only because `valid_prefix` is `inline` and cannot call a module static (spec 7.5). `blocks` now exists in every build.

---

## Internal Structure

### `scan.x86_64.cove`

The file is laid out top to bottom like this, every function `static` unless noted:

```cove
enum Kernel { NO_KERNEL, KERNEL_SSSE3, KERNEL_AVX2 };    // narrowest first; trailing comments as crc32's Fold

#if defined(__AVX2__)
static constexpr Kernel FLAGS_KERNEL = KERNEL_AVX2;    // the widest kernel the build's flags enable
#elif defined(__SSSE3__)
static constexpr Kernel FLAGS_KERNEL = KERNEL_SSSE3;
#else
static constexpr Kernel FLAGS_KERNEL = NO_KERNEL;
#endif

static inline Kernel kernel_kind() {
#if defined(__AVX2__) || defined(COVE_STD_NO_RUNTIME_SIMD)
    return FLAGS_KERNEL;    // the flags decide: AVX2 is the widest, or run-time selection is off
#else
    if (__builtin_cpu_supports("avx2")) { return KERNEL_AVX2; }
    return __builtin_cpu_supports("ssse3") ? KERNEL_SSSE3 : NO_KERNEL;
#endif
}

[[gnu::target("avx2")]] static inline __m256i table(const void *t)            // today's AVX2 table, unchanged
[[gnu::target("avx2")]] static inline __m256i check32(__m256i input, __m256i prev)    // today's AVX2 check
[[gnu::target("ssse3")]] static inline __m128i load(const void *p)            // today's SSSE3 load
[[gnu::target("ssse3")]] static inline __m128i check16(__m128i input, __m128i prev)   // today's SSSE3 check
[[gnu::target("avx2")]] static size_t blocks_avx2(Str s)     // today's AVX2 loop of blocks, plus the inner loop below
[[gnu::target("ssse3")]] static size_t blocks_ssse3(Str s)   // today's SSSE3 loop of blocks, plus the inner loop
size_t blocks(Str s)            // exported: switch (kernel_kind()) to blocks_avx2, blocks_ssse3, or return 0
inline size_t valid_prefix(Str s)
```

The two `check` functions get distinct names, `check32` and `check16`, because both are now compiled in one build. In each `blocks_*` loop, the branch for an all-ASCII block gains this inner loop after `checked = false;`. The AVX2 version:

```cove
// The rest of an ASCII run, 64 bytes a step, without the error checks.
while (s.len - i >= 128) {
    __m256i c = _mm256_loadu_si256((const __m256i *)(const void *)(p + i + 64));
    __m256i d = _mm256_loadu_si256((const __m256i *)(const void *)(p + i + 96));

    if (_mm256_movemask_epi8(_mm256_or_si256(c, d)) != 0) {
        break;
    }

    i += 64;
}
```

The SSSE3 version ORs the four 16-byte loads at `i + 64`, `i + 80`, `i + 96` and `i + 112`. After the inner loop, `prev` still holds a register of the first ASCII block, not of the last skipped one. That is correct: the check reads its predecessor only for lead bytes, and every ASCII byte gives the same answer.[^prev-ascii]

```cove
inline size_t valid_prefix(Str s) {
    size_t i = 0;

    // 64: a block, four SSE2 registers ORed and tested at once.
    for (; s.len - i >= 64; i += 64) {
        __m128i a = _mm_loadu_si128((const __m128i *)(const void *)(s.data + i));
        // … b, c, d at i + 16, i + 32, i + 48
        if (_mm_movemask_epi8(_mm_or_si128(_mm_or_si128(a, b), _mm_or_si128(c, d))) != 0) {
            i += blocks(s.slice(i, s.len));
            break;
        }
    }

    return i + portable::valid_prefix(s.slice(i, s.len));
}
```

Starting a kernel at a block that follows ASCII blocks, with `prev` zero, gives the same answer as starting it at 0. `blocks` ends at a character boundary through `portable::boundary`, so `portable::valid_prefix` may continue from there.

### `string.cove`'s `find`

```cove
size_t find(Str needle) const {
    if (needle.len < 2) { return needle.len == 0 ? 0 : self.find_byte(needle.data[0]); }
    if (needle.len > self.len) { return NOT_FOUND; }

    size_t i1 = 0;                     // the first probe: the first and last bytes
    size_t i2 = needle.len - 1;
    bool ranked = false;
    size_t misses = 0;                 // candidates rejected since ranking
    size_t last = self.len - needle.len;

    for (size_t start = 0; start <= last;) {
        const char *at = memchr(self.data + start + i1, needle.data[i1], last - start + 1);
        if (at == nullptr) { return NOT_FOUND; }
        size_t i = (size_t)(at - self.data) - i1;

        if (self.data[i + i2] == needle.data[i2] && memcmp(self.data + i, needle.data, needle.len) == 0) { return i; }

        if (!ranked) {
            i1, i2 = search::rare_pair(needle.data, needle.len);
            ranked = true;
        } else {
            misses++;

            if (i < misses * 512) {    // candidates closer than 512 bytes apart on average
                size_t from = i + 1;
                size_t found = search::find_pair(self.data + from, self.len - from, needle.data, needle.len, i1, i2);
                return found == SIZE_MAX ? NOT_FOUND : from + found;
            }
        }

        start = i + 1;
    }

    return NOT_FOUND;
}
```

`self.len - from` may be less than `needle.len`. `find_pair` handles that by returning `SIZE_MAX`.

### `search/portable.cove`'s `find_pair`

The kernel tests 64 starts a step, as four pairs of 16-byte vectors:

```cove
if (len >= k - 1 + 64) {
    size_t limit = len - (k - 1 + 64);    // the last i whose 64 starts all fit
    for (; i <= limit; i += 64) {
        Vec16i8 m[4];
        // for j in 0..3: a = 16 bytes at text + i + 16 * j + i1, b = 16 bytes at text + i + 16 * j + i2,
        //                m[j] = (a <= b1) & (a >= b1) & (b <= b2) & (b >= b2);    // lane equality (spec 7.11)
        if (__builtin_expect((m[0] | m[1] | m[2] | m[3]) != 0, 0)) {
            // for each j, each bit of lane_bits(m[j]): at = i + 16 * j + bit; if same_bytes(text + at, needle, k) return at
        }
    }
}
for (; i + k <= len; i++) {    // the last starts one at a time; none when len < k
    if (text[i + i1] == needle[i1] && same_bytes(text + i, needle, k)) { return i; }
}
return SIZE_MAX;
```

`search.x86_64.cove`'s `find_pair_avx2` is the same loop with two 32-byte halves. For each half it computes `e = _mm256_and_si256(_mm256_cmpeq_epi8(load(p + i1), v1), _mm256_cmpeq_epi8(load(p + i2), v2))`. It tests `_mm256_testz_si256(any, any) == 0` under `__builtin_expect(…, 0)`, where `any` is the OR of the two halves. The mask is `movemask(e0) | (uint64_t)movemask(e1) << 32`. It hands the starts past its last whole step to `portable::find_pair(text + i, len - i, …)` and adds `i` to a result that is not `SIZE_MAX`. The exported `find_pair` switches on `kernel_kind()`, as `scan`'s `blocks` does.[^kernel-measure] `search.x86_64.cove`'s `FLAGS_KERNEL` and `kernel_kind` have the shape of `scan`'s, with no SSSE3 case: `KERNEL_AVX2` under `__AVX2__`, else `NO_KERNEL`, and only `__builtin_cpu_supports("avx2")` in the run-time branch.

### `crc32.x86_64.cove`'s choice

Lines 49-74 become this. The folds, `update` and the rest of the file stay as they are.

```cove
#if defined(__VPCLMULQDQ__) && defined(__AVX512F__)
static constexpr Fold FLAGS_FOLD = FOLD_512;    // the widest fold the build's flags enable
#elif defined(__VPCLMULQDQ__) && defined(__AVX2__)
static constexpr Fold FLAGS_FOLD = FOLD_256;
#elif defined(__PCLMUL__)
static constexpr Fold FLAGS_FOLD = FOLD_128;
#else
static constexpr Fold FLAGS_FOLD = NO_FOLD;
#endif

static inline Fold fold_kind() {
#if (defined(__VPCLMULQDQ__) && defined(__AVX512F__)) || defined(COVE_STD_NO_RUNTIME_SIMD)
    return FLAGS_FOLD;
#else
    // today's three tests of __builtin_cpu_supports, unchanged
#endif
}
```

---

## Ordered Implementation Steps

The prototype that measured these figures is in `/tmp/claude-1000/s/900594461387/scratchpad/plan-std-text-speed-work/final/lib/std/`. It is scratch space and may be gone. Its doc comments are placeholders, so write real ones in the style of the files around them.

1. **`lib/std/text/utf8/scan/portable.cove`.** Rewrite `valid_prefix` ([line 116](lib/std/text/utf8/scan/portable.cove#L116)) as the decision above describes, and update its doc comment ([line 113](lib/std/text/utf8/scan/portable.cove#L113)). In [tests/std/source/text/utf8/scan_test.cove:55-57](tests/std/source/text/utf8/scan_test.cove#L55), change `"0123456789abcde"`'s expectation to 15, add `"0123456789abcd\xC3\xA9"` → 8 and `"abc"` → 0, and reword the comment at line 54. Check: `flock … cove test --filter scan_test` in `tests/std` passes.
2. **`lib/std/text/utf8/scan.x86_64.cove`.** Restructure the file as `## Internal Structure` shows. Remove the file-scope `#if defined(__AVX2__)` and `#elif defined(__SSSE3__)` regions (lines 17-68), and the `#if defined(__SSSE3__)` around `blocks` (lines 70-140) and inside `valid_prefix` (lines 150-155). Add `enum Kernel`, `FLAGS_KERNEL`, `kernel_kind`, the `[[gnu::target]]` attributes, `blocks_avx2`, `blocks_ssse3`, the inner ASCII loops, the `blocks` switch and the SSE2 `valid_prefix`. Rewrite the header comment (lines 5-9) to say that both kernels are compiled into every build, that the flags' kernel is a constant when it is AVX2 or when `COVE_STD_NO_RUNTIME_SIMD` is defined, and that each call asks the processor otherwise. Check: `grep -n '^#if\|^#elif' lib/std/text/utf8/scan.x86_64.cove` shows only the `FLAGS_KERNEL` chain and the `#if` inside `kernel_kind`.
3. **`tests/std/source/text/utf8/scan_test.cove`.** Replace lines 61-76 with these checks:
    - Under `#if defined(__x86_64__)`: compute `flags`, the test's own reading of the flags, by an `#if` chain on `__AVX2__` and `__SSSE3__`, and `test::equal<int>((int)scan::FLAGS_KERNEL, (int)flags)`. Compute `want`: `flags` under `#if defined(__AVX2__) || defined(COVE_STD_NO_RUNTIME_SIMD)`, else the widest kernel `__builtin_cpu_supports("avx2")` and `("ssse3")` allow. Then `test::equal<int>((int)scan::kernel_kind(), (int)want)`.
    - The 64-byte and 200-byte Cyrillic expectations (64, and at least 189) under `#if defined(__aarch64__)`, and on x86-64 when `want != scan::NO_KERNEL`. Otherwise `scan::valid_prefix` equals `portable::valid_prefix`.
    - A new `[[test]] void each_kernel_keeps_its_contract()`, x86-64 only. For each of the `TEXTS` texts of 64 bytes or more, `keeps_the_contract(s, scan::blocks_ssse3(s), "ssse3", t)` when the processor has SSSE3, and the same for `blocks_avx2` when it has AVX2.

    Check: `flock … cove test --filter scan_test` passes in debug and with `--release`.
4. **`lib/std/string/search/portable.cove`** (new). Write the license header, the memchr notice, the module comment, the imports (`std::libc::stddef { size_t }`, `std::libc::stdint`, `std::libc::string as cstring`, `std::types::vector { Vec16u8, Vec16i8, Vec2u64 }`), and `export { size_t };`. Add `static const uint8_t RANK[256]`, sixteen rows of sixteen, copied from `default_rank.rs` (the crate is in `~/.cargo/registry/src/*/memchr-2.8.3/`, which `bench/compare` already uses). Then add `rare_pair`, `static inline uint64_t lane_bits(Vec16i8 m)` moved from [lib/std/string.cove:62](lib/std/string.cove#L62) with its doc comment, `same_bytes` and `find_pair`. Check: `flock … cove check` of a scratch file that imports `std::string::search::portable` reports nothing.
5. **`lib/std/string/search.cove`** (new): the license header, a module comment in the form of `scan.cove`'s, and the two import and export lines.
6. **`lib/std/string/search.x86_64.cove`** (new): the license header, a module comment, the imports (`std::libc::stddef { size_t }`, `std::libc::stdint`, `std::string::search::portable`, `import c "immintrin.h" { __m256i };`), `export { size_t, portable::rare_pair };`, `enum Kernel`, `FLAGS_KERNEL` and `kernel_kind` as `## Internal Structure` says, `[[gnu::target("avx2")]] static size_t find_pair_avx2(…)`, and the exported `find_pair` switch.
7. **`lib/std/string.cove`.** Replace `import std::types::vector { Vec16u8, Vec16i8, Vec2u64 };` ([line 15](lib/std/string.cove#L15)) with `import std::string::search;`. Delete `lane_bits` and `find_by_vectors` (lines 58-108). Rewrite `find` ([line 162](lib/std/string.cove#L162)) and its doc comment (lines 158-161) as `## Internal Structure` shows. Check: `grep -n 'Vec16\|find_by_vectors\|lane_bits' lib/std/string.cove` finds nothing.
8. **`lib/std/hash/crc32.x86_64.cove`.** Replace lines 49-74 as `## Internal Structure` shows, renaming `FIXED_FOLD` to `FLAGS_FOLD`. Update the doc comments of `FLAGS_FOLD` and `fold_kind` and the header comment (lines 5-11) for the rule. In [tests/std/source/hash/crc32_test.cove:181-199](tests/std/source/hash/crc32_test.cove#L181), compute `flags` by the same `#if` chain and check `crc32::FLAGS_FOLD` against it in every build, replacing the `FIXED_FOLD` check at line 194. Compute `want`: `flags` under `#if (defined(__VPCLMULQDQ__) && defined(__AVX512F__)) || defined(COVE_STD_NO_RUNTIME_SIMD)`, else today's `widest`, and check `fold_kind()` against `want`. Keep the loop that runs every fold the processor has. Check: `grep -rn FIXED_FOLD lib tests` finds nothing, and `flock … cove test --filter crc32_test` passes with and without `--cflag -DCOVE_STD_NO_RUNTIME_SIMD`.
9. **`tests/run.sh`.** Add two entries to the x86-64 `wide` list ([line 190](tests/run.sh#L190)): `"|-DCOVE_STD_NO_RUNTIME_SIMD"` and `"$v2 pclmulqdq|-march=x86-64-v2 -mpclmul -DCOVE_STD_NO_RUNTIME_SIMD"`. An empty needs list checks nothing, so the first entry always runs. Extend the comment above the list (lines 176-183) to say that these two runs check the choices std makes with run-time selection off. Check: `bash -n tests/run.sh`.
10. **`tests/std/source/string/search_test.cove`** (new). Model it on `crc32_test`'s kernel test. Generate 200,000 random cases over the alphabet `"aab "`: haystack lengths 0 to 300, needle lengths 2 to 20, pairs from `portable::rare_pair`, and also arbitrary distinct pairs. Compare `portable::find_pair`, `search::find_pair` and, on x86-64 with AVX2, `search::find_pair_avx2` with a naive search. Add the `FLAGS_KERNEL` and `kernel_kind()` checks in the form of step 3's, with `avx2` alone. Add the rows of the `rare_pair` table. Check: `flock … cove test --filter search_test` passes.
11. **`tests/std/source/string_test.cove`.** Reword `HAYSTACK_MAX`'s comment ([line 20](tests/std/source/string_test.cove#L20)) to name the pair search's 64-start steps. Add `[[test]] void find_agrees_at_every_candidate_gap()`. It uses haystacks of 4,096 bytes of `'.'` with `'z'` at every multiple of `g`, for `g` in {1, 100, 511, 512, 513, 600, 1000, 5000}, and `"zebra"` written at offset 4,000, at 4,091 or nowhere. It compares `find` with `find_naively` ([line 214](tests/std/source/string_test.cove#L214)). Check: `flock … cove test --filter string_test` passes.
12. **`bench/compare/source/harness.cove`** and **`text_test.cove`.** In `harness.cove`, add `char mixed[TEXT_SIZE];` beside `ascii` ([line 93](bench/compare/source/harness.cove#L93)), with a doc comment. In `prepare` ([line 177](bench/compare/source/harness.cove#L177)), fill it as a copy of `ascii` with `0xC3 0xA9` (é) written at offset 1000 of every 1,024 bytes. In `text_test.cove`, add the benchmark `validates_64_kib_of_ascii_with_accents` (`compare_validate("validate 64 KiB ASCII, é every 1 KiB", harness::mixed)`) after line 121. Add `finds_tehn` (`compare_find("find \"tehn\" 64 KiB", "tehn")`) after line 145. Add `{ "ASCII with accents", harness::mixed, 1 }` to `validates_alike`'s cases ([line 154](bench/compare/source/text_test.cove#L154)). Add `"tehn"` (length 4, not found) to `finds_alike`'s needles ([line 188](bench/compare/source/text_test.cove#L188)) and extend its expectation, which tests `c < 2` today. Update the comments at lines 5-7 and 136. Check: `flock … cove test` in `bench/compare` (its same-answer tests) passes.
13. **Build and test everything.** Run `make`, then `make test`. Then run `make PROFILE=release bench-compare` alone under the lock, and paste its output into [docs/performance.md](docs/performance.md) whole, as earlier speed plans did.
14. **Documents.** Make every change in `## Documentation Impact`, with figures from step 13's run or from this plan's `## Addendum: Measurements`, each with its source and date as the documents give them.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `lib/std/text/utf8/scan.x86_64.cove` |
| Modify | `lib/std/text/utf8/scan/portable.cove` |
| Modify | `lib/std/string.cove` |
| Create | `lib/std/string/search.cove` |
| Create | `lib/std/string/search/portable.cove` |
| Create | `lib/std/string/search.x86_64.cove` |
| Modify | `lib/std/hash/crc32.x86_64.cove` |
| Modify | `tests/std/source/hash/crc32_test.cove` |
| Modify | `tests/run.sh` |
| Modify | `tests/std/source/text/utf8/scan_test.cove` |
| Create | `tests/std/source/string/search_test.cove` |
| Modify | `tests/std/source/string_test.cove` |
| Modify | `bench/compare/source/harness.cove` |
| Modify | `bench/compare/source/text_test.cove` |
| Modify | `docs/performance.md` |
| Modify | `docs/std/text.md` |
| Modify | `docs/std/string.md` |
| Modify | `docs/std/hash.md` |
| Modify | `docs/std/README.md` |
| Modify | `docs/build.md` |
| Modify | `docs/rationale.md` |
| Modify | `ROADMAP.md` |
| Modify | `.agents/ssot/simd-in-std.md` |
| Modify | `.agents/ssot/README.md` |
| Modify | `.agents/ssot/hashing.md` |
| Modify | `CLAUDE.md` |

---

## Expected Behaviour

All of these are unit-testable in `tests/std` unless marked.

**`portable::valid_prefix`:** the rows of the table in its decision. Every random text of `texts::make` keeps the contract (`keeps_the_contract`, already in `scan_test`).

**`scan::valid_prefix` on x86-64:**

- 64 KiB of ASCII → 65,536.
- 100 bytes of ASCII with `0xC3 0xA9` at offset 90 → 88. The SSE2 loop passes the first block. The 36 bytes left are too few for a block, so the portable words take over and stop at the word holding byte 90, which starts at 88.
- 64 bytes of Cyrillic → 64, and 200 bytes → at least 189, whenever `kernel_kind() != NO_KERNEL`.
- `(Str){}` → 0.
- `FLAGS_KERNEL` and `kernel_kind()` follow the table in `### Kernels are chosen at compile time where the flags decide, else at run time`. For example, with no flags and no macro, `kernel_kind()` is `KERNEL_AVX2` on a processor with AVX2, `KERNEL_SSSE3` on one with SSSE3 but not AVX2, and `NO_KERNEL` otherwise. With `-march=x86-64-v2 -DCOVE_STD_NO_RUNTIME_SIMD`, it is `KERNEL_SSSE3` on every processor.
- `blocks_avx2` and `blocks_ssse3` each keep the contract on every random text of 64 bytes or more, on a processor that has their instructions.

**`crc32`:** `FLAGS_FOLD` and `fold_kind()` follow the same table. With `-DCOVE_STD_NO_RUNTIME_SIMD` and no flags, `fold_kind()` is `NO_FOLD`; with `-march=x86-64-v2 -mpclmul` and the macro, `FOLD_128`. `update`'s results are unchanged in every build.

**`utf8::validate`:** every result of the existing `utf8_test` is unchanged. A 64 KiB ASCII text with é every 1,024 bytes is valid (`bench/compare`'s `validates_alike`).

**`search::rare_pair`:** the rows of the table in the `Str::find` decision.

**`search::find_pair`** (portable, AVX2 and the switch) agrees with a naive search on 200,000 random cases. Fixed cases, with `k` the needle's length:

| `text`, `len` | needle, `i1`, `i2` | Result |
| --- | --- | --- |
| `"abcabd"`, 6 | `"abd"`, 2, 0 | 3 |
| `"ab"`, 1 | `"ab"`, 1, 0 | `SIZE_MAX` (len < k) |
| `"ab"`, 0 | `"ab"`, 0, 1 | `SIZE_MAX` |
| 100 × `'a'`, then `"ab"` (102 bytes) | `"ab"`, 1, 0 | 100 (a match in the tail, after one 64-start step) |

**`Str::find`:**

- `("aaab").find("ab")` = 2.
- `("abc").find("")` = 0.
- `("ab").find("abc")` = `NOT_FOUND`.
- The 64 KiB `words` text and `"the zebra"`, `"zebra"` or `"tehn"` → `NOT_FOUND`. The 9 bytes of `words` at 30,000 → at most 30,000 (`finds_alike`).
- The `find_agrees_at_every_candidate_gap` haystacks give `find_naively`'s index for every gap: 4,000, 4,091 or `NOT_FOUND`. At a gap of 600, the search stays with `memchr` to the end. At 100 or 511, it switches to `find_pair` at the second rejected candidate. Which path runs is not visible, so the test checks only the index.

**Manual (step 13):** `make PROFILE=release bench-compare`'s table shows std at or faster than simdutf and `str::from_utf8` on the three validation rows at default flags, and at or faster than `memchr::memmem` on the three find rows. The std, std -O3 and std clang 22 columns of each validation row agree within about 5%.

---

## Verification

- `make` builds with clang-tidy clean.
- The size formula, run on each budget file in `lib/std` before and after the change; the sum of the differences is at most 210 plus the 16 rank rows:

    ```sh
    python3 -c 'import sys
    n = 0; c = False
    for l in open(sys.argv[1]):
        s = l.strip()
        if c: c = "*/" not in s; continue
        if s.startswith("/*"): c = "*/" not in s; continue
        if s and not s.startswith("//"): n += 1
    print(n)' lib/std/string/search/portable.cove
    ```

- `make test` passes. It runs `tests/std` in debug, with `--release`, with `--release --cflag -UNDEBUG`, under UBSan, with `-march=x86-64-v2`, with `-march=x86-64-v3 -mpclmul`, with `-march=x86-64-v4 -mvpclmulqdq`, and now with `-DCOVE_STD_NO_RUNTIME_SIMD` and with `-march=x86-64-v2 -mpclmul -DCOVE_STD_NO_RUNTIME_SIMD`, and for AArch64 and RISC-V 64 under QEMU. Each run covers the choices in the table of `### Test runs cover each choice`. `tests/project/test_vscode.sh` finds a doc comment on every new declaration that the default flags keep.
- `grep -rn 'find_by_vectors\|8-byte test for ASCII\|16 starts a step' docs/ lib/ ROADMAP.md` finds nothing. The `std-simd-pass-text` paragraph of `.agents/ssot/simd-in-std.md` keeps its wording, marked as replaced.
- `make docs` builds with `--strict`.
- `make PROFILE=release bench-compare` (step 13), with the manual expectations above.

---

## Documentation Impact

- **[docs/std/text.md:53](docs/std/text.md#L53):** `validate`'s cost: "64-byte blocks: on x86-64 SSE2 for ASCII and Keiser–Lemire with SSSE3 or AVX2, the widest the processor runs; on AArch64 Neon; elsewhere 8-byte words, 32 bytes a step, for ASCII; and the decoder for the rest". Rewrite [lines 73-79](docs/std/text.md#L73) to the new rule: run-time choice on x86-64, a constant with AVX2 flags, Neon on AArch64, and the portable words elsewhere.
- **[docs/std/string.md:68](docs/std/string.md#L68):** `find`'s cost: "`memchr` for the first byte, then for the rarest byte of a rarest pair, by memchr's ranks, while its candidates are far apart; then 64 starts a step on the pair, in AVX2 when the processor has it, else portable vectors; a word compare at each candidate; worst case `len * needle.len`". After the `Str` methods table, add a short paragraph in the form of `text.md`'s scan paragraph naming the leaf `std::string::search`, its `portable` submodule and its x86-64 target file.
- **[docs/build.md:813-848](docs/build.md#L813):** the Instruction sets section. Rewrite the first paragraph (lines 815-820) to state the rule: std uses the widest code the build's flags enable, and on x86-64 `utf8::validate`, `Str::find` and `crc32::update` ask the processor for wider code where the flags leave it open. After the table, add a paragraph on `COVE_STD_NO_RUNTIME_SIMD` with the `toml` example of its decision, saying that a program built with it runs the same code on every processor and that it has no effect on AArch64 and RISC-V 64. Rewrite the sentences on CRC-32's constant (lines 835-836 and 843-845) for `FLAGS_FOLD`. Replace the three UTF-8 rows (lines 825-827) with one row: "x86-64, any flags: SSE2 for ASCII, and Keiser–Lemire 32 or 16 bytes a lookup as the processor has AVX2 or SSSE3, in `utf8::validate`; AVX2 for `Str::find`'s pair search when the processor has it", with figures. Add a row: "x86-64 with flags that enable AVX2 (`-march=x86-64-v3` and later): both without asking". Add `std::string::search::portable` to the importable portables (line 846). In the sentence at line 847, `Str::find` stays, since its portable kernel still uses 16-byte vectors; add that on x86-64 its AVX2 kernel runs when the processor has it.
- **[docs/std/README.md:62-65](docs/std/README.md#L62):** the SIMD bullet states the rule, names the three run-time choices on x86-64, and links the macro's paragraph in Instruction sets.
- **[docs/std/hash.md:71](docs/std/hash.md#L71):** `crc32::update`'s cost: no test of the processor's features when the flags enable VPCLMULQDQ and AVX-512 or the build defines `COVE_STD_NO_RUNTIME_SIMD`, which runs the fold the flags enable.
- **[docs/rationale.md:1408](docs/rationale.md#L1408)** (the standard library's Why): replace the `utf8::validate` sentences (the 8-byte test and its accepted cost) and the `Str::find` sentence with the new design and its figures against simdutf, Rust and `memchr::memmem`. **[Line 1410](docs/rationale.md#L1410)** (Cost): `validate` below 64 bytes costs the portable words; a feature test per non-ASCII run on x86-64 unless the flags or the macro decide; CRC-32's `__cpu_indicator_init` sentence also names the macro; `find`'s ranking costs about 0.4 ns per needle byte, only after a first candidate fails; the 256-byte rank table. **[Lines 1441-1443](docs/rationale.md#L1441)** (Not chosen): rewrite the 16-byte ASCII test bullet against the new 32-byte steps, keep "Vectors alone for `Str::find`" (it still holds), and add a bullet for the SSE2 validator ([^no-sse2-validator]) and one for Two-Way unless the user chooses it. In the same Not chosen list, add a bullet for a profile key in place of the macro ([^macro-not-key]).
- **[docs/performance.md](docs/performance.md):** the new run (step 13). Rewrite the paragraph on code layout ([lines 241-244](docs/performance.md#L241)) from the new figures, noting that `str::from_utf8` keeps its own swing.
- **[CLAUDE.md:17](CLAUDE.md#L17):** in the description of `make test`, the x86-64 wider runs gain "once with `-DCOVE_STD_NO_RUNTIME_SIMD` and once with `-march=x86-64-v2 -mpclmul -DCOVE_STD_NO_RUNTIME_SIMD`", so that std's choices with run-time selection off run too.
- **[ROADMAP.md:63](ROADMAP.md#L63):** the "Speed without a plan yet" item becomes this plan's, then done when it is merged. **[Line 253](ROADMAP.md#L253):** the SIMD pass summary names this plan after the CRC-32, sort and map plans. **[Line 266](ROADMAP.md#L266):** replace "chosen at compile time, with no run-time CPU detection in tier 1, except CRC-32" with the user's rule of 2026-12-06 and the macro; update the sentence on target attributes.
- **[.agents/ssot/simd-in-std.md](.agents/ssot/simd-in-std.md):** the summary (line 3): compile time where the flags decide, run time otherwise on x86-64 (CRC-32, UTF-8 validation, `find`), off with `COVE_STD_NO_RUNTIME_SIMD`. A user-decision paragraph dated 2026-12-06 quoting the user's words verbatim and stating the rule and the macro. It replaces the compile-time-only rule of the 2026-11-26 paragraph (line 7) and the "rest keeps compile-time choice" sentence of the 2026-12-05 paragraph (line 11); mark both sentences "replaced 2026-12-06" rather than deleting them. Also add a plan-choices paragraph for this plan (the 64-byte ASCII steps, the inner loops, the first probe, the 512-byte rule, the leaf's pointer API, `same_bytes`, memchr's ranks under MIT); in the `std-simd-pass-text` paragraph (line 21), mark the replaced choices "replaced by plan `std-text-speed`". In the plan choices of `std-crc32-speed` (line 19), mark `FIXED_FOLD` and its single `#if` "replaced by plan `std-text-speed`". In the known gap at line 29, the regions checked only by reading become the branches the default flags drop: in `scan.x86_64.cove`, `search.x86_64.cove` and `crc32.x86_64.cove`, the other branches of the `FLAGS_…` chain and the constant branch of `kernel_kind` or `fold_kind`. Extend the gap at line 30 to say that a UTF-8 or search kernel the processor lacks is not tested on that machine.
- **[.agents/ssot/README.md:27](.agents/ssot/README.md#L27):** the SIMD line states the rule and the macro, and names the UTF-8 and search kernels beside CRC-32.
- **[.agents/ssot/hashing.md:3](.agents/ssot/hashing.md#L3):** CRC-32's run-time choice is off with `COVE_STD_NO_RUNTIME_SIMD`.

No spec, tour, `from-c.md` or README change: no language rule or public signature moves.

---

## Potential Challenges

- **An `inline` function cannot call a module static (spec 7.5).** `valid_prefix` calls only `blocks`, which is exported. `kernel_kind` is called only from `blocks` and `find_pair`, which are not inline.
- **A `[[gnu::target]]` helper inlined into a function without that target fails to compile.** Call `table`, `check32`, `load` and `check16` only from the `blocks_*` function of the same target.
- **`memcmp` inside a kernel loop makes the loop spill.** Use `same_bytes` there. `find` itself keeps `memcmp`, outside the kernels.
- **Doc comments in branches the default flags drop are checked only by reading.** `test_vscode.sh` sees only the default build's lines. Give every branch of each `FLAGS_…` chain its own doc comment, as `crc32.x86_64.cove` does today, and record the gap as `## Documentation Impact` says.
- **The macro must reach std's files.** `--cflag` and `[build]`'s `cflags` reach the `#if` lines of std's modules, as the `-march` runs already show, and a check with `cove run --cflag -DCOVE_STD_NO_RUNTIME_SIMD` on a file testing `#if defined(COVE_STD_NO_RUNTIME_SIMD)` printed the macro's branch. A profile's `cflags` replace the default ones, so keep `-O2` there.
- **Code layout can return.** If the std, std -O3 and std clang 22 columns of a validation row differ by more than about 5% in step 13, look for a loop that does one word per iteration on a hot path.
- **Noisy runs on WSL2.** A ratio near 1 can flip between runs. Report the run as printed, and say so in the commentary rather than re-running until a figure looks better.

---

## Critical Files

- [lib/std/hash/crc32.x86_64.cove](lib/std/hash/crc32.x86_64.cove): the run-time choice precedent, changed by step 8 (`enum Fold`, `FIXED_FOLD`, `fold_kind`, `[[gnu::target]]`, the `update` switch at [line 269](lib/std/hash/crc32.x86_64.cove#L269)).
- [tests/std/source/hash/crc32_test.cove:181-215](tests/std/source/hash/crc32_test.cove#L181): the kernel-choice test precedent.
- [tests/run.sh:176-208](tests/run.sh#L176): the wider runs of `tests/std`.
- [lib/std/text/utf8/scan.x86_64.cove](lib/std/text/utf8/scan.x86_64.cove), [lib/std/text/utf8/scan/portable.cove](lib/std/text/utf8/scan/portable.cove), [lib/std/text/utf8/scan.cove](lib/std/text/utf8/scan.cove): the leaf being changed, and the model for the new one.
- [lib/std/text/utf8.cove:78](lib/std/text/utf8.cove#L78): `validate`, the caller of `valid_prefix`, unchanged.
- [lib/std/string.cove:110-200](lib/std/string.cove#L110): `impl Str`, `find_byte` and `find`.
- [tests/std/source/text/utf8/scan_test.cove](tests/std/source/text/utf8/scan_test.cove), [tests/std/source/string_test.cove:175-301](tests/std/source/string_test.cove#L175).
- [bench/compare/source/text_test.cove](bench/compare/source/text_test.cove), [bench/compare/source/harness.cove](bench/compare/source/harness.cove).
- `~/.cargo/registry/src/*/memchr-2.8.3/src/arch/all/packedpair/default_rank.rs` and `pair.rs`: the ranks and `Pair::with_ranker`.
- [.agents/ssot/simd-in-std.md](.agents/ssot/simd-in-std.md), [.agents/ssot/target-files.md](.agents/ssot/target-files.md).

---

## Non-Goals

- **`utf8::count` with AVX2.** It takes 762 ns on 64 KiB of Cyrillic against simdutf's 411 (0.54 times as fast). Plan `std-utf8-count-speed`, which builds on this one, closes that gap.[^count-gap]
- **AVX-512 kernels.** AVX2 already matches or beats every contender on the measured rows.
- **Run-time detection on AArch64.** It waits for real Arm hardware (user decision, 2026-12-05). AArch64 and RISC-V 64 are tested under QEMU for correctness only.
- **A `search.aarch64.cove`.** The portable kernel's vectors compile to Neon there, and without hardware nothing can be measured.
- **Two-Way** (`## Question for the User`) and **reverse search** (`rfind`): neither was asked for, and neither changes a measured row.
- **An SSE2 Keiser–Lemire validator** ([^no-sse2-validator]).

---

## Addendum: Measurements

These were measured on 2026-12-06 on a Ryzen 9 7900 (Zen 4) under WSL2. All figures are ns per operation, `std::bench` medians, from the release profile of a trimmed copy of `bench/compare` with the prototype std (`COVE_HOME`), against the same contender archives. "Main" is std at commit 3ed15251. Ratios are the contender's time divided by std's, so above 1 means std is faster. Where a run repeated a row, the range is shown.

**UTF-8 validation, default flags** (x86-64-v3 in brackets where measured):

| Text | Main | Prototype | simdutf | `str::from_utf8` |
| --- | --- | --- | --- | --- |
| 64 KiB ASCII | 1,614–3,270 | 530 [466] | 585 [595] | 847 (swings 820–1,640) |
| 64 KiB Cyrillic | 32,600 | 2,730–3,300 | 3,370–4,060 (1.21–1.24) | ~26,000 |
| 64 KiB ASCII, é every 1 KiB | 1,960–1,981 | 508–511 | 762–769 (1.49) | 1,225–1,923 |
| 64 KiB English prose | — | 521–548 | 582–603 | 834–864 |
| 64 KiB of `lib/std` source | 2,004–3,108 | 540–552 [529–535] | 710–737 (1.30–1.35) | 1,206–1,226 |
| 64 KiB of Cyrillic words, 9.5% ASCII | 30,000–36,500 | 2,726–3,302 | 3,376–4,072 | 23,150 |
| 100 bytes of source | 4.4–7.5 | 3.6 | 5.0 | 4.0–4.2 |
| 200 bytes | — | 4.0–4.2 | 5.9–6.3 | 6.1 |
| 24 bytes ASCII | — | 3.0–3.4 | 4.0 | 4.5 |

The prototype's ASCII figure stays at 521–533 ns at `-O2`, at `-O3` and with clang 22. Earlier variants, on 64 KiB ASCII and Cyrillic, show what each part contributes:

| Variant | ASCII | Cyrillic |
| --- | --- | --- |
| SSE2 ASCII blocks, out of line, no kernel | 607 | ~32,000 |
| AVX2 kernel alone | 720 | 3,050–3,490 |
| SSSE3 kernel alone | 820 | 5,330 |
| Portable 32-byte steps alone | 919–951, steady | — |
| The old 8-byte loop | 1,622–3,244 | — |
| Before the kernels' inner ASCII loop, `lib/std` source | 752 (0.93 times simdutf's speed) | — |

**`Str::find`, default flags**, in the 64 KiB `words` text unless noted:

| Needle | Main | Prototype | `memchr::memmem` | `memmem` | `string_view::find` |
| --- | --- | --- | --- | --- | --- |
| "the zebra" | 5,582–5,813 | 415–428 | 815–831 (1.94–1.97) | 6,000 | 62,000–67,700 |
| "zebra" | 403–416 | 412–418 | 812–827 (1.97) | 7,000 | 410–418 (1.0) |
| "tehn" (frequent rare bytes) | 8,401–9,057 | 618–718 [818] | 810–869 (1.16–1.39) | 9,321 | 65,003 |
| "zebra", `z` every 100 / 300 / 1,000 bytes | — | 686–750 | 810–855 (1.11–1.23) | — | — |
| "the GNU zebra", English | 2,733 | 470–503 | 811–820 (1.7) | — | — |
| last 16 bytes of English (found) | 2,229 | 583–613 | 673–725 (1.15–1.24) | — | — |
| 41-byte needle, absent, English | 2,795–2,924 | 480–507 | 918–934 (1.9) | — | — |
| ", and the s", English | 297–300 | 84–87 | 118–121 (1.4) | — | — |
| "zebra" in 64 bytes | 3.4 | 3.6–3.7 | 25 | 18 | 2.4 (0.66) |
| "ab" in 16 bytes | 3.0 | 3.2–3.5 | — | — | 2.2 |

Rust's `str::find` took 24,600 ns on "the zebra" and 16,490 on "tehn". With the portable kernel instead of AVX2, "tehn" took about 1,190 ns (0.68 times `memchr::memmem`'s speed). The x86-64-v3 run of "tehn" was noisy and showed parity.

---

## Notes

[^runtime-why]: No `-march=x86-64-vN` level below v3 enables AVX2, and the default level enables neither SSSE3 nor AVX2. So the flags cannot decide for a default build, and the user's rule allows run-time selection there. Without it, a default build validates Cyrillic with the decoder, 32,600 ns against 2,730 to 3,300 with the AVX2 kernel, and searches "tehn" with the portable kernel, about 1,190 ns against 618 to 718. Each run-time choice costs a few loads and tests per call: per non-ASCII block run in `validate`, per `find_pair` call and per `update` of 16 bytes or more. Keeping every kernel compiled in every build, rather than only those the flags allow, keeps one `switch` per leaf and no `#if` around functions, at the cost of code a build with the macro never runs, which the linker keeps unless link-time optimization drops it.

[^macro-not-key]: std's target files already choose by `#if` on the compiler's macros (`__AVX2__`, `__PCLMUL__`), and a build's `cflags` reach both the C compiler and the `#if` lines libclang decides, as the `-march` runs of `tests/run.sh` show. A `-D` therefore needs no compiler change. A profile key would add driver code, a line in `cove.project`'s documentation and a test, only to pass the same `-D` on. The name follows the `COVE_` prefix of Cove's environment variables (`COVE_PATH`, `COVE_HOME`) and says what it turns off.

[^layout]: The old portable loop was a 20-byte loop handling one 8-byte word per iteration. Disassembly showed the same code at two addresses: at `0x16250` it ran one iteration per cycle, and at `0x16bb0`, where it crossed a 64-byte line, two cycles per iteration. That is Zen 4's loop handling, not anything in Cove. Rust's own `from_utf8` swings the same way, between 820 and 1,640 ns, across builds. A loop that does 64 bytes of work per iteration is limited by its loads, not by fetching its code, and it measured 521 to 533 ns at `-O2`, at `-O3` and with clang 22. Attempts to force loop alignment from the build (`-mllvm -align-loops=64`, linker plugin options) failed or did not align the loop, so the fix belongs in the code.

[^no-sse2-validator]: SSE2 has no byte shuffle (`pshufb` is SSSE3), which Keiser–Lemire's lookups need. simdutf has no SSE2 kernel either. Its oldest x86 kernel is Westmere, SSE4.2. With run-time choice, only processors from before 2006 would run such a kernel, and the SSE2 ASCII blocks already serve them for ASCII. On those processors, `utf8::validate`'s decoder calls `valid_prefix` at each ASCII byte of mixed text, and that call now tests the processor's features. The cost was estimated at up to half again as slow on non-ASCII text, which is acceptable for hardware that old. The estimate could not be measured on the test machine, so the documents say "estimated".

[^portable-32]: Portable 32-byte steps measured 919 to 951 ns on 64 KiB of ASCII in every build, against 1,622 to 3,244 for the 8-byte loop. The overlapping last word lets a text of any length from 8 bytes up be known valid whole. The decoder then does nothing after it, which helps short texts most: 24 bytes of ASCII took 3.0 to 3.4 ns against simdutf's 4.0.

[^first-last-probe]: `rare_pair` costs about 0.4 to 0.5 ns per needle byte, a large share of a short search: "zebra" in 64 bytes takes 3.6 to 3.7 ns with the probe, against 3.4 on main. memchr ranks once, when its `Finder` is built, but `Str::find` has no finder object to keep it in. The first and last bytes catch a match at the first candidate, and a first byte that never occurs, both before any ranking.

[^gap-512]: `memchr` restarting at a candidate cost about 4.6 ns per candidate. Measured on 64 KiB with a candidate every `g` bytes, the AVX2 pair kernel overtook `memchr` between gaps of 600 and 700 bytes, and the portable kernel near 250 to 300. Comparing the candidate's index with 512 times the number of misses tests the average gap since the search began, so one early close pair does not hand a long run of rare candidates to the kernel. A single threshold serves both kernels. The portable kernel's lower crossover applies only on processors without AVX2, where gaps between about 300 and 512 bytes stay with `memchr` a little longer than they would ideally.

[^same-bytes]: With `memcmp` called at each candidate, the AVX2 kernel took 1,180 to 2,250 ns on "tehn". A call into libc clobbers every vector register, because the x86-64 calling convention keeps none of them across calls, so the loop's broadcasts and masks were stored and reloaded around it. An inline compare, a loop limit computed once, `__builtin_expect` on the rare branch and `_mm256_testz_si256` on the OR of both halves' masks brought it to 618 to 718.

[^two-way]: memchr's `memmem` uses Two-Way for needles above 32 bytes, and when its prefilter stops paying. That bounds the worst case to linear time. The rows the user asked about are all prefilter cases, and Cove's pair kernel already beats `memchr::memmem` on them. Two-Way is about 150 lines on its own (memchr's `twoway.rs` without its tests), most of the budget again, for inputs no measured row has.

[^prev-ascii]: Keiser–Lemire's tables give the same answer for every ASCII predecessor. `FIRST_HIGH[0..7]` are all `TOO_LONG`, and every `FIRST_LOW` entry holds the `CARRY` bits, so the low nibble of an ASCII byte changes nothing. That is also why starting a kernel with `prev` zero after ASCII blocks is exact. Both were checked on 100,000 random texts against the reference in the prototype's tests.

[^kernel-measure]: A random test of 200,000 cases over the alphabet `"aab "`, which makes pairs match often, compared the portable kernel, the AVX2 kernel and the switch with a naive search. It passed in debug and in a release build with x86-64-v3 flags. The kernels' tests for `blocks_avx2` and `blocks_ssse3` on 100,000 texts passed in the same builds.

[^bench-rows]: The existing rows have no text that mixes ASCII runs with occasional non-ASCII bytes, which is where the kernels' inner ASCII loops matter. They have no needle whose rare bytes are frequent either, which is where the pair kernel matters. Measured with the prototype: the mixed text took 511 ns against simdutf's 762 and Rust's 1,923, against 1,981 on main. "tehn" took 710 ns against `memchr::memmem`'s 869, against 8,846 on main.

[^count-gap]: `utf8::count` takes 16 bytes a step in portable vectors. simdutf counts with AVX2 or AVX-512, chosen at run time. Plan `std-utf8-count-speed` adds an AVX2 `count` kernel to the same leaf, chosen by this plan's `kernel_kind`.

---

## Implementation Notes

- **The x86-64 kernel checks live inside tests every target runs.** The plan called for a new x86-64-only `[[test]] each_kernel_keeps_its_contract` in `scan_test`, and `search_test` was to check `FLAGS_KERNEL` and `kernel_kind()` in a test of their own. `tests/run.sh` requires every run of `tests/std`, the AArch64 and RISC-V 64 runs included, to run as many tests as the host's debug run, so a test that exists on x86-64 only would fail the cross runs. The kernels' contract checks therefore run in `each_valid_prefix_keeps_its_contract`'s loop under `#if defined(__x86_64__)`, on every text of 64 bytes or more, and the search kernel's choice is checked at the end of `find_pair_agrees_with_a_naive_search`, as `crc32_test` checks its folds inside `update_agrees_with_the_portable_one`.
- **The AVX2 search kernel is written in vector types, not immintrin.h's intrinsics.** The plan's step 6 imports `immintrin.h` in `search.x86_64.cove`. Since `std::string` imports the leaf, every program that imports `std::string` then had libclang read `immintrin.h`: `cove check` of a file importing only `std::string` went from 0.29 s to 4.6 s with the release cove, and to 10 s with the debug one, which made `tests/project/test_cove_test.sh`'s `timeout 6` builds fail. AVX2's builtins are not declared to Cove without the header (`'__builtin_ia32_pmovmskb256' is not declared`), so `find_pair_avx2` uses `Vec32u8` and `Vec32i8` under `[[gnu::target("avx2")]]`, whose lane equality clang compiles to `vpcmpeqb` with memory operands and whose `!= 0` test to `vptest`, the intrinsics' hot loop; the candidate mask, built only on the rare branch, comes from `lane_bits64`, portable's multiply per 8 lanes, forced inline with `[[inline]]` so the loop's vectors stay in registers. The check is back to 0.27 s. `scan.x86_64.cove` and `crc32.x86_64.cove` keep `immintrin.h`, as before, since `std::text::utf8` and `std::hash::crc32` already read it.
- **`rare_pair` reads the first 255 bytes of a needle, not 256.** The plan says it follows memchr 2.8.3's `Pair::with_ranker` and reads at most the first 256 bytes; `with_ranker` takes `u8::MAX` bytes, 255, since its pair keeps positions in a byte. The code follows memchr, as `RANKED_BYTES`. No needle of the tests or benchmarks is that long, so no result differs.
- **Step 13 adds only this plan's rows to `docs/performance.md`.** The user decided on 2026-12-06 that each plan adds only its own rows and that one full refresh runs at the end of the stack, so the run's two new rows (both flag sets) are added, the figures this plan quotes are checked against the whole run, and the other rows stay as they were.
- **`scan_test` also checks two rows of `## Expected Behaviour`** that the plan's steps did not list: 100 bytes of ASCII with é at offset 90 give 88, and 64 KiB of ASCII gives 65,536, both on x86-64.
- **The figures this plan quotes hold in the run of 2026-12-07** (commit 61e15857, both flag sets): std validated 64 KiB of ASCII in 498 to 516 ns, ASCII with an é every 1 KiB in 486 to 525, and Cyrillic in 2,668 to 3,153, at or below simdutf, `str::from_utf8` and Zig on every validation row; it found "the zebra" in 386 to 414 ns, "zebra" in 381 to 403 and "tehn" in 548 to 595, at or faster than `memchr::memmem` (787 to 821 ns) on every search row. "tehn" is faster than the prototype's 618 to 718 with the vector-type kernel. The std, std -O3 and std clang 22 columns agree within 4% on ASCII, within 6% on the accented text, and within 4% on Cyrillic in the rows against Rust and Zig; the default-flags Cyrillic row against simdutf spreads 2,668 to 3,153 ns, within its ±7 to 10% noise.
- **The audit's fixes, and the invariant each keeps.**
    - The code stays within the budget, 210 lines plus the 16 rows of `RANK`, by the plan's count: `lane_bits64` had taken it to 230, and `find_pair` now picks its kernel by one `?:` and `find_pair_avx2` computes its loop limit in the `for`, which clang still keeps in a register.
    - A document that gives `validate`'s or `find`'s cost says what run-time choice adds on x86-64: a test of the processor's features per kernel call, and libgcc's `__cpu_indicator_init` in every program that imports `std::string` or `std::text::utf8`, unless the flags enable AVX2 or the build defines `COVE_STD_NO_RUNTIME_SIMD`.
    - A document that says what the decoder sees says what it sees without a kernel, and `docs/build.md` says what the macro costs at the default flags, about ten times as slow `validate` on Cyrillic text.
    - `scan_test` pins each kernel's progress, not only its contract: 192 bytes of ASCII, 64 of Cyrillic and 128 of ASCII must be known valid but for a last sequence, so a kernel that stopped after its ASCII skip fails.
    - In the second round, the rationale's sentence was turned the right way, so the program holds `__cpu_indicator_init` unless the flags enable AVX2 or the macro is defined, and `validate`'s and `find`'s cost cells say the features are read once at startup, as `crc32::update`'s cell does; `find`'s comment on 512 gives the two crossovers it lies between.
    - Comments in std cite no plan path, and `validate`'s comment points to `docs/std/text.md` rather than restating the leaf's answer.
