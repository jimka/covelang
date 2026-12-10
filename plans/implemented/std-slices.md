# std::slice — Implementation Plan

## Overview

A new standard-library module `std::slice` (`lib/std/slice.cove`) holds `Slice<T>`, a pointer and a length: the type std uses to pass a typed array. `Slice<const T>` is its read-only form. The module has three methods: `at(i)`, `slice(start, end)` and `as_const()`. `List<T>`, `SmallList<T, C>` and `mem::arena::Builder<T>` each get `as_slice()`. `std::sort` gets `s.sort()` and `s.search(key)` as methods on `Slice<T>`, next to its pointer-and-length functions, which stay as they are. This is the "Slices" item of ROADMAP.md, Completing tier 1 ([ROADMAP.md:52](ROADMAP.md#L52)), planned before the compiler port so that the port does not settle on `(T *, n)` pairs.

The change touches `lib/std/slice.cove` (new), `lib/std/list.cove`, `lib/std/mem/arena.cove` and `lib/std/sort.cove`, adds std tests, a reference page `docs/std/slice.md`, and updates the documents and decision files that cover std. There is no compiler change.

**Budget: at most 75 inserted lines in `lib/std/`** (comments, doc comments and blank lines included), about 35 of them code. A prototype of every `lib/std` change in this plan came to 64 inserted lines and 3 changed. It passed std's 202 tests and its own tests in a scratch copy of `lib/`, and the `docs/std/slice.md` example compiled under `tests/run.sh`'s strict C flags.

---

## Decisions Made by the User (2026-12-06)

The user answered this plan's questions on 2026-12-06 ("go with the recommendations"); where a section below still asks, this section decides.

- The compiler plan `const-type-arguments` is written (plans/const-type-arguments.md) to report a write through a `Slice<const T>` at the call.
- **Benchmark figures:** each plan adds only its own rows to `docs/performance.md` and checks the figures it quotes against them; one full refresh of `docs/performance.md` runs at the end of the implementation stack, so no plan pastes a whole run.
- **Zig rows:** plan bench-compare-zig lands first; a plan that adds a `bench/compare` work also adds the Zig row where Zig's standard library has a counterpart, the fastest one by that plan's rule.

## Architecture Decisions

### `Slice<T>` is a plain struct with public `data` and `len`, modelled on `Str`

`struct Slice<T> { T *data; size_t len; }`, fields public, follows `std::string`'s `Str` ([lib/std/string.cove:20](lib/std/string.cove#L20)), std's existing view type. Like `Str`, `data` may be null when `len` is 0, and a zero-initialized `Slice` (`{}`) is empty. A slice is written as a brace list, `Slice<int> s = { a, n };`, or taken from a container with `as_slice()`. The fields are public because a view has no rule to protect beyond pairing a pointer with a length.[^public-fields]

### Zero cost: two words, passed and returned in registers

The generated C is `struct std__slice__Slice__int { int *data; size_t len; }`. On every target Cove supports, the C ABI passes and returns a struct of two pointer-sized integers in two registers. A function that takes a `Slice<const int>` compiled to the same instructions as one that takes `const int *` and `size_t`.[^zero-cost] The methods are `inline` one-liners, as `Str`'s are.

### No SIMD angle; parity by construction

The new-module standard asks for the fastest known strategy, measured against common implementations, with SIMD in target files where it pays. A slice type has no algorithm of its own. `Slice<T>`, `at`, `slice`, `as_const` and the containers' `as_slice` are O(1) address arithmetic. `sort` and `search` forward to `std::sort`, whose speed is already measured. So this plan has no target files and no benchmark. Its parity check is the assembly comparison in Verification, against the layout that C++'s `std::span`, Rust's `&[T]` and Zig's slices share.[^no-simd]

### The read-only form is `Slice<const T>`, reached with `as_const()`

Type arguments keep their qualifiers (spec 8.3), so `Slice<const int>` is a type of its own whose `data` is `const int *`. All of `impl<T> Slice<T>` applies to it, with `T` being `const int`, so its `at(i)` returns `const int *`. `s.as_const()` turns a `Slice<T>` into a `Slice<const T>` at no cost. A function that only reads takes a `Slice<const T>`, and callers pass `s.as_const()`. There is no implicit conversion between the two types.[^no-implicit] `as_const()` on a slice that is already read-only gives the same type again: `Slice<const const int>` is `Slice<const int>`.[^const-const]

### `at` is a const method returning `T *`

On a view, read-only access is set by the element type, not by the receiver. `Slice<int>::at` gives `int *` and `Slice<const int>::at` gives `const int *`, whether or not the slice variable is `const`. This is how C++'s `std::span<T>` works. It is the opposite of the containers, which own their elements and are the subject of sibling plan std-const-element-access.[^view-const]

### `at` and `slice` check bounds with a debug `assert`, as `List::at` does

`at(i)` asserts `i < self.len`, and `slice(start, end)` asserts `start <= end && end <= self.len`. Both checks are debug-only (`NDEBUG` removes them), following `List::at` ([lib/std/list.cove:83](lib/std/list.cove#L83)). `slice` handles a null `data` the way `Str::slice` does ([lib/std/string.cove:135](lib/std/string.cove#L135)): it adds `start` only when `start` is not 0, since C23 leaves `null + 0` undefined.[^assert-slice]

### `as_slice()` follows `data()` exactly

Each container's `as_slice()` has the same constness as its `data()` and returns the `Slice` matching `data()`'s pointer type. So `List::as_slice()` and `Builder::as_slice()` are `const`, and `SmallList::as_slice()` is not, because `SmallList::data()` is not ([lib/std/list.cove:175](lib/std/list.cove#L175)). A slice from a container is valid exactly as long as that container's `data()` is. Sibling plan std-const-element-access changes `as_slice()` together with `data()`.

### `std::sort` keeps its functions and adds `Slice` methods

`sort::sort<T>(data, n)` and `sort::search<T>(data, n, key)` stay unchanged. `lib/std/sort.cove` adds `impl<T: ops::Ord> Slice<T> { inline void sort(); inline (size_t, bool) search(T key) const; }`, each calling the function of the same name. Cove allows an inherent impl in any module (spec 3.5), and its methods are reachable wherever `std::sort` is imported. A method takes its type argument from the receiver, so `v.as_slice().sort()` needs no `<T>`, which matters while Cove has no type inference.[^sort-kept] A `Slice` of a type without `ops::Ord` gets Cove's bound error at `.sort()`. Every other method keeps working on it, because the impl's bound is checked only where its methods are called.

### The module is `std::slice`, and the containers pass `Slice` on

`std::slice` is a leaf. It imports only `std::libc::stddef` and `std::libc::assert` and passes on `size_t`. It declares only a generic, so it has no C file. `std::list` and `std::mem::arena` return `Slice` from `as_slice()`, so each passes it on with `export { …, Slice }`, following the rule that a std module passes on the types its API returns ([lib/std/list.cove:15](lib/std/list.cove#L15), [lib/std/mem/arena.cove:17](lib/std/mem/arena.cove#L17)). Passing on the name also makes `Slice`'s methods reachable (spec 3.5). `std::sort` imports `Slice` but does not pass it on, since its API never returns one.[^module]

### Proposals for the sibling plans

None of the following is built here. They are written down so that the siblings start from one convention:

- **std-list-operations:** `extend` takes a `Slice<const T>`, so a list, an array and a slice all feed it through one `reserve` and one `memcpy`.
- **std-const-element-access:** whatever `data()` becomes, `as_slice()` becomes the matching `Slice` (`T *` with `Slice<T>`, `const T *` with `Slice<const T>`). `Slice::at` stays `const` returning `T *`, as decided above.
- **std-iteration-convention:** a slice is walked by index over its public fields, `for (size_t i = 0; i < s.len; i++)`, at no cost even at `-O0`. `List` and `SmallList` can be walked through `as_slice()`. `Map`, `Set` and `Pool` are not contiguous, so they need the convention that plan settles.
- **std-sort-with and std-stable-sort:** each adds a `Slice` method beside its function in `std::sort`. `sort_with` needs no `ops::Ord`, so it goes in a second, unbounded `impl<T> Slice<T>` there. The stable sort's method is `sort_stable()`, so that it reads as a verb next to `sort()`.
- **New containers:** a binary heap gets `as_slice()` (the elements in heap order), and a ring buffer gets `as_slices()` returning `(Slice<T>, Slice<T>)`, its two contiguous runs. A segmented list and a bit set have no single slice.
- **The arena item of Completing tier 1:** `make_n<T>(n)` returns a `Slice<T>`.
- **The compiler port:** `std::span<const X>` becomes `Slice<const X>`, `s.subspan(k)` becomes `s.slice(k, s.len)`, and `s.first(k)` becomes `s.slice(0, k)`.

---

## Public API

```cove
// lib/std/slice.cove — module std::slice
export { size_t };

struct Slice<T> {
    T *data;       // the first element; may be null when len is 0
    size_t len;    // the number of elements at `data`
}

impl<T> Slice<T> {
    inline T *at(size_t i) const;                         // debug assert(i < self.len)
    inline Slice<T> slice(size_t start, size_t end) const; // debug assert(start <= end && end <= self.len)
    inline Slice<const T> as_const() const;
}
```

```cove
// lib/std/list.cove
export { size_t, Error, Slice };
impl<T> List<T>         { Slice<T> as_slice() const; }
impl<T, C> SmallList<T, C> { Slice<T> as_slice(); }

// lib/std/mem/arena.cove
export { size_t, Allocator, Error, Slice };
impl<T> Builder<T>      { Slice<T> as_slice() const; }

// lib/std/sort.cove (export line unchanged: size_t)
impl<T: ops::Ord> Slice<T> {
    inline void sort();
    inline (size_t, bool) search(T key) const;
}
```

---

## Implementation

`lib/std/slice.cove`, whole, as the prototype had it. It follows std's doc-comment rule (a `/** … */` on each declaration, a trailing `//` on fields):

```cove
// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// std::slice: Slice<T>, a pointer and a length, the way std passes arrays; Slice<const T> is its read-only form. See
// the standard library reference, docs/std/slice.md in the Cove repository.
import std::libc::stddef { size_t };
import std::libc::assert;
// Importers get size_t, the type of every length.
export { size_t };

/**
 * A view of `len` elements of `T` at `data`, which it does not own: valid while the elements are. Two words, passed and
 * returned in registers. `data` may be null when `len` is 0, as in a zero-initialized `Slice`; a `Slice<const T>`
 * gives read-only access.
 */
struct Slice<T> {
    T *data;       // the first element; may be null when len is 0
    size_t len;    // the number of elements at `data`
}

impl<T> Slice<T> {
    /** The address of element `i`; only debug builds check that `i < len`. */
    inline T *at(size_t i) const {
        assert(i < self.len);    // debug builds only

        return &self.data[i];
    }

    /** The elements from `start` up to `end`; only debug builds check that `start <= end <= len`. */
    inline Slice<T> slice(size_t start, size_t end) const {
        assert(start <= end && end <= self.len);    // debug builds only

        // start is 0 when data is null, and C23 leaves null + 0 undefined; clang folds the select into the add.
        return (Slice<T>){ start == 0 ? self.data : self.data + start, end - start };
    }

    /** The same elements, read-only: a `Slice<const T>`, for a parameter that only reads. */
    inline Slice<const T> as_const() const { return (Slice<const T>){ self.data, self.len }; }
}
```

The `std::sort` impl, placed after `search` (which ends at [lib/std/sort.cove:82](lib/std/sort.cove#L82)) and before `heapsort`'s doc comment. Inside the impl, the unqualified `sort<T>` and `search<T>` name the module's functions, not the methods:

```cove
// Slice<T>'s sort and search, through the functions above; `import std::sort;` brings them.

impl<T: ops::Ord> Slice<T> {
    /** Sorts the elements ascending by `<`, as `sort::sort` does. */
    inline void sort() { sort<T>(self.data, self.len); }

    /** `sort::search` on the elements, which must be sorted by `<`: the first index not less than `key`, and a match. */
    inline (size_t, bool) search(T key) const { return search<T>(self.data, self.len, key); }
}
```

---

## Ordered Implementation Steps

1. **Create `lib/std/slice.cove`** with the contents in Implementation. Check: `grep -c 'inline' lib/std/slice.cove` gives 3.
2. **`lib/std/list.cove`:**
    - after `import std::mem { Allocator };` (line 10), add `import std::slice { Slice };`;
    - change the export line (line 15) to `export { size_t, Error, Slice };` and its comment above (line 14) to `// Importers get size_t, list::Error, the result of every growth, with its methods, and list::Slice, the type as_slice() returns.` (wrap at 120 columns);
    - in `impl<T> List<T>`, between `data()` (line 80) and `at` (line 83), add:

        ```cove
            /** The elements in use as a `Slice`, valid until the list grows or is freed. */
            Slice<T> as_slice() const { return (Slice<T>){ self._data, self._len }; }
        ```

    - in `impl<T, C> SmallList<T, C>`, between `data()` (line 175) and `at` (line 178), add:

        ```cove
            /** The elements in use as a `Slice`, valid until the list grows, is freed or, while inline, is moved. */
            Slice<T> as_slice() { return (Slice<T>){ self.data(), self._len }; }
        ```

    Check: `grep -n 'as_slice' lib/std/list.cove` gives two lines.
3. **`lib/std/mem/arena.cove`:** after `import std::error { Error };` (line 10), add `import std::slice { Slice };`. Change the export line (line 17) to `export { size_t, Allocator, Error, Slice };` and add `arena::Slice, the type as_slice() returns,` to its comment (line 16). In `impl<T> Builder<T>`, between `data()` (line 196) and `len()` (line 199), add:

    ```cove
        /** The elements pushed as a `Slice`, valid as `data()` is. */
        Slice<T> as_slice() const { return (Slice<T>){ self._data, self._len }; }
    ```

4. **`lib/std/sort.cove`:** after `import std::ops;` (line 9), add `import std::slice { Slice };`. Leave the export line unchanged. Insert the impl from Implementation after line 82, with a blank line on each side.
5. **Size check:** `git diff --numstat main -- lib/std` plus `wc -l lib/std/slice.cove`; the inserted lines must total at most 75.
6. **Create `tests/std/source/slice_test.cove`**, with no license header (test programs carry none, CLAUDE.md), covering the `Slice` rows of Expected Behaviour: `a_slice_views_an_array`, `an_empty_slice_slices_to_empty`, `containers_give_their_elements` (a `List`, a `SmallList<int, Cap4>` and a `Builder<int>` from an `Arena`, each `as_slice()` compared with `data()` and `len()`), `at_past_the_end_aborts_in_debug_builds` and `slice_past_the_end_aborts_in_debug_builds`. The last two follow the abort test in [tests/std/source/list_test.cove:172](tests/std/source/list_test.cove#L172): `if (test::debug_checks()) { test::expect_abort("<the assert's text>"); }`, then the call cast to `(void)`. In a file that imports `std::list`, `Error` is `list::Error` or `arena::Error`.
7. **`tests/std/source/sort_test.cove`:** add `[[test]] void a_slice_sorts_and_searches()`, covering the `sort`/`search` rows of Expected Behaviour, including an empty `Slice<int>` and `search` on `s.as_const()`.
8. **Run std's tests:** in `tests/std`, `flock <lock> cove test`, then `--release`. Expect all to pass, with the two abort tests skipped under `--release`.
9. **Check zero cost by hand** (Verification, item 3).
10. **Documents**, as Documentation Impact lists them.
11. **Decision files:** create `.agents/ssot/slices.md` (Documentation Impact) and add its line to `.agents/ssot/README.md` after the Pools line (line 40). Add the plan choice lines to `containers.md`, `memory.md` and `sorting.md`, and the known gap to `generics.md`.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Create | `lib/std/slice.cove` |
| Modify | `lib/std/list.cove` |
| Modify | `lib/std/mem/arena.cove` |
| Modify | `lib/std/sort.cove` |
| Create | `tests/std/source/slice_test.cove` |
| Modify | `tests/std/source/sort_test.cove` |
| Create | `docs/std/slice.md` |
| Modify | `docs/std/README.md` |
| Modify | `docs/std/list.md` |
| Modify | `docs/std/mem.md` |
| Modify | `docs/std/sort.md` |
| Modify | `mkdocs.yml` |
| Modify | `README.md` |
| Modify | `docs/tour.md` |
| Modify | `docs/from-c.md` |
| Modify | `docs/rationale.md` |
| Modify | `ROADMAP.md` |
| Create | `.agents/ssot/slices.md` |
| Modify | `.agents/ssot/README.md` |
| Modify | `.agents/ssot/containers.md` |
| Modify | `.agents/ssot/memory.md` |
| Modify | `.agents/ssot/sorting.md` |
| Modify | `.agents/ssot/generics.md` |

---

## Expected Behaviour

All rows can be checked by `cove test` in `tests/std`. With `int a[] = { 1, 2, 3, 4 }; Slice<int> s = { a, 4 };`:

| Case | Result |
| --- | --- |
| `*s.at(0) = 10;` | `a[0]` is 10 |
| `s.slice(1, 3)` | `len` 2, `*at(0)` is 2, `data == a + 1` |
| `s.as_const()` | a `Slice<const int>` with `data == a`, `len` 4; its `at(1)` is a `const int *` |
| `Slice<int> none = {}; none.slice(0, 0)` | `data` null, `len` 0 (no `null + 0`) |
| `none.sort()`; `none.search(3)` | nothing happens; `(0, false)` |
| `List<int>` holding 3, 2, 1: `v.as_slice()` | `data == v.data()`, `len` 3; after `.sort()`, `*v.at(0)` is 1 |
| sorted `v.as_slice().as_const().search(2)` | `(1, true)` |
| `SmallList<int, Cap4>` with 3 elements: `as_slice()` | `data == small.data()` (inline), `len` 3 |
| `Builder<int>` after two pushes: `as_slice()` | `data == b.data()`, `len` 2 |
| `s.at(4)` in a debug build | aborts with `i < self.len` |
| `s.slice(0, 5)` in a debug build | aborts with `start <= end && end <= self.len` |
| `s.at(4)` or `s.slice(0, 5)` under `--release` | not tested: undefined, as for `List::at` |
| `Slice<V>` where `V` has no `impl ops::Ord`: `s.at(1)` | compiles |
| the same `s.sort()` | Cove's error: `'struct V' does not satisfy the bound 'Ord' of type parameter 'T' of 'Slice::sort' (spec 8.7)` |

The last two rows are compiler behaviour that already exists. They are checked by hand while implementing, not by a new test.

---

## Verification

1. **Size:** step 5's count, at most 75 inserted lines in `lib/std/`.
2. **Tests:** `cove test` in `tests/std` in debug and `--release` (step 8). Then `make test`, run through the guard as the user's guarded-test-runs rule says. It compiles `docs/std/slice.md`'s `// totals.cove` under the strict flags and checks the website and the doc comments (`tests/project/test_vscode.sh`).
3. **Zero cost, by hand:** in a scratch project, outside the repository, write three exported functions: `long sum(Slice<const int> s)`, which sums the elements by index; `long sum_raw(const int *p, size_t n)`, the same loop over a pointer and a length; and `Slice<int> tail(Slice<int> s) { return s.slice(1, s.len); }`. Build the project with `cove build --release`. Then compile its generated `build/release/c/main.c` with `clang-20 -std=c23 -O2 -DNDEBUG -S -masm=intel -I build/release/c`. The bodies of `main__sum` and `main__sum_raw` must be the same instructions. `main__tail` must be `lea rax, [rdi + 4]`, `lea rdx, [rsi - 1]`, `ret`.
4. **Grep checks:** `grep -rn 'Slice' lib/std/*.cove lib/std/mem/*.cove` gives only `slice.cove`, `list.cove`, `arena.cove` and `sort.cove`. `grep -n 'std/slice.md' mkdocs.yml docs/std/README.md` gives one line each.

---

## Documentation Impact

- **`docs/std/slice.md`** (new): the page title `# std::slice`, the back link `[The standard library](README.md)` and an intro (what a `Slice` is, the read-only form, `import std::slice;` gives `slice::Slice` and passes on `size_t`). Then the whole-file example below (`// totals.cove`) with its output in a `console` block; a names table; a methods table with Does, Cost and Result columns as `list.md` has; and bullets on validity (as long as the elements are), the debug-only checks, `at` being const and returning `T *` with the reason, `std::sort`'s methods, how the containers give slices, and `Str` staying std's byte view. This is the example the prototype ran under the strict flags. It prints `array 16, list 25, middle four 17` and `8 at 5, found`:

    ```cove
    // totals.cove
    import std::io;
    import std::list { List };
    import std::slice { Slice };
    import std::sort;

    /** The sum of the elements of `v`. */
    static long total(Slice<const int> v) {
        long sum = 0;

        for (size_t i = 0; i < v.len; i++) {
            sum += v.data[i];
        }

        return sum;
    }

    int main() {
        int fixed[] = { 5, 3, 8 };
        Slice<int> all = { fixed, sizeof(fixed) / sizeof(fixed[0]) };
        List<int> scores = {};

        for (int i = 0; i < 6; i++) {
            if (scores.push(i * 7 % 10).failed()) {
                return 1;
            }
        }

        Slice<int> mine = scores.as_slice();
        mine.sort();
        size_t at, bool found = mine.search(8);

        io::printf("array %ld, list %ld, middle four %ld\n", total(all.as_const()), total(mine.as_const()),
                   total(mine.slice(1, 5).as_const()));
        io::printf("8 at %zu, %s\n", at, found ? "found" : "not found");
        scores.free();

        return 0;
    }
    ```

- **`docs/std/README.md`:** a module line before `std::list` (line 24): `- [`std::slice`](slice.md), `Slice<T>`, a pointer and a length, the way std passes typed arrays, and its read-only form `Slice<const T>`.` Add a rule bullet after the Errors bullet: a function that takes or gives a typed array uses `Slice<T>`, or `Slice<const T>` when it only reads; bytes stay `const void *` and a size, and text stays `Str`; `std::sort`'s functions also keep a pointer and a length, for C arrays.
- **`mkdocs.yml`:** `- std/slice.md` before `- std/list.md` (line 74).
- **`docs/std/list.md`:** "passes on `size_t`, `Error` and `Slice`" (line 9) and in the names table (line 99). A method-table row after `v.data()` (line 119): `v.as_slice()` | the elements in use as a [`Slice<T>`](slice.md) | as `data()`, and a read of the length | must use. Add `as_slice()` to the validity bullet (line 144) and the const bullet (line 158).
- **`docs/std/mem.md`:** `Slice` in the passed-on row (line 87) and the intro sentence (line 9). A function-table row after `b.data()`, `b.len()` (line 103): `b.as_slice()` | the elements pushed as a `Slice<T>`, valid as `data()` is | a copy; two loads | must use.
- **`docs/std/sort.md`:** in the intro (lines 9 to 11), add that `import std::sort;` also gives `s.sort()` and `s.search(key)` on a [`Slice<T>`](slice.md), with the type argument taken from the slice. Change the fragment at line 58 to `people.as_slice().sort();    // people is a List<Person>; by age`. Add two rows to the function table after line 75: `s.sort()` and `s.search(key)`, each "as `sort::sort` / `sort::search` on `s.data` and `s.len`", cost "an inline call of it". Change the bullet at line 86 to say that `data` may be null when `n` is 0, as in an empty `Slice` or a `List` that has not grown.
- **`README.md`:** add `std::slice` before `std::list` in the std list (line 84).
- **`docs/tour.md`:** in the Containers bullet (line 476), add "`v.as_slice()` gives the elements as a `Slice<int>`, a pointer and a length, the way std passes arrays ([std::slice](std/slice.md))". In the Sorting bullet (line 480), add "or `v.as_slice().sort()` with no type argument". Add `std::slice` to the module list (line 831).
- **`docs/from-c.md`:** a C-patterns row after line 191: `void f(const int *a, size_t n)` | `void f(Slice<const int> a)`, called as `f(v.as_slice().as_const())`, `import std::slice;` | [The standard library](rationale.md#the-standard-library). In the `qsort` row (line 194), add "or `v.as_slice().sort()`".
- **`docs/rationale.md`**, The standard library:
    - add "`std::slice`, typed arrays as a pointer and a length," to the module list (line 1386);
    - in Why (line 1408), add that `Slice<T>` is two words and that the C ABIs of x86-64, AArch64 and RISC-V 64 pass and return it in two registers, so a function taking one compiles to the instructions of one taking a pointer and a length (clang 20, `-O2`, 2026-12-06), and that the read-only form is the element type's `const`, as in C++'s `std::span<const T>`;
    - in Cost (line 1410), add that a `Slice` is 16 bytes, `std::slice` has no C file, `at` and `slice` add a debug-only compare, and each module holds a copy of each method it uses per instance;
    - in Not chosen (after line 1412), add a separate read-only view type (`Slice<const T>` already is one, with every method), an implicit `Slice<T>` to `Slice<const T>` conversion (it would make `Slice` a language item, as `Str` is for literals; `as_const()` costs nothing), and changing `sort::sort` to take a `Slice` (it would break every caller for a gain the `Slice` methods already give).
- **`ROADMAP.md`:** add `std::slice` (a pointer and a length) to "Today std holds" (line 5). In the list/map/set row (line 37), replace "no slice type yet: `std::sort` takes a pointer and a length, and the map takes and hands out one key or entry at a time" with "`std::slice`'s `Slice<T>` is how std passes typed arrays, with `as_slice()` on `List`, `SmallList` and `Builder` and `sort()`/`search()` methods from `std::sort` (`plans/implemented/std-slices.md`); the map takes and hands out one key or entry at a time". End the Slices item (line 52) with "Done (`plans/implemented/std-slices.md`)."
- **`.agents/ssot/slices.md`** (new, the shape of `pools.md`): a summary line; a Decisions section with the user decisions of 2026-12-06 (slices before the port; the new-module standard, met here by zero cost, with no SIMD angle); a Plan choices section marked "not the user's and open to change" with the choices of this plan: public `data` and `len`; `Slice<const T>` and `as_const()` as the read-only form; `at` const returning `T *`; the debug asserts in `at` and `slice`; `as_slice()` following `data()`; `std::sort`'s methods beside unchanged functions; the module name and the containers passing `Slice` on. **`.agents/ssot/README.md`** gets the line `- [Slices](slices.md): `Slice<T>` in `std::slice`, a pointer and a length with public fields, two registers; `Slice<const T>` read-only through `as_const()`; `as_slice()` on `List`, `SmallList` and `Builder` as `data()`; `s.sort()` and `s.search(k)` from `std::sort`, whose functions stay.`
- **`.agents/ssot/containers.md`**, **`memory.md`**, **`sorting.md`:** one plan-choice sentence each, pointing to `slices.md` (`as_slice()` on the lists; `as_slice()` on `Builder`; the `Slice` methods).
- **`.agents/ssot/generics.md`**, Known gaps: add "a generic that writes through a `T *` or to a `T`, given a const-qualified type argument (`sort::sort<const int>`, `List<const int>::push`, `s.sort()` on a `Slice<const int>`), is reported by the C compiler inside the copy (`read-only variable is not assignable` at the generic's lines), with nothing pointing at the use" (Questions for the User, 1).

---

## Potential Challenges

- **`s.sort()` on a `Slice<const T>` fails in the C compiler inside `std::sort`, with no line of the caller's.** The fix for this gap belongs to the compiler, not to this plan: record it in `generics.md` and leave it to the user's answer to question 1.
- **Every importer of `std::list` (and so of `std::string`) reads one more module.** `std::slice` imports only headers `std::list` already reads and has no C file, so the extra cost is one small module header when the header cache misses.
- **The unqualified `sort<T>` inside `impl … Slice<T> { void sort() }`** names the module's function. A method is reached only through `self.` or a receiver, and the prototype confirmed this resolution.
- **A test file that imports `std::list` and `std::mem::arena` sees `Error` only qualified.** Write `arena::Error` or `list::Error`, as the prototype had to.

---

## Questions for the User

1. **A const type argument given to a generic that writes a `T` is reported by the C compiler, inside std, with no pointer to the caller's line.** `Slice<const T>` makes this common: `ro.sort()` on a read-only slice prints fourteen `read-only variable is not assignable` errors at `lib/std/sort.cove` lines and nothing at the call. The gap already exists for `sort::sort<const int>(p, n)` and `List<const int>::push`, and no decision file records it. **Recommendation:** a separate compiler plan, `const-type-arguments`, before the port. While checking each generic body once, Cove would record which type parameters the body may write: by assignment, `++`/`--` or compound assignment to a `T` or through a `T *`, passing a `T *` where a pointer to non-const is expected, a non-const bound method on a `T`, and transitively through the generics it calls. At each use whose type argument for such a parameter is const-qualified, Cove would report an error at the use, naming the generic and the line that writes. Until that plan lands, this plan records the gap in `generics.md`. The alternative, adding that check to this plan, would put roughly 100 to 150 lines of `src/sema` into a std plan.

---

## Critical Files

- [lib/std/string.cove:20](lib/std/string.cove#L20): `Str` and `Str::slice`, the precedent for a view with public fields and null-safe slicing.
- [lib/std/list.cove](lib/std/list.cove): `List::data`/`at` and `SmallList::data`/`at`, which `as_slice()` sits beside and mirrors; the import and export lines.
- [lib/std/mem/arena.cove:185](lib/std/mem/arena.cove#L185): `Builder<T>`.
- [lib/std/sort.cove:24](lib/std/sort.cove#L24): `sort` and `search`, which the new methods forward to.
- [tests/std/source/list_test.cove:172](tests/std/source/list_test.cove#L172): the debug-abort test pattern.
- [docs/std/README.md](docs/std/README.md), Rules for every module: doc comments, names, passing on types.
- [docs/std/list.md](docs/std/list.md): the page shape `docs/std/slice.md` copies.
- [docs/spec.md, 8.3](docs/spec.md#83-type-arguments) and [3.5](docs/spec.md#35-impls-across-modules): qualifiers in type arguments, and inherent impls in other modules.

---

## Non-Goals

- **Element-wise operations** (`find`, `contains`, `equal`, `fill`, `copy`, `reverse`, `first`/`last`): these are where SIMD and `memchr`/`memcpy` paths would come in, and they are a later plan held to the new-module standard. `last` on `List` belongs to std-list-operations.
- **An implicit `Slice<T>` to `Slice<const T>` conversion:** explicit `as_const()` costs nothing.[^no-implicit]
- **Changing `sort::sort` and `sort::search` to take a `Slice`:** the methods give the slice form without breaking callers.[^sort-kept]
- **`Slice` for bytes:** `hash::rapidhash`, `crc32::update` and `std::io`'s byte reads and writes keep `const void *` and a size, since they take untyped bytes of any object. `Str` stays std's byte view, with no conversion to or from `Slice<const char>`.
- **A constructor such as `slice::of<T>(p, n)`:** a brace list, `(Slice<int>){ p, n }`, already says it, and the type argument would have to be written anyway.
- **A debugger printer:** gdb and LLDB show a `Slice` as its two public fields, and `p *s.data@s.len` shows the elements. `editors/vscode/debugger/` covers std's types whose fields are private.
- **`Pool`, `Map` and `Set` slices:** their elements are not one contiguous run.
- **The const-type-argument check:** Questions for the User, 1.

---

## Notes

[^public-fields]: `Str` ([lib/std/string.cove:20](lib/std/string.cove#L20)) has public `data` and `len`, and its methods build views with brace lists. The containers (`List`, `Pool`, `Map`) have private fields because they keep rules between their fields (capacity, allocator, the inline flag). A view keeps none, so private fields would only add `len()` and `data()` calls that cost a call at `-O0`, and would forbid the brace list that makes a slice from an array. Rust's `&[T]` and C++'s `std::span` hide their fields behind accessors, since those languages forbid unchecked construction. Cove's std already allows it for `Str`.

[^zero-cost]: Checked while planning (2026-12-06, clang 20, `-O2`) on a prototype `Slice<T>` built by Cove. On x86-64, `long sum(Slice<const int> s)` and `long sum_raw(const int *p, size_t n)` compiled to the same 45 lines of assembly, both reading the pointer from `rdi` and the length from `rsi`. `Slice<int> tail(Slice<int> s) { return s.slice(1, s.len); }` compiled to `lea rax, [rdi + 4]`, `lea rdx, [rsi - 1]`, `ret`. The same `tail` in C compiled for `aarch64-linux-gnu` used `x0`/`x1`, and for `riscv64-linux-gnu` `a0`/`a1`. The System V x86-64 ABI classifies a 16-byte struct of two integer words as two INTEGER eightbytes, and AAPCS64 and the RISC-V psABI pass composites up to two words in registers. Windows x64 would pass it by reference, but std is POSIX only (ROADMAP.md, Open questions, Portability).

[^no-simd]: C++'s `std::span<T>` (dynamic extent) and Rust's `&[T]` are a pointer and a length, passed in two registers under the Itanium C++ ABI and Rust's ABI. Go's slices carry a capacity as a third word. So parity is the layout itself, which the assembly comparison in Verification checks. A `[[bench]]` would measure a forwarding call that the C compiler removes, so this plan adds none.

[^no-implicit]: An implicit conversion would need the checker to know `std::slice`'s `Slice` as a language item, as it knows `Str` for string literals (spec 7.7), plus a conversion rule between two instances. Both are compiler work and a language decision. `as_const()` is a two-word copy that the C compiler removes. If the port finds `.as_const()` noisy, the conversion can be proposed then with that evidence.

[^const-const]: Spec 8.3 says qualifiers count in type arguments, and the prototype showed that `as_const()` called on a `Slice<const int>` returns `struct slice__Slice__const_int`, the same C type: the doubled `const` folds. A `Slice<const int>` search under `tests/run.sh`'s strict flags produced no warning; the copy prints `const typeof(const int) *`.

[^view-const]: A `const Slice<int>` cannot be changed to point at other elements, but its elements are not its own, so they stay writable. That is the meaning of C's `int *const` and of C++'s `const std::span<int>`. Making `at` non-const would make `const Slice<int>` parameters useless without making anything safer, since the struct copies freely.

[^assert-slice]: `Str::slice` checks nothing ("nothing is checked", [lib/std/string.cove:134](lib/std/string.cove#L134)). `Slice` follows `List::at` instead. Its siblings `List`, `SmallList` and `Pool` check element access with a debug `assert`, which costs nothing in a release build and turns an out-of-range index into an abort that names the condition in a debug build. That is the accurate-information rule applied where it is free.

[^sort-kept]: Changing `sort::sort<T>(T *data, size_t n)` to `sort::sort<T>(Slice<T> s)` would break every caller: `tests/std/source/sort_test.cove`, `docs/std/sort.md`'s examples, the tour, `docs/from-c.md`, and the `make bench-compare` harness. A C array would then need a brace list at each call: `sort::sort<int>((Slice<int>){ a, n })` is longer than `sort::sort<int>(a, n)`. Cove has no overloading (spec 8.1: a function name is either generic or not), so both forms cannot share the name `sort::sort`. The method form gains what the change would have gained, and more, since the receiver supplies `T`: `people.as_slice().sort()` against `sort::sort<Person>(people.data(), people.len())`. The internal steps (`heapsort`, `small_sort`, `quicksort`) keep pointers, since they recurse on sub-ranges where a pointer and a length are the natural form.

[^module]: The roadmap names the module `std::slice`. Putting `Slice` in `std::mem` or `std::list` would make `std::sort` import a module it otherwise does not need (allocation, or containers and `grow`'s C file). A leaf module keeps every importer's cost to one generic struct. Spec 3.5 says impl functions are reachable where their module "is passed on by an export line … whole or for a listed name", and the prototype confirmed that `lst::Slice<int>`'s methods worked in a file that imported only the module passing `Slice` on.

---

## Implementation Notes

- **Size:** 68 inserted lines in `lib/std/` (40 in `slice.cove`, 10 in `list.cove`, 7 in `mem/arena.cove`, 11 in `sort.cove`) and 4 changed, within the budget of 75.
- **License header on `tests/std/source/slice_test.cove`:** step 6 called for none, as for test programs, but CLAUDE.md lists `tests/std/source/` among the source files that carry the three-line header, and every other file there has it, so the new test file has it too.
- **The abort tests under `--release`:** step 8 expected the two abort tests to be skipped there. They follow `list_test`'s `at_checks_its_index`, which also runs under `--release`: `test::expect_abort` is called only when `test::debug_checks()` holds, and without the assert `s.at(4)` forms the address one past the end and `s.slice(0, 5)` builds a view it never reads, both defined, so the tests run and pass. The `--release` run has 4 skips, as before this plan.
- **Verification:** the zero-cost check gave `main__sum` and `main__sum_raw` the same 39 lines of assembly apart from their labels, and `main__tail` exactly `lea rax, [rdi + 4]`, `lea rdx, [rsi - 1]`, `ret`. The last two rows of Expected Behaviour were checked by hand: `s.at(1)` on a `Slice<V>` compiles, and `s.sort()` on it gives the bound error the plan quotes.
- **Line numbers of `List::at`'s assert:** `tests/project/test_asserts.sh`, `tests/project/test_std_list.sh`, `docs/build.md`, `docs/spec.md` (twice) and `docs/std/libc.md` quote the line of `List::at`'s and `SmallList::at`'s asserts, which the plan did not list; `make test` failed on the two scripts until they, and the three documents, gave the new lines (89 and 187, from 84 and 179). Invariant: each quotes the line the assert has in `lib/std/list.cove`; nothing else reads them.
- **Audit round 1, `sort()` const:** the plan declared `Slice::sort()` not const, against its own rule that a slice's elements are not its own and std's rule that a method that only reads its receiver is const, so `s.sort()` on a `const Slice<int>` was an error while `*s.at(0) = 4` was not. `sort()` is now const, `sort_test::a_slice_sorts_and_searches` sorts through a `const Slice<int>` (it failed before the change), and `docs/std/slice.md` and `.agents/ssot/slices.md` say so. Invariant: every `Slice` method is const, writes reaching only the elements; no trait requires `sort()`'s constness and every caller passes a receiver a const method accepts.
- **Audit round 1, decision file:** `.agents/ssot/slices.md` filed how the module meets the new-module standard (zero cost, no benchmark) under the user's decisions, as Documentation Impact said; it is this plan's choice, so it moved to Plan choices, and Decisions keeps only that the module is held to the standard.
- **Audit final round, the typed-array rule:** the rule `docs/std/README.md` gained said every function taking a typed array uses `Slice<T>`, but `std::text::simdutf`'s `from_utf16_length`, `from_utf16` and `from_utf32` take a pointer and a count after simdutf's C API; the rule now names them beside `std::sort`'s functions. Invariant: the rules of that page describe every std module as it is; moving the binding onto `Slice` is outside this plan.
