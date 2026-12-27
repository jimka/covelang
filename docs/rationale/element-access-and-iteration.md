# Element access and iteration

**Why.** A container's accessors give read-only pointers from const methods under their plain names (`v.at(i)`, `v.data()`, `m.get(k)`, `v.as_slice()`). Writable ones come from `_mut` twins (`v.at_mut(i)`, `m.get_mut(k)`), as Rust's `get` and `get_mut` do, since Cove has no overloading for C++'s const overloads (spec 3.2). So a `const List<T> *` parameter keeps the callee from changing the elements: a write through one is an error. `v[i]` on a list or a deque calls `at` or `at_mut` by whether the container is `const` ([Arrays as slices](arrays-as-slices.md)). A view's accessors give its element type's pointer, as C++'s `std::span<T>` does: a `Slice<const T>` is the read-only slice.

Every container is walked the same way. `iter()` returns a walk, a struct of a few words. Its `next()` returns each element's address, then null, as Zig's iterators return an optional pointer. A `BitSet`'s elements are integers with no address, so its `next(&i)` writes each one to `i` and returns true, then false. A walk keeps no pointer to its container, and `next()` tells the C compiler that an address it returns is not null. So at `-O2` a map walk is Abseil's and hashbrown's loop over a group's mask, and a slice walk is an index loop, vectorized.

**Cost.** The read-only accessors compile to the same instructions as the writable ones they replaced, since `const` is dropped when the C compiler lowers. Five functions over `List`, `Map`, `Pool` and `String` were compared at clang 20 `-O2` (2026-12-07). A generic container's `_mut` twin has a copy only in the modules that call it, while `String::data_mut`, `inline` in the header, costs nothing where it is not called.

A walk costs its copy. A map walk loads each group of control bytes once, 16 on x86-64 and 8 elsewhere. With 2,500 entries left by removals in a table of 16,384 slots, in plan std-iteration-convention's prototype, that took 0.64 ns an entry, against 1.70 for the walk a byte at a time it replaced (2026-12-06, Ryzen 9 7900).

**Not chosen.**

- Const accessors that return `T *`, std's first version: a `const` container did not protect its elements, so a function taking a `const List<int> *` could change them.
- A result qualifier that follows the receiver's, as D's `inout` or C++23's explicit object parameter allow: a language feature for a handful of one-line pairs. C's `const` does not reach through a struct's pointer field.
- The writable accessor under the plain name, with a `const_` or `c` name for reads: reads are most calls, so they would get the longer name.
- Zig's shallow constness, where a `const` container's elements stay writable: that is std's first version.
- A cursor passed by address (`m.next(&at)`), std's first form: a `size_t` cannot carry a group's mask, nor an ordered map's node and index.
- A walk that keeps a pointer to its container: a write through an element makes the loop reload the container's fields.
- Callbacks (`m.each(f)`), as Go's range-over-func: without closures, the loop's state would go through a `void *`.
- Iteration for `Pool`: a bit per slot cost every `add` and `remove` 30 to 55% in a C model (2026-12-06), for a walk that most pools never take.
