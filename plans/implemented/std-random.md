# std::random, a seedable generator and operating-system entropy — Implementation Plan

## Overview

A new standard-library module `std::random` ([lib/std/random.cove](lib/std/random.cove), created) fills the `std::random` row of tier 2 ([ROADMAP.md:109](ROADMAP.md#L109)). It holds two things:

- `Rng`, a seedable generator: xoshiro256++, seeded from a 64-bit number by SplitMix64 (`Rng::make`) or from the operating system (`Rng::from_entropy`). Its methods give 64 random bits, an unbiased integer below a bound (Lemire's method), a `double` or `float` in [0, 1), bytes into a buffer, and a Fisher–Yates shuffle of a `Slice<T>`.
- `fill_entropy`, the operating system's random bytes, over `getrandom`.

The change also adds std tests with known-answer vectors, five works to `make bench-compare` (against C, C++'s `<random>`, Rust's `rand` and Zig's `std.Random`), the guide page `docs/std/random.md`, the API page, a decision file, and the lines that every document listing std's modules gains.

**Budget: at most 400 added lines in `lib/std/`, at most 120 of them code** (lines that are neither blank nor only a comment, closing braces included), by the formulas in Verification. The estimate is 106 code lines, all in `random.cove`; the doc comments, each function's with its `Cost:` section, bring the file to about 345 lines. Tests, benchmarks and documents are outside the budget.

---

## Decisions Made by the User

Not open:

1. The roadmap row: a seedable generator, PCG or xoshiro, chosen by measurement and quality, and operating-system entropy through `getrandom` ([ROADMAP.md:109](ROADMAP.md#L109)).
2. ROADMAP.md's principles ([ROADMAP.md:32](ROADMAP.md#L32)): performance first (a caller pays only for what it uses; every function's cost stated; the fastest strategy known; parity or better with common C, C++, Rust and Zig implementations, measured with `make bench-compare`; SIMD target files only where measurements say they pay); explicit allocation; one error convention, values then an `Error` ([.agents/ssot/errors.md](.agents/ssot/errors.md)).
3. POSIX only and 64-bit only; the 128-bit multiply is the built-in `uint128_t` ([.agents/ssot/target-files.md](.agents/ssot/target-files.md), [.agents/ssot/128-bit-integers.md](.agents/ssot/128-bit-integers.md)).
4. The compiler port is deferred (2026-12-23): `std::random` is designed for general use, not against the C++ compiler's needs.
5. The simplest design under a hard line budget, which this plan sets.
6. std's standing rules: internal names `static` or `_` ([.agents/ssot/std-internal-names.md](.agents/ssot/std-internal-names.md)); every declaration documented in `docs/conventions.md`'s layouts with a `Cost:` section ([.agents/ssot/std-doc-comments.md](.agents/ssot/std-doc-comments.md)); a module passes on `Error` and the types its API uses; Cove-native tests (`std::test`, std's types).
7. The report's points, accepted with its recommendations (2026-12-23): `getrandom` is Linux's and the BSDs', not POSIX, and stays a known gap until files chosen by operating system exist; each method's output for a seed is fixed for good.

Everything else below is a plan choice, open to change. The brief's proposals (Lemire's bounded integers, floats from the top bits, a shuffle over `Slice<T>`, no global generator) are all kept.

---

## Architecture Decisions

### The generator is xoshiro256++

`Rng` holds xoshiro256++'s 256-bit state, four `uint64_t` words, and steps it as the reference `xoshiro256plusplus.c` does (Blackman and Vigna, public domain). On this machine it gives a 64-bit value in 0.6 ns, where PCG64 takes 0.9 to 1.2 ns, and it fills bytes at 13 GB/s, where PCG64 reaches 6 to 9 GB/s, at both flag sets.[^choice] Both pass BigCrush and PractRand. Rust's `SmallRng` and Zig's `DefaultPrng` are the same generator, seeded the same way, so the benchmark's same-answer tests can compare std's numbers with theirs bit for bit.[^same-as-rust-zig]

### Seeding: make by SplitMix64, from_entropy by getrandom

- `Rng::make(seed)` fills the four words with four steps of SplitMix64 from `seed`, as Rust's `seed_from_u64` and Zig's `Xoshiro256.init` do. SplitMix64 never gives four zero words, so the state is always valid.
- `Rng::from_entropy()` fills the 32 bytes of the state from `fill_entropy`. Four zero words, odds 2⁻²⁵⁶, would stop the generator, so that state becomes `make(0)`'s, as Rust's `from_seed` does. On failure it returns `{}` and the `Error`, by the error convention.

The zero `Rng`, `{}`, is not seeded: xoshiro's all-zero state gives 0 forever. `docs/conventions.md` asks for a static `make` in that case ([docs/conventions.md:536](docs/conventions.md#L536), Types and declarations). `bits()` asserts in debug builds that the state is not all zero, so a forgotten `make` stops a debug run instead of giving zeros.[^zero-value]

### One sequence per seed, fixed for good

For a given state, every method's results are fixed: `bits`, `below`, `fraction`, `fraction_float`, `fill` and `shuffle` give the same numbers on every target and in every Cove version, as `hash::rapidhash`'s outputs never change ([.agents/ssot/hashing.md](.agents/ssot/hashing.md)). The doc comments say so. A seeded run of a test or simulation is then repeatable. A faster or different generator later is a new type, not a change to `Rng`.[^stability]

### Bounded integers by Lemire's method

`below(bound)` multiplies 64 random bits by `bound` into 128 bits and returns the high half. When the low half is below `bound`, it computes `-bound % bound`, the count of low halves that bias the result, and draws again while the low half is below it. The result is exactly uniform, and the modulo runs only on that rare path (odds `bound / 2⁶⁴` per draw). `bound` must be above 0; debug builds assert it.[^lemire]

| `bound` | Result | Draws per call, on average |
|---|---|---|
| 6 | 0 to 5, each with odds 1/6 | 1 + 2.2 × 10⁻¹⁹ |
| 1 | always 0, one draw | 1 |
| 2⁶³ + 1 | 0 to 2⁶³, uniform | about 2: half the draws are rejected |

A signed or offset range is `low + rng.below(high - low + 1)`, which the guide shows; std adds no range function.

### Fractions from the top bits

`fraction()` is `(bits() >> 11) * 2⁻⁵³`: 53 random bits, every multiple of 2⁻⁵³ in [0, 1) equally likely, 0 possible and 1 never. `fraction_float()` is `(bits() >> 40) * 2⁻²⁴`, the same for `float`. Both match Rust's `random::<f64>()` and `random::<f32>()` bit for bit.

| `bits()` | `fraction()` | `fraction_float()` |
|---|---|---|
| `0` | `0.0` | `0.0f` |
| `0xd0764d4f4476689f` | `0.81430514512290986` | `0.814305127f` (13661773 / 2²⁴) |
| `UINT64_MAX` | `1 - 2⁻⁵³` | `1 - 2⁻²⁴` |

### Bytes and shuffles

- `fill(dest, len)` writes each next `bits()` as 8 little-endian bytes, and for a tail of 1 to 7 bytes the low bytes of one more `bits()`, as Rust's `fill_bytes` and Zig's `Xoshiro256.fill` do. Bytes stay `void *` and a length, by the rule for every module ([docs/std/README.md](docs/std/README.md), Typed arrays).
- `shuffle<T>(items)` is a method with its own type parameter, so `rng.shuffle(cards)` takes an array, a `Slice<T>` or a container's `as_slice_mut()`. It runs Fisher–Yates from the end: for `i` from `items.len` down to 2, it swaps element `i - 1` with element `below(i)`. A `Slice<const T>` is refused by the compiler, which names the assignment (checked while planning).

### fill_entropy loops until the buffer is full

`fill_entropy(dest, len)` calls `getrandom(dest, len, 0)` from `sys/random.h` until `len` bytes are written. It calls again after `EINTR` and after a short read, and returns errno's `Error` for any other failure, such as `ENOSYS` on a kernel older than Linux 3.17. Flags 0 read the kernel's pool, which blocks only until the pool is first initialized after boot. `std::random` imports `sys/random.h` privately, as `std::test` imports `sys/prctl.h` ([lib/std/test.cove:38](lib/std/test.cove#L38)); no `std::posix` module, since `getrandom` is not POSIX.[^getrandom]

### No global generator, no SIMD

- `std::random` keeps no state of its own. A program makes an `Rng` and passes an `Rng *`; one per thread needs no lock.[^no-global]
- No target files. One xoshiro stream is a chain of dependent steps, and a 4-lane generator would give other numbers than the scalar one, breaking the fixed sequence above. The scalar `fill` already writes 13 GB/s.[^no-simd]

### Module shape follows std::time and std::hash

The module is one file with the layout of [lib/std/time.cove](lib/std/time.cove): license header, module doc comment, `//` notes, imports, exports, then declarations. Its thin hot functions (`bits`, `below`, `fraction`, `fraction_float`) are `inline`, as `hash::word` and `hash::rapidhash` are ([lib/std/hash.cove:130](lib/std/hash.cove#L130)). An exported `inline` function's copy may not call a `static` function (spec 7.5), so `bits` writes its two rotations in place, as `rapidhash`'s `Str` path does ([lib/std/hash.cove:586](lib/std/hash.cove#L586)).

---

## Public API

`lib/std/random.cove`, module `std::random`:

```cove
export { Error, Slice, size_t, uint64_t };

struct Rng {
    uint64_t _s[4];
}

impl Rng {
    static Rng make(uint64_t seed);
    static (Rng, Error) from_entropy();
    inline uint64_t bits();
    inline uint64_t below(uint64_t bound);
    inline double fraction();
    inline float fraction_float();
    void fill(void *dest, size_t len);
    void shuffle<T>(Slice<T> items);
}

Error fill_entropy(void *dest, size_t len);
```

No method is `const`: each steps the state. `make` and `from_entropy` are not `inline`: each runs once per generator.

---

## Implementation

The top of the file, after the module doc comment:

```cove
// Ported from the reference xoshiro256plusplus.c and splitmix64.c (https://prng.di.unimi.it/), written in 2019 by
// David Blackman and Sebastiano Vigna and dedicated to the public domain (CC0). Their constants keep the sources'
// values. Bounded integers follow Lemire, "Fast Random Integer Generation in an Interval" (ACM TOMACS, 2019). Every
// method's results for a given state are fixed: tests/std's known answers pin them.
import std::error { Error };
import std::slice { Slice };
import std::libc::assert;
import std::libc::errno;                          // errno and EINTR
import std::libc::io { ssize_t };                 // getrandom's result
import std::libc::stddef { size_t };
import std::libc::stdint { uint8_t, uint64_t };
import std::libc::string { memcpy };
import c "sys/random.h";                          // getrandom

// Importers get random::Error with its methods, and the types of the API's parameters and results.
export { Error, Slice, size_t, uint64_t };
```

The bodies that need care:

```cove
static Rng make(uint64_t seed) {
    Rng r = {};

    for (int i = 0; i < 4; i++) {
        seed += 0x9E3779B97F4A7C15;    // SplitMix64's step, as Rust's seed_from_u64 and Zig's Xoshiro256.init
        uint64_t z = seed;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EB;
        r._s[i] = z ^ (z >> 31);
    }

    return r;
}

static (Rng, Error) from_entropy() {
    Rng r = {};
    Error e = fill_entropy(r._s, sizeof r._s);

    if (e.failed()) {
        return (Rng){}, e;
    }

    // Four zero words would stop the generator: that state becomes make(0)'s, as Rust's from_seed does.
    if ((r._s[0] | r._s[1] | r._s[2] | r._s[3]) == 0) {
        return Rng::make(0), (Error){};
    }

    return r, (Error){};
}

inline uint64_t bits() {
    uint64_t *s = self._s;
    assert((s[0] | s[1] | s[2] | s[3]) != 0);    // debug builds only: {} is not seeded
    uint64_t sum = s[0] + s[3];
    uint64_t result = (sum << 23 | sum >> 41) + s[0];    // rotl(sum, 23); a static helper is out of a copy's reach
    uint64_t t = s[1] << 17;

    s[2] ^= s[0];
    s[3] ^= s[1];
    s[1] ^= s[2];
    s[0] ^= s[3];
    s[2] ^= t;
    s[3] = s[3] << 45 | s[3] >> 19;    // rotl(s[3], 45)

    return result;
}

inline uint64_t below(uint64_t bound) {
    assert(bound > 0);    // debug builds only
    uint128_t m = (uint128_t)self.bits() * bound;
    uint64_t low = (uint64_t)m;

    // A low half below -bound % bound is one of the 2^64 mod bound values that would bias the high half.
    if (low < bound) {
        uint64_t threshold = -bound % bound;

        while (low < threshold) {
            m = (uint128_t)self.bits() * bound;
            low = (uint64_t)m;
        }
    }

    return (uint64_t)(m >> 64);    // 64: the width of each half
}

Error fill_entropy(void *dest, size_t len) {
    uint8_t *bytes = dest;

    while (len > 0) {
        ssize_t got = getrandom(bytes, len, 0);

        if (got < 0) {
            if (errno == EINTR) {
                continue;
            }

            return error::from_errno();
        }

        bytes += got;
        len -= (size_t)got;
    }

    return (Error){};
}
```

The rest, each in a few lines:

- `fraction`: `return (double)(self.bits() >> 11) * 0x1.0p-53;` with the comment `// 53 bits scaled by 2^-53 into [0, 1)`.
- `fraction_float`: `return (float)(self.bits() >> 40) * 0x1.0p-24f;` with `// 24 bits scaled by 2^-24 into [0, 1)`.
- `fill`: `uint8_t *bytes = dest;`, then `while (len >= 8)` copies `uint64_t word = self.bits();` with `memcpy(bytes, &word, 8)` and steps 8; then, if `len > 0`, one more `word` copied with `memcpy(bytes, &word, len)`. A `//` line says the bytes are little-endian on every target std builds for.
- `shuffle`: `for (size_t i = items.len; i > 1; i--)`, `size_t j = self.below(i);`, then a three-line swap of `items.data[i - 1]` and `items.data[j]` through `T held`. It reads `items.data[…]`, unchecked, since both indexes are below `items.len` by construction.

### Doc comments

Each declaration gets `docs/conventions.md`'s layout (Doc comments): description, `Parameters:`, `Returns:`, `Cost:`, notes. The facts each states:

| Declaration | Facts | `Cost:` paragraph |
|---|---|---|
| module `std::random` | Random numbers: `Rng`, a seedable generator, with `bits`, `below`, `fraction`, `fill` and `shuffle`; `fill_entropy`, the operating system's random bytes. `Example:` the `first_roll` function below. `See:` `https://covelang.org/std/random/` and `https://covelang.org/api/std/random/`. | — |
| `Rng` | A xoshiro256++ generator: 256 bits of state, period 2²⁵⁶ − 1. Not for secrets: its numbers are predictable from a few outputs; use `fill_entropy` for keys and tokens. A given state always gives the same numbers, on every target and in every Cove version. The zero value `{}` is not seeded: `bits` asserts in debug builds, and gives 0 forever in release; make one with `make` or `from_entropy`. A copy continues the same sequence by itself. It owns no memory. `_s`: the four state words, never all zero once seeded. | — |
| `make` | Makes a generator from a seed, by SplitMix64 as Rust's `SmallRng::seed_from_u64` and Zig's `DefaultPrng.init` do, so the three give the same numbers. Parameter `seed`: any value; the same seed gives the same sequence. Returns `Rng`. `See:` ported from `splitmix64.c`'s `next`. | Four steps of SplitMix64, each an add, three shifts, three XORs and two multiplies. |
| `from_entropy` | Makes a generator from 32 bytes of `fill_entropy`. Returns `Rng`: the generator, `{}` on failure; `Error`: what `fill_entropy` returns. | What `fill_entropy` costs for 32 bytes, then an OR of the four words. |
| `bits` | The next 64 random bits; every value equally likely. Returns `uint64_t`. `See:` ported from `xoshiro256plusplus.c`'s `next`. | Two adds, a shift, five XORs and two rotations; in debug builds also the assert's three ORs and a test. |
| `below` | An integer below a bound, each value equally likely, with no bias. Parameter `bound`: above 0; debug builds assert it. Returns `uint64_t`: a value from 0 to `bound - 1`. `See:` Lemire, "Fast Random Integer Generation in an Interval". | What `bits` costs and a 64×64→128-bit multiply. With odds `bound / 2⁶⁴`, also a modulo and further draws, fewer than two draws on average for any bound. |
| `fraction` | A `double` in [0, 1): 53 random bits times 2⁻⁵³, so each multiple of 2⁻⁵³ is equally likely, 0 can occur and 1 cannot. Returns `double`. | What `bits` costs, a shift, a conversion and a multiply. |
| `fraction_float` | The same in `float`: 24 bits times 2⁻²⁴. Returns `float`. | As `fraction`. |
| `fill` | Fills a buffer with random bytes: each 8 bytes are the next `bits()` in little-endian order, and a tail of 1 to 7 bytes takes the low bytes of one more. Parameters `dest`: where the bytes go, `len` bytes of room; `len`: may be 0, which draws nothing. | O(n) in `len`: one `bits` and an 8-byte copy per 8 bytes, and one more for a tail. |
| `shuffle` | Puts the elements in a random order, each order equally likely (Fisher–Yates). Parameter `items`: the elements, changed in place; an array or a container's `as_slice_mut()` converts. | O(n) in `items.len`: n − 1 calls of `below` and as many swaps of a `T`. |
| `fill_entropy` | Fills a buffer with random bytes from the operating system, good for keys and seeds. Calls `getrandom` again after a signal and after a short read. Parameters as `fill`'s. Returns `Error`: errno's `Error` when `getrandom` fails, such as `ENOSYS` on a kernel without it; or success. | One `getrandom` call when the kernel returns the whole buffer, as it does for 256 bytes or fewer; one more per signal or short read. The C library and the kernel decide its cost; on glibc 2.39 each call is one system call. Before the kernel's pool is first initialized after boot, it blocks. |

The module example, within the 12-line limit:

```cove
import std::random;
import std::types { uint64_t };

/** A die's roll, the same in every run that passes the same seed. */
uint64_t first_roll(uint64_t seed) {
    random::Rng rng = random::Rng::make(seed);

    return 1 + rng.below(6);
}
```

---

## Ordered Implementation Steps

1. **Build.** In the worktree, `make PROFILE=release`, so that `make api-docs`, the tests and the cove-mcp queries use this checkout's compiler and `lib/`. Check: `build/release/cove` exists.
2. **`lib/std/random.cove`** (create): the license header, the module doc comment, the `//` notes, imports and export of Implementation, then `Rng`, its impl in the order of Public API, and `fill_entropy`, documented as the table says. Check: `python3 tools/style_check.py lib/std/random.cove` prints nothing, and `grep -c '^ *\* Cost:$' lib/std/random.cove` gives 9.
3. **`tests/std/source/random_test.cove`** (create): the license header, then a first comment line `// std::random's API (docs/std/random.md): known answers of Rng, its bounds, fractions, bytes and shuffles, and fill_entropy.`, then one `[[test]]` per case of Expected Behaviour. Imports: `std::random`, `std::error`, `std::list { List }`, `std::slice { Slice }`, `std::test`, `std::types`, `std::libc::errno`, `std::libc::io { ssize_t }`, `std::libc::string { memcmp }`, and `import c "sys/random.h";` for the mocks of `getrandom`. Check: in `tests/std`, `../../build/release/cove test --filter random_test` passes every test, and `--release --filter random_test` passes them with the mock and assert tests skipped.
4. **Benchmark contenders.**
    - `bench/compare/source/c_pcg.h` (create, license header): PCG64 DXSM in C, `typedef struct C_Pcg64 { unsigned __int128 state, inc; }`, `static inline void c_pcg64_seed(C_Pcg64 *g, uint64_t seed)` (state and increment from four SplitMix64 steps of `seed`, the increment made odd) and `static inline uint64_t c_pcg64_next(C_Pcg64 *g)` (NumPy's `pcg64_dxsm`: output from the old state's halves with the multiplier `0xda942042e4dd58b5`, then `state = state * 0xda942042e4dd58b5 + inc`), each line commented with its source.
    - `bench/compare/source/foreign.h`: in `Inputs`, after `math_out_d`, the fields `uint64_t *random_words;` (random: random_count words, or their bytes for fill), `double *random_fractions;`, `int *random_ints;` (shuffle: where each loop copies and shuffles ints[0..random_count)) and `size_t random_count;` (4,096); in the enum, `RANDOM_SEED = 42` and `RANDOM_BOUND = 1000` with comments; and the declarations `cxx_random_bits`, `cxx_random_below`, `cxx_random_fraction`, `cxx_random_shuffle`, the same four with `rust_` plus `rust_random_fill`, and with `zig_` plus `zig_random_fill`.
    - `bench/compare/source/harness.cove`: `RANDOM_COUNT = 4096` in the enum (comment: 32 KiB of words, in L1), the static arrays, and their fields in `prepare`'s initializer after `.math_out_d`.
    - `bench/compare/cxx/compare.cpp`: the four C++ loops over `std::mt19937_64` seeded once per call with `RANDOM_SEED`: `g()` into `random_words`; `std::uniform_int_distribution<uint64_t>(0, RANDOM_BOUND - 1)`; `std::uniform_real_distribution<double>(0.0, 1.0)` into `random_fractions`; and `std::copy` of `ints` into `random_ints` then `std::shuffle`. Each iteration writes all `random_count` values, then `keep`, and stores its last value in `in->result`.
    - `bench/compare/rust/Cargo.toml`: `rand = { version = "=0.10.2", default-features = false }` in alphabetical place. Then, in `bench/compare/rust`, `cargo +1.89 check --offline` without `--locked`, which adds `rand` and `rand_core` to `Cargo.lock` and keeps every other pin. Check: `git diff bench/compare/rust/Cargo.lock` adds exactly the two packages.
    - `bench/compare/rust/src/lib.rs`: the same fields in `Inputs`, then five loops over `rand::rngs::SmallRng::seed_from_u64(RANDOM_SEED)`: `next_u64`, `random_range(0..RANDOM_BOUND)`, `random::<f64>()`, `copy_from_slice` then `shuffle` (from `rand::seq::SliceRandom`), and `fill_bytes` of `random_count * 8` bytes. In rand 0.10, `random` and `random_range` come from the trait `rand::RngExt`, `next_u64` and `fill_bytes` from `rand::Rng`.
    - `bench/compare/zig/compare.zig`: the same fields in `Inputs`, then five loops over `std.Random.DefaultPrng.init(RANDOM_SEED)`: `next()`, then through `prng.random()`: `uintLessThan(u64, RANDOM_BOUND)`, `float(f64)`, `@memcpy` then `shuffle(i32, …)`; and `prng.fill` of `random_count * 8` bytes.
    - Check: `python3 bench/compare/run.py --check build/release/cove` passes.
5. **`bench/compare/source/random_test.cove`** (create, license header), after [sort_test.cove](bench/compare/source/sort_test.cove)'s shape: `import c "c_pcg.h";`, std's five loops and `c_pcg64_bits`, each seeding its generator once per call, before its `n` iterations, and writing all `random_count` values per iteration; five `[[bench]]` functions with the rows of the table below; and the same-answer tests of Expected Behaviour.

    | Work | std | Contenders |
    |---|---|---|
    | `Rng::bits 4096` | `bits()` into `random_words` | `PCG64 DXSM (C)`, `mt19937_64 (C++)`, `SmallRng next_u64 (Rust)`, `DefaultPrng next (Zig)` |
    | `Rng::below 4096` | `below(RANDOM_BOUND)` | `uniform_int_distribution (C++)`, `random_range (Rust)`, `uintLessThan (Zig)` |
    | `Rng::fraction 4096` | `fraction()` into `random_fractions` | `uniform_real_distribution (C++)`, `random::<f64> (Rust)`, `float(f64) (Zig)` |
    | `Rng::shuffle 4096 ints` | copy, then `shuffle` | `std::shuffle (C++)`, `shuffle (Rust)`, `shuffle (Zig)` |
    | `Rng::fill 32 KiB` | `fill` | `fill_bytes (Rust)`, `fill (Zig)` |

    Check: in `bench/compare`, `cove test --release --filter random_test` passes the same-answer tests.
6. **Documents** (Documentation Impact). Check: `grep -n 'std/random.md' mkdocs.yml docs/std/README.md` finds both.
7. **API reference.** Create the empty file `docs/api/std/random.md` first: the generator refuses a `See:` link to a page that does not exist yet. Then `make PROFILE=release api-docs`. Check: the page holds every entry, each function's `Cost:` label on a line of its own, and `docs/api/README.md` lists the module.
8. **Decision files**: `.agents/ssot/random.md` (create), its line in `.agents/ssot/README.md`, and the sentence in `.agents/ssot/benchmarks.md`.
9. **`ROADMAP.md`** (Documentation Impact).
10. **Comparison.** `make PROFILE=release bench-compare ZIG=/opt/zig/build/stage3/bin/zig`, alone on a quiet machine. Paste only the new rows of each flag set into `docs/performance/results.md`, as printed, with a header line for their run. Fill the ROADMAP row's figures from them. A std row slower than a Rust or Zig row of the same generator beyond both spreads goes into the plan's Implementation Notes with its figures.
11. **Verification** below, `make test` last.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Create | `lib/std/random.cove` |
| Create | `tests/std/source/random_test.cove` |
| Create | `bench/compare/source/random_test.cove` |
| Create | `bench/compare/source/c_pcg.h` |
| Modify | `bench/compare/source/foreign.h` |
| Modify | `bench/compare/source/harness.cove` |
| Modify | `bench/compare/cxx/compare.cpp` |
| Modify | `bench/compare/rust/Cargo.toml`, `bench/compare/rust/Cargo.lock` |
| Modify | `bench/compare/rust/src/lib.rs` |
| Modify | `bench/compare/zig/compare.zig` |
| Create | `docs/std/random.md` |
| Modify | `docs/std/README.md` |
| Modify | `mkdocs.yml` |
| Modify | `README.md` |
| Modify | `docs/rationale/the-standard-library.md` |
| Modify | `docs/from-c.md` |
| Modify | `docs/performance.md`, `docs/performance/results.md`, `docs/performance/contenders.md` |
| Create | `docs/api/std/random.md` (generated) |
| Modify | `docs/api/README.md` (generated) |
| Create | `.agents/ssot/random.md` |
| Modify | `.agents/ssot/README.md`, `.agents/ssot/benchmarks.md` |
| Modify | `ROADMAP.md` |

---

## Expected Behaviour

All are tests in `tests/std/source/random_test.cove`, run by `cove test` in every configuration `make test` runs, UBSan and QEMU included. Mock tests skip themselves under `--release` (spec 7.9); assert tests run only where `test::debug_checks()` holds, as [list_test.cove:215](tests/std/source/list_test.cove#L215) does. `K42` below is `make(42)`'s output list: `0xd0764d4f4476689f`, `0x519e4174576f3791`, `0xfbe07cfb0c24ed8c`, `0xb37d9f600cd835b8`, `0xcb231c3874846a73`, `0x968d9f004e50de7d`, `0x201718ff221a3556`, `0x9ae94e070ed8cb46`, `0x352cf3daf095ccc7`.

Known answers:

1. **`bits_matches_the_reference`:** `Rng r = { ._s = { 1, 2, 3, 4 } };` gives 41943041, 58720359, 3588806011781223, 3591011842654386, 9228616714210784205, 9973669472204895162, 14011001112246962877, 12406186145184390807, 15849039046786891736, 10450023813501588000: the reference `xoshiro256plusplus.c`'s outputs, which Rust's `rand` tests also pin.
2. **`make_matches_rust_and_zig`:** `make(0)` gives `0x53175d61490b23df`, `0x61da6f3dc380d507`, `0x5c0fdf91ec9a7bfc`, `0x02eebf8c3bbe5e1a`, `0x7eca04ebaf4a5eea`, `0x0543c37757f08d9a` (Zig's `Xoshiro256` test and Rust's `seed_from_u64(0)` test); `make(42)` gives `K42`'s first four (checked against Rust's `SmallRng` while planning).
3. **`below_has_known_answers`:** from `make(42)`, ten `below(6)` give 4, 1, 5, 4, 4, 3, 0, 3, 1, 5.
4. **`below_redraws_for_a_large_bound`:** from `make(42)`, four `below(0x8000000000000001)` give 2940605065665682376, 9074821957992740550, 6466834469879552732, 5581269471817655715, and the next `bits()` is `K42`'s ninth, so the four took eight draws. Four `below(UINT64_MAX)` from a new `make(42)` give 15021278609987233950, 5881210131331364752, 18149643915985481099, 12933668939759105463 and the next `bits()` is `K42`'s fifth.
5. **`below_one_is_zero`:** from `make(42)`, `below(1)` is 0 and the next `bits()` is `K42`'s second: one draw.
6. **`below_spreads_evenly`:** from `make(7)`, 100,000 `below(10)` put between 9,700 and 10,300 in each of the ten values (the seed gives 9,902 to 10,094).
7. **`fractions_have_known_answers`:** from `make(42)`, `fraction()` is `(double)(K42[0] >> 11) * 0x1.0p-53` (0.81430514512290986), then `(double)(K42[1] >> 11) * 0x1.0p-53`; from a new `make(42)`, `fraction_float()` is `13661773.0f / 16777216.0f`.
8. **`fractions_stay_below_one`:** `{ ._s = { 0, 1, 1, 0 } }` gives `bits()` 0, so `fraction()` 0.0; `{ ._s = { UINT64_MAX, 1, 1, 1 } }` gives `UINT64_MAX`, so `fraction()` is `1.0 - 0x1.0p-53` and, from the same state again, `fraction_float()` is `1.0f - 0x1.0p-24f`, both below 1.
9. **`fill_has_known_bytes`:** from `make(42)`, `fill(b, 11)` writes `9f 68 76 44 4f 4d 76 d0 91 37 6f`, and the next `bits()` is `K42`'s third: the tail used one whole draw.
10. **`fill_of_nothing_draws_nothing`:** `fill(nullptr, 0)`, then `bits()` is `K42`'s first.

Shuffles, one table-driven test, **`shuffles_every_way`**: from `make(42)`, shuffling 8 elements holding 0 to 7 leaves them in the order 7, 0, 1, 4, 3, 5, 2, 6. One row per way of passing the elements, one column per element type, each cell that order:

| Passed as | `int` | `Record`, three `uint64_t` with `id` = 0 to 7 |
|---|---|---|
| an array, `rng.shuffle(a)` | 7, 0, 1, 4, 3, 5, 2, 6 | ids 7, 0, 1, 4, 3, 5, 2, 6 |
| a `Slice<T>` variable | the same | the same |
| `List<T>::as_slice_mut()` | the same | the same |

11. **`shuffle_of_zero_or_one_draws_nothing`:** shuffling an empty slice and a one-element slice changes nothing, and the next `bits()` is `K42`'s first.

Misuse, debug builds only:

12. **`zero_generator_is_reported`:** `Rng r = {};` then `bits()` aborts with `bits: assertion failed`.
13. **`below_zero_is_reported`:** `below(0)` on `make(1)` aborts with `below: assertion failed: bound > 0`.

Entropy:

14. **`fill_entropy_fills_large_buffers`:** `fill_entropy` of 100,000 bytes succeeds and the last 8 bytes are not all zero (odds 2⁻⁶⁴), so the loop reached the tail.
15. **`fill_entropy_of_nothing_calls_nothing`:** with a mock of `getrandom` that counts its calls, `fill_entropy(nullptr, 0)` succeeds after 0 calls.
16. **`fill_entropy_retries_and_continues`:** a mock that sets `errno = EINTR` and returns -1 on its first call, then writes `0xAB` into at most 3 bytes per call and returns that count: `fill_entropy` of 10 bytes succeeds, all 10 bytes are `0xAB`, after 5 calls (an `EINTR`, then 3, 3, 3 and 1 bytes).
17. **`fill_entropy_reports_a_failure`:** a mock that sets `errno = ENOSYS` and returns -1: the result is `{ ENOSYS, error::ERRNO }`.
18. **`from_entropy_seeds_differently`:** two `from_entropy()` calls succeed and their first `bits()` differ (odds 2⁻⁶⁴ of a false failure).
19. **`from_entropy_of_zero_bytes_is_make_zero`:** a mock that writes zero bytes: `from_entropy()` succeeds and its first `bits()` is `0x53175d61490b23df`, `make(0)`'s.
20. **`from_entropy_reports_a_failure`:** the `ENOSYS` mock: the `Error` is `{ ENOSYS, error::ERRNO }` and the `Rng`'s four words are 0.

Not a test, checked while planning: `rng.shuffle(s)` with a `Slice<const int>` is Cove's error `'Rng::shuffle<const int>' cannot be copied: it assigns to a 'const int'`.

The benchmark's same-answer tests, in `bench/compare/source/random_test.cove`, each running every loop once (`harness::run(loop, 1)`):

- **`random_bits_alike`:** Rust's and Zig's `random_words` equal std's. For the C and C++ loops, the test fills `random_words` with `UNSET` first: after a run none holds `UNSET`, and a second run gives the same words.
- **`random_below_alike`:** Rust's and Zig's values equal std's; C++'s are all below `RANDOM_BOUND`.
- **`random_fraction_alike`:** Rust's equal std's; Zig's and C++'s are all in [0, 1).
- **`random_shuffle_alike`:** each loop's `random_ints`, sorted, equals `ints[0..4096)` sorted.
- **`random_fill_alike`:** Rust's and Zig's 32 KiB equal std's.

---

## Verification

1. **Size:** `git diff --numstat main -- lib/std` gives at most 400 added lines. `git diff -U0 main -- lib/std | grep '^+[^+]' | grep -v '^+\s*$' | grep -v '^+\s*//' | grep -v '^+\s*/\?\*' | wc -l` gives at most 120.
2. **Layouts:** `python3 tools/docs/gen_api.py --doc-format build/release/cove std::random` prints nothing, with `PKG_CONFIG_PATH` as `make test` sets it.
3. **One system call per small fill:** a scratch file that calls `random::fill_entropy` on 64 bytes once, run under `strace -f -e trace=getrandom` after `cove build`, shows one `getrandom(…, 64, 0) = 64` from it. If it shows none (a vDSO answer) or more, `fill_entropy`'s `Cost:` says what strace shows.
4. **Tests:** step 3's runs, then `make test ONLY='std*'` for std's target runs (QEMU's included), then `make test` through the guard, as the user's guarded-test-runs rule says. It compiles `docs/std/random.md`'s whole-file example under the strict flags, builds the `Example:` block, checks `docs/api/` with `gen_api.py --check`, builds the website with `mkdocs build --strict`, and runs `test_vscode.sh`, which finds a doc comment on every declaration. No `make test-checked`: nothing under `src/` changes.
5. **The guide's example, by hand:** `cove run dice.cove` in a scratch directory prints two rolls from 1 to 6.
6. **Greps:** `grep -rn 'std::random' README.md docs/std/README.md docs/rationale/the-standard-library.md docs/from-c.md ROADMAP.md .agents/ssot/README.md` finds each; `grep -n 'export("' lib/std/random.cove` finds nothing.

---

## Documentation Impact

- **`docs/std/random.md`** (create), after `docs/std/time.md`'s layout: the back link `[The standard library](README.md)`, one paragraph on what the module is with a link to `../api/std/random.md`, then this example, then the sections below.

    ```cove
    // dice.cove
    import std::io;
    import std::random;

    int main() {
        random::Rng rng, random::Error e = random::Rng::from_entropy();

        if (e.failed()) {
            return 1;
        }

        int faces[] = { 1, 2, 3, 4, 5, 6 };

        rng.shuffle(faces);
        io::printf("rolled %d, then %d\n", (int)(1 + rng.below(6)), faces[0]);

        return 0;
    }
    ```

    - **Generators:** `make(seed)` for a repeatable sequence, `from_entropy()` for a different one each run; the zero value is not seeded and debug builds report its use; a seed's numbers are fixed on every target and in every Cove version, and equal Rust's `SmallRng::seed_from_u64` and Zig's `DefaultPrng.init`; pass an `Rng *` to functions; one generator per thread.
    - **Numbers:** `bits` for the whole 64-bit range, `below` with its exact uniformity and the signed range `low + (int64_t)rng.below((uint64_t)(high - low) + 1)`, for `high - low` below `INT64_MAX`, as a `cove` fragment, `fraction` and `fraction_float` with their [0, 1) rule and a range `a + (b - a) * rng.fraction()`.
    - **Bytes and shuffles:** `fill`, little-endian words and the tail; `shuffle` on an array, a `Slice` and `List::as_slice_mut()`.
    - **Entropy:** `fill_entropy` for keys, tokens and seeds; it blocks only before the kernel's pool is first initialized; its errors.
    - **Limits:** `Rng` is not cryptographic; no global generator, no jump-ahead for parallel streams (seed each thread with `from_entropy` or its own seed), no distributions other than uniform; `getrandom` comes from Linux's and the BSDs' C libraries, not POSIX; `fill`'s bytes assume a little-endian target, as every target std builds for is.

- **`docs/std/README.md`:** after the `std::time` line ([:24](docs/std/README.md#L24)): `` - [`std::random`](random.md), random numbers: `Rng`, a seedable xoshiro256++ generator with unbiased bounded integers, fractions, bytes and shuffles, and `fill_entropy`, the operating system's random bytes. ``
- **`mkdocs.yml`:** `- std/random.md` after `- std/time.md` ([:176](mkdocs.yml#L176)).
- **`README.md`:** `std::random` after `std::time` in the feature list's standard-library line ([:101](README.md#L101)).
- **`docs/rationale/the-standard-library.md`:** after the `std::time` line ([:13](docs/rationale/the-standard-library.md#L13)): `` - `std::random`: a seedable generator and the operating system's random bytes. ``
- **`docs/from-c.md`:** three rows after the `nanosleep` row ([:213](docs/from-c.md#L213)), each linking [The standard library](rationale/the-standard-library.md): `srand(time(NULL))` and `rand() % n` → `random::Rng rng, random::Error e = random::Rng::from_entropy();`, then `rng.below(n)`, with no modulo bias, with `import std::random;`; `rand() / (RAND_MAX + 1.0)` → `rng.fraction()`; reading `/dev/urandom`, or a `getrandom` loop → `random::Error e = random::fill_entropy(buf, sizeof buf);`.
- **`docs/performance.md`:** the opening sentence, which lists every work, gains "random numbers, bounded integers, fractions, shuffles and byte fills" before "and vector, matrix and quaternion math".
- **`docs/performance/results.md`:** the new rows of each table, and a header line: the `Rng::` rows come from a later run of their own, on its date, with the same machine and tools, and the crates rand 0.10.2 and rand_core 0.10.1.
- **`docs/performance/contenders.md`:** a C row for PCG64 DXSM (`bench/compare/source/c_pcg.h`, header compiled as C by cove's build, with the run's flags; no); `std::mt19937_64` with `uniform_int_distribution`, `uniform_real_distribution` and `std::shuffle` added to the libstdc++ row; a Rust row `rand::rngs::SmallRng` (xoshiro256++) with `next_u64`, `random_range`, `random::<f64>`, `fill_bytes` and `SliceRandom::shuffle`, rand 0.10.2 over rand_core 0.10.1, compiled with the run's flags, no; and `Random.DefaultPrng` (`Xoshiro256`) with `next` and `fill`, and through `random()` `uintLessThan`, `float` and `shuffle`, added to the Zig row.
- **API reference:** `make api-docs` writes `docs/api/std/random.md` and the index.
- **`.agents/ssot/random.md`** (create), titled `# Random numbers`, after [.agents/ssot/time.md](.agents/ssot/time.md)'s layout:
    - a summary line;
    - Decisions: the user's decisions 1 to 5 above, with their dates;
    - Plan choices, from this plan: each Architecture Decision in one sentence, the names (`Rng`, `make`, `from_entropy`, `bits`, `below`, `fraction`, `fraction_float`, `fill`, `shuffle`, `fill_entropy`), the fixed sequence, the debug assert on `{}`, and the benchmark's five works;
    - Known gaps: `getrandom` is Linux's and the BSDs', not POSIX, so a system without it fails to compile `std::random` until files by operating system exist (ROADMAP.md, Portability); `fill` assumes a little-endian target, as `std::fmt` does.
- **`.agents/ssot/README.md`:** a line after Time: `` - [Random numbers](random.md): `std::random`'s `Rng`, xoshiro256++ seeded by SplitMix64 as Rust's `SmallRng` and Zig's `DefaultPrng`, its numbers fixed per seed; Lemire's `below`, 53-bit `fraction`, Fisher–Yates `shuffle`, little-endian `fill`; `fill_entropy` over `getrandom`; no global generator, no SIMD. ``
- **`.agents/ssot/benchmarks.md`:** a sentence in the plan choices: from plan `std-random`, open to change: `bench/compare/source/random_test.cove` compares `Rng`'s `bits`, `below(1000)`, `fraction`, `shuffle` of 4,096 ints and `fill` of 32 KiB, 4,096 values per iteration from a generator seeded once per call, with PCG64 DXSM in C (`c_pcg.h`), `std::mt19937_64` and `<random>`'s distributions, rand 0.10.2's `SmallRng` and Zig's `DefaultPrng`, Zig's bounded, float and shuffle rows through its `Random` interface; `Inputs` gains `random_words`, `random_fractions`, `random_ints` and `random_count`.
- **`ROADMAP.md`:**
    - the intro list ([:5](ROADMAP.md#L5)) adds `std::random` (a seedable generator and operating-system entropy) after `std::time`;
    - the Status table's tier 2 row ([:22](ROADMAP.md#L22)) drops `std::random` from what is left;
    - the `std::random` row ([:109](ROADMAP.md#L109)) becomes Done: xoshiro256++ with `fill_entropy` over `getrandom` (`plans/implemented/std-random.md`), with the measured ratios against `SmallRng` and `DefaultPrng` from step 10;
    - Recommended order item 6 ([:327](ROADMAP.md#L327)) moves `std::random` from Left to Done.
- **Not changed:** the spec, the tour, `docs/conventions.md` and the rationale's feature pages, which cover language features; `ARCHITECTURE.md`, since no compiler stage changes.

---

## Potential Challenges

- **The generator refuses a `See:` link to a missing page:** step 7 creates the empty `docs/api/std/random.md` before `make api-docs`.
- **`Cargo.lock` re-resolution:** a plain `cargo generate-lockfile` could move other pins to newer cached versions (`cfg-if` 1.0.5 is cached beside the pinned 1.0.4); `cargo check --offline` adds only the new packages. Check the diff.
- **rand 0.10's trait split:** `random_range` and `random` need `use rand::RngExt;`, which a planning build confirmed on toolchain 1.89, offline.
- **Zig's `Random` interface** calls its generator through a function pointer, so Zig's bounded, float and shuffle rows include that indirection; it is Zig's standard API, and the `bits` and `fill` rows call `Xoshiro256` directly.
- **C++'s rows use another generator:** they measure the common C++ choice, not the same work bit for bit, which their same-answer tests reflect.
- **Parallel plans touch the same lists:** `feature/std-net` and other tier 2 plans may change ROADMAP.md's rows, `mkdocs.yml`'s nav and the module lists; rebase and keep both lines.
- **A hex float literal with `f`:** `0x1.0p-24f` is C23; if the parser refuses it, write `(float)0x1.0p-24` and note it.

---

## Critical Files

- [lib/std/time.cove](lib/std/time.cove): the file layout, an `EINTR` loop and a small tier 2 module's doc comments.
- [lib/std/hash.cove](lib/std/hash.cove): `inline` hot functions, ported constants, the 128-bit multiply and the rotation written in place.
- [lib/std/os.cove:28](lib/std/os.cove#L28): imports, the export line and `error::from_errno()`.
- [lib/std/test.cove:38](lib/std/test.cove#L38): a private `import c` of a non-POSIX header.
- [docs/conventions.md](docs/conventions.md): the doc-comment layouts, the numbers rule and the static `make` rule.
- [docs/std/README.md](docs/std/README.md): the rules for every module.
- [plans/implemented/std-time-clock.md](plans/implemented/std-time-clock.md): the documents a new std module updates, including its audit's additions.
- [tests/std/source/list_test.cove:215](tests/std/source/list_test.cove#L215): `test::debug_checks()` with `test::expect_abort`.
- [bench/compare/source/sort_test.cove](bench/compare/source/sort_test.cove), [bench/compare/source/harness.cove](bench/compare/source/harness.cove), [bench/compare/source/c_ring.h](bench/compare/source/c_ring.h): a benchmark file, the inputs, and a C contender header.
- [bench/CLAUDE.md](bench/CLAUDE.md) and [.agents/ssot/benchmarks.md](.agents/ssot/benchmarks.md): the comparison's rules.

---

## Non-Goals

- **Distributions** (normal, exponential, weighted choice) and **ranges of signed or floating types:** one line of arithmetic over `below` and `fraction` covers ranges; distributions wait for a program that needs them.
- **Jump-ahead** (`jump`, `long_jump`) for parallel streams: seeding each thread from `from_entropy` serves until `std::thread` exists and asks for more.
- **A cryptographic generator** (ChaCha): `fill_entropy` gives secure bytes; a CSPRNG belongs with `std::crypto` (tier 4).
- **A global or thread-local generator:** see the decision; a program keeps its own.
- **SIMD target files:** see the decision.
- **`getentropy`, `arc4random` or `/dev/urandom`:** the user chose `getrandom`.
- **Benchmark rows for `fill_entropy`:** every contender makes the same `getrandom` system call, so a comparison would time the kernel against itself.

---

## Notes

[^choice]: Measured while planning on the AMD Ryzen 9 7900 of `docs/performance/results.md`, clang 20 `-O2`, best of five runs of 400 million values, in a scratch C file: 64-bit values at 0.61 ns for xoshiro256++, 0.94 ns for PCG64 XSL-RR (NumPy's `PCG64`) and 1.21 ns for PCG64 DXSM (NumPy's recommended `PCG64DXSM`); with `-march=x86-64-v3`, 0.60, 1.06 and 1.12 ns. Lemire bounded integers: 1.03 ns against 1.56 ns for PCG64 DXSM. Byte fills: 13.4 GB/s against 6.1 (DXSM) and 8.7 (XSL-RR). PCG64's step is a 128-bit multiply on the critical path, three or four cycles of latency per value; xoshiro's step is shifts and XORs. wyrand was 15% faster still (0.51 ns), but its 64-bit state gives a period of 2⁶⁴: with a thousand randomly seeded generators drawing 2⁴⁰ values each, their sequences overlap with odds about 1 in 16, against none to speak of for 2²⁵⁶ − 1. SplitMix64 alone has the same 64-bit period. Both PCG64 and xoshiro256++ pass TestU01's BigCrush and PractRand to the terabytes their authors report; xoshiro256++'s `++` scrambler avoids the weak low bits of xoshiro256+. The benchmark keeps a PCG64 DXSM row in C, so the choice can be checked again on any machine.

[^same-as-rust-zig]: rand 0.10.2's `SmallRng` is `Xoshiro256PlusPlus` on 64-bit targets, and its `seed_from_u64` runs SplitMix64 with the same constants; Zig 0.17.1's `std.Random.DefaultPrng` is `Xoshiro256`, whose `init` does the same. A planning build of rand 0.10.2 (offline, toolchain 1.89) gave `SmallRng::seed_from_u64(42).next_u64() == 0xd0764d4f4476689f`, the value a C port of the references gives, and Zig's own test pins `init(0)`'s first output `0x53175d61490b23df`, which equals Rust's `seed_from_u64(0)` test value.

[^zero-value]: A zero value that works would need `bits()` to test for it, or to store the state offset by a constant, on every call; principle 1 rules out a per-call cost for a construction mistake. The assert costs only debug builds. Zig's `Xoshiro256` and Rust's `Xoshiro256PlusPlus` also leave an all-zero state stuck; Rust maps it to `seed_from_u64(0)` only in `from_seed`, as `from_entropy` does here.

[^stability]: Rust's `SmallRng` promises no stable values across rand versions, which makes seeded tests break on upgrades; rand's named generators (`Xoshiro256PlusPlus`) do promise them. Naming the algorithm in the type (`Xoshiro256`) was considered; `Rng` with the promise in its doc comment reads better at every call, and a future generator gets its own name.

[^lemire]: Daniel Lemire, "Fast Random Integer Generation in an Interval", ACM Transactions on Modeling and Computer Simulation 29(1), 2019; Zig's `uintLessThan` is the same method, so its results equal std's. Rust's `random_range` uses Canon's method by default, which is biased with odds up to 1 in 2⁶⁴ unless its `unbiased` feature is on; on the benchmark's 4,096 draws it gives the same values, since the two differ only on events of odds about 1000 / 2⁶⁴ per draw. `below(0)` in a release build returns 0 without dividing, since the low half 0 is not below 0, but 0 is not a valid bound, so the doc comment states the precondition rather than that result.

[^getrandom]: glibc declares `getrandom` in `sys/random.h` since 2.25 without a feature macro, and a planning build with the main tree's `cove` compiled and ran a call to it; it needs `ssize_t`, which `std::libc::io` passes on. `getentropy`, which POSIX.1-2024 added, caps a call at 256 bytes and would need its own loop; the roadmap names `getrandom`. A mock of `getrandom` through `std::test::mock` replaces the call inside a std module (checked while planning with a copy of `lib/std` and a test that mocked it), so the failure paths have tests.

[^no-global]: C's `rand`, Rust's `rand::rng()` and Zig's `std.crypto.random` keep hidden state: a lock, or thread-local storage seeded on first use by a hidden `getrandom`, with a test on every call. Principle 1 says a caller pays only for what it asks for, and a passed `Rng *` costs nothing. A convenience global could come later as its own function without changing `Rng`.

[^no-simd]: Filling a buffer from four or eight interleaved xoshiro states in vector registers is faster, but it is another sequence: the same seed would give other bytes from `fill` than from `bits`. Principle 1's SIMD clause applies where measurements say it pays; 13 GB/s scalar is above what programs that draw random bytes need, and a vector generator can come later as its own type.

---

## Implementation Notes

- **`Rng::make` is `static inline`**, where the plan's Public API kept it out of line. Out of line, its four stores were vectorized in its own unit, and once link-time optimization inlined it, the caller kept the state in pairs of SSE registers across a loop with a run-time count: a `bits()` loop took 3.0 ns per value, where the inline `make` gives 0.6, as Rust's `SmallRng` does. Measured with a scratch program of four loops on this machine's release build.
- **`fill` and `shuffle` work on a local copy of the generator** and store it back at the end, two lines each beyond the plan's sketch. Through an `Rng *`, a byte store of `fill`, or a store of a `T` such as `uint64_t` in `shuffle`, may alias the state, which then went to memory on every step: `fill` through a pointer took 1.01 ns per word against 0.60 with the copy, a `shuffle` of `uint64_t`s 1.21 against 0.82 ns per element. The invariant: the method's draws read and write the copy only, and `*self` gets the copy's state on every exit, so the sequence is the one `bits()` would give: `fill_has_known_bytes` pins the next draw after a fill, and `shuffles_every_way` the next draw after a shuffle (added in audit round 1, which found the shuffle's store-back untested; the test fails with the store removed).
- **`tests/run.sh` lets the release runs with asserts skip the tests that mock** (pending the user's review). The plan's tests mock `getrandom`, the first mocks in std's tests, and mocks are off in every `--release` build (spec 7.9), so `std --release --cflag -UNDEBUG` and the target runs built like it skipped five tests and failed `check_std_run`'s rule that only plain `--release` skips. The rule now counts the skips whose reason is cove's `mocks are off under --release` and accepts a run with asserts when every skip is one of them; plain `--release` still must skip some, and debug and UBSan runs, where no mock skips, must skip none. `tests/CLAUDE.md` says so. The alternative, keeping the mock tests out of `tests/std`, would leave `fill_entropy`'s retry and failure paths untested in `make test`.
- **The benchmark's same-answer runs clear the random outputs in `harness::run`** to 0, as it clears every other answer, rather than the bits test filling `random_words` with `UNSET`: a contender that writes nothing would otherwise pass with std's words left from the run before. The C and C++ bits rows are checked for no word still 0 (odds 2^-64 per word) and for the same words from a second run.
- **The bench loops read the output pointer and the count once**, before their loops, in std's, C's and C++'s rows alike, as Rust's and Zig's loops take a slice once. Read through `in` in the loop, each store of a `uint64_t` may alias `in.random_count`, a `size_t` of the same type, which is then read again per value; std's bits row was 12% behind Rust's that way, a cost of the benchmark's loop, not of `Rng`.
- **The test file imports `memcpy` and `memset`** beside `memcmp`, which its mocks and the large-buffer test use.
- **The comparison's rows come from a run of `run.py` limited to `random_test`** (a wrapper that adds `--filter random_test` to each `cove test`), with the same flag sets, variants and machine as `make bench-compare`, so the run times only the new works, as the earlier later-run rows of `docs/performance/results.md` were.
- **One std row is slower than a contender of the same generator beyond both spreads:** `Rng::fill 32 KiB` against Rust's `fill_bytes` in the default flag set, 2669.39 ns ±3.5% against 2417.94 ns ±3.6% (ratio 0.906; 0.936 at -O3, 0.933 against Rust LLVM 20). The same row in the x86-64-v3 set has std ahead (1.1), and against Zig's `fill` std is ahead in both sets (1.05, 1.07). Both inner loops are the scalar xoshiro step and an 8-byte store, unrolled by four in std's; no cause was found in the disassembly.
- **The std clang 22 columns of the x86-64-v3 table are 30% to 40% slower than the clang 20 ones** for `bits`, `fraction` and `fill` (3239.85 against 2433.19 ns for `bits`), where the default set's clang 22 columns match clang 20's. It is clang 22's code for the same source under `-march=x86-64-v3`, the state carried in vector registers between the loops as clang 20 did before `make` was inline; Cove builds with clang 20 (`docs/build.md`), so the rows are reported as measured.
- **Audit round 1 fixes.** (1) `shuffles_every_way` now draws after its first shuffle and expects `K42[7]`, the eighth output, since the shuffle of eight elements calls `below` seven times, one draw each for these bounds. The invariant restored: after any method, the generator's state is the one its draws leave; the readers are every later draw on the same `Rng`, and the test pins it for `shuffle` as `fill_has_known_bytes` does for `fill`. (2) The skip rule of `tests/run.sh` is recorded in `.agents/ssot/tests.md` as a choice pending the user's review, beside the earlier choices that avoided mocks where a path could be reached without one, and `.agents/ssot/random.md` records the inline `make`, the local copies and the mock tests. Two inaccurate sentences found as advisories were corrected with them: the guide's odds of a second draw in `below` are at most `n / 2^64`, and the large-buffer test's comment now says one `getrandom` call returns the 100,000 bytes.
- **Final audit round fix.** The guide said every method's numbers equal Rust's `SmallRng` and Zig's `DefaultPrng` for a seed; only `bits` and `fill` equal both, `below` equals Zig's `uintLessThan` (Rust's `random_range` uses Canon's method, equal except on rare draws), `fraction` equals Rust's `random::<f64>`, and shuffles differ from both. The guide now names the matching methods, and `make`'s doc comment and the decision file say "the same 64-bit words". The test comment of `fill_entropy_fills_large_buffers` no longer quotes a per-call cap that predates Linux 5.18.
- **The two trailing rows are in `docs/performance/limits.md`** (user decision, 2026-12-23, after the run): `fill` against Rust's `fill_bytes` at default flags, and clang 22's `x86-64-v3` columns, so they are remembered for later speed work.
