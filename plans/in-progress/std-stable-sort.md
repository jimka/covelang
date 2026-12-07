---
depends-on: [std-sort-with, std-slices]
---

# Std Stable Sort — Implementation Plan

## Overview

`sort::sort_stable<T>(data, n, alloc)` sorts the `n` elements at `data` and keeps equal elements in their input order. `sort::sort_stable_with<T>(data, n, alloc, compare)` does the same by a three-way comparator, and `sort::sort_stable_scratch<T>(data, n, scratch, scratch_n, compare)` sorts through a buffer the caller supplies. The algorithm is a port of driftsort, the stable sort of Rust's `slice::sort`. All three live in [lib/std/sort.cove](../lib/std/sort.cove) beside the unstable `sort`, and `Slice<T>` gets `s.sort_stable(alloc)` and `s.sort_stable_with(alloc, compare)`. This is the "stable sort after driftsort" of ROADMAP.md's Completing tier 1 ([ROADMAP.md:65](../ROADMAP.md#L65)), which the user put in tier 1 on 2026-12-06.

The plan builds on two plans that land first: [plans/std-sort-with.md](std-sort-with.md), whose `inline` comparator parameter and `_with` naming it reuses, and [plans/std-slices.md](std-slices.md), whose `Slice<T>` impls it extends. It touches only `lib/std/sort.cove`, std's tests, the comparison harness and the documents. There is no compiler change.

A prototype of this design sorted at parity with Rust's `sort` on `int`s (Rust's time 0.963 to 1.00 times std's) and faster than Rust on 32-byte records (1.05 to 1.16) and strings (1.00 to 1.05). It was 1.2 to 2.1 times as fast as C++'s `std::stable_sort` and 2.0 to 5.8 times as fast as glibc's `qsort` on random input (Addendum: Measurements).

**Budget:** at most **310** added lines of code in `lib/std/sort.cove`, by the formula in `## Verification` (the prototype adds 298 to the sort-with prototype's 238). With comments and blank lines about 470. No line in `src/`. Tests, the harness and documents are outside it.

---

## Decisions Made by the User (2026-12-06)

The user answered this plan's questions on 2026-12-06 ("go with the recommendations"); where a section below still asks, this section decides.

- A too-short scratch for `sort_stable_scratch` stays a debug `assert`, as `Pool` and `Arena` do.
- Plan std-sort-with's `inline` parameter is approved, so `sort_stable_with` stays.
- **Benchmark figures:** each plan adds only its own rows to `docs/performance.md` and checks the figures it quotes against them; one full refresh of `docs/performance.md` runs at the end of the implementation stack, so no plan pastes a whole run.
- **Zig rows:** plan bench-compare-zig lands first; a plan that adds a `bench/compare` work also adds the Zig row where Zig's standard library has a counterpart, the fastest one by that plan's rule.

## Architecture Decisions

### A port of driftsort, sharing the unstable sort's steps

The stable sort follows Rust's driftsort step for step ([core/src/slice/sort/stable/](https://github.com/rust-lang/rust/tree/master/library/core/src/slice/sort/stable)). Its main loop scans the input once for runs (stretches already in order). A run of at least about √n elements is kept as found. Shorter stretches become *unsorted runs*, which stay unsorted while two neighbours fit in the scratch buffer together. Runs merge in the order powersort's rule gives. Unsorted runs are sorted by a stable quicksort when they must be merged. Below 33 elements a stable small sort takes over.[^driftsort]

This is the same seam as the unstable `sort`, which ports ipnsort the same way, a step per function, the steps exported because copies call them ([lib/std/sort.cove:135](../lib/std/sort.cove#L135), spec 8.1).[^precedent] The stable sort reuses the unstable sort's steps where driftsort shares them with ipnsort:

| Step | Shared how |
|---|---|
| `find_run` | new, holding the run check that `sort_with` has inline today; both sorts call it |
| `pseudo_median`, `median3` | the stable quicksort's pivot, unchanged |
| `insertion_sort` | inputs below `STABLE_INSERTION` elements, unchanged |
| `bidirectional_merge` | new, holding the loop of `merge_halves`; `merge_halves` and the stable small sort call it |
| `swap`, `less` | unchanged |

The sorting networks `network13` and `network9` are not stable, so the stable small sort uses driftsort's own: `sort4_stable`, `sort8_stable`, insertion and `bidirectional_merge`.

### The comparator form of `std-sort-with`

Every stable step takes `inline int (*compare)(const T *, const T *)` as its last parameter and compares only by `compare(a, b) < 0`, as `sort_with`'s steps do. `sort_stable<T: ops::Ord>` is `sort_stable_with<T>(data, n, alloc, less<T>)`, so the module keeps one set of stable steps.[^comparator]

If the user rejects the `inline` parameter of plan `std-sort-with`, the stable sort follows what that plan then does with its steps. If they keep `T: ops::Ord` and `<`, so does this plan: `sort_stable_with` and the comparator parameters are left out, `sort_stable` calls `sort_stable_buffered` directly, `sort_stable_scratch` orders by `<`, and `Slice` gets only `sort_stable`. The prototype was written that way, so its figures hold either way.

### Names: `sort_stable` and `sort_stable_with`, functions and methods alike

The free functions are `sort::sort_stable` and `sort::sort_stable_with`, and the `Slice<T>` methods carry the same names, as the slices plan proposed. A method has the name of the function it calls, as `s.sort()` has `sort::sort`'s. Every sorting name then starts with `sort`, so an editor's completion offers them together, as Rust's `sort_unstable` and `sort_unstable_by` sit beside `sort`.[^names]

| Form | Unstable | Stable |
|---|---|---|
| by `ops::Ord` | `sort::sort<T>(data, n)` | `sort::sort_stable<T>(data, n, alloc)` |
| by a comparator | `sort::sort_with<T>(data, n, compare)` | `sort::sort_stable_with<T>(data, n, alloc, compare)` |
| caller's buffer | — | `sort::sort_stable_scratch<T>(data, n, scratch, scratch_n, compare)` |
| `Slice<T>` method | `s.sort()`, `s.sort_with(compare)` | `s.sort_stable(alloc)`, `s.sort_stable_with(alloc, compare)` |

`sort_stable_scratch` has no method, to keep the names few.

### The buffer: an allocator, a stack buffer, or the caller's scratch

The stable sort needs a *scratch buffer*: room for elements while it partitions and merges. Driftsort needs at least `n - n / 2` elements of it and runs fastest with all `n`. The scratch's size `want` is Rust's rule: all `n` elements while they take at most `STABLE_FULL` (8,000,000) bytes, never fewer than `n - n / 2`, and never fewer than `STABLE_SCRATCH` (48), which the small sort needs.

`sort_stable_with` takes the scratch from the first of these that applies:

1. Below `STABLE_INSERTION` (8) elements: none; insertion sorts in place.
2. A stack buffer of `STABLE_STACK` (4,096) bytes, when it holds `want` elements.
3. Up to `STABLE_INSERTION_LARGE` (20) elements that the stack buffer cannot hold: none; insertion again, so a short array of large elements is not worth an allocation.
4. A block of `want` elements from `alloc`, or from `mem::heap` when `alloc` is null, freed before the call returns.

| Element | `n` | `want` | Scratch from |
|---|---|---|---|
| `int` | 7 | — | none: insertion |
| `int` | 30 | 48 | the stack, which holds 1,024 |
| `int` | 1,000 | 1,000 | the stack |
| `int` | 1,025 | 1,025 | `alloc`: 4,100 bytes |
| `int` | 3,000,000 | 2,000,000 | `alloc`: 8,000,000 bytes, the `STABLE_FULL` cap above `n - n / 2` |
| `int` | 10,000,000 | 5,000,000 | `alloc`: `n - n / 2`, 20,000,000 bytes |
| 200-byte struct | 20 | — | none: insertion |
| 200-byte struct | 21 | 48 | `alloc`: 9,600 bytes |

`sort_stable_scratch` takes the caller's `scratch` of `scratch_n` elements instead, at least `n - n / 2` and `STABLE_SCRATCH`. It allocates nothing and cannot fail, so a caller that sorts often can keep one buffer.[^both]

### The result: an `Error`, the elements unchanged on failure

`sort_stable` and `sort_stable_with` return `Error`: success, or the allocator's `OUT_OF_MEMORY` in domain `STD`. The block is taken before any element moves, so on failure the elements are as they were, as a container is after a failed growth ([.agents/ssot/containers.md](../.agents/ssot/containers.md)). Must-use makes the caller look at the result, also with the heap. `std::sort` passes on `Error`, as every std module that returns one does, so `sort::Error` needs no other import ([.agents/ssot/errors.md](../.agents/ssot/errors.md)).[^error]

### Short inputs: insertion below 8, the small sort from 8

Driftsort's small sort goes down to 8 elements, where Rust's `sort` insertion-sorts everything up to 20. Below 8, the small sort's copies into the scratch cost more than they save, so insertion takes those. The insertion branch sits in `sort_stable_with` itself, and the stack buffer in a separate `[[gnu::noinline]]` step, `sort_stable_buffered`, so a short sort's frame has no 4 KiB array.[^short]

### Small elements partition 4 at a time

`partition_stable` writes each element once into the scratch, with a select in place of a branch. For elements of up to `STABLE_UNROLL` (8) bytes, its loop is unrolled 4 times by `#pragma clang loop unroll_count(4)`, as driftsort unrolls elements up to 16 bytes. The two loops, unrolled and not, have the same body.[^unroll]

### One depth limit per `driftsort` call

`driftsort` computes the quicksort depth limit, `2 * floor(log2 n)`, once for its own `n` and passes it to every `quicksort_stable` it starts, where Rust computes it from each run's length. When a quicksort reaches the limit, it hands its range to `driftsort` in eager mode, which only small-sorts and merges, so the worst case stays O(n log n).[^limit]

### An order that is not total only rearranges

A comparator that contradicts itself, or a NaN, gives an unspecified order but never an access outside the `n` elements and the scratch, and the elements stay a rearrangement of the input, as for the unstable sort. Each step keeps that rule: the partition and the merges write every element exactly once; `sort4_stable` picks pointers so that each element is copied once, whatever `compare` answers; and where `bidirectional_merge` reports ends that did not meet, its caller copies its source, which holds every element once, back over the destination. Rust panics there instead.

### No SIMD

The stable sort has no target files and no vector code.[^simd] Its partition and merges are already branchless selects, and its bulk copies are `memcpy`, which glibc runs with the widest instructions the processor has. A vector merge network sorts arithmetic keys only, and for those stability cannot be observed, except for `-0.0` beside `0.0` and NaN payloads. That case belongs to the vector small sort that sorting.md already defers until specialisation, after which `sort_stable` on an arithmetic type could call the unstable sort, which took 0.762 times the stable sort's time on 100,000 `int`s.

---

## Public API

`std::sort`, new, with `import std::mem { Allocator };` and `import std::error { Error };`, and the export line widened to `export { size_t, Error };`:

```cove
Error sort_stable<T: ops::Ord>(T *data, size_t n, const Allocator *alloc);
Error sort_stable_with<T>(T *data, size_t n, const Allocator *alloc, inline int (*compare)(const T *, const T *));
void sort_stable_scratch<T>(T *data, size_t n, T *scratch, size_t scratch_n,
                            inline int (*compare)(const T *, const T *));

impl<T: ops::Ord> Slice<T> {
    inline Error sort_stable(const Allocator *alloc);    // sort_stable<T>(self.data, self.len, alloc)
}

impl<T> Slice<T> {
    inline Error sort_stable_with(const Allocator *alloc, inline int (*compare)(const T *, const T *));
}
```

New constants, in the existing `enum : size_t` block: `STABLE_INSERTION` (8), `STABLE_INSERTION_LARGE` (20), `STABLE_SCRATCH` (48), `STABLE_STACK` (4096), `STABLE_FULL` (8000000), `STABLE_MIN_RUN` (64), `STABLE_UNROLL` (8).

New steps, exported because the copies call them, each documented as "a step of `sort_stable`" (or of both sorts):

```cove
inline (size_t, bool) find_run<T>(const T *data, size_t n, inline int (*compare)(const T *, const T *));
inline bool bidirectional_merge<T>(const T *src, T *dst, size_t n, inline int (*compare)(const T *, const T *));
[[gnu::noinline]] Error sort_stable_buffered<T>(T *data, size_t n, const Allocator *alloc,
                                                inline int (*compare)(const T *, const T *));
void driftsort<T>(T *data, size_t n, T *scratch, size_t scratch_n, bool eager,
                  inline int (*compare)(const T *, const T *));
inline size_t next_run<T>(T *v, size_t n, T *scratch, size_t min_run, bool eager,
                          inline int (*compare)(const T *, const T *));
inline size_t logical_merge<T>(T *v, size_t n, T *scratch, size_t scratch_n, size_t left, size_t right, size_t limit,
                               inline int (*compare)(const T *, const T *));
[[gnu::noinline]] void quicksort_stable<T>(T *v, size_t n, T *scratch, size_t scratch_n, size_t limit,
                                           const T *ancestor, inline int (*compare)(const T *, const T *));
inline size_t partition_stable<T>(T *v, size_t n, T *scratch, size_t at, bool not_greater,
                                  inline int (*compare)(const T *, const T *));
inline void merge_runs<T>(T *v, size_t n, size_t mid, T *scratch, inline int (*compare)(const T *, const T *));
inline void small_sort_stable<T>(T *v, size_t n, T *scratch, inline int (*compare)(const T *, const T *));
inline void sort4_stable<T>(const T *src, T *dst, inline int (*compare)(const T *, const T *));
inline void sort8_stable<T>(const T *src, T *dst, T *tmp, inline int (*compare)(const T *, const T *));
inline void insert_from<T>(const T *src, T *dst, size_t n, size_t sorted, inline int (*compare)(const T *, const T *));
```

Changed: `merge_halves` keeps its signature and meaning; its loop moves into `bidirectional_merge`. `sort_with` keeps its signature; its run check moves into `find_run`.

---

## Implementation

The whole module as the prototype has it, with the `inline` parameters, is `/tmp/claude-1000/s/900594461387/scratchpad/plan-std-stable-sort-work/intended/intended_sort.cove`. A scratch directory can be cleared, so the bodies below are the ones that matter. Write each with the doc comment the signatures above describe.

**A run's encoding.** `driftsort` keeps each run as one `size_t`, its length shifted left once with its lowest bit set when the run is sorted: `run << 1 | 1` is a sorted run of `run` elements, `len << 1` an unsorted one, `1` the empty sorted run before the first.

**`sort_stable_with` and `sort_stable_buffered`** (the rule of "The buffer" above):

```cove
Error sort_stable_with<T>(T *data, size_t n, const Allocator *alloc, inline int (*compare)(const T *, const T *)) {
    if (n < STABLE_INSERTION) {
        insertion_sort<T>(data, n, 1, compare);

        return (Error){};
    }

    return sort_stable_buffered<T>(data, n, alloc, compare);
}

[[gnu::noinline]] Error sort_stable_buffered<T>(T *data, size_t n, const Allocator *alloc,
                                                inline int (*compare)(const T *, const T *)) {
    size_t full = STABLE_FULL / sizeof(T);
    size_t want = n < full ? n : full;
    want = want > n - n / 2 ? want : n - n / 2;
    want = want > STABLE_SCRATCH ? want : STABLE_SCRATCH;
    T stack[sizeof(T) <= STABLE_STACK / STABLE_SCRATCH ? STABLE_STACK / sizeof(T) : 1];    // 1: never used
    bool fits = want <= sizeof(stack) / sizeof(T);
    bool eager = n <= 2 * SMALL_SORT;    // driftsort's eager mode: small sorts and merges, no quicksort

    if (!fits && n <= STABLE_INSERTION_LARGE) {
        insertion_sort<T>(data, n, 1, compare);

        return (Error){};
    }

    if (fits) {
        driftsort<T>(data, n, stack, sizeof(stack) / sizeof(T), eager, compare);

        return (Error){};
    }

    const Allocator *from = alloc ?? &mem::heap;
    void *scratch, Error e = from.allocate(want * sizeof(T), alignof(T));

    if (e.failed()) {
        return e;
    }

    driftsort<T>(data, n, scratch, want, eager, compare);
    from.free(scratch, want * sizeof(T), alignof(T));

    return e;
}
```

`sort_stable_scratch` is `sort_stable_with`'s insertion branch, then `assert(scratch_n >= n - n / 2 && scratch_n >= STABLE_SCRATCH);` and `driftsort<T>(data, n, scratch, scratch_n, n <= 2 * SMALL_SORT, compare);`.

**`driftsort`**, the loop. `next_run` and `logical_merge` are written out under it.

```cove
void driftsort<T>(T *data, size_t n, T *scratch, size_t scratch_n, bool eager,
                  inline int (*compare)(const T *, const T *)) {
    uint64_t scale = (((uint64_t)1 << 62) + n - 1) / n;    // ceil(2^62 / n): positions on [0, 2^62), powersort's
    size_t limit = (size_t)(2 * (63 - __builtin_clzll(n)));    // 2 * floor(log2 n) bad pivots, then eager driftsort
    size_t min_run = n - n / 2 < STABLE_MIN_RUN ? n - n / 2 : STABLE_MIN_RUN;

    if (n > STABLE_MIN_RUN * STABLE_MIN_RUN) {
        int shift = (64 - __builtin_clzll(n)) / 2;    // ceil(floor(log2 n) / 2)
        min_run = (((size_t)1 << shift) + (n >> shift)) / 2;    // about sqrt(n): a Newton step from 2^shift
    }

    size_t runs[66];       // 66: 64 distinct depths, the empty first run and the one pushed last, as driftsort's
    uint8_t depths[66];    // the depth of the merge of each run with the one after it
    size_t count = 0;
    size_t scan = 0;
    size_t prev = 1;

    for (;;) {
        size_t next = 1;
        uint8_t depth = 0;    // past the end: merge every run left

        if (scan < n) {
            next = next_run<T>(data + scan, n - scan, scratch, min_run, eager, compare);
            uint64_t x = (uint64_t)(scan - (prev >> 1)) + scan;    // twice prev's midpoint
            uint64_t y = (uint64_t)scan + scan + (next >> 1);      // twice next's midpoint
            depth = (uint8_t)__builtin_clzll((scale * x) ^ (scale * y));
        }

        while (count > 1 && depths[count - 1] >= depth) {
            size_t left = runs[count - 1];
            size_t len = (left >> 1) + (prev >> 1);
            prev = logical_merge<T>(data + scan - len, len, scratch, scratch_n, left, prev, limit, compare);
            count--;
        }

        runs[count] = prev;
        depths[count] = depth;
        count++;

        if (scan >= n) {
            break;
        }

        scan += next >> 1;
        prev = next;
    }

    if ((prev & 1) == 0) {
        quicksort_stable<T>(data, n, scratch, scratch_n, limit, nullptr, compare);
    }
}
```

The depth is powersort's: the number of leading zero bits where the scaled midpoints of `prev` and `next` first differ. `x` and `y` always differ, since `next` is never empty while `scan < n`, so `__builtin_clzll` never sees 0.

**`next_run`**: when `n >= min_run`, call `find_run`; a run of `min_run` or more is returned sorted, reversed first by `swap` when strictly descending (a strictly descending run has no equal elements, so reversing it keeps stability). Otherwise, when `eager`, small-sort the first `min(n, SMALL_SORT)` elements and return them sorted; otherwise return `min(n, min_run)` elements unsorted.

**`logical_merge`**: two unsorted neighbours whose total `n` fits the scratch (`n <= scratch_n`) become one unsorted run of `n`. Otherwise each unsorted one is sorted by `quicksort_stable(…, limit, nullptr, compare)`, and `merge_runs(v, n, left >> 1, scratch, compare)` merges them into one sorted run.

**`quicksort_stable`**, with driftsort's equal-pivot rule, which pdqsort introduced: the right part's elements are all at least the pivot, so a later pivot not greater than that one equals the smallest, and the elements equal to it are set aside at once.

```cove
    while (n > SMALL_SORT) {
        if (limit == 0) {
            driftsort<T>(v, n, scratch, scratch_n, true, compare);

            return;
        }

        limit--;
        size_t n8 = n / 8;
        T *pivot = pseudo_median<T>(v, v + n8 * 4, v + n8 * 7, n8, compare);    // ipnsort's samples, as quicksort
        size_t at = (size_t)(pivot - v);
        T copy = *pivot;    // the right part's ancestor; the partition moves *pivot
        bool equal = ancestor != nullptr && !(compare(ancestor, &copy) < 0);
        size_t left = 0;

        if (!equal) {
            left = partition_stable<T>(v, n, scratch, at, false, compare);
            equal = left == 0;
        }

        if (equal) {
            size_t mid = partition_stable<T>(v, n, scratch, at, true, compare);
            v += mid;
            n -= mid;
            ancestor = nullptr;
            continue;
        }

        quicksort_stable<T>(v + left, n - left, scratch, scratch_n, limit, &copy, compare);
        n = left;
    }

    small_sort_stable<T>(v, n, scratch, compare);
```

It recurses into the right part and loops on the left, the opposite of `quicksort`, because the pivot is the right part's ancestor. When the first partition puts nothing in front, the input was not moved (each part keeps its order), so `at` still points at the pivot.

**`partition_stable`**: the elements less than the pivot, or not greater when `not_greater`, go to the scratch from its start, the rest to the scratch from its end down; then the front part is copied back with `memcpy` and the rest back in reverse. The pivot itself is placed without a comparison, in front only when `not_greater`, so the equal-pivot partition always moves at least one element.

```cove
    T p = v[at];    // a local: a store into scratch could change v[at], so the compiler would load it again
    T *back = scratch + n;
    size_t front = 0;
    size_t i = 0;
    size_t end = at;    // the first scan stops before the pivot, the second after it

    for (;;) {
        // Small elements in 4 steps a loop, as driftsort unrolls them; the two loops are the same.
        if (sizeof(T) <= STABLE_UNROLL) {
#pragma clang loop unroll_count(4)
            for (; i < end; i++) {
                back--;
                bool to_front = not_greater ? !(compare(&p, &v[i]) < 0) : compare(&v[i], &p) < 0;
                (to_front ? scratch : back)[front] = v[i];
                front += to_front;
            }
        } else {
            // the same four lines, without the pragma
        }

        if (end == n) {
            break;
        }

        back--;
        (not_greater ? scratch : back)[front] = v[i];
        front += not_greater;
        i++;
        end = n;
    }

    memcpy(v, scratch, front * sizeof(T));

    for (size_t k = 0; k < n - front; k++) {
        v[front + k] = scratch[n - 1 - k];    // the rest was written from the end down
    }

    return front;
```

**`merge_runs`**: driftsort's `merge`. Return when `mid` is 0 or `n`. When the left run is the shorter, copy it into the scratch and merge forward, taking the left element unless `compare(right, left) < 0`, then `memcpy` what is left of the scratch to `out`. Otherwise copy the right run into the scratch and merge backward from the ends, taking the left element only when `compare(right - 1, left - 1) < 0`, then `memcpy` the scratch's remaining `right - scratch` elements to `left`. Both directions take the left element first among equal ones.

**`small_sort_stable`** (`n` ≤ `SMALL_SORT`, scratch of `n + 16`):

```cove
    if (n < 2) {
        return;
    }

    size_t half = n / 2;
    size_t presorted = 1;

    if (sizeof(T) <= 16 && n >= 16) {    // driftsort's choice: the extra merge of sort8 pays up to 16-byte elements
        sort8_stable<T>(v, scratch, scratch + n, compare);
        sort8_stable<T>(v + half, scratch + half, scratch + n + 8, compare);
        presorted = 8;
    } else if (n >= 8) {
        sort4_stable<T>(v, scratch, compare);
        sort4_stable<T>(v + half, scratch + half, compare);
        presorted = 4;
    } else {
        scratch[0] = v[0];
        scratch[half] = v[half];
    }

    insert_from<T>(v, scratch, half, presorted, compare);
    insert_from<T>(v + half, scratch + half, n - half, presorted, compare);

    if (!bidirectional_merge<T>(scratch, v, n, compare)) {
        memcpy(v, scratch, n * sizeof(T));    // the order is not total: the sorted halves, rearranged
    }
```

**`sort4_stable`**, driftsort's network of 5 comparisons, which chooses pointers with selects:

```cove
    bool c1 = compare(&src[1], &src[0]) < 0;
    bool c2 = compare(&src[3], &src[2]) < 0;
    const T *a = src + c1;    // a ≤ b and c ≤ d, each pair in its order
    const T *b = src + !c1;
    const T *c = src + 2 + c2;
    const T *d = src + 2 + !c2;
    bool c3 = compare(c, a) < 0;
    bool c4 = compare(d, b) < 0;
    const T *min = __builtin_unpredictable(c3) ? c : a;
    const T *max = __builtin_unpredictable(c4) ? b : d;
    const T *low = __builtin_unpredictable(c3) ? a : __builtin_unpredictable(c4) ? c : b;
    const T *high = __builtin_unpredictable(c4) ? d : __builtin_unpredictable(c3) ? b : c;
    bool c5 = compare(high, low) < 0;
    dst[0] = *min;
    dst[1] = *(__builtin_unpredictable(c5) ? high : low);
    dst[2] = *(__builtin_unpredictable(c5) ? low : high);
    dst[3] = *max;
```

`sort8_stable` is two `sort4_stable` into `tmp` and `tmp + 4`, then `bidirectional_merge<T>(tmp, dst, 8, compare)`, copying `tmp` to `dst` when it returns false.

**`insert_from`** inserts `src[sorted, n)` into `dst`, whose first `sorted` elements are sorted, copying as it goes: `T held = src[i];`, then move `dst[j - 1]` up while `j > 0 && compare(&held, &dst[j - 1]) < 0`, then `dst[j] = held;`. It replaces a `memcpy` and `insertion_sort` on the scratch, whose `memcpy` of a few elements was a library call.[^insert-from]

**`merge_halves` over `bidirectional_merge`.** `bidirectional_merge(src, dst, n, compare)` holds `merge_halves`'s present loop, reading `src` and writing `dst`, and returns `left == left_end && right == right_end`. `merge_halves` keeps its buffer and calls it through `[[inline]]`, as `std::map` forces its probe ([lib/std/map.cove:123](../lib/std/map.cove#L123)):

```cove
[[gnu::noinline]] void merge_halves<T>(T *data, size_t n, inline int (*compare)(const T *, const T *)) {
    T merged[SMALL_SORT];
    [[inline]] bool met = bidirectional_merge<T>(data, merged, n, compare);

    for (size_t i = 0; met && i < n; i++) {
        data[i] = merged[i];
    }
}
```

Without `[[inline]]`, clang left the merge out of line for `Str`, and the unstable sort of 100,000 strings took 1.07 to 1.09 times as long (Addendum).

---

## Ordered Implementation Steps

Before step 1, record the size formula's count for `lib/std/sort.cove` (`## Verification`); the budget is counted from it.

1. **Share the run check and the merge.** In `lib/std/sort.cove`: add `find_run` after `swap` and move `sort_with`'s run check into it; `sort_with` calls `size_t run, bool descending = find_run<T>(data, n, compare);`. Add `bidirectional_merge` and rebuild `merge_halves` on it (Implementation). Document both as steps "of `sort` and `sort_stable`". Check: `cove test --filter sort_test` in `tests/std` passes, and `grep -c 'compare(&data\[run\]' lib/std/sort.cove` prints 2, both in `find_run`.

2. **Imports, export and constants.** Add `import std::libc::assert;`, `uint64_t` to the `std::libc::stdint` list, `import std::libc::string { memcpy };`, `import std::error { Error };` and `import std::mem { Allocator };` (which also gives `mem::heap`, as in [lib/std/list.cove:10](../lib/std/list.cove#L10)). Change the export line to `export { size_t, Error };` with its comment naming `Error` as what the stable sort returns. Add the seven `STABLE_*` constants to the `enum : size_t` block, each with a trailing comment of what it is and why it has its value (the Public API values; the reasons are in this plan's decisions and the Addendum), wrapped to 120 columns. Check: the module still compiles (`cove test --filter sort_test`).

3. **The stable steps.** Add, after the unstable steps and before `swap`, under a comment `// The steps of sort_stable, exported because its copies call them (spec 8.1).`: `sort_stable_buffered`, `driftsort`, `next_run`, `logical_merge`, `quicksort_stable`, `partition_stable`, `merge_runs`, `small_sort_stable`, `sort4_stable`, `sort8_stable` and `insert_from`, with the bodies of Implementation. Check: `awk 'length > 120' lib/std/sort.cove` prints nothing.

4. **The entry points.** Add `sort_stable`, `sort_stable_with` and `sort_stable_scratch` after `search_with`, each with a doc comment that states its order, its stability, where the scratch comes from, its result and that `data` may be null when `n` is 0. Update the module comment at the top: an unstable sort after ipnsort, a stable one after driftsort and a branchless binary search. Check: `cove test --filter sort_test` passes.

5. **The `Slice` methods.** In the `impl<T: ops::Ord> Slice<T>` block that plan `std-slices` adds to `lib/std/sort.cove`, add `inline Error sort_stable(const Allocator *alloc) { return sort_stable<T>(self.data, self.len, alloc); }`. In the unbounded `impl<T> Slice<T>` block, add `sort_stable_with` the same way; if no plan has added that block yet, create it right after the bounded one. Each gets a one-line doc comment naming the function it calls. Check: the size formula prints at most 310 more than the count recorded before step 1.

6. **std's tests.** In [tests/std/source/sort_test.cove](../tests/std/source/sort_test.cove): the tests of `## Expected Behaviour` marked for `tests/std`, and `[[bench]] void sorts_100000_ints_stably()`, `sort::sort_stable<int>` against `qsort` by `by_value`, shaped as `sorts_100000_ints` ([line 465](../tests/std/source/sort_test.cove#L465)). The failing and counting allocator follows the counted allocator of [tests/std/source/list_test.cove](../tests/std/source/list_test.cove). Check: `cove test --filter sort_test` in `tests/std` passes in debug, `--release` and `--release --cflag -UNDEBUG`, behind the lock.

7. **The comparison harness.** In [bench/compare/cxx/compare.cpp](../bench/compare/cxx/compare.cpp), add `cxx_stable_sort`, `cxx_sort` ([line 125](../bench/compare/cxx/compare.cpp#L125)) with `std::stable_sort`. In [bench/compare/rust/src/lib.rs](../bench/compare/rust/src/lib.rs), add `rust_stable_sort`, `rust_sort` ([line 70](../bench/compare/rust/src/lib.rs#L70)) with `sorted.sort()`. Declare both in [bench/compare/source/foreign.h](../bench/compare/source/foreign.h) beside `cxx_sort` and `rust_sort`. In [bench/compare/source/sort_test.cove](../bench/compare/source/sort_test.cove), add `std_sort_stable` (`sort::sort_stable<int>(in.sorted, in.int_count, nullptr)`, its `Error` checked by a `test::check` outside the timed loop or discarded through a local) and `[[bench]] void stable_sorts_100000_ints()` measuring `"sort::sort_stable 100000 ints"` against `qsort (C)`, `std::stable_sort (C++)` and `sort (Rust)`; extend `sorts_alike` so all four stable sorts give `expected`. Regenerate `docs/performance.md`'s Results with `make PROFILE=release bench-compare`, alone behind `flock /tmp/claude-1000/s/900594461387/scratchpad/heavy.lock`, and update its hand-written sections (Documentation Impact). Check: the page has the three new rows in both flag sets.

8. **Documents and decisions** (`## Documentation Impact`), in the same change. Check: every `cove` fence in the changed documents compiles under `make test`'s document check, run through the guard.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `lib/std/sort.cove` |
| Modify | `tests/std/source/sort_test.cove` |
| Modify | `bench/compare/cxx/compare.cpp`, `bench/compare/rust/src/lib.rs`, `bench/compare/source/foreign.h`, `bench/compare/source/sort_test.cove` |
| Modify | `docs/performance.md` (Results regenerated, Contenders and LLVM sections edited) |
| Modify | `docs/std/sort.md`, `docs/std/README.md`, `docs/tour.md`, `docs/from-c.md`, `docs/rationale.md` |
| Modify | `.agents/ssot/sorting.md`, `.agents/ssot/README.md` |
| Modify | `ROADMAP.md` |

---

## Expected Behaviour

All in `tests/std` (unit-testable, `cove test` in debug and release), unless marked.

- **Stable order.** For every `Pattern` ([sort_test.cove:31](../tests/std/source/sort_test.cove#L31)) at every length from 0 to `SHORT_MAX` and at `LARGE`, `sort_stable<Pair>` of pairs whose key is `value_of(pattern, i, n)` and whose id is `i` gives `qsort`'s order by key, then id. `sort_stable_with` by a descending comparator gives `qsort`'s order by key descending, then id ascending. `sort_stable_scratch` with exactly `max(n - n / 2, STABLE_SCRATCH)` scratch elements, and again with `n`, gives the first order. (The prototype ran these at 31 lengths up to 100,000, with 1, 2, 16, 1,000 and 2^40 distinct keys and four shapes.)
- **Runs cost `n - 1` comparisons.** A counting comparator through `sort_stable_with` makes `n - 1` calls on an ascending input and on a strictly descending one, at `n` = 8, 64, 65, 1,000 and 100,000; the descending one comes out reversed.
- **Where the scratch comes from**, with an allocator that counts its calls and can fail (the table of "The buffer"):

    | Call | Allocator calls | Result |
    |---|---|---|
    | 7 or 1,024 `int`s, a failing allocator | none | sorted, no error |
    | 1,025 `int`s, a counting allocator | one `allocate` of 4,100 bytes aligned to 4, one `free` of the same | sorted |
    | 3,000 `int`s, a failing allocator | one `allocate` of 12,000 bytes | `OUT_OF_MEMORY` in `STD`, the elements unchanged |
    | 20 `Record<Wide>` (160 bytes), a failing allocator | none | sorted, no error |
    | 21 `Record<Wide>`, a counting allocator | one `allocate` of 48 × 160 bytes | sorted |
    | 3,000 `int`s, `alloc` null | (`mem::heap`) | sorted, no error |

- **Large elements.** `Record<Wide>` at 2, 7, 8, 20, 21, 64 and `RECORDS` sorts stably by key.
- **Not a total order.** `Chaos` ([line 365](../tests/std/source/sort_test.cove#L365)) through `sort_stable`, at the lengths `an_order_that_is_not_total_only_rearranges` uses and every length up to 80: the guards stay, each id appears once. Also through `sort_stable_scratch`, with guard elements after a scratch of the minimum size, which stay unchanged.
- **No element and one.** `sort_stable<int>(nullptr, 0, nullptr)` and a one-element array return success and never call a comparator that fails the test when called.
- **Slices.** `s.sort_stable(nullptr)` on a `Slice<Pair>` gives the stable order; `s.sort_stable_with(nullptr, by_key_descending)` the descending one; an empty `Slice<int>` returns success.
- **The unstable sort is unchanged.** Every existing test of `sort_test.cove` passes after step 1.
- **Manual:** in a release build of `tests/std`, `objdump -d` shows `std__sort__merge_halves__…` copies with no call to a `bidirectional_merge` copy, and no indirect call (`call *`) in any `std__sort__…stable…` copy for `int`.

---

## Verification

- `make test` through the guard, never directly.
- **Size:** `grep -v '^\s*$' lib/std/sort.cove | grep -v '^\s*//' | grep -v '^\s*/\?\*' | wc -l` prints at most 310 more than before step 1.
- `tests/project/test_vscode.sh` passes: every new function, method and constant has a doc comment.
- `cove test --bench --filter sort_test` in `tests/std`, alone behind `flock /tmp/claude-1000/s/900594461387/scratchpad/heavy.lock`: `sorts_100000_ints` within 3% of its time before the change, and `sorts_100000_ints_stably` about 1.2 to 1.3 ms against `qsort`'s 6.7 to 7.2 (the Addendum's figures, Ryzen 9 7900).
- `make PROFILE=release bench-compare`: the new rows show std within 3% of Rust's `sort` and ahead of `std::stable_sort` and `qsort`.
- The manual `objdump` check of `## Expected Behaviour`.

---

## Documentation Impact

The pages below are those after plans `std-sort-with` and `std-slices` have changed them; the line numbers are main's at d48e797a.

- **`docs/std/sort.md`.**
    - The intro ([lines 5 to 11](../docs/std/sort.md#L5)) names the stable sort after driftsort, its allocator and its `Error`, and adds `sort::sort_stable`, `sort::sort_stable_with` and `sort::sort_stable_scratch` to what `import std::sort;` gives, and `Error` to what it passes on.
    - After the `words.cove` example and its output, a whole-file example, a `List<Person>` sorted by age keeping equal ages in input order. The prototype compiled and ran it:

        ```cove
        // stable.cove
        import std::io;
        import std::sort;
        import std::string { Str };
        import std::ops;

        struct Person {
            Str name;
            int age;
        }

        impl ops::Ord for Person {
            inline int compare(const Self *other) const { return (self.age > other.age) - (self.age < other.age); }
        }

        int main() {
            Person people[] = { { "Ada", 36 }, { "Bo", 25 }, { "Cy", 36 }, { "Di", 25 } };
            size_t n = sizeof(people) / sizeof(people[0]);
            sort::Error e = sort::sort_stable<Person>(people, n, nullptr);

            if (e.failed()) {
                return 1;
            }

            for (size_t i = 0; i < n; i++) {
                io::printf("%d %.*s\n", people[i].age, (int)people[i].name.len, people[i].name.data);
            }

            return 0;
        }
        ```

        It prints `25 Bo`, `25 Di`, `36 Ada`, `36 Cy`, one per line, in a `console` block.
    - The cost table gains rows for `sort_stable`, `sort_stable_with`, `sort_stable_scratch`, `s.sort_stable(alloc)` and `s.sort_stable_with(alloc, compare)`. Cost of `sort_stable`: below 8 elements insertion, at most `n(n-1)/2` comparisons; else `n - 1` comparisons when the input is one run (reversed when strictly descending), O(n log n) comparisons in the worst case, O(n log k) for k distinct keys; scratch of `max(n - n / 2, min(n, 8,000,000 bytes / sizeof(T)), 48)` elements, from a 4,096-byte stack buffer when it fits, else one allocation and one free; the stack also holds at most `2 * floor(log2 n)` nested `quicksort_stable` calls, each with one element copy.
    - Bullets: stable means equal elements keep their input order; `OUT_OF_MEMORY` leaves the elements unchanged; `alloc` null means `mem::heap`; `sort_stable_scratch` needs at least `n - n / 2` and 48 scratch elements, checked only in debug builds, which must not overlap `data`, and up to `n` is faster; an order that is not total only rearranges, as for `sort`; a stable sort of an arithmetic type gives the same result as `sort` (only `-0.0`, `0.0` and NaNs can tell), and `sort` is about 25% faster there.
    - The steps bullet adds `find_run`, `bidirectional_merge`, `sort_stable_buffered`, `driftsort`, `next_run`, `logical_merge`, `quicksort_stable`, `partition_stable`, `merge_runs`, `small_sort_stable`, `sort4_stable`, `sort8_stable` and `insert_from`, and the thresholds `STABLE_INSERTION` (8), `STABLE_INSERTION_LARGE` (20), `STABLE_SCRATCH` (48), `STABLE_STACK` (4096), `STABLE_FULL` (8000000), `STABLE_MIN_RUN` (64) and `STABLE_UNROLL` (8).
    - The last bullet stays true: `std::sort` still adds no C file of its own; it now imports `std::mem` and `std::error`, whose C files a program that imports it holds.
- **`docs/std/README.md`** ([line 29](../docs/std/README.md#L29)): "an unstable sort after ipnsort, a stable one after driftsort and a branchless binary search".
- **`docs/tour.md`** (Sorting bullet, [line 480](../docs/tour.md#L480)): add "`sort::sort_stable<int>(a, n, nullptr)` keeps equal elements in order, taking its buffer from an allocator, and returns an `Error`".
- **`docs/from-c.md`**: a C-patterns row after the `qsort` row ([line 194](../docs/from-c.md#L194)): "`qsort` where equal elements must keep their order, which C does not promise and glibc's merge sort happens to give" | "`sort::Error e = sort::sort_stable<T>(a, n, nullptr);`, `import std::sort;`" | [The standard library](rationale.md#the-standard-library).
- **`docs/rationale.md`**, The standard library:
    - Why ([line 1408](../docs/rationale.md#L1408)), after the `std::sort` sentences: `sort::sort_stable` ports driftsort, Rust's stable sort: runs found or made, merged in powersort's order, unsorted stretches sorted by a stable quicksort with the scratch, and a small sort of 4- and 8-element networks; quote the regenerated page's `sort::sort_stable 100000 ints` rows at default flags, and this plan's prototype figures on records and strings against Rust, naming the plan and its measurements (2026-12-06, Ryzen 9 7900), as every std figure names its source.
    - Cost ([line 1410](../docs/rationale.md#L1410)): `sort::sort_stable`'s scratch, its 4 KiB stack buffer, one allocation above it, and `n - 1` comparisons on one run.
    - Not chosen ([line 1445](../docs/rationale.md#L1445)): an in-place stable sort (Zig's block sort, Go's `SortStableFunc`), which needs no buffer and moves elements many more times; insertion up to 20 elements as Rust does, which in this plan's measurements took 1.37 to 1.96 times the small sort's time from 12 to 20 `int`s; glidesort, driftsort's faster but much larger predecessor; a merge sort alone, timsort's or powersort's, which merges where driftsort quicksorts random input.
- **`docs/performance.md`**: Results regenerated (step 7). In Contenders, the libstdc++ row names `std::stable_sort` and the Rust row `sort`. In LLVM 20 against LLVM 22, a table row "`sort` | changed: the pivot copy is read through `MaybeUninit`, the pivot read is bounds-checked and `choose_pivot` is `#[inline]` (shared with `sort_unstable`), the small sorts refactored", from a diff of `core/src/slice/sort/` between the two toolchains' `rust-src`, and `sort` added to whichever bullet its figures fall in by that section's rule. The intro's list of work names stable sorting.
- **`ROADMAP.md`**: line 5, `std::sort` "(an unstable and a stable sort and a binary search)"; line 38, the `std::sort` row's "a stable one after driftsort if wanted (it needs a buffer, so an allocator and an `Error`)" becomes the stable sort in place, its plan's path `plans/implemented/std-stable-sort.md` and the regenerated rows against Rust's `sort`, `std::stable_sort` and `qsort`; line 65, "a stable sort after driftsort" marked done.
- **`.agents/ssot/sorting.md`**: the summary line names the stable sort. Decisions: the user's 2026-12-06 decisions, quoted as the brief gives them (a stable sort planned in tier 1; the standard for new modules, the fastest strategy known, measured against common implementations, parity with Rust, SIMD where it pays; earlier choices not fixed). Plan choices of `std-stable-sort`, not the user's and open to change: the names (`sort_stable`, `sort_stable_with`, `sort_stable_scratch`, the methods), replacing plan `std-sort`'s `sort::stable`; the buffer rule and the three ways to get it; `OUT_OF_MEMORY` with the elements unchanged; `STABLE_INSERTION` 8 and `STABLE_INSERTION_LARGE` 20 where Rust inserts up to 20; `STABLE_UNROLL` 8 where Rust's is 16; one depth limit per `driftsort` call; `bidirectional_merge` under `[[inline]]` in `merge_halves`; the debug-only check of `sort_stable_scratch`'s size (question 1); each figure naming this plan's measurements (2026-12-06, Ryzen 9 7900). Known gaps: a stable sort of arithmetic keys could use the unstable sort or a vector sort, which needs specialisation.
- **`.agents/ssot/README.md`**: the Sorting line's "no stable sort yet" becomes "a stable `sort_stable` after driftsort, with an allocator, a stack buffer or the caller's scratch".
- **`README.md`**, **`docs/spec.md`**, **`ARCHITECTURE.md`**: no change; the feature list names `std::sort`, and the compiler does not change.

---

## Potential Challenges

- **`T stack[…]` with a one-element fallback.** A type above 85 bytes gets a one-element array that is never used, so a very large element type still costs one element of stack in `sort_stable_buffered`; the unstable sort's `swap` and `partition` hold element copies the same way.
- **The run encoding.** Every read of a run masks or shifts it (`& 1`, `>> 1`); a length used unshifted sorts the wrong range. The prototype's tests at 31 lengths and four shapes catch it.
- **The `#pragma` inside a generic body.** It must stay on the line before the `for` it unrolls, inside the `if`, so that each copy's C has it there.
- **Benchmark noise.** On this WSL2 machine a ratio moved by up to 4% between runs of the same code; judge parity by several runs, as the Addendum does.

---

## Questions for the User

1. **A too-short scratch for `sort_stable_scratch` is caught only in debug builds.** In a release build it writes past the caller's buffer. **Recommendation:** keep the debug `assert`, as `Pool::at` and the arena's overrun check do (user decisions in pools.md and memory.md); the one compare per call it would cost in release is cheap, but the function would then need an `Error` or a trap, and it exists to be the form that cannot fail. The alternative is an always-on check that calls `__builtin_trap()`, about 2 lines.

---

## Critical Files

- [lib/std/sort.cove](../lib/std/sort.cove): the unstable steps this plan shares, and the precedent for a sort ported a step per function.
- [plans/std-sort-with.md](std-sort-with.md): the comparator parameter, `less`, and `sort_with`'s body.
- [plans/std-slices.md](std-slices.md): the `Slice<T>` impls in `std::sort`.
- Rust's driftsort: `~/.rustup/toolchains/stable-x86_64-unknown-linux-gnu/lib/rustlib/src/rust/library/core/src/slice/sort/stable/` (`mod.rs`, `drift.rs`, `quicksort.rs`, `merge.rs`) and `shared/smallsort.rs`.
- [lib/std/list.cove:30](../lib/std/list.cove#L30): `grow`, the precedent for `alloc ?? &mem::heap` and an allocation's `Error`.
- [lib/std/map.cove:123](../lib/std/map.cove#L123): `[[inline]]` on a call inside std.
- [tests/std/source/sort_test.cove](../tests/std/source/sort_test.cove) and [tests/std/source/list_test.cove](../tests/std/source/list_test.cove): the tests to extend and the counted allocator.
- [bench/compare/source/sort_test.cove](../bench/compare/source/sort_test.cove) and [docs/performance.md](../docs/performance.md).

---

## Non-Goals

- **SIMD or target files.** No vector code pays for a stable sort of general elements, and arithmetic keys wait for specialisation (No SIMD, above).
- **An in-place stable sort for when allocation fails.** `OUT_OF_MEMORY` with the elements unchanged is the answer, and `sort_stable_scratch` the form that cannot fail.
- **A `Slice` method for `sort_stable_scratch`**, to keep the names few.
- **Hiding the steps from the public namespace.** A separate item of Completing tier 1 (ROADMAP.md, line 53) covers `sort`'s steps, the stable ones included.
- **Retrying a failed allocation with `n - n / 2` elements**, as libstdc++ halves its request: one allocation keeps the cost and the result plain.

---

## Addendum: Measurements

**How.** Ryzen 9 7900 (Zen 4), WSL2, 2026-12-06. Cove at main d48e797a (release build); the bench project's release test profile, `-O2` with LTO, clang 20.1.2. Rust 1.97.1, `opt-level = 3`, `codegen-units = 1`, `panic = "abort"`, as a static library in the same executable. C++ `clang++-20 -O2` with libstdc++ 13. glibc 2.39's `qsort`, a merge sort with a buffer at these sizes. `std::bench`'s `compare`, each line the median of 21 samples of at least 10 ms, the contender interleaved with std's prototype; each run alone behind the shared lock. Each iteration copies the next chunk of a pool of at least 65,536 elements and sorts it. Ints are random over the whole range unless named; records are 32 bytes ordered by a `uint64_t` key; strings are 4 to 16 random lowercase bytes ordered by bytes (Rust `&[u8]`, Cove `Str`). The prototype is the `T: ops::Ord` form, whose comparisons plan `std-sort-with` showed compile to the same code as the comparator form. The harness is `/tmp/claude-1000/s/900594461387/scratchpad/plan-std-stable-sort-work/bench/`, with `rust/` and `cpp/` beside it; the comparator-form module compiled and passed the same tests, under ASan and UBSan too, in `intended/proj/`.

**Contender's time divided by the stable prototype's** (above 1: std is faster), the final prototype's run:

| Input | `qsort` | C++ `std::stable_sort` | Rust `sort` (`sort_by` for records) | std's unstable `sort` |
|---|---|---|---|---|
| 30 ints | 3.74 | 1.84 | 0.963 | |
| 1,000 ints | 4.60 | 1.85 | 0.994 | |
| 100,000 ints | 5.75 | 2.09 | 0.989 | 0.762 |
| 100,000 ints, 16 distinct values | 17.3 | 9.45 | 0.995 | |
| 100,000 ints, ascending runs of 317 | 3.59 | 1.49 | 0.963 | |
| 100,000 ints, sorted but 1% random | 1.77 | 1.21 | 1.00 | |
| 30 records | 2.41 | 1.20 | 1.16 | |
| 1,000 records | 3.35 | 1.66 | 1.10 | |
| 100,000 records | 3.82 | 1.93 | 1.05 | 0.814 |
| 30 strings | 2.03 | 1.36 | 0.998 | |
| 1,000 strings | 2.42 | 1.75 | 1.03 | |
| 100,000 strings | 2.73 | 2.04 | 1.05 | 0.865 |

The stable prototype took 163 ns on 30 ints, 8.9 µs on 1,000 and 1.19 to 1.25 ms on 100,000; 2.56 ms on 100,000 records and 5.8 ms on 100,000 strings. This run was noisier than the one before it (spreads of 2 to 5%). That earlier run, before the last change, which touched only inputs below 8 elements and the depth limit's bookkeeping, measured Rust at 1.01, 0.999, 0.995, 0.993, 0.996 and 1.01 on the six `int` rows; three runs of 100,000 ints alone gave 0.989, 0.993 and 0.998.

**Short inputs, Rust's time divided by std's** (std inserting below 8, small-sorting from 8): ints 3: 0.997, 6: 1.11, 8: 1.33, 10: 1.48, 12: 1.37, 20: 1.96; strings 8: 1.18, 12: 1.20, 20: 1.35; 12 records: 1.04. A repeat of the `int` lengths alone gave 3: 0.901, 6: 1.06, 8: 1.30, 20: 1.69, 30: 0.970, so below 8 elements, where both sorts insert, std is within the noise to 10% slower than Rust, and from 8 it is faster.

**How the choices were measured**, Rust's time divided by std's unless named:

- *Insertion up to 20, as Rust:* ints 12: 0.881, 20: 0.898, strings 20: 1.03. *The small sort from 2:* ints 3: 0.397, 6: 0.744, but 8: 1.38, 10: 1.50, 12: 1.42, 20: 2.06. Hence insertion below 8 and the small sort from 8. Keeping the 4 KiB stack buffer out of the short path (`sort_stable_buffered` not inline) moved ints 3 from 0.795 to 0.90 to 1.00.
- *Partition unrolling:* none: 16 distinct values 0.949, 100,000 ints 0.962. Unrolled for elements up to 16 bytes, as Rust: 16 distinct 0.988, but 100,000 strings fell from 1.06 to 0.953 to 0.969, since `Str`'s comparison is a `memcmp` call. Up to 8 bytes: 16 distinct 0.986, 100,000 ints 0.979, strings 1.08.
- *`insert_from`:* the small sort's `memcpy` of a few elements, then `insertion_sort`, called the library's `memmove`; copying inside the insertion loop moved 30 ints from 0.965 to 1.01 and 100,000 from 0.947 to 0.962.
- *The unstable sort after step 1*, divided by main's `sort`: 30 ints 1.00 to 1.03, 100,000 ints 1.01 to 1.03, 100,000 strings 0.947 to 0.979. With `bidirectional_merge` called without `[[inline]]`, 100,000 strings took 1.07 to 1.09 (three runs); with `merge_halves` copied back by `memcpy` instead of the loop, 1.07 to 1.08.

**Profile.** At 100,000 random ints, `perf` gave Rust's `quicksort` (its partition and small sort inlined) 35% of the samples and std's `quicksort_stable` 23%, `small_sort_stable` 13% and `memmove` 11% before `insert_from`; with 16 distinct values, the two quicksorts took 39% and 43%.

---

## Addendum: The Contenders

- **driftsort** (Orson Peters and Lukas Bergdoll, 2024), Rust's `slice::sort` since 1.81. Powersort's merge order over runs, glidesort's lazy unsorted runs, a stable quicksort into a scratch buffer with pdqsort's equal-pivot rule, and a small sort of `sort4_stable`, `sort8_stable`, insertion and a bidirectional merge. O(n log n) worst case, `n - 1` comparisons on one run, O(n log k) on k distinct keys. Scratch `max(n - n / 2, min(n, 8 MB))`, from a 4 KiB stack buffer when that holds it. This plan ports it.
- **glidesort** (Orson Peters, 2023). Driftsort's predecessor: bidirectional, interleaved merges and partitions that keep several independent chains of work in flight, and it runs with a small fixed buffer. Its authors replaced it in Rust with driftsort, which keeps most of its speed in much less code and compile time.
- **powersort** (Munro and Wild, 2018), CPython's `list.sort` merge order since 3.11. A merge order only, nearly optimal in merge cost; driftsort uses it. A merge sort on its own merges random input that driftsort quicksorts.
- **timsort** (Tim Peters, 2002), CPython up to 3.10, Java's sort of objects, and Rust's `sort` before 1.81. Natural runs, a minimum run length filled by insertion, galloping merges, a buffer of `n / 2`.
- **libstdc++'s `std::stable_sort`.** A merge sort over chunks of 7 sorted by insertion, with a temporary buffer of `n` whose request it halves on failure, and an in-place merge by rotations, O(n log² n), when it gets none. Measured: 1.2 to 2.1 times the prototype's time on random input, 9.45 times with 16 distinct values.
- **glibc's `qsort`.** A merge sort with a buffer when the elements fit in a quarter of physical memory, else an in-place sort that is not stable; every comparison is a call through a function pointer. C does not promise its order, though programs rely on it. Measured: 2.0 to 5.8 times the prototype's time, 17 times with 16 distinct values.
- **In-place stable sorts.** Zig's `std.sort.block`, after WikiSort, merges in place in O(n log n) with O(1) memory; Go's `slices.SortStableFunc` insertion-sorts blocks of 20 and merges them by SymMerge, O(n log² n). Neither allocates, and both move elements many more times than a buffered merge. Not measured.
- **fluxsort and quadsort** (Igor van den Hoven). A stable quicksort with a buffer, and branchless parity merges; driftsort's partition and bidirectional merge come from them.
- **Vector sorts.** Intel's x86-simd-sort and Google's vqsort sort arithmetic keys with AVX2 and AVX-512 and are not stable; for arithmetic keys stability cannot be observed, which is why this plan leaves them to the unstable sort (No SIMD).

---

## Notes

[^driftsort]: The user asked for the fastest strategy known with parity with Rust as the aim. Driftsort is Rust's stable sort, so parity means matching it. The Addendum's contenders were weighed: glidesort is faster on some inputs but several times the code, which Rust's own choice of driftsort over it reflects; powersort and timsort are merge sorts that cannot quicksort random input; libstdc++'s and glibc's sorts measured 1.2 to 17 times slower. A port keeps driftsort's constants (`STABLE_FULL`, `STABLE_MIN_RUN`, `STABLE_SCRATCH`, the 4 KiB stack buffer), so each has the reason its source gives.

[^precedent]: Searched for an existing sort with a buffer, an allocator parameter and a stack buffer. `sort` ports ipnsort as one function per step ([plans/implemented/std-sort.md](implemented/std-sort.md)) and keeps a 32-element stack buffer in `merge_halves`; `List`'s `grow` takes `alloc ?? &mem::heap` and returns its `Error`. This plan combines the two: a step per driftsort function, the buffer from `alloc` as `grow` takes it. A separate module, `std::sort::stable`, was considered and not chosen: it and `std::sort` would import each other for the shared steps, and the sorting names would be split over two modules.

[^comparator]: Without one set of steps, a module calling `sort_stable<int>` and `sort_stable_with<int>` would need a second copy of every stable step for the `ops::Ord` form, about 270 more lines, the trade plan `std-sort-with` made for the unstable steps. `less<T>` returns -1 or 0, which is all the steps read, since they test only `compare(a, b) < 0`.

[^names]: The earlier plan choice, plan `std-sort`'s "a later stable sort being `sort::stable`", reads well as a free function but gives the method `s.stable()` and the comparator form `stable_with`. `stable_sort`, C++'s name, would read well too, but splits the names in completion. The slices plan proposed `sort_stable()` for the method; matching the function to it gives one name per operation.

[^both]: The allocator form covers the common case, and with `arena.allocator()` a scratch that costs only moving the arena's top. The scratch form costs about 8 lines, since `driftsort` takes a buffer anyway, and is the only form that cannot fail, as `std::fmt` offers a caller's buffer beside its `String` form. Its minimum, `n - n / 2`, is driftsort's: unsorted runs reach `n - n / 2` elements, and quicksorting one needs a scratch as long.

[^error]: The user's earlier decision (ROADMAP.md, tier 1 row) said the stable sort needs a buffer, so an allocator and an `Error`. An in-place fallback, as libstdc++ has, would let the result go, at the cost of a second, slower algorithm (an O(n log² n) rotation merge, about 40 lines) that runs only when memory is short; Non-Goals records it.

[^short]: Rust inserts up to 20 elements for the instruction cache of a single cold call, by its own comment. The unstable `sort` here chose the hot-loop measurements instead, with no insertion case up to 20 (plan `std-sort-speed`, sorting.md), and the stable sort follows that precedent: from 8 to 20 `int`s the small sort took 0.51 to 0.75 times insertion's time. Up to 20 elements that the stack buffer cannot hold (elements above 85 bytes) still go to insertion, because the alternative is an allocation for a handful of elements.

[^unroll]: The pragma takes a constant and cannot depend on `sizeof(T)`, so the loop is written twice under `if (sizeof(T) <= STABLE_UNROLL)`, which clang folds per copy. Rust unrolls up to 16 bytes; here `Str`, 16 bytes with a `memcmp` comparison, lost 9 to 11% with it, while 8-byte elements gained (Addendum).

[^limit]: Rust computes `2 * floor(log2 len)` per run. A run quicksorted inside `driftsort` has at least `min_run` elements, about √n, so its own limit would be at least half of `driftsort`'s; the shared limit allows at most twice as many bad pivots before the fallback, which keeps O(n log n), and saves a parameter's worth of arithmetic at each call. The prototype measured the same times either way.

[^simd]: The user asked where SIMD could apply or why not. Merging and partitioning general elements is bound by comparisons, which are calls or loads for records and strings. Vector merge networks (bitonic merges in AVX2 or AVX-512 registers) apply to arithmetic keys alone, and a stable sort of those equals the unstable sort's result, so a vector sort serves both through the unstable sort; that needs the element type, which needs specialisation (spec 8, sorting.md's known gap).

[^insert-from]: `insertion_sort` stays for the in-place uses: it skips an element already in place without a store, which `insert_from`, written for two arrays, cannot.

## Implementation Notes

- **Size:** `lib/std/sort.cove` is 549 lines by the formula of `## Verification`, 245 before step 1, so the plan adds 304 of its 310. No line in `src/`.
- **The `Slice` methods are const:** the Public API declares `sort_stable(alloc)` and `sort_stable_with(alloc, compare)` without `const`, but plan `std-slices`' audit made every `Slice` method const, `sort()` included, since the elements are not the slice's own (its Implementation Notes, invariant "every `Slice` method is const"). Both stable methods are const too, so `const Slice<Pair>` sorts stably as it sorts unstably; `docs/std/slice.md` says every method of `Slice`, `std::sort`'s included, is const.
- **The unbounded impl:** no plan had added `impl<T> Slice<T>` to `sort.cove` (std-sort-with's audit left `Slice::sort_with` as a follow-up), so step 5 creates it after the bounded one, holding only `sort_stable_with`.
- **The shared steps' doc comments:** `pseudo_median`, `median3`, `insertion_sort` and `swap`, which the stable sort calls unchanged, now say they are steps of `sort` and `sort_stable`, so the comments state who calls them; the plan's table called them unchanged, which their code is.
- **The tests:** test-first in spirit only, since the module was ported from the plan's prototype before `sort_test.cove`'s new tests were written from `## Expected Behaviour`. To see that they fail without a stable sort, `sort_stable_with` and `sort_stable_scratch` were swapped for the unstable `sort_with` for one run: four of the six new tests failed (the stable order at every pattern and length, the scratch's allocator calls and its `OUT_OF_MEMORY`, the wide records' order and allocator calls, and the slices'), and passed again with the stable sort. The `n - 1` comparisons test passes with the unstable sort too, which has the same run check. `Chaos` reaches `sort_stable` and `sort_stable_scratch` inside `check_chaos`, beside the other sorts, with guard elements after a scratch of the fewest elements it takes, and the loop over every length goes to `CHAOS_EVERY` (80) rather than `SMALL_MAX`. `Record<Wide>` keeps the input index in the first bytes of its padding, since `Record` has no id field. The tests passed in debug, `--release` and `--release --cflag -UNDEBUG`, and in a copy of `tests/std` built with `-fsanitize=address,undefined`.
- **The manual check of Expected Behaviour:** in the release test build of `tests/std`, no `bidirectional_merge` copy is out of line at all, so no `merge_halves` copy calls one, and the `int` copies of `driftsort`, `quicksort_stable`, `small_sort_stable` and `sort8_stable` have no indirect call. `sort_stable_buffered`'s copy has two, `allocate` and `free` through the allocator's function table, as every allocation in std has; no comparator call is indirect.
- **Measurements (2026-12-07, Ryzen 9 7900, other workers' runs possible), behind the shared lock:** in `tests/std`, `sorts_100000_ints` took 899,120 ns against 912,724 for the start point's std (the start point's `lib/std` through `COVE_HOME`, same compiler), `sorts_30_ints` 61.5 ns against 60.6, both within 3%, and `sorts_100000_ints_stably` 1,199,902 ns against `qsort`'s 6,728,645, the plan's 1.2 to 1.3 ms. In `make bench-compare`, Rust's `sort` took 0.98 times std's time at default flags and 0.983 with x86-64-v3, within the plan's 3%, and `std::stable_sort` 2.1 and 2.09 times, Zig's `mem.sort` 4.15 and 3.92, `qsort` 5.72 and 5.7. Only the eight `sort::sort_stable` rows went into `docs/performance.md`, with the intro naming their run, as the stack's rule asks.
- **The Zig row** is `std.mem.sort`, which is `std.sort.block`, Zig 0.17.1's only stable sort besides insertion.
- **Question 1's answer is a user decision:** Documentation Impact lists the debug-only check of `sort_stable_scratch`'s size among the plan choices, but the plan's Decisions Made by the User section records the user's answer ("go with the recommendations"), and that section decides, so `.agents/ssot/sorting.md` files it under Decisions.
- **Files beyond the table:** `docs/std/slice.md`, whose list of `std::sort`'s methods and const rule name the stable methods, and `.agents/ssot/benchmarks.md`, whose plan choices list each work added to `bench/compare`, as plan `std-list-operations` did.
- **`docs/performance.md`'s Rust row:** the `sort` row of the LLVM 20 table comes from diffing `core/src/slice/sort/` between the 1.89 and stable toolchains' `rust-src`: the pivot copy read through `MaybeUninit`, the pivot position's bound assumed in `choose_pivot`, now `#[inline]`, and the small sorts' slice constructors. Its figures agree within 3% of the range the 1.97.1 archive covers in both sets, so `sort` joins that bullet.
- **Audit round 1, `quicksort_stable`'s depth limit untested:** no test reached the `limit == 0` branch, which hands a range to eager `driftsort` and keeps the worst case O(n log n); a trap there left every test passing, where the unstable sort's own fallback has `quicksort_turns_to_heapsort_at_its_limit`. `quicksort_stable_turns_to_eager_driftsort_at_its_limit` now sorts 1,000 pairs, random and in 0..2, by `quicksort_stable` with limits 0, 1 and 2 against `qsort`'s order by key and id, and `check_chaos` calls `quicksort_stable` with one level on every chaotic length, through a scratch of `max(n, 48)`, the guards after the fewest scratch set only after it. With a trap in the branch both tests fail; without it they pass. Invariant: every fallback that bounds a sort's worst case has a test that reaches it, stable and in bounds.
- **Audit round 1, the module comment:** step 4 asked the comment at the top of `sort.cove` to name the stable sort; it now reads "an unstable sort after ipnsort, a stable one after driftsort and a branchless binary search". Invariant: the module comment lists what the module sorts by, as `docs/std/README.md`'s index line does.
- **Audit round 2, the fallback's scratch unguarded:** the round 1 fix reached the branch but checked no bound on it: the chaotic call's scratch had no guard after its `max(n, 48)` elements, so a write one past the scratch there left every test passing. `check_chaos` now sets `GUARDS` guards after that scratch before the call and checks them after it, before setting the guards of `sort_stable_scratch`'s fewest scratch; the same write now fails `an_order_that_is_not_total_only_rearranges`. Invariant: each scratch a chaotic sort is given has guards after its last element, checked after that sort.
- **The run's commit:** `make bench-compare` ran on the harness commit as it stood before the audit's folds; those changed only `sort.cove`'s module comment and `tests/std` below it, so `docs/performance.md` cites the harness commit as it is now, 77d56624, whose `lib/` and `bench/` code is the measured code.
- **The audit** converged in its third round, its cap, with no finding open; the final full round the loop runs after fixes did not fit within the cap.
