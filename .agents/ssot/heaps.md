# Heaps

`Heap<T>` in `std::heap`, least first by `ops::Ord`, a 4-ary heap with Floyd's `pop` in a `List`; the same steps over a `Slice`, by `ops::Ord` or an `inline` comparator (`_with`); `Reverse<T>`; `sort()` in place; no decrease-key, no SIMD.

## Decisions

Heaps (user decisions, 2026-12-06): a binary heap or priority queue gets a plan in tier 1 (ROADMAP.md, Completing tier 1, New modules); the user answered the plan's questions with "go with the recommendations": least first, with `heap::Reverse<T>` for the greatest first; the names `std::heap` and `Heap<T>`; `ops::Ord` only for now, `_with` variants once std-sort-with is in. The standard for new std modules applies, verbatim: "When doing new modules. We should always take a look at what's the fastest possible strategy out there, and try to hit parity or better. We compare performance against common implementations like we did when working on the simd pass. Modules should have a standard implementation as well as performance enhanced with (for example) simd instructions through arch specific files."

Comparator steps (user decision, 2026-12-08): yes to a follow-up plan that adds `heapify_with`, `push_last_with` and `pop_to_last_with` over a `Slice`, after the 2026-12-06 decision that `_with` variants follow std-sort-with.

## Plan choices

Plan choices of `plans/implemented/std-binary-heap.md` (2026-12-08), not the user's and open to change:

- `Heap<T>` is one private field, a `List<T>` in heap order, so `make`, a zero-initialized heap, `reserve`, `clear`, `free` and `OUT_OF_MEMORY` behave as `List`'s do, as `Pool<T>` keeps its slots in a `List`. The steps are public over a caller's `Slice<T>` as `heap::heapify`, `heap::push_last` and `heap::pop_to_last`, as C++'s `std::make_heap`, `std::push_heap` and `std::pop_heap` are; `_sift_up`, `_sift_down` and `_least_child` are exported because the generic copies call them (spec 8.1), named with `_` (`plans/implemented/std-internal-names.md`).
- 4 children per node, the least found by a tournament of selects two compares deep, and Floyd's `pop`, the free place moved to a leaf, then the last element up. In a C prototype 4 children were the fastest of 2, 4 and 8 in nearly every workload (100,000 random `uint32_t`s pushed and popped in 27.7 ns per element against 36.7 binary and 46.6 with 8; a pop and push on 100,000 pairs in 39.9 ns against 63.2 binary), and Floyd's `pop` made 21% fewer comparisons on identifier keys (23.2 against 29.5 per pop) at a time within 5% of the plain way on cheap keys.
- Least first by `ops::Ord`; `Reverse<T>` in `std::heap`, measured as fast as the plain type (0.97 to 1.01 times its time).
- `sort()` sorts in place with `sort::sort`, which leaves an ascending array, itself a heap, so the heap keeps its block and allocator; no `into_sorted` or `into_list`, which would need `List` to expose its allocator. ipnsort on 100,000 ints took 0.36 to 0.39 times the time of popping them all.
- No decrease-key, which would cost every user a table of places; searches push again and skip stale entries. No replace-top: 1.02 and 0.99 times the time of `pop` then `push` on 1,000 and 100,000 pairs.
- No SIMD and no target files: a vector minimum of the children was slower than the scalar tournament in every case measured at `-march=x86-64-v3` (SSE4.1 over 4 children 21.8 ns a pop and push on 1,000 keys and AVX2 over 8 children 23.0, against 18.4 scalar; 31.2 and 42.4 against 27.0 on 100,000).
- `peek()`, `as_slice()` and `iter()` are const and read-only (`const T *`, `Slice<const T>` in heap order), with no `_mut` twin and no `iter_mut()`, since a write could break the order ([Element access](element-access.md), [Iteration](iteration.md)).
- `push_last` and `pop_to_last` check in every build that the slice is not empty, and abort with the caller's line (user decision, 2026-12-27, [Asserts](asserts.md)); until then a debug `assert` did.
- `std::heap` passes on `size_t`, `Error`, `List` and `Slice`.
- `bench/compare/source/heap_test.cove` compares push then pop of 100,000 ints and of 32-byte records, and a hold of 1,000 and of 100,000 pairs (each pop's key raised and pushed back, ten times the size), with `std::priority_queue`, Rust's `BinaryHeap` and Zig's `PriorityQueue`; the parity target is std at or below the fastest contender on every work ([Benchmarks](benchmarks.md)), which the run of 2026-12-10 at commit 4794612f met in every row of both flag sets: in the release profile Rust's `BinaryHeap`, the fastest contender, took 1.05 to 1.53 times std's time, `priority_queue` and `PriorityQueue` 1.57 to 2.34 times.

Plan choices of `plans/implemented/std-heap-with.md` (2026-12-08), not the user's and open to change:

- Each `_with` step takes `inline int (*compare)(const T *, const T *)` last, read only by whether it is negative, as `sort_with`'s, so a comparator written for `sort::sort_with` orders a heap too.
- One set of steps: `heapify`, `push_last` and `pop_to_last` are the `_with` steps by `sort::less<T>`, and `_sift_up`, `_sift_down` and `_least_child` take the comparator. Their copies compiled to the same instructions as before for `int`, `Str` and a 32-byte record in the plan's prototype (clang 20, `-O2`), and the 28 heap functions of `tests/std`'s release test executable to the same instructions as before the change; `pops_100000_ints_to_last_with` measured the `_with` steps by a descending comparator at 0.999 to 1.004 times the plain steps' time (2.68 to 2.78 ms each, three runs of `cove test --bench`, 2026-12-08, Ryzen 9 7900).
- The checks are in the twins of the `_with` steps, `_push_last_with` and `_pop_to_last_with`, which the twins of the plain steps call with the caller's place.
- `Heap<T>` takes no comparator: a stored one is an indirect call per comparison, and a key type's `ops::Ord` or a `List` with the `_with` steps gives other orders.
- No `bench/compare` work and no `docs/performance/results.md` row: the `_with` steps run the code that `Heap`'s rows already measure.

## Known gaps

- The arity and Floyd's method were measured on x86-64 only; AArch64 runs only under QEMU on this repository's machines.
- Boost.Heap's `d_ary_heap` and the Rust crate `dary_heap` were not measured: neither is installed or in cargo's offline cache.
