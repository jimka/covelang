# std::sort

[The standard library](README.md)

`std::sort` sorts and searches arrays by [`ops::Ord`](ops.md), which arithmetic types, enums and pointers to objects
have as C compares them and structs through their `impl ops::Ord`, or arrays of any type by a comparator. `sort::sort`
is an unstable sort after ipnsort, Rust's `sort_unstable`, and `sort::search` a branchless binary search.
Each element type gets its own copy of them, so the comparison is C's `<` or a direct call of the type's `compare`,
which the C compiler inlines, where `qsort` calls a function through a pointer for every comparison. `sort::sort_with`
sorts by a comparator instead, and `sort::search_with` searches by a comparator between an element and a key of any
type, such as one of its fields; each function passed as the comparator gets a copy of its own (spec 8.5), so the C
compiler inlines it too where it sees its body: a function of the calling module, or any with link-time optimization, on
by default in release builds. `sort::sort_stable` and `sort::sort_stable_with` are a stable sort after driftsort, the
stable sort of Rust's standard library, which keeps equal elements in their input order; it needs a scratch buffer, from
the stack when that holds it, else from an [`Allocator`](mem.md), so it returns an [`Error`](error.md).
`sort::sort_stable_scratch` sorts through a buffer the caller gives and cannot fail. All take the elements as a pointer
and a length, as `qsort` and `bsearch` do. `import std::sort;` gives `sort::sort`, `sort::sort_with`, `sort::search`,
`sort::search_with`, `sort::sort_stable`, `sort::sort_stable_with`, `sort::sort_stable_scratch`, `sort::heapsort`,
`sort::small_sort` and `sort::less`, and passes on `size_t` and `Error`. It also gives `s.sort()`, `s.search(key)`,
`s.sort_stable(alloc)` and `s.sort_stable_with(alloc, compare)` on a [`Slice<T>`](slice.md), with the type argument
taken from the slice.

```cove
// words.cove
import std::io;
import std::sort;
import std::string { Str };

int main() {
    Str words[] = { "pear", "fig", "apple", "fig" };
    size_t n = sizeof(words) / sizeof(words[0]);
    sort::sort<Str>(words, n);

    for (size_t i = 0; i < n; i++) {
        io::printf("%.*s\n", (int)words[i].len, words[i].data);
    }

    size_t at, bool found = sort::search<Str>(words, n, "fig");
    io::printf("fig: %zu, %s\n", at, found ? "found" : "not found");

    return 0;
}
```

It prints:

```console
apple
fig
fig
pear
fig: 1, found
```

A stable sort keeps the elements that compare equal in the order they had, here two people of each age:

```cove
// stable.cove
import std::io;
import std::sort;
import std::string { Str };
import std::ops;

struct Person {
    Str name;
    int age;
}

impl ops::Ord for Person {
    inline int compare(const Self *other) const { return (self.age > other.age) - (self.age < other.age); }
}

int main() {
    Person people[] = { { "Ada", 36 }, { "Bo", 25 }, { "Cy", 36 }, { "Di", 25 } };
    size_t n = sizeof(people) / sizeof(people[0]);
    sort::Error e = sort::sort_stable<Person>(people, n, nullptr);

    if (e.failed()) {
        return 1;
    }

    for (size_t i = 0; i < n; i++) {
        io::printf("%d %.*s\n", people[i].age, (int)people[i].name.len, people[i].name.data);
    }

    return 0;
}
```

It prints, Bo before Di and Ada before Cy as in the input:

```console
25 Bo
25 Di
36 Ada
36 Cy
```

A struct sorts by its `impl ops::Ord`, here a `List<Person>` by name. Any other order is a comparator, a function
that is negative, 0 or positive as its first element orders before, with or after its second, which `sort::sort_with`
takes; `sort::search_with` takes one that compares an element with a key, here a person with an age:

```cove
struct Person {
    Str name;
    int age;
}

impl ops::Ord for Person {
    inline int compare(const Self *other) const { return self.name.compare(other.name); }
}

/** The order of two people by age. */
static int by_age(const Person *a, const Person *b) { return (a->age > b->age) - (a->age < b->age); }

/** The order of a person's age and an age. */
static int age_is(const Person *p, const int *age) { return (p->age > *age) - (p->age < *age); }

people.as_slice_mut().sort();    // people is a List<Person>; by name
Slice<Person> all = people.as_slice_mut();
sort::sort_with<Person>(all.data, all.len, by_age);
size_t at, bool found = sort::search_with<Person, int>(all.data, all.len, 42, age_is);    // the first aged 42 or more
```

`n` is the number of elements; a *comparison* is C's operator for a built-in `T`, else one direct call of `T`'s
`compare`, which the C compiler inlines when the impl is `inline`, or, with a comparator, one call of it, which the C
compiler inlines where it sees its body:

| Function | Does | Cost |
| --- | --- | --- |
| `sort::sort<T>(data, n)` | sorts ascending by `<`; unstable, the same order for the same input | `n` < 2: nothing. Else a run check of at most `n - 1` comparisons, which ends the sort when the input is one run, plus `n/2` swaps when it descends. Else `n` ≤ 32: `small_sort`. Else O(n log n) comparisons on average and in the worst case, through `heapsort` after `2 * floor(log2 n)` levels, the ranges of up to 32 elements that partitioning leaves going to `small_sort`. No allocation; at most `2 * floor(log2 n) + 1` nested `quicksort` calls on the stack, each a few words and the element copies its swaps, partitions and insertions hold, below each a `pseudo_median` recursion of at most `floor(log8 n)` calls, and `small_sort`'s buffer of 32 elements, at most 4,096 bytes |
| `sort::sort_with<T>(data, n, compare)` | sorts ascending by `compare`, which is negative when its first element orders before its second; unstable, the same order for the same input | as `sort::sort` |
| `sort::sort_stable<T>(data, n, alloc)` | sorts ascending by `<`, keeping equal elements in their input order; `OUT_OF_MEMORY` when the scratch cannot be had, the elements then unchanged | `n` < 8: insertion, at most `n(n-1)/2` comparisons. Else `n - 1` comparisons when the input is one run, reversed when strictly descending; O(n log n) comparisons in the worst case, O(n log k) for k distinct keys. A scratch of `max(n - n / 2, min(n, 8,000,000 bytes / sizeof(T)), 48)` elements, from a 4,096-byte stack buffer when it fits, else one allocation from `alloc` and one free; up to 20 elements the stack cannot hold, insertion instead. On the stack also at most `2 * floor(log2 n)` nested `quicksort_stable` calls, each with one element copy |
| `sort::sort_stable_with<T>(data, n, alloc, compare)` | as `sort::sort_stable`, by `compare` | as `sort::sort_stable` |
| `sort::sort_stable_scratch<T>(data, n, scratch, scratch_n, compare)` | as `sort::sort_stable_with`, through the caller's `scratch` of `scratch_n` elements; cannot fail | as `sort::sort_stable`, with no allocation and no stack buffer |
| `sort::search<T>(data, n, key)` | `(i, found)`: `i` the first index whose element is not less than `key`, `n` if none; `found` whether `data[i]` equals `key` | none for `n` = 0; else `ceil(log2 n) + 1` comparisons with no branch on their results, then, when `i < n`, one more for `found` |
| `sort::search_with<T, K>(data, n, key, compare)` | `(i, found)`: `i` the first index whose element `compare` does not order before `key`, `n` if none; `found` whether `compare` gives 0 for `data[i]` and `key` | as `sort::search` |
| `s.sort()` | as `sort::sort` on `s.data` and `s.len`, for a `Slice<T>` `s` | an inline call of it |
| `s.search(key)` | as `sort::search` on `s.data` and `s.len` | an inline call of it |
| `s.sort_stable(alloc)` | as `sort::sort_stable` on `s.data` and `s.len` | an inline call of it |
| `s.sort_stable_with(alloc, compare)` | as `sort::sort_stable_with` on `s.data` and `s.len`, for any `T` | an inline call of it |
| `sort::heapsort<T>(data, n, compare)` | sorts ascending by `compare`, `sort::less<T>` for `<`; unstable | O(n log n) comparisons in every case, no recursion, no allocation; slower than `sort` on average |
| `sort::small_sort<T>(data, n, compare)` | sorts ascending by `compare`, `sort::less<T>` for `<`, for short ranges | Up to 32 elements: a 13- or 9-element sorting network on each half (on the whole range below 18) that has 9 elements or more, insertion of the rest of each half, and a merge of the halves through a stack buffer of 32 elements; at most 206 comparisons at 32 and 103 at 17. Insertion sort beyond 32 elements, or when 32 elements take more than 4,096 bytes: at most `n(n-1)/2` comparisons |

- `sort` and `sort_with` are unstable: equal elements may change order, the same way for the same input. Use
  `sort_stable` when their order matters, or break ties in `compare` (by a second field, or by an index stored in the
  element).
- Stable means that elements `compare` finds equal keep their input order. A stable sort of an arithmetic type gives
  the same result as `sort` (only `-0.0`, `0.0` and NaNs can tell them apart), and `sort` takes about three quarters
  of its time there.
- `sort_stable` and `sort_stable_with` with a null `alloc` take their scratch from `mem::heap`. On `OUT_OF_MEMORY` the
  elements are as they were, as a container is after a failed growth.
- `sort_stable_scratch` needs at least `n - n / 2` and 48 scratch elements, which must not overlap `data`; the size is
  checked only in debug builds; up to `n` is faster. It never allocates, so a caller that sorts often can keep one buffer, or take
  one from an `Arena`.
- The order is `<`: a `const char *` or any other object pointer sorts by address, not by the text it points to.
  Sort `Str` views (`p.to_str()`) to order C strings by their bytes; `String`s sort with `sort::sort<String>`.
- A comparator is negative, 0 or positive as its first argument orders before, with or after its second, as `qsort`'s
  and `ops::Ord`'s `compare` are; `sort_with` reads only whether it is negative, `search_with` also whether it is 0.
  Write `(a > b) - (a < b)`, not `a - b`, which overflows for ints far apart.
- Each function passed as a comparator gets its own copy of `sort_with` or `search_with` and of the steps they call,
  so the comparator is a direct call however many a module passes for one type; a variable passed there calls the
  shared copy, with the same result, each comparison through the pointer. The C compiler inlines the comparator where
  it sees its body: a function of the calling module, or any with link-time optimization, on by default in release
  builds; without it, a comparator of another module is a direct call.
- An order that is not total, a `double` NaN or a `compare` that contradicts itself, gives an unspecified order but
  never touches memory outside the `n` elements and the stable sort's scratch, and the elements are only rearranged.
- `sort` and `sort_with` allocate nothing; at most `2 * floor(log2 n)` levels of partitioning, then `heapsort`.
- Each element is moved about twice per partition pass, so for elements of more than about 100 bytes, sort pointers or
  indices and compare through them.
- `data` may be null when `n` is 0, as in an empty `Slice` or a `List` that has not grown.
- `search` needs elements sorted by the same `<`, and `search_with` sorted by an order that `compare` agrees with;
  with several equal elements each gives the first.
- The functions are generic, so each module that sorts a type holds `static` copies of them for it (spec 8.5).
- `sort` is `sort_with` over `less<T>`, -1 when `*a < *b`, else 0, which is enough for the sort but not for
  `search_with`'s `found`. The other exported functions (`quicksort`, `pseudo_median`, `median3`, `partition`,
  `insertion_sort`, `presort`, `network13`, `network9`, `swap_if_less`, `merge_halves`, `bidirectional_merge`,
  `find_run`, `swap`) and the thresholds `SMALL_SORT` (32), `SMALL_SORT_STACK` (4096) and `PSEUDO_MEDIAN` (64) are steps
  of `sort` and `sort_with`, and `sort_stable_buffered`, `driftsort`, `next_run`, `logical_merge`, `quicksort_stable`,
  `partition_stable`, `merge_runs`, `small_sort_stable`, `sort4_stable`, `sort8_stable` and `insert_from`, with
  `STABLE_INSERTION` (8), `STABLE_INSERTION_LARGE` (20), `STABLE_SCRATCH` (48), `STABLE_STACK` (4096), `STABLE_FULL`
  (8000000), `STABLE_MIN_RUN` (64) and `STABLE_UNROLL` (8), steps of the stable sort, some shared; all are exported
  because their copies call them (spec 8.1), and not meant for callers.
- `std::sort` has no `import c` line and adds no C file of its own; it imports `std::mem` and `std::error`, whose C
  files a program that imports it holds.
