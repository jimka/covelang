# Sorting

**Why.** `std::sort` is generic over `ops::Ord`, so each element type gets a copy whose comparison is C's `<` or a direct call of the type's `compare`. The C compiler inlines that call, where `qsort` calls a function pointer per comparison.

`sort::sort_with` sorts by a comparator, a pointer to a function. `sort::search_with` searches by one between an element and a key of any type. Each function passed gets its own copy (spec 8.5), so a comparator of the calling module, or any with link-time optimization, inlines as `<` does.

The sort sends short ranges to ipnsort's sorting networks, whose comparators are selects rather than branches, then to insertion and a merge of the two halves.

`sort::sort_stable` ports driftsort, Rust's stable sort. It does four things:

- It finds the runs already in order, or leaves short stretches as unsorted runs while the scratch holds two of them.
- It merges the runs in powersort's order.
- It sorts the unsorted runs by a stable quicksort through the scratch.
- Below 33 elements, it runs a small sort of 4- and 8-element networks, insertion and a bidirectional merge.

| Work | std | Other | Measured in |
| --- | --- | --- | --- |
| `sort`, 100000 random `int`s | 850810.25 ns, 7.41 times faster | glibc's `qsort`: 6305286.00 | [How std compares](../performance/results.md), default flags |
| `sort_with`, 100000 random `int`s descending | 853408.25 ns | C++'s `std::sort` with a lambda: 3195155.50 | the same, each pair together |
| `sort_with`, 100000 random `int`s descending | 837795.69 ns | Rust's `sort_unstable_by`: 810703.38 | the same, each pair together |
| `sort`, 30 random `int`s | 58 ns | the sort before the networks, which insertion-sorted ranges of up to 20: 200 | std's `sorts_30_ints` benchmark, 2026-12-06, Ryzen 9 7900 |

[How std compares](../performance/results.md) times `sort_stable` on 100000 random `int`s against three other sorts, each pair together, at default flags:

| Compared with | `sort_stable` | The other sort |
| --- | --- | --- |
| Rust's `sort` | 1122820.62 ns | 1104387.88 ns |
| C++'s `std::stable_sort` | 1118846.19 ns | 2404973.75 ns |
| `qsort` | 1130163.50 ns | 6296050.00 ns |

Its prototype was faster than Rust's `sort` on 32-byte records (Rust's time 1.05 to 1.16 times its own) and on strings (1.00 to 1.05), in plan `std-stable-sort`'s measurements (2026-12-06, Ryzen 9 7900).

**Cost.** `sort::sort` allocates nothing. It nests at most `2 * floor(log2 n) + 1` partitioning calls, the last of which turns to heapsort. It takes a buffer of 32 elements, at most 4,096 bytes, on the stack for its small sort. Each module that sorts a type holds a copy of the sort for it.

`sort::sort_stable` needs a scratch of up to `n` elements, at least `n - n / 2`:

- below 8 elements none, since it inserts;
- then a 4,096-byte stack buffer when that holds the scratch;
- else one allocation and one free, through the caller's allocator or `mem::heap`.

On one run, ascending or strictly descending, it makes `n - 1` comparisons. `sort::sort_stable_scratch` takes the caller's buffer and allocates nothing. It checks the buffer's size in every build, as one too short would be written past its end; the compare did not show in the time of a sort of 8 or 20 elements (plan `std-release-checks`, 2026-12-27).

**Not chosen.**

- Methods on `Slice` beside the functions, such as `s.sort()`, which std had until 2026-12-29: one operation had two forms. An array does not convert to a receiver, so the method did not work on the most common case, `values.sort()`.
- `sort::sort` taking a pointer and a length, as `qsort` does and as it did at first: the length is written by hand beside an array that has one. The slice compiles to the same instructions.
- An in-place stable sort, Zig's block sort after WikiSort or Go's `SortStableFunc`: it needs no buffer, but moves the elements many more times than a buffered merge. `OUT_OF_MEMORY` with the elements unchanged, or `sort_stable_scratch`, covers the case where memory is short.
- Insertion up to 20 elements, as Rust's stable sort does: from 12 to 20 `int`s it took 1.37 to 1.96 times the small sort's time in plan `std-stable-sort`'s measurements (2026-12-06, Ryzen 9 7900). So the stable sort inserts only below 8.
- Glidesort, driftsort's predecessor: faster on some inputs, but several times the code, which is why Rust replaced it with driftsort.
- A merge sort alone, timsort's or powersort's: it merges random input that driftsort sorts by a stable quicksort.
- A vector sort for arithmetic keys in `sort`'s small sort, AVX-512 or Neon: it needs the element type, which needs specialisation (spec 8).
- A plain function-pointer comparator for `sort_with`, without `inline`: one copy of the generic would serve every comparator of an element type, so the C compiler would inline it only while a module used one. A typed comparator trait needs traits with type parameters, which Cove does not have.
