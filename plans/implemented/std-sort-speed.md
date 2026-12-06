# Std Sort Speed — Implementation Plan

## Overview

`sort::sort<int>` took 1.36 to 1.42 ms on 100,000 random ints where Rust's `slice::sort_unstable` took 0.90 to 0.92 ms, and 226 to 234 ns on 30 where Rust took 67 to 71 ns. Measuring std's generated code against Rust's found three causes and a smaller fourth, all in `lib/std/sort.cove`; this plan fixes all four:

1. **The small sort.** std insertion-sorts every range of up to 20 elements. Rust sorts the ranges of up to 32 elements that quicksort leaves by two sorting networks, insertion of the few elements left over and a merge of the two halves. Insertion sort mispredicts a branch for almost every element it moves: 33 mispredictions per 30-element sort against Rust's 1.
2. **The partition reloads the pivot.** The partition reads the pivot through a pointer into the same array it writes, so clang must load it again after every store. Rust's pivot is a reference that nothing else writes, which LLVM keeps in a register.
3. **Clang merges the two networks.** Written as two loops over tables of comparator pairs, the 9- and 13-element networks share their last comparators, and clang folds those into one block whose indices it keeps in registers and on the stack. Each network becomes a function of its own that is never inlined.
4. **The run check tests its direction on every step.** One loop with `descending ? … : …` in its condition took 19.7 ns to find that 30 sorted ints are sorted, where Rust's two loops, one per direction, took 14.2 ns.

With the four fixes the prototype is 3% faster than Rust on 30 random ints, 2 to 3 times as fast on 12 to 20 (Rust insertion-sorts those), and 3 to 6% slower from 200 to 1,000,000 elements, against 1.5 to 3.4 times as slow before; on few distinct values the large sizes stay 5 to 6% behind, against main's 6 to 8% ([Addendum: Measurements](#addendum-measurements)). The change stays inside `lib/std/sort.cove`; `sort`, `search` and `heapsort` keep their signatures, and the exported steps change (`## Public API`). It supersedes the user's 2026-12-05 deferral of sorting networks, which the user lifted the same day ("Don't treat those as 'fixed'").

**Budget:** `lib/std/sort.cove` at most **230 lines** by the formula in `## Verification`, from 142 now; the prototype has 220. With comments and blank lines about 350, from 242. Tests and documents are outside it.

---

## Architecture Decisions

### Follow ipnsort where the port simplified it

The fix restores two steps of Rust's ipnsort that the port left out or changed, from `library/core/src/slice/sort/` of Rust 1.97.1: `shared/smallsort.rs`'s `small_sort_network` and the pivot handling of `unstable/quicksort.rs`. The precedent is the port itself, [lib/std/sort.cove:1](../lib/std/sort.cove#L1), which names each Rust step it follows; the new steps keep that habit and name their Rust counterparts.[^precedent]

### One small sort for every element type: networks, insertion, a merge

`small_sort<T>(data, n)` becomes ipnsort's `small_sort_network` for every `T`:

- Below 18 elements the whole range is one region; from 18 on, each half is a region (`presort`).
- A region of 13 or more elements gets the 13-element network on its first 13, one of 9 to 12 the 9-element network on its first 9; insertion sorts the rest of the region into place.
- From 18 elements, `merge_halves` merges the two sorted halves into a stack buffer of 32 elements, from both ends at once, and copies the result back.

| `n` | Regions | Networks | Merge |
|---|---|---|---|
| 8 | `[0, 8)` | none, insertion only | no |
| 12 | `[0, 12)` | `network9` on `[0, 9)` | no |
| 17 | `[0, 17)` | `network13` on `[0, 13)` | no |
| 30 | `[0, 15)`, `[15, 30)` | `network13` on each | yes |
| 32 | `[0, 16)`, `[16, 32)` | `network13` on each | yes |

`quicksort` hands every range of up to `SMALL_SORT` = 32 elements to it, Rust's threshold for this small sort. Rust uses it only for types of up to 8 bytes; std uses it for every type whose 32 elements fit in `SMALL_SORT_STACK` = 4,096 bytes of stack, so up to 128-byte elements, and insertion above that.[^every-type]

### One path for every length: the run check, then `quicksort`

`sort` returns at once below 2 elements; every other input goes through the run check and then `quicksort`, which hands a range of up to 32 elements straight to `small_sort`. The special case for up to 20 elements, insertion sort in std and in Rust, goes away, and with it a threshold.[^top-level]

| Input | Path | Measured |
|---|---|---|
| 16 random ints | run check stops at once, `small_sort` (one region, `network13` and insertion) | 42.8 ns; main 117.4, Rust 103.9 |
| 20 sorted ints | run check finds one run, returns | 8.4 ns; main 10.2, Rust 10.3 |
| 8 random ints | run check stops at once, `small_sort`, insertion only | 47.8 ns; main 45.0, Rust 41.0 |

The run check is two loops, one per direction, as Rust's `find_existing_run` is.

### The pivot in a local, one partition for both orders

`partition<T>(v, n, pivot, not_greater)` copies `*pivot` into a local before its loop, so no store into `v` can change it. It replaces `partition_less` and `partition_not_greater`, which differed only in the comparison: `quicksort` calls it with the constant `true` or `false`, and since it is `inline`, each call site becomes its own loop. The gap the loop fills is always the element just left of `right`, so the loop writes `right[-1]` and needs no `gap` pointer.[^partition]

### The networks are functions that are never inlined

`network9<T>` and `network13<T>` each loop over a `static const uint8_t PAIRS[][2]` table in their own body under `#pragma clang loop unroll(full)`, and carry `[[gnu::noinline]]`. Fully unrolled, each comparator becomes a compare and two conditional moves on registers. Inlined into `presort` beside each other, clang merges their common tail into one block with the indices in registers and on the stack; that cost 18% on 30 ints.[^noinline]

- The tables are `static const` locals, which a copied generic body may hold (spec 7.5), so `std::sort` still adds no C file of its own.
- `#pragma` in a function body is allowed ([Supported C](../.agents/ssot/supported-c.md)), and `std::text::utf8` already uses `#pragma clang loop` ([.agents/ssot/simd-in-std.md](../.agents/ssot/simd-in-std.md), plan choices of `std-simd-pass-text`).
- `swap_if_less<T>` is the comparator: it selects the two pointers with `__builtin_unpredictable`, as `search` does, and copies through them, Rust's `swap_if_less`.

### A non-total order still only rearranges

`merge_halves` checks that its two ends met: each half's front and back pointers must have consumed exactly that half. When they did not, the order is not total, and it returns without copying the buffer back, so `data` keeps its two sorted halves and every element once. Rust panics there; std keeps its documented promise that such an order gives an unspecified order but only rearranges the elements ([docs/std/sort.md](../docs/std/sort.md)). Every read stays inside the `n` elements whatever the comparisons answer.[^merge-bounds]

### `small_sort` stays total and stays the SIMD seam

`small_sort` is exported, so a caller may pass any `n`. It insertion-sorts when `n > SMALL_SORT` or when `sizeof(T) > SMALL_SORT_STACK / SMALL_SORT`, a constant per copy that clang folds away. `merge_halves` holds the 32-element buffer, so a copy for a large `T` never puts it on the stack, even at `-O0`. `small_sort` keeps its signature and stays the one function a vector sort would replace ([Sorting](../.agents/ssot/sorting.md), plan choices).

---

## Public API

Unchanged: `sort`, `search`, `heapsort`, `quicksort`, `pseudo_median`, `median3`, `swap`, `PSEUDO_MEDIAN`.

Changed meaning:

```cove
// Sorts by networks, insertion and a merge up to SMALL_SORT elements; by insertion beyond, or for large T.
void small_sort<T: ops::Ord>(T *data, size_t n);

enum : size_t {
    SMALL_SORT = 32,          // was 20
    SMALL_SORT_STACK = 4096,  // new
    PSEUDO_MEDIAN = 64,
};
```

Removed: `partition_less<T>`, `partition_not_greater<T>`.

New steps, exported because `sort`'s copies call them (spec 8.1), not meant for callers:

```cove
inline size_t partition<T: ops::Ord>(T *v, size_t n, const T *pivot, bool not_greater);
void insertion_sort<T: ops::Ord>(T *data, size_t n, size_t sorted);
void presort<T: ops::Ord>(T *data, size_t n);
[[gnu::noinline]] void network13<T: ops::Ord>(T *v);
[[gnu::noinline]] void network9<T: ops::Ord>(T *v);
inline void swap_if_less<T: ops::Ord>(T *a, T *b);
void merge_halves<T: ops::Ord>(T *data, size_t n);
```

---

## Implementation

The measured prototype of the whole module is `/tmp/claude-1000/s/900594461387/scratchpad/plan-std-sort-speed-work/final_sort.cove`; a scratch directory can be cleared, so the bodies that are not obvious are given here.

`small_sort` and `presort`:

```cove
void small_sort<T: ops::Ord>(T *data, size_t n) {
    if (n > SMALL_SORT || sizeof(T) > SMALL_SORT_STACK / SMALL_SORT) {
        insertion_sort<T>(data, n, 1);

        return;
    }

    // From 18 elements each half is sorted on its own, then the halves are merged; below, the whole range at once.
    bool halves = n >= 18;
    size_t half = n / 2;
    presort<T>(data, halves ? half : n);

    if (halves) {
        presort<T>(data + half, n - half);
        merge_halves<T>(data, n);
    }
}

void presort<T: ops::Ord>(T *data, size_t n) {
    size_t sorted = 1;

    if (n >= 13) {
        network13<T>(data);
        sorted = 13;
    } else if (n >= 9) {
        network9<T>(data);
        sorted = 9;
    }

    insertion_sort<T>(data, n, sorted);
}
```

The networks, Rust's `sort13_optimal` and `sort9_optimal` pair for pair:

```cove
[[gnu::noinline]] void network13<T: ops::Ord>(T *v) {
    static const uint8_t PAIRS[45][2] = {
        {0, 12}, {1, 10}, {2, 9}, {3, 7}, {5, 11}, {6, 8}, {1, 6}, {2, 3}, {4, 11}, {7, 9}, {8, 10}, {0, 4},
        {1, 2}, {3, 6}, {7, 8}, {9, 10}, {11, 12}, {4, 6}, {5, 9}, {8, 11}, {10, 12}, {0, 5}, {3, 8}, {4, 7},
        {6, 11}, {9, 10}, {0, 1}, {2, 5}, {6, 9}, {7, 8}, {10, 11}, {1, 3}, {2, 4}, {5, 6}, {9, 10}, {1, 2},
        {3, 4}, {5, 7}, {6, 8}, {2, 3}, {4, 5}, {6, 7}, {8, 9}, {3, 4}, {5, 6},
    };

#pragma clang loop unroll(full)
    for (size_t i = 0; i < 45; i++) {
        swap_if_less<T>(&v[PAIRS[i][0]], &v[PAIRS[i][1]]);
    }
}

// network9: the same shape, 25 pairs:
//     {0, 3}, {1, 7}, {2, 5}, {4, 8}, {0, 7}, {2, 4}, {3, 8}, {5, 6}, {0, 2}, {1, 3}, {4, 5}, {7, 8}, {1, 4},
//     {3, 6}, {5, 7}, {0, 1}, {2, 4}, {3, 5}, {6, 8}, {2, 3}, {4, 5}, {6, 7}, {1, 2}, {3, 4}, {5, 6},

inline void swap_if_less<T: ops::Ord>(T *a, T *b) {
    bool swapped = *b < *a;
    T *low = __builtin_unpredictable(swapped) ? b : a;
    T *high = __builtin_unpredictable(swapped) ? a : b;
    T held = *high;
    *a = *low;
    *b = held;
}
```

`partition`:

```cove
inline size_t partition<T: ops::Ord>(T *v, size_t n, const T *pivot, bool not_greater) {
    T p = *pivot;      // a local: a store into v could change *pivot, so the compiler would load it again each step
    T saved = v[0];    // v[0] becomes the gap, always just left of right, that each step fills
    T *end = v + n;
    size_t count = 0;

    for (T *right = v + 1; right < end; right++) {
        bool front = not_greater ? !(p < *right) : *right < p;
        right[-1] = v[count];
        v[count] = *right;
        count += front;
    }

    bool front = not_greater ? !(p < saved) : saved < p;
    end[-1] = v[count];
    v[count] = saved;

    return count + front;
}
```

`merge_halves`, ipnsort's `bidirectional_merge` with the back pointers kept one past their element, so none points before `data`:

```cove
void merge_halves<T: ops::Ord>(T *data, size_t n) {
    T merged[SMALL_SORT];
    size_t half = n / 2;
    const T *left = data;
    const T *right = data + half;
    const T *left_end = data + half;    // one past the element the back end takes next from each half
    const T *right_end = data + n;
    T *front = merged;
    T *back = merged + n;

    for (size_t i = 0; i < half; i++) {
        bool take_right = *right < *left;
        *front = *(take_right ? right : left);
        front++;
        right += take_right;
        left += !take_right;
        bool take_left = right_end[-1] < left_end[-1];
        back--;
        *back = *(take_left ? left_end - 1 : right_end - 1);
        left_end -= take_left;
        right_end -= !take_left;
    }

    if (n % 2 != 0) {
        bool from_left = left < left_end;
        *front = *(from_left ? left : right);
        left += from_left;
        right += !from_left;
    }

    if (left != left_end || right != right_end) {
        return;    // the order is not total: the halves stay
    }

    for (size_t i = 0; i < n; i++) {
        data[i] = merged[i];
    }
}
```

`insertion_sort` is today's `small_sort` body with its loop starting at `i = sorted` in place of 1.

---

## Ordered Implementation Steps

1. **Tests first** in `tests/std/source/sort_test.cove` (`## Expected Behaviour`): the network test, the `small_sort` lengths test, the chaos test extended to `small_sort`, and the large-element test (160- and 32-byte structs). With today's `sort.cove` the network test fails to compile (`network13` does not exist); keep it so until step 2. Check: `cove test --filter sort_test` in `tests/std` fails only on the missing names.
2. **`lib/std/sort.cove`**, in one change:
    1. The enum: `SMALL_SORT = 32` (Rust's `SMALL_SORT_NETWORK_THRESHOLD`), `SMALL_SORT_STACK = 4096` (Rust's `MAX_STACK_ARRAY_SIZE`), `PSEUDO_MEDIAN = 64`, each with its Rust name in its comment.
    2. `sort` ([lib/std/sort.cove:22](../lib/std/sort.cove#L22)): `if (n < 2) { return; }` in place of the `SMALL_SORT` case; the run check's loop ([lib/std/sort.cove:33](../lib/std/sort.cove#L33)) becomes `if (descending) { while (run < n && data[run] < data[run - 1]) { run++; } } else { while (run < n && !(data[run] < data[run - 1])) { run++; } }`, with the comment naming ipnsort's `find_existing_run`; the rest unchanged.
    3. `small_sort`: the body of `## Implementation`, with the doc comment of the prototype.
    4. `quicksort`: `partition<T>(data + 1, n - 1, data, true)` and `… false)` in place of the two calls at [lib/std/sort.cove:145](../lib/std/sort.cove#L145); the loop condition stays `n > SMALL_SORT`, now 32.
    5. Replace `partition_less` and `partition_not_greater` ([lib/std/sort.cove:189-235](../lib/std/sort.cove#L189)) by `partition`.
    6. Add `insertion_sort`, `presort`, `network13`, `network9`, `swap_if_less` and `merge_halves` after `partition`, before `swap`, each with a doc comment (std's rule).
    Check: `grep -rn 'partition_less\|partition_not_greater' lib/std` prints nothing; the size formula of `## Verification` gives at most 230.
3. **Generated C check.** `cove emit` on a scratch file whose `main` sorts an `int` array: the copy `std__sort__network13__int` exists, is `static`, and carries `noinline`; no `.c` file for `std::sort` is written (only `std__sort.cove.h` and its types header). Check by listing the scratch build's `c/` directory.
4. **Benchmarks.** Beside `sorts_100000_ints` ([tests/std/source/sort_test.cove:328](../tests/std/source/sort_test.cove#L328)), add a benchmark `sorts_30_ints` that sorts successive 30-element chunks of a 65,536-int pool against `qsort`, so a change to the small sort shows in `cove test --bench`.
5. **Documents and records** (`## Documentation Impact`).
6. **`make test`** through the guard.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `lib/std/sort.cove` |
| Modify | `tests/std/source/sort_test.cove` |
| Modify | `docs/std/sort.md` |
| Modify | `docs/rationale.md` |
| Modify | `.agents/ssot/sorting.md` |
| Modify | `.agents/ssot/simd-in-std.md` |
| Modify | `.agents/ssot/README.md` |
| Modify | `ROADMAP.md` |

---

## Expected Behaviour

All unit-testable in `tests/std/source/sort_test.cove`, beside the tests that stay as they are (they already sort every length up to 400 on five patterns, 100,000 on three, and an order that is not total up to 2,000).

- **Networks sort.** `network9<uint8_t>` sorts all 2^9 inputs of 0s and 1s and `network13<uint8_t>` all 2^13, so by the 0-1 principle every input; a 13-element input `{12, 11, …, 0}` comes out `{0, 1, …, 12}`.
- **Every small length.** For every `n` from 0 to 40, on each `Pattern` of the file, `small_sort<int>` gives `qsort`'s order; 33 to 40 take the insertion path.
- **Lengths around the thresholds.** `sort<int>` on 2, 17, 18, 32, 33, 64 and 65 random elements gives `qsort`'s order (covered by `short_inputs_sort_as_qsort_does`, which runs every length to 400); 0 and 1 elements, a null `data` with 0, stay untouched (`no_element_and_one_element`).
- **Runs.** An ascending or strictly descending input of every length to 400 comes out sorted (covered by the same test's `ASCENDING` and `DESCENDING` patterns), now through the two-loop run check.
- **A non-total order only rearranges.** `check_chaos` also runs `small_sort<Chaos>` on lengths up to 40; the guards stay `-1` and each id appears once, in particular at 18 to 32, where `merge_halves` finds its ends not meeting.
- **Large elements.** A 160-byte struct ordered by its first field (over `SMALL_SORT_STACK / SMALL_SORT` = 128 bytes, so `small_sort` insertion-sorts) and a 32-byte one (networks) sort as `qsort` does on 1,000 random keys.
- **Strings.** `views_sort_and_search_by_bytes` and `zero_strs_sort_and_search_as_empty_views` pass unchanged: `Str` takes the network path.
- **Determinism.** `equal_elements_take_the_same_order_each_time` passes unchanged.
- Manual, by `cove test --bench`: `sort::sort<int>` against `qsort` on 30 and 100,000 ints; the times against Rust are in the addendum and need Rust, so they are not part of `make test`.

---

## Verification

- `make test` through the guard, with std's tests in debug, release, `-UNDEBUG`, UBSan and the wider instruction sets.
- **Size:** `grep -v '^\s*$' lib/std/sort.cove | grep -v '^\s*//' | grep -v '^\s*/\?\*' | wc -l` prints at most 230 (it prints 142 before the change).
- `grep -rn 'partition_less\|partition_not_greater' lib docs tests .agents` prints nothing.
- `tests/project/test_vscode.sh` passes: every new declaration has a doc comment.
- `cove test --bench --filter sort_test` in `tests/std`: `sort::sort<int>` faster than `qsort` on 30 and 100,000 ints.
- Optional, against Rust: the bench project of the prototype (`bench2/` in the scratch directory above, with `rust/` beside it) runs `cove test --bench --filter sort_test::proto_` against Rust's `sort_unstable`; `plans/std-benchmark-comparisons.md` makes such a comparison part of the repository.

---

## Documentation Impact

- **`docs/std/sort.md`:** the cost table's `sort` row: nothing below 2 elements; else the run check, at most `n - 1` comparisons, which ends the sort when the input is one run (plus `n/2` swaps when it descends); else `n` ≤ 32: `small_sort`; else O(n log n) as now, quicksort's ranges of up to 32 going to `small_sort`. The `small_sort` row: "up to 32 elements: a 13- or 9-element sorting network on each half (on the whole range below 18), insertion of the rest of each half, and a merge of the halves through a stack buffer of 32 elements; at most 206 comparisons at 32 and 103 at 17. Insertion sort beyond 32 elements, or when 32 elements take more than 4,096 bytes." The list of steps ([docs/std/sort.md:89](../docs/std/sort.md#L89)) names `partition`, `insertion_sort`, `presort`, `network13`, `network9`, `swap_if_less` and `merge_halves` in place of `partition_less` and `partition_not_greater`, and the thresholds `SMALL_SORT` (32), `SMALL_SORT_STACK` (4096) and `PSEUDO_MEDIAN` (64). The stack line adds `small_sort`'s buffer of 32 elements, at most 4,096 bytes.[^comparisons]
- **`docs/rationale.md`:** remove the "Not chosen" line about sorting networks ([docs/rationale.md:1443](../docs/rationale.md#L1443)); in its place add one about a vector sort for arithmetic keys, which needs the element type and so specialisation (spec 8).
- **`.agents/ssot/sorting.md`:** the summary line: `small_sort` is ipnsort's network small sort. Decisions: add, dated 2026-12-05, that the user lifted the deferral ("Don't treat those as 'fixed'. As long as we have good and performant results for the operations, it's fine."), and that this plan's networks supersede it, with the 100,000-int and 30-int numbers. Plan choices (plan `std-sort-speed`): `SMALL_SORT` 32 (Rust's); every input of 2 or more elements through the run check, with no insertion case up to 20 as Rust has, and the run check in two loops; one small sort for every type up to 128 bytes, insertion above, unlike Rust's three by type; networks `noinline` with their tables in their bodies, and why; the pivot in a local; one `partition`; `merge_halves` keeping the halves when the ends do not meet. Remove "sorting networks … left out" from the earlier plan choices and the known gap's network wording; the vector-sort gap stays.
- **`.agents/ssot/simd-in-std.md`:** in the 2026-12-05 decisions, "sorting networks in `small_sort` are deferred" becomes "were deferred, then adopted the same day as portable code by plan `std-sort-speed` ([Sorting](sorting.md))".
- **`.agents/ssot/README.md`:** the Sorting line ends "`small_sort` is ipnsort's network small sort" in place of "sorting networks in `small_sort` deferred".
- **`ROADMAP.md`** item 3: "Sorting networks or a vector sort for arithmetic keys are deferred (decided 2026-12-05) …" becomes: sorting networks were adopted in portable code (`plans/std-sort-speed.md`); a vector sort for arithmetic keys needs specialisation.

---

## Potential Challenges

- **Clang could merge or spill the networks another way in a later version.** The bench `sorts_30_ints` shows it; the generated-C check of step 3 pins the `noinline`.
- **`[[gnu::noinline]]` on a generic.** The prototype compiled it on copies in a project with `-O2` and LTO; if a debug or UBSan build warns, the warning names the attribute, and the attribute stays since it changes no behaviour.
- **UBSan.** `merge_halves` never forms a pointer before `data` (its back pointers stay one past), and `right[-1]` in `partition` is at least `v`. The UBSan run of `tests/std` checks both.
- **`-Wcast-qual` and the strict flags of `make test`:** `merged` is `T[]`, written through `T *`; the reads go through `const T *`; no cast.

---

## Critical Files

- [lib/std/sort.cove](../lib/std/sort.cove): the module, the precedent for naming Rust's steps.
- `~/.rustup/toolchains/stable-x86_64-unknown-linux-gnu/lib/rustlib/src/rust/library/core/src/slice/sort/shared/smallsort.rs`: `small_sort_network`, `sort9_optimal`, `sort13_optimal`, `swap_if_less`, `bidirectional_merge`.
- `…/sort/unstable/quicksort.rs`: `partition` and `partition_lomuto_branchless_cyclic`.
- [tests/std/source/sort_test.cove](../tests/std/source/sort_test.cove): `check_chaos` and the qsort oracle.
- [docs/std/sort.md](../docs/std/sort.md), [.agents/ssot/sorting.md](../.agents/ssot/sorting.md).

---

## Non-Goals

- **A vector sort for arithmetic keys** (AVX-512 or Neon): it needs the element type, so specialisation, which spec 8 defers.
- **Rust's three small sorts by type** (`small_sort_general` with `sort4_stable`/`sort8_stable` for 9 to 85 bytes, insertion at 16 above): measured, the network sort was faster than Rust's on 30 and 200 16-byte `Str`s, 3 to 4% slower on 10,000 and 100,000, equal on 1,000,000, and 8 to 24% faster on 32-byte records, so one sort serves every type up to 128 bytes.
- **The branchy Hoare partition for elements above 96 bytes** and a stable sort: unchanged from plan `std-sort`.
- **Closing the last 3 to 6% at 200 to 1,000,000 random ints, 5 to 6% on few distinct values.** It is the partition loop: clang 20 at `-O2` emits 19 or 20 instructions per two elements where rustc's LLVM emits 16, with a second loop counter; the loop is bound by its load-after-store chain, and four rewrites (pointer loop, `unroll_count(2)`, a manual two-step unroll, no pragma) moved the instruction count but not the cycles.

---

## Addendum: Measurements

**How.** Ryzen 9 7900 (Zen 4), WSL2, 2026-12-05. Cove from main (e56616d2), release test profile: `-O2`, LTO, clang 20. Rust 1.97.1, `opt-level = 3`, `codegen-units = 1`, `panic = "abort"`, as a static library linked into the same test executable. Each line is `std::bench`'s median of 21 samples of at least 10 ms, the Cove and Rust variants interleaved, every run under the shared lock so no other benchmark ran. Each iteration copies the next chunk of a pool of at least 65,536 elements (or of `n`) and sorts it, both sides alike, so short sorts do not see the same input twice in a row. Random ints are xorshift64 over the whole range; "few distinct" are random in 0..19; strings are 4 to 16 random lowercase bytes. `perf stat` counts are of 3,000,000 sorts of 30 or 300 of 100,000, user space; Rust's two figures at 30 come from two versions of the counting driver, which fed the pool differently, and the final prototype's branch misses were not counted.

**Random ints**, ns per sort; "÷" is Rust's time divided by std's, below 1 where Rust is faster. The main and prototype rows each come from their own interleaved runs against Rust, one after the other in one session under the lock.

| n | main | Rust | ÷ | prototype | Rust | ÷ |
|---|---|---|---|---|---|---|
| 30 | 226.21 | 67.04 | 0.296 | 67.70 | 69.67 | 1.03 |
| 200 | 1,839.08 | 864.72 | 0.470 | 921.81 | 878.36 | 0.953 |
| 10,000 | 119,475 | 72,743 | 0.609 | 78,487 | 75,691 | 0.964 |
| 100,000 | 1,360,354 | 899,614 | 0.661 | 955,833 | 904,775 | 0.947 |
| 1,000,000 | 15,658,354 | 10,533,924 | 0.673 | 11,525,078 | 11,130,617 | 0.966 |

**Few distinct values** (random in 0..19), same runs:

| n | main | Rust | ÷ | prototype | Rust | ÷ |
|---|---|---|---|---|---|---|
| 30 | 223.33 | 66.77 | 0.299 | 67.17 | 69.26 | 1.03 |
| 200 | 936.76 | 818.79 | 0.874 | 848.66 | 862.90 | 1.02 |
| 10,000 | 26,664 | 24,798 | 0.930 | 26,667 | 25,314 | 0.949 |
| 100,000 | 259,810 | 243,312 | 0.936 | 270,808 | 256,939 | 0.949 |
| 1,000,000 | 2,558,834 | 2,404,082 | 0.940 | 2,667,624 | 2,507,151 | 0.940 |

On few distinct values the large sizes are partition-bound (the equal-pivot step splits off most of each range), so they keep the partition loop's gap of Non-Goals. Compare the ratios, not the absolute times: Rust's own times at 100,000 and 1,000,000 were 4 to 6% higher in the prototype's runs than in main's, and std's moved with them.

**Short and sorted inputs** (prototype runs as above; main's short random rows from an earlier run of the same session):

| Input | main | prototype | Rust (with the prototype) |
|---|---|---|---|
| 8 random | 45.00 | 47.82 | 41.03 |
| 12 random | 79.75 | 36.46 | 71.40 |
| 16 random | 117.39 | 42.80 | 103.86 |
| 20 random | 151.94 | 49.65 | 142.93 |
| 8 ascending | 5.07 | 4.50 | 4.98 |
| 20 ascending | 10.20 | 8.43 | 10.34 |
| 30 ascending | 19.65 | 14.34 | 14.27 |
| 100,000 ascending | 47,535 | 28,517 | 47,173 |

**Other element types**: `Str` against Rust's `&[u8]` (both 16 bytes, ordered by bytes, then length), and a 32-byte struct ordered by a `uint64_t` key through an `inline` `compare`, against a `#[repr(C)]` Rust struct ordered by the same key. Main's rows from an earlier run of the same session.

| Input | main | Rust | prototype | Rust | ÷ |
|---|---|---|---|---|---|
| 30 `Str` | 586.21 | 578.75 | 477.81 | 576.66 | 1.21 |
| 200 `Str` | 5,340.17 | 4,820.98 | 4,601.02 | 4,850.11 | 1.05 |
| 10,000 `Str` | 416,778 | 375,357 | 390,957 | 375,234 | 0.960 |
| 100,000 `Str` | 5,170,458 | 4,755,633 | 4,861,272 | 4,702,843 | 0.967 |
| 1,000,000 `Str` | 85,776,176 | 79,047,546 | 83,666,281 | 83,777,403 | 1.00 |
| 30 records | 281.88 | 360.34 | 284.97 | 353.69 | 1.24 |
| 200 records | 2,388.53 | 2,771.31 | 2,386.82 | 2,775.62 | 1.16 |
| 10,000 records | 175,073 | 192,668 | 174,399 | 189,604 | 1.09 |
| 100,000 records | 2,125,913 | 2,297,807 | 2,056,037 | 2,219,357 | 1.08 |

**Where the gap was** (100,000 random ints, Rust's time divided by std's; std::bench):

| Step | Rust ÷ std |
|---|---|
| main's `sort` | 0.649 |
| pivot in a local | 0.682 |
| plus the network small sort at 32, networks inlined | 0.894 |
| plus the networks `noinline` | 0.954 |
| plus the two-loop run check and one path for every length (the final prototype, its own run) | 0.947 |

**Counters** (`perf stat`, user space):

| | cycles per sort | branch misses per sort |
|---|---|---|
| main, 30 ints | 1,116 | 32.9 |
| prototype with inlined networks, 30 ints | 398 | 0.21 |
| prototype, 30 ints | 327 | not counted |
| Rust, 30 ints | 311 to 350 | 0.15 to 0.9 |
| main, 100,000 ints | 6.68 M | 125,000 |
| prototype, 100,000 ints | 4.59 M | not counted |
| Rust, 100,000 ints | 4.37 M | 41,800 |

---

## Notes

[^precedent]: Searched for an earlier std module that ports a reference algorithm and changes it: `std::fmt` follows Żmij and fast_float the same way, naming the source's steps. No other std module has sorting networks or a stack merge buffer, so `network13`, `network9` and `merge_halves` are new shapes, each a direct port of a named Rust function.

[^every-type]: Rust picks among three small sorts by the element's traits and size: `small_sort_network` up to 8 bytes, `small_sort_general` (stable 4- and 8-element sorts into a scratch buffer, insertion, the same merge) up to 85 bytes, and insertion at 16 above. Cove has no specialisation, but `sizeof(T)` is a constant in each copy. Measured on 16-byte `Str` the network sort was 21% faster than Rust's `small_sort_general` at 30 strings, 5% at 200, 4% slower at 10,000, 3% slower at 100,000 and equal at 1,000,000; on a 32-byte record ordered by a `uint64_t` key it was within 1% of main's insertion sort up to 10,000 and 3% faster at 100,000, and beat Rust by 8 to 24% (Addendum, other element types). One sort for every type is the simpler design and measured at least as well; a second small sort would add about 40 lines. The 4,096-byte limit is Rust's `MAX_STACK_ARRAY_SIZE`.

[^top-level]: Measured against keeping Rust's insertion up to 20 (all in ns, random ints, std::bench): 12 elements 36.5 against 79.8, 16 42.8 against 117.4, 20 49.7 against 151.9, while 8 elements cost 47.8 against 45.0, the run check's one comparison and its mispredicted branch; sorted inputs got faster, 8 elements 4.5 against 5.1 and 20 8.4 against 10.2. A separate case for up to 8 elements would win back about 3 ns there for another threshold and branch, so it is left out. Rust keeps insertion up to 20 in `sort_unstable`, which it inlines into every caller.

[^partition]: `perf annotate` of main's partition showed `mov (%r14),%ecx`, the pivot's load, inside the loop: the pivot is `data[0]` and the loop stores into `data[1 + …]`, which clang cannot prove apart. Copying it into a local alone took 100,000 ints from 1.42 to 1.33 ms. For a struct `T` the copy costs one element copy per partition, against a compare per element.

[^noinline]: With the networks inlined, `objdump` of the copy showed the 13-element network on registers up to its middle, then about 40 constants loaded into registers and stack slots and a jump into a block shared with the 9-element network, its comparators indexed by those registers. `[[gnu::noinline]]` on both took 3,000,000 sorts of 30 ints from 1,194 M to 982 M cycles and 100,000 ints from 1.045 to 0.95 ms. Writing the two networks as separate `inline` functions did not help: the code was the same. Rust's own sort keeps `sort9_optimal` and `sort13_optimal` apart in its output.

[^merge-bounds]: In step `i` of `half` steps, the front pointers have moved `i` times in all, so `left` ≤ `data + half - 1` and `right` ≤ `data + n - 1`; the back pointers have moved `i` times, so `left_end - 1` ≥ `data` and `right_end - 1` ≥ `data + half`. The odd element's read is at most `data + n - 1`. This holds for any answers of `<`, so an order that is not total reads nothing outside `data[0..n)`.

[^comparisons]: At 32 elements: 45 comparators per half, insertion of the 14th to 16th element of each half at most 13 + 14 + 15 = 42 comparisons, and 32 for the merge: 2 × 87 + 32 = 206. At 17 (no merge): 45 + 13 + 14 + 15 + 16 = 103. Insertion alone at 32 is at most 496.

---

## Implementation Notes

- **The module is the prototype.** `lib/std/sort.cove` is `final_sort.cove` of the planner's scratch directory, with three comments rewrapped to 120 columns: the enum's, `small_sort`'s note on 18, which now says that it is ipnsort's point for merging (Rust's `len < 18`, which names no constant), and `presort`'s doc comment, which also says that it is a step of `sort`. It measures 220 lines by the formula of `## Verification`, within the 230 of the budget.
- **The large-element test** fills a 160-byte `Wide` and a 32-byte `Narrow` record, each with its key in its first and its last field, and checks that every record comes out whole (the two fields still equal) and in `qsort`'s key order: with whole records checked, a move of part of an element shows too. The test is `large_and_small_records_sort_whole`; `RECORDS` (1,000), `SMALL_MAX` (40), `POOL` (65,536) and `CHUNK` (30) are enumerators beside the file's others.
- **The chaos test** runs `small_sort<Chaos>` inside `check_chaos` for lengths up to `SMALL_MAX`, and a second loop runs `check_chaos` at every length from 0 to 40, since the existing loop steps by 7 and so reaches only 21 and 28 of the lengths 18 to 32 at which `merge_halves` runs.
- **Mutations checked.** With the last comparator of `network13` left out and `merge_halves`' check of its ends removed, both at once, the network, `small_sort`, record and chaos tests failed (the chaos test with ids repeated at length 21); with the module as committed all fifteen pass.
- **docs/rationale.md**, beyond the plan's line on sorting networks: the sentence "about 5 times faster than glibc's `qsort`" now says about 7.5, from the measurement after the round 1 fix, a sentence gives the small sort and its figure at 30 ints, and the Cost paragraph names `small_sort`'s stack buffer, as the sort reference's cost table does.
- **Measurements, step 4** (`cove test --bench --filter sort_test` in `tests/std`, release test profile, alone behind the lock, Ryzen 9 7900, 2026-12-06). Before, the base's `sort.cove` with the new tests less the network test, which needs the new names (through `COVE_HOME` on a copy of `lib/`): 100,000 ints 1,223,320.50 ns ±0.7% against `qsort`'s 6,433,742.00 (5.26 times), 30 ints 200.45 ns ±1.8% against 570.19 (2.84 times). After: 100,000 ints 870,464.69 ns ±1.7% against 6,488,900.00 (7.45 times), 30 ints 57.02 ns ±2.2% against 569.95 (9.99 times).
- **Step 3**, `cove emit` of a program that sorts 40 `int`s: `std__sort__network13__int` and `std__sort__network9__int` are `static` and `[[gnu::noinline]]` in `main.c`, and the build writes `main.c`, `std__error.c` and `std__io.c`, none for `std::sort`.
- **Audit round 1, `merge_halves` out of line.** The plan made the networks `[[gnu::noinline]]` only; `merge_halves` and `small_sort` were inlined into the recursive `quicksort` for `int`, whose frame then held the 128-byte buffer at every level (`sub $0x88,%rsp` in `std__sort__quicksort__int`), so the documents' "one buffer of 32 elements, at most 4,096 bytes" was wrong. `merge_halves` is now `[[gnu::noinline]]` too. The invariant: the buffer lives only in `merge_halves`' frame, and `merge_halves` calls nothing that sorts, so at most one buffer is on the stack at any time; `small_sort` and `quicksort` keep no buffer of their own. After it, `std__sort__quicksort__int` subtracts nothing from `%rsp` beyond its pushes, `std__sort__merge_halves__int` subtracts 0x80, and for a 32-byte record `quicksort` 0x28 and `merge_halves` 0x408. It costs nothing measurable: two runs each, alternated behind the lock, gave 100,000 ints 847,736.62 and 860,492.94 ns inlined against 839,080.31 and 831,187.19 out of line, and 30 ints 57.35 and 57.01 against 57.44 and 56.54. The sort reference's per-call cost also names the element copies that each `quicksort` call's swaps and partitions hold, which with `partition` now `inline` sit in its frame, and the rationale's 200 ns is "the sort before them", which insertion-sorted ranges of up to 20 after a partition, not insertion alone. After the fix, the same benchmark alone behind the lock: 100,000 ints 850,015.12 ns ±1.5% against `qsort`'s 6,501,268.00 (7.65 times), 30 ints 58.06 ns ±0.6% against 568.34 (9.79 times); the rationale and the sorting decisions quote these.
- **Audit round 2** closed round 1's finding with no new one. Of its advisories, the sorting decisions now record `merge_halves`' attribute as a plan choice, and the sort reference names insertion's element copy beside those of the swaps and partitions.
- **Final audit round** found nothing blocking. Of its advisories, `merge_halves`' doc comment now says that ends which do not meet come only from an order that is not total, rather than that such an order always leaves them apart; `insertion_sort`'s ends "A step of `sort`." as its siblings' do; and the sort reference says that a half or range takes a network only from 9 elements. These comment changes came after `make bench-compare` measured the code commit, and keep every line where it was, so the generated C and the measured code are the same.
- **Review fixes (2026-12-06)**, one line each, folded into the commits they change:
    - *The networks' loop bounds* are `sizeof(PAIRS) / sizeof(PAIRS[0])`, so each table's size is written once, in its declaration; the copies compile to the same code, as the bound is the same constant.
    - *The record tests share one helper:* `Wide` and `Narrow` are the paddings of one generic `Record<P>` with one `impl<P> ops::Ord`, and one `static` generic `records_sort_like_qsort<P>` fills and checks the records the test passes it, in place of two copies that differed only in the type.
    - *Sort figures (user decision, 2026-12-06: every figure quotes the performance page or names its own benchmark, date and machine):* the rationale's comparison with `qsort` quotes the performance page's default-flags row, linked, in place of "about 7.5", which matched neither run (7.65 in `tests/std`, 7.54 on the page); the rationale's 58 and 200 ns name `sorts_30_ints` (2026-12-06, Ryzen 9 7900), as the sorting decisions' 0.85 and 1.22 ms and 58 and 200 ns now name both benchmarks; the deferral's numbers from plan `std-simd-pass-leaves` are given as that plan's time ratios, as its "15% faster" (0.835), "6% slower" (1.05) and "2% faster" (0.988) were not exact; the plan choices' figures name this plan's measurements, give 2.2 to 3.1 times for 12 to 20 `int`s (79.75 against 36.46 ns and 151.94 against 49.65), the cycles of the inlined networks (398 against 327 a sort, where "18% slower" was inexact), and Rust's time against std's on `Str` and records, where "as fast or faster" did not hold at 10,000 and 100,000 `Str`s (0.960 and 0.967).
    - *The CRC-32 quote follows this branch's run:* the rationale's comparison of `crc32::update` with crc32fast and libdeflate, which the CRC-32 plan wrote from its own block of the performance page, quotes this branch's block, 54.63 ns against 65.95 and 66.55 against 238.46, as this branch replaces the page's results.
