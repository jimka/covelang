# Containers

`Vec<T>` and `SmallVec<T, C>` with capacity types (`Cap8`); private fields; null allocator means the heap; `OUT_OF_MEMORY` leaves the container unchanged; `pop` returns `(T, bool)`.

## Decisions

Containers (user decisions, 2026-11-22): `std::vec` (`lib/std/vec.cove`) holds `Vec<T>` and `SmallVec<T, C>`, with private fields read through `len()`, `data()` and `capacity()` (`const` where they only read, except `SmallVec`'s `data()`); `SmallVec` keeps `sizeof(C)` elements inline in a union with its block pointer, `_cap` 0 meaning inline, with 32-bit `_len` and `_cap`; the capacity type `C` stands in for integer generic parameters, and std has `Cap4`, `Cap8`, `Cap16` and `Cap32`; each container keeps a `const Allocator *`, null meaning `mem::heap` (the rule for all of std), so a zero-initialized one is empty, and calls it only to grow, through `grow()`, and to free, passing `alignof(T)`, so elements of any alignment work; `reserve(n)` is exact and `push` doubles the length, at least `MIN_CAPACITY` (4); failures return `OUT_OF_MEMORY`, leaving the container unchanged, and `std::vec` passes on `Error`; `at(i)` checks only with a debug `assert`; `pop` returns `(T, bool)`.

## Plan choices

Plan choices, not the user's and open to change: exact `reserve`, `SmallVec`'s 32-bit length, the capacity types and `grow`'s form (`[[gnu::noinline]]`, taking and returning values), while the growth path being separate with no escaping `self` is the user's.
