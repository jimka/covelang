# std::map

[The standard library](README.md)

`std::map` is hash maps. `Map<K, V>` maps keys of type `K` to values of type `V` by open addressing in the Swiss-table
style, the layout of Abseil's `flat_hash_map` and Rust's `hashbrown`: a lookup is a hash, usually one probe of a group
of control bytes and one key comparison. Keys need [`hash::Hash`](hash.md) and [`ops::Eq`](ops.md), which the integer
types, `void *`, `const void *`, `Str` and `String` have, and which a struct gets with two short impls. The map is
generic, so each key type's hash and `==` are inlined into its copy of the lookup. A zero-initialized map is empty and
allocates from `mem::heap`, or `Map<K, V>::make(alloc)` takes a `const Allocator *` from [std::mem](mem.md); growth
returns an `Error` from [std::error](error.md) that the caller must use. `import std::map;` gives these names as
`map::name`, and passes on `size_t` and `Error`, so `map::Error` and `e.failed()` need no other import.

```cove
// words.cove
import std::io;
import std::error { Error };
import std::map { Map, Entry };
import std::sort;
import std::string { Str };
import std::list { List };

/** Counts each word of text, whose words are separated by single spaces. */
Error count_words(Map<Str, int> *counts, Str text) {
    Str rest = text;
    bool more = true;

    while (more) {
        Str word, Str after, bool found = rest.cut(" ");
        int *count, _, Error e = counts.insert(word);

        if (e.failed()) {
            return e;
        }

        *count += 1;    // a new word's count starts at 0
        rest = after;
        more = found;
    }

    return (Error){};
}

/** Prints each word of counts with its count, the words sorted, since a map's order is its slots'. */
Error print_sorted(const Map<Str, int> *counts) {
    List<Str> words = {};
    auto it = counts.iter();

    for (const Entry<Str, int> *e = it.next(); e != nullptr; e = it.next()) {
        Error pushed = words.push(e.key);

        if (pushed.failed()) {
            words.free();

            return pushed;
        }
    }

    sort::sort<Str>(words.data_mut(), words.len());

    for (size_t i = 0; i < words.len(); i++) {
        Str word = *words.at(i);
        io::printf("%.*s %d\n", (int)word.len, word.data, *counts.get(word));
    }

    words.free();

    return (Error){};
}

int main() {
    Map<Str, int> counts = {};
    Error e = count_words(&counts, "the cat saw the dog and the cat ran");

    if (!e.failed()) {
        e = print_sorted(&counts);
    }

    counts.free();

    if (e.failed()) {
        io::printf("%s\n", error::message(e));

        return 1;
    }

    return 0;
}
```

It prints:

```console
and 1
cat 2
dog 1
ran 1
saw 1
the 3
```

| Name | What it is |
| --- | --- |
| `Map<K, V>` | a hash map from `K` to `V`, 48 bytes on 64-bit targets; its field is private, and a zero-initialized map is empty |
| `Entry<K, V>` | what a map stores and hands out: `key` and `value`; the key must not be changed while the entry is in the map |
| `Iter<E>` | a walk over a map's entries or a set's keys, from `iter()` or `iter_mut()`; its fields are private |
| `Table`, `NOT_FOUND`, `TAG_SHIFT` | internal: the slot table that `Map` and [`Set`](set.md) share, and its constants, exported because their copies call it (spec 8.1) |
| `size_t`, `Error` | `stddef.h`'s and `std::error`'s own, passed on |

A *hash* is one call of `K`'s `Hash` impl, inlined when the impl is `inline`, as every impl of `std::hash` is. A *probe
of a group* is one load of 8 or 16 control bytes and a few vector or integer operations ([How it works](#how-it-works)).
*Usually* means at the loads the table allows, where most probes end in the key's first group. The methods are generic,
so each module that uses them holds `static` copies (spec 8.5); `get`, `insert` and `put` are written `inline`, a hint.
`get` and `remove` force the table's probe inline, and `insert` and `put` call the table's `insert`, which forces it in
turn; the growth step is out of line.

| Method | Does | Cost | Result |
| --- | --- | --- | --- |
| `Map<K, V>::make(alloc)` | an empty map that allocates from `alloc`, or from `mem::heap` when it is null | a few stores | must use |
| `m.len()` | the entries | a read | must use |
| `m.capacity()` | the entries the map holds before an insert can allocate | an add | must use |
| `m.get(k)` | the address of `k`'s value, read-only (`const V *`), or null | a hash, a test of the slot count, then probes of groups until one holds an empty slot, usually one; a key comparison per tag match, usually one for a hit and none for a miss | must use |
| `m.get_mut(k)` | the address of `k`'s value, writable (`V *`), or null; adds nothing | as `get` | must use |
| `m.insert(k)` | the address of `k`'s value and whether it was there; when it was not, adds `k` with a zero-initialized value | `get`'s cost, then usually one more probe for a free slot and the stores of the tag, the key and the value; when the table is full, a rebuild | must use |
| `m.put(k, v)` | sets `k`'s value, adding `k` when absent | `insert`'s cost and a store | must use |
| `m.remove(k)` | the stored entry and true, or a zero-initialized entry and false | `get`'s cost, then one probe and two stores | discardable |
| `m.reserve(n)` | room for `n` entries in all | a compare; when it must grow, a rebuild | must use |
| a rebuild (inside `insert` and `reserve`) | a new block with room for at least twice the entries and never fewer slots, every key hashed again and every slot copied, the old block freed | the allocator's `allocate` and `free`, a `memset` of one byte per slot, and per entry a hash, a probe and a copy of the slot | |
| `m.iter()` | a read-only walk over the entries in slot order | a copy of five words | must use |
| `m.iter_mut()` | the same walk, the entries writable: values, and keys only to free them | as `iter()` | must use |
| `it.next()` | the next entry's address, or null after the last | a mask test and a `ctz`; at each group of 16 slots on x86-64, 8 elsewhere, a load of its control bytes and a mask | must use |
| `m.clear()` | no entries, capacity kept | a `memset` of one byte per slot | |
| `m.free()` | gives the block back and leaves the map empty and reusable | the allocator's `free` when it holds a block, then a few stores | |

- **Keys of your own types**: a struct key needs both impls, and keys equal under `==` must hash equally, so hash
  exactly the fields `equals` compares ([std::hash](hash.md) has the details):

    ```cove
    struct Point { int x; int y; }

    impl hash::Hash for Point {
        inline uint64_t hash(uint64_t seed) const {
            return hash::word((uint64_t)self.y, hash::word((uint64_t)self.x, seed));
        }
    }

    impl ops::Eq for Point {
        inline bool equals(const Self *other) const { return self.x == other.x && self.y == other.y; }
    }
    ```

- **String keys**: key by `Str` when the bytes live elsewhere, in the source text or an arena of interned names, copied
  there with `arena.copy_str(s)`, as a compiler's symbol tables do; it costs nothing more than the view. A
  `Map<String, V>` owns its keys, and is looked up with a `String`: there is no lookup by `Str`, since a generic body
  cannot compare a `String` with a `Str`. Free its keys through `iter_mut` before `free()`, and on `remove` free the key
  it returns.
- **Untrusted keys**: maps have no seed, so keys chosen to collide make every lookup slow. For keys from untrusted
  input, use a key type whose `Hash` calls `hash::siphash13` with a secret key, as [std::hash](hash.md) shows.
- Pointers from `get`, `get_mut`, `insert` and a walk, and a walk itself, are valid until an insert that allocates,
  which happens only when `len()` equals `capacity()`, or `reserve`, `clear` or `free`; `remove` moves no other entry. A
  failed growth returns `OUT_OF_MEMORY` (or the allocator's `Error`) and leaves the map as it was.
- `insert` stores the key it is given, a copy of its bytes: when it was not there, a key that owns memory is then the
  map's. `put` keeps a key already stored and overwrites the value, so for keys or values that own memory use `insert`.
- Iteration is in slot order: unspecified, the same for the same operations in the same build, and changed by growth.
  Sort the keys where output must be stable, as the example does. Removing the entry `next()` just returned does not
  disturb the walk. An insert or another removal may or may not be seen by it: an entry removed while its group is
  being walked may still be returned. An insert that allocates ends the walk's validity.
- `capacity()` grows by doubling, and `reserve(n)` rounds the slots up to a power of two with room for `n`; a removal
  in a full group of slots leaves a mark that lookups pass, which gives no room back until an insert reuses it or a
  rebuild drops it, at the same size when the entries fit. The map never shrinks until `free()`.
- A map has one owner: copying the struct copies the block pointer, so only one copy may change or free it. The
  allocator must outlive the map. Entries of any alignment work: the block is aligned for `Entry<K, V>`.
- `len()`, `capacity()`, `get` and `iter` may be called on a `const` map, and give read-only values and entries.
  `get_mut` and `iter_mut` give writable ones on a map that is not `const`
  ([the rules](README.md#rules-for-every-module)).
- `std::map` has no `import c` line; its group imports `emmintrin.h` on x86-64 and `arm_neon.h` on AArch64. A program
  that imports it holds `std::hash`'s and `std::string`'s C files.

## How it works

The table is one block: the slots, each an `Entry<K, V>`, then one control byte per slot. A control byte is empty
(`0x80`), deleted (`0xFE`), or, for a full slot, the key's *tag*: the top 7 bits of its hash. The slots form *groups* of
8 or 16, and the hash's low bits, rounded down to a multiple of the group's width, give the first slot of the key's
first group. A lookup loads the group's control bytes at once, compares the keys of the slots whose byte equals the tag,
and stops at the first group that holds an empty slot; otherwise it moves on by 1, 2, 3 and more groups, which visits
every group. At most 7/8 of the slots are full or deleted, so every lookup ends. A removal marks its slot empty when its
group already has an empty slot, since then no lookup ever went past it, and deleted otherwise. A walk loads each
group's control bytes once and visits the full slots its mask marks, as Abseil's and hashbrown's iterators do.

The group match is the leaf module `std::map::group`, chosen by the target at compile time
([Instruction sets](../build.md#instruction-sets)):

| Target | Group |
| --- | --- |
| x86-64 | 16 control bytes in an SSE2 register, matched with a compare and a movemask, one bit per slot |
| AArch64 | 8 control bytes in a Neon register, matched with a compare, one bit per byte, as in Abseil |
| any other, and `std::map::group::portable` everywhere | 8 control bytes in a `uint64_t`, matched with integer arithmetic (SWAR) |

The portable group stays SWAR because 16 bytes in portable vector types measured slower: a vector compare has no
movemask to narrow it to a bit per slot. A table is at least one group, so a map's first insert allocates 16 slots on
x86-64 and 8 elsewhere. `std::map` uses only these names, which every version has:

| Name | What it is |
| --- | --- |
| `group::WIDTH`, `group::EMPTY`, `group::DELETED` | the slots per group, 8 or 16, and the control bytes of an empty and a deleted slot |
| `group::Group`, `group::load(ctrl)` | `WIDTH` control bytes, and the group at `ctrl`, read the same way on any byte order |
| `group::match(g, tag)` | a mask of the slots whose byte is `tag`; the portable group may also mark a full slot just after a match, whose key comparison then fails |
| `group::match_empty(g)`, `group::match_free(g)` | a mask of the empty slots, and of the empty and deleted ones |
| `group::match_full(g)` | a mask of the full slots, the bytes with bit 7 clear |
| `group::lowest(mask)` | the slot of the mask's lowest mark; `mask &= mask - 1` drops it |
