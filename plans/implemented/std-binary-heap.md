---
depends-on: [std-slices, std-const-element-access, std-iteration-convention]
---

# std::heap, a priority queue — Implementation Plan

## Overview

A new standard-library module `std::heap` (`lib/std/heap.cove`) holds `Heap<T>`, a priority queue whose `pop` gives the least element by `ops::Ord` first. It is kept as a 4-ary heap in a private `List<T>`, as `Pool<T>` keeps its slots in one ([lib/std/pool.cove:50](lib/std/pool.cove#L50)). The same steps are public over a caller's `Slice<T>`, as C++'s `std::push_heap` and `std::pop_heap` are: `heap::heapify`, `heap::push_last` and `heap::pop_to_last`. `Reverse<T>` gives the greatest element first. This is the "binary heap or priority queue" of ROADMAP.md, Completing tier 1 ([ROADMAP.md:65](ROADMAP.md#L65)), and the heap that pathfinding, event scheduling and timers need ([ROADMAP.md:212](ROADMAP.md#L212)).

The change adds `lib/std/heap.cove`, std's tests and benchmarks of it, a comparison with C++'s `std::priority_queue` and Rust's `BinaryHeap` in `bench/compare`, a reference page `docs/std/heap.md`, and the lines of the documents and decision files that list std's modules. There is no compiler change and no other `lib/std` file changes.

**Budget: at most 205 inserted lines in `lib/std/`, at most 112 of them code** (lines that are not blank and not only a comment, closing braces included), by the formulas in Verification. All of them are the new `lib/std/heap.cove`. The file in Implementation is the prototype's: 196 lines, 108 of them code. It passed its tests in debug and `--release` against a scratch copy of `lib/std` that had `Slice<T>` and the `_mut` accessors of the plans it depends on, and `docs/std/heap.md`'s example built with `tests/run.sh`'s strict C flags. Tests, `bench/compare` and documents are outside the budget.

---

## Decisions Made by the User (2026-12-06)

The user answered this plan's questions on 2026-12-06 ("go with the recommendations"); where a section below still asks, this section decides.

- Least first, with `heap::Reverse<T>` for greatest first.
- The names `std::heap` and `Heap<T>`.
- `ops::Ord` only for now; `_with` variants once std-sort-with lands.
- **Benchmark figures:** each plan adds only its own rows to `docs/performance.md` and checks the figures it quotes against them; one full refresh of `docs/performance.md` runs at the end of the implementation stack, so no plan pastes a whole run.
- **Zig rows:** plan bench-compare-zig lands first; a plan that adds a `bench/compare` work also adds the Zig row where Zig's standard library has a counterpart, the fastest one by that plan's rule.

## Decisions Made by the User

Not open:

1. This module gets a plan (2026-12-06, ROADMAP.md, Completing tier 1, New modules).
2. The standard for new std modules, verbatim: "When doing new modules. We should always take a look at what's the fastest possible strategy out there, and try to hit parity or better. We compare performance against common implementations like we did when working on the simd pass. Modules should have a standard implementation as well as performance enhanced with (for example) simd instructions through arch specific files."
3. std's goal is maximum performance, paying only for what you opt into; earlier std choices are not fixed, and performant results decide. 64-bit targets only.
4. Naming: CamelCase types, snake_case otherwise, UPPERCASE constants.
5. Containers: private fields; a null `const Allocator *` means `mem::heap`; growth returns `Error`, and `OUT_OF_MEMORY` leaves the container unchanged; `pop` returns `(T, bool)`; a std module passes on the types its API returns.

Everything else below is a plan choice, open to change. The three choices the user may want to make differently are in the report as questions: least first, the names, and comparators.

---

## Architecture Decisions

### A container over a `List`, and the same steps over a `Slice`

`Heap<T>` is a struct with one private field, `List<T> _items`, the elements in heap order. Its methods call `List`'s methods for storage and growth, so `make(alloc)`, a zero-initialized heap, `reserve`, `clear`, `free` and `OUT_OF_MEMORY` behave exactly as `List`'s do. The precedent is `Pool<T>`, std's other container over a `List` ([lib/std/pool.cove:50](lib/std/pool.cove#L50)).

A *heap order* here means: no element is less than the element at its parent's index, where the parent of index `i` is `(i - 1) / 4`. So the least element is at index 0.

The steps that keep that order work on a pointer and a length, as `std::sort`'s steps do ([lib/std/sort.cove:135](lib/std/sort.cove#L135)). They are exported, because a copy of a generic may not call a `static` function of its module (spec 8.1). Three of them are public API over a `Slice<T>`, for a heap in memory the caller owns, such as a stack array or an arena block:

| Function | Does | C++ | Rust |
| --- | --- | --- | --- |
| `heap::heapify<T>(s)` | orders `s` into a heap in O(n) | `std::make_heap` | `BinaryHeap::from` |
| `heap::push_last<T>(s)` | the last element of `s` joins the heap the others form | `std::push_heap` | — |
| `heap::pop_to_last<T>(s)` | the least element moves to the last place; the others stay a heap | `std::pop_heap` | — |

`Heap<T>` is built on those steps, so the slice functions cost about 15 lines beyond the steps the container needs anyway.[^both]

### Four children per node

Each node has 4 children, at indexes `4i + 1` to `4i + 4`. The least of 4 children is found by a tournament of selects two compares deep, so the loop branches only on its length. A 4-ary heap has half the levels of a binary heap, and its 4 children are adjacent in memory. In a C prototype it was the fastest of 2, 4 and 8 children in nearly every workload: 100,000 random `uint32_t`s pushed and popped took 27.7 ns per element against 36.7 binary and 46.6 with 8 children, and a pop and push on 100,000 pairs took 39.9 ns against 63.2 binary (Addendum: Measurements, table A). Rust's `BinaryHeap` and libstdc++'s `std::priority_queue` are binary heaps.[^arity]

### `pop` moves the hole to a leaf, then the last element up (Floyd)

`pop` takes the element at index 0, which leaves a free place there, a *hole*. The hole moves down to a leaf, each step along the least child, and the old last element then moves up from that leaf. This is Floyd's bottom-up method, which Rust's `sift_down_to_bottom` and libstdc++'s `__adjust_heap` also use. The last element nearly always belongs near a leaf, so moving the hole first saves the compare against it at every level, for a few on the way back up. With 4 children this made 21% fewer comparisons per pop on identifier keys (23.2 against 29.5), and the time was within 5% of the plain method on every workload (Addendum, tables A and C).[^floyd] `heapify` uses the same step for each parent, from the last to the first.

### The least element first, by `ops::Ord`; `Reverse<T>` for the greatest

`pop` and `peek` give the least element by `<`. `Heap<T>`'s methods are in `impl<T: ops::Ord> Heap<T>`, as `std::sort` orders by `ops::Ord`, so a struct gets its order from an `impl ops::Ord` and every comparison inlines into the heap's copy. Equal elements come out in an unspecified order.

Least first is what Dijkstra's and A*'s searches, timers and event queues need, and what Go's `container/heap`, Python's `heapq`, Java's and C#'s `PriorityQueue` do. C++ and Rust give the greatest first.[^least-first] For the greatest first, `heap::Reverse<T>` wraps a `T` and orders it the other way round:

| `a` | `b` | `a < b` | `Reverse<int>{ a } < Reverse<int>{ b }` |
| --- | --- | --- | --- |
| 1 | 2 | true | false |
| 2 | 1 | false | true |
| 2 | 2 | false | false |

`Heap<Reverse<uint32_t>>` measured as fast as `Heap<uint32_t>` (0.97 to 1.01 times its time).

### `ops::Ord` only, no comparator variants yet

A heap keeps its order across calls, so its order must be the same at every call. `ops::Ord` gives that by type. A comparator that inlines needs plan std-sort-with's `inline` parameters, which are passed at each call and cannot be stored in the heap. So this plan adds no `_with` variants. Once std-sort-with is in, `heapify_with`, `push_last_with` and `pop_to_last_with` over a `Slice` would each be the step with a comparator, as `sort_with` is. That is question 3.[^comparators]

### `sort()` sorts in place with `std::sort`, in place of `into_sorted`

`h.sort()` sorts the elements ascending with `sort::sort` and returns them as a `Slice<const T>`. An ascending array is already in heap order, since every parent's index is below its children's, so the heap stays valid and keeps its block and allocator. ipnsort on 100,000 ints took 0.995 ms against 2.57 ms for popping them one by one, which is what Rust's `into_sorted_vec` and C++'s `std::sort_heap` do (heapsort). There is no `into_sorted` or `into_list`: either would have to leave the heap empty with the same allocator, and a `List`'s allocator cannot be read.[^sort-in-place]

### No decrease-key and no replace-top

`Heap<T>` has no decrease-key. It would need each element's index kept up to date in a second table, a store per level of every push and pop, which every user pays. Dijkstra's and A*'s searches push a node again when they find a shorter way and skip its older entry when it comes up, which `docs/std/heap.md`'s example shows.[^decrease-key]

There is no replace-top (`pop` and `push` in one pass, Python's `heapreplace`) either. With Floyd's `pop`, the following `push` usually stops after one compare, so a replace measured no faster: 1.02 and 0.99 times the time of `pop` then `push`, on 1,000 and 100,000 pairs.

### No SIMD and no target files

A vector minimum of the children was slower than the scalar tournament in every case measured, on `uint32_t` keys at `-march=x86-64-v3`: SSE4.1's `_mm_min_epu32` over 4 children took 21.8 ns a pop and push on 1,000 keys against 18.4 scalar, and AVX2 over 8 children 23.0. On 100,000 keys they took 31.2 and 42.4 against 27.0 (Addendum, table B). The horizontal minimum, the compare, the mask and the bit scan add more latency to each level than two scalar selects. A vector path also needs the element to be a bare integer key, not the records a queue usually holds. So `std::heap` is portable code with no target files and no `portable` submodule.[^no-simd]

### Accessors follow the const and iteration conventions

`peek()` is const and returns `const T *`, the least element, or null when the heap is empty. `as_slice()` and `iter()` are const and return the elements in heap order as a `Slice<const T>`, as `.agents/ssot/iteration.md` (written by plan std-iteration-convention) records for a binary heap. There is no `peek_mut`, `as_slice_mut` or `iter_mut`: writing an element could break the heap order. This follows plan std-const-element-access: an owner's plain accessor is read-only.

### Preconditions are debug `assert`s

`push_last` and `pop_to_last` need a slice that is not empty, and check it with `assert(items.len > 0)` in debug builds only, as `List::at` checks its index ([lib/std/list.cove:83](lib/std/list.cove#L83)). `heapify` takes any slice, empty included. `Heap<T>`'s methods have no preconditions.

### The module passes on `size_t`, `Error`, `List` and `Slice`

`push` and `reserve` return `Error`, `from_list` takes a `List`, and `as_slice`, `iter` and `sort` return a `Slice`, so `std::heap` passes on all four with `export { size_t, Error, List, Slice };`, following the rule that a std module passes on the types its API returns. `heap::Error`, `e.failed()`, `heap::List` and `heap::Slice` then need no other import.

### Compared with C++ and Rust in `bench/compare`

`bench/compare/source/heap_test.cove` times `Heap<T>` against `std::priority_queue` with a reserved `std::vector` and against Rust's `BinaryHeap::with_capacity`, on four works:

| Work | One iteration |
| --- | --- |
| `Heap push+pop 100000 ints` | push the 100,000 random ints of `sort`'s input, then pop them all |
| `Heap push+pop 100000 records` | the same with 32-byte records keyed by those ints |
| `Heap hold 1000 pairs` | push 1,000 16-byte (key, value) pairs, then 10,000 times pop the least and push it back with its key raised: the pattern of Dijkstra's search and of timers |
| `Heap hold 100000 pairs` | the same with 100,000 pairs and 1,000,000 pops, beyond the L2 cache |

The parity target is std at or below Rust's time, the faster contender, on every work. The prototype was 1.14 to 1.52 times faster than Rust and 1.78 to 2.05 times faster than C++ on these works (Addendum, table D).[^bench-shape]

---

## Public API

```cove
// lib/std/heap.cove — module std::heap
export { size_t, Error, List, Slice };

enum : size_t { ARITY = 4 };    // children per node

struct Heap<T> {
    List<T> _items;    // private
}

impl<T: ops::Ord> Heap<T> {
    static Self make(const Allocator *alloc);
    static Self from_list(List<T> items);          // takes the list; O(n)
    size_t len() const;
    size_t capacity() const;
    const T *peek() const;                          // null when empty
    Slice<const T> as_slice() const;                // heap order
    Slice<const T> iter() const;                    // the same, for a walk
    Error reserve(size_t n);
    Error push(T x);
    (T, bool) pop();
    Slice<const T> sort();                          // ascending, still a heap
    void clear();
    void free();
}

struct Reverse<T> {
    T value;
}

impl<T: ops::Ord> ops::Ord for Reverse<T> {
    int compare(const Self *other) const;
}

void heapify<T: ops::Ord>(Slice<T> items);
void push_last<T: ops::Ord>(Slice<T> items);       // debug assert(items.len > 0)
void pop_to_last<T: ops::Ord>(Slice<T> items);     // debug assert(items.len > 0)

// The steps, exported because the copies call them (spec 8.1):
void sift_up<T: ops::Ord>(T *data, size_t top, size_t hole, T x);
void sift_down<T: ops::Ord>(T *data, size_t n, size_t hole, T x);
inline size_t least_child<T: ops::Ord>(const T *data, size_t first, size_t n);
```

The methods use these accessors of the plans this one depends on: `List::data()` returning `const T *`, `List::data_mut()`, `List::as_slice()` returning `Slice<const T>` and `List::as_slice_mut()` (std-slices, std-const-element-access).

---

## Implementation

`lib/std/heap.cove`, whole, as the prototype had it:

```cove
// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// std::heap: Heap<T>, a priority queue that gives the least element by ops::Ord first, kept as a 4-ary heap in a
// List<T>, and the same steps over a caller's Slice<T>; see the standard library reference, docs/std/heap.md in the
// Cove repository.
import std::libc::stddef { size_t };
import std::error { Error };
import std::mem { Allocator };
import std::list { List };
import std::slice { Slice };
import std::libc::assert;
import std::ops;
import std::sort;
// Importers get size_t, heap::Error, the result of push and reserve, with its methods, heap::List, which from_list
// takes, and heap::Slice, which as_slice, iter and sort return.
export { size_t, Error, List, Slice };

enum : size_t {
    ARITY = 4,    // children per node: a 4-ary heap measured fastest of 2, 4 and 8 (docs/std/heap.md)
};

/**
 * A priority queue of T: `pop` gives the least element by `<` first. A zero-initialized Heap is empty and allocates
 * from mem::heap; a Heap has one owner, since a copy shares its block.
 */
struct Heap<T> {
    List<T> _items;    // the elements in heap order: none is less than the element its index's parent holds
}

impl<T: ops::Ord> Heap<T> {
    /** An empty heap that allocates from alloc, mem::heap when it is null. */
    static Self make(const Allocator *alloc) { return (Self){ ._items = List<T>::make(alloc) }; }

    /** A heap of items' elements, ordered in place in O(n); it takes the list, block and allocator with it. */
    static Self from_list(List<T> items) {
        heapify<T>(items.as_slice_mut());

        return (Self){ ._items = items };
    }

    /** The elements in the heap. */
    size_t len() const { return self._items.len(); }

    /** The elements the heap holds before it must grow. */
    size_t capacity() const { return self._items.capacity(); }

    /** The least element, null when the heap is empty; valid until the heap changes. */
    const T *peek() const { return self._items.len() == 0 ? nullptr : self._items.data(); }

    /** The elements in heap order, the least first; valid until the heap changes. */
    Slice<const T> as_slice() const { return self._items.as_slice(); }

    /** The elements in heap order, as `as_slice()`, for a walk with `next()`; valid until the heap changes. */
    Slice<const T> iter() const { return self._items.as_slice(); }

    /** Makes room for n elements in all, as `List`'s `reserve`; an Error and no change on failure. */
    Error reserve(size_t n) { return self._items.reserve(n); }

    /** Adds x in O(log n), growing as `List`'s `push` does; an Error and no change on failure. */
    Error push(T x) {
        Error e = self._items.push(x);

        if (!e.failed()) {
            sift_up<T>(self._items.data_mut(), 0, self._items.len() - 1, x);
        }

        return e;
    }

    /** Removes the least element in O(log n) and returns it and true, or a zero-initialized T and false when empty. */
    (T, bool) pop() {
        T last, bool any = self._items.pop();
        size_t n = self._items.len();

        if (!any || n == 0) {
            return last, any;
        }

        T *data = self._items.data_mut();
        T least = data[0];
        sift_down<T>(data, n, 0, last);

        return least, true;
    }

    /**
     * Sorts the elements ascending in place with `sort::sort`, which leaves them a heap, and returns them; valid until
     * the heap changes.
     */
    Slice<const T> sort() {
        sort::sort<T>(self._items.data_mut(), self._items.len());

        return self._items.as_slice();
    }

    /** Empties the heap, keeping its capacity. */
    void clear() { self._items.clear(); }

    /** Gives the block back to the allocator and leaves the heap empty and reusable; a second free does nothing. */
    void free() { self._items.free(); }
}

/** A T in the opposite order, by T's `<`: a `Heap<Reverse<T>>` gives the greatest element first. */
struct Reverse<T> {
    T value;    // the value, ordered the other way round
}

impl<T: ops::Ord> ops::Ord for Reverse<T> {
    /** Negative, 0 or positive as this value orders after, with or before `other` by T's `<`. */
    int compare(const Self *other) const { return (self.value < other.value) - (other.value < self.value); }
}

/** Orders the elements of items into a heap in place, the least first, in O(n). */
void heapify<T: ops::Ord>(Slice<T> items) {
    if (items.len < 2) {
        return;
    }

    for (size_t i = (items.len - 2) / ARITY + 1; i-- > 0;) {
        sift_down<T>(items.data, items.len, i, items.data[i]);
    }
}

/** Adds the last element of items to the heap the elements before it form, in O(log n); items must not be empty. */
void push_last<T: ops::Ord>(Slice<T> items) {
    assert(items.len > 0);    // debug builds only
    sift_up<T>(items.data, 0, items.len - 1, items.data[items.len - 1]);
}

/**
 * Moves the least element of the heap items forms to its last place, in O(log n), leaving the elements before it a
 * heap; items must not be empty.
 */
void pop_to_last<T: ops::Ord>(Slice<T> items) {
    assert(items.len > 0);    // debug builds only
    T least = items.data[0];
    sift_down<T>(items.data, items.len - 1, 0, items.data[items.len - 1]);
    items.data[items.len - 1] = least;
}

// The steps of the heap, exported because its copies call them (spec 8.1).

/** Puts x in the free place hole of the heap at data and moves it up past greater parents, no higher than top. */
void sift_up<T: ops::Ord>(T *data, size_t top, size_t hole, T x) {
    while (hole > top) {
        size_t parent = (hole - 1) / ARITY;

        if (!(x < data[parent])) {
            break;
        }

        data[hole] = data[parent];
        hole = parent;
    }

    data[hole] = x;
}

/**
 * Puts x in the free place hole of the n elements at data, whose subtrees below hole are heaps: Floyd's way, moving
 * the free place down to a leaf along the least children, then x up from there, no higher than hole.
 */
void sift_down<T: ops::Ord>(T *data, size_t n, size_t hole, T x) {
    // Moving x down would compare it at every level as well; it nearly always belongs near a leaf, so this saves a
    // compare per level for a few on the way back up (docs/std/heap.md).
    size_t top = hole;

    for (size_t child = ARITY * hole + 1; child < n; child = ARITY * hole + 1) {
        size_t least = least_child<T>(data, child, n);
        data[hole] = data[least];
        hole = least;
    }

    sift_up<T>(data, top, hole, x);
}

/** The index of the least of the children from first, at most ARITY of them, among the n elements at data. */
inline size_t least_child<T: ops::Ord>(const T *data, size_t first, size_t n) {
    if (first + ARITY <= n) {
        // A tournament of selects, two compares deep, rather than a chain of three.
        size_t left = first + (data[first + 1] < data[first]);
        size_t right = first + 2 + (data[first + 3] < data[first + 2]);

        return data[right] < data[left] ? right : left;
    }

    size_t least = first;

    for (size_t k = first + 1; k < n; k++) {
        least = data[k] < data[least] ? k : least;
    }

    return least;
}
```

Three points the implementer must keep:

- `least_child`'s tournament is written for `ARITY` 4. Changing `ARITY` means rewriting it.
- `Reverse`'s `compare` is negative when `other.value < self.value`. The first prototype had the sign the other way, which gave least first; the test `reverse_orders_the_other_way` catches it.
- `pop` returns the zero-initialized `T` that `List::pop` gives for an empty list, so an empty heap's `pop` needs no code of its own.

---

## Ordered Implementation Steps

1. **Check the dependencies are in.** `grep -n 'data_mut\|as_slice_mut' lib/std/list.cove` shows both on `List`, and `lib/std/slice.cove` exists. If not, plans std-slices, std-list-operations, std-const-element-access and std-iteration-convention come first.
2. **Create `lib/std/heap.cove`** with the contents in Implementation. If plan std-internal-names has landed by then and moved `std::sort`'s steps out of the public namespace, give `sift_up`, `sift_down` and `least_child` the same treatment. Check: the size formulas of Verification, item 1.
3. **Create `tests/std/source/heap_test.cove`**, with no license header (test programs carry none, CLAUDE.md), with every row of Expected Behaviour marked `tests/std`. Copy the counting and failing allocator of [tests/std/source/pool_test.cove:45](tests/std/source/pool_test.cove#L45) to 89 for the allocation rows, and follow [tests/std/source/list_test.cove:172](tests/std/source/list_test.cove#L172) for the abort rows. Add two benchmarks:
    - `[[bench]] void sorts_100000_ints_in_place()`: `bench::compare("Heap::sort", "pop each")` on a heap made by `from_list` of 100,000 random ints, one variant calling `h.sort()`, the other popping every element into an array, with the heap rebuilt from the same input before each iteration in both variants.
    - `[[bench]] void builds_100000_ints()`: `bench::compare("Heap::from_list", "push each")`, a heap of the same 100,000 ints built each way, then freed.

    Check: `grep -c '\[\[test\]\]' tests/std/source/heap_test.cove` is at least 12.
4. **Run std's tests:** in `tests/std`, `flock /tmp/claude-1000/s/900594461387/scratchpad/heavy.lock cove test`, then with `--release`, then `cove test --bench --filter heap_test`. Expect every test to pass, the abort rows skipped under `--release`, and `Heap::sort` below `pop each`.
5. **`bench/compare/source/foreign.h`:**
    - Before `typedef struct Inputs`, add `typedef struct HeapRecord { int64_t key; uint64_t payload[3]; } HeapRecord;` with a doc comment: a heap work's 32-byte record, ordered by `key`.
    - In `Inputs`, after `size_t int_count;` ([line 19](bench/compare/source/foreign.h#L19)), add `const HeapRecord *records;  // heap: int_count records, records[i].key = ints[i]` and `HeapRecord *popped;  // heap: where each record loop pops its records`.
    - Among the case fields, after `size_t key_base;` ([line 39](bench/compare/source/foreign.h#L39)), add `size_t heap_size;  // heap hold: 1000 or 100000`.
    - Declare `cxx_heap_ints`, `cxx_heap_records`, `cxx_heap_hold`, `rust_heap_ints`, `rust_heap_records` and `rust_heap_hold`, each `void (Inputs *in, size_t n)`.
6. **`bench/compare/source/harness.cove`:** add `static HeapRecord records[INT_COUNT];` and `static HeapRecord popped[INT_COUNT];` with doc comments. In `prepare` ([line 177](bench/compare/source/harness.cove#L177)), fill `records[i] = (HeapRecord){ ints[i], { i, 3 * i, 7 * i } }` after the ints, and set `.records` and `.popped` in the `Inputs` literal ([line 204](bench/compare/source/harness.cove#L204)). Clear `popped` in `run` ([line 218](bench/compare/source/harness.cove#L218)) beside `sorted`.
7. **Create `bench/compare/source/heap_test.cove`**, with the license header, following [bench/compare/source/sort_test.cove](bench/compare/source/sort_test.cove): `impl ops::Ord for HeapRecord` by `key`, a local `struct Pair { uint64_t key; uint64_t value; }` with `impl ops::Ord` by `key`, and three std loops:
    - `std_heap_ints(in, n)`: n times, a `Heap<int>` with `reserve(in.int_count)`, push every `in.ints[i]`, pop each into `in.sorted[i]`, `bench::keep(in.sorted)`, free; `in.result = (uint64_t)(uint32_t)in.sorted[in.int_count / 2]`.
    - `std_heap_records(in, n)`: the same with `Heap<HeapRecord>`, `in.records` and `in.popped`; `in.result` from `in.popped[in.int_count / 2].key`.
    - `std_heap_hold(in, n)`: n times, a `Heap<Pair>` with `reserve(in.heap_size + 1)`, push `{ (uint64_t)((uint32_t)in.ints[i] & 0xFFFF), i }` for each `i < heap_size`, then for each `i < 10 * heap_size`: pop, add the key to a sum, raise the key by `(uint32_t)in.ints[i % in.int_count] & 0xFFFF`, push; `in.result` is the sum. The 16-bit mask keeps raised keys far below 2^64 and is the hold model's usual small increment.

    Benchmarks: `pushes_and_pops_100000_ints`, `pushes_and_pops_100000_records`, `holds_1000_pairs` and `holds_100000_pairs` (the last two set `harness::inputs.heap_size`), each `harness::measure` against `priority_queue (C++)` and then `BinaryHeap (Rust)`, named as the works table of Architecture Decisions names them. Tests:
    - `heaps_pop_alike`: each ints loop's `in.sorted`, and each records loop's `popped` keys, equal `sort::sort<int>` of the ints;
    - `heaps_hold_alike`: with `heap_size` 1,000 and n = 1, every hold loop's `in.result` equals std's. Equal keys may pop in a different order, but the keys popped are the same sequence, since a key's increment depends only on the step.
8. **`bench/compare/cxx/compare.cpp`:** add `#include <queue>` and `#include <functional>`, and the three loops after `cxx_sort` ([line 125](bench/compare/cxx/compare.cpp#L125)): a `std::priority_queue<T, std::vector<T>, Greater>` built from a `std::vector` reserved to the size, where `Greater` is `std::greater<int>` for ints and a struct comparing `key` with `>` for records and pairs, so `top()` is the least; the same steps and `result` as the std loops.
9. **`bench/compare/rust/src/lib.rs`:** mirror the new `Inputs` fields at the same places ([line 28](bench/compare/rust/src/lib.rs#L28)), add `#[repr(C)] struct HeapRecord`, and the three loops with `BinaryHeap::with_capacity`: `Reverse<i32>` for ints, and for records and pairs an `Ord` that compares `other.key` with `self.key`, so the least is on top. Check: `cargo build --release --offline` in `bench/compare/rust`.
10. **Run the comparison:** `flock /tmp/claude-1000/s/900594461387/scratchpad/heavy.lock make bench-compare > /tmp/claude-1000/s/900594461387/scratchpad/compare.md`. Expect the same-answer tests to pass and `Heap` at or below `BinaryHeap (Rust)` on every work. Paste the output whole into `docs/performance.md`, as commit f8978587 did, and add "binary heaps" to its first paragraph's list of works.
11. **Documents**, as Documentation Impact lists them.
12. **Decision files**, as Documentation Impact lists them.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Create | `lib/std/heap.cove` |
| Create | `tests/std/source/heap_test.cove` |
| Create | `bench/compare/source/heap_test.cove` |
| Modify | `bench/compare/source/foreign.h` |
| Modify | `bench/compare/source/harness.cove` |
| Modify | `bench/compare/cxx/compare.cpp` |
| Modify | `bench/compare/rust/src/lib.rs` |
| Modify | `docs/performance.md` |
| Create | `docs/std/heap.md` |
| Modify | `docs/std/README.md` |
| Modify | `mkdocs.yml` |
| Modify | `README.md` |
| Modify | `docs/tour.md` |
| Modify | `docs/from-c.md` |
| Modify | `docs/rationale.md` |
| Modify | `ROADMAP.md` |
| Create | `.agents/ssot/heaps.md` |
| Modify | `.agents/ssot/README.md` |
| Modify | `.agents/ssot/benchmarks.md` |

---

## Expected Behaviour

All rows are tests in `tests/std/source/heap_test.cove` unless marked otherwise.

| Case | Expected |
| --- | --- |
| `Heap<int> h = {};` then `h.pop()`, `h.peek()`, `h.len()` | `0, false`; null; 0; nothing allocated (counting allocator through `Heap<int>::make`) |
| push 5, 3, 9, 1, 7, 3, 8, 2, 6, 0, 4, then pop 11 times | 0, 1, 2, 3, 3, 4, 5, 6, 7, 8, 9, each with `true`; a 12th pop gives `0, false` |
| after those pushes, `*h.peek()` | 0, and `h.len()` is 11 |
| push 100,000 random ints, pop all | `sort::sort<int>`'s order of the same ints |
| for every n from 0 to 40: `heapify` of n random ints, then `pop_to_last` on the first n, n - 1, …, 1 | the array descending (each least moved behind the rest), which checks every partial group of children |
| `from_list` of a `List<int>` holding `(i * 7919) % 1000` for i below 1,000 | `len()` 1,000, `capacity()` the list's, pops 0 to 999 in order |
| `from_list` of an empty list, and of a list of one | `len()` 0 and 1; pops nothing, and the one element |
| `h.sort()` on that heap of 1,000 | a `Slice<const int>` of 1,000 ascending, `data` equal to `as_slice().data`; then pops still give 0 to 999 |
| after random pushes: `as_slice()` and `iter()` | the same `data` and `len`; element 0 is `*peek()`; each element `i > 0` is not less than element `(i - 1) / 4` |
| a `Dist { uint32_t dist; uint32_t node; }` with `impl ops::Ord` by `dist`: push (5, 1), (2, 2), (9, 3) | pops nodes 2, 1, 3 |
| `reverse_orders_the_other_way`: `Reverse<int>{ 1 } < Reverse<int>{ 2 }`, `Reverse<int>{ 2 } < Reverse<int>{ 1 }` | false, true |
| `Heap<Reverse<int>>` of 0 to 99 | pops 99 first |
| 100,000 random 32-byte records keyed by `int64_t` | pop in key order, payloads with their keys |
| `push` with an allocator that fails, on a heap of 4 at capacity 4 | `OUT_OF_MEMORY` in `STD`; `len()` 4 and `*peek()` unchanged |
| `Heap<int>::make(&counted)`: 100 pushes, `clear()`, `free()`, `free()` | after `clear` `len()` 0 with capacity kept; after `free` the counter's frees equal its allocations; the second `free` does nothing |
| `push_last` and `pop_to_last` on an empty `Slice<int>` | debug builds abort with `items.len > 0`; skipped under `--release` |
| `heapify` on `(Slice<int>){}` | returns, touching nothing |
| `heap::Error`, `heap::List` and `heap::Slice` in a file that imports only `std::heap` | compile |
| `docs/std/heap.md`'s `routes.cove` (by `make test`) | prints `Ash 0`, `Birch 7`, `Cedar 9`, `Elm 17`, `Fir 11`, one per line |
| `bench/compare`'s same-answer tests (by `make bench-compare`) | pass for C++ and Rust |
| `Heap::sort` against popping all, 100,000 ints (benchmark, by hand) | `Heap::sort` faster; the prototype took 0.39 times the time |

---

## Verification

1. **Size:** `wc -l lib/std/heap.cove` gives at most 205, and `grep -v '^\s*$' lib/std/heap.cove | grep -v '^\s*//' | grep -v '^\s*/\?\*' | wc -l` gives at most 112. `git diff --stat main -- lib/std` lists no other file.
2. **Tests:** step 4's runs. Then `make test`, through the guard, as the user's guarded-test-runs rule says. It compiles `docs/std/heap.md`'s `routes.cove` under the strict C flags, runs std's tests under UBSan, with the wider instruction sets and on AArch64 and RISC-V 64 under QEMU, checks every new declaration's doc comment (`tests/project/test_vscode.sh`) and builds the website with `--strict`, which fails if `std/heap.md` is missing from `nav`.
3. **Comparison:** step 10. Every `Heap` row is at or below `BinaryHeap (Rust)`; a row above it goes to the user before merging, with the figures.
4. **Doc comments:** `cove check --index` in `tests/std` prints a `doc` line for each declaration of `std::heap`, `_items` and `value` included (test_vscode.sh checks this inside `make test`).

---

## Documentation Impact

- **`docs/std/heap.md` (new)**, in `docs/std/pool.md`'s shape: one paragraph on what `std::heap` is (least first by `ops::Ord`, a 4-ary heap in a `List`, the allocator rule, what it passes on); the whole-file example `// routes.cove`, the Dijkstra search the prototype ran (below), and its output in a `console` block; a names table (`Heap<T>`, 32 bytes on 64-bit targets with private fields; `Reverse<T>`; `heapify`, `push_last`, `pop_to_last`; `ARITY`; the steps as internal; `size_t`, `Error`, `List`, `Slice` passed on); a methods table with Does, Cost and Result columns as pool's, each cost stated (`push` and `pop` O(log₄ n) compares and moves, `pop` about 3 compares per level and a few on the way up, `from_list` and `heapify` O(n), `sort` ipnsort's cost); and notes: equal elements in unspecified order; `peek`'s pointer and the slices valid until the heap changes; no writable access, since writing could break the order; why there is no decrease-key (push again and skip stale entries, as the example does); `Reverse` for greatest first; the slice functions for caller-owned memory; why 4 children and Floyd's method, with the figures of the Addendum's tables A and B and a link to [How std compares](../performance.md); no SIMD, and why.
- **`docs/std/heap.md`'s example** is the prototype's, which printed the expected output and built under `tests/run.sh`'s strict flags. Its file:

    ```cove
    // routes.cove
    import std::io;
    import std::error;
    import std::ops;
    import std::heap { Heap };

    /** A road from one town to another, in minutes. */
    struct Road {
        int from;
        int to;
        int minutes;
    }

    /** A town reached in `minutes` from the start: the queue's element, ordered by minutes. */
    struct Reached {
        int minutes;
        int town;
    }

    impl ops::Ord for Reached {
        /** Negative, 0 or positive as this town was reached sooner than, as soon as or later than `other`. */
        int compare(const Reached *other) const { return (self.minutes > other.minutes) - (self.minutes < other.minutes); }
    }

    int main() {
        const char *towns[] = { "Ash", "Birch", "Cedar", "Elm", "Fir" };
        const Road roads[] = { { 0, 1, 7 }, { 0, 2, 9 }, { 0, 4, 14 }, { 1, 2, 10 }, { 1, 3, 15 }, { 2, 3, 11 }, { 2, 4, 2 },
                               { 3, 4, 6 } };
        int best[5] = { 0, -1, -1, -1, -1 };    // -1 until a town is reached
        Heap<Reached> queue = {};
        heap::Error e = queue.push((Reached){ 0, 0 });

        // Dijkstra's shortest paths: the town reached soonest is final. A town is queued again when a shorter way to it is
        // found, and its older, longer entry is skipped when it comes up, in place of a decrease-key.
        while (!e.failed()) {
            Reached r, bool any = queue.pop();

            if (!any) {
                break;
            }

            if (r.minutes > best[r.town]) {
                continue;
            }

            for (size_t k = 0; k < sizeof(roads) / sizeof(roads[0]); k++) {
                const Road *road = &roads[k];
                int next = road.from == r.town ? road.to : road.to == r.town ? road.from : -1;

                if (next >= 0 && (best[next] < 0 || r.minutes + road.minutes < best[next])) {
                    best[next] = r.minutes + road.minutes;
                    e = queue.push((Reached){ best[next], next });
                }
            }
        }

        queue.free();

        if (e.failed()) {
            io::printf("%s\n", error::message(e));

            return 1;
        }

        for (int t = 0; t < 5; t++) {
            io::printf("%s %d\n", towns[t], best[t]);
        }

        return 0;
    }
    ```

- **`docs/std/README.md`:** after the `std::pool` line ([line 25](docs/std/README.md#L25)), add `- [`std::heap`](heap.md), priority queues: `Heap<T>`, a 4-ary heap that gives the least element by `ops::Ord` first, and the same steps over a `Slice`.`
- **`mkdocs.yml`:** `- std/heap.md` after `- std/pool.md` ([line 75](mkdocs.yml#L75)).
- **`README.md`:** add `std::heap` after `std::pool` in the feature list ([line 84](README.md#L84)).
- **`docs/tour.md`:** after the Pools bullet ([line 478](docs/tour.md#L478)), a **Priority queues** bullet: `import std::heap;` gives `Heap<T>`; `h.push(x)` and `T x, bool any = h.pop();` give the least first by the element's `ops::Ord`; `heap::Reverse<T>` for the greatest; link to the reference. Add `std::heap` to the module list at [line 831](docs/tour.md#L831).
- **`docs/from-c.md`:** a row in the C-patterns table after the `qsort` row ([line 192](docs/from-c.md#L192) area): `A hand-written binary heap over an array, with sift-up and sift-down` → `Heap<Node>` with `push` and `pop`, `import std::heap;`, linking [The standard library](rationale.md#the-standard-library).
- **`docs/rationale.md`:** in The standard library: add `std::heap`, priority queues, to the list of modules ([line 1386](docs/rationale.md#L1386)); in **Why** ([line 1408](docs/rationale.md#L1408)), after the sentences on `std::sort`, two or three sentences: a 4-ary heap with Floyd's `pop`, its figures against Rust's `BinaryHeap` and libstdc++'s `priority_queue` from the pasted `docs/performance.md` run, least first and `Reverse`, and no SIMD because a vector minimum measured slower; in **Cost** ([line 1410](docs/rationale.md#L1410)): a `Heap` is a `List`, 32 bytes, `push` and `pop` cost O(log₄ n) compares and moves and allocate only as `List::push` does, and each module that uses a heap of a type holds a copy of its methods. In the not-chosen list, a bullet for decrease-key and one for a SIMD minimum, each one sentence with its reason.
- **`ROADMAP.md`:** in Completing tier 1's New modules ([line 65](ROADMAP.md#L65)) mark the binary heap as done, `std::heap`, as the other done items are marked by then; in the tier 1 table add `std::heap` to the containers row with `plans/implemented/std-binary-heap.md`; change "planned in Completing tier 1" at [line 212](ROADMAP.md#L212) to "in place as `std::heap`".
- **`docs/performance.md`:** the pasted run of step 10, and "binary heaps" in the first paragraph.
- **`.agents/ssot/heaps.md` (new):** title `# Heaps`; a summary line; under Decisions, the user decisions this plan follows (the 2026-12-06 plan decision and the new-module standard, quoted); under Plan choices, open to change (plan `std-binary-heap`, with the date): the container over a `List` and the public slice steps; 4 children, Floyd's `pop`, with tables A and C's figures; least first by `ops::Ord`, `Reverse<T>` in `std::heap`; no comparator variants until std-sort-with, then `_with` slice steps; `sort()` in place, no `into_sorted`; no decrease-key or replace-top, with the measurement; no SIMD, with table B's figures; accessors read-only; the bench/compare works and the parity target. Under Known gaps: the arity and Floyd's method are unmeasured on AArch64, which runs only under QEMU on this repository's machines; Boost.Heap's `d_ary_heap` and the Rust crate `dary_heap` were not measured, as neither is installed or cached offline.
- **`.agents/ssot/README.md`:** after the Pools line ([line 40](.agents/ssot/README.md#L40)): `- [Heaps](heaps.md): `Heap<T>` in `std::heap`, least first by `ops::Ord`, a 4-ary heap with Floyd's `pop` in a `List`; steps over a `Slice`; `Reverse<T>`; `sort()` in place; no decrease-key, no SIMD (measured slower).`
- **`.agents/ssot/benchmarks.md`:** a plan choice line: the heap works of `bench/compare/source/heap_test.cove`, against `std::priority_queue` and `BinaryHeap`, the hold model built inside each iteration, and the `Inputs` fields `records`, `popped` and `heap_size`.

---

## Potential Challenges

- **The dependencies' accessor names:** if std-const-element-access lands with other names than `data_mut` and `as_slice_mut`, use its names; the heap's own API does not change.
- **std-internal-names in parallel:** if it moves `std::sort`'s steps out of public names before this lands, move `sift_up`, `sift_down` and `least_child` the same way (step 2).
- **Merging `bench/compare`:** sibling plans add `Inputs` fields too; keep `foreign.h` and Rust's `Inputs` in the same field order, which `inputs_have_one_layout` checks.
- **Noise at 100,000 pairs:** the hold work past the L2 cache varied between runs in the prototype (Addendum, table A note); if a row looks off, run `make bench-compare` again before judging parity.
- **`Reverse`'s sign:** easy to flip; `reverse_orders_the_other_way` pins it.

---

## Critical Files

- [lib/std/pool.cove](lib/std/pool.cove): the container over a `List`, the precedent for `Heap<T>`'s field, `make`, `free` and doc comments.
- [lib/std/sort.cove](lib/std/sort.cove): functions over a pointer and a length, steps exported for copies ([line 135](lib/std/sort.cove#L135)), `heapsort`'s binary heap for comparison.
- [lib/std/list.cove](lib/std/list.cove): `push`, `pop`, `reserve`, `clear` and `free`, which `Heap<T>` calls.
- `plans/std-slices.md`, `plans/std-const-element-access.md`, `plans/std-iteration-convention.md`: `Slice<T>`, the `_mut` rule and the heap's `iter()` row.
- [tests/std/source/pool_test.cove](tests/std/source/pool_test.cove): the counting and failing allocator.
- [bench/compare/source/sort_test.cove](bench/compare/source/sort_test.cove) and [bench/compare/source/map_test.cove](bench/compare/source/map_test.cove): the comparison file's shape.
- [docs/std/pool.md](docs/std/pool.md) and [docs/std/README.md](docs/std/README.md): the reference page's shape and the rules for every module.

---

## Non-Goals

- **Comparator variants** (`heapify_with` and the rest): they wait for plan std-sort-with's `inline` parameters (question 3).
- **Decrease-key, an indexed heap, replace-top or push-pop:** decided against above.
- **Writable access** (`peek_mut`, `iter_mut`): writing could break the heap order.
- **Other heaps** (pairing, radix, Fibonacci, a min-max heap or double-ended queue): an implicit d-ary heap is the fastest general structure in the measurements and the literature cited in the Notes; a radix heap needs integer keys that only grow.
- **Target files and SIMD:** measured slower (table B).
- **`std::sort`'s `heapsort`:** stays as it is, a binary max-heap fallback inside the sort.
- **A stable order among equal elements:** a heap is not stable in C++, Rust or here; a caller who needs it adds a sequence number to the key.

---

## Addendum: Measurements

All on an AMD Ryzen 9 7900 under WSL2, 2026-12-06, clang 20.1.2 at `-O2` (C and C++, libstdc++ 13) and rustc 1.89.0 with opt-level 3, fat LTO and one codegen unit, the settings of `bench/compare`. Figures are medians of 15 runs (C prototype) or `std::bench`'s medians of 21 samples (Cove prototype). Min-heaps throughout: C++ through `std::greater` and a `>` comparator, Rust through `Reverse` and a reversed `Ord`.

**Table A: layouts, C prototype, default flags.** ns per element for push then pop, ns per pop and push for the hold rows (1,000,000 pops on a heap of the given size, keys raised by a random 16-bit increment). "classic" moves the last element down, comparing it at every level.

| Work | binary Floyd | binary classic | 4-ary Floyd | 4-ary classic | 8-ary | C++ | Rust |
| --- | --- | --- | --- | --- | --- | --- | --- |
| push+pop 100,000 `uint32_t` | 36.7 | 35.7 | 27.7 | 27.2 | 46.6 | 54.4 | 34.4 |
| heapify+pop 100,000 `uint32_t` | 32.3 | 30.6 | 25.7 | 25.1 | 46.0 | 51.3 | 30.8 |
| push+pop 100,000 32-byte records | 61.3 | 62.6 | 42.6 | 41.7 | 62.4 | 80.2 | 62.7 |
| hold 1,000 pairs | 24.7 | 23.2 | 19.5 | 18.6 | 38.2 | 38.1 | 20.6 |
| hold 1,000 `uint32_t` | 20.2 | 18.2 | 18.4 | 18.7 | 33.4 | 31.9 | 19.4 |
| hold 100,000 pairs | 63.2 | 63.7 | 39.9 | 38.2 | 71.3 | 73.5 | 59.3 |
| hold 100,000 `uint32_t` | 41.0 | 37.9 | 28.3 | 26.9 | 56.3 | 56.3 | 39.1 |
| hold 1,000,000 pairs (x86-64-v3 run) | 176.3 | 176.9 | 107.0 | 105.2 | 120.7 | 131.7 | 158.0 |
| hold 1,000,000 `uint32_t` (x86-64-v3 run) | 75.0 | 68.4 | 48.0 | 47.9 | 72.1 | 82.7 | 76.0 |

The 8-ary column found the least child by a chain of 7 selects. A tournament for 8 children, run separately, took 23.7, 47.0 and 145.7 ns on the three pair holds against 19.4, 42.5 and 150.2 for 4-ary classic: faster only beyond the caches, by 3%. A 4-ary heap laid out so that each group of children starts a cache line (LaMarca and Ladner's alignment) took 20.7, 41.3 and 163.1 against the same 19.4, 42.5 and 150.2: no gain. The 1,000,000 rows of the default-flags run varied by up to 2.5 times between runs, so the table gives the steadier x86-64-v3 run's.

**Table B: a vector minimum of the children, C prototype, `-march=x86-64-v3`, `uint32_t` keys,** children padded with `UINT32_MAX` so the loads never read past the heap; ns as in table A.

| Work | 4-ary scalar | 4-ary, SSE4.1 `_mm_min_epu32` | 8-ary, AVX2 `_mm256_min_epu32` |
| --- | --- | --- | --- |
| push+pop 100,000 | 27.5 | 36.2 | 29.2 |
| hold 1,000 | 18.4 | 21.8 | 23.0 |
| hold 100,000 | 27.0 | 31.2 | 42.4 |
| hold 1,000,000 | 47.9 | 48.8 | 66.6 |

**Table C: comparisons, C prototype,** 100,000 identifiers of 3 to 14 bytes as `Str`-like keys compared by `memcmp` and length, pushed then popped.

| | binary Floyd | binary classic | 4-ary Floyd | 4-ary classic |
| --- | --- | --- | --- | --- |
| compares per push | 2.28 | 2.28 | 1.54 | 1.54 |
| compares per pop | 15.3 | 28.3 | 23.2 | 29.5 |
| ns per element | 193.8 | 200.7 | 171.2 | 173.3 |

**Table D: the Cove prototype,** the module of Implementation compiled by `cove test --bench` in the release profile, with the C++ and Rust contenders linked into the same process; time per iteration and the contender's multiple of std's time. Each pair was measured together, so std's own figure differs a little between rows.

| Work | std | C++ `priority_queue` | Rust `BinaryHeap` |
| --- | --- | --- | --- |
| push+pop 100,000 ints | 2.82 / 2.89 ms | 5.51 ms, 1.95× | 3.55 ms, 1.23× |
| heapify+pop 100,000 ints | 2.57 / 2.62 ms | 5.21 ms, 2.02× | 3.21 ms, 1.22× |
| push+pop 100,000 32-byte records | 4.54 / 4.40 ms | 8.07 ms, 1.78× | 6.17 ms, 1.40× |
| hold 1,000 pairs, 1,000,000 pops | 18.2 / 17.9 ms | 37.3 ms, 2.05× | 20.4 ms, 1.14× |
| hold 100,000 pairs, 1,000,000 pops | 41.1 / 39.5 ms | 74.1 ms, 1.80× | 59.8 ms, 1.52× |

In the same runs: `sort()` on a heap of 100,000 ints took 0.995 ms against 2.57 ms for popping them all; a peek and replace-top took 1.02 and 0.99 times the time of `pop` then `push` on 1,000 and 100,000 pairs; `Heap<Reverse<uint32_t>>` took 1.01 and 0.97 times `Heap<uint32_t>`'s time in two runs.

---

## Notes

[^both]: Offering only the container would leave a caller with a stack array or an arena block no heap without copying into a `List`. Offering only functions over a slice, as C++'s `<algorithm>` does, would make every caller manage the length and the growth, and lose `pop`'s `(T, bool)` and the allocator rule. The steps are exported in any case, so the slice functions are three short wrappers with doc comments. They take a `Slice<T>`, the type plan std-slices makes std's way of passing an array, rather than `std::sort`'s pointer and length, which that plan keeps only for the functions that existed before it.

[^arity]: LaMarca and Ladner ("The influence of caches on the performance of heaps", 1996) found 4-ary heaps faster than binary ones beyond the caches. Larkin, Sen and Tarjan ("A back-to-basics empirical study of priority queues", ALENEX 2014) found implicit d-ary heaps with small d among the fastest of the many structures they compared. Table A agrees: 4 children won or tied every row but the 1,000 `uint32_t` hold, where all were within 2 ns. Fewer levels matter more than the extra compares per level because each level's loads depend on the previous level's result, while the compares within a level run in parallel. 8 children lose in the caches: the tournament is three selects deep. Boost.Heap's `d_ary_heap` and the Rust crate `dary_heap` were the other contenders the brief named; neither is installed or in cargo's offline cache, so neither was measured.

[^floyd]: Floyd's method ("Algorithm 245: Treesort 3", 1964) is the plain method's equal on cheap keys: the compare against the moved element is predictable, so the branch predictor hides it. On keys whose comparison costs, such as strings or a user's `compare` that reads memory, the 21% fewer comparisons of table C show up as time. Binary heaps gain more (15.3 against 28.3 compares per pop), but a 4-ary heap's fewer levels outweigh that.

[^least-first]: Rust's `BinaryHeap` documentation shows `Reverse` for a min-heap, and Dijkstra's example there needs a hand-written reversed `Ord`. A user who wants the greatest first writes `Heap<heap::Reverse<T>>` here, the same one wrapper, the other way round. Question 1 asks whether the user prefers C++'s and Rust's default.

[^comparators]: A comparator stored as a function pointer in the heap would be an indirect call per comparison, which plan std-sort-with measured at 1.25 to 3.9 times `sort`'s time. Comparator methods on `Heap<T>` taking an `inline` comparator at each call would let one heap be pushed with one order and popped with another. The slice steps take the order at each call anyway, as C++'s do, so they are where comparators fit, after std-sort-with lands. Until then a struct with `impl ops::Ord`, or a struct that composes the element and orders it, gives any order, as `routes.cove`'s `Reached` does.

[^sort-in-place]: An ascending array satisfies the heap order: element `i`'s parent is at `(i - 1) / 4 < i`, so it is not greater. `sort()` therefore needs no change of ownership, no allocator and no second state. `into_sorted` would leave the heap with no block, and a zero-initialized `List` allocates from `mem::heap`, so a heap made with an arena allocator would silently switch to the heap allocator if used again. Making `List` expose its allocator for this was the alternative; `sort()` makes it unnecessary.

[^decrease-key]: Chen, Chowdhury, Ramachandran, Lan Roche and Tong ("Priority queues and Dijkstra's algorithm", UTCS TR-07-54, 2007) reported Dijkstra's search faster with a heap without decrease-key, re-inserting nodes, than with one that has it. A program that needs decrease-key keeps its own index of positions, which the slice steps let it do over its own array.

[^no-simd]: The SIMD-in-std decisions ask for target files only where measurements say they pay. Two more reasons hold beyond table B. A generic `Heap<T>` cannot pick a vector path for `uint32_t` keys without specialisation (spec 8 defers it); an inherent impl on one instance, `impl Heap<uint32_t>`, could, but only for bare keys. And the vector load reads 4 or 8 elements past the last child, so the block must be padded with the greatest key, which costs every heap that never uses the vector path. Floyd's `pop` also removes the compare against the moved element that a vector path would have folded in.

[^bench-shape]: The hold works build their heap inside each iteration, so every contender starts from the same state and `result`, the sum of the keys popped, is the same for all three, which the same-answer test checks. Building costs 1,000 or 100,000 pushes against 10,000 or 1,000,000 pops and pushes, about a tenth of the iteration. A heap kept between iterations, as `map_test.cove` keeps its maps, would need build and free functions in each language and would drift between samples. The ints work reuses `sort`'s 100,000 random ints, and the records work keys 32-byte records by them, the size `std::sort`'s record benchmarks use.

---

## Implementation Notes

- **License headers on the test files.** Step 3 said `tests/std/source/heap_test.cove` carries no license header, as test programs carry none; CLAUDE.md lists `tests/std/source/` among the source files that start with it, and every file there has it, so `heap_test.cove` does too.
- **`tests/std/source/heap_only.cove`**, not in the files table. The Expected Behaviour row "`heap::Error`, `heap::List` and `heap::Slice` in a file that imports only `std::heap`" needs a file whose only import is `std::heap`; it follows `arena_only.cove`, the one precedent, a module of the test project that `heap_test.cove` imports and calls (`an_importer_of_std_heap_alone_gets_its_types`).
- **A `push_last` test beyond the table.** `push_last_joins_the_heap_before_it` pushes 40 random ints one at a time through `heap::push_last` on a stack array and checks the heap order after each, since no Expected Behaviour row exercised `push_last` on a non-empty slice.
- **std's benchmarks rebuild the heap in both variants.** `sorts_100000_ints_in_place` rebuilds the heap from the same input with `List::extend` and `from_list` before each variant's iteration, as step 3 asks; on this machine `Heap::sort` took 0.36 times the time of popping every element (937 µs against 2.60 ms), and `from_list` 0.19 times the time of 100,000 pushes into reserved room.
- **Zig rows.** By the user's decision on Zig rows (2026-12-06), every heap work also has Zig's `std.PriorityQueue` with `ensureTotalCapacityPrecise`, a binary min-heap by `std.math.order`, so `bench/compare/zig/compare.zig`, `foreign.h`'s declarations and both same-answer tests have four contenders.
- **`docs/performance.md`.** Step 10 called for pasting the run whole; by the user's decision on benchmark figures (2026-12-06), only the heap rows were added to both tables, from this branch's run, with the intro, Contenders and Same answers lines naming them.
- **Field and loop placement in `bench/compare`.** Step 5 put `heap_size` after `key_base`; plan std-list-operations has since added `map`, `list_len` and `chunk_len` after it, so `heap_size` follows `chunk_len`, the case fields in the order they were added, in all three `Inputs`. The C++ loops follow the list loops, in `foreign.h`'s order, rather than `cxx_sort`. Rust's `Pair::value`, carried and never read, has `#[allow(dead_code)]`, since cargo warns otherwise.
- **`docs/std/README.md`'s walk rule** names `Heap`'s `Slice<const T>` in heap order and its missing `iter_mut()`, beside `List`'s and `Pool`'s, which the plan's Documentation Impact did not list.
- **Audit round 1, loops over `size_t` constants.** Four test loops compared an `int` with a constant of `enum : size_t`, which `make test`'s strict runs reject (`-Wsign-compare` under `-Werror`), so every std run failed to build. Invariant: a test loop's variable has the type of the bound it is compared with. The four loops count in `size_t` and convert to `int` where they push; nothing else reads them.
- **Audit round 1, the read-only accessors' contract.** No test would fail if `peek()`, `as_slice()` or `iter()` returned writable pointers, since `cove test` only reads through them. Invariant: a write through any of them on a `const Heap<T> *` is the C compiler's error at its Cove line. `tests/project/test_std_element_access.sh`, which holds that check for every other container, now writes through `peek()` and `as_slice()` in a function of its own and through `iter().next()` in `walks`, with its line list renumbered for the added import and lines.
- **Comparator variants (a question for the user).** The user's decision of 2026-12-06 ties `_with` variants to std-sort-with, which landed before this plan ran (`plans/implemented/std-sort-with.md`), while the plan lists them among its non-goals and its budget has no room for them. This branch adds none, `.agents/ssot/heaps.md` says so and leaves it open, and the report asks whether a follow-up adds `heapify_with`, `push_last_with` and `pop_to_last_with`.
- **Audit round 1, document wording.** The rationale's hold figure is the whole iteration, building the heap and a million pops and pushes, and now says so; the roadmap's Done line says "at or below" `BinaryHeap`'s time, since the hold of 1,000 pairs is within the spreads; two paragraphs of `docs/performance.md` were rewrapped to 120 columns.
- **Audit round 2.** The access test's failure message for the discards-qualifiers check still named the line before the renumbering; it names line 35, the line it checks. The rationale's hold sentence says each key is pushed back no smaller, since a raise may be 0.
- **The measured commit.** The heap rows were measured at 8772a5aa with the comparison's files uncommitted, which became commit 39bbe631; the audit's folds rewrote both, so `docs/performance.md` cites 6ee5c6a1, the rebuilt comparison commit, whose `bench/compare`, `lib/std` and `tests/std` match the measured tree but for the four test loops that count in `size_t`.
