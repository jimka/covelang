# Deques

`Deque<T>` in `std::deque`: one ring buffer, power-of-two capacity, front index and length; growth resizes and moves the shorter run; `as_slices` gives the two runs; no SIMD.

## Decisions

Deques (user decisions, 2026-12-06): a ring buffer gets a plan in tier 1 (ROADMAP.md, Completing tier 1, New modules); the user answered the plan's questions with "go with the recommendations": the names `std::deque` and `Deque<T>`; no inline-storage `SmallDeque` for now; `reserve(n)` rounds up to a power of two; a plan that adds a `bench/compare` work adds only its own rows to `docs/performance/results.md`, and a Zig row where Zig's standard library has a counterpart. The standard for new std modules applies: the fastest strategy known, parity or better against the common C, C++ and Rust implementations, measured with `make bench-compare`, and target files where measurements say they pay ([SIMD in std](simd-in-std.md)).

## Plan choices

Plan choices of `plans/implemented/std-ring-buffer.md` (2026-12-06), not the user's and open to change:

- The name `std::deque` and `Deque<T>`, the name C++, Java, Python and Rust give a double-ended queue; `Ring<T>` in `std::ring` was the alternative.
- The layout: a block of power-of-two capacity, a front index and a length, an index wrapped with a mask; 40 bytes. In the plan's C measurements (its table A) it took 0.97 ns a pop on a queue at steady size and 0.46 ns a random read, against 1.33 to 1.38 and 0.56 for Rust's any-capacity layout wrapped by a compare and subtract; free-running head and tail counters measured the same but need a null test besides the full test.
- `reserve(n)` rounds up to the smallest power of two from `MIN_CAPACITY` (4) holding `n`, so a deque may hold up to twice what was reserved.
- Growth resizes the block with the allocator's `resize`, then moves the shorter run of a ring that wraps (Rust's `handle_capacity_increase`), through a module-level `_grow` that takes and returns values, so the deque's address does not escape, as `list::_grow`.
- `make_contiguous()` moves without allocating, by the cheapest of three moves as Rust's does; the third, when fewer slots are free than either run holds, rotates in place with `_rotate_bytes`, a byte block swap (Gries and Mills) that clang vectorizes, one non-generic function for every copy.
- `d[i]`, `at` and `at_mut` check their index in every build (user decision, 2026-12-27, [Arrays as slices](array-slices.md)): with the check a random read in 100,000 took 0.51 ns against 0.40 without it, so it is behind the C ring, which checks nothing (measured for plan `container-indexing` on a machine doing other work). `at_unchecked` and `at_unchecked_mut` leave the check to debug builds, for an index already proven.
- `at`, `as_slices` and `iter` are const and read-only, with the writable twins `at_mut`, `as_slices_mut` and `iter_mut` ([Element access](element-access.md)); `make_contiguous` changes the deque and returns `Slice<T>`; `runs()` is public.
- The walk `deque::Iter<E>` holds the two runs as `Slice<E>` and takes each element with `Slice::next()`; it stays scalar, so bulk work loops over `as_slices()`'s runs ([Iteration](iteration.md)).
- No target files and no `portable` submodule: every operation is one load or store, an add and a mask, or glibc's `memcpy`/`memmove`, which choose their vector code at run time.
- No fixed-capacity inline variant.
- `bench/compare/source/deque_test.cove` compares a queue at steady size of 1,000, 100,000 pushes at each end with growth, and random reads in 100,000, against a C ring buffer (`c_ring.h`), libstdc++'s `std::deque`, Rust's `VecDeque` and Zig's `Deque` ([Benchmarks](benchmarks.md)); the parity target is a ratio of 1 or more against each. The run of 2026-12-10 at commit 4794612f met it against `std::deque`, `VecDeque` and `Deque` in every row of both flag sets (1.09 to 3.34 in the release profile), and against the C ring on the queue and the pushes (1.23 to 1.46 in the release profile); on random reads the C ring, the same load, add and mask, was level (0.993 to 1.03), before `at` checked its index in release builds. In the runs of 2026-12-30 `at` read 0.862 and `at_unchecked` 0.997 there at default flags. std's pushes at the back take one of two levels from build to build, about 29 or 38 µs, so their ratios depend on the level (`docs/performance/limits.md`).

## Known gaps

- No fixed-capacity inline variant (`SmallDeque<T, C>`): a deque always allocates its block; `reserve` once gives a bounded queue with one allocation.
- The deque's speed on AArch64 is unmeasured; it has no target files, so only the C compiler's code differs.
- Boost's `circular_buffer` and the Rust crates `ringbuf` and `circular-buffer` were not measured: Boost is not installed and the crates are not in cargo's offline cache.
