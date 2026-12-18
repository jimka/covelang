# Pools

**Why.** `std::pool` gives linked structures 4-byte links. A `Handle<T>` is a slot index into a `Pool<T>`, so a tree node with two links and an `int` shrinks from 24 to 12 bytes. The prototype of the research report `goose-performance` measured links of that size as self-relative offsets. They halved a list's nodes. The list's traversal was 2.4 times faster where that brought the list under the L3 cache, 1.26 times at 64 MB, and no faster when walked in order, in noisy runs. Handles were not measured against pointers.

A step through a handle reads the slots' pointer and the link. Unlike an offset from the link's own address, a handle stays correct when the node is copied.

Both widths exist from the start. The width is a second type parameter with a default, so `Pool<T>` and `Handle<T>` keep their meaning and their 4 bytes, and only a structure past 4G items writes `Pool<Item, uint64_t>`. A pool holds one type, so a structure of many types in one block uses `std::mem::arena`'s `Ref<T>` instead: the target's offset from the arena's start, in units of `alignof(T)`. The arena follows and makes those links, `arena.at(r)` and `arena.ref(p)`, as a pool follows its handles, `p.at(h)`, and since a link records no arena, it holds in a copy of the arena's bytes.

**Cost.** A `Pool` is 40 bytes on 64-bit targets, and its slots are each the item's size rounded up to a multiple of 4, or of 8 with `uint64_t` handles. `at(h)` reads the slots' pointer and indexes from it, and each `add` compares the free list's head with the slots' count. A pool with `uint64_t` handles is 48 bytes. `arena.at(r)` compiles to one load per field, the arena's start plus the link scaled by `alignof(T)`, in either width, and `arena.ref(p)` to a subtract, a shift and an add (probe of 2026-12-17 and plan `std-link-widths`). A call that leaves out its type arguments is the explicit call, the same copy.

**Not chosen.**

- Self-relative references (`Rel32<T>`, an offset from the field's own address): copying the struct or calling a method on a temporary receiver breaks them silently. Cove cannot forbid either (NOTES.md, "Types that cannot be copied").
- Segmented links, which name a block and an offset in it: a link then needs a table of blocks to follow, and one arena or pool is enough for every user so far (research report `relative-pointers`, section 5.6).
- Separate names for the 64-bit forms, such as `Pool64<T>`: a default type parameter gives both widths one set of names and one body.
- Raw integers or typedefs as links: a one-field struct keeps links to different types different types, and its zero value is the null link (report section 8.1).
- Methods on the link that follow or make it, `r.at(arena)` or `Ref<T>::from(p, arena)`: a second spelling of the arena's, as a pool's handles have only `p.at(h)`.
- Generation counters in handles and slots: they double a handle to 8 bytes and add a compare to every access. Goose has none either, and a stale handle reads a wrong value of the right type, inside the pool.
