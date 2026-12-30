# std::map

[The standard library](README.md)

`std::map` is hash maps. `Map<K, V>` maps keys of type `K` to values of type `V` by open addressing in the Swiss-table
style, the layout of Abseil's `flat_hash_map` and Rust's `hashbrown`: a lookup is a hash, usually one probe of a group
of control bytes and one key comparison. Keys need [`hash::Hash`](hash.md) and [`ops::Eq`](ops.md), which the integer
types, `void *`, `const void *`, `Str` and `String` have, and which a struct gets with two short impls. The map is
generic, so each key type's hash and `==` are inlined into its copy of the lookup. A zero-initialized map is empty and
allocates from `mem::heap`, as `Map<K, V>::make()` does, or `make(alloc)` takes a `const Allocator *` from
[std::mem](mem.md); growth returns an `Error` from [std::error](error.md) that the caller must use. `import std::map;`
gives these names as `map::name`, and passes on `size_t` and `Error`, so `map::Error` and `e.failed()` need no other
import.

```cove
// words.cove
import std::io;
import std::error { Error };
import std::map { Map, Entry };
import std::sort;
import std::string { Str };
import std::list { List };

/**
 * Counts each word of a text.
 *
 * Parameters:
 * - `counts`: the counts, by word.
 * - `text`: the text, whose words are separated by single spaces.
 *
 * Returns:
 * - `Error`: the failure of an insert, or success.
 */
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

/**
 * Prints each word with its count, the words sorted, since a map's order is its slots'.
 *
 * Parameters:
 * - `counts`: the counts, by word.
 *
 * Returns:
 * - `Error`: the failure of a push, or success.
 */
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

    sort::sort(words[:]);

    for (size_t i = 0; i < words.len(); i++) {
        Str word = words[i];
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
        io::printf("%s\n", e.message());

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

A *hash* is one call of `K`'s `Hash` impl, inlined when the impl is `inline`, as every impl of `std::hash` is. A *probe
of a group* is one load of 8 or 16 control bytes and a few vector or integer operations ([How it works](#how-it-works)).
*Usually* means at the loads the table allows, where most probes end in the key's first group. The methods are generic,
so each module that uses them holds `static` copies (spec 8.5); `get`, `insert` and `put` are written `inline`, a hint.
`get` and `remove` force the table's probe inline, and `insert` and `put` the table's `insert`; the growth step is out of line.

In a hot loop that fills or updates a map, write `[[inline]]` before the statement that calls `insert` or `put`
([Inlining](../spec/7-5-inlining.md)). The C compiler often keeps them calls, whose results then pass through memory.
Each call forced inline adds about 450 bytes of code with `uint64_t` keys and 800 with `Str` keys. With room reserved,
filling a map took (2026-12-30, Ryzen 9 7900, clang 20.1.2, default flags):

| Work | A call | With `[[inline]]` |
| --- | --- | --- |
| `insert`, 1,000,000 `uint64_t` keys | 38.1 ms | 31.8 ms |
| `insert`, 10,000 `Str` keys | 68.4 µs | 42.1 µs |
| `put`, 1,000,000 `uint64_t` keys | 32.7 ms | 24.5 ms |

```cove
[[inline]] map::Error e = squares.put(n, n * n);
```

[The `std::map` reference](../api/std/map.md) gives each name, and each method with what it does and costs.

- **Keys of your own types**: a struct key needs both impls, and keys equal under `==` must hash equally, so hash
  exactly the fields `equals` compares ([std::hash](hash.md) has the details):

    ```cove
    struct Point {
        int x;
        int y;
    }

    impl hash::Hash for Point {
        inline uint64_t hash(uint64_t seed) const {
            return hash::word((uint64_t)self.y, hash::word((uint64_t)self.x, seed));
        }
    }

    impl ops::Eq for Point {
        inline bool equals(const Self *other) const {
            return self.x == other.x && self.y == other.y;
        }
    }
    ```

- **String keys**: key by `Str` when the bytes live elsewhere, in the source text or an arena of interned names, copied
  there with `arena.copy_str(s)`, as a compiler's symbol tables do; it costs nothing more than the view. A
  `Map<String, V>` owns its keys. Look it up by what is in hand: `get`, `get_or`, `get_mut` and `remove` take the
  key's form, `Str`, which `String`'s impl of `ops::Key` names ([std::ops](ops.md#key)), so `counts.get(word)` with a
  `Str word`, `counts.get("ada")` and `counts.get(name)` with a `String name` all hash and compare views, as a
  `Map<Str, V>` lookup does, and make no `String`. A `String` argument becomes its view ([spec 7.7](../spec/7-7-string-literals-as-str.md)),
  with no copy of its 32 bytes: on 10,000 identifiers of 3 to 14 bytes, `get(name)` took 6.3 ns and `get(name.as_str())`
  6.3, where a copied `String` took 8.3 before `ops::Key` (`map_test`'s `looks_up_10000_identifiers_by_string`,
  2026-12-24, Ryzen 9 7900). Free its keys through `iter_mut` before `free()`, and on `remove` free the key it returns.

    ```cove
    const int *n = counts.get(word);
    ```

- **A value with a fallback**: `counts.get_or(word, 0)` is the count itself, or 0 when `word` is not there, with one
  lookup. `get` gives an address, so `counts.get(word) ?? 0` is a pointer, not a count. `get_or` copies the value: use
  `get` for a large `V`, or when "not there" matters.
- **Untrusted keys**: maps have no seed, so keys chosen to collide make every lookup slow. For keys from untrusted
  input, use a key type whose `Hash` calls `hash::siphash13` with a secret key, as [std::hash](hash.md) shows.
- Pointers from `get`, `get_mut`, `insert` and a walk, and a walk itself, are valid until an insert that allocates,
  which happens only when `len()` equals `capacity()`, or `reserve`, `clear` or `free`; `remove` moves no other entry.
  A failed growth returns `OUT_OF_MEMORY` (or the allocator's `Error`) and leaves the map as it was.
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
- `len()`, `capacity()`, `get`, `get_or` and `iter` may be called on a `const` map; `get` and `iter` give read-only
  values and entries.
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
([Instruction sets](../build/compiling.md#instruction-sets)):

| Target | Group |
| --- | --- |
| x86-64 | 16 control bytes in an SSE2 register, matched with a compare and a movemask, one bit per slot |
| AArch64 | 8 control bytes in a Neon register, matched with a compare, one bit per byte, as in Abseil |
| any other, and `std::map::group::portable` everywhere | 8 control bytes in a `uint64_t`, matched with integer arithmetic (SWAR) |

The portable group stays SWAR because 16 bytes in portable vector types measured slower: a vector compare has no
movemask to narrow it to a bit per slot. A table is at least one group, so a map's first insert allocates 16 slots on
x86-64 and 8 elsewhere. `std::map` uses only the names that every version has, which
[the portable group's reference](../api/std/map/group/portable.md) gives.

