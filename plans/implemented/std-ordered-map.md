---
depends-on: [std-iteration-convention, std-const-element-access]
---

# Ordered Map and Ordered Set — Implementation Plan

## Overview

std gets `std::ordered` ([lib/std/ordered.cove](lib/std/ordered.cove), new): `OrderedMap<K, V>`, a map that keeps its keys in order, and `OrderedSet<K>` beside it. Both are one B-tree, `ordered::Tree`, in the way `Map<K, V>` and `Set<K>` share `map::Table` ([lib/std/map.cove:30](lib/std/map.cove#L30), [lib/std/set.cove:12](lib/std/set.cove#L12)). A *B-tree* is a search tree whose nodes each hold many keys in order, so a lookup visits a few nodes instead of one node per key. Keys need `ops::Ord`. The API follows `Map`'s (`get`, `get_mut`, `insert`, `put`, `remove`, `free`) and adds what order gives: `first()`, `last()`, a walk in key order from `iter()`, and a walk from a key from `iter_from(key)`, which is how a range is read. This is the "ordered map with an ordered set beside it" of ROADMAP.md's Completing tier 1 ([ROADMAP.md:65](ROADMAP.md#L65)).

The tree follows Rust's `BTreeMap` and Abseil's `btree_map`: nodes of 512 bytes, a node's keys searched from the left until the first that is not less, splits on insert and borrows or merges on remove, with a link from each node to its parent so that a walk is a node and an index. A prototype of exactly this module, in Cove, measured against C++'s `std::map`, Abseil's `absl::btree_map` and Rust's `BTreeMap` on 1,000,000 random `uint64_t` keys, was faster than each of them on every workload: a hit took 114.6 ns against 126.9, 179.9 and 375.3, a walk 2.85 ns an entry against 5.20, 12.0 and 111.0. On 100,000 identifier keys it was level with Rust and 1.6 times as fast as Abseil (Addendum: Measurements). There are no target files: a SIMD search of a node did not pay in this layout, and choosing it per key type needs specialisation, which spec 8 defers (Architecture Decisions).

The plan also adds the module's tests (`tests/std/source/ordered_test.cove`), six comparisons to `bench/compare` with the three contenders above, the reference page `docs/std/ordered.md`, and the decision file `.agents/ssot/ordered-maps.md`. There is no compiler change.

**Budget (hard): at most 450 lines of code and 760 lines in all in `lib/std/`**, all of them in the new `lib/std/ordered.cove`, counted by the formulas in Verification (code: lines neither blank nor only a comment, brace-only lines included). The prototype, with its doc comments, has 430 and 722. Tests, `bench/compare` and documents are outside the budget.

---

## Decisions Made by the User (2026-12-06)

The user answered this plan's questions on 2026-12-06 ("go with the recommendations"); where a section below still asks, this section decides.

- The names `std::ordered`, `OrderedMap` and `OrderedSet`.
- No comparator variant; a custom order is a key type with its own `ops::Ord`.
- Walks and addresses live shorter than `Map`'s, documented; no remove on the walk now.
- **Benchmark figures:** each plan adds only its own rows to `docs/performance.md` and checks the figures it quotes against them; one full refresh of `docs/performance.md` runs at the end of the implementation stack, so no plan pastes a whole run.
- **Zig rows:** plan bench-compare-zig lands first; a plan that adds a `bench/compare` work also adds the Zig row where Zig's standard library has a counterpart, the fastest one by that plan's rule.

## Decisions Made by the User

Not open:

1. This module gets a plan (2026-12-06, ROADMAP.md "Completing tier 1", New modules), with an ordered set beside the map: "If we have an ordered map, we should probably also have an ordered set".
2. The standing rule for new std modules, verbatim: "When doing new modules. We should always take a look at what's the fastest possible strategy out there, and try to hit parity or better. We compare performance against common implementations like we did when working on the simd pass. Modules should have a standard implementation as well as performance enhanced with (for example) simd instructions through arch specific files."
3. std's goal is maximum performance, paying only for what you opt into; earlier std choices are not fixed, and performant results decide. 64-bit targets only.
4. Naming: CamelCase types, snake_case otherwise, UPPERCASE constants.
5. Containers: private fields; a null `const Allocator *` means the heap, so a zero-initialized container is empty; a failed growth returns `Error`, `OUT_OF_MEMORY` leaving the container unchanged; removal returns `(T, bool)`; a std module passes on the types its API returns.
6. The sibling plans this one follows: std-iteration-convention (`iter()` and `iter_mut()` return a walk whose `next()` gives addresses, then null; for an ordered map "a walk in key order, holding a node and an index", values writable, keys only to free them) and std-const-element-access (read accessors are const and return `const` pointers, the writable twin ends in `_mut`).

Everything else below is a plan choice, open to change.

---

## Architecture Decisions

### A B-tree shared by the map and the set, as `map::Table` is shared

`std::ordered` holds one tree type, `Tree`, which is not generic. Its functions are generic over the slot type `S` (an `Entry<K, V>` for the map, a `K` for the set), and those that compare keys over `K` as well. A slot's key is at its start, so the tree reads a key as `*(const K *)(const void *)&slot`. `OrderedMap<K, V>` and `OrderedSet<K>` are a `Tree` each and call its functions with their slot type.

The precedent is `map::Table` ([lib/std/map.cove:36](lib/std/map.cove#L36)): one non-generic struct, functions generic only where they compare keys, the key first in every slot, the container a one-field wrapper. The one divergence is that `Tree`'s functions are generic over `S` where `Table`'s take the slot's size at run time. A B-tree moves slots between nodes on every insert and remove, and typed copies let the C compiler move them with fixed-size instructions.[^typed-slots]

### A B-tree, not a red-black tree, AVL tree or skip list

A red-black tree (C++'s `std::map`) or an AVL tree allocates a node per key and follows one pointer per comparison, so every step of a lookup can miss the cache. A B-tree node holds tens of keys side by side: a lookup in 1,000,000 keys visits 4 or 5 nodes, and a walk reads slots in order from memory. Measured, `std::map` took 3.3 times the prototype's time for a hit at 1,000,000 keys, 7.0 times for an insert and 39 times for a walk.[^why-btree] A skip list has the same per-key node and pointer chain as a red-black tree, and was not measured.

### Nodes of 512 bytes: a head, the slots, and in an inner node the edges

Every node starts with a `Head`: the parent's address, the slots in use (`len`), the node's index among its parent's edges (`at`) and whether it is a leaf. A leaf, `Node<S>`, is a `Head` and `Head::cap<S>()` slots. An inner node, `Inner<S>`, is a `Node<S>` and one more edge than slots: `edges[i]` holds the keys before `slots[i]`.

`Head::cap<S>()` is `(NODE_BYTES - sizeof(Head)) / sizeof(S)`, at least `MIN_SLOTS` (3), with `NODE_BYTES` 512, so a leaf is about 512 bytes:

| Slot | `sizeof(S)` | Slots per node |
| --- | --- | --- |
| `Entry<uint64_t, uint64_t>` | 16 | 31 |
| `Entry<Str, uint64_t>` | 24 | 20 |
| `uint64_t` (an `OrderedSet<uint64_t>`) | 8 | 62 |
| a 160-byte slot | 160 | 3 |

512 bytes measured best of 128, 256, 384, 512 and 1,024 on integer keys at 1,000,000 keys, and within the noise of the best on identifier keys.[^node-size] Every node below the root keeps at least `Head::min_len<S>()`, `(cap - 1) / 2`, slots, so a lookup's node visits stay logarithmic.

The parent link and `at` cost 12 bytes a node and let a walk step from a node to the next without a stack, so a walk is a node and an index, as the iteration convention's rule for this container says. The leaf flag lets every step tell a leaf from an inner node without carrying the tree's height.

### A slot holds the whole entry, key first

A map's slot is `Entry<K, V>`, the key and the value together, as in Abseil's nodes. A walk's `next()` must return one address per entry (std-iteration-convention), and an entry whose key and value sit in separate arrays, as in Rust's nodes, has no address of its own.[^layout]

### A node's keys are searched from the left until the first that is not less

`Head::search<S, K>(key)` compares `key` with each slot's key in turn and stops at the first that is not less than it, then tests that one for equality with one more `<`. One branch mispredicts per node, where it stops. Measured against a branchless binary search and against counting every key that is less (the form a SIMD compare computes), the search that stops won or tied on integer keys and won clearly on string keys, where each comparison is a call of `Str::compare`.[^search]

### No target files: a SIMD search did not pay, and needs specialisation

The module has no target files and no `#ifdef`. The rule for new modules asks for SIMD in target files where it pays. Here it did not:

| Search of a node, `-march=x86-64-v3` | Linear, stops early | Count of all keys less (vectorized) |
| --- | --- | --- |
| `OrderedMap<uint64_t, uint64_t>`, 10,000 keys, hit | 28.0 ns | 34.3 ns |
| `OrderedSet<uint64_t>`, 10,000 keys, hit | 28.9 ns | 27.7 ns |
| `OrderedMap<Str, uint64_t>`, 100,000 keys, hit | 143.3 ns | 181.1 ns |

Clang vectorized the count with AVX2 compares of four keys (`vpcmpgtq`), and it lost on maps, whose keys are 16 bytes apart, and on strings, and gained 4% on a set of integers. Choosing a SIMD search only for integer keys would need the copy to know its key type, which needs specialisation (spec 8). `std::sort` records the same gap for a vector sort of integer keys ([.agents/ssot/sorting.md](.agents/ssot/sorting.md), Known gaps).[^simd]

### Ordered by `ops::Ord` only; a custom order is a key type

Keys are compared with `<`, which a key type gets from `ops::Ord`, so each key type's comparison is inlined into its copy of the search. A custom order is a key type with its own `impl ops::Ord`, such as a struct that holds a `Str` and orders by length. There is no comparator variant.[^comparator]

### Insert: allocate every node a split needs, then split from the leaf up

`Tree::insert<S, K>` searches down from the root. A key found returns its slot and `true`. Otherwise the key goes into its leaf at the search's position, the rest of the slot zeroed, with `Head::put<S>` moving the later slots up by one. When the leaf is full, `Tree::grow<S, K>` (out of line, `[[gnu::noinline]]`, as `Table::rehash` is) first allocates one node for each full node from the leaf up and one for a new root when the root is full, then splits. Splitting node `h` moves its middle slot, `slots[cap / 2]`, up to the parent and its later slots and edges to the new node on its right; the new key goes into whichever half its position falls in. A failed allocation frees the nodes already allocated and returns the `Error`, so the tree is unchanged, as the container rule requires.[^grow]

Worked example, `cap` 3, inserting 25 into a full leaf `[10 20 30]` under a root `[40]`:

| Step | Leaf | Right node | Parent |
| --- | --- | --- | --- |
| before | `[10 20 30]` | — | `[40]` |
| split at `mid` 1: `20` goes up, `30` right | `[10]` | `[30]` | `[40]` |
| 25 is at position 2 > `mid`, so it goes right at 0 | `[10]` | `[25 30]` | `[40]` |
| `20` and the right node go into the parent at the leaf's `at`, 0 | `[10]` | `[25 30]` | `[20 40]` |

### Remove: take the predecessor, then borrow from a sibling or merge

`Tree::remove<S, K>` finds the key. A key in an inner node is replaced by its predecessor, the last slot of the rightmost leaf under its left edge, and that leaf loses its last slot; a key in a leaf is removed there. When a node below the root falls under `min_len`, `Tree::rebalance<S>` (out of line) takes a slot from the left sibling if it has more than `min_len`, else from the right sibling, each through the parent's separator; otherwise the node merges with a sibling and the separator, and the parent is checked in turn. A root left with no slots and one edge gives way to that edge. The removed slot is returned, so the caller can free a key or value that owns memory.

### A walk is a node and an index, climbing through parent links

`ordered::Iter<E>` holds the node of the next slot and that slot's index. `next()` returns the slot, then moves on: in a leaf to the next index; in an inner node down the edge after the slot to its leftmost leaf. Past a node's last slot it climbs to the parent, at the slot after the edge it came from, and at the root's end it stops for good. `E` is the slot type, `const` in a read-only walk, as `map::Iter<E>` is (std-iteration-convention). `next()` ends with `__builtin_assume(slot != nullptr)`, as `map::Iter<E>::next()` does.

The walk computes slot and edge addresses from the node's address with `offsetof(Node<E>, slots)` and `offsetof(Inner<E>, edges)`, so it reads the node's `Head` fields through a `Head *` and its slots through an `E *`, never through a struct type other than the node's own.[^offsets]

`iter_from(key)` starts a walk at the first slot whose key is not less than `key`, the C++ `lower_bound`. A range is a walk from `iter_from(low)` that the caller stops at the first key not less than `high`:

```cove
auto it = scores.iter_from("k");

for (const Entry<Str, int> *e = it.next(); e != nullptr && e.key.compare("m") < 0; e = it.next()) {
    // each name from "k" up to, not including, "m"
}
```

### What a walk and an address survive

An insert that adds a key and a remove move slots inside a node and between nodes. So the address `get`, `insert`, `first` or `last` returns, and every walk, is valid until the next insert that adds a key, `remove` or `free`. An insert that finds its key moves nothing. This is shorter-lived than `Map`'s addresses, which survive inserts that do not allocate, and the documents say so. A walk does not survive removing the entry it just returned, which `Map`'s walk does.[^no-remove-walk]

### Nodes come one at a time from the map's allocator

Each node is one block from the `Allocator` (`alloc ?? &mem::heap`), freed with its size and the alignment of `Inner<S>`, which covers the slot's alignment. A map from `arena.allocator()` takes its nodes from the arena; the arena's `free` takes back only its topmost block, so the nodes of a removal stay in the arena until it is reset, as for any arena container. `free()` gives every node back, depth first.

### Module and names: `std::ordered`, `OrderedMap`, `OrderedSet`

The module is `std::ordered` (`lib/std/ordered.cove`, `docs/std/ordered.md`), with `OrderedMap<K, V>`, `OrderedSet<K>`, `Entry<K, V>` (its own, with `map::Entry`'s fields) and the walk `Iter<E>`. The types are named for what they do, as `Map` is, not for the B-tree, and they cannot be confused with `map::Map` or `set::Set` when imported by name. Map and set are in one module because they share every internal name; `std::set` imports `std::map` anyway, so splitting them would buy nothing and double the export lines. `Head`, `Node`, `Inner`, `Tree`, `NODE_BYTES`, `MIN_SLOTS` and `MAX_HEIGHT` are exported as internal, as `map::Table` and `NOT_FOUND` are, since a copy of a generic may not use a static of its module (spec 8.1). The module passes on `size_t` and `Error`. Question 1 of the report offers the alternatives.[^names]

---

## Public API

```cove
// lib/std/ordered.cove — module std::ordered
export { size_t, Error };

struct Entry<K, V> {
    K key;
    V value;
}

struct Iter<E> {                    // private fields: a node and an index
    Head *_node;
    size_t _at;
}

impl<E> Iter<E> {
    inline E *next();               // the next slot's address in key order, or null after the last
}

struct OrderedMap<K: ops::Ord, V> {
    Tree _tree;
}

impl<K: ops::Ord, V> OrderedMap<K, V> {
    static Self make(const Allocator *alloc);
    size_t len() const;
    inline const V *get(K key) const;
    inline V *get_mut(K key);
    inline (V *, bool, Error) insert(K key);
    inline Error put(K key, V value);
    [[discardable]] (Entry<K, V>, bool) remove(K key);
    inline const Entry<K, V> *first() const;
    inline const Entry<K, V> *last() const;
    inline Iter<const Entry<K, V>> iter() const;
    inline Iter<Entry<K, V>> iter_mut();
    inline Iter<const Entry<K, V>> iter_from(K key) const;
    inline Iter<Entry<K, V>> iter_from_mut(K key);
    void free();
}

struct OrderedSet<K: ops::Ord> {
    Tree _tree;
}

impl<K: ops::Ord> OrderedSet<K> {
    static Self make(const Allocator *alloc);
    size_t len() const;
    inline bool contains(K key) const;
    inline (bool, Error) insert(K key);
    [[discardable]] (K, bool) remove(K key);
    inline const K *first() const;
    inline const K *last() const;
    inline Iter<const K> iter() const;
    inline Iter<K> iter_mut();
    inline Iter<const K> iter_from(K key) const;
    inline Iter<K> iter_from_mut(K key);
    void free();
}
```

Internal, exported because copies use them:

```cove
enum : size_t { NODE_BYTES = 512, MIN_SLOTS = 3, MAX_HEIGHT = 64 };

struct Head { Head *parent; uint16_t len; uint16_t at; bool leaf; }
struct Node<S> { Head head; S slots[/* Head::cap<S>() */]; }
struct Inner<S> { Node<S> node; Head *edges[/* Head::cap<S>() + 1 */]; }

impl Head {
    static inline size_t cap<S>();
    static inline size_t min_len<S>();
    inline S *slots<S>();
    inline Head **edges<S>();
    inline void adopt<S>(size_t from);
    inline (size_t, bool) search<S, K: ops::Ord>(const K *key);
    inline void put<S>(size_t i, const S *item, Head *edge);
}

struct Tree { Head *root; size_t len; const Allocator *alloc; }

impl Tree {
    (Head *, Error) make_node<S>(bool leaf);
    void drop<S>(Head *h);
    inline S *find<S, K: ops::Ord>(const K *key) const;
    inline Iter<E> seek<S, E, K: ops::Ord>(const K *key) const;
    inline Iter<E> iter<S, E>() const;
    inline S *last<S>() const;
    inline (S *, bool, Error) insert<S, K: ops::Ord>(const K *key);
    Error undo<S>(Head **fresh, size_t n, Error e);
    [[gnu::noinline]] (S *, Error) grow<S, K: ops::Ord>(Head *h, size_t i, const K *key);
    (S, bool) remove<S, K: ops::Ord>(const K *key);
    [[gnu::noinline]] void rebalance<S>(Head *h);
    void drop_all<S>(Head *h);
    void free<S>();
}
```

---

## Implementation

The prototype at `/tmp/claude-1000/s/900594461387/scratchpad/plan-std-ordered-map-work/variants/ordered_final.cove` (scratch, not kept) is this module as specified; its tests passed under ASan and UBSan with `NODE_BYTES` 512 and again with 40, which makes every node 3 slots deep. The parts below are the ones where an ordering or an index is easy to get wrong; they are the prototype's code.

The file's order: license header, the module comment (`// std::ordered: OrderedMap<K, V> and OrderedSet<K>, kept in key order by one B-tree, Tree, which they share; see the standard library reference, docs/std/ordered.md in the Cove repository. Keys need ops::Ord.`), the imports (`std::libc::stddef { size_t }`, `std::error { Error }`, `std::mem { Allocator }`, `std::ops`, `std::libc::stdint`, `std::libc::string`), the export line with `map.cove`'s comment above it, the enum, the comment `// Internal: the nodes and the tree that OrderedMap and OrderedSet share, exported because their copies use them (spec 8.1).`, `Head`, `Node<S>`, `Inner<S>`, `impl Head`, `Iter<E>` and its impl, `Tree` and its impl, `Entry<K, V>`, `OrderedMap<K, V>` and its impl, `OrderedSet<K>` and its impl.

The array lengths repeat `Head::cap<S>()`'s expression, since a struct member's length must be a constant expression:

```cove
struct Node<S> {
    Head head;    // first, so a Head * is a Node<S> *
    /** The slots; the first len are in use, in key order. */
    S slots[(NODE_BYTES - sizeof(Head)) / sizeof(S) < MIN_SLOTS ? MIN_SLOTS : (NODE_BYTES - sizeof(Head)) / sizeof(S)];
}
```

`Inner<S>`'s `edges` has the same expression plus 1 on both branches. `Head::slots<S>()` is `((Node<S> *)(void *)self).slots` and `Head::edges<S>()` is `((Inner<S> *)(void *)self).edges`: a `Head` is the first member of both, so the cast is C's pointer to a struct and its first member.

`adopt`, `search` and `put`:

```cove
    /** Points the edges from `from` on back at this node, each with its index. Internal to ordered maps and sets. */
    inline void adopt<S>(size_t from) {
        Head **e = self.edges<S>();

        for (size_t k = from; k <= self.len; k++) {
            e[k].parent = self;
            e[k].at = (uint16_t)k;
        }
    }

    inline (size_t, bool) search<S, K: ops::Ord>(const K *key) {
        const S *s = self.slots<S>();
        size_t i = 0;

        // K's ops::Ord; the key is first in a slot.
        while (i < self.len && *(const K *)(const void *)&s[i] < *key) {
            i++;
        }

        return i, i < self.len && !(*key < *(const K *)(const void *)&s[i]);
    }

    inline void put<S>(size_t i, const S *item, Head *edge) {
        S *s = self.slots<S>();
        memmove(&s[i + 1], &s[i], (self.len - i) * sizeof(S));
        s[i] = *item;
        self.len++;

        if (!self.leaf) {
            Head **e = self.edges<S>();
            memmove(&e[i + 2], &e[i + 1], (self.len - 1 - i) * sizeof(Head *));
            e[i + 1] = edge;
            self.adopt<S>(i + 1);
        }
    }
```

`Iter<E>::next()`:

```cove
    inline E *next() {
        Head *h = self._node;
        size_t i = self._at;

        if (h == nullptr) {
            return nullptr;
        }

        while (i >= h.len) {    // past a node's last slot, the next is its parent's slot after it
            if (h.parent == nullptr) {
                self._node = nullptr;

                return nullptr;
            }

            i = h.at;
            h = h.parent;
        }

        // Addresses from offsets, as `E` is `const S` in a read-only walk and the node a Node<S>.
        E *slot = (E *)(void *)((char *)h + offsetof(Node<E>, slots)) + i;

        if (h.leaf) {
            i++;
        } else {    // the next is the first slot of the leftmost leaf under the edge after this slot
            h = ((Head **)(void *)((char *)h + offsetof(Inner<E>, edges)))[i + 1];

            while (!h.leaf) {
                h = ((Head **)(void *)((char *)h + offsetof(Inner<E>, edges)))[0];
            }

            i = 0;
        }

        self._node = h;
        self._at = i;
        __builtin_assume(slot != nullptr);    // a slot's address: the caller's test for null folds away

        return slot;
    }
```

`Tree::seek` descends as `find` does and returns `(Iter<E>){ h, at }` at the first node where the key is found or which is a leaf; `at` may equal the leaf's `len`, and `next()` then climbs. `Tree::iter` returns the leftmost leaf and 0. Both return `(Iter<E>){}` for an empty tree. `Tree::insert` is `find`'s descent keeping the last position, then, for a leaf with room, `S item = {}; *(K *)(void *)&item = *key; h.put<S>(i, &item, nullptr); self.len++;`, else `self.grow<S, K>(h, i, key)`.

`Tree::grow`, after the allocations. `fresh` holds them leaf level first; `MAX_HEIGHT + 1` entries cover every tree, since each inner node has at least 2 edges:

```cove
        // A node for each full node from h up, of its kind, and a new root above a full root.
        for (Head *n = h;; n = n.parent) {
            Head *made, Error e = self.make_node<S>(n == nullptr || n.leaf);

            if (e.failed()) {
                return nullptr, self.undo<S>(fresh, need, e);
            }

            fresh[need] = made;
            need++;

            if (n == nullptr) {
                break;
            }

            if (n.parent == nullptr) {
                Head *top, Error e2 = self.make_node<S>(false);

                if (e2.failed()) {
                    return nullptr, self.undo<S>(fresh, need, e2);
                }

                fresh[need] = top;
                need++;

                break;
            }

            if (n.parent.len < Head::cap<S>()) {
                break;
            }
        }

        S item = {};
        *(K *)(void *)&item = *key;
        self.len++;

        if (h == nullptr) {
            self.root = fresh[0];
            self.root.put<S>(0, &item, nullptr);

            return self.root.slots<S>(), (Error){};
        }

        S *slot = nullptr;    // where the key went, in the first split
        Head *edge = nullptr;
        size_t mid = Head::cap<S>() / 2;

        for (size_t k = 0;; k++) {
            // Split h: its middle slot goes up, the slots and edges after it to a new node on its right.
            Head *right = fresh[k];
            S *s = h.slots<S>();
            S median = s[mid];
            right.len = (uint16_t)(Head::cap<S>() - mid - 1);
            memcpy(right.slots<S>(), &s[mid + 1], right.len * sizeof(S));

            if (!h.leaf) {
                memcpy(right.edges<S>(), &h.edges<S>()[mid + 1], (right.len + 1) * sizeof(Head *));
                right.adopt<S>(0);
            }

            h.len = (uint16_t)mid;
            Head *into = i <= mid ? h : right;
            size_t j = i <= mid ? i : i - mid - 1;
            into.put<S>(j, &item, edge);
            slot = slot ?? &into.slots<S>()[j];
            item = median;
            edge = right;

            if (h.parent == nullptr) {    // a new root over h and right
                Head *top = fresh[k + 1];
                top.slots<S>()[0] = item;
                top.len = 1;
                top.edges<S>()[0] = h;
                top.edges<S>()[1] = right;
                top.adopt<S>(0);
                self.root = top;

                return slot, (Error){};
            }

            i = h.at;
            h = h.parent;

            if (h.len < Head::cap<S>()) {
                h.put<S>(i, &item, edge);

                return slot, (Error){};
            }
        }
```

The key's slot is final after the first split: later splits move only slots above the leaf.

`Tree::remove`, after finding `h` and `at` (a descent that returns a zero slot and `false` when it reaches a leaf without the key):

```cove
        S *s = h.slots<S>();
        S out = s[at];

        // An inner slot takes its predecessor, the last slot of the rightmost leaf under its left edge.
        if (!h.leaf) {
            Head *leaf = h.edges<S>()[at];

            while (!leaf.leaf) {
                leaf = leaf.edges<S>()[leaf.len];
            }

            s[at] = leaf.slots<S>()[leaf.len - 1];
            h = leaf;
            at = leaf.len - 1;
            s = h.slots<S>();
        }

        memmove(&s[at], &s[at + 1], (h.len - at - 1) * sizeof(S));
        h.len--;
        self.len--;

        if (h.len < Head::min_len<S>() && h.parent != nullptr) {
            self.rebalance<S>(h);
        }

        return out, true;
```

`Tree::rebalance`:

```cove
    [[gnu::noinline]] void rebalance<S>(Head *h) {
        size_t min = Head::min_len<S>();

        while (h.parent != nullptr && h.len < min) {
            Head *p = h.parent;
            Head **pe = p.edges<S>();
            S *ps = p.slots<S>();
            size_t at = h.at;
            S *s = h.slots<S>();

            if (at > 0 && pe[at - 1].len > min) {    // the left sibling's last slot goes up, the separator down
                Head *l = pe[at - 1];
                memmove(&s[1], &s[0], h.len * sizeof(S));
                s[0] = ps[at - 1];
                ps[at - 1] = l.slots<S>()[l.len - 1];
                h.len++;

                if (!h.leaf) {
                    Head **e = h.edges<S>();
                    memmove(&e[1], &e[0], h.len * sizeof(Head *));
                    e[0] = l.edges<S>()[l.len];
                    h.adopt<S>(0);
                }

                l.len--;

                return;
            }

            if (at < p.len && pe[at + 1].len > min) {    // the right sibling's first slot goes up, the separator down
                Head *r = pe[at + 1];
                S *rs = r.slots<S>();
                s[h.len] = ps[at];
                ps[at] = rs[0];
                h.len++;
                r.len--;
                memmove(&rs[0], &rs[1], r.len * sizeof(S));

                if (!h.leaf) {
                    Head **re = r.edges<S>();
                    h.edges<S>()[h.len] = re[0];
                    h.adopt<S>(h.len);
                    memmove(&re[0], &re[1], (r.len + 1) * sizeof(Head *));
                    r.adopt<S>(0);
                }

                return;
            }

            // The left node of h and a sibling takes the separator and the right node's slots and edges.
            size_t k = at > 0 ? at - 1 : at;
            Head *l = pe[k];
            Head *r = pe[k + 1];
            S *ls = l.slots<S>();
            size_t from = l.len + 1;
            ls[l.len] = ps[k];
            memcpy(&ls[from], r.slots<S>(), r.len * sizeof(S));
            l.len = (uint16_t)(from + r.len);

            if (!l.leaf) {
                memcpy(&l.edges<S>()[from], r.edges<S>(), (r.len + 1) * sizeof(Head *));
                l.adopt<S>(from);
            }

            memmove(&ps[k], &ps[k + 1], (p.len - k - 1) * sizeof(S));
            memmove(&pe[k + 1], &pe[k + 2], (p.len - k - 1) * sizeof(Head *));
            p.len--;
            p.adopt<S>(k + 1);
            self.drop<S>(r);
            h = p;
        }

        if (h.parent == nullptr && h.len == 0 && !h.leaf) {    // the root's last slot went down
            self.root = h.edges<S>()[0];
            self.root.parent = nullptr;
            self.drop<S>(h);
        }
    }
```

The order of the right-borrow matters: `r.len--` comes before the slot `memmove`, which moves `r.len` slots, and the edge `memmove` moves `r.len + 1` edges. A merge always fits: a node under `min_len` (`min - 1` slots), a sibling with `min`, and the separator make `2 * min ≤ cap` slots.

The wrappers are one or two lines each: `OrderedMap::get` and `get_mut` call `self._tree.find<Entry<K, V>, K>(&key)` and return `&e.value` or null; `insert` calls `Tree::insert` and returns `&e.value`; `put` is `Map::put`'s body; `remove` returns `Tree::remove`'s pair; `first()` is `self.iter()` and one `next()`; `last()` is `Tree::last`; `iter()` is `self._tree.iter<Entry<K, V>, const Entry<K, V>>()`, `iter_mut()` the same with `Entry<K, V>`, and `iter_from`/`iter_from_mut` call `Tree::seek` with the same type arguments; `free()` is `self._tree.free<Entry<K, V>>()`. `OrderedSet`'s pass `K` as both the slot and the key, and `contains` is `find(...) != nullptr`.

Doc comments are as `map.cove`'s and `set.cove`'s, with these facts:

- `get`: "The address of `key`'s value, or null when it is not there; valid until the next insert that adds a key, `remove` or `free`." Each lookup's cost: "O(log n) nodes, each searched from the left to the first key not less than `key`."
- `insert`: `Map::insert`'s text, ending "O(log n), and a node allocated for each node a split adds."
- `remove`: "The caller frees the stored key and value if they own memory; addresses and walks taken before are no longer valid."
- `Iter<E>`: "valid until the next insert that adds a key, `remove` or `free`."
- `iter_mut`: "their values, and their keys only to free them before `free`, since a changed key breaks the map."
- `OrderedMap`: "A map from `K` to `V` kept in key order, a B-tree. A zero-initialized OrderedMap is empty and allocates from `mem::heap`; an OrderedMap has one owner, since a copy shares its nodes. Keys must be in a total order: a key that compares neither less, equal nor greater, as a NaN, may not be found again."

---

## Ordered Implementation Steps

Plans std-iteration-convention and std-const-element-access (and the plans they depend on) are implemented first.

1. **`lib/std/ordered.cove`** (new): write the module as Implementation and Public API give, in the order Implementation lists. Every declaration, field and enumerator gets a doc comment by the rules of `docs/std/README.md` (Rules for every module, Doc comments): `Head`'s fields and the enumerators get a trailing `//` comment, `slots` and `edges` a `/** … */` above them. Check: the counts of Verification item 1, and `grep -c 'Internal to ordered maps and sets' lib/std/ordered.cove` gives at least 20.
2. **`tests/std/source/ordered_test.cove`** (new, no license header): the tests of Expected Behaviour, named for what they check (`walks_in_key_order`, `starts_a_walk_at_a_key`, `keeps_the_tree_whole_through_a_random_model`, `leaves_the_tree_unchanged_without_memory` and so on), and two benchmarks: `gets_10000_keys`, a `bench::compare` of `OrderedMap<uint64_t, uint64_t>::get` against `Map<uint64_t, uint64_t>::get` on the same 10,000 keys, and `walks_10000_entries`. The white-box checker walks the nodes from `_tree.root` and checks, for every node, `parent` and `at` against where it was reached, `len ≤ Head::cap<S>()`, `len ≥ Head::min_len<S>()` below the root, and the same depth for every leaf. Follow `tests/std/source/map_test.cove`'s counting allocator. Check: `cd tests/std && ../../build/debug_checked/cove test --filter ordered_test` passes.
3. **`docs/std/ordered.md`** (new), **`docs/std/README.md`**, **`mkdocs.yml`**: write the page as Documentation Impact gives; add its index line after `std::set`'s (line 33) and `std/ordered.md` after `std/set.md` in `nav` (line 79). Check: `build/docs-venv/bin/mkdocs build --strict` succeeds if the venv exists (else `make docs`).
4. **`README.md`, `docs/tour.md`, `docs/rationale.md`, `docs/from-c.md`**: the edits of Documentation Impact. Check: `grep -c 'std::ordered' README.md docs/tour.md docs/rationale.md docs/from-c.md` gives at least 1, 2, 2 and 1.
5. **`bench/compare`**: add the comparisons of Verification item 4: `source/foreign.h` (two `Inputs` fields and the functions), `rust/src/lib.rs` (the same two fields at the same place, and the Rust functions), `cxx/compare.cpp`, `source/harness.cove` (the 2,000,000 keys), `source/foreign.cove` (`pkg "absl_flat_hash_map", "absl_btree"`), `source/ordered_test.cove` (new) and `run.py` (Abseil's check and flags name `absl_btree` too). Check: `cd bench/compare && ../../build/release/cove test` runs the same-answer tests after `run.py` has built `build/foreign` once.
6. **`docs/performance.md`**: run `make bench-compare` behind the guard and paste its tables whole; add the contender rows of Documentation Impact. Then set the figures that `docs/rationale.md` and `docs/std/ordered.md` quote from the new tables.
7. **`.agents/ssot/ordered-maps.md`** (new), **`.agents/ssot/README.md`**, **`.agents/ssot/maps.md`**, **`.agents/ssot/iteration.md`**, **`ROADMAP.md`**: the edits of Documentation Impact. Check: `grep -n 'ordered-maps.md' .agents/ssot/README.md` gives one line.
8. Run `make test` through the guard (the user's memory: guarded test runs). It must pass, including `tests/project/test_vscode.sh`'s check that every declaration of std has a doc comment and the doc example of `docs/std/ordered.md`.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Create | `lib/std/ordered.cove` |
| Create | `tests/std/source/ordered_test.cove` |
| Create | `docs/std/ordered.md` |
| Create | `bench/compare/source/ordered_test.cove` |
| Create | `.agents/ssot/ordered-maps.md` |
| Modify | `docs/std/README.md` |
| Modify | `mkdocs.yml` |
| Modify | `README.md` |
| Modify | `docs/tour.md` |
| Modify | `docs/rationale.md` |
| Modify | `docs/from-c.md` |
| Modify | `docs/performance.md` |
| Modify | `bench/compare/source/foreign.h` |
| Modify | `bench/compare/source/foreign.cove` |
| Modify | `bench/compare/source/harness.cove` |
| Modify | `bench/compare/cxx/compare.cpp` |
| Modify | `bench/compare/rust/src/lib.rs` |
| Modify | `bench/compare/run.py` |
| Modify | `.agents/ssot/README.md` |
| Modify | `.agents/ssot/maps.md` |
| Modify | `.agents/ssot/iteration.md` |
| Modify | `ROADMAP.md` |

---

## Expected Behaviour

All are unit-testable in `tests/std/source/ordered_test.cove` unless marked.

Empty and basic:

- A zero-initialized `OrderedMap<int, int>`: `len()` 0, `get(1)` null, `first()` and `last()` null, `iter().next()` null, `iter_from(5).next()` null, `remove(1)` gives a zero entry and `false`; `free()` twice does nothing.
- `put(2, 20)`, `put(1, 10)`, `put(3, 30)`: `get(1..3)` give 10, 20, 30; `get(4)` null; `len()` 3. `insert(2)` gives the address `get(2)` gives and `true`; `insert(4)` gives a value of 0 and `false`; `*get_mut(1) = 11` makes `get(1)` give 11.
- A walk returns null again after its last entry.

Order:

- 1,000 distinct ints put in a shuffled order walk back as 0 to 999; `first().key` is 0 and `last().key` 999.
- `Str` keys order by bytes, a prefix first: `"ab"`, `"abc"`, `"b"`.
- A key type `Desc { int v; }` whose `ops::Ord` reverses `int`'s walks 999 down to 0.

`iter_from` on the keys 0, 10, …, 990:

| `iter_from(key)` | First entry | Why |
| --- | --- | --- |
| `-5` | 0 | every key is not less |
| `15` | 20 | the first key not less than 15 |
| `20` | 20 | an equal key starts the walk |
| `990` | 990 | the last key |
| `991` | none | no key is not less |

A walk from `iter_from(100)` stopped at the first key not less than 200 visits 10 entries (100 to 190).

Removal:

- `remove(k)` returns the stored entry (its key and value) and `true`; the key is gone from `get` and from walks.
- Removing all 1,000 keys in a shuffled order leaves `len()` 0 and a walk with no entry; the same map takes 1,000 keys again.

Random model, against arrays of presence and value, 300,000 operations over 3,000 keys, inserts outnumbering removes in alternate stretches so the tree grows and shrinks: after every 997 operations `len()`, a full walk (strictly increasing keys, each present, each value right), `get` of every seventh key, and `iter_from` of a random key match the model, and the white-box checker passes. Run on `OrderedMap<int, int>` (62 slots a node) and on `OrderedSet<Wide>`, where `Wide` is a 160-byte struct ordered by an `int` in it, so nodes hold 3 slots and every split, borrow (left and right, leaf and inner), merge and root change happens. A test checks `Head::cap<Wide>()` is 3, so the model keeps its purpose if `NODE_BYTES` changes.

Memory:

- With a counting allocator failing from its k-th call, for every k from 1 to 60, keys put into an `OrderedSet<Wide>` until one insert fails: it returns `OUT_OF_MEMORY` and `false`, `len()` and a full walk are as before the call, the checker passes, and after `free()` the allocator holds no block.
- `make(&counting)` takes every node from that allocator and `free()` gives each back with the size and alignment it was allocated with.
- A map whose value is a 32-byte-aligned vector type gives values at multiples of 32, and the allocator saw an alignment of at least 32.

Walks:

- `iter_mut()` changes values that `get` then gives; `OrderedSet::iter_mut()` gives `K *`.
- A walk over 100,000 random keys of an `OrderedSet<uint64_t>` gives each once, in increasing order.

Manual, not in the test runner: the 18 lines of `make bench-compare` (Verification item 4), each with a ratio of at least 0.95.

---

## Verification

1. **Size:** `grep -v '^\s*$' lib/std/ordered.cove | grep -Ev '^\s*(//|/\*\*|\*)' | wc -l` gives at most 450, and `wc -l < lib/std/ordered.cove` at most 760. `git diff --stat main -- lib/std` lists only `lib/std/ordered.cove`.
2. **Tests:** `tests/std`'s `cove test` passes in debug, with `--release` and with `--release --cflag -UNDEBUG`, and in a copy whose `cove.project` adds `-fsanitize=address,undefined` to `[build]`'s `cflags` and `ldflags`. Then `make test` through the guard, which also runs them under UBSan and QEMU.
3. **Doc example:** `docs/std/ordered.md`'s `scores.cove` builds with `tests/run.sh`'s strict flags and prints the output the page shows; `make test` checks both. The prototype built it with `-Wcast-qual` and the rest of `STRICT_C`.
4. **Comparisons:** `bench/compare/source/ordered_test.cove` compares std with `std::map` (C++), `btree_map` (C++, `absl::btree_map`) and `BTreeMap` (Rust), each `uint64_t → uint64_t` unless named, built before the comparison and freed after, as `map_test.cove`'s `Getter`s are:

    | Work (row label) | One iteration |
    | --- | --- |
    | `OrderedMap put 1M u64` | a new map of `wide[k] → k` for every `k` below 1,000,000, then freed |
    | `OrderedMap get 1M, hit` | `get(wide[key_base + i % wide_count])`, `key_base` 0 |
    | `OrderedMap get 1M, miss` | the same with `key_base` = `wide_count` |
    | `OrderedMap walk 1M` | one walk of the whole map, summing the values |
    | `OrderedMap range 16` | `iter_from(wide[wide_count + i % wide_count])` and the next 16 entries, summing their values |
    | `OrderedMap get Str, hit` | `OrderedMap<Str, uint32_t>` of the 10,000 identifiers, as `Map get, hit` (C++ `std::string_view` keys, Rust `&[u8]`) |

    `Inputs` gains `const uint64_t *wide; size_t wide_count;` after `bytes`, in `foreign.h` and in `lib.rs`'s `Inputs` at the same place, and `harness.cove` fills `static uint64_t wide[2 * WIDE_COUNT]` (`WIDE_COUNT = 1000000`, with the comment `// the ordered maps' keys: a million, far past the caches, as the maps of a large program's tables`) with `random_bits(i)`, the first `WIDE_COUNT` in the maps and the rest not. Each row has a same-answer test, as `gets_alike` and `puts_alike` are. Run `make bench-compare`: every ratio is at least 0.95, the parity the rule asks for; the prototype's ratios against the same contenders were 1.02 to 39 (Addendum: Measurements, A). A ratio below 0.95 goes to the user with its perf counters, not tuned in this plan.
5. **Docs:** `mkdocs build --strict` succeeds (`make docs`), and every code fence of the new page names its language.
6. **Generated code:** in a release build of a program that calls `get`, `insert` and `remove` of an `OrderedMap<uint64_t, uint64_t>` in loops, `nm` shows out-of-line copies only of `grow`, `rebalance` and `drop_all`; the prototype's benchmark showed exactly these.

---

## Documentation Impact

- **`docs/std/ordered.md`** (new), shaped as `docs/std/set.md`: the intro paragraph (what the module is, B-tree in the style of Rust's `BTreeMap` and Abseil's `btree_map`, keys need [`ops::Ord`](ops.md), zero-initialized is empty or `make(alloc)`, insert returns an `Error`, `import std::ordered;` passes on `size_t` and `Error`); the example below and its output; a table of names (`OrderedMap<K, V>` and `OrderedSet<K>`, 24 bytes each; `Entry<K, V>`; `Iter<E>`, 16 bytes; `size_t`, `Error`); a table of methods with their costs; a section "Walks and ranges" with the range loop of Architecture Decisions and the validity rule; a section "Custom orders" with a key struct that composes a `Str` and orders by length; a section "Limits": addresses and walks do not survive an insert that adds a key or a remove, no lookup of a `String` key by `Str` ([std::map](map.md)'s gap), no reverse walk, keys in a total order. The example, which the prototype built with the strict flags:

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

    It prints, in a `console` block: `ada 54`, `kai 47`, `lin 54`, `mira 31`, `tove 12`, `in k..m: kai`, `in k..m: lin`, `first ada, last tove`, one per line.
- **`docs/std/README.md`**, after line 33: "- [`std::ordered`](ordered.md), ordered maps and sets: `OrderedMap<K, V>` and `OrderedSet<K>`, one B-tree, for keys with `ops::Ord`, walked in key order or from a key."
- **`mkdocs.yml`**, after line 79: `      - std/ordered.md`.
- **`README.md`** line 84: `std::set`, then `std::ordered`.
- **`docs/tour.md`**: at the end of the Maps bullet (line 481): "`std::ordered`'s `OrderedMap<K, V>` and `OrderedSet<K>` keep their keys in order, for keys with `ops::Ord`: `m.iter()` walks them in order and `m.iter_from(k)` from the first key not less than `k`. [The reference](std/ordered.md) has the details." Line 831's list: `std::set`, then `std::ordered`.
- **`docs/rationale.md`**, The standard library: in the list of line 1386, after "`std::set`, hash sets," add "`std::ordered`, ordered maps and sets,". In Why (line 1408), after the sentence on `std::set`, add: "`std::ordered` is a B-tree, as Rust's `BTreeMap` and Abseil's `btree_map` are: a node of 512 bytes holds 31 entries of a `uint64_t` map, searched from the left to the first key not less, which on string keys took half the time of a binary search, and a walk is a node and an index that climbs through parent links. At 1,000,000 keys, at default flags in [How std compares](performance.md#results), …" with the hit, walk and range figures against the three contenders from the new tables, each pair measured together. In Cost (line 1410) add: "An ordered map's lookup reads a few nodes, each scanned to the first key not less, and an insert or remove moves the later slots of one node, and of a few more when a node splits or merges." In Not chosen add:
    - "A red-black tree, C++'s `std::map`: a node and a pointer per key; at 1,000,000 keys, in plan `std-ordered-map`'s prototype, its hits took 3.3 times the B-tree's time and its walks 39 times (2026-12-06, Ryzen 9 7900)."
    - "A node's keys and values in separate arrays, as Rust's nodes keep them: a walk could not return one address per entry."
    - "A SIMD search of a node for integer keys: in the same prototype, a vectorized count of the keys less took 1.22 times the linear search's time on a `uint64_t` map and 0.96 times on a set, and choosing it per key type needs specialisation."
    - "A comparator stored in the map: every comparison would be an indirect call; a key type with its own `ops::Ord` gives any order, inlined."
- **`docs/from-c.md`**, the C-patterns table, after line 195: "| `tsearch` and `tfind`, BSD `tree.h`'s `RB_INSERT`, or a hand-written balanced tree | `OrderedMap<Str, int>` with `m.put(key, v)`, `m.get(key)` and `m.iter_from(key)`, `import std::ordered;` | [The standard library](rationale.md#the-standard-library) |".
- **`docs/performance.md`**: line 3, "map lookups and inserts" becomes "hash and ordered map lookups and inserts"; the tables are replaced by the run of step 6; in Contenders, line 150's row adds `std::map`, a new row "| `absl::btree_map` | Abseil 20220623 | header template compiled with the run's flags | no |" after line 152, and the Rust standard library row adds `BTreeMap`.
- **`.agents/ssot/ordered-maps.md`** (new, shaped as `maps.md`): summary line "`OrderedMap<K, V>` and `OrderedSet<K>` in `std::ordered` on one B-tree: 512-byte nodes, entries whole and key first, a linear search to the first key not less, parent links so a walk is a node and an index; keys bounded by `ops::Ord`, custom orders by key types; no target files." Decisions: the user's decisions of this plan's list (1 to 3, with dates). Plan choices, "not the user's and open to change (plan `std-ordered-map`, 2026-12-06)": every Architecture Decision of this plan in one sentence each, with the measured figures. Known gaps: "A SIMD search of a node for integer keys needs specialisation (spec 8); a vectorized count measured no faster in this layout ([SIMD in std](simd-in-std.md))."; "No lookup of a `String` key by a `Str`, as for `Map` ([Maps and sets](maps.md))."; "A walk does not survive a remove, and addresses do not survive an insert that adds a key or a remove."; "No reverse walk: the iteration convention has forward walks only ([Iteration](iteration.md))."
- **`.agents/ssot/README.md`**: after the Maps and sets line, "- [Ordered maps and sets](ordered-maps.md): `OrderedMap<K, V>` and `OrderedSet<K>` in `std::ordered`, one B-tree of 512-byte nodes searched linearly, parent links for walks; `ops::Ord` only; no target files."
- **`.agents/ssot/maps.md`**, Known gaps: "Iteration is in slot order only: no ordered map or set." becomes "Iteration is in slot order only; `std::ordered` keeps keys in order ([Ordered maps and sets](ordered-maps.md))."
- **`.agents/ssot/iteration.md`**: add a plan choice: "`ordered::Iter<E>` holds a node and an index and climbs through the nodes' parent links; `iter_from(key)` and `iter_from_mut(key)` start a walk at the first key not less than `key`, which is how a range is read (plan std-ordered-map)."
- **`ROADMAP.md`**: line 5's list adds "`std::ordered` (ordered maps and sets)" after `std::set`; line 65 ends with "The ordered map and set are done (`plans/implemented/std-ordered-map.md`)."; line 96, "from the planned ordered map" becomes "from `std::ordered`".

---

## Potential Challenges

- `offsetof` on a generic type inside a generic body: Cove printed it as the copy's C type in the prototype, under `-Wcast-qual` and `-pedantic-errors`; keep the `(void *)` between the casts.
- A `Head` method called on a `const Head *`: the tree only ever holds `Head *`, so no method needs `const`; keep it that way rather than casting `const` away.
- The white-box checker reads `_tree` and the internal names from the test file; that is the precedent of `map_test.cove`'s white-box tests, and a rename of an internal name breaks only the test.
- `make bench-compare` gains about three and a half minutes, mostly `std::map`'s million-key builds; keep the put row at a million keys, which the user's workload list names.
- QEMU runs of `tests/std`: the random model's 300,000 steps took 65 ms in a native debug build, so they stay well inside the time limit under emulation.

---

## Critical Files

- [lib/std/map.cove](lib/std/map.cove): the precedent: `Table` shared with the set, internal names exported, `rehash` out of line, `Map`'s API and doc comments.
- [lib/std/set.cove](lib/std/set.cove): the set over the shared table.
- `plans/std-iteration-convention.md`: `map::Iter<E>`, its `next()` and `__builtin_assume`, and the rules table.
- `plans/std-const-element-access.md`: `get`/`get_mut` and the `_mut` rule.
- [lib/std/mem.cove](lib/std/mem.cove): `Allocator`'s `allocate` and `free` with size and alignment.
- [tests/std/source/map_test.cove](tests/std/source/map_test.cove): the counting allocator, the random model and the benchmark shape.
- [bench/compare/source/map_test.cove](bench/compare/source/map_test.cove), [bench/compare/source/harness.cove](bench/compare/source/harness.cove), [bench/compare/source/foreign.h](bench/compare/source/foreign.h), [bench/compare/cxx/compare.cpp](bench/compare/cxx/compare.cpp), [bench/compare/rust/src/lib.rs](bench/compare/rust/src/lib.rs): the comparison's shape.
- [docs/std/set.md](docs/std/set.md) and [docs/std/README.md](docs/std/README.md): the page's shape and the rules every module follows.

---

## Non-Goals

- A comparator variant (`OrderedMap` with a function pointer): see the footnote on comparators; a key type with `ops::Ord` gives any order.
- Removal during a walk, `retain`, and removal of a range: collect the keys, then remove them.
- Reverse walks, `pop_first` and `pop_last`: `last()` and `remove(m.last().key)` cover the common case; the iteration convention defines forward walks only.
- `clear()`, `reserve()` and `capacity()`: a B-tree keeps no block to reuse or reserve; `free()` leaves the map empty and reusable.
- Lookup of a `String` key by a `Str`: the gap `Map` has, for the same reason (a generic body cannot compare a `K` with another type).
- An integer-key SIMD search: waits for specialisation, and measured no faster in this layout.
- Bulk building from sorted input, set operations (union, intersection) and splitting or joining trees: none is in the request, and each is an addition the API can take later.

---

## Addendum: Measurements

**How.** Ryzen 9 7900 (Zen 4), WSL2, 2026-12-06, every run pinned to one core (`taskset -c 4`) behind the shared lock. Cove at main 41b94f21, its release build, the release profile (`-O2`, LTO, clang 20.1.2), default x86-64 flags unless named; C++ `clang++-20 -std=c++20 -O2` with libstdc++ 13 and Abseil 20220623 (`absl::btree_map`, which uses a linear search for arithmetic keys with `std::less`); Rust 1.97.1, `opt-level = 3`, fat LTO, one codegen unit, `panic = "abort"`. Separate programs per language, the same keys: `splitmix64` from seed 2026, the first n in the map and the next n as misses, looked up in a permuted order (`keys[i * p % n]`, p a prime below n); identifiers as `bench/compare`'s harness makes them (2 to 11 letters and the index in base 36). Each figure is the median of 301 repetitions at 10,000 keys and 11 at 1,000,000 and at 100,000 strings, in ns per operation; the walk is per entry; `range16` is one `lower_bound` and 16 entries. The prototype is `lib/std/ordered.cove` as this plan specifies it. Runs of the same build varied by about 3% at default flags; with `-march=x86-64-v3` the million-key figures varied by up to 15% between runs. The harness is `/tmp/claude-1000/s/900594461387/scratchpad/plan-std-ordered-map-work/bench/` (`cove/`, `cpp/`, `rust/`), scratch, not kept; `bench/compare` replaces it with interleaved pairs.

**A. The prototype against the contenders, default flags.**

| Work | std `OrderedMap` | `absl::btree_map` | Rust `BTreeMap` | C++ `std::map` |
| --- | --- | --- | --- | --- |
| insert, 10,000 `u64` | 35.9 | 54.1 | 45.7 | 78.3 |
| get hit, 10,000 | 27.0 | 34.9 | 40.2 | 37.3 |
| get miss, 10,000 | 28.7 | 33.6 | 41.0 | 37.2 |
| walk, 10,000 (per entry) | 0.79 | 2.04 | 1.37 | 7.25 |
| range16, 10,000 | 49.2 | 73.5 | 70.5 | 185.3 |
| remove, 10,000 | 40.7 | 54.0 | 55.5 | 83.0 |
| insert, 1,000,000 `u64` | 96.1 | 124.8 | 130.5 | 671.3 |
| get hit, 1,000,000 | 114.6 | 126.9 | 179.9 | 375.3 |
| get miss, 1,000,000 | 123.2 | 126.4 | 180.5 | 375.3 |
| walk, 1,000,000 (per entry) | 2.85 | 5.20 | 12.0 | 111.0 |
| range16, 1,000,000 | 159.6 | 201.8 | 329.3 | 1889.5 |
| remove, 1,000,000 | 127.9 | 149.9 | 190.0 | 694.8 |
| insert, 100,000 identifiers | 142.2 | 227.9 | 145.6 | 297.9 |
| get hit, 100,000 identifiers | 136.9 | 218.1 | 144.8 | 273.8 |
| get miss, 100,000 identifiers | 157.0 | 233.1 | 163.0 | 278.9 |

For reference, std's hash `Map<uint64_t, uint64_t>` in the same program: insert 20.4, hit 1.48, miss 1.08 at 10,000; 36.7, 13.9 and 4.42 at 1,000,000. `OrderedSet<uint64_t>`: insert 35.7 and hit 28.9 at 10,000; 72.5 and 73.8 at 1,000,000.

**B. Node size**, linear search, the same program, one run each (an earlier copy of the prototype with the search kinds behind a constant):

| `NODE_BYTES` | Hit, 10,000 | Hit, 1,000,000 | Walk, 1,000,000 | range16, 1,000,000 | Identifier hit, 100,000 |
| --- | --- | --- | --- | --- | --- |
| 128 | 34.3 | 226.3 | 19.9 | 444.8 | 174.1 |
| 256 | 30.0 | 151.7 | 7.87 | 250.4 | 136.9 |
| 384 | 29.3 | 128.8 | 4.94 | 215.9 | 143.2 |
| 512 | 27.0 | 134.7 | 4.51 | 207.2 | 137.5 |
| 1024 | 29.9 | 130.4 | 2.61 | 166.8 | 168.9 |

**C. Search kind** at 256-byte nodes, default flags:

| Search | Hit, 10,000 | Hit, 1,000,000 | Identifier hit, 100,000 |
| --- | --- | --- | --- |
| linear, stops at the first not less | 30.5 | 152.7 | 139.4 |
| branchless binary | 30.1 | 166.1 | 259.7 |
| count of all keys less | 28.7 | 166.3 | 154.4 |

**D. A vectorized count against the linear search**, 512-byte nodes, `-march=x86-64-v3` (clang emitted `vpcmpgtq` for the count): the table in Architecture Decisions. At 1,000,000 keys the two were within the run-to-run spread of that flag set.

---

## Notes

[^typed-slots]: `Table` passes `size` and `align` at run time because a probe touches one slot and a rebuild copies slots one at a time with `memcpy`. A B-tree insert moves up to a node's worth of slots with `memmove`, and a split or merge copies half a node; with `S` known the copy of `s[i] = *item` is a fixed-size move and the C compiler can inline it. Generic functions over `S` cost one copy per slot type, which `Map` already pays for its `find` per key type.

[^why-btree]: Addendum A: at 1,000,000 keys `std::map` took 375.3 ns a hit against 114.6, 671.3 ns an insert against 96.1, and 111.0 ns a walked entry against 2.85. Its node holds one key and three pointers, so a million keys are a million allocations scattered through memory, and a walk follows a pointer per entry.

[^node-size]: Addendum B. Bigger nodes mean fewer levels and walks that stay in a node longer, but a longer scan per node and more slots moved per insert. 512 had the best or near-best integer figures; 1,024 walked faster and lost a quarter on identifier lookups, where every key compared is a call of `Str::compare`. Abseil's nodes target 256 bytes and Rust's hold 11 keys whatever their size; at 256 the prototype took 152 ns a hit at a million keys against 123 to 135 at 512.

[^layout]: Rust's separate key array lets its search read keys contiguously, which helps when values are large. The convention's walk returns `Entry<K, V> *` for `Map` and needs the same for `OrderedMap`, so changing `Map` to `OrderedMap` keeps every walk as written. Abseil keeps whole entries too, and the prototype's searches beat it on every row.

[^search]: Addendum C. The binary search's cost on strings comes from comparing keys in an order the processor cannot predict, each a `memcmp` call; the linear search compares neighbours and mispredicts once. A count of every key less is branchless but compares every key of the node, which costs most when a comparison is a call.

[^simd]: The count form was measured as written in Cove, with clang choosing the instructions; a hand-written Neon or SSE2 version would compare the same keys and gather them from the same 16-byte stride, which is where it lost. Contiguous keys (a set) are the only case that gained, by 4% at 10,000 keys. A layout with separate key arrays would help a SIMD search but is ruled out by the walk (footnote on layout). Research B-trees with SIMD node search, such as the static and dynamic S-trees of Sergey Slotin's "Algorithms for Modern Hardware", search 32-bit integer keys without values and, in the dynamic case, without deletion; they do not carry over to a generic container.

[^comparator]: Plan std-sort-with's `inline` function-pointer parameter makes a copy of a generic function per function passed at a call. A container cannot use it: its comparator would have to be passed to every `get`, `insert` and `remove`, and two calls passing different functions would break the order silently, which is wrong information the caller is never told. Storing the pointer in the map makes every comparison an indirect call, which that plan measured at 1.25 to 3.9 times a sort's time. Generic parameters that are functions do not exist in Cove. A key type with its own `impl ops::Ord` is monomorphized and inlined like any key, and costs a struct declaration.

[^grow]: Allocating first costs one walk up the full nodes before the split, a few pointer reads on a path the split walks anyway. Rust's `BTreeMap` aborts on allocation failure and C++'s `std::map` throws; std's container rule says a failed growth leaves the container unchanged, which allocation after a partial split could not promise. `MAX_HEIGHT` 64 bounds the levels: with every inner node holding at least 2 edges, a tree of height h has at least 2^(h-1) slots, so 64 levels exceed any `size_t` count, and `fresh` needs at most one more node than levels.

[^offsets]: For a read-only walk `E` is `const Entry<K, V>`, while the nodes are `Node<Entry<K, V>>`. Reading the nodes through `Node<const Entry<K, V>> *` would access them through a different struct type than their own, which clang's type-based alias analysis may treat as unrelated. `offsetof(Node<E>, slots)` equals `offsetof(Node<S>, slots)`, since a qualified type has the size and alignment of its unqualified one (C23 6.2.5), and an `E *` may read an `S`, a qualified version of the object's own type (C23 6.5).

[^no-remove-walk]: `Map`'s walk survives removing the entry just returned because a hash table's erase leaves every slot in place. A B-tree remove shifts the node's later slots down and may merge nodes, so the walk's node and index would point past or into a freed node. Abseil's `erase` returns the next iterator for this case; an equivalent here would be a `remove` on the walk, a later addition if callers need it.

[^names]: Considered: `std::btree` with `BTreeMap` and `BTreeSet`, as Rust names them, which names the structure rather than what it does, unlike `Map`; and two modules, `std::ordered_map` and `std::ordered_set`, mirroring `std::map` and `std::set`, which reads `ordered_map::OrderedMap` and doubles the internal exports for no gain, since generics compile only what a program uses.

---

## Implementation Notes

- **Size.** `lib/std/ordered.cove` has 432 code lines and 735 in all by Verification's formulas (budget 450 and 760),
  and `git diff --stat` against the start point lists no other file of `lib/std`.
- **License header on the test.** Step 2 says `tests/std/source/ordered_test.cove` has none; the repo's rule
  (`CLAUDE.md`) gives every file of `tests/std/source/` the three-line header, as every sibling test there has, so it
  has one.
- **`undo` takes a `Slice<Head *>`.** By the typed-arrays rule of the stack, `Tree::undo<S>` takes the fresh nodes as a
  `Slice<Head *>` rather than a pointer and a count, which costs one import and the compound literal at its call.
- **`cap` rewrapped.** `Head::cap<S>()` names the fitting count once in a local (`size_t fit = ...`) so its line stays
  within 120 columns; the array sizes of `Node` and `Inner`, constant expressions, keep the plan's form.
- **Doc comments of `slots` and `edges`** are `/** … */` lines above the fields, as step 1 says; the first draft had
  `edges`' as a trailing comment.
- **Value alignment on AArch64.** Expected Behaviour asks for values of a 32-byte-aligned vector type at multiples of
  32; clang aligns `double<4>` to 32 on x86-64 and RISC-V 64 but to 16 on AArch64, whose vectors it aligns to 16 at
  most, so the test checks multiples of `alignof(Lanes)` and an allocator alignment of at least that, as `list_test`
  checks `List<float_x8>`. `make test`'s AArch64 runs failed on the literal 32.
- **Element access test.** `tests/project/test_std_element_access.sh` also writes through `OrderedMap`'s and
  `OrderedSet`'s `get`, `first`, `last`, `iter().next()` and `iter_from(1).next()`, as the sibling plans added their
  containers; its expected line numbers move with the added lines.
- **Zig rows.** The stack's rule (`.agents/ssot/benchmarks.md`) asks for a Zig contender where Zig's standard library
  has a counterpart, which the plan predates: `std.Treap`, its one ordered structure, intrusive, its nodes allocated one
  by one with `c_allocator`. It has no lower bound, so the range starts where `getEntryFor`'s miss ends: the entry's
  node if found, else the node it would hang under if the key is less, else that node's successor.
- **`Inputs` field placement.** Verification 4 places `wide` and `wide_count` after `bytes`; the stack's later plans
  added fields after it, so they go last, after `element_count`, in `foreign.h`, `lib.rs` and `compare.zig`, and are
  filled last in `prepare`. The `WIDE_COUNT` comment is shortened to "as large programs' tables" to fit 120 columns.
- **Docs.** `docs/std/ordered.md`'s "Custom orders" example is a whole file, `lengths.cove`, which `make test` compiles;
  `docs/std/README.md`'s Walks rule gains a sentence that ordered walks go in key order and that `iter_from(k)` starts
  at the first key not less than `k`, its general rule covering how long a walk lives; `ROADMAP.md` records the module
  inline, as its siblings did.
- **Only this plan's rows** went into `docs/performance.md` (stack rule, 2026-12-06), not a pasted whole run as step 6
  says, after the `Map` rows. The run: 2026-12-08, `bench/compare/run.py` with both `cove test` calls filtered to
  `ordered_test`, both flag sets and all four builds, at commit 84bc224a with the doc comments of `slots` and `edges`
  uncommitted, comment-only edits to `lib/std/ordered.cove`; after the folds, commit c24d8ee8 holds the `lib/` and
  `bench/` trees the run measured, so the documents cite it. The filter was not committed.
- **Parity.** Met on every work at 1,000,000 `uint64_t` keys, in both flag sets and all four builds: against
  `btree_map`, the closest, 0.987 (one `-O3` miss row, within its spreads) to 2.82, and against `std::map`, `BTreeMap`
  and `Treap` 1.35 to 36.9. Missed on `OrderedMap get Str, hit` against `BTreeMap`: 0.884 to 0.944, std 94.8 to 102.2 ns
  against Rust's 86.2 to 89.9. As Verification 4 says, it goes to the user with its perf counters and was not tuned.
  From a first run of the same loops that day, over the whole identifier comparison, every contender's loop included:
  12.57 G cycles, 21.38 G instructions (1.70 per cycle), 2.02% of branches mispredicted, 851 M L1 data-cache misses;
  `__memcmp_evex_movbe` 46.25% of the cycles, `std_get_str` 17.84%, Zig's loop 12.27%, `_Rb_tree::find` 8.0%,
  `rust_ordered_get_str` 6.15%, Abseil's binary search 5.68%. A likely cause, not measured apart: the node search makes
  one more `<`, a `memcmp` call, per node for the equality test, where Rust's three-way `cmp` stops at an equal key; a
  fix needs a three-way compare that built-in keys under `ops::Ord` lack. It is a known gap in
  `.agents/ssot/ordered-maps.md` and a limit in `docs/performance.md`.
- **Put pairs.** std's put of 1M keys took 184 to 222 ms in the pairs with `std::map` and `Treap` and 96 to 105 in those
  with the two B-trees, a level set by the contender's loop interleaved with it, most likely the heap's state after a
  million small frees; not measured further, and in `docs/performance.md`'s Limits.
- **Sanitizers.** Verification 2's copy of `tests/std` with `-fsanitize=address,undefined` ran filtered to
  `ordered_test`, the only tests of the new module (18 passed); `make test` runs the whole suite under UBSan.
- **Generated code.** A release program calling `insert`, `get` and `remove` of an `OrderedMap<uint64_t, uint64_t>` in
  loops holds out-of-line copies of `grow`, `rebalance` and `drop_all` only, besides `main` and `mem::heap`'s functions
  (Verification 6).
- **Decision files beyond the Files table.** `.agents/ssot/benchmarks.md` gains this plan's comparison and
  `.agents/ssot/element-access.md` its accessors, as the ssot rule asks of every area a change touches.
- **Audit, round 1: no BLOCKING finding.** Fixed from its advisories, each a statement the documents or tests made
  wrongly: the minimum fill is `(cap - 1) / 2` slots, not half (`docs/std/ordered.md`; the invariant is `Head::min_len`,
  which the checker, `rebalance` and the ssot file already used); the prototype's linear search was 1.06 times the
  count's time at 10,000 keys, not a win or a tie (`docs/std/ordered.md`, `.agents/ssot/ordered-maps.md`); the put-pair
  limit in `docs/performance.md` states its cause as unmeasured and conditions its conclusion on it, and names the same
  level in the gets beside `Treap`; this file's README note describes the sentence added; the failure test checks that
  the walk after a failed insert gives strictly increasing keys, as many as before, and holds every key inserted
  before and not the failed one, as Expected Behaviour asks, where it counted entries only; the documents cite the
  comparison commit that stays on the branch. Skipped: `std_range` calls `next()` a 17th time before its count stops
  it, which costs std and inflates nothing; the parity miss goes to the user, with the reviewer's option of bounding
  `K` by `ops::Eq` too.
- **Audit, final round: no BLOCKING finding.** Fixed from its advisories, each a statement made wrongly or in part:
  `OrderedSet` has `OrderedMap`'s methods but `get_mut` and `put`; a root left without slots gives its node back too;
  the gets' lower level beside `Treap` is in the default table's `std` column only; the vectorized count was slower on
  maps and 4% faster on a set; the linear search was also 1.01 times the binary search's time at 10,000 keys; a test
  comment over 120 columns is shortened; and the two ssot files beyond the Files table are named above. These were
  checked by reading the diff, `mkdocs build --strict` and `ordered_test` (18 passed), with no further review round.
