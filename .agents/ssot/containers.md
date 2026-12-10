# Containers

`List<T>` and `SmallList<T, C>` in `std::list` (renamed from `Vec` 2026-12-04, not to be confused with the `Vec4f` vector types) with capacity types (`Cap8`); private fields; null allocator means the heap; `OUT_OF_MEMORY` leaves the container unchanged; `pop` returns `(T, bool)`.

## Decisions

Containers (user decisions, 2026-11-22): `std::list` (`lib/std/list.cove`) holds `List<T>` and `SmallList<T, C>`, with private fields read through `len()`, `data()` and `capacity()` (`const` where they only read, except `SmallList`'s `data()`); `SmallList` keeps `sizeof(C)` elements inline in a union with its block pointer, `_cap` 0 meaning inline, with 32-bit `_len` and `_cap`; the capacity type `C` stands in for integer generic parameters, and std has `Cap4`, `Cap8`, `Cap16` and `Cap32`; each container keeps a `const Allocator *`, null meaning `mem::heap` (the rule for all of std), so a zero-initialized one is empty, and calls it only to grow, through `grow()`, and to free, passing `alignof(T)`, so elements of any alignment work; `reserve(n)` is exact and `push` doubles the length, at least `MIN_CAPACITY` (4); failures return `OUT_OF_MEMORY`, leaving the container unchanged, and `std::list` passes on `Error`; `at(i)` checks only with a debug `assert`; `pop` returns `(T, bool)`.

Names (user decision, 2026-12-04): the growable array is `List<T>` and the one with inline capacity `SmallList<T, C>`, in the module `std::list` (`lib/std/list.cove`, [docs/std/list.md](../../docs/std/list.md)). They were renamed from `Vec<T>`, `SmallVec<T, C>` and `std::vec` so that the container is not confused with the vector types of `std::types::vector` (`Vec2f` to `Vec4u`, `Vec16u8` to `Vec4f64`), which keep their names. Fields, methods, the capacity types and behaviour did not change.

## Plan choices

Plan choices, not the user's and open to change: exact `reserve`, `SmallList`'s 32-bit length, the capacity types and `grow`'s form (`[[gnu::noinline]]`, taking and returning values), while the growth path being separate with no escaping `self` is the user's. From the std-list-rename plan (2026-12-04), not the user's: no alias for the old names; Cove is pre-release, so `import std::vec;` gets module search's `cannot find module 'std::vec'` error. From plan `std-slices` (2026-12-06), not the user's: `List` and `SmallList` give their elements in use as a `Slice<T>` with `as_slice()`, with the constness of `data()`, and `std::list` passes `Slice` on ([Slices](slices.md)).
