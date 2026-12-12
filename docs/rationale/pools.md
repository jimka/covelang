# Pools

**Why.** `std::pool` gives linked structures 4-byte links. A `Handle<T>` is a slot index into a `Pool<T>`, so a tree node with two links and an `int` shrinks from 24 to 12 bytes. The prototype of the research report `goose-performance` measured links of that size as self-relative offsets. They halved a list's nodes. The list's traversal was 2.4 times faster where that brought the list under the L3 cache, 1.26 times at 64 MB, and no faster when walked in order, in noisy runs. Handles were not measured against pointers.

A step through a handle reads the slots' pointer and the link. Unlike an offset from the link's own address, a handle stays correct when the node is copied.

**Cost.** A `Pool` is 40 bytes on 64-bit targets, and its slots are each the item's size rounded up to a multiple of 4. `at(h)` reads the slots' pointer and indexes from it, and each `add` compares the free list's head with the slots' count.

**Not chosen.**

- Self-relative references (`Rel32<T>`, an offset from the field's own address): copying the struct or calling a method on a temporary receiver breaks them silently. Cove cannot forbid either (NOTES.md, "Types that cannot be copied").
- Generation counters in handles and slots: they double a handle to 8 bytes and add a compare to every access. Goose has none either, and a stale handle reads a wrong value of the right type, inside the pool.
