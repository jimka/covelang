---
depends-on: [std-slices, std-const-element-access, std-iteration-convention]
---

# std::deque, a ring buffer — Implementation Plan

## Overview

A new standard-library module `std::deque` (`lib/std/deque.cove`) holds `Deque<T>`, a double-ended queue kept in one ring buffer from an allocator. A *ring buffer* is an array whose elements may wrap past its end to its start, so that both ends grow and shrink in O(1) without moving the others. `Deque<T>` has `push_back`, `push_front`, `pop_back` and `pop_front`, `at` and `at_mut`, `as_slices` and `as_slices_mut` (the elements as two `Slice` runs), `make_contiguous`, and `iter`/`iter_mut` walks. This is the "ring buffer" of ROADMAP.md's New modules ([ROADMAP.md:65](ROADMAP.md#L65)).

The module follows `std::list` ([lib/std/list.cove](lib/std/list.cove)): private fields, a `const Allocator *` where null means `mem::heap`, growth through a separate function that takes and returns values, `Error` on failure with the deque unchanged, `pop` returning `(T, bool)`. Its capacity is a power of two, so an index wraps with a mask. The change adds std tests, a comparison in `make bench-compare` against a hand-written C ring buffer, C++'s `std::deque` and Rust's `VecDeque`, a reference page `docs/std/deque.md`, and updates the documents and decision files that list std's modules. There is no compiler change, and no target files.

**Budget: at most 350 inserted lines in `lib/std/`, at most 215 of them code** (lines that are neither blank nor only a comment, closing braces included), by the formulas in Verification. The prototype of `lib/std/deque.cove` below came to 338 lines, 209 of them code. It passed 8 std tests in debug, in `--release` and under UBSan, and its whole-file example built under `tests/run.sh`'s strict C flags. Tests, `bench/compare` (about 330 lines: the Cove file about 170, `c_ring.h` 90, `compare.cpp` 45, `lib.rs` 60, `foreign.h` and the harness 15) and documents are outside the budget.

---

## Decisions Made by the User (2026-12-06)

The user answered this plan's questions on 2026-12-06 ("go with the recommendations"); where a section below still asks, this section decides.

- The names `std::deque` and `Deque<T>`.
- No inline-storage `SmallDeque` for now.
- `reserve(n)` rounds up to a power of two.
- **Benchmark figures:** each plan adds only its own rows to `docs/performance.md` and checks the figures it quotes against them; one full refresh of `docs/performance.md` runs at the end of the implementation stack, so no plan pastes a whole run.
- **Zig rows:** plan bench-compare-zig lands first; a plan that adds a `bench/compare` work also adds the Zig row where Zig's standard library has a counterpart, the fastest one by that plan's rule.

## Decisions Made by the User

Not open:

1. This module gets a plan (2026-12-06, ROADMAP.md, Completing tier 1, New modules).
2. A new std module starts from the fastest strategy known, aims for parity or better against the common C, C++ and Rust implementations, measured as the SIMD pass was (`make bench-compare`, `docs/performance.md`), and has a portable implementation plus faster versions in target files where measurements say they pay (2026-12-06, [.agents/ssot/simd-in-std.md](.agents/ssot/simd-in-std.md)).
3. std's goal is maximum performance, paying only for what you opt into; earlier std choices are not fixed. 64-bit targets only. CamelCase types, snake_case otherwise, UPPERCASE constants.
4. The container rules ([.agents/ssot/containers.md](.agents/ssot/containers.md)): private fields; a null `const Allocator *` means the heap; growth returns `Error` and `OUT_OF_MEMORY` leaves the container unchanged; `pop` returns `(T, bool)`; a std module passes on the types its API returns.

Everything else below is a plan choice, open to change.

---

## Architecture Decisions

### `Deque<T>` follows `List<T>`'s shape

The precedent is `List<T>` ([lib/std/list.cove:62](lib/std/list.cove#L62)): a struct of private fields with a `const Allocator *`, `make(alloc)`, `len()`, `capacity()`, `reserve`, an `inline` push, `pop` returning `(T, bool)`, `clear()` and `free()`, and a `[[gnu::noinline]]` module-level `grow` that takes and returns values ([lib/std/list.cove:36](lib/std/list.cove#L36)). `Deque<T>` copies each of these. Its `grow` is its own, because growing a ring must also move one of its runs.

### Power-of-two capacity, a front index and a length

`struct Deque<T> { T *_data; size_t _head; size_t _len; size_t _cap; const Allocator *_alloc; }`, 40 bytes. Element `i` is `_data[(_head + i) & (_cap - 1)]`. `_cap` is 0 or a power of two, so `& (_cap - 1)` wraps an index in one instruction. A zero-initialized deque is empty: `_len == _cap` is true at 0, so the first push grows.

This layout and the classic counters measured fastest of the three known layouts (Addendum: Measurements, table A):

| Layout | Who uses it | Queue at steady size | Random reads |
| --- | --- | --- | --- |
| power-of-two capacity, front index and length, masked | this plan | 0.97 ns a pop | 0.46 ns |
| any capacity, front index and length, wrapped by a compare and subtract | Rust's `VecDeque` since 1.67 | 1.33 to 1.38 ns | 0.56 ns |
| power-of-two capacity, free-running head and tail counters | the classic C ring buffer | 0.94 ns | 0.46 ns |

Counters measured the same as a length but need a null test besides the full test, since a zero-initialized ring has no mask, and `len()`, `at` and `as_slices` all want the length.[^layout]

### `reserve(n)` rounds up to a power of two

`reserve(n)` makes the capacity the smallest power of two from `MIN_CAPACITY` (4) that holds `n`. `List::reserve` is exact; a deque cannot be, since the mask needs a power of two. A deque that reserves 1,025 elements holds 2,048. The cost is memory, at most twice what was asked, for the mask's speed.[^pow2]

### Growth resizes the block, then moves the shorter run

`grow` resizes the block with the allocator's `resize` (`realloc`'s meaning) to the new power of two, at least twice the old capacity. If the elements wrapped, it then moves one run so that they stay in order in the larger ring:

| Before (capacity 8, `.` free) | Front run, back run | Moved | After (capacity 16) |
| --- | --- | --- | --- |
| `ABCDEFGH` (front at 0) | 8, 0 | nothing: one run | `ABCDEFGH........` |
| `GHABCDEF` (front at 2) | 6, 2 | the back run `GH`, past the old end | `..ABCDEFGH......` |
| `CDEFGHAB` (front at 6) | 2, 6 | the front run `AB`, to the end of the new block | `CDEFGH........AB` |

This is Rust's `VecDeque::handle_capacity_increase`, which copies at most the shorter run once. Allocating a new block and copying both runs into it, with two `memcpy`, measured 3.4 to 3.8 ns a push against 0.50 for resizing.[^growth] `grow` takes and returns values and never sees the deque's address, as `list::grow` does, so the deque's fields stay in registers in a loop of pushes.[^values]

### `as_slices` and `iter` follow the sibling plans' rules

- **Read-only and writable twins** (plan std-const-element-access): `at`, `as_slices` and `iter` are const and give `const T *`, `Slice<const T>` and `Iter<const T>`. Their twins `at_mut`, `as_slices_mut` and `iter_mut` are not const and give `T *`, `Slice<T>` and `Iter<T>`. `make_contiguous` changes the deque, so it is not const and returns `Slice<T>`.[^iteration-table]
- **The walk** (plan std-iteration-convention): `deque::Iter<E>` holds the two runs as `Slice<E>`. Its `next()` takes the first element off the front run with `Slice::next()`, and moves to the back run when the front run is empty. It returns null after the last element, and `Slice::next()`'s `__builtin_assume` serves it.
- **Bulk work goes through the runs.** A loop over `as_slices()`'s two runs compiled to vector code and took 0.10 ns an element. The walk switches runs inside its loop and stays scalar, at 0.33 ns an element (Addendum, table C). `docs/std/deque.md` says so.

### `make_contiguous` moves memory without allocating

`make_contiguous()` puts the elements in one run, in order, and returns it as a `Slice<T>`, so that `d.make_contiguous().sort()` sorts a deque through `std::sort`'s `Slice` method. It cannot fail. With a ring that wraps, it picks the cheapest of three moves, as Rust's `make_contiguous` does:

| Case (capacity 8) | Before | Moves | After |
| --- | --- | --- | --- |
| the free slots hold the front run | `DE...ABC` | `memmove` the back run up by the front run's length, `memcpy` the front run to 0 | `ABCDE...` |
| else, the free slots hold the back run | `F..ABCDE` | `memmove` the front run down to follow the back run's length, `memcpy` the back run after it | `.ABCDEF.` |
| neither | `FG.ABCDE` | `memmove` the back run next to the front run, then rotate the two in place | `.FGABCDE`, then `.ABCDEFG` |

The rotation is `rotate_bytes`, a block swap (Gries and Mills) over bytes: each step swaps the shorter part with the end of the other, and clang vectorizes the swap loop. Working on bytes keeps it one non-generic function that every copy of `Deque` calls.[^rotate]

### No SIMD and no target files

Every operation is a single load or store, or a `memcpy`/`memmove`. A push or pop is one store or load and two field updates; an index is an add and a mask; growth is `realloc` plus at most one copy; `make_contiguous` is two copies or a vectorized swap loop. glibc's `memcpy` and `memmove` already choose AVX2 or AVX-512 code at run time, the same code C++ and Rust call. So `std::deque` has no target files and no `portable` submodule, and the measurements show it at parity or ahead without them.[^no-simd]

### The comparison: four rows against three contenders

`bench/compare/source/deque_test.cove` adds three workloads (a queue, bulk pushes, random reads) as four rows per contender, the pushes at each end apart, following `bench/compare/source/sort_test.cove`: one Cove file per work, with a same-answer test.

| Row | Work |
| --- | --- |
| `deque steady 1000 ints` | from 999 elements, each iteration pops the front and, while fewer than 1,000 remain, pushes two at the back: a breadth-first search's queue |
| `deque push_back 100000 ints` | an empty deque, 100,000 `push_back`, then free: growth from nothing |
| `deque push_front 100000 ints` | the same with `push_front`, so that every growth finds the elements wrapped |
| `deque reads in 100000 ints` | a deque built by 50,000 rounds of `push_back` and `push_front`, so its front is mid-block; reads at 4,096 random indexes, over and over |

The contenders are `ring buffer (C)`, the classic C ring in a new header `bench/compare/source/c_ring.h`, compiled as C by cove's build as `third_party/rapidhash.h` is; `std::deque (C++)` of libstdc++ 13; and `VecDeque (Rust)`. Boost is not installed, so `boost::circular_buffer` is left out, and `docs/performance.md`'s Limits says so. The parity target is a ratio of 1 or more against each contender in both flag sets. The prototype measured 1.02 to 2.27 (Addendum, table B).[^contenders]

### The module is `std::deque` and passes on `Slice`

`std::deque` imports `std::slice { Slice }` and passes it on with `export { size_t, Error, Slice };`, since `as_slices` and `make_contiguous` return slices. This is the rule that a std module passes on the types its API returns, as `std::list` passes on `Slice` after plan std-slices. `MIN_CAPACITY`, `grow` and `rotate_bytes` are module-level names, as `list::MIN_CAPACITY` and `list::grow` are; a generic copy may not call a `static` of its module (spec 8.1). `std::deque` has a C file, for `grow` and `rotate_bytes`.[^name]

---

## Public API

```cove
// lib/std/deque.cove — module std::deque
export { size_t, Error, Slice };

enum : size_t { MIN_CAPACITY = 4 };

// internal: growth and make_contiguous's rotation
[[gnu::noinline]] (void *, size_t, size_t, Error) grow(const Allocator *alloc, void *data, size_t head, size_t len,
                                                       size_t cap, size_t need, size_t size, size_t align);
void rotate_bytes(unsigned char *p, size_t left, size_t total);

struct Iter<E> { Slice<E> _front; Slice<E> _back; }    // private fields
impl<E> Iter<E> {
    inline E *next();                                   // the next element's address, or null after the last
}

struct Deque<T> { T *_data; size_t _head; size_t _len; size_t _cap; const Allocator *_alloc; }    // private fields
impl<T> Deque<T> {
    static Self make(const Allocator *alloc);
    size_t len() const;
    size_t capacity() const;                            // 0, or a power of two
    inline const T *at(size_t i) const;                 // debug assert(i < len())
    inline T *at_mut(size_t i);                         // debug assert(i < len())
    inline Error reserve(size_t n);                     // capacity: the smallest power of two from 4 holding n
    inline Error push_back(T x);
    inline Error push_front(T x);
    inline (T, bool) pop_back();
    inline (T, bool) pop_front();
    (size_t, size_t) runs() const;                      // the lengths of the front run and the back run
    (Slice<const T>, Slice<const T>) as_slices() const;
    (Slice<T>, Slice<T>) as_slices_mut();
    inline Iter<const T> iter() const;
    inline Iter<T> iter_mut();
    Slice<T> make_contiguous();
    void clear();
    void free();
}
```

---

## Implementation

`lib/std/deque.cove`, whole, as the prototype had it. It assumes plan std-slices' `lib/std/slice.cove` and plan std-iteration-convention's `Slice::next()`:

```cove
// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// std::deque: Deque<T>, a double-ended queue in one ring buffer from an allocator, whose capacity is a power of two so
// that an index wraps with a mask; see the standard library reference, docs/std/deque.md in the Cove repository.
// It grows through grow(), which takes and returns values; the pushes and reserve are `inline`, a hint (spec 8.5).
import std::libc::stddef { size_t };
import std::error { Error };
import std::mem { Allocator };
import std::slice { Slice };
import std::libc::assert;
import std::libc::stdint;
import std::libc::string;
// Importers get size_t, deque::Error, the result of every growth, with its methods, and deque::Slice, the runs of
// as_slices and make_contiguous, with its methods.
export { size_t, Error, Slice };

enum : size_t {
    MIN_CAPACITY = 4,    // the first growth's capacity, a power of two, as List's MIN_CAPACITY
};

/**
 * A ring of `need` or more elements of `size` bytes, aligned to `align`, from `alloc`, or `mem::heap` when `alloc` is
 * null: the block, the front's new index and the new capacity, the smallest power of two from MIN_CAPACITY that holds
 * `need`. The `len` elements from `head` in the ring of `cap` keep their order: `data` is resized with `realloc`'s
 * meaning, then the shorter run of a ring that wraps moves past the old end. On failure, the allocator's `Error`, with
 * `data` unchanged.
 */
[[gnu::noinline]] (void *, size_t, size_t, Error) grow(const Allocator *alloc, void *data, size_t head, size_t len,
                                                       size_t cap, size_t need, size_t size, size_t align) {
    // It takes and returns values and is never inlined, so a Deque's address never reaches it.
    if (need > PTRDIFF_MAX / size) {
        return data, head, cap, (Error){ error::OUT_OF_MEMORY, error::STD };
    }

    size_t grown = cap != 0 ? cap : MIN_CAPACITY;

    while (grown < need) {
        grown *= 2;    // at most twice need, below SIZE_MAX since need * size fits a ptrdiff_t
    }

    if (grown > PTRDIFF_MAX / size) {
        return data, head, cap, (Error){ error::OUT_OF_MEMORY, error::STD };
    }

    const Allocator *from = alloc ?? &mem::heap;

    if (cap == 0) {
        void *block, Error e = from.allocate(grown * size, align);

        return block, 0, grown, e;    // nothing to move; on failure the caller keeps its fields
    }

    void *block, Error e = from.resize(data, cap * size, grown * size, align);

    if (e.failed()) {
        return data, head, cap, e;
    }

    unsigned char *bytes = block;

    if (head > cap - len) {
        // The ring wraps: the front run is [head, cap), the back run [0, len - (cap - head)). grown is at least twice
        // cap, so the back run fits past the old end, right after the front run.
        size_t front = cap - head;
        size_t back = len - front;

        if (back < front) {
            memcpy(bytes + cap * size, bytes, back * size);
        } else {
            memmove(bytes + (grown - front) * size, bytes + head * size, front * size);
            head = grown - front;
        }
    }

    return block, head, grown, (Error){};
}

/**
 * Rotates the `total` bytes at `p` left by `left` bytes in place, by swapping blocks (Gries and Mills): each step swaps
 * the shorter part with the end of the other, which leaves it in its place. For make_contiguous.
 */
void rotate_bytes(unsigned char *p, size_t left, size_t total) {
    size_t a = left;            // the bytes of the part A that is to go last
    size_t b = total - left;    // the bytes of the part B that is to go first, right after p

    while (a != 0 && b != 0) {
        size_t n = a <= b ? a : b;
        unsigned char *x = p;
        unsigned char *y = a <= b ? p + b : p + a;

        for (size_t i = 0; i < n; i++) {
            unsigned char t = x[i];
            x[i] = y[i];
            y[i] = t;
        }

        if (a <= b) {
            b -= a;             // A is in its place at the end; B's two parts, now swapped, are rotated next
        } else {
            p += b;             // B is in its place at the start; A's two parts, now swapped, are rotated next
            a -= b;
        }
    }
}

/**
 * A walk over a deque's elements, front to back: its front run, then its back run. From `iter()` or `iter_mut()`;
 * valid while the deque neither grows nor is freed.
 */
struct Iter<E> {
    Slice<E> _front;    // what is left of the run being walked
    Slice<E> _back;     // the run after it, or an empty one
}

impl<E> Iter<E> {
    /** The next element's address, or null after the last. */
    inline E *next() {
        if (self._front.len == 0) {
            self._front = self._back;
            self._back.len = 0;
        }

        return self._front.next();
    }
}

/**
 * A double-ended queue of T in one ring buffer from an allocator, whose capacity is a power of two. A zero-initialized
 * Deque is empty and allocates from mem::heap; a Deque has one owner, since a copy shares its block.
 */
struct Deque<T> {
    T *_data;                   // the ring of _cap elements; null until the first growth
    size_t _head;               // the front element's index in _data; 0 while _cap is 0
    size_t _len;                // the elements in use, from _head on, wrapping at _cap
    size_t _cap;                // a power of two, or 0 before the first growth
    const Allocator *_alloc;    // where _data comes from; null for mem::heap
}

impl<T> Deque<T> {
    /** An empty deque that allocates from alloc. */
    static Self make(const Allocator *alloc) { return (Self){ ._alloc = alloc }; }

    /** The elements in use. */
    size_t len() const { return self._len; }

    /** The elements the deque holds before it must grow: 0, or a power of two. */
    size_t capacity() const { return self._cap; }

    /** The address of element `i`, counted from the front; only debug builds check that `i < len()`. */
    inline const T *at(size_t i) const {
        assert(i < self._len);    // debug builds only

        return &self._data[(self._head + i) & (self._cap - 1)];
    }

    /** The address of element `i`, writable; only debug builds check that `i < len()`. */
    inline T *at_mut(size_t i) {
        assert(i < self._len);    // debug builds only

        return &self._data[(self._head + i) & (self._cap - 1)];
    }

    /**
     * Makes room for n elements in all: the capacity becomes the smallest power of two from MIN_CAPACITY that holds n.
     * An Error and no change on failure.
     */
    inline Error reserve(size_t n) {
        if (n <= self._cap) {
            return (Error){};
        }

        void *data, size_t head, size_t cap, Error e = grow(self._alloc, self._data, self._head, self._len, self._cap,
                                                            n, sizeof(T), alignof(T));

        if (e.failed()) {
            return e;
        }

        self._data = data;
        self._head = head;
        self._cap = cap;

        return (Error){};
    }

    /** Appends x at the back, doubling the capacity when full; an Error and no change on failure. */
    inline Error push_back(T x) {
        if (self._len == self._cap) {
            Error e = self.reserve(self._len + 1);

            if (e.failed()) {
                return e;
            }
        }

        self._data[(self._head + self._len) & (self._cap - 1)] = x;
        self._len++;

        return (Error){};
    }

    /** Puts x at the front, doubling the capacity when full; an Error and no change on failure. */
    inline Error push_front(T x) {
        if (self._len == self._cap) {
            Error e = self.reserve(self._len + 1);

            if (e.failed()) {
                return e;
            }
        }

        self._head = (self._head - 1) & (self._cap - 1);    // from 0, size_t wraps, and the mask gives _cap - 1
        self._data[self._head] = x;
        self._len++;

        return (Error){};
    }

    /** Removes the back element and returns it and true, or a zero-initialized T and false when empty. */
    inline (T, bool) pop_back() {
        if (self._len == 0) {
            T none = {};

            return none, false;
        }

        self._len--;

        return self._data[(self._head + self._len) & (self._cap - 1)], true;
    }

    /** Removes the front element and returns it and true, or a zero-initialized T and false when empty. */
    inline (T, bool) pop_front() {
        if (self._len == 0) {
            T none = {};

            return none, false;
        }

        T x = self._data[self._head];
        self._head = (self._head + 1) & (self._cap - 1);
        self._len--;

        return x, true;
    }

    /** The lengths of the front run, from the front element to the end of the block, and of the back run after it. */
    (size_t, size_t) runs() const {
        size_t front = self._cap - self._head;

        return self._len < front ? self._len : front, self._len < front ? 0 : self._len - front;
    }

    /**
     * The elements as two runs, front to back, read-only: the first from the front element, the second, empty unless
     * the elements wrap, from the start of the block. Valid until the deque grows, is freed or is changed.
     */
    (Slice<const T>, Slice<const T>) as_slices() const {
        size_t front, size_t back = self.runs();
        const T *first = self._head == 0 ? self._data : self._data + self._head;    // C23 leaves null + 0 undefined

        return (Slice<const T>){ first, front }, (Slice<const T>){ self._data, back };
    }

    /** The two runs of as_slices, writable. */
    (Slice<T>, Slice<T>) as_slices_mut() {
        size_t front, size_t back = self.runs();
        T *first = self._head == 0 ? self._data : self._data + self._head;    // C23 leaves null + 0 undefined

        return (Slice<T>){ first, front }, (Slice<T>){ self._data, back };
    }

    /** A walk over the elements, front to back, read-only. */
    inline Iter<const T> iter() const {
        Slice<const T> front, Slice<const T> back = self.as_slices();

        return (Iter<const T>){ front, back };
    }

    /** A walk over the elements, front to back, writable. */
    inline Iter<T> iter_mut() {
        Slice<T> front, Slice<T> back = self.as_slices_mut();

        return (Iter<T>){ front, back };
    }

    /**
     * Moves the elements so that they are one run, in order, without allocating, and returns it, writable; O(len()),
     * and nothing moves when they already are.
     */
    Slice<T> make_contiguous() {
        size_t front, size_t back = self.runs();

        if (back != 0) {
            size_t spare = self._cap - self._len;
            T *d = self._data;

            if (spare >= front) {
                // DE...ABC becomes ABCDE...: the back run moves up past the front run's length, which spare holds
                memmove(d + front, d, back * sizeof(T));
                memcpy(d, d + self._head, front * sizeof(T));
                self._head = 0;
            } else if (spare >= back) {
                // F..ABCDE becomes .ABCDEF.: the front run moves down to follow the back run, which goes after it
                memmove(d + back, d + self._head, front * sizeof(T));
                memcpy(d + back + front, d, back * sizeof(T));
                self._head = back;
            } else {
                // FG.ABCDE becomes .FGABCDE, then .ABCDEFG: the back run moves next to the front run, and the two swap
                memmove(d + spare, d, back * sizeof(T));
                rotate_bytes((unsigned char *)(d + spare), back * sizeof(T), self._len * sizeof(T));
                self._head = spare;
            }
        }

        return (Slice<T>){ self._head == 0 ? self._data : self._data + self._head, self._len };
    }

    /** Empties the deque, keeping its capacity. */
    void clear() {
        self._head = 0;
        self._len = 0;
    }

    /** Gives the block back to the allocator and leaves the deque empty and reusable; a second free does nothing. */
    void free() {
        if (self._cap != 0) {
            (self._alloc ?? &mem::heap).free(self._data, self._cap * sizeof(T), alignof(T));
        }

        self._data = nullptr;
        self._head = 0;
        self._len = 0;
        self._cap = 0;
    }
}
```

`bench/compare/source/c_ring.h`, whole, as measured (its loops are in Cove, as the C library's are):

```c
// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// The C contender of the deque comparisons (docs/performance.md): the ring buffer a C programmer writes, a power-of-two
// capacity with free-running head and tail counters, grown by realloc through the ring's address. Compiled as C by
// cove's build with the run's flags, as third_party/rapidhash.h is.
#pragma once                          // cove's generated files include it more than once
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "foreign.h"

/** A ring of ints: tail - head elements from data[head & mask]; zero-initialized, it is empty with no block. */
typedef struct CRing {
    int *data;
    size_t head;                      // the front's counter; data[head & mask] is the front element
    size_t tail;                      // one past the back's counter
    size_t mask;                      // the capacity minus 1, once data is not null
} CRing;

/**
 * Doubles r's capacity, at least to 4: realloc, then the back run of a wrapped ring past the old end. Out of line, as
 * std's grow is; unlike it, it takes the ring's address, as C code does.
 */
__attribute__((noinline)) static bool c_ring_grow(CRing *r) {
    size_t cap = r->data != NULL ? r->mask + 1 : 0;
    size_t len = r->tail - r->head;
    size_t grown = cap != 0 ? 2 * cap : 4;
    int *data = realloc(r->data, grown * sizeof(int));

    if (data == NULL) {
        return false;
    }

    size_t head = cap != 0 ? r->head & r->mask : 0;

    if (head + len > cap) {
        memcpy(data + cap, data, (head + len - cap) * sizeof(int));
    }

    *r = (CRing){ data, head, head + len, grown - 1 };

    return true;
}

/** Appends x at the back, growing first when full; false if realloc fails. */
static inline bool c_ring_push_back(CRing *r, int x) {
    if ((r->data == NULL || r->tail - r->head == r->mask + 1) && !c_ring_grow(r)) {
        return false;
    }

    r->data[r->tail++ & r->mask] = x;

    return true;
}

/** Puts x at the front, growing first when full; false if realloc fails. */
static inline bool c_ring_push_front(CRing *r, int x) {
    if ((r->data == NULL || r->tail - r->head == r->mask + 1) && !c_ring_grow(r)) {
        return false;
    }

    r->data[--r->head & r->mask] = x;

    return true;
}

/** Takes the front element off into *x; false when empty. */
static inline bool c_ring_pop_front(CRing *r, int *x) {
    if (r->tail == r->head) {
        return false;
    }

    *x = r->data[r->head++ & r->mask];

    return true;
}

/** The address of element i, counted from the front. */
static inline const int *c_ring_at(const CRing *r, size_t i) {
    return &r->data[(r->head + i) & r->mask];
}
```

---

## Ordered Implementation Steps

Plans std-slices, std-const-element-access and std-iteration-convention (and std-list-operations, which std-const-element-access depends on) are implemented first.

1. **`lib/std/deque.cove`:** create it as Implementation gives. Check: `awk 'length > 120' lib/std/deque.cove` prints nothing, and `grep -c '/\*\*' lib/std/deque.cove` gives 23 (every function, method and struct has a doc comment; fields and `MIN_CAPACITY` have trailing comments).
2. **Size check:** the two formulas of Verification, item 1.
3. **`tests/std/source/deque_test.cove`:** create it, with the license header and a first comment line naming what it tests, shaped as `tests/std/source/list_test.cove`. It imports `std::error { Error, OUT_OF_MEMORY, STD }`, `std::mem { Allocator }`, `std::mem::arena { Arena, GUARD_SIZE }`, `std::deque { Deque, MIN_CAPACITY }`, `std::slice { Slice }`, `std::types` and `std::test`. It holds:
    - `struct Point { int x; int y; }`, and a counting allocator over `mem::heap`: `struct Counter { int blocks; bool failing; }` with `counted_allocate` (counts, null while failing), `counted_resize` (null while failing) and `counted_free` (counts down), in a `static const mem::AllocatorFunctions counted_functions`, as list_test's ([tests/std/source/list_test.cove:29](tests/std/source/list_test.cove#L29)) without its size and alignment fields.
    - `static bool counts_up(const Deque<int> *d, int first)`: whether `d` holds `first`, `first + 1` and so on, read three ways: through `at(i)` for each `i`, through a walk from `d.iter()`, and through both runs of `d.as_slices()` taken in order; and whether the walk and the runs give exactly `len()` elements.
    - `static Deque<int> ring_of_16(size_t head, size_t len)`: `reserve(16)`, then `head` rounds of `push_back(0)` and `pop_front()`, so the front sits at index `head` of the block, then `push_back` of 0 to `len - 1`. Every push goes through `test::succeeded`.
    - One `[[test]]` per group of Expected Behaviour rows: `an_empty_deque_allocates_nothing`, `both_ends_push_and_pop`, `growth_keeps_the_order_from_every_head`, `reserve_rounds_up_to_a_power_of_two`, `make_contiguous_from_every_shape`, `iter_mut_and_at_mut_write`, `a_failed_growth_changes_nothing` and `an_arena_deque_of_points_keeps_its_order`.
    - Unused results are named `_` in a destructuring (`_, bool popped = d.pop_front();`), and every `Error` goes through `test::succeeded` or is checked.

    Check: in `tests/std`, `flock /tmp/claude-1000/s/900594461387/scratchpad/heavy.lock cove test --filter deque_test -Werror`, then with `--release`; 8 pass each time.
4. **`bench/compare/source/c_ring.h`:** create it as Implementation gives.
5. **`bench/compare/source/foreign.h`:** in `Inputs`, after `bytes` (the last of the inputs filled once), add `const uint32_t *indexes;` with the comment `// deque: index_count random indexes below 100,000` and `size_t index_count;` with `// a power of two`. As the last case field, just before the `// The answer of each loop's last iteration.` comment, add `size_t deque_len;` with `// deque: 1000 for the queue, 100000 for the pushes and the reads`. After the other declarations, add `void cxx_deque_steady(Inputs *in, size_t n);`, `cxx_deque_push_back`, `cxx_deque_push_front`, `cxx_deque_reads`, and `rust_deque_steady`, `rust_deque_push_back`, `rust_deque_push_front`, `rust_deque_reads`, each with the same parameters.
6. **`bench/compare/source/harness.cove`:** add `INDEX_COUNT = 4096` (comment: "the deque's random indexes: a power of two, so a loop wraps with a mask, and 16 KiB, which stays in cache") and `DEQUE_COUNT = 100000` (comment: "the deque's elements for the pushes and the reads, as INT_COUNT") to the `enum : size_t`. Add `static uint32_t indexes[INDEX_COUNT];` with a doc comment. At the end of `prepare()`, after `fill_words();` ([bench/compare/source/harness.cove:203](bench/compare/source/harness.cove#L203)) and before `inputs = …`, fill `indexes[i] = (uint32_t)(next() % DEQUE_COUNT)`. Filling them last keeps every earlier input, and so every existing row's work, as it was. Add `.indexes = indexes, .index_count = INDEX_COUNT,` to the `inputs` initializer.
7. **`bench/compare/source/deque_test.cove`:** create it, as Internal Structure: the benchmark loops gives. Check: step 10 runs its test and its benchmarks.
8. **`bench/compare/cxx/compare.cpp`:** add `#include <deque>` among the includes, and the four `extern "C"` loops of Internal Structure, after `cxx_find` and before `cxx_inputs_size`.
9. **`bench/compare/rust/src/lib.rs`:** add `use std::collections::VecDeque;` beside `HashMap`'s `use`; in `Inputs`, the fields `indexes: *const u32,` and `index_count: usize,` after `bytes`, and `deque_len: usize,` just before `result`, matching `foreign.h`'s order; and the four `#[no_mangle] pub unsafe extern "C"` loops of Internal Structure, before `rust_inputs_size`.
10. **Run the comparison:** `flock /tmp/claude-1000/s/900594461387/scratchpad/heavy.lock make PROFILE=release bench-compare > /tmp/claude-1000/s/900594461387/scratchpad/bench.md`. Its same-answer tests, `deques_alike` and `inputs_have_one_layout` among them, must pass, and it prints the 12 new rows in each flag set.
11. **Documents**, as Documentation Impact lists them, with the output of step 10 pasted into `docs/performance.md`.
12. **Decision files**, as Documentation Impact lists them.

---

## Internal Structure: the benchmark loops

`bench/compare/source/deque_test.cove` starts with the license header and the comment `// std::deque against a C ring buffer, C++'s std::deque and Rust's VecDeque: a queue at steady size, 100,000 pushes at each end and random reads (docs/performance.md).` It imports `harness`, `foreign`, `c "c_ring.h"`, `std::deque { Deque }`, `std::bench`, `std::test`, `std::types` and `std::libc::stdlib` (for `free`).

Each work has one std loop and one C ring loop in Cove, and one loop each in `compare.cpp` and `lib.rs`. Every loop has the `Loop` signature `(Inputs *in, size_t n)`, reads `in.deque_len` inside its loops, and writes `in.result`. A failed push in a std or C ring loop returns before `in.result` is written, so the same-answer test fails. The std queue loop, whose shape the others repeat:

```cove
/** From in.deque_len - 1 elements, pops the front n times, pushing two at the back while under in.deque_len. */
static void std_steady(Inputs *in, size_t n) {
    Deque<int> d = {};
    uint64_t sum = 0;

    for (size_t i = 0; i + 1 < in.deque_len; i++) {
        if (d.push_back((int)i).failed()) {
            return;
        }
    }

    for (size_t i = 0; i < n; i++) {
        int x, _ = d.pop_front();
        sum += (uint32_t)x;

        if (d.len() < in.deque_len && (d.push_back(x + 1).failed() || d.push_back(x + 2).failed())) {
            return;
        }
    }

    in.result = sum;
    d.free();
}
```

| Loop | std (`std_…`) and C ring (`c_ring_…_loop`) in Cove | C++ (`cxx_deque_…`) | Rust (`rust_deque_…`) | `in.result` |
| --- | --- | --- | --- | --- |
| steady | as above; the C ring with `CRing r = {}`, `c_ring_push_back`, `c_ring_pop_front`, `r.tail - r.head` as the length, `free(r.data)` | `std::deque<int>`: `front()`, `pop_front()`, `size()`, `push_back` | `VecDeque<i32>`: `pop_front()` with `unwrap_or(0)`, `len()`, `push_back`, `wrapping_add` | the sum of the popped values, each as `uint32_t` |
| push_back | `n` times: an empty deque, `push_back((int)i)` for `i` below `in.deque_len`, `bench::keep` of the block (`d.at(0)`, `r.data`), then free | a fresh `std::deque<int>`, `push_back`, `keep(&q)` | a fresh `VecDeque<i32>`, `push_back`, `keep(&q)` | the last deque's length plus its element at index `len / 8`, as `uint32_t` (112,500) |
| push_front | the same with `push_front` | the same with `push_front` | the same with `push_front` | as push_back (187,499) |
| reads | an empty deque, then `in.deque_len / 2` rounds of `push_back((int)i)` and `push_front(-(int)i)`; then `n` reads, summing `(uint32_t)*d.at(in.indexes[i & (in.index_count - 1)])`; then free | `q[idx]` on the same `std::deque<int>` | `q[idx]` on the same `VecDeque<i32>`, its own bounds check kept; the harness's `indexes` read without one, through the raw pointer | the sum |

The reads loops build their deque inside each call, before the `n` reads. A call runs one sample of 10 ms or more, and building 100,000 elements takes about 50 µs, so the build is under 1% of a sample for every contender.[^build-in-loop]

The benchmarks follow `sorts_100000_ints` ([bench/compare/source/sort_test.cove:42](bench/compare/source/sort_test.cove#L42)): `deque_steady`, `deque_push_back`, `deque_push_front` and `deque_reads` each call `harness::prepare()`, set `harness::inputs.deque_len` (1000 for steady, `harness::DEQUE_COUNT` otherwise), and call `harness::measure` three times, with the row name and `"ring buffer (C)"`, `"std::deque (C++)"` and `"VecDeque (Rust)"`. One test, `deques_alike`, sets each work's `deque_len`, runs std's loop through `harness::run` with `n` 12,345 for steady, 3 for the pushes and 9,999 for reads, keeps `in.result`, and checks with `test::checkf` that each contender's `in.result` after `harness::run` with the same `n` equals it, naming the work and the contender, as `sorts_alike` does.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Create | `lib/std/deque.cove` |
| Create | `tests/std/source/deque_test.cove` |
| Create | `bench/compare/source/c_ring.h` |
| Create | `bench/compare/source/deque_test.cove` |
| Modify | `bench/compare/source/foreign.h` |
| Modify | `bench/compare/source/harness.cove` |
| Modify | `bench/compare/cxx/compare.cpp` |
| Modify | `bench/compare/rust/src/lib.rs` |
| Create | `docs/std/deque.md` |
| Modify | `docs/std/README.md` |
| Modify | `mkdocs.yml` |
| Modify | `README.md` |
| Modify | `docs/tour.md` |
| Modify | `docs/from-c.md` |
| Modify | `docs/rationale.md` |
| Modify | `docs/performance.md` |
| Modify | `ROADMAP.md` |
| Create | `.agents/ssot/deques.md` |
| Modify | `.agents/ssot/README.md` |
| Modify | `.agents/ssot/iteration.md` |
| Modify | `.agents/ssot/element-access.md` |
| Modify | `.agents/ssot/benchmarks.md` |

---

## Expected Behaviour

Every row is checked by `cove test` in `tests/std`, except the last two, which need `make bench-compare`.

| Case | Result |
| --- | --- |
| `Deque<int> d = {}`: `len()`, `capacity()` | 0, 0 |
| the same: `pop_front()`, `pop_back()` | `0, false` each |
| the same: `iter().next()`; `as_slices()`; `make_contiguous()` | null; two empty slices; an empty slice |
| the same: `free()` twice | nothing happens |
| `push_back(1)`, `push_back(2)`, `push_front(0)`, `push_front(-1)` | elements -1, 0, 1, 2 by `at`, the walk and the runs; capacity 4 |
| then `push_front(-2)` (a full ring of 4 that wraps) | capacity 8; elements -2 to 2 |
| then `pop_back()`, `pop_front()` | `2, true`, then `-2, true`; elements -1 to 1 |
| then `clear()` | length 0, capacity 8 |
| `ring_of_16(head, 16)` for each `head` from 0 to 15, then `push_back(16)` | capacity 32; elements 0 to 16 in order |
| `reserve(1)`, then `reserve(1000)`, then `reserve(1024)` | capacity 4, then 1,024, then 1,024 |
| then `reserve(SIZE_MAX / 2)` | `OUT_OF_MEMORY` in `STD`; capacity still 1,024 |
| `ring_of_16(head, len)` for every `len` from 0 to 16 and `head` from 0 to 15: `make_contiguous()` | a slice of `len` elements 0 to `len - 1`; then `as_slices()`'s back run is empty and `counts_up` holds |
| 10 `push_front`s of 9 down to 0, then 5 added through `iter_mut()` | elements 5 to 14 |
| then `*d.at_mut(9) = 0` | `*d.at(9)` is 0; `as_slices_mut()`'s runs hold 10 elements |
| a deque from the counting allocator holding 0 to 3 (capacity 4, wrapped), allocator failing: `push_back(4)`, `push_front(-1)` | `OUT_OF_MEMORY` each; length 4, capacity 4, elements 0 to 3 |
| allocator working again: `push_back(4)`, then `free()` | elements 0 to 4; the allocator's block count is 0 |
| a `Deque<Point>` from an arena: 1,000 pushes, `push_back` for even `i`, `push_front` for odd | capacity 1,024; `at(0).x` 999, `at(999).x` 998, `at(500).y` 0; `make_contiguous()`'s first `x` 999 and last `y` -998 |
| `bench/compare`: `deques_alike` (manual: needs the comparison's toolchains) | every contender's `in.result` equals std's for each work |
| `bench/compare`: the 12 rows in each flag set (manual) | a ratio of 1 or more against each contender |

---

## Verification

1. **Size:** `git diff --numstat main -- lib/std` gives at most 350 added lines. `git diff -U0 main -- lib/std | grep '^+[^+]' | grep -v '^+\s*$' | grep -v '^+\s*//' | grep -v '^+\s*/\?\*' | wc -l` gives at most 215.
2. **Tests:** step 3's runs in debug and `--release`. Then `make test`, through the guard, as the user's guarded-test-runs rule says. It runs std's tests under UBSan and on AArch64 and RISC-V 64 under QEMU, compiles `docs/std/deque.md`'s `maze.cove` under the strict flags, builds the website with `mkdocs build --strict`, and runs `tests/project/test_vscode.sh`, which checks that every declaration of `std::deque` has a doc comment.
3. **The example's output, by hand:** `maze.cove` from `docs/std/deque.md`, written to a scratch directory and run with `cove run maze.cove`, prints `17 steps`.
4. **Comparisons:** step 10. The new rows go into `docs/performance.md` with the rest of the run, as printed. If std is slower than a contender in a row, report the row with the run instead of adding code.
5. **Greps:** `grep -n 'std::deque' README.md docs/tour.md docs/from-c.md docs/rationale.md docs/std/README.md ROADMAP.md` finds each document; `grep -n 'std/deque.md' mkdocs.yml` finds the nav entry.

---

## Documentation Impact

- **`docs/std/deque.md`** (new), shaped as `docs/std/pool.md`:
    - Title `# std::deque`, then `[The standard library](README.md)`.
    - An opening paragraph: `std::deque` is a double-ended queue. `Deque<T>` keeps its elements in one ring buffer whose capacity is a power of two, so pushing or popping at either end costs O(1) and moves nothing else, and `d.at(i)` is an add and a mask. It keeps a `const Allocator *` from [std::mem](mem.md), and a zero-initialized deque is empty and allocates from `mem::heap`. Pushes return an `Error` from [std::error](error.md) that the caller must use. `import std::deque;` gives these names as `deque::name` and passes on `size_t`, `Error` and `Slice` ([std::slice](slice.md)).
    - This whole-file example, at the page's top level (not indented), which the prototype built under the strict flags, followed by "It prints:" and a `console` block holding `17 steps`:

        ```cove
        // maze.cove
        import std::io;
        import std::error { Error };
        import std::deque { Deque };

        enum { WIDTH = 10, HEIGHT = 5 };

        /** The maze: S at the top left, E at the bottom right, walls `#`. */
        static const char *const rows[HEIGHT] = {
            "S..#......",
            ".#.#.####.",
            ".#...#....",
            ".####.#.#.",
            "......#.#E",
        };

        /** The fewest steps from S to E, or -1 if there is no way, by a breadth-first search; the Error of a failed push. */
        (int, Error) shortest() {
            const int moves[4][2] = { { 0, 1 }, { 1, 0 }, { 0, -1 }, { -1, 0 } };
            int steps[HEIGHT][WIDTH];

            for (int y = 0; y < HEIGHT; y++) {
                for (int x = 0; x < WIDTH; x++) {
                    steps[y][x] = -1;
                }
            }

            Deque<int> queue = {};    // cells to visit, y * WIDTH + x, nearest first
            steps[0][0] = 0;
            Error e = queue.push_back(0);

            while (!e.failed()) {
                int cell, bool any = queue.pop_front();

                if (!any) {
                    break;
                }

                int y = cell / WIDTH;
                int x = cell % WIDTH;

                for (int m = 0; m < 4 && !e.failed(); m++) {
                    int ny = y + moves[m][0];
                    int nx = x + moves[m][1];

                    if (ny >= 0 && ny < HEIGHT && nx >= 0 && nx < WIDTH && rows[ny][nx] != '#' && steps[ny][nx] < 0) {
                        steps[ny][nx] = steps[y][x] + 1;
                        e = queue.push_back(ny * WIDTH + nx);
                    }
                }
            }

            queue.free();

            return steps[HEIGHT - 1][WIDTH - 1], e;
        }

        int main() {
            int n, Error e = shortest();

            if (e.failed()) {
                io::printf("%s\n", error::message(e));

                return 1;
            }

            io::printf("%d steps\n", n);

            return 0;
        }
        ```

    - A paragraph on the two runs: the elements run from the front to the end of the block, then on from its start; `as_slices()` gives the two runs, front to back, the second empty unless the elements wrap; `make_contiguous()` moves them into one run without allocating and returns it, so `d.make_contiguous().sort()` sorts a deque with [std::sort](sort.md) imported.
    - A names table: `Deque<T>` ("a double-ended queue in a ring buffer: the block, the front's index, the length, the capacity and an allocator, 40 bytes on 64-bit targets; its fields are private, and a zero-initialized deque is empty"); `Iter<E>` ("a walk over a deque's elements, from `iter()` or `iter_mut()`; its fields are private"); `MIN_CAPACITY` ("4, the first growth's capacity"); `grow`, `rotate_bytes` ("internal: growth, and `make_contiguous`'s rotation"); `size_t`, `Error`, `Slice` ("passed on").
    - A methods table with columns Method, Does, Cost, Result, as pool.md's, one row per method of Public API. Costs: `at`/`at_mut` "an add, a mask and an address computation; debug builds add a compare"; `push_back`/`push_front` "a compare, a store and two field updates; when full, `grow`: the allocator's `resize`, then a copy of the shorter run if the elements wrap"; `pop_back`/`pop_front` "a compare, a load and two field updates"; `reserve` "a compare; when it grows, as a push"; `runs`, `as_slices`, `as_slices_mut`, `iter`, `iter_mut` "a few compares and subtractions"; `make_contiguous` "nothing if the elements are one run; else O(`len()`): two `memcpy`/`memmove` calls, or one and a byte swap over the elements when fewer slots are free than either run holds"; `clear` "two stores"; `free` "the allocator's `free`, then four stores". Result: must use for every method that returns a value.
    - Bullets: the capacity is 0 or a power of two, and `reserve(n)` rounds up to one, so a deque may hold up to twice what was reserved; `at` and `at_mut` check `i < len()` with a debug `assert` only; addresses from `at`, the runs and walks are valid until the deque grows, is changed at the end they point into, or is freed, and a walk must not outlive a push or pop; a failed push leaves the deque as it was; a walk is per element and stays scalar, so bulk work loops over `as_slices()`'s runs, which compile to vector code (0.33 against 0.10 ns an element for 100,000 ints, Ryzen 9 7900); elements of any alignment work, as in a `List`; a deque has one owner, as a `List` does; the allocator must outlive the deque; the block never shrinks until `free()`; `len()`, `capacity()`, `at`, `runs`, `as_slices` and `iter` may be called on a `const` deque, and give read-only elements; `std::deque` has a C file of its own, for `grow` and `rotate_bytes`.
    - A last line linking [How std compares](../performance.md) for the comparison with C, C++ and Rust.
- **`docs/std/README.md`:** after the `std::pool` line (lines 25–26), add "- [`std::deque`](deque.md), a double-ended queue: `Deque<T>`, one ring buffer with a power-of-two capacity, pushed and popped at both ends."
- **`mkdocs.yml`:** after `- std/pool.md` (line 75), add `- std/deque.md`.
- **`README.md`** (line 84): add `std::deque` after `std::pool` in the list of std modules.
- **`docs/tour.md`:** after the Pools bullet (line 478), add "- **Deques:** `import std::deque;` gives `Deque<T>`, a double-ended queue in one ring buffer: `q.push_back(x)` and `q.push_front(x)` return an `Error` you must use, `int x, bool any = q.pop_front();` takes the front off, and `q.at(i)` is an element counted from the front. [The reference](std/deque.md) has the details." In the list of std modules at line 831, add `std::deque` after `std::pool`.
- **`docs/from-c.md`:** after the Pool row of the C-patterns table (line 192), add the row "| `int *buf; size_t head, tail, mask;` grown with `realloc`, a ring buffer used as a queue | `Deque<int>` with `push_back` and `pop_front`, `import std::deque;` | [The standard library](rationale.md#the-standard-library) |".
- **`docs/rationale.md`** (line 1386): after "`std::pool`, handles and slot pools," add "`std::deque`, a double-ended queue in one ring buffer,".
- **`docs/performance.md`:** paste the whole output of step 10 in place of the Results section's block. In the intro (line 3), add "a double-ended queue" to the list of works. In Contenders, add `std::deque` to the libstdc++ 13 row (line 150) and `VecDeque` to the Rust standard library row (line 154), and add a row "| `c_ring.h`'s ring buffer | bench/compare's own, the classic power-of-two ring with head and tail counters, grown by `realloc` | header compiled as C by cove's build, with the run's flags | no |". In How it measures, add "deque sums" to the Same answers bullet. In Limits, add "- Boost is not installed, so `boost::circular_buffer` is not compared." Then make every quote of the page's figures elsewhere match the new block: `grep -rn 'performance.md' docs ROADMAP.md .agents` lists them.
- **`ROADMAP.md`:** add `std::deque` (a double-ended queue in one ring buffer) after `std::pool` in "Today std holds" (line 5). In New modules (line 65), change "a ring buffer" to "a ring buffer (`std::deque`, done: `plans/implemented/std-ring-buffer.md`)".
- **`.agents/ssot/deques.md`** (new, shaped as `pools.md`): the summary line "`Deque<T>` in `std::deque`: one ring buffer, power-of-two capacity, front index and length; growth resizes and moves the shorter run; `as_slices` gives the two runs; no SIMD." Decisions: the four user decisions above (2026-12-06). Plan choices, "not the user's and open to change (plan std-ring-buffer, 2026-12-06)": the name `std::deque`/`Deque<T>`; the layout and its measurements (table A of the plan's addendum); `reserve` rounding up; growth by `resize` and the shorter run, from a value-taking `grow`; `make_contiguous`'s three cases and the byte block swap; `at`/`at_mut`, `as_slices`/`as_slices_mut`, `iter`/`iter_mut` by the const rule, `make_contiguous` returning `Slice<T>`; `runs()` public; the walk over two `Slice`s, scalar, with `as_slices()` for bulk work; no target files, since every operation is one access or a `memcpy`/`memmove`; no fixed-capacity inline variant; the comparison's workloads and contenders. Known gaps: "No fixed-capacity inline variant (`SmallDeque<T, C>`): a deque always allocates its block; `reserve` once gives a bounded queue with one allocation." and "The deque's speed on AArch64 is unmeasured; it has no target files, so only the C compiler's code differs."
- **`.agents/ssot/README.md`:** after the Pools line (line 40), add "- [Deques](deques.md): `Deque<T>` in `std::deque`, one ring buffer of power-of-two capacity with a front index and a length; `reserve` rounds up; growth resizes and moves the shorter run; `as_slices` gives the two runs, `make_contiguous` one; no SIMD."
- **`.agents/ssot/iteration.md`** (created by std-iteration-convention): in its table of rules for new containers, the ring buffer row becomes "| `Deque<T>` (`std::deque`) | `deque::Iter<const T>`, a walk over both runs, front to back | `deque::Iter<T>` | `as_slices()` gives the two runs read-only, `as_slices_mut()` writable |", with "(plan std-ring-buffer)" after it.
- **`.agents/ssot/element-access.md`** (created by std-const-element-access): add a `Deque<T>` row to its table: read-only `at(i)`, `as_slices()`, `iter()`; writable `at_mut(i)`, `as_slices_mut()`, `iter_mut()`, `make_contiguous()`.
- **`.agents/ssot/benchmarks.md`**, Plan choices: add "From plan std-ring-buffer (2026-12-06), open to change: `bench/compare/source/deque_test.cove` compares `Deque<int>` with a C ring buffer (`c_ring.h`), libstdc++'s `std::deque` and Rust's `VecDeque` on a queue at steady size, 100,000 pushes at each end with growth and random reads; the inputs `indexes` and `index_count` and the case field `deque_len` of `Inputs`."

---

## Potential Challenges

- **The sibling plans must land first.** `Slice`, `Slice::next()` and the `_mut` rule come from std-slices, std-iteration-convention and std-const-element-access; implement after them, as the frontmatter says.
- **`Inputs` fields from parallel plans.** std-list-operations adds `list_len` and `chunk_len`; place `indexes`/`index_count` after `bytes` and `deque_len` just before `result` in `foreign.h` and in Rust's `Inputs` alike, and `inputs_have_one_layout` catches a mismatch.
- **Plan std-internal-names, written in parallel, moves internal names such as `list::grow` out of public namespaces.** Whichever of the two plans lands second applies the other's rule: `deque::grow`, `deque::rotate_bytes` and `Deque::runs` are the names in question.
- **Fresh-allocation rows move with the heap's state.** The push rows grow from nothing, so glibc's choice between the heap and `mmap` for a large block shows in them; the interleaved pairs give both contenders the same state, and the spread shows the rest.[^heap-noise]
- **`null + 0` is undefined in C23**, and UBSan reports it. `as_slices` and `make_contiguous` add `_head` to `_data` only when `_head` is not 0, as `Slice::slice` does; keep that form.

---

## Critical Files

- [lib/std/list.cove](lib/std/list.cove): `List<T>`, the precedent for fields, `make`, `reserve`, `push`, `pop`, `free`, and `grow` at line 36.
- `lib/std/slice.cove` (from plan std-slices, with `next()` from std-iteration-convention): `Slice<T>` and the `null + 0` form of `slice`.
- [lib/std/mem.cove](lib/std/mem.cove): `Allocator`'s `allocate`, `resize` and `free`.
- [tests/std/source/list_test.cove](tests/std/source/list_test.cove): the counting allocator and the arena test.
- [bench/compare/source/sort_test.cove](bench/compare/source/sort_test.cove), [bench/compare/source/harness.cove](bench/compare/source/harness.cove), [bench/compare/source/foreign.h](bench/compare/source/foreign.h), [bench/compare/cxx/compare.cpp](bench/compare/cxx/compare.cpp), [bench/compare/rust/src/lib.rs](bench/compare/rust/src/lib.rs): one work's comparison and the shared harness.
- [docs/std/pool.md](docs/std/pool.md): the page shape for `docs/std/deque.md`.
- `plans/std-iteration-convention.md` and `plans/std-const-element-access.md`: the walk and accessor rules this module follows.

---

## Non-Goals

- **A fixed-capacity inline variant, `SmallDeque<T, C>`.** `reserve(n)` once gives a bounded queue with one allocation; inline storage would add a union and a spill path to every method. Question 2 of the report.
- **More of `VecDeque`'s API:** `front`/`back` (`at(0)` and `at(len() - 1)` serve), `insert` and `remove` at an index, `extend` from a slice, `truncate`, `rotate`, `shrink_to_fit`, `retain`, ranges and draining. Each can come with the first program that needs it; `extend` would be the bulk push, one or two `memcpy`.
- **A pretty-printer in `editors/vscode/debugger/`.** The rule covers `Str`, `String`, `List`, `SmallList` and `Error` only.
- **Run-time growth policies or shrinking.** The block doubles and never shrinks until `free()`, as `List`'s.
- **A walk that vectorizes.** A per-element `next()` that switches runs stays scalar in clang 20; `as_slices()` is the bulk path.

---

## Addendum: Measurements

Measured 2026-12-06 on a Ryzen 9 7900 under WSL2, pinned to one core with `taskset -c 2`, under the shared heavy lock. Elements are `int`. Times are medians of 21 samples, nanoseconds per operation: per pop for the queue, per read for reads, and per 100,000 pushes in table B's push rows.

**Table A, the layouts in C** (clang 20, `-O2`, one file; each variant's own loops; two rounds):

| Variant | Queue (per pop) | push_back (per push) | push_front (per push) | Reads |
| --- | --- | --- | --- | --- |
| power of two, front and length, mask; `realloc` and the shorter run | 0.965, 0.971 | 0.495, 0.505 | 0.657, 0.653 | 0.460, 0.470 |
| the same, grown by a new block and two `memcpy` | 0.994, 0.973 | 3.459, 3.392 | 3.765, 3.559 | 0.466, 0.473 |
| any capacity, front and length, compare and subtract (Rust's) | 1.331, 1.383 | 0.598, 0.581 | 0.682, 0.660 | 0.562, 0.558 |
| power of two, head and tail counters | 0.940, 0.962 | 0.811, 3.105 | 0.831, 3.096 | 0.461, 0.463 |
| libstdc++'s `std::deque` | 1.353, 1.399 | 0.785, 0.799 | 0.751, 0.756 | 0.858, 0.849 |
| Rust's `VecDeque` (rustc 1.97.1) | 1.413, 1.409 | 0.543, 0.568 | 0.682, 0.685 | 0.661, 0.654 |

The counters' push rows grew by a new block and a copy in this table, and moved between rounds with the heap's state. Every variant gave the same answers on a fixed case.

**Table B, the Cove prototype against the contenders** (`cove test --bench`, release profile, `std::bench`'s interleaved pairs; C++ clang++ 20 `-O2`; Rust opt-level 3, fat LTO; the C ring as in Implementation):

| Work | std | ring buffer (C) | std::deque (C++) | VecDeque (Rust) |
| --- | --- | --- | --- | --- |
| queue at 1,000 (per pop) | 0.70 to 0.72 | 0.93 (1.31x) | 1.36 (1.88x) | 1.43 (2.03x) |
| 100,000 push_back | 35.3 to 35.6 µs | 52.1 µs (1.47x) | 80.3 µs (2.27x) | 51.4 µs (1.44x) |
| 100,000 push_front | 44.2 to 47.4 µs | 62.0 µs (1.40x) | 75.7 µs (1.62x) | 67.8 µs (1.43x) |
| random reads in 100,000 | 0.45 to 0.46 | 0.47 (1.02x) | 0.88 (1.91x) | 0.64 (1.42x) |

The C ring compiled in cove's build from a header, as `bench/compare` will build it, gave 1.29x, 1.36x, 1.29x and 1.02x. The ratio is the contender's time over std's, measured in the same pair.

**Table C, walking 100,000 ints** (one deque, both runs non-empty): a walk from `iter()` took 32.4 to 33.0 µs, a loop over `as_slices()`'s two runs 10.0 to 10.1 µs (0.31x). clang 20 kept the walk scalar with a null test after each step, also with a `__builtin_assume` of its own in `Iter::next` or a pointer-pair walk (54 µs); the runs' loops used `pmovsxdq` and `paddq`.

---

## Notes

[^layout]: Rust's `VecDeque` used a power-of-two capacity with head and tail indexes, one slot always empty, until Rust 1.67 rewrote it as a front index and a length over any capacity, wrapped by `wrap_index`, a compare and subtract (`library/alloc/src/collections/vec_deque/mod.rs` of rustc 1.97.1, `wrap_add`, line 243). That lets a `Vec` turn into a `VecDeque` without reallocating and makes `with_capacity` exact. In table A, the compare and subtract cost 37% on the queue and 21% on reads. Free-running counters (Linux's `kfifo`, the classic C ring) measured the same as a length, but a zero-initialized ring then needs a null test besides its full test, and every read of the length is a subtraction.

[^pow2]: Rounding up is what C ring buffers and the old `VecDeque` did. A program that wants a bounded queue calls `reserve(n)` once and gets one allocation; the most it wastes is just under half the block, for `n` one above a power of two.

[^growth]: After `resize`, the old capacity's elements are where they were. With a new capacity at least twice the old, the back run always fits past the old end, so the shorter run moves with one `memcpy` or `memmove`. A new block with two `memcpy` copies every element and touches fresh pages: glibc serves a block above its `mmap` threshold from new pages, while `realloc` of such a block moves it with `mremap`, without copying. Table A's second row shows the cost.

[^values]: In table A's C, the variants' growth functions took the ring's address, so the compiler kept the ring's fields in memory around every push. The Cove prototype, whose `grow` takes and returns values, ran the same queue in 0.71 ns against 0.97. The C ring of table B keeps the address-taking form, as C code is written, which is most of its 1.29x to 1.47x. This is the container rule the user made for `List`: the growth path is separate, and the container's address does not escape into it.

[^iteration-table]: Plan std-iteration-convention's table for new containers says that `as_slices()` gives `(Slice<T>, Slice<T>)`, and plan std-slices proposed the same. Plan std-const-element-access, which both depend on, makes an owner's plain accessor read-only, so `as_slices()` gives `Slice<const T>` and `as_slices_mut()` the writable pair. This plan follows the const rule and updates iteration.md's row.

[^rotate]: Only the third case needs a rotation: fewer slots are free than either run holds. Moving the back run next to the front run leaves the two side by side in the wrong order, and rotating them in place costs at most one swap per byte. A rotation by three reversals is shorter to write, but clang 20 kept its byte loop scalar; the block swap's loop compiled to 16-byte `movdqu` loads and stores. A rotation over `T` elements would be a generic, and so a copy in every module that uses `Deque`, for a path that rarely runs.

[^no-simd]: The new-module standard asks for target files where SIMD pays, and for evidence where it does not. The bulk copies are glibc's, chosen at run time; the reads are one load each, bound by memory and the index computation, at parity with the C ring (1.02x); and the queue and the pushes are scalar stores whose loop-carried state is the front index and the length. The one loop of the module's own, `rotate_bytes`'s swap, is vectorized by clang already. A bulk `extend` from a slice would be the place for wider copies, and it would call `memcpy` too.

[^contenders]: Rust's crates `ringbuf` and `circular-buffer` are not in cargo's cache, which allows offline builds only. `VecDeque` and libstdc++'s `std::deque` are what Rust and C++ programs reach for; `std::deque` keeps its elements in 512-byte blocks under a map of pointers, so its addresses are stable but each read goes through two pointers, which shows in its reads (1.91x). The C ring is the floor a C programmer writes by hand, compiled with the run's flags; its reads are std's instructions, and its pushes differ by the address its growth takes (note on growth by value).

[^name]: `Deque` is the name C++ (`std::deque`), Java (`ArrayDeque`), Python (`collections.deque`) and Rust (`VecDeque`) give a double-ended queue; ROADMAP.md calls it "a ring buffer", which is how it is stored. `Ring<T>` in `std::ring` was the alternative; question 1 of the report asks.

[^build-in-loop]: `bench/compare`'s maps are built once before their comparison, through `cxx_map_new` and its Rust twin, since building 10,000 entries per call would be a larger share. For the deque, building inside each loop keeps each contender at one function per work; the build costs every contender alike, under 1% of a sample.

[^heap-noise]: In table A, the counters' push rows took 0.81 ns in one round and 3.10 in the next, from the heap's state alone. Plan std-list-operations measures with kept capacity for this reason. The deque's push rows keep growth in on purpose, since growth is what "bulk push" measures; the queue and read rows allocate outside their timed work.

---

## Implementation Notes

- **Zig rows.** By the user's decision on Zig rows (2026-12-06), every deque work also has Zig 0.17.1's `std.Deque(i32)` over `c_allocator`, so `bench/compare/zig/compare.zig`, `foreign.h`'s declarations and `deques_alike` have five sides, and each work's rows are five per flag set: 16 rows in each, not 12.
- **Field and fill placement in `bench/compare`.** Step 5 put `deque_len` just before `result`; plan std-binary-heap has since added `heap_size` there, so `deque_len` follows it, in all four `Inputs`. Step 6 filled `indexes` after `fill_words();`; the line and column numbers have since been filled after it, so `indexes` is filled after them, still last, keeping every earlier input as it was.
- **The read-only accessors' contract.** `tests/project/test_std_element_access.sh`, which holds the check for every other container (as the heap plan found), now writes through `Deque`'s `at`, both runs of `as_slices()` and `iter().next()`. The file then has 22 errors, past clang's default limit of 20, after which clang stops reporting; the build passes `-ferror-limit=0`, so every line is checked.
- **Documents.** The plan placed `std::deque` after `std::pool` in each list; `std::heap` has landed after `std::pool` since, so `std::deque` follows `std::heap`. `docs/std/README.md`'s walk rule names `Deque`'s walk over its two runs, and `docs/rationale.md` gains a sentence each in Why and Cost, as the heap plan's did; the plan's Documentation Impact listed neither.
- **`element-access.md`** has no table: its pairs are prose under Plan choices, so the `Deque` pairs are a paragraph there.
- **`docs/performance.md`.** Step 11 called for pasting the run whole; by the user's decision on benchmark figures (2026-12-06), only the deque rows were added to both tables, with the intro, Contenders, Same answers and Limits naming them. The run was `make PROFILE=release bench-compare` with `run.py`'s benchmark step filtered to `deque_test` by a local edit, not committed, so every variant ran all 24 same-answer tests and only the deque benchmarks; the rows were measured at cbaea3ba with the comparison's files uncommitted, which became dcd4439d unchanged; the audit's folds rebuilt it as 8876e2e0, the commit `docs/performance.md` cites, whose `bench/compare` and `lib/std` match the measured tree but for `Iter`'s doc comment.
- **The parity target, random reads (Verification, item 4).** std was faster than `std::deque`, `VecDeque` and Zig's `Deque` in every row of both flag sets (ratios 1.13 to 3.35 in the release profile), and than the C ring on the queue and the pushes (1.20 to 1.46). Against the C ring's random reads it was level: 0.983 at default flags and 0.996 at `x86-64-v3`, within the spreads (the prototype measured 1.02), and 0.957 and 0.995 at `-O3`. Both loops are the same load, add and mask, so the plan's rule applies: the row is reported, and no code was added.
- **An `-O3` outlier.** At `x86-64-v3`, std's 100,000 `push_back`s took about 40,600 ns in the `-O3` build against about 31,000 in the release profile and with clang 22; std stayed ahead of every contender there (1.11 to 2.33). It was not investigated further.
- **Audit round 1, when addresses and walks stay valid.** `Iter`'s doc comment, which hover shows, said a walk is valid while the deque neither grows nor is freed, and `docs/std/deque.md` said until it grows or is changed at the end an address points into, with a walk not outliving a push or a pop; both missed `make_contiguous` and `clear`, and the last contradicted the shared walk rule. Invariant: an address from `at`, the runs or a walk is valid until the deque is changed or freed, as `as_slices`' own comment and `Heap`'s say; the shared rule (a walk is valid as long as its container's addresses are) then holds as written. The comment and the bullet now state that one rule.
- **Audit round 1, the methods table** gains `it.next()`'s row, as `docs/std/map.md` has its walk's, and the element-access test's failure message names line 43, the line it checks.
