# Collections of std slower than their counterparts

Date: 2026-12-29, with a second measurement on 2026-12-30. Scope: the rows of `make bench-compare` where a collection of std takes longer than C, C++, Rust or Zig, now that `std::list`, `std::deque`, `std::bitset`, the heap steps and the stable sort check their arguments in every build. Nothing in Cove had changed when it was written. The trials ran on scratch copies of `lib/` from main at 81e1bf6e9.

## Summary

- **One change to std is worth making:** `Map` finds free slots by a count while its table is rebuilt. It keeps the checks and the public API. A `put` of 10,000 `uint64_t` went from 115 to 60 µs, against 94 µs in Zig, the best counterpart.
- **Two more looked worth making and are not.** Both gained in the first trial, and the second measurement (2026-12-30) showed what they lose:

    | Change | Gains | Loses |
    | --- | --- | --- |
    | `BitSet`: words of a type that cannot alias the size | 9 to 13% on `insert`, `remove` and `flip` in one loop | up to 11% in another loop, and callers of `popcount::count` |
    | `SegmentedList`: shelf addresses with the start subtracted | 9 to 15% on random `at` | 20% on `push` into memory the list has |

- **The checks are the whole gap on three rows.** With only the checks removed, `BitSet`'s `insert` and `contains` and `Deque`'s reads are level with C and C++ again. No cheaper form of the check was found for `contains` or for `Deque`.
- **The check does not stop clang from vectorizing a matrix product on `List`.** It adds about 4 ns to each row. That doubles the time at 64 × 64 and adds 14% at 512 × 512. [The rationale](../docs/rationale/arrays-as-slices.md) said otherwise. The branch `feature/slice-check-cost` corrects it.
- **The other rows below 1 are not worth a change now.** Most are within 9% of the counterpart, or depend on the flags or the compiler. The sparse `BitSet` walk is up to 13% behind, and no change to it held in both flag sets.

`BitSet` gets unchecked methods too, as the lists and `Deque` have (user decision, 2026-12-29; [BitSet](#bitset)).

## How it was measured

- **Machine:** Ryzen 9 7900 under WSL2, with the tools of `docs/performance/results.md`: clang 20.1.2, clang 22.1.8, rustc 1.97.1 and Zig 0.17.1.
- **Builds:** made with the functions of `bench/compare/run.py`, one directory for each variant. The same-answer tests passed in each one. The `Rust LLVM 20` variant was built but not timed.
- **Not a plain `make bench-compare`.** Other sessions were using the machine, so a script ran the collection benchmarks alone, one process at a time. It waited for a quiet second before each, and repeated a benchmark if other processes had used more than about three cores during it. Most spreads are 1 to 3%.
- **One process ran throughout:** a stray `./x-O0`, on one core of 24.
- **Ratios** are the counterpart's time divided by std's, as in the published table. Below 1, std is slower.
- **Causes** come from the machine code, from builds that change one thing, and from hardware counters.
- **The second measurement** (2026-12-30) timed two programs of its own, not the benchmark. Each variant was built with both flag sets and at two code placements, from a copy of `lib/` with that one change. Six rounds took the variants in turn, pinned to one core. A run counted only when other processes used less than 0.6 of a core during it.
- **Not measured again under quiet conditions:** the heap, map hits, the ordered map's walk and ranges. In the first, noisier run none of them was below 1. `SmallList` has no row in the benchmark.

## Rows below 1

Release profile, clang 20.

| Work | Counterpart | Default | `x86-64-v3` | Published, default |
| --- | --- | --- | --- | --- |
| BitSet `insert` | `std::bitset` (C++) | 0.86 | 1.01 | 0.994 |
| | `bit-set` (Rust) | 0.90 | 1.06 | 1.07 |
| | `DynamicBitSet` (Zig) | 0.93 | 1.08 | 1.12 |
| BitSet `contains` | `std::bitset` (C++) | 0.83 | 0.91 | 0.993 |
| | `DynamicBitSet` (Zig) | 0.83 | 0.86 | 0.989 |
| BitSet walk, 1% set | `bit-set` (Rust) | 0.91 | 1.13 | 1.06 |
| | `DynamicBitSet` (Zig) | 0.87 | 0.98 | 0.988 |
| BitSet walk, 50% set | `bit-set` (Rust) | 0.95 | 1.13 | 0.96 |
| | `DynamicBitSet` (Zig) | 0.94 | 0.96 | 1.07 |
| Deque random reads | ring buffer (C) | 0.88 | 0.82 | 1.0 |
| | `Deque` (Zig) | 0.92 | 0.96 | 1.09 |
| Map `put`, 10,000 | `HashMap`, foldhash (Rust) | 0.98 | 0.96 | 0.944 |
| | `AutoArrayHashMap` (Zig) | 0.82 | 0.69 | 0.722 |
| Map walk | `HashMap`, SipHash (Rust) | 0.93 | 1.02 | 0.888 |
| Map `get`, miss | `HashMap`, foldhash (Rust) | 0.92 | 1.01 | 1.06 |
| OrderedMap `get`, `Str` | `BTreeMap` (Rust) | 0.97 | 0.96 | 0.965 |
| List `extend` by 8 | `Vec` (Rust) | 0.96 | 1.06 | 1.01 |
| List `insert`, `remove` | `ArrayList` (Zig) | 1.00 | 0.99 | 0.992 |
| SegmentedList `at` | `Vec` (Rust), one block | 0.66 | 0.63 | 0.656 |
| SegmentedList walk | `Vec` (Rust), one block | 0.67 | 0.99 | 0.678 |
| `sort` | `sort_unstable` (Rust) | 0.96 | 0.99 | 0.951 |
| `sort_with` | `sort_unstable_by` (Rust) | 0.97 | 0.98 | 0.95 |
| `sort_stable` | `sort` (Rust) | 0.97 | 0.99 | 0.984 |

`OrderedMap`'s `get` that misses was published at 0.999 against Abseil's `btree_map`, and at 0.839 with `x86-64-v3`. It now reads 1.09 and 1.05, so it is no longer below 1.

## Map

**Cause.** A new map grows from 16 slots, doubling each time, and more than half of `put`'s time goes to rebuilding the table.

- `_Table::rehash` writes one control byte for each slot it moves. It then loads the whole 16-byte group to find the next free slot, often in the same group.
- The processor cannot pass a byte that was just written to a wider load, so the load waits for the store.
- The counter for such loads (`ls_bad_status2.stli_other`) shows 30,100 a round before the change and 13,200 after it.

**Options.**

| Option | Growing to 10,000, small test | Memory |
| --- | --- | --- |
| Today | 141 to 150 µs | |
| **Count each group's slots in its last control byte while rebuilding** | 96 to 101 µs | the same |
| Grow by 4 below 4,096 entries | 66 to 80 µs | up to twice the slots |
| Both | 57 to 65 µs | up to twice the slots |
| Copy slots by a constant size | no change; clang already inlines the copy | the same |
| `reserve` first, in the caller, with today's code | 52 to 55 µs | the same or less |

In `bench/compare`, the count takes `put` from 115 to 60 µs at default flags and from 114 to 60 µs with `x86-64-v3`. The ratios become 1.8 against Rust's foldhash map and 1.5 against Zig's.

Other sizes, in ns a key, from the quieter of two rounds. The machine was not controlled here, and in the noisier round the count read slower at some sizes (24.9 against 18.2 ns at 7,000 `uint64_t` keys):

| Keys | `uint64_t` to `uint64_t` | `Str` to `uint32_t` | `uint64_t` to 40 bytes |
| --- | --- | --- | --- |
| 10 | 9.9 → 9.9 | 9.9 → 9.9 | 9.9 → 9.9 |
| 100 | 13.3 → 9.1 | 12.5 → 8.7 | 14.6 → 9.5 |
| 1,000 | 15.1 → 8.7 | 14.6 → 9.5 | 44.3 → 37.7 |
| 10,000 | 12.5 → 8.4 | 26.5 → 25.1 | 65.2 → 60.5 |
| 100,000 | 28.5 → 24.4 | 29.6 → 33.7 | 61.1 → 45.2 |
| 1,000,000 | 61.8 → 55.0 | 92.1 → 88.8 | 123.5 → 116.4 |

**Recommendation:** make the count. It is 18 more lines, in one function that `Map` and `Set` share, and std's map and set tests pass with it, asserts on. The code is in the [appendix](#appendix-the-map-change). Its constants also fit the 8-slot groups of AArch64 and the portable code, but it has not run there. Growing by 4 is not recommended, because the memory cost falls on every map and `reserve` gives the same gain where it matters.

**The walk and the miss** need no change. The walk is behind only at default flags. Compiled by clang 22, a miss takes 2.74 ns instead of 3.39, which puts it at 1.12 against Rust, so that gap is in clang 20's code. The walk's gap was not traced further.

## BitSet

**Cause of `insert` and `contains`:** the checks added on 2026-12-28. With only the checks removed, std is at 1.0 against C++ in both. The cost has separate parts:

- **`insert` loads the size again each time.** `_words` is a `uint64_t *` and `_size` a `size_t`, the same C type on Linux. So clang must assume that a store to a word can change the size.
- **`contains` is no longer unrolled.** The check is a second exit from the loop, and clang does not unroll such a loop by itself.

**Options,** in the benchmark at default flags, 1M operations:

| Option | `insert` | `contains` |
| --- | --- | --- |
| Today | 650 µs | 462 µs |
| **Store through `unsigned long long`** | 568 µs | 468 µs |
| `#pragma clang loop unroll_count(4)` in the caller | 579 µs | 423 µs |
| Loops aligned to 64 bytes | 634 µs | 448 µs |
| No check | 539 µs | 379 µs |

- **The word type** is the only one of these that std can apply itself. The trial changed the store in `insert` alone, by a cast. A real change must give the field and all its uses the type, since mixing the two types on one object breaks C's aliasing rules. In a small C test the same change was 11% slower at default flags and 6% faster with `x86-64-v3`, so it was measured again (below).
- **The pragma** is a choice for one measured loop. On the `List` matrix product it makes the loop three times slower.

**Cause of the walk:** mostly not std. At default flags the inner loops of std, Rust and Zig have nearly the same instructions.

- A walk of a half-full set mispredicts one branch a word (17,000 for 16,384 words) and spends about 2 cycles an element.
- It runs at one of two speeds, about 220 or 290 µs with `x86-64-v3`, for loops with the same instructions. Placement of the code is the likely reason, but this is not proven.
- The sparse benchmark understates a real walk. It repeats one walk, and the processor learns its branches (under 100 mispredictions a pass). With other work in between, the same kind of walk took about three times as long.

Walking with a pointer to the next word, as Rust and Zig do, gained 4% at default flags on the half-full set and lost 29% with `x86-64-v3`. Writing each word's elements to a buffer was slower at default flags. Neither is recommended.

**The word type, measured again** (2026-12-30). This trial gave the field and all its uses the type, and std's bit set tests pass with it, once the test of `popcount::count` passes the new type. The figures are changes in the median time, over both code placements:

| Loop | Flags | `insert` | `remove` | `flip` | `contains` |
| --- | --- | --- | --- | --- | --- |
| indices and count read through a pointer to a struct | default | −9% | −9% | −9 to −10% | −4 to 0% |
| the same | `x86-64-v3` | −13% | −9% | −12% | 0% |
| indices in a static array, constant count | default | +10 to +11% | −1% | +10% | 0% |
| the same | `x86-64-v3` | −7% | +10 to +11% | −6 to −7% | 0% |

The ranges of six runs do not overlap where the change is 6% or more. The type also becomes that of the parameter of `popcount::count`, which is public, so a caller that passes a `Slice<const uint64_t>` no longer compiles.

**Recommendation:** no change to the word type or the walk. The gain depends on the loop, and it breaks callers.

**Unchecked methods:** the user chose on 2026-12-29 to add `contains_unchecked` and `insert_unchecked`, checked in debug builds only. In the benchmark's loop they save 16 to 19% at default flags and 7 to 8% with `x86-64-v3`. A loop over a static array with a constant count gained up to 14%, or lost up to 9%, depending on the method and the flags. [The rationale of bit sets](../docs/rationale/bit-sets.md) has the figures.

## Deque

**Cause:** the check. Without it, a random read takes 0.47 ns against today's 0.52 to 0.55, and the ratio to the C ring is 1.02 (1.0 with `x86-64-v3`).

**Options.** None helped:

- **Storing the mask instead of the capacity** made no difference in a small C test.
- **Unrolling by 4 in the caller** gained 10% in the small test and nothing in the benchmark (0.54 ns).
- **Loop alignment** changed nothing (0.54 ns).
- **clang's options to unroll loops with several exits** changed nothing.

**Recommendation:** no change. `Deque` stays ahead of `std::deque` (1.63) and `VecDeque` (1.22), the counterpart that also checks. A loop over all elements should use `as_slices()`, and a proven index has `at_unchecked`.

## SegmentedList

**Cause.** Finding an element takes a count of leading zeros, a load from the table of shelves, and four instructions that subtract the shelf's first index. The check adds little.

**Option.** Store each shelf's address with that first index already subtracted. The element is then at `address + j * size`.

| Work | Before | After |
| --- | --- | --- |
| random `at` in 1M, default | 1.48 ns | 1.26 ns |
| random `at` in 1M, `x86-64-v3` | 1.54 ns | 1.30 ns |
| `push` of 1M `uint32_t`, default | 219 µs | 252 µs |
| `push` of 1M `uint32_t`, `x86-64-v3` | 207 µs | 251 µs |
| `push` of 1M 32-byte objects | 8.0 to 12.5 ms | 7.3 to 12.2 ms |

The slower `push` was not explained at first, and the row is known to jump between levels from one process to the next ([Limits](../docs/performance/limits.md)). So it was measured again (2026-12-30). The ranges cover the medians of both flag sets and both code placements:

| Work | Before | After | Change |
| --- | --- | --- | --- |
| random `at` in 1M | 1.35 to 1.52 ns | 1.23 to 1.29 ns | −9 to −15% |
| `push` of 1M `uint32_t` into shelves kept by `clear()` | 226 to 227 µs | 271 to 275 µs | +20 to +21% |
| `push` of 1M `uint32_t` into a new list | 1.34 to 1.56 ms | 1.39 to 1.54 ms | −10 to +3% |
| `push` of 1M 32-byte objects into a new list | 11.9 to 12.3 ms | 11.9 to 12.2 ms | none |
| walk of 1M, default | 70 µs | 104 µs | +49%, by placement |
| walk of 1M, `x86-64-v3` | 33 µs | 33 µs | none |

- **`push` is slower in every build.** clang keeps the byte offset of the next element in a register of its own, so each push does one more addition.
- **The walk's difference is not the change's.** Its inner loop has the same instructions in both, but in the changed builds it crosses a 64-byte line. The same loop written in assembly took 68 µs inside one line and 101 µs across two.
- **The stored addresses lie outside the shelves.** A leak checker that looks for pointers into a block may therefore report the shelves of a list still in use. This was not tried.

**Recommendation:** no change. A read gains 0.1 to 0.2 ns and a push loses about 0.05 ns, which could pay only for a list that is mostly read at random. The change touches `_locate`, `_add_shelf`, `_free_shelves` and the walk, with the arithmetic through `uintptr_t`, and std's list tests pass with it. A smaller step, clearing the index's top bit with one xor, gained 8% in a small test.

`Vec` and `List` stay faster at random reads, since they keep one block and need no table.

## List

**`insert`, `remove` and `extend`** are level with the counterparts. `extend` moves between two speeds by code placement, as [Limits](../docs/performance/limits.md) says.

**The matrix product** has no row in the benchmark. Real Cove code, release profile, `float`, ns for each row of the inner loop:

| n | Checked | `at_unchecked` | Row slices | Checked / unchecked |
| --- | --- | --- | --- | --- |
| 16 | 5.8 | 1.8 | 2.1 | 3.2 |
| 64 | 8.0 | 3.9 | 4.4 | 2.1 |
| 65 | 6.4 | 4.7 | 5.3 | 1.4 |
| 128 | 11.3 | 7.1 | 7.8 | 1.6 |
| 256 | 19.0 | 14.2 | 15.6 | 1.3 |
| 512 | 36.7 | 32.2 | 33.2 | 1.1 |

clang computes before each row how many elements pass both checks, and runs those as vectors. Because the loop has extra exits, it must leave the last 1 to 8 elements to scalar code. A row of 64 always leaves 8, which is why a row of 65 is faster than a row of 64.

A test of the length before the loops does not help (33 µs for the product, as without it), nor does unrolling (107 µs).

**Recommendation:** no change in std. Keep recommending row slices.

`Deque`'s product took 114 µs checked and 97 µs unchecked in C. Neither is vectorized, because the ring's mask prevents it.

## OrderedMap and the sorts

- **`OrderedMap`** is behind only on `Str` keys against Rust, by 3 to 4%. Node size and search method were measured when it was built, so nothing was tried again.
- **The sorts** are 1 to 4% behind Rust's and 2 to 7 times as fast as the C, C++ and Zig ones. The check of `sort_stable_scratch` runs once a call. Nothing was tried.

## What follows

State on 2026-12-30:

1. `Map`'s count while rebuilding: done on the branch `feature/map-rebuild-count`.
2. `BitSet`'s unchecked methods: done on the branch `feature/bitset-unchecked`.
3. The sentence on vectorization in `docs/rationale/arrays-as-slices.md`: corrected on the branch `feature/slice-check-cost`.
4. `BitSet`'s word type and `SegmentedList`'s addresses: measured again, not recommended.
5. Open: a new run of the collection rows for `docs/performance/results.md`, which still shows the figures from before the checks.

## Appendix: the Map change

In `_Table::rehash`, in place of the loop that moves the slots:

```cove
// While it fills, a group's last control byte counts its slots in use up from EMPTY, so finding the next one
// reads the byte just written and not the whole group, which would wait for that byte's store.
size_t mask = cap - group::WIDTH;

for (size_t base = 0; base < self.cap; base += group::WIDTH) {
    for (uint64_t full = group::match_full(group::load(self.ctrl + base)); full != 0; full &= full - 1) {
        size_t i = base + group::lowest(full);
        uint64_t hash = ((const K *)(const void *)(self.slots + i * size)).hash(0);
        size_t to = hash & mask;

        for (size_t step = group::WIDTH; t.ctrl[to + group::WIDTH - 1] < 128; step += group::WIDTH) {
            to = (to + step) & mask;
        }

        uint8_t last = t.ctrl[to + group::WIDTH - 1];
        size_t j = to + (size_t)(last - group::EMPTY);
        t.ctrl[to + group::WIDTH - 1] = (uint8_t)(last + 1);
        t.ctrl[j] = (uint8_t)(hash >> TAG_SHIFT);    // for a group's last slot, this ends the count
        memcpy(t.slots + j * size, self.slots + i * size, size);
    }
}

for (size_t last = group::WIDTH - 1; last < cap; last += group::WIDTH) {
    if (t.ctrl[last] >= 128) {
        t.ctrl[last] = group::EMPTY;
    }
}
```
