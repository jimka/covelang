---
depends-on: [container-indexing]
---

# `at_unchecked` on std's lists and `Deque` — Implementation Plan

## Overview

`c[i]`, `at` and `at_mut` of std's containers check their index in every build. The check makes a 64 × 64 matrix product by index take twice as long on a `List`, and 41% longer on a `Deque`. A `List` and a `SmallList` have an unchecked form, `list.data()[i]`, which no build checks. A `Deque` and a `SegmentedList` have none.

This plan adds `at_unchecked(i)` and `at_unchecked_mut(i)` to all four, `List`, `SmallList`, `SegmentedList` and `Deque`, in [lib/std/list.cove](../lib/std/list.cove) and [lib/std/deque.cove](../lib/std/deque.cove). Debug builds `assert` the index. Release builds check nothing. Nothing changes in `src/`, and no existing method changes.

**Budget (hard), net growth of `lib/`:** **38** code lines (36 in the trial), **325** with comments and blank lines (309 in the trial). `src/` grows by 0. `docs/api/` is generated and not counted.

Line numbers are those of `feature/container-indexing` at `de9859757`. If a later branch has moved a line, find the place by the text named beside it.

---

## Architecture Decisions

Three decisions are the user's (2026-12-27):

- **The direction:** "Unchecked variants is a good option." The answer was to a suggestion of a clearly named method such as `at_unchecked(i)`.
- **The return value:** "Ok, keep the pointer, same as at." So `at_unchecked` returns the element's address as `at` does, and `*c.at_unchecked(i)` is the element. The writable form returns a `T *` as `at_mut` does.[^by-value]
- **The types:** "Yes, add them to List and SmallList too." So all four containers with `[i]` have the methods.

Everything else below is a choice of this plan, the names among them.

### Which form to use

`c[i]` stays the usual form on every type. The others are for an index already proven, where a measurement shows the check:

| Type | Unchecked forms |
|---|---|
| `Slice`, `Str` | `s.data[i]`, as today |
| `List`, `SmallList` | `*list.at_unchecked(i)`, **new**; `list.data()[i]`, as today |
| `SegmentedList`, `Deque` | `*c.at_unchecked(i)`, **new** |

`data()[i]` stays. It runs as fast as `at_unchecked` ([the addendum](#addendum-measurements)), but no build checks its index. The documents give the choice in one sentence: use `at_unchecked(i)` to reach one element by a proven index, as debug builds still check it, and `data()` where the code needs the pointer itself, such as for a call to C.

For work on whole rows, neither is the best form. A slice of each row, taken once before the inner loop, is as fast or faster: 8 times as fast on a `SmallList`, and nearly 6 times on a `Deque` through `as_slices()`.

`Slice` and `Str` get no method, since `data` is a public field there.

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

In `impl<T> List<T>`, `impl<T, C> SmallList<T, C>`, `impl<T> SegmentedList<T>` and `impl<T> Deque<T>`:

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

`list.cove`, after the `_at_mut` of `List`:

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
     * An add; debug builds add a compare.
     *
     * Example:
     * ```cove
     * import std::libc::assert;
     * import std::list { List };
     *
     * const int cents[] = { 250, 100, 900 };
     * const size_t cheapest_first[] = { 1, 0, 2 };    // each below the 3 prices
     * List<int> prices = {};
     * defer prices.free();
     * list::Error e = prices.extend(cents);
     * assert(!e.failed());
     *
     * int sum = 0;
     *
     * for (size_t i = 0; i < 2; i++) {
     *     sum += *prices.at_unchecked(cheapest_first[i]);
     * }
     *
     * assert(sum == 350);
     * ```
     */
    inline const T *at_unchecked(size_t i) const {
        assert(i < self._len);    // debug builds only

        return &self._data[i];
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
     * import std::list { List };
     *
     * const size_t votes[] = { 2, 0, 2 };    // each below the 3 counts
     * List<int> counts = {};
     * defer counts.free();
     * list::Error e = counts.resize(3, 0);
     * assert(!e.failed());
     *
     * for (size_t i = 0; i < 3; i++) {
     *     *counts.at_unchecked_mut(votes[i]) += 1;
     * }
     *
     * assert(counts[0] == 1 && counts[2] == 2);
     * ```
     */
    inline T *at_unchecked_mut(size_t i) {
        assert(i < self._len);    // debug builds only

        return &self._data[i];
    }
````

`list.cove`, after the `_at_mut` of `SmallList`. `data()` finds the inline elements or the block on the heap:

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
     * As much as `data()` and an add; debug builds add a compare.
     *
     * Example:
     * ```cove
     * import std::libc::assert;
     * import std::list { SmallList, Cap4 };
     *
     * const int sides[] = { 3, 4, 5 };
     * SmallList<int, Cap4> triangle = {};
     * defer triangle.free();
     * list::Error e = triangle.extend(sides);
     * assert(!e.failed());
     *
     * size_t last = triangle.len() - 1;    // below len(), as the list is not empty
     * assert(*triangle.at_unchecked(last) == 5);
     * ```
     */
    inline const T *at_unchecked(size_t i) const {
        assert(i < self._len);    // debug builds only

        return &self.data()[i];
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
     * import std::list { SmallList, Cap4 };
     *
     * SmallList<int, Cap4> lives = {};
     * defer lives.free();
     * list::Error e = lives.resize(2, 3);    // two players with three lives each
     * assert(!e.failed());
     *
     * *lives.at_unchecked_mut(1) -= 1;    // 1 is below the length, 2
     * assert(lives[0] == 3 && lives[1] == 2);
     * ```
     */
    inline T *at_unchecked_mut(size_t i) {
        assert(i < self._len);    // debug builds only

        return &self.data_mut()[i];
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

1. **Tests first.** Add the tests of `## Expected Behaviour`: eight at the end of [tests/std/source/list_test.cove](../tests/std/source/list_test.cove), and four each to [tests/std/source/deque_test.cove](../tests/std/source/deque_test.cove), after `an_empty_deques_at_checks_its_index` (line 341), and to [tests/std/source/segmented_list_test.cove](../tests/std/source/segmented_list_test.cove), after `an_empty_lists_at_checks_its_index` (line 461). Check: `cove test` in `tests/std` fails, as the methods do not exist.

    A test that expects a message with its own line number, such as `deque_test.cove:344`, must keep that line. So add the new tests after all of those, or correct the numbers.
2. **`lib/std/deque.cove`.** Add `import std::libc::assert;` after `import std::libc::string;` (line 34). Add the two methods after `_at_mut` (line 470).
3. **`lib/std/list.cove`.** Add the same import after line 36. Add two methods after each of the file's three `_at_mut`: `List`'s (line 600), `SmallList`'s (line 1663) and `SegmentedList`'s (line 2772). Start from the last, so that the line numbers hold.
4. `make PROFILE=release` once in the worktree, then `make PROFILE=release api-docs`. Check: `make test ONLY='std* api* fmt/std'`. Check the budget with `git diff --numstat -- lib src`.
5. **Documents,** as `## Documentation Impact` lists them. Check: `make test ONLY='docs* api* site'`.
6. **Decisions,** in `.agents/ssot/`, as the same section lists them.
7. `make test` in full, once, before the branch is done. If other branches are stacked on this one, run it once on the tip instead. `make test-checked` is not needed, as nothing under `src/` changes.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `lib/std/deque.cove`, `lib/std/list.cove` |
| Modify | `tests/std/source/list_test.cove`, `segmented_list_test.cove`, `deque_test.cove` |
| Regenerate | `docs/api/` |
| Modify | `docs/std/deque.md`, `docs/std/list.md`, `docs/std/README.md` |
| Modify | `docs/conventions/types-and-declarations.md`, `docs/from-c/text-memory-and-containers.md` |
| Modify | `docs/rationale/arrays-as-slices.md`, `heaps-and-deques.md`, `lists-and-slices.md` |
| Modify | `.agents/ssot/array-slices.md`, `containers.md`, `element-access.md`, `deques.md`, `README.md` |

---

## Expected Behaviour

All rows are automatic tests, on each of the four containers: a `List`, a `SmallList` inline and on the heap, a `SegmentedList` of several shelves, and a `Deque` whose elements wrap.

| Call | Debug build, or release with `-UNDEBUG` | Release build |
|---|---|---|
| `at_unchecked(i)`, `i` below `len()`, on a `const` container | the address `at(i)` gives | the same |
| `at_unchecked_mut(i)`, `i` below `len()` | the address `at_mut(i)` gives | the same |
| `at_unchecked(len())` | aborts: `at_unchecked: assertion failed: i < self._len` | the address of the next slot; no check |
| `at_unchecked_mut(len())` | aborts: `at_unchecked_mut: assertion failed: i < self._len` | the same |

The release tests ask for a slot that is inside the block, or inside the `SmallList` itself, and past the elements. They compare its address and never read it, so they are safe under UBSan.

In `list_test.cove`:

```cove
[[test]] void at_unchecked_gives_the_element_of_at() {
    List<int> v = three_digits();
    defer v.free();
    const List<int> *view = &v;

    for (size_t i = 0; i < v.len(); i++) {
        test::check(view.at_unchecked(i) == view.at(i));
        test::check(v.at_unchecked_mut(i) == v.at_mut(i));
    }
}

[[test]] void at_unchecked_asserts_its_index_in_debug_builds() {
    if (!test::debug_checks()) {
        test::skip("built without asserts");
    }

    List<int> v = three_digits();
    defer v.free();
    test::expect_abort("at_unchecked: assertion failed: i < self._len");
    (void)v.at_unchecked(3);
}

[[test]] void at_unchecked_mut_asserts_its_index_in_debug_builds() {
    if (!test::debug_checks()) {
        test::skip("built without asserts");
    }

    List<int> v = three_digits();
    defer v.free();
    test::expect_abort("at_unchecked_mut: assertion failed: i < self._len");
    (void)v.at_unchecked_mut(3);
}

[[test]] void at_unchecked_checks_nothing_in_release_builds() {
    if (test::debug_checks()) {
        test::skip("built with asserts");
    }

    List<int> v = {};
    defer v.free();
    test::succeeded(v.reserve(4));
    test::succeeded(v.push(1));
    test::check(v.at_unchecked(1) == v.at(0) + 1);    // a slot of the block past the element, not read
    test::check(v.at_unchecked_mut(1) == v.at(0) + 1);
}

[[test]] void a_small_lists_at_unchecked_gives_the_element_of_at() {
    const bool places[] = { false, true };    // inline, then on the heap

    for (size_t k = 0; k < 2; k++) {
        SmallList<int, Cap4> v = small_zero_to_three(places[k]);
        defer v.free();
        const SmallList<int, Cap4> *view = &v;

        for (size_t i = 0; i < v.len(); i++) {
            test::check(view.at_unchecked(i) == view.at(i));
            test::check(v.at_unchecked_mut(i) == v.at_mut(i));
        }
    }
}

[[test]] void a_small_lists_at_unchecked_asserts_its_index_in_debug_builds() {
    if (!test::debug_checks()) {
        test::skip("built without asserts");
    }

    SmallList<int, Cap4> v = small_zero_to_three(true);
    defer v.free();
    test::expect_abort("at_unchecked: assertion failed: i < self._len");
    (void)v.at_unchecked(4);
}

[[test]] void a_small_lists_at_unchecked_mut_asserts_its_index_in_debug_builds() {
    if (!test::debug_checks()) {
        test::skip("built without asserts");
    }

    SmallList<int, Cap4> v = small_zero_to_three(false);
    test::expect_abort("at_unchecked_mut: assertion failed: i < self._len");
    (void)v.at_unchecked_mut(4);
}

[[test]] void a_small_lists_at_unchecked_checks_nothing_in_release_builds() {
    if (test::debug_checks()) {
        test::skip("built with asserts");
    }

    SmallList<int, Cap4> v = {};
    defer v.free();
    test::succeeded(v.push(1));
    test::check(v.at_unchecked(1) == v.at(0) + 1);    // an inline slot past the element, not read
    test::check(v.at_unchecked_mut(1) == v.at(0) + 1);
}
```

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

- `make test ONLY='std* api* fmt/std docs* site'` passes. `std*` runs the three files in debug, in release, in release with asserts, and under UBSan, and also on std's other targets.
- `git diff --stat <base> -- src` prints nothing.
- `grep -n '_at_unchecked' lib/std/*.cove` prints nothing.

---

## Documentation Impact

Every place below says or keeps three things: `c[i]` is the usual form; a wrong index to `at_unchecked` reads or writes outside memory in a release build; and a slice of each row beats it for matrix work.

- [docs/std/list.md:123](../docs/std/list.md#L123), the item that ends with "`list.data()[i]` on a `List` or a `SmallList` checks nothing": add `at_unchecked` and `at_unchecked_mut` on all three lists, and the sentence of _Which form to use_ that chooses between them and `data()`.
- [docs/std/deque.md:115](../docs/std/deque.md#L115), the item on `d[i]`: the same for a `Deque`, naming the runs of `as_slices()` for work on a range.
- [docs/std/README.md:133](../docs/std/README.md#L133): add `at_unchecked_mut` to the list of `_mut` twins and `at_unchecked` to the plain names.
- [docs/conventions/types-and-declarations.md:28](../docs/conventions/types-and-declarations.md#L28): "Write `s.data[i]`, or `list.data()[i]`, only where the index is proven and a measurement shows the check" becomes "Write `s.data[i]` on a slice, or `*c.at_unchecked(i)` on a container, only where …". Keep the advice on row slices that follows it.
- [docs/from-c/text-memory-and-containers.md:41](../docs/from-c/text-memory-and-containers.md#L41): `v.data()[i]` where the index is proven becomes `*v.at_unchecked(i)`.
- [docs/rationale/arrays-as-slices.md](../docs/rationale/arrays-as-slices.md):
    - After the paragraph at line 135, add the rule and table of _Which form to use_, and the addendum's table.
    - Remove two "Not chosen" items, which this plan reverses: line 149, "An unchecked `List::at` beside a checked `list[i]`", and line 151, "An unchecked read by index for a `Deque` and a `SegmentedList`".
    - Add one "Not chosen" item: `at_unchecked` returning the element by value, for the reason in the note on it below.
- [docs/rationale/heaps-and-deques.md:23](../docs/rationale/heaps-and-deques.md#L23) and [docs/rationale/lists-and-slices.md:30](../docs/rationale/lists-and-slices.md#L30): one sentence each, naming `at_unchecked`.
- `.agents/ssot/array-slices.md`:
    - Under Decisions, the user's three sentences of 2026-12-27, with what each decided: "Unchecked variants is a good option.", "Ok, keep the pointer, same as at." (by value was considered and not chosen) and "Yes, add them to List and SmallList too."
    - Under plan choices, a list "From plan `unchecked-access` (2026-12-27), not the user's and open to change": the names, the plain `assert` without the caller's line, no method on `Slice` and `Str`, and no unchecked `insert`, `remove` or `swap_remove`.
    - Line 69, "`data()[i]` is the unchecked form": say that `at_unchecked` is the one that debug builds check. Replace the item at line 79, which says that a `Deque` and a `SegmentedList` have no unchecked read.
- `.agents/ssot/element-access.md`: the pair, on all four containers. `.agents/ssot/containers.md`: `at_unchecked` beside the words on `at(i)`. `.agents/ssot/deques.md:18`: the unchecked form beside the 0.40 ns. `.agents/ssot/README.md:68`: "`at_unchecked` on the four containers".
- The spec, the tour and the README's feature list need no change: no rule of the language changes, and `c[i]` stays the form they teach.

---

## Potential Challenges

- **A wrong use in a test or example would be undefined behaviour in release.** Every index in them is below `len()`, but for those of the release tests, which read nothing.
- **Other plans change `list.cove` too.** `std-slice-parameters` is one. Find the places by name, not by line, after a rebase.

---

## Critical Files

- `lib/std/deque.cove` and `lib/std/list.cove`: `at`, `_at`, `at_mut` and `_at_mut` of the four containers.
- `lib/std/pool.cove:308`: the precedent for the `assert`.
- `tests/std/source/pool_test.cove:238`: the precedent for a test of a debug `assert`.
- `docs/conventions/doc-comments.md`: the layout that `api/*` checks.

---

## Non-Goals

- `at_unchecked` on `Slice` or `Str`: `s.data[i]` is there.
- Removing or deprecating `data()[i]`.
- A profile key that turns the checks off: a decision already recorded in the rationale.
- Changing the published benchmarks, `bench/compare`, to `at_unchecked`: they time the usual form.
- Changing any caller in `lib/`: none calls `at` on these containers.

---

## Addendum: Measurements

Release profile, clang 20.1, Ryzen 9 7900, 2026-12-27, with the methods as `## Implementation` gives them. The program was pinned to one core and run ten times. Each run kept the best of 3,000 rounds, 600 for the matrix products. The table gives the lowest of the ten. The machine was doing other work, with a load average of about 10 on 24 threads. Medians lay within 4% of the lowest, so smaller differences mean nothing.

| Work | `c[i]` | `at_unchecked` | Today's other route |
|---|---|---|---|
| **`List`**: random reads in 4,096, each | 0.210 ns | 0.207 ns | `data()[i]`: 0.207 ns |
| the same in 100,000 | 0.409 ns | 0.406 ns | `data()[i]`: 0.404 ns |
| 64 × 64 matrix product | 32.6 µs | 16.9 µs | `data()[i]`: 16.9 µs; row slices: 16.3 µs |
| **`SmallList`**, 8 inline: random reads, each | 0.247 ns | 0.210 ns | `data()[i]`: 0.210 ns |
| on the heap: random reads in 4,096 | 0.280 ns | 0.234 ns | `data()[i]`: 0.234 ns |
| the same in 100,000 | 0.417 ns | 0.409 ns | `data()[i]`: 0.406 ns |
| 64 × 64 matrix product | 165 µs | 138 µs | `data()[i]`: 138 µs; row slices: 17.0 µs |
| **`SegmentedList`**: random reads in 4,096 | 0.637 ns | 0.613 ns | none |
| the same in 100,000 | 0.750 ns | 0.659 ns | none |
| 64 × 64 matrix product | 240 µs | 226 µs | none |
| **`Deque`** that wraps: random reads in 4,096 | 0.344 ns | 0.248 ns | picking the run of `as_slices()`: 0.385 ns |
| the same in 100,000 | 0.522 ns | 0.420 ns | the same: 0.514 ns |
| that does not wrap: 64 × 64 matrix product | 125 µs | 88 µs | row slices of `as_slices()`: 15.4 µs |

A matrix product is best written over row slices on every type that has them. `at_unchecked` is for reads at scattered positions.

---

## Notes

[^by-value]: Returning the element by value, so that `c.at_unchecked(i)` is the element itself, was considered and not chosen. The pointer keeps one shape for `at` and `at_unchecked`, so either can replace the other in a line.

[^twin]: A twin `_at_unchecked(i, file, line)`, like `_at`, could name the caller's line. It would add two methods per type and compile a check that release builds must drop with an `#ifndef NDEBUG`. `Pool` already accepts the plain message.

---

## Implementation Notes

- **Two tests per container for the check, not three.** The plan gives each container two tests that skip in a build without asserts and one that skips in a build with them. `tests/run.sh` fails a run with asserts that skips anything but the tests that mock (`check_std_run`), so the last of the three failed every such run. Instead, each method has one test, `…_checks_its_index_in_debug_builds_only`, which never skips: with asserts it expects the abort, and without them it compares the address of the next slot. `zero_generator_is_reported` in `tests/std/source/random_test.cove` is the precedent. The `SmallList`'s pair covers an inline list and one on the heap.
- **Row slices are not said to win everywhere.** _Which form to use_ calls a slice of each row "as fast or faster". On a `List` the measured difference, 16.3 against 16.9 µs, is within the noise. So the documents say that the two are equally fast there, and that the slices are much faster on a `SmallList` (8 times) and a `Deque` (nearly 6 times). They also say that the timings come from a machine doing other work and are no published benchmark.
- **How long the address stays valid** (audit round 1). The plan's doc comments gave no lifetime for the returned pointer, which `docs/conventions/doc-comments.md` asks for in the `Returns:` item. Each of the eight now has one, the same as the guides give for `at`, and the guides' lists of methods in `docs/std/list.md` and `docs/std/deque.md` name the new pair. No code changed.
- **A wrong index into a `Deque` wraps** (audit round 3). The plan's text says for every container that a wrong index in a release build reads or writes outside the elements or the program's memory. A `Deque` masks the index, so it gives another element or an unused slot of the block, and leaves the block only where the deque has none. The doc comments and the documents now say so.
