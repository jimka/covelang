---
depends-on: [std-slices]
---

# List and SmallList operations — Implementation Plan

## Overview

`List<T>` and `SmallList<T, C>` in `std::list` ([lib/std/list.cove](lib/std/list.cove)) get the operations the compiler port needs: `insert(i, x)`, `remove(i)`, `swap_remove(i)`, `truncate(n)`, `resize(n, value)`, `extend(items)` and `last()`. One more method, `grow_for(n)`, holds the growth rule that `push`, `insert`, `extend` and `resize` share. This is the "`List` and `SmallList` operations" item of ROADMAP.md, Completing tier 1 ([ROADMAP.md:51](ROADMAP.md#L51)). It applies after plan `std-slices` (`plans/std-slices.md`), whose `Slice<T>` `extend` takes.

The change touches `lib/std/list.cove` only in `lib/`. It adds tests to `tests/std/source/list_test.cove`, two comparisons to `make bench-compare` (`bench/compare/`), and updates `docs/std/list.md`, the tour, From C to Cove, the rationale, `docs/performance.md`, the roadmap and the containers decision file. The fields of both structs stay as they are, so `editors/vscode/debugger/` does not change. There is no compiler change.

**Budget: at most 150 code lines and 262 inserted lines in all in `lib/std/list.cove`, with 5 lines removed** (code lines: neither blank nor comment, braces included). A prototype of every `lib/std/list.cove` change below, on top of a prototype of `std-slices`, came to 147 code lines and 257 inserted lines, 5 removed. It passed std's 197 tests and 4 tests of its own in debug, in `--release`, under UBSan and with `tests/run.sh`'s strict C flags. The benchmark files add about 180 lines of tooling outside the budget: `bench/compare/source/list_test.cove` about 95, `compare.cpp` about 35, `lib.rs` about 45, `foreign.h` about 6.

---

## Decisions Made by the User (2026-12-06)

The user answered this plan's questions on 2026-12-06 ("go with the recommendations"); where a section below still asks, this section decides.

- `-fno-plt` was measured by plan release-no-plt and not adopted: no row gained beyond noise. `-Wl,-z,now` becomes the default instead. The PLT question is closed.
- **Benchmark figures:** each plan adds only its own rows to `docs/performance.md` and checks the figures it quotes against them; one full refresh of `docs/performance.md` runs at the end of the implementation stack, so no plan pastes a whole run.
- **Zig rows:** plan bench-compare-zig lands first; a plan that adds a `bench/compare` work also adds the Zig row where Zig's standard library has a counterpart, the fastest one by that plan's rule.

## Decisions Made by the User

Made on 2026-12-06; not open.

1. These operations are planned before the compiler port (ROADMAP.md, "Completing tier 1").
2. The performance standard, verbatim: "When doing new modules. We should always take a look at what's the fastest possible strategy out there, and try to hit parity or better. We compare performance against common implementations like we did when working on the simd pass. Modules should have a standard implementation as well as performance enhanced with (for example) simd instructions through arch specific files." For this plan: insert, remove and extend are measured against C++'s `std::vector` and Rust's `Vec`, and the plan says where SIMD has no angle.
3. Earlier choices are not fixed: "Don't treat those as 'fixed'. As long as we have good and performant results for the operations, it's fine."
4. From plan `std-slices`, its convention for this plan: `extend` takes a `Slice<const T>`.

Everything else below is a plan choice, open to change.

---

## Architecture Decisions

### Each method follows `push` and `reserve`, in the same file, in both containers

Every new method sits beside `push` ([lib/std/list.cove:107](lib/std/list.cove#L107)) and has its shape: growth through a method that calls `reserve`, an `Error` and no change on failure, the debug `assert` of `at` ([lib/std/list.cove:83](lib/std/list.cove#L83)) for an index, and `memcpy`/`memmove` from `std::libc::string`, which the file already imports. `SmallList` gets the same methods written over `data()` and `capacity()`, with `(uint32_t)` casts where it stores its 32-bit length, as its `push` and `reserve` do ([lib/std/list.cove:188](lib/std/list.cove#L188)). No method is added before `List::at`, whose assert line spec 7.4's example quotes.[^at-line]

### One growth rule, `grow_for(n)`, for every method that adds elements

`grow_for(n)` makes room for `n` elements in all. When `n` exceeds the capacity, it calls `reserve` with the largest of `n`, twice the capacity and `MIN_CAPACITY`. `push`, `insert`, `extend` and `resize` all grow through it, so adding elements one or several at a time costs amortized constant time per element, as in C++ and Rust.[^growth] `push` keeps its results exactly:

| Container before | Call | `reserve` asks for | Why |
| --- | --- | --- | --- |
| empty `List` | `push`, so `grow_for(1)` | 4 | `MIN_CAPACITY` |
| `List` with 4 of 4 | `push`, so `grow_for(5)` | 8 | twice the capacity |
| `List` after `reserve(1)`, 1 of 1 | `push`, so `grow_for(2)` | 4 | `MIN_CAPACITY` |
| `List` with 4 of 4 | `extend` of 6, so `grow_for(10)` | 10 | `n` |
| `List` with 8 of 8 | `extend` of 2, so `grow_for(10)` | 16 | twice the capacity |
| `SmallList<int, Cap8>`, 8 inline | `insert`, so `grow_for(9)` | 16, on the heap | twice `capacity()` |
| `List` with capacity 8 | `resize(8, x)` | nothing | `n` fits |

`grow_for` is public and documented: a caller that adds batches of unknown total calls it, and `reserve(n)` stays exact.[^grow-for-public]

### Shifts are `memmove`, appends `memcpy`; there are no target files

`insert` moves the elements from `i` on up by one with one `memmove`, `remove` moves those after `i` down by one, and `extend` copies with one `memcpy`. This is what libstdc++'s `std::vector` and Rust's `Vec` do for elements that copy as bytes, and measured parity with both (Addendum: Measurements). SIMD has no angle here: glibc's `memmove` and `memcpy` already choose AVX2 or AVX-512 code at run time, the same code C++ and Rust call, and `resize`'s fill loop is vectorized by clang. So `std::list` gets no target files and no `portable` submodule.[^no-simd]

### `remove` and `swap_remove` return the element, are discardable, and assert the index

`[[discardable]] T remove(size_t i)` and `[[discardable]] T swap_remove(size_t i)` return the removed element. An index out of range is a precondition, checked by `assert(i < self._len)` in debug builds only, as `at(i)` checks. They are `[[discardable]]`, as `Map::remove` is ([lib/std/map.cove:304](lib/std/map.cove#L304)), so `v.remove(i);` is a statement. `insert` asserts `i <= self._len`; `i == len()` appends.[^remove-t]

### `truncate(n)` does nothing when `n` is `len()` or more

`truncate(n)` shortens the list to `n` elements and keeps its capacity. For `n >= len()` it changes nothing, with no assert, as Rust's `Vec::truncate`. A `SmallList` on the heap stays on the heap.

### `resize(n, value)` is one method for both directions

`Error resize(size_t n, T value)` shortens as `truncate` does when `n < len()`, and otherwise appends copies of `value` up to `n`, growing through `grow_for`. This is the form of C++'s `resize(n, value)` and Rust's `resize(n, value)`. There is no `resize` without a value: `resize(n, (T){})` says it.

### `extend` takes a `Slice<const T>`, which may be the list's own elements

`Error extend(Slice<const T> items)` appends `items.len` elements with one `memcpy`. `items` may lie within the list's own elements in use, as in `v.extend(v.as_slice().as_const())`. Before growing, `extend` records where `items` starts in the block, as a byte offset compared as integers, and after growing it points `items` at the same place in the new block. That work is on the growth path only; the path that fits is a compare, a `memcpy` and an add.[^own-elements] An empty slice copies nothing, since its `data` may be null and `memcpy` does not take null.

### `last()` returns the address of the last element, or null

`T *last()` returns `&data()[len() - 1]`, or null for an empty list, as `Map::get` returns null for an absent key ([lib/std/map.cove:254](lib/std/map.cove#L254)). It composes with `??` and `?.`. Its constness follows `data()`: `List::last` is `const`, `SmallList::last` is not. Plan std-const-element-access changes `last` together with `data()` and `at`.

### Both lists' fields stay as they are

No field changes, so the debugger scripts of `editors/vscode/debugger/`, which read the fields, need no change.

### `make bench-compare` gets two list comparisons

`bench/compare/source/list_test.cove` adds "insert and remove in the middle of 1,000 ints" and "extend by 8 ints up to 4,096", each against `std::vector` and `Vec`, with their loops in `bench/compare/cxx/compare.cpp` and `bench/compare/rust/src/lib.rs`. It follows `bench/compare/source/sort_test.cove`, one Cove file per work with a same-answer test. `docs/performance.md` is refreshed with a whole run, as commit f8978587 did.[^bench-compare]

---

## Public API

```cove
// lib/std/list.cove, after plan std-slices (export { size_t, Error, Slice };)
impl<T> List<T> {
    Error grow_for(size_t n);
    inline Error extend(Slice<const T> items);
    Error insert(size_t i, T x);                 // debug assert(i <= self._len)
    [[discardable]] T remove(size_t i);          // debug assert(i < self._len)
    [[discardable]] T swap_remove(size_t i);     // debug assert(i < self._len)
    T *last() const;
    void truncate(size_t n);
    Error resize(size_t n, T value);
}

impl<T, C> SmallList<T, C> {
    Error grow_for(size_t n);
    inline Error extend(Slice<const T> items);
    Error insert(size_t i, T x);
    [[discardable]] T remove(size_t i);
    [[discardable]] T swap_remove(size_t i);
    T *last();                                   // not const, as SmallList::data()
    void truncate(size_t n);
    Error resize(size_t n, T value);
}
```

`push` keeps its signature; only its growth line changes.

---

## Implementation

The prototype's code, as it passed the tests. Doc comments follow docs/std/README.md, Rules for every module.

### `List<T>`

Replace `push`'s doc comment and body ([lib/std/list.cove:107](lib/std/list.cove#L107) to 120 on main today) with `grow_for`, `push`, `extend` and `insert`:

```cove
    /**
     * Makes room for n elements in all as push does: when n exceeds the capacity, grows to the largest of n, twice the
     * capacity and MIN_CAPACITY; an Error and no change on failure.
     */
    Error grow_for(size_t n) {
        if (n <= self._cap) {
            return (Error){};
        }

        size_t want = n > 2 * self._cap ? n : 2 * self._cap;

        return self.reserve(want > MIN_CAPACITY ? want : MIN_CAPACITY);
    }

    /** Appends x, growing as grow_for does when full; an Error and no change on failure. */
    inline Error push(T x) {
        if (self._len == self._cap) {
            Error e = self.grow_for(self._len + 1);

            if (e.failed()) {
                return e;
            }
        }

        self._data[self._len++] = x;

        return (Error){};
    }

    /**
     * Appends the elements of `items`, growing as grow_for does when they do not fit; an Error and no change on
     * failure. `items` may be this list's own elements in use.
     */
    inline Error extend(Slice<const T> items) {
        if (items.len > self._cap - self._len) {
            // Where items starts in the block, a byte offset below len * sizeof(T) when it is the list's own.
            size_t own = (uintptr_t)items.data - (uintptr_t)self._data;
            Error e = self.grow_for(self._len + items.len);

            if (e.failed()) {
                return e;
            }

            if (own < self._len * sizeof(T)) {
                items.data = self._data + own / sizeof(T);
            }
        }

        if (items.len != 0) {    // an empty slice's data may be null, which memcpy does not take
            memcpy(self._data + self._len, items.data, items.len * sizeof(T));
            self._len += items.len;
        }

        return (Error){};
    }

    /**
     * Inserts x before element i, moving the elements from i on up by one, growing as grow_for does when full; an Error
     * and no change on failure. Only debug builds check that `i <= len()`.
     */
    Error insert(size_t i, T x) {
        assert(i <= self._len);    // debug builds only

        if (self._len == self._cap) {
            Error e = self.grow_for(self._len + 1);

            if (e.failed()) {
                return e;
            }
        }

        memmove(self._data + i + 1, self._data + i, (self._len - i) * sizeof(T));
        self._data[i] = x;
        self._len++;

        return (Error){};
    }
```

Between `pop` and `clear` ([lib/std/list.cove:135](lib/std/list.cove#L135) on main today), add:

```cove
    /**
     * Removes element i and returns it, moving the elements after it down by one. Only debug builds check that
     * `i < len()`.
     */
    [[discardable]] T remove(size_t i) {
        assert(i < self._len);    // debug builds only

        T x = self._data[i];
        self._len--;
        memmove(self._data + i, self._data + i + 1, (self._len - i) * sizeof(T));

        return x;
    }

    /**
     * Removes element i and returns it, moving the last element into its place. Only debug builds check that
     * `i < len()`.
     */
    [[discardable]] T swap_remove(size_t i) {
        assert(i < self._len);    // debug builds only

        T x = self._data[i];
        self._len--;
        self._data[i] = self._data[self._len];

        return x;
    }

    /** The address of the last element, or null when empty; valid until the list grows or is freed. */
    T *last() const { return self._len != 0 ? &self._data[self._len - 1] : nullptr; }

    /** Shortens the list to n elements, keeping its capacity; nothing changes when n is len() or more. */
    void truncate(size_t n) {
        if (n < self._len) {
            self._len = n;
        }
    }

    /**
     * Sets the length to n: shortens the list as truncate does, or appends copies of value, growing as grow_for does;
     * an Error and no change on failure.
     */
    Error resize(size_t n, T value) {
        if (n > self._len) {
            Error e = self.grow_for(n);

            if (e.failed()) {
                return e;
            }

            for (size_t i = self._len; i < n; i++) {
                self._data[i] = value;
            }
        }

        self._len = n;

        return (Error){};
    }
```

### `SmallList<T, C>`

The same methods in the same places (`push` at [lib/std/list.cove:209](lib/std/list.cove#L209) to 223 on main today, then before `clear` at line 238), with these differences, all in the code below: `capacity()` and `data()` in place of `_cap` and `_data`; `(size_t)self._len + 1` and `(uint32_t)` casts on stores to `_len`, which are safe because `grow_for` refuses more than `UINT32_MAX` elements through `reserve`; `extend` relocates `items` into `self._heap`, since a list that grew is on the heap; `last()` is not `const`.

```cove
    /**
     * Makes room for n elements in all as push does: when n exceeds the capacity, grows to the largest of n, twice the
     * capacity and MIN_CAPACITY; an Error and no change on failure, also for more than UINT32_MAX elements.
     */
    Error grow_for(size_t n) {
        size_t cap = self.capacity();

        if (n <= cap) {
            return (Error){};
        }

        size_t want = n > 2 * cap ? n : 2 * cap;

        return self.reserve(want > MIN_CAPACITY ? want : MIN_CAPACITY);
    }

    /** Appends x, growing as grow_for does when full; an Error and no change on failure. */
    inline Error push(T x) {
        if (self._len == self.capacity()) {
            Error e = self.grow_for((size_t)self._len + 1);

            if (e.failed()) {
                return e;
            }
        }

        self.data()[self._len++] = x;

        return (Error){};
    }

    /**
     * Appends the elements of `items`, growing as grow_for does when they do not fit; an Error and no change on
     * failure. `items` may be this list's own elements in use.
     */
    inline Error extend(Slice<const T> items) {
        if (items.len > self.capacity() - self._len) {
            // Where items starts in the elements, a byte offset below len * sizeof(T) when it is the list's own.
            size_t own = (uintptr_t)items.data - (uintptr_t)self.data();
            Error e = self.grow_for(self._len + items.len);

            if (e.failed()) {
                return e;
            }

            if (own < self._len * sizeof(T)) {
                items.data = self._heap + own / sizeof(T);
            }
        }

        if (items.len != 0) {    // an empty slice's data may be null, which memcpy does not take
            memcpy(self.data() + self._len, items.data, items.len * sizeof(T));
            self._len += (uint32_t)items.len;
        }

        return (Error){};
    }

    /**
     * Inserts x before element i, moving the elements from i on up by one, growing as grow_for does when full; an Error
     * and no change on failure. Only debug builds check that `i <= len()`.
     */
    Error insert(size_t i, T x) {
        assert(i <= self._len);    // debug builds only

        if (self._len == self.capacity()) {
            Error e = self.grow_for((size_t)self._len + 1);

            if (e.failed()) {
                return e;
            }
        }

        T *p = self.data();
        memmove(p + i + 1, p + i, (self._len - i) * sizeof(T));
        p[i] = x;
        self._len++;

        return (Error){};
    }
```

```cove
    /**
     * Removes element i and returns it, moving the elements after it down by one. Only debug builds check that
     * `i < len()`.
     */
    [[discardable]] T remove(size_t i) {
        assert(i < self._len);    // debug builds only

        T *p = self.data();
        T x = p[i];
        self._len--;
        memmove(p + i, p + i + 1, (self._len - i) * sizeof(T));

        return x;
    }

    /**
     * Removes element i and returns it, moving the last element into its place. Only debug builds check that
     * `i < len()`.
     */
    [[discardable]] T swap_remove(size_t i) {
        assert(i < self._len);    // debug builds only

        T *p = self.data();
        T x = p[i];
        self._len--;
        p[i] = p[self._len];

        return x;
    }

    /** The address of the last element, or null when empty; valid as data() is. */
    T *last() { return self._len != 0 ? &self.data()[self._len - 1] : nullptr; }

    /** Shortens the list to n elements, keeping its capacity; nothing changes when n is len() or more. */
    void truncate(size_t n) {
        if (n < self._len) {
            self._len = (uint32_t)n;
        }
    }

    /**
     * Sets the length to n: shortens the list as truncate does, or appends copies of value, growing as grow_for does;
     * an Error and no change on failure.
     */
    Error resize(size_t n, T value) {
        if (n > self._len) {
            Error e = self.grow_for(n);

            if (e.failed()) {
                return e;
            }

            T *p = self.data();

            for (size_t i = self._len; i < n; i++) {
                p[i] = value;
            }
        }

        self._len = (uint32_t)n;

        return (Error){};
    }
```

### The benchmark loops

`bench/compare/source/list_test.cove` (license header first, as `sort_test.cove`):

```cove
// List's insert and remove in the middle of 1,000 ints, and extend by 8 ints up to 4,096, against C++'s std::vector
// and Rust's Vec (docs/performance.md).
import harness;
import foreign;
import std::list { List, Slice };
import std::bench;
import std::test;
import std::types;

enum : size_t {
    SHIFTED_LEN = 1000,    // insert and remove move 500 ints each way, so the shift outweighs the call
    EXTENDED_LEN = 4096,   // extend's list: 16 KiB, which stays in L1 cache, so the calls and copies are timed
    CHUNK_LEN = 8,         // ints per extend: a short run, as a compiler appends a few items at a time
};
```

Then `std_insert_remove(Inputs *in, size_t n)`: a `List<int>` extended with the first `in.list_len` of `in.ints`; then `n` times, with `k = v.len() / 2`, `v.insert(k, (int)i)`, `bench::keep(v.data())`, `sum += (uint32_t)v.remove(k)`, `bench::keep(v.data())`; then `in.result = sum` and `v.free()`. A failed growth returns before `in.result` is written, so the same-answer test fails. `std_extend(Inputs *in, size_t n)`: one `List<int>` kept across iterations; each iteration `v.clear()`, then for `at` from 0 below `in.list_len` in steps of `in.chunk_len`, `v.extend((Slice<const int>){ in.ints + at, in.chunk_len })` and `bench::keep(v.data())`; after the loop, `in.result` is the sum of the list's elements, each as `uint32_t`, and the list is freed. Two benchmarks set `harness::inputs.list_len` and `chunk_len` and call `harness::measure` with `"list insert, remove 1000 ints"` and `"list extend 8 to 4096 ints"` against `"std::vector (C++)"` and `"Vec (Rust)"`. One test, `lists_alike`, sets each case's fields, runs std's loop with `n` 3 through `harness::run`, and checks that each contender's `in.result` equals std's, as `sorts_alike` does.

The C++ loops, in `compare.cpp` after `cxx_sort`:

```cpp
/** std::vector's insert at the middle of in->list_len of in->ints, then erase there, n times; the erased sum. */
extern "C" void cxx_list_insert_remove(Inputs *in, size_t n) {
    std::vector<int> v(in->ints, in->ints + in->list_len);
    uint64_t sum = 0;

    for (size_t i = 0; i < n; i++) {
        size_t k = v.size() / 2;
        v.insert(v.begin() + static_cast<ptrdiff_t>(k), static_cast<int>(i));
        keep(v.data());
        sum += static_cast<uint32_t>(v[k]);
        v.erase(v.begin() + static_cast<ptrdiff_t>(k));
        keep(v.data());
    }

    in->result = sum;
}
```

`cxx_list_extend` keeps one `std::vector<int>`, calls `v.clear()` each iteration and appends with `v.insert(v.end(), in->ints + at, in->ints + at + in->chunk_len)`; its result is the sum as std's. The Rust loops, `rust_list_insert_remove` and `rust_list_extend`, follow `rust_sort` ([bench/compare/rust/src/lib.rs:70](bench/compare/rust/src/lib.rs#L70)): `Vec::insert`, `Vec::remove` (whose result is summed) and `Vec::extend_from_slice`, reading `inp.list_len` and `inp.chunk_len` in every iteration.

---

## Ordered Implementation Steps

1. **Check the dependency.** `grep -n 'Slice<T> as_slice' lib/std/list.cove` must print two lines (plan std-slices is in). Stop otherwise.
2. **`lib/std/list.cove`, `List<T>`:** replace `push` with the `grow_for`, `push`, `extend` and `insert` block of Implementation, and add the `remove` … `resize` block between `pop` and `clear`. Check: `grep -c 'Error grow_for' lib/std/list.cove` gives 1.
3. **`lib/std/list.cove`, `SmallList<T, C>`:** the same with the `SmallList` blocks. Check: `grep -c 'Error grow_for' lib/std/list.cove` gives 2, `grep -c '\[\[discardable\]\]' lib/std/list.cove` gives 4, and `awk 'length > 120' lib/std/list.cove` prints only the existing `grow` line.
4. **Size check:** `git diff --numstat <base> -- lib/std/list.cove`, where `<base>` is the commit this branch started from (std-slices merged), shows at most 262 inserted and 5 removed lines, and the inserted lines that are neither blank nor comments are at most 150.
5. **Tests in `tests/std/source/list_test.cove`:** add `Slice` to the `import std::list { … }` line, then one `[[test]]` per group of Expected Behaviour rows: `insert_shifts_up_and_grows_as_push`, `remove_and_swap_remove_return_the_element`, `last_truncate_and_resize`, `extend_appends_a_slice_and_the_lists_own_elements`, `grow_for_grows_to_the_largest_of_three`, `a_small_list_edits_inline_and_on_the_heap`, `growing_edits_fail_without_change` (with the counted allocator, as [tests/std/source/list_test.cove:295](tests/std/source/list_test.cove#L295)), and `insert_checks_its_index`, `remove_checks_its_index`, `swap_remove_checks_its_index`. The three abort tests skip under `--release`, as [tests/std/source/pool_test.cove:216](tests/std/source/pool_test.cove#L216) does, since an index out of range there is undefined behaviour: `if (!test::debug_checks()) { test::skip("built without asserts"); }`, then `test::expect_abort("…")` and the call.
6. **Run std's tests** in `tests/std`: `cove test`, `cove test --release` and `cove test --release --cflag -UNDEBUG`. All pass; `--release` skips the three new abort tests besides the four it skips today.
7. **The benchmark** (`bench/compare/`):
    - `source/foreign.h`: two case fields after `void *map;` (line 40): `size_t list_len;    // list: the ints of the list a loop builds` and `size_t chunk_len;    // list: the ints each extend appends`; declarations of `cxx_list_insert_remove`, `cxx_list_extend`, `rust_list_insert_remove` and `rust_list_extend` beside the other loops.
    - `rust/src/lib.rs`: the same two fields at the same place of `Inputs` (after `map`, line 51), then the two Rust loops after `rust_sort`.
    - `cxx/compare.cpp`: the two C++ loops after `cxx_sort`.
    - `source/list_test.cove`: as Implementation describes.
    - Check: `make PROFILE=release bench-compare > /tmp/results.md` (wrapped in `flock` on the heavy lock) runs the same-answer tests, `inputs_have_one_layout` included, and prints rows `list insert, remove 1000 ints` and `list extend 8 to 4096 ints`.
8. **Documents**, as Documentation Impact lists them, the refreshed `docs/performance.md` included.
9. **Decision files**, as Documentation Impact lists them.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `lib/std/list.cove` |
| Modify | `tests/std/source/list_test.cove` |
| Create | `bench/compare/source/list_test.cove` |
| Modify | `bench/compare/source/foreign.h` |
| Modify | `bench/compare/cxx/compare.cpp` |
| Modify | `bench/compare/rust/src/lib.rs` |
| Modify | `docs/std/list.md` |
| Modify | `docs/performance.md` |
| Modify | `docs/tour.md` |
| Modify | `docs/from-c.md` |
| Modify | `docs/rationale.md` |
| Modify | `ROADMAP.md` |
| Modify | `.agents/ssot/containers.md` |
| Modify | `.agents/ssot/README.md` |
| Modify | `.agents/ssot/benchmarks.md` |
| Modify | the files that quote `docs/performance.md`'s figures (step 8; `grep -rln 'performance.md' docs ROADMAP.md .agents`) |

---

## Expected Behaviour

All rows can be checked by `cove test` in `tests/std` unless marked. `List<int> v` starts with 0, 1, 2, 3 pushed (capacity 4).

| Case | Result |
| --- | --- |
| `v.insert(0, 10)` | `Error` none; 10, 0, 1, 2, 3; capacity 8 (`grow_for(5)`) |
| then `v.insert(2, 20)`, `v.insert(v.len(), 30)` | 10, 0, 20, 1, 2, 3, 30; capacity 8 |
| then `v.remove(0)`, `v.remove(v.len() - 1)` | 10, then 30; 0, 20, 1, 2, 3 |
| then `v.swap_remove(0)` | 0; 3, 20, 1, 2 (the last moved to index 0) |
| then `*v.last()` | 2 |
| then `v.truncate(9)`; `v.truncate(1)` | length 4, unchanged; then 3 |
| then `v.resize(5, 7)` | 3, 7, 7, 7, 7 |
| then `v.resize(0, 7)` | length 0, capacity 8 kept, `v.last()` null |
| empty `List<int> e`: `e.insert(0, 5)` | 5; capacity 4 |
| empty list: `extend` of `(Slice<const int>){}` | `Error` none; `data()` still null |
| 0, 1, 2, 3 (capacity 4): `v.extend(v.as_slice().as_const())` | 0, 1, 2, 3, 0, 1, 2, 3; capacity 8 |
| then `v.extend(v.as_slice().slice(6, 8).as_const())` | ten elements ending 2, 3; capacity 16 (`grow_for(10)`, twice 8) |
| `List<int>` with 4 of 4: `extend` of a 6-element array | capacity 10 (`grow_for(10)`, `n`) |
| empty `List`: `grow_for(1)`; with capacity 8: `grow_for(8)`, `grow_for(20)` | capacity 4; 8, allocator not asked; 20 |
| `SmallList<int, Cap8>` with 8 inline: `insert(0, x)` | on the heap, capacity 16, x first |
| `SmallList<int, Cap4>`: push 1, 2, 3, then `insert(0, 0)` | 0, 1, 2, 3, still inline (capacity 4) |
| then `extend(s.as_slice().as_const())` | 0, 1, 2, 3, 0, 1, 2, 3; on the heap, capacity 8 |
| then `remove(1)`, `swap_remove(0)`, `*last()` | 1; 0; 2; elements 3, 2, 3, 0, 1, 2 |
| then `truncate(2)`, `resize(4, 9)` | 3, 2, 9, 9; still on the heap |
| counted allocator failing, `List` 10, 11, 12, 13 of 4: `insert(0, 9)`, `extend` of one int, `resize(5, 0)` | each `OUT_OF_MEMORY`; elements and capacity unchanged |
| the same list: `resize(2, 0)`, `truncate(1)` | succeed without asking the allocator |
| `v.grow_for(SIZE_MAX)` | `OUT_OF_MEMORY`, allocator not asked (`reserve`'s `PTRDIFF_MAX` test) |
| `SmallList`: `grow_for((size_t)UINT32_MAX + 1)` | `OUT_OF_MEMORY`, unchanged |
| debug build: `v.insert(v.len() + 1, 0)` | aborts with `i <= self._len` |
| debug build: `v.remove(v.len())`, `v.swap_remove(v.len())` | abort with `i < self._len` |
| `--release`: the three rows above | skipped: undefined, as `at` past the end |
| `v.remove(0);` as a statement | compiles: discardable (checked by the tests' own use) |
| `v.insert(0, 1);` as a statement | Cove's must-use error, as for `push` (existing compiler behaviour; not a new test) |
| `make bench-compare`: `lists_alike` | every contender's sum equals std's (manual: needs the comparison's toolchains) |

---

## Verification

1. **Size:** step 4.
2. **Tests:** step 6, then `make test` through the guard, as the user's guarded-test-runs rule says. It compiles `docs/std/list.md`'s new `// edits.cove` under the strict flags, runs std's tests under UBSan and with the wider instruction sets, checks the doc comment of every new method (`tests/project/test_vscode.sh`) and builds the website.
3. **Speed:** step 7's run. The four new rows must show std at parity with both contenders, within a few percent, on insert and remove. On extend, std must be at least level with `std::vector`; against `Vec`, expect std to take about 10% more time, which is the PLT call (Questions for the User, 1), and record it in `docs/performance.md`'s Limits if the run shows it.
4. **No field change:** `git diff main -- lib/std/list.cove | grep -E '^[-+]\s+(T \*_data|size_t _len|size_t _cap|uint32_t _len|uint32_t _cap|T _small|T \*_heap|const Allocator \*_alloc);'` prints nothing.

---

## Documentation Impact

- **`docs/std/list.md`** (as plan std-slices leaves it):
    - In the methods table, change the `v.push(x)` row's Does to "appends `x`; when full, `grow_for(len() + 1)`", and add rows after it:

        | Method | Does | Cost | Result |
        | --- | --- | --- | --- |
        | `v.grow_for(n)` | room for `n` elements in all; when it must grow, the largest of `n`, twice the capacity and `MIN_CAPACITY`; an `Error` and no change on failure | a compare with `capacity()` when it fits, else two selects and `reserve` | must use |
        | `v.extend(items)` | appends the elements of a [`Slice<const T>`](slice.md), which may be the container's own; grows as `grow_for`; an `Error` and no change on failure | a compare with the room, a `memcpy` of `items.len` elements and an add; when it does not fit, `grow_for` and a compare | must use |
        | `v.insert(i, x)` | inserts `x` before element `i`, so `i == len()` appends; a debug `assert(i <= len())`; grows as `push` | a compare, a `memmove` of the `len() - i` elements from `i`, a store and an increment; when full, `grow_for` | must use |
        | `v.remove(i)` | removes element `i` and returns it, the elements after it moved down; a debug `assert(i < len())` | a read, a decrement and a `memmove` of the `len() - i - 1` elements after `i` | discardable |
        | `v.swap_remove(i)` | removes element `i` and returns it, the last element moved into its place, so the order changes; a debug `assert(i < len())` | a read, a decrement and a copy of one element | discardable |
        | `v.last()` | the address of the last element, or null when empty | a test of the length and an add | must use |
        | `v.truncate(n)` | length `n` when `n < len()`, else nothing; capacity kept | a compare and a store | |
        | `v.resize(n, x)` | length `n`: shortens as `truncate`, or appends copies of `x`, growing as `grow_for`; an `Error` and no change on failure | a compare and a store; when longer, `grow_for` and a store per new element, which clang turns into vector stores | must use |

    - Rename the growth table's lead-in to "`reserve(n)` allocates exactly `n`; `push`, `insert`, `extend` and `resize` grow through `grow_for`:", and add the `extend` rows of the `grow_for` table in Architecture Decisions.
    - Bullets: the failure bullet names `grow_for`, `insert`, `extend` and `resize` with `reserve` and `push`; the `at(i)` bullet adds that `insert`, `remove` and `swap_remove` check their index the same way; the validity bullet adds `last()`; the const bullet adds `List`'s `last()` and says `SmallList`'s is not const; a new bullet: "`extend` takes a `Slice<const T>`: `v.extend(w.as_slice().as_const())` appends another list, `v.extend((Slice<const int>){ a, n })` an array. The slice may be the container's own elements in use: on growth `extend` finds it again in the new block."; a new bullet: "A `SmallList` that has moved to the heap stays there after `truncate`, `remove` or `clear`, until `free()`."
    - After the bullets, a second whole-file example, `// edits.cove`, which the prototype ran under the strict flags:

        ```cove
        // edits.cove
        import std::io;
        import std::list { List, Slice };

        /** Prints the elements of `v` on one line after `label`. */
        static void show(const char *label, Slice<const int> v) {
            io::printf("%s:", label);

            for (size_t i = 0; i < v.len; i++) {
                io::printf(" %d", v.data[i]);
            }

            io::printf("\n");
        }

        int main() {
            const int primes[] = { 2, 3, 5, 7, 11 };
            List<int> v = {};

            if (v.extend((Slice<const int>){ primes, 5 }).failed() || v.insert(0, 1).failed()) {
                return 1;
            }

            show("extend, insert", v.as_slice().as_const());
            int third = v.remove(2);
            int first = v.swap_remove(0);
            show("remove, swap_remove", v.as_slice().as_const());
            io::printf("removed %d and %d, last %d\n", third, first, *v.last());
            v.truncate(2);

            if (v.resize(4, 0).failed()) {
                return 1;
            }

            show("truncate, resize", v.as_slice().as_const());
            v.free();

            return 0;
        }
        ```

        It prints:

        ```console
        extend, insert: 1 2 3 5 7 11
        remove, swap_remove: 11 2 5 7
        removed 3 and 1, last 7
        truncate, resize: 11 2 0 0
        ```

- **`docs/performance.md`:** paste the whole output of step 7's run in place of the Results section's block. In the intro (line 3), add "list insert, remove and extend" to the list of works. In Contenders, add `std::vector` to the libstdc++ 13 row (line 150) and `Vec` to the Rust standard library row (line 154). In How it measures, add "list sums" to the Same answers bullet (line 189). Rewrite the figures that the LLVM 20 against LLVM 22 section quotes from the new block, as commit f8978587 did. Then make every quote of the page's figures elsewhere match the new block: `grep -rn 'performance.md' docs ROADMAP.md .agents` lists them (today `docs/rationale.md`, `docs/std/fmt.md`, `docs/std/string.md`, `ROADMAP.md`, `.agents/ssot/maps.md`, `strings.md`, `simd-in-std.md`).
- **`docs/tour.md`**, Containers bullet (line 476): after "`v.data()[i]` an element.", add "`v.insert(i, x)`, `v.remove(i)`, `v.extend(s)` with a `Slice`, `v.truncate(n)`, `v.resize(n, x)` and `v.last()` edit it."
- **`docs/from-c.md`**, C-patterns table, after the `List<int>` row (line 191): a row "`memmove(&a[i + 1], &a[i], (n - i) * sizeof a[0]); a[i] = x; n++;` after growing" | "`v.insert(i, x)` on a `List`, and `v.remove(i)` for the reverse" | The standard library link; a row "`memcpy(&a[n], src, k * sizeof a[0]); n += k;` after growing" | "`v.extend((Slice<const int>){ src, k })`" | The standard library link.
- **`docs/rationale.md`**, The standard library:
    - Why (line 1408): after the `SmallList` sentences, add that the lists shift with `memmove` and append with `memcpy`, as libstdc++'s `std::vector` and Rust's `Vec` do for elements that copy as bytes, all three calling glibc's, which picks AVX2 or AVX-512 code at run time, so std has no SIMD code of its own there; quote the two rows' default figures from the refreshed `docs/performance.md#results`; and that every method that adds elements grows through `grow_for`, the largest of the need, twice the capacity and 4, as Rust's `Vec` grows.
    - Cost (line 1410): add that `insert` and `remove` move every element after the index, `swap_remove`, `last` and `truncate` touch at most two elements, and `extend` is one `memcpy`.
    - Not chosen: `remove` returning `(T, bool)` as `pop` does (an index out of range is a precondition, as for `at`); exact growth for `extend` and `resize` (adding in batches would cost quadratic time; `reserve` is exact); an `extend` that forbids its own elements, as `String::append` does (its growth path finds them again with a subtraction and a compare); an inline copy loop for short shifts (clang turns it into the same `memmove` call).
- **`ROADMAP.md`:** end the item at line 51 with "Done (`plans/implemented/std-list-operations.md`): with `grow_for`, the growth rule they share; insert, remove and extend at parity with `std::vector` and `Vec` in `docs/performance.md`."
- **`.agents/ssot/containers.md`**, Plan choices: add "From plan std-list-operations (2026-12-06), not the user's and open to change: `grow_for(n)` as the one growth rule of `push`, `insert`, `extend` and `resize` (the largest of `n`, twice the capacity and `MIN_CAPACITY`); `remove` and `swap_remove` return `T`, are `[[discardable]]` and assert the index in debug builds; `insert` asserts `i <= len()`; `truncate(n)` does nothing for `n >= len()`; one `resize(n, value)`; `extend(Slice<const T>)` accepts the list's own elements; `last()` returns a pointer or null, its constness as `data()`; shifts by `memmove`, no target files."
- **`.agents/ssot/benchmarks.md`**, Plan choices: add "From plan std-list-operations (2026-12-06), open to change: `bench/compare/source/list_test.cove` compares `List`'s insert and remove at the middle of 1,000 ints and extend by 8 ints up to 4,096 with `std::vector` and `Vec`, with kept capacity only, since figures with fresh allocations moved with what the other contender left on the heap; the case fields `list_len` and `chunk_len` of `Inputs`."
- **`.agents/ssot/README.md`**, the Containers line (line 39): after "`pop` returns `(T, bool)`", add "; `insert`, `remove`, `swap_remove`, `truncate`, `resize`, `extend` and `last`, growing through `grow_for`".

---

## Potential Challenges

- **`docs/performance.md`'s refresh changes figures quoted elsewhere.** Step 8's grep lists every file that quotes the page; update each quote from the new block in the same commit.
- **`Slice<const T>` call sites read long** (`v.extend(w.as_slice().as_const())`). That is plan std-slices' choice of no implicit conversion; do not add a second `extend` form here.
- **A const type argument** (`List<const int>`) makes `insert` and `resize` fail in the C compiler inside the copy, as `push` already does. Plan std-slices records that gap in `generics.md`; nothing to add.
- **Line numbers in this plan are of `main` today;** plan std-slices adds lines above them. Find each place by the method named beside it.

---

## Questions for the User

1. **Cove's release builds call `memcpy` and `memmove` through the PLT, Rust through the GOT.** On `extend` of 8 ints into kept capacity, Rust's `Vec` took 0.90 times std's time. The same std code built with `--cflag -fno-plt` took 0.89 times Rust's (Addendum). The gap is in every call into a shared library, not in `std::list`. **Recommendation:** a separate plan that measures `-fno-plt` in the release profile's `cflags` across `make bench-compare` and decides it for every program; this plan leaves the build unchanged and records the gap in `docs/performance.md`'s Limits if the refreshed run shows it.

---

## Critical Files

- [lib/std/list.cove](lib/std/list.cove): `reserve`, `push`, `at`, `pop` and `clear` of both containers, which the new methods sit beside and copy.
- [plans/std-slices.md](plans/std-slices.md) (in the main tree's `plans/`): `Slice<T>`, `as_slice()` and `as_const()`, which this plan builds on.
- [lib/std/map.cove:304](lib/std/map.cove#L304): `[[discardable]]` on a removing method.
- [lib/std/string.cove:290](lib/std/string.cove#L290): `String::append`, the precedent for an inline append with an out-of-line growth path, and the own-bytes precondition `extend` does not copy.
- [tests/std/source/list_test.cove](tests/std/source/list_test.cove): the counted allocator (lines 26 to 78) and the test shapes; [tests/std/source/pool_test.cove:216](tests/std/source/pool_test.cove#L216): an abort test that skips under `--release`.
- [bench/compare/source/sort_test.cove](bench/compare/source/sort_test.cove), [bench/compare/source/harness.cove:218](bench/compare/source/harness.cove#L218): one work's comparison file and the harness's `run` and `measure`.
- [docs/std/README.md](docs/std/README.md), Rules for every module: doc comments, names, discardable results.

---

## Non-Goals

- **Inserting or removing a range at an index** (`insert_slice`, `drain`): the port has two vector inserts of a range at the front (`src/main.cpp:782`, `875`) and one range erase (`src/sema/resolve.cpp:668`); `insert` in a loop, or `swap_remove`/`truncate`, serve them until a user needs more.
- **Removing by value or by predicate** (`retain`, C++'s `std::erase`): it walks the elements, which plan std-iteration-convention settles.
- **`first()`, `shrink_to_fit`, moving a `SmallList` back inline:** not asked for; `data()` and `at(0)` give the first element, and `free()` releases the block.
- **Changing `String::append`'s rule** that its text may not be its own bytes when it grows: `String` is outside this plan; the string builder sibling may take it up.
- **`-fno-plt`:** Questions for the User, 1.
- **Moving `list::grow`:** plan std-internal-names owns it.
- **SIMD target files:** there is no algorithm to accelerate beyond glibc's `memmove` and `memcpy` (decision above).

---

## Addendum: Measurements

Measured 2026-12-06 on the prototype, Ryzen 9 7900, WSL2, with `cove test --bench` in the release profile (`-O2`, LTO, clang 20) against C++ (clang++ 20, `-O2`, libstdc++ 13) and Rust (rustc 1.97.1, opt-level 3, fat LTO), in a scratch harness shaped as `bench/compare`'s: one loop per contender, `std::bench`'s interleaved pairs, ns per operation, median of 21 samples. std is measured anew in each pair; the two std figures are its two pairs.

| Work | std | `std::vector` (C++) | `Vec` (Rust) |
| --- | --- | --- | --- |
| insert, then remove, at the middle of 1,000 ints | 38.11 / 38.33 | 39.23 | 38.31 |
| insert, then remove, at the front of 100,000 ints | 6,618 / 6,689 | 6,526 | 6,666 |
| insert, then remove, at the front of 16 ints | 7.45 to 11.9 | 9.22 to 9.45 | 7.61 to 7.70 |
| insert at the front from empty to 256 ints, new list each time | 2,727 / 2,559 | 2,690 | 2,539 |
| extend by 8 ints to 4,096, kept capacity | 1,123 / 1,133 | 2,028 | 1,016 |
| extend by 1 int to 4,096, kept capacity | 9,653 / 9,841 | 12,502 | 8,975 |
| extend by 8 ints to 4,096, new list each time | 1,234 / 1,182 | 2,390 | 1,188 |
| `resize` from 0 to 4,096 ints, kept capacity | 201.42 / 200.17 | 200.61 | 206.16 |
| `push` 4,096 ints, new list each time | 913 / 913 | 1,264 | 1,669 |
| extend by 8 ints to 4,096, kept capacity, std with `-fno-plt` | 1,020 / 910 | 2,064 | 1,015 |

- **Insert and remove are at parity** with both: the work is the `memmove`, the same glibc function on all sides. At 16 ints, std's figure moved between 7.5 and 11.9 ns from one pair to the next with no code change; adding a `printf` before the loop, which moves heap blocks, made both pairs 7.6. The block's placement decides it, for every contender.
- **Extend is 1.8 times as fast as `std::vector`'s range insert** and took 1.11 times `Vec`'s time with kept capacity. The disassembly shows the same loop on both sides, with std calling `memcpy@plt` and Rust calling through the GOT; with `-fno-plt`, std took 0.89 times `Vec`'s time.
- **Growth** (new list each time): `grow_for`'s doubling with `realloc` matches `Vec`'s on extend and on insert at the front. `std::vector`'s range insert allocates, copies and frees instead of `realloc`, and took twice the time.
- **`push` did not change.** With `grow_for` and with the old expression, std's `push` took 908 to 926 ns in comparable pairs. One pair of the old form took 1,700 ns, again from heap placement: `realloc` grows in place or moves depending on what the other contender left on the heap. Fresh-allocation figures carry that noise, so `bench/compare` measures insert, remove and extend with kept capacity only.
- **`resize`'s fill** is vectorized by clang and level with both.
- The generated `insert`/`remove` loop holds the list's fields in registers, with `grow_for` and `reserve` inlined and only `std__list__grow` called out of line, as `push` was measured to need in `plans/implemented/std-vec.md`.

---

## Notes

[^at-line]: Spec 7.4 quotes `.../std/list.cove:84: at: assertion failed: i < self._len` ([docs/spec.md:861](docs/spec.md#L861)). Every new method goes after `reserve`, below `at`, so this plan does not move that line further than plan std-slices does.

[^growth]: Rust's `Vec` grows to the largest of twice the capacity, the length needed and a small minimum (8 for 1-byte elements, 4 up to 1,024 bytes, else 1) on `push`, `insert`, `extend_from_slice` and `resize`. libstdc++'s `std::vector` grows by its length or the needed amount, whichever is larger, on `push_back`, `insert` and `resize`. With exact growth, `extend` in a loop of short slices would reallocate on every call. `MIN_CAPACITY` keeps `push`'s present results, and `String::append_growing` already grows to the larger of the need and twice the capacity ([lib/std/string.cove:338](lib/std/string.cove#L338)).

[^grow-for-public]: A generic body may not call a `static` function of its module (spec 8.1, as `plans/implemented/std-vec.md` notes for `grow`), and every impl method is public, so the shared rule is a public method either way. Writing it into each of the four methods instead would repeat three lines eight times. Named for what it does, `grow_for` also serves callers who append in batches: C++ code ported with `v.reserve(v.size() + k)` in a loop, which grows exactly each time in C++, becomes `v.grow_for(v.len() + k)`. Rust names the same rule `reserve(additional)`; Cove's `reserve(n)` keeps its exact meaning, so the new name differs.

[^no-simd]: glibc 2.39 resolves `memmove` and `memcpy` through IFUNCs to one of its AVX2, EVEX or AVX-512 variants on this processor, so the shift already runs at vector width with no flags. libstdc++ reaches the same `memmove` through `std::move_backward` for trivially copyable types, and Rust through `ptr::copy`. A Cove loop of element copies is turned back into a `memmove` call by clang's loop-idiom recognition. The planning measurements found std at parity on every shift; the one gap, on short `extend`s, is the PLT (Questions for the User, 1).

[^remove-t]: `pop` returns `(T, bool)` because an empty list is an ordinary end of a loop. An index past the end is a mistake in the caller, as for `at(i)`, which asserts. Rust's `Vec::remove` panics there and C++'s `erase` is undefined. A `(T, bool)` result would make every call test a flag that is true whenever the caller's code is correct. The compiler port's eight `erase` calls ignore their result, hence `[[discardable]]`.

[^own-elements]: `String::append` instead requires that its text not be its own bytes when it must grow ([lib/std/string.cove:292](lib/std/string.cove#L292)). Breaking that rule frees the source before the copy, silently. For `extend` the check costs a subtraction before growing and a compare after, and only when growing, so the rule goes away instead. Comparing the pointers as `uintptr_t` keeps clear of C's rule that `<` between pointers into different objects is undefined, as `points_into` in `tests/std/source/list_test.cove` does. A `SmallList` that grows was inline or on the heap; either way `grow` copied its `len` elements into the new block, so the same offset finds the slice there. Rust forbids the case at compile time; libstdc++'s range `insert` handles it by copying before freeing.

[^bench-compare]: The new-module standard asks that std be "compare[d] … against common implementations like we did when working on the simd pass", which is `make bench-compare` and `docs/performance.md`. The page holds one run pasted whole, so adding rows means a new run, and the figures other documents quote from the page change with it. Only kept-capacity work is benchmarked: fresh allocations made figures depend on what the other contender left on the heap (Addendum).

---

## Implementation Notes

- **Zig rows.** The plan named `std::vector` and `Vec` as the contenders; by the user's decision on Zig rows (2026-12-06), both works also carry Zig's `ArrayList(i32)` (`insert` and `orderedRemove`, `appendSlice` into kept capacity), so `foreign.h`, `compare.zig` and `lists_alike` have four contenders, and `benchmarks.md` names `ArrayList`.
- **`docs/performance.md`.** The plan called for pasting a whole run and rewriting the LLVM 20 against LLVM 22 section and every quote elsewhere. By the user's decision on benchmark figures (2026-12-06), only this plan's rows were added to both tables, from this branch's run, with the intro, header, Contenders and Same answers lines naming them; the quotes elsewhere and the LLVM section stay for the stack's final refresh.
- **The PLT question** (Questions for the User, 1) was closed by plan release-no-plt before this plan ran: `-fno-plt` measured and not adopted, `-Wl,-z,now` the default. In this branch's run (2026-12-07), insert and remove are at parity with all three contenders (ratios 0.96 to 1.03), and `extend` is 1.7 to 2.1 times as fast as `std::vector`'s range insert; against `Vec` and `ArrayList` it took 1.09 to 1.17 times their time in the release profile, and in the `-O3` and clang 22 builds was level with `ArrayList` and took 1.05 to 1.10 times `Vec`'s. The disassembly shows std's loop differing from `Vec`'s only by the empty-slice test and `memcpy@plt` against a call through the GOT, so the gap is recorded in `docs/performance.md`'s Limits as one the run cannot attribute, as Verification 3 asks, and the roadmap's Done line states it rather than the parity the plan's wording assumed.
- **Test helpers.** `list_test.cove` gained `holds`, which compares a `Slice<int>` with an array, and `zero_to_three`, the Expected Behaviour's starting list; the abort tests call it rather than repeat four pushes.
- **The std loops of the benchmark** free their list before returning on a failed growth, so a failure leaks nothing; the answer is still left unset, so the same-answer test fails.
- **`std::list`'s file comment** said "push and reserve are `inline`"; it now names `extend` too, so the file removes 6 lines, one over the plan's 5, and adds 258 (147 code lines), within 262 and 150.
- **Audit round 1, test of `List::extend`'s relocation.** The own-element test grew through `mem::heap`'s `realloc`, which grows in place or leaves the old ints readable, so deleting `List::extend`'s relocation still passed. Invariant: an `extend` from the list's own elements copies them from the new block whenever growth moves it. The counted allocator's `resize` gained a `moving` mode that copies into a new block and overwrites the old one before freeing it; `extend_appends_a_slice_and_the_lists_own_elements` repeats its two own-element extends on a `List` with it, checks that the block moved and that the elements are right, and now fails with the relocation deleted. Only the test changed; the other tests leave `moving` false.
- **`SmallList::at`'s assert line.** Footnote [^at-line] considered only `List::at` (still line 89, which spec 7.4 quotes). `SmallList::at` sits below `List`'s new methods, so its assert moved from line 187 to 310, and `tests/project/test_std_list.sh`, which quotes it, now expects 310. No document quotes that line.
- **Audit final round, SmallList's growing edits.** The Expected Behaviour table had no row for a `SmallList` `resize` that grows, a `SmallList` `extend` from another array or a failing allocator under a `SmallList`, so a stale `data()` read before `resize`'s growth and `reserve` in place of `grow_for` both passed. Invariant: `SmallList`'s `insert`, `extend` and `resize` grow through `grow_for`, write through the block they grew into, and change nothing on failure. `a_small_list_edits_inline_and_on_the_heap` now resizes an inline list of 2 to 9 (on the heap, filled after the move) and extends and resizes a full `Cap4` list by one element (capacity 8 each, which the follow-up round asked for after `reserve` in `resize` alone still passed); `growing_edits_fail_without_change` repeats its three failing edits on a full inline `SmallList`, which stays inline and unchanged. Each mutation, `reserve` in `extend` or in `resize` alone included, now fails; only the test changed. The moving-allocator test compares the block's addresses as `uintptr_t`, since the old block is freed by the growth.
- **`lists_alike` checks the lists' contents.** Each list work's answer was a plain sum: the removed ints for insert and remove, which match for any loop that removes what it inserted, and the list's ints for extend, which no order change alters. Invariant: a contender's answer changes when any element of its final list, or their order, differs from std's. Each language's two loops now answer with the same checksum of the final list (the running value times 31 plus each int as `uint32_t`, wrapping at 2^64), started from the removed sum for insert and remove; swapping two elements of std's list makes `lists_alike` fail. The checksum runs once per call of a loop, inside the timed call but outside its n iterations: one pass over 1,000 or 4,096 ints per sample of at least 10 ms, so the figures, measured with the sums, stand. `docs/performance.md` cites the rebuilt bench commit a7bd8928, whose timed work is that of the commit measured before the fold, 39bd999b; the two differ only in the answers and the tests, `lib/std` alike.
