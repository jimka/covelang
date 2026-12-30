# Heaps and deques

**Why.** `std::heap`'s `Heap<T>` gives the least element first by `ops::Ord`, as the searches, timers and event queues that use a priority queue want it. `Reverse<T>` gives the greatest first. `Heap<T>` is a 4-ary heap, with half the levels of the binary heaps of Rust, libstdc++ and Zig. It finds the least of 4 adjacent children by selects two compares deep. Its `pop` is Floyd's, which moves the free place to a leaf before the last element moves up, saving a compare per level.

| Work | std | Other | Measured in |
| --- | --- | --- | --- |
| 100,000 random `int`s pushed and popped | 2725346.25 ns | Rust's `BinaryHeap`: 3225467.25 | [How std compares](../performance/results.md), default flags, each pair together |
| the same | 2813028.75 ns | `std::priority_queue`: 5300138.50 | the same |
| building a heap of 100,000 pairs, then popping the least and pushing it back with a key no smaller a million times | 37553159.00 ns | `BinaryHeap`: 56161192.00 | the same |

A vector minimum of the children, with SSE4.1 over 4 or AVX2 over 8, was slower than the selects in every case measured in plan `std-binary-heap`'s C prototype (2026-12-06, Ryzen 9 7900). So the module has no target files.

`heapify_with`, `push_last_with` and `pop_to_last_with` take a comparator for the steps over a slice, each function passed getting its own copy as `sort_with`'s does. `heapify`, `push_last` and `pop_to_last` are those steps by `sort::less<T>`. They compiled to the same instructions as before in plan `std-heap-with`'s prototype (2026-12-08, clang 20, `-O2`). `push_last` and `pop_to_last` check in every build that the slice is not empty, as they would otherwise read and write before it. That is a compare a call, about 0.5 ns for a pair of steps that takes 7.7 ns on 16 elements and 14.9 on 1,000 (plan `std-release-checks`, 2026-12-27, Ryzen 9 7900).

`std::deque`'s `Deque<T>` keeps a double-ended queue in one ring buffer of power-of-two capacity, with a front index and a length, so an index wraps with a mask. Rust's `VecDeque` takes any capacity and wraps by a compare and subtract. `Deque<T>` grows by resizing the block and moving the shorter run, through a function that takes and returns values, as `List`'s does.

| Work | std | Other | Measured in |
| --- | --- | --- | --- |
| a queue of 1,000 `int`s, a pop | 0.66 ns | `VecDeque`: 1.35 | [How std compares](../performance/results.md), default flags, each pair together |
| the same | 0.66 ns | `std::deque`: 1.26 | the same |
| 100,000 pushes at the back into an empty deque | 29742.01 ns | `VecDeque`: 43020.87 | the same, a figure that takes one of two levels from build to build ([Limits](../performance/limits.md)) |

`d[i]` checks its index in every build, which a hand-written C ring buffer does not. The rest of a random read is the same instructions. A read from 100,000 `int`s takes 0.51 ns with the check and 0.40 without it, and a loop up to `len()` pays nothing ([the timings](arrays-as-slices.md)). `at_unchecked(i)` leaves the compare out of release builds, for an index already proven ([Which form to use](arrays-as-slices.md#which-form-to-use)).

**Cost.** A `Heap` is a `List`, 32 bytes on 64-bit targets. `push` and `pop` cost O(log₄ n) compares and moves, and allocate only as `List`'s `push` does. Each module that uses a heap of a type holds a copy of its methods.

A `Deque` is 40 bytes on 64-bit targets. A push or pop is a compare, one store or load and two field updates, `d[i]` and `at(i)` a compare, an add and a mask, and growth the allocator's `resize` and at most one copy of the shorter run. `reserve(n)` rounds up to a power of two, so a deque may hold up to twice what was reserved.

**Not chosen.**

- A decrease-key in `Heap`: each element's place would be kept in a second table, a store per level of every `push` and `pop` that every user pays. A search pushes again and skips the stale entry, which a 2007 study (UTCS TR-07-54) found faster for Dijkstra's search than a heap with decrease-key.
- A SIMD minimum of a heap's children: slower than two scalar selects at every size measured, and it needs bare integer keys, not the records a queue holds.
- A comparator inside `Heap<T>`: an `inline` parameter belongs to a call, not a struct, so a stored comparator is a function pointer called at every comparison. A key type with its own `ops::Ord`, as `Reverse<T>`, orders a `Heap` at no cost, and the `_with` steps over a `List` give a queue in any order.
