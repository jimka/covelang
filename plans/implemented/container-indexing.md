---
depends-on: [book-data-and-memory]
---

# Checked positions in `SmallList`, `SegmentedList`, `Deque` and the lists' `insert` and `remove` — Implementation Plan

## Overview

Two things change in std's containers:

1. `c[i]` works on a `SmallList`, a `SegmentedList` and a `Deque`, as it does on a `List`. It is checked in every build, and so are their `at` and `at_mut`.
2. `insert`, `remove` and `swap_remove` of `List` and `SmallList` check their index in every build. Today a release build checks nothing: `list.remove(7)` on a list of 2 writes outside the list's block, and the program ends later with `double free or corruption`.

A failure names the caller's line: `main.cove:12: index 9 is past the end of a Deque of length 3`.

The library work is in [lib/std/list.cove](../lib/std/list.cove) and [lib/std/deque.cove](../lib/std/deque.cove). The compiler work is in one function, `std_subscript` ([src/sema/types.cpp:1248](../src/sema/types.cpp#L1248)), and the places that read it.

**Budget (hard), net growth, lines added minus lines removed:**

| Part | Code lines | With comments and blank lines |
|---|---|---|
| `src/` | **25** (estimate 14) | **45** |
| `lib/` | **70** (estimate 60) | **330** (estimate 290) |

The library's size is twelve new methods and their doc comments. `docs/api/` is generated and not counted. If `src/` passes its limit, stop and report.

Line numbers are those of `feature/cflags-reach-project-link` at `5676552e4`.

---

## Architecture Decisions

User decisions this plan rests on:

- `insert`, `remove` and `swap_remove` check their index in release builds too (2026-12-27).
- `SmallList`, `SegmentedList` and `Deque` get indexing (2026-12-27).
- `String` has no indexing for now (2026-12-27). A `Pool` checks a handle with a debug `assert` only.
- `[]` does not auto-deref (2026-12-10).

The rest are choices of this plan.

### A method has a twin when its impl defines one

The precedent is `List::at` and its twin `_at` ([lib/std/list.cove:529](../lib/std/list.cove#L529)). A *twin* is the method that Cove calls in a method's place, with the call's file and line added. `placed_twin` ([src/sema/copies.cpp:1013](../src/sema/copies.cpp#L1013)) finds it: for a call of `m`, it looks for `_m` in the same impl.

This lookup already serves any method, not only `at`. So `List::insert` gets a checked line by defining `_insert`, with no change in the compiler and no list of names.[^twin-any] Defining `_insert` is the one place that says so.

`placed_twin` looks only at types that std_subscript names. `SmallList`, `SegmentedList` and `Deque` join them below.

### One table says how each type's subscripts work

`std_subscript` answers `None`, `View` or `Container` today. The new types need two more facts, and an enum value per combination would grow with each type. So the enum becomes a table with one row per type. `std_subscripts(type)` returns the type's row, or null:

| Type | `owns`: its own `const` decides whether elements can be written | `parts`: has `[a:b]` | `inside`: elements may be in the object itself |
|---|---|---|---|
| `Slice`, `Str` | no | yes | no |
| `List` | yes | yes | no |
| `SmallList` | yes | yes | **yes** |
| `SegmentedList`, `Deque` | yes | **no** | no |

The rule that changes is "a container with `[i]` has `[a:b]` too". Its readers, all of which change to the table:

| Reader | What it asks now |
|---|---|
| `subscript_method`, [check_expr.cpp:81](../src/sema/check_expr.cpp#L81) | `owns` |
| `sub_slice_type`, [check_expr.cpp:2339](../src/sema/check_expr.cpp#L2339) and 2345 | `owns` and `parts` |
| `index_type`, [check_expr.cpp:2455](../src/sema/check_expr.cpp#L2455) | is there a row |
| `placed_twin`, [copies.cpp:1016](../src/sema/copies.cpp#L1016) | is there a row |
| `for_addresses`, [extract.cpp:698](../src/sema/extract.cpp#L698) | is there a row, and not `inside` |

`StdSubscript` and `std_subscript` are removed, so no reader can ask the old question.

`inside` keeps Extract function exact. It tells the user when a call gets the address of an object that the new function would end. A `SmallList` can hold its elements itself, so `small[1:]` may point into `small`. It gets the note that `small.as_slice()` gets today. A `List`'s elements are never in the object, so `list[1:]` gets none.

### `[a:b]` works on a `SmallList` only

A slice is a pointer and a length, so its elements must lie side by side. A `SmallList`'s do, and `small[a:b]` is `small.as_slice_mut()[a:b]`, or `as_slice()` on a `const` one, as on a `List`.

A `SegmentedList`'s elements lie in several shelves, and a `Deque`'s may wrap around the end of its block. No single slice covers them. `d[a:b]` stays an error:

```text
'[a:b]' takes an array, a slice, a 'Str', a 'List' or a 'SmallList', not 'struct Deque<int>' (spec 7.14)
```

`d.as_slices()` gives a deque's two runs, and `d.make_contiguous()[a:b]` moves the elements into one.

### The messages

All failures use std::slice's `_index_failed` with `"a List"`, `"a SmallList"`, `"a SegmentedList"` or `"a Deque"`. `insert` allows an index equal to the length, which appends. So its message for a list of 3 begins at `index 4 is past the end of a List of length 3`.

### What the checks cost

| Work | Unchecked | Checked |
|---|---|---|
| **`SmallList`**, 8 inline: sum up to `len()`, each | 0.66 ns | 0.66 ns |
| 8 inline: random reads, each | 0.24 ns | 0.32 ns |
| 4,096 on the heap: sum up to `len()`, each | 0.14 ns | 0.13 ns |
| 4,096 on the heap: random reads, each | 0.23 ns | 0.30 ns |
| 64 × 64 matrix product, inner loop by index | 121 to 141 µs | 166 to 182 µs |
| **`SegmentedList`**: sum up to `len()`, each | 0.44 ns | 0.44 ns |
| random reads in 4,096, each | 0.62 ns | 0.62 ns |
| random reads in 1M, each | 1.27 to 1.46 ns | 1.41 to 1.47 ns |
| **`Deque`** that wraps: sum up to `len()`, each | 0.19 ns | 0.19 ns |
| random reads in 4,096, each | 0.24 ns | 0.38 ns |
| random reads in 100,000, each | 0.40 to 0.43 ns | 0.47 to 0.53 ns |
| 64 × 64 matrix product, inner loop by index | 84 to 91 µs | 154 to 170 µs |
| **`List`** of 1,000: `insert` and `remove` in the middle | 37 to 39 ns | 38 to 40 ns |
| `insert` and `remove` at the end | 4.2 to 4.4 ns | 4.2 to 4.3 ns |
| `push` and `swap_remove` | 0.84 ns | 1.10 ns |
| **`SmallList`** of 6: `insert` and `remove` in the middle | 7.6 to 8.1 ns | 7.9 to 8.2 ns |
| `insert` and `remove` at the end | 4.6 to 4.9 ns | 5.7 ns |
| `push` and `swap_remove` | 1.46 ns | 1.50 ns |

A loop up to `len()` pays nothing. A random read pays up to 0.14 ns.[^measured]

The unchecked forms stay: `small.data()[i]`, a walk with `iter()`, and `as_slices()` of a deque. A `SegmentedList` and a `Deque` have no unchecked read by index, and this plan adds none.

### No caller in std changes

No code in `lib/` calls `at`, `at_mut`, `insert`, `remove` or `swap_remove` of these containers. `Heap`, `Pool` and `sort` use `data()` or have an assert of their own. So nothing in std needs an unchecked form.

---

## Public API

In `impl<T> List<T>` and `impl<T, C> SmallList<T, C>`, both in `list.cove`:

```cove
Error insert(size_t i, T x);                                              // now checked in every build
Error _insert(size_t i, T x, const char *file, int line);                 // new
[[discardable]] T remove(size_t i);                                       // now checked in every build
T _remove(size_t i, const char *file, int line);                          // new
[[discardable]] T swap_remove(size_t i);                                  // now checked in every build
T _swap_remove(size_t i, const char *file, int line);                     // new
```

In `SmallList`, `SegmentedList` and `Deque`, as `List` has them:

```cove
inline const T *at(size_t i) const;                                       // now checked in every build
inline const T *_at(size_t i, const char *file, int line) const;          // new
inline T *at_mut(size_t i);                                               // now checked in every build
inline T *_at_mut(size_t i, const char *file, int line);                  // new
```

In [src/sema/types.h:419](../src/sema/types.h#L419), in place of `StdSubscript` and `std_subscript`:

```cpp
/** One of std's types whose `[i]` is a call of its `at` or `at_mut` (spec 7.14), and how its subscripts work. */
struct StdSubscripts {
    std::string_view module;
    std::string_view name;
    bool owns;    // it owns its elements, which its own `const` makes const: `[i]` calls `at_mut` on one not const
    bool parts;   // its elements lie side by side, so it has `[a:b]`
    bool inside;  // its elements may be in the object itself, so their addresses are addresses in the object
};

/** The row of `type`, with any qualifiers; null for a type without std's subscripts, and for null. */
const StdSubscripts *std_subscripts(const SemType *type);
```

---

## Implementation

In `types.cpp`, in place of `std_subscript`:

```cpp
const StdSubscripts *std_subscripts(const SemType *type) {
    static constexpr std::array<StdSubscripts, 6> TYPES = {{
        {.module = "std::slice", .name = "Slice", .owns = false, .parts = true, .inside = false},
        {.module = "std::string", .name = "Str", .owns = false, .parts = true, .inside = false},
        {.module = "std::list", .name = "List", .owns = true, .parts = true, .inside = false},
        {.module = "std::list", .name = "SmallList", .owns = true, .parts = true, .inside = true},
        {.module = "std::list", .name = "SegmentedList", .owns = true, .parts = false, .inside = false},
        {.module = "std::deque", .name = "Deque", .owns = true, .parts = false, .inside = false},
    }};
    const Symbol *sym = type != nullptr && type->kind == SemKind::Tag ? type->tag->sym : nullptr;
    const auto *row = std::ranges::find_if(TYPES, [sym](const auto &of) { return is_std(sym, of.module, of.name); });

    return row != TYPES.end() ? row : nullptr;
}
```

In `sub_slice_type`:

```cpp
const SemType *object = check_expr(expr->lhs);
const StdSubscripts *own = std_subscripts(object);

if (own != nullptr && own->owns && own->parts && impl_in_scope(*_at.module, *object->tag->sym->module)) {
    // as today
}

bool array = object->kind == SemKind::Array;
bool takes = array || (own != nullptr && own->parts);
```

In `for_addresses`:

```cpp
const StdSubscripts *own = call && e->lhs->made ? std_subscripts(receiver->sem) : nullptr;
bool subscript = own != nullptr && !own->inside;
```

A method and its twin in `list.cove`. The body moves into the twin, and the check replaces the assert:

```cove
Error insert(size_t i, T x) {
    return self._insert(i, x, "", 0);
}

Error _insert(size_t i, T x, const char *file, int line) {
    if (i > self._len) {
        slice::_index_failed(i, self._len, "a List", file, line);
    }

    // the body of today's insert
}
```

`_remove` and `_swap_remove` test `i >= self._len`. The twins carry no `[[discardable]]`: Cove judges a dropped result by the method the caller wrote. `deque.cove` already imports `std::slice`, so `slice::_index_failed` resolves there too. All twelve twins were tried in a copy of `lib/` with today's compiler.

---

## Ordered Implementation Steps

Run only the targeted checks named here. The full runs come once, at the end of the chain. Each group is one commit.

**A. One table for the types with std's subscripts** (no change of behaviour)

1. Replace `StdSubscript` and `std_subscript` by `StdSubscripts` and `std_subscripts`, with the first three rows only. Change the five readers and their comments. Check: `grep -rnE 'StdSubscript\b|std_subscript\b' src` finds nothing.
2. `make PROFILE=release`, then `make test ONLY='run/*subscripts run/*slice* diagnostics/*slice* diagnostics/*subscripts project/test_extract'`.

**B. `List`'s `insert`, `remove` and `swap_remove`**

3. In [tests/std/source/list_test.cove:1036](../tests/std/source/list_test.cove#L1036), change `insert_checks_its_index`, `remove_checks_its_index` and `swap_remove_checks_its_index`: no `test::debug_checks()`, and the message `list_test.cove:<line>: index 5 is past the end of a List of length 4`, or `index 4` for the last two. Add the other `List` rows of "Methods" below. Run them with `--release` as well, and watch them fail in both.
4. Write the three twins in `impl<T> List<T>`, with doc comments laid out as `_at`'s. In each method's own comment, "only debug builds check it" becomes "one past the end aborts, as for `at`", for `insert` "one past `len()`".
5. `make PROFILE=release` and `make PROFILE=release api-docs`. Check: `make test ONLY='std* api* fmt/std'`.

**C. The three containers**

6. Add the failing tests:
    - `list_test.cove`, `segmented_list_test.cove` and `deque_test.cove`: the "Methods" rows, in every build. `at_checks_its_index` in [segmented_list_test.cove:423](../tests/std/source/segmented_list_test.cove#L423) loses its `debug_checks()`.
    - `tests/run/container_subscripts/`: one table-driven program for the grid.
    - `tests/diagnostics/container_subscripts/`: the "Errors" rows. In `tests/diagnostics/list_subscripts/`, the two `SmallList` lines go, with their parameter and the words about them in the opening comment.
    - [test_slice_scope.sh](../tests/project/test_slice_scope.sh): a module that returns a `Deque<int>`, used without the import, with `[0]`: `'[]' on 'struct Deque<int>' needs 'import std::deque;'`.
    - [test_index_imports.sh:79](../tests/project/test_index_imports.sh#L79): the same, whose fix is `Import 'std::deque'`. `own.cove` in [fixes.py](../tests/project/fixes.py) gets the function.
    - [test_extract.sh:823](../tests/project/test_extract.sh#L823): after the block with a `List`, one with a `SmallList` that uses `few[0]` and `few[1:]`, and one with a `Deque` that uses `line[0]`. The first gets the note that `few.as_slice()` gets. The second gets none.
7. In `types.cpp`, add the last three rows. Change `sub_slice_type` and `for_addresses` as `## Implementation` shows.
8. Write the twins: `_at` and `_at_mut` in all three containers, and `_insert`, `_remove` and `_swap_remove` in `SmallList`. The `at` methods of `SmallList` and `SegmentedList` become `inline`, as `List`'s are. In doc comments, "only debug builds check it" and "debug builds add a compare" go, as in step 4. `_index_failed`'s comment ([slice.cove:67](../lib/std/slice.cove#L67)) names the methods and the four container words.
9. The error text becomes `'[a:b]' takes an array, a slice, a 'Str', a 'List' or a 'SmallList', not '…' (spec 7.14)`. Update `tests/diagnostics/sub_slices`, `str_subscripts` and `list_subscripts`.
10. Two scripts need an assert that std keeps:
    - [test_asserts.sh](../tests/project/test_asserts.sh): the program draws from a `Rng` that is not seeded, `random::Rng rng = {}; (void)rng.bits();`. Debug builds stop with `bits: assertion failed: (s[0] | s[1] | s[2] | s[3]) != 0`, and release builds go on.
    - [test_std_list.sh:36](../tests/project/test_std_list.sh#L36): the `SmallList` case expects the message of every build, like the `List` case below it, so one loop serves both.
    - `at_fails` in [lib.sh:109](../tests/project/lib.sh#L109) has no caller left. Remove it with its comment.
11. `make PROFILE=release` and `make PROFILE=release api-docs`. Then run `## Verification`, item 1.

**D. Examples**

12. In doc comments, write `x[i]` for `*x.at(i)` and `*x.at_mut(i)`, and `x[i].f` for `x.at(i).f`. Change no example of `at` or `at_mut` themselves. The lines: `list.cove` 1198 to 2056 (`SmallList`) and 2289 to 2818 (`SegmentedList`), `deque.cove` 295 to 878. Also `*out[v].at(i)` in [docs/std/list.md:55](../docs/std/list.md#L55), which becomes `out[v][i]`.
13. `make PROFILE=release api-docs`. Check: `make test ONLY='api* fmt/std docs/*'`.

**E. The published benchmarks**, on a quiet machine, with nothing else running

14. Two works time `at` itself: `deque reads in 100000 ints` and `SegmentedList at, 1M u32`. Measure their rows again with `run.py`'s own flow. For that run only, add `--filter` to its two `cove test` calls ([run.py:282](../bench/compare/run.py#L282) and 284). Replace the rows in both tables of [docs/performance/results.md](../docs/performance/results.md), 7 rows in each. Add a header line that says they come from a later run of their own, as the `List` rows' line does.
15. `list insert, remove 1000 ints` also passes through the new check, which cost nothing beyond the noise. Measure it in the same run, and replace its 3 rows in each table.

**F. Documents**, as `## Documentation Impact` lists them. **G. Bookkeeping:** `.agents/ssot/` and `tests/gaps/`.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/types.h`, `types.cpp`, `check_expr.cpp`, `copies.cpp`, `copies.h` (a comment), `extract.cpp` |
| Modify | `lib/std/list.cove`, `lib/std/deque.cove`, `lib/std/slice.cove` (a comment) |
| Create | `tests/run/container_subscripts/`, `tests/diagnostics/container_subscripts/` |
| Modify | `tests/std/source/list_test.cove`, `segmented_list_test.cove`, `deque_test.cove` |
| Modify | `tests/diagnostics/list_subscripts/`, and `expected.txt` of `sub_slices` and `str_subscripts` |
| Modify | `tests/project/lib.sh`, `test_asserts.sh`, `test_std_list.sh`, `test_slice_scope.sh`, `test_index_imports.sh`, `fixes.py`, `test_extract.sh` |
| Modify | `tests/gaps/array-slices.txt` |
| Regenerate | `docs/api/` |
| Modify | `docs/performance/results.md` and the documents of `## Documentation Impact` |

---

## Expected Behaviour

All rows are automatic tests.

**The bug** (`list_test.cove`, in debug, in release and under UBSan):

| Program | Today, in a release build | After |
|---|---|---|
| `list.remove(7)` on a list of 2 with room for 4 | writes outside the block; later `double free or corruption (out)` | aborts at the call: `index 7 is past the end of a List of length 2` |
| `list.insert(3, x)` on the same list | writes outside the block; later `malloc(): corrupted top size` | aborts: `index 3 is past the end of a List of length 2` |

**Methods.** `c` holds 4 elements:

| Call | On | Result |
|---|---|---|
| `c.insert(4, x)` | `List`, `SmallList` | appends |
| `c.insert(5, x)` | the same | aborts: `index 5 is past the end of a List of length 4`; a `SmallList` says `a SmallList` |
| `c.insert(5, x)` on a full list | the same | aborts before it grows |
| `c.remove(3)`, `c.swap_remove(3)` | the same | the last element |
| `c.remove(4)`, `c.swap_remove(4)` | the same | aborts: `index 4 …` |
| `c.remove(0)`, `c.swap_remove(0)` when empty | the same | aborts: `index 0 … of length 0` |
| `*c.at(3)`, `*c.at_mut(3) = 5` | `SmallList` inline and on the heap, `SegmentedList`, `Deque` that wraps | the element; it is changed |
| `c.at(4)`, `c.at_mut(4)`, `c[4]` | the same | aborts, with the type's name |
| `c.at(0)` on `{}` | the same | aborts: `index 0 … of length 0` |
| `c.at(4)` after room was reserved | `SmallList`, `Deque` | aborts: the length counts, not the capacity |
| `s.insert(9, x)`, where `s` composes a `List` | a method by promotion | aborts, with the line of the call |

**The grid** (`tests/run/container_subscripts`):

| Written on | `SmallList` | `SegmentedList` | `Deque` |
|---|---|---|---|
| a variable: read, `=`, `+=`, `++`, `&c[i]` | works, inline and on the heap | works | works, also where the elements wrap |
| a `const` one, and `(*p)` with a pointer to `const` | reads | reads | reads |
| a field, `box.items[0]`, also through a pointer | works | works | works |
| the same in a const method | reads | reads | reads |
| the result of a call, which runs once | reads | reads | reads |
| a null-safe chain, `b?.items[0] ?? -1` | works | works | works |
| a parameter of a generic function | works | works | works |
| elements that are structs, `c[1].y = 5` | works | works | works |
| `sizeof c[9]` | nothing evaluated | the same | the same |
| `c[1:3]`, `c[:2]`, `c[1:]`, `c[:]` | a slice, inline and on the heap; `Slice<const int>` when `const` | an error | an error |

**Errors** (`tests/diagnostics/container_subscripts`):

| Program | Message |
|---|---|
| `c[0] = 1` with a `const` one of each | `'=' cannot write to an object of type 'const int'` |
| `d[0:1]` on a `Deque` and a `SegmentedList` | the text of step 9, with the type's name |
| `d[1.5]`, `d[-1]` | the errors for `an index`, as on a `List` |
| `dp[0:1]` with `Deque<int> *dp` | the text of step 9, with `struct Deque<int> *` |

**Unchanged:** `dp[0]` with `Deque<int> *dp` is C's subscript. A `Pool`, a `Map` and a `String` have no `[]`.

---

## Verification

1. After step 11: `make test ONLY='std* run/*slice* run/*subscripts diagnostics/*slice* diagnostics/*subscripts diagnostics/std_* diagnostics/const_* gaps/* project/test_slice_scope project/test_index* project/test_extract project/test_asserts project/test_std* project/test_vscode fmt/std api*'`.
2. After the documents: `make test ONLY='docs/* site'`.
3. **Speed.** Repeat the works of the table under _What the checks cost_ in a throwaway project outside the repository, in the release profile, pinned to a core. Write them with `c[i]`, and compare with the start point's `at`. Put the numbers in the rationale. If a sum up to `len()` is slower than before, stop and report.
4. Count the budget: `git diff --patience --numstat <start> -- src lib`.
5. At the end of the chain, once: `make test`, and `make test-checked` on the tip.

---

## Documentation Impact

Before finishing, search all documents and `docs/book/` for `debug builds`, `` or a `List` `` and `No other container`: earlier plans found restated rules on pages that no list named.

| File | Change |
|---|---|
| [docs/spec/7-14-arrays-as-slices.md:64](../docs/spec/7-14-arrays-as-slices.md#L64) | The paragraph **`List`** covers the four containers: `[i]` on each, `[a:b]` on `List` and `SmallList`, the messages, the module that must be in scope. Line 72's "No other container has `[]`" names `Pool`, `Map` and `String` instead. The new error text in line 50. The paragraph after the bullets says that calls of `insert`, `remove` and `swap_remove` get the place too. One row in the lowering table: `d[i]` on a `Deque`. |
| [docs/spec/4-member-access-and-auto-deref.md:28](../docs/spec/4-member-access-and-auto-deref.md#L28) | "a slice, a `Str` or one of std's lists or deques" |
| [docs/spec/7-4-lowering.md:60](../docs/spec/7-4-lowering.md#L60) | The example of a failed assert becomes a program's own: `assert(i < self.len);` in a method `at` of a struct in `main.cove`. |
| [docs/std/libc.md:15](../docs/std/libc.md#L15), [docs/build/projects.md:92](../docs/build/projects.md#L92) | The same example. In `projects.md`, std's debug checks are "such as the one for an unseeded `Rng`", and the list of checks in every build names the containers and the three methods. |
| [docs/std/list.md:123](../docs/std/list.md#L123) | The item that says a `SmallList` has no `[]` becomes: `[i]` on all three containers, `[a:b]` on `List` and `SmallList`, and `insert`, `remove` and `swap_remove`, all checked in every build. Line 133: a part of an inline `SmallList` also ends when the list is moved or its scope ends. Line 333: the new timings. |
| [docs/std/deque.md:114](../docs/std/deque.md#L114) | `d[i]`, `at` and `at_mut` check in every build, and what they print. `d[a:b]` has no meaning; use `as_slices()` or `make_contiguous()`. Line 6 says `d[i]`. |
| [docs/std/slice.md:75](../docs/std/slice.md#L75) | `small[:]` beside `list[:]`, where the page shows it |
| [docs/rationale/arrays-as-slices.md:67](../docs/rationale/arrays-as-slices.md#L67) | The other containers beside `List`; why two of them have no `[a:b]`; the measured costs |
| [docs/rationale/lists-and-slices.md](../docs/rationale/lists-and-slices.md) | Line 30: all are checked in every build. Lines 12 and 13: the new timings. Line 42 keeps its reason, and adds that the check is in every build. Under Cost: what `insert`, `remove` and `swap_remove` pay |
| [docs/rationale/heaps-and-deques.md:23](../docs/rationale/heaps-and-deques.md#L23) | Random reads are no longer level with the C ring buffer, which checks nothing; give the new numbers. Line 27: `d[i]` is a compare, an add and a mask |
| [docs/rationale/element-access-and-iteration.md:3](../docs/rationale/element-access-and-iteration.md#L3) | `v[i]` on a list or a deque |
| [docs/tour/memory-containers-and-algorithms.md:7](../docs/tour/memory-containers-and-algorithms.md#L7) | `insert` and `remove` are checked too; line 11 writes `q[i]` |
| [docs/from-c/text-memory-and-containers.md:42](../docs/from-c/text-memory-and-containers.md#L42) | the `memmove` row: checked in every build; the ring buffer row shows `d[i]` |
| [docs/conventions/types-and-declarations.md:28](../docs/conventions/types-and-declarations.md#L28) | the item names the containers |
| [docs/editors/refactoring.md:93](../docs/editors/refactoring.md#L93), [docs/editors/checking-and-navigation.md:124](../docs/editors/checking-and-navigation.md#L124), [docs/build/queries.md:39](../docs/build/queries.md#L39), [docs/build/editor-index.md](../docs/build/editor-index.md) (the `made` line), [README.md:87](../README.md#L87) | "a slice, a `Str` or a `List`" gets the other containers |
| [architecture/4-type-checker.md:126](../architecture/4-type-checker.md#L126), [architecture/5-backend.md:81](../architecture/5-backend.md#L81) | the table `std_subscripts` and its three facts; a twin serves any method |
| [.agents/ssot/array-slices.md](../.agents/ssot/array-slices.md) | the user's decisions of 2026-12-27; this plan's choices, marked as such; line 70 goes |
| `.agents/ssot/`: `containers.md`, `deques.md`, `element-access.md`, `diagnostics.md:9`, `README.md` | checks in every build; the quick fix for `std::deque`; the new parity of random reads, which `containers.md:23` and `deques.md:22` state |

**The Book of Cove.** One paragraph of `docs/book/lists.md`, which `book-data-and-memory` adds, becomes untrue. It says that `remove(i)` checks its position only in the debug build and that a wrong one can damage memory. Replace it by: "`remove(i)` checks its position in the same way." No other page of the book speaks of these checks.

**The debugger** reads the containers' fields, which do not change.

---

## Potential Challenges

- **A slice of an inline `SmallList` ends with the list.** `return small[0:2];` of a local list gives a slice into a dead object, and Cove does not warn. `return small.as_slice();` has the same problem today. Whether the elements are inline is known only when the program runs. Record it as a known gap in `array-slices.md`, with a case in `tests/gaps/array-slices.txt`.
- **`sizeof(small[0:1])` at file scope** fails in clang, as a `List`'s does. Name `SmallList` in the entry of `gap:sizeof-of-a-lists-part`.
- **Release code with a wrong index now aborts.** That is the purpose. If a test of std aborts, its caller has a bug: fix it with a test of its own.
- **A future private method `_m` beside a method `m`** in one of these four impls would be taken for a twin. None exists today, and the C compiler rejects one whose parameters differ. Say so in `placed_twin`'s comment.

---

## Critical Files

- [src/sema/check_expr.cpp:2328](../src/sema/check_expr.cpp#L2328) to 2480: `sub_slice_type` and `index_type`.
- [src/sema/copies.cpp:1013](../src/sema/copies.cpp#L1013): `placed_twin`.
- [src/sema/extract.cpp:680](../src/sema/extract.cpp#L680): `for_addresses`.
- [lib/std/list.cove:498](../lib/std/list.cove#L498): `List`'s `at`, `_at` and their doc comments, the ones to mirror.
- [plans/implemented/list-indexing.md](implemented/list-indexing.md): the precedent, and its Implementation Notes.
- [.agents/ssot/array-slices.md](../.agents/ssot/array-slices.md), [docs/conventions/doc-comments.md](../docs/conventions/doc-comments.md) and [WRITING.md](../WRITING.md).

---

## Non-Goals

- **`p[i]` through a pointer to a container.** It is investigated separately.
- **`Pool`, `Map` and `String`.** A handle or a key is not a position, and `String` has no indexing for now.
- **`truncate`, `resize`, `pop`, `last` and `Deque`'s pops.** They are safe in a release build already.[^safe]
- **Other debug-only checks in std whose failure touches memory.** They are listed in the addendum and wait for the user's answer.
- **An unchecked read by index for `Deque` and `SegmentedList`.**

---

## Addendum: debug-only checks that guard memory

Every `assert` in `lib/std` was read. These guard memory and are not in this plan:

| Where | A wrong value in a release build |
|---|---|
| `BitSet::insert`, `remove`, `flip` | write a word outside the set's block |
| `BitSet::contains`; `union_with`, `intersect_with`, `difference_with`, `is_subset` with a smaller set | read outside a block |
| `heap::push_last`, `pop_to_last` and their `_with` forms, on an empty slice | read and write before the array |
| `sort::sort_stable_scratch` with too short a scratch array | writes past it |
| `Builder::commit(n)` past the room | a length past the block, so later reads leave it |
| `Pool::at`, `at_mut`, `remove`; `Arena`'s links and its growth of the last allocation | read or write elsewhere; debug-only by an earlier user decision for `Pool` and by plan choices for `Arena` |

`String::set_len(n)` past the capacity writes outside the block and has no check in any build.

---

## Notes

[^twin-any]: Tried on 2026-12-27 with today's compiler and a copy of `lib/` whose `List` has the three twins:
    `v.remove(5)`, `v.insert(9, 5)` over two lines and with named arguments, `[[inline]] v.insert(0, 3)` and
    `b.insert(5, 2)` on a struct that composes a `List` all call the twin, with the line of the call.
    Two other ways were considered. An attribute on the method would be a new language feature for one user.
    A list of names in the compiler would have to be kept in step with the library.

[^measured]: Measured for this plan on 2026-12-27 (Ryzen 9 7900, clang 20.1.2, a project's release profile), with a copy
    of `lib/` that has the twelve twins. The programs called `at`, which is what `[i]` becomes. Each figure is the best
    of 4,000 rounds of four calls, or of 400 rounds for the 1M and 100,000 reads and the matrix products. Each
    program ran three to five times, unchecked and checked in turn, pinned to a core. Other work ran on the machine
    (load 5 to 15). Runs of one build differed by up to 5% for most rows, and single runs by up to 40%, so
    differences below 10% mean nothing. A single figure is what most of the runs agreed on. The 1M and 100,000 reads
    and the matrix products were measured in two builds, at the default flags and with `-march=x86-64-v3`, and their
    ranges cover both. One set of runs with `-march=x86-64-v3` was thrown away, as the load rose to 15 and one
    program's time went from 1.6 to 7.5 ns. The matrix products are slow in both forms; a `List` took 16 µs
    unchecked in plan `list-indexing`. `small.data()` or a slice of the row is the way there. The program with the
    fifteen smaller works grew from 18.9 to 19.1 kB of code.

[^safe]: `truncate(n)` does nothing for `n >= len()`. `resize(n, x)` grows. `pop`, `pop_back` and `pop_front` return
    false when empty, and `last` returns null. `Slice`'s own `at`, `slice` and `slice_from` check in every build.

## Implementation Notes

- **Unused imports.** `lib/std/list.cove` and `lib/std/deque.cove` no longer import `std::libc::assert`, since no method there asserts any more.
- **Test-first.** Every test of a failing index was run on the start point's library: in a debug build and with `--release` each failed, with an assert's text, a returned call or a segmentation fault. They pass with the change in both builds.
- **Speed measured again.** The table of `## Architecture Decisions` is the prototype's. `docs/rationale/arrays-as-slices.md` has the figures of the finished code, measured with one source and both libraries.
- **Extract function: a `SmallList`'s elements follow the array's rule.** The plan gave every statement with `small[i]` or `small[a:b]` the note "If a call in it keeps the address of 'small'". Audit round 1 found that note on `int lead = small[0];`, where nothing keeps an address, and on a stored `&small[0]`, which is refused for an array. The rule now: an element of a type with `inside` is a part of the object, and so is a range of it. `whole_object` and `for_addresses` are the only readers of `inside`, and both ask `made_subscript`. `test_extract` has a case each for the read, the stored address, the stored part and the part passed to a call. Inline variable reads the same walk, so it now sees that reading `small[0]` changes nothing; two cases pin that and the store that it refuses after.
- **Steps 14 and 15 are open.** Other work kept the machine busy, so the rows of `docs/performance/results.md` for reads of a `Deque` and a `SegmentedList` and for a `List`'s `insert` and `remove` are still those of the unchecked code. So are the figures taken from them in `docs/rationale/lists-and-slices.md`, `docs/std/list.md` and `.agents/ssot/`.
- **Size.** `src/` grows by 24 lines of code and 34 in all, against 25 and 45; `lib/` by 58 and 251, against 70 and 330.
