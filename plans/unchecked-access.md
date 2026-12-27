---
depends-on: [container-indexing]
---

# `at_unchecked` on `Deque` and `SegmentedList` — Implementation Plan

## Overview

`c[i]`, `at` and `at_mut` of std's containers check their index in every build. A `List` and a `SmallList` keep an unchecked form, `list.data()[i]`. A `Deque` and a `SegmentedList` have none, although the check costs a random read in a `Deque` about 0.09 ns and makes a 64 × 64 matrix product 42% slower.

This plan adds `at_unchecked(i)` and `at_unchecked_mut(i)` to those two types, in [lib/std/deque.cove](../lib/std/deque.cove) and [lib/std/list.cove](../lib/std/list.cove). Debug builds `assert` the index. Release builds check nothing. Nothing changes in `src/`, and no existing method changes.

**Budget (hard), net growth of `lib/`:** **22** code lines (estimate 20), **175** with comments and blank lines (estimate 161). `src/` grows by 0. `docs/api/` is generated and not counted.

Line numbers are those of `feature/container-indexing` at `de9859757`. If a later branch has moved a line, find the place by the text named beside it.

---

## Architecture Decisions

Two decisions are the user's (2026-12-27):

- **The direction:** "Unchecked variants is a good option." The answer was to a suggestion of a clearly named method such as `at_unchecked(i)`.
- **The return value:** "Ok, keep the pointer, same as at." So `at_unchecked` returns the element's address as `at` does, and `*c.at_unchecked(i)` is the element. The writable form returns a `T *` as `at_mut` does.[^by-value]

Everything else below is a choice of this plan, the names and the types among them.

### `Deque` and `SegmentedList` get the methods, the other types get none

The rule: a type whose elements lie side by side has a pointer to them, and subscripting that pointer is its unchecked form. A type whose elements do not has `at_unchecked`.

| Type | Unchecked form |
|---|---|
| `Slice`, `Str` | `s.data[i]`, as today |
| `List`, `SmallList` | `list.data()[i]`, and `list.data_mut()[i]` to write, as today |
| `Deque`, `SegmentedList` | `*c.at_unchecked(i)`, and `*c.at_unchecked_mut(i)` to write, **new** |

On a `List` and a `SmallList`, `at_unchecked` took the same time as `data()[i]` in every measurement ([the addendum](#addendum-measurements)).[^lists]

### The names and shape

The precedent is the pair `at` and `at_mut` ([lib/std/deque.cove:397](../lib/std/deque.cove#L397)). The read-only method is `const` and has the plain name. Its writable twin adds `_mut` at the end, as `as_slice_mut` does: `at_unchecked_mut`, not `at_mut_unchecked`.

### A debug `assert`, without the caller's line

The precedent is `Pool::at` ([lib/std/pool.cove:308](../lib/std/pool.cove#L308)): one `assert` in the body, with the comment `// debug builds only`. A wrong index in a debug build prints this and aborts:

```text
/usr/local/lib/cove/std/deque.cove:<line>: at_unchecked: assertion failed: i < self._len
```

The line is one in std, not the caller's. The message is good enough: it names the method and the broken rule, and a debugger's stack shows the caller. To get the index and the caller's line, write `c[i]` in that place.[^twin] So define no `_at_unchecked`: Cove would call such a method in place of `at_unchecked` ([src/sema/copies.cpp](../src/sema/copies.cpp), `placed_twin`).

### No unchecked `insert`, `remove` or `swap_remove`

Their check is within the noise for `insert` and `remove`. For `push` and `swap_remove` together it is about 0.1 to 0.2 ns, as [the rationale's table](../docs/rationale/arrays-as-slices.md) shows. A loop that needs those can write through `data_mut()` and call `pop()`.

### Mocks and tools need nothing

`at_unchecked` is an ordinary generic method. It has no twin, and no subscript calls it. So mocks, the editor index and Extract function treat it as any other method.

---

## Public API

In `impl<T> Deque<T>` and in `impl<T> SegmentedList<T>`:

```cove
inline const T *at_unchecked(size_t i) const;
inline T *at_unchecked_mut(size_t i);
```

---

## Implementation

The code below was built and run in a copy of `lib/`. Copy it as it is.

`deque.cove`, after `_at_mut`:

````cove
    /**
     * The address of an element, read-only, whose index only debug builds check. In a release build, a wrong
     * index reads outside the elements, or outside the program's memory. `deque[i]`, which every build checks, is the
     * usual form. Use this one only where the index is proven and a measurement shows the check.
     *
     * Parameters:
     * - `i`: the element's index, counted from the front; below `len()`, which debug builds assert.
     *
     * Returns:
     * - `const T *`: the element's address.
     *
     * Cost:
     * An add, a mask and an address computation; debug builds add a compare.
     *
     * Example:
     * ```cove
     * import std::libc::assert;
     * import std::deque { Deque };
     *
     * const size_t order[] = { 2, 0, 1 };    // each below the 3 elements pushed
     * Deque<int> samples = {};
     * defer samples.free();
     *
     * for (int i = 0; i < 3; i++) {
     *     deque::Error e = samples.push_back(i * 10);
     *     assert(!e.failed());
     * }
     *
     * int last = 0;
     *
     * for (size_t i = 0; i < 3; i++) {
     *     last = *samples.at_unchecked(order[i]);
     * }
     *
     * assert(last == 10);
     * ```
     */
    inline const T *at_unchecked(size_t i) const {
        assert(i < self._len);    // debug builds only

        return &self._data[(self._head + i) & (self._cap - 1)];
    }

    /**
     * The address of an element, writable, whose index only debug builds check. In a release build, a wrong
     * index writes outside the elements, or outside the program's memory. `deque[i] = x`, which every build checks, is
     * the usual form.
     *
     * Parameters:
     * - `i`: the element's index, counted from the front; below `len()`, which debug builds assert.
     *
     * Returns:
     * - `T *`: the element's address.
     *
     * Cost:
     * As much as `at_unchecked()`.
     *
     * Example:
     * ```cove
     * import std::libc::assert;
     * import std::deque { Deque };
     *
     * Deque<int> counts = {};
     * defer counts.free();
     * deque::Error e = counts.push_back(1);
     * assert(!e.failed());
     *
     * *counts.at_unchecked_mut(0) += 4;    // 0 is below len(), as the push succeeded
     * assert(counts[0] == 5);
     * ```
     */
    inline T *at_unchecked_mut(size_t i) {
        assert(i < self._len);    // debug builds only

        return &self._data[(self._head + i) & (self._cap - 1)];
    }
````

`list.cove`, after the `_at_mut` of `SegmentedList`:

````cove
    /**
     * The address of an element, read-only, whose index only debug builds check. In a release build, a wrong
     * index reads outside the elements, or outside the program's memory. `list[i]`, which every build checks, is the
     * usual form. Use this one only where the index is proven and a measurement shows the check.
     *
     * Parameters:
     * - `i`: the element's index; below `len()`, which debug builds assert.
     *
     * Returns:
     * - `const T *`: the element's address.
     *
     * Cost:
     * An add, a count of leading zeros, a load from the table, a subtract and a multiply; debug builds
     * add a compare.
     *
     * Example:
     * ```cove
     * import std::libc::assert;
     * import std::list { SegmentedList };
     *
     * const size_t order[] = { 2, 0, 1 };    // each below the 3 elements pushed
     * SegmentedList<int> samples = {};
     * defer samples.free();
     *
     * for (int i = 0; i < 3; i++) {
     *     _, list::Error e = samples.push(i * 10);
     *     assert(!e.failed());
     * }
     *
     * int last = 0;
     *
     * for (size_t i = 0; i < 3; i++) {
     *     last = *samples.at_unchecked(order[i]);
     * }
     *
     * assert(last == 10);
     * ```
     */
    inline const T *at_unchecked(size_t i) const {
        assert(i < self._len);    // debug builds only

        const T *p, _ = _locate(self._shelves._data, i, sizeof(T));

        return p;
    }

    /**
     * The address of an element, writable, whose index only debug builds check. In a release build, a wrong
     * index writes outside the elements, or outside the program's memory. `list[i] = x`, which every build checks, is
     * the usual form.
     *
     * Parameters:
     * - `i`: the element's index; below `len()`, which debug builds assert.
     *
     * Returns:
     * - `T *`: the element's address.
     *
     * Cost:
     * As much as `at_unchecked()`.
     *
     * Example:
     * ```cove
     * import std::libc::assert;
     * import std::list { SegmentedList };
     *
     * SegmentedList<int> counts = {};
     * defer counts.free();
     * _, list::Error e = counts.push(1);
     * assert(!e.failed());
     *
     * *counts.at_unchecked_mut(0) += 4;    // 0 is below len(), as the push succeeded
     * assert(counts[0] == 5);
     * ```
     */
    inline T *at_unchecked_mut(size_t i) {
        assert(i < self._len);    // debug builds only

        T *p, _ = _locate(self._shelves._data, i, sizeof(T));

        return p;
    }
````

---

## Ordered Implementation Steps

Run only the targeted checks named here. Steps 1 to 4 are one commit, step 5 one, step 6 one.

1. **Tests first.** Add the four tests of `## Expected Behaviour` to [tests/std/source/deque_test.cove](../tests/std/source/deque_test.cove), after `an_empty_deques_at_checks_its_index` (line 341), and to [tests/std/source/segmented_list_test.cove](../tests/std/source/segmented_list_test.cove), after `an_empty_lists_at_checks_its_index` (line 461). Check: `cove test` in `tests/std` fails, as the methods do not exist.

    A test that expects a message with its own line number, such as `deque_test.cove:344`, must keep that line. So add the new tests after all of those, or correct the numbers.
2. **`lib/std/deque.cove`.** Add `import std::libc::assert;` after `import std::libc::string;` (line 34). Add the two methods after `_at_mut` (line 470).
3. **`lib/std/list.cove`.** Add the same import after line 36. Add the two methods after the `_at_mut` of `SegmentedList` (line 2772), the third `_at_mut` in the file.
4. `make PROFILE=release` once in the worktree, then `make PROFILE=release api-docs`. Check: `make test ONLY='std* api* fmt/std'`. Check the budget with `git diff --numstat -- lib src`.
5. **Documents,** as `## Documentation Impact` lists them. Check: `make test ONLY='docs* api* site'`.
6. **Decisions,** in `.agents/ssot/`, as the same section lists them.
7. `make test` in full, once, before the branch is done. If other branches are stacked on this one, run it once on the tip instead. `make test-checked` is not needed, as nothing under `src/` changes.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `lib/std/deque.cove`, `lib/std/list.cove` |
| Modify | `tests/std/source/deque_test.cove`, `tests/std/source/segmented_list_test.cove` |
| Regenerate | `docs/api/` |
| Modify | `docs/std/deque.md`, `docs/std/list.md`, `docs/std/README.md` |
| Modify | `docs/conventions/types-and-declarations.md` |
| Modify | `docs/rationale/arrays-as-slices.md`, `docs/rationale/heaps-and-deques.md` |
| Modify | `.agents/ssot/array-slices.md`, `element-access.md`, `deques.md`, `README.md` |

---

## Expected Behaviour

All rows are automatic tests. The deque holds 4 elements that wrap in a block of 16.

| Call | Debug build, or release with `-UNDEBUG` | Release build |
|---|---|---|
| `at_unchecked(i)`, `i` below `len()`, on a `const` container | the address `at(i)` gives | the same |
| `at_unchecked_mut(i)`, `i` below `len()` | the address `at_mut(i)` gives | the same |
| `at_unchecked(len())` | aborts: `at_unchecked: assertion failed: i < self._len` | the address of the next slot; no check |
| `at_unchecked_mut(len())` | aborts: `at_unchecked_mut: assertion failed: i < self._len` | the same |

The release tests ask for a slot that is inside the block and past the elements. They compare its address and never read it, so they are safe under UBSan.

In `deque_test.cove`:

```cove
[[test]] void at_unchecked_gives_the_element_of_at() {
    Deque<int> d = ring_of_16(RING - 2, 4);    // two elements at the end of the block, two at its start
    defer d.free();
    const Deque<int> *view = &d;

    for (size_t i = 0; i < d.len(); i++) {
        test::check(view.at_unchecked(i) == view.at(i));
        test::check(d.at_unchecked_mut(i) == d.at_mut(i));
    }
}

[[test]] void at_unchecked_asserts_its_index_in_debug_builds() {
    if (!test::debug_checks()) {
        test::skip("built without asserts");
    }

    Deque<int> d = ring_of_16(RING - 2, 4);
    defer d.free();
    test::expect_abort("at_unchecked: assertion failed: i < self._len");
    (void)d.at_unchecked(4);
}

[[test]] void at_unchecked_mut_asserts_its_index_in_debug_builds() {
    if (!test::debug_checks()) {
        test::skip("built without asserts");
    }

    Deque<int> d = ring_of_16(RING - 2, 4);
    defer d.free();
    test::expect_abort("at_unchecked_mut: assertion failed: i < self._len");
    (void)d.at_unchecked_mut(4);
}

[[test]] void at_unchecked_checks_nothing_in_release_builds() {
    if (test::debug_checks()) {
        test::skip("built with asserts");
    }

    Deque<int> d = ring_of_16(RING - 2, 4);
    defer d.free();
    test::check(d.at_unchecked(4) == d.at(3) + 1);    // a slot of the block past the elements, not read
    test::check(d.at_unchecked_mut(4) == d.at(3) + 1);
}
```

In `segmented_list_test.cove`:

```cove
[[test]] void at_unchecked_gives_the_element_of_at() {
    SegmentedList<int> s = zero_to(BOUNDARIES);
    defer s.free();
    const SegmentedList<int> *view = &s;

    for (size_t i = 0; i < s.len(); i++) {
        test::check(view.at_unchecked(i) == view.at(i));
        test::check(s.at_unchecked_mut(i) == s.at_mut(i));
    }
}

[[test]] void at_unchecked_asserts_its_index_in_debug_builds() {
    if (!test::debug_checks()) {
        test::skip("built without asserts");
    }

    SegmentedList<int> s = zero_to(1);
    defer s.free();
    test::expect_abort("at_unchecked: assertion failed: i < self._len");
    (void)s.at_unchecked(1);
}

[[test]] void at_unchecked_mut_asserts_its_index_in_debug_builds() {
    if (!test::debug_checks()) {
        test::skip("built without asserts");
    }

    SegmentedList<int> s = zero_to(1);
    defer s.free();
    test::expect_abort("at_unchecked_mut: assertion failed: i < self._len");
    (void)s.at_unchecked_mut(1);
}

[[test]] void at_unchecked_checks_nothing_in_release_builds() {
    if (test::debug_checks()) {
        test::skip("built with asserts");
    }

    SegmentedList<int> s = zero_to(1);
    defer s.free();
    test::check(s.at_unchecked(1) == s.at(0) + 1);    // a slot of the block past the elements, not read
    test::check(s.at_unchecked_mut(1) == s.at(0) + 1);
}
```

The doc comments' examples run too, in `api/examples`.

---

## Verification

- `make test ONLY='std* api* fmt/std docs* site'` passes. `std*` runs both files in debug, in release, in release with asserts, and under UBSan, and also on std's other targets.
- `git diff --stat <base> -- src` prints nothing.
- `grep -n '_at_unchecked' lib/std/*.cove` prints nothing.

---

## Documentation Impact

- [docs/std/deque.md:115](../docs/std/deque.md#L115), the item on `d[i]`: add that `*d.at_unchecked(i)` and `*d.at_unchecked_mut(i)` are for an index already proven, that only debug builds check it, and that a wrong one reads or writes outside memory in a release build. For work on a whole row or range, name `as_slices()` as the faster form.
- [docs/std/list.md:123](../docs/std/list.md#L123), the item that ends with `list.data()[i]`: add the same for a `SegmentedList`.
- [docs/std/README.md:133](../docs/std/README.md#L133): add `at_unchecked_mut` to the list of `_mut` twins and `at_unchecked` to the plain names.
- [docs/conventions/types-and-declarations.md:28](../docs/conventions/types-and-declarations.md#L28): the item that allows `s.data[i]` and `list.data()[i]` "only where the index is proven and a measurement shows the check" also names `*d.at_unchecked(i)` on a `Deque` or a `SegmentedList`.
- [docs/rationale/arrays-as-slices.md](../docs/rationale/arrays-as-slices.md):
    - After the paragraph at line 135, add the rule and table of the first decision above, and the `Deque` and `SegmentedList` rows of the addendum.
    - Remove the "Not chosen" item at line 151, "An unchecked read by index for a `Deque` and a `SegmentedList`". This plan reverses it.
    - Keep the item at line 149, on `List::at`, and make it cover `at_unchecked` on a `List` and a `SmallList`: `data()[i]` is as fast.
- [docs/rationale/heaps-and-deques.md:23](../docs/rationale/heaps-and-deques.md#L23): one sentence naming `at_unchecked`.
- `.agents/ssot/array-slices.md`: under Decisions, the user's two sentences of 2026-12-27, "Unchecked variants is a good option." and "Ok, keep the pointer, same as at.", with what each decided, and that returning the element by value was considered and not chosen. Under plan choices, a list "From plan `unchecked-access` (2026-12-27), not the user's and open to change" with the names, the two types, the plain `assert`, and no unchecked `insert`, `remove` or `swap_remove`. Replace the item at line 79, which says that the two types have no unchecked read.
- `.agents/ssot/element-access.md`: the pair, in the `Deque` and `SegmentedList` paragraphs. `.agents/ssot/deques.md:18`: the unchecked form beside the 0.40 ns. `.agents/ssot/README.md:68`: "`at_unchecked` on a `SegmentedList` and a `Deque`".
- The spec, the tour, `docs/from-c/` and the README's feature list need no change: no rule of the language changes, and `c[i]` stays the form they teach.

---

## Potential Challenges

- **A wrong use in a test or example would be undefined behaviour in release.** Every index in them is below `len()`, but for the two release tests, which read nothing.
- **Other plans change `list.cove` too.** `std-slice-parameters` is one. Find the places by name, not by line, after a rebase.

---

## Critical Files

- `lib/std/deque.cove` and `lib/std/list.cove`: `at`, `_at`, `at_mut` and `_at_mut` of `Deque` and `SegmentedList`.
- `lib/std/pool.cove:308`: the precedent for the `assert`.
- `tests/std/source/pool_test.cove:238`: the precedent for a test of a debug `assert`.
- `docs/conventions/doc-comments.md`: the layout that `api/*` checks.

---

## Non-Goals

- `at_unchecked` on `List`, `SmallList`, `Slice` or `Str`: `data()[i]` and `data[i]` are as fast.
- A profile key that turns the checks off: a decision already recorded in the rationale.
- Changing the published benchmarks, `bench/compare`, to `at_unchecked`: they time the usual form.
- Changing any caller in `lib/`: none calls `at` on a `Deque` or a `SegmentedList`.

---

## Addendum: Measurements

Release profile, clang 20.1, Ryzen 9 7900, 2026-12-27. The program was pinned to core 11 and run ten times. Each run kept the best of 3,000 rounds, 600 for the matrix products. The table gives the lowest of the ten. The machine was doing other work, with a load average of 6 to 9 on 24 threads. Medians lay within 4% of the lowest. A second set of ten on core 9, for `SegmentedList` and `Deque`, gave lowest times within 1.3% of these. Differences under about 4% mean nothing.

| Work | `c[i]` | `at_unchecked` | Today's other route |
|---|---|---|---|
| `List`: random reads in 4,096, each | 0.204 ns | 0.204 ns | `data()[i]`: 0.204 ns |
| `List`: random reads in 100,000, each | 0.404 ns | 0.404 ns | `data()[i]`: 0.404 ns |
| `List`: 64 × 64 matrix product | 32.5 µs | 16.4 µs | `data()[i]`: 16.5 µs; row slices: 15.9 µs |
| `SmallList` on the heap: random reads in 4,096 | 0.274 ns | 0.231 ns | `data()[i]`: 0.231 ns |
| the same in 100,000 | 0.409 ns | 0.406 ns | `data()[i]`: 0.404 ns |
| `SmallList`: matrix product | 162 µs | 136 µs | `data()[i]`: 136 µs; row slices: 16.8 µs |
| **`SegmentedList`**: random reads in 4,096 | 0.624 ns | 0.603 ns | none |
| the same in 100,000 | 0.743 ns | 0.638 ns | none |
| `SegmentedList`: matrix product | 236 µs | 221 µs | none |
| **`Deque`** that wraps: random reads in 4,096 | 0.331 ns | 0.242 ns | picking the run of `as_slices()`: 0.371 ns |
| the same in 100,000 | 0.500 ns | 0.406 ns | the same: 0.498 ns |
| `Deque` that does not wrap: matrix product | 122 µs | 86 µs | row slices of `as_slices()`: 15.1 µs |

A matrix product is best written over row slices on every type that has them. `at_unchecked` is for reads at scattered positions, where a `Deque` and a `SegmentedList` have no other fast route.

---

## Notes

[^by-value]: Returning the element by value, so that `c.at_unchecked(i)` is the element itself, was considered and not chosen. The pointer keeps one shape for `at` and `at_unchecked`, so either can replace the other in a line.

[^lists]: One name on all four containers was considered. It would add about 160 lines to `lib/` for a second way to write `data()[i]`. What it would gain is the debug `assert`, which `data()[i]` lacks. The methods can be added later without changing anything here.

[^twin]: A twin `_at_unchecked(i, file, line)`, like `_at`, could name the caller's line. It would add two methods per type and compile a check that release builds must drop with an `#ifndef NDEBUG`. `Pool` already accepts the plain message.
