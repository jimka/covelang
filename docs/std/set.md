# std::set

[The standard library](README.md)

`std::set` is hash sets. `Set<K>` holds keys of type `K`, each once: it is [std::map](map.md)'s table with keys and no
values, so a slot is the key alone. Keys need [`hash::Hash`](hash.md) and [`ops::Eq`](ops.md), as a map's do. A
zero-initialized set is empty and allocates from `mem::heap`, as `Set<K>::make()` does, or `make(alloc)` takes a
`const Allocator *` from [std::mem](mem.md); growth returns an `Error` from [std::error](error.md) that the caller must
use. `import std::set;` gives these names as `set::name`, and passes on `size_t`, `Error` and `Iter`, the walk `iter()`
returns.

```cove
// unique.cove
import std::io;
import std::error { Error };
import std::set { Set };
import std::string { Str };

int main() {
    Set<Str> words = {};
    Str rest = "the cat saw the dog and the cat ran";
    bool more = true;

    while (more) {
        Str word, Str after, bool found = rest.cut(" ");
        _, Error e = words.insert(word);

        if (e.failed()) {
            io::printf("%s\n", e.message());
            words.free();

            return 1;
        }

        rest = after;
        more = found;
    }

    io::printf("%zu distinct words\n", words.len());
    io::printf("cat: %s\n", words.contains("cat") ? "yes" : "no");
    words.free();

    return 0;
}
```

It prints:

```console
6 distinct words
cat: yes
```

The costs are a map's ([std::map](map.md) defines a hash, a probe of a group and *usually*), with a slot of
`sizeof(K)` bytes. The methods are generic, so each module that uses them holds `static` copies (spec 8.5);
`contains` and `insert` are written `inline`, a hint. `contains` and `remove` force the table's probe inline, and
`insert` the table's `insert`.

In a hot loop that fills a set, write `[[inline]]` before the statement that calls `insert`, as for
[a map's](map.md). With room reserved, it took 10% off the time to add 1,000,000 `uint64_t` keys and 8% off that of
10,000 `Str` keys (2026-12-30, Ryzen 9 7900, clang 20.1.2, default flags).

[The `std::set` reference](../api/std/set.md) gives each name, and each method with what it does and costs.

- `remove` returns the stored key, which the caller frees if it owns memory, as a `String` does; `insert` stores the key
  it is given when it was not there, so a key that owns memory is then the set's.
- Pointers from a walk, and a walk itself, are valid until an insert that allocates, which happens only when `len()`
  equals `capacity()`, or `reserve`, `clear` or `free`; `remove` moves no other key. A failed growth returns
  `OUT_OF_MEMORY` (or the allocator's `Error`) and leaves the set as it was.
- Iteration is in slot order, unspecified, as a map's is. Removing the key `next()` just returned does not disturb the
  walk. An insert or another removal may or may not be seen by it: a key removed while its group is being walked may
  still be returned. Free keys that own memory through `iter_mut` before `free()`.
- Keys of your own types, string keys and keys from untrusted input work as in a map: see [std::map](map.md). A
  `Set<String>`'s `contains` and `remove` take the key's form, `Str`: pass a `Str`, a literal or a `String` query as it
  is, and it becomes the form ([spec 7.7](../spec/7-7-string-literals-as-str.md); [std::map](map.md), String keys).
- A set has one owner, and the allocator must outlive it. `std::set` has no `import c` line.
