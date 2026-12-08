---
depends-on: [std-iteration-convention, std-text-speed, bench-compare-zig]
---

# std::bitset — Implementation Plan

## Overview

A new standard-library module `std::bitset` (`lib/std/bitset.cove`) holds `BitSet`, a set of the integers from 0 to `size() - 1`, one bit each, in 64-bit words from an allocator. It follows std's container rules: private fields, a null `const Allocator *` meaning the heap, growth through `resize(n)` returning an `Error` that leaves the set unchanged on failure. It has `insert`, `remove`, `flip` and `contains` for one element, `count()` for the elements, `union_with`, `intersect_with` and `difference_with` in place, `is_subset`, `==` through `ops::Eq`, `find(from)` for the next element, and `iter()`, a walk by the iteration convention whose `next()` gives each element, then `NOT_FOUND`. This is the "bit set" of ROADMAP.md, Completing tier 1, New modules ([ROADMAP.md:65](ROADMAP.md#L65)).

Counting the elements is the one operation where hand-written SIMD beats what the C compiler makes of a plain loop. It lives in a small leaf, `std::bitset::popcount`, with a `portable` submodule (a word loop) and one target file, `popcount.x86_64.cove`. That file has three kernels: Harley–Seal's carry-save adders over 32-byte vectors in SSE2 and in AVX2, and AVX-512's `vpopcntq`.[^hs] It chooses among them by plan std-text-speed's rule: the build's flags decide where they can, the processor is asked only to widen the choice, and `COVE_STD_NO_RUNTIME_SIMD` turns the asking off. Every other operation is a word loop that the C compiler vectorizes or that is one load and one shift, measured at parity or better with C++'s `std::bitset` and Rust's `bit-set` crate. `make bench-compare` gets six bit-set rows against those two and Zig's `std.bit_set.DynamicBitSet`. `tests/run.sh`'s widest x86-64 run adds `-mavx512vpopcntdq`, so that the build where the flags choose `vpopcntq` is compiled and tested.

**Budget: at most 475 inserted lines in `lib/std/`, at most 305 of them code** (lines that are not blank and not only a comment, closing braces included), by the formulas in Verification. A prototype of all four `lib/std` files came to 451 lines, 295 of them code (`bitset.cove` 257 and 170, `popcount.x86_64.cove` 161 and 113, `popcount/portable.cove` 24 and 10, `popcount.cove` 9 and 2). It passed its tests in debug, in release, in release with `-march=x86-64-v3` and with `-march=x86-64-v4 -mavx512vpopcntdq`, with `-DCOVE_STD_NO_RUNTIME_SIMD` alone and with `-march=x86-64-v3`, under UBSan, and for AArch64 under QEMU (the last two before the run-time kernels, which change only the x86-64 file). Tests, `bench/compare`, `tests/run.sh` (about 4 changed lines) and documents are outside the budget. There is no compiler change.

---

## Decisions Made by the User

Not open:

1. This module gets a plan (2026-12-06, ROADMAP.md, Completing tier 1, New modules).
2. A new std module starts from the fastest strategy known and aims for parity or better with the common C, C++ and Rust implementations, measured in `bench/compare` (`make bench-compare`, `docs/performance.md`). It has a portable implementation, and faster versions in target files (`<path>.<arch>.cove`) where measurements say they pay. Where they do not pay, the plan says why, with evidence (2026-12-06).
3. std's goal is maximum performance, paying only for what you opt into; earlier std choices are not fixed, and performant results decide (2026-12-05). 64-bit targets only.
4. Naming: CamelCase types, snake_case otherwise, UPPERCASE constants.
5. Containers: private fields, a null `const Allocator *` means the heap, growth returns `Error` (`OUT_OF_MEMORY` leaves the container unchanged), and a std module passes on the types its API returns (2026-11-22).
6. Integer type parameters are deferred ([.agents/ssot/generics.md](.agents/ssot/generics.md)), so there is no `BitSet<N>`. No fixed-size bit set now, neither on a capacity type nor over a caller's words (2026-12-06, the plan's question 1, as recommended).
7. Run-time selection of instructions (2026-12-06, the plan's question 2), verbatim: "We should try to do as much at compile time as possible. But if there are situations where that's not possible (AVX2?), then we allow run-time selection. There should be a flag to disable this behaviour though." `popcount::count` uses the mechanism plan std-text-speed builds for that rule: `FLAGS_KERNEL`, `kernel_kind()` and the macro `COVE_STD_NO_RUNTIME_SIMD`, with no second mechanism.
8. The names and the other plan choices stay as written (2026-12-06).
9. Benchmark figures: this plan adds its own rows to `docs/performance.md` and checks the figures it quotes; one full refresh of that page runs at the end of the implementation stack (2026-12-06).
10. Zig: plan bench-compare-zig lands first, and each plan adds its own Zig row where Zig's standard library has a counterpart, here `std.bit_set.DynamicBitSet` (2026-12-06).

Everything else below is a plan choice, open to change.

---

## Architecture Decisions

### One growable `BitSet`, shaped as `List<T>`; a fixed-size set waits

`BitSet` is a struct of four words, `_words`, `_size`, `_cap` and `_alloc`, as `List<T>` is ([lib/std/list.cove:62](lib/std/list.cove#L62)), and it grows through `list::grow` ([lib/std/list.cove:36](lib/std/list.cove#L36)), as `String` does ([lib/std/string.cove:263](lib/std/string.cove#L263)). `list::grow` is documented as the growth path a container of your own may call ([docs/std/list.md:105](docs/std/list.md#L105)). This is the precedent: a `BitSet` is a `List` of words whose length is counted in bits.

A fixed-size set is not built. C++'s `std::bitset<N>` needs an integer type parameter, which is deferred. A fixed set on a capacity type (`SmallBitSet<C>`, as `SmallList<T, C>` has) would repeat every method for a second struct. A program that needs a small fixed set today uses a `BitSet` resized once, from an arena when it must not touch the heap, or calls `popcount::count` on its own words. The user decided on 2026-12-06 that this is enough until integer type parameters.[^fixed]

### The set has a size, its range; elements outside it are a debug `assert`

A `BitSet` holds the integers below `size()`. `resize(n)` changes the range. Integers it adds start absent, and those it cuts off are removed. `insert`, `remove`, `flip` and `contains` take an integer below `size()`, checked only by a debug `assert`, as `List::at` checks its index ([lib/std/list.cove:83](lib/std/list.cove#L83)). They never grow the set, so they return nothing and cost one load, one shift and one store.[^no-autogrow]

`union_with`, `intersect_with`, `difference_with` and `is_subset` take a set of the same size, also checked by a debug `assert`, as `boost::dynamic_bitset` asserts it. `==` compares sizes first, so sets of two sizes are unequal, with no `assert`. `find(from)` with `from` at or past `size()` gives `NOT_FOUND`.

| Call, with `s` of size 130 holding {0, 7, 64, 129} | Result |
| --- | --- |
| `s.contains(129)`, `s.contains(128)` | true, false |
| `s.find(1)`, `s.find(65)`, `s.find(130)` | 7, 129, `NOT_FOUND` |
| `s.resize(100)` then `s.count()` | 3: 129 is removed |
| then `s.resize(200)` and `s.contains(129)` | false: integers added by growth start absent |
| `s.contains(130)` | a debug `assert`; in release, an unchecked read |

### Names: std::set's verbs, C++'s nouns

The verbs are `std::set`'s: `insert`, `remove`, `contains`, and `clear()` removing every element while keeping the size, as `Set::clear` keeps its capacity. `flip(i)` is C++'s and boost's. The range is `size()` and `resize(n)`, and the elements are `count()`, as C++'s `std::bitset` and boost name them. `len()`, which means "elements" for `Set` and "length" for `List`, is not used, since a bit set has both a range and a number of elements.[^names]

The module is `std::bitset`, one word, as C++ and Rust's crate write it, so `import std::bitset;` reads as its type. `NOT_FOUND` is `SIZE_MAX`, as `std::string`'s `NOT_FOUND` is ([lib/std/string.cove:27](lib/std/string.cove#L27)).

### Words are `uint64_t`, and bits from `size()` up are always 0

A word holds 64 integers, `i` in word `i / 64` at bit `i % 64`. 64-bit words are what C++'s libstdc++, boost and Rust's `fixedbitset` use on 64-bit targets, and std targets only those. The set keeps one rule: every bit at or above `size()` in its words in use is 0. `resize` keeps it by clearing the cut-off bits of the last word when it shrinks and zeroing the words it adds when it grows. Because of the rule, `count`, `==`, `find` and the walk read whole words with no mask. The `_size` field's comment states the rule.

### `count()` is the only SIMD: three kernels in the x86-64 target file, chosen by std-text-speed's rule

`count()` calls `popcount::count(words, n)`, the leaf's one exported function. The leaf follows `std::map::group`'s layout ([lib/std/map/group.cove](lib/std/map/group.cove)): `popcount.cove` imports and passes on `std::bitset::popcount::portable`, and `popcount.x86_64.cove` replaces it on x86-64 with the same exported names and signatures.

- **`portable.cove`:** a loop of `__builtin_popcountll` over the words. clang turns it into Neon's `cnt` on AArch64, and into `popcnt` or `vpopcntq` where a target's flags allow them.
- **`popcount.x86_64.cove`:** three `static` kernels, every one compiled into every x86-64 build:
    - `count_sse2`: Harley–Seal over `Vec4u64`, 32-byte portable vectors, which the C compiler lowers to pairs of SSE2 registers. Each step adds 16 vectors through 15 carry-save adders and counts one vector, of weight 16, so there is one popcount per 64 words.
    - `count_avx2`: the same Harley–Seal body under `[[gnu::target("avx2")]]`, where each `Vec4u64` is one AVX2 register. Both kernels call one `static inline` function, `harley_seal`, which takes the instructions of the kernel it is inlined into.
    - `count_vpopcntdq`: `_mm512_popcnt_epi64` over 16 words a step, in two chains, under `[[gnu::target("avx512f,avx512vpopcntdq")]]`.

The exported `count` switches on `kernel_kind()`, as std-text-speed's `blocks` and `find_pair` do:

| | `popcount.x86_64.cove` |
| --- | --- |
| Kernels, narrowest first | `KERNEL_SSE2`, `KERNEL_AVX2`, `KERNEL_VPOPCNTDQ` |
| `FLAGS_KERNEL` | `KERNEL_VPOPCNTDQ` under `__AVX512VPOPCNTDQ__` and `__AVX512F__`, `KERNEL_AVX2` under `__AVX2__`, else `KERNEL_SSE2` |
| Constant when | `KERNEL_VPOPCNTDQ`'s condition, or `COVE_STD_NO_RUNTIME_SIMD` |
| Otherwise asks for | `avx512vpopcntdq`, then `avx2` |

So, on processors of three kinds:

| Flags | Macro | Ryzen 9 7900 (AVX-512 VPOPCNTDQ) | a processor with AVX2 only | a processor without AVX2 |
| --- | --- | --- | --- | --- |
| none | no | VPOPCNTDQ, asked | AVX2, asked | SSE2 |
| none | yes | SSE2, constant | SSE2, constant | SSE2, constant |
| `-march=x86-64-v3` | no | VPOPCNTDQ, asked | AVX2, asked | cannot run the build |
| `-march=x86-64-v3` | yes | AVX2, constant | AVX2, constant | cannot run the build |
| `-march=x86-64-v4 -mavx512vpopcntdq` | either | VPOPCNTDQ, constant | cannot run the build | cannot run the build |

On 1,048,576 bits the Cove prototype counted in 0.93 µs at default flags on the Ryzen 9 7900, where the processor's answer picks `vpopcntq`; in 2.7 to 3.1 µs with `-DCOVE_STD_NO_RUNTIME_SIMD`, which leaves SSE2 Harley–Seal; and in 1.7 to 2.0 µs with `-march=x86-64-v3 -DCOVE_STD_NO_RUNTIME_SIMD`, which leaves AVX2 Harley–Seal. C++'s `std::bitset::count` took 6.33 µs at default flags and 1.94 at `-march=x86-64-v3`, and Rust's `bit-set` 7.45 and 1.93 (Addendum: Measurements).[^hs-vector]

A processor with `popcnt` but no AVX2 (x86-64-v2) gets SSE2 Harley–Seal, which measured within 4% of a `popcnt` loop there, so there is no fourth kernel for it.

AArch64 gets no target file. The portable loop already compiles to `cnt` and three pairwise adds per 16 bytes, which is about the instructions Harley–Seal spends per 16 bytes there, and there is no Arm hardware here to measure a difference on.[^arm] RISC-V 64 runs the portable loop. The macro changes nothing on either.

### Union, intersection, difference and subset are word loops the C compiler vectorizes

`union_with`, `intersect_with` and `difference_with` copy the two word pointers and the word count into locals, then loop `w[k] |= o[k]` (or `&=`, `&= ~`). The locals matter: a store through `self._words` is a store of a `uint64_t`, which may alias `self._size` (also a `uint64_t` on LP64), so a loop that reads `self._words[k]` reloads the fields after each store and does not vectorize. With locals, the prototype's union took 2.09 µs on 1,048,576 bits at default flags, against 6.74 without them, 2.64 for C++ and 13.5 for Rust.

`is_subset` tests 16 words at a time: an inner loop of fixed length ORs `w[j] & ~o[j]` into one word, which the C compiler vectorizes, and the outer loop returns false as soon as a block's OR is not 0. The words after the last full block are ORed in one loop at the end. This form measured 1.72 µs on 16,384 words at default flags, as fast as a loop with no early exit (1.75), against 6.37 for a test per word.[^subset] `==` is `memcmp` of the words in use after comparing sizes: glibc's `memcmp` picks its widest instructions as it runs.

No target file is needed for these loops: the C compiler's vectorization already gives SSE2 at default flags and AVX2 from `-march=x86-64-v3`. At `-march=x86-64-v3` the prototype's union matched C++'s (1.69 against 1.70 µs).

### The walk follows `map::Iter`: a word's bits, lowest first

`iter()` returns `bitset::Iter`, a struct of four words: the word pointer, the bits in the words in use (`_end`), the first bit of the word being walked (`_base`), and that word's elements not yet returned (`_bits`). `next()` loads the next nonzero word when `_bits` is 0, returns `_base + ctz(_bits)` and clears the lowest bit with `_bits &= _bits - 1`. This is the shape of plan std-iteration-convention's `map::Iter`: a base position, a mask, and `_base` starting one step before 0 so that the first `next()` loads word 0. It is also how Rust's `bit-set` and `fixedbitset` walk.

Elements have no address, so `next()` returns an index and `NOT_FOUND` after the last, as the iteration convention's table says for the bit set. It ends with `__builtin_assume(i != NOT_FOUND)` on the element path, so the caller's `!= NOT_FOUND` test folds into the loop's own branches, as the convention's walks assume their address is not null. There is no `iter_mut()`.

A walk holds a copy of the word pointer, so it is valid until `resize` or `free`. An `insert` or `remove` during a walk may or may not be seen: the walk holds the current word's remaining bits.

`find(from)` is the same scan from any position, for code that needs the next element after a given one. Walking by `find(i + 1)` costs a call and a mask per element: 2.2 ns per element in the prototype against 0.5 to 1.3 for the walk, which is why the walk exists.

### Bit-set rows in `make bench-compare`

`bench/compare` gets `bitset_test.cove` with six works on 1,048,576 bits, each against C++'s `std::bitset<1048576>` (libstdc++), Rust's `bit-set` 0.8.0 (`BitSet<u64>`, which pulls in `bit-vec` 0.8.0) and Zig 0.17.1's `std.bit_set.DynamicBitSet`, the contenders installed or in cargo's cache.[^contenders] Plan bench-compare-zig lands first and gives the harness its Zig library, so this plan adds only the six Zig loops.

| Work | One iteration |
| --- | --- |
| `BitSet insert 1M random` | 1,048,576 inserts at random positions |
| `BitSet contains 1M random` | 1,048,576 tests at the same positions, counting the hits |
| `BitSet union 1M bits` | one `union_with` of two random sets |
| `BitSet count 1M bits` | one `count()` of a random set, half its bits set |
| `BitSet walk 1% of 1M` | a walk of a set with 1% of its bits set, summing the elements |
| `BitSet walk 50% of 1M` | a walk of the random set, summing the elements |

The parity target is a ratio of 1 or more against the three contenders in both flag sets. If a row falls short, the run is reported as it is instead of adding code. The dense walk is the likely one: across rebuilds of the same prototype code, both std's and Rust's dense walks moved between 0.40 and 0.75 ns per element with the code's layout, and Rust's sat at the low end more often at `-march=x86-64-v3` (Addendum: Measurements).

### `tests/run.sh`'s widest x86-64 run adds AVX-512 VPOPCNTDQ

The x86-64-v4 entry of `tests/run.sh` gets `avx512_vpopcntdq` in its `/proc/cpuinfo` list and `-mavx512vpopcntdq` in its flags. So `make test` has one run where the flags make `vpopcntq` the constant choice, as the decision that each wider path has a test that fails when it does not run asks ([.agents/ssot/simd-in-std.md](.agents/ssot/simd-in-std.md)). No machine loses the run: every processor with VPCLMULQDQ and AVX-512, which the entry already needs, also has VPOPCNTDQ.[^vpopcnt-cpus] The two runs with `COVE_STD_NO_RUNTIME_SIMD` come from plan std-text-speed.

### Test runs cover each kernel and each choice

`popcount_test.cove` follows std-text-speed's kernel tests. On x86-64 it calls every kernel the processor has, by name, against the portable loop, since a test file reaches the module's statics. It computes `flags`, its own reading of the build's flags, by the same `#if` chain, and checks `FLAGS_KERNEL` against it in every build. It computes `want`: `flags` under `#if (defined(__AVX512VPOPCNTDQ__) && defined(__AVX512F__)) || defined(COVE_STD_NO_RUNTIME_SIMD)`, else the widest kernel `__builtin_cpu_supports("avx512vpopcntdq")` and `("avx2")` allow; and checks `kernel_kind()` against `want`. A misspelt macro in the leaf therefore fails the test.

| Run of `tests/std` (x86-64) | `FLAGS_KERNEL` | `kernel_kind()` |
| --- | --- | --- |
| debug, `--release`, `-UNDEBUG`, UBSan (no flags) | SSE2 | asked: VPOPCNTDQ, AVX2 or SSE2 |
| `-march=x86-64-v2` | SSE2 | asked |
| `-march=x86-64-v3 -mpclmul` | AVX2 | asked: VPOPCNTDQ or AVX2 |
| `-march=x86-64-v4 -mvpclmulqdq -mavx512vpopcntdq` (this plan adds the last flag) | VPOPCNTDQ | constant VPOPCNTDQ |
| `-DCOVE_STD_NO_RUNTIME_SIMD` (std-text-speed) | SSE2 | constant SSE2 |
| `-march=x86-64-v2 -mpclmul -DCOVE_STD_NO_RUNTIME_SIMD` (std-text-speed) | SSE2 | constant SSE2 |

Every kernel runs in every run on a processor that has it. The constant AVX2 choice, `-march=x86-64-v3` with the macro, has no run of its own: its two halves are checked apart, `FLAGS_KERNEL` being AVX2 in the `-march=x86-64-v3` run and `kernel_kind()` returning `FLAGS_KERNEL` under the macro in the macro runs. The prototype ran that build too. On AArch64 and RISC-V 64 the test checks only `popcount::count` against the portable loop, which it is.

---

## Public API

```cove
// lib/std/bitset.cove — module std::bitset
import std::libc::stddef { size_t };
import std::error { Error };
export { size_t, Error };

enum : size_t {
    WORD_BITS = 64,        // bits per word
    NOT_FOUND = SIZE_MAX,  // find's and a walk's result when no element is left
    SUBSET_BLOCK = 16,     // words is_subset tests at once
};

inline size_t words_for(size_t n);    // internal: the words that hold n bits; not static, as inline methods call it

struct Iter {                         // a walk over a BitSet's elements; private fields
    const uint64_t *_words;
    size_t _end;
    size_t _base;
    uint64_t _bits;
}

impl Iter {
    inline size_t next();             // the next element, or NOT_FOUND after the last
}

struct BitSet {                       // private fields; a zero-initialized BitSet has size 0
    uint64_t *_words;
    size_t _size;
    size_t _cap;
    const Allocator *_alloc;
}

impl BitSet {
    static Self make(const Allocator *alloc);
    size_t size() const;
    Error resize(size_t n);
    inline void insert(size_t i);              // debug assert(i < size())
    inline void remove(size_t i);              // debug assert(i < size())
    inline void flip(size_t i);                // debug assert(i < size())
    inline bool contains(size_t i) const;      // debug assert(i < size())
    size_t count() const;
    size_t find(size_t from) const;            // the smallest element >= from, or NOT_FOUND
    inline Iter iter() const;
    void union_with(const BitSet *other);      // debug assert: same size
    void intersect_with(const BitSet *other);  // debug assert: same size
    void difference_with(const BitSet *other); // debug assert: same size
    bool is_subset(const BitSet *other) const; // debug assert: same size
    void clear();                              // removes every element, keeps the size
    void free();
}

impl ops::Eq for BitSet {
    bool equals(const Self *other) const;      // same size and same elements; `==` and `!=` call it
}
```

```cove
// lib/std/bitset/popcount.cove, popcount/portable.cove, popcount.x86_64.cove — module std::bitset::popcount
export { size_t, stdint::uint64_t };

size_t count(const uint64_t *words, size_t n);      // the set bits of n words; words needs only uint64_t's alignment
```

```cove
// popcount.x86_64.cove only, for its test (a test file reaches a module's statics)
enum Kernel { KERNEL_SSE2, KERNEL_AVX2, KERNEL_VPOPCNTDQ };
static constexpr Kernel FLAGS_KERNEL = …;           // by #if on the flags
static inline Kernel kernel_kind();
static size_t count_sse2(const uint64_t *words, size_t n);
[[gnu::target("avx2")]] static size_t count_avx2(const uint64_t *words, size_t n);
[[gnu::target("avx512f,avx512vpopcntdq")]] static size_t count_vpopcntdq(const uint64_t *words, size_t n);
```

---

## Implementation

The prototype's files are the reference: `/tmp/claude-1000/s/900594461387/scratchpad/plan-std-bit-set-work/lib/std/bitset.cove` and `…/lib/std/bitset/` (scratch, not kept). The snippets below are the parts that are not obvious.

### `lib/std/bitset.cove`

Header comment and imports, after the license header:

```cove
// std::bitset: BitSet, a set of the integers below its size, a bit each in 64-bit words from an allocator; see the
// standard library reference, docs/std/bitset.md in the Cove repository. It grows through list::grow, as String does.
import std::libc::stddef { size_t };
import std::libc::stdint;
import std::libc::assert;
import std::libc::string;    // memset, memcmp
import std::error { Error };
import std::mem { Allocator };
import std::ops;
import std::list;
import std::bitset::popcount;
// Importers get size_t and bitset::Error, the result of resize, with its methods.
export { size_t, Error };
```

The constants, each with its reason, then `words_for`:

```cove
enum : size_t {
    WORD_BITS = 64,           // bits per word: the set's words are uint64_t, the widest integer every target loads at once
    NOT_FOUND = SIZE_MAX,     // find's and a walk's result when no element is left: no set has that many bits
    SUBSET_BLOCK = 16,        // words is_subset tests at once, in vectors: fewer measured slower, as a test per word did
};

/** The words that hold `n` bits. Internal to BitSet, not static so that its inline methods may call it. */
inline size_t words_for(size_t n) { return n / WORD_BITS + (n % WORD_BITS != 0); }
```

`words_for` is not `static` because `iter()` is `inline`, and an inline function is copied into the modules that call it, where a static of its own module is out of reach (spec 7.5). The prototype hit that error. `map::Table` is exported as internal for the same reason ([.agents/ssot/maps.md](.agents/ssot/maps.md)).

`Iter`, before `BitSet`:

```cove
/**
 * A walk over a `BitSet`'s elements in increasing order, from its `iter()`: `next()` gives each one, then `NOT_FOUND`.
 * It holds a copy of the set's word pointer, so it is valid until the set is resized or freed.
 */
struct Iter {
    const uint64_t *_words;    // the set's words
    size_t _end;               // the bits of the words in use: a multiple of WORD_BITS
    size_t _base;              // the first bit of the word being walked; one word before bit 0 at the start
    uint64_t _bits;            // that word's elements not yet returned
}

impl Iter {
    /** The next element, or `NOT_FOUND` after the last. */
    inline size_t next() {
        while (self._bits == 0) {
            self._base += WORD_BITS;    // the first time, from one word before bit 0 to bit 0

            if (self._base >= self._end) {
                return NOT_FOUND;
            }

            self._bits = self._words[self._base / WORD_BITS];
        }

        size_t i = self._base + (size_t)__builtin_ctzll(self._bits);
        self._bits &= self._bits - 1;    // drops the lowest element
        __builtin_assume(i != NOT_FOUND);    // an element: the caller's test for NOT_FOUND folds away

        return i;
    }
}
```

`BitSet::iter()` is `return (Iter){ self._words, words_for(self._size) * WORD_BITS, (size_t)0 - WORD_BITS, 0 };`. An empty set (`_end` 0, `_words` null) ends at the first `next()` without reading a word.

`resize`:

```cove
    /**
     * Makes the set hold the integers below n: those from `size()` up start absent, and those from n up are removed.
     * Growing past the block allocates at least twice its words; an Error and no change on failure.
     */
    Error resize(size_t n) {
        size_t have = words_for(self._size);
        size_t need = words_for(n);

        if (need > self._cap) {
            size_t cap = need > 2 * self._cap ? need : 2 * self._cap;
            void *block, Error e = list::grow(self._alloc, self._words, 0, self._cap, cap, sizeof(uint64_t),
                                              alignof(uint64_t));

            if (e.failed()) {
                return e;
            }

            self._words = block;
            self._cap = cap;
        }

        if (need > have) {
            memset(self._words + have, 0, (need - have) * sizeof(uint64_t));
        }

        if (n < self._size && n % WORD_BITS != 0) {
            self._words[n / WORD_BITS] &= ~(uint64_t)0 >> (WORD_BITS - n % WORD_BITS);    // keeps the bits below n
        }

        self._size = n;

        return (Error){};
    }
```

`list::grow` with `len` 0 allocates a new block when `_cap` is 0 and resizes the block otherwise, so no words are copied twice. A request too large for `PTRDIFF_MAX` bytes gets `OUT_OF_MEMORY` from `grow`'s own check. The doubling keeps a loop of `resize(size() + 1)` amortized O(1) per call.[^doubling]

The single-element methods each have a debug `assert(i < self._size);` and one statement on `self._words[i / WORD_BITS]`: `|= (uint64_t)1 << (i % WORD_BITS)`, `&= ~(...)`, `^= ...`, and for `contains`, `return (self._words[i / WORD_BITS] >> (i % WORD_BITS) & 1) != 0;`.

`find(from)`: return `NOT_FOUND` if `from >= self._size`. Otherwise mask word `from / WORD_BITS` with `~(uint64_t)0 << (from % WORD_BITS)`, then step to the next words while the masked word is 0, returning `NOT_FOUND` at the last word in use, and finally `k * WORD_BITS + ctz(bits)`.

The three in-place operations, shown for `union_with`:

```cove
    /** Adds every element of `*other`, whose size is this set's; only debug builds check the sizes. */
    void union_with(const BitSet *other) {
        assert(other._size == self._size);    // debug builds only
        uint64_t *w = self._words;    // in locals: a store through w could change self's fields, which are uint64_t too
        const uint64_t *o = other._words;
        size_t n = words_for(self._size);

        for (size_t k = 0; k < n; k++) {
            w[k] |= o[k];
        }
    }
```

`intersect_with` has `w[k] &= o[k];` and `difference_with` has `w[k] &= ~o[k];`, each with its own doc comment (Public API). `s.union_with(&s)` is allowed: the two pointers may be equal, and the C compiler's vector loop checks for overlap at run time.

`is_subset`:

```cove
    /** Whether every element is in `*other`, whose size is this set's; only debug builds check the sizes. */
    bool is_subset(const BitSet *other) const {
        assert(other._size == self._size);    // debug builds only
        const uint64_t *w = self._words;
        const uint64_t *o = other._words;
        size_t n = words_for(self._size);
        size_t k = 0;

        for (; n - k >= SUBSET_BLOCK; k += SUBSET_BLOCK) {
            uint64_t outside = 0;    // the block's elements that *other lacks

            for (size_t j = k; j < k + SUBSET_BLOCK; j++) {
                outside |= w[j] & ~o[j];
            }

            if (outside != 0) {
                return false;
            }
        }

        uint64_t outside = 0;    // the last words' elements that *other lacks

        for (; k < n; k++) {
            outside |= w[k] & ~o[k];
        }

        return outside == 0;
    }
```

`clear()` calls `memset` on the words in use only when `_size` is not 0, since `_words` may be null. `free()` is `List::free` with `uint64_t` for `T` and `_size` for `_len`. `equals` is `self._size == other._size && (self._size == 0 || memcmp(self._words, other._words, words_for(self._size) * sizeof(uint64_t)) == 0)`; the size test keeps null pointers away from `memcmp`.

### `lib/std/bitset/popcount/portable.cove`

```cove
// std::bitset::popcount::portable: the set bits of an array of 64-bit words, a word at a time; see the standard
// library reference, docs/std/bitset.md in the Cove repository. std::bitset::popcount passes it on where no target file
// replaces it: the C compiler turns the loop into Neon's `cnt` on AArch64, and into `popcnt` or `vpopcntq` where a
// target's flags allow them.
import std::libc::stddef { size_t };
import std::libc::stdint;
// Importers get size_t and popcount::uint64_t, the types of count's parameters and result.
export { size_t, stdint::uint64_t };

/** The set bits of the `n` words at `words`, which need only uint64_t's alignment. */
size_t count(const uint64_t *words, size_t n) {
    size_t bits = 0;

    for (size_t i = 0; i < n; i++) {
        bits += (size_t)__builtin_popcountll(words[i]);
    }

    return bits;
}
```

### `lib/std/bitset/popcount.cove`

The header comment, then `import std::bitset::popcount::portable;` and `export std::bitset::popcount::portable;`, as `lib/std/map/group.cove`. The comment says that `popcount.x86_64.cove` (Harley–Seal over 32-byte vectors in SSE2 or AVX2, or `vpopcntq`, chosen as std's x86-64 kernels are) stands in for this file with the same exported names and signatures.

### `lib/std/bitset/popcount.x86_64.cove`

After the license header, the header comment and the file, as the prototype has them:

```cove
// std::bitset::popcount on x86-64: the set bits of an array of 64-bit words, by one of three kernels compiled into every
// build: Harley–Seal's carry-save adders over 16 vectors of four words a step (Muła, Kurz and Lemire, "Faster population
// counts using AVX2 instructions", 2018) in SSE2 pairs or in AVX2, or AVX-512's vpopcntq. The build's flags choose where
// they enable the widest; otherwise each call asks the processor for a wider kernel than the flags', unless the build
// defines COVE_STD_NO_RUNTIME_SIMD. See docs/std/bitset.md in the Cove repository.
import std::libc::stddef { size_t };
import std::libc::stdint;
import std::libc::string;    // memcpy
import std::types::vector { Vec4u64 };
import c "immintrin.h" { __m512i };
// Importers get size_t and popcount::uint64_t, the types of count's parameters and result.
export { size_t, stdint::uint64_t };

enum : size_t {
    LANES = 4,              // words per vector: 32 bytes, one AVX2 register or two SSE2 ones
    BLOCK = 16 * LANES,     // words Harley–Seal takes a step: 16 vectors, which the adders fold into one of weight 16
};

/** The kernels of `count`, narrowest first. */
enum Kernel {
    KERNEL_SSE2,         // Harley–Seal in SSE2 pairs: every x86-64 processor
    KERNEL_AVX2,         // Harley–Seal in AVX2 registers
    KERNEL_VPOPCNTDQ,    // AVX-512's vpopcntq, eight words an instruction
};

#if defined(__AVX512VPOPCNTDQ__) && defined(__AVX512F__)
static constexpr Kernel FLAGS_KERNEL = KERNEL_VPOPCNTDQ;    // the widest kernel the build's flags enable
#elif defined(__AVX2__)
static constexpr Kernel FLAGS_KERNEL = KERNEL_AVX2;
#else
static constexpr Kernel FLAGS_KERNEL = KERNEL_SSE2;
#endif

/** The kernel `count` runs: the flags' when it is the widest or run-time selection is off, else the processor's widest. */
static inline Kernel kernel_kind() {
#if (defined(__AVX512VPOPCNTDQ__) && defined(__AVX512F__)) || defined(COVE_STD_NO_RUNTIME_SIMD)
    return FLAGS_KERNEL;
#else
    if (__builtin_cpu_supports("avx512vpopcntdq")) {
        return KERNEL_VPOPCNTDQ;
    }

    return __builtin_cpu_supports("avx2") ? KERNEL_AVX2 : FLAGS_KERNEL;
#endif
}

/**
 * A carry-save adder: adds `*b` and `*c` to `*sum`, bit by bit, leaving the sum bits in `*sum` and the carries in
 * `*carry`. Pointers, so no vector of 32 bytes is passed by value without AVX, which changes the C ABI.
 */
static inline void add(Vec4u64 *carry, Vec4u64 *sum, const Vec4u64 *b, const Vec4u64 *c) {
    Vec4u64 half = *sum ^ *b;
    *carry = (*sum & *b) | (half & *c);
    *sum = half ^ *c;
}

/** Adds the two vectors at `words`, which need only uint64_t's alignment, to `*sum`, as `add` does. */
static inline void add_words(Vec4u64 *carry, Vec4u64 *sum, const uint64_t *words) {
    Vec4u64 b;
    Vec4u64 c;
    memcpy(&b, words, sizeof(b));
    memcpy(&c, words + LANES, sizeof(c));
    add(carry, sum, &b, &c);
}

/** The set bits of the four words of `*v`; called once per block. */
static inline size_t lanes(const Vec4u64 *v) {
    Vec4u64 w = *v;

    return (size_t)(__builtin_popcountll(w[0]) + __builtin_popcountll(w[1]) + __builtin_popcountll(w[2])
                    + __builtin_popcountll(w[3]));
}

/** Harley–Seal over the `n` words at `words`, in the instructions of the kernel that inlines it. */
static inline size_t harley_seal(const uint64_t *words, size_t n) {
    Vec4u64 ones = {};
    Vec4u64 twos = {};
    Vec4u64 fours = {};
    Vec4u64 eights = {};
    Vec4u64 twos_a;
    Vec4u64 twos_b;
    Vec4u64 fours_a;
    Vec4u64 fours_b;
    Vec4u64 eights_a;
    Vec4u64 eights_b;
    Vec4u64 sixteens;
    size_t sixteen_count = 0;    // the bits of weight 16, counted once per block
    size_t i = 0;

    for (; n - i >= BLOCK; i += BLOCK) {
        const uint64_t *p = words + i;
        add_words(&twos_a, &ones, p);
        add_words(&twos_b, &ones, p + 2 * LANES);
        add(&fours_a, &twos, &twos_a, &twos_b);
        add_words(&twos_a, &ones, p + 4 * LANES);
        add_words(&twos_b, &ones, p + 6 * LANES);
        add(&fours_b, &twos, &twos_a, &twos_b);
        add(&eights_a, &fours, &fours_a, &fours_b);
        add_words(&twos_a, &ones, p + 8 * LANES);
        add_words(&twos_b, &ones, p + 10 * LANES);
        add(&fours_a, &twos, &twos_a, &twos_b);
        add_words(&twos_a, &ones, p + 12 * LANES);
        add_words(&twos_b, &ones, p + 14 * LANES);
        add(&fours_b, &twos, &twos_a, &twos_b);
        add(&eights_b, &fours, &fours_a, &fours_b);
        add(&sixteens, &eights, &eights_a, &eights_b);
        sixteen_count += lanes(&sixteens);
    }

    size_t bits = 16 * sixteen_count + 8 * lanes(&eights) + 4 * lanes(&fours) + 2 * lanes(&twos) + lanes(&ones);

    for (; i < n; i++) {    // the words after the last block, indexed: words may be null when n is 0
        bits += (size_t)__builtin_popcountll(words[i]);
    }

    return bits;
}

/** Harley–Seal in SSE2 pairs. */
static size_t count_sse2(const uint64_t *words, size_t n) { return harley_seal(words, n); }

/** Harley–Seal in AVX2 registers. */
[[gnu::target("avx2")]] static size_t count_avx2(const uint64_t *words, size_t n) { return harley_seal(words, n); }

/** vpopcntq over 8 words a step, in two chains, then the rest a word at a time. */
[[gnu::target("avx512f,avx512vpopcntdq")]] static size_t count_vpopcntdq(const uint64_t *words, size_t n) {
    __m512i even = _mm512_setzero_si512();    // two sums, so one add does not wait on the other
    __m512i odd = _mm512_setzero_si512();
    size_t i = 0;

    for (; n - i >= 16; i += 16) {    // 16: two vectors of 8 words
        even = _mm512_add_epi64(even, _mm512_popcnt_epi64(_mm512_loadu_si512(words + i)));
        odd = _mm512_add_epi64(odd, _mm512_popcnt_epi64(_mm512_loadu_si512(words + i + 8)));
    }

    size_t bits = (size_t)_mm512_reduce_add_epi64(_mm512_add_epi64(even, odd));

    for (; i < n; i++) {    // indexed: words may be null when n is 0
        bits += (size_t)__builtin_popcountll(words[i]);
    }

    return bits;
}

/** The set bits of the `n` words at `words`, which need only uint64_t's alignment, by `kernel_kind()`'s kernel. */
size_t count(const uint64_t *words, size_t n) {
    switch (kernel_kind()) {
    case KERNEL_VPOPCNTDQ:
        return count_vpopcntdq(words, n);
    case KERNEL_AVX2:
        return count_avx2(words, n);
    case KERNEL_SSE2:
        return count_sse2(words, n);
    }

    return count_sse2(words, n);
}
```

Four details are load-bearing:

- **No vector passes by value.** clang warns (`-Wpsabi`) when a function without AVX takes or returns a 32-byte vector, and the documents' examples compile with `-Werror`. Every helper takes pointers, and `lanes` returns a `size_t`. The prototype built a program using `BitSet::count` with `tests/run.sh`'s strict flags at default flags, with `-DCOVE_STD_NO_RUNTIME_SIMD`, and with `-march=x86-64-v4 -mavx512vpopcntdq`, with no diagnostic.
- **`harley_seal` has no target attribute and is `static inline`.** clang inlines a function without a target into one with a wider target, never the other way, so both `count_sse2` and `count_avx2` inline it and each compiles it with its own instructions. Do not give `add`, `add_words`, `lanes` or `harley_seal` a target attribute.
- **The tails index `words[i]`.** For an empty set `words` is null, and C23 leaves `null + 0` undefined, which the UBSan run of `tests/std` reports. The loop conditions are `n - i >= …`, not `i + … <= n`, so they cannot overflow.
- **`kernel_kind` asks only for wider kernels than the flags'.** Under `-march=x86-64-v3` without the macro, a processor without VPOPCNTDQ gets `FLAGS_KERNEL`, AVX2, from the last line. `FLAGS_KERNEL`, `kernel_kind` and the kernels are `static`: `count` is the file's only export, and the test reaches the statics.

`#if` at file scope and `[[gnu::target]]` kernels follow `crc32.x86_64.cove` and plan std-text-speed's `scan.x86_64.cove`. The weights 16, 8, 4 and 2 are Harley–Seal's: each counter vector holds the bits of that weight.

---

## Ordered Implementation Steps

Three plans are implemented first. Plan std-iteration-convention creates `.agents/ssot/iteration.md`, whose bit-set row this plan follows, and `map::Iter`, whose shape `bitset::Iter` copies. Plan std-text-speed sets the rule `kernel_kind()` follows, defines `COVE_STD_NO_RUNTIME_SIMD`, adds the two `tests/run.sh` runs with it, and rewrites the Instruction sets section of `docs/build.md` and the run-time paragraph of `.agents/ssot/simd-in-std.md` that this plan extends. Plan bench-compare-zig adds `bench/compare/zig/compare.zig` and the Zig library the harness links.

1. **`lib/std/bitset/popcount/portable.cove`:** create it as Implementation gives, with the license header. Check: `grep -c '__builtin_popcountll' lib/std/bitset/popcount/portable.cove` gives 1.
2. **`lib/std/bitset/popcount.cove`:** create it, after `lib/std/map/group.cove`.
3. **`lib/std/bitset/popcount.x86_64.cove`:** create it as Implementation gives. Check: `grep -c '^#if\|^#elif\|^#else\|^#endif' lib/std/bitset/popcount.x86_64.cove` gives 7 (the `FLAGS_KERNEL` chain's four lines and `kernel_kind`'s three), and `grep -c 'COVE_STD_NO_RUNTIME_SIMD' lib/std/bitset/popcount.x86_64.cove` gives at least 1.
4. **`lib/std/bitset.cove`:** create it: header, constants, `words_for`, `Iter`, `BitSet` with the methods in the order of Public API, and `impl ops::Eq for BitSet`, as Implementation gives. Every declaration has a doc comment written by `docs/std/README.md`'s rules, and every enum constant a trailing comment with its reason. Check: `grep -c '^    /\*\*' lib/std/bitset.cove` is at least 17, one per method.
5. **Size check:** Verification, item 1.
6. **`tests/std/source/bitset/popcount_test.cove`:** create it, after `tests/std/source/map/group_test.cove`'s shape (its own xorshift64 generator). Tests:
    - `counts_match_the_portable_loop`: 1,000 words of `next() & next()` (a quarter of the bits set). For every start from 0 to 3 and every length from 0 to 200, then every 97th length up to the end, `popcount::count` equals `portable::count`. The starts make the pointer unaligned to 16 and 32 bytes, and the lengths cross the 64-word block.
    - `counts_full_words`: 1,000 words of `UINT64_MAX` count 64,000, through both functions.
    - `each_kernel_matches_the_portable_loop` (x86-64 only, inside `#if defined(__x86_64__)`): the words and lengths of the first test through `popcount::count_sse2`, and through `count_avx2` and `count_vpopcntdq` where `__builtin_cpu_supports("avx2")` and `("avx512vpopcntdq")` say the processor has them, each equal to `portable::count`.
    - `the_flags_choose_the_kernel` (x86-64 only): `flags` is `KERNEL_VPOPCNTDQ` under `#if defined(__AVX512VPOPCNTDQ__) && defined(__AVX512F__)`, `KERNEL_AVX2` under `#elif defined(__AVX2__)`, else `KERNEL_SSE2`; `test::equal<int>(popcount::FLAGS_KERNEL, flags)`.
    - `the_processor_widens_the_kernel` (x86-64 only): `want` is `flags` under `#if (defined(__AVX512VPOPCNTDQ__) && defined(__AVX512F__)) || defined(COVE_STD_NO_RUNTIME_SIMD)`; otherwise `KERNEL_VPOPCNTDQ` if the processor has `avx512vpopcntdq`, else `KERNEL_AVX2` if it has `avx2`, else `flags`; `test::equal<int>(popcount::kernel_kind(), want)`. On other targets `popcount::count` is `portable::count`, which the first two tests already cover.
7. **`tests/std/source/bitset_test.cove`:** create it with the rows of Expected Behaviour that are not marked by hand, and `[[bench]]`es `counts_1m_bits`, `walks_a_sparse_set` and `walks_a_dense_set` (std::bench, as `map_test.cove`'s benches; each iteration one `count()` or one walk summing its elements into a static that `bench::keep` reads after the loop).[^keep-sum]
8. **Run std's tests:** in `tests/std`, under `flock /tmp/claude-1000/s/900594461387/scratchpad/heavy.lock`: `cove test`, `cove test --release`, `cove test --release --cflag -UNDEBUG --cflag -march=x86-64-v3`, `cove test --release --cflag -UNDEBUG --cflag -march=x86-64-v4 --cflag -mavx512vpopcntdq` where `/proc/cpuinfo` lists `avx512_vpopcntdq`, `cove test --release --cflag -UNDEBUG --cflag -DCOVE_STD_NO_RUNTIME_SIMD`, and `cove test --release --cflag -UNDEBUG --cflag -march=x86-64-v3 --cflag -DCOVE_STD_NO_RUNTIME_SIMD`, the constant AVX2 choice no run of `make test` builds. Expect every test to pass.
9. **`tests/run.sh`:** on top of std-text-speed's two new entries, in the x86-64-v4 `wide` entry (line 191 before that plan), add ` avx512_vpopcntdq` after `avx512vl` and ` -mavx512vpopcntdq` after `-mvpclmulqdq`. In the comment block above (lines 177 to 184 before that plan), after "with VPCLMULQDQ, which make CRC-32's fold_kind the constant 512-bit fold", add "and VPOPCNTDQ, which makes the bit set's `popcount` kernel the constant `vpopcntq` one". In the header comment (line 16), change "x86-64-v4 with VPCLMULQDQ among them for CRC-32's constant 512-bit fold" to "x86-64-v4 with VPCLMULQDQ and VPOPCNTDQ among them for CRC-32's constant 512-bit fold and the bit set's VPOPCNTDQ count". Check: `grep -c 'mavx512vpopcntdq' tests/run.sh` gives 1.
10. **`bench/compare`:** the six comparisons, as Addendum: Comparison says.
11. **Documents**, as Documentation Impact lists them.
12. **Decision files**, as Documentation Impact lists them.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Create | `lib/std/bitset.cove` |
| Create | `lib/std/bitset/popcount.cove` |
| Create | `lib/std/bitset/popcount/portable.cove` |
| Create | `lib/std/bitset/popcount.x86_64.cove` |
| Create | `tests/std/source/bitset_test.cove` |
| Create | `tests/std/source/bitset/popcount_test.cove` |
| Modify | `tests/run.sh` |
| Create | `bench/compare/source/bitset_test.cove` |
| Modify | `bench/compare/source/harness.cove` |
| Modify | `bench/compare/source/foreign.h` |
| Modify | `bench/compare/cxx/compare.cpp` |
| Modify | `bench/compare/rust/Cargo.toml` |
| Modify | `bench/compare/rust/Cargo.lock` |
| Modify | `bench/compare/rust/src/lib.rs` |
| Modify | `bench/compare/zig/compare.zig` |
| Create | `docs/std/bitset.md` |
| Modify | `docs/std/README.md` |
| Modify | `mkdocs.yml` |
| Modify | `README.md` |
| Modify | `docs/tour.md` |
| Modify | `docs/from-c.md` |
| Modify | `docs/rationale.md` |
| Modify | `docs/build.md` |
| Modify | `docs/performance.md` |
| Modify | `CLAUDE.md` |
| Modify | `ROADMAP.md` |
| Create | `.agents/ssot/bit-sets.md` |
| Modify | `.agents/ssot/README.md` |
| Modify | `.agents/ssot/simd-in-std.md` |
| Modify | `.agents/ssot/iteration.md` |

---

## Expected Behaviour

Every row is checked by `cove test` in `tests/std`, except those marked by hand, which Verification checks.

| Case | Result |
| --- | --- |
| `BitSet s = {}` | `size()` 0, `count()` 0, `find(0)` is `NOT_FOUND`, `s.iter().next()` is `NOT_FOUND`, and a counting allocator saw no allocation |
| `s.resize(130)`, then insert 0, 64 and 129, flip 5 twice and flip 7 | `count()` 4; `contains(129)` true, `contains(128)` false |
| that set: `find(1)`, `find(65)`, `find(129)`, `find(130)` | 7, 129, 129, `NOT_FOUND` |
| that set: a walk | 0, 7, 64, 129, then `NOT_FOUND` |
| that set: `resize(100)` | `count()` 3: 129 removed |
| then `resize(200)` | `count()` 3, `contains(129)` false: added integers start absent |
| `remove(7)` on {0, 7, 64} | {0, 64}; `remove` of an absent element changes nothing |
| a set of 64 and of 128 holding every integer | `count()` 64 and 128; a walk gives 0 to 63 (or 127) in order |
| 10,000 random integers inserted into a set of 1,000,000 | `count()` equals the number of distinct ones; a walk gives them sorted, each once; `find(k + 1)` from each gives the next |
| `t` of size 200 holding {0, 7, 64} and `s` equal to it | `s == t`, `s.is_subset(&t)` and `t.is_subset(&s)` |
| then `t.insert(199)` | `s != t`, `s.is_subset(&t)`, not `t.is_subset(&s)` |
| sets of size 2,000 (32 words): `a` {1500}, `b` {} | `a.is_subset(&b)` false (the second 16-word block); `b.is_subset(&a)` true |
| sets of size 1,100 (18 words): `a` {1090}, `b` {} | `a.is_subset(&b)` false (the words after the last block) |
| `t.difference_with(&s)` on {0, 7, 64, 199} and {0, 7, 64} | {199} |
| then `t.union_with(&s)`, then `t.intersect_with(&s)` | {0, 7, 64, 199}, then {0, 7, 64}, equal to `s` |
| `s.union_with(&s)` | `s` unchanged |
| two empty sets of sizes 10 and 20 | `!=`: the sizes differ |
| `s.clear()` | `count()` 0, `size()` unchanged |
| `s.free()`, twice | the counting allocator's frees equal its allocations; the second does nothing; `size()` 0 |
| `resize` through an allocator that fails | `OUT_OF_MEMORY` in `STD`; `size()`, `count()` and the elements unchanged |
| `BitSet::make(&arena_allocator)` resized to 1,000 | its words come from the arena (the allocator's count) |
| `const BitSet *c`: `c.contains(0)`, `c.count()`, `c.iter()`, `c.find(0)` | compile |
| `c.insert(0)` (by hand) | Cove's error for a method that is not const on a `const` receiver |
| `s.contains(s.size())` in a debug build (by hand) | the assert fails, printing its Cove condition |
| `popcount::count` against `portable::count` on random words, starts 0 to 3, lengths 0 to 200 and every 97th to 1,000 | equal |
| 1,000 words of `UINT64_MAX` | 64,000 |
| x86-64: `count_sse2`, and `count_avx2` and `count_vpopcntdq` where the processor has them, on the same words | equal to `portable::count` |
| x86-64, no flags, no macro, on the Ryzen 9 7900 | `FLAGS_KERNEL` is `KERNEL_SSE2`, `kernel_kind()` `KERNEL_VPOPCNTDQ` |
| x86-64, `-march=x86-64-v3`, no macro, on a processor with AVX2 but not VPOPCNTDQ | `FLAGS_KERNEL` and `kernel_kind()` both `KERNEL_AVX2` |
| x86-64, `-DCOVE_STD_NO_RUNTIME_SIMD` | `kernel_kind()` is `FLAGS_KERNEL`: `KERNEL_SSE2`, or `KERNEL_AVX2` with `-march=x86-64-v3` |
| x86-64, `-march=x86-64-v4 -mavx512vpopcntdq` | `FLAGS_KERNEL` and `kernel_kind()` both `KERNEL_VPOPCNTDQ` |
| the documents' example `visited.cove` under the strict C flags | prints `7 odd multiples of 7: 7 21 35 49 63 77 91` |
| the generated C of a walk at `-O2` (by hand) | an inner loop of `tzcnt`, an add and a clear of the lowest bit, with no compare against `NOT_FOUND` |

---

## Verification

1. **Size:** `git diff --numstat main -- lib/std` gives at most 475 added lines in all. `git diff -U0 main -- lib/std | grep '^+[^+]' | grep -v '^+\s*$' | grep -v '^+\s*//' | grep -v '^+\s*/\?\*' | wc -l` gives at most 305.
2. **Tests:** step 8's runs. Then `make test`, through the guard, as the user's guarded-test-runs rule says. It runs std's tests under UBSan, with `-march=x86-64-v2`, `-march=x86-64-v3 -mpclmul` and `-march=x86-64-v4 -mvpclmulqdq -mavx512vpopcntdq` (or a `SKIP` line naming the missing features), with std-text-speed's `-DCOVE_STD_NO_RUNTIME_SIMD` and `-march=x86-64-v2 -mpclmul -DCOVE_STD_NO_RUNTIME_SIMD`, and on AArch64 and RISC-V 64 under QEMU, and builds `docs/std/bitset.md`'s `visited.cove` with the strict flags. It runs `tests/project/test_vscode.sh`, which finds a doc comment on every new declaration the default flags keep.
3. **The generated walk, by hand:** in a scratch project outside the repository, write `size_t sum(const BitSet *s)`, which sums a walk's elements. Build it with `cove build --release` under the lock and disassemble `main__sum` (`objdump -d -M intel`). Expect an inner loop of `tzcnt` (shown as `tzcnt` or `rep bsf`), an `add` or `or` of the base, and `blsr` or `lea`+`and`, closed by a `jne`. Expect no `cmp` with `0xffffffffffffffff` in it.
4. **Comparisons:** `flock … make bench-compare`. Its same-answer test `bit_sets_alike` and `inputs_have_one_layout` must pass. Only the six `BitSet` rows of each flag set, with their C++, Rust and Zig contenders, go into `docs/performance.md`'s tables, as printed; the rest of the page stays as it is, since one full refresh of it runs at the end of the implementation stack (user decision 9). Check every figure this plan writes into `docs/build.md`, `docs/rationale.md` and `docs/std/bitset.md` against the same run, and correct it to the run where they differ. The parity target is a ratio of 1 or more against `std::bitset (C++)`, `bit-set (Rust)` and `DynamicBitSet (Zig)` in both flag sets. Report any row below it with the run.
5. **Greps:** `grep -n 'std/bitset.md' mkdocs.yml docs/std/README.md` gives one line each. `grep -rn 'bit set' ROADMAP.md` shows the item marked done.

---

## Documentation Impact

- **`docs/std/bitset.md`** (new), shaped as `docs/std/set.md`:
    - Intro: what `BitSet` is, its range and elements, its allocator and `Error`, and what `import std::bitset;` passes on (`size_t`, `Error`).
    - The whole-file example `// visited.cove` below, which the prototype built and ran with the strict flags.
    - A names table: `BitSet` ("a set of the integers below its size, a bit each, 32 bytes on 64-bit targets; its fields are private, and a zero-initialized set has size 0"), `bitset::Iter` ("a walk over the elements, from `iter()`; its fields are private"), `NOT_FOUND`, `WORD_BITS`, `SUBSET_BLOCK`, and `size_t`, `Error` passed on.
    - A methods table with Does, Cost and Result columns, one row per method of Public API, `it.next()` included. Costs: `insert`, `remove`, `flip`, `contains` "a load, a shift and a store (or a test)"; `count()` "a pass over the words: on x86-64 `vpopcntq` or Harley–Seal (one popcount per 64 words), chosen by the flags and, unless `COVE_STD_NO_RUNTIME_SIMD` is defined, by the processor; elsewhere a popcount per word"; `union_with` and the other two "a pass over both sets' words, vectorized"; `is_subset` "a pass, vectorized, ending at the first 16-word block with an element `*other` lacks"; `==` "a compare of the sizes, then `memcmp`"; `find` "a mask, then a load and a test per word until one holds an element"; `it.next()` "a test, a `ctz` and an add; at each word, a load"; `resize` "a compare; when it grows past the block, `list::grow`, then a `memset` of the added words".
    - Bullets: elements outside `size()` are a debug `assert`; the same-size rule of the binary operations; the walk's validity and that an insert or removal during it may or may not be seen; a `BitSet` has one owner, as a `List`; a fixed-size set is a `BitSet` resized once, from an arena to avoid the heap, since `BitSet<N>` needs integer type parameters (spec section 9); `count()`'s choice of kernel at run time on x86-64, and that `-DCOVE_STD_NO_RUNTIME_SIMD` in `[build]`'s `cflags` turns it off.
    - "How it works": the words, the rule that bits from `size()` up are 0, and the kernels of `std::bitset::popcount` on x86-64, chosen as [Instruction sets](../build.md#instruction-sets) says, with `popcount::count(words, n)` usable on any array of words.

    ```cove
    // visited.cove
    import std::bitset { BitSet, NOT_FOUND };
    import std::io;

    int main() {
        BitSet seen = {};

        if (seen.resize(100).failed()) {
            return 1;
        }

        for (size_t i = 0; i < 100; i += 7) {
            seen.insert(i);
        }

        BitSet odd = {};

        if (odd.resize(100).failed()) {
            seen.free();

            return 1;
        }

        for (size_t i = 1; i < 100; i += 2) {
            odd.insert(i);
        }

        seen.intersect_with(&odd);
        io::printf("%zu odd multiples of 7:", seen.count());
        auto it = seen.iter();

        for (size_t i = it.next(); i != NOT_FOUND; i = it.next()) {
            io::printf(" %zu", i);
        }

        io::printf("\n");
        seen.free();
        odd.free();

        return 0;
    }
    ```

- **`docs/std/README.md`:** after the `std::set` line (line 33), add "- [`std::bitset`](bitset.md), bit sets: `BitSet`, a set of the integers below its size in 64-bit words, with a vectorized count."
- **`mkdocs.yml`:** after `- std/set.md` (line 79), add `- std/bitset.md`.
- **`README.md`:** in the feature list (line 84), add `std::bitset` after `std::set`.
- **`docs/tour.md`:** in the list of line 831, add `std::bitset` after `std::set`. After the Maps bullet (line 481), add: "- **Bit sets:** `import std::bitset;` gives `BitSet`, a set of the integers below its size. `s.resize(n)` returns an `Error` you must use; `s.insert(i)`, `s.contains(i)` and `s.count()` work on it, and `auto it = s.iter();` walks its elements with `it.next()` until `bitset::NOT_FOUND`. [The reference](std/bitset.md) has the details."
- **`docs/from-c.md`:** after line 195, add the row "`uint64_t bits[(n + 63) / 64]` with `bits[i / 64] \|= 1ull << (i % 64)` and a `__builtin_popcountll` loop" | "`BitSet` with `s.insert(i)`, `s.contains(i)` and `s.count()`, `import std::bitset;`" | [The standard library](rationale.md#the-standard-library).
- **`docs/rationale.md`**, The standard library: add `std::bitset`, bit sets, to the module list of the section's first paragraph (line 1386). In Cost, add: "`BitSet::count()` on x86-64 runs AVX-512's `vpopcntq` where the processor has it, else Harley–Seal's carry-save adders, one popcount per 64 words: on 1,048,576 bits, 0.93 µs at default flags on a Ryzen 9 7900, and 2.7 µs with `COVE_STD_NO_RUNTIME_SIMD`, against 6.2 for a popcount per word (2026-12-06; checked against Verification's run)." In Not chosen, add: "- A fixed-size `BitSet<N>`: it needs integer type parameters (spec section 9); a `BitSet` resized once, from an arena, serves meanwhile." and "- Compressed bitmaps such as Roaring: another structure, for sparse sets over a large range, not a replacement for a dense bit set."
- **`docs/build.md`**, Instruction sets: in the paragraph above the table (line 818), change "has target files for x86-64 and AArch64" to "has target files for x86-64 and AArch64 where they pay". In the section as plan std-text-speed leaves it, add two rows to the table before `| any other target |`: "x86-64 without VPOPCNTDQ in the flags (the default, and the `-march=x86-64-vN` levels)" | "for [`BitSet::count`](std/bitset.md), AVX-512's `vpopcntq` where the processor has it, else Harley–Seal over 32-byte vectors in AVX2 where the flags or the processor allow, else in SSE2; with `COVE_STD_NO_RUNTIME_SIMD`, Harley–Seal in the flags' width"; and "x86-64 with flags that enable AVX-512 VPOPCNTDQ (`-march=znver4`, `-march=icelake-server`, `-mavx512vpopcntdq`)" | "`vpopcntq` for `BitSet::count`, chosen by the flags". Add `BitSet::count` to the list of functions that paragraph says ask the processor, and to the list `COVE_STD_NO_RUNTIME_SIMD` turns off.
- **`docs/performance.md`:** intro (line 3): add "bit-set operations" to the list of works. In Contenders, add the rows "`std::bitset<N>` with `_Find_first` and `_Find_next`" | "libstdc++ 13" | "header compiled with the run's flags" | "no", and "`bit_set::BitSet<u64>`" | "bit-set 0.8.0, over bit-vec 0.8.0" | "compiled with the run's flags" | "no"; and add `bit_set.DynamicBitSet` to the Zig row bench-compare-zig adds. Below the table, add: "`boost::dynamic_bitset` is not installed and Rust's `fixedbitset` and `bitvec` are not in cargo's cache, so they are not measured." Add the six `BitSet` rows of Verification's run, item 4, to each flag set's table, as printed, and change nothing else in the tables: the full refresh comes at the end of the stack.
- **`CLAUDE.md`**, Building and testing, the `make test` bullet: change "once with `-march=x86-64-v4 -mvpclmulqdq` on x86-64" to "once with `-march=x86-64-v4 -mvpclmulqdq -mavx512vpopcntdq` on x86-64".
- **`ROADMAP.md`:** in the New modules line (line 65), after "a bit set", add " (done, `plans/implemented/std-bit-set.md`)".
- **`.agents/ssot/bit-sets.md`** (new, shaped as `pools.md`): a summary line. Decisions: the user's decisions above (2026-12-06). Plan choices, "not the user's and open to change": one growable `BitSet` with `size()` and `resize`, growing by `list::grow` and doubling; the names; elements and sizes checked by debug `assert`s; `==` false for different sizes; 64-bit words and the zero-tail rule; `count()` through the leaf `std::bitset::popcount`; `is_subset` in 16-word blocks; `==` by `memcmp`; the walk in `map::Iter`'s shape with `__builtin_assume`; `find(from)`; no `iter_mut()`; `count()`'s three x86-64 kernels chosen by std-text-speed's rule; the contenders `std::bitset`, `bit-set` and Zig's `DynamicBitSet`. Known gap: "Growth needs an explicit `resize`: `insert` never grows the set." (No fixed-size set is a user decision, not a gap.)
- **`.agents/ssot/README.md`:** after the Pools line, add "- [Bit sets](bit-sets.md): `BitSet`, a growable set of the integers below its size, in 64-bit words; `size()` and `resize`, debug `assert`s for range and sizes; `count()` in the leaf `std::bitset::popcount`, by `vpopcntq` or Harley–Seal on x86-64, chosen by the flags, else by the processor unless `COVE_STD_NO_RUNTIME_SIMD`; a walk giving indices, then `NOT_FOUND`; no fixed-size set until integer type parameters."
- **`.agents/ssot/simd-in-std.md`:** in the run-time selection paragraph plan std-text-speed writes, add `popcount::count` to the functions that follow the rule. Add a plan-choices paragraph "(plan `std-bit-set`, 2026-12-06)": the leaf `std::bitset::popcount` with a portable word loop and an x86-64 target file with three kernels, all compiled into every build: Harley–Seal over `Vec4u64`, 32-byte portable vectors, as one `static inline` body inlined into an SSE2 kernel and an `[[gnu::target("avx2")]]` one, and `vpopcntq` under `[[gnu::target("avx512f,avx512vpopcntdq")]]`; no x86-64-v2 kernel, since `popcnt` measured within 4% of SSE2 Harley–Seal; no AArch64 target file, since the portable loop compiles to `cnt`; the test checks `FLAGS_KERNEL` and `kernel_kind()` as std-text-speed's tests do; `tests/run.sh`'s x86-64-v4 run adding `-mavx512vpopcntdq`. In the plan choices of `std-crc32-speed` that name that run, change `-march=x86-64-v4 -mvpclmulqdq` to `-march=x86-64-v4 -mvpclmulqdq -mavx512vpopcntdq`. Known gaps: add "The AArch64 and RISC-V 64 bit-set count runs the portable loop, unmeasured on hardware; Harley–Seal over Neon is untried." and "No run of `make test` builds the bit set's constant AVX2 choice, `-march=x86-64-v3` with `COVE_STD_NO_RUNTIME_SIMD`; its two halves are checked in other runs."
- **`.agents/ssot/iteration.md`** (from plan std-iteration-convention): in the bit-set row's Notes, add "built: `bitset::Iter`, in `map::Iter`'s shape (plan std-bit-set)".

---

## Potential Challenges

- **`Vec4u64` by value in a new helper** brings back clang's `-Wpsabi` warning at default flags, which `-Werror` turns into an error in the documents' builds. Keep every vector behind a pointer, as Implementation shows.
- **The union loop stops vectorizing if the fields are read in the loop.** Keep `w`, `o` and `n` in locals, with the comment that says why.
- **`words_for` made `static`** brings back Cove's error that an inline copy calls a static of its module. Leave it exported, with its "internal" doc comment.
- **Plan std-text-speed must land first.** It defines `COVE_STD_NO_RUNTIME_SIMD`, the two runs that test it and the documents' paragraphs this plan extends; `depends-on` names it. This plan's `tests/run.sh` edit goes onto its version of the wide list.
- **`harley_seal` must stay `static inline` with no target attribute.** clang inlines a function without target features into a `[[gnu::target]]` caller and compiles it with the caller's features, which is how one body gives both the SSE2 and the AVX2 kernel. Given a target of its own, or made out of line, it would compile once, at the build's flags, and `count_avx2` would run SSE2 code.
- **A kernel the default flags do not enable is still compiled.** `count_vpopcntdq` uses `immintrin.h`'s AVX-512 intrinsics inside a function whose target enables them, which clang accepts at any `-march`; the prototype built and ran with `tests/run.sh`'s strict flags at default flags.
- **`bench/compare/zig/compare.zig` must repeat `Inputs`' five new fields** in the same order, or `inputs_have_one_layout` fails on `zig_inputs_size()`.
- **`bench/compare/rust/Cargo.lock` must gain `bit-set` and `bit-vec`.** Run `cargo build --offline --release` once in `bench/compare/rust` without `--locked`, check that the lock adds only those two packages, and commit it. `run.py` builds with `--offline --locked` and lists the crates from the lock in its header.
- **Benchmarks of the dense walk move with code layout** by up to 30%, for Rust's loop as much as std's. Run `make bench-compare` on a quiet machine, and report the row as printed.

---

## Critical Files

- [lib/std/list.cove](lib/std/list.cove): `grow`, and `List<T>`'s fields, `free` and doc comments, which `BitSet` mirrors.
- [lib/std/string.cove:263](lib/std/string.cove#L263): another container growing through `list::grow`.
- [lib/std/map/group.cove](lib/std/map/group.cove), [lib/std/map/group/portable.cove](lib/std/map/group/portable.cove), [lib/std/map/group.x86_64.cove](lib/std/map/group.x86_64.cove): the leaf layout `std::bitset::popcount` copies.
- [lib/std/hash/crc32.x86_64.cove](lib/std/hash/crc32.x86_64.cove) and [lib/std/text/utf8/scan.x86_64.cove](lib/std/text/utf8/scan.x86_64.cove): file-scope `#if` in a target file, and a target file calling its portable sibling.
- [lib/std/text/utf8.cove:110](lib/std/text/utf8.cove#L110): portable vectors loaded with `memcpy`.
- [plans/std-iteration-convention.md](plans/std-iteration-convention.md): `map::Iter`, `__builtin_assume` in `next()`, and the bit-set row of its table.
- [tests/std/source/map/group_test.cove](tests/std/source/map/group_test.cove): the shape of a leaf's test against its portable file.
- [tests/run.sh:191](tests/run.sh#L191): the wide runs.
- [plans/std-text-speed.md](plans/std-text-speed.md): `FLAGS_KERNEL`, `kernel_kind()`, `COVE_STD_NO_RUNTIME_SIMD`, its two runs and its kernel tests, which this plan's leaf and test follow.
- [plans/bench-compare-zig.md](plans/bench-compare-zig.md): `compare.zig`'s `Inputs`, `keep` and loop shape.
- [bench/compare/source/sort_test.cove](bench/compare/source/sort_test.cove), [bench/compare/source/map_test.cove](bench/compare/source/map_test.cove), [bench/compare/source/harness.cove](bench/compare/source/harness.cove), [bench/compare/source/foreign.h](bench/compare/source/foreign.h): the comparison harness and its `Inputs`.
- [docs/std/set.md](docs/std/set.md) and [docs/std/README.md](docs/std/README.md): the reference page's shape and the rules for every module.

---

## Non-Goals

- **A fixed-size bit set**, `BitSet<N>`, `SmallBitSet<C>` or a view over a caller's words: the user decided against one now (decision 6).
- **Growing on `insert`:** a set grows by `resize` only, so `insert` is one store.[^no-autogrow]
- **Symmetric difference, complement, `insert_range`, `intersects`, `union_count`:** not asked for; each is a word loop added the same way when a caller needs it.
- **`hash::Hash` for `BitSet`**, so it can key a `Map`: no caller yet.
- **Batch decoding of a word's elements into an array** (simdjson's `flatten_bits`): it fills a buffer rather than walking, which the iteration convention does not offer.
- **Compressed bitmaps (Roaring, CRoaring):** another structure, for sparse sets over a wide range; a note in the rationale.
- **SIMD for `insert`, `contains`, union, intersection, difference, subset and `==`:** the C compiler's code or glibc's `memcmp` already measured at parity or better.

---

## Addendum: Measurements

2026-12-06, AMD Ryzen 9 7900 (Zen 4, with AVX-512 VPOPCNTDQ), WSL2. Pinned to one core with `taskset -c 2`. A C prototype of the module as Cove lowers it, compiled by clang 20 at `-O2`; C++'s `std::bitset<1048576>` (libstdc++ 13) at `-O2`; Rust's `bit-set` 0.8.0 with `BitSet<u64>`, rustc 1.97.1 (LLVM 22), opt-level 3, fat LTO. All on the same sets of 1,048,576 bits from xorshift64, the median of 15 samples. The prototype's harness and contenders are in `/tmp/claude-1000/s/900594461387/scratchpad/plan-std-bit-set-work/` (scratch, not kept).

**Default flags:**

| Work | std (prototype) | `std::bitset` (C++) | `bit-set` (Rust) |
| --- | --- | --- | --- |
| insert, ns per index | 0.44 | 0.53 | 0.44 |
| contains, ns per index | 0.35 | 0.34 | 0.54 |
| union, µs | 2.09 | 2.64 | 6.6 to 13.5 |
| count, µs | 2.59 (Harley–Seal); 6.23 (word loop) | 6.33 | 7.45 |
| walk 1%, ns per element | 1.18 to 1.35 | 2.36 | 1.18 to 1.35 |
| walk 50%, ns per element | 0.53 to 0.80 | 2.37 | 0.51 to 0.70 |
| `find(i + 1)` loop, 1%, ns per element | 2.2 | — | — |

**`-march=x86-64-v3` (Rust: `-C target-cpu=x86-64-v3`):**

| Work | std (prototype) | `std::bitset` (C++) | `bit-set` (Rust) |
| --- | --- | --- | --- |
| insert, ns per index | 0.38 | 0.46 | 0.44 |
| contains, ns per index | 0.38 | 0.38 | 0.54 |
| union, µs | 1.69 | 1.70 | 6.8 |
| count, µs | 1.77 (Harley–Seal); 2.23 (word loop) | 1.94 | 1.93 |
| walk 1%, ns per element | 1.15 to 1.35 | 2.37 | 1.12 to 1.35 |
| walk 50%, ns per element | 0.49 to 0.58 | 2.50 | 0.40 to 0.55 |

**`-march=x86-64-v4 -mavx512vpopcntdq`:** count took 0.85 µs with the word loop (`vpopcntq`), 1.62 with Harley–Seal, 0.84 for C++ and 0.88 for Rust. So VPOPCNTDQ gets a `vpopcntq` kernel, not Harley–Seal.

**Count by length** (ns; hs-vector is the plan's `Vec4u64` Harley–Seal, hs-intrinsics the paper's SSE2 or AVX2 code):

| Flags | Words | word loop | hs-intrinsics | hs-vector |
| --- | --- | --- | --- | --- |
| default | 64 | 29.7 | 18.6 | 22.6 |
| default | 1,024 | 379 | 179 | 174 |
| default | 16,384 | 6,223 | 2,830 | 2,751 |
| x86-64-v2 | 16,384 | 2,602 | 2,759 | 2,705 |
| x86-64-v3 | 1,024 | 145 | 116 | 121 |
| x86-64-v3 | 16,384 | 2,340 | 1,846 | 1,860 |
| x86-64-v4 + VPOPCNTDQ | 16,384 | 832 | 1,611 | 1,601 |

Below 64 words Harley–Seal runs only its tail, the word loop. At `-march=x86-64-v2`, the hardware `popcnt` and Harley–Seal are within 4%, so the target file does not add a branch for it. Rust's loop at that level, unrolled 8 times, measured 2.07 µs in the harness above, and a C loop with `#pragma clang loop unroll_count(8)` measured 2.45; neither is in bench-compare's flag sets.

**The Cove prototype**, `std::bench` in `cove test --bench`, release profile: insert 0.42 ns per index, contains 0.43, union 2.19 µs (6.74 before the fields moved into locals), count 2.69 µs at default flags and 1.68 at `-march=x86-64-v3`, walk 1% 1.20 to 1.24 ns per element, walk 50% 0.76 to 0.80 at default and 0.46 to 0.57 at `-march=x86-64-v3`.

**The Cove prototype with the run-time kernels**, the same benchmark of `count()` on 1,048,576 bits: 0.93 µs at default flags, where `kernel_kind()` picks `vpopcntq` on this processor; 2.7 to 3.1 µs with `-DCOVE_STD_NO_RUNTIME_SIMD` (SSE2 Harley–Seal); 1.7 to 2.0 µs with `-march=x86-64-v3 -DCOVE_STD_NO_RUNTIME_SIMD` (AVX2 Harley–Seal). The ranges are over repeated runs; the switch on `kernel_kind()` and its `__builtin_cpu_supports` reads cost nothing measurable against a 128 KiB pass. Zig's `DynamicBitSet` was not measured for the plan; its rows come from Verification's run.

**The dense walk and code layout.** The same Rust code, linked into rebuilt prototype binaries, measured 0.40, 0.51, 0.55 and 0.70 ns per element at the same flags, and std's loop moved as much. The inner loops of both are the same five or six instructions (`tzcnt`, `blsr`, two adds, a test and a branch), with Rust zeroing `tzcnt`'s destination register first. So a gap of up to 30% in that row reflects code placement, not the walk's design.

**Subset** (16,384 words, `b` ⊇ `a`, so the whole set is read; fastest of 2,000): a test per word 6,374 ns at default flags and 4,849 at `-march=x86-64-v3`; blocks of 8 with a variable-length inner loop 4,383 and 3,992; blocks of 16 with a fixed inner loop, the plan's, 1,715 and 1,609; no early exit at all 1,747 and 1,599.

---

## Addendum: Comparison

`make bench-compare` gets six works, each comparing std against `std::bitset (C++)`, `bit-set (Rust)` and `DynamicBitSet (Zig)`.

- **`bench/compare/source/foreign.h`:** add to `Inputs`, after `bytes`, with comments in its style: `const uint64_t *bit_a;` ("bit sets: bit_count bits, each set with odds 1/2"), `const uint64_t *bit_b;` (the same, other bits), `const uint64_t *bit_sparse;` ("each bit set with odds 1/100"), `const uint32_t *bit_indices;` ("bit_count random integers below bit_count"), `size_t bit_count;`. Declare `cxx_bits_insert`, `cxx_bits_contains`, `cxx_bits_union`, `cxx_bits_count`, `cxx_bits_walk_sparse`, `cxx_bits_walk_dense` and the six `rust_bits_…` and `zig_bits_…` twins, each `void f(Inputs *in, size_t n)`, after the `cxx_`, `rust_` and `zig_` blocks.
- **`bench/compare/source/harness.cove`:** add `BIT_COUNT = 1048576` to the enum ("the bit sets' bits: 128 KiB per set, in L2, as the planned workloads say"). Add the static word arrays `bit_a`, `bit_b`, `bit_sparse` (`BIT_COUNT / 64` words each) and `bit_indices` (`BIT_COUNT` entries), filled in `prepare()` from `next()`: `bit_a[k] = next()`, `bit_b[k] = next()`, a sparse word from 64 draws each set with `next() % 100 == 0`, and `bit_indices[i] = (uint32_t)(next() % BIT_COUNT)`. Set the five fields in `inputs`.
- **`bench/compare/source/bitset_test.cove`:** imports as `sort_test.cove`'s, plus `std::bitset { BitSet, NOT_FOUND }`. Static `BitSet`s `std_a`, `std_b`, `std_sparse` and `std_target`, filled by a `std_sets(Inputs *in)` that resizes each to `in.bit_count` once and inserts the bits of the words (`std_target` a copy of `bit_a`). Six loops in `sort_test.cove`'s shape:
    - `std_insert`: `n` times, `bench::keep(&std_target)`, then `std_target.insert(in.bit_indices[k])` for every `k`; after the loop, `in.result = std_target.count()`.
    - `std_contains`: `n` times, counting `std_a.contains(in.bit_indices[k])`; `in.result` the last count.
    - `std_union`: `n` times, `bench::keep(&std_target)` and `std_target.union_with(&std_b)`; after the loop, `in.result = std_target.count()`.
    - `std_count`: `n` times, `bench::keep(&std_a)` and `in.result = std_a.count()`.
    - `std_walk_sparse` and `std_walk_dense`: `n` times, `bench::keep` of the set, then the sum of a walk's elements of `std_sparse` or `std_a`, stored in `in.result`.

    `[[bench]] void bit_sets_1m()` runs `harness::prepare()` and the eighteen `harness::measure` calls, labels as the table of Architecture Decisions gives (`"BitSet insert 1M random"` against `"std::bitset (C++)"`, `"bit-set (Rust)"` and `"DynamicBitSet (Zig)"`, and so on). `[[test]] void bit_sets_alike()` runs each std loop once with `harness::run`, keeps its `result`, and checks that the three contenders' loops give the same, naming the contender and the work in `test::checkf`'s message. The insert and union results are counts of the target, which every side starts from `bit_a`; inserts and unions are idempotent, so the counts agree after any number of passes, and the test needs no refill.
- **`bench/compare/cxx/compare.cpp`:** `#include <bitset>`. Static `std::bitset<1 << 20>` sets `bits_a`, `bits_b`, `bits_sparse`, `bits_target`, filled by `load_bits(in)` on first use (a function-local `static const bool loaded = …;`), each by `std::memcpy` from the input words, as libstdc++'s `bitset` holds its words first. `cxx_bits_insert` uses `bits_target[i] = true` and `cxx_bits_contains` `bits_a[i]`, the unchecked `operator[]`, as std's release build has no check. `cxx_bits_union` is `bits_target |= bits_b`, `cxx_bits_count` `bits_a.count()`, and the walks `for (size_t i = s._Find_first(); i < s.size(); i = s._Find_next(i))`. Each writes `in->result` as std's loop does, with `keep` as `cxx_sort` uses it.
- **`bench/compare/rust/Cargo.toml`:** add `bit-set = "=0.8.0"` to `[dependencies]`, keeping the list in alphabetical order; update `Cargo.lock` as Potential Challenges says.
- **`bench/compare/rust/src/lib.rs`:** add the five fields to Rust's `Inputs`, in the same place and order (`*const u64`, `*const u64`, `*const u64`, `*const u32`, `usize`). Keep the sets in a `static` filled on first use from the words: `let mut s: BitSet<u64> = BitSet::default(); s.get_mut().grow(bit_count, false);` then the words copied into `unsafe { s.get_mut().storage_mut() }`. `rust_bits_insert` calls `insert(i as usize)`, `rust_bits_contains` `contains`, `rust_bits_union` `union_with`, `rust_bits_count` `len()`, and the walks sum `iter()`. Each is `#[no_mangle] pub unsafe extern "C"`, as `rust_sort`.
- **`bench/compare/zig/compare.zig`:** add the five fields to Zig's `Inputs` `extern struct`, in the same place and order (`[*c]const u64` three times, `[*c]const u32`, `usize`). Keep four `std.bit_set.DynamicBitSet`s in container-level `var`s, filled on first use: `DynamicBitSet.initEmpty(std.heap.c_allocator, in.bit_count) catch unreachable`, then the input words copied into its `unmanaged.masks` (`MaskInt` is `usize`, 64 bits on every target bench-compare runs on) with `@memcpy`. `zig_bits_insert` calls `set(i)`, `zig_bits_contains` `isSet(i)`, `zig_bits_union` `setUnion(bits_b)`, `zig_bits_count` `count()`, and the walks sum `var it = s.iterator(.{}); while (it.next()) |i| …`. Each is an `export fn zig_bits_<work>(in: *Inputs, n: usize) void` with a `///` comment, `keep` before every iteration and its last answer in `in.result`, as bench-compare-zig's loops.

Each loop passes its set to `keep` before every iteration, so no compiler hoists the work out of the loop, the harness's rule ([docs/performance.md](docs/performance.md#how-it-measures)). Inserts and unions repeat on the same target, which is idempotent after the first pass but does the same memory work each time.

---

## Notes

[^hs]: Harley–Seal counts bits by adding 16 inputs through a tree of carry-save adders, three bitwise operations each, so that only one vector of the bits of weight 16 needs a population count per 16 inputs. Muła, Kurz and Lemire ("Faster population counts using AVX2 instructions", The Computer Journal, 2018) measured it fastest on x86 without AVX-512 VPOPCNTDQ for arrays from a few hundred bytes up. It is what CRoaring and simdjson's authors use for long arrays.

[^fixed]: What a capacity type would buy is one load less per call, `_size` being a constant in a `BitSet<N>`. A `SmallBitSet<C>` cannot make the size a constant either, since `sizeof(C)` gives the words, not the bits, and it would still need its own `size()`. A view over a caller's words breaks the owner rule of plan std-const-element-access: a `const` view's methods would still write through its pointer.

[^no-autogrow]: Rust's `bit-set` grows on every `insert` past its end, and pays a compare and a branch per call for it; in the prototype its `contains` took 0.54 ns per index against 0.35 for an unchecked load. `fixedbitset`, `boost::dynamic_bitset` and C++'s `std::bitset::operator[]` do not grow. A growing `insert` would also have to return an `Error`, which a caller must use, on every call.

[^names]: C++'s `set`, `reset` and `test` were not chosen because `std::set`'s `insert`, `remove` and `contains` already name the same operations in std, and `reset` reads as "empty everything" to many readers. Rust's `fixedbitset` uses `insert`, `remove`, `contains`, `toggle`, `len` (the range) and `count_ones`; its `len` would collide with `Set::len()`'s meaning.

[^hs-vector]: Writing Harley–Seal with `Vec4u64` rather than `immintrin.h` intrinsics keeps one body for SSE2 and AVX2, which `[[gnu::target("avx2")]]` on its caller turns into AVX2 code. The intrinsics version (the paper's code, SSE2 popcounts by bit masks and `psadbw`, AVX2 by `vpshufb`) measured the same within noise at every length from 64 words up (Addendum: Measurements). The weight-16 vector is counted with four scalar `__builtin_popcountll`s, once per 64 words, so its cost is under 2% of the pass even without the `popcnt` instruction.

[^arm]: Neon's `cnt` counts 16 bytes in one instruction, and clang's loop adds the byte counts with `uaddlp` and `uadalp`: four instructions per 16 bytes, checked in clang 20's AArch64 output for the portable loop. Harley–Seal spends about five bitwise instructions per 16 bytes on its adders, so it can save little, and std's AArch64 target files are already unmeasured on hardware (simd-in-std.md, Known gaps). The prototype's tests passed for AArch64 under QEMU.

[^subset]: A loop that returns at the first word with an element outside `*other` is scalar: the C compiler does not vectorize loops with an early exit. A loop with no exit reads both sets whole even when the first word decides. Fixed blocks of 16 words keep the inner loop vectorized and exit within 128 bytes of the deciding word. Blocks of 8 with a variable-length inner loop (`j < n && j < k + 8`) did not vectorize well and measured 4.38 µs.

[^contenders]: Zig's `std.bit_set` also has `IntegerBitSet` and `ArrayBitSet`, which take their size as a comptime parameter, as C++'s `std::bitset` does; `DynamicBitSet` is the one sized at run time, like `BitSet`. `boost::dynamic_bitset` is not installed (`/usr/include/boost` lacks it), and Rust's `fixedbitset` and `bitvec` are not in `~/.cargo/registry`, which `make bench-compare` must not reach past (`--offline --locked`). C has no standard bit set; a hand-written loop would be std's own code. CRoaring is a compressed bitmap, a different structure, mentioned in the rationale only.

[^vpopcnt-cpus]: VPCLMULQDQ arrived with Intel's Ice Lake, which also has AVX-512 VPOPCNTDQ, and AMD's Zen 4, which has both; Tiger Lake, Sapphire Rapids, Emerald Rapids and Zen 5 have both too. Intel's Skylake-X and Cascade Lake have AVX-512 but neither instruction, so they already skip the run.

[^keep-sum]: In the prototype, `bench::keep(&sum)` after the walk made clang store `sum` to the stack on every element, since its address escapes. Storing the sum into a static and passing that static to `keep` after the loop keeps `sum` in a register.

[^doubling]: `List::reserve` is exact and `push` doubles. A bit set has no `push`, and `resize` is how it grows, often by small steps as a program numbers new items, so `resize` takes the doubling. Shrinking never gives words back; `free` does.

---

## Implementation Notes

- **`FLAGS_KERNEL`'s doc comments.** The plan's file gave the first branch of the `#if` chain a trailing comment; each branch now has a doc comment of its own, as `crc32.x86_64.cove` and `search.x86_64.cove` write theirs, since every declaration in `lib/std` has one and the index reads whichever branch the flags keep. `Kernel` and `kernel_kind()` say they are the file's own, as std-text-speed's do.
- **Long lines.** `iter()`'s one-line body and the enum comments passed 120 columns, which no other `lib/std` file does, so `iter()` takes three lines with a comment on `_base`'s start, and a few comments are shorter; the x86-64 file's header names the Instruction sets section of `docs/build.md`, as `search.x86_64.cove`'s does. `tests/run.sh` gets a `v4` list beside `v2` and `v3`, so the wide entry stays one short line.
- **`s.contains(s.size())`'s assert** is checked by `cove test` (`contains_checks_its_range`, with `test::expect_abort`, skipped where asserts are off, as `heap_test`'s are) instead of by hand. The const receiver's error for `c.insert(0)` was checked by hand with `cove emit`: `method 'insert' is not const, so it cannot be called on a const receiver`.
- **The empty set's `is_subset`.** Expected Behaviour lists no row for it; `an_empty_set_allocates_nothing` checks that an empty set is a subset of itself and equal to a zero-initialized one, so the null words of size 0 reach `is_subset`, `==` and `clear`.
- **`bench/compare`'s `Inputs`.** The plan put the five bit-set fields after `bytes`; plan std-ring-buffer has since put `indexes` and `index_count` there, so the bit-set fields follow `index_count`, in all four `Inputs`, and `prepare()` fills them after the deque's indexes, last, so every earlier input stays as it was. `harness.cove` gains `SPARSE_ODDS` beside `BIT_COUNT`.
- **The contenders' state.** C++'s `load_bits` checks that `in->bit_count` is its `BIT_COUNT` before copying, since `std::bitset`'s size is a constant. Rust keeps its four sets in a `thread_local!` `RefCell<Option<Bits>>`, as `BUMP` is kept, rather than a `static mut`, which edition 2021 warns about. Zig's failed allocation is `@panic("out of memory")`, as the deque loops write it, not `catch unreachable`. `bit_sets_alike` runs every loop with `n` 2, so the target is changed twice.
- **`Cargo.lock`** gained only `bit-set` 0.8.0 and `bit-vec` 0.8.0, by `cargo +1.89 metadata --offline`, which locks without building.
- **`docs/std/README.md`'s walk rule** names `BitSet`'s walk, which gives integers, then `bitset::NOT_FOUND`, as the deque plan added its own; the plan's Documentation Impact did not list it.
- **`Iter::next()`'s order.** The plan's `next()` computed the element, then cleared it from the word. A first `make bench-compare` (on the code before commit 2c62967b) put the walk of a half-full set at 0.71 to 0.75 of Rust's and Zig's time ratio; storing the word's next state before computing the element, as committed, measured 10 to 16% faster in the release profile on clang 20 (`taskset -c 2`, `cove test --bench` of `bitset_test::walks_a_dense_set`: 373 to 375 µs before, 307 to 317 after at default flags, 272 to 276 against 246 to 247 at `-march=x86-64-v3`). The same change made the clang 22 column slower (290 µs before, 340 after at default flags), which a later look at clang 22 may weigh; Cove's builds use clang 20. The comment above the reorder names the measurement.
- **The comparison's run.** The rows of `docs/performance.md` are one `make PROFILE=release bench-compare ZIG=…` on 2026-12-08 at commit 7f5f5ca9, with `bench/compare/run.py` filtered to `bitset_test` for that run only and restored before committing, pasted after the deque rows of each table as printed; the intro names the run. Folding the audit's fixes rewrote that commit, so the branch's comparison commit holds the measured `lib/std` and `bench/compare`; only `tests/run.sh`'s comment and `popcount_test.cove` differ. The count figures of `docs/rationale.md` come from that run and from `cove test --bench --filter bitset_test::counts` in `tests/std` at the same commit: 822 and 832 ns at default flags, 2,558 and 3,147 ns with `-DCOVE_STD_NO_RUNTIME_SIMD`, and 1,585 and 1,840 ns with `-march=x86-64-v3` and that macro, against the plan's 0.93, 2.7 to 3.1 and 1.7 to 2.0 µs.
- **Parity shortfalls, reported rather than closed with more code.** The walk of a half-full set takes 1.13 to 1.27 times the time of Rust's `bit-set` and Zig's `DynamicBitSet` in the release profile (ratios 0.786 to 0.888); it is 3.9 to 5.2 times as fast as C++'s `std::bitset`. At `-march=x86-64-v3`, `contains` takes 1.05 times Zig's time (0.952, past both spreads of 1.4 and 1.6%), and the walk of a sparse set 1.03 times (0.967, within them); at `-O3`, the sparse walk at default flags takes 1.2 times Rust's (0.836). Every other row is level or faster. The plan's budget leaves no room for a second walk loop, and the review stopping rule keeps a performance gap out of the fixes.
- **Audit round 1: every target declares the same tests.** The plan wrapped the three x86-64 kernel tests in `#if defined(__x86_64__)` at file scope, so the AArch64 and RISC-V 64 runs of `tests/std` ran three fewer tests than the native debug run, which `tests/run.sh` fails (`ran == std_tests`). The rule restored: each `[[test]]` of `tests/std` is declared on every target, its `#if` inside the body, as `crc32_test` and `scan_test` write theirs; `tests/run.sh`'s count check is its only reader. `each_kernel_matches_the_portable_loop` keeps its name, and the flags' and the processor's checks become one test, `the_flags_and_the_processor_choose_the_kernel`, whose bodies do nothing off x86-64, where `counts_match_the_portable_loop` checks the only count; the file has four tests on every target.
- **Audit round 1: factual slips fixed with it.** `docs/std/bitset.md`'s opening said `count()` uses the widest instructions the processor has, which `COVE_STD_NO_RUNTIME_SIMD` and other targets contradict, and its `resize` cost left out the `memset` of words added within capacity and the shrink's mask; the std index's run-time SIMD rule now names `BitSet::count`; `tests/run.sh`'s comment on the v4 SKIP line names the vpopcntq kernel; and the benchmarks area file counts 1,048,576 random integers, not 1,000,000.
- **`popcount::count` takes a `Slice<const uint64_t>` (user decision, 2026-12-08).** The plan's signature, `count(const uint64_t *words, size_t n)`, departed from the Typed arrays rule of `docs/std/README.md`, whose only named exceptions are `std::sort` and simdutf's UTF-16 and UTF-32 functions, which the first audit round raised. The user chose `Slice<const uint64_t>` over a third exception, accepting a few lines over the budget should it need them. The exported `count` of the portable module and of the x86-64 target file take the slice and pass on `Slice`, as `std::list` does; the kernels, `static`, keep a pointer and a length; `BitSet::count` passes `(Slice<const uint64_t>){ self._words, words_for(self._size) }`. The slice is two words passed in two registers, so `BitSet::count` and `popcount::count` compile to the same instructions at `-O2` as before (their disassembly compared, identical). `lib/std` now adds 473 lines, 301 of them code, within the budget of 475 and 305.
- **Audit round 2.** The opening of `docs/std/bitset.md` said x86-64 counts 64 words at a time, which holds for the two Harley–Seal kernels only: the vpopcntq kernel takes 16 words a step. It now says 16 or 64 words a step, as `BLOCK` and `LANES` of `popcount.x86_64.cove` give them; the methods table and How it works already agreed with the code. The comment above the two kernel tests now names `counts_full_words` as the check off x86-64, since `counts_match_the_portable_loop` compares the portable loop with itself there.
