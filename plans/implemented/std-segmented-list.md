---
depends-on: [std-iteration-convention, std-const-element-access]
---

# Segmented List — Implementation Plan

## Overview

`std::list` ([lib/std/list.cove](lib/std/list.cove)) gets `SegmentedList<T>`, a list whose elements never move. It keeps its elements in *shelves*: separately allocated blocks that double in size, as Zig's `std.SegmentedList` does. Growing adds a shelf and copies nothing, so the address `push` returns stays valid until that element is popped or the list is cleared or freed. That makes it the storage for objects that other structures point to, and for lists in an `Arena`, where a `List` that is not the arena's latest allocation copies itself on each growth and leaves the old block behind. `List` stays the default. This is the "Storage with stable addresses" item of ROADMAP.md, Completing tier 1 ([ROADMAP.md:60](ROADMAP.md#L60)).

The list has `push` (returning the new element's address), `pop`, `at` and `at_mut`, `len`, `capacity`, `clear`, `free`, and `iter()` / `iter_mut()`, which return a walk by the rules of plan std-iteration-convention. `bench/compare` gains five works against C++'s `std::deque`, Rust's `Vec` and std's own `List`. There are no target files: the container does no data-parallel work of its own, and the user's loop over a walk vectorizes as a loop over a `List` does (Addendum: Measurements).

**Budget (hard): at most 230 inserted lines in `lib/std/`, at most 140 of them code** (lines that are not blank and not only a comment, brace-only lines included), by the formulas in Verification. A Cove prototype of the whole container, as a module of a scratch project, came to 212 lines, 133 of them code, and passed the tests of Expected Behaviour that it covered in debug and `--release`. Tests (`tests/std/`, about 300 lines), `bench/compare/` (about 260 lines) and the documents are outside the budget. There is no compiler change.

---

## Decisions Made by the User (2026-12-06)

The user answered this plan's questions on 2026-12-06 ("go with the recommendations"); where a section below still asks, this section decides.

- `plf::hive` is not vendored as a contender: it is an unordered container with gaps, closer to `Pool` than to an indexable list.
- Zig 0.17.1's standard library has no `SegmentedList`, so this plan adds no Zig row.
- The internal helpers follow plan std-internal-names' rule if that plan lands first.
- **Benchmark figures:** each plan adds only its own rows to `docs/performance.md` and checks the figures it quotes against them; one full refresh of `docs/performance.md` runs at the end of the implementation stack, so no plan pastes a whole run.
- **Zig rows:** plan bench-compare-zig lands first; a plan that adds a `bench/compare` work also adds the Zig row where Zig's standard library has a counterpart, the fastest one by that plan's rule.

## Decisions Made by the User

Not open:

1. This item gets a plan (2026-12-06, ROADMAP.md "Completing tier 1", New modules), chosen after a discussion of a segmented list against `List`: stable addresses and arena use (no copy-and-free on growth) against contiguity.
2. The standing rule for new std modules, verbatim: "When doing new modules. We should always take a look at what's the fastest possible strategy out there, and try to hit parity or better. We compare performance against common implementations like we did when working on the simd pass. Modules should have a standard implementation as well as performance enhanced with (for example) simd instructions through arch specific files."
3. std's goal is maximum performance, paying only for what you opt into; earlier std choices are not fixed, and performant results decide. 64-bit targets only.
4. Naming: CamelCase types, snake_case otherwise, UPPERCASE constants.
5. Containers: private fields; a null `const Allocator *` means the heap; growth returns `Error`, and `OUT_OF_MEMORY` leaves the container unchanged; `pop` returns `(T, bool)`; a std module passes on the types its API returns ([.agents/ssot/containers.md](.agents/ssot/containers.md), [.agents/ssot/memory.md](.agents/ssot/memory.md)).

Everything else below is a plan choice, open to change.

---

## Architecture Decisions

### `SegmentedList<T>` lives in `std::list`, beside `List` and `SmallList`

The new type goes at the end of [lib/std/list.cove](lib/std/list.cove), after `SmallList`'s impl, and is imported as `import std::list { SegmentedList };`. The precedent is `SmallList<T, C>` ([lib/std/list.cove:154](lib/std/list.cove#L154)): a second list with a different storage rule shares the module, its `Error` and its export line. Its growth follows `grow` ([lib/std/list.cove:36](lib/std/list.cove#L36)): an exported, never-inlined function that takes and returns values.[^module]

### Shelves double from a first shelf of one cache line, and an index finds its shelf by counting leading zeros

Shelf `k` holds `2^(b + k)` elements, where `2^b` is the first shelf's size: 64 bytes' worth of elements, rounded down to a power of two, at least one. The first `k` shelves hold `2^b · (2^k − 1)` elements in all.

To find element `i`, add `2^b`, take `t = floor(log2(j))` from the count of leading zeros, and read shelf `t − b` at offset `j − 2^t`. For `int` (`b = 4`):

| `i` | `j = i + 16` | `t` | shelf `t − 4` | offset `j − 2^t` |
| --- | --- | --- | --- | --- |
| 0 | 16 | 4 | 0 | 0 |
| 15 | 31 | 4 | 0 | 15 |
| 16 | 32 | 5 | 1 | 0 |
| 47 | 63 | 5 | 1 | 31 |
| 48 | 64 | 6 | 2 | 0 |
| 999,999 | 1,000,015 | 19 | 15 | 475,727 |

| Element | `sizeof` | first shelf | `b` | capacity after 1, 2, 3 shelves |
| --- | --- | --- | --- | --- |
| `char` | 1 | 64 | 6 | 64, 192, 448 |
| `int` | 4 | 16 | 4 | 16, 48, 112 |
| `uint64_t` | 8 | 8 | 3 | 8, 24, 56 |
| a 24-byte struct | 24 | 2 | 1 | 2, 6, 14 |
| a 64- or 100-byte struct | 64, 100 | 1 | 0 | 1, 3, 7 |

This is Zig's `SegmentedList` with no preallocated segment. `at` costs an add, a count of leading zeros, a load from the shelf table, a subtract and the element's load: about 2.2 times `List::at` on a million `uint32_t`s read at random, and below `std::deque`'s `operator[]` (Addendum: Measurements).[^layout] The shelf table is a `List<void *>` of at most about 50 pointers, so it stays in cache.

### No elements inside the struct

Unlike Zig's `SegmentedList(T, prealloc_item_count)`, the list keeps no inline first segment. Elements inside the struct would move whenever the struct is copied or moved, which breaks the one promise the type exists for. `SmallList` already serves short lists that want inline storage.[^no-prealloc]

### Fields: a cursor for `push`, the length, and the shelf table, whose allocator is the list's

```cove
struct SegmentedList<T> {
    T *_next;                 // where push writes; equal to _end when push must find or add a shelf
    T *_end;                  // the end of _next's shelf
    size_t _len;              // the elements in use
    List<void *> _shelves;    // each shelf's address, first to last; its allocator is the list's
}
```

56 bytes on 64-bit targets. A zero-initialized list is empty and allocates from `mem::heap`. The allocator is `_shelves._alloc`, read directly, since the code is in the same file as `List`. `push`'s fast path compares `_next` with `_end`, stores, and increments `_next` and `_len`, with no count of leading zeros.[^cursor] The table holds `void *` rather than `T *`, so that a read-only walk can read it as `void *const *` and convert each shelf to `const T *`, which C allows without a cast.[^void-table]

### The slow paths take and return values

Adding a shelf is `add_shelf(data, len, cap, alloc, size, align)`, a never-inlined module function that takes the table's four fields as scalars and returns the grown `List<void *>` and an `Error`. Freeing is `free_shelves(shelves, size, align)`, never inlined, which takes the table by value. Neither ever sees the list's address, so the C compiler keeps a local list's fields in registers through a loop of pushes, as `grow` lets it do for `List` ([docs/rationale.md:1408](docs/rationale.md#L1408) measured 0.98 s against 0.32 s for the two forms). Passing the table as one 32-byte struct by value made the compiler keep `_next` and `_len` in memory and store both on every push, so `add_shelf` takes scalars.[^byval] Finding an element is `locate(shelves, i, size)`, an `inline` module function returning the element's address and its shelf's end as `void *`, so that the `const` method `at` does not call a `const` method that returns `T *`.

### `push` returns the element's address; `pop`, `clear` and `free` reset the cursor

- `push(x)` returns `(T *, Error)`: the address of the stored element, or null and the `Error`. When `_next == _end`, it adds a shelf only if `_len == capacity()`, then points the cursor at element `_len` with `locate`. So a push after `clear` or `pop` reuses the existing shelves.
- `pop()` decrements `_len`, points the cursor at element `_len` with `locate`, and returns the element there and `true`. The next `push` writes the same slot, so it gets the popped element's address back.
- `clear()` sets `_len` to 0 and the cursor to null, keeping the shelves.
- `free()` gives every shelf back, last first, then the table, and leaves the list empty, reusable and still on its allocator. A second `free` does nothing.

A failed `push` leaves the list as it was: `add_shelf` frees the new shelf when the table cannot grow, and returns the table unchanged.

### `iter()` and `iter_mut()` return a `SegmentedIter<E>`, which walks shelf by shelf

`SegmentedIter<E>` holds the current shelf's next element and end, the next shelf's table entry, the elements left after the current shelf, and the next shelf's size. `next()` returns the next element's address, or null after the last, as plan std-iteration-convention requires. `iter()` is `const` and instantiates it with `const T`, `iter_mut()` with `T`, as `map::Iter<E>` does. A walk is valid until the next `push`, `pop`, `clear` or `free`: a push that adds a shelf can move the table the walk reads. The addresses it returned stay valid as long as their elements.

`next()` states `__builtin_assume(shelf != nullptr)` on each shelf pointer it loads, not on the address it returns. With the assumption on the shelf, the C compiler drops the caller's null test and vectorizes the caller's loop: a sum over a million `uint32_t`s ran at `List`'s speed. With the assumption on the returned address, as plan std-iteration-convention writes it for its walks, the same loop stayed scalar at about half that speed. This placement is a stated divergence from that plan's form, with the same purpose.[^assume-shelf]

### No per-shelf access

The list has no `shelf(k)` or `as_slices()`. Since the walk already vectorizes, shelf slices measured no faster than the walk, and would add three methods.[^no-shelf-access]

### From an arena, nothing is copied except the small table

Each shelf is a new allocation. The table grows by `List::push`, so it is the only block that is ever resized: from 4 pointers, doubling, three times for a list of a billion `int`s (26 shelves). Two lists of 500,000 `uint32_t`s pushed alternately into one arena used 1.05 times their elements' bytes, where two `List`s used 2.1 times, and the 32-byte-element case ran 3.9 times faster (Addendum: Measurements). `free()` gives a block back to an arena only when it is the arena's latest allocation, as `List::free` does; `reset` or `release` frees the rest. The last shelf can be up to half unused, as a `List`'s block can; in an `Arena`, whose reservation is `MAP_NORESERVE`, untouched pages of it use no memory.

### No target files: the container does no work that SIMD speeds up

The container's own work is pointer arithmetic and one store or load per element. The work over the elements is the caller's loop, which the C compiler vectorizes over a walk as over a `List` (measured above). `at` built with `-march=x86-64-v3`, which turns the count of leading zeros into `lzcnt`, measured the same as at default flags. So the module has the portable implementation only, and its page says why.[^no-simd]

### A comparison in `bench/compare`, with `std::deque` as the parity target

Five works, each measured against its contenders by `harness::measure`:

| Work | Contenders | Parity target |
| --- | --- | --- |
| `SegmentedList push 1M u32` | `std::deque` (C++), `Vec` (Rust), `List` (std) | at or below `std::deque` |
| `SegmentedList push 1M 32-byte` | the same | at or below `std::deque`, and below `Vec` and `List`, which copy on growth |
| `SegmentedList push 2x500K, arena` | `List` (std), two of each pushed alternately | at or below `List` |
| `SegmentedList at, 1M u32` | `std::deque` (C++), `Vec` (Rust), `List` (std) | at or below `std::deque` |
| `SegmentedList iter, 1M u32` | the same | at or below `std::deque` |

`std::deque` is the common segmented container in C, C++ and Rust's standard libraries. `Vec` and `List` are the contiguous, moving baselines: the segmented list is not expected to match them on `at`, and its page states the cost. `plf::hive` and the Rust crates `segvec` and `stable-vec` are not in the offline caches, so they are not contenders (question 1 of the report). A target the implementation misses is recorded in `## Implementation Notes` and reported; no code is added to chase it.

---

## Public API

```cove
// lib/std/list.cove — module std::list (export line unchanged: size_t, Error, and Slice after plan std-slices)
enum : size_t {
    MIN_CAPACITY = 4,
    FIRST_SHELF_BYTES = 64,    // new
};

inline unsigned first_shelf_bits(size_t size);
inline (void *, void *) locate(void *const *shelves, size_t i, size_t size);
[[gnu::noinline]] (List<void *>, Error) add_shelf(void **data, size_t len, size_t cap, const Allocator *alloc,
                                                size_t size, size_t align);
[[gnu::noinline]] void free_shelves(List<void *> shelves, size_t size, size_t align);

struct SegmentedList<T> {      // private fields, as above
    T *_next;
    T *_end;
    size_t _len;
    List<void *> _shelves;
}

struct SegmentedIter<E> {      // private fields; E is T or const T
    E *_next;
    E *_end;
    void *const *_shelf;
    size_t _left;
    size_t _size;
}

impl<E> SegmentedIter<E> {
    inline E *next();
}

impl<T> SegmentedList<T> {
    static Self make(const Allocator *alloc);
    size_t len() const;
    size_t capacity() const;
    const T *at(size_t i) const;             // debug assert(i < self._len)
    T *at_mut(size_t i);                     // debug assert(i < self._len)
    inline (T *, Error) push(T x);
    (T, bool) pop();
    void clear();
    void free();
    SegmentedIter<const T> iter() const;
    SegmentedIter<T> iter_mut();
}
```

`first_shelf_bits`, `locate`, `add_shelf` and `free_shelves` are exported because the generic methods' copies in the user's module call them, as they call `grow`. The page documents them as internal, as it does `grow`.

---

## Internal Structure

The bodies the prototype settled. Every other method is one to five lines and follows `List`'s counterpart.

```cove
/** log2 of the number of elements of `size` bytes in a SegmentedList's first shelf; a constant for a constant size. */
inline unsigned first_shelf_bits(size_t size) {
    return size >= FIRST_SHELF_BYTES ? 0 : 63 - (unsigned)__builtin_clzll(FIRST_SHELF_BYTES / size);
}

inline (void *, void *) locate(void *const *shelves, size_t i, size_t size) {
    unsigned b = first_shelf_bits(size);
    size_t j = i + ((size_t)1 << b);                  // shelf k starts at element 2^(b + k) - 2^b
    unsigned t = 63 - (unsigned)__builtin_clzll(j);    // b + k; j >= 1, so the count is defined
    char *shelf = shelves[t - b];

    return shelf + (j - ((size_t)1 << t)) * size, shelf + ((size_t)1 << t) * size;    // shelf k holds 2^t elements
}

[[gnu::noinline]] (List<void *>, Error) add_shelf(void **data, size_t len, size_t cap, const Allocator *alloc,
                                                size_t size, size_t align) {
    List<void *> shelves = { data, len, cap, alloc };
    unsigned t = first_shelf_bits(size) + (unsigned)len;

    // t >= 63 first, so the shift below stays defined; then the shelf's bytes must fit in ptrdiff_t, as grow's do.
    if (t >= 63 || ((size_t)1 << t) > PTRDIFF_MAX / size) {
        return shelves, (Error){ error::OUT_OF_MEMORY, error::STD };
    }

    const Allocator *from = alloc ?? &mem::heap;
    size_t bytes = ((size_t)1 << t) * size;
    void *shelf, Error e = from.allocate(bytes, align);

    if (e.failed()) {
        return shelves, e;
    }

    e = shelves.push(shelf);

    if (e.failed()) {
        from.free(shelf, bytes, align);    // the list stays as it was
    }

    return shelves, e;
}
```

```cove
    inline (T *, Error) push(T x) {
        if (self._next == self._end) {
            if (self._len == self.capacity()) {
                List<void *> shelves, Error e = add_shelf(self._shelves._data, self._shelves._len, self._shelves._cap,
                                                          self._shelves._alloc, sizeof(T), alignof(T));

                if (e.failed()) {
                    return nullptr, e;
                }

                self._shelves = shelves;
            }

            self._next, self._end = locate(self._shelves._data, self._len, sizeof(T));
        }

        T *p = self._next;
        self._next++;
        self._len++;
        *p = x;

        return p, (Error){};
    }
```

```cove
impl<E> SegmentedIter<E> {
    /** The next element's address, or null after the last. */
    inline E *next() {
        if (self._next == self._end) {
            if (self._left == 0) {
                return nullptr;
            }

            E *shelf = *self._shelf;
            __builtin_assume(shelf != nullptr);    // so the C compiler drops the caller's null test from its loop
            size_t n = self._size < self._left ? self._size : self._left;
            self._next = shelf;
            self._end = shelf + n;
            self._shelf++;
            self._left -= n;
            self._size *= 2;
        }

        E *p = self._next;
        self._next++;

        return p;
    }
}
```

- `capacity()` is `(first << self._shelves._len) - first` with `first = (size_t)1 << first_shelf_bits(sizeof(T))`.
- `at(i)` asserts, then `const T *p, _ = locate(self._shelves._data, i, sizeof(T)); return p;`. `at_mut` is the same with `T *p`.
- `pop()`: when `_len` is 0, returns a zero-initialized `T` and `false`, as `List::pop` ([lib/std/list.cove:123](lib/std/list.cove#L123)). Otherwise `self._len--;`, then `self._next, self._end = locate(self._shelves._data, self._len, sizeof(T));`, then `return *self._next, true;`.
- `free()` is `free_shelves(self._shelves, sizeof(T), alignof(T));`, then `self._shelves = List<void *>::make(self._shelves._alloc);` and `self.clear();`. `free_shelves` loops `k` from `shelves._len` down to 1, freeing `shelves._data[k - 1]` with `((size_t)1 << (b + k - 1)) * size` bytes and `align`, then calls `shelves.free()`.
- `iter()` returns `(SegmentedIter<const T>){ ._shelf = self._shelves._data, ._left = self._len, ._size = (size_t)1 << first_shelf_bits(sizeof(T)) }`; `iter_mut()` the same with `T`. `_next` and `_end` start null, so the first `next()` loads shelf 0.

---

## Ordered Implementation Steps

1. **Check the base.** Plans std-slices, std-const-element-access and std-iteration-convention are merged: `grep -n 'iter_mut' lib/std/list.cove lib/std/map.cove` finds matches, and `.agents/ssot/iteration.md` exists. If std-internal-names has merged and gives exported internal helpers a naming rule, apply it to `first_shelf_bits`, `locate`, `add_shelf` and `free_shelves` throughout this plan.

2. **`lib/std/list.cove`, the header comment** (lines 5–7): name the third container. "std::list: List<T>, a growable array, SmallList<T, C>, which keeps up to sizeof(C) elements inline before it moves them to an allocator's block, and SegmentedList<T>, whose elements never move; see …". Add that `SegmentedList` grows through `add_shelf`, which takes and returns values.

3. **`lib/std/list.cove`, the enum** (line 17): add `FIRST_SHELF_BYTES = 64` after `MIN_CAPACITY`, with a doc comment: the first shelf's size in bytes, rounded down to a power-of-two number of elements and at least one; one 64-byte cache line, so a short list of small elements takes one line and an element of 64 bytes or more starts at one per shelf; since the shelves double, it changes only how many shelves there are.

4. **`lib/std/list.cove`, after `SmallList`'s impl** (end of file): add, in this order, `first_shelf_bits`, `locate`, `add_shelf`, `free_shelves`, `struct SegmentedList<T>`, `struct SegmentedIter<E>`, `impl<E> SegmentedIter<E>` and `impl<T> SegmentedList<T>`, as in Public API and Internal Structure. Every declaration and field gets a doc comment in `List`'s style (fields with a trailing `//` comment). The struct's doc comment says: elements never move; shelf `k` holds `2^(b + k)` elements, `b` being `first_shelf_bits(sizeof(T))`; zero-initialized means empty on `mem::heap`; one owner, since a copy shares its shelves and its cursor. `push`'s doc comment says the address stays valid until the element is popped or the list is cleared or freed. `iter()`'s says the walk is valid until the next `push`, `pop`, `clear` or `free`. Check: `cove test` in `tests/std` still passes; `grep -c 'SegmentedList' lib/std/list.cove` is above 5.

5. **`tests/std/source/segmented_list_test.cove`** (new): the tests of Expected Behaviour, with the license header and a header comment like `list_test.cove`'s ([tests/std/source/list_test.cove:5](tests/std/source/list_test.cove#L5)). Copy `list_test.cove`'s counting allocator ([tests/std/source/list_test.cove:29](tests/std/source/list_test.cove#L29) to line 79) and extend its `Counter` with `bytes` (allocated minus freed) and `allowed` (allocations left before it fails; a negative value means no limit). Check: `cove test` in `tests/std` passes in debug, `--release` and `--release --cflag -UNDEBUG`.

6. **`bench/compare/source/foreign.h`**: add to `Inputs`, before the case fields, `const uint32_t *indices;` (index_count random indices below element_count), `size_t index_count;` (a power of two) and `size_t element_count;`, and among the case fields `void *sequence;` (the contender's deque or `Vec`, built before an `at` or `iter` comparison). Declare `cxx_deque_push`, `cxx_deque_push_objects`, `cxx_deque_at`, `cxx_deque_iter`, `cxx_deque_new`, `cxx_deque_free`, `rust_vec_push`, `rust_vec_push_objects`, `rust_vec_at`, `rust_vec_iter`, `rust_vec_new` and `rust_vec_free`, shaped as the map's (`Loop`, `void *(*)(const Inputs *)`, `void (*)(void *)`). Also declare `typedef struct Object { uint64_t a, b, c, d; } Object;`, the 32-byte element.

7. **`bench/compare/source/harness.cove`**: add `ELEMENT_COUNT = 1000000` (4 MB of `uint32_t`, larger than the L2 cache, so the reads measure a large list) and `INDEX_COUNT = 65536` (a power of two, so a loop indexes with `i & (index_count - 1)` rather than a division, in every language) to the enum, a static `uint32_t indices[INDEX_COUNT]` filled in `prepare()` with `(uint32_t)(next() % ELEMENT_COUNT)`, and the three fields in `inputs`.

8. **`bench/compare/cxx/compare.cpp`**: `#include <deque>` and the six functions. Element `i` is `(uint32_t)i` or `Object{ i, i, i, i }`. A push loop builds a new `std::deque` of `element_count` elements `n` times and sets `in->result` to element `element_count / 2` (its `d` for objects). `cxx_deque_new` builds the `uint32_t` deque. `cxx_deque_at` sums `d[in->indices[i & (in->index_count - 1)]]` for `i < n` into `in->result`. `cxx_deque_iter` sums the deque with a range `for` `n` times and stores the last sum.

9. **`bench/compare/rust/src/lib.rs`**: the six Rust functions, the same work with `Vec<u32>` and a `#[repr(C)] struct Object { a: u64, b: u64, c: u64, d: u64 }`, indexing with `v[i]` (checked, Rust's idiom) and walking with `v.iter()`. Add the four new fields to Rust's `Inputs` in `foreign.h`'s order.

10. **`bench/compare/source/segmented_test.cove`** (new): std's loops (`SegmentedList` push of `uint32_t` and of `Object`; `List` push of both; two `SegmentedList`s and two `List`s of `element_count / 2` each pushed alternately into one `Arena` of 64 MiB, reset to a mark each iteration, with the result the sum of both lengths; `at` and `iter` over a `SegmentedList<uint32_t>` and over a `List<uint32_t>` filled once), the five `[[bench]]` functions of the parity table, and one `[[test]]` per work that every loop of it gives the same `in.result`. Follow [bench/compare/source/map_test.cove](bench/compare/source/map_test.cove) for building and freeing a contender's container around its comparison. Check: `cove test` in `bench/compare` passes.

11. **Run `make bench-compare`** once the stack is merged and paste its output into `docs/performance.md` (Documentation Impact). Compare each work with the parity table; record any miss in `## Implementation Notes`.

12. **Documents and decision files** (Documentation Impact).

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `lib/std/list.cove` |
| Create | `tests/std/source/segmented_list_test.cove` |
| Modify | `bench/compare/source/foreign.h` |
| Modify | `bench/compare/source/harness.cove` |
| Modify | `bench/compare/cxx/compare.cpp` |
| Modify | `bench/compare/rust/src/lib.rs` |
| Create | `bench/compare/source/segmented_test.cove` |
| Modify | `docs/std/list.md` |
| Modify | `docs/std/README.md` |
| Modify | `docs/tour.md` |
| Modify | `docs/from-c.md` |
| Modify | `docs/rationale.md` |
| Modify | `docs/performance.md` |
| Modify | `ROADMAP.md` |
| Modify | `.agents/ssot/containers.md` |
| Modify | `.agents/ssot/iteration.md` |
| Modify | `.agents/ssot/README.md` |

---

## Expected Behaviour

All are unit tests in `tests/std/source/segmented_list_test.cove` unless marked otherwise.

- **Addresses never move.** Push 0 to 999 into a `SegmentedList<int>`, keeping each returned address. Push 100,000 more. Each kept address still equals `at(i)` and holds `i`.
- **Capacity by element size.** After one push: `char` 64, `int` 16, `uint64_t` 8, a 24-byte struct 2, a 100-byte struct 1. An `int` list's capacity is 16 after 16 pushes, 48 after the 17th, 112 after the 49th. A 100-byte struct list's capacity is 1, 3, 7 after 1, 2 and 4 pushes.
- **Shelf boundaries.** For every `n` from 0 to 49, a list of `n` ints `0..n-1` gives `*at(i) == i` for each `i`, and `iter()` returns exactly `n` addresses, in order, equal to `at(0)` … `at(n - 1)`, then null.
- **Walks.** `iter()` on a zero-initialized list returns null first. Writing through `iter_mut()`'s addresses is seen by `at`.
- **Pop.** `pop()` on an empty list returns 0 and `false`. After pushing 0 to 16, `pop()` returns 16 and `true`, then 15 and `true`; `push(99)` then returns the address that `at(15)` had and `len()` is 16. Popping to 0 and pushing again returns `at(0)`'s old address.
- **Clear.** After 100 pushes, `clear()` gives `len()` 0, keeps `capacity()` 112, and the next `push` returns the old `at(0)`.
- **Free.** With the counting allocator, 1,000 pushes then `free()` leave `blocks` 0 and `bytes` 0, so every block went back with the size it was allocated with. `len()` and `capacity()` are 0. A second `free()` changes nothing. The list is reusable: a push after it succeeds on the same allocator.
- **Failure leaves the list unchanged.** With `allowed` 0, `push(1)` on an empty list returns null and `OUT_OF_MEMORY`, with `len()` 0, `capacity()` 0 and `blocks` 0. With `allowed` 1 (the shelf succeeds, the table's block fails), the same, and `blocks` 0: the shelf was freed. With 16 ints pushed and then `allowed` 0, the 17th push fails, `len()` stays 16 and `*at(15)` is 15.
- **`add_shelf` refuses impossible shelves without allocating.** `list::add_shelf(nullptr, 61, 0, &counted, 4, 4)` (shelf exponent 4 + 61 = 65) and `list::add_shelf(nullptr, 0, 0, &counted, (size_t)1 << 63, 1)` return `OUT_OF_MEMORY`, with `blocks` 0 and the returned table's length unchanged.
- **Arena.** In one `Arena`, push 100,000 ints into each of two lists alternately. The first element's address is unchanged at the end, and the arena's used bytes are at most `2 * 131056 * 4 + 1024` (each list's capacity is 131,056; the tables need under 1 KiB). Two `List<int>`s pushed the same way use more than 1.5 times that.
- **Alignment.** A list of `struct Line { alignas(64) char bytes[64]; }` gives addresses that are multiples of 64 for the first 100 elements, on `mem::heap`.
- **Debug check.** In a debug build, `at(1)` on a one-element list aborts with `i < self._len` (`test::expect_abort`, as `at_checks_its_index` in `list_test.cove`). The release run calls it only where the slot exists, so it reads nothing outside the shelves.
- **Comparison (`bench/compare`, manual).** Each work's same-answer test passes, and `make bench-compare` prints the five works with their contenders in both flag sets' tables.

---

## Verification

- `cove test` in `tests/std` passes in debug, `--release` and `--release --cflag -UNDEBUG`.
- `make test`, run the way the project runs it (through the memory guard), passes. It runs `tests/std` under UBSan and under QEMU for AArch64 and RISC-V 64, compiles `docs/std/list.md`'s example, and runs `tests/project/test_vscode.sh`, which requires a doc comment on every new declaration and field.
- Size: `git diff main -- lib/std | grep '^+' | grep -v '^+++' | grep -vE '^\+\s*$' | grep -vE '^\+\s*(//|/\*\*|\*)' | wc -l` prints at most 140, and the same without the last two filters at most 230.
- `cove test` in `bench/compare` passes, and `make bench-compare` prints the five works.
- `make docs` builds with `--strict`.

---

## Documentation Impact

- **`docs/std/list.md`:** the intro (line 5) names `SegmentedList<T>`, whose elements never move. Add a section `## SegmentedList` after the last bullet. It holds:
    - a paragraph: what it is, when to use it (objects other structures point to, lists in an arena) and when `List` is better (contiguous data, `data()`, the fastest `at`);
    - a whole-file example, `// segmented.cove`: an arena-backed `SegmentedList<Node>` of graph nodes whose `next` fields point at each other through the addresses `push` returned, walked with `iter()`, with its output under "It prints:";
    - the names table rows for `SegmentedList<T>` (56 bytes on 64-bit targets, private fields, zero-initialized is empty), `SegmentedIter<E>` and `FIRST_SHELF_BYTES`;
    - a functions table for `first_shelf_bits`, `locate`, `add_shelf` and `free_shelves`, marked internal as `grow` is;
    - a methods table with each method's cost: `push`, a compare, a store and two increments, plus `locate` and on a new shelf `add_shelf`; `at`, a count of leading zeros, a table load and the element's load; `pop`, `locate`; `iter`'s `next`, a compare per element and a few stores per shelf;
    - bullets: the address rule; failure leaves the list unchanged, including above `PTRDIFF_MAX` bytes per shelf; the walk's validity; from an arena nothing but the table is copied, and `free()` returns only the arena's latest block; the last shelf can be half unused; no target files, since the container does no work SIMD speeds up and the caller's loop over `iter()` vectorizes, with the measurement and its source (this plan, 2026-12-06, Ryzen 9 7900).
- **`docs/std/README.md`** (line 24): "containers: the growable array `List<T>`, `SmallList<T, C>` with inline capacity, and `SegmentedList<T>`, whose elements never move."
- **`docs/tour.md`** (line 476): add one sentence: "`SegmentedList<T>` never moves its elements, so `push` returns an address you can keep."
- **`docs/from-c.md`** (after line 191): a row: "an array of pointers to separately `malloc`ed objects, so pointers to them stay valid | `SegmentedList<T>`, whose `push` returns the element's address, `import std::list;` | [The standard library](rationale.md#the-standard-library)".
- **`docs/rationale.md`**, the standard library's section: in **Why** (line 1408), after the `SmallList` sentence, one or two sentences: `SegmentedList` keeps elements in shelves that double, as Zig's `SegmentedList`, so growth copies nothing and addresses stay valid; an index finds its shelf with a count of leading zeros; with the arena and `at` figures from `docs/performance.md` once it is regenerated, cited as the other figures there are. In **Cost** (line 1410): "A `SegmentedList` is 56 bytes on 64-bit targets; `at` is a count of leading zeros, a load of the shelf's address and the element's load; growth allocates a shelf and copies nothing but the table of shelf pointers." In the **Not chosen** list (near line 1431): "An inline first segment for `SegmentedList`, as Zig's: elements inside the struct would move with it." and "Fixed-size chunks for `SegmentedList`, as `std::deque`'s: the table of chunks grows with the list and is copied as it grows."
- **`docs/performance.md`:** add "pushing to, indexing and walking a segmented list" to the first paragraph's list of works, and paste `make bench-compare`'s whole output in place of the Results section's tables and header, as the page says it is.
- **`ROADMAP.md`:** end the item at line 60 with "Done (`plans/implemented/std-segmented-list.md`): `SegmentedList<T>` in `std::list`." In the `std::list` row (line 37), add `SegmentedList<T>`, whose elements never move, to what `std::list` has.
- **`.agents/ssot/containers.md`:** extend the summary line with "`SegmentedList<T>`, whose elements never move". Add to Plan choices a paragraph from this plan (2026-12-06), not the user's and open to change: `SegmentedList` in `std::list`; doubling shelves from a first shelf of `FIRST_SHELF_BYTES` (64) rounded down to a power-of-two count, at least one; index to shelf by counting leading zeros; no inline segment; the cursor fields; the table a `List<void *>` holding the allocator; `add_shelf` taking scalars and `free_shelves` taking values, never inlined; `push` returning `(T *, Error)`; `pop` reusing the slot; no `reserve` and no per-shelf access; no target files.
- **`.agents/ssot/iteration.md`:** in the table's segmented list row, replace the note with "valid until the next `push`, `pop`, `clear` or `free`; the addresses it gives stay valid as their elements do". Add to its plan choices: "`SegmentedIter`'s `next()` assumes each loaded shelf non-null rather than the returned address, which let the caller's loop vectorize (plan std-segmented-list)."
- **`.agents/ssot/README.md`:** in the Containers line, add "`SegmentedList<T>` with stable addresses".

---

## Potential Challenges

- **Sibling plans edit `list.cove` too** (std-slices, std-const-element-access, std-list-operations, std-iteration-convention). Mitigation: this plan only appends after `SmallList`'s impl and adds one enum line, so take the merged file as it is.
- **The walk's vectorization depends on the compiler.** clang 20 vectorized it in Cove's release build; a C model of the same walk with the same assumption compiled to a scalar loop at `std::deque`'s speed. Mitigation: the parity target is `std::deque`, which the scalar form meets; the page reports the measured speed, not a promise.
- **`push` on a local list was 1.0 to 2.0 times `List::push`'s time in runs of the prototype**, varying with the allocator's state between runs; through a pointer (a list in a struct) they were equal. Mitigation: `std::deque` is the target; report the measured figure.
- **`__builtin_clzll` on RISC-V 64 without Zbb** may become a call of libgcc's `__clzdi2`. Mitigation: the QEMU runs link libgcc already; speed there is not measured.

---

## Critical Files

- [lib/std/list.cove](lib/std/list.cove): `grow` (line 36), the precedent for the value-taking slow paths; `List` and `SmallList`, whose doc comments, field comments and `pop` the new type follows.
- [lib/std/mem/arena.cove](lib/std/mem/arena.cove): `arena_resize` and `arena_free` (lines 148–177), what an arena does with a resized or freed block.
- [tests/std/source/list_test.cove](tests/std/source/list_test.cove): the counting allocator and the test style.
- [bench/compare/source/map_test.cove](bench/compare/source/map_test.cove), [bench/compare/source/harness.cove](bench/compare/source/harness.cove), [bench/compare/source/foreign.h](bench/compare/source/foreign.h): building contenders' containers around a comparison, and the inputs.
- `plans/std-iteration-convention.md`: the walk convention and `.agents/ssot/iteration.md`.
- `plans/std-const-element-access.md`: `at` and `at_mut`.

---

## Non-Goals

- **`reserve`.** Shelves are allocated as the list fills; pre-allocating them saves no copying, which is the cost `List::reserve` avoids. Rolling back a partly failed `reserve` would need code that nothing else needs. It can be added when a use asks for it.
- **Per-shelf access (`shelf(k)`, `as_slices()`),** for the measured reason above.
- **Insertion and removal in the middle, `swap_remove`,** as `std-list-operations` gives `List`: they move elements, which this type exists not to do.
- **Freeing shelves on `pop` or `clear`.** The capacity stays, as `List`'s does.
- **A debugger view** in `editors/vscode/debugger/`: CLAUDE.md requires one only for the fields of `Str`, `String`, `List`, `SmallList` and `Error`; a `SegmentedList` shows its raw fields.
- **Contenders not in the offline caches:** `plf::hive`, `segvec`, `stable-vec` (question 1 of the report).

---

## Addendum: Measurements

All on an AMD Ryzen 9 7900 under WSL2 (Linux 6.18), pinned to one core, 2026-12-06. Single figures are medians of 15 to 31 runs. Runs in separate processes varied by up to 2 times on the push works, with the allocator's state; figures measured in one process with interleaved samples are marked.

**C model** (clang++ 20, `-O2`): Cove's `List` and the planned `SegmentedList` written in C++ as Cove would lower them, against libstdc++ 13's `std::vector` and `std::deque`, with a model of `std::mem::arena`'s allocator. ns per element or per read.

| Work | `List` | `SegmentedList` | fixed 512-byte chunks | `std::vector` | `std::deque` | Rust `Vec` (1.97, LTO) |
| --- | --- | --- | --- | --- | --- | --- |
| push 1M `uint32_t`, heap | 0.40 | 0.60 | 0.70 | 0.47 | 0.71 | 0.44 |
| push 1M 32-byte structs, heap | 12.98 | 1.09 | 2.67 | 16.49 | 6.78 | 12.37 |
| random read, 1M `uint32_t` | 0.55 | 1.18 | 0.90 | 0.57 | 1.58 | 0.61 |
| dependent random read, 1M | 11.37 | 13.18 | 15.72 | 11.21 | 15.73 | 11.25 |
| random read, 1,000 `uint32_t` | 0.17 | 0.59 | 0.30 | 0.16 | 1.24 | 0.17 |
| dependent random read, 1,000 | 1.22 | 2.55 | 2.26 | 1.24 | 2.18 | 0.99 |

The `SegmentedList` column is the cursor layout of this plan. A layout without the cursor, which found each push's slot by counting leading zeros, took 0.88 ns and 3.73 ns on the two push works.

**Arena** (C model): pushes into one arena, time per element and the arena's bytes used per byte of elements.

| Work | `List` | `SegmentedList` |
| --- | --- | --- |
| 1M `uint32_t`, one list alone | 0.43 ns, 1.05 | 0.59 ns, 1.05 |
| 2 × 500K `uint32_t`, alternately | 0.48 ns, 2.10 | 0.62 ns, 1.05 |
| 1M 32-byte structs, one list alone | 1.06 ns, 1.05 | 1.10 ns, 1.05 |
| 2 × 500K 32-byte structs, alternately | 3.57 ns, 2.10 | 0.91 ns, 1.05 |

A list alone grows in place, since `arena_resize` extends the arena's latest block; two lists make each other's growth copy. 1.05 is the luck of the count: 1M `uint32_t`s fill 1,048,560 slots of 16 shelves. Up to 2 is possible, as for `List`.

**Walks** (C, one process, samples interleaved), ns per element over `uint32_t`: the walk with the assumption on the returned address 0.32, with it on the loaded shelf 0.21 to 0.23, `std::deque`'s range `for` 0.21 to 0.22, at 1,000 and at 1M elements; the same with clang 22. Neither C walk vectorized.

**Cove prototype** (Cove's release build with clang 20, `cove test --bench`, `std::bench` interleaving the two variants):

| Work | `SegmentedList` | `List` |
| --- | --- | --- |
| push 1M `uint32_t` | 0.40 to 0.60 ms | 0.20 to 0.41 ms |
| push 1M 32-byte structs | 7.4 to 8.1 ms | 18.2 to 20.1 ms |
| 1M random `at` over 1M `uint32_t` | 1.29 to 1.46 ms | 0.61 to 0.62 ms |
| walk 1M `uint32_t` (`iter()` against an index loop over `data()`) | 0.070 to 0.072 ms | 0.069 to 0.105 ms |

With the assumption on the returned address, the walk took 0.216 ms against `List`'s 0.106 ms in the same run; the disassembly of the shelf-assumption walk shows SSE2 `paddq`. With `add_shelf` taking the table as one `List<void *>` by value, the push loop stored `_next` and `_len` to the stack on every element; with scalars it kept them in registers.

**`-march=x86-64-v3`** (C model): random reads over 1,000 elements 0.61 ns against 0.59 at default flags; over 1M, 1.37 against 1.18. `lzcnt` in place of `bsr` gained nothing measurable.

---

## Notes

[^module]: A module of its own (`std::segmented_list`) was considered. It would repeat `std::list`'s imports and export line and need its own page and `nav` entry, while the type is a list variant like `SmallList`, uses `List<void *>` for its table, and reads `List`'s fields directly when it lives in the same file.

[^layout]: Fixed-size chunks, as `std::deque` (512 bytes) and `plf::colony` use, index with a shift and a mask instead of a count of leading zeros, and read 1,000 elements at random in 0.30 ns against 0.59 in the C model. But their table grows with the list, one pointer per 512 bytes: 62 KB for a million `uint32_t`s. That table is a moving array, copied as it grows, which in an arena is the waste this type exists to avoid. At 1M elements it no longer stays in cache: a dependent random read took 15.72 ns against 13.18 for shelves. It also needs a new allocation per 512 bytes, so pushing 32-byte structs took 2.67 ns against 1.09. Shelves that double keep the table at a few dozen pointers and the allocations at one per doubling. Zig's `std.SegmentedList` uses the doubling layout, finding the shelf with `log2` of the index.

[^no-prealloc]: Elements in an inline segment live inside the list's struct, so their addresses change whenever the struct moves. A Cove struct is copied by assignment and by value passing, so an inline segment would make stability depend on where the list lives.

[^cursor]: In the C model, finding each push's slot by counting leading zeros took 0.88 ns per `uint32_t` push and 3.73 ns per 32-byte push; the cursor took 0.60 and 1.09. A layout that stores a biased base address and a limit, so that `push` changes only `_len` as `List::push` does, measured the same as the cursor through a pointer and needs an integer-to-pointer conversion, so it was not chosen.

[^void-table]: With a `T **` table, a read-only walk would have to read a `T *` object through a `const T *` lvalue. C allows the conversion from `T **` to `const T *const *` only with a cast, and with clang 20's type-based alias analysis of pointer types that access is not guaranteed. `void *` objects read as `void *` and converted to `const T *` need neither.

[^byval]: x86-64 passes a 32-byte struct in memory. In the prototype, passing `self._shelves` by value to the never-inlined function left the whole list in memory, and the loop of `push` stored `_next` and `_len` on every element. Passing the four fields as scalars removed both stores from the loop (Addendum: Measurements). `free_shelves` is called outside push loops, so it keeps the simpler by-value form.

[^assume-shelf]: Plan std-iteration-convention's walks put `__builtin_assume(p != nullptr)` on the returned address. For a walk whose inner step is `p = _next++`, that assumption reaches only the first element of each shelf after clang's loop rotation, and a null test stayed in the loop. Assuming the loaded shelf non-null makes every address derived from it non-null, which removed the test. Measured in Addendum: Measurements, in C and in Cove.

[^no-shelf-access]: A loop over shelf slices, with the inner loop over a pointer and a length, ran at `List`'s speed in the C model (0.097 ns per element against `List`'s 0.097 at default flags, 0.031 against 0.031 with `-march=x86-64-v3`). Once the walk vectorized in Cove's build, the walk matched that speed, so the slices added nothing measured.

[^no-simd]: The standing rule asks for target files where SIMD pays and for evidence where it does not. The container's operations each touch one element: `push` stores one, `at` loads one after scalar index arithmetic, `pop` loads one, and a walk hands out one address per step. There is no loop over elements inside the container for a vector instruction to replace. The loops over elements are the caller's, and the measurements show the C compiler vectorizing the caller's sum over a walk. The only instruction-set difference is `lzcnt` against `bsr` in `at`, which measured no faster.


---

## Implementation Notes

- **Size.** `lib/std/` gains 225 inserted lines, 138 of them code, by Verification's formulas (budget 230 and 140), and
  loses 4: the header comment's three lines and `MIN_CAPACITY`'s comment, shortened by "capacities" so that its
  trailing comment lines up with `FIRST_SHELF_BYTES`'s within 120 columns. Three doc comments (`free_shelves`, `pop`,
  `free`) were cut to one line each to fit the total.
- **Destructuring into fields.** Internal Structure's `self._next, self._end = locate(...)` is not Cove: a
  destructuring element is a type and a name ([multiple return values](../../.agents/ssot/multiple-return-values.md)).
  `push` and `pop` declare `T *next, T *end = locate(...)` and store both.
- **Names in `bench/compare`.** Plan std-ring-buffer landed first with `indexes`, `index_count` and `INDEX_COUNT`
  (4,096 indexes below 100,000) for the deque's reads, and its contenders are `cxx_deque_*`. So this plan's inputs are
  `element_indexes`, `element_index_count` and `element_count`, with `ELEMENT_COUNT` and `ELEMENT_INDEX_COUNT` in
  `harness.cove`, and its contenders `cxx_segmented_*` and `rust_segmented_*`, named after the work as the map's are;
  the case field is `sequence`, as planned.
- **No Zig row,** as the plan's user decisions say. The first implementation added `ArrayList (Zig)` rows to the four
  works with a Rust contender, by a run rule that asked for a Zig row on every new comparison; the stack's rule
  (`.agents/ssot/benchmarks.md`) asks for one only where Zig's standard library has a counterpart, and the user kept
  the plan's decision, so the rows, their loops in `compare.zig` and their declarations in `foreign.h` were removed.
  The other rows are as the run measured them, their loops unchanged.
- **Only this plan's rows** went into `docs/performance.md` (stack rule, 2026-12-06), not a pasted whole run as step
  11 and Documentation Impact say. The run: 2026-12-08, `bench/compare/run.py` with every `cove test` filtered to
  `segmented_test`, both flag sets and all four builds, at commit 01968f7d; removing the Zig rows folded that commit
  into 850c0583, whose loops are the run's but for the Zig ones, so the documents cite 850c0583.
- **Parity.** Met on every work in both flag sets (push against `std::deque` 1.45 to 1.75, 32-byte push below `Vec` and
  `List` at 1.9 to 2.7, arena 1.07 to 1.38 against `List`, walk 2 to 9.8 against `std::deque`), but `at` in the
  `x86-64-v3` set with clang 20: `std::deque` took 0.92 to 0.93 of its time (1.70 ns against 1.44 at default flags, the
  `std` column of the rows against `std::deque`; clang 22 1.34 ns, 1.12 times as fast as `std::deque`). The loop is
  scalar, `lzcnt` and two dependent loads per read; no code was added for it, and it is a known gap in
  `.agents/ssot/containers.md`. The plan's own C model saw the same direction (1.37 against 1.18).
- **Two levels per process.** The push of 1M `uint32_t` and the walk rows take one of two levels per benchmark process
  on both sides of a pair (0.20 or 0.41 ms; 70 or 105 µs), as the plan's Potential Challenges foresaw for pushes; the
  table's ratios of 0.6 to 0.67 and 2 against `List` and `Vec` there compare levels, which `docs/performance.md`'s
  Limits says.
- **Tests that name `list.cove`'s lines and types.** The header comment and the enum line move `List::at`'s assert
  from line 101 to 103 and `SmallList::at`'s from 347 to 349, so `tests/project/test_asserts.sh` and
  `test_std_list.sh` name the new lines; `add_shelf` and `free_shelves` make `List<void *>` an instance of `std::list`
  itself, so every program that imports it lists that type in its names file, and `test_debug_info.sh` counts four
  types.
- **Element access test.** `tests/project/test_std_element_access.sh` also writes through `SegmentedList`'s `at` and
  `iter()`, as plan std-ring-buffer added `Deque`.
- **Counting allocator.** `segmented_list_test.cove` has a counting allocator in `deque_test.cove`'s shape with `bytes`
  and `allowed` added, rather than a copy of `list_test.cove`'s, whose moving resize and size checks it does not need.
- **`iter()` and `iter_mut()`** are not `inline`, as Public API writes them; `SegmentedIter::next()` is.
- **Audit round 1.** Three BLOCKING findings. (1) `docs/build.md`, `docs/spec.md` and `docs/std/libc.md` quoted the
  failed `List::at` assert at `list.cove:101`; invariant: every document or test that quotes that assert names the
  line of `List::at`'s `assert` in `lib/std/list.cove`, now 103, read by those three pages, `test_asserts.sh` and
  `test_std_list.sh`, which now all say 103, and `docs/spec.md`'s generated C, which said 89 already before this plan
  (round 2). (2) The Zig `ArrayList` rows against the plan's user decision: put to the user, who kept the decision, so
  they were removed (No Zig row, above). (3) The containers file gave `plf::hive` a wrong reason; invariant: a
  decision file states a user decision with the user's reason, so it now says the user excluded it as an unordered
  container with gaps. Two advisory wordings were corrected with them, since each quoted something inexact: the `at`
  figure at default flags is the same column's 1.44 (it said the `-O3` column's 1.39), and the known gap no longer
  names a cause it says is unmeasured.
