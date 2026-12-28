---
depends-on: [std-slice-parameters]
---

# std::sort Takes Slices — Implementation Plan

## Overview

The nine functions of [lib/std/sort.cove](../lib/std/sort.cove) that take a pointer and a length take a `Slice` instead. `sort::sort(values)` then needs no length, and `sort::sort(values, 5)` is an error. This is group 1 of [research/std-slice-parameters.md](../research/std-slice-parameters.md).

The change is in `lib/`, its tests, the benchmarks and the documents. `src/` does not change.

**Budget (hard), net growth, lines added minus lines removed.** `lib/` grows by at most **0** code lines (the trial made steps 1 to 5 and passed the tests: −1) and shrinks by at least **12** lines with comments and blank lines (the trial: −15). `src/` is 0. `docs/api/` is generated and not counted. If a limit is missed, stop and report.

Line numbers are those of `feature/std-slice-parameters` at `e60282439`, from which the branch starts. Search by name where they have moved.

---

## Architecture Decisions

### The functions take a slice alone

The user approved all five groups of the report on 2026-12-27. As for the five functions of plan `std-slice-parameters`, the old form goes: no alias, no second function. Everything else below is this plan's choice.

The precedent is `heap::heapify<T>(Slice<T> items)` in [lib/std/heap.cove:217](../lib/std/heap.cove#L217): a function over a caller's elements, with the parameter named `items`.

### The `Slice` methods stay and call the functions

`values[:].sort()` and the eight other methods stay. Each is still an `inline` call of its function (`sort_stable_scratch` through its twin), now with `*self` where it passed `self.data, self.len`. So the work is written once, in the functions.

**The documents show the function first**, `sort::sort(values)`, since it is the shortest form for an array. They show the method where the caller already has a slice expression, as in `list[1:].sort()`.

### What a caller writes

| The caller has | Old call | New call |
|---|---|---|
| an array | `sort::sort<int>(a, 5)` | `sort::sort(a)` |
| the first `n` elements of an array | `sort::sort<int>(a, n)` | `sort::sort(a[:n])` |
| a `List` | `sort::sort<Str>(words.data_mut(), words.len())` | `sort::sort(words[:])` |
| a row of a two-dimensional array | `sort::sort<int>(grid[1], 3)` | `sort::sort(grid[1])` |
| all of a two-dimensional array | `sort::sort<int>(&grid[0][0], 6)` | `sort::sort((Slice<int>){ &grid[0][0], 6 })` |
| a pointer and a length | `sort::sort<int>(p, n)` | `sort::sort((Slice<int>){ p, n })` |
| no elements | `sort::sort<int>(nullptr, 0)` | `sort::sort((Slice<int>){})` |

`T` is inferred in every row, so the documents and the doc examples leave the type argument out. A `const` array, or a `const List`'s `as_slice()`, passes to the searches in the same way. The tests of std keep their type arguments, which keeps their diff to the arguments.

`a[:n]` needs `import std::slice;` in the calling module. `(Slice<int>){ … }` needs `import std::slice { Slice };`.

### Old calls are errors, with one exception

No compiler change is part of this plan. The trial gave:

| Old call | What the user sees |
|---|---|
| `sort::sort(a, 5)`, with an array or a pointer | `'sort::sort' takes 1 argument, but 2 were given` |
| `sort::search(a, n, key)` | `'sort::search' takes 2 arguments, but 3 were given` |
| `sort::sort_with(a, n, compare)`, `heapsort`, `small_sort` | `takes 2 arguments, but 3 were given` |
| `sort::search_with(a, n, key, compare)` | `takes 3 arguments, but 4 were given` |
| `sort::sort_stable_scratch(a, n, s, m, compare)` | `takes 3 arguments, but 5 were given` |
| `sort::sort_stable(a, n, alloc)` | `takes 1 to 2 arguments, but 3 were given` |
| `sort::sort_stable(a, n)`, `sort::sort_stable_with(a, n, .compare = by_name)` | `cannot convert 'unsigned long' to 'const struct Allocator *'` |
| **`sort::sort_stable(a, 0)`, `sort::sort_stable_with(a, 0, .compare = by_name)`** | **nothing: `0` is a null allocator, so the whole array is sorted, where no element was before** |

The last row is the only silent change. It needs a length written as the constant 0, and no code in the repository has one with an array.[^zero] The note in `.agents/ssot/sorting.md` records it.

Two new calls that do not work have clear errors only in part, as `heap::heapify` has today:

- `sort::sort(p)` with a pointer, and `sort::sort(list)`: `cannot infer type parameter 'T' of 'sort'`. The message does not say that the length is missing. `sort::sort<int>(p)` does say so, and so does `sort::search(p, key)`.
- `sort::sort(grid)`: `argument 1 gives 'int[3]', which cannot be a type argument`.

### The loops read `items.data[i]`

`items[i]` checks its index. In a binary search the check cost 23 to 41% (the report), so the bodies read `items.data[i]` and `items.len`, as `heap.cove` does. They were unchecked before too.

The steps whose names start with `_` keep their pointers and lengths. They move their pointers and shorten their lengths as they go, and only std::sort calls them. Only `_sort_stable_scratch` changes, since Cove passes it the arguments of `sort_stable_scratch`.

`_quicksort` calls `heapsort` and `small_sort` with `(Slice<T>){ data, n }`.

### `const`, `restrict` and the comparators

- `search` and `search_with` take `Slice<const T>`, the others `Slice<T>`. An array converts to both, and a `Slice<T>` to a `Slice<const T>`. Sorting a `const` array is reported at the call, as today.
- No function of std::sort uses `restrict` today, so nothing is lost. `scratch` must not overlap `items`, and the doc comment says so, as today.
- The comparators keep their types and their place, last: `inline int (*compare)(const T *, const T *)`, and `const K *` for the key of `search_with`.

### The machine code does not change

On x86-64, a trial program that calls every function gave a byte-for-byte identical `.text` section before and after, so no sort or search can be slower.[^asm] `sort_stable_scratch` stays free too: its two slices, the file and the line take the same six registers as the two pointers, two lengths, file and line do today.

---

## Public API

```cove
void heapsort<T>(Slice<T> items, inline int (*compare)(const T *, const T *));
void small_sort<T>(Slice<T> items, inline int (*compare)(const T *, const T *));
void sort_with<T>(Slice<T> items, inline int (*compare)(const T *, const T *));
void sort<T: ops::Ord>(Slice<T> items);
(size_t, bool) search<T: ops::Ord>(Slice<const T> items, T key);
(size_t, bool) search_with<T, K>(Slice<const T> items, K key, inline int (*compare)(const T *, const K *));
Error sort_stable_with<T>(Slice<T> items, const Allocator *alloc = nullptr,
                          inline int (*compare)(const T *, const T *));
Error sort_stable<T: ops::Ord>(Slice<T> items, const Allocator *alloc = nullptr);
void sort_stable_scratch<T>(Slice<T> items, Slice<T> scratch, inline int (*compare)(const T *, const T *));

// the twin that Cove calls for sort_stable_scratch, with the place of the call
void _sort_stable_scratch<T>(Slice<T> items, Slice<T> scratch, inline int (*compare)(const T *, const T *),
                             const char *file, int line);
```

The signatures of the `Slice` methods stay.

---

## Implementation

In each body, `data` becomes `items.data` and `n` becomes `items.len`. A function that only passes both on passes the slice:

```cove
void sort<T: ops::Ord>(Slice<T> items) {
    sort_with<T>(items, less<T>);
}

// in search
base = __builtin_unpredictable(items.data[base + half] < key) ? base + half : base;

// in _quicksort
heapsort<T>((Slice<T>){ data, n }, compare);

// in impl<T: ops::Ord> Slice<T>
inline (size_t, bool) search(T key) const {
    return search<T>(*self, key);
}
```

`_sort_stable_scratch` passes `items.data, items.len, scratch.data, scratch.len` to `_driftsort` and `scratch.len` to `slice::_short_failed`. Its method twin becomes `_sort_stable_scratch<T>(*self, scratch, compare, file, line);`.

**Doc comments.** The items `data` and `n` become one: "`items`: the elements, `n` of them." The searches add ", sorted by `<`" and ", sorted by `compare`". The rest of the text can then keep `n`, so the `Returns:` and `Cost:` sections stay as they are. Three texts change:

- `sort`: "never an access outside the `n` elements" → "outside the elements".
- `sort_stable_scratch`: the items `scratch` and `scratch_n` become "`scratch`: the scratch, which must not overlap `items` and holds at least `n - n / 2` and 48 elements; fewer, for 8 elements or more, prints the line of the call and aborts. Up to `n` is faster."
- `_sort_stable_scratch`: "`scratch`: the scratch, which must not overlap `items`."

Comments inside the bodies keep `n`, as in "costs n - 1 comparisons".

**Doc examples** take the new form without type arguments, as in `sort::sort_with(race, fastest_first);`. In the example of `sort_stable_scratch`, the comment on the line below the call moves right, to stand under the call's: `cove fmt` aligns them, and `api/examples` checks it. The example of `sort` loses `size_t n = sizeof names / sizeof names[0];` and `import std::types { size_t };`.

---

## Ordered Implementation Steps

Run only the targeted checks named here. Steps 1 to 5 are one commit, since the tree does not build between them.

1. **`lib/std/sort.cove`.** Change the ten functions of `## Public API`, the two calls in `_quicksort`, the bodies of the methods of `Slice` that pass `self.data, self.len` (nine, the twin included), and the doc comments and examples, `less`'s and the module's included. Check: `grep -nE 'self\.(data|len)' lib/std/sort.cove` finds nothing.
2. **`lib/std/heap.cove:897`.** `sort::sort<T>(self._items.as_slice_mut());`.
3. **`tests/std/source/`:**
    - [sort_test.cove](../tests/std/source/sort_test.cove), 58 calls. **Add and remove no line above line 1033**: three tests there expect their own line number as text.
        - `output, LARGE` → `output`; `output, n` → `output[:n]`, and so with `MEDIUM`, `CHUNK`, `3000`, `0` and `1`.
        - The arrays `one`, `pairs`, `first`, `second`, `a`, `b`, `strings`, `views` and `words` lose their length.
        - `nullptr, 0` → `(Slice<int>){}` or `(Slice<Pair>){}`; as a scratch too.
        - `records` in `records_sort_like_qsort` is a pointer: `(Slice<Record<P>>){ records, RECORDS }`. In `wide_records_sort_stably` it is an array: `records[:n]`.
        - The scratches: `stable_scratch[:fewest]`, `stable_scratch[:n > fewest ? n : fewest]`, and `scratch[:scratch_n]` in `check_chaos`. In the tests of the least scratch: `items[:7], (Slice<int>){}`, then `items[:8], scratch[:48]`, then `items, scratch`. The two tests that abort pass `items, scratch`.
        - In `check_chaos`, `Slice<Chaos> data = { buffer + GUARDS, n };` replaces the pointer `data`. The calls of `_quicksort` and `_quicksort_stable` pass `data.data, n`. The guard check reads `buffer[GUARDS + n + i]`, as `data[n + i]` now aborts.
        - The helpers `search_gives` and `search_with_gives` take a `Slice<const int>` and a `Slice<const Pair>` in place of their pointer and length, and their doc comments say "`search` on `data` gives". Their calls pass the array, or `(Slice<const int>){}`.
        - Add the test of `## Expected Behaviour` after `a_slices_stable_sort_checks_its_scratch`.
    - [heap_test.cove](../tests/std/source/heap_test.cove): `expected` at line 57, `sorted[:n]` at 261 and 296.
    - [hash_test.cove:248](../tests/std/source/hash_test.cove#L248): `spread_hashes[:n]`, with `import std::slice;` added.
4. **The other tests:**
    - [type_argument_inference/main.cove:29](../tests/run/type_argument_inference/main.cove#L29) and [test_generics.sh:171](../tests/project/test_generics.sh#L171): `sort::sort(data);`. The `sed` below it in the script stays.
    - [test_std_size_zero.sh:97](../tests/project/test_std_size_zero.sh#L97): `sort::sort<Empty>(xs)`.
    - [test_std_sort.sh:26](../tests/project/test_std_sort.sh#L26): `nothing[:lengths[i]]` in both calls and `scratch` without 5000, with `import std::slice;` added.
    - [const_type_argument_sort/main.cove](../tests/errors/const_type_argument_sort/main.cove): it has a `Slice` of its own, so line 5 calls `sort::sort<T>((slice::Slice<T>){ self.data, self.len })`. `import std::slice;` takes the place of the blank line 3, so that line 5 stays line 5, as spec 8.4 shows it. The file `expect` stays.
5. **Benchmarks:** in [sort_test.cove](../bench/compare/source/sort_test.cove), `(Slice<int>){ in.sorted, in.int_count }` in the 3 calls, with `import std::slice { Slice };`; in [heap_test.cove:168](../bench/compare/source/heap_test.cove#L168), `sort::sort<int>(expected)`.
6. `make PROFILE=release`, then `make PROFILE=release api-docs`. Run `## Verification`, items 1 to 4. `docs/api/` belongs to the commit of steps 1 to 5.
7. **Documents**, as `## Documentation Impact` lists them. Second commit.
8. **`.agents/ssot/`**, as listed there. Third commit.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `lib/std/sort.cove`, `lib/std/heap.cove` |
| Modify | `tests/std/source/sort_test.cove`, `heap_test.cove`, `hash_test.cove` |
| Modify | `tests/run/type_argument_inference/main.cove`, `tests/errors/const_type_argument_sort/main.cove` |
| Modify | `tests/project/test_generics.sh`, `test_std_size_zero.sh`, `test_std_sort.sh` |
| Modify | `bench/compare/source/sort_test.cove`, `bench/compare/source/heap_test.cove` |
| Regenerate | `docs/api/` |
| Modify | `docs/std/sort.md`, `docs/std/map.md`, `docs/std/README.md` |
| Modify | `docs/rationale/arrays-as-slices.md`, `docs/rationale/sorting.md`, `docs/rationale/named-arguments.md` |
| Modify | `docs/spec/8-generics.md`, `docs/from-c/text-memory-and-containers.md`, `docs/tour/memory-containers-and-algorithms.md`, `docs/tour/structs-and-methods.md` |
| Modify | `.agents/ssot/sorting.md`, `.agents/ssot/array-slices.md`, `.agents/ssot/README.md` |

---

## Expected Behaviour

The existing tests keep their expected values. One new unit test, `functions_take_an_array_a_part_and_a_list`, pins what a caller can pass, with no type argument:

| Input | Call | Expected |
|---|---|---|
| `int a[] = { 5, 9, 3, 1, 7 }` | `sort::sort(a[1:4])` | `5, 1, 3, 9, 7` |
| the same | `sort::sort(a)`, then `sort::search(a, 7)` | `1, 3, 5, 7, 9`; `(3, true)` |
| `const int c[] = { 1, 2, 3 }` | `sort::search(c, 4)` | `(3, false)` |
| `List<int>` of `9, 5, 1` | `sort::sort(list[1:])`, then `sort::sort(list[:])` | `9, 1, 5`, then `1, 5, 9` |
| `int grid[2][3] = { { 3, 2, 1 }, { 6, 5, 4 } }` | `sort::sort(grid[1])` | the first row unchanged, the second `4, 5, 6` |
| no elements | `sort::search((Slice<const int>){}, 1)` | `(0, false)`, by the existing test of `search_gives` |

By hand: the rows of _Old calls are errors, with one exception_.

---

## Verification

1. `make test ONLY='std?debug std?--release std?--release?--cflag?-UNDEBUG std-ubsan?debug api* fmt/std run/type_argument_inference errors/const_type_argument_sort project/test_generics project/test_std_sort project/test_std_size_zero project/test_vscode'`. `api/examples` must be `ok`, not `SKIP`; if it is `SKIP`, run `make simdutf` first. No target file changes, so std's target runs are not needed.
2. No old call is left. Each line that this prints must pass one slice:

    ```sh
    grep -rnE 'sort::(heapsort|small_sort|sort_with|sort|search|search_with|sort_stable_with|sort_stable|sort_stable_scratch)(<[^()]*>)?\(' lib tests bench docs README.md
    ```

3. In `bench/compare`, `cove check --root source source/sort_test.cove` and `source/heap_test.cove`, with the cove just built, report only that `[[test]]` and `[[bench]]` need a project's build. `make bench-compare` need not run, as the machine code is the same.
4. The size of `lib/` against the budget: `git diff --numstat <base> -- lib` for all lines. For code lines, count the added and removed lines that are neither blank nor part of a comment.
5. After the documents: `make test ONLY='docs/* site tools gaps/names'`.

---

## Documentation Impact

| File | Change |
|---|---|
| `docs/std/sort.md:16` | "All take the elements as a pointer and a length, as `qsort` and `bsearch` do." → "All take the elements as a [`Slice`](slice.md). An array converts to one, so `sort::sort(values)` needs no length; a `List` passes `list[:]`, and a caller with a pointer passes `(Slice<int>){ p, n }`." |
| `docs/std/sort.md:19` | the sentence on the methods: they are the same functions, for a caller that already has a slice expression, as in `list[1:].sort()` |
| `docs/std/sort.md`, code | 34 `sort::sort(words);`, 40 `sort::search(words, "fig")`, 80 `sort::sort_stable(people)`; `n` stays for the loops. 147 to 150: `people[:].sort();`, `sort::sort_with(people[:], by_age);`, `sort::search_with(people[:], 42, age_is)`, without the variable `all` |
| `docs/std/sort.md`, list | 168 `sort::sort_stable_with(people, .compare = by_name)`; "must not overlap `data`" → "the elements"; "`data` may be null when `n` is 0, as in…" → "An empty slice, whose `data` may be null, is sorted as it is: `(Slice<int>){}` or the slice of a `List` that has not grown." |
| `docs/std/map.md:77` | `sort::sort(words[:]);` |
| `docs/std/README.md:115-117` | below |
| `docs/rationale/arrays-as-slices.md:57` | below |
| `docs/rationale/sorting.md`, Not chosen | the first item → "`sort::sort` taking a pointer and a length, as `qsort` does and as it did at first: the length is written by hand beside an array that has one. The slice compiles to the same instructions." |
| `docs/rationale/named-arguments.md:29` | `sort_stable_with(people, .compare = by_name)` |
| `docs/spec/8-generics.md` | 30 and 253: `sort_with<T>(Slice<T> items, inline …)`. 34: `void sort_with<T>(Slice<T> s, inline …)`. 257 to 259: `sort::sort_with<int>(a, by_age)`, `(a, &by_name)`, `(a, pick)`. 261: `sort_with<T>(items, less<T>)`. The copies' names stay |
| `docs/from-c/text-memory-and-containers.md:67-68` | for an array: `sort::sort(a)`, `sort::search(a, key)`, `sort::sort_with(a, by_age)`, `sort::search_with(a, 42, age_is)`, `sort::sort_stable(a)`; for the first `n`, `a[:n]`; for a `List`, `v[:]`; for a pointer, `(Slice<int>){ p, n }` |
| `docs/tour/memory-containers-and-algorithms.md:13` | the same calls, with `a` and `people` arrays; drop "or `v.as_slice_mut().sort()` with no type argument" for "and `sort::sort(v[:])` sorts a `List`" |
| `docs/tour/structs-and-methods.md:60` | `sort::sort_stable_with(people, .compare = by_name);` |

The book, `docs/conventions/`, `docs/std/slice.md`, `docs/std/string.md`, `ROADMAP.md`, the README and `editors/` show no call with a length and need no change.

**`docs/std/README.md:115-117`** becomes this. The groups for bytes then only have to change its last sentence:

> - Typed arrays: a function that takes or gives an array of `T` uses [`Slice<T>`](slice.md), or `Slice<const T>` when it only reads. An array converts to one where it is wanted, and a caller with a pointer writes `(Slice<T>){ p, n }`. `FileWriter::make`, which can also be given no buffer, takes a pointer and a size, and `FileWriter::over` the slice. Text is a `Str`. Bytes of any type are `const void *` and a size.

**`docs/rationale/arrays-as-slices.md:57`** becomes this. It names examples and no count, so later groups again change only the last sentence:

> std's functions take a typed array of the caller's as a slice: `sort::sort(values)`, `heap::heapify(items)`, `f.read_line(line)`. The array brings its length. A caller with a pointer writes the slice with its length, `f.read_line((Slice<char>){ p, n })`. std::sort's functions are also methods of `Slice`, for a caller that already has a slice, as in `list[1:].sort()`. `FileWriter::make` takes a pointer and a size, since it can also be given no buffer, and `FileWriter::over` takes the slice. Functions that work on the bytes of any type take `const void *` or `void *` and a size.

**`.agents/ssot/`:**

- `sorting.md`, Decisions: "std::sort's nine functions take a `Slice` alone (user decision, 2026-12-27, approving all five groups of `research/std-slice-parameters.md`), replacing the pointer and length of 2026-12-04."
- `sorting.md`, Plan choices, "plan `sort-slices`, 2026-12-27, not the user's and open to change": the `Slice` methods stay and call the functions; the documents show the function first, without its type argument; the bodies read `items.data[i]` unchecked; the `_` steps keep pointers; `sort_stable(a, 0)` and `sort_stable_with(a, 0, .compare = f)` compile and sort the whole array, since `0` is a null allocator.
- `sorting.md` where it says otherwise: line 3, "over a pointer and a length" → "over a `Slice`"; in the plan choices of `std-slices` (19) and `std-slice-apis` (23), add "(replaced by plan `sort-slices`, 2026-12-27)" after "keep their pointer and length".
- `array-slices.md`: in "Add, don't replace", add std::sort's functions to those it no longer holds for, and take out "The rationale's 'not chosen' entry … stays"; in the summary, "five functions take a slice alone" → "five functions and std::sort's nine take a slice alone". The same words are in `README.md:68`.
- `README.md:63`: "over a pointer and a length" → "over a `Slice`".

---

## Potential Challenges

- **Another branch plans the bytes functions** (`io`, `net`, `hash`). It shares `docs/std/README.md:115-117`, `arrays-as-slices.md:57`, `array-slices.md` and `docs/api/`. Whichever comes second rebases onto the first and regenerates `docs/api/`.
- **`sort_test.cove` holds its own line numbers as text**, `1018`, `1025` and `1033`. Change calls in place, on one line each.
- **`sort_stable(a, n)` now fails on its second argument**, not on the count of arguments. A constant 0 there compiles, so look at such calls by eye.
- **Mocks of std::sort's functions**, if a program has them, need the new parameter types. The repository has none.

---

## Critical Files

- [lib/std/heap.cove](../lib/std/heap.cove), `heapify_with`, `heapify` and `_push_last_with`: the precedent, for the parameter's name, the bodies and the twin.
- [lib/std/sort.cove](../lib/std/sort.cove).
- [plans/implemented/std-slice-parameters.md](implemented/std-slice-parameters.md): the same change to five other functions.
- [docs/spec/7-14-arrays-as-slices.md](../docs/spec/7-14-arrays-as-slices.md): what converts to a slice.
- [docs/conventions/doc-comments.md](../docs/conventions/doc-comments.md) and [WRITING.md](../WRITING.md).

---

## Non-Goals

- **The other groups of the report:** bytes, buffers to fill, buffers of a fixed size, the writer's table.
- **The `_` steps of std::sort**, but for `_sort_stable_scratch`.
- **A better error for `sort::sort(p)`.** It would be a change of the type inference in `src/`, for every generic function that takes a slice.
- **Bounds checks in the bodies**, and any change to the algorithms.

---

## Notes

[^zero]: Making this call an error would need a rule in the compiler that a constant 0 is no `Allocator *`, or an allocator parameter that is not a pointer. `Builder::over(local, 0)` has the same effect since plan `std-slice-parameters`, and was accepted there. An enumerator equal to 0 gets a warning of the C compiler.

[^asm]: Two release builds (`-O2`, link-time optimization, clang 20, x86-64) of one program, against today's `lib/` and the trial's. Its 16 kernels, kept out of line, call all nine functions on `int`, `Str` and a 24-byte struct, with a named comparator and a variable one. The `.text` sections are byte for byte the same. So are all 138 kernels and sort functions with `-fno-inline`.

    A smaller program with `sort`, `sort_stable` and `sort_stable_scratch`, compiled for AArch64 and RISC-V 64, also gives the same assembly at `-O2`. With `-fno-inline`, one function differs on those two: `small_sort` keeps a test for more than 32 elements, which clang otherwise removes.

    `sort_stable_scratch` with a comparator in a variable has a seventh argument, before the change and after, so its line goes on the stack in both.

    Times on a Ryzen 9 7900, one pinned core, the lowest of 11 runs each. Other sessions gave a load average of 12 to 16 on 24 threads. `sort` of 4 `int`s 14.7 ns before and 14.6 after, of 4,096 28.5 and 27.8 µs; `sort_with` of 4,096 28.3 and 28.3 µs; `small_sort` of 30 61.0 and 61.3 ns; `search` in 4,096 7.7 and 7.9 ns; `sort_stable` of 4,096 42.3 and 41.2 µs. `heapsort` of 100, 1.54 and 1.61 µs, had the largest difference of the steady rows. The middle run was mostly 1 to 10% above the lowest. `sort_stable_scratch` of 4 `int`s varied from 3.6 to 11 ns in both builds, too much to compare. As the instructions are the same, every difference is noise.

---

## Implementation Notes

- **Three texts more than the plan lists.** `## Documentation Impact` says that the README shows no call with a length. It showed `sort_stable_with<Person>(people, n, .compare = by_name)`, without `sort::`, which the plan's search does not match and which no longer compiles. The README, the `_quicksort` row of spec 8.5 and `.agents/ssot/slices.md` were changed too; the audit found them. The rule they restore: no current text shows std::sort's functions with a pointer and a length, and a record of an earlier choice says what replaced it. A search for the calls without `sort::` finds no other.
