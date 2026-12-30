# Maps and sets

**Why.** `std::map` is generic too, so each key type's hash and `==` are inlined into its copy of the probe loop, where a C hash table calls function pointers. Its layout is Abseil's control bytes with an 8-wide SWAR group. In a C prototype, that layout looked up identifier keys faster than Boost's 15-slot groups from 1,000 keys up to 10,000, and faster than ankerl's dense layout at 10,000.

The group is a leaf with target files, chosen at compile time, as std's SIMD code is wherever the flags decide ([Instruction sets](../build/compiling.md#instruction-sets)). On x86-64 one SSE2 compare and movemask match 16 slots. On AArch64 a Neon compare matches 8, as Abseil's does. The map measures as below. Its rows from How std compares have foldhash's string hash and the probe inlined into every lookup.

| Work | std | Other | Measured in |
| --- | --- | --- | --- |
| identifier keys, 10,000, a hit | 9.9 ns | Boost's 15-slot groups: 12.7; ankerl's dense layout: 16.1 | plan `std-map`'s C prototype, committed 2026-12-04, Ryzen 9 7900 |
| 1,000 integer keys, hits | SSE2 group: 0.845 times SWAR's time | SWAR group | a scratch benchmark of plan `std-simd-pass-leaves`, 2026-12-05, Ryzen 9 7900 |
| 1,000 integer keys, misses | SSE2 group: 0.808 times SWAR's time | SWAR group | the same |
| a `Map<Str, uint32_t>` of 10,000 identifiers, a hit | 4.98 ns | Rust's `HashMap` with foldhash: 5.47 | [How std compares](../performance/results.md), default flags, each pair together |
| the same, a miss | 2.55 ns | the `HashMap`: 2.79 | the same |
| the same, a hit | 4.96 ns | Abseil's `flat_hash_map`: 10.31 | the same |
| the same, a miss | 2.50 ns | `flat_hash_map`: 6.56 | the same |
| keys of 17 to 51 bytes, a hit | 6.91 ns | the `HashMap`: 7.29 | the same |
| keys of 17 to 51 bytes, a miss | 3.81 ns | the `HashMap`: 4.04 | the same |

`std::set` shares the map's table, which is not generic over the slot, and pays nothing for values.

**Key forms.** A map is looked up by its key's *form*, the type `ops::Key` names: `String`'s is `Str`, and a type with no impl of `Key` is its own form. So a `Map<String, int>`, which owns its keys, is looked up by whatever the caller holds, a `String`, a `Str` or a literal, and the argument becomes the form, with no `String` made or copied ([spec 8.8](../spec/8-generics.md#88-operator-traits)):

```cove
const int *n = counts.get(name);    // String name
const int *w = counts.get(word);    // Str word
const int *a = counts.get("ada");
```

```c
const int *n = std__map__Map__get__std__string__String__int__std__string__Str(&counts, std__string__String__std__ops__Key__key__inline__(&name));
const int *w = std__map__Map__get__std__string__String__int__std__string__Str(&counts, word);
const int *a = std__map__Map__get__std__string__String__int__std__string__Str(&counts, (struct std__string__Str){ "ada", sizeof("ada") - 1 });
```

One trait serves every key type, where std had 14 lookups by a `Str` beside the 14 by a key, in a second impl of each collection bounded by `string::AsStr`: a collection names no string type, a key type of the user's states its form with one impl, and `get` is the one lookup to learn. An ordered lookup compares each stored key with the form by the key's `compare_key`, which for `String` reads 8-byte words as `String`'s own `compare` does, where comparing views would call `memcmp` per compare.

`std::ordered` is a B-tree of 512-byte nodes. Each node is scanned from the left to the first key not less. Its slots hold whole entries, so that a walk reads them in order.

| Work | std | Other | Measured in |
| --- | --- | --- | --- |
| an `OrderedMap<uint64_t, uint64_t>` of 1,000,000 random keys, a hit | 121 ns | Abseil's `btree_map`: 138 | [How std compares](../performance/results.md), default flags, each pair together |
| the same, a hit | 119 ns | Rust's `BTreeMap`: 166 | the same |
| the same, a hit | 120 ns | C++'s `std::map`: 288 | the same |
| the same, a hit | 120 ns | Zig's `Treap`: 801 | the same |
| a walk, per entry | 3.2 to 3.9 ns | `btree_map`, `BTreeMap`, `std::map` and `Treap`: 7.0, 16.6, 113 and 112 | the same |
| a range of 16 entries from a key | 176 to 182 ns | the same four: 238, 389, 2,195 and 2,403 | the same |
| identifier keys, a hit | 82.82 ns | `BTreeMap`: 80.16 | the same |

On identifier keys, std is behind `BTreeMap` beyond the spreads in this pair, which [Limits](../performance/limits.md) describes.

**Cost.** A map lookup is a hash and usually one probe of a group of control bytes and one key comparison. A `Map` or a `Set` is 48 bytes on 64-bit targets, and its table is one block of `cap * (slot + 1)` bytes. A growth hashes every key again. A lookup by a key's form in a map keyed by `String` costs what one in a `Map<Str, V>` costs, plus reading each compared key's view; a `String` argument becomes its view, with no copy of its 32 bytes. An ordered lookup by the form costs about what one by a `String` costs, as `compare_key` reads words. A debug build's insert into a `Map` or `Set` hashes the key's form too, to check that it hashes as the key does.

A map that grows while it fills spends much of its time moving entries to a larger table. During such a move, each new group's last control byte counts the group's slots in use, so the next free slot is found by reading one byte. A load of the whole group would wait for the byte stored in it just before. The count took 16 to 21% off the time to put 10,000 new `uint64_t` keys, and 36 to 39% off that of 1,000 (2026-12-29, Ryzen 9 7900, clang 20.1.2, default flags). `reserve(n)` before a known number of puts avoids the moves altogether.

An insert finds the key's place and the first free slot in one probe, so a new key is not probed for twice. `put` works on the table itself, not through `insert`, and stores the value once. With `[[inline]]` at a call of `insert` or `put`, the C compiler can then keep the results in registers ([the guide](../std/map.md) says when to write it).

An ordered map's lookup reads a few nodes, each scanned to the first key not less. An insert or remove moves the later slots of one node, and of a few more when a node splits or merges.

**Not chosen.**

- A portable group of 16 bytes in vector types, as the other portable SIMD code is: a vector compare has no movemask, and narrowing its lanes to a bit per slot took two multiplies per match. On 1,000 integer keys it took 1.06 times SWAR's time on hits and 1.41 on misses, in a scratch benchmark of plan `std-simd-pass-leaves` (2026-12-05, Ryzen 9 7900).
- Boost's 15-slot groups with an overflow byte for `std::map`: misses end sooner in full tables, but the code is larger. At the compiler port's sizes, 1,000 to 10,000 keys, it measured slower.
- ankerl's dense layout, the entries in one array beside an index: the fastest to iterate and the best up to about 1,000 keys. But its lookups are slower once the table leaves the L1 cache, since each takes two dependent loads.
- A seed per map, as Rust's maps have: every hash would pay for a defence that only keys from untrusted input need. A key type whose `Hash` calls `hash::siphash13` opts in.
- A `Set` as a `Map` with a one-byte value: C has no zero-size member, so every slot would carry the byte and its padding. A `Str` slot would grow from 16 to 24 bytes.
- A red-black tree for `std::ordered`, C++'s `std::map`: a node and a pointer per key. At 1,000,000 keys, in plan `std-ordered-map`'s prototype, its hits took 3.3 times the B-tree's time and its walks 39 times (2026-12-06, Ryzen 9 7900).
- A node's keys and values in separate arrays, as Rust's nodes keep them: a walk could not return one address per entry.
- A SIMD search of a node for integer keys: in the same prototype, a vectorized count of the keys less took 1.22 times the linear search's time on a `uint64_t` map and 0.96 times on a set. Choosing it per key type needs specialisation.
- A comparator stored in the map: every comparison would be an indirect call. A key type with its own `ops::Ord` gives any order, inlined.
- A trait relating a lookup type to the key type, Rust's `Borrow` or hashbrown's `Equivalent`, so that one `get` takes either: a type implements a trait once whatever its arguments, so `Str` could stand for one key type only. The key type names its one form instead, through `ops::Key`.
- Keeping a second set of lookups by a `Str`, in a second impl of each collection bounded by `string::AsStr`: the collections would go on naming a string trait, and a lookup by a `String` in hand would have two functions to choose between.
- A bounded impl whose `get(Str)` hides `get(K)`: a generic body is checked once against `get(K)`, and its copy for `String` would pass a `String` where a `Str` is wanted, a conversion only per-copy checking could add.
- A generic query type, `get<Q: Equivalent<K>>(Q key)`: `Str` would implement `Equivalent` once per key type, which one impl per type rules out, and `m.get(name)` would infer `Q = String` and copy it.
- A lookup by a hash and a matcher passed in: the caller would have to hash as the map did and pick the comparison, moving the string code into every call.
- Hashing and comparing the form everywhere, inserts included, so that `K` needs no `hash::Hash` or `ops::Eq` of its own: a `put` of a `String` would hash the view of its copy, as slow as `get(String)` was, and `Map<Vec2, int> m;` would be reported at the first call rather than at the declaration. An insert hashes by `K`'s own `hash::Hash`, and a debug build checks that it agrees with the form's.
