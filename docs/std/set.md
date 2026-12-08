# std::set

[The standard library](README.md)

`std::set` is hash sets. `Set<K>` holds keys of type `K`, each once: it is [std::map](map.md)'s table with keys and no
values, so a slot is the key alone. Keys need [`hash::Hash`](hash.md) and [`ops::Eq`](ops.md), as a map's do. A
zero-initialized set is empty and allocates from `mem::heap`, or `Set<K>::make(alloc)` takes a `const Allocator *` from
[std::mem](mem.md); growth returns an `Error` from [std::error](error.md) that the caller must use. `import std::set;`
gives these names as `set::name`, and passes on `size_t`, `Error` and `Iter`, the walk `iter()` returns.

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
            io::printf("%s\n", error::message(e));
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

| Name | What it is |
| --- | --- |
| `Set<K>` | a hash set of `K`, 48 bytes on 64-bit targets; its field is private, and a zero-initialized set is empty |
| `size_t`, `Error`, `Iter` | `stddef.h`'s, `std::error`'s and `std::map`'s own, passed on; `Iter` is the walk `iter()` returns ([std::map](map.md)) |

The costs are a map's ([std::map](map.md) defines a hash, a probe of a group and *usually*), with a slot of
`sizeof(K)` bytes. The methods are generic, so each module that uses them holds `static` copies (spec 8.5);
`contains` and `insert` are written `inline`, a hint. `contains` and `remove` force the table's probe inline, and
`insert` calls the table's `insert`, which forces it in turn.

| Method | Does | Cost | Result |
| --- | --- | --- | --- |
| `Set<K>::make(alloc)` | an empty set that allocates from `alloc`, or from `mem::heap` when it is null | a few stores | must use |
| `s.len()` | the keys | a read | must use |
| `s.capacity()` | the keys the set holds before an insert can allocate | an add | must use |
| `s.contains(k)` | whether `k` is in the set | a map's `get` | must use |
| `s.insert(k)` | whether `k` was there; when it was not, adds it | a map's `insert`, without the value | must use |
| `s.remove(k)` | the stored key and true, or a zero-initialized key and false | a map's `remove` | discardable |
| `s.reserve(n)` | room for `n` keys in all | a compare; when it must grow, a rebuild | must use |
| `s.iter()` | a read-only walk over the keys in slot order, each a `const K *` | a copy of five words | must use |
| `s.iter_mut()` | the same walk, the keys writable only to free them | as `iter()` | must use |
| `it.next()` | the next key's address, or null after the last | a map walk's `next()` | must use |
| `s.clear()` | no keys, capacity kept | a `memset` of one byte per slot | |
| `s.free()` | gives the block back and leaves the set empty and reusable | the allocator's `free` when it holds a block, then a few stores | |

- `remove` returns the stored key, which the caller frees if it owns memory, as a `String` does; `insert` stores the key
  it is given when it was not there, so a key that owns memory is then the set's.
- Pointers from a walk, and a walk itself, are valid until an insert that allocates, which happens only when `len()`
  equals `capacity()`, or `reserve`, `clear` or `free`; `remove` moves no other key. A failed growth returns
  `OUT_OF_MEMORY` (or the allocator's `Error`) and leaves the set as it was.
- Iteration is in slot order, unspecified, as a map's is. Removing the key `next()` just returned does not disturb the
  walk. An insert or another removal may or may not be seen by it: a key removed while its group is being walked may
  still be returned. Free keys that own memory through `iter_mut` before `free()`.
- Keys of your own types, string keys and keys from untrusted input work as in a map: see [std::map](map.md).
- A set has one owner, and the allocator must outlive it. `std::set` has no `import c` line.
