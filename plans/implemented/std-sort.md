# std::sort — Implementation Plan

## Overview

The standard library gets sorting, in one new module, `std::sort` ([lib/std/sort.cove](lib/std/sort.cove), new):

- **`sort<T: ops::Ord>(T *data, size_t n)`**, an *unstable* sort (equal elements may change order) after ipnsort, the sort of Rust's standard library since 1.81: a check for an input that is already one sorted or strictly descending run, quicksort with a branchless partition, a pivot from a recursive median of medians, a separate step for runs of elements equal to an earlier pivot, insertion sort for short ranges, and heapsort when quicksort goes bad.
- **`search<T: ops::Ord>(const T *data, size_t n, T key)`**, a branchless binary search returning `(size_t index, bool found)`, Go's `slices.BinarySearch`.
- The steps those two call, which a generic's copy needs exported (spec 8.1), among them `small_sort<T>`, the one function the later SIMD pass replaces, and `heapsort<T>`, also useful on its own.

Every function is generic and bounded by `ops::Ord`, so each element type gets its own copy, and a comparison is C's `<` for a built-in type or a direct call of the type's `compare` for a struct, which the C compiler inlines. `qsort` calls a function pointer for every comparison. The same change gives `std::string`'s `Str` an `impl ops::Ord`, so the compiler port can sort string keys with `sort<Str>`, and adds a test file, a docs page and the documentation lines that every std module gets. Neither the compiler nor the spec changes.

**Budget: 0 lines of `src/`.** `lib/std/sort.cove`: at most 155 lines of code (lines that are neither blank nor comments, braces included) and 270 lines in all. `lib/std/string.cove`: at most 5 more code lines and 8 more lines in all. The prototype has 142 code lines.[^prototype] The test is about 230 lines and the docs page about 110.

---

## Decisions Made by the User

Binding; not open to change in this plan.

1. `ROADMAP.md`'s tier 1 row: an unstable sort after ipnsort, a stable sort after driftsort *if wanted*, and a branchless binary search, monomorphized so the comparison inlines (Principles: performance first, every plan states the cost of each function).
2. std's zero-cost rule: a caller pays only for what they use or opt into.
3. SIMD (2026-11-26, `.agents/ssot/simd-in-std.md`): portable code first; sorting networks or a vector sort for arithmetic keys come in a later SIMD pass, in a small-sort leaf module under `std::sort` with a `portable` submodule. This plan has no SIMD, and keeps the small-sort step behind one function that the pass can replace without changing its signature.
4. 64-bit targets only; types CamelCase, functions and modules snake_case, constants uppercase; single-capital type parameters as `List<T>` uses.
5. Every declaration in `lib/std` has a doc comment (`docs/std/README.md`, Rules for every module). Tests are Cove-native, in `tests/std/source/`, run by `cove test`.
6. Containers, allocators and errors follow `.agents/ssot/containers.md`, `memory.md` and `errors.md`. This plan allocates nothing and returns no `Error`, so they constrain nothing here.

---

## Architecture Decisions

### Follow `std::pool`'s shape: a module of generic functions over `ops::Ord`

`lib/std/sort.cove` is laid out as [lib/std/pool.cove](lib/std/pool.cove) is: the license header, a `//` header comment naming the docs page, imports through `std::libc::<topic>` modules, `export { size_t };` because its API takes `size_t`, constants in an `enum : size_t`, and generic functions with a doc comment each. Bounds are `ops::Ord`, as `test::equal<T: ops::Eq + Show>` bounds by an operator trait ([lib/std/test.cove:272](lib/std/test.cove#L272)). The module declares only generics, so it has no C file of its own (spec 8.5).

### Elements are a pointer and a length

`sort` and `search` take `T *data, size_t n` (`const T *` for `search`), as `qsort` and `bsearch` do. A `List<T>` is sorted as `sort::sort<int>(v.data(), v.len())`, a `SmallList` the same way, and an array as `sort::sort<int>(a, n)`. `data` may be null when `n` is 0, which is what `List::data()` returns before the first growth ([lib/std/vec.cove:80](lib/std/vec.cove#L80)).[^pointer-length]

### The order is the element type's `ops::Ord`, and nothing else

`sort<T>` orders by `T`'s `<`: C's operator for arithmetic types, enums and object pointers, or the `compare` of the type's `impl ops::Ord` for a struct (spec 8.8). A custom order is an `impl ops::Ord` on the element type. A second order on the same type is a struct that composes it, `struct ByAge { compose Person p; }`, with its own impl. There is no comparator parameter.[^ord-only] The language lacks what a typed, inlined comparator needs: a trait cannot take type parameters (spec 3.3), so no trait can name a `less(const T *, const T *)` for the element type, and a bound's static functions cannot be called yet ([docs/spec.md:1443](docs/spec.md#L1443)). The report puts the choice to the user.

### No stable sort in this plan

Only the unstable sort is built. The compiler port sorts the keys of maps and sets, which are unique, so an unstable sort gives the same output as a stable one, and `sort` is deterministic: the same input always gives the same order.[^stable] driftsort needs a buffer, an allocator and an `Error`, and waits for a caller that needs equal elements kept in order.

### ipnsort's structure, without its small-sort kernels and its second partition

`sort` keeps from ipnsort: the run check up front, the recursion limit of `2 * floor(log2(n))` levels before heapsort, the pivot sampled at 0, 4/8 and 7/8 of the range and refined by a recursive median of three from 64 elements, the *equal-pivot step* (when the chosen pivot is not greater than the previous level's pivot, every element not greater than it is equal to it, so those are split off in one pass and skipped), recursion into the left part only, and the branchless cyclic Lomuto partition, which moves each element twice and branches only on the loop. It leaves out ipnsort's sorting networks and bidirectional merges for short ranges, which are the later SIMD pass's work (user decision 3), and its branchy Hoare partition for elements above 96 bytes.[^ipnsort-parts]

| Range | Step |
| --- | --- |
| `n` ≤ 20 | `small_sort`, insertion sort |
| `n` > 20, one non-descending run | nothing more: `n - 1` comparisons |
| `n` > 20, one strictly descending run | reversed in place |
| otherwise | `quicksort`; parts of ≤ 20 go to `small_sort`; past the limit, `heapsort` |

### The steps are exported, documented as steps

A copy of a generic function that is not `static` may not use a `static` function of its module ([docs/spec.md:1264](docs/spec.md#L1264)), and `sort` must not be `static`. So every step `sort` calls is exported, with a doc comment that says it is a step of `sort`, exported because `sort`'s copies call it, as [lib/std/bench.cove:37](lib/std/bench.cove#L37) does for `sink`. This departs from the code conventions' rule that sub-functions stay private; Cove gives no other way for a generic. `heapsort` and `small_sort` are also documented for direct use.

### `small_sort` is the seam for the SIMD pass

`void small_sort<T: ops::Ord>(T *data, size_t n)` sorts any short range and is the only small-range sort `sort` and `quicksort` call. The SIMD pass changes its body, or moves it into the leaf module that `std::sort` then imports, and keeps the signature.

### `search` selects with `__builtin_unpredictable`

The loop of `search` halves the length and moves `base` with a conditional expression whose condition is wrapped in `__builtin_unpredictable`. Without it, clang 20 turns the select into a branch, and the search is no longer branchless.[^unpredictable]

### `Str` gets `impl ops::Ord`, in `std::string`

`lib/std/string.cove` gains `impl ops::Ord for Str`, whose `compare` calls the inherent `compare(Str)`, so `<` on two `Str` values and `sort<Str>` order by bytes with a prefix first. The orphan rule puts it in `std::string`, the module that declares `Str` (spec 3.5). The inherent `compare(Str)` keeps winning in method calls (spec 3.4, [docs/spec.md:319](docs/spec.md#L319)), so `a.compare(b)` keeps working.[^str-ord]

### Names: `sort::sort`, `sort::search`

The module is `std::sort` and its functions `sort` and `search`, Go's `sort.Sort` and `sort.Search`. A later stable sort would be `sort::stable`. `import std::sort { sort, search };` gives the bare names.

---

## Public API

### `std::sort` ([lib/std/sort.cove](lib/std/sort.cove), new)

```cove
import std::libc::stddef { size_t };
import std::ops;
export { size_t };

enum : size_t {
    SMALL_SORT = 20,       // ranges up to this length are insertion-sorted; Rust's MAX_LEN_ALWAYS_INSERTION_SORT
    PSEUDO_MEDIAN = 64,    // from this length the pivot is a median of medians; Rust's PSEUDO_MEDIAN_REC_THRESHOLD
};

void sort<T: ops::Ord>(T *data, size_t n);
(size_t, bool) search<T: ops::Ord>(const T *data, size_t n, T key);
void heapsort<T: ops::Ord>(T *data, size_t n);
void small_sort<T: ops::Ord>(T *data, size_t n);

// Steps of sort, exported because its copies call them (spec 8.1):
void quicksort<T: ops::Ord>(T *data, size_t n, const T *ancestor, size_t limit);
T *pseudo_median<T: ops::Ord>(T *a, T *b, T *c, size_t n);
T *median3<T: ops::Ord>(T *a, T *b, T *c);
size_t partition_less<T: ops::Ord>(T *v, size_t n, const T *pivot);
size_t partition_not_greater<T: ops::Ord>(T *v, size_t n, const T *pivot);
inline void swap<T>(T *a, T *b);
```

What each does, and its cost (`n` elements; a *comparison* is C's operator for a built-in `T`, else one direct call of `T`'s `compare`, which the C compiler inlines when the impl is `inline`):

| Function | Does | Cost |
| --- | --- | --- |
| `sort<T>(data, n)` | sorts ascending by `<`; unstable, deterministic | `n` ≤ 20: insertion sort, at most `n(n-1)/2` comparisons. Else `n - 1` comparisons when the input is one run, plus `n/2` swaps when it descends. Else O(n log n) comparisons on average and in the worst case, through `heapsort` after `2 * floor(log2 n)` levels. No allocation; at most `2 * floor(log2 n)` nested `quicksort` calls on the stack, each a few words |
| `search<T>(data, n, key)` | `(i, found)`: `i` the first index whose element is not less than `key`, `n` if none; `found` whether `data[i]` equals `key` | `floor(log2 n) + 1` comparisons with no branch on their results, then one more for `found` |
| `heapsort<T>(data, n)` | sorts ascending; unstable | O(n log n) comparisons in every case, no recursion, no allocation; slower than `sort` on average |
| `small_sort<T>(data, n)` | insertion sort | O(n²) comparisons and moves; for short ranges |

Each element type sorted in a module gets its own copies of these functions in that module, as any generic does (spec 8.5).

### `std::string` ([lib/std/string.cove](lib/std/string.cove))

```cove
import std::ops;

impl ops::Ord for Str {
    /** Negative, 0 or positive as this view orders before, with or after `*other` by bytes; a prefix orders first. */
    inline int compare(const Self *other) const { return self.compare(*other); }
}
```

---

## Internal Structure

The prototype's bodies, which the steps below follow. Rust's `core::slice::sort` (`unstable/mod.rs`, `unstable/quicksort.rs`, `shared/pivot.rs`, `unstable/heapsort.rs`) is the reference for each.

**`sort`**: `if (n <= SMALL_SORT)`, `small_sort` and return (this covers `n` < 2 and a null `data`). Then the run check, `bool descending = data[1] < data[0];`, `run` from 2 while `descending ? data[run] < data[run - 1] : !(data[run] < data[run - 1])`. If `run == n`, swap `data[i]` with `data[n - 1 - i]` for `i < n / 2` when `descending`, and return. Else `size_t limit = 0;`, `limit += 2` for each halving of `n` down to 1, and `quicksort<T>(data, n, nullptr, limit)`.

**`quicksort`**, with `ancestor` the pivot of the level above, which lies just left of `data`, or null:

```cove
while (n > SMALL_SORT) {
    if (limit == 0) {
        heapsort<T>(data, n);
        return;
    }

    limit--;
    size_t n8 = n / 8;
    T *pivot = pseudo_median<T>(data, data + n8 * 4, data + n8 * 7, n8);
    bool equal = ancestor != nullptr && !(*ancestor < *pivot);    // pivot == ancestor, the smallest here
    swap<T>(data, pivot);
    size_t k = equal ? partition_not_greater<T>(data + 1, n - 1, data) : partition_less<T>(data + 1, n - 1, data);
    swap<T>(data, data + k);

    if (!equal) {
        quicksort<T>(data, k, ancestor, limit);
        ancestor = data + k;
    } else {
        ancestor = nullptr;
    }

    data += k + 1;
    n -= k + 1;
}

small_sort<T>(data, n);
```

**`median3` and `pseudo_median`**: `pseudo_median` with `n * 8 >= PSEUDO_MEDIAN` replaces each of `a`, `b`, `c` by `pseudo_median` of the points at 0, 4/8 and 7/8 of `n / 8` elements from it, then returns `median3(a, b, c)`. With `n / 8` passed from `quicksort`, a range under 64 elements takes the plain median of three, as Rust's `choose_pivot` does.

```cove
bool x = *a < *b;

if (x == (*a < *c)) {
    return (*b < *c) != x ? c : b;    // a is the smallest or the largest: the median of b and c
}

return a;
```

**`partition_less`**, the branchless cyclic Lomuto partition over `v[0..n)`, `n` ≥ 1, with the pivot outside the range; it returns how many elements are less than `*pivot`, now first. `partition_not_greater` is the same with `!(*pivot < v[r])` and `!(*pivot < saved)`:

```cove
T saved = v[0];    // v[0] becomes the gap that each step fills
T *gap = v;
size_t lt = 0;

for (size_t r = 1; r < n; r++) {
    bool less = v[r] < *pivot;
    *gap = v[lt];
    v[lt] = v[r];
    gap = &v[r];
    lt += less;
}

bool less = saved < *pivot;
*gap = v[lt];
v[lt] = saved;

return lt + less;
```

**`heapsort`**: Rust's form, one loop for building the heap and taking from it: `for (size_t i = n + n / 2; i-- > 0;)`, `node` is `i - n` while `i >= n`, else `swap(&data[0], &data[i])` and `node` 0 with the heap's length `i`; sift down by taking the greater child (`child += child + 1 < len && data[child] < data[child + 1];`) and stopping when `!(data[node] < data[child])`.

**`small_sort`**: for each `i` from 1, when `data[i] < data[i - 1]`, hold `data[i]` in a local and shift the larger elements right one at a time until the held one is not less than the next to its left.

**`search`**:

```cove
if (n == 0) {
    return 0, false;
}

size_t base = 0;

for (size_t len = n; len > 1; len -= len / 2) {
    size_t half = len / 2;
    base = __builtin_unpredictable(data[base + half] < key) ? base + half : base;
}

base += data[base] < key;

return base, base < n && !(key < data[base]);
```

The answer always lies in `[base, base + len]`, so at the end it is `base` or `base + 1`.

A comparison that is not a total order, such as one that reads a NaN or a `compare` that contradicts itself, gives an unspecified order but never reads or writes outside `data[0..n)`: every index above is bounded by the loop that makes it, and every step moves elements only by swaps and the gap, so the result is a permutation of the input.[^safety]

---

## Ordered Implementation Steps

1. **Write `lib/std/sort.cove`.** The license header, then the header comment `// std::sort: an unstable sort after ipnsort and a branchless binary search, generic over ops::Ord so that each`, `// element type's comparison inlines; see the standard library reference, docs/std/sort.md in the Cove repository.` Then the imports, `export { size_t };` with the comment `// Importers get size_t, the type of every length.`, the enum, and the functions in this order: `sort`, `search`, `heapsort`, `small_sort`, then a `//` comment followed by a blank line, `// The steps of sort, exported because its copies call them (spec 8.1).`, then `quicksort`, `pseudo_median`, `median3`, `partition_less`, `partition_not_greater`, `swap`. Bodies as Internal Structure gives them; the sample points `4` and `7` of `n / 8` get a comment naming ipnsort's sampling. Doc comments, first sentence for the caller, then the contract:
    - `sort`: "Sorts the `n` elements at `data` ascending by `<`. Unstable: equal elements may change order, the same way for the same input. `data` may be null when `n` is 0. An order that is not total (a NaN, a `compare` that contradicts itself) gives an unspecified order, never an access outside the `n` elements."
    - `search`: "The first index in the `n` sorted elements at `data` whose element is not less than `key`, `n` if there is none, and whether that element equals `key`. The elements must be sorted by `<`."
    - `heapsort`: "Sorts the `n` elements at `data` ascending by `<` in O(n log n) comparisons in every case, without recursion; `sort` falls back on it, and is faster on average."
    - `small_sort`: "Sorts the `n` elements at `data` ascending by `<` by insertion, in O(n²): `sort`'s step for ranges of up to `SMALL_SORT` elements."
    - each step: what it does, then "A step of `sort`."
    Check: `grep -cvE '^\s*$|^\s*//|^\s*/?\*' lib/std/sort.cove` ≤ 155 and `wc -l < lib/std/sort.cove` ≤ 270; `make` builds.
2. **Add `impl ops::Ord for Str` to `lib/std/string.cove`.** Add `import std::ops;` after `import std::mem { Allocator };` ([lib/std/string.cove:12](lib/std/string.cove#L12)), and the impl of Public API after the closing brace of `impl Str` ([lib/std/string.cove:137](lib/std/string.cove#L137)), with a blank line before and after. Check: `git diff --stat main -- lib/std/string.cove` shows at most 8 inserted lines.
3. **Add a test to `tests/std/source/string_test.cove`**: after `views_compare_and_slice` ([tests/std/source/string_test.cove:94](tests/std/source/string_test.cove#L94)), `[[test]] void views_order_with_operators()` with the `Str` operator rows of Expected Behaviour. Check: `cove test --filter views_order_with_operators` in a copy of `tests/std` passes.
4. **Write `tests/std/source/sort_test.cove`** with the license header and a header comment `// std::sort (docs/std/sort.md): sort, search and heapsort against qsort, on patterns, structs, Str and an order that is not total.` It imports `std::sort`, `std::string { Str }`, `std::ops`, `std::types`, `std::libc::stdlib` (for `qsort`, the oracle and the benchmark's rival), `std::libc::string` (`memcpy`, `memcmp`), `std::test` and `std::bench`. A file-scope xorshift64 generator (`static uint64_t state` and `static uint64_t next()`), file-scope buffers `static int input[LARGE], output[LARGE], expected[LARGE];` with `LARGE` 100000, and a helper that fills `input` by a pattern, sorts a copy with `sort::sort<int>` and another with `qsort`, and compares them with `memcmp`. One `[[test]]` per group of Expected Behaviour, and the `[[bench]]`. Check: `make test` passes, and `cove test --bench --filter sorts_100000_ints` in a copy of `tests/std` prints both variants.
5. **Write `docs/std/sort.md`**, laid out as [docs/std/pool.md](docs/std/pool.md) (Documentation Impact), and add its index line, `nav` entry and the other documentation lines. Check: `make docs` builds with `--strict`; `make test` compiles the page's whole-file block.
6. **Record the decisions**: `.agents/ssot/sorting.md` (new) and its line in `.agents/ssot/README.md`, and a plan-choice line in `.agents/ssot/strings.md` (Documentation Impact). Check: `grep -n 'sorting.md' .agents/ssot/README.md` finds the line.
7. **Count the budget.** `grep -cvE '^\s*$|^\s*//|^\s*/?\*' lib/std/sort.cove` ≤ 155, `wc -l < lib/std/sort.cove` ≤ 270, `git diff --numstat main -- lib/std/string.cove` ≤ 8 inserted lines, and `git diff --stat main -- src docs/spec.md` is empty.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Create | `lib/std/sort.cove` |
| Modify | `lib/std/string.cove` |
| Create | `tests/std/source/sort_test.cove` |
| Modify | `tests/std/source/string_test.cove` |
| Create | `docs/std/sort.md` |
| Modify | `docs/std/README.md` |
| Modify | `docs/std/string.md` |
| Modify | `mkdocs.yml` |
| Modify | `README.md` |
| Modify | `docs/tour.md` |
| Modify | `docs/rationale.md` |
| Modify | `docs/from-c.md` |
| Modify | `ROADMAP.md` |
| Modify | `NOTES.md` |
| Create | `.agents/ssot/sorting.md` |
| Modify | `.agents/ssot/README.md` |
| Modify | `.agents/ssot/strings.md` |

---

## Expected Behaviour

All unit-testable with `cove test` in `tests/std`; "equals `qsort`'s" means `memcmp` of the two sorted copies is 0.

| Case | Expected |
| --- | --- |
| `sort<int>` on every length 0 to 400, each of: random over the whole `int` range, random in `0..2`, ascending, descending, organ pipe (up to the middle, then down) | equals `qsort`'s |
| `sort<int>` on 100000 elements: random, random in `0..3`, organ pipe | equals `qsort`'s |
| `sort<int>(nullptr, 0)`, `sort<int>(a, 1)` | returns; `a[0]` unchanged |
| `heapsort<int>` on 0, 1 and 1000 random elements in `0..99` | ascending, equals `qsort`'s |
| `sort<Pair>` on 1000 `Pair { int key; int id; }` with keys in `0..99` and `impl ops::Ord` by key | keys ascending; every `id` 0 to 999 present once |
| the same `Pair` input sorted twice | the two results are byte-identical: the order of equal keys is the same each time |
| `sort<Str>` on `{ "pear", "fig", "apple", "app", "" }` | `"", "app", "apple", "fig", "pear"` |
| `Str` operators: `a < b` with `a = "ab"`, `b = "abc"`; `b < a`; `a < a`; `"abd" > "abc"`; `"abc" <= "abc"` | true, false, false, true, true |
| `sort<Chaos>` and then `heapsort<Chaos>` on lengths 0 to 2000 in steps of 7, `Chaos { int id; }` whose `compare` returns a random -1, 0 or 1, each run inside a buffer with 4 guard elements on each side | returns; every `id` present once; the guards unchanged |
| `search<int>(nullptr, 0, 5)` | `(0, false)` |
| `search<int>` on `{ 1, 3, 3, 3, 5 }` with key 3, 4, 0, 6, 5 | `(1, true)`, `(4, false)`, `(0, false)`, `(5, false)`, `(4, true)` |
| `search<int>` on `{ 2, 2, 2 }` with key 2 | `(0, true)` |
| `search<int>` on 100000 sorted random elements, for 1000 of their own values and for each value plus 1 | for a value: found, at an equal element, with no equal element before it; for value plus 1: every element before the index is less, the one at it (if any) not less |
| `search<Str>` on the sorted words above, key `"fig"` (a literal where `Str` is the parameter's type) | `(3, true)` |

Benchmark (`[[bench]]`, run by `cove test --bench`, not by `cove test`): `sorts_100000_ints` compares `sort<int>` with `qsort` on 100000 random `int`s, each iteration copying `input` into `output` first, through `bench::compare("sort::sort<int>", "qsort")` and `b.variant()`. The prototype measured `sort` about 5 times faster.[^prototype]

---

## Verification

- `make` builds with clang-tidy and the sanitizers.
- `make test` passes: the std tests in debug, `--release` and `--release --cflag -UNDEBUG`, each running as many tests as the debug run; the docs page's whole-file block compiles with `-Werror` and the strict C flags; `mkdocs build --strict` passes.
- `tests/project/test_vscode.sh` (run by `make test`) finds a doc comment on every declaration of `lib/std/sort.cove` and on the new impl function.
- `cove test --bench --filter sorts_100000_ints` in a copy of `tests/std` prints a line for each variant; `sort::sort<int>` is faster. A run is manual, as no test judges speed.
- The generated C of a `sort<int>` copy compares with `<` and calls no function for it: `cove emit` on a scratch file whose `main` calls `sort::sort<int>(a, n)`, then `grep -n 'partition_less__int' -A12` in its `.c` file, shows `bool less = v[r] < *pivot;`. A manual check.
- The budget counts of step 7.

---

## Documentation Impact

- **`docs/std/sort.md` (new)**, laid out as [docs/std/pool.md](docs/std/pool.md): the back link `[The standard library](README.md)`; an intro paragraph (`std::sort` sorts and searches arrays of any type that has `ops::Ord`: arithmetic types, enums and pointers as C compares them, and structs through their `impl ops::Ord`; each element type gets its own copy, so the comparison is inlined, where `qsort` calls a function per comparison; `import std::sort;` gives `sort::sort`, `sort::search` and `sort::heapsort`, and passes on `size_t`); a whole-file example `// words.cove`, which imports `std::io`, `std::sort` and `std::string { Str }`, sorts `Str words[] = { "pear", "fig", "apple", "fig" };`, prints them with `io::printf("%.*s\n", …)`, and searches for `"fig"` with `size_t i, bool found = sort::search<Str>(words, n, "fig");`; a second fragment, a `cove` block without a file label, showing `struct Person { Str name; int age; }` with `impl ops::Ord for Person` by age and `sort::sort<Person>(people.data(), people.len())` on a `List<Person>`, and `struct ByName { compose Person p; }` for a second order; the cost table of Public API, without the steps; then bullets:
    - Unstable: equal elements may change order, the same way for the same input. Break ties in `compare` (by a second field, or by an index stored in the element) when their order matters.
    - The order is `<`: a `const char *` or any pointer sorts by address, not by the text it points to. Sort `Str` views (`string::view(p)`) to order C strings by their bytes.
    - An order that is not total, a `double` NaN or a `compare` that contradicts itself, gives an unspecified order but never touches memory outside the `n` elements, and the elements are only rearranged.
    - No allocation; recursion at most `2 * floor(log2 n)` levels deep, then `heapsort`.
    - Each element is moved about twice per partition pass, so for elements of more than about 100 bytes, sort pointers or indices and compare through them.
    - `search` needs elements sorted by the same `<`; with several equal elements it gives the first.
    - The other exported functions are steps of `sort`, exported because its copies call them (spec 8.1), and not meant for callers.
    - `std::sort` has no `import c` line and adds no C file of its own.
- **[docs/std/README.md](docs/std/README.md)**: after the `std::pool` line ([docs/std/README.md:24](docs/std/README.md#L24)), add `- [`std::sort`](sort.md), an unstable sort after ipnsort and a branchless binary search, for any type with `ops::Ord`, with the comparison inlined.`
- **[mkdocs.yml](mkdocs.yml)**: after `- std/pool.md` (line 75), add `- std/sort.md`.
- **[docs/std/string.md](docs/std/string.md)**: after the methods of `Str` table, a sentence: "`<`, `<=`, `>` and `>=` on two `Str` values order them as `compare` does, through `impl ops::Ord for Str` ([std::ops](ops.md)), so `sort::sort<Str>` sorts views ([std::sort](sort.md)); `==` is not defined, use `equals`."
- **[docs/tour.md](docs/tour.md)**: in section 7, after the `- **Pools:**` bullet ([docs/tour.md:478](docs/tour.md#L478)), add "- **Sorting:** `import std::sort;` gives `sort::sort<int>(a, n)`, which sorts any type with `<` (a struct through its `impl ops::Ord`) with the comparison inlined, and `size_t i, bool found = sort::search<int>(a, n, key);`. [The reference](std/sort.md) has the details." In section 10's standard library line ([docs/tour.md:827](docs/tour.md#L827)), list `std::sort` after `std::pool`.
- **[docs/rationale.md](docs/rationale.md), "The standard library"** ([docs/rationale.md:1382](docs/rationale.md#L1382)): the first paragraph lists `std::sort`, sorting and binary search, after `std::pool`. Add to **Why**: "`std::sort` is generic over `ops::Ord`, so each element type gets a copy whose comparison is C's `<` or a direct call of the type's `compare`, which the C compiler inlines; `qsort` calls a function pointer per comparison. On 100000 random `int`s it sorts about 5 times faster than glibc's `qsort`." Add to **Not chosen**: "A comparator parameter: a function pointer is inlined only while one comparator per element type is used in a module, and a typed comparator trait needs traits with type parameters, which Cove does not have."
- **[docs/from-c.md](docs/from-c.md), C-patterns table**: after the `Handle<Node>` row ([docs/from-c.md:192](docs/from-c.md#L192)), add `| `qsort(a, n, sizeof a[0], cmp)` and `bsearch` | `sort::sort<int>(a, n)` and `size_t i, bool found = sort::search<int>(a, n, key);`, `import std::sort;` | [The standard library](rationale.md#the-standard-library) |`.
- **[README.md](README.md)**, the standard library line of the feature list (line 84): list `std::sort` after `std::pool`.
- **[ROADMAP.md](ROADMAP.md)**: the "Today std holds" line (line 5) lists `std::sort` (an unstable sort and a binary search) after `std::pool`. In the tier 1 row of `std::sort` (line 38), add at the end: "`sort` and `search` are planned in `plans/std-sort.md`; the stable sort waits for a caller that needs it."
- **[NOTES.md](NOTES.md)**: in the status paragraph, after "`std::pool` has 32-bit typed handles and slot pools.", add "`std::sort` has an unstable sort after ipnsort and a branchless binary search." Update the test count there if `make test` reports another total. Add a row to the plan table when this plan is merged.
- **`.agents/ssot/sorting.md` (new)**, titled `# Sorting`, with a one-line summary, `## Decisions` (user decisions 1 to 3 of this plan, with their dates: the tier 1 row and the SIMD decision of 2026-11-26), `## Plan choices` (not the user's and open to change: pointer and length; the order by `ops::Ord` only, with no comparator; no stable sort; `search` returning `(index, found)`; the names `sort` and `search`; which parts of ipnsort are kept and the thresholds 20 and 64; the steps exported), and `## Known gaps` (a custom order needs an `impl ops::Ord` on the element type or on a struct composing it, until traits take type parameters or function pointers inline reliably; a type-specific small sort, such as a vector sort for integer keys, needs specialisation, which spec 8 defers).
- **[.agents/ssot/README.md](.agents/ssot/README.md)**: after the `[Pools]` line, add `- [Sorting](sorting.md): `std::sort`'s unstable `sort` after ipnsort and branchless `search`, over a pointer and a length, ordered by `ops::Ord` only; no stable sort yet; `small_sort` is the SIMD pass's seam.`
- **[.agents/ssot/strings.md](.agents/ssot/strings.md)**, Plan choices: "`Str` implements `ops::Ord` by `compare` (bytes, a prefix first), so `<` and `sort<Str>` order views; `ops::Eq` is not implemented (`plans/std-sort.md`)."

No existing page refers to a renamed or removed name.

---

## Potential Challenges

- **A step's name in completion.** Every exported step is offered after `sort::`; its doc comment says it is a step, as `bench::sink`'s does.
- **`__builtin_unpredictable` in a generic body.** The prototype compiled it with the strict C flags; if a later Cove change rejects it, the search still works, as a branch.
- **Setting `ancestor` in `quicksort`.** `ancestor` points just left of the current range; it must be set to `data + k` before `data` moves past the pivot, as the snippet does.
- **Debug test time.** The 100000-element cases run unoptimized in the debug run; the prototype's equivalent checks took 0.17 s in a debug build with AddressSanitizer.

---

## Critical Files

- [lib/std/pool.cove](lib/std/pool.cove): the shape to follow, and its `impl<T> ops::Eq` for the impl's doc comment.
- [lib/std/ops.cove](lib/std/ops.cove): `Ord`'s declaration.
- [lib/std/string.cove](lib/std/string.cove): `Str` and its inherent `compare` (line 66).
- [lib/std/bench.cove](lib/std/bench.cove): `compare`, `variant` and `keep`, and `sink`'s doc comment for an exported step.
- [tests/std/source/text/utf8_test.cove](tests/std/source/text/utf8_test.cove): a `[[bench]]` in a std test file.
- [docs/std/pool.md](docs/std/pool.md): the docs page layout.
- [docs/spec.md](docs/spec.md): 8.1 (copies and `static`), 8.7 (bounds), 8.8 (operator traits).

---

## Non-Goals

- **A stable sort** (driftsort): no caller needs it yet; it needs a buffer, so an allocator and an `Error`.[^stable]
- **A comparator or key parameter** (`sort_by`): see the decision above; the report asks the user.
- **Sorting networks, bidirectional merges and vector sorts** for short ranges or arithmetic keys: the SIMD pass, through `small_sort`.
- **A branchy partition for large elements**, ipnsort's choice above 96 bytes: the docs advise sorting pointers or indices.
- **`ops::Eq` for `Str`**: sorting needs only `Ord`; `equals` stays the way to compare views.
- **`Ord` for `String`**: sort `Str` views from `as_str()`.
- **Prefetching and the Eytzinger layout** for `search`: the research report's next steps for very large arrays, for when a measurement asks for them.
- **A method `v.sort()` on `List<T>`**: an impl of `List<T>` with an extra bound is more machinery than `sort::sort<int>(v.data(), v.len())` saves.

---

## Addendum: The Prototype

The prototype was `std::sort`'s functions as a module of a scratch project, with the bodies of Internal Structure, built by the compiler of `main` at f9626f57 (clang 20).

- **Correctness:** sorting every length 0 to 400 in five patterns, and 100000 elements in three, gave `qsort`'s result; `search` passed the checks of Expected Behaviour. A `Chaos` order on lengths 0 to 2000 under `-fsanitize=address,undefined` gave no report and kept every element once. The whole build passed with `-Werror` and the strict C flags of `tests/run.sh`.
- **Speed** (`--release`, nanoseconds per element, `sort` against glibc's `qsort` on random `int`s): 1,000,000 elements 16.6 against 87.4; 1,000,000 elements in `0..3` 1.8 against 43.4; 10,000 elements 7.4 against 56.2; 200 elements 4.7 against 19.8; 30 elements 2.2 against 10.8; 100,000 elements 14.3 against 72.6. `search` took 39 ns on 1,000,000 elements and 6 ns on 200.
- **Thresholds:** with `SMALL_SORT` at 16, 20 and 24, the times on 200, 10,000 and 1,000,000 elements stayed within 7% of one another; 12 was up to 21% slower on 200 elements and 32 up to 19% slower on 10,000. 20 is Rust's value.
- **Code:** 142 code lines and 197 in all, with one-line doc comments.

## Implementation Notes

- **Placement beside `std::hash`.** The plan puts `std::sort`'s index line, `nav` entry, tour bullet and list entries after `std::pool`'s; `std::hash`, merged into the start point after the plan was written, already follows `std::pool` in each, so `std::sort` follows `std::hash`, keeping the order the modules arrived in.
- **The search table as a helper.** Expected Behaviour's `search<int>` rows are checked through `search_gives(data, n, key, at, found)`, since a destructuring declares new names (Multiple return values) and seven rows would need fourteen of them; `test::check` prints the call's text, so a failure still names its row.
- **Extra documentation.** The rationale's Cost paragraph gets one sentence on `sort` (no allocation, the nesting limit, a copy per module and type), which the plan did not list but CLAUDE.md's rationale sections carry; `docs/std/sort.md` also names `data` null when `n` is 0, the copies per module, and the two thresholds among the steps, and its fragment's impls are `inline`, as the cost table's inlining needs.
- **Size.** `lib/std/sort.cove` has 142 lines of code (budget 155) and 242 in all (budget 270); `lib/std/string.cove` gains 6 lines (budget 8); `src/` and `docs/spec.md` are unchanged.
- **Test-first.** The tests were written from Expected Behaviour before the module; with `lib/std/sort.cove` moved aside the import failed, and without the `Str` impl each operator row was the bound error (`'<' on 'struct Str' needs an impl of 'Ord' from std::ops`). With both, every test passed on its first run. Mutated copies of the module failed the tests as they should: a wrong `partition_not_greater` (short inputs, structs), `search` without its last step (three search tests), `heapsort` without the greater child (heapsort and the large inputs); dropping the equal-pivot step or turning to heapsort below 1000 elements kept them passing, as it should, since those change speed, not order.
- **Manual checks.** `cove emit` of a `main` calling `sort::sort<int>` shows `bool less = v[r] < *pivot;` in `partition_less__int`. `cove test --bench --filter sorts_100000_ints` printed `sort::sort<int>` at 1.31 ms and `qsort` at 7.08 ms, 5.41 times as long, while another build was running. The docs' fragment, completed into a program with a `List<Person>` and a `ByName` array, built and sorted both ways.
- **Audit round 1, `search`'s cost.** The plan's cost of `search`, `floor(log2 n) + 1` comparisons, holds only for powers of two: `len -= len / 2` leaves the ceiling of half, so the loop runs `ceil(log2 n)` times before the last comparison (3 comparisons for `n` = 3, not 2). `docs/std/sort.md` now says `ceil(log2 n) + 1`. Invariant restored: the page's cost of each function is its exact count; the plan's table, which the code does not read, keeps its figure.
- **Audit round 1, the heapsort handoff.** The test comment on `CHAOS_MAX` claimed the chaotic lengths reach `quicksort`'s limit; they do not (a chaotic order splits evenly). The handoff was in fact reached by the large inputs, which failed when it was removed, but no test said so. New test `quicksort_turns_to_heapsort_at_its_limit` calls the exported `quicksort` with limits 0, 1 and 2 on 1000 random elements against `qsort`, and `check_chaos` also runs `quicksort` with limit 1, so the handoff runs under an order that is not total too; with `quicksort` returning at its limit without `heapsort`, the new test and the large inputs fail. Invariant restored: every documented step of `sort` has a test that reaches it.
- **Audit round 1, advisory fixes made (pending the user's review).** Each small: the docs say "pointers to objects" (spec 8.8 gives `Ord` to those only), the import gives `small_sort` too, the `ByName` fragment says to sort an array of `ByName` built from each `Person` (not a cast), the stack bound is `2 * floor(log2 n) + 1` nested calls (the first call plus the limit), and the recursion bullet speaks of levels of partitioning. `NOTES.md` puts `std::sort` after `std::hash`, as everywhere else, and gets its plan-table row in this branch, as `std-hash` did; `.agents/ssot/strings.md` and `ROADMAP.md` cite `plans/implemented/std-sort.md`, where the plan ends, and the roadmap row says `sort` and `search` are in `std::sort` rather than planned. Left as is: `Str::compare` calls `memcmp` with a null pointer and length 0 for a zero-initialized view (outside this plan; `Str`'s `data` is documented as never null).
- **Audit round 2, advisory fixes made (pending the user's review).** Each small: `search`'s cost says no comparison for `n` = 0 and the `found` comparison only when `i < n`; the stack bound names `pseudo_median`'s recursion of about `log8(n / 64)` calls below each `quicksort` frame; the tests' length 1000 for `heapsort` and the limited `quicksort` is the constant `MEDIUM`, whose comment says why (its parts stay above `SMALL_SORT` for two levels, so each limit reaches `heapsort`), and the test file's header names `quicksort`. Left as is: the limit test checks the order, not that `heapsort` ran, since the result does not show which step sorted it.
- **Audit round 3 (final), fixes made.** The page's `pseudo_median` depth was `log8(n / 64)` calls, two frames short: `quicksort` passes `n / 8`, and the recursion goes on while that is at least 8, so it nests `floor(log8 n)` calls; the page now says at most that, and the rationale's Cost sentence says `2 * floor(log2 n) + 1` nested `quicksort` calls, as the page does. Invariant restored: every stated bound is the code's exact bound. `.agents/ssot/sorting.md` listed "the elements are a pointer and a length" among the plan choices open to change, though the user decided it on 2026-12-04 (its Decisions paragraph); it is now a decision only. Advisory, done: `pseudo_median`'s doc comment says each of `a`, `b` and `c` starts `n` elements and is sampled at 0, 4/8 and 7/8 of them. The round cap of three was reached, so these fixes had no further review round; they change two figures, one sentence and one comment.
- **Verification run.** `make` (debug_checked, clang-tidy gate) passed, and `make test` through the guarded wrapper ran 521 cases at the final tree: 520 passed, `tests/std` in its three builds, the docs page's whole-file block and `mkdocs build --strict` among them, and `project/test_watch` failed at its line 115, a count of `waiting for changes` lines after a 1.5 s sleep, while other worktrees' checks ran beside it; run alone twice, in a fresh copy of the fixture, it passed both times, and the branch changes nothing it watches. `NOTES.md`'s count of cases, 342 and already stale, is now 521, as the plan asks.

## Notes

[^prototype]: The prototype is described in Addendum: The Prototype. Its line count is the basis of the budget: about 10 more code lines for comments that end a line and the header, and doc comments of two to five lines each for 14 declarations.

[^pointer-length]: Std has no slice type yet (`research/tier1-performance.md`, section 5, leaves it open), and every container already hands out a pointer and a length (`List::data()` and `len()`, `Str`'s `data` and `len`). Taking a `List<T> *` would leave arrays and `SmallList` out, and Cove has no overloading to offer both. When a slice type arrives, a `sort` over it is a one-line wrapper.

[^ord-only]: Three comparator forms were considered and left out. (1) A function pointer, `sort_by<T>(T *data, size_t n, bool (*less)(const T *, const T *))`: a probe with clang 20 at `-O2` and `-O3` showed the comparison inlined while one comparator is passed to a static copy in a translation unit, and two indirect calls per comparison once a second comparator is passed to the same copy, so the cost depends on code elsewhere in the module, which the cost rule cannot state honestly. (2) A comparator trait with `void *` parameters, `trait Less { bool less(const void *a, const void *b) const; }`, as a second type parameter: it inlines, but every comparator casts its arguments, and a wrong cast is silent. (3) A typed comparator trait, `trait Less<T>`: traits take no type parameters (spec 3.3), and a trait function's own type parameter cannot be fixed to the element type by an impl. `ROADMAP.md`'s research (`research/tier1-performance.md`, section 3.5) proposed form (3) with a comparator value, before the trait rules were settled. The `fn R(P)` syntax of `research/function-pointer-syntax.md` would not change the inlining of form (1).

[^stable]: The compiler port "gets stable output by sorting keys where it writes them" (`ROADMAP.md`, After tier 1): stable there means the same output on every run, which any deterministic sort gives. `sort` uses no randomness: pivots are sampled at fixed positions. Map and set keys are unique, so the order of equal elements never shows. A driftsort port is about as large again as this module, plus the buffer's allocation and an `Error` result.

[^ipnsort-parts]: Rust's small-sort kernels (sorting networks of 9 and 18 elements, bidirectional merges into a stack buffer) are where most of ipnsort's code is, and they are the sorting networks the SIMD decision assigns to the later pass. The branchy cyclic Hoare partition for elements above 96 bytes is about 40 lines for a case the docs can steer around. The pattern-breaking shuffle of pdqsort is not in ipnsort either: the median of medians and the heapsort limit replace it. The cyclic Lomuto partition was kept over the plain branchless Lomuto, which swaps each element with three copies instead of two moves; its loop is the same size.

[^unpredictable]: With `base = data[base + half] < key ? base + half : base;`, clang 20 at `-O2` emitted `jl` in the loop of a `search<int>` copy; with `__builtin_unpredictable` around the condition it emitted `cmovl`, as the research report's branchless lower bound needs. Multiplying by the comparison, `base += (size_t)(data[base + half] < key) * half;`, also came out as a branch.

[^str-ord]: Sorting string keys is the port's main use of `sort`, and `Str` is the language's string view (spec 7.7). The impl must live in `std::string` or `std::ops` by the orphan rule, so a user cannot add it. A prototype with a struct that has both an inherent `compare(S)` and `impl ops::Ord` with `compare(const S *)` built and sorted with `-Werror`, `a.compare(b)` calling the inherent one.

[^safety]: Rust's ipnsort makes the same promise for a comparison that is not a total order. Here it follows from the loops: `small_sort` stops at index 0, the run check and `partition_*` stop at `n`, `partition_*` returns at most `n`, `heapsort` checks `child < len`, and the pivot comes from three points inside the range. The prototype's `Chaos` test under AddressSanitizer is the check.
