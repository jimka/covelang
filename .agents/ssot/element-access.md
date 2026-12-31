# Element access

A container's plain accessors (`at`, `data`, `get`, `as_slice`, `last`) are const and read-only, their `_mut` twins writable; a view's follow its element type; writes through a read-only one are errors.

## Decisions

Const element access (user decisions, 2026-12-06): const methods are settled in tier 1, before the compiler port depends on the accessors (ROADMAP.md, Completing tier 1); earlier std choices are not fixed, "as long as we have good and performant results for the operations, it's fine"; accurate information first, so the API makes the compiler catch writes through a const container. The plain-name and `_mut` naming is kept rather than a language feature ("keep the read-only plan"), and the compiler plan `const-type-arguments` lands after this one, which does not wait for it.

## Plan choices

Plan choices of `plans/implemented/std-const-element-access.md`, not the user's and open to change: an accessor that gives the address of a container's elements, or of one element, is a const method returning `const T *` or `Slice<const T>` under the plain name, and its writable twin is not const, returns `T *` or `Slice<T>` and adds `_mut`, a suffix in every case, `as_slice_mut` included. The pairs: `List` and `SmallList` `data`/`data_mut`, `as_slice`/`as_slice_mut`, `at`/`at_mut`, `last`/`last_mut`; `Pool` `at`/`at_mut`; `Map` `get`/`get_mut`; `String` `data`/`data_mut`, `as_str` unchanged; `arena::Builder` `data`/`data_mut`, `as_slice`/`as_slice_mut`; `Arena` `at`/`at_mut`, over a `Ref`. A view (`Str`, `Slice<T>`) does not own its elements, so its accessors are const and give its element type's pointer. The read-only side keeps the plain names, since reads are most calls. Writes through a read-only result are left to the C compiler, which reports them at the Cove line through `#line`. `Map::get` and `get_mut` have separate bodies rather than a cast from one to the other, since a cast from `const V *` to `V *` draws `-Wcast-qual`, an error under `tests/run.sh`'s strict flags. Inside std, every method that is not const calls the writable twins. `Map::insert` keeps returning a `V *`, as a method that changes the map, and `Arena::mark()` stays a const method returning `char *`, a position for `reset`, not element access. Calling a `_mut` twin on a const receiver is Cove's error, whose hint names the plain accessor ([Const methods](const-methods.md), plan `mut-twin-const-hint`).

Iteration (plan `std-iteration-convention`, 2026-12-08, [Iteration](iteration.md)) applies the rule to walks: `Map` and `Set` have `iter()`, const and read-only, and `iter_mut()`; `List` and `SmallList` have `iter()` as `as_slice()` and `iter_mut()` as `as_slice_mut()`.

Subscripts (plans `list-indexing` and `container-indexing`, 2026-12-27, [Arrays as slices](array-slices.md)): `c[i]` on a `List`, a `SmallList`, a `SegmentedList` or a `Deque` calls `at_mut`, or `at` on a `const` one, and `c[a:b]` on the first two takes `as_slice_mut` or `as_slice` in the same way. The two methods are functions of trait impls, std::slice's `AsSliceMut` and `AsSlice`, by which a container is also a slice argument (plan `slice-argument-conversion`, 2026-12-31).

Unchecked access (plan `unchecked-access`, 2026-12-27, [Arrays as slices](array-slices.md)): the same four containers have the read-only `at_unchecked(i)` and the writable `at_unchecked_mut(i)`, which return what `at` and `at_mut` do and check the index in debug builds only.

Deques (plan `std-ring-buffer`, 2026-12-08, [Deques](deques.md)): `Deque` has the read-only `at(i)`, `as_slices()` (two `Slice<const T>`) and `iter()`, and the writable `at_mut(i)`, `as_slices_mut()`, `iter_mut()` and `make_contiguous()`, which returns a `Slice<T>`.

Segmented lists (plan `std-segmented-list`, 2026-12-06, [Containers](containers.md)): `SegmentedList` has the read-only `at(i)` and `iter()` and the writable `at_mut(i)` and `iter_mut()`; `push` returns the new element's writable address, as a method that changes the list.

Ordered maps and sets (plan `std-ordered-map`, 2026-12-08, [Ordered maps and sets](ordered-maps.md)): `OrderedMap` has the read-only `get`, `first`, `last`, `iter()` and `iter_from(k)` and the writable `get_mut`, `iter_mut()` and `iter_from_mut(k)`, with separate bodies as `Map`'s; `insert` returns the value's writable address, as a method that changes the map; `OrderedSet` has `contains`, the read-only `first`, `last`, `iter()` and `iter_from(k)`, and the writable `iter_mut()` and `iter_from_mut(k)`.

## Known gaps

None known.
