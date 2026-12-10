# Slices

`Slice<T>` in `std::slice`, a pointer and a length with public fields, two registers; `Slice<const T>` read-only, from `as_const()` or a container's `as_slice()`, `as_slice_mut()` writable, as `data()` and `data_mut()`; `s.sort()` and `s.search(k)` from `std::sort`, whose functions stay.

## Decisions

Slices (user decisions, 2026-12-06): `Slice<T>` is planned and built before the compiler port, so that the port does not settle on pointer and count pairs (ROADMAP.md, Completing tier 1). It is held to the standard for new std modules ([SIMD in std](simd-in-std.md)). A write through a `Slice<const T>`, such as `s.sort()` on one, is reported at the call (spec 8.4, since plan `const-type-arguments`).

## Plan choices

Plan choices of `plans/implemented/std-slices.md`, not the user's and open to change: the module meets the standard for new std modules by costing nothing, since a slice has no algorithm of its own, so it has no SIMD angle, no target file and no benchmark, and its parity with C++'s `std::span`, Rust's `&[T]` and Zig's slices is their shared layout, checked by comparing the assembly of a function taking a `Slice<const int>` with one taking a `const int *` and a `size_t`; `data` and `len` are public fields, as `Str`'s are, so a slice is written as a brace list and a zero-initialized one is empty with a null `data`; the read-only form is `Slice<const T>`, reached with `as_const()`, converted implicitly where a slice is the target (plan language-slices), with no separate view type; `at(i)` is a const method returning `T *`, and `std::sort`'s `sort()` is const too, read-only access being the element type's, as with C++'s `std::span`; `at` checks in every build (plan language-slices), and `slice` and `slice_from` do too (plan language-slices-subslicing); `slice` adds `start` only when it is not 0, since C23 leaves `null + 0` undefined; each container's `as_slice()` has the constness of its `data()` and returns the `Slice` of its pointer type; `std::sort` keeps `sort` and `search` over a pointer and a length and adds `sort()` and `search()` methods in an `impl<T: ops::Ord> Slice<T>` of its own; the module is the leaf `std::slice`, which passes on `size_t`, and `std::list` and `std::mem::arena` pass `Slice` on, since `as_slice()` returns it, while `std::sort` does not.

Element access (plan `std-const-element-access`, 2026-12-07, [Element access](element-access.md)): `as_slice()` gives a `Slice<const T>` and `as_slice_mut()` a `Slice<T>`, following `data()` and `data_mut()`, so a function that only reads takes `v.as_slice()` without `as_const()`, which an array no longer needs either, as it converts where a slice is the target (plan language-slices).

Iteration (plan `std-iteration-convention`, 2026-12-08, [Iteration](iteration.md)): `Slice::next()` takes the first element off, so a slice is its own walk, and `iter()` returns a copy.
