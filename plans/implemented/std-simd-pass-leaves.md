# SIMD pass 1: map groups, CRC-32 and the wider test runs — Implementation Plan

## Overview

The first of two plans for the SIMD pass over tier 1 ([ROADMAP.md:184](ROADMAP.md#L184), item 3 of the recommended order). It gives the two leaves that already exist as seams, [std::map::group](lib/std/map/group.cove#L1) and [std::hash::crc32](lib/std/hash/crc32.cove#L1), the layout the user decided on 2026-11-26 ([.agents/ssot/simd-in-std.md](.agents/ssot/simd-in-std.md)): a `portable` submodule that the architecture-neutral file passes on, and target files for x86-64 and AArch64 with the same names and signatures. It also adds the test runs that compile the target files' `#ifdef` branches, the Arm CI job, the reference section on `-march` flags, and the records of what the measurements decided for every candidate of the pass. The second plan, `std-simd-pass-text`, does `std::text` and `Str::find` on top of this one.

Every choice here comes from measurements on the one machine available: an AMD Ryzen 9 7900 (Zen 4) under WSL2 (Linux 6.18), clang 20.1.2, main's release `cove` with the standard library of the stack tip `c8585690`, the release profile (`-O2`, LTO), `cove test --bench`. The numbers are in [Addendum: Measurements](#addendum-measurements). The AArch64 files are planned without measurement, as the user decided; their code was checked to pass Cove's checker and clang's `--target=aarch64-linux-gnu` compile.

**User decisions of 2026-12-05**, taken on this plan's measurements and recorded in `.agents/ssot/simd-in-std.md` (and point 3 in `maps.md`) by step 13, each with its date:

1. The `#ifdef` rule extends from `__AVX2__` to `__PCLMUL__` and `__SSSE3__`; CRC-32 folding needs `-mpclmul`, `-march=haswell` or `-march=native`, which `docs/build.md` documents (Decision 4).
2. `validate` keeps the portable 8-byte ASCII fast path, though non-ASCII text is 10 to 28% slower on default x86-64 builds (plan 2, Decision 5).
3. The smallest map doubles to 16 slots on x86-64 (Decision 2).
4. The Arm CI job and the x86-64-v2 and v3 std runs are verified once the user pushes (Decisions 5 and 6).
5. Sorting networks in `small_sort` are deferred (Decision 7).

**Budget (hard):** 150 lines of code (non-blank lines that are not only a comment, brace-only lines included) in `lib/std`, `tests/run.sh` and `.github/workflows/ci.yml`; 300 lines in all with doc comments and blank lines. Moved files (`group.cove` and `crc32.cove` into their `portable` submodules) count only for the lines that change. Tests under `tests/std/` and the documents are outside the budget. The estimate: `group.cove` and `crc32.cove` 4, `group.x86_64.cove` 24, `group.aarch64.cove` 26, `crc32.x86_64.cove` 42, `crc32.aarch64.cove` 20, `tests/run.sh` 14, `ci.yml` 8: 138.

---

## Architecture Decisions

### 1. Each leaf is a re-export of its `portable` submodule plus target files

The precedent for passing on a whole module is [lib/std/types.cove:7-12](lib/std/types.cove#L7) (`import std::types::vector;` then `export std::types::vector;`). Each leaf follows it:

| File | Module | Holds |
| --- | --- | --- |
| `lib/std/map/group.cove` | `std::map::group` everywhere but x86-64 and AArch64 | `import std::map::group::portable;` and `export std::map::group::portable;` |
| `lib/std/map/group/portable.cove` | `std::map::group::portable` | today's `group.cove`, moved, its header comment updated |
| `lib/std/map/group.x86_64.cove` | `std::map::group` on x86-64 | SSE2, 16 slots per group |
| `lib/std/map/group.aarch64.cove` | `std::map::group` on AArch64 | Neon, 8 slots per group |
| `lib/std/hash/crc32.cove` | `std::hash::crc32` everywhere but x86-64 and AArch64 | `import std::hash::crc32::portable;` and `export std::hash::crc32::portable;` |
| `lib/std/hash/crc32/portable.cove` | `std::hash::crc32::portable` | today's `crc32.cove`, moved |
| `lib/std/hash/crc32.x86_64.cove` | `std::hash::crc32` on x86-64 | carry-less multiply folding under `#ifdef __PCLMUL__`, else the portable code |
| `lib/std/hash/crc32.aarch64.cove` | `std::hash::crc32` on AArch64 | the CRC32 instructions under `#ifdef __ARM_FEATURE_CRC32`, else the portable code |

`std::map`, `std::set` and every user keep their imports. A program may import `group::portable` or `crc32::portable` directly to get the portable code on any target.[^reexport-checked]

### 2. The x86-64 group is SSE2, 16 slots wide; the portable group stays 8-wide SWAR

`group.x86_64.cove` loads 16 control bytes with `_mm_loadu_si128` and matches with `_mm_cmpeq_epi8` and `_mm_movemask_epi8`, one bit per slot, so `lowest` is `__builtin_ctzll(mask)` with no division. It has no false positives, which the contract of `match` allows but does not need.

The portable group stays the SWAR group of today: a 16-byte group in portable vector types measured slower than SWAR at every size, because vector types have no movemask.[^group-measured] This settles the conflict between [maps.md](.agents/ssot/maps.md) ("an 8-wide SWAR group replaced later") and [simd-in-std.md](.agents/ssot/simd-in-std.md) ("portable code in 16-byte vectors"): portable code uses 16-byte vectors where they measure faster, and the group's portable file keeps SWAR because they do not. Both files record it. The user decided on 2026-12-05 that the smallest map doubles to 16 slots on x86-64, which a 16-wide group means: a table is at least one group.

| Keys | SWAR 8 | SSE2 16 | Portable vectors 16 |
| --- | --- | --- | --- |
| 1,000 `uint64_t`, hits | 2.45 ns | 2.07 ns (0.85x) | 2.64 ns (1.06x) |
| 1,000 `uint64_t`, misses | 2.01 ns | 1.62 ns (0.81x) | 2.85 ns (1.41x) |
| 10,000 identifiers (`Str`), hits | 6.11 ns | 6.02 ns (0.99x) | 6.56 ns (1.05x) |

### 3. The AArch64 group is Neon, 8 slots wide, as Abseil's

`group.aarch64.cove` follows Abseil's `GroupAArch64Impl`: a `uint8x8_t` loaded with `vld1_u8`, compared with `vceq_u8`, and read back as a `uint64_t` with bit 7 of each byte kept, so `lowest` is `__builtin_ctzll(mask) / 8` as in the portable file. It has no false positives either. It is unmeasured, by the user's decision; Abseil and hashbrown both chose this group for AArch64.[^neon-group]

### 4. CRC-32 folds with carry-less multiply when the flags enable it

`crc32.x86_64.cove`'s `update` folds 64 bytes per step with `_mm_clmulepi64_si128` inside `#ifdef __PCLMUL__`, then hands the folded 16 bytes and the tail to `portable::update`. Without `__PCLMUL__` it is one call of `portable::update`. It measured 2.2 times as fast at 64 bytes and 7.2 times at 4 KiB.[^crc-measured]

`__PCLMUL__` is in none of the x86-64 levels: `-march=x86-64-v3` does not define it, `-march=haswell`, `-march=native` and `-mpclmul` do. `docs/build.md` says so. The user decided on 2026-12-05 that the `#ifdef __AVX2__` rule extends to `__PCLMUL__` and `__SSSE3__`, and that CRC-32 folding needs one of those flags, documented in `docs/build.md`.[^pclmul-macro]

`crc32.aarch64.cove`'s `update` uses `__crc32d` and `__crc32b` from `arm_acle.h` inside `#ifdef __ARM_FEATURE_CRC32`, which `-march=armv8-a+crc` and every Armv8.1 or later `-march` define; the zlib polynomial is the one those instructions compute. Without the macro it calls `portable::update`. Unmeasured.

### 5. The target files' branches are tested by one more std run per architecture

`tests/run.sh` runs `tests/std` once more, as `--release --cflag -UNDEBUG` with the host architecture's wider flags, when `/proc/cpuinfo` shows the processor has them, and prints a `SKIP` line otherwise, after the simdutf precedent ([tests/run.sh:61](tests/run.sh#L61), `report_skip`):

| `uname -m` | Flags | Needs in `/proc/cpuinfo` | Branches it compiles |
| --- | --- | --- | --- |
| `x86_64` | `-march=x86-64-v3 -mpclmul` | `avx2`, `pclmulqdq` | `__AVX2__`, `__SSSE3__`, `__PCLMUL__` |
| `aarch64` | `-march=armv8-a+crc` | `crc32` | `__ARM_FEATURE_CRC32` |

The run must run as many tests as the debug run and skip none, like the `-UNDEBUG` run. The user decided on 2026-12-05 that this run's x86-64-v3 row (and plan 2's v2 row) is verified once pushed, with the Arm CI job. The list is an array, so plan 2 adds a `-march=x86-64-v2` row for its SSSE3-only branch.

### 6. CI runs the test stage on x86-64 and on Arm

The `test` job of [.github/workflows/ci.yml:15](.github/workflows/ci.yml#L15) gets a matrix over `ubuntu-latest` and `ubuntu-24.04-arm`, each with its own build cache scope; the `publish` job reads the x86-64 scope. The Dockerfile needs no change: every package it installs exists for arm64.[^arm-ci] The job is verified once the user pushes the branch (user decision, 2026-12-05).

### 7. Sorting networks are deferred, with the numbers

The user decided on 2026-12-05 to defer them. `std::sort` keeps its insertion `small_sort`. A fixed 16-element network ran 1.8 to 2.2 times as fast as insertion on arithmetic keys, but a small sort for every length from 2 to 20 (networks on the halves, insertion, a bidirectional merge) gave mixed results: 15% faster at 20 `uint32_t`, 6% slower at 12, 13% slower on 12 `Str`, 2% faster on 1,000 `uint32_t` and 24% faster on 100,000, 3% slower on 100,000 `Str`. A vector sort needs the element type, which needs specialisation (spec 8 defers it, [sorting.md](.agents/ssot/sorting.md) Known gaps). [sorting.md](.agents/ssot/sorting.md) and ROADMAP record the deferral and these numbers.[^sort-measured]

### 8. `std::mem`'s alignment is already settled

ROADMAP asks that alignment above `malloc`'s be settled first. It is: [lib/std/mem.cove:43](lib/std/mem.cove#L43) takes `aligned_alloc` above `alignof(max_align_t)`, from `plans/implemented/allocator-alignment.md`. No 32-byte vector type is stored in a container by this pass anyway. ROADMAP's sentence is reworded to say it was settled.

---

## Public API

No name changes. Per-architecture values:

```cove
// std::map::group, as each file defines it
enum : size_t { WIDTH = 8 };     // group.cove (portable) and group.aarch64.cove
enum : size_t { WIDTH = 16 };    // group.x86_64.cove

// std::map::group::portable: today's std::map::group, unchanged
// std::hash::crc32::portable: today's std::hash::crc32, unchanged
uint32_t update(uint32_t crc, const void *data, size_t size);    // every crc32 file
```

`group::Group`'s private field is a `uint64_t` (portable), an `__m128i` (x86-64) or a `uint8x8_t` (AArch64).

---

## Implementation

`lib/std/map/group.x86_64.cove`, after the license header and a module comment in the portable file's style:

```cove
import std::libc::stddef { size_t };
import std::libc::stdint;
import c "emmintrin.h" { __m128i };
// Importers get size_t, uint8_t and uint64_t, the types of the API.
export { size_t, stdint::uint8_t, stdint::uint64_t };

enum : size_t {
    WIDTH = 16,    // slots per group: the control bytes of one SSE2 register
};

enum : uint8_t {
    EMPTY = 0x80,      // as in std::map::group::portable
    DELETED = 0xFE,    // as in std::map::group::portable
};

struct Group {
    __m128i _bytes;    // slot i's control byte in byte i
}

inline Group load(const uint8_t *ctrl) { return (Group){ _mm_loadu_si128((const __m128i *)(const void *)ctrl) }; }

inline uint64_t match(Group g, uint8_t tag) {
    return (uint32_t)_mm_movemask_epi8(_mm_cmpeq_epi8(g._bytes, _mm_set1_epi8((char)tag)));
}

inline uint64_t match_empty(Group g) { /* match(g, EMPTY)'s body with EMPTY */ }

inline uint64_t match_free(Group g) { return (uint32_t)_mm_movemask_epi8(g._bytes); }    // bit 7: EMPTY and DELETED

inline size_t lowest(uint64_t mask) { return (size_t)__builtin_ctzll(mask); }
```

`lib/std/map/group.aarch64.cove` (checked with `cove emit --cflag --target=aarch64-linux-gnu --cflag -ffreestanding` and clang's compile of its C):

```cove
import c "arm_neon.h";

enum : size_t { WIDTH = 8 };                           // one uint8x8_t of control bytes
enum : uint64_t { HIGH_BITS = 0x8080808080808080 };    // the file's own, not part of the leaf's API

struct Group {
    uint8x8_t _bytes;    // slot i's control byte in lane i
}

inline Group load(const uint8_t *ctrl) { return (Group){ vld1_u8(ctrl) }; }

/** Bit 7 of each byte of `v`, lane i in bits 8i to 8i + 7. */
inline uint64_t high_bits(uint8x8_t v) { return vget_lane_u64(vreinterpret_u64_u8(v), 0) & HIGH_BITS; }

inline uint64_t match(Group g, uint8_t tag) { return high_bits(vceq_u8(g._bytes, vdup_n_u8(tag))); }
inline uint64_t match_empty(Group g) { return high_bits(vceq_u8(g._bytes, vdup_n_u8(EMPTY))); }
inline uint64_t match_free(Group g) { return high_bits(g._bytes); }
inline size_t lowest(uint64_t mask) { return (size_t)__builtin_ctzll(mask) / 8; }    // 8: a slot's mark is a bit of its byte
```

`lib/std/hash/crc32.x86_64.cove`'s `update`, the prototype that passed the comparison test against slice-by-8 for every length from 0 to 999 and for 1 MiB:

```cove
import std::hash::crc32::portable;
import c "immintrin.h" { __m128i };

/** `a`'s two halves carried 128 bits forward by `k`'s constants (low half by lane 0, high by lane 1), xored into `b`. */
static inline __m128i fold(__m128i a, __m128i b, __m128i k) {
    return _mm_xor_si128(_mm_xor_si128(_mm_clmulepi64_si128(a, k, 0x00), _mm_clmulepi64_si128(a, k, 0x11)), b);
}

uint32_t update(uint32_t crc, const void *data, size_t size) {
#ifdef __PCLMUL__
    if (size >= 64) {
        // Four 16-byte lanes, the first xored with the running value; each step folds 64 bytes ahead.
        // x0..x3 = the first 64 bytes, x0 ^= _mm_cvtsi32_si128((int)~crc); p += 64; size -= 64;
        // while size >= 64: xk = fold(xk, next 16 bytes of the 64, K64) for k = 0..3
        // x0 = fold(x0, x1, K16); x0 = fold(x0, x2, K16); x0 = fold(x0, x3, K16);
        // while size >= 16: x0 = fold(x0, next 16 bytes, K16)
        // The folded 16 bytes stand for all the data so far with a zero state, so the table goes on from them:
        // store x0 to unsigned char block[16]; crc = portable::update(~(uint32_t)0, block, 16);
        // then fall through to the tail with that crc.
    }
#endif
    return portable::update(crc, data, size);    // the tail, or all of it
}
```

With `K64 = _mm_set_epi64x(0x1c6e41596, 0x154442bd4)` and `K16 = _mm_set_epi64x(0x0ccaa009e, 0x1751997d0)`, Linux's `crc32-pclmul` constants for the reflected polynomial `0xEDB88320`. The trick that hands over to the table: `portable::update(~0, block, 16)` computes the raw CRC of the block from a zero state and returns its complement, which is the form `update` takes as `crc`.[^handover]

`lib/std/hash/crc32.aarch64.cove`'s `update` (checked like the Neon group):

```cove
import c "arm_acle.h";

uint32_t update(uint32_t crc, const void *data, size_t size) {
#ifdef __ARM_FEATURE_CRC32
    const unsigned char *p = data;
    crc = ~crc;

    for (; size >= 8; p += 8, size -= 8) {
        uint64_t word;
        memcpy(&word, p, 8);    // little-endian, as the instruction reads it
        crc = __crc32d(crc, word);
    }

    for (; size > 0; p++, size--) {
        crc = __crc32b(crc, *p);
    }

    return ~crc;
#else
    return portable::update(crc, data, size);
#endif
}
```

The added `tests/run.sh` lines, after the loop at [tests/run.sh:155-171](tests/run.sh#L155):

```sh
# The std tests once more with the host's wider instruction sets, so the target files' #ifdef branches run
# (.agents/ssot/simd-in-std.md): each entry is the /proc/cpuinfo flags it needs, a bar, and the C flags.
wide=()
case "$(uname -m)" in
    x86_64) wide=("avx2 pclmulqdq|-march=x86-64-v3 -mpclmul") ;;
    aarch64) wide=("crc32|-march=armv8-a+crc") ;;
esac
```

Each entry then either reports `report_skip "std ${flags}" "this processor lacks <flags missing>"` or runs `cove test --release --cflag -UNDEBUG` with `--cflag` before each of its flags, judged like the `-UNDEBUG` run: the last line `N passed, 0 failed, 0 skipped` with `N` equal to `std_tests`. Fold the judging into the existing loop by appending the options string to its list, so the regex and the count are not repeated.[^run-loop]

---

## Ordered Implementation Steps

1. **Move the portable group.** `git mv lib/std/map/group.cove lib/std/map/group/portable.cove`. In its module comment, say it is `std::map::group::portable`, the SWAR group that `std::map::group` passes on where no target file replaces it, and that the target files have the same names and signatures. Check: `grep -n 'SIMD pass adds' lib/std/map/group/portable.cove` finds nothing.
2. **Write `lib/std/map/group.cove`**: license header, a module comment, `import std::map::group::portable;`, `export std::map::group::portable;`.
3. **Write `lib/std/map/group.x86_64.cove`** as in Implementation, a doc comment on every declaration (the portable file's texts, with "16" and "no false positives"). Check: `cove deps` in `tests/std` names `std::map::group (…/group.x86_64.cove)`.
4. **Write `lib/std/map/group.aarch64.cove`** as in Implementation. Check: in a scratch project holding copies of it and of a module that calls each function, with `import std::libc::stddef` and `import std::libc::stdint` replaced by `import c "stddef.h";` and `import c "stdint.h";` (std's libc modules need the target's C library, which this host lacks), `cove emit --cflag --target=aarch64-linux-gnu --cflag -ffreestanding` succeeds and `/usr/lib/llvm-20/bin/clang --target=aarch64-linux-gnu -ffreestanding -std=c2x -O2 -Wall -Wextra -Wno-psabi -c` compiles each `.c`.
5. **Tests of the group.** Create `tests/std/source/map/group_test.cove` (see Expected Behaviour): move `groups_match_tags_and_free_bytes` from [tests/std/source/map_test.cove:136-166](tests/std/source/map_test.cove#L136), with its helper `marks`, there, rewritten against `group::portable` (its 8-byte arrays and the borrow case are the SWAR file's own), and add the comparison test. Remove `import std::map::group;` from `map_test.cove` only if nothing else there uses it (`CAP1` and the colliding-key helper do, so it stays). Check: `cove test --filter group` in a copy of `tests/std` passes.
6. **Move the portable CRC-32.** `git mv lib/std/hash/crc32.cove lib/std/hash/crc32/portable.cove`; update its module comment and `update`'s doc comment (drop "The SIMD pass keeps this name and signature", say the target files do). Write `lib/std/hash/crc32.cove` as the group's step 2.
7. **Write `lib/std/hash/crc32.x86_64.cove`** as in Implementation, with the constants' source in a comment. Check: a copy of `tests/std` passes `cove test --release --cflag -mpclmul --filter crc32`.
8. **Write `lib/std/hash/crc32.aarch64.cove`**, checked as in step 4 with `--cflag -march=armv8-a+crc` added to both commands.
9. **CRC tests.** In [tests/std/source/hash/crc32_test.cove](tests/std/source/hash/crc32_test.cove#L60), `the_tables_are_the_polynomials` reads `portable::TABLES` (add `import std::hash::crc32::portable;`), and a new test compares `crc32::update` with `portable::update` (Expected Behaviour). The `checksums_4_kib` benchmark becomes a comparison of the two.
10. **`tests/run.sh`.** Add the `wide` list and the run as in Implementation, and its line in the header comment at [tests/run.sh:12-13](tests/run.sh#L12). Check: on this host `bash -n tests/run.sh`; the full suite only through the guard (Verification).
11. **CI.** In `.github/workflows/ci.yml`, give `test` `strategy.matrix.runner: [ubuntu-latest, ubuntu-24.04-arm]`, `runs-on: ${{ matrix.runner }}`, and `scope=${{ matrix.runner }}` on both cache lines; give `publish`'s `cache-from` `scope=ubuntu-latest`. Update the file's header comment.
12. **Documents** (Documentation Impact).
13. **Records**: `.agents/ssot/simd-in-std.md` (the 2026-12-05 decisions 1 to 4 of the Overview, dated, beside the 2026-12-04 Keiser–Lemire decision), `maps.md` (decision 3, dated, and the portable group staying SWAR), `sorting.md` (decision 5), `hashing.md`, `.agents/ssot/README.md`'s three lines, `ROADMAP.md`, `NOTES.md`, `CLAUDE.md` (make test's std runs).

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Move and modify | `lib/std/map/group.cove` → `lib/std/map/group/portable.cove` |
| Create | `lib/std/map/group.cove` |
| Create | `lib/std/map/group.x86_64.cove` |
| Create | `lib/std/map/group.aarch64.cove` |
| Move and modify | `lib/std/hash/crc32.cove` → `lib/std/hash/crc32/portable.cove` |
| Create | `lib/std/hash/crc32.cove` |
| Create | `lib/std/hash/crc32.x86_64.cove` |
| Create | `lib/std/hash/crc32.aarch64.cove` |
| Create | `tests/std/source/map/group_test.cove` |
| Modify | `tests/std/source/map_test.cove` |
| Modify | `tests/std/source/hash/crc32_test.cove` |
| Modify | `tests/run.sh` |
| Modify | `.github/workflows/ci.yml` |
| Modify | `docs/build.md` |
| Modify | `docs/std/map.md` |
| Modify | `docs/std/hash.md` |
| Modify | `docs/std/README.md` |
| Modify | `docs/rationale.md` |
| Modify | `.agents/ssot/simd-in-std.md` |
| Modify | `.agents/ssot/maps.md` |
| Modify | `.agents/ssot/hashing.md` |
| Modify | `.agents/ssot/sorting.md` |
| Modify | `.agents/ssot/README.md` |
| Modify | `ROADMAP.md` |
| Modify | `NOTES.md` |
| Modify | `CLAUDE.md` |

---

## Expected Behaviour

All unit-testable in `tests/std` unless marked.

**Group comparison** (`group_test.cove`, `[[test]] void each_group_agrees_with_the_portable_one()`): for 4,096 random 16-byte control arrays, each byte `EMPTY`, `DELETED` or a tag below `0x80` with equal odds, and every tag 0 to 127:

- The slots `group::match` marks whose byte equals the tag are exactly the slots with that byte; the same holds for the portable group over the two 8-byte halves. Both give the same set.
- The lowest mark of `group::match`, when there is one, is a slot whose byte equals the tag, for both.
- `match_empty` and `match_free` give exactly the `EMPTY` slots and the `EMPTY` or `DELETED` slots, for both.
- The slots are read through `lowest` and `m &= m - 1` only, so the test holds for any `WIDTH` that divides 16.

**Portable group** (the moved test, against `group::portable`): `{ EMPTY, 5, DELETED, 5, 0x7F, EMPTY, 0, 5 }` gives marks `137` for tag 5, `05` empty, `025` free; the borrow case `{ 5, 4, EMPTY, … }` may mark slot 1, whose byte is not 5, but its lowest mark is slot 0.

**Map tests**: every existing test of `map_test.cove` and `set_test.cove` passes with `WIDTH` 16; `CAP1` is 14 on x86-64 and 7 elsewhere.

**CRC comparison** (`crc32_test.cove`, `[[test]] void update_agrees_with_the_portable_one()`): for every length 0 to 999 at offsets 0 to 7 into a pseudo-random buffer, and once for 1 MiB, `crc32::update(0x12345678, p, n) == portable::update(0x12345678, p, n)`; chaining `update(update(0, a, 100), b, 900)` equals `update(0, ab, 1000)`; `update(0, "123456789", 9)` is `0xCBF43926` (already tested).

**Wider run** (manual, `tests/run.sh`): on this host the std run with `-march=x86-64-v3 -mpclmul` runs and passes, as many tests as the debug run, 0 skipped. On a processor without `avx2` or `pclmulqdq` it prints `SKIP std -march=x86-64-v3 -mpclmul: this processor lacks avx2` (the missing flags) and the last line counts the skip.

---

## Verification

- `cove test` in a copy of `tests/std` in debug, `--release`, `--release --cflag -UNDEBUG` and `--release --cflag -UNDEBUG --cflag -march=x86-64-v3 --cflag -mpclmul`, one at a time, each after checking `pgrep -af "make|cove |clang|run.sh"` and `MemAvailable`.
- `cove test --bench --filter checksums` and the map's `looks_up_10000_identifiers` in that copy: the CRC comparison shows the folding faster at 4 KiB only with `--cflag -mpclmul`, and the map's lookups are not slower than before (6.1 ns hits, 4.1 ns misses on this host).
- `make test` only through the guarded wrapper of the user's notes, one heavy run at a time: everything passes, the new std run among the passes.
- The AArch64 compile checks of steps 4 and 8. The Arm CI job runs everything on AArch64 once the branch is pushed, which the user does.
- `tests/project/test_vscode.sh` passes: its doc-comment check leaves out `.<arch>.cove` names when it lists modules and indexes the host's target files ([tests/project/test_vscode.sh:1466-1467](tests/project/test_vscode.sh#L1466)), so `group.x86_64.cove` and `crc32.x86_64.cove` are checked here and the AArch64 files on the Arm job.
- `make docs` builds with `--strict` when the venv exists.
- License headers: `head -3` of each new `.cove` file shows the three lines of [lib/std/io.cove:1-3](lib/std/io.cove#L1).
- Size, against the budget (after committing):

  ```sh
  paths='lib/std tests/run.sh .github/workflows/ci.yml'
  git diff -M --numstat main -- $paths | awk '{ s += $1 } END { print s " lines added (budget 300)" }'
  git diff -M main -- $paths | grep '^+[^+]' | sed 's/^+//' | grep -cvE '^\s*($|//|/\*|\*|#)'   # budget 150
  ```

  `#` lines are left out of the count because the `.cove` files' `#ifdef` lines and the shell comments are not code in this budget's sense; count the `#ifdef`, `#else` and `#endif` lines by hand and add them.

---

## Documentation Impact

- `docs/build.md`: a new section `## Instruction sets` after `## Benchmarks` (before [docs/build.md:776](docs/build.md#L776)): std chooses its code at compile time from the C flags, with no run-time detection; the table of what each flag set turns on (x86-64 baseline: SSE2 groups; `-march=x86-64-v3`: AVX2 paths; `-mpclmul`, `-march=haswell` or `-march=native`: CRC-32 folding; AArch64: Neon groups; `-march=armv8-a+crc` or Armv8.1 and later: CRC-32 instructions), how to set them in `[profile.release] cflags`, and the caveat that a program built with them dies with `SIGILL` on a processor without them. Plan 2 adds the UTF-8 rows. The Benchmarks paragraph links to it.
- `docs/std/map.md`: [line 110](docs/std/map.md#L110) and the `get` row at [line 119](docs/std/map.md#L119) say a probe is one load of 8 or 16 control bytes; "How it works" at [lines 172-189](docs/std/map.md#L172) gives the group per target (SSE2 16 on x86-64, Neon 8 on AArch64, SWAR 8 elsewhere and in `group::portable`), `WIDTH` "8 or 16", and `match`'s false positives as the portable group's only.
- `docs/std/hash.md`: the `crc32::update` cost row at [line 69](docs/std/hash.md#L69) gives the folding and the CRC32 instructions, which flags enable them, and `crc32::portable`.
- `docs/std/README.md`: one rule under "Rules for every module": SIMD code is chosen at compile time from the build's flags, in leaves with a `portable` submodule that a program can import to get the portable code; link `docs/build.md#instruction-sets`.
- `docs/rationale.md`: in the standard library's "Not chosen" list ([docs/rationale.md:1435](docs/rationale.md#L1435) and after), add: a 16-byte group in portable vector types (slower than SWAR without a movemask, with the numbers); run-time dispatch for CRC-32 (the compile-time decision; a program wanting it everywhere builds with the flag); sorting networks in `small_sort` for now (the mixed numbers).
- No spec, tour, from-c or README change: no language rule and no std name changes.

---

## Potential Challenges

- **The Arm job may fail on tests that never ran on AArch64.** Expected outputs in `tests/run`, `tests/diagnostics` or the project tests may hold x86-64 facts (sizes, `long double`, enum types). Report each failure to the user rather than weakening a test; the Arm job is the decision, its findings are new information. The user decided on 2026-12-05 that this is verified once pushed.
- **`arm_neon.h` intrinsics are macros in clang.** `vget_lane_u64` is a statement-expression macro; Cove typed and lowered it in the check of step 4. If a later clang breaks that, `memcpy` of the `uint8x8_t` into a `uint64_t` is the replacement.
- **An intrinsic outside its `#ifdef` is a C compiler error, not a Cove one** (known gap in simd-in-std.md): `_mm_clmulepi64_si128` in code compiled without `__PCLMUL__` fails in clang with "requires target feature 'pclmul'". Keep every such call, `fold` included, inside the `#ifdef`.
- **An `inline` function may not use a `static` of its module** (spec 7.5). `fold` is `static inline` and only `update`, an ordinary function, calls it.
- **The 16-wide group doubles the smallest table** (accepted by the user, 2026-12-05). A map's first insert allocates 16 slots on x86-64 instead of 8. `CAP1` in the tests follows `WIDTH`; the docs say "one group".
- **Plans drafted alongside** (`repo-fixes`, `str-empty-null`, `pkg-versions` and others) may touch `ci.yml`, `tests/run.sh` or `docs/build.md`; rebase onto whichever merges first and keep both changes.

---

## Critical Files

- [lib/std/types.cove](lib/std/types.cove#L7): the module re-export precedent.
- [lib/std/map/group.cove](lib/std/map/group.cove#L1) and [lib/std/map.cove:64-110](lib/std/map.cove#L64): the group API and its only caller.
- [lib/std/hash/crc32.cove:293-317](lib/std/hash/crc32.cove#L293): `update`, which every file keeps.
- [tests/run.sh:150-171](tests/run.sh#L150) and [tests/run.sh:61](tests/run.sh#L61): the std runs and `report_skip`.
- [.agents/ssot/simd-in-std.md](.agents/ssot/simd-in-std.md), [.agents/ssot/target-files.md](.agents/ssot/target-files.md), [research/simd-selection.md](research/simd-selection.md) sections 3.3 and 5.
- [docs/spec.md section 2.7](docs/spec.md#27-target-files) and [section 7.5](docs/spec.md#75-inlining), on target files and on what an inline function may use.

---

## Non-Goals

- **`std::text` and `Str::find`**: plan 2, `std-simd-pass-text`.
- **An AVX2 or AVX-512 group** (32 or 64 slots): Abseil and hashbrown stay at 16, and a probe usually ends in its first group, so a wider group mostly loads bytes it does not use. Not measured.
- **VPCLMULQDQ folding of 256 or 512 bits**: the 128-bit folding already runs at 19 GB/s here; a wider one is a later measurement.
- **Run-time CPU detection**: decided against for tier 1.
- **A changed `small_sort`**: deferred (Decision 7).
- **Measuring the AArch64 files**: no AArch64 machine; the decision plans them unmeasured.

---

## Addendum: Measurements

The machine: AMD Ryzen 9 7900 (Zen 4, 12 cores, AVX-512, PCLMUL), WSL2, Linux 6.18.58, clang 20.1.2, main's release `cove` and the stack tip's std (`c8585690`), release profile (`-O2`, LTO, `NDEBUG`), `cove test --bench`, one benchmark at a time on an otherwise idle machine. Each number is `std::bench`'s median of 21 samples; spreads were under 5% unless shown. The prototypes lived in the session's scratchpad and were not kept; the code that matters is in Implementation and the second plan.

**Map lookups**, the map of [lib/std/map.cove](lib/std/map.cove#L1) copied three times with only its `group` import changed:

| Case | SWAR 8 | SSE2 16 | Portable vectors 16 (`Vec16u8`, mask narrowed by a multiply) |
| --- | --- | --- | --- |
| 10,000 identifiers, hits | 6.11 ns | 6.02 ns (0.985x) | 6.56 ns (1.05x) |
| 10,000 identifiers, misses | 4.09 ns | 3.95 ns (0.966x) | 5.19 ns (1.26x) |
| 1,000 `uint64_t`, hits | 2.45 ns | 2.07 ns (0.845x) | 2.64 ns (1.06x) |
| 1,000 `uint64_t`, misses | 2.01 ns | 1.62 ns (0.808x) | 2.85 ns (1.41x) |
| 1,000,000 `uint64_t`, hits | 42.6 / 33.6 ns | 35.5 / 28.7 ns (0.83x, 0.86x) | 37.7 ns (0.95x) |
| 1,000,000 `uint64_t`, misses | 8.05 / 7.25 ns (±8%) | 8.56 / 7.67 ns (1.06x, ±10%) | 11.4 ns (1.46x) |

Two runs of the 1,000,000-key case are shown; the SSE2 misses there are within the spread.

**CRC-32**, slice-by-8 against the folding prototype, built with `-mpclmul`:

| Length | Slice-by-8 | Folding |
| --- | --- | --- |
| 64 B | 16.1 ns | 7.2 ns (0.445x) |
| 256 B | 85.3 ns | 15.6 ns (0.182x) |
| 4 KiB | 1,535 ns (2.7 GB/s) | 214 ns (0.139x, 19.2 GB/s) |
| 1 MiB | 388 µs | 53 µs (0.137x) |

**Small sort**, `sort::small_sort` (insertion) against Batcher's odd-even merge networks, branchless compare-exchange through `ops::Ord`, verified on all 2^16 0-1 inputs:

| Case | Insertion | Network |
| --- | --- | --- |
| 16 `uint32_t` | 29.5 ns | 16.7 ns (0.566x) |
| 8 `uint32_t` | 15.2 ns | 5.1 ns (0.338x) |
| 16 `double` | 29.1 ns | 13.1 ns (0.451x) |
| 16 `Str` | 163.8 ns | 135.8 ns (0.829x) |

And `sort::sort` with `small_sort` replaced by networks on the halves (4 or 8 elements), insertion to finish each half, and a bidirectional merge through a stack buffer, for every length:

| Case | `sort` | With the network small sort |
| --- | --- | --- |
| 5 `uint32_t` | 5.08 ns | 4.34 ns (0.85x) |
| 12 `uint32_t` | 18.3 ns | 19.2 ns (1.05x) |
| 20 `uint32_t` | 43.1 ns | 36.0 ns (0.835x) |
| 1,000 `uint32_t` | 4.97 µs | 4.92 µs (0.988x) |
| 100,000 `uint32_t` | 1.30 ms | 0.99 ms (0.763x; 0.757x in a second run) |
| 12 `Str` | 99.4 ns | 112.1 ns (1.13x) |
| 1,000 `Str` | 25.4 µs | 24.9 µs (0.982x) |
| 100,000 `Str` | 4.14 ms | 4.25 ms (1.03x) |

---

## Notes

[^reexport-checked]: Checked before planning in a scratch project: a module `g` holding only `import g::portable;` and `export g::portable;`, a generic in another module calling `g::twice` and reading `g::WIDTH`, and `g.x86_64.cove` defining both differently. With the target file the program printed the target file's values, without it the portable ones, and `portable::WIDTH` stayed the portable value in both.

[^group-measured]: The portable vector group compares with `(a <= b) & (a >= b)`, since `==` on vectors gives one `bool` (spec 7.11), and narrows the lane mask to a bit per slot with `((w & 0x8080808080808080) * 0x0002040810204081) >> 56` per 8-byte half. The narrowing costs two multiplies per match, which SWAR does not pay, and it was slower than SWAR in every case of the addendum. SSE2's `pmovmskb` does the narrowing in one instruction, which is the gain. research/simd-selection.md section 2.2 found the missing movemask first; these measurements confirm it decides the group.

[^neon-group]: Abseil LTS 20260817.0, `hashtable_control_bytes.h`, `GroupAArch64Impl`; hashbrown 0.17.2, `src/control/group/neon.rs`, 8 bytes on little-endian AArch64 since 0.14.0. A 16-byte Neon group would need a narrowing such as `vshrn` to 4 bits per slot, which both projects use only for other operations.

[^crc-measured]: Folding runs four independent 128-bit lanes over 64 bytes per step, then folds them into one and the remaining 16-byte blocks into it, after Intel's white paper "Fast CRC Computation for Generic Polynomials Using PCLMULQDQ Instruction" (2009) and Linux's `arch/x86/crypto/crc32-pclmul_asm.S`, whose constants are used. At 64 bytes it folds only once and still halves the time; below 64 bytes it calls the table code at once.

[^pclmul-macro]: The macros each `-march` defines, read from `clang -dM -E` of clang 20: `x86-64` none of these; `x86-64-v2` `__SSSE3__`, `__SSE4_2__`; `x86-64-v3` adds `__AVX2__`; `x86-64-v4` adds `__AVX512BW__`; `haswell` adds `__PCLMUL__`; `native` on this host all of them and `__VPCLMULQDQ__`. AArch64's default `armv8-a` defines `__ARM_NEON` only; `armv8.2-a+crypto` adds `__ARM_FEATURE_CRC32` and `__ARM_FEATURE_AES`.

[^arm-ci]: The Dockerfile installs `clang`, `clang-tidy`, `cmake`, `g++`, `libclang-20-dev`, `llvm-20-dev`, `clang-20`, `pkg-config` and `python3` from Ubuntu 24.04, all of which Ubuntu builds for arm64, and builds simdutf from source. GitHub's `ubuntu-24.04-arm` runners are free for public repositories since 2025-01-16 and for private ones since 2026-01-29 (research/simd-selection.md section 3.1). A matrix keeps one job definition; separate cache scopes keep the two architectures' layers apart.

[^sort-measured]: The network small sort followed ipnsort's `small_sort_general` in outline: `sort8` on both halves from 16 elements or `sort4` from 8, insertion of the rest of each half, then a bidirectional merge of the halves into a stack buffer of `SMALL_SORT` elements, falling back to insertion when the merge's pointers do not meet (an order that is not total), so the output stays a permutation. Its gains and losses do not follow the element type or the length in a way a rule could use without knowing the type, and at 100,000 `uint32_t` the gain is larger than at 1,000 for reasons the measurements do not show, so it is not a change to make on these numbers.

[^handover]: A CRC is linear: the 16 folded bytes, taken as a message with a zero starting state, leave the same remainder as everything folded so far followed by nothing, so the table continues from them. `portable::update(c, …)` complements `c` on entry and the result on exit, so passing `~0` starts from a zero state, and the returned value, already complemented, is what the next call takes as its `crc`. The comparison test checked every length from 0 to 999 and 1 MiB.

[^run-loop]: The existing loop at tests/run.sh:155 already judges a run by its last line, the count against the debug run and whether it may skip; a wider run is judged like `--release --cflag -UNDEBUG`. Appending its options to the loop's list keeps one judge. The `/proc/cpuinfo` test runs before the loop and reports the skips there.

---

## Implementation Notes

- **Start point and drift.** Implemented on `feature/std-simd-pass-leaves`, started at 7fdf1ed6 (the tip of `feature/std-ubsan-tests`), with six branches under it that the plan was not drafted against. None changed what the plan relies on: `lib/std/map/group.cove`, `lib/std/hash/crc32.cove`, the map and CRC tests and `ci.yml` were as the plan shows. `tests/run.sh`'s std loop now takes entries of the form `"<copy dir> <options>"` (std-ubsan-tests), so the list became the array `std_runs` and the wider run is appended to it as `"std --release --cflag -UNDEBUG --cflag -march=x86-64-v3 --cflag -mpclmul"`, keeping the one judge, as the plan's footnote [^run-loop] asks.
- **Small departures in the code.** The x86-64 and AArch64 groups' `match_empty` calls `match(g, EMPTY)`, which marks only matching bytes there, rather than repeating its body. In `crc32.x86_64.cove`, `update`'s folding is the static `fold_blocks` (with `load_block` and `fold`), so `update` stays a short summary, and the three statics are inside a file-scope `#ifdef __PCLMUL__`, since an unused static outside it would warn under `-Wall` in a build without the flag. Both CRC target files import `std::libc::stddef` and `std::libc::stdint` and pass on `size_t` and `uint32_t`, as the portable file does (the plan's snippets left the imports out); the AArch64 file imports `std::libc::string` for `memcpy`. `ci.yml`'s matrix has `fail-fast: false`, which the plan did not name, so that a failure on one architecture does not cancel the other's run and hide its result.
- **The AArch64 checks.** In the scratch project of steps 4 and 8, `std::libc`'s imports were replaced by `import c` of `stddef.h` and `stdint.h`, `std::hash::crc32::portable` by a local copy, and `memcpy`'s header by a stand-in that declares it, as this host has no AArch64 C library; the project sets `c_visibility = "transitive"`, which std's modules always use, since `arm_neon.h` declares `uint8x8_t` in `arm_vector_types.h`. `cove emit --cflag --target=aarch64-linux-gnu --cflag -ffreestanding` passed with `-Werror`, and clang compiled every `.c` with `-Wall -Wextra`, both without and with `-march=armv8-a+crc` (the second holding `__crc32d`). No emulator is installed, so the AArch64 code has not run; the Arm CI job runs it.
- **Tests.** `groups_match_tags_and_free_bytes` moved to `tests/std/source/map/group_test.cove` as `portable_groups_match_tags_and_free_bytes`, with its helper `marks`; the comparison test takes a copy of `map_test.cove`'s xorshift64. The CRC benchmark is one `bench::compare` of `crc32::update` and `portable::update` over 4 KiB of random bytes.
- **Measurements** (this host, release, one benchmark at a time, the start point's std as the baseline through `COVE_HOME`). `looks_up_10000_identifiers`: hits 6.53 and 6.77 ns before, 6.47 and 6.57 after; misses 4.49 and 4.50 before, 4.21 and 4.28 after, so not slower. A scratch benchmark of 1,000 `uint64_t` keys, not kept: hits 3.06 and 3.04 ns before, 2.55 and 2.53 after (0.83x); misses 2.43 and 2.45 before, 1.87 and 1.87 after (0.77x). `checksums_4_kib`: default flags 1,538 ns against the portable 1,545 (1x); `-mpclmul` 217 ns against 1,579 (7.28x as fast); `-march=haswell` 223 ns.
- **Size.** Against 7fdf1ed6, with copy detection (`git diff -C -C`, since `group.cove` and `crc32.cove` stay as files while their contents move), the budget's paths add 290 lines and remove 389 (budget 300); 141 code lines by the formula of `## Verification` plus 7 `#ifdef`, `#else` and `#endif` lines: 148 (budget 150), after the audit's fix to the `wide` list.
- **Verification.** Before the final run, `make simdutf SIMDUTF_REPO=~/cpp/external_repos/simdutf` and `make` (clang-tidy, ASan, UBSan) passed; `make test` through the guard: 534 passed, 0 failed, 0 skipped, one pass more than the 533 of `feature/std-ubsan-tests`, the new pass being `std --release --cflag -UNDEBUG --cflag -march=x86-64-v3 --cflag -mpclmul`, which ran as many tests as the debug run, and `test_vscode.sh` passing with the x86-64 target files indexed. Before it, in a scratch copy of `tests/std` with the release `cove`: debug 184 passed; `--release --cflag -UNDEBUG --cflag -mpclmul --filter crc32` passed with the folding in the generated C; `cove deps` names `group.x86_64.cove`. The skip path was checked by running the `wide` block with a flag the processor lacks: `SKIP std -march=x86-64-v3 -mpclmul: this processor lacks nonsense512`. The worktree has no docs venv, so `make test` did not run its MkDocs check; `mkdocs build --strict` with the main tree's venv passes. The Arm CI job is verified once the user pushes (user decision, 2026-12-05).
- **Audit round 1.** The reviewer found the group semantics, the folding and its handover, the plan coverage and the size sound, and two BLOCKING items, both fixed. (1) `docs/std/hash.md` and `docs/rationale.md` gave the folding as four carry-less multiplies per 64 bytes, where each `fold` is two and the up to three 16-byte blocks after the loop are folded too. The invariant restored: a cost row states the operations the code runs; both now say two carry-less multiplies per 16 bytes, then the tables for the 16 folded bytes and a tail under 16, and nothing else reads that figure. (2) The wider run's `needs` was `avx2 pclmulqdq`, two features standing in for everything `-march=x86-64-v3` lets clang emit, so a processor or VM that hides, say, `bmi2` would fail with `SIGILL` instead of printing the `SKIP` line. The invariant restored: the run is skipped exactly when `/proc/cpuinfo` lacks a feature its C flags enable, and the `SKIP` line names each one. `needs` now lists the x86-64-v3 level's features as the psABI gives them in `/proc/cpuinfo`'s names (`cx16 lahf_lm popcnt pni sse4_1 sse4_2 ssse3 avx avx2 bmi1 bmi2 f16c fma abm movbe xsave`) and `pclmulqdq`; the AArch64 row was already exact. Only the `wide` block reads it; the run's list and judge are unchanged, and both paths were checked again on this host by sourcing the `wide` block (the run added; a flag it lacks gives `SKIP std -march=x86-64-v3 -mpclmul: this processor lacks nonsense`); `make test` was not run again for this change to the list alone. Round 2, a follow-up, ruled both findings closed and found nothing new. Its advisories were left for the user: the group's file-own names differ by target (`HIGH_BITS` and `high_bits` on AArch64, none on x86-64), as the portable file's precedent has them; the file-scope `#ifdef __PCLMUL__` is recorded here rather than in simd-in-std.md's plan choices; no test pins the target groups' "no false positives" or that the wider run reaches the `#ifdef` branches; `crc32.aarch64.cove` imports `portable` and `string` on both paths; the rationale's "17% faster" means 0.83x the time; and `crc32.x86_64.cove`'s threshold comment says the tables are as fast below 64 bytes, which was not measured, 64 being the folding's minimum.
- **Audit round 3 (final).** The final full review found one BLOCKING item, of origin `original`: `crc32.aarch64.cove` called `__crc32d` and `__crc32b` without listing them on its `import c "arm_acle.h"` line, so by spec 2.4 they stayed unbound names passed to clang with a type Cove cannot tell, and Cove checked neither their argument counts nor their types; the earlier AArch64 check passed only because those calls were not checked. The invariant restored: every C name a std file calls is one Cove binds and checks, a `__` name through its import's list, as the x86-64 files list `__m128i`. The line is now `import c "arm_acle.h" { __crc32d, __crc32b };`; clang 20's `arm_acle.h` declares both whatever the flags, and nothing else reads the import. The AArch64 scratch check passed again without and with `-march=armv8-a+crc`, and a call with one argument now fails with `'__crc32b' takes 2 arguments, but 1 was given`. No other `__` name in the target files is unlisted besides compiler built-ins. The audit had reached its three rounds, so this one-line fix had no further review round. Its advisories were left for the user: those of round 1 still open, `match`'s doc comment giving a tag below `0x80` as its precondition while the target files' `match_empty` passes `EMPTY`, and `docs/std/hash.md`'s "with no `#if`" about byte order now that the CRC files have `#ifdef`s for instruction sets.
