# Pools

`Handle<T>` (32 bits) and `Pool<T>`; no generation counters; access checked by a debug `assert` only.

## Decisions

Pools (user decisions, 2026-11-22): `std::pool` (`lib/std/pool.cove`) holds `Handle<T>`, a typed 32-bit handle resolved through its pool (`p.at(h)`) that copies freely, and `Pool<T>`, a slot pool; no generation counters, so a stale handle reads whatever now lives in its slot, the right type and a wrong value, never memory outside the pool until `free()`; a pool keeps a `const Allocator *`, null meaning `mem::heap`, so a zero-initialized one is empty; access is checked by a debug `assert` only; a failed allocation returns `OUT_OF_MEMORY`, which the caller must use; methods over private fields, as in the rest of std; `std::pool` passes on `Error`; `add` is written `inline`, a hint like `List::push`'s (user decision, 2026-11-22).

## Plan choices

Plan choices, not the user's and open to change: `_id` is the slot index plus one, so a zero-initialized handle is null, compared through `impl<T> ops::Eq for Handle<T>`; the slots are a `List<_Slot<T>>` (`_Slot<T>` a union of the item and the next free id) with a free list headed by `_free` that `add` reuses last removed first; `add` reuses a free slot only when its id is inside the array, one compare per `add`, so that stale writes and double removes cannot make it write outside the array; `at(h)` and `remove(h)` index with `(size_t)h._id - 1` through `List::at` and its `assert`; `add` returns `(Handle<T>, Error)`, `OUT_OF_MEMORY` also at `UINT32_MAX` slots.

Element access (plan `std-const-element-access`, 2026-12-07, [Element access](element-access.md)): `at(h)` returns a `const T *`, and `at_mut(h)`, not const, a `T *`; `add` and `remove` reach the slots through `List`'s `data_mut()` and `at_mut`, so `remove`'s debug assert names `at_mut`.

## Known gaps

- No iteration: a slot does not record whether it is in use ([Iteration](iteration.md)).
