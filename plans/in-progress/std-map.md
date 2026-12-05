---
depends-on: [std-list-rename, std-hash, std-sort]
---

# std::map and std::set — Implementation Plan

## Overview

The standard library gets hash maps and hash sets, in three new modules and one change to an existing one:

- **`std::map`** ([lib/std/map.cove](lib/std/map.cove), new): `Map<K, V>`, an open-addressing hash map in the Swiss-table style, with keys bounded by `hash::Hash + ops::Eq`; `Entry<K, V>`, what it stores and hands out; and `Table`, the slot table that `Map` and `Set` share.
- **`std::map::group`** ([lib/std/map/group.cove](lib/std/map/group.cove), new): the group match, a small leaf module whose names and signatures the later SIMD pass keeps. This plan writes its portable SWAR version only: eight control bytes in a `uint64_t`, matched with integer arithmetic.
- **`std::set`** ([lib/std/set.cove](lib/std/set.cove), new): `Set<K>`, the same table with no values.
- **`std::string`** ([lib/std/string.cove](lib/std/string.cove)): `impl ops::Eq` for `Str` and for `String`, so that both can be map keys.

A *Swiss table* keeps one control byte per slot beside the slots: empty, deleted, or, for a full slot, 7 bits of the key's hash (its *tag*). A lookup loads a *group* of control bytes at once, finds the bytes equal to the key's tag, and compares only those slots' keys. The layout was chosen by measuring three candidates in a C prototype on identifier-like keys, and the chosen design was then built as a Cove prototype on `f9626f57`, which matched the C numbers and passed a differential test under ASan and UBSan with the strict C flags ([Addendum: measurements](#addendum-measurements)).[^prototype]

The work also adds two test files, two docs pages with their index lines and `nav` entries, a decisions file `.agents/ssot/maps.md`, and lines in README, the tour, the rationale, From C, NOTES.md and ROADMAP.md. Neither the compiler nor the spec changes. The plan is written against `plans/std-list-rename.md` (user decision, 2026-12-04), which renames `std::vec`'s `Vec<T>` and `SmallVec<T, C>` to `std::list`'s `List<T>` and `SmallList<T, C>` and lands before this plan and `plans/std-hash.md`; every growable array here is `list::List<T>`.

**Budget: 0 lines of `src/`.** Code lines are lines that are neither blank nor comments, lines holding only a brace included:

| File | Code lines at most | Lines in all at most | Prototype |
| --- | --- | --- | --- |
| `lib/std/map.cove` | 195 | 370 | 187 |
| `lib/std/map/group.cove` | 35 | 80 | 31 |
| `lib/std/set.cove` | 45 | 100 | 36 |
| `lib/std/string.cove`, added | 10 | 14 | 8 |
| **Total** | **285** | **564** | 262 |

The tests are about 450 lines and the two docs pages about 220.

---

## Decisions Made by the User

Binding; this plan does not reopen them.

1. The tier 1 row of [ROADMAP.md:37](ROADMAP.md#L37): an open-addressing hash map in the Swiss-table style, a portable SWAR group match first and SSE2 later, Boost's 15-slot groups with an overflow byte, Abseil's 16-slot groups and ankerl's dense layout measured against each other, and a set on top of the map. The compiler port is the main user (ROADMAP.md, "After tier 1"): symbol, header and module tables, keyed mostly by strings, with no ordered iteration (the port sorts keys where it writes output).
2. Containers ([.agents/ssot/containers.md](.agents/ssot/containers.md)): private fields read through methods; a `const Allocator *` that is null for `mem::heap`, so a zero-initialized container is empty; the allocator called only to grow and to free, with `alignof` of the element; `OUT_OF_MEMORY` leaves the container unchanged; `pop`-style removal returns `(T, bool)`. Memory ([memory.md](.agents/ssot/memory.md)): allocation with alignment, `free` with the size. Errors ([errors.md](.agents/ssot/errors.md)): values, then an `Error`, and the module passes on `Error`.
3. SIMD ([.agents/ssot/simd-in-std.md](.agents/ssot/simd-in-std.md), 2026-11-26): portable code first; the group match lives in a small leaf module `std::map::group`, which the SIMD pass gives a `portable` submodule and target files with the same names and signatures, which may export per-architecture constants such as the group width. No SIMD in this plan.
4. Zero cost: a caller pays only for what it uses; each function's cost is stated (ROADMAP.md, Principles 1).
5. 64-bit targets only. Naming: CamelCase types, snake_case functions and modules, UPPERCASE constants; single-capital type parameters as `List<T>` uses.
6. Every declaration in `lib/std` has a doc comment ([docs/std/README.md](docs/std/README.md), Rules for every module); tests are Cove-native in `tests/std/source/`, with a `[[bench]]`; the docs, the decisions file and the roadmap change in the same change.

---

## Architecture Decisions

### Follow `std::list`: generic containers over a growth path that takes sizes

`Map<K, V>` and `Set<K>` follow `List<T>` of `lib/std/list.cove` (today [lib/std/vec.cove:62](lib/std/vec.cove#L62)'s `Vec<T>`, renamed by `plans/std-list-rename.md`): a struct with private fields, a generic impl with `make`, `len`, `capacity`, `reserve`, `clear` and `free`, failures as `Error` with the container unchanged, and the module header, imports and `export { size_t, Error };` of `list.cove`. The shared table follows `list::grow` (today [lib/std/vec.cove:36](lib/std/vec.cove#L36)), which is not generic and takes the element's size and alignment: `Table` stores its slots as bytes, and every call passes the slot's `sizeof` and `alignof`. Only the four steps that hash or compare keys (`find`, `insert`, `rehash`, `reserve`) are generic, over the key type `K` alone. Internal types are exported and documented as internal, as `pool::Slot<T>` is ([lib/std/pool.cove:39](lib/std/pool.cove#L39)).[^table-shape]

### The layout: Abseil's control bytes, with the group width a constant of the leaf

Each table is one block from its allocator: `cap` slots, then `cap` control bytes. A control byte is `group::EMPTY` (`0x80`), `group::DELETED` (`0xFE`) or, for a full slot, the tag: the hash's top 7 bits, `0x00` to `0x7F`. Groups are `group::WIDTH` consecutive slots starting at a multiple of `WIDTH`; `WIDTH` is 8 in the portable leaf, and the SIMD pass may make it 16 under SSE2. This is the design of Abseil's `flat_hash_map` and Rust's `hashbrown`, whose generic path uses the same 8-wide SWAR group. It was faster than Boost's 15-slot groups and ankerl's dense layout at the sizes the compiler port's tables have, 1,000 to 10,000 entries, and is the smallest of the three in code.[^layout-choice]

| Measured, ns per operation, identifier keys | Swiss, 8 wide | Boost, 15 + 1 | ankerl, dense |
| --- | --- | --- | --- |
| 10,000 keys: insert, hit, miss | 38.5, **9.9**, 9.0 | 42.1, 12.7, **8.6** | **36.3**, 16.1, 12.9 |
| 100,000 keys: insert, hit, miss | 39.7, **16.3**, 18.4 | **25.6**, 21.2, **15.1** | 31.3, 27.5, 25.0 |

### Probing, load and removal

- **Where a key goes.** With `h = key.hash(0)`, the home group is `h & (cap / WIDTH - 1)`, from the low bits, and the tag `h >> TAG_SHIFT` (57), the top 7 bits, as the hash plan's contract provides (both ends well mixed). Probing moves from group to group by triangular numbers, `g = (g + step) & mask` with `step` 1, 2, 3, …, which visits every group when their count is a power of two.
- **Lookup** loads each group on the sequence, compares the keys of the slots whose byte matched the tag, and stops at the first group that holds an `EMPTY` byte.
- **Load.** At most 7/8 of the slots are full or deleted (`Table::max_len`), so every probe ends.[^load]
- **Removal** marks the slot `EMPTY` when its group already holds an `EMPTY` byte, since then no probe ever continued past that group, and `DELETED` otherwise, so that lookups still pass it. An insert takes the first `EMPTY` or `DELETED` slot on the key's sequence.
- **Growth.** `growth_left` counts the `EMPTY` slots that may still be filled. When an insert would fill an `EMPTY` slot with `growth_left` 0, the table is rebuilt in a new block with room for twice the entries it holds, never smaller than the current capacity: a full table doubles, and a table whose room went to deleted slots is rebuilt at the same capacity without them. The new block is allocated before anything changes, so a failure leaves the table as it was.[^growth]

| Table before the insert | Rebuilt with room for | Capacity after |
| --- | --- | --- |
| zero-initialized, `cap` 0 | 0 entries, at least `WIDTH` slots | `cap` 8, `capacity()` 7 |
| `cap` 8, 7 full | 14 | `cap` 16, `capacity()` 14 |
| `cap` 64, 20 full, 36 deleted | 40, which fits `cap` 64 | `cap` 64, `capacity()` 56, no deleted slots |

(Rows for `WIDTH` 8; `max_len(cap)` is `cap - cap / 8`.)

### `std::map::group` is the seam for the SIMD pass

The leaf exports the constants `WIDTH`, `EMPTY` and `DELETED`, the type `Group`, and five `inline` functions: `load`, `match`, `match_empty`, `match_free` and `lowest`. A *mask* is a `uint64_t` whose set bits mark slots of a group; only `lowest` reads its layout, and `m &= m - 1` drops the lowest marked slot in every layout, so `std::map` iterates masks without knowing it. The portable file marks slot `i` with bit `8i + 7`; an SSE2 file would load a `__m128i` and mark slot `i` with bit `i` (`movemask`). The SIMD pass moves this file to `std::map::group::portable` and has `group.cove` re-export it, as the hash plan describes for `std::hash::crc32`, and adds target files: no name or signature changes.[^seam]

`load` assembles the eight bytes little-endian by shifts, so the result is the same on any byte order; clang 20 at `-O2` compiles it to one 8-byte load, checked in the prototype. `match` may also mark a full slot directly after a true match (the borrow of the SWAR subtraction); the lowest mark is always a true match, and `std::map` compares the key of every marked slot, so a false mark costs one comparison and never a wrong answer.[^false-match]

### `Set<K>` shares `Table`, in a module of its own

`std::set` ([lib/std/set.cove](lib/std/set.cove)) declares `Set<K: hash::Hash + ops::Eq>`, a struct holding one `map::Table`, whose slots are the keys themselves (`sizeof(K)`). It calls the same `Table` functions as `Map`, so a set costs no byte per slot for a value. The module is `std::set`, as the roadmap names it.[^set-shape]

### The API: get, insert, put, remove, and a cursor for iteration

| Call | Result |
| --- | --- |
| `int *v = m.get("main");` | the address of the value, or null |
| `int *v, bool found, Error e = m.insert("main");` | the value's address; when `found` is false the key was added with a zero-initialized value |
| `Error e = m.put("main", 3);` | sets the value, adding the key when absent |
| `Entry<Str, int> old, bool found = m.remove("main");`, or `m.remove("main");` | the stored entry and whether it was there |
| `for (Entry<Str, int> *e = m.next(&at); e != nullptr; e = m.next(&at))` with `size_t at = 0;` | every entry once, in slot order |

- `insert` is the primitive, khash's `kh_put`: one hash and one probe answer "was it there" and give the place to write, which a symbol table needs to report a redeclaration and an interning table to share one entry. `put` is `insert` plus a store.
- Keys and values are passed by value, as `List::push` takes its element, so a string literal converts to `Str` where `K` is `Str` (spec 7.7).
- `remove` returns the stored entry, not only the value, because the stored key may own memory (a `String` key) that only the caller can free. It is `[[discardable]]`, since most removals are made for their effect.[^remove-shape]
- `next(&cursor)` returns the first full slot at or after `*cursor`, advances the cursor past it, and returns null at the end. Removing the entry just returned is allowed during the walk; an insert that grows the table is not.

### No per-map seed

Maps hash with seed 0 and hold no seed field. A map whose keys come from untrusted input uses a key type whose `Hash` impl calls `hash::siphash13` with a key the program keeps, as the hash plan shows; the docs page repeats the pattern.[^seed]

### No heterogeneous lookup: key by `Str` when keys are views

A `Map<String, V>` is looked up with a `String`, not a `Str`. Cove checks a generic body once with its type parameters opaque (spec 8.4), and a trait cannot take a type parameter (spec 3.3), so a body cannot compare a stored `K` with a query of another type. The docs say how the compiler port's tables avoid the need: key by `Str` views of bytes kept elsewhere (the source text, or an arena of interned names), which costs nothing more. The gap goes into `maps.md`.[^hetero]

### No slice type in this plan

`std::map` takes and returns single keys and values and hands out entries one at a time, so no part of its API takes a range. `std::sort` already chose a pointer and a length (`plans/std-sort.md`), and the compiler port's code uses `List` and `Str`. A slice type is left to a plan with a caller that needs it; the roadmap row keeps the word, with a note.[^slices]

### `ops::Eq` for `Str` and `String`, in `std::string`

`std::string` gains `impl ops::Eq for Str`, whose `equals` calls the inherent `equals(Str)`, and `impl ops::Eq for String`, which compares `as_str()` views the same way. They sit after the `impl ops::Ord for Str` that `plans/std-sort.md` adds, and use the `import std::ops;` that plan adds. So `==` and `!=` on two `Str` or two `String` values compare bytes, consistent with the hash plan's `Hash` impls, which hash a `String` as the `Str` of its bytes. The inherent `equals(Str)` keeps winning in method calls (spec 3.4), so existing `a.equals(b)` calls are unchanged.[^eq-home]

### Internals are exported, documented as internal

A copy of a public generic may not call a `static` function of its module (spec 8.1, [docs/spec.md:1264](docs/spec.md#L1264)), and `std::set`'s copies call `Table` from another module. So `Table`, its functions, `NOT_FOUND` and `TAG_SHIFT` are exported, each doc comment saying it is internal to maps and sets, as `std::sort` exports its steps. `Table`'s fields have no underscore (`slots`, `ctrl`, `len`, `cap`, `growth_left`, `alloc`), since `std::set` reads them; `Map` and `Set` keep their `Table` in the private field `_table`.[^public-fields]

### What is `inline`

`inline` (a hint, spec 7.5): the five group functions; `Table::capacity`, `max_len`, `next`, `free_slot`, `find`, `insert` and `erase`; `Map::get`, `insert` and `put`; `Set::contains` and `insert`. `Table::rehash` is `[[gnu::noinline]]`, as `list::grow` is, so the growth path stays out of every insert. The rest are ordinary functions.

---

## Public API

### `std::map::group` ([lib/std/map/group.cove](lib/std/map/group.cove), new)

```cove
import std::libc::stddef { size_t };
import std::libc::stdint;
export { size_t, stdint::uint8_t, stdint::uint64_t };

enum : size_t { WIDTH = 8 };                        // slots per group: the control bytes one uint64_t holds
enum : uint8_t { EMPTY = 0x80, DELETED = 0xFE };    // the control bytes of slots that hold no entry
enum : uint64_t { LOW_BITS = 0x0101010101010101, HIGH_BITS = 0x8080808080808080 };    // the portable file's own

struct Group { uint64_t _bytes; }    // WIDTH control bytes; slot i in bits 8i to 8i + 7

inline Group load(const uint8_t *ctrl);             // the WIDTH bytes at ctrl
inline uint64_t match(Group g, uint8_t tag);        // a mask of the bytes equal to tag (may mark a full slot after one)
inline uint64_t match_empty(Group g);               // a mask of the EMPTY bytes
inline uint64_t match_free(Group g);                // a mask of the EMPTY and DELETED bytes
inline size_t lowest(uint64_t mask);                // the slot of the lowest mark; mask != 0
```

`LOW_BITS` and `HIGH_BITS` are not part of the leaf's contract: `std::map` must not use them, and a target file need not have them. (`export { stdint::uint8_t, … }` is the form the export rule requires after a whole-module `import std::libc::stdint;`, spec 2.2.)

### `std::map` ([lib/std/map.cove](lib/std/map.cove), new)

```cove
import std::libc::stddef { size_t };
import std::error { Error };
import std::hash;
import std::mem { Allocator };
import std::ops;
import std::map::group;
import std::libc::stdint;
import std::libc::string;
export { size_t, Error };

enum : size_t {
    NOT_FOUND = SIZE_MAX,    // internal: Table::find's result for a key that is not there
    TAG_SHIFT = 57,          // internal: a tag is the hash's top 7 bits, 64 - 7
};

struct Entry<K, V> { K key; V value; }    // what a map stores; key is never changed while in the map

struct Table {                // internal: the table of a Map or a Set
    char *slots;              // cap slots of the caller's slot size, then cap control bytes, one block; null while cap is 0
    uint8_t *ctrl;            // the control bytes, just after the slots
    size_t len;               // the full slots
    size_t cap;               // 0, or a power of two at least group::WIDTH
    size_t growth_left;       // the EMPTY slots an insert may still fill before a rebuild
    const Allocator *alloc;   // where the block comes from; null for mem::heap
}

impl Table {
    inline size_t capacity() const;                       // len + growth_left
    static inline size_t max_len(size_t cap);            // cap - cap / 8
    inline size_t next(size_t at) const;                  // the first full slot at or after at, else cap
    inline size_t free_slot(uint64_t hash) const;         // the first EMPTY or DELETED slot on hash's sequence; cap != 0
    inline size_t find<K: hash::Hash + ops::Eq>(const K *key, uint64_t hash, size_t size) const;    // slot or NOT_FOUND
    inline (size_t, bool, Error) insert<K: hash::Hash + ops::Eq>(const K *key, size_t size, size_t align);
    [[gnu::noinline]] Error rehash<K: hash::Hash>(size_t n, size_t size, size_t align);
    Error reserve<K: hash::Hash>(size_t n, size_t size, size_t align);
    inline void erase(size_t i);
    void clear();
    void free(size_t size, size_t align);
}

struct Map<K: hash::Hash + ops::Eq, V> {
    Table _table;    // the slots, each an Entry<K, V>, their control bytes, the counts and the allocator
}

impl<K: hash::Hash + ops::Eq, V> Map<K, V> {
    static Self make(const Allocator *alloc);
    size_t len() const;
    size_t capacity() const;
    inline V *get(K key) const;
    inline (V *, bool, Error) insert(K key);
    inline Error put(K key, V value);
    [[discardable]] (Entry<K, V>, bool) remove(K key);
    Error reserve(size_t n);
    Entry<K, V> *next(size_t *cursor) const;
    void clear();
    void free();
}
```

### `std::set` ([lib/std/set.cove](lib/std/set.cove), new)

```cove
import std::libc::stddef { size_t };
import std::error { Error };
import std::hash;
import std::mem { Allocator };
import std::ops;
import std::map { Table, NOT_FOUND };
export { size_t, Error };

struct Set<K: hash::Hash + ops::Eq> {
    Table _table;    // the slots, each a K, their control bytes, the counts and the allocator
}

impl<K: hash::Hash + ops::Eq> Set<K> {
    static Self make(const Allocator *alloc);
    size_t len() const;
    size_t capacity() const;
    inline bool contains(K key) const;
    inline (bool, Error) insert(K key);
    [[discardable]] (K, bool) remove(K key);
    Error reserve(size_t n);
    const K *next(size_t *cursor) const;
    void clear();
    void free();
}
```

### `std::string` ([lib/std/string.cove](lib/std/string.cove)), added

```cove
impl ops::Eq for Str {
    /** Whether `*other` has the same length and the same bytes. */
    inline bool equals(const Self *other) const { return self.equals(*other); }
}

impl ops::Eq for String {
    /** Whether `*other` holds the same bytes. */
    inline bool equals(const Self *other) const { return self.as_str().equals(other.as_str()); }
}
```

### What each method does and costs

A *hash* is one call of `K`'s `Hash` impl, inlined when the impl is `inline` (every impl of `std::hash` is). A *probe of a group* is one 8-byte load of control bytes and a few integer operations. *Usually* means at the loads the table allows, where most probes end in the home group (Abseil's and `hashbrown`'s analysis; the measurements agree).

| Method | Does | Cost | Result |
| --- | --- | --- | --- |
| `Map<K, V>::make(alloc)`, `Set<K>::make(alloc)` | an empty container that allocates from `alloc`, or `mem::heap` when it is null | a few stores | must use |
| `m.len()` | the entries | a read | must use |
| `m.capacity()` | the entries it holds before an insert must allocate | an add | must use |
| `m.get(k)`, `s.contains(k)` | the value's address or null; whether `k` is there | a test of `cap`, a hash, probes of groups until one holds an `EMPTY` byte, usually one; a key comparison per tag match, usually one for a hit and none for a miss | must use |
| `m.insert(k)`, `s.insert(k)` | as above, and when absent adds `k` (and a zero-initialized value) | `get`'s cost, then usually one more probe for a free slot and the stores of the tag, the key and the value; when the table is full, `rehash` | must use |
| `m.put(k, v)` | sets `k`'s value, adding `k` when absent | `insert`'s cost and a store | must use |
| `m.remove(k)`, `s.remove(k)` | the stored entry or key and true, or a zero-initialized one and false | `get`'s cost, then one probe and two stores | discardable |
| `m.reserve(n)`, `s.reserve(n)` | room for `n` entries in all | a compare; when it must grow, `rehash` | must use |
| `rehash` (inside insert and reserve) | a new block with room for at least twice the entries and never fewer slots, every key hashed again and every slot copied, the old block freed | the allocator's `allocate` and `free`, a `memset` of `cap` bytes, and per entry a hash, a probe and a copy of the slot | |
| `m.next(&at)`, `s.next(&at)` | the next entry or key, or null at the end | a read of each control byte from `at` to the next full slot: a whole walk reads `cap` bytes | must use |
| `m.clear()`, `s.clear()` | no entries, capacity kept | a `memset` of `cap` bytes | |
| `m.free()`, `s.free()` | gives the block back and leaves the container empty and reusable | the allocator's `free` when it holds a block, then a few stores | |

Memory: a table of `cap` slots is one block of `cap * (sizeof(slot) + 1)` bytes, `cap` between 8/7 and 16/7 of the entries once it has grown; a `Map` or `Set` struct is 48 bytes. Each module that uses an instance holds copies of the methods it calls (spec 8.5).

---

## Internal Structure

The prototype's bodies; doc comments and some blank lines are left out here, and statements share lines for space only.

**The group functions** (the portable file):

```cove
inline Group load(const uint8_t *ctrl) {
    uint64_t x = 0;
    for (int i = 0; i < 8; i++) { x |= (uint64_t)ctrl[i] << (8 * i); }    // 8: the bytes of a uint64_t
    return (Group){ x };
}
inline uint64_t match(Group g, uint8_t tag) {
    uint64_t x = g._bytes ^ (LOW_BITS * tag);    // 0 in each byte equal to tag
    return (x - LOW_BITS) & ~x & HIGH_BITS;      // bit 7 of each zero byte, and of a 0x01 byte a borrow reached
}
inline uint64_t match_empty(Group g) { return g._bytes & ~(g._bytes << 6) & HIGH_BITS; }    // bit 7 set, bit 1 clear
inline uint64_t match_free(Group g) { return g._bytes & HIGH_BITS; }
inline size_t lowest(uint64_t mask) { return (size_t)__builtin_ctzll(mask) / 8; }
```

How the masks read eight bytes (tag 5; `E` is `EMPTY`, `D` is `DELETED`):

| Bytes, slot 0 first | `match(5)` marks | `match_empty` marks | `match_free` marks |
| --- | --- | --- | --- |
| `E 5 D 5 7F E 0 5` | 1, 3, 7 | 0, 5 | 0, 2, 5 |
| `5 4 E E E E E E` | 0, and possibly 1 (`4` is `5 ^ 1`) | 2 to 7 | 2 to 7 |

**`Table::find`**, the probe loop that `free_slot` repeats with `match_free`:

```cove
if (self.cap == 0) { return NOT_FOUND; }
size_t mask = self.cap / group::WIDTH - 1;
uint8_t tag = (uint8_t)(hash >> TAG_SHIFT);
size_t g = hash & mask;
for (size_t step = 1;; step++) {
    size_t base = g * group::WIDTH;
    group::Group bytes = group::load(self.ctrl + base);
    for (uint64_t m = group::match(bytes, tag); m != 0; m &= m - 1) {
        size_t i = base + group::lowest(m);
        if (*(const K *)(const void *)(self.slots + i * size) == *key) { return i; }    // K's ops::Eq; the key is first in a slot
    }
    if (group::match_empty(bytes) != 0) { return NOT_FOUND; }
    g = (g + step) & mask;
}
```

**`Table::insert`**:

```cove
uint64_t hash = key.hash(0);    // seed 0: maps have no seed
size_t i = self.find<K>(key, hash, size);
if (i != NOT_FOUND) { return i, true, (Error){}; }
i = self.cap == 0 ? NOT_FOUND : self.free_slot(hash);
if (i == NOT_FOUND || (self.growth_left == 0 && self.ctrl[i] == group::EMPTY)) {
    Error e = self.rehash<K>(2 * self.len, size, align);
    if (e.failed()) { return NOT_FOUND, false, e; }
    i = self.free_slot(hash);
}
self.growth_left -= self.ctrl[i] == group::EMPTY;
self.ctrl[i] = (uint8_t)(hash >> TAG_SHIFT);
*(K *)(void *)(self.slots + i * size) = *key;
self.len++;
return i, false, (Error){};
```

**`Table::rehash`**, room for `n` entries:

```cove
if (n > PTRDIFF_MAX / 4 / (size + 1)) { return (Error){ error::OUT_OF_MEMORY, error::STD }; }    // see below
size_t cap = self.cap != 0 ? self.cap : group::WIDTH;
while (Self::max_len(cap) < n) { cap *= 2; }
void *block, Error e = (self.alloc ?? &mem::heap).allocate(cap * (size + 1), align);
if (e.failed()) { return e; }
Table t = { block, (uint8_t *)block + cap * size, self.len, cap, Self::max_len(cap) - self.len, self.alloc };
memset(t.ctrl, group::EMPTY, cap);
for (size_t i = self.next(0); i < self.cap; i = self.next(i + 1)) {
    uint64_t hash = ((const K *)(const void *)(self.slots + i * size)).hash(0);
    size_t j = t.free_slot(hash);
    t.ctrl[j] = (uint8_t)(hash >> TAG_SHIFT);
    memcpy(t.slots + j * size, self.slots + i * size, size);
}
self.free(size, align);
*self = t;
return (Error){};
```

The bound's comment: the smallest power of two with room for `n` is below `16n/7 + 16`, so `n` at most `PTRDIFF_MAX / 4 / (size + 1)` keeps `cap * (size + 1)` below `PTRDIFF_MAX`, the largest object C allows; above it the block could not exist.

**`Table::erase`**, **`next`**, **`clear`**, **`free`**:

```cove
inline void erase(size_t i) {
    bool open = group::match_empty(group::load(self.ctrl + i / group::WIDTH * group::WIDTH)) != 0;
    self.ctrl[i] = open ? group::EMPTY : group::DELETED;    // EMPTY when no probe ever passed this group
    self.growth_left += open;
    self.len--;
}
inline size_t next(size_t at) const {
    while (at < self.cap && (self.ctrl[at] & group::EMPTY) != 0) { at++; }    // EMPTY and DELETED have bit 7 set, a tag never
    return at;
}
void clear() { if (self.cap != 0) { memset(self.ctrl, group::EMPTY, self.cap); } self.len = 0; self.growth_left = Self::max_len(self.cap); }
void free(size_t size, size_t align) {
    if (self.cap != 0) { (self.alloc ?? &mem::heap).free(self.slots, self.cap * (size + 1), align); }
    *self = (Table){ .alloc = self.alloc };
}
```

`Table::reserve` returns success when `n <= self.capacity()`, else `self.rehash<K>(n, size, align)`.

**`Map`'s methods** pass `sizeof(Entry<K, V>)` and `alignof(Entry<K, V>)` and reach entry `i` as `(Entry<K, V> *)(void *)self._table.slots + i`. `get` returns `&entry.value` or null; `insert` stores `V none = {};` into the value when the key is new; `put` is `V *slot, _, Error e = self.insert(key); if (!e.failed()) { *slot = value; } return e;`; `remove` finds, returns `Entry<K, V> none = {};` and false when absent, else calls `erase(i)` and returns the entry, whose bytes `erase` leaves in place; `next` is `size_t i = self._table.next(*cursor);`, then `*cursor` set to `i` and null at `cap`, else to `i + 1` and the entry. `Set`'s are the same with `sizeof(K)` and `alignof(K)`, slot `i` at `self._table.slots + i * sizeof(K)`, and `insert` returning `found, e`.

---

## Ordered Implementation Steps

1. **Check the prerequisites.** `lib/std/list.cove` exists with `List<T>` and `lib/std/vec.cove` does not (`plans/std-list-rename.md`), `lib/std/hash.cove` exists with `trait Hash`, and `lib/std/string.cove` has `import std::ops;` and `impl ops::Ord for Str` (`plans/std-hash.md`, `plans/std-sort.md`). Check: `grep -n 'struct List<T>' lib/std/list.cove`, `grep -n 'trait Hash' lib/std/hash.cove` and `grep -n 'impl ops::Ord for Str' lib/std/string.cove` each print a line. If any is missing, stop: this plan builds on all three.
2. **Add the `ops::Eq` impls to `lib/std/string.cove`**: `impl ops::Eq for Str` directly after the closing brace of `impl ops::Ord for Str`, and `impl ops::Eq for String` after the closing brace of `impl String` (the file's end), each with a blank line before it, as Public API shows them. Check: `git diff --numstat main -- lib/std/string.cove` shows at most 14 inserted lines; `make` builds.
3. **Write `lib/std/map/group.cove`**: the license header; the header comment `// std::map::group: one group of a hash table's control bytes, matched at once: the portable version, in a uint64_t,` / `// matched with integer arithmetic (SWAR); see docs/std/map.md in the Cove repository. The SIMD pass adds target files` / `// with these names and signatures.`; then the imports, the export line with the comment `// Importers get size_t, uint8_t and uint64_t, the types of the API.`, and the declarations of Public API with the bodies of Internal Structure. Doc comments: `WIDTH` "slots per group: the control bytes one `uint64_t` holds; a target file may have another"; `EMPTY` "a slot never filled since the table was built or cleared"; `DELETED` "a slot whose entry was removed while its group was full, so lookups pass it"; `LOW_BITS`, `HIGH_BITS` "bit 0 (bit 7) of each byte; the portable file's own, not part of the leaf's API"; `Group` "`WIDTH` control bytes, loaded at once; its field is private and differs between target files"; `load` "the group of `WIDTH` bytes at `ctrl`, read the same way on any byte order"; `match` "a mask of the slots whose byte equals `tag`, a full slot's tag below `0x80`. It may also mark a full slot just after a matching one, so compare each marked slot's key; the lowest mark always matches"; `match_empty`, `match_free` "a mask of the `EMPTY` slots (`EMPTY` or `DELETED`)"; `lowest` "the slot in the group of `mask`'s lowest mark; `mask` is not 0. `mask & (mask - 1)` drops that mark". Check: `grep -cvE '^\s*$|^\s*//|^\s*/?\*' lib/std/map/group.cove` ≤ 35; `wc -l < lib/std/map/group.cove` ≤ 80.
4. **Write `lib/std/map.cove`**: the license header; the header comment `// std::map: Map<K, V>, an open-addressing hash map in the Swiss-table style, and Table, the slot table it shares with` / `// std::set; see the standard library reference, docs/std/map.md in the Cove repository. Keys need hash::Hash and` / `// ops::Eq; the group match is std::map::group's.`; the imports and `export { size_t, Error };` with the comment `// Importers get size_t, and map::Error, the result of every growth, with its methods.`; then, in this order: the enum, `Entry`, a `//` comment and blank line `// Internal: the table that Map and std::set's Set share, exported because their copies call it (spec 8.1).`, `Table` and `impl Table` (functions in Public API order), then `Map` and its impl. Bodies as Internal Structure gives them, in the repo's statement-per-line and blank-line style. The doc comments of `Map`'s methods are the "Does" column of the cost table, with these contracts added: `get` "valid until an insert that grows the map, a `reserve`, `clear` or `free`"; `insert` "the key is stored as passed, a copy of its bytes: a key that owns memory is then the map's, and when `found` is true the key passed was not stored"; `put` "keeps the stored key and overwrites the value: for keys or values that own memory, use `insert`"; `remove` "the stored entry, whose key and value the caller frees if they own memory; other entries do not move"; `next` "`*cursor` starts at 0; the entry is valid as for `get`; removing the entry just returned does not disturb the walk"; `free` "frees only the block: free keys and values that own memory first, through `next`". `Map`'s struct doc: "A hash map from `K` to `V`, open addressing in the Swiss-table style. A zero-initialized Map is empty and allocates from `mem::heap`; a Map has one owner, since a copy shares its block." Each `Table` item's doc says what it does and ends "Internal to maps and sets." The magic numbers get the comments Internal Structure shows (`57`, `7/8`, `PTRDIFF_MAX / 4`). Check: `grep -cvE '^\s*$|^\s*//|^\s*/?\*' lib/std/map.cove` ≤ 195; `wc -l < lib/std/map.cove` ≤ 370; `make` builds.
5. **Write `lib/std/set.cove`**: the license header; the header comment `// std::set: Set<K>, a hash set: std::map's table with keys and no values; see the standard library reference,` / `// docs/std/set.md in the Cove repository.`; imports and export as Public API, the export comment as in step 4 with `set::Error`; then `Set` and its impl, docs worded as `Map`'s for a set. Check: `grep -cvE '^\s*$|^\s*//|^\s*/?\*' lib/std/set.cove` ≤ 45; `wc -l < lib/std/set.cove` ≤ 100.
6. **Add a test to `tests/std/source/string_test.cove`**: after `views_order_with_operators` (added by `plans/std-sort.md`), `[[test]] void views_and_strings_compare_with_equals()` with the `Str` and `String` rows of Expected Behaviour. Check: `cove test --filter views_and_strings_compare_with_equals` in a copy of `tests/std` passes.
7. **Write `tests/std/source/map_test.cove`**: the license header and the header comment `// std::map (docs/std/map.md): the group match, Map<K, V> on the heap and from a counting allocator that can fail,` / `// colliding keys, churn, a random model, string keys, alignment, and a lookup benchmark.` It imports `std::map { Map, Entry }`, `std::map::group`, `std::hash`, `std::ops`, `std::error { Error, OUT_OF_MEMORY, STD }`, `std::mem { Allocator, AllocatorFunctions }`, `std::string { Str, String }`, `std::types`, `std::test` and `std::bench`. Helpers: a counting allocator as in [tests/std/source/pool_test.cove:43](tests/std/source/pool_test.cove#L43) (blocks out, a `failing` flag); `struct Collide { int n; }` with `impl hash::Hash for Collide` returning `0` for every value and `impl ops::Eq for Collide` comparing `n`; `struct Line { alignas(64) char bytes[64]; }`; a xorshift64 generator; a static buffer of 10,000 generated identifiers (2 to 11 letters, then the index in base 36) for the benchmark. One `[[test]]` per group of Expected Behaviour (names there), and the `[[bench]] void looks_up_10000_identifiers()`: build a `Map<Str, uint32_t>` of the first 10,000 identifiers before the loop, then `bench::compare("get, 10000 hits", "get, 10000 misses")`, variant 0 looking up `keys[i % 10000]`, variant 1 `keys[10000 + i % 10000]`, each result through `bench::keep`. Express every capacity through `group::WIDTH` (`group::WIDTH - group::WIDTH / 8` after the first insert), so the tests hold when the SIMD pass changes the width. Check: `make test` passes in its three `tests/std` runs with equal counts; `cove test --bench --filter looks_up_10000_identifiers` in a copy of `tests/std` prints both variants.
8. **Write `tests/std/source/set_test.cove`** in the same style, header comment `// std::set (docs/std/set.md): Set<K> on the heap and from an allocator that can fail.`, with the set groups of Expected Behaviour. Check: as step 7.
9. **Write `docs/std/map.md` and `docs/std/set.md`** and the other documentation lines (Documentation Impact). Check: `make docs` builds with `--strict`; `make test` compiles both pages' whole-file blocks.
10. **Record the decisions**: `.agents/ssot/maps.md` (new) and its index line, and the line in `.agents/ssot/strings.md` (Documentation Impact). Check: `grep -n 'maps.md' .agents/ssot/README.md` prints the line.
11. **Count the budget.** The four checks of steps 2 to 5 again, and `git diff --stat main -- src docs/spec.md ARCHITECTURE.md` prints nothing.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Create | `lib/std/map.cove` |
| Create | `lib/std/map/group.cove` |
| Create | `lib/std/set.cove` |
| Modify | `lib/std/string.cove` |
| Create | `tests/std/source/map_test.cove` |
| Create | `tests/std/source/set_test.cove` |
| Modify | `tests/std/source/string_test.cove` |
| Create | `docs/std/map.md` |
| Create | `docs/std/set.md` |
| Modify | `docs/std/README.md` |
| Modify | `docs/std/string.md` |
| Modify | `mkdocs.yml` |
| Modify | `README.md` |
| Modify | `docs/tour.md` |
| Modify | `docs/rationale.md` |
| Modify | `docs/from-c.md` |
| Modify | `ROADMAP.md` |
| Modify | `NOTES.md` |
| Create | `.agents/ssot/maps.md` |
| Modify | `.agents/ssot/README.md` |
| Modify | `.agents/ssot/strings.md` |

---

## Expected Behaviour

All unit-testable with `cove test`; the names are the test functions. `CAP1` below is `group::WIDTH - group::WIDTH / 8`, 7 at width 8.

**`groups_match_tags_and_free_bytes`** (the leaf): the two rows of the mask table in Internal Structure. For the first, walking `match(5)` with `lowest` and `m &= m - 1` gives 1, 3, 7; `match_empty` gives 0, 5; `match_free` gives 0, 2, 5. For the second, `lowest(match(5))` is 0 and every marked slot holds a byte below `0x80`. `match(5)` on eight `EMPTY` bytes and on eight `DELETED` bytes is 0, and `match(0)` on `D 0 E E E E E E` marks slot 1 only.

**`an_empty_map_finds_nothing`**: `Map<Str, int> m = {};` has `len()` 0 and `capacity()` 0; `m.get("a")` is null; with `size_t at = 0;`, `m.next(&at)` is null; `m.remove("a")` gives false; `m.free()` twice does nothing and calls no allocator.

**`put_replaces_and_get_finds`**: `put("main", 1)`, `put("printf", 2)`, `put("main", 3)`: `len()` 2, `*get("main")` 3, `*get("printf")` 2, `get("nope")` null, `capacity()` `CAP1`.

**`insert_reports_a_key_already_there`**: on a `Map<int, int>`, `insert(7)` gives a non-null pointer to 0 and `found` false; writing 14 through it, a second `insert(7)` gives the same address, 14 and `found` true, and `len()` stays 1.

**`remove_returns_the_stored_entry`**: put `i → 2i` for `i` in 0 to 99,999; the sum of `*get(i)` is 9,999,900,000; removing every even `i` gives `({ i, 2i }, true)` each; `len()` is 50,000; removing an even `i` again gives `({ 0, 0 }, false)`; every odd `i` is still found with `2i`.

**`capacity_grows_by_doubling`**: with the counting allocator, as the growth table in Architecture Decisions says: the first insert makes `capacity()` `CAP1` with one block out; inserting up to `CAP1` keys allocates nothing more; the next insert makes it `2 * group::WIDTH - 2 * group::WIDTH / 8` (14), with one block out (the old one freed). `reserve(1000)` gives `capacity()` 1,792 (`cap` 2,048, the same at width 8 or 16); `reserve(10)` after it changes nothing and allocates nothing. `reserve(SIZE_MAX)` returns `OUT_OF_MEMORY` in `STD`, calls no allocator and leaves `len()` and `capacity()` as they were. After `free()`, no block is out.

**`colliding_keys_probe_past_full_groups`**: `Collide` keys, all with hash 0 (same home group, same tag). Put `n → n` for `n` 0 to 19 (`cap` 32, `capacity()` 28): all 20 are found. Remove key 3, whose group is full: `capacity()` 27, and keys 16 to 19 are still found, so lookups pass the deleted slot. Remove key 17: `capacity()` stays 27 (its group held an empty slot). Put key 100: it takes key 3's freed slot, `capacity()` 28 and no block allocated. Every key but 3 and 17, and 100, is found; 3 and 17 are not.

**`churn_reuses_slots_without_growing`**: on a `Map<int, int>` from the counting allocator, `put(i, i)` then `remove(i)` for `i` 0 to 99,999: one block allocated in all, and `capacity()` is `CAP1` at the end. Then the same churn on `Collide` keys after filling one group: no allocation after the first growth.

**`random_operations_match_a_model`**: 300,000 operations over keys 0 to 2,999, each a `put` of a random value from 1 to 1,000, a `remove` or a `get`, chosen by a xorshift64 generator with a fixed seed, against an `int model[3000]` (0 for absent): every `get` and `remove` result and every `len()` agrees with the model; at the end, a walk with `next` visits exactly the keys the model holds, each once, with its value.

**`a_failed_growth_leaves_the_map_unchanged`**: fill a map from the counting allocator to `capacity()` `CAP1`, then set `failing`: `put` of a new key returns `OUT_OF_MEMORY` in `STD`, `len()` and `capacity()` are unchanged, every earlier key keeps its value and the new key is not found; `put` of an existing key succeeds (no allocation); after `remove` of one key, `put` of a new key succeeds without allocating; `reserve(1000)` fails and changes nothing. Clearing `failing`, the next `put` of a new key succeeds.

**`string_keys_compare_by_bytes`**: a `Map<String, int>` with a 40-byte `String` key (on the heap) and a 5-byte one (inline): `get` with another `String` of the same bytes finds each; a `Map<Str, int>` keyed by views into one buffer finds a key looked up through a view into another buffer with the same bytes. The test frees the `String` keys through `next` before `free()`.

**`views_and_strings_compare_with_equals`** (in `string_test.cove`): for `Str a = "fig"`, a view `b` of another buffer holding `fig` and `Str c = "figs"`: `a == b` is true, `a != c` true, `a == c` false; `(Str){ "", 0 } == (Str){ "x", 0 }` true (no bytes compared); two `String`s holding `"a long string that lives on the heap"` are `==`, and `"short"` against `"shore"` is `!=`.

**`iteration_visits_each_entry_once`**: 1,000 keys put; a walk counts 1,000 distinct keys; a walk that removes every entry it is given removes all 1,000 and leaves `len()` 0; on the emptied map a walk returns null at once.

**`entries_are_aligned_for_their_type`**: in a `Map<int, Line>`, `(uintptr_t)m.get(k) % 64` is 0 for 100 keys, and the counting allocator saw `align` 64.

**`a_const_map_reads`**: through `const Map<int, int> *c = &m;`, `c.len()`, `c.capacity()`, `c.get(k)` and `c.next(&at)` work.

**Set groups** (`set_test.cove`):

- **`a_set_holds_each_key_once`**: on `Set<Str> s = {};`, `insert("a")` gives `(false, success)`, again `(true, success)`; `contains("a")` true, `contains("b")` false, `len()` 1; 10,000 `int`s inserted into a `Set<int>` are each contained once, and `capacity()` grows as a map's does.
- **`set_remove_returns_the_stored_key`**: `remove("a")` gives the stored view and true, a second gives `({}, false)`, and `contains("a")` is then false.
- **`a_failed_set_growth_leaves_it_unchanged`**: as the map test, with `insert`.
- **`set_iteration_visits_each_key_once`**: as the map test, with `const K *` results.

The benchmark prints the medians and spread of both variants; its numbers are not checked.

---

## Verification

- `make` builds with clang-tidy as the error gate; each step's line-count check passes.
- `make test` through the guarded wrapper, once at the end: `tests/std` passes in debug, `--release` and `--release --cflag -UNDEBUG` with equal counts (no test here depends on asserts); both pages' whole-file examples compile with the strict C flags; `mkdocs build --strict` passes; `tests/project/test_vscode.sh` finds a doc comment on every new declaration.
- `cove test --bench --filter looks_up_10000_identifiers` in a copy of `tests/std` runs. On the machine of the addendum, hits should take about 10 ns and misses about 8 to 9 ns; a result several times slower means the group functions were not inlined.
- `grep -n 'LOW_BITS\|HIGH_BITS\|_bytes' lib/std/map.cove lib/std/set.cove` prints nothing: the map uses the leaf only through its contract.
- `git diff --stat main -- src docs/spec.md ARCHITECTURE.md editors` prints nothing.

---

## Documentation Impact

- **`docs/std/map.md`** (new), laid out as [docs/std/pool.md](docs/std/pool.md): the back link `[The standard library](README.md)`; an intro (what a `Map` is for; keys need `hash::Hash` and `ops::Eq`, which the integer types, `void *`, `const void *`, `Str` and `String` have, and a struct gets with two one-line impls; a zero-initialized map is empty and allocates from `mem::heap`; `import std::map;` gives the names as `map::name` and passes on `size_t` and `Error`); the whole-file example `// words.cove`, which imports `std::io`, `std::error { Error }`, `std::map { Map, Entry }`, `std::sort`, `std::string { Str }` and `std::list { List }`, counts the words of `"the cat saw the dog and the cat ran"` (split with `Str::cut(" ")`) through `int *count, _, Error e = counts.insert(word); *count += 1;`, collects the keys into a `List<Str>` with `next`, sorts them with `sort::sort<Str>`, and prints each with its count; then "It prints:" and the lines `and 1`, `cat 2`, `dog 1`, `ran 1`, `saw 1`, `the 3`. Then the names table (`Map<K, V>` 48 bytes with private fields; `Entry<K, V>`; `Table`, `NOT_FOUND`, `TAG_SHIFT`: internal; `size_t`, `Error`), the cost table of Public API, and bullets:
    - **Keys of your own types**: a fragment with `impl hash::Hash for Point` and `impl ops::Eq for Point`, the rule that keys equal under `==` hash equally, and a pointer to [std::hash](hash.md).
    - **String keys**: key by `Str` when the bytes live elsewhere (the source text, an arena of interned names), which is what a compiler's symbol tables do and costs nothing more; a `Map<String, V>` owns its keys and is looked up with a `String` (no `Str` lookup: a generic body cannot compare a `String` with a `Str`); free owning keys through `next` before `free()`.
    - **Untrusted keys**: maps have no seed; keys chosen to collide make every lookup slow, so for keys from untrusted input use a key type whose `Hash` calls `hash::siphash13` with a secret key, as [std::hash](hash.md) shows.
    - Pointers from `get`, `insert` and `next` are valid until an insert that grows the map, `reserve`, `clear` or `free`; `remove` moves nothing. A failed growth returns `OUT_OF_MEMORY` (or the allocator's `Error`) and leaves the map as it was.
    - Iteration is in slot order: unspecified, the same for the same operations in the same build, and changed by growth. Sort the keys where output must be stable, as the example does.
    - `capacity()` is what the map holds before an insert allocates; it grows by doubling, `reserve(n)` rounds up to a power of two, and the map never shrinks until `free()`.
    - A map has one owner; the allocator must outlive it; entries of any alignment work.
    - **How it works**: a paragraph on control bytes, tags, groups and the probe sequence, and that `std::map::group` holds the group match (the portable SWAR version; the SIMD pass adds SSE2 and Neon behind the same names), with its own small table of the five functions.
    - `std::map` has no `import c` line; a program that imports it holds `std::hash`'s and `std::string`'s C files, and each module copies of the methods it calls.
- **`docs/std/set.md`** (new), the same layout, shorter: the intro (`Set<K>` is std::map's table with keys and no values); the whole-file example `// unique.cove`, which inserts the words of the same sentence into a `Set<Str>` and prints `6 distinct words` and `cat: yes`; the names and cost tables for `Set`; bullets for `remove` returning the stored key, validity, iteration and the link to [std::map](map.md) for keys, strings and untrusted input.
- **`docs/std/README.md`**: two items after the run of items that follows `std::pool` (the hash and sort plans add theirs there): `- [`std::map`](map.md), hash maps: `Map<K, V>`, open addressing in the Swiss-table style, for keys with `hash::Hash` and `ops::Eq`.` and `- [`std::set`](set.md), hash sets: `Set<K>`, std::map's table without values.`
- **`mkdocs.yml`**: `- std/map.md` and `- std/set.md` after the entries that follow `- std/pool.md`, before `- std/test.md`.
- **`docs/std/string.md`**: replace the sentence `plans/std-sort.md` adds ("…; `==` is not defined, use `equals`.") with "…; `==` and `!=` compare bytes as `equals` does, through `impl ops::Eq` for `Str` and for `String`, so both can key a [map](map.md)."
- **`README.md:84`**: `std::map` and `std::set` in the list, after the modules the hash and sort plans add.
- **`docs/tour.md`**: a **Maps** bullet after the bullets that follow **Pools** ([docs/tour.md:478](docs/tour.md#L478)): `import std::map;` gives `Map<K, V>`; `Map<Str, int> m = {};` is empty; `Error e = m.put("x", 1);`, `int *v = m.get("x");` (null when absent), `int *v, bool found, Error e = m.insert("x");` and `m.remove("x");`; `std::set`'s `Set<K>` is the same with keys only. [The reference](std/map.md) has the details. And both modules in the list at [docs/tour.md:827](docs/tour.md#L827).
- **`docs/rationale.md`**, "The standard library" ([docs/rationale.md:1382](docs/rationale.md#L1382)): `std::map`, hash maps, and `std::set`, hash sets, in the module list (line 1384). In **Why**, three sentences: the map is generic, so each key type's hash and `==` are inlined into its copy of the probe loop, where a C hash table calls function pointers; the layout is Abseil's control bytes with an 8-wide SWAR group, which measured faster than Boost's 15-slot groups and ankerl's dense layout at 1,000 to 10,000 identifier keys (hits about 10 ns against 13 and 16 at 10,000); `Set` shares the table and pays nothing for values. In **Cost**: a lookup is a hash and usually one group probe and one key comparison; a `Map` is 48 bytes, its table one block of `cap * (slot + 1)` bytes; growth hashes every key again. In **Not chosen**, four bullets: Boost's overflow byte (faster misses in full tables, more code, measured slower at the port's sizes); ankerl's dense layout (fastest iteration and small tables, slower lookups once tables leave L1); a per-map seed (every hash pays for a defence only untrusted keys need; a SipHash key type opts in); a `Set` as a `Map` with a one-byte value (C has no zero-size member, so every slot would carry the byte and its padding).
- **`docs/from-c.md`**: a row after the rows that follow the `std::pool` row ([docs/from-c.md:192](docs/from-c.md#L192)): `` `hsearch`, khash's `kh_put`, or a hand-written open-addressing table `` → `` `Map<Str, int>` with `m.insert(key)` and `m.get(key)`, `import std::map;` `` linking `rationale.md#the-standard-library`.
- **`ROADMAP.md`**: in "Today std holds" ([ROADMAP.md:5](ROADMAP.md#L5)), `std::map` (hash maps) and `std::set` (hash sets) after the modules the earlier plans add. At the end of the tier 1 row's contents ([ROADMAP.md:37](ROADMAP.md#L37)): "`std::map` and `std::set` are planned in `plans/std-map.md`: Abseil's control bytes with an 8-wide SWAR group, measured fastest of the three at 1,000 to 10,000 keys; no slice type yet, as `std::sort` and the map take or hand out a pointer and a length."
- **`NOTES.md`**: in the status paragraph ([NOTES.md:7](NOTES.md#L7)), after the sentences of the earlier plans that follow "`std::pool` has 32-bit typed handles and slot pools.", add "`std::map` has the hash map `Map<K, V>`, and `std::set` the hash set `Set<K>`, on one Swiss-style table." Add a row to the plan table ([NOTES.md:35](NOTES.md#L35)) when this plan is merged, `feature/std-map` in its last column.
- **`.agents/ssot/maps.md`** (new), titled `# Maps and sets`, with a one-line summary, `## Decisions` (user decisions 1 to 6 above, dated 2026-11-26 where the roadmap and the SIMD decision date them, 2026-11-22 for the container rules), `## Plan choices` ("not the user's and open to change": the Abseil layout and the measurements behind it; `WIDTH` 8 in the portable leaf; tags from the top 7 bits and groups from the low bits; 7/8 load; the growth rule of twice the entries, never smaller; the removal rule; one block, slots then control bytes; `Table` shared and not generic, with public fields; `Set` in its own module; the API names, `insert` as the primitive, `remove` returning the stored entry and discardable, the cursor `next`; no seed; `Str` and `String` `ops::Eq`), and `## Known gaps` (no heterogeneous lookup until a generic body can compare a `K` with another type; enum keys and pointer keys other than `void *` and `const void *` need what `hashing.md` records; iteration is slot order only; a map of keys from untrusted input needs a SipHash key type; `std::map::group` is portable SWAR until the SIMD pass).
- **`.agents/ssot/README.md`**: after the Hashing and Sorting lines the earlier plans add, `- [Maps and sets](maps.md): `Map<K, V>` and `Set<K>` on one Swiss-style table, Abseil's control bytes, an 8-wide SWAR group in `std::map::group` for the SIMD pass to replace; no seed; no heterogeneous lookup.`
- **`.agents/ssot/strings.md`**, Plan choices: replace the sort plan's "`ops::Eq` is not implemented (`plans/std-sort.md`)" with "`Str` and `String` implement `ops::Eq` by bytes, so `==` and maps work on them (`plans/std-map.md`)."
- **Spec, ARCHITECTURE.md, `editors/vscode/debugger/`**: no change; no compiler stage changes and no field of `Str`, `String`, `List`, `SmallList` or `Error` changes.

No existing page refers to a renamed or removed name.

---

## Potential Challenges

- **`export { size_t, uint8_t, uint64_t }` fails after `import std::libc::stdint;`** with "'uint64_t' is bound by no import list of this file" (seen in the prototype): write `export { size_t, stdint::uint8_t, stdint::uint64_t };` as Public API does. `plans/std-hash.md` writes the failing form for `std::hash`; if that plan's implementation fixed it, no action is needed here.
- **`import std::libc::string;` beside `import std::string { … }`** in one file clashes ("'string' is already bound"); `std::map` imports `std::hash`, not `std::string`, so it can import `std::libc::string` whole. A test file that needs both writes `import std::libc::string as cstring;`.
- **`self.equals(*other)` inside `impl ops::Eq for Str`** must reach the inherent `equals(Str)`, not recurse: the inherent method wins (spec 3.4), as in the sort plan's `compare`; the prototype checked it, and the string test catches a recursion as a crash.
- **A `Collide` key's hash of 0 makes every key's tag 0**: `match(0)` must not mark `EMPTY` or `DELETED` bytes, which the leaf test covers before the probing tests rely on it.
- **Capacity numbers in tests** must be written through `group::WIDTH` or chosen where widths 8 and 16 agree (as `cap` 32 and 2,048 do), or the SIMD pass breaks them.
- **The guarded test runs**: run `make test` once at the end through the guard; the random-model test is sized (300,000 operations) to stay under a second in debug.

---

## Critical Files

- `lib/std/list.cove` (today [lib/std/vec.cove](lib/std/vec.cove), renamed by `plans/std-list-rename.md`): the precedent for module layout, `grow`'s sizes-and-alignment form, `make`, `reserve`, `free` and `pop`'s `(T, bool)`.
- [lib/std/pool.cove](lib/std/pool.cove): an internal exported type (`Slot<T>`) and doc wording; [docs/std/pool.md](docs/std/pool.md), the page layout.
- [tests/std/source/pool_test.cove](tests/std/source/pool_test.cove): the counting, failing allocator; [tests/std/source/text/utf8_test.cove:98](tests/std/source/text/utf8_test.cove#L98) and [docs/std/bench.md](docs/std/bench.md): a `[[bench]]`.
- [lib/std/string.cove](lib/std/string.cove): `Str::equals`, `String::as_str`, where the impls go.
- `plans/std-hash.md` (the `Hash` trait, its impls and contract) and `plans/std-sort.md` (the `Str` `ops::Ord` impl, `sort::sort<Str>` for the docs example, exported steps).
- [docs/spec.md](docs/spec.md) sections 8.1 (copies and statics), 8.4 (bodies checked once), 8.6 (generic impls, functions with their own type parameters), 8.7 (calling a bound's methods), 8.8 (operators on a bounded `T`).
- [.agents/ssot/containers.md](.agents/ssot/containers.md), [.agents/ssot/simd-in-std.md](.agents/ssot/simd-in-std.md), [docs/std/README.md](docs/std/README.md) (Rules for every module).

---

## Non-Goals

- **SIMD.** No SSE2, Neon or vector-type group in this plan (user decision 3); the SIMD pass adds them in `std::map::group` and measures 16-wide SSE2 groups, and Boost's overflow byte again if it wants, behind the same API.
- **Ordered maps and sets.** The port sorts keys where it writes output (user decision 1).
- **Heterogeneous lookup** (`Str` into a `Map<String, V>`): the language cannot express it in a generic body yet; recorded as a gap.
- **A slice type**: no API here takes a range.
- **A per-map seed or random state**: opt-in flood resistance is a SipHash key type.
- **Shrinking**: only `free()` gives memory back, as with `List`.
- **Debugger support** for maps in `editors/vscode/debugger/`: CLAUDE.md requires it only for the listed std types.
- **Bulk operations** (merge, retain, drain, an entry API beyond `insert`): no caller yet; each is a loop over `next` and `insert` or `remove`.

---

## Addendum: measurements

**Setup.** A C prototype (`tables.h`, `bench.c`, about 400 lines) with the three layouts over the same key type, hash and harness, built with clang 20 at `-O2`, pinned to one core of an AMD Ryzen 9 7900 (Zen 4: 32 KiB L1d, 1 MiB L2, 32 MiB L3) under WSL2; each figure is the best of 3 rounds of 4 to 300 repetitions, in nanoseconds per operation. Noise between rounds was up to about 10% at 1,000,000 keys and a few percent below. Keys are identifiers of 4 to 16 bytes (2 to 11 random letters, then the index in base 36), as `Str` views into one text buffer, hashed with rapidhash's short path; or pointer-like `uint64_t`s hashed with one folded multiply. Values are 8 bytes. Workloads: *insert* looks each key up and inserts it into a map growing from empty, with no `reserve`; *hit* looks up every key in random order; *miss* looks up as many absent keys; *churn* removes half the keys and inserts as many new ones (per operation); *mixed* looks up the original keys after the churn, half of them absent.

The three layouts, each in its portable form:

- **Swiss, 8 wide**: this plan's design, Abseil's control bytes and tombstones in 8-byte SWAR groups.
- **Swiss, 16 wide**: the same with 16-byte groups matched as two words, Abseil's width without SSE2.
- **Boost**: 15 tag bytes and an overflow byte per 16-byte group, tags from the low 8 bits, groups from the high bits, the overflow bit `h % 8`, no tombstones, the anti-drift decrement of the maximum load on removal.
- **ankerl, dense**: the entries in one array, a Robin Hood index of 8-byte buckets (distance and fingerprint, entry index) at a load of 0.8, removal moving the last entry into the hole.

Identifier keys (`Str`), ns per operation: insert, hit, miss, churn, mixed.

| Keys | Swiss, 8 wide | Swiss, 16 wide | Boost | ankerl, dense |
| --- | --- | --- | --- | --- |
| 16 | 15.8, 5.5, 4.1, 6.2, 4.8 | | 15.1, 6.2, 4.8, 7.6, 5.5 | 10.3, 4.1, 3.4, 6.9, 4.1 |
| 100 | 12.5, 5.3, 4.5, 5.7, 5.6 | | 15.4, 5.8, 4.7, 6.8, 5.4 | 10.3, 5.1, 3.5, 8.7, 4.4 |
| 1,000 | 16.7, 5.8, 3.9, 6.2, 5.0 | 17.6, 5.7, 5.1, 6.1, 5.5 | 19.7, 6.3, 4.9, 7.4, 5.8 | 11.2, 5.0, 3.1, 8.8, 4.2 |
| 10,000 | 38.5, 9.9, 9.0, 11.1, 10.5 | 40.6, 12.3, 9.8, 12.6, 11.5 | 42.1, 12.7, 8.6, 13.6, 10.8 | 36.3, 16.1, 12.9, 23.7, 14.5 |
| 100,000 | 39.7, 16.3, 18.4, 18.3, 21.3 | 41.5, 19.9, 17.6, 20.2, 21.4 | 25.6, 21.2, 15.1, 22.6, 19.0 | 31.3, 27.5, 25.0, 40.9, 25.6 |
| 1,000,000 | 111.5, 116.6, 62.9, 120.9, 103.2 | 101.5, 104.4, 73.9, 112.3, 104.4 | 91.8, 109.9, 67.8, 116.6, 97.5 | 68.0, 127.5, 62.1, 162.6, 88.0 |

Pointer-like keys (`uint64_t`), same columns:

| Keys | Swiss, 8 wide | Boost | ankerl, dense |
| --- | --- | --- | --- |
| 16 | 14.4, 2.8, 2.8, 4.8, 2.8 | 13.8, 2.8, 2.8, 6.2, 2.8 | 6.9, 2.1, 1.4, 3.4, 2.1 |
| 1,000 | 12.4, 2.0, 1.7, 3.3, 2.1 | 16.9, 2.5, 2.5, 4.0, 2.6 | 6.9, 1.4, 1.1, 3.5, 1.4 |
| 10,000 | 21.4, 2.7, 2.3, 4.1, 2.8 | 25.8, 3.4, 3.4, 5.1, 3.6 | 34.3, 7.4, 7.5, 12.9, 7.4 |
| 100,000 | 24.3, 5.7, 8.9, 7.8, 10.0 | 18.5, 8.6, 5.6, 11.1, 8.5 | 21.5, 13.2, 13.2, 22.4, 13.9 |
| 1,000,000 | 51.0, 30.3, 14.3, 39.6, 28.3 | 46.3, 30.4, 14.0, 40.0, 30.9 | 35.6, 29.3, 16.5, 48.7, 24.6 |

Memory at 10,000 identifier keys: Swiss 410 KB (16,384 slots of 25 bytes), Boost 385 KB (1,024 groups of 376 bytes), dense 524 KB (16,384 entries of 24 bytes and 16,384 buckets of 8).

**Reading.** The port's symbol, header and module tables hold from tens to tens of thousands of entries and are read far more than written. From 100 to 10,000 keys the 8-wide Swiss table is the fastest or within noise in nearly every column against Boost (hits 22% faster at 10,000 identifiers, 21% for pointer keys), and beats the dense layout by 1.6 to 2.7 times on lookups at 10,000, where the dense layout's two dependent loads (bucket, then entry) leave L1. The dense layout wins below 1,000 keys and on inserts at 1,000,000, where its growth rebuilds only the 8-byte index; Boost wins inserts and misses at 100,000, where its overflow byte ends misses in full tables early. In SWAR, 16-wide groups lose to 8-wide ones at every size up to 100,000, so the portable width is 8. Swiss is also the least code: no 15-slot index arithmetic, no overflow marking during inserts, no anti-drift counter, and no second array.

**The Cove prototype**, the design of this plan built on `f9626f57` with a stand-in `std::hash`, measured 36.4, 9.8 and 8.0 ns for insert, hit and miss at 10,000 identifier keys, against the C prototype's 38.5, 9.9 and 9.0: the generic copies compile to the same code as the hand-written C.

---

## Implementation Notes

- **Placement after `std::sort`.** As the sort worker did beside `std::hash`, `std::map` and `std::set` follow `std::sort` in the index, `nav`, README, tour, rationale, From C, NOTES.md, ROADMAP.md and the ssot index; NOTES.md's plan table gets its row in this branch, as `std-hash` and `std-sort` did, rather than at the merge.
- **`std::hash`'s promise of a lookup by `Str` (pending the user's review).** `lib/std/hash.cove`'s doc comment on `impl Hash for String` and `docs/std/hash.md` said a map keyed by `String` "can be searched with a `Str`", which this plan's maps cannot do (Architecture Decisions, No heterogeneous lookup). Both now say only that a `String` hashes as a `Str` of the same bytes. The two files are outside the plan's file table; the change is one line in each.
- **An extra test for the same-size rebuild.** No group of Expected Behaviour reaches the growth table's third row (a table whose room went to deleted slots is rebuilt at its size), and a window churn of int keys never piled up enough deleted slots to reach it. `deleted_slots_are_dropped_at_the_same_capacity` builds it exactly with a key `Homed` whose hash is its number divided by `group::WIDTH`: 56 keys fill whole groups of 64 slots, removing 36 of them leaves only deleted slots and `capacity()` 20, and the next insert rebuilds once at 64 slots (`capacity()` 56), after which 35 more inserts allocate nothing. Width 8 or 16 gives the same numbers.
- **`capacity()`'s wording.** The plan's "the entries it holds before an insert must allocate" is a lower bound once deleted slots exist, since an insert that reuses one takes no room; the doc comments and pages say "before an insert can allocate", which is exact: an insert allocates only when `len()` equals `capacity()`.
- **The churn on colliding keys.** "After filling one group": `CAP1` keys fill the first table, the first churned key grows it, and from then on each churned key goes to the deleted slot it left in the full group, so 9,999 more churns allocate nothing; the test checks that, which a `free_slot` that skipped deleted slots would still pass (it fills an empty slot of the next group instead), while the colliding-keys test catches that mutation.
- **Test-first.** The tests were written from Expected Behaviour before the modules: `map_test` and `set_test` failed on the missing modules, and the string test on the bound errors (`'==' on 'struct Str' needs an impl of 'Eq' from std::ops`). With the modules every test passed on its first run, apart from the dropped window churn above. Mutated copies failed as they should: an `erase` that always marks `EMPTY` failed six map tests, and a `free_slot` that takes only `EMPTY` slots failed the colliding-keys test.
- **Manual checks.** `cove test --bench --filter looks_up_10000_identifiers` printed 6.82 ns per hit and 4.78 per miss. A probe built with `--cflag -O2` compiled `group::match_free(group::load(p))` to one `and` of an 8-byte load, and `Map<int, int>::get` to one function with the hash, the probe loop and the key comparison inlined.
- **Size.** `lib/std/map.cove` has 186 code lines (budget 195) and 350 in all (370); `lib/std/map/group.cove` 35 (35) and 66 (80); `lib/std/set.cove` 39 (45) and 98 (100); `lib/std/string.cove` gains 10 lines (14). `src/`, `docs/spec.md`, `ARCHITECTURE.md` and `editors/` are unchanged.
- **Zero-initialized `Str` keys.** The map compares only full slots' keys: `group::match` marks bytes below `0x80` alone, its borrow's extra mark included, so no key of an empty or deleted slot is ever compared. A zero-initialized `Str`, whose `data` is null, comes out of the map only where the API says a zero-initialized value does: the entry or key `remove` returns for a key that is not there, and the value `insert` adds when `V` is `Str`. Comparing such a view with `==` calls `memcmp` with a null pointer, as `equals` and `compare` already do; the tests check those results by their fields.
- **The leaf test's 8-byte rows.** `groups_match_tags_and_free_bytes` tests the portable leaf with 8-byte rows, as the plan's mask table gives them; a target file of another width is checked by the SIMD pass's comparison with the portable one.
- **Audit round 1, coverage.** No test called `clear()`, and no `Map` test could tell the stored key from the one passed, since every removal and replacement used `int` keys; a lost `growth_left` reset in `clear`, or a `put` that stored the new key, would have passed. Invariant restored: every contract the doc comments state for `Map` and `Set` has a test that reaches it. New tests `clear_keeps_the_block_and_drops_deleted_slots` (a deleted slot, then `clear`: `capacity()` back to 28, no old key found, 28 new keys with no allocation), `set_clear_keeps_the_block`, and `the_map_keeps_the_key_it_stored_first` (views into two buffers: after `put` and `insert` of the second, `next` and `remove` give the first view); `set_remove_returns_the_stored_key` now inserts an equal view from another buffer before removing. Mutated copies fail them: `clear` without its `growth_left` reset failed both clear tests, and a `Map::insert` that stored the passed key failed the stored-key test. The code did not change for this finding.
- **Audit round 1, advisory fixes made (pending the user's review).** Each small: a test `pointer_keys_hash_their_address` keys a `Map<const void *, int>`; `Map::next` and `Set::next` return null for any cursor at or past `cap`, so a cursor kept from before a `free()` no longer yields a pointer past the block (only the two `next` functions read the test, and for a cursor below `cap` nothing changes); `Entry`'s doc says the key must not be changed, the contract, rather than that it never is; the page's cost of `get` puts the hash before the test of the slot count, as the code computes it, so an empty map's `get` pays a hash; the roadmap row says `std::sort` takes a pointer and a length and the map one key or entry at a time, where the plan's wording said both take a pointer and a length; two test comments (three base-36 digits, and how the churned colliding keys reuse a slot at either width). Left as is: `get` and `next` on a `const` map return pointers that can write, as the plan's API has it and the page says; the null `data` of a zero-initialized `Str` that `remove` returns, recorded above.
- **Audit round 3 (final), fixes made.** The only test of `insert`'s zero-initialized value inserted into a fresh block, which `malloc` usually returns zeroed: with the zeroing removed it still passed. `insert_reports_a_key_already_there` now removes the key and inserts it again, into the slot whose bytes `erase` left, and with the zeroing removed it fails (14 for 0). Invariant restored: the test of each stated contract fails when the code breaks it, not only reaches it. The rationale and the roadmap said the layout beat ankerl's dense layout from 1,000 keys, which the addendum's 1,000-key row contradicts (5.8 and 3.9 ns against 5.0 and 3.1); they now say it was faster than Boost's from 1,000 keys and than the dense layout at 10,000, and that the dense layout is the best up to about 1,000. The plan's Architecture Decisions carry the same overstatement and stay as written. Advisory, done: the doc comments and pages say pointers stay valid until an insert that allocates, made only when `len()` equals `capacity()`, since a rebuild at the same slot count moves entries too and "grows" read as growing the slots; the tour says `insert` finds or adds with one hash, not one probe; the empty-map test checks that `free` called no allocator. Left as is: the `next` guard for a cursor past `cap` has no test (defensive, outside the stated contract); `.agents/ssot/maps.md` restates the SIMD decision without its "portable code in 16-byte vector types" clause, which the SIMD pass reconciles with the roadmap row's portable SWAR group. The round cap of three was reached, so these fixes had no further review round; they add five test lines and change wording.
- **Verification run.** `make` (debug_checked, clang-tidy gate) passed, and `make test` through the guarded wrapper ran 523 cases, all passed, before the audit and again at the final tree after its fixes: `tests/std` in its three builds with equal counts, the two pages' whole-file blocks with the strict C flags, `mkdocs build --strict` and `test_vscode.sh`'s doc-comment check among them. NOTES.md's count of cases is now 523.

## Notes

[^prototype]: The C prototype is described in the addendum. The Cove prototype held `std::map::group`, `std::map` (`Entry`, `Table`, `Map`) and `std::set` as this plan specifies them, in a copy of `lib/std` used through `COVE_HOME`, with a stand-in `std::hash` (the trait, `word`, rapidhash's short path, impls for `int`, `unsigned long`, `const void *`, `Str` and `String`) and the `ops::Eq` impls of this plan. Its tests, built by `build/debug_checked/cove` with `-Werror`, the strict C flags and `-fsanitize=address,undefined`, passed: `Map<Str, int>` with literal keys, 100,000 `int` keys with removals and a walk, `insert` on present and absent keys, `Set<Str>`, a `Map<String, int>` looked up by another `String`, a failing allocator (unchanged map, reuse of a freed slot without allocation, `reserve`), a double `free`, and 3,000,000 random operations against a model. A `Map<Point, int>` without impls and a `Map<const char *, int>` were rejected with Cove's bound errors, and passing a `Str` to a `Map<String, int>`'s `get` with the C compiler's type error. The group `load` compiled to one 8-byte `mov` with clang 20 at `-O2`. At 186 code lines for `map.cove`, 31 for `group.cove` and 36 for `set.cove` it sets the budget.

[^table-shape]: `Table` could have been generic over its slot type (`Table<S>`), but then every `Map<K, V>` instance would hold its own copies of the probing for free slots, removal, walking and clearing, which do not depend on the key. Only the steps that hash or compare keys need `K`, and they need only `K`, so a `Map<Str, int>` and a `Map<Str, Symbol *>` share their `find<Str>` copy in a module. The key sits first in every slot (`Entry`'s first member, or the slot itself in a set), which C guarantees is at offset 0, so `(const K *)(const void *)(slots + i * size)` reaches it; Cove leaves conversions through pointers to the C compiler (spec 8.4), and the prototype compiled them under `-Wcast-qual`.

[^layout-choice]: The full numbers and the reading are in the addendum. In short, at 10,000 identifier keys the 8-wide Swiss table looked keys up in 9.9 ns, Boost's layout in 12.7 and the dense layout in 16.1; Boost was faster for misses (8.6 against 9.0) and at 100,000 keys for inserts and misses, and the dense layout below 1,000 keys. The compiler port's tables are mostly in the range where the Swiss table wins, and its code is the smallest. The SIMD pass can measure the 16-wide SSE2 group, and Boost's overflow byte, against it behind the same API, since neither changes a public signature.

[^load]: 7/8 is Abseil's and `hashbrown`'s maximum load. It keeps probe sequences short, and since full and deleted slots together never pass it, at least one slot in eight stays `EMPTY`, which ends every lookup and every search for a free slot.

[^growth]: Rebuilding with room for twice the entries is one rule for both reasons to rebuild. A full table (`len` at 7/8 of `cap`) needs `2 * len`, which fits only in `2 * cap`: it doubles, as `List::push` does. A table whose room went to deleted slots has fewer entries; when `2 * len` fits in `cap`, it is rebuilt at the same size with at least half its room free, so a run of removals and inserts rebuilds at most once per `cap / 2` inserts, and the cost per insert stays constant. A rule of "room for one more" would rebuild after every insert in a table kept just below full by churn. Never shrinking keeps `reserve(n)`'s promise across removals and matches `Vec`.

[^seam]: `simd-in-std.md` gives the leaf's shape: a `portable` submodule that the architecture-neutral file re-exports, and target files with the same names and signatures that may export per-architecture constants such as the group width. A mask type of its own would make `std::map` call a function to drop each mark; `m &= m - 1` works on every layout the pass would use (SWAR's bit 7 per byte, SSE2's and Neon's movemask-style bit per slot), so a `uint64_t` mask and `lowest` are the whole contract. `Group` is a struct with a private field so that a target file can hold a `__m128i` in it without `std::map` noticing.

[^false-match]: The SWAR `match` subtracts 1 from every byte of `group ^ (tag * 0x01…01)`; a byte that was 0 borrows from the byte above it, so a byte equal to `tag ^ 1` directly above a true match can also come out marked. That byte has bit 7 clear, so it is a full slot, never an `EMPTY` or `DELETED` one whose key would be uninitialized, and its key comparison rejects it. `hashbrown`'s generic group has the same property.

[^set-shape]: `research/tier1-performance.md` (section 1.4) observes that C has no zero-size members, so a `Map<K, Unit>` would store a byte, and its padding, in every slot: a `Str` slot would grow from 16 to 24 bytes. Sharing the non-generic `Table` gives the set its own slot size with no code of its own beyond the wrappers. A separate module follows the roadmap's naming, `std::set`; it imports `std::map` for `Table`.

[^remove-shape]: `List::pop` returns the value, `(T, bool)`, and the containers decision keeps that shape. For a map, the stored key is part of what removal gives back: in a `Map<String, V>` the key's block would otherwise be lost. `[[discardable]]` follows `std::io`'s writes: `m.remove(k);` is the common case, and the result is still there for keys and values that own memory.

[^seed]: Rust seeds every map at random, which costs an entropy read at startup and a seed load per hash; `research/tier1-performance.md` (section 1.4) leaves it open and notes that the zero-cost rule suggests an opt-in. The hash plan's trait takes a seed, so a seed field could be added later without changing any `Hash` impl; a constant 0 also makes iteration order repeatable run to run, which helps a compiler's reproducible output, though the port sorts anyway.

[^hetero]: Rust gets this lookup from `Borrow<Q>`, a trait with a type parameter, and C++ from transparent comparators, both checked per instance. In Cove a trait cannot take a type parameter and a generic body is checked once, so `get<Q>(Q query)` could neither compare a `Q` with a `K` nor know that their hashes agree. A raw interface taking a precomputed hash and a comparison function was considered and left out: it costs an indirect call per candidate and adds API that the compiler port, which keys by `Str`, does not need.

[^slices]: `research/tier1-performance.md` section 5 lists the slice questions (bounds checks, `as_slice()` on `List`, `sort` taking one, the relation to `Str`), none of which this plan meets. The compiler port is planned on `List`, `Str` and these maps (ROADMAP.md, "After tier 1"). When a slice type arrives, functions over a pointer and a length gain one-line wrappers. Whether the roadmap row should keep "slices" at all is a question for the user.

[^eq-home]: The orphan rule (spec 3.5) allows the impls in `std::string`, the types' module, or `std::ops`, the trait's; `std::ops` imports nothing, and `std::string` already holds the sort plan's `impl ops::Ord for Str`. `test::equal<T: ops::Eq + Show>` still does not take `Str`, which has no `Show`; `test::equal_text` stays the check for views.

[^public-fields]: Cove does not enforce `_`-prefixed privacy; it is std's convention for fields the user must not touch. `Table` is read by two modules, so its fields are public in name, as `Allocator`'s `context` and `functions` are, and the user is kept away from them by `Map`'s and `Set`'s private `_table` field. `NOT_FOUND` is `std::map`'s own, beside `std::string`'s `NOT_FOUND`, in another module's namespace.
