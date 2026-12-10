---
depends-on: [std-slices, std-const-element-access]
---

# One iteration convention, and std::text passing on its types — Implementation Plan

## Overview

std gets one way to walk a container. A container has `iter()`, a const method that returns a small *walk* value. A walk is a struct that copies the container's pointers and keeps a position. Its `next()` returns the next element's address, or null after the last. `iter_mut()` is the writable twin of `iter()`, named by the `_mut` rule of plan std-const-element-access. Every walk reads the same way at the call site:

```cove
auto it = counts.iter();

for (const Entry<Str, int> *e = it.next(); e != nullptr; e = it.next()) {
    total += e.value;
}
```

`Map` and `Set` get `iter()` and `iter_mut()` in place of today's `next(&cursor)` ([lib/std/map.cove:328](lib/std/map.cove#L328), [lib/std/set.cove:78](lib/std/set.cove#L78)). Both return `map::Iter<E>`, which walks the table a group of control bytes at a time. `Slice<T>` (plan std-slices) gets `next()`, which takes off its first element, so a slice is its own walk. `List` and `SmallList` return their slice from `iter()`. `Pool` gets no `iter()`, because a slot does not record whether it is in use. The new containers planned after this one follow the same rules (`.agents/ssot/iteration.md`, written by this plan). This is the first half of the "One iteration convention" item of ROADMAP.md, Completing tier 1 ([ROADMAP.md:62](ROADMAP.md#L62)).

The second half of the item applies the rule that a std module passes on the types its API returns ([.agents/ssot/memory.md](.agents/ssot/memory.md)). `std::text::utf8` passes on `size_t` and `Str`, `std::text::ascii` passes on `Str`, and `std::text::simdutf` passes on both, as it passes on every name of utf8's. With `Str` passed on, `Utf8`'s promoted `Str` methods work after `import std::text::utf8;` alone. Today they need `import std::string;` as well ([docs/std/text.md:63](docs/std/text.md#L63)).

**Budget: at most 105 inserted lines in `lib/std/`, at most 60 of them code** (lines that are not blank and not only a comment, closing braces included), by the formulas in Verification. About 35 lines are deleted: the two `next(&cursor)` methods. A prototype of every `lib/std` change outside `std::slice` and `std::list` came to 62 inserted lines, 39 of them code. It passed std's 197 tests and `tests/simdutf`'s 12 in a scratch copy, with std's tests changed as below. The `Slice` and list methods add about 32 lines, 15 of them code. Tests, `bench/compare` and documents are outside the budget. There is no compiler change.

---

## Decisions Made by the User (2026-12-06)

The user answered this plan's questions on 2026-12-06 ("go with the recommendations"); where a section below still asks, this section decides.

- `Pool` gets no walk.
- A `for` statement over a walk comes later; NOTES.md item 11 records it.
- **Benchmark figures:** each plan adds only its own rows to `docs/performance.md` and checks the figures it quotes against them; one full refresh of `docs/performance.md` runs at the end of the implementation stack, so no plan pastes a whole run.
- **Zig rows:** plan bench-compare-zig lands first; a plan that adds a `bench/compare` work also adds the Zig row where Zig's standard library has a counterpart, the fastest one by that plan's rule.

## Decisions Made by the User

Not open:

1. This item gets a plan (2026-12-06), in tier 1, before the containers planned after it, which must follow it.
2. std's goal is maximum performance, paying only for what you opt into; earlier std choices are not fixed, and performant results decide.
3. Naming: CamelCase types, snake_case otherwise, UPPERCASE constants.
4. A std module passes on the types its API returns (2026-11-22).
5. The plan works with the language as it is. A language addition is a separate proposal, raised as a question.

Everything else below is a plan choice, open to change.

---

## Architecture Decisions

### One convention: `iter()` gives a walk, and the walk's `next()` gives addresses, then null

Every container that can tell which of its slots hold elements has `iter()` and, where writing is allowed, `iter_mut()`. Each returns a walk by value. The walk's `next()` returns the next element's address, or null after the last. This is the pull iterator of Zig (`iterator()` with `next() ?*T`) and of Rust (`iter()` with `next()`), with null standing in for Zig's optional pointer. A pull iterator is the form that works without closures.[^survey]

| Type | `iter()` returns | `iter_mut()` returns | `next()` gives |
| --- | --- | --- | --- |
| `Map<K, V>` | `map::Iter<const Entry<K, V>>` | `map::Iter<Entry<K, V>>` | each entry, in slot order |
| `Set<K>` | `map::Iter<const K>` (passed on as `set::Iter`) | `map::Iter<K>` | each key, in slot order |
| `List<T>`, `SmallList<T, C>` | `Slice<const T>`, as `as_slice()` | `Slice<T>`, as `as_slice_mut()` | each element, in order |
| `Slice<T>` (a view) | a copy of itself | none: a view's access follows its element type | each element, taking it off the slice |
| `Pool<T>` | none (question 1) | none | — |

The precedent is std's own `Allocator` and plan std-slices' `Slice<T>`: a small struct passed by value, whose methods the C compiler inlines into the caller. No container in std iterates this way today. Map and Set walk with a cursor (`size_t at = 0; m.next(&at)`), List by index, and Pool not at all. A new pattern is needed because a `size_t` cursor cannot carry what a fast hash-table walk keeps between steps: the mask of the current group's full slots. It also cannot carry an ordered map's node and index.[^why-not-cursor]

### A walk is generic over its element type, so one type serves both constness

`map::Iter<E>` holds `E *` slots. `iter()` instantiates it with `const Entry<K, V>` and `iter_mut()` with `Entry<K, V>`, so `next()` returns `const Entry<K, V> *` or `Entry<K, V> *`. This is the device plan std-slices uses for `Slice<const T>`: type arguments keep their qualifiers (spec 8.3). A container therefore needs one walk type, not one per constness. `Set` uses the same type with `E` being `const K` or `K`.

`iter()` is const and gives read-only elements. `iter_mut()` is not const and gives writable ones. This is the rule of std-const-element-access: an owner's plain accessor is read-only, and its `_mut` twin writes. `Map::iter_mut()` and `Set::iter_mut()` give writable keys so that keys that own memory, such as `String`s, can be freed before `clear` or `free`. Changing a key while it is in the table breaks the table, as `Entry`'s doc comment already says.[^set-mut] This replaces `Map::next`, which was const and returned a writable `Entry<K, V> *`. Plan std-const-element-access recorded that as a gap and left it to this plan.

### The walk compiles to the loop a C programmer writes

Each walk is a struct of a few words, returned by an `inline` method and walked by an `inline` `next()`. At `-O2` the C compiler keeps its fields in registers. No pointer to the container is kept, so a write through an element does not make the loop reload the container's fields.

`next()` ends with `__builtin_assume(p != nullptr)` on the address it returns. That address is never null: it points to a full slot, or to an element of a slice whose `len` is not 0. The assumption lets the C compiler drop the caller's `!= nullptr` test from the loop body. Without it, a slice walk did not vectorize, and a map walk kept a test and a branch per entry. With it, the prototype's map walk compiled to Abseil's and hashbrown's loop: an outer loop that loads 16 control bytes and takes their mask, and an inner loop over the mask's bits. A slice walk compiled to the same vectorized loop as an index loop (clang 20, `-O2`, Addendum: Measurements).[^assume]

### Maps and sets walk a group at a time

`map::Iter<E>` keeps the current group's first slot and a mask of its full slots that have not been returned yet. `next()` returns the lowest marked slot and clears its mark. When the mask is empty, `next()` loads the next group. A group is 16 slots on x86-64 and 8 elsewhere. This is how Abseil's `raw_hash_set` and Rust's hashbrown iterate.

The mask comes from a new function of the leaf `std::map::group`, `match_full(g)`, the complement of `match_free` in each target file's own mark layout. The leaf's portable file and both target files get it, with the same name and signature, as the SIMD-in-std decision requires.

At 10,000 entries the prototype's walk took 0.49 ns per entry against 0.55 for today's `next(&at)`. On a table where removals had left 2,500 of 10,000 entries, it took 0.64 ns against 1.70.[^walk-speed]

### What a walk may meet: removals, inserts and growth

A walk copies the table's pointers when `iter()` is called. It is valid as long as the addresses `get` returns are: until an insert that allocates, a `reserve`, a `clear` or a `free`.

Removing the entry or key that `next()` just returned does not disturb the walk, as with today's `next(&at)`. The walk has already cleared that slot's mark, and `erase` leaves the slot's bytes. An insert, or the removal of another entry, may or may not be seen by the walk. Removing an entry that is still marked in the current group's mask makes the walk return it after its removal. The documents say so.[^stale-mask]

### `Slice` is its own walk, and the lists give their slice

`Slice<T>::next()` returns `data` and moves `data` and `len` past the first element, or returns null when `len` is 0. So `Slice<const int> s` is walked by `for (const int *x = s.next(); x != nullptr; x = s.next())`. The walk uses up `s`, a copy that is usually a parameter. `Slice<T>::iter() const` returns a copy, for code that keeps the slice. A slice has no `iter_mut()`, because a view's access follows its element type (std-slices, std-const-element-access).

`List::iter()` returns `as_slice()` and `iter_mut()` returns `as_slice_mut()`; `SmallList`'s do the same. An index loop over the slice stays available and is the form to use when the index is needed. The two methods repeat `as_slice` under the walk's name, so that changing a `List` to a `Set` or a `SmallList` keeps every walk as it was written.[^iter-alias]

### `Pool` has no `iter()`

A pool slot is a union of the item and a free-list link, so nothing records whether a slot is in use. Recording it costs every `add` and `remove`, even in programs that never walk. In a C model of the pool, a bit per slot added 0.45 ns, about 30%, to a remove and an add among 1,024 live items, and 5.5 ns, about 55%, among 1,048,576. Under the rule that you pay only for what you opt into, `Pool` keeps no iteration, and its page says so in the convention's terms. Question 1 offers the alternatives.[^pool-cost]

### Map's and Set's `next(&cursor)` are removed, with no alias

Cove is pre-release, and std keeps one way to walk. The rename of `std::vec` to `std::list` set this precedent: no alias for the old name. A call of `m.next(&at)` gets Cove's no-member error at the call.

`Table::next(at)` stays. `rehash` uses it, and the white-box test `group_of` in `map_test.cove` moves to it.

### The walk type lives in `std::map` and `std::set` passes it on

`Iter<E>` is declared in `std::map`, beside `Entry` and the shared `Table`, so a program that imports `std::map` gets `map::Iter` and its `next()`. `std::set` imports `Iter` and passes it on with its export list (`export { size_t, Error, Iter };`), following the rule that a module passes on the types its API returns. Passing a name on also makes the methods of its impl reachable (spec 3.5): the prototype walked a `Set<int>` from a file that imported only `std::set { Set }`. Making the walk is one `Table` method, `iter<E>()`, which `Map` and `Set` call, as they call `Table`'s other methods. `Table` stays exported as internal, as it is today.

### `std::text` passes on `Str` and `size_t`

| Module | Returns | Passes on today | Passes on after |
| --- | --- | --- | --- |
| `std::text::utf8` | `Utf8` (its own, composing `Str`), `uint32_t`, `size_t` (`decode`, `count`, `encode`) | `uint32_t` | `uint32_t`, `size_t`, `Str` |
| `std::text::ascii` | `bool`, `char`, `Str` (`trim`) | nothing | `Str` |
| `std::text::simdutf` | `Utf8`, `size_t`, `Error`, its own `Base64` | utf8's names, `uint16_t`, `uint32_t`, `Error` | the same, plus `Str` and `size_t` |

`Str` counts as returned by `utf8` because `Utf8` composes it. `text.bytes` is a `Str`, and the promoted `text.slice(i, j)` returns one. A module that passes on `Str` also makes `Str`'s methods reachable to its importers (spec 3.5). So `t.contains("w")` on a `Utf8`, and `.slice` on `ascii::trim`'s result, work after importing the text module alone. Today the first gives `'contains' is defined in an impl in module 'std::string', which this file does not import (spec 3.5)`.

`simdutf` passes on everything `utf8` passes on, so that `import std::text::simdutf as utf8;` still switches a program to it. A `Str` passed on is reached as `utf8::Str` or `ascii::Str`, the same type as `string::Str`. A program that imports `std::string { * }` and `std::text::ascii { * }` and writes `Str` unqualified compiled in the prototype, with no clash. `std::text::utf8::scan`, an internal leaf, already passes on `size_t` and `Str`.

### New containers follow these rules

Each later container plan applies the convention. `.agents/ssot/iteration.md` records these choices for them:

| Container | `iter()` | `iter_mut()` | Notes |
| --- | --- | --- | --- |
| binary heap | `Slice<const T>`, in heap order | none | changing an element would break the heap's order |
| ring buffer | a walk over both runs, front to back | the same, writable | `as_slices()` gives the two runs as `(Slice<T>, Slice<T>)` |
| segmented list | a walk segment by segment | the same, writable | its addresses are stable, as its elements are |
| ordered map, ordered set | a walk in key order, holding a node and an index | values writable, keys only to free them | as `Map`'s |
| bit set | a walk whose `next()` gives the next set bit's index, or `SIZE_MAX` after the last | none | its elements have no address, so `SIZE_MAX` stands in for null, as `NOT_FOUND` does in `std::string` |

---

## Public API

```cove
// lib/std/map.cove — module std::map (export line unchanged: size_t, Error)
struct Iter<E> {                   // a walk over a Map's or a Set's full slots; private fields
    E *_slots;
    const uint8_t *_ctrl;
    size_t _cap;
    size_t _base;
    uint64_t _full;
}

impl<E> Iter<E> {
    inline E *next();              // the next full slot's address, or null after the last
}

impl Table {
    inline Iter<E> iter<E>() const;    // internal to maps and sets
}

impl<K: hash::Hash + ops::Eq, V> Map<K, V> {
    inline Iter<const Entry<K, V>> iter() const;
    inline Iter<Entry<K, V>> iter_mut();
    // removed: Entry<K, V> *next(size_t *cursor) const;
}
```

```cove
// lib/std/set.cove — module std::set
import std::map { Table, NOT_FOUND, Iter };
export { size_t, Error, Iter };

impl<K: hash::Hash + ops::Eq> Set<K> {
    inline Iter<const K> iter() const;
    inline Iter<K> iter_mut();
    // removed: const K *next(size_t *cursor) const;
}
```

```cove
// lib/std/map/group/portable.cove, lib/std/map/group.x86_64.cove, lib/std/map/group.aarch64.cove
inline uint64_t match_full(Group g);    // a mask of the full slots, in the same marks as match_free
```

```cove
// lib/std/slice.cove (from plan std-slices)
impl<T> Slice<T> {
    inline Slice<T> iter() const;    // a copy
    inline T *next();                // the first element's address, which it takes off; null when empty
}

// lib/std/list.cove
impl<T> List<T> {
    Slice<const T> iter() const;     // as_slice()
    Slice<T> iter_mut();             // as_slice_mut()
}
impl<T, C> SmallList<T, C> {
    Slice<const T> iter() const;
    Slice<T> iter_mut();
}
```

```cove
// lib/std/text/utf8.cove
export { uint32_t, size_t, Str };
// lib/std/text/ascii.cove
export { Str };
// lib/std/text/simdutf.cove
export { Utf8, REPLACEMENT, decode, encode, Str, size_t, uint16_t, uint32_t, Error };
```

---

## Implementation

`map::Iter`, placed after `Entry` and before the comment `// Internal: the table that Map and std::set's Set share` ([lib/std/map.cove:30](lib/std/map.cove#L30)). This is the prototype's code:

```cove
/**
 * A walk over the full slots of a `Map` or a `Set` in slot order, from their `iter()` or `iter_mut()`; `E` is the
 * slot's type, `const` in a read-only walk. It holds a copy of the table's pointers, so it is valid as long as the
 * addresses `get` returns are.
 */
struct Iter<E> {
    E *_slots;               // the table's slots
    const uint8_t *_ctrl;    // the table's control bytes
    size_t _cap;             // the table's slots: 0, or a power of two at least group::WIDTH
    size_t _base;            // the first slot of the group being walked; one group before slot 0 at the start
    uint64_t _full;          // the full slots of that group not yet returned, marked as group::match_full marks them
}

impl<E> Iter<E> {
    /**
     * The address of the next full slot, or null after the last. Removing the entry or key just returned does not
     * disturb the walk; an insert, or removing another, may or may not be seen by it.
     */
    inline E *next() {
        while (self._full == 0) {
            self._base += group::WIDTH;    // the first time, from one group before slot 0 to slot 0

            if (self._base >= self._cap) {
                return nullptr;
            }

            self._full = group::match_full(group::load(self._ctrl + self._base));
        }

        E *slot = self._slots + self._base + group::lowest(self._full);
        self._full &= self._full - 1;    // drops the lowest mark
        __builtin_assume(slot != nullptr);    // a slot's address: the caller's test for null folds away

        return slot;
    }
}
```

A walk starts with `_base` one group before slot 0, `(size_t)0 - group::WIDTH`, and `_full` 0. So the first `next()` loads group 0. An empty table (`_cap` 0, `_ctrl` null) ends at once without reading `_ctrl`.

`Table::iter<E>`, first in `impl Table` ([lib/std/map.cove:45](lib/std/map.cove#L45)):

```cove
    /** A walk over the full slots, each an `E`, for `iter()` and `iter_mut()`. Internal to maps and sets. */
    inline Iter<E> iter<E>() const {
        return (Iter<E>){ (E *)(void *)self.slots, self.ctrl, self.cap, (size_t)0 - group::WIDTH, 0 };
    }
```

The cast through `void *` passes `-Wcast-qual`, which `tests/run.sh`'s strict flags make an error, for `E` both `const` and not. The prototype built `docs/std/map.md`'s example with those flags.

`Map`'s methods, in place of `next` and its doc comment ([lib/std/map.cove:324-340](lib/std/map.cove#L324)):

```cove
    /** A read-only walk over the entries in slot order: `next()` gives each one's address, then null. */
    inline Iter<const Entry<K, V>> iter() const { return self._table.iter<const Entry<K, V>>(); }

    /**
     * A walk over the entries in slot order that may change them: their values, and their keys only to free them
     * before `clear` or `free`, since a changed key breaks the map.
     */
    inline Iter<Entry<K, V>> iter_mut() { return self._table.iter<Entry<K, V>>(); }
```

`Set`'s, in place of `next` ([lib/std/set.cove:73-90](lib/std/set.cove#L73)):

```cove
    /** A read-only walk over the keys in slot order: `next()` gives each one's address, then null. */
    inline Iter<const K> iter() const { return self._table.iter<const K>(); }

    /** A walk over the keys in slot order that may change them, only to free them before `clear` or `free`. */
    inline Iter<K> iter_mut() { return self._table.iter<K>(); }
```

The group leaf's `match_full`, one per file, each after `match_free` with a blank line before it:

| File | Line |
| --- | --- |
| `group/portable.cove` | `inline uint64_t match_full(Group g) { return ~g._bytes & HIGH_BITS; }` |
| `group.x86_64.cove` | `inline uint64_t match_full(Group g) { return match_free(g) ^ 0xFFFF; }    // 0xFFFF: a mark for each of the 16 slots` |
| `group.aarch64.cove` | `inline uint64_t match_full(Group g) { return high_bits(vmvn_u8(g._bytes)); }` |

Each line has the doc comment `/** A mask of the full slots, the bytes with bit 7 clear. */` above it.

`Slice`'s methods, after `as_const()` in `lib/std/slice.cove`:

```cove
    /** The same elements, as a walk that leaves this slice as it is: `iter()`, as the containers have it. */
    inline Slice<T> iter() const { return *self; }

    /**
     * Takes the first element off: its address, with `data` and `len` moved past it, or null when the slice is empty.
     * A slice is its own walk: `for (T *x = s.next(); x != nullptr; x = s.next())`.
     */
    inline T *next() {
        if (self.len == 0) {
            return nullptr;
        }

        T *first = self.data;
        self.data++;
        self.len--;
        __builtin_assume(first != nullptr);    // len was not 0, so data is not null: the caller's null test folds away

        return first;
    }
```

---

## Ordered Implementation Steps

Plans std-slices, std-list-operations and std-const-element-access are implemented first. Line numbers below are `main`'s today; where those plans move a line, the step names its neighbours.

1. **`std::map::group`:** add `match_full` to `lib/std/map/group/portable.cove` (after `match_free`, line 62), `lib/std/map/group.x86_64.cove` (after line 41) and `lib/std/map/group.aarch64.cove` (after line 45), as Implementation gives. Check: `grep -c 'match_full' lib/std/map/group/portable.cove lib/std/map/group.*.cove` gives 1 for each file.
2. **`lib/std/map.cove`:** add `Iter<E>` and `Table::iter<E>` as Implementation gives. Replace `Map::next` and its doc comment with `iter()` and `iter_mut()`. In `Map::free`'s doc comment, change "through `next`" to "through `iter_mut`". In `Entry`'s doc comment (line 24), add: "`iter_mut` gives it writable, to free a key that owns memory." Check: `grep -n 'size_t \*cursor' lib/std/map.cove` gives nothing.
3. **`lib/std/set.cove`:** change line 12 to `import std::map { Table, NOT_FOUND, Iter };` and line 14 to `export { size_t, Error, Iter };`. Change the comment above it (line 13) to `// Importers get size_t, set::Error, the result of every growth, with its methods, and set::Iter, the walk iter() returns.`, wrapped at 120 columns. Replace `Set::next` with `iter()` and `iter_mut()`. In `Set::free`'s doc comment, change "through `next`" to "through `iter_mut`". Check: `grep -n 'next' lib/std/set.cove` gives only the two doc comments that mention `next()`.
4. **`lib/std/slice.cove`:** add `iter()` and `next()` after `as_const()`, as Implementation gives. Check: `grep -c '__builtin_assume' lib/std/slice.cove` gives 1.
5. **`lib/std/list.cove`:** in `impl<T> List<T>`, after `as_slice_mut()` (std-const-element-access keeps the accessors in the order `data`, `data_mut`, `as_slice`, `as_slice_mut`, `at`, `at_mut`), add:

    ```cove
        /** A read-only walk over the elements: `as_slice()`, whose `next()` gives each one's address, then null. */
        Slice<const T> iter() const { return self.as_slice(); }

        /** A walk over the elements that may change them: `as_slice_mut()`. */
        Slice<T> iter_mut() { return self.as_slice_mut(); }
    ```

    Add the same two methods, with the same doc comments, after `SmallList`'s `as_slice_mut()`. Check: `grep -c 'iter' lib/std/list.cove` gives 4.
6. **`lib/std/text/utf8.cove`:** before `import std::libc::stdint { uint32_t };` (line 8), add `import std::libc::stddef { size_t };`. Replace lines 13 and 14 with:

    ```cove
    // Importers get uint32_t, the type of a code point, size_t, the type of a length, and utf8::Str, the type Utf8
    // composes, with its methods.
    export { uint32_t, size_t, Str };
    ```

7. **`lib/std/text/ascii.cove`:** after `import std::types::vector { Vec16i8 };` (line 9), add `// Importers get ascii::Str, the type trim returns, with its methods.` and `export { Str };`.
8. **`lib/std/text/simdutf.cove`:** before line 11, add `import std::libc::stddef { size_t };`. Change line 17 to `export { Utf8, REPLACEMENT, decode, encode, Str, size_t, uint16_t, uint32_t, Error };`. Change its comment (line 16) to `// Importers get std::text::utf8's names, Str and size_t among them, the code unit types and simdutf::Error, the type of` plus `// every failure.` on the next line. Check: `grep -n '^export' lib/std/text/*.cove` shows the three lines of Public API.
9. **Size check:** the two formulas of Verification, item 1.
10. **`tests/std/source/map/group_test.cove`:** add `uint32_t full;` to `Marks` (line 82) and to its doc comment ("every slot `match_empty`, `match_free` and `match_full` mark"). In `group_marks` and `portable_marks`, add a loop over `match_full(g)` like the `match_free` loop, setting `found.full`. Initialize `Marks` as `{ 0, 0, 0, 0, true }`. In `exact`, also require `found.full == (free_slots ^ 0xFFFF)`; `BYTES` is 16 ([line 13](tests/std/source/map/group_test.cove#L13)), so `0xFFFF` marks every slot. Extend the `checkf` message with `full`. Add the `match_full` row of the portable group's fixed case to `portable_groups_match_tags_and_free_bytes` (line 45): on `mixed`, `marks(shown, portable::match_full(g))` is `"13467"`.
11. **`tests/std/source/map_test.cove`:** replace every `next(&at)` walk with a walk from `iter()`, as the prototype did. Read-only walks use `iter()` and `const Entry<…> *`. `string_keys_compare_by_bytes` (line 576) frees its keys through `owned.iter_mut()`. `test::check(m.next(&at) == nullptr)` becomes `test::check(m.iter().next() == nullptr)`. A second walk in the same test reassigns `it = m.iter();`. `group_of` (line 381) walks with `Table::next`:

    ```cove
        size_t i = m._table.next(0);

        while (((const Entry<Homed, int> *)(const void *)m._table.slots)[i].key.n != n) {
            i = m._table.next(i + 1);
        }

        return i / group::WIDTH;
    ```

    Then add the map rows of Expected Behaviour as tests: `a_walk_skips_emptied_groups` (the sparse table), `iter_mut_changes_values`, and `a_walk_of_an_empty_map_allocates_nothing` (with the counting allocator of `an_empty_map_finds_nothing`). Check: `grep -n 'next(&' tests/std/source/*.cove` gives nothing.
12. **`tests/std/source/set_test.cove`:** the same replacement in `set_iteration_visits_each_key_once` (line 201). Add `iter_mut_frees_string_keys`: a `Set<String>` of three keys of 30 bytes each, made with `String::make(&counted)` so that each key's block comes from a counting allocator. Free each key through `s.iter_mut()`, then `s.free()`, and check that the frees equal the allocations.
13. **`tests/std/source/slice_test.cove`** (created by std-slices): add `next_takes_each_element_off`, `iter_keeps_the_slice`, `next_on_an_empty_slice_is_null` (also on `{}`), and `lists_walk_their_elements` (a `List<int>`, and a `SmallList<int, Cap4>` inline and then on the heap, each walked with `iter()` and with `iter_mut()`, adding 1 to each element).
14. **Run std's tests:** in `tests/std`, `flock /tmp/claude-1000/s/900594461387/scratchpad/heavy.lock cove test`, then with `--release`. Then `tests/simdutf` the same way, with `build/simdutf/lib/pkgconfig` first on `PKG_CONFIG_PATH` when `make simdutf` has run. Expect every test to pass.
15. **Check the generated loops by hand** (Verification, item 3).
16. **`bench/compare`:** add the walk comparison, as Addendum: Walk comparison says.
17. **Documents**, as Documentation Impact lists them.
18. **Decision files**, as Documentation Impact lists them.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `lib/std/map.cove` |
| Modify | `lib/std/set.cove` |
| Modify | `lib/std/map/group/portable.cove` |
| Modify | `lib/std/map/group.x86_64.cove` |
| Modify | `lib/std/map/group.aarch64.cove` |
| Modify | `lib/std/slice.cove` |
| Modify | `lib/std/list.cove` |
| Modify | `lib/std/text/utf8.cove` |
| Modify | `lib/std/text/ascii.cove` |
| Modify | `lib/std/text/simdutf.cove` |
| Modify | `tests/std/source/map/group_test.cove` |
| Modify | `tests/std/source/map_test.cove` |
| Modify | `tests/std/source/set_test.cove` |
| Modify | `tests/std/source/slice_test.cove` |
| Modify | `bench/compare/source/map_test.cove` |
| Modify | `bench/compare/source/foreign.h` |
| Modify | `bench/compare/cxx/compare.cpp` |
| Modify | `bench/compare/rust/src/lib.rs` |
| Modify | `docs/performance.md` |
| Modify | `docs/std/README.md` |
| Modify | `docs/std/map.md` |
| Modify | `docs/std/set.md` |
| Modify | `docs/std/list.md` |
| Modify | `docs/std/slice.md` |
| Modify | `docs/std/pool.md` |
| Modify | `docs/std/text.md` |
| Modify | `docs/tour.md` |
| Modify | `docs/from-c.md` |
| Modify | `docs/rationale.md` |
| Modify | `ROADMAP.md` |
| Create | `.agents/ssot/iteration.md` |
| Modify | `.agents/ssot/README.md` |
| Modify | `.agents/ssot/maps.md` |
| Modify | `.agents/ssot/pools.md` |
| Modify | `.agents/ssot/strings.md` |
| Modify | `.agents/ssot/element-access.md` |
| Modify | `.agents/ssot/slices.md` |

---

## Expected Behaviour

Every row is checked by `cove test` in `tests/std`, except the three marked by hand, which Verification checks. `set_test.cove` imports `std::set { Set }` and not `std::map`, so its walks check that `set::Iter` passes on `next`.

| Case | Result |
| --- | --- |
| `Map<int, int> m = {}`: `m.iter().next()` | null, and the counting allocator saw no allocation |
| `m` holding keys 0 to 999: a walk from `m.iter()` | 1,000 entries, each key once, each `e.value` as stored |
| that walk, removing each `e.key` just returned | 1,000 removals, `m.len()` 0 at the end, then `m.iter().next()` is null |
| 1,000 keys inserted, then the keys not divisible by 8 removed: a walk | exactly the 125 remaining keys, though many groups hold no full slot |
| `m.iter_mut()`, adding 1 to each `e.value` | each `*m.get(k)` is one more than before |
| `const Map<int, int> *c`: `c.iter()` | compiles; `next()` returns `const Entry<int, int> *` |
| `c.iter_mut()` (by hand) | Cove's error for a method that is not const on a `const` receiver (spec 3.1) |
| `Set<int>` of 0 to 999: a walk from `s.iter()` | each key once, as `const int *` |
| `Set<String>` of three heap keys: free each through `s.iter_mut()`, then `s.free()` | the counting allocator's frees equal its allocations |
| `set_test.cove`, which imports `std::set { Set }` and not `std::map`: `auto it = s.iter(); it.next()` | compiles: `set::Iter` passes on `next` |
| `group::match_full` on random control bytes | exactly the slots whose byte is below `0x80`, on every target's group and the portable one |
| portable group on `{ EMPTY, 5, DELETED, 5, 0x7F, EMPTY, 0, 5 }` | marks `"13467"` |
| `Slice<int> s = { a, 4 }` with `a = { 1, 2, 3, 4 }`: four `s.next()` | `a`, `a + 1`, `a + 2`, `a + 3`; then `s.len` is 0 and `next()` is null |
| `Slice<int> none = {}`: `none.next()` | null; `none` stays `{}` |
| `Slice<int> w = s.iter();` then walking `w` | `s` still has `len` 4 and `data == a` |
| `List<int>` of 1, 2, 3: `v.iter()` | a `Slice<const int>` with `data == v.data()`, `len` 3 |
| the same list: `v.iter_mut()`, adding 1 through each address | `*v.at(0)` is 2 |
| `SmallList<int, Cap4>` of 3, inline, then of 6, on the heap: `iter()` | 3 then 6 elements, `data` equal to `data()` each time |
| `import std::text::utf8;` alone: `t.contains("w")` on a `Utf8 t` | compiles, as `docs/std/text.md`'s example shows |
| `ascii::trim("  x  ").slice(0, 1)` with no `import std::string` | compiles; `ascii::Str` is `string::Str` |
| the generated C of a map walk at `-O2` (by hand) | no test of the element's address against null in the loop |
| the generated C of a slice walk at `-O2` (by hand) | the same instructions as an index loop over `s.data` |

---

## Verification

1. **Size:** `git diff --numstat main -- lib/std` gives at most 105 added lines in all. `git diff -U0 main -- lib/std | grep '^+[^+]' | grep -v '^+\s*$' | grep -v '^+\s*//' | grep -v '^+\s*/\?\*' | wc -l` gives at most 60.
2. **Tests:** step 14's runs in debug and `--release`. Then `make test`, through the guard, as the user's guarded-test-runs rule says. It compiles the documents' whole-file examples under the strict flags, among them `docs/std/map.md`'s `words.cove` and `docs/std/text.md`'s `letters.cove`, and runs std's tests under UBSan and on AArch64 and RISC-V 64 under QEMU. The QEMU runs are the only check of `group.aarch64.cove`'s and the portable file's `match_full` on hardware that picks them.
3. **The generated loops, by hand:** in a scratch project outside the repository, write `uint64_t sum(const Map<uint64_t, uint64_t> *m)`, which sums the values through `m.iter()`; `void bump(Map<uint64_t, uint64_t> *m)`, which adds 1 to each value through `m.iter_mut()`; and `long sum_next(Slice<const int> s)` and `long sum_index(Slice<const int> s)`, which sum through `s.next()` and by index. Build it with `cove build --release` under the lock. Compile `build/release/c/main.c` with `clang-20 -std=c23 -O2 -DNDEBUG -S -masm=intel -I build/release/c`. Expected:
    - `main__sum` and `main__bump` each have an outer loop with `movdqu` and `pmovmskb` on the control bytes, and an inner loop with `bsf` (or `tzcnt`) and an `and` that clears the lowest mark.
    - Neither has a `test` and `je` of the element's address.
    - `main__sum_next` has the same vectorized body as `main__sum_index`.
4. **Comparisons:** `flock … make bench-compare`. Its same-answer test `walks_alike` must pass. The new `Map walk 10000` rows go into `docs/performance.md` with the rest of the run, as printed. The parity target is a ratio of 1 or more against `HashMap foldhash (Rust)` and `flat_hash_map (C++)` in both flag sets. If std is slower, report it with the run instead of adding code to the walk.
5. **Greps:** `grep -rn 'next(&at)\|next(size_t \*cursor' lib docs tests/std bench/compare/source` gives nothing. `grep -n 'None of them passes on\|needs `import std::string;`' docs/std/text.md` gives nothing.

---

## Documentation Impact

- **`docs/std/README.md`**, Rules for every module: after the Errors bullet, add:

    > Walks: a container's elements are walked with `iter()`, which gives read-only elements, or `iter_mut()`, which gives writable ones. Each returns a walk, a small value that holds what the loop needs. Its `next()` gives each element's address, then null: `auto it = m.iter(); for (const Entry<Str, int> *e = it.next(); e != nullptr; e = it.next())`. A walk is valid as long as the element addresses its container gives are. At `-O2` it compiles to the loop written by hand. `List` and `SmallList` give their `Slice`, and a `Slice` is its own walk. `Pool` has none.

- **`docs/std/map.md`:**
    - In `words.cove`'s `print_sorted`, replace `size_t at = 0;` and the `for` line with `auto it = counts.iter();` and `for (const Entry<Str, int> *e = it.next(); e != nullptr; e = it.next()) {`. The prototype built that example with the strict flags.
    - In the names table, add a row for `map::Iter<E>`: "a walk over a map's entries or a set's keys, from `iter()` or `iter_mut()`; its fields are private".
    - Replace the `m.next(&at)` row with three rows:
        - `m.iter()`: "a read-only walk over the entries in slot order"; cost "a copy of four words"; must use.
        - `m.iter_mut()`: "the same walk, the entries writable: values, and keys only to free them"; cost "as `iter()`"; must use.
        - `it.next()`: "the next entry's address, or null after the last"; cost "a mask test and a `ctz`; at each group of 16 slots on x86-64, 8 elsewhere, a load of its control bytes and a mask"; must use.
    - Change "Free its keys through `next`" (the String keys bullet) to "through `iter_mut`".
    - Change the validity bullet's "Pointers from `get`, `insert` and `next`" to "from `get`, `insert` and a walk, and a walk itself,".
    - Replace the iteration bullet with: "Iteration is in slot order: unspecified, the same for the same operations in the same build, and changed by growth. Sort the keys where output must be stable, as the example does. Removing the entry `next()` just returned does not disturb the walk. An insert or another removal may or may not be seen by it: an entry removed while its group is being walked may still be returned. An insert that allocates ends the walk's validity."
    - Replace the const bullet (as std-const-element-access leaves it) with: "`len()`, `capacity()`, `get` and `iter` may be called on a `const` map, and give read-only values and entries. `get_mut` and `iter_mut` give writable ones on a map that is not `const`."
    - In "How it works", add a sentence after the control bytes' description: "A walk loads each group's control bytes once and visits the full slots its mask marks, as Abseil's and hashbrown's iterators do."
- **`docs/std/set.md`:** replace the `s.next(&at)` row with `s.iter()` ("a read-only walk over the keys, each a `const K *`") and `s.iter_mut()` ("the same walk, the keys writable only to free them"), with the costs of the map's rows. Say in the intro that `import std::set;` passes on `size_t`, `Error` and `Iter`. Change "Pointers from `next`" to "Pointers from a walk". Change the iteration bullet to match the map's.
- **`docs/std/list.md`:** add two rows after `as_slice_mut()`'s:
    - `v.iter()`: "a read-only walk over the elements: `as_slice()`, whose `next()` gives each one's address"; cost "as `as_slice()`"; must use.
    - `v.iter_mut()`: "the same, writable: `as_slice_mut()`"; cost "as `as_slice_mut()`"; must use.

  Add `iter()` and `iter_mut()` to the validity bullet beside `as_slice()`.
- **`docs/std/slice.md`** (created by std-slices): add rows for `s.iter()` ("a copy, to walk without using up `s`"; cost "a copy of two words") and `s.next()` ("the first element's address, which it takes off: `data` and `len` move past it; null when empty"; cost "a test, an add and a subtract"). Add a bullet: "A slice is its own walk: `for (const int *x = s.next(); x != nullptr; x = s.next())` uses up `s`, so walk a copy (`s.iter()`) to keep it. At `-O2` the loop compiles to the instructions of an index loop over `s.data`, vectorized where an index loop is."
- **`docs/std/pool.md`:** replace the bullet at line 150 with: "The pool has no `iter()`, which std's containers walk by ([Rules](README.md#rules-for-every-module)). A slot does not record whether it is in use, and recording it would cost every `add` and `remove`. Keep the handles in your structure, in a `List<Handle<T>>` when you need to walk them."
- **`docs/std/text.md`:**
    - Intro (line 8): replace "None of them passes on `Str`: import `std::string` for `view` and for `Str`'s methods." with "`std::text::utf8` and `std::text::ascii` pass on `Str`, with its methods, and `std::text::simdutf` passes on whatever `utf8` passes on; import `std::string` for `view` and `String`."
    - In `letters.cove`, drop `import std::string { Str };` and write `for (utf8::Str rest = text.bytes; rest.len > 0;) {`. The prototype ran the changed example: it prints `14 bytes, 12 code points, 8 ASCII letters`.
    - Line 43: "passes on `uint32_t`, the type of a code point, and `size_t`, unqualified and as `utf8::uint32_t` and `utf8::size_t`, and `Str` as `utf8::Str`, with its methods."
    - Delete the bullet at line 63 that says a promoted `Str` method needs `import std::string;`. Keep its second sentence, about `slice` giving a `Str`, as a bullet of its own.
    - In simdutf's names table (line 113), add `simdutf::Str` and `simdutf::size_t` to the row of utf8's names.
    - Before the ascii table, add "`import std::text::ascii;` passes on `Str` as `ascii::Str`, the type `trim` returns, with its methods."
- **`docs/tour.md`:** at the end of the Maps bullet (line 481), add: "`auto it = m.iter();` walks the entries: `it.next()` gives each one's address, then null." At the end of the Containers bullet (line 476), add: "`v.iter()` walks it the same way."
- **`docs/from-c.md`:** add a C-patterns row after line 195: "khash's `for (k = kh_begin(h); k != kh_end(h); ++k) if (kh_exist(h, k))`, or glib's `GHashTableIter`" | "`auto it = m.iter(); for (const Entry<K, V> *e = it.next(); e != nullptr; e = it.next())`" | [The standard library](rationale.md#the-standard-library).
- **`docs/rationale.md`**, The standard library:
    - In Why (line 1408), add: "Every container is walked the same way. `iter()` returns a walk, a struct of a few words, and its `next()` returns each element's address, then null, as Zig's iterators return an optional pointer. A walk keeps no pointer to its container, and `next()` tells the C compiler that an address it returns is not null, so at `-O2` a map walk is Abseil's and hashbrown's loop over a group's mask, and a slice walk is an index loop, vectorized."
    - In Cost (line 1410), add: "A walk costs its copy. A map walk loads each group of control bytes once, 16 on x86-64 and 8 elsewhere. With 2,500 entries left by removals in a table of 16,384 slots, in plan std-iteration-convention's prototype, that took 0.64 ns an entry, against 1.70 for the walk a byte at a time it replaced (2026-12-06, Ryzen 9 7900)."
    - In Not chosen (after line 1412), add four bullets:
        - "A cursor passed by address (`m.next(&at)`), std's first form: a `size_t` cannot carry a group's mask, nor an ordered map's node and index."
        - "A walk that keeps a pointer to its container: a write through an element makes the loop reload the container's fields."
        - "Callbacks (`m.each(f)`), as Go's range-over-func: without closures, the loop's state would go through a `void *`."
        - "Iteration for `Pool`: a bit per slot cost every `add` and `remove` 30 to 55% in a C model (2026-12-06), for a walk that most pools never take."
- **`docs/performance.md`:** intro line 4: "map lookups, inserts and walks". The tables are replaced by the run of Verification, item 4, as printed.
- **`ROADMAP.md`:** end the item at line 62 with "Done (`plans/implemented/std-iteration-convention.md`): `iter()` and `iter_mut()` with `next()` on every container but `Pool`, and `std::text` passing on `Str` and `size_t`." In the list/map/set row (line 37), replace the clause "the map takes and hands out one key or entry at a time" (as std-slices leaves it) with "the map takes and hands out one key or entry at a time, and is walked a group of slots at a time by `iter()`".
- **`.agents/ssot/iteration.md`** (new, shaped as `pools.md`): a summary line. Decisions: the user decisions above (2026-12-06). Plan choices, "not the user's and open to change": the convention and its table; walks generic over the element type; no pointer to the container in a walk; `__builtin_assume` in `next()`; the group-at-a-time map walk with `match_full`; `next(&cursor)` removed with no alias; `Iter` in `std::map`, passed on by `std::set`; `List::iter()` repeating `as_slice()`; `Slice::next()`; no `iter()` for `Pool`; the table of rules for new containers. Known gaps: "An entry or key removed during a walk, while its group is the one being walked, may still be returned, since the walk holds that group's mask." and "`Pool` has no iteration (question 1 of plan std-iteration-convention)."
- **`.agents/ssot/README.md`:** after the Element access line that std-const-element-access adds, add "- [Iteration](iteration.md): `iter()` and `iter_mut()` return a walk whose `next()` gives addresses, then null; maps and sets walk a group at a time; lists give their `Slice`, which is its own walk; no `Pool` iteration; the rules for new containers." In the Element access line, drop "`Map::next` waits for the iteration plan".
- **`.agents/ssot/maps.md`:** in the `std-map` plan choices, change "iteration by a cursor `next(&at)`" to "iteration by `iter()` and `iter_mut()` (plan std-iteration-convention, [Iteration](iteration.md))".
- **`.agents/ssot/pools.md`:** add a Known gaps section: "No iteration: a slot does not record whether it is in use ([Iteration](iteration.md))."
- **`.agents/ssot/element-access.md`:** delete the plan choice "`Map::next` left to std-iteration-convention" and the Known gap about `Map::next`. Add to the rule's table: "`Map`, `Set`: `iter()` (`const`, read-only) and `iter_mut()`; `List`, `SmallList`: `iter()` as `as_slice()` and `iter_mut()` as `as_slice_mut()`."
- **`.agents/ssot/slices.md`:** add the plan choice "`Slice::next()` takes the first element off, so a slice is its own walk, and `iter()` returns a copy (plan std-iteration-convention)."
- **`.agents/ssot/strings.md`:** add a plan choice: "`std::text::utf8` and `std::text::ascii` pass on `Str`, `utf8` also `size_t`, and `std::text::simdutf` passes on both with utf8's other names, under the rule that a module passes on the types its API returns: a `Utf8` composes a `Str`, and `trim` returns one (plan std-iteration-convention, 2026-12-06)."

---

## Potential Challenges

- **`__builtin_assume` is wrong if a `Slice` breaks its rule**, such as `(Slice<int>){ nullptr, 3 }`. The rule that `data` is null only when `len` is 0 is std-slices'. A slice that breaks it already makes `at` read through null, so the assumption adds no new failure.
- **A walk in a debug build is a call per element.** At `-O0` the copies are not inlined. This matches `List::at`'s cost there and needs no change.
- **The implementer may be tempted to keep `next(&cursor)` for compatibility.** Do not: one convention is the point, and the list rename set the no-alias precedent.
- **Line numbers in `list.cove`, `map.cove` and the documents move with the plans this one depends on.** Each step names the neighbouring declaration or sentence. Follow those names.

---

## Questions for the User

1. **Should `Pool` be walkable?** A pool cannot tell which slots are in use. Walking it needs a record per slot, which costs every `add` and `remove`. In a C model of today's pool, a bit per slot added 30% to a remove and an add at 1,024 live items, and 55% at about a million (Addendum: Measurements). **Recommendation:** no walk now, as this plan has it. Programs keep their handles, in a `List<Handle<T>>` where they walk them. If the compiler port needs to walk a pool, a later plan can add a separate pool type that keeps a dense array of its items, which walks as a slice.
2. **A `for` statement over a walk** (a language addition, not in this plan's budget). For example, `for (const Entry<Str, int> *e in counts.iter()) { … }` would lower to `{ auto it__ = counts.iter(); for (const Entry<Str, int> *e = it__.next(); e != nullptr; e = it__.next()) { … } }`. **Recommendation:** not now. The two-line form costs one line per walk. The convention is exactly the protocol such a statement would lower to, so it can be added later without changing std. Decide after the port shows how many walks it writes.

---

## Critical Files

- [lib/std/map.cove](lib/std/map.cove): `Entry`, `Table` and its `next`, `Map::next`, which this plan replaces.
- [lib/std/set.cove](lib/std/set.cove): `Set::next`, and the import and export lines.
- [lib/std/map/group/portable.cove](lib/std/map/group/portable.cove), [group.x86_64.cove](lib/std/map/group.x86_64.cove), [group.aarch64.cove](lib/std/map/group.aarch64.cove): `match_free` and `lowest`, which `match_full` sits beside.
- [plans/std-slices.md](plans/std-slices.md): `Slice<T>`, its rule that `data` is null only when `len` is 0, and its proposal that walks of contiguous containers go through slices.
- [plans/std-const-element-access.md](plans/std-const-element-access.md): the `_mut` rule, `as_slice_mut()`, and the `Map::next` gap that this plan closes.
- [tests/std/source/map/group_test.cove](tests/std/source/map/group_test.cove): the check of every group against the portable one.
- [tests/std/source/map_test.cove](tests/std/source/map_test.cove): the walks to change and the counting allocator.
- [bench/compare/source/map_test.cove](bench/compare/source/map_test.cove): `Getter`, `compare_gets` and `gets_alike`, which the walk comparison mirrors.
- [docs/std/README.md](docs/std/README.md), Rules for every module.
- [docs/spec.md, 3.5](docs/spec.md#35-impls-across-modules) and [8.3](docs/spec.md#83-type-arguments): impls reachable through names passed on, and qualifiers kept in type arguments.

---

## Non-Goals

- **A `for` statement over walks:** question 2.
- **`Pool` iteration:** question 1.
- **`retain` and `remove_if` on lists, and `drain` on maps:** a predicate is a function pointer, which plan std-sort-with's `inline` parameters let the C compiler inline. These go in a later plan, after that one.
- **Walks in reverse, and `keys()` or `values()` walks:** no caller needs them yet. `e.key` and `e.value` serve.
- **Code points as a walk over a `Utf8`:** `utf8::decode` and `rest.slice(n, rest.len)` already walk text, as `letters.cove` shows. A walk would return values, not addresses.
- **`iter()` on `arena::Builder<T>`:** a builder is a tool for making an array; `as_slice()` reads it.
- **Other modules under the passing-on rule:** this plan checks `std::text` only, as the roadmap item asks.

---

## Addendum: Measurements

**Walks** (2026-12-06, Ryzen 9 7900, WSL2; the release build of `cove` from `main` 41b94f21 with a scratch copy of `lib/std` holding this plan's `map.cove` and group changes; clang 20, the release profile's `-O2`, LTO). A `Map<uint64_t, uint64_t>` of xorshift keys, summed through each walk 2,000 times; ns per entry, three runs:

| Table | `next(&at)` today | a byte at a time, as a walk | a group at a time (this plan) |
| --- | --- | --- | --- |
| 10,000 entries (61% of 16,384 slots) | 0.53 to 0.57 | 0.62 | 0.49 |
| 6,000 entries (73% of 8,192) | 0.47 to 0.52 | 0.53 to 0.59 | 0.48 to 0.53 |
| 2,500 of 10,000 left after removals | 1.66 to 1.90 | 1.85 to 1.87 | 0.64 |
| 1,000,000 entries (48% of 2^21) | 1.59 to 1.71 | 1.52 to 1.61 | 1.41 to 1.55 |
| 250,000 of 1,000,000 left | 6.05 to 6.26 | 6.13 to 6.19 | 4.06 to 4.28 |

Repeating one table 2,000 times trains the branch predictor on its pattern of slots. That helps the byte walk most, so a single walk of a fresh table favours the group walk more than these figures.

**Generated loops.** Without `__builtin_assume`, `sum_slice_next` compiled to a scalar loop with a `cmov`, a null test and no vector instructions, and the map walk kept `add r8, r9` / `je` per entry. With it, the slice walk's body was the index loop's (`movq`, `pcmpgtd`, `punpckldq`, `paddq`, four ints a step), and the map walk's inner loop was `shl`, `add rax, [r9 + r10 + 8]`, `test`, `jne` over the mask, with no null test.

**Pool liveness** (the same machine, clang 20 `-O2`, a C model of `Pool<T>` with 16-byte items: a removal and an add of a random live handle, 50,000,000 times):

| Live items | today's pool | with a bit per slot | added |
| --- | --- | --- | --- |
| 1,024 | 1.53 to 1.63 ns | 2.01 to 2.07 ns | about 0.45 ns, 30% |
| 1,048,576 | 10.37 to 11.38 ns | 16.18 to 16.93 ns | about 5.5 ns, 55% |

---

## Addendum: Walk comparison

`make bench-compare` gets one more work, `Map walk 10000`: a walk that sums the values of the map of 10,000 identifiers that the get comparisons build.

- **`bench/compare/source/map_test.cove`:** import `Entry` with `Map` (`import std::map { Map, Entry };`). Add a field `Loop walk;` to `Getter` after `get`, with the doc comment "its walk loop", and fill it in `GETTERS` with `cxx_map_walk`, `cxx_absl_map_walk`, `rust_map_walk_sip` and `rust_map_walk_fold`. Add `std_walk(Inputs *in, size_t n)`. It runs `n` times: `bench::keep(&std_map)`, then `uint64_t sum = 0`, a walk from `std_map.iter()` adding each `e.value`, and `bench::keep(&sum)`. After the loop it sets `in.result = sum`. Add `compare_walks(const char *label)`, the shape of `compare_gets` with `std_walk` and `GETTERS[k].walk`. Add `[[bench]] void walks_10000_entries()`: `harness::prepare(); compare_walks("Map walk 10000");`. Add `[[test]] void walks_alike()`: with `std_map` filled, `harness::run(std_walk, 1)` and each contender's walk give `KEY_COUNT * (KEY_COUNT - 1) / 2`, which is 49,995,000.
- **`bench/compare/source/foreign.h`:** declare the four walks after the four gets, in the same order.
- **`bench/compare/cxx/compare.cpp`:** add `template <class M> void walk(Inputs *in, size_t n)`, after `get`. It runs `n` times: `keep(m)`, then a sum of `kv.second` over `m->map`, then `keep(&sum)`. After the loop it stores the last sum in `in->result`. Add `cxx_map_walk` and `cxx_absl_map_walk`, each one line like `cxx_map_get`.
- **`bench/compare/rust/src/lib.rs`:** add `unsafe fn walk<S: BuildHasher>(inp: *mut Inputs, n: usize)`, the same loop over `m.map.values()` with `keep(m)` and `keep(&sum)`. Add `rust_map_walk_sip` and `rust_map_walk_fold`, each `#[no_mangle] pub unsafe extern "C"`, like `rust_map_get_sip`.

Each language's loop reads the map again in every iteration and passes it to `keep` first, so no compiler can compute the sum once. This is the harness's rule ([docs/performance.md](docs/performance.md#how-it-measures)).

---

## Notes

[^survey]: What other standard libraries do, and why the pull form fits Cove:
    - **Zig:** `map.iterator()` returns a struct, and `while (it.next()) |entry|` unwraps `?*Entry`. This is the convention here, with null as the empty optional.
    - **Rust:** `iter()`, `iter_mut()`, `into_iter()` and `drain()`, and `for x in &v` over the `Iterator` trait. The trait has an associated item type, which Cove's traits cannot express, and adaptors such as `map` and `filter` take closures.
    - **C++:** `begin()` and `end()` pairs and ranges, with range-`for`. The pair form needs two objects and a comparison between them. Ranges need templates with concepts.
    - **Go 1.23:** range-over-func. A container gives `func(yield func(K, V) bool)`, and the loop body becomes a closure. This is a push iterator: it needs closures.
    - **Odin:** built-in `for k, v in m`. A user iterator is a procedure taking a state pointer and returning `(value, index, ok)`. That is a pull iterator returning several values, which Cove allows only in a destructuring, never in a loop condition.
    - **C:** glib's `GHashTableIter` (`while (g_hash_table_iter_next(&it, &k, &v))`) and khash's index loops with `kh_exist`.

    Push iterators need closures, and Cove has none. Of the pull forms, only one that returns a single value can sit in a `for` condition. So the walk returns an address, or null.

[^why-not-cursor]: A cursor (`size_t at = 0; m.next(&at)`) keeps constness on the receiver and needs no walk type. But it reads the container's fields through its pointer at every step. In the prototype, today's `Map::next` reloaded `ctrl` from the map on every element. It can carry only one word, so a group-at-a-time walk would load and mask the group again at every step. An ordered map's cursor needs a node and an index, so its cursor type would differ from the others anyway. A position form, `for (i = m.first(); i < m.end(); i = m.after(i))`, has the same limits and adds two methods.

[^set-mut]: Today `Set::next` returns `const K *`, so freeing the keys of a `Set<String>`, which `set.md` tells callers to do "through `next`", needs a cast that `-Wcast-qual` rejects. `iter_mut()` gives `K *`. Rust's `HashSet` has no `iter_mut`, because Rust moves keys out with `drain`. Cove has no moves, so writable keys are the way to free them in place.

[^assume]: The returned address is `self._slots + i` for a full slot, or `self.data` for a non-empty slice. Neither can be null, but the C compiler cannot prove it: `_slots` is null in an empty table and `data` may be null in an empty slice. `__builtin_assume` is clang's, and Cove compiles with clang only ([.agents/ssot/c-compiler.md](.agents/ssot/c-compiler.md)). At `-O0` it does nothing. The prototype's assembly is in Addendum: Measurements.

[^walk-speed]: Addendum: Measurements has the table. A walk a group at a time reads one group per load and pays a branch per element on the mask, where a byte walk pays a byte load and a branch per slot. On a sparse table most groups are empty, so the group walk skips 16 slots with one load and one compare. At 1,000,000 entries both walks wait on memory and the gap narrows to about 10%.

[^stale-mask]: Reading the group again after every element would see removals, at the cost of a load and a mask per element, the byte walk's cost. Hashbrown's `RawIter` and Abseil's iterator hold the mask the same way. Rust forbids removal during iteration through the borrow checker, and Abseil documents that erasing other elements invalidates iterators. Removing only the entry just returned is the safe pattern, and it is the one std's tests use.

[^iter-alias]: Without `iter()` on the lists, a walk of a `List` reads `auto it = v.as_slice();` and a walk of a `Set` reads `auto it = s.iter();`. The new containers would then need a rule for which name each one uses. Two one-line methods per list buy one name everywhere. `as_slice()` stays the name for passing the elements to a function that takes a `Slice`.

[^pool-cost]: The model is `/tmp/claude-1000/s/900594461387/scratchpad/iter/poolc/pool.c` (scratch, not kept): today's `add` and `remove`, and the same with `live[id >> 6] |= bit` and `&= ~bit`. The million-item case pays an extra cache access to the bitmap at random positions. A byte per slot avoids the read-modify-write but adds a quarter to the memory of 4-byte slots. A walk that finds free slots by following the free list would need a set of the slots it found, which means allocating during a walk.

---

## Implementation Notes

- **Size:** against the start point 6eea5898 (the plans before this one are on the branch, not on `main`), `lib/std` gains 113 inserted lines, 54 of them code by Verification's formula: the code is inside its 60, and the total passes 105 by 8 lines, all doc comments and blank lines the conventions ask for (the `Entry` doc comment, which the added sentence turns into a four-line block, the `Set` export comment wrapped at 120 columns, and the blank lines between the new declarations). 42 lines are deleted.
- **Zig's walk:** the plan's file table predates plan bench-compare-zig. Under the user's decision that a plan adding a `bench/compare` work also adds Zig's row where its standard library has a counterpart, `bench/compare/zig/compare.zig` gains `zig_map_walk`, a `valueIterator()` walk over the `StringHashMap` the get comparisons build, and `GETTERS` names it.
- **Const walks:** as the branch's later plan const-type-arguments asks, `a_const_map_reads` walks a `const Map *` through `iter()`, and `lists_walk_their_elements` takes `iter()` of a `const List *` and a `const SmallList *`; std checks with no warning.
- **`.agents/ssot/element-access.md`** has no table of the rule; the iteration pairs went into a paragraph after its plan choices instead.
- **`tests/project/test_std_text.sh`** is new, beyond the file table; in the audit's first round it replaced a test file of `tests/std`: `std::test` passes on `Str` too, so a test file of `tests/std` cannot show what a text module passes on. The script runs one program that imports only `std::text::utf8` and one that imports only `std::text::ascii`, each exiting 0 only when the `Str` methods it reaches through that module answer right; without the modules' `Str` exports both fail to compile. `tests/simdutf` gains `simdutf_passes_on_utf8s_types` for `simdutf::Str` and `simdutf::size_t`. Invariant: each Expected Behaviour row about passing on is checked by a program whose only import that passes on `Str` is the module under test.
- **Read-only walks:** `cove test` cannot tell a read-only walk from a writable one, since a test that only reads compiles with either, so `tests/project/test_std_element_access.sh`, which pins the plain accessors this way, gains a write through `iter().next()` on a `const` `Map`, `Set`, `List` and `SmallList`, each the C compiler's read-only error at its Cove line, and `iter_mut()` on a `const Map *`, Cove's spec 3.1 error, which the plan had left to a check by hand. Invariant: every read-only walk has a write in that script (`as_slice()`, from plan std-const-element-access, still has none).
- **Line numbers outside the file table:** `List`'s two new methods move `at`'s assert in `lib/std/list.cove` from line 95 to 101 and `SmallList`'s from 335 to 347, so `tests/project/test_asserts.sh`, `tests/project/test_std_list.sh`, `docs/build.md`, `docs/spec.md` and `docs/std/libc.md`, which quote them, follow.
- **Parity (Verification 4):** the `Map walk 10000` rows miss the plan's target of a ratio of 1 or more against `HashMap foldhash (Rust)`: in the clang 20 columns the ratio is 0.90 to 0.97, Rust's walk taking 3 to 10% less time, in both flag sets (5,840 ns against 5,657 at default flags, 5,379 against 5,026 with `x86-64-v3`), and against `flat_hash_map (C++)` std is 1.8 to 2.0 times as fast. As the plan says, no code was added to the walk; the run is reported. A likely cause, not measured: hashbrown's `RawIter` counts the items left and stops after the last one, where `Iter` tests `_base >= _cap` at every group and scans to the table's end. The run also shows std's walk built by clang 22 with `x86-64-v3` taking about 8,100 ns against clang 20's 5,400, 50% more, so its ratios there fall to 0.62 against Rust's foldhash map and 1.34 against `flat_hash_map`, while at default flags the two compilers agree within 4%.
- **Generated loops (Verification 3), by hand:** at `-O2`, `main__sum` and `main__bump` have an outer loop of `movdqu`, `pmovmskb` and `cmp 65535` over the control bytes and an inner loop of `bsf` and `lea`/`and` over the mask, with no test of the element's address; `main__sum_next`'s vectorized body (`movq`, `pcmpgtd`, `punpckldq`, `paddq`) is `main__sum_index`'s.
