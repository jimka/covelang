# std::ordered

[The standard library](README.md)

`std::ordered` is ordered maps and sets. `OrderedMap<K, V>` maps keys of type `K` to values of type `V` and keeps the
keys in order, and `OrderedSet<K>` is the same tree with keys and no values. Both are a B-tree in the style of Rust's
`BTreeMap` and Abseil's `btree_map`: each node holds many keys side by side, so a lookup among a million keys reads four
or five nodes, and a walk reads the entries in key order from memory. Keys need [`ops::Ord`](ops.md), which the integer
and floating types, `Str` and `String` have, and which a struct gets with one short impl; each key type's `compare` is
inlined into its copy of the search. A zero-initialized map or set is empty and allocates from `mem::heap`, or
`OrderedMap<K, V>::make(alloc)` takes a `const Allocator *` from [std::mem](mem.md); an insert returns an `Error` from
[std::error](error.md) that the caller must use. `import std::ordered;` gives these names as `ordered::name`, and passes
on `size_t` and `Error`, so `ordered::Error` and `e.failed()` need no other import.

```cove
// scores.cove
import std::io;
import std::error { Error };
import std::ordered { OrderedMap, Entry };
import std::string { Str };

int main() {
    OrderedMap<Str, int> scores = {};
    Str names[] = { "mira", "ada", "tove", "kai", "lin" };
    int points[] = { 31, 54, 12, 47, 54 };

    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        Error e = scores.put(names[i], points[i]);

        if (e.failed()) {
            io::printf("%s\n", error::message(e));
            scores.free();

            return 1;
        }
    }

    auto all = scores.iter();

    for (const Entry<Str, int> *e = all.next(); e != nullptr; e = all.next()) {
        io::printf("%.*s %d\n", (int)e.key.len, e.key.data, e.value);
    }

    // The names from "k" up to, not including, "m".
    auto range = scores.iter_from("k");

    for (const Entry<Str, int> *e = range.next(); e != nullptr && e.key.compare("m") < 0; e = range.next()) {
        io::printf("in k..m: %.*s\n", (int)e.key.len, e.key.data);
    }

    io::printf("first %.*s, last %.*s\n", (int)scores.first().key.len, scores.first().key.data,
               (int)scores.last().key.len, scores.last().key.data);
    scores.free();

    return 0;
}
```

It prints:

```console
ada 54
kai 47
lin 54
mira 31
tove 12
in k..m: kai
in k..m: lin
first ada, last tove
```

| Name | What it is |
| --- | --- |
| `OrderedMap<K, V>` | a map from `K` to `V` in key order, 24 bytes on 64-bit targets; its field is private, and a zero-initialized map is empty |
| `OrderedSet<K>` | a set of `K` in key order, the same tree with keys alone, 24 bytes; a zero-initialized set is empty |
| `Entry<K, V>` | what a map stores and its walks give: `key`, then `value`, public fields |
| `Iter<E>` | a walk in key order, a node and an index, 16 bytes; `E` is `const Entry<K, V>`, `Entry<K, V>`, `const K` or `K` |
| `size_t`, `Error` | `stddef.h`'s and [std::error](error.md)'s, passed on |

In the costs, *n* is the entries and a *node search* compares the key with a node's keys from the left by `compare`,
once each, until the first that is not less, equal or greater; a node of a `uint64_t` map holds up to 31 entries, of a
`Str` map 20, and of larger entries fewer. A lookup does a node search in each node from the root to the key, O(log n)
nodes. The methods are generic, so each module that uses them holds `static` copies (spec 8.5); the lookups, `insert`,
the walks and `first` and `last` are written `inline`, a hint.

| Method | Does | Cost | Result |
| --- | --- | --- | --- |
| `OrderedMap<K, V>::make(alloc)` | an empty map that allocates from `alloc`, or from `mem::heap` when it is null | a few stores | must use |
| `m.len()` | the entries | a read | must use |
| `m.get(k)` | the address of `k`'s value, read-only (`const V *`), or null | a node search in each node from the root to `k`, O(log n) | must use |
| `m.get_mut(k)` | the address of `k`'s value, writable (`V *`), or null; adds nothing | as `get` | must use |
| `m.insert(k)` | the address of `k`'s value and whether it was there; when it was not, adds `k` with a zero-initialized value | `get`'s cost, then a move of the leaf's later entries by one; when the leaf is full, a split of it and of each full node above, each allocating a node and moving half of one | must use |
| `m.put(k, v)` | sets `k`'s value, adding `k` when absent | `insert`'s cost and a store | must use |
| `m.remove(k)` | the stored entry and true, or a zero-initialized entry and false | `get`'s cost, a walk down to the predecessor when `k` is in an inner node, and a move of the leaf's later entries; when a node falls below its minimum, a borrow from a sibling or a merge with it, which may repeat up the tree and gives a node back | discardable |
| `m.first()` | the entry with the smallest key, read-only, or null | a walk down the left edges, O(log n) | must use |
| `m.last()` | the entry with the largest key, read-only, or null | a walk down the right edges, O(log n) | must use |
| `m.iter()` | a read-only walk over the entries in key order | as `first()` | must use |
| `m.iter_mut()` | the same walk, the entries writable: values, and keys only to free them | as `iter()` | must use |
| `m.iter_from(k)` | a read-only walk from the first entry whose key is not less than `k` | as `get` | must use |
| `m.iter_from_mut(k)` | the same walk, writable | as `get` | must use |
| `it.next()` | the next entry's address, or null after the last | in a leaf, a compare and an add; past a leaf's last entry, a step up to its parent, and after an entry of an inner node, a walk down to the leftmost leaf of the next edge | must use |
| `m.free()` | gives every node back and leaves the map empty and reusable | the allocator's `free` per node, then a few stores | |

`OrderedSet<K>` has the same methods but `get_mut` and `put`, with `contains(k)` for `get`, `insert(k)` returning
whether `k` was there and an `Error`, `remove(k)` returning the stored key, and `first()`, `last()` and the walks giving
`const K *` or `K *`.

- Pointers from `get`, `get_mut`, `insert`, `first`, `last` and a walk, and a walk itself, are valid until the next
  insert that adds a key, `remove` or `free`: those move entries inside a node and between nodes. An insert that finds
  its key moves nothing. This is shorter than a hash [Map](map.md)'s pointers live, which survive every insert that
  does not allocate, and a walk does not survive removing the entry it just returned, which a `Map`'s walk does.
- A failed insert returns `OUT_OF_MEMORY` (or the allocator's `Error`) and leaves the map as it was: it allocates every
  node its splits need before it splits.
- `insert` stores the key it is given, a copy of its bytes: when it was not there, a key that owns memory is then the
  map's. `put` keeps a key already stored and overwrites the value, so for keys or values that own memory use `insert`.
  `remove` returns the stored entry, whose key and value the caller frees if they own memory. Free them through
  `iter_mut` before `free()`.
- Each node is one block from the allocator, about 512 bytes, aligned for the entries; `free()`, a merge and a root left
  without slots give it back with its size. A map from an [`Arena`](mem.md)'s allocator keeps the nodes a removal frees
  until the arena is reset, since an arena takes back only its last block.
- A map or a set has one owner: copying the struct copies the root pointer, so only one copy may change it or be freed.
  `free()` leaves it empty and reusable, and a second `free()` does nothing. The allocator must outlive it.
- `len()`, `get`, `first`, `last`, `iter` and `iter_from` may be called on a `const` value and give read-only entries;
  their `_mut` twins, on a map that is not `const`, give writable ones ([the rules](README.md#rules-for-every-module)).
- `std::ordered` has no `import c` line, and no C file of its own: every function is generic, so the modules that use
  it hold its copies.

## Walks and ranges

A walk returns the entries in key order, each once, then null. `iter_from(k)` starts it at the first key that is not
less than `k`, C++'s `lower_bound`, so a range from `low` up to `high` is a walk from `iter_from(low)` that the caller
stops at the first key not less than `high`:

```cove
auto it = scores.iter_from("k");

for (const Entry<Str, int> *e = it.next(); e != nullptr && e.key.compare("m") < 0; e = it.next()) {
    // each name from "k" up to, not including, "m"
}
```

A walk holds a node and the index of the next entry in it. In a leaf it moves to the next index; past a node's last
entry it climbs to the parent through the node's parent link, and after an entry of an inner node it goes down to the
first entry of the leftmost leaf under the next edge. There is no reverse walk; `last()` gives the largest entry.

## Custom orders

Keys are compared with `<`, which a key type gets from its `ops::Ord`, so a custom order is a key type with an order
of its own. There is no comparator to pass: a stored function pointer would make every comparison an indirect call,
and a key type's `compare` is inlined like any other. This set orders words by length, then by their bytes:

```cove
// lengths.cove
import std::io;
import std::ops;
import std::error { Error };
import std::ordered { OrderedSet };
import std::string { Str };

/** A word ordered by its length, then by its bytes. */
struct ByLength {
    compose Str word;
}

/** Negative, 0 or positive as this word orders before, with or after `other`: the shorter first. */
impl ops::Ord for ByLength {
    int compare(const Self *other) const {
        if (self.len != other.len) {
            return self.len < other.len ? -1 : 1;
        }

        return self.word.compare(other.word);
    }
}

int main() {
    OrderedSet<ByLength> words = {};
    Str all[] = { "pear", "fig", "banana", "kiwi", "apple" };

    for (size_t i = 0; i < sizeof(all) / sizeof(all[0]); i++) {
        _, Error e = words.insert((ByLength){ all[i] });

        if (e.failed()) {
            io::printf("%s\n", error::message(e));
            words.free();

            return 1;
        }
    }

    auto it = words.iter();

    for (const ByLength *w = it.next(); w != nullptr; w = it.next()) {
        io::printf("%.*s\n", (int)w.len, w.data);
    }

    words.free();

    return 0;
}
```

It prints `fig`, `kiwi`, `pear`, `apple` and `banana`, one per line. The keys must be in a total order: a key that
compares neither less than, equal to nor greater than another, as a NaN does, may not be found again.

## Limits

- Pointers and walks do not survive an insert that adds a key or a remove (above); remove during a walk by collecting
  the keys, then removing them.
- There is no lookup of a `String` key by a `Str`, as in [std::map](map.md): a generic body cannot compare a `K` with
  another type.
- There is no reverse walk, and no `pop_first` or `pop_last`: `remove(m.last().key)` removes the largest entry.
- There is no bulk build from sorted input, no set operations and no split or join of trees.

## How it works

Every node is about 512 bytes: a head of 16 bytes (its parent's address, the entries in use, its place among its
parent's edges and whether it is a leaf), then as many slots as fit, at least 3, each a whole `Entry<K, V>` with the key
first, or a key in a set. An inner node adds one more edge than slots: `edges[i]` holds the keys before `slots[i]`.
Every node below the root holds at least `(cap - 1) / 2` of its `cap` slots, so the tree stays O(log n) deep.

| Slot | `sizeof` | Slots per node |
| --- | --- | --- |
| `Entry<uint64_t, uint64_t>` | 16 | 31 |
| `Entry<Str, uint64_t>` | 24 | 20 |
| `uint64_t`, in an `OrderedSet<uint64_t>` | 8 | 62 |
| a 160-byte slot | 160 | 3 |

An insert searches down to a leaf and puts the key at its place, moving the later slots up by one. When the leaf is
full, it first allocates a node for the leaf and for each full node above it, and one for a new root when the root is
full, then splits each from the leaf up: the middle slot goes up to the parent and the slots after it, with their edges,
to the new node on the right. A remove takes a key out of its leaf; a key in an inner node is replaced by its
predecessor, the last slot of the rightmost leaf under its left edge. A node left below that minimum takes
one from its left or right sibling through their parent's separating slot, or else merges with a sibling and that
separator, and its parent is checked in turn. A root left without slots gives way to its one edge.

A node's keys are compared from the left until the first that is not less: one mispredicted branch per node, where the
search stops. Each key is compared once, by the three-way `compare`, whose result for that first key also says whether
it is equal, so a `Str` key costs one `memcmp` per key visited and none more for the key the search stops at. In plan
`std-ordered-map`'s prototype this beat a branchless binary search and a count of the keys less than the key at
1,000,000 integer keys, took 1.06 times the count's time and 1.01 times the binary search's at 10,000, and took about
half the binary search's time on identifier keys, where each comparison is a call of `Str::compare` (2026-12-06, Ryzen 9
7900). There are no target files: a vectorized count of the keys less took 1.22 times the linear search's time on a
`uint64_t` map at `-march=x86-64-v3`, and choosing it for integer keys alone needs specialisation, which spec 8 defers.

[How std compares](../performance.md) measures `OrderedMap` against C++'s `std::map` and Abseil's `btree_map`, Rust's
`BTreeMap` and Zig's `Treap`. At 1,000,000 `uint64_t` keys, `OrderedMap` is faster than `std::map`, `BTreeMap` and
`Treap` on every work (ratios 1.26 to 27.1). Against `btree_map`, the closest, it is level or faster on every work
(ratios 0.977 to 2.66) but in one pair: a miss in the release profile with `-march=x86-64-v3`, where `btree_map` took
0.839 of its time. On identifier keys a hit takes 0.99 to 1.07 times the time of `BTreeMap`'s, level within the spread
in four of six pairs ([Limits](../performance/limits.md)).
