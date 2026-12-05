# Sorting

`std::sort`: an unstable `sort` after ipnsort and a branchless binary `search`, generic over `ops::Ord`, over a pointer and a length; no stable sort yet; `small_sort` stays insertion, sorting networks deferred.

## Decisions

Sorting (user decisions, 2026-11-26, ROADMAP.md's tier 1 row): an unstable sort after ipnsort, a stable sort after driftsort if wanted, and a branchless binary search, monomorphized so that the comparison inlines, each function's cost stated; std's zero-cost rule, a caller paying only for what they use. No SIMD before the SIMD pass over tier 1 (user decision, 2026-11-26, [SIMD in std](simd-in-std.md)): sorting networks or a vector sort for arithmetic keys come then, in a small-sort leaf module under `std::sort` with a `portable` submodule, behind `small_sort`'s signature. `sort` orders by `ops::Ord` only, over a pointer and a length as `qsort` does; a custom comparator waits for traits with type parameters (user decision, 2026-12-04). Sorting networks in `small_sort` are deferred (user decision, 2026-12-05, `plans/implemented/std-simd-pass-leaves.md`): a 16-element network sorted 1.8 to 2.2 times as fast as insertion on arithmetic keys, but a small sort for every length from 2 to 20 (networks on the halves, insertion, a bidirectional merge) was 15% faster at 20 `uint32_t`, 6% slower at 12, 13% slower on 12 `Str`, 2% faster on 1,000 `uint32_t`, 24% faster on 100,000 and 3% slower on 100,000 `Str`, and a vector sort needs the element type, which needs specialisation.

## Plan choices

Plan choices, not the user's and open to change (plan `std-sort`): `data` may be null when `n` is 0; no stable sort, since the compiler port sorts unique keys and `sort` is deterministic; `search` returns `(index, found)`, the first index not less than the key, as Go's `slices.BinarySearch` does, its select kept branchless by `__builtin_unpredictable`; the names `sort::sort` and `sort::search`, a later stable sort being `sort::stable`; ipnsort's run check, depth limit of `2 * floor(log2 n)` levels before `heapsort`, pseudo-median pivot from 64 elements, equal-pivot step and branchless cyclic Lomuto partition are kept, its sorting networks, bidirectional merges and branchy partition for elements above 96 bytes left out; `SMALL_SORT` is 20 (Rust's value; 16 to 24 measured within 7% of one another) and `PSEUDO_MEDIAN` 64; the steps `quicksort`, `pseudo_median`, `median3`, `partition_less`, `partition_not_greater` and `swap` are exported, since a copy of a generic that is not `static` may not use a `static` function of its module (spec 8.1).

## Known gaps

- A custom order needs an `impl ops::Ord` on the element type, or on a struct that composes it, until traits take type parameters (spec 3.3) or a function pointer comparator inlines reliably: one passed to a copy is inlined only while it is the only comparator that copy gets in its module.
- A type-specific small sort, such as a vector sort for integer keys, needs specialisation, which spec 8 defers.
