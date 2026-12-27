---
depends-on: [str-indexing]
---

# `list[i]` and `list[a:b]` on a `List` — Implementation Plan

## Overview

`List<T>` gets the subscripts that `Slice` and `Str` have. `list[i]` is element `i`, to read or to change, and `list[a:b]` is a slice of the elements from `a` up to `b`. Both check in every build, and a failure names the caller's line. `List::at` and `List::at_mut` get the same check.

Today `list[i]` is an error. `list.at(9)` past the end names a line of `lib/std/list.cove`, and a release build does not check it.

The work is in the checker, where `s[i]` becomes a call of std's method ([src/sema/check_expr.cpp:2426](../src/sema/check_expr.cpp#L2426)), and in [lib/std/list.cove](../lib/std/list.cove).

**Budget (hard), net growth, lines added minus lines removed:**

| Part | Code lines | With comments and blank lines |
|---|---|---|
| `src/` | **25** (estimate 15) | **45** |
| `lib/` | **20** (estimate 14) | **90** |

`docs/api/` is generated and not counted. If `src/` passes its limit, stop and report: the design is then wrong.

Line numbers are those of `feature/str-indexing` at `6991c0ad3`.

---

## Architecture Decisions

User decisions this plan rests on:

- `list[i]` works and is checked in every build, as on a `Slice` and a `Str` (2026-12-27).
- `List::at` keeps its debug `assert` only until `List` has `[]` (2026-12-10). So `at` changes here.
- `[]` does not auto-deref (2026-12-10).

The rest are choices of this plan.

### `List` takes the path of `Slice` and `Str`

The precedent is `index_type` and `sub_slice_type` in [check_expr.cpp](../src/sema/check_expr.cpp#L2328), which turn a subscript into a call of a std method. Everything after them works on that call: `?.` chains, `&list[i]`, `list[i]++`, `list[i].field`, `sizeof list[i]`, copies of generics, the editor index, `cove query` and quick fixes.

The rule that changes is "a type with std's subscripts is a view". A `List` owns its elements, so it is not one. `is_std_view` has four readers, and all four must take a `List` too:

| Reader | What it asks |
|---|---|
| `index_type`, `sub_slice_type` | is the subscript a call of a std method, and which |
| `placed_twin`, [src/sema/copies.cpp:1013](../src/sema/copies.cpp#L1013) | does the call get its file and line |
| `for_addresses`, [src/sema/extract.cpp:698](../src/sema/extract.cpp#L698) | is the call one that keeps no address |

So `is_std_view` is replaced by `std_subscript(type)`, which answers `None`, `View` or `Container`. `is_std_view` is removed, so no reader can ask the old question.[^structural]

### `const` on the list decides between `at` and `at_mut`

A subscript of a view calls `at`. A subscript of a container calls `at_mut`, or `at` when the list is `const`. The checker knows the type of the expression before `[`, with its qualifiers, so the choice is exact and needs no look at how the element is used.

| Written | Type of the list | Calls | Element |
|---|---|---|---|
| `list[i]`, `list[i] = x`, `&list[i]` | `List<int>` | `at_mut` | `int` |
| `(*p)[i]`, with `const List<int> *p` | `const List<int>` | `at` | `const int` |
| `self.items[i]` in a const method | `const List<int>` | `at` | `const int` |
| `make()[i]`, the result of a call | `List<int>` | `at_mut`, on a copy of the struct | `int` |
| `names[i]`, with `List<const char *>` | not `const` | `at_mut` | `const char *`, which may be replaced |

This is C's own rule for arrays: an element of a `const` array is `const`. A `Slice` differs, since a view's element type alone decides. `const Slice<int> s` still allows `s[0] = 1`.

Reading through `at_mut` costs nothing: it compiles to the same code as `at`.

### `list[a:b]` is a sub-slice of the list's slice

`list[a:b]` becomes `list.as_slice_mut()[a:b]`, or `list.as_slice()[a:b]` on a `const` list. An array takes the same way: it is converted to a slice first, then sliced. The existing code does the rest, and `List` needs no new method for it.

- The result is a `Slice<T>`, or a `Slice<const T>` from a `const` list.
- The message for wrong bounds speaks of the slice, as it does for an array: `main.cove:12: range 2:9 is not within a slice of length 6`.
- `list[:]` is the whole list as a slice. So `sum(list[:])` passes a list to a function that takes a slice.

The slice is valid until the list grows or is freed, as `as_slice()`, `at()` and `&list[i]` are. Cove does not check that, and the documents say so.[^sub-slices]

### `List::at` and `at_mut` check in every build

`at(i)`, `at_mut(i)` and `list[i]` are one operation. Each method gets a twin, `_at` and `_at_mut`: the method Cove calls in its place, with the call's file and line added. They report through std::slice's `_index_failed`, with `"a List"`:

```text
main.cove:12: index 9 is past the end of a List of length 3
```

`list.data()[i]` and `list.data_mut()[i]` are the unchecked forms, for an index already proven.

**Effect on the most common case.** A loop `for (size_t i = 0; i < list.len(); i++)` over `list[i]` costs nothing, since clang removes the check and still vectorizes the loop. An index that clang cannot prove costs a compare:[^measured]

| Work | Unchecked | Checked |
|---|---|---|
| sum of 4,096 `uint32_t` up to `len()` | 412 ns | 412 ns |
| random reads by indices from an array, in L1 cache, each | 0.17 to 0.19 ns | 0.22 to 0.26 ns |
| random reads by indices from another `List`, both checked, each | 0.16 ns | 0.40 ns |
| random reads over 64 MiB, each | 6.7 to 7.2 ns | 7.1 to 7.7 ns |
| 64 × 64 matrix product, `m[row * 64 + column]` | 16.2 µs | 30.7 µs |
| the same product over row slices, `m[row * 64:(row + 1) * 64]` | 15.1 µs | 15.0 µs |
| insertion sort of 256 by swaps | 4.7 µs | 4.7 µs |
| `push` of the sum of the last two, 4,096 times | 3.6 µs | 3.6 µs |
| binary search, per key | 8.3 to 9.0 ns | 8.3 to 8.4 ns |

The matrix product loses its vector code to a check inside the innermost loop. A slice of the row, taken once before that loop, gets it back.

### `Pool` keeps its unchecked access

`Pool` is std's only caller of `List::at` and `at_mut`, on three lines. The user decided that a pool checks a handle with a debug `assert` only. So `Pool` gets its own `assert` and indexes `data()` ([lib/std/pool.cove:306](../lib/std/pool.cove#L306), 338 and 429). Its release code does not change. Its debug message now names `pool.cove` and `at`, where it named `List`'s.[^pool-cost]

`Heap`, `sort` and the other modules use `data()` or a slice's `data`, and do not change.

---

## Public API

In [lib/std/list.cove](../lib/std/list.cove), in `impl<T> List<T>`:

```cove
inline const T *at(size_t i) const;                                       // now checked in every build
inline const T *_at(size_t i, const char *file, int line) const;          // new
inline T *at_mut(size_t i);                                               // now checked in every build
inline T *_at_mut(size_t i, const char *file, int line);                  // new
```

In [src/sema/types.h](../src/sema/types.h), in place of `is_std_view`:

```cpp
/** Whose methods `[i]` and `[a:b]` on a type call (spec 7.14): none's, a view's or a container's. */
enum class StdSubscript : uint8_t { None, View, Container };

/** View for std's `Slice<T>` and `Str`, Container for its `List<T>`, which owns its elements; else None. */
StdSubscript std_subscript(const SemType *type);
```

---

## Implementation

`std_subscript`, in [src/sema/types.cpp:1248](../src/sema/types.cpp#L1248). It takes a null type, as `is_std_view` does:

```cpp
StdSubscript std_subscript(const SemType *type) {
    if (is_std_str(type) || slice_element(type) != nullptr) {
        return StdSubscript::View;
    }

    bool list = type != nullptr && type->kind == SemKind::Tag && is_std(type->tag->sym, "std::list", "List");

    return list ? StdSubscript::Container : StdSubscript::None;
}
```

One helper in the anonymous namespace of `check_expr.cpp` picks the method. Both subscripts use it:

```cpp
/** The method that a subscript of `type` calls: `name`, or its `_mut` twin on a container that is not const. */
std::string subscript_method(const SemType *type, const std::string &name) {
    bool writable = std_subscript(type) == StdSubscript::Container && (type->quals & QUAL_CONST) == 0;

    return writable ? name + "_mut" : name;
}
```

In `index_type`, the test becomes `std_subscript(lhs) != StdSubscript::None`, and the member's name `subscript_method(lhs, "at")` in place of `"at"`.

In `sub_slice_type`, a list becomes its slice before anything else is looked at:

```cpp
const SemType *object = check_expr(expr->lhs);

// A container's part is its slice's. Out of scope, the error below names the import.
if (std_subscript(object) == StdSubscript::Container && impl_in_scope(*_at.module, *object->tag->sym->module)) {
    make_view(expr->lhs, nullptr, subscript_method(object, "as_slice"), "", expr->loc);
    object = expr->lhs->sem;
}
```

`make_view` ([check_expr.cpp:2231](../src/sema/check_expr.cpp#L2231)) already makes and checks such a call. With a null `found`, checking the call finds the method by its name. Extend its doc comment to say so.

`takes` becomes `array || std_subscript(object) != StdSubscript::None`. The rest of the function stays. Where the list's impls are not in scope, `home` is `std::list`, so the existing error and quick fix name that import.

A twin in `List`:

```cove
inline T *_at_mut(size_t i, const char *file, int line) {
    if (i >= self._len) {
        slice::_index_failed(i, self._len, "a List", file, line);
    }

    return &self._data[i];
}
```

`at_mut(i)` returns `self._at_mut(i, "", 0)`. `at` and `_at` are alike, const, and return a `const T *`. This was tried in a copy of `lib/` with today's compiler.

---

## Ordered Implementation Steps

Run only the targeted checks named here. The full runs come once, at the end of the chain. Each group is one commit.

**A. One answer to which types have std's subscripts** (no change of behaviour)

1. Replace `is_std_view` by `std_subscript` in `types.h` and `types.cpp`, without the `List` lines, and change its four readers. Update their comments. Check: `grep -rn is_std_view src` finds nothing.
2. `make PROFILE=release`, then `make test ONLY='run/str_subscripts run/*slice* diagnostics/*slice* diagnostics/str_subscripts project/test_extract'` passes.

**B. `List::at` and `at_mut` are checked**

3. In [tests/std/source/list_test.cove:214](../tests/std/source/list_test.cove#L214), change `at_checks_its_index` and `at_mut_checks_its_index` to expect `list_test.cove:<line>: index 0 is past the end of a List of length 0` in every build, without `test::debug_checks()`. Add the other "Methods" rows of `## Expected Behaviour`. Check: they fail, as the message names `list.cove`.
4. In `pool_test.cove`, lines 247 and 260 expect the text of `Pool`'s own assert (step 5).
5. In `pool.cove`, import `std::libc::assert` and rewrite the three lines, each with `assert(h._id.as_size() - 1 < self._slots.len());    // debug builds only` before it. `remove` uses `data_mut()`.
6. In `list.cove`, write the two twins and the two one-line methods, with doc comments laid out as `Slice::at`'s and `_at`'s. In `at`'s and `at_mut`'s, "only debug builds check it" goes. The example of `at` keeps a call of `at`, but its comment about release builds goes.
7. In `std_subscript`, add the `List` lines. `placed_twin` now finds the twins.
8. Two scripts rely on the old assert. In [test_asserts.sh](../tests/project/test_asserts.sh), the program and `at_fails` use a `SmallList<int, Cap8>`, whose `at` keeps its assert. In [test_std_list.sh:28](../tests/project/test_std_list.sh#L28), the loop keeps its `SmallList` case. A `List` case expects `past.cove:<line>: index 0 is past the end of a List of length 0`, with `-DNDEBUG` too.
9. `make PROFILE=release` and `make PROFILE=release api-docs`. Check: `make test ONLY='std* api* fmt/std project/test_asserts project/test_std* gaps/std*'`.

**C. The subscripts**

10. Add the failing tests first:
    - `tests/run/list_subscripts/`, one table-driven program for the grid of `## Expected Behaviour`.
    - `tests/diagnostics/list_subscripts/` for the "Errors" rows.
    - `list_test.cove`: the aborting rows of the grid.
    - [test_slice_scope.sh](../tests/project/test_slice_scope.sh) and [test_index_imports.sh:67](../tests/project/test_index_imports.sh#L67): beside the rows for a `Str`, a module that returns a `List<int>`, used without the import, with `[0]` and with `[0:1]`. The fix is `Import 'std::list'`. `own.cove` in [fixes.py](../tests/project/fixes.py) gets the function.
    - [test_query.sh](../tests/project/test_query.sh) and [test_index.sh](../tests/project/test_index.sh): after `views` in both copies of `made.cove`, add a function that uses `list[0]`, `(*constant)[0]` and `list[1:]`, with the rows for `List::at_mut`, `List::at`, `List::as_slice_mut` and `Slice::slice_from`. `list[1:]` gives two `made` lines at one place, as a comparison of two `String`s does.
    - [test_extract.sh:814](../tests/project/test_extract.sh#L814): a block with a `List`, whose extracted function gets no note about an address that a call keeps, and whose body writes `(*list)[0]`.
11. Add `subscript_method`, and change `index_type` and `sub_slice_type` as `## Implementation` shows. Update their doc comments and that of `made_expr` where they say "view".
12. The error for another type becomes `'[a:b]' takes an array, a slice, a 'Str' or a 'List', not '…' (spec 7.14)`. Update lines 6 to 8 of `tests/diagnostics/sub_slices/expected.txt` and lines 11 and 12 of `tests/diagnostics/str_subscripts/expected.txt`.
13. `make PROFILE=release`, then the checks of `## Verification`, item 1.

**D. Examples and the benchmark**

14. In the doc comments of `lib/`, write `x[i]` for `*x.at(i)` and `*x.at_mut(i)`, and `x[i].f` for `x.at(i).f`, where `x` is a `List`. Nothing else in those files changes. The places are in `list.cove` up to line 1045 (not the examples of `at` and `at_mut` themselves), `sort.cove` 1620, 1621 and 1661, `mem.cove` 240, `heap.cove` 296, 379 and 622, `test.cove` 698, `map.cove` 999 and `mem/arena.cove` 727. The `at` in `cli.cove` 261 and `ops.cove` 286 is a `Slice`'s and stays. Then `list.as_slice()[a:b]` becomes `list[a:b]`, except in the example of `as_slice`.
15. In [bench/compare/source/segmented_test.cove:206](../bench/compare/source/segmented_test.cove#L206), `list_at` reads `std_list.data()[…]`. That is the code the published row measured, so the row stays true.
16. `make PROFILE=release api-docs`. Check: `make test ONLY='api* fmt/std'`.

**E. Documents**, as `## Documentation Impact` lists them. **F. Bookkeeping:** `.agents/ssot/`.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/types.h`, `types.cpp`, `check_expr.cpp`, `copies.cpp`, `copies.h` (a comment), `extract.cpp` |
| Modify | `lib/std/list.cove`, `lib/std/pool.cove` |
| Modify, examples only | `lib/std/sort.cove`, `mem.cove`, `heap.cove`, `test.cove`, `map.cove`, `mem/arena.cove` |
| Modify | `bench/compare/source/segmented_test.cove` |
| Create | `tests/run/list_subscripts/`, `tests/diagnostics/list_subscripts/` |
| Modify | `tests/std/source/list_test.cove`, `pool_test.cove`, `tests/diagnostics/sub_slices/expected.txt`, `tests/diagnostics/str_subscripts/expected.txt` |
| Modify | `tests/project/test_asserts.sh`, `test_std_list.sh`, `test_slice_scope.sh`, `test_index_imports.sh`, `fixes.py`, `test_query.sh`, `test_index.sh`, `test_extract.sh` |
| Regenerate | `docs/api/` |
| Modify | the documents of `## Documentation Impact` |

---

## Expected Behaviour

All rows are automatic tests. `list` is a `List<int>` of 3, 1, 4.

**Methods** (`list_test.cove`, so each runs in debug, in release and under UBSan):

| Call | Result |
|---|---|
| `*list.at(2)`, `*list.at_mut(2) = 5` | 4; the element is 5 |
| `list.at(3)`, `list.at_mut(3)` | aborts: `list_test.cove:<line>: index 3 is past the end of a List of length 3` |
| `list.at(0)` on `List<int> list = {}` | aborts: `index 0 … of length 0` |
| `list.at(list.len() - 1)` on an empty list | aborts: `index 18446744073709551615 … of length 0` |
| `at(3)` after `reserve(8)` | aborts: the length counts, not the capacity |

**The grid** (`tests/run/list_subscripts`):

| Written on | `[i]` read | `[i]` written | `[a:b]`, `[:b]`, `[a:]`, `[:]` |
|---|---|---|---|
| a `List` variable | the element | `=`, `+=`, `++` and `&` work | a `Slice<int>`; a write through it changes the list |
| a `const List`, and `(*p)` with a `const List<int> *p` | the element | an error, below | a `Slice<const int>` |
| `(*p)` with a `List<int> *p` | the element | works | a `Slice<int>` |
| a field, `box.items[0]`, and `b.items[0]` through a pointer | the element | works | the part |
| the same field in a const method, `self.items[0]` | the element | an error, below | a `Slice<const int>` |
| the result of a call | the element; the call runs once | – | the part; the call runs once |
| a null-safe chain, `b?.items[0] ?? -1`, `b` null or not | -1 or the element | – | `b?.items[0:1] ?? list[:]` alike |
| a list of structs, `points[1].y` | the member | `points[1].y = 5` works | the part |
| a list of lists, `rows[1][0]` | the element | works | `rows[1][0:1]` works |
| a list as a parameter of a generic function, `List<T> *l` | the element | works | the part |
| `sizeof list[9]` | `sizeof(int)`, nothing evaluated | – | – |
| an argument of a function-like C macro | the element | – | the part |

`list[i]` past the end and wrong bounds in each form of `[a:b]` abort with the line of the subscript. `list[0:0]` and `list[:]` on an empty list are empty, with no undefined behaviour.

**Errors** (`tests/diagnostics/list_subscripts`):

| Program | Message |
|---|---|
| `c[0] = 1`, `c[0]++` with a `const List<int> c` | `'=' cannot write to an object of type 'const int'`, and the same for `'++'` |
| `int *p = &c[0];`, `Slice<int> s = c[0:1];` | the conversion drops `const` |
| `list[1.5]`, `list[-1]`, `list[-1:]` | the errors for `an index` and `a bound`, as on a slice |
| `list[0:1] = s`, `&list[0:1]` | no lvalue, as for a slice |
| `lp[0:1]` with `List<int> *lp` | `'[a:b]' takes an array, a slice, a 'Str' or a 'List', not 'struct List<int> *'` |
| `small[0]`, `small[0:1]` with a `SmallList` | an error that names `struct SmallList<int, struct Cap4>`, as today |

**Unchanged, pinned by a line in `tests/run/list_subscripts`:** `lp[0]`, with `List<int> *lp`, is the `List` that `lp` points to, as in C.

---

## Verification

1. After step 13: `make test ONLY='std* run/*slice* run/*subscripts diagnostics/*slice* diagnostics/*subscripts diagnostics/std_* diagnostics/const_* gaps/* project/test_slice_scope project/test_index* project/test_query project/test_extract project/test_asserts project/test_std* fmt/std api*'`.
2. After the documents: `make test ONLY='docs/* site'`.
3. **Speed.** Repeat the works of the table under _`List::at` and `at_mut` check in every build_ in a throwaway project outside the repository, in the release profile, with nothing else running. Write them with `list[i]`, and compare with `list.data()[i]`. Put the numbers in the rationale. If the sum up to `len()` is slower than the unchecked one, stop and report.
4. **`Pool` is unchanged:** in a release build, a function that calls `p.at(h)` compiles to the same instructions as before the branch.
5. Count the budget: `git diff --patience --numstat <start> -- src lib`.
6. By hand, in VS Code: completion after `list[0].` offers the element's members, and a subscript without the import offers the quick fix.
7. At the end of the chain, once: `make test`, and `make test-checked` on the tip.

---

## Documentation Impact

Before finishing, search all documents for `is_std_view`, `` or a `Str` `` and `List.*debug`: the previous plan found restated rules on pages that no list named.

| File | Change |
|---|---|
| [docs/spec/7-14-arrays-as-slices.md](../docs/spec/7-14-arrays-as-slices.md) | A paragraph **`List`** after **`Str`**: which method each subscript calls, by the list's `const`; `list[a:b]` as the sub-slice of `as_slice_mut()` or `as_slice()`; std::list's impls must be in scope; the message; `(*p)[i]` for a pointer; the other containers have none. The error's new text. Two rows in the lowering table. |
| [docs/spec/4-member-access-and-auto-deref.md:28](../docs/spec/4-member-access-and-auto-deref.md#L28) | a slice's, a `Str`'s or a `List`'s own subscript; `(*p)[i]` where `p` points to one |
| [docs/spec/7-4-lowering.md:63](../docs/spec/7-4-lowering.md#L63), [docs/std/libc.md:15](../docs/std/libc.md#L15), [docs/build/projects.md:92](../docs/build/projects.md#L92) | the example of a failed assert is `at` on an empty `SmallList` |
| [docs/rationale/arrays-as-slices.md](../docs/rationale/arrays-as-slices.md) | `List` in the opening; why `const` decides; the measured costs, with the row slice; under "Not chosen", choosing `at` or `at_mut` by how the element is used, and an unchecked `at` beside a checked `[]` |
| [docs/rationale/lists-and-slices.md](../docs/rationale/lists-and-slices.md) | Line 40 goes from "Not chosen" and becomes a sentence under Cost. Line 41's "a precondition as for `at(i)`" loses the comparison. Line 12's `List::at` becomes `List`'s `data()[i]`. |
| [docs/std/list.md](../docs/std/list.md) | Lines 117 to 119: `list[i]`, `at`, `at_mut` and `list[a:b]` check in every build and what they print; a `SmallList`'s `at`, and `insert`, `remove` and `swap_remove` of both, in debug builds only; `data()[i]` checks nothing. Line 126: `list[a:b]` and `&list[i]` are valid until the list grows. A new item on order: in `list[0] = f(&list)`, C may take the element's address before it calls `f`, so store the result first when `f` can grow the list. Lines 142 and 324. |
| [docs/std/README.md:134](../docs/std/README.md#L134) | `v[0] = 1` through a `const List<T> *v` is written `(*v)[0] = 1` and is an error, as `*v.at(0) = 1` is |
| [docs/std/pool.md:144](../docs/std/pool.md#L144) | the message names `std::pool`'s own `at`, `at_mut` or `remove` |
| [docs/std/map.md:80](../docs/std/map.md#L80), [docs/std/slice.md:102](../docs/std/slice.md#L102) | `words[i]`; `list[:]` as the short form of `as_slice_mut()` |
| [docs/tour/memory-containers-and-algorithms.md:7](../docs/tour/memory-containers-and-algorithms.md#L7) | `v[i]` reads an element and `v[i] = x` changes one, checked; `v.data()[i]` and `*v.at_mut(i) = x` go |
| [docs/from-c/text-memory-and-containers.md:40](../docs/from-c/text-memory-and-containers.md#L40) | `(*v)[i]`, read-only through a `const List<int> *`; a row for `v.items[i]`, which nothing checks, beside `v[i]` |
| [docs/conventions/types-and-declarations.md:28](../docs/conventions/types-and-declarations.md#L28) | the item names `List` too: write `list[i]`; before an inner loop over a part of a list, take the part as a slice once |
| [docs/rationale/element-access-and-iteration.md:3](../docs/rationale/element-access-and-iteration.md#L3) | one sentence: `v[i]` picks `at` or `at_mut` by the list's `const` |
| [docs/build/editor-index.md:294](../docs/build/editor-index.md#L294), [docs/build/queries.md:39](../docs/build/queries.md#L39), [docs/editors/checking-and-navigation.md](../docs/editors/checking-and-navigation.md), [docs/editors/refactoring.md:93](../docs/editors/refactoring.md#L93), [README.md:87](../README.md#L87) | "a slice, a `Str` or a `List`" |
| [architecture/4-type-checker.md:126](../architecture/4-type-checker.md#L126), [architecture/5-backend.md:81](../architecture/5-backend.md#L81) | `std_subscript`, `subscript_method`, and a list's part through `make_view` |
| [.agents/ssot/array-slices.md](../.agents/ssot/array-slices.md) | the user's decision of 2026-12-27; this plan's choices, marked as such; `List::at` no longer keeps its assert |
| `.agents/ssot/`: `containers.md`, `element-access.md`, `pools.md`, `heaps.md:22`, `diagnostics.md:9`, `README.md` | `List::at` checks in every build; `Pool` has its own assert; the quick fix for `std::list` |

**The Book of Cove.** [plans/book-data-and-memory.md](book-data-and-memory.md) is written before this feature, and this plan does not edit it. Its decision "Reaching an element of a `List` goes through its slice" falls away, and three chapters get simpler. In **Lists**, the table's `list.as_slice()[i]` and `list.as_slice_mut()[i] = 5` become `list[i]` and `list[i] = 5`, and `sum(prices.as_slice())` can be `sum(prices[:])`. In **Freeing it all at once**, `lines.as_slice()[i - 1]` becomes `lines[i - 1]`. In **A to-do list**, `find` returns `&self.tasks[number - 1]`, and the walks no longer need a slice first. Items 2 and 3 of its list of findings are answered, apart from passing a `List` where a slice is wanted. If this plan is implemented first, change those programs before the book is written.

---

## Potential Challenges

- **An element's address does not survive a growth.** `list[0] = f(&list)` writes to freed memory when `f` grows the list and C took the address first. `*list.at_mut(0) = f(&list)` has the same problem today. The documents say it; Cove does not detect it.
- **Older release code that indexed past the end now aborts.** That is the purpose. If a test of std aborts, its caller has a bug: fix it with a test of its own.
- **Inside a method of `List`, `self[0]` is C's subscript of a pointer.** Use `self._data[0]`.
- **A struct that composes a `List`** has its methods by promotion and no `[]`, as one that composes a `Str`.

---

## Critical Files

- [src/sema/check_expr.cpp:2231](../src/sema/check_expr.cpp#L2231) to 2470: `make_view`, `sub_slice_type` and `index_type`.
- [lib/std/slice.cove:104](../lib/std/slice.cove#L104): the methods, twins and doc comments to mirror.
- [plans/implemented/str-indexing.md](implemented/str-indexing.md): the precedent, and its Implementation Notes.
- [.agents/ssot/array-slices.md](../.agents/ssot/array-slices.md), [.agents/ssot/element-access.md](../.agents/ssot/element-access.md), [docs/conventions/doc-comments.md](../docs/conventions/doc-comments.md) and [WRITING.md](../WRITING.md).

---

## Non-Goals

- **`[]` on `SmallList`, `SegmentedList`, `Deque`, `Pool`, `Map` and `String`.** The user asked for `List`. `SmallList`, `SegmentedList` and `Deque` have `at` and `at_mut` by index, so each could follow with its name in `std_subscript` and its two twins. `list[a:b]` needs `as_slice`, which only `SmallList` has.
- **A check in every build for `insert`, `remove` and `swap_remove`.** They keep their debug `assert`.
- **Passing a `List` where a `Slice` is wanted.** `list[:]` says it in three characters.
- **`p[i]` through a `List<int> *p`.** `[]` does not auto-deref, by the user's decision.
- **Rewriting std's own code** beyond `Pool`.

---

## Notes

[^structural]: A second design was considered: a type has std's subscripts when its impl in std defines the twin
    `_at`, so that a new container needs no change in the compiler. Two of the readers, `placed_twin` and
    `for_addresses`, have a type and no table of impls, so the table would have to reach them. It would also
    make a private name in the library switch a language feature on. One line per type, in one function, is
    simpler and says what the language does.

[^sub-slices]: Leaving `list[a:b]` out was considered, as the user named only `list[i]`. It costs about five lines
    in `src/` and none in `lib/`, and the user asked for a `List` "just like `Slice` and now `Str`". A reader who
    can write `list[0]` will write `list[1:]`. The danger of a slice into a list that then grows exists with
    `as_slice()` already, and an error on `[a:b]` would send people there. Methods `slice` and `slice_from` on
    `List` would need `_mut` forms and a twin each, eight functions in all, to change one word of the message.

[^measured]: Measured for this plan on 2026-12-27 (Ryzen 9 7900, clang 20.1.2, a project's release profile), with a
    copy of `lib/` whose `List::at` and `at_mut` check. The programs called `at` and `at_mut`, which is what a
    subscript becomes. Times are the best of 3,000 rounds or more, 25 for the 64 MiB reads, in two runs. Other work
    ran on the machine (load 10 to 14), so small differences mean nothing: a control that did not change, the insertion
    sort over `data()[i]`, moved from 4.7 to 5.2 µs between the two builds. The two large effects, the
    reads by indices from a `List` and the matrix product, came out alike in both runs. A `Slice` pays the same for
    the reads in L1: 0.22 to 0.26 ns.

[^pool-cost]: A walk of 4,096 pool items by handle took 0.92 to 1.00 ns an item through the unchecked `List::at` and
    1.05 ns through the checked one. The user's decision on pools stands on its own, so the numbers only
    confirm that `Pool` should not take the new check unasked. No benchmark in `bench/` covers `Pool`; the ones in
    `tests/std/source/pool_test.cove` do. In `bench/`, only `segmented_test.cove` calls `List::at` in a timed loop.

## Implementation Notes

- **The timings** of `## Verification` are in `docs/rationale/arrays-as-slices.md`. They were taken with a load of 4 to 8 on the machine, so small differences mean nothing. The sum up to `len()` takes the same time both ways. Random reads by indices took 0.21 ns in two builds and 0.40 ns in a third, where the plan had 0.22 to 0.26. The insertion sort was up to 15% faster on either side, by build: the code's place decides, not the check.
- **`Pool`'s release code** keeps its instructions and their number, compared with the start point's compiler and `lib/`. In `at`, `at_mut` and `remove`, the load of the slots' pointer and the copy of the handle, which do not depend on each other, trade places and registers. A walk by handle, `Heap`'s `push` and `pop`, and `sort` of an `int` list compile to the same instructions, byte for byte apart from addresses.
- **The two copies of `made.cove`** import `std::list { List, Slice }` in place of `std::slice { Slice }`, so that no line number of the rows before moved.
- **`test_std_list.sh`** writes its program through a function, `past_the_end`, where the loop held one message for both containers.
- **Pages beyond `## Documentation Impact` changed:** `architecture/4-type-checker-constants-and-c-names.md`, `docs/build/projects.md` where it lists the checks of every build, and the doc comments of `List` itself and of std::slice's `_index_failed`.
- **The look in VS Code by hand (`## Verification`, step 6) was not done.** `project/test_index` and `project/test_index_imports` check the index that completion and hover read, and the quick fix's edit.
