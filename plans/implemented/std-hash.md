# std::hash — Implementation Plan

## Overview

The standard library gets hashing, in two modules:

- **`std::hash`** ([lib/std/hash.cove](lib/std/hash.cove), new): the trait `Hash`, through which `std::map` and `std::set` (planned next) hash their keys, with impls for the built-in integer types, `void *`, `const void *`, `Str` and `String`; `folded_multiply` and `word`, one folded multiply for integer and pointer keys, as foldhash does; `rapidhash`, rapidhash V3 for byte strings; and `siphash13` with `SipKey`, SipHash-1-3 for keys from untrusted input.
- **`std::hash::crc32`** ([lib/std/hash/crc32.cove](lib/std/hash/crc32.cove), new): `update`, zlib's CRC-32 by slice-by-8 tables, in a leaf module of its own so that the later SIMD pass can add a `portable` submodule and target files to it without changing its import path or signature.

A *folded multiply* multiplies two 64-bit words into 128 bits (with the built-in `uint128_t`, spec 7.10) and XORs the two halves, so every input bit reaches both the low and the high bits of the result. Every hash output is checked against the reference implementations' published vectors, or, for rapidhash, which publishes none, against the reference header's own outputs at a pinned commit ([Addendum: test vectors](#addendum-test-vectors)). The work also adds two test files under `tests/std/source/`, the page `docs/std/hash.md` with its index line and `nav` entry, a decisions file `.agents/ssot/hashing.md`, and short additions to README, the tour, the rationale, From C to Cove, NOTES.md and ROADMAP.md. Neither the compiler nor the spec changes: this is a library-only change. The design was checked with a Cove prototype built by `build/release/cove` at `f9626f57`, and C prototypes of all three algorithms compared with the references.[^prototype]

**Budget: 0 lines of `src/`.** `lib/std/hash.cove` and `lib/std/hash/crc32.cove` together: at most **180 lines of code** (lines that are neither blank nor comments, braces included), not counting the CRC-32 table, which is exactly **274 generated lines**; and at most **330 lines in all**, table again excluded. The estimate is 150 code lines for `hash.cove` and 17 for `crc32.cove`. The tests are about 330 lines, the docs page about 140.

---

## Decisions Made by the User

Binding; this plan does not reopen them.

1. The roadmap's Tier 1 row ([ROADMAP.md:39](ROADMAP.md#L39)): rapidhash for byte strings, one folded multiply for integer and pointer keys (as foldhash does), SipHash-1-3 for keys from untrusted input, CRC32 by slice-by-8 tables. Carry-less-multiply CRC folding belongs to the later SIMD pass.
2. The 128-bit multiply is written with the built-in `uint128_t` (decided 2026-11-26, spec 7.10).
3. Zero cost: a caller pays only for what it uses; each function's cost is stated (ROADMAP.md, Principles 1).
4. SIMD comes in a later pass over tier 1 (decided 2026-11-26): no SIMD here; the CRC32 hot loop sits behind a function that pass can replace without changing its signature, and SIMD lives in small leaf modules with a `portable` submodule, one of them "a CRC32 module under `std::hash`" ([ROADMAP.md:196](ROADMAP.md#L196)).
5. 64-bit targets only. Naming: CamelCase types, snake_case functions and modules, UPPERCASE constants; single-capital type parameters.
6. Every declaration in `lib/std` has a doc comment; tests are Cove-native, in `tests/std/source/`.
7. Hash outputs are checked against the reference implementations' published test vectors.

---

## Architecture Decisions

### Follow `std::test`'s `Show`: a trait with one-line impls on built-in types, and `void *` and `const void *` only

`Hash` is written as [lib/std/test.cove:194](lib/std/test.cove#L194)'s `Show` is: a trait with one const method, then one impl per built-in type, each a one-line impl under a `/** … */` doc comment ([lib/std/test.cove:200](lib/std/test.cove#L200)). Pointers get impls for `void *` and `const void *` only, as `Show` does ([lib/std/test.cove:248](lib/std/test.cove#L248)).[^char-pointer] The module's shape (header comment, listed imports, `export { … }` of the C names its API uses, thin functions `inline`) follows [lib/std/string.cove:1](lib/std/string.cove#L1). The impls for `Str` and `String` live in `std::hash`, which the orphan rule allows (spec 3.5: the trait's module).[^impl-home]

### The trait: `uint64_t hash(uint64_t seed) const`

```cove
trait Hash {
    uint64_t hash(uint64_t seed) const;
}
```

- **One method, a 64-bit result.** A map's generic body calls `key.hash(seed)` on a `K` or a `const K *` (spec 8.7, "Calling a bound's methods"); the copy for each key type calls that type's impl, whose `inline` copy the C compiler can inline (spec 7.5).
- **`const`**, so it can be called through a `const K *` (spec 3.4 step 6).
- **A seed parameter.** The container owns the seed and passes it, `0` when it has none. This keeps a per-map seed open to the map plan without changing every impl later.[^seed]
- **The contract**, which the doc comment states: two values that `ops::Eq` finds equal hash equally under the same seed; the result has well-mixed low bits and high bits, since a Swiss table takes its bucket from the low bits and its 7-bit tag from the top bits.[^both-ends]
- **Outputs are for memory only.** A `Hash` impl's value may change between Cove versions and must not be stored. `rapidhash`, `siphash13` and `crc32::update` are the published algorithms, and their outputs never change.

### Integer and pointer keys: one folded multiply

```cove
enum : uint64_t {
    FOLD_LOW = 0x2D358DCCAA6C78A5,     // xored into word's low operand: rapidhash's first secret
    FOLD_HIGH = 0x8BB84B93962EACC9,    // xored into the high operand: rapidhash's second secret
};

inline uint64_t folded_multiply(uint64_t a, uint64_t b);    // low and high half of a * b, xored
inline uint64_t word(uint64_t x, uint64_t seed) { return folded_multiply(x ^ seed ^ FOLD_LOW, FOLD_HIGH); }
```

- Every integer type up to 64 bits, `bool` and the two pointer types hash as `word((uint64_t)*self, seed)`; a pointer converts through `uintptr_t`. A signed value converts with C's rules, so `(int)-1` hashes as `UINT64_MAX`.
- `int128_t` and `uint128_t` fold their two halves in one multiply, `folded_multiply(low ^ seed ^ FOLD_LOW, high ^ FOLD_HIGH)`, which is foldhash's 128-bit sponge. A 128-bit value below 2⁶⁴ therefore hashes as `word` of its low half.
- The constants are xored into **both** operands. With a bare `folded_multiply(x ^ seed, K)` for 128-bit keys, every key whose low half equals the seed hashes to 0, so all `n << 64` would collide under seed 0.[^fold-constants]
- `FOLD_LOW` and `FOLD_HIGH` are public enumerators, not a `static` array, because `word` and the 128-bit impls are exported `inline` functions, whose header copies may not use a `static` of their module (spec 7.5).

| Call | Result |
| --- | --- |
| `hash::word(0, 0)` | `0xCA813BF4C7ABF0A9` |
| `hash::word(5, 0)`, and `x.hash(0)` for `int x = 5;` or `uint128_t x = 5;` | `0x0F38B5EAD0825082` |
| `hash::word(UINT64_MAX, 0)`, and `x.hash(0)` for `int x = -1;` | `0xD111BBF2944BFA09` |
| `hash::word(42, 7)` | `0xE6E18BBCC4E267DC` |
| `x.hash(0)` for `uint128_t x = (uint128_t)1 << 64;` | `0xBC548987AD0779CC` |

### Byte strings: rapidhash V3, the reference's loops written as loops

`rapidhash(data, size, seed)` returns what rapidhash V3's `rapidhash_withSeed(key, len, seed)` returns, in its default build (`RAPIDHASH_COMPACT`, `RAPIDHASH_FAST`), as `rapidhash.h` at commit `1ae7842f59f25929a338e5a76e3fa350673e48e1` of [github.com/Nicoshev/rapidhash](https://github.com/Nicoshev/rapidhash) defines it.[^rapid-variant] The reference's seven unrolled lanes and its nested `if (i > 32) … if (i > 96)` chain become two loops over small tables ([Internal Structure](#internal-structure)); the C prototype matched the reference for every length from 0 to 2,000 under three seeds.

- `Str`'s impl hashes its bytes, `rapidhash(self.data, self.len, seed)`, and `String`'s hashes `self.as_str()` the same way, so a `String` and a `Str` of the same bytes hash equally; a map keyed by `String` can be searched with a `Str`.
- `rapidhash` is an ordinary exported function, not `inline`; the `Str` and `String` impls are `inline` and call it.[^rapid-not-inline]
- `hash.cove` keeps rapidhash's MIT notice in a `//` comment above `rapidhash`, as the licence requires of a port.[^mit]

### SipHash-1-3 for keys from untrusted input

```cove
struct SipKey { uint64_t k0; uint64_t k1; }
uint64_t siphash13(const void *data, size_t size, SipKey key);
```

`siphash13` is SipHash with one compression round and three finalization rounds, as Rust's `SipHasher13` computes it. `k0` is the key's first 8 bytes read little-endian and `k1` the next 8, as the reference reads its 16-byte key. The caller supplies the key; std has no random source yet, and reading one at startup would cost every program.

`siphash13` calls the module's `static inline uint64_t siphash_rounds(const void *data, size_t size, SipKey key, int compression, int finalization)` with `1, 3`. The round counts are constants after inlining, so the loops unroll. The test file reaches the static (spec 7.9, "Statics") and checks `siphash_rounds(…, 2, 4)` against the reference's own published SipHash-2-4 vectors as well, which checks the round function separately from the round counts.

A map opts into SipHash through its key type, not through `Hash`: a key struct of the user's whose `Hash` impl calls `siphash13` with a key the user keeps. The docs page shows the pattern; the map plan decides whether to offer more.[^sip-in-map]

### CRC-32 in its own leaf, `std::hash::crc32`, with zlib's chaining

```cove
uint32_t update(uint32_t crc, const void *data, size_t size);
```

`crc32::update(0, data, size)` is zlib's `crc32(0, data, size)`: CRC-32 with the reflected polynomial `0xEDB88320`, initial value and final XOR `0xFFFFFFFF`, as gzip, PNG and zip use. Passing the previous result chains it: `update(update(0, a, n), b, m)` is the CRC of `a` followed by `b`. The argument order is zlib's, as rapidhash's and SipHash's are their references', so a port from C keeps its call.[^arg-order]

- The module does not import `std::hash`, so a program that only checksums holds neither `std::hash` nor `std::string`.
- The eight 256-entry tables are one `static const uint32_t TABLES[8][256]` literal of 274 lines, produced once by the Python snippet in step 1 and checked by the test against tables computed bit by bit from the polynomial.[^table-literal]
- `update` is a plain exported function. The SIMD pass replaces its body, or moves it to `std::hash::crc32::portable` and re-exports it, with the same name and signature (decision 4).

### Read bytes little-endian by shifts, on every target

Multi-byte reads assemble bytes with shifts, `(uint64_t)p[0] | (uint64_t)p[1] << 8 | …`, in two helpers, `read32` and `read64`, each with a fixed width. clang 20 at `-O2` compiles each to one load (`movl`, `movq`) on x86-64, as checked; the results are the reference values on any byte order, with no `#if`.[^byte-order] A helper whose width is a run-time value does not compile to one load, so the widths stay fixed.

### What is `inline`

`folded_multiply`, `word` and every `Hash` impl function are `inline`, so a map's copy can inline the hash without link-time optimization. `rapidhash`, `siphash13` and `crc32::update` are not. The private helpers `read32`, `read64`, `rotate_left`, `sip_rounds`, `siphash_rounds`, `mix_blocks`, `finish` and `long_input` are `static inline`.

---

## Public API

```cove
// std::hash (lib/std/hash.cove)
import std::libc::stddef { size_t };
import std::libc::stdint;
import std::string { Str, String };
export { size_t, stdint::uint64_t };

trait Hash { uint64_t hash(uint64_t seed) const; }

enum : uint64_t { FOLD_LOW = 0x2D358DCCAA6C78A5, FOLD_HIGH = 0x8BB84B93962EACC9 };

inline uint64_t folded_multiply(uint64_t a, uint64_t b);
inline uint64_t word(uint64_t x, uint64_t seed);
uint64_t rapidhash(const void *data, size_t size, uint64_t seed);

struct SipKey { uint64_t k0; uint64_t k1; }
uint64_t siphash13(const void *data, size_t size, SipKey key);

impl Hash for bool, char, signed char, unsigned char, short, unsigned short, int, unsigned int,
     long, unsigned long, long long, unsigned long long        // word((uint64_t)*self, seed)
impl Hash for int128_t, uint128_t                               // one folded multiply of the two halves
impl Hash for void *, const void *                              // word((uintptr_t)*self, seed)
impl Hash for Str, String                                       // rapidhash of the bytes
```

(The `impl` lines are a summary: each is its own one-line impl, `inline uint64_t hash(uint64_t seed) const { … }`; the two 128-bit impls span several lines.) `data` may be null when `size` is 0, in all three byte functions.

```cove
// std::hash::crc32 (lib/std/hash/crc32.cove)
import std::libc::stddef { size_t };
import std::libc::stdint;
export { size_t, stdint::uint32_t };

uint32_t update(uint32_t crc, const void *data, size_t size);
```

**What `std::map` uses.** The map bounds its key on `hash::Hash + ops::Eq` and hashes with the method:

```cove
import std::hash;
import std::ops;

struct Map<K: hash::Hash + ops::Eq, V> { … }    // the map plan's fields, a seed among them if it wants one
uint64_t h = key.hash(seed);                     // key a K or a const K *; seed 0 when the map has none
```

A user's key type gets its hash from a one-line impl, usually through `hash::word` or `hash::rapidhash`. A pointer type other than `void *` and `const void *` needs one too, in any module (spec 3.8). Several fields chain through the seed: `hash::word(y, hash::word(x, seed))`.

---

## Internal Structure

Each snippet shows the shape the implementer copies; doc comments and the repo's blank lines are left out. Statements here may share a line for space; the file has one statement per line.

`rapidhash`, split so that no function passes ~30 lines (CODE_CONVENTIONS, Decompose):

```cove
static const uint64_t SECRETS[8] = {    // rapidhash V3's rapid_secret, in its order
    0x2D358DCCAA6C78A5, 0x8BB84B93962EACC9, 0x4B33A62ED433D4A3, 0x4D5A2DA51DE1AA47,
    0xA0761D6478BD642F, 0xE7037ED1A0B428DB, 0x90ED1765281C388C, 0xAAAAAAAAAAAAAAAA,
};

static const unsigned char TAIL_SECRETS[6] = { 2, 2, 1, 1, 2, 1 };    // the secret of each 16-byte step under 112 bytes

static inline uint64_t finish(uint64_t a, uint64_t b, uint64_t seed, size_t i) {
    uint128_t product = (uint128_t)(a ^ SECRETS[1]) * (b ^ seed);
    return folded_multiply((uint64_t)product ^ SECRETS[7], (uint64_t)(product >> 64) ^ SECRETS[1] ^ i);
}

// The 112-byte blocks: seven lanes of 16 bytes, xored together at the end.
static inline uint64_t mix_blocks(const unsigned char *p, size_t blocks, uint64_t seed) {
    uint64_t lanes[7] = { seed, seed, seed, seed, seed, seed, seed };
    for (size_t n = 0; n < blocks; n++) {
        for (int k = 0; k < 7; k++) {
            lanes[k] = folded_multiply(read64(p + 16 * k) ^ SECRETS[k], read64(p + 16 * k + 8) ^ lanes[k]);
        }
        p += 112;
    }
    return lanes[0] ^ lanes[1] ^ lanes[2] ^ lanes[3] ^ lanes[4] ^ lanes[5] ^ lanes[6];
}

static inline uint64_t long_input(const unsigned char *p, size_t size, uint64_t seed) {    // size > 16
    size_t i = size;
    if (i > 112) {
        size_t blocks = (i - 1) / 112;    // the reference loops while more than 112 bytes are left
        seed = mix_blocks(p, blocks, seed);
        p += 112 * blocks;
        i -= 112 * blocks;
    }
    for (size_t k = 0; i > 16 * (k + 1); k++) {    // at most 6 steps, since i <= 112 here
        seed = folded_multiply(read64(p + 16 * k) ^ SECRETS[TAIL_SECRETS[k]], read64(p + 16 * k + 8) ^ seed);
    }
    return finish(read64(p + i - 16) ^ i, read64(p + i - 8), seed, i);
}

uint64_t rapidhash(const void *data, size_t size, uint64_t seed) {
    const unsigned char *p = data;
    seed ^= folded_multiply(seed ^ SECRETS[2], SECRETS[1]);
    if (size > 16) { return long_input(p, size, seed); }
    uint64_t a = 0;
    uint64_t b = 0;
    if (size >= 8) { seed ^= size; a = read64(p); b = read64(p + size - 8); }
    else if (size >= 4) { seed ^= size; a = read32(p); b = read32(p + size - 4); }
    else if (size > 0) { a = (uint64_t)p[0] << 45 | p[size - 1]; b = p[size >> 1]; }
    return finish(a, b, seed, size);
}
```

How `long_input`'s block count matches the reference's `do { … } while (i > 112)`:

| `size` | `blocks` | `i` after the blocks |
| --- | --- | --- |
| 113 | 1 | 1 |
| 224 | 1 | 112 |
| 225 | 2 | 1 |

SipHash's state and rounds, as the reference's `SIPROUND`:

```cove
static inline uint64_t rotate_left(uint64_t x, int bits) { return x << bits | x >> (64 - bits); }    // bits in 1..63

static inline void sip_rounds(uint64_t *v, int count) {
    for (int r = 0; r < count; r++) {
        v[0] += v[1]; v[1] = rotate_left(v[1], 13); v[1] ^= v[0]; v[0] = rotate_left(v[0], 32);
        v[2] += v[3]; v[3] = rotate_left(v[3], 16); v[3] ^= v[2];
        v[0] += v[3]; v[3] = rotate_left(v[3], 21); v[3] ^= v[0];
        v[2] += v[1]; v[1] = rotate_left(v[1], 17); v[1] ^= v[2]; v[2] = rotate_left(v[2], 32);
    }
}

static inline uint64_t siphash_rounds(const void *data, size_t size, SipKey key, int compression, int finalization) {
    const unsigned char *p = data;
    // The reference's initial state: "somepseudorandomlygeneratedbytes" in ASCII, xored with the key.
    uint64_t v[4] = { key.k0 ^ 0x736F6D6570736575, key.k1 ^ 0x646F72616E646F6D,
                      key.k0 ^ 0x6C7967656E657261, key.k1 ^ 0x7465646279746573 };
    size_t whole = size - size % 8;
    for (size_t i = 0; i < whole; i += 8) {
        uint64_t m = read64(p + i);
        v[3] ^= m; sip_rounds(v, compression); v[0] ^= m;
    }
    uint64_t last = (uint64_t)size << 56;    // the length's low byte in the top byte, the rest of the input below
    for (size_t i = whole; i < size; i++) { last |= (uint64_t)p[i] << (8 * (i - whole)); }
    v[3] ^= last; sip_rounds(v, compression); v[0] ^= last;
    v[2] ^= 0xFF; sip_rounds(v, finalization);
    return v[0] ^ v[1] ^ v[2] ^ v[3];
}

uint64_t siphash13(const void *data, size_t size, SipKey key) { return siphash_rounds(data, size, key, 1, 3); }
```

CRC-32's loop, eight bytes per step, then byte by byte:

```cove
uint32_t update(uint32_t crc, const void *data, size_t size) {
    const unsigned char *p = data;
    crc = ~crc;
    for (; size >= 8; p += 8, size -= 8) {
        uint32_t low = crc ^ ((uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24);
        crc = TABLES[7][low & 0xFF] ^ TABLES[6][(low >> 8) & 0xFF] ^ TABLES[5][(low >> 16) & 0xFF] ^ TABLES[4][low >> 24]
            ^ TABLES[3][p[4]] ^ TABLES[2][p[5]] ^ TABLES[1][p[6]] ^ TABLES[0][p[7]];
    }
    for (; size > 0; p++, size--) { crc = TABLES[0][(crc ^ *p) & 0xFF] ^ crc >> 8; }
    return ~crc;
}
```

`TABLES[0][i]` is the classic byte table; `TABLES[k][i] = (TABLES[k - 1][i] >> 8) ^ TABLES[0][TABLES[k - 1][i] & 0xFF]`.

---

## Ordered Implementation Steps

Work in a worktree per `~/.claude/skills/_shared/worktree.md`. Light commands (`cove check`, `cove run` on one file, `cove test --filter`) run one at a time; `make test` runs only through the guarded wrapper (memory note "guarded-test-runs"), never two heavy runs at once.

1. **Generate the CRC-32 table text.** Run this snippet with `python3 -I` into a scratch file. It prints 274 lines, the longest 103 columns. Check: `wc -l` gives 274, and its third line starts `        0x00000000, 0x77073096, 0xEE0E612C`.

    ```text
    t = [[0] * 256 for _ in range(8)]
    for i in range(256):
        c = i
        for _ in range(8):
            c = (c >> 1) ^ 0xEDB88320 if c & 1 else c >> 1
        t[0][i] = c
    for k in range(1, 8):
        for i in range(256):
            t[k][i] = (t[k - 1][i] >> 8) ^ t[0][t[k - 1][i] & 0xFF]
    print("static const uint32_t TABLES[8][256] = {")
    for k in range(8):
        print("    {")
        for r in range(32):
            print("        " + ", ".join("0x%08X" % v for v in t[k][r * 8:r * 8 + 8]) + ",")
        print("    },")
    print("};")
    ```

2. **Write `lib/std/hash/crc32.cove`.** The license header; a module comment naming the algorithm, zlib's chaining, the SIMD pass's plan for this leaf and `docs/std/hash.md`; the imports and `export { size_t, stdint::uint32_t };` of the Public API; a `/** … */` doc comment, then the table from step 1; `update` as in Internal Structure, documented with its contract (zlib's `crc32`, chaining, `data` may be null when `size` is 0) and the note that the SIMD pass keeps its signature. Check: `build/debug_checked/cove check lib/std/hash/crc32.cove` from the worktree root reports nothing.
3. **Write `lib/std/hash.cove`.** In this order: license header; module comment (what the module holds, that `Hash` outputs are for memory only and the three algorithms' are fixed, the docs page); the imports and export of the Public API; `trait Hash` with its contract in the doc comment; the `FOLD_LOW` and `FOLD_HIGH` enum, each enumerator documented by an end-of-line `//` comment; `folded_multiply` and `word`, `inline`; the integer impls in `Show`'s order (`bool`, `char`, `signed char`, `unsigned char`, `short`, `unsigned short`, `int`, `unsigned int`, `long`, `unsigned long`, `long long`, `unsigned long long`), each one line under a `/** Hashes a `T` with `word`. */`-style comment; the `int128_t` and `uint128_t` impls (the signed one converts through `(uint128_t)*self` before shifting); the `void *` and `const void *` impls, with `Show`'s reason for having no other pointer impl adapted (a `char *` key would hash its address, not its text); the `Str` and `String` impls; then the private helpers `read32` and `read64` (`read64(p)` is `read32(p) | read32(p + 4) << 32`); rapidhash's MIT notice as a `//` block, `SECRETS`, `TAIL_SECRETS`, `finish`, `mix_blocks`, `long_input` and `rapidhash`; then `SipKey`, `rotate_left`, `sip_rounds`, `siphash_rounds` and `siphash13`. Every literal number is a named constant or carries a comment saying it is the reference's. Check: `build/debug_checked/cove check lib/std/hash.cove` reports nothing.
4. **Write `tests/std/source/hash/crc32_test.cove`** with the cases of [Expected Behaviour](#expected-behaviour) for CRC-32, and one `[[bench]]`, `update` over 4 KiB, in the shape of [tests/std/source/text/utf8_test.cove:98](tests/std/source/text/utf8_test.cove#L98). The table test computes each entry bit by bit and compares it with `crc32::TABLES[k][i]`, which a test file reaches (spec 7.9).
5. **Write `tests/std/source/hash_test.cove`** with the remaining cases, the vector tables of the Addendum as `static const` arrays, a generic `static uint64_t through_bound<T: hash::Hash>(const T *key, uint64_t seed) { return key.hash(seed); }` for the bound cases, and three `[[bench]]`s: `rapidhash` on a 16-byte key, `rapidhash` on 4 KiB and `siphash13` on a 16-byte key. Imports: `std::hash`, `std::string { Str, String, Error }`, `std::types`, `std::test`, `std::bench`.
6. **Run the hash tests**, from `tests/std`: `../../build/debug_checked/cove test --filter hash`, then with `--release`, then with `--release --cflag -UNDEBUG`. Check: every case passes in all three, with the same number run each time.
7. **Check the byte reads compile to loads.** Build the tests with `--release --cflag -fno-lto`, then disassemble `std__hash__rapidhash` from the test executable (its path is in docs/build.md, Testing) with `objdump -d`. Check: its short path loads with `movq` and `movl` at `(%reg)` and `-8(%reg,%reg)`, with no run of eight `movzbl`.
8. **Write `docs/std/hash.md`** ([Documentation Impact](#documentation-impact)), then build and run its whole-file example and paste its real output under "It prints:". Check: the output is the four lines in Expected Behaviour.
9. **Add the index line and the `nav` entry:** `docs/std/README.md` after the `std::pool` item ([docs/std/README.md:24](docs/std/README.md#L24)), and `std/hash.md` after `std/pool.md` in [mkdocs.yml:75](mkdocs.yml#L75).
10. **Update README, the tour, the rationale and From C to Cove** as Documentation Impact lists.
11. **Update ROADMAP.md and NOTES.md:** add `std::hash` (the `Hash` trait, rapidhash, SipHash-1-3, and CRC-32 in `std::hash::crc32`) to "Today std holds" ([ROADMAP.md:5](ROADMAP.md#L5)) and "Planned in `plans/std-hash.md`." to the end of the `std::hash` row's contents ([ROADMAP.md:39](ROADMAP.md#L39)); in NOTES.md, a sentence after the `std::pool` sentence of Status ([NOTES.md:7](NOTES.md#L7)) and a table row after `std::pool`'s ([NOTES.md:35](NOTES.md#L35)), `feature/std-hash` in its last column.
12. **Write `.agents/ssot/hashing.md`** and its index line in `.agents/ssot/README.md`, after the Pools line: the user's decisions (1 to 7 above, dated 2026-11-26 where the roadmap dates them), this plan's choices as "Plan choices, not the user's and open to change" (the trait's shape and seed, the module split and names, `void *` and `const void *` only, both fold constants, rapidhash's full variant, stable outputs of the three algorithms only, shifts for byte order, zlib's argument order), and the known gaps listed in Non-Goals that the user meets (pointer keys, enum keys).
13. **Run the whole suite through the guard** and the size check of Verification.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Create | `lib/std/hash.cove` |
| Create | `lib/std/hash/crc32.cove` |
| Create | `tests/std/source/hash_test.cove` |
| Create | `tests/std/source/hash/crc32_test.cove` |
| Create | `docs/std/hash.md` |
| Create | `.agents/ssot/hashing.md` |
| Modify | `.agents/ssot/README.md` |
| Modify | `docs/std/README.md` |
| Modify | `mkdocs.yml` |
| Modify | `README.md` |
| Modify | `docs/tour.md` |
| Modify | `docs/rationale.md` |
| Modify | `docs/from-c.md` |
| Modify | `ROADMAP.md` |
| Modify | `NOTES.md` |

---

## Expected Behaviour

All unit-testable in `tests/std` unless marked otherwise. "The bytes" means an array `b` of 1,000 bytes with `b[i] = (unsigned char)i`.

**`folded_multiply` and `word`**

- `folded_multiply(0x100000001, 0x100000001)` is `0x200000000`; `folded_multiply(UINT64_MAX, UINT64_MAX)` is `UINT64_MAX`; `folded_multiply(0, x)` is 0.
- `word` gives the table of "Integer and pointer keys". `word(x, s)` equals `word(x ^ s, 0)` for `x = 42, s = 7`: the seed only xors into the key.

**`Hash` impls**

- For variables `int`, `unsigned char` and `long long` holding 5, `x.hash(0)` is `word(5, 0)`; for `bool x = true;` it is `word(1, 0)`.
- For `int x = -1;` and `char c = -1;`, `x.hash(0)` and `c.hash(0)` are `word(UINT64_MAX, 0)`, `0xD111BBF2944BFA09`.
- For `uint128_t`: 5 hashes as `word(5, 0)`; `(uint128_t)1 << 64` under seed 0 gives `0xBC548987AD0779CC`; `((uint128_t)1 << 64) | 5` under seed 9 gives `0xCB75DB757659B52E`. For `int128_t x = -1;`, `x.hash(0)` is `folded_multiply(UINT64_MAX ^ FOLD_LOW, UINT64_MAX ^ FOLD_HIGH)`.
- `void *p = &x;` and `const void *q = &x;`: `p.hash(3)` and `q.hash(3)` are `word((uintptr_t)&x, 3)`.
- `Str s = "hello";` `s.hash(0)` is `0x2E2D7651B45F7946`, and a `String` holding `hello` gives the same; a `String` of 40 bytes (on the heap) hashes as the `Str` of the same bytes, `rapidhash(bytes, 40, 7)` under seed 7.
- `s.hash(1)` differs from `s.hash(0)`.
- Through the bound: `through_bound<int>`, `through_bound<uint128_t>`, `through_bound<void *>`, `through_bound<Str>` and `through_bound<String>` return what the direct calls above return.
- `through_bound<double>` and `through_bound<const char *>` do not compile: `'double' does not satisfy the bound 'Hash' of type parameter 'T' of 'through_bound' (spec 8.7)`. Manual: checked once with `cove check` on a scratch file, not added to the suite (the message is the compiler's existing one).

**`rapidhash`**

- The bytes, at each length of the Addendum's table, under seed 0 and under seed `0x0123456789ABCDEF`, give the table's two values. The lengths reach every path: 0, 1 to 3, 4 to 7, 8 to 16, each 16-byte step from 17 to 112, one and two 112-byte blocks, and 1,000.
- `rapidhash("hello", 5, 0)` is `0x2E2D7651B45F7946`; `rapidhash(nullptr, 0, 0)` is `0x0338DC4BE2CECDAE`, the length-0 row.

**`siphash13` and `siphash_rounds`**

- Key bytes `00 01 … 0F` (`k0 = 0x0706050403020100`, `k1 = 0x0F0E0D0C0B0A0908`), input the first `t` of the bytes, for `t` from 0 to 63: `siphash13` gives Rust's published SipHash-1-3 vectors, `siphash_rounds(…, 2, 4)` the reference's published SipHash-2-4 vectors (Addendum).
- `siphash13(nullptr, 0, key)` is the `t = 0` value, `0xABAC0158050FC4DC`.

**`crc32::update`**

| Input | `update(0, input, size)` |
| --- | --- |
| `""` (`nullptr`, 0) | `0x00000000` |
| `"a"` | `0xE8B7BE43` |
| `"123456789"` | `0xCBF43926`, the CRC catalogue's check value |
| `"The quick brown fox jumps over the lazy dog"` | `0x414FA339` |
| the bytes, 1 / 7 / 8 / 9 / 15 / 16 / 17 / 64 / 1,000 long | `0xD202EF8D` / `0xAD5809F9` / `0x88AA689F` / `0xBCE14302` / `0xA06C675E` / `0xCECEE288` / `0x2C183A19` / `0x100ECE8C` / `0x74E3FB41` |

- Chaining: `update(update(0, b, 500), b + 500, 500)` is `0x74E3FB41`, the 1,000-byte value.
- Every one of the 2,048 entries of `crc32::TABLES` equals the entry computed bit by bit from `0xEDB88320`; spot values `TABLES[0][1] = 0x77073096`, `TABLES[1][1] = 0x191B3141`, `TABLES[7][255] = 0x264B06E6`.

**The docs example** (`docs/std/hash.md`, manual: build and run it) prints:

```text
2e2d7651b45f7946
2e2d7651b45f7946
6 2
cbf43926
```

---

## Verification

- Steps 6 and 7 as written.
- `make test` through the guarded wrapper, once: `tests/std` passes in debug, `--release` and `--release --cflag -UNDEBUG` with equal counts; the docs' whole-file example compiles; `mkdocs build --strict` passes (the new page is in `nav`); `tests/project/test_vscode.sh` finds a doc comment on every new declaration.
- `cove test --bench --filter hash` from `tests/std`, once, to see the four benchmarks run; no numbers are asserted.
- Size, from the worktree root:

    ```sh
    lines() { grep -c -v -E '^\s*($|//|/\*\*|\*)' lib/std/hash.cove lib/std/hash/crc32.cove | awk -F: '{ s += $2 } END { print s }'; }
    echo "code: $(( $(lines) - 274 ))"    # at most 180
    cat lib/std/hash.cove lib/std/hash/crc32.cove | wc -l    # at most 330 + 274 = 604
    git diff --stat main -- src/    # empty
    ```

- `awk 'length > 120' lib/std/hash.cove lib/std/hash/crc32.cove` prints nothing.

---

## Documentation Impact

- **`docs/std/hash.md`** (new), in [docs/std/pool.md](docs/std/pool.md)'s layout, one page for `std::hash` and `std::hash::crc32`:
    - The intro: what each part is for (map keys, byte strings, untrusted keys, checksums); `import std::hash;` gives the names as `hash::name` and passes on `size_t` and `uint64_t`.
    - The whole-file example `// hashes.cove`: `import std::io;`, `import std::string { Str };`, `import std::hash;`, `import std::hash::crc32;`; a generic `uint64_t bucket<T: hash::Hash>(const T *key, uint64_t buckets) { return key.hash(0) % buckets; }`; a `main` that prints, each through `(unsigned long long)` with `%016llx`, `%llu` or `%08x`, `name.hash(0)` for `Str name = "hello";`, `hash::rapidhash("hello", 5, 0)`, `bucket<Str>(&name, 64)` and `bucket<int>(&id, 64)` for `int id = 5;`, and `crc32::update(0, "123456789", 9)`. Then "It prints:" and the four lines of Expected Behaviour.
    - A table of names (`Hash`, `SipKey`, `FOLD_LOW`, `FOLD_HIGH`, `size_t`, `uint64_t`) and a table of functions with Does, Cost and Result columns: `folded_multiply` (one 64×64→128-bit multiply and an XOR), `word` (two XORs and a folded multiply), `x.hash(seed)` per kind of type, `rapidhash` (a call; up to 16 bytes three multiplies and at most four loads; one more multiply per 16 bytes after that), `siphash13` (a call; one SipRound per 8 bytes, then four), `crc32::update` (a call; per 8 bytes one 4-byte load, eight table loads and their XORs; per remaining byte one table load; 8 KiB of read-only tables).
    - "Keys of your own types": a fragment (no file label) with `impl hash::Hash for Point` that chains `hash::word` over two fields, and `impl hash::Hash for Node *` through `(uintptr_t)*self`, with the rules: equal under `ops::Eq` means equal hashes; an impl on a pointer or built-in type may be in any module, once per program (spec 3.8); enums take no impl, so key a map by the enum's integer.
    - "Keys from untrusted input": `word` and `rapidhash` mix well but do not resist keys chosen to collide, seed or not; `siphash13` with a secret 128-bit key does. A fragment with a key struct whose `Hash` impl calls `siphash13` with a key the program keeps.
    - Notes: the three algorithms' outputs are fixed (rapidhash V3 at the pinned commit, SipHash-1-3, zlib's CRC-32) and may be stored; `Hash` outputs may change between versions; the bytes are read little-endian on any target; `data` may be null when `size` is 0; neither module has an `import c` line; a program that imports `std::hash` holds `std::string`'s C files and those it imports, which `std::hash::crc32` does not.
- **`docs/std/README.md`**: after the `std::pool` item, `- [`std::hash`](hash.md), hashing: the `Hash` trait that map keys implement, rapidhash for bytes, SipHash-1-3 for untrusted keys, and CRC-32 in `std::hash::crc32`.`
- **`mkdocs.yml`**: `- std/hash.md` after `- std/pool.md`.
- **`README.md:84`**: add `std::hash` after `std::pool` in the list.
- **`docs/tour.md`**: a **Hashing** bullet after the **Pools** bullet ([docs/tour.md:478](docs/tour.md#L478)): `import std::hash;` gives `Hash`, which the integer types, `void *`, `Str` and `String` have (`s.hash(0)`), `hash::rapidhash(data, size, seed)` for bytes, and `crc32::update(crc, data, size)` in `std::hash::crc32`, zlib's CRC-32; and `std::hash` in the list at [docs/tour.md:827](docs/tour.md#L827).
- **`docs/rationale.md`**, "The standard library" ([docs/rationale.md:1382](docs/rationale.md#L1382)): `std::hash` in the module list (line 1384); in **Why**, two sentences: a trait with one inlinable method gives a monomorphized map its hash, a folded multiply is the cheapest hash with good bits at both ends, rapidhash is the fastest well-tested byte hash with a 128-bit multiply, and SipHash is opt-in because it costs every lookup; in **Cost**, one sentence of the costs above; in **Not chosen**, three bullets: SipHash as the default hash (as Rust does: every lookup pays for flood resistance); the identity hash for integers (a Swiss table needs good top and bottom bits); CRC-32 inside `std::hash` itself (the SIMD pass gives it target files, so its own leaf keeps the import path).
- **`docs/from-c.md`**: a row after the `std::pool` row ([docs/from-c.md:192](docs/from-c.md#L192)): `crc32(0, buf, len)` from zlib, or a hand-written FNV-1a loop → `crc32::update(0, buf, len)` with `import std::hash::crc32;`, or `hash::rapidhash(buf, len, 0)` with `import std::hash;`, linking `rationale.md#the-standard-library`.
- **Spec and ARCHITECTURE.md**: no change; the module uses existing language features only.
- **`editors/vscode/debugger/`**: no change; no field of `Str`, `String`, `List`, `SmallList` or `Error` changes.

---

## Potential Challenges

- **An enumerator above `INT64_MAX`** (`FOLD_HIGH`): the enum has the fixed underlying type `uint64_t`, so C23 accepts it; the prototype compiled it with Cove at `f9626f57`.
- **A one-line impl over 120 columns**: the 128-bit impls are written on several lines with the method's own doc comment, as a multi-line impl's function needs one.
- **The table's brace layout**: brace elision is an error in Cove (ssot brace-lists), so each of the eight rows keeps its own `{ }`, as the generator prints them.
- **`siphash_rounds`' round counts must stay constants at the call**: it is `static inline` and `siphash13` passes literals, so the loops unroll; do not make the counts parameters of an exported function.
- **A failed vector check names no length**: `test::equal` prints the two values and the line; put the vectors in a `Row` array with the length beside each value, so a failure's values identify the row.

---

## Critical Files

- [lib/std/test.cove:194](lib/std/test.cove#L194) to 251: `Show`, the precedent for the trait and its one-line impls on built-in and pointer types.
- [lib/std/string.cove](lib/std/string.cove): the module's shape, `Str` (line 18), `String` (line 32) and `String::as_str` (line 154).
- [lib/std/pool.cove:33](lib/std/pool.cove#L33): a trait impl in std with its doc comments.
- [tests/std/source/text/utf8_test.cove](tests/std/source/text/utf8_test.cove): a std test file with row tables and a `[[bench]]`; [tests/std/source/mem/arena_test.cove](tests/std/source/mem/arena_test.cove) for a submodule's test path.
- [docs/std/pool.md](docs/std/pool.md) and [docs/std/README.md](docs/std/README.md) (Rules for every module): the page layout and the doc-comment rules.
- docs/spec.md sections 3.8 (impls on built-in and pointer types), 7.5 (inlining), 7.9 (statics in tests), 7.10 (`uint128_t`), 8.7 (bounds).
- `rapidhash.h` at commit `1ae7842f59f25929a338e5a76e3fa350673e48e1` of github.com/Nicoshev/rapidhash, the reference the port follows line for line.

---

## Non-Goals

- **Equality for `Str` and `String`.** Neither has an `ops::Eq` impl today, so `Map<Str, V>` needs one; it belongs in `std::string` (the type's module) and to the map plan, which also decides what `==` on two `Str`s means there.
- **Pointer keys other than `void *` and `const void *`.** Cove has no impl over every pointer type (spec 8.6 allows generic impls on generic structs only), so each pointer key type needs a one-line impl; a `char *` key hashing its address would look like hashing its text. The bound error says so where it happens. Recorded as a gap in `hashing.md`.
- **Enum keys.** An impl cannot attach to an enum (spec 3.8), so an enum key is hashed through its integer type. Recorded as a gap.
- **Floating-point keys.** `-0.0 == 0.0` and `NaN != NaN` make a hash consistent with `==` a design question of its own; the bound error tells the user.
- **`_BitInt` and complex keys**: no impl attaches to them (spec 3.8).
- **Hashers that take bytes piece by piece** (Rust's `Hasher`): a key hashes in one call; chaining through the seed covers several fields.
- **CRC32C, carry-less multiplication and SIMD**: the SIMD pass (decision 4).
- **A random seed or key source**: std has no `std::random` yet; the map plan decides on a per-map seed.
- **rapidhash's Micro and Nano variants** and its `RAPIDHASH_PROTECTED` mode.

---

## Addendum: test vectors

**rapidhash V3**, `rapidhash_withSeed(b, size, seed)` over the bytes, produced by compiling the reference header at commit `1ae7842f59f25929a338e5a76e3fa350673e48e1` with clang 20 on x86-64. rapidhash publishes no vector set, so these are the reference implementation's outputs.[^rapid-vectors]

| `size` | seed 0 | seed `0x0123456789ABCDEF` |
| --- | --- | --- |
| 0 | `0x0338DC4BE2CECDAE` | `0x565EF32CD8EFB3DD` |
| 1 | `0x4F23C791B16EBA02` | `0x21B86E20524C02F2` |
| 2 | `0xFD31E98C893FA10F` | `0x49F2CC2040DB160D` |
| 3 | `0xDBD091BCF57AE814` | `0x560729180BA4E5E1` |
| 4 | `0x46FEF26DB4943ADF` | `0x44E17CFDE28C8F88` |
| 7 | `0x7F403E573BB8EBC1` | `0x7B47213F333DD2AF` |
| 8 | `0xDA56413FF396AF3E` | `0x2C32A430EE288254` |
| 15 | `0x8EC6DFEA933104BB` | `0x7DD69BB140D29F99` |
| 16 | `0xD6BFC1BCF7E9CA19` | `0x161D86E479AC3B04` |
| 17 | `0x7508C9E74D5B5366` | `0xCFF30E69BC382FE2` |
| 32 | `0xC0186990F026B180` | `0x0A59EE0EBFA9FF9F` |
| 33 | `0xEB4FF8393398A779` | `0xAB21E3A8F64FCBDA` |
| 48 | `0xECD5ED3E946F9C91` | `0xF5CB7F8447D279B6` |
| 49 | `0x635A714C24C02D64` | `0x5DB6F6BF378349F9` |
| 64 | `0xD1A6CC5FE6CF87F4` | `0xDC4E3FDE20D9306A` |
| 65 | `0x0D4B77027AE7D700` | `0x3E7402C00488613E` |
| 80 | `0xE7E477A0DFFEAE1F` | `0x22AEF321CEB0FC0B` |
| 81 | `0xAB742CAAB8765CD2` | `0xCE3328F004805C03` |
| 96 | `0x1E9A8D81B63DE536` | `0x86EC308B1FD2A2A7` |
| 97 | `0x07784269B17CBBFE` | `0x0795DED4141DDE6B` |
| 112 | `0x667174637FD34AE7` | `0x3D759CC00AEBA4AF` |
| 113 | `0xABAF0E2BDACF7E23` | `0x8044AD9CDC0B029B` |
| 224 | `0xEEFA9C2E54FC0DF1` | `0x3F04C7FB9B8D5289` |
| 225 | `0xF6C6E7081AB8456D` | `0x461A4929D3F044E0` |
| 1000 | `0x2A6BE558A956FAF3` | `0x948E7D3BB82751D9` |

**SipHash-1-3**, 64 values for `t` = 0 to 63, from Rust's `test_siphash_1_3` (`library/coretests/tests/hash/sip.rs`, rust-lang/rust at commit `988eb1997014987caad878699ee1e7c000214508`), whose byte arrays are read here little-endian as `uint64_t`. The reference C code compiled with `-DcROUNDS=1 -DdROUNDS=3` gives the same 64 values.

```text
0xABAC0158050FC4DC, 0xC9F49BF37D57CA93, 0x82CB9B024DC7D44D, 0x8BF80AB8E7DDF7FB,
0xCF75576088D38328, 0xDEF9D52F49533B67, 0xC50D2B50C59F22A7, 0xD3927D989BB11140,
0x369095118D299A8E, 0x25A48EB36C063DE4, 0x79DE85EE92FF097F, 0x70C118C1F94DC352,
0x78A384B157B4D9A2, 0x306F760C1229FFA7, 0x605AA111C0F95D34, 0xD320D86D2A519956,
0xCC4FDD1A7D908B66, 0x9CF2689063DBD80C, 0x8FFC389CB473E63E, 0xF21F9DE58D297D1C,
0xC0DC2F46A6CCE040, 0xB992ABFE2B45F844, 0x7FFE7B9BA320872E, 0x525A0E7FDAE6C123,
0xF464AEB267349C8C, 0x45CD5928705B0979, 0x3A3E35E3CA9913A5, 0xA91DC74E4ADE3B35,
0xFB0BED02EF6CD00D, 0x88D93CB44AB1E1F4, 0x540F11D643C5E663, 0x2370DD1F8C21D1BC,
0x81157B6C16A7B60D, 0x4D54B9E57A8FF9BF, 0x759F12781F2A753E, 0xCEA1A3BEBF186B91,
0x2CF508D3ADA26206, 0xB6101C2DA3C33057, 0xB3F47496AE3A36A1, 0x626B57547B108392,
0xC1D2363299E41531, 0x667CC1923F1AD944, 0x65704FFEC8138825, 0x24F280D1C28949A6,
0xC2CA1CEDFAF8876B, 0xC2164BFC9F042196, 0xA16E9C9368B1D623, 0x49FB169C8B5114FD,
0x9F3143F8DF074C46, 0xC6FDAF2412CC86B3, 0x7EAF49D10A52098F, 0x1CF313559D292F9A,
0xC44A30DDA2F41F12, 0x36FAE98943A71ED0, 0x318FB34C73F0BCE6, 0xA27ABF3670A7E980,
0xB4BCC0DB243C6D75, 0x23F8D852FDB71513, 0x8F035F4DA67D8A08, 0xD89CD0E5B7E8F148,
0xF6F4E6BCF7A644EE, 0xAEC59AD80F1837F2, 0xC3B2F6154B6694E0, 0x9D199062B7BBB3A8,
```

**SipHash-2-4**, 64 values for `t` = 0 to 63, the reference's published `vectors_sip64` (`vectors.h` of github.com/veorq/SipHash at commit `32d067603b93b47828700880649198e0bfbbcffa`), read little-endian:

```text
0x726FDB47DD0E0E31, 0x74F839C593DC67FD, 0x0D6C8009D9A94F5A, 0x85676696D7FB7E2D,
0xCF2794E0277187B7, 0x18765564CD99A68D, 0xCBC9466E58FEE3CE, 0xAB0200F58B01D137,
0x93F5F5799A932462, 0x9E0082DF0BA9E4B0, 0x7A5DBBC594DDB9F3, 0xF4B32F46226BADA7,
0x751E8FBC860EE5FB, 0x14EA5627C0843D90, 0xF723CA908E7AF2EE, 0xA129CA6149BE45E5,
0x3F2ACC7F57C29BDB, 0x699AE9F52CBE4794, 0x4BC1B3F0968DD39C, 0xBB6DC91DA77961BD,
0xBED65CF21AA2EE98, 0xD0F2CBB02E3B67C7, 0x93536795E3A33E88, 0xA80C038CCD5CCEC8,
0xB8AD50C6F649AF94, 0xBCE192DE8A85B8EA, 0x17D835B85BBB15F3, 0x2F2E6163076BCFAD,
0xDE4DAAACA71DC9A5, 0xA6A2506687956571, 0xAD87A3535C49EF28, 0x32D892FAD841C342,
0x7127512F72F27CCE, 0xA7F32346F95978E3, 0x12E0B01ABB051238, 0x15E034D40FA197AE,
0x314DFFBE0815A3B4, 0x027990F029623981, 0xCADCD4E59EF40C4D, 0x9ABFD8766A33735C,
0x0E3EA96B5304A7D0, 0xAD0C42D6FC585992, 0x187306C89BC215A9, 0xD4A60ABCF3792B95,
0xF935451DE4F21DF2, 0xA9538F0419755787, 0xDB9ACDDFF56CA510, 0xD06C98CD5C0975EB,
0xE612A3CB9ECBA951, 0xC766E62CFCADAF96, 0xEE64435A9752FE72, 0xA192D576B245165A,
0x0A8787BF8ECB74B2, 0x81B3E73D20B49B6F, 0x7FA8220BA3B2ECEA, 0x245731C13CA42499,
0xB78DBFAF3A8D83BD, 0xEA1AD565322A1A0B, 0x60E61C23A3795013, 0x6606D7E446282B93,
0x6CA4ECB15C5F91E1, 0x9F626DA15C9625F3, 0xE51B38608EF25F57, 0x958A324CEB064572,
```

**CRC-32**: `0xCBF43926` for `"123456789"` is the CRC catalogue's published check value for CRC-32/ISO-HDLC; `0x414FA339` for the fox sentence is widely published; the other values in Expected Behaviour are zlib's `crc32`, through Python's `zlib.crc32`.

## Implementation Notes

- **The `int128_t` impl.** The plan has each 128-bit impl fold its own halves; the `int128_t` impl converts to `uint128_t` in a local and returns that local's `hash(seed)`, the `uint128_t` impl's fold, so the two cannot drift apart and the file stays inside the line budget. The results are the plan's: `(int128_t)-1` hashes as `folded_multiply(UINT64_MAX ^ FOLD_LOW, UINT64_MAX ^ FOLD_HIGH)`, as the test checks.
- **Size.** 164 lines of code (budget 180) and 604 lines in all with the 274-line table (budget 604, exactly): the first draft had 611, and comment lines were shortened to fit (the rapidhash notice's blank `//` line, the CRC table's note, the fold constants' note); the MIT notice itself is whole. `src/` is unchanged, and no line passes 120 columns.
- **Test-first.** The two test files were written from Expected Behaviour and the Addendum's vectors, with values taken from the plan, never from the code's output, and passed on their first run (13 tests, debug, `--release` and `--release --cflag -UNDEBUG`). To see them fail, the modules were copied to a scratch `COVE_HOME` and mutated (one `TAIL_SECRETS` entry, SipHash's finalization constant, one bit of `FOLD_HIGH`, one CRC table digit): 7 of the 13 tests failed, each mutation caught by at least one, the table digit only by the bit-by-bit table test. `crc32_test.cove` also imports `std::string { Str }`, for its rows of text.
- **Manual checks.** `through_bound<double>` and `through_bound<const char *>` in a scratch file give `'double' does not satisfy the bound 'Hash' of type parameter 'T' of 'through_bound' (spec 8.7)` and the same for `'const char *'`. Step 7: in `--release --cflag -fno-lto`, `std__hash__rapidhash`'s short path loads with `mov (%rdi),%rdx`, `mov -0x8(%rdi,%rsi,1),%rax`, `mov (%rdi),%edx` and `mov -0x4(%rdi,%rsi,1),%eax`; its four `movzbl` are the three bytes of the 1-to-3-byte path and the `TAIL_SECRETS` index. The docs example printed the four lines of Expected Behaviour, and the page's three fragments compiled and ran in a scratch file.
- **Audit round 1, `char -1`.** Expected Behaviour's `char c = -1;` hashing as `word(UINT64_MAX, 0)` holds only where `char` is signed; on aarch64 Linux, a supported target, it is 255. Invariant restored: a test's expected value holds on every target std supports. The test now uses `signed char c = -1;`, which every target gives -1, keeps `char` covered with a `char` holding 5 (audit round 2's advisory), and the `char` impl's doc comment says that a negative `char` converts as C converts it where `char` is signed, instead of promising `UINT64_MAX`. Nothing else reads the case.
- **Audit round 1, the docs' costs.** The 128-bit impls cost one XOR more than `word`, not two (`high ^ FOLD_HIGH` is the only addition); rapidhash's short path does two loads, or three byte loads under 4 bytes, not "at most four"; and CRC-32's 8-byte step also loads `p[4]` to `p[7]`. Invariant: the page's Cost column is the work the code does. Only `docs/std/hash.md` states these three costs; the rationale's Cost sentence, which states an integer's hash too, now says a folded multiply (audit round 3).
- **Audit round 1, advisory fixes made (pending the user's review).** Each in budget and small: the build notes "clang compiles it to one load" and "Internal: … the loops unroll" left the doc comments of `read32`, `read64` and `siphash_rounds`, the last as a `//` comment in its body (docs/std/README.md, Rules: notes on how a declaration is built go in `//` comments); `Hash`'s doc comment no longer names `std::map` and `std::set`, which do not exist yet, and `word`'s no longer claims to be what every integer impl returns (the 128-bit impls fold both halves); `SECRETS` starts with `FOLD_LOW` and `FOLD_HIGH` instead of repeating their literals; blank lines around multi-line statements in `update`, `siphash_rounds` and the tests (CODE_CONVENTIONS). Not changed: the `import std::libc::stdint;` and `export { stdint::uint64_t }` form, which the plan set, and tests of the impls that are the same one line as the tested ones. The size is unchanged: 164 lines of code and 604 in all.
- **Audit round 3, a call on another pointer type (pending the user's review).** The final round found that `p.hash(seed)` on a pointer type with no impl (`int *`, `const char *`) compiles and hashes the pointee, since method lookup auto-derefs (spec 3.4), while the `void *` impl's doc comment, copied from `Show`, and the page said such a key "would hash its address" or "takes an impl of its own". Invariant restored: what the docs and hover say a call does is what it does. The `void *` impl's doc comment (within its two lines, so the size is unchanged) and a bullet of `docs/std/hash.md` now say that the call hashes the pointee and how to hash the address or the text; `pointers_hash_their_address` pins `text.hash(3) == word('h', 3)` and the `const void *` cast; `hashing.md`'s gap line records it. Whether the call should be a diagnostic is the user's decision, since it changes auto-deref (a decided area) and must keep the `const K *` to `K` auto-deref a map relies on. Also from that round: the CRC table test's failure message now prints the expected entry too.
- **Verification run.** `make` (debug_checked, clang-tidy gate) passed, and `make test` through the guarded wrapper passed 520 of 520 at the final tree, `tests/std` in its three builds, the docs' whole-file example and `test_vscode.sh`'s doc-comment check among them. `mkdocs build --strict` passed with the main tree's pinned MkDocs. `cove test --bench --filter hash` ran the four benchmarks once (on this machine about 1.7 µs for CRC-32 of 4 KiB, 0.9 ns and 121 ns for rapidhash of 16 bytes and 4 KiB, 7.4 ns for SipHash-1-3 of 16 bytes; no number is asserted). The fixes after audit round 3 were checked by the hash tests and this run, not by a further audit round, since round 3 was the cap.

---

## Notes

[^prototype]: The Cove prototype (a single file, at `f9626f57` with `build/release/cove run`) held the trait, `FOLD_LOW` and `FOLD_HIGH`, `folded_multiply`, `word`, impls for `int`, `uint128_t`, `const void *`, `Str` and `String`, `rapidhash` with its loops, and a generic bounded on the trait. It printed the reference values for rapidhash at lengths 0, 113 and 1,000, `0x2E2D7651B45F7946` for `"hello"` through the bound for both `Str` and `String`, and the `word` values of the table. A second prototype checked the map's case: a generic in one module, bounded on a trait of a second module that holds the impls on `int` and `Str`, called from a third module that imports only the first; it compiled and gave the expected values. C prototypes of the restructured `rapidhash` (every length 0 to 2,000, three seeds), of `siphash_rounds` (1-3 and 2-4, all 64 lengths) and of the slice-by-8 `update` (the CRC values above and chaining) matched their references.

[^char-pointer]: `Show` gives the reason in its doc comment: a `char *` impl would make a comparison of addresses look like a comparison of text. For hashing it is worse: `ops::Eq` on two `char *` compares addresses, so a consistent `Hash` would hash the address, and a `Map<const char *, V>` would then miss every lookup by an equal string at another address. Without the impl the map is rejected at compile time with the bound error, which points the user to `Str`.

[^impl-home]: The orphan rule (spec 3.5) allows `impl Hash for Str` in `std::string` or in `std::hash`. In `std::string` it would make every string user import `std::hash`. In `std::hash` it makes hash users import `std::string`, which a map's users import anyway (it pulls in `std::error`, `std::mem` and `std::list`, which a container needs). `std::hash::crc32` stays free of both.

[^seed]: Without a seed parameter, a map could only seed by mixing `key.hash()` with its seed afterwards, which keeps every collision of the unseeded hash. With it, a per-map seed changes which keys collide in `rapidhash`. A seed of 0, passed by a map that has none, costs one XOR with a register. Adding the parameter later would change the signature of every user's impl.

[^both-ends]: `research/tier1-performance.md` section 2.2: a Swiss table takes H1 from the low bits and the 7-bit H2 from the top bits, so the identity hash, which C++'s `std::hash<int>` uses, would put consecutive integers in consecutive buckets with equal tags.

[^fold-constants]: foldhash folds `(low ^ per-hasher seed) * (high ^ fold seed)`, where its fold seed is random per process. With a fixed constant on the high operand only and seed 0, every `uint128_t` key with a zero low half hashes to 0, which `(uint128_t)n << 64` keys hit naturally. XORing a constant into the low operand too moves the zero product to keys whose low half is `seed ^ FOLD_LOW`, which natural keys do not hit. The constants are rapidhash's first two secrets: odd, with balanced bits, and already in the module.

[^rapid-variant]: rapidhash V3 has three variants: the full one, Micro (faster up to 512 bytes, 15 to 20% slower above 1 KiB, about 140 instructions) and Nano (fastest up to 48 bytes). The full one serves both map keys and the content digests the compiler port will need (ROADMAP.md, After tier 1); its code is a few lines longer than Micro's once its seven lanes are a loop.

[^rapid-not-inline]: `rapidhash` is about 50 lines of code with its helpers; an `inline` copy in the header of every importer would compile it into each module that hashes a string. The call costs about a nanosecond against the 2.5 to 3.8 ns that `research/string-performance.md` section 3.4 measured for this hash on 44-byte keys, and release builds use link-time optimization by default (docs/build.md, `lto`), which can inline it anyway.

[^mit]: rapidhash is MIT-licensed (Copyright (C) 2025 Nicolas De Carli). The port keeps its constants and its structure, so it is a copy of a substantial portion in the licence's sense; the notice costs comment lines only. SipHash's reference is CC0 and needs no notice; the module comment credits it. The CRC-32 tables are computed from the polynomial.

[^sip-in-map]: `Hash::hash` takes a 64-bit seed, which cannot carry SipHash's 128-bit key. Making the trait take a key struct instead would make every integer hash pay for passing it. A key type of the user's that holds or reaches its own `SipKey` keeps the cost on the keys that need it, which is the zero-cost rule.

[^arg-order]: zlib's `crc32(crc, buf, len)` puts the running value first; rapidhash's `rapidhash_withSeed(key, len, seed)` and SipHash's `siphash(in, inlen, k, …)` put the data first. Matching each reference keeps ports from C a rename, and keeps `update(previous, …)` reading as a continuation.

[^table-literal]: C has no way to compute an array at compile time, and filling the tables at first use needs a flag that a `static` local of an exported function may not be (spec 7.5), plus a race between threads. The literal costs 274 lines of data and nothing at run time; the test regenerates it, so a wrong digit is caught.

[^byte-order]: `memcpy` into a `uint64_t` would read the host's byte order and give other hashes and CRCs on a big-endian target, without saying so. The shifts give the reference values everywhere. Checked with clang 20 at `-O2` for x86-64: `read64` and `read32` each compile to one `movq` or `movl`, `read64(p + size - 8)` to `movq -8(%rdi,%rsi)`. A single helper with its width as a variable, `read_le(p, n)` with `n = size >= 8 ? 8 : 4`, compiled to a byte loop instead, so the widths are fixed per helper.

[^rapid-vectors]: The C repository (`rapidhash.h`, `bench/`, `collisions/`, `old_version/`) publishes no test vectors, so decision 7 cannot be met to the letter for rapidhash. The outputs above come from the reference header itself, so a port that matches them computes rapidhash V3; the report raises this with the user. The commit is pinned because the project's versions give different outputs.
