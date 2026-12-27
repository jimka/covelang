# Pools

`Handle<T, I = uint32_t>` (32 bits by default, 64 with `uint64_t`) and `Pool<T, I = uint32_t>`; no generation counters; access checked by a debug `assert` only; no segmented links.

## Decisions

Pools (user decisions, 2026-11-22): `std::pool` (`lib/std/pool.cove`) holds `Handle<T>`, a typed 32-bit handle resolved through its pool (`p.at(h)`) that copies freely, and `Pool<T>`, a slot pool; no generation counters, so a stale handle reads whatever now lives in its slot, the right type and a wrong value, never memory outside the pool until `free()`; a pool keeps a `const Allocator *`, null meaning `mem::heap`, so a zero-initialized one is empty; access is checked by a debug `assert` only; a failed allocation returns `OUT_OF_MEMORY`, which the caller must use; methods over private fields, as in the rest of std; `std::pool` passes on `Error`; `add` is written `inline`, a hint like `List::push`'s (user decision, 2026-11-22).

Link widths from the start (user decisions, 2026-12-16, [research/relative-pointers.md](../../research/relative-pointers.md) sections 8.3 and 10): std offers every path at once, so that programs do not build their own variants first: a 32-bit link from one base (`Handle<T>`, and `Ref<T>` in [Memory](memory.md)), the same types over a 64-bit index for one pool or arena past 4G objects or 16 GiB, and plain pointers. The width is a defaulted type parameter, `Pool<T, I: Index = uint32_t>` and `Handle<T, I: Index = uint32_t>`, so `Pool<T>` keeps its meaning; it needs type-parameter defaults ([Generics](generics.md)) and an `Index` trait that std implements for `uint32_t` and `uint64_t`, since a generic body cannot cast or compare a type parameter (spec 8.4). Implemented by plan `std-link-widths` (2026-12-18).

No segmented links (user decision, 2026-12-16, [research/relative-pointers.md](../../research/relative-pointers.md) sections 5.6 and 8.3): std offers no 32-bit link whose top bits pick its base from a table. It saves neither time nor memory: on a list in L1 it took 2.87 times a pointer's time, and 1.14 times where halving the links should make it faster; it was never faster than pointers on large data; and its 32 bits reach no further than a one-base link's, 2^32 times its unit.

## Plan choices

Plan choices, not the user's and open to change: `_id` is the slot index plus one, so a zero-initialized handle is null, compared through `impl<T, I: Index> ops::Eq for Handle<T, I>`; the slots are a `List<_Slot<T, I>>` (`_Slot<T, I>` a union of the item and the next free id) with a free list headed by `_free` that `add` reuses last removed first; `add` reuses a free slot only when its id is inside the array, one compare per `add`, so that stale writes and double removes cannot make it write outside the array; `at(h)` and `remove(h)` index the slots' `data()` with `h._id.as_size() - 1` after an `assert` of `Pool`'s own (plan `list-indexing`, 2026-12-27, since `List::at` checks in every build); `add` returns `(Handle<T>, Error)`, `OUT_OF_MEMORY` also when the new slot's id does not fit in `I`, at `UINT32_MAX` slots by default.

Link widths (plan `std-link-widths`, 2026-12-18), not the user's and open to change: `mem::Index` has two methods, `as_size()` and `set_size(n)`, with `inline` impls for `uint32_t` and `uint64_t` in `std::mem`, and a limit is found by the round trip: after `set_size(n)`, `as_size()` differs from `n` when it does not fit, so `Index` needs no maximum and a test's 16-bit impl reaches its limit the same way; `_free` and `_len` are `I`s too, so a 64-bit pool is 48 bytes; `index()` returns an `I`, `UINT32_MAX` for the null handle by default; `_Slot<T, I = uint32_t>` takes a default so its white-box size checks keep compiling; inside the impls every handle and slot names `I`. A walk over `Handle<T>` compiles to the same instructions as before, and `pool_test`'s benchmarks stay within 3% of their baselines (`add` came out faster).

Element access (plan `std-const-element-access`, 2026-12-07, [Element access](element-access.md)): `at(h)` returns a `const T *`, and `at_mut(h)`, not const, a `T *`; `add` and `remove` reach the slots through `List`'s `data_mut()`.

## Known gaps

- No iteration: a slot does not record whether it is in use ([Iteration](iteration.md)).
