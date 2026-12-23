---
depends-on: [string-comparisons]
---

# Lookup by Str in String-Keyed Maps and Sets — Implementation Plan

## Overview

Today a `Map<String, V>` is looked up only with a `String` ([docs/std/map.md:151](docs/std/map.md#L151)), and `std::ordered` says the same ([docs/std/ordered.md:188](docs/std/ordered.md#L188)). A caller holding a `Str` must allocate and copy a `String` for each lookup, then free it. This plan gives every map and set keyed by a *string type* (a type with an impl of `std::string`'s `AsStr`: `Str`, `String`, `Utf8` or a user's type) lookups that take a `Str` and make no key:

| Container | New functions |
|---|---|
| `Map<K, V>` | `get_str`, `get_str_mut`, `remove_str` |
| `Set<K>` | `contains_str`, `remove_str` |
| `OrderedMap<K, V>` | `get_str`, `get_str_mut`, `remove_str`, `iter_from_str`, `iter_from_str_mut` |
| `OrderedSet<K>` | `contains_str`, `remove_str`, `iter_from_str`, `iter_from_str_mut` |

Each lives in a second impl of its container, bounded by `AsStr`, the shape `impl<T: ops::Ord> Slice<T>` already has. A hash lookup hashes the `Str`'s bytes and compares views, which is what a `Map<Str, V>` lookup does. An ordered lookup compares views. The probe loop (`map::_Table::find`) and the node search (`ordered::_Head::search`) take their key comparison as an `inline` function parameter, so one loop serves both kinds of key. The plan changes `lib/std/map.cove`, `lib/std/set.cove`, `lib/std/ordered.cove` and the doc comment of `AsStr` in `lib/std/string.cove`. It needs **no compiler change**. It adds tests to `tests/std/source/{map,set,ordered}_test.cove`, one error test and one benchmark, and updates `docs/std/{map,set,ordered,string}.md`, the tour, `docs/rationale/maps-and-sets.md`, `ROADMAP.md`, three ssot files and `docs/api/`.

**Budget (hard), in `lib/`: at most 140 added code lines and a net of at most +105 code lines; at most 480 added lines and a net of at most +430 with doc comments and blank lines. In `src/`: none.** A changed line counts as one added and one removed, as the Verification formulas measure. About 126 added and 38 removed code lines are planned; most of the rest is the doc comments the conventions require on each new function.[^budget] If the implementation passes a limit, stop and report.

---

## Architecture Decisions

### Rules this plan changes

1. **"`_Table::find` compares a slot's key with a key of the same type by `K`'s `ops::Eq`"** ([lib/std/map.cove:208](lib/std/map.cove#L208), the compare at [:225](lib/std/map.cove#L225)). `find` becomes `find<Q>`, generic over the key looked up, with the comparison as a parameter. Its readers are six calls, each changed to pass `_same<K>`: `_Table::insert` ([map.cove:260](lib/std/map.cove#L260)), `Map::get`, `Map::get_mut` and `Map::remove` ([:482](lib/std/map.cove#L482), [:504](lib/std/map.cove#L504), [:584](lib/std/map.cove#L584)), and `Set::contains` and `Set::remove` ([lib/std/set.cove:100](lib/std/set.cove#L100), [:137](lib/std/set.cove#L137)). Nothing outside these two files calls it.
2. **"`_Head::search` orders a key against a node's keys by `K`'s `ops::Ord`"** ([lib/std/ordered.cove:164](lib/std/ordered.cove#L164)). `search`, `_Tree::find`, `_Tree::seek` and `_Tree::remove` become generic over the key looked up, `Q`, with the order as a parameter. Their readers are thirteen calls, all in `ordered.cove`: four calls of `search` (in `find`, `seek`, `insert` and `remove`), and nine calls of `find`, `seek` and `remove` in `OrderedMap` and `OrderedSet` ([:953](lib/std/ordered.cove#L953), [:971](lib/std/ordered.cove#L971), [:1040](lib/std/ordered.cove#L1040), [:1111](lib/std/ordered.cove#L1111), [:1127](lib/std/ordered.cove#L1127), [:1194](lib/std/ordered.cove#L1194), [:1232](lib/std/ordered.cove#L1232), [:1302](lib/std/ordered.cove#L1302), [:1318](lib/std/ordered.cove#L1318)). `insert` and `grow` keep `K`, since they store the key.
3. **"A `Map<String, V>` is looked up only with a `String`"** (ssot `maps.md` and `ordered-maps.md`, Known gaps). The gap goes, with its lines in `docs/std/map.md` and `docs/std/ordered.md`.
4. **`AsStr`'s contract widens.** Besides "`as_str()` is an O(1) view", a string type's `hash::Hash`, `ops::Eq` and `ops::Ord`, where it has them, must agree with its view's. `Str` and `String` already do: `String` hashes as its view ([lib/std/hash.cove:603](lib/std/hash.cove#L603)) and orders "by bytes, as `Str` does" ([lib/std/string.cove:830](lib/std/string.cove#L830)). The contract goes into `AsStr`'s doc comment.[^contract]

Tests and tools reach none of the changed internals: `tests/std` reads `m._table.slots` and `m._tree.root`, whose types do not change.

### A second impl bounded by `AsStr` holds the new functions

Each container gets one more generic impl whose parameters repeat the struct's bounds and add `AsStr`:

```cove
impl<K: hash::Hash + ops::Eq + AsStr, V> Map<K, V> { … }
```

A call on an instance whose key is no string type is the existing bound error of spec 8.7. With `Map<int, int> m`, `m.get_str("x")` gives `'int' does not satisfy the bound 'AsStr' of type parameter 'K' of 'Map::get_str' (spec 8.7)`, which the prototype printed. The precedent is `impl<T: ops::Ord> Slice<T>` ([lib/std/sort.cove:1288](lib/std/sort.cove#L1288)), which adds `sort()` and `search()` to the `Slice<T>`s whose `T` has `ops::Ord`, on a `struct Slice<T>` with no bound.[^why-impl]

### The probe and the node search take their comparison as an `inline` parameter

`_Table::find<Q>` takes `inline bool (*same)(const Q *, const void *)`, called with the key and each tag-matched slot. `_Head::search<S, Q>` takes `inline int (*compare)(const Q *, const void *)`, called with the key and each slot. Each container passes one of four small generic functions:

| Function | Passed by | Compares |
|---|---|---|
| `map::_same<K: ops::Eq>(const K *key, const void *slot)` | `get`, `get_mut`, `remove`, `insert`, `contains` | `*(const K *)slot == *key` |
| `map::_same_view<K: AsStr>(const Str *key, const void *slot)` | the `_str` functions of `Map` and `Set` | `((const K *)slot).as_str() == *key` |
| `ordered::_order<K: ops::Ord>(const K *key, const void *slot)` | the existing functions of `OrderedMap` and `OrderedSet`, and `_Tree::insert` | `key.compare((const K *)slot)` |
| `ordered::_order_view<K: AsStr>(const Str *key, const void *slot)` | the `_str` functions of `OrderedMap` and `OrderedSet` | `key.compare(((const K *)slot).as_str())` |

An `inline` parameter gives each function passed its own copy of the callee (ssot `generics.md`), so each comparison is a direct, inlinable call, as `K`'s `==` is today. The precedent is `std::sort`: `sort` is `sort_with` over `less<T>` ([lib/std/sort.cove:585](lib/std/sort.cove#L585), [:608](lib/std/sort.cove#L608)), and `std::heap`'s steps take `inline int (*compare)(…)` ([lib/std/heap.cove:62](lib/std/heap.cove#L62)).[^why-parameter]

The four functions start with `_` and are not `static`, since the copies in other modules call them and `std::set` calls `map::_same` and `map::_same_view` (ssot `std-internal-names.md`).

### A lookup by view hashes the `Str` with seed 0

`Map::get_str` and `Set::contains_str` hash with `key.hash(0)`, `Str`'s `hash::Hash`, as `get` hashes a `K` with `key.hash(0)`. For `String` keys the two hashes agree, because `String` hashes as `self.as_str().hash(seed)`. For any string type they agree by `AsStr`'s contract (rule 4 above).

### `remove`'s tail becomes `_take`, shared with `remove_str`

`Map::remove` and `Set::remove` each end in the same few lines after `find`: a zero result for a key not there, else `erase` and the slot's bytes. Those lines move into an `inline` method `_take(size_t i)` in each container's first impl, and both `remove` and `remove_str` end in `return self._take(i);`. The `get` and `get_mut` tails, one test and one address each, are written again in `get_str` and `get_str_mut`, as `get` and `get_mut` already each write them.[^tails]

### Names

The new functions take their existing twin's name with `_str` after the verb, and `_mut` last, as the element-access rule puts it (ssot `element-access.md`): `get_str`, `get_str_mut`, `contains_str`, `remove_str`, `iter_from_str`, `iter_from_str_mut`. Each takes `Str key`, so a literal converts by spec 7.7, and a `String` or `Utf8` query is written `s.as_str()`.

### `std::libc::string` is imported `as cstring` where `std::string` comes in

`map.cove` and `ordered.cove` import `std::libc::string`, which binds `string`. Importing `std::string { Str, AsStr }` binds `string` too, which is an error. Both files change the line to `import std::libc::string as cstring;`, with the comment fmt.cove uses ([lib/std/fmt.cove:61](lib/std/fmt.cove#L61); also `io.cove:38`, `text/ascii.cove:23`). No call names `string::`, so nothing else changes.

---

## Public API

`lib/std/map.cove`, after the existing `impl<K: hash::Hash + ops::Eq, V> Map<K, V>`:

```cove
// Lookups by a `Str` in a map keyed by a string type, which hash and compare views and make no key.
impl<K: hash::Hash + ops::Eq + AsStr, V> Map<K, V> {
    inline const V *get_str(Str key) const;
    inline V *get_str_mut(Str key);
    [[discardable]] (Entry<K, V>, bool) remove_str(Str key);
}
```

`lib/std/set.cove`:

```cove
impl<K: hash::Hash + ops::Eq + AsStr> Set<K> {
    inline bool contains_str(Str key) const;
    [[discardable]] (K, bool) remove_str(Str key);
}
```

`lib/std/ordered.cove`:

```cove
impl<K: ops::Ord + AsStr, V> OrderedMap<K, V> {
    inline const V *get_str(Str key) const;
    inline V *get_str_mut(Str key);
    [[discardable]] (Entry<K, V>, bool) remove_str(Str key);
    inline Iter<const Entry<K, V>> iter_from_str(Str key) const;
    inline Iter<Entry<K, V>> iter_from_str_mut(Str key);
}

impl<K: ops::Ord + AsStr> OrderedSet<K> {
    inline bool contains_str(Str key) const;
    [[discardable]] (K, bool) remove_str(Str key);
    inline Iter<const K> iter_from_str(Str key) const;
    inline Iter<K> iter_from_str_mut(Str key);
}
```

Each has the qualifiers, `inline` and `[[discardable]]` of its twin.

Internal, changed signatures:

```cove
// map.cove, impl _Table
inline size_t find<Q>(const Q *key, uint64_t hash, size_t size, inline bool (*same)(const Q *, const void *)) const;

// map.cove, file scope
inline bool _same<K: ops::Eq>(const K *key, const void *slot);
inline bool _same_view<K: AsStr>(const Str *key, const void *slot);

// map.cove, impl<K: hash::Hash + ops::Eq, V> Map<K, V>; set.cove the same with (K, bool)
inline (Entry<K, V>, bool) _take(size_t i);

// ordered.cove, impl _Head
inline (size_t, bool) search<S, Q>(const Q *key, inline int (*compare)(const Q *, const void *));

// ordered.cove, impl _Tree
inline S *find<S, Q>(const Q *key, inline int (*compare)(const Q *, const void *)) const;
inline Iter<E> seek<S, E, Q>(const Q *key, inline int (*compare)(const Q *, const void *)) const;
(S, bool) remove<S, Q>(const Q *key, inline int (*compare)(const Q *, const void *));

// ordered.cove, file scope
inline int _order<K: ops::Ord>(const K *key, const void *slot);
inline int _order_view<K: AsStr>(const Str *key, const void *slot);
```

---

## Internal Structure

The prototype that checked this design ran these bodies on the `string-comparisons` compiler.

`map.cove`, before `struct _Table`:

```cove
inline bool _same<K: ops::Eq>(const K *key, const void *slot) {
    return *(const K *)slot == *key;    // a slot's key is at its start
}

inline bool _same_view<K: AsStr>(const Str *key, const void *slot) {
    return ((const K *)slot).as_str() == *key;
}
```

In `_Table::find`, only the signature and the compare change:

```cove
                if (__builtin_expect(same(key, self.slots + i * size), 1)) {
```

`Map`'s new impl, its first two functions (`get_str_mut` is `get_str` with `get_mut`'s tail):

```cove
    inline const V *get_str(Str key) const {
        [[inline]] size_t i = self._table.find<Str>(&key, key.hash(0), sizeof(Entry<K, V>), _same_view<K>);

        if (i == _NOT_FOUND) {
            return nullptr;
        }

        return &((const Entry<K, V> *)(const void *)self._table.slots)[i].value;
    }

    [[discardable]] (Entry<K, V>, bool) remove_str(Str key) {
        [[inline]] size_t i = self._table.find<Str>(&key, key.hash(0), sizeof(Entry<K, V>), _same_view<K>);

        return self._take(i);
    }
```

`Map::_take`, in the first impl, holds `remove`'s current body after the `find` line ([map.cove:586-595](lib/std/map.cove#L586)), and `remove` becomes:

```cove
    [[discardable]] (Entry<K, V>, bool) remove(K key) {
        [[inline]] size_t i = self._table.find<K>(&key, key.hash(0), sizeof(Entry<K, V>), _same<K>);

        return self._take(i);
    }
```

`Set` follows the same shape: `contains_str` is `contains` with `find<Str>(&key, key.hash(0), sizeof(K), _same_view<K>)`, and `Set::_take` holds `Set::remove`'s body after its `find` line ([set.cove:139-147](lib/std/set.cove#L139)).

`ordered.cove`, before `struct _Head`:

```cove
inline int _order<K: ops::Ord>(const K *key, const void *slot) {
    return key.compare((const K *)slot);    // a slot's key is at its start
}

inline int _order_view<K: AsStr>(const Str *key, const void *slot) {
    return key.compare(((const K *)slot).as_str());
}
```

`Str::compare` takes a `Str` by value ([string.cove:175](lib/std/string.cove#L175)), so `&` of the view is neither needed nor valid C.

`_Head::search`'s loop:

```cove
        while (i < self.len && (order = compare(key, &s[i])) > 0) {
```

`_Tree::find`, `seek` and `remove` call `h.search<S, Q>(key, compare)`. `_Tree::insert` calls `h.search<S, K>(key, _order<K>)`. The existing map and set functions add `, _order<K>` to their calls, such as `self._tree.find<Entry<K, V>, K>(&key, _order<K>)`. The new ones pass `Str` and `_order_view<K>`:

```cove
    inline const V *get_str(Str key) const {
        Entry<K, V> *e = self._tree.find<Entry<K, V>, Str>(&key, _order_view<K>);

        return e == nullptr ? nullptr : &e.value;
    }

    inline Iter<const Entry<K, V>> iter_from_str(Str key) const {
        return self._tree.seek<Entry<K, V>, const Entry<K, V>, Str>(&key, _order_view<K>);
    }
```

---

## Ordered Implementation Steps

Work in the worktree branched from `feature/string-comparisons`. Build the compiler there first (`make PROFILE=release`), so tests use the worktree's `lib/std`.

1. **Measure before.** In `tests/std`, run `../../build/release/cove test --bench --filter map_test::looks_up` and `--filter ordered_test::gets_10000_keys`, and save the output to the scratchpad. Step 9 compares against these numbers.
2. **`lib/std/map.cove`.**
    - Change `import std::libc::string;` ([:37](lib/std/map.cove#L37)) to `import std::libc::string as cstring;    // memset and memcpy; \`as\`, since std::string binds \`string\``. After `import std::map::group;`, add `import std::string { Str, AsStr };`.
    - Add `_same` and `_same_view` before `struct _Table`, each with a doc comment: a summary ("Whether a slot's key equals `*key`, by `K`'s `ops::Eq`: the comparison `_Table::find` makes for a key of the map's own type. Internal to maps and sets."), Parameters, Returns and Cost. For `_same_view`, the Cost is a call of `K`'s `as_str()` and a compare of two views.
    - Change `_Table::find` as Public API shows: `<K: hash::Hash + ops::Eq>` becomes `<Q>`, and the compare calls `same`. Update its doc comment: add `- \`same\`: whether a slot's key equals \`*key\`; \`_same<K>\` compares by \`K\`'s \`ops::Eq\`.`, and in Cost replace "a call of `K`'s `ops::Eq` per tag match … whose cost `K`'s impl decides" with "a call of `same` per tag match … whose cost the function passed decides".
    - Pass `_same<K>` in `_Table::insert`'s `find` call, and in `Map::get`, `Map::get_mut` and `Map::remove`.
    - Add `Map::_take(size_t i)` as Internal Structure shows, after `remove`, with a doc comment ("The entry at slot `i`, removed: `remove`'s result. Internal to maps."; Parameters `i`: a slot from `_Table::find`, or `_NOT_FOUND`; Returns as `remove`'s; Cost "One probe and two stores; nothing for `_NOT_FOUND`."). Rewrite `remove`'s body to call it.
    - At the end of the file, add the comment line and the impl of Public API, with `get_str`, `get_str_mut` and `remove_str`. Doc comments follow their twins, with the key described as "the view of the key to look up; a literal converts to it", and the summary saying the call makes no `K`. Each Cost reads "As much as `get` on a `Map<Str, V>`: a hash of `key`'s bytes, and per tag match a read of the stored key's view and a compare of the views; no allocation." `remove_str` adds `get`'s "then one probe and two stores". `get_str`'s doc comment adds: "`K`'s `hash::Hash` and `ops::Eq` agree with its view's, as `string::AsStr` requires."
    - Check: `grep -n 'find<K>(' lib/std/map.cove`. Expect four matches, each passing `_same<K>`.
3. **`lib/std/set.cove`.** Change the import at [:29](lib/std/set.cove#L29) to `import std::map { _Table, _NOT_FOUND, Iter, _same, _same_view };`, and add `import std::string { Str, AsStr };`. Pass `_same<K>` in `contains` and `remove`. Add `Set::_take(size_t i)` and rewrite `remove` to call it, as in step 2. Add the impl of Public API at the end of the file, with `contains_str` and `remove_str`, their Cost "As much as `map::Map::get_str`" (and for `remove_str`, `map::Map::remove_str`). Check: `grep -c '_same<K>' lib/std/set.cove`. Expect 2.
4. **`lib/std/ordered.cove`.**
    - Change `import std::libc::string;` ([:37](lib/std/ordered.cove#L37)) to `import std::libc::string as cstring;    // memcpy and memmove; \`as\`, since std::string binds \`string\``. After `import std::ops;`, add `import std::string { Str, AsStr };`.
    - Add `_order` and `_order_view` before `struct _Head`, each with a doc comment as in step 2 ("`*key` against a slot's key by `K`'s `compare`: the order `_Head::search` uses for a key of the map's own type. Internal to ordered maps and sets."; Returns: negative, 0 or positive as `*key` orders before, with or after the slot's key).
    - Change `_Head::search`, `_Tree::find`, `_Tree::seek` and `_Tree::remove` to the signatures of Public API. In each, `K` becomes `Q`, and each `search` call passes `compare` along. Each doc comment gains `- \`compare\`: \`*key\` against a slot's key, negative, 0 or positive; \`_order<K>\` orders by \`K\`'s \`compare\`.`, and `search`'s Cost says "a call of `compare` per slot" where it said "a call of `K`'s `compare`".
    - In `_Tree::insert`, pass `_order<K>` to `search` ([:532](lib/std/ordered.cove#L532)).
    - Add `, _order<K>` to the nine calls in `OrderedMap` and `OrderedSet` listed in Architecture Decisions.
    - After `OrderedMap`'s impl (it ends at [:1140](lib/std/ordered.cove#L1140), before the `OrderedSet` doc comment), add its second impl. After `OrderedSet`'s impl (end of file), add its second impl. Doc comments follow their twins. Each Cost reads "As much as `get` on an `OrderedMap<Str, V>`: each compare is of `key` and a stored key's view." For `remove_str`, and the iterators, the Cost is their twin's with the same addition.
    - Check: `grep -n 'search<S, K>' lib/std/ordered.cove`. Expect exactly one match, in `insert`.
5. **`lib/std/string.cove`, `AsStr`'s doc comment** (its summary, [:80-81](lib/std/string.cove#L80) on this branch). After "compare these views, in either order (spec 8.8).", add: "A string type's `hash::Hash`, `ops::Eq` and `ops::Ord`, where it has them, agree with its view's: it hashes as its view does and compares as its view does, as `String` does, since a map or set keyed by it is looked up by a `Str`, through `map::Map::get_str` and its twins." Change nothing else in the file; another branch is editing it.
6. **Tests**, written before step 2 if preferred. Use the cases of Expected Behaviour:
    - `tests/std/source/map_test.cove`: `[[test]] void string_keys_are_found_by_a_view()` (the Map column and the `Map<Str, int>` row), using the existing `string_of` helper ([:569](tests/std/source/map_test.cove#L569)). Also `[[bench]] void looks_up_10000_identifiers_by_view()` after `looks_up_10000_identifiers`. It builds a `Map<String, uint32_t>` from `identifiers[0..IDENTIFIERS)` with `string_of` after `make_identifiers()`, runs `bench::compare("get_str, 10000 hits", "get_str, 10000 misses")` with `m.get_str(identifiers[base + i % IDENTIFIERS])` in the loop, then frees the keys through `iter_mut` and the map.
    - `tests/std/source/set_test.cove`: `[[test]] void string_keys_are_found_by_a_view()`.
    - `tests/std/source/ordered_test.cove`: `[[test]] void string_keys_are_found_by_a_view()` (both ordered columns) and `[[test]] void a_view_orders_as_its_string_key()`.
    - `tests/errors/str_lookup_needs_a_string_key/main.cove` and `expect`: the error case.
    - Check: `make test ONLY='std?debug errors/str_lookup_needs_a_string_key'`.
7. **Docs** (Documentation Impact).
8. **API reference:** `make PROFILE=release api-docs`.
9. **Measure after.** Rerun step 1's commands, plus `--filter map_test::looks_up_10000_identifiers_by_view`. The existing rows must stay within 3% of step 1's, or the spread the run prints, whichever is larger. The `get_str` hits must take at most 1.10 times the `get, 10000 hits` row of the same run. If either fails, stop and report with the numbers. Record the `get_str` and `get` numbers in Implementation Notes.
10. **Size check** (Verification), then the targeted checks of Verification.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `lib/std/map.cove` |
| Modify | `lib/std/set.cove` |
| Modify | `lib/std/ordered.cove` |
| Modify | `lib/std/string.cove` (`AsStr`'s doc comment only) |
| Modify | `tests/std/source/map_test.cove` |
| Modify | `tests/std/source/set_test.cove` |
| Modify | `tests/std/source/ordered_test.cove` |
| Create | `tests/errors/str_lookup_needs_a_string_key/main.cove` |
| Create | `tests/errors/str_lookup_needs_a_string_key/expect` |
| Modify | `docs/std/map.md` |
| Modify | `docs/std/set.md` |
| Modify | `docs/std/ordered.md` |
| Modify | `docs/std/string.md` |
| Modify | `docs/tour.md` |
| Modify | `docs/rationale/maps-and-sets.md` |
| Modify | `ROADMAP.md` |
| Modify | `.agents/ssot/maps.md` |
| Modify | `.agents/ssot/ordered-maps.md` |
| Modify | `.agents/ssot/strings.md` |
| Modify | `.agents/ssot/README.md` |
| Modify | `docs/api/` (regenerated by `make api-docs`) |

---

## Expected Behaviour

All of these are unit-testable in `tests/std`, apart from the error, which is a `tests/errors` test.

**Fixture.** Keys are `String`s made with `string_of`: `"short"` (5 bytes, held inline), `LONG` = `"a key of forty bytes, kept on the heap!!"` (40 bytes, held in a block), and `""`. Values are 5, 40 and 100. A query is a `Str`. The `LONG` query is a view of a separate `char` array holding the same bytes, so the test cannot pass by comparing pointers. Free every `String` key through `iter_mut` (or `remove_str`'s result) before the container's `free()`.

**The grid.** One row per lookup, one column per container keyed by `String`. Each cell is one table-driven block of the test in that container's file.

| Lookup | `Map<String, int>` | `Set<String>` | `OrderedMap<String, int>` | `OrderedSet<String>` |
|---|---|---|---|---|
| `get_str` / `contains_str`, `"short"`, `LONG` view, `(Str){}` | 5, 40, 100 | true, true, true | 5, 40, 100 | true, true, true |
| the same, `"shor"` (a prefix of a key), `"shorter"` (a key is its prefix) | null, null | false, false | null, null | false, false |
| `get_str_mut("short")` | same address as `get_str("short")`; `*p = 6` makes `get_str("short")` give 6 | — | as for `Map` | — |
| `remove_str("short")` | the stored entry (key bytes `"short"`, value 6), true; then `get_str("short")` null, `len()` 2 | the stored key, true; then `contains_str` false | as for `Map` | as for `Set` |
| `remove_str("short")` again | a zero entry, false | a zero key, false | as for `Map` | as for `Set` |
| `iter_from_str("b")` | — | — | first entry `"short"`: `""` and `LONG` (`"a key…"`) order before `"b"` | first key `"short"` |
| `iter_from_str_mut("b")` | — | — | the same entry as `iter_from_str("b")`, writable | the same key |

`—` marks a function the container does not have. The rows run in order on one fixture per column, except the `iter_from_str` rows, which start from a fresh fixture, since `remove_str` has taken `"short"` out by then.

**Other key types.**

| Call | Result |
|---|---|
| `Map<Str, int>` with `put("x", 1)`: `get_str("x")`, `get_str("y")` | 1, null: the same as `get` |
| `Map<int, int> m; m.get_str("x");` | error `main.cove:<line>:<col>: error: 'int' does not satisfy the bound 'AsStr' of type parameter 'K' of 'Map::get_str' (spec 8.7)` (the `expect` file holds the exact line and column) |

**A view orders as its `String` key** (`a_view_orders_as_its_string_key`). An `OrderedMap<String, int>` holds `"a"`, `"ab"`, `"b"`, `"zebra"`, `"\xc3\xa9t\xc3\xa9"` ("été" in UTF-8) and `LONG`. For each entry `e` that `iter()` gives, `iter_from_str(e.key.as_str()).next()` is `e`. `iter_from_str("zz").next()` has the key `"\xc3\xa9t\xc3\xa9"`, since byte 0xc3 orders after `'z'`. This checks that `String`'s `compare` and `Str`'s agree on bytes from 0x80 and on prefixes.

**No change to existing lookups.** Every existing test in the three test files passes unchanged, and step 9's benchmarks hold.

---

## Verification

- **Size**, with `BASE=$(git merge-base HEAD feature/string-comparisons)`:
    - added code lines: `git diff -U0 $BASE -- lib/ | grep '^+' | grep -v '^+++' | grep -vE '^\+\s*(//|/\*\*|\* |\*$|\*/|$)' | wc -l`, at most 140;
    - removed code lines: the same with `'^-'` and `'^---'`, so the net (added minus removed) is at most +105;
    - all lines: `git diff --numstat $BASE -- lib/`, insertions at most 480 and insertions minus deletions at most +430;
    - `git diff --stat $BASE -- src/` prints nothing.
- **Greps:** `grep -n 'find<K>(' lib/std/map.cove lib/std/set.cove`: every match passes `_same<K>`. `grep -n 'search<S, K>' lib/std/ordered.cove`: one match, in `insert`. `grep -rn 'no lookup by .Str.\|no heterogeneous lookup\|There is no lookup of a .String. key' docs/std .agents/ssot`: no matches.
- **Generated C:** `cove emit` a file calling `Map<String, int>::get_str` and `Map<Str, int>::get`. Check that the copy of `_Table::find` for `_same_view<String>` calls `std__string__String__std__string__AsStr__as_str__inline__` and `Str`'s `equals`, and that no `malloc`, `String::from` or allocator call appears on its path.
- **Tests:** `make test ONLY='std?debug std?--release* errors/str_lookup_needs_a_string_key api-docs api/examples fmt/std tools site docs/std/map.md docs/std/set.md docs/std/ordered.md docs/std/string.md docs/tour.md docs/rationale/maps-and-sets.md'`, then one full `make test` at the end (per the user's test-time rules).
- **Benchmarks:** step 9.

---

## Documentation Impact

- **`docs/std/map.md`, the String keys bullet** ([:151-155](docs/std/map.md#L151)). Replace "A `Map<String, V>` owns its keys, and is looked up with a `String`: there is no lookup by `Str`, since a generic body cannot compare a `String` with a `Str`." with: "A `Map<String, V>` owns its keys. Look it up with a `Str`, such as a word just parsed, through `get_str`, `get_str_mut` and `remove_str`, which a map keyed by any string type has (a type with `string::AsStr`): they hash and compare views, as a `Map<Str, V>` lookup does, and make no `String`." Keep the sentence on freeing keys. Show it in a short fragment: `const int *n = counts.get_str(word);`.
- **`docs/std/set.md`**, the bullet "Keys of your own types, string keys …" ([:69](docs/std/set.md#L69)): add "a `Set<String>` is looked up by a `Str` through `contains_str` and `remove_str`".
- **`docs/std/ordered.md`**: delete the Limits bullet at [:188-189](docs/std/ordered.md#L188). Add a bullet to the rules list before `## Walks and ranges`: "A map or set keyed by a string type is also looked up by a `Str`: `get_str`, `get_str_mut`, `contains_str`, `remove_str`, `iter_from_str` and `iter_from_str_mut` compare the `Str` with each key's view, and make no key."
- **`docs/std/string.md`**, the paragraph on comparisons ([:64-71](docs/std/string.md#L64)): add "A string type's hash and comparisons agree with its view's, so a map or set keyed by one is looked up by a `Str` ([std::map](map.md))."
- **`docs/tour.md`**, the Maps item ([:614](docs/tour.md#L614)): after the `m.remove("x");` sentence, add "A `Map<String, V>`, which owns its keys, is looked up by a `Str` with `m.get_str(word)`, with no `String` made."
- **`docs/rationale/maps-and-sets.md`**: in **Cost**, add "A lookup by a `Str` in a map keyed by `String` costs what one in a `Map<Str, V>` costs, plus reading each compared key's view." In **Not chosen**, add: "A trait relating a lookup type to the key type, Rust's `Borrow` or hashbrown's `Equivalent`, so that one `get` takes either: a type implements a trait once whatever its arguments, so `Str` could stand for one key type only. Maps keyed by a string type get `get_str` and its twins instead, from a second impl bounded by `string::AsStr`."
- **`ROADMAP.md`**, the Strings item ([:206](ROADMAP.md#L206)): after "`Str`, `String` and `Utf8` implement it.", add "Maps and sets keyed by a string type are looked up by a `Str` through it (plan `str-key-lookup`)."
- **ssot `maps.md`**: summary line, "no heterogeneous lookup" becomes "a map or set keyed by a string type also looked up by a `Str`". Under Decisions, add the user decision of 2026-12-23: the feature, its goal of no allocation or copy, and the lookup costing what a `Map<Str, V>` lookup costs. Add a plan choices paragraph for plan `str-key-lookup`: the second impl bounded by `AsStr`, the names, `find<Q>` with an `inline` comparison and `_same`/`_same_view`, `_take`, seed 0, the tests/std benchmark in place of a `bench/compare` row. Delete the first Known gaps bullet.
- **ssot `ordered-maps.md`**: delete the Known gaps bullet "No lookup of a `String` key by a `Str` …". Add a plan choices bullet: `search`, `find`, `seek` and `remove` generic over the key looked up with an `inline` order, `_order`/`_order_view`, the `_str` functions.
- **ssot `strings.md`**: in Decisions, after the `AsStr` sentence, add the contract (rule 4), marked as a plan choice of `str-key-lookup` pending the user's review.
- **ssot `README.md`**: the Maps and sets line, "no heterogeneous lookup" becomes "lookup by `Str` when keyed by a string type".
- **`docs/api/`**: `make PROFILE=release api-docs`. The `_` functions stay out of the reference.

No spec change: the plan uses spec 8.6 and 8.7 as they stand. `docs/from-c.md`'s table rows for maps show `Map<Str, int>` and need nothing.

---

## Potential Challenges

- **Another branch edits `string.cove` and sweeps `.equals` into `==`.** This plan edits only `AsStr`'s doc comment there. In `map.cove`, `set.cove` and `ordered.cove`, it writes `==` and `compare` through the helpers. On a rebase conflict, keep the other branch's lines and reapply this plan's.
- **The probe's code must not change.** `find` is forced inline (`[[inline]]`) and tuned. With an `inline` comparison it gets one copy per function passed, and clang inlines the constant function. Step 9 checks the timing, and the Verification's `cove emit` check shows the direct call.
- **A view is a temporary.** `_order_view` passes `as_str()`'s result by value to `Str::compare`. Taking its address, as the first draft of the prototype did, is an error.
- **`std::libc::string`'s name.** Forgetting the `as cstring` change gives `'string' is already bound by another import in this file` at the import.

---

## Critical Files

- [lib/std/sort.cove:1288](lib/std/sort.cove#L1288): `impl<T: ops::Ord> Slice<T>`, the precedent for an impl with more bounds than its struct.
- [lib/std/sort.cove:585](lib/std/sort.cove#L585) and [:608](lib/std/sort.cove#L608): `less<T>` passed as an `inline` comparison, the precedent for `_same` and `_order`.
- [lib/std/map.cove:191-235](lib/std/map.cove#L191): `_Table::find` and its doc comment.
- [lib/std/map.cove:466-596](lib/std/map.cove#L466): `get`, `get_mut` and `remove`, the twins.
- [lib/std/set.cove:90-148](lib/std/set.cove#L90), and in [lib/std/ordered.cove](lib/std/ordered.cove) `_Head::search` ([:149-175](lib/std/ordered.cove#L149)), `_Tree::find` and `seek` ([:419-472](lib/std/ordered.cove#L419)) and `_Tree::remove` ([:713-770](lib/std/ordered.cove#L713)).
- [lib/std/hash.cove:596-606](lib/std/hash.cove#L596): `String` hashes as its view.
- [lib/std/string.cove:80-109](lib/std/string.cove#L80): `AsStr`.
- [lib/std/fmt.cove:61](lib/std/fmt.cove#L61): the `as cstring` import.
- `docs/conventions.md` (Doc comments): the sectioned layout every new function's doc comment follows.

---

## Non-Goals

- **Insert or put by a `Str`.** An insert must store a key, and a `String` key is made only by allocating. A word count on a `Map<String, int>` can look up with `get_str_mut` and make a `String` only for a new word. An `insert_str` that copies the key only when absent is a separate feature.
- **A query of any string type** (`get_str<Q: AsStr>(Q key)`). A `Str` parameter lets a literal convert, and `s.as_str()` covers a `String` or `Utf8` query.
- **A `bench/compare` row** against Rust's `HashMap<String, V>::get(&str)` and C++'s transparent `unordered_map`.[^no-bench]
- **A benchmark of the ordered lookups by view.** They compare with `Str::compare`, as an `OrderedMap<Str, V>` does, whose lookups `ordered_test` already measures.
- **Completion filtered by the impl's bounds.** `cove check --index` lists a bounded impl's methods for every instance ([src/sema/index.cpp:645](src/sema/index.cpp#L645)), so completion after `.` on a `Map<int, int>` offers `get_str`, as it offers `sort` on any `Slice` today. The call then gets the exact bound error. Changing the index is a compiler change for its own plan; the report raises it.
- **`Utf8` keys.** `Utf8` has no `hash::Hash`, `ops::Eq` or `ops::Ord`, so no map holds it. Once it gets them, it gets the `_str` lookups too.

---

## Implementation Notes

**Questions decided as the plan recommends, pending the user's review.** (1) `AsStr`'s widened contract, that a string type's `hash::Hash`, `ops::Eq` and `ops::Ord` agree with its view's, is stated in its doc comment and in ssot `strings.md`, not checked. (2) Completion offers a bounded impl's methods, such as `get_str` on a `Map<int, int>`, for every instance; the separate compiler plan `bounded-impl-completion` fixes the index, so this branch does not touch it. (3) `insert_str`, an insert that copies the key only when it is absent, is left for later.

**The benchmark compares in one run.** Step 6 planned `looks_up_10000_identifiers_by_view` as `get_str` hits against `get_str` misses, to be set beside `looks_up_10000_identifiers`'s `get` hits from a separate process. Measured that way, the ratio moved with the machine's load more than with the code: 1.14 and 1.10 in two rounds, while `get, 10000 hits` itself ranged from 5.13 to 5.81 ns across runs. The benchmark instead runs `get` on a `Map<Str, uint32_t>` and `get_str` on a `Map<String, uint32_t>` of the same identifiers as the two variants of one `bench::compare`, as `ordered_test::gets_10000_keys` sets `OrderedMap` beside `Map`, so the gate's ratio is measured in one process, alternating. The misses row went: a miss reads no key, and measured the same as `get`'s (2.71 to 2.73 ns against 2.76 to 2.79).

**The existing lookups compile to the same machine code.** A probe calling `Map<Str, uint32_t>::get`, `Map<uint64_t, uint64_t>::get`, `Set<Str>::contains`, `OrderedMap<uint64_t, uint64_t>::get` and `OrderedMap<Str, int>::get`, built with `-O2 -DNDEBUG` against this branch's `lib/std` and against `feature/string-comparisons`'s, disassembles to identical instructions in each function. `Map<String, uint32_t>::get_str` is the `Map<Str, uint32_t>::get` code plus `String::as_str`'s heap-bit test and length load (138 instructions against 127), with no allocation; its copy of `_Table::find` calls `_same_view<String>`, which calls `String`'s `as_str` and `Str`'s `equals`.

**Measurements** (step 9; `cove test --bench` in `tests/std`, x86-64 under WSL, each run under an exclusive lock shared with the other benchmarking session, though processes outside it kept the load average between 2 and 7). Before is `feature/string-comparisons`'s `lib/std` and tests, after is this branch's, alternated in two rounds, in the quietest session:

| Row | Before | After |
|---|---|---|
| `get, 10000 hits` (`Map<Str, uint32_t>`) | 5.13, 5.22 ns | 5.18, 5.25 ns |
| `get, 10000 misses` | 2.71, 2.74 ns | 2.76, 2.79 ns |
| `get, 10000 integer hits` | 2.57, 2.65 ns | 2.55, 2.60 ns |
| `get, 10000 integer misses` | 1.71, 1.77 ns | 1.75, 1.75 ns |
| `OrderedMap get, 10000 hits` | 32.36, 33.17 ns | 29.70, 28.43 ns |
| `Map get, 10000 hits` (`uint64_t`) | 2.40, 2.43 ns | 2.46, 2.32 ns |

Every existing row is within its spread (±1 to 4%) but the ordered one, which is 8 to 14% faster after, though the probe's `OrderedMap<uint64_t, uint64_t>::get` is the same machine code before and after: the change is in the benchmark binary's layout, not in the lookup. A later pair of rounds on a busier machine gave spreads of up to ±7.5% and the same picture.

`get_str` hits against `get` hits, the gate's ratio, at most 1.10: in the committed benchmark, one `bench::compare`, 0.945 to 0.972 in five runs (`get` 5.80 to 6.45 ns, `get_str` 5.55 to 6.27) and 0.91 and 0.93 in the busier rounds. A scratch benchmark of the same two variants, differing only in names and in freeing nothing, gave 1.05 to 1.11 in nine runs (`get` 5.50 to 5.75 ns, `get_str` 5.90 to 6.32), and the planned separate-process comparison 1.14 and 1.10. The instructions are the same in each, so the spread of 0.91 to 1.14 is the loops' placement and the machine's load: `get_str` costs what `get` on a `Map<Str, V>` costs to within about 10%, the extra work being `String::as_str`'s heap-bit test. The same scratch run timed `get` with `String` queries made beforehand on the same `Map<String, uint32_t>` at 13.0 to 13.9 ns, 2.2 times `get_str`'s time, its 32-byte query `String`s adding 640 KB to what the loop reads; not looked into further.

**Tests beyond the plan's text.** `set_test` and `ordered_test` each get a `string_of` helper like `map_test`'s, and `ordered_test` builds its two fixtures with `view_map` and `view_set` and frees them with `free_string_keys`, since the `iter_from_str` rows start from a fresh fixture.

## Notes

[^budget]: The estimate, in code lines added and removed. `map.cove`: the import (+1, one changed), `_same` and `_same_view` (+6), `find`'s signature and compare (two changed), four calls (changed), `_take` (+9) with `remove` cut to its `find` and `return` (about 6 removed), and the new impl (+20). That is about +44 and −10. `set.cove`: imports (+1, one changed), two calls, `_take` (+9) with `remove` cut, and the impl (+9). That is about +23 and −9. `ordered.cove`: imports (+1, one changed), `_order` and `_order_view` (+6), four signatures and five `search` calls (changed), nine calls (changed), and two impls (+33). That is about +59 and −19. In all, +126 and −38, a net of about +88. Doc comments: four helpers and two `_take`s at about 13 lines each, fourteen public functions at about 13 each, parameter lines added to five internal doc comments, and three lines in `AsStr`'s. With blank lines that comes to about 440 added lines in all.

[^contract]: Rust's `Borrow` states the same rule: "`Eq`, `Ord` and `Hash` must be equivalent for borrowed and owned values". No compiler can check it, since it is about what impls compute. A user's string type that breaks it gets wrong answers from `get_str` with no diagnostic, which is why the rule goes into `AsStr`'s doc comment, the place a user writing an impl reads. The report raises it as a question.

[^why-impl]: Cove has no per-function bound on an impl's parameter (no `where` clause), and an impl head `impl<V> Map<String, V>` is an error (spec 8.6). A second generic impl with more bounds is allowed (spec 8.6: "must repeat those of the struct"), and a call checks the impl's bounds against the receiver's arguments (spec 8.7, "Where bounds are checked"). A prototype on the `string-comparisons` compiler confirmed both: `impl<K: ops::Eq + AsStr> Box<K>` compiled, `Box<String>` called its function, and `Box<int>` got the bound error. Two other designs were rejected. A method type parameter `get_by<Q: Lookup<K>>`, a trait relating the query to the key, fails because a type implements a trait once whatever its arguments (ssot `impls-and-traits.md`), so `Str` could look up one key type only. Letting the existing `get(K)` accept a `Str` would need a generic body to compare a `K` with another type, which spec 8.4 forbids.

[^why-parameter]: A second probe loop, `find_view`, would copy `find`'s twenty tuned lines: two copies of one rule, which the next change to the probe would update in one place only. A trait with wrapper structs (`_Same<K>`, `_View<K>`) would carry the comparison too, but needs two structs and two impls where two functions do, and it has no precedent in std. The `void *` slot parameter keeps the slot type out of the comparison's signature, so `search<S, Q>` and `find<Q>` keep as many type parameters as before. The cast to `const K *` that `find` and `search` made inline moves into the helpers.

[^tails]: `get` and `get_mut` already each end in "null for `_NOT_FOUND`, else the address of slot `i`'s value", once read-only and once writable. Giving that one expression a helper would add two internal functions and their doc comments for four three-line tails. `remove`'s tail carries a subtle rule, that `erase` leaves the slot's bytes so the entry can be read after it. A second copy of that rule is what `_take` avoids.

[^no-bench]: The goal is that a lookup by `Str` in a `Map<String, V>` costs what a `Map<Str, V>` lookup costs. `bench/compare` already measures the `Map<Str, uint32_t>` lookup against Rust's `HashMap` with foldhash (5.37 ns against 5.91 a hit, `docs/rationale/maps-and-sets.md`). The tests/std benchmark of step 9 measures the goal itself, `get_str` beside `get` in one run, for about 25 lines of test code. A cross-language row would need a Cove, a Rust and a C++ work, `run.py` and results rows, for about 80 lines, and C++'s `unordered_map` row would measure its node layout more than the lookup by view.
- **A `String` query is documented as `get_str(s.as_str())`** (user decision, 2026-12-23, after the run). Investigated: `get(name)` on a `Map<String, V>` takes 14.6 ns against 7.6 for `get_str(name.as_str())` over the same short queries, though both loops compile to the same calls (180 against 162 instructions). `get` takes its key by value, so after inlining each call copies the 32-byte `String` with two 16-byte stores and reads its inline bytes back at once; the 8-byte reads that straddle the two stores cannot be forwarded and wait for them. Queries longer than 22 bytes, held in a block, narrow the gap to 1.17. The guides' String-key text and each `_str` lookup's `key` parameter say to pass a `String` as `s.as_str()`; a compiler fix, passing an unwritten struct parameter of an `inline` function by address, is to be researched after the stack is merged. Lookups taking `const K *` were rejected (clumsy for integer and literal keys).
