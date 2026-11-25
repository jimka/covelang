# Prior art for the rest of tier 1: maps, hashing, sorting, formatting

Date: 2026-11-26. Scope: research only. It surveys the projects and techniques that the fastest implementations of
the tier 1 modules still missing from `ROADMAP.md` are built on: `std::map` and `std::set`, `std::hash`, `std::sort`,
`std::fmt` (with number parsing, which the `std::string` row defers), slices and the simdutf binding. It ran no
benchmarks of its own. Every speed figure is quoted from the source it names, and most come from the authors of the
code being measured, which the text says where it matters. Section 7 reports two probes of the Cove compiler (release
build of `main` at `1aeca8e`, gcc 13 and clang 18). The probe files were in the session's scratchpad and were not kept;
the code they ran is quoted in that section.

## Summary

| Module | Start from | The technique that makes it fast | What Cove needs |
| --- | --- | --- | --- |
| `std::map`, `std::set` | Boost `unordered_flat_map`; Abseil's Swiss table and Rust's `hashbrown`; ankerl `unordered_dense` | Open addressing with a byte of metadata per slot, matched a group at a time (SIMD, or SWAR in a `uint64_t`) | Monomorphized hash and equality, which generics give; SSE2 works today (7.1) |
| `std::hash` | rapidhash (wyhash's successor); foldhash for small keys; SipHash-1-3; carry-less-multiply CRC32 | A 64×64→128-bit multiply, folded | The 128-bit multiply, which Cove cannot write (7.2); a helper header works |
| `std::sort` | ipnsort and driftsort (Rust's sorts since 1.81, pdqsort's successors); pdqsort | Branchless partitioning, sorting networks for small inputs, run detection | `<` on a bounded `T` already prints C's operator for built-ins |
| `std::fmt`, floats | Schubfach and Dragonbox, with ideas from Żmij and yyjson | Shortest round-trip digits from a table of 128-bit powers of ten | The 128-bit multiply (7.2) |
| `std::fmt`, integers | {fmt}'s digit-pair table; jeaiii's itoa | Two digits per step, or no division loop at all | Nothing new |
| Number parsing | fast_float (Eisel–Lemire) | One 128-bit multiply on the fast path, an exact fallback | The 128-bit multiply (7.2) |
| Slices | Go's and Rust's slices | A pointer and a length; nothing to speed up | A design, not a technique |
| simdutf | simdutf itself | Already the fastest; bind it | simdutf 8.0 or later (the roadmap's open question) |

### Recommendations

1. **Decide how std gets a 128-bit multiply before writing `std::hash` or `std::fmt`.** rapidhash, foldhash,
   Dragonbox, Schubfach and fast_float all rely on one. Section 7.2 gives the options: a `static inline` helper in a
   header beside the module (works today), a portable multiply written in Cove from 32-bit halves (slower, not
   measured), or teaching the frontend `__int128` (the C header gap `CLAUDE.md` lists). Whatever is chosen also settles
   how std selects SIMD code per architecture (7.1).
2. **Map: a Swiss-table family design, measured before choosing.** Prototype a Boost-style group (15 slots and an
   overflow byte) and an Abseil-style group (16 slots, tombstones) with a portable SWAR match first, as Go's maps and
   `hashbrown`'s generic path do. Measure them, and ankerl's dense layout, on the compiler's own workloads (symbol
   tables keyed by identifiers, header and module tables), the way `research/string-performance.md` measured strings.
   Add an SSE2 match afterwards.
3. **Hash: rapidhash for bytes, a single folded multiply for integer and pointer keys, SipHash-1-3 as an opt-in for
   untrusted keys,** and CRC32 by slice-by-8 tables with carry-less-multiply folding as a later accelerator.
4. **Sort: ipnsort's design for the unstable sort**, which supersedes the roadmap's pdqsort. Use driftsort's design if
   std wants a stable sort, which needs a buffer and therefore an allocator and an `Error`.
5. **Floats: a Schubfach or Dragonbox core, which have correctness proofs, then the speed-ups Żmij and yyjson
   report,** verified by checking all 2³² floats exhaustively and a large random sample of doubles, and timed with
   dtoa-benchmark. The roadmap's "Ryu-style" is out of date: Ryu has been overtaken by these algorithms.
6. **Number parsing: fast_float's algorithm**, which every major runtime now uses.

## 1. Hash maps

### 1.1 The Swiss table and its descendants

**Abseil's `flat_hash_map`** (Google, Apache-2.0) introduced the design in 2017. Each slot has one control byte
beside the slot array: empty, deleted (a tombstone) or full, and a full byte holds 7 bits of the hash (H2). The rest of
the hash (H1) picks a group of 16 slots. A lookup loads a group's 16 control bytes into an SSE2 register, compares
them with H2 in one instruction, and checks only the slots whose byte matched. That is usually one, so a lookup costs
about one cache miss for the control bytes and one for the slot. Probing moves from group to group by triangular
numbers, the maximum load is 7/8, and keys and values live in a single allocation with the control bytes. An empty
table points at a static group of empty bytes, so a lookup needs no capacity test.

**Rust's `hashbrown`** (MIT or Apache-2.0) is a port of the same design, Rust's `HashMap` since 1.36. It adds a
portable *SWAR* group, 8 control bytes in a `uint64_t` matched with bit tricks, for targets without SSE2.

**Go's maps** became Swiss tables in Go 1.24 (February 2025). They use 8-slot groups with the SWAR match, plus SIMD
on amd64, and split a large map into tables of at most 1024 slots that grow independently, which bounds the latency
of any single insert. That split is a latency measure, not a throughput one.

**Boost's `unordered_flat_map`** (Joaquín M López Muñoz, Boost Software License, late 2022) makes three changes:

- Groups have 15 slots and an *overflow byte*. Each bit of that byte records that some key whose hash maps to that
  bit was pushed past the group. A failed lookup can therefore stop at the first group whose bit is clear, instead of
  probing until it reaches an empty slot.
- Erasing needs no tombstone to keep lookups correct. Overflow bits stay set until the next rehash, and an
  "anti-drift" counter triggers that rehash early.
- The reduced hash is 8 bits, and the match is SSE2 or Neon, with a portable fallback.

The design is described in the author's ACCU Overload article and Boost's documentation; both are by the
implementers.

### 1.2 Dense storage: ankerl `unordered_dense`

Martin Ankerl's `unordered_dense` (MIT) keeps the entries in one contiguous array and uses a separate Robin Hood index
of 8-byte buckets (a distance-and-fingerprint word and the entry's index). An erase moves the last entry into the
hole, so the entries stay dense. Iterating is a plain array walk and a lookup costs one more indirection than a Swiss
table. Its quality depends on the hash: it ships a wyhash-based hasher.

### 1.3 Benchmarks

- **Ankerl's "which hash map" page** (independent of Boost and Abseil, though Ankerl wrote `unordered_dense`) tests
  `unordered_dense` v4.11.0, Boost 1.92.0, Abseil 20260107.1 and `tsl::robin_map` on GCC 16 across fifteen workloads.
  `unordered_dense` ranks first on average, with Boost's flat map about 21% slower. Leaving out the two
  iteration-heavy workloads puts Boost first, and Boost wins outright on 8 of the 15 workloads against 4 for
  `unordered_dense`.
- **Jackson Allan's C and C++ benchmark** (2024) reportedly finds Boost's flat map the best all-round performer. It
  includes C libraries, which makes it the closest comparison to what Cove would write.
- **Boost's own benchmarks** compare against Abseil and others and call Boost's containers the fastest.

The ranking turns on whether iteration matters. The compiler port iterates mostly to write output, which it sorts
first ("After tier 1" in `ROADMAP.md`), so lookups and inserts matter more for it.

### 1.4 What carries over to Cove

- **Monomorphization** gives the inlined hash and equality that make these designs fast in C++. `std::map<K, V>` would
  take `K: Hash + ops::Eq`, and a built-in key gets its `Hash` from an impl on the built-in type (spec 3.8), one per
  program.
- **The SWAR match is plain C arithmetic** on a `uint64_t` and needs nothing new. The SSE2 match works today (7.1),
  but only on x86-64 as written.
- **A zero-initialized map must be empty** (the std rule for containers). It cannot point at Abseil's static empty
  group without being initialized, so a lookup tests the capacity first. The branch is well predicted, but it should
  be measured.
- **One allocation for control bytes and slots** fits the allocator rule: a container calls its allocator only to
  grow and to free.
- **Open decision: a per-map seed against flooding attacks.** Rust seeds each map randomly, which costs a seed load per
  hash plus an entropy read at startup. Std's errors avoid work at startup ("nothing at startup"), and the zero-cost
  rule suggests the seed should be opt-in. A separate SipHash-keyed map type is the alternative.
- **`std::set`** is the map with no value. With no integer generic parameters and no zero-size members in C, it is a
  separate struct sharing the probing code rather than a `Map<K, Unit>`.

## 2. Hash functions

### 2.1 rapidhash

rapidhash (Nicolas De Carli, MIT, a single C header) is wyhash's official successor. Its README reports about 6% more
throughput than wyhash in SMHasher and SMHasher3, and a lower mean collision count on its test sets (7.72 against
wyhash's 8.06, where 7.03 is expected). Those are the author's figures. Chromium vendors it. Its core is wyhash's
"mum": multiply two 64-bit words into 128 bits and xor the halves. The project has versions V1 to V3 and "micro" and
"nano" variants that trade code size for speed on short inputs. The Rust crate keeps V1 to V3 stable, while its
default function may change between minor versions and is meant for in-memory use only.

`research/string-performance.md` section 3.4 measured the same technique on Cove's keys: a word pair at a time with
the 128-bit fold took 2.5 to 3.8 ns per key against 24 to 34 ns for FNV-1a on 44-byte lines, and could not be written
in Cove. Section 7.2 below gives a way.

### 2.2 Small keys: foldhash

foldhash (Orson Peters) has been `hashbrown`'s default hasher since 2024. It is built for the short, fixed-size keys
that dominate maps: one folded multiply of the key with a seed and a constant. Swiss tables need good bits at both
ends of the hash, since H2 takes the top bits and H1 the bottom, so an identity hash for integers would be a poor
choice. A folded multiply is the cheapest hash that is safe for them, and std's impls of `Hash` for integers and
pointers should be one.

### 2.3 SipHash

SipHash (Aumasson and Bernstein, reference implementation released under CC0) is the standard keyed hash for keys
from untrusted input. Rust's default hasher uses the cheaper SipHash-1-3 variant (one compression round, three
finalization rounds) rather than the original 2-4, and that variant is the one to offer.

### 2.4 CRC32

- **Portable:** slice-by-8 or slice-by-16 tables (Intel's technique), several kilobytes of tables and a few
  instructions per byte.
- **Fast:** carry-less-multiply folding, from Intel's 2009 paper *Fast CRC Computation for Generic Polynomials Using
  PCLMULQDQ*, used by zlib-ng, Chromium's zlib and Linux. It reaches many bytes per cycle. Peter Cawley's `fast-crc32`
  generator emits loops that mix it with the hardware CRC instruction.
- **The polynomial matters:** x86's SSE4.2 `crc32` instruction computes CRC32C (Castagnoli), not the CRC32 that zlib,
  PNG and gzip use. ARMv8's CRC extension has instructions for both. So on x86 the instruction helps only if std also
  offers CRC32C, while carry-less multiplication handles either polynomial.

## 3. Sorting

### 3.1 pdqsort

pdqsort (Orson Peters, zlib licence) is introsort plus pattern detection:

- already sorted and reversed runs are found in linear time;
- inputs with many equal keys are handled by partitioning out the keys equal to the pivot;
- a bad partition triggers a shuffle, with heapsort as the last resort;
- small ranges use insertion sort;
- when comparison is cheap, BlockQuicksort's branchless block partitioning (Edelkamp and Weiß) removes the branch
  mispredictions of partitioning.

Rust's `sort_unstable` started as a port of it, and the sort-research write-up cites pdqsort as about twice as fast as
LLVM's `std::sort` as of mid-2023.

### 3.2 ipnsort and driftsort

ipnsort (unstable) and driftsort (stable), by Lukas Bergdoll and Orson Peters, replaced Rust's sorts in Rust 1.81
(2024). The write-ups in `sort-research-rs` are the most thorough engineering record for this kind of code. They are
by the authors, but include their harness and per-type results.

- **ipnsort** keeps pdqsort's structure and adds sorting networks and small-sort kernels for short ranges, a
  branchless cyclic Lomuto partition, and a check for a fully sorted or reversed input up front. It is also hardened
  against comparisons that are not a total order: such a comparison gives an unspecified order, never an access out
  of bounds. That matters for a Cove sort called with a user's comparison.
- **driftsort** finds natural runs and merges them with a powersort-style policy, falling back lazily to quicksort for
  the parts that have no runs. It needs a scratch buffer of about half the input (capped for large inputs). In Cove
  that means taking an allocator and returning an `Error`, or taking the buffer from the caller.

### 3.3 SIMD sorts

Google's vqsort (in Highway, Apache-2.0), Intel's x86-simd-sort (used by NumPy and OpenJDK) and djbsort are much
faster on large arrays of plain numbers. Their authors report vqsort as the fastest known on shared-memory machines,
and djb's sortbench compares them independently on a Zen 3 CPU. They sort primitive keys only, so they could later
specialize `sort` for the arithmetic types, but they cannot be the generic sort.

### 3.4 Binary search

A branchless lower bound (halving the length and selecting with a conditional move) with prefetching beats the
textbook loop on large arrays. For read-mostly data, the Eytzinger layout goes further (Khuong and Morin, *Array
Layouts for Comparison-Based Searching*, 2017).

### 3.5 What carries over to Cove

- **`sort<T: ops::Ord>(T *data, size_t n)`** compares with `<`. For a built-in `T`, the copy keeps C's operator
  (spec 8.8), which is what branchless partitioning needs. For a struct it calls the impl's `compare`.
- **Custom orders** cannot be closures, which Cove does not have, and a function pointer stops inlining unless the C
  compiler propagates it. The monomorphized form is a comparator type parameter, `sort_by<T, C: Less<T>>`, called as
  `cmp.less(&a, &b)` on a comparator value. A bound's static functions cannot be called yet (`CLAUDE.md`, Decisions:
  bounds), and ISO C has no empty struct, so the comparator needs at least one member.

## 4. Formatting numbers

### 4.1 Floats: shortest round-trip digits

The task is to print the shortest decimal string that reads back to the same double.

- **Ryu** (Ulf Adams, 2018, Apache-2.0 or Boost) made this fast, and **Dragonbox** (Junekey Jeon, 2020, Apache-2.0
  with LLVM exception or Boost) and **Schubfach** (Raffaello Giulietti, 2020) are the proven-correct baselines that
  overtook it.
- **The independent review** by Champagne Gareau and Lemire (arXiv 2603.06581, 2026) finds that Schubfach and
  Dragonbox run up to ten times faster than Steele and White's Dragon4, in as few as 210 instructions per conversion.
  It also finds that standard library implementations (C++, Swift) execute significantly more instructions than the
  fastest methods.
- **Tejú Jaguá** is a Schubfach variant, often combined with Dragonbox's digit output.
- **xjb** (MDPI *Computers*, 2025) is another Schubfach derivative that removes Dragonbox's branch mispredictions.
- **Żmij** (Victor Zverovich, author of {fmt}, 2025 and 2026) began as an optimized Schubfach port. Its core now
  follows `yy_double.c` from yyjson (ibireme, MIT). Its author reports it about 68% faster than Dragonbox on
  dtoa-benchmark; no independent measurement was found.

All of these need a 64×64→128-bit multiply and a table of 128-bit powers of ten. For doubles, Dragonbox's full table
is about 10 KB, and it has a compressed option that trades some speed for size. Choosing the digit generation is
separate from layout: fixed or scientific notation, and the exponent's form, are a printing step on top of the digits
and exponent.

Correctness is testable: all 2³² floats can be checked exhaustively in minutes, for round trip and for shortness
against a reference, and doubles by a large random sample plus the known hard cases. dtoa-benchmark (originally Milo
Yip's, now kept by {fmt}'s author) is the common harness for timing.

### 4.2 Integers

- **{fmt}'s method:** count the digits first (a table indexed by the bit length, Kendall Willets's and Lemire's
  technique), then write two digits per step from a 200-byte table of digit pairs, from the end.
- **jeaiii's itoa** (James Edward Anhalt III) multiplies by magic constants to peel digit pairs off the top, with no
  division loop. It is among the fastest known, and yyjson uses a similar approach.

### 4.3 Parsing

- **fast_float** (Daniel Lemire and contributors, Apache-2.0, MIT or Boost) implements the Eisel–Lemire algorithm
  (Lemire, *Number Parsing at a Gigabyte per Second*, 2021). The fast path is one 128-bit multiply against a table of
  powers of five, and an exact big-decimal fallback handles the rare hard cases, so the result is always correctly
  rounded. Go's `strconv` (1.16), Rust's core library (1.55) and GCC's `from_chars` (12) use it.
- **Integers:** Lemire's SWAR parse of eight ASCII digits at once (2018), with an explicit overflow check.

Std's convention fits this: a parse returns the value and an `Error`.

## 5. Slices

Go's slices (pointer, length, capacity) and Rust's `&[T]` (pointer, length) are the models. A slice is two words
passed by value and has no performance technique of its own. The design questions are:

- bounds checking (a debug `assert`, as `Vec::at` does);
- whether `Vec` and `SmallVec` hand one out (`as_slice()`);
- whether `sort` and binary search take a slice or a pointer and a length;
- the relation to `Str`, which stays its own type, since it is the language item string literals convert to (spec 7.7).

## 6. simdutf

simdutf is the fastest UTF-8 and UTF-16 validation and transcoding library, with base64. `ROADMAP.md` already settles
binding it through its C API (`simdutf_c.h`, version 8.0 and later), and nothing found here changes that. The open
item is still which version the supported distributions ship.

## 7. Probes of the Cove compiler

### 7.1 SSE2 intrinsics: work

A group match written directly against `emmintrin.h`:

```cove
import c "emmintrin.h";
import c "stdint.h";
import c "stdio.h";

int match_mask(const uint8_t *ctrl, uint8_t h2) {
    __m128i group = _mm_loadu_si128((const __m128i *)ctrl);
    __m128i want = _mm_set1_epi8((char)h2);
    return _mm_movemask_epi8(_mm_cmpeq_epi8(group, want));
}

int main() {
    uint8_t ctrl[16] = { 1, 5, 3, 5, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 5 };
    printf("%x\n", match_mask(ctrl, 5));
    return 0;
}
```

With `cove build` and `tests/run.sh`'s strict C flags (`-pedantic-errors -Werror -Wall -Wextra` and the rest of
`STRICT_C`), it compiled with gcc 13 and clang 18 and printed `800a`, the correct mask.

The catch is portability. Cove has no conditional imports, and the frontend ignores `#if` around declarations, so a
module that imports `emmintrin.h` does not build where the header is missing (Arm). The options are the roadmap's
accelerator rule (a separate module with the same API), the portable SWAR match alone, or the helper header of 7.2
choosing with `#if` inside C.

### 7.2 The 128-bit multiply: a Cove parse error, with a working detour

`(unsigned __int128)a * b` in a `.cove` file fails:

```text
mul2.cove:2:67: error: expected ')' after the type name, found '__int128'
```

This is the known gap (the frontend does not model `__int128`; `research/string-performance.md` section 3.4). A
`static inline` function in a header beside the `.cove` file, whose signature uses only `uint64_t`, works:

```c
#include <stdint.h>
static inline uint64_t probe_mul128(uint64_t a, uint64_t b, uint64_t *hi) {
    __extension__ typedef unsigned __int128 u128;
    u128 r = (u128)a * b;
    *hi = (uint64_t)(r >> 64);
    return (uint64_t)r;
}
```

Called from Cove after `import c "mul.h";`, it gave the right result under the strict flags with both compilers. Without
`__extension__`, gcc's `-pedantic-errors` rejects `__int128` ("ISO C does not support '__int128' types"), while clang
accepted it. At `-O2`, gcc compiles the call to a single `mulq`.

The probe was a single file in the source root. A std module would rely on the rule that the directory that supplied a
module is on the C compiler's include path (`Program::module_dirs`, `ROADMAP.md`'s open questions), which was not
probed for the system directory. Such a header would be the first C code in std beyond `import c` lines, and it would
also be where SSE2, Neon and the portable paths are chosen. That is a decision for the user. The alternatives are a
portable multiply in Cove from four 32-bit products (not measured here; rapidhash and fast_float carry such fallbacks),
or frontend support for `__int128`.

## 8. Licences

All of these are permissive and compatible with Apache-2.0 WITH LLVM-exception, if std ports code rather than
techniques. The strings decision was techniques, not code, which avoids the question.

- **MIT:** rapidhash, yyjson, ankerl `unordered_dense`.
- **MIT or Apache-2.0:** `hashbrown`, and Rust's sorts.
- **zlib:** pdqsort.
- **Boost Software License:** Boost.Unordered.
- **Apache-2.0:** Abseil, Highway (vqsort).
- **Apache-2.0, MIT or Boost:** fast_float.
- **Apache-2.0 with LLVM exception, or Boost:** Dragonbox.
- **Apache-2.0 or Boost:** Ryu.
- **CC0:** the SipHash reference implementation.

Żmij's and the Schubfach C ports' licences were not checked.

## 9. Sources

- [vitaut.net: Faster double-to-string conversion (2025)](https://vitaut.net/posts/2025/faster-dtoa/)
- [vitaut.net: The fastest double-to-string algorithm you've never heard of (2026)](https://vitaut.net/posts/2026/yy-dtoa/)
- [Champagne Gareau and Lemire, review of double-to-string algorithms, arXiv 2603.06581](https://arxiv.org/abs/2603.06581)
- [xjb, MDPI Computers 15(5):280](https://www.mdpi.com/2073-431X/15/5/280)
- [dtoa-benchmark](https://awesome.ecosyste.ms/projects/github.com%2Ffmtlib%2Fdtoa-benchmark)
- [rapidhash](https://github.com/Nicoshev/rapidhash), [rapidhash crate README](https://docs.rs/crate/rapidhash/4.4.1/source/README.md),
  [Chromium's copy](https://chromium.googlesource.com/chromium/src.git/+/main/third_party/rapidhash/)
- [Martin Ankerl: which hash map](https://martin.ankerl.com/which-hash-map/)
- [Boost.Unordered benchmarks](https://www.boost.org/doc/libs/latest/libs/unordered/doc/html/unordered/benchmarks.html)
- [López Muñoz, Advancing the State of the Art for std::unordered_map Implementations, ACCU Overload 170](https://www.accu.org/journals/overload/30/170/munoz)
- [Jackson Allan's C and C++ hash table benchmark](https://awesome.ecosyste.ms/projects/jacksonallan.github.io%2Fc_cpp_hash_tables_benchmark%2F)
- [sort-research-rs](https://www.github.com/Voultapher/sort-research-rs),
  [ipnsort introduction](https://www.github.com/Voultapher/sort-research-rs/blob/main/writeup/ipnsort_introduction/text.md)
- [Highway vqsort README](https://aomedia.googlesource.com/aom/+/5e4b07dc9799142a1a1ea2796ec034f2d6313c61/third_party/highway/hwy/contrib/sort/README.md)
- [djbsort sortbench](https://sorting.cr.yp.to/djbsort-20260621/doc/speed.md)
- Not looked up for this report: Abseil's Swiss table design notes, Go 1.24's Swiss-table maps, foldhash, SipHash,
  Intel's PCLMULQDQ paper, `fast-crc32`, pdqsort, BlockQuicksort, Khuong and Morin, Ryu, Dragonbox, Schubfach,
  fast_float and jeaiii's itoa are described from the author's knowledge of them; check versions and dates before a
  plan cites them.
