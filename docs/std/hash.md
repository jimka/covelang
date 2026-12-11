# std::hash

[The standard library](README.md)

`std::hash` is hashing. The trait `Hash` gives a value a 64-bit hash for a hash map's keys: the built-in integer types,
`void *`, `const void *`, [`Str` and `String`](string.md) have it, and a type of yours gets it from a one-line impl.
`hash::word` hashes an integer or a pointer with one folded multiply, as foldhash does: the 128-bit product of two
64-bit words (with the built-in `uint128_t`, spec 7.10), its two halves xored, so every input bit reaches both the low
and the high bits of the result. `hash::rapidhash` is rapidhash V3 for byte strings. A `Str` key hashes as foldhash
hashes a string: one folded multiply up to 16 bytes, foldhash's long path above. `hash::siphash13` is SipHash-1-3 for
keys from untrusted input, and `std::hash::crc32` has `crc32::update`, zlib's CRC-32 for checksums.
`import std::hash;` gives these names as `hash::name`, and passes on `size_t` and `uint64_t`; `import std::hash::crc32;`
gives `crc32::update` and passes on `size_t` and `uint32_t`.

```cove
// hashes.cove
import std::io;
import std::string { Str };
import std::hash;
import std::hash::crc32;

/** The bucket of key among buckets, as a hash map would take it, for any key type with a Hash impl. */
uint64_t bucket<T: hash::Hash>(const T *key, uint64_t buckets) { return key.hash(0) % buckets; }

int main() {
    Str name = "hello";
    int id = 5;

    io::printf("%016llx\n", (unsigned long long)name.hash(0));
    io::printf("%016llx\n", (unsigned long long)hash::rapidhash("hello", 5, 0));
    io::printf("%llu %llu\n", (unsigned long long)bucket<Str>(&name, 64), (unsigned long long)bucket<int>(&id, 64));
    io::printf("%08x\n", (unsigned)crc32::update(0, "123456789", 9));

    return 0;
}
```

It prints:

```console
bfa72fca2da3f530
2e2d7651b45f7946
48 2
cbf43926
```

A `Str` hashes as foldhash hashes a string, so `name.hash(0)` and `hash::rapidhash("hello", 5, 0)` differ, and a
`String` of the same bytes hashes as its `Str`.

| Name | What it is |
| --- | --- |
| `Hash` | the trait of a hashable type, one const method `uint64_t hash(uint64_t seed)`; two values that `ops::Eq` finds equal hash equally under the same seed, and the result's low and high bits are both well mixed |
| `SipKey` | SipHash's 128-bit key, `k0` and `k1`: the key's first 8 bytes and the next 8, each read little-endian |
| `FOLD_LOW`, `FOLD_HIGH` | the two constants of `word`'s folded multiply, rapidhash's first two secrets |
| `size_t`, `uint64_t` | `stddef.h`'s and `stdint.h`'s own, passed on (`uint32_t` by `std::hash::crc32`) |

`folded_multiply`, `word` and every `Hash` impl are written `inline`, a hint, so a map's generic copy can inline the
hash; so are `rapidhash` and a `Str`'s hash, which call an out-of-line function above 16 bytes; `siphash13` and
`crc32::update` are ordinary functions, called. The costs are on 64-bit targets.

| Function | Does | Cost | Result |
| --- | --- | --- | --- |
| `hash::folded_multiply(a, b)` | the low and the high half of the 128-bit `a * b`, xored | one 64×64→128-bit multiply and an XOR | must use |
| `hash::word(x, seed)` | the hash of the word `x` under `seed`; `word(x, s)` is `word(x ^ s, 0)` | two XORs and a folded multiply | must use |
| `x.hash(seed)` for an integer type up to 64 bits or `bool` | `word` of `x` converted to `uint64_t`, so `(int)-1` hashes as `UINT64_MAX` | `word`'s | must use |
| `x.hash(seed)` for `int128_t`, `uint128_t` | one folded multiply of the two halves, so a value below 2⁶⁴ hashes as `word` of it | one more XOR than `word` | must use |
| `p.hash(seed)` for `void *`, `const void *` | `word` of the address | `word`'s | must use |
| `s.hash(seed)` for `Str`, `String` | up to 16 bytes, one folded multiply of two reads, the seed rotated by the length; above, foldhash's long path; then the top 16 bits xored into the low 16 | up to 16 bytes: two to four compares, two loads or three byte loads, a rotate, a shift, three XORs (four when the seed is not a constant) and a folded multiply; above, a call, one multiply per 16 bytes, two lanes up to 128 bytes, four up to 256 and six above; a `String` adds its inline-or-heap test | must use |
| `hash::rapidhash(data, size, seed)` | rapidhash V3 of `size` bytes, what the reference's `rapidhash_withSeed` returns | inline up to 16 bytes: two multiplies when the seed is a constant, else three, and two loads, or three byte loads under 4 bytes; above 16 bytes a call, and one more multiply per 16 bytes | must use |
| `hash::siphash13(data, size, key)` | SipHash-1-3 of `size` bytes under `key`, as Rust's `SipHasher13` computes it | a call; one SipRound per 8 bytes, then four | must use |
| `crc32::update(crc, data, size)` | the CRC-32 of `size` bytes continued from `crc`, zlib's `crc32(crc, data, size)`; start with 0 | a call; on x86-64, from 16 bytes, a test of the processor's features, which the runtime library reads once at startup (none when the flags enable VPCLMULQDQ and AVX-512 or the build defines `COVE_STD_NO_RUNTIME_SIMD`, which runs the fold the flags enable, [Instruction sets](../build/compiling.md#instruction-sets)), then a carry-less-multiply fold 512, 256 or 128 bits wide, the widest the processor runs (the portable code below 16 bytes or without PCLMULQDQ): two multiply instructions per register of the width, four registers a step once the input is four registers long, a Barrett reduction to 32 bits and the tables for the last 15 bytes at most; on AArch64 built with the CRC extension (`-march=armv8-a+crc`), one CRC32 instruction per 8 bytes and per remaining byte; otherwise, `crc32::portable`'s braid: per 24 bytes three 8-byte loads and 24 table loads in three independent chains, then slice-by-8 for the last block and the tail, one table load per remaining byte; 16 KiB of read-only tables | must use |

- `rapidhash`'s, `siphash13`'s and `crc32::update`'s outputs are the published algorithms' (rapidhash V3 at commit
  `1ae7842f59f25929a338e5a76e3fa350673e48e1` of github.com/Nicoshev/rapidhash, SipHash-1-3, zlib's CRC-32) and never
  change, so they may be stored. A `Hash` impl's output is for memory only and may change between Cove versions. A
  `Str`'s hash is not `rapidhash`'s, so a hash that is stored must come from `hash::rapidhash`.
- The bytes are read little-endian on every target, so the results are the references' everywhere, with no `#if`.
- `data` may be null when `size` is 0, in all three byte functions.
- `crc32::update` chains: `crc32::update(crc32::update(0, a, n), b, m)` is the CRC of `a` followed by `b`. Its argument
  order is zlib's, as `rapidhash`'s and `siphash13`'s are their references', so a port from C keeps its call.
- `std::hash` has no `import c` line; `std::hash::crc32` imports `immintrin.h` on x86-64 and `arm_acle.h` on AArch64.
  A program that imports `std::hash` holds `std::string`'s C files and those it imports; one that imports only
  `std::hash::crc32` does not.
- `std::hash::crc32::portable` is the braided code on every target, with the same `update`; std's tests compare the
  two, and on x86-64 each fold the processor runs with it.

## Keys of your own types

A struct key gets its hash from an impl that chains `hash::word` through the seed over its fields, and a pointer type
other than `void *` and `const void *` takes an impl of its own, which may be in any module (spec 3.8):

```cove
struct Point { int x; int y; }

impl hash::Hash for Point {
    uint64_t hash(uint64_t seed) const { return hash::word((uint64_t)self.y, hash::word((uint64_t)self.x, seed)); }
}

impl hash::Hash for Node * { uint64_t hash(uint64_t seed) const { return hash::word((uintptr_t)*self, seed); } }
```

- Two keys that are equal under `ops::Eq` must hash equally, so hash exactly what `equals` compares.
- An impl on a built-in or pointer type is allowed once per program (spec 3.8). There is no impl for `char *`: its
  `ops::Eq` compares addresses, so a consistent hash would hash the address, not the text; key the map by `Str`.
- A call on a pointer type with no impl is no error: `p.hash(seed)` finds no impl at the pointer's level and
  auto-derefs (spec 3.4), so it hashes what `p` points to. For `const char *name = "hello";`, `name.hash(0)` hashes
  `'h'`, the first byte. Write `((const void *)p).hash(seed)` to hash the address, or hash a `Str` for the text.
- An enum takes no impl (spec 3.8), so key a map by the enum's integer type. `float`, `double`, `_BitInt(N)` and complex
  types have no impl: a key bounded on `Hash` of one of them is a compile-time error that names the bound.

## Keys from untrusted input

`word`, a `Str`'s hash and `rapidhash` mix well, but an attacker who chooses keys can make them collide, seed or not,
and turn a hash map's lookups into a list's. `siphash13` with a secret 128-bit key resists that, at the cost of a
slower hash on every lookup, so it is opt-in through the key type:

```cove
hash::SipKey secret;    // filled from a random source at startup, and kept secret

struct Name { Str text; }

impl hash::Hash for Name {
    uint64_t hash(uint64_t seed) const {
        hash::SipKey key = { secret.k0 ^ seed, secret.k1 };    // the map's seed changes the key

        return hash::siphash13(self.text.data, self.text.len, key);
    }
}
```
