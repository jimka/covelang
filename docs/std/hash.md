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

/**
 * The bucket of a key, as a hash map would take it, for any key type with a `Hash` impl.
 *
 * Parameters:
 * - `key`: the key.
 * - `buckets`: the number of buckets.
 *
 * Returns:
 * - `uint64_t`: the bucket, below `buckets`.
 */
uint64_t bucket<T: hash::Hash>(const T *key, uint64_t buckets) {
    return key.hash(0) % buckets;
}

int main() {
    Str name = "hello";
    int id = 5;

    io::printf("%016llx\n", (unsigned long long)name.hash(0));
    io::printf("%016llx\n", (unsigned long long)hash::rapidhash("hello", 0));
    io::printf("%llu %llu\n", (unsigned long long)bucket<Str>(&name, 64), (unsigned long long)bucket<int>(&id, 64));
    io::printf("%08x\n", (unsigned)crc32::update(0, "123456789"));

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

A `Str` hashes as foldhash hashes a string, so `name.hash(0)` and `hash::rapidhash("hello", 0)` differ, and a
`String` of the same bytes hashes as its `Str`.

[The `std::hash` reference](../api/std/hash.md) gives each name.

`folded_multiply`, `word` and every `Hash` impl are written `inline`, a hint, so a map's generic copy can inline the
hash; so are `rapidhash` and a `Str`'s hash, which call an out-of-line function above 16 bytes; `siphash13` and
`crc32::update` are ordinary functions, called. The costs are on 64-bit targets.

[The reference](../api/std/hash.md#folded_multiply) gives each function with what it does and costs, and
[`std::hash::crc32::portable`'s](../api/std/hash/crc32/portable.md) gives `crc32::update`.
[Instruction sets](../build/compiling.md#instruction-sets) tells how the flags choose CRC-32's fold.

- `rapidhash`'s, `siphash13`'s and `crc32::update`'s outputs are the published algorithms' (rapidhash V3 at commit
  `1ae7842f59f25929a338e5a76e3fa350673e48e1` of github.com/Nicoshev/rapidhash, SipHash-1-3, zlib's CRC-32) and never
  change, so they may be stored. A `Hash` impl's output is for memory only and may change between Cove versions. A
  `Str`'s hash is not `rapidhash`'s, so a hash that is stored must come from `hash::rapidhash`.
- The bytes are read little-endian on every target, so the results are the references' everywhere, with no `#if`.
- `rapidhash`, `siphash13` and `crc32::update` take the bytes as a `Str`, which may be empty, with null `data`.
- An array of numbers is hashed through [`bytes_of`](../api/std/string.md#bytes_of), which gives its bytes as a `Str`:
  `hash::rapidhash(bytes_of(values), 0)`, with `import std::string { bytes_of };`. The bytes of an array's elements
  follow the target's byte order. A struct's bytes include its padding, whose values C leaves open, so equal structs
  may hash differently: hash a struct field by field ([below](#keys-of-your-own-types)).
- `crc32::update` chains: `crc32::update(crc32::update(0, a), b)` is the CRC of `a` followed by `b`. Only
  `crc32::update` can go through data block by block: `rapidhash` and `siphash13` need all the bytes at once. The CRC
  comes first, as in zlib, and the seed or the key last, as in the references. A port from C writes one `Str` for the
  pointer and the size: `(Str){ p, n }` for a `char` pointer.
- `std::hash` has no `import c` line; `std::hash::crc32` imports `immintrin.h` on x86-64 and `arm_acle.h` on AArch64.
  A program that imports either holds `std::string`'s C files and those it imports.
- `std::hash::crc32::portable` is the braided code on every target, with the same `update`; std's tests compare the
  two, and on x86-64 each fold the processor runs with it.

## Keys of your own types

A struct key gets its hash from an impl that chains `hash::word` through the seed over its fields, and a pointer type
other than `void *` and `const void *` takes an impl of its own, which may be in any module (spec 3.8):

```cove
struct Point {
    int x;
    int y;
}

impl hash::Hash for Point {
    uint64_t hash(uint64_t seed) const {
        return hash::word((uint64_t)self.y, hash::word((uint64_t)self.x, seed));
    }
}

impl hash::Hash for Node * {
    uint64_t hash(uint64_t seed) const {
        return hash::word((uintptr_t)*self, seed);
    }
}
```

- Two keys that are equal under `ops::Eq` must hash equally, so hash exactly what `equals` compares.
- An impl on a built-in or pointer type is allowed once per program (spec 3.8). There is no impl for `char *`: its
  `ops::Eq` compares addresses, so a consistent hash would hash the address, not the text; key the map by `Str`.
- A call on a pointer type with no impl is no error: `p.hash(seed)` finds no impl at the pointer's level and
  auto-derefs (spec 3.4), so it hashes what `p` points to. For `const char *name = "hello";`, `name.hash(0)` hashes
  `'h'`, the first byte. Write `((const void *)p).hash(seed)` to hash the address, or hash a `Str` for the text.
- An enum takes no impl (spec 3.8), so key a map by the enum's integer type. `float`, `double`, `bitint(N)` and complex
  types have no impl: a key bounded on `Hash` of one of them is a compile-time error that names the bound.
- A floating-point type has no hash because equal values must hash equally, and `0.0 == -0.0` although their bits
  differ. A NaN does not equal itself, so no lookup would find it. Key by an integer, such as a price in cents, or, if
  no key is a NaN, use the maps and sets of [std::ordered](ordered.md), which need a total order and no hash.

## Keys from untrusted input

`word`, a `Str`'s hash and `rapidhash` mix well, but an attacker who chooses keys can make them collide, seed or not,
and turn a hash map's lookups into a list's. `siphash13` with a secret 128-bit key resists that, at the cost of a
slower hash on every lookup, so it is opt-in through the key type:

```cove
hash::SipKey secret;    // filled from a random source at startup, and kept secret

struct Name {
    Str text;
}

impl hash::Hash for Name {
    uint64_t hash(uint64_t seed) const {
        hash::SipKey key = { secret.k0 ^ seed, secret.k1 };    // the map's seed changes the key

        return hash::siphash13(self.text, key);
    }
}
```
