# std::sort

[The standard library](README.md)

`std::sort` sorts and searches arrays of any type that has [`ops::Ord`](ops.md): arithmetic types, enums and pointers to
objects as C compares them, and structs through their `impl ops::Ord`. `sort::sort` is an unstable sort after ipnsort,
the sort of Rust's standard library, and `sort::search` a branchless binary search. Each element type gets its own copy
of them, so the comparison is C's `<` or a direct call of the type's `compare`, which the C compiler inlines, where
`qsort` calls a function through a pointer for every comparison. Both take the elements as a pointer and a length, as
`qsort` and `bsearch` do. `import std::sort;` gives `sort::sort`, `sort::search`, `sort::heapsort` and
`sort::small_sort`, and passes on `size_t`. It also gives `s.sort()` and `s.search(key)` on a [`Slice<T>`](slice.md),
with the type argument taken from the slice.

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

A struct sorts by its `impl ops::Ord`, here a `List<Person>` by age. A second order on the same type is a struct that
composes it, with an impl of its own; sort an array of those, each built from a `Person`:

```cove
struct Person {
    Str name;
    int age;
}

impl ops::Ord for Person {
    inline int compare(const Self *other) const { return (self.age > other.age) - (self.age < other.age); }
}

people.as_slice().sort();    // people is a List<Person>; by age

struct ByName { compose Person p; }

impl ops::Ord for ByName {
    inline int compare(const Self *other) const { return self.p.name.compare(other.p.name); }
}
```

`n` is the number of elements; a *comparison* is C's operator for a built-in `T`, else one direct call of `T`'s
`compare`, which the C compiler inlines when the impl is `inline`:

| Function | Does | Cost |
| --- | --- | --- |
| `sort::sort<T>(data, n)` | sorts ascending by `<`; unstable, the same order for the same input | `n` < 2: nothing. Else a run check of at most `n - 1` comparisons, which ends the sort when the input is one run, plus `n/2` swaps when it descends. Else `n` ≤ 32: `small_sort`. Else O(n log n) comparisons on average and in the worst case, through `heapsort` after `2 * floor(log2 n)` levels, the ranges of up to 32 elements that partitioning leaves going to `small_sort`. No allocation; at most `2 * floor(log2 n) + 1` nested `quicksort` calls on the stack, each a few words and the element copies its swaps, partitions and insertions hold, below each a `pseudo_median` recursion of at most `floor(log8 n)` calls, and `small_sort`'s buffer of 32 elements, at most 4,096 bytes |
| `sort::search<T>(data, n, key)` | `(i, found)`: `i` the first index whose element is not less than `key`, `n` if none; `found` whether `data[i]` equals `key` | none for `n` = 0; else `ceil(log2 n) + 1` comparisons with no branch on their results, then, when `i < n`, one more for `found` |
| `s.sort()` | as `sort::sort` on `s.data` and `s.len`, for a `Slice<T>` `s` | an inline call of it |
| `s.search(key)` | as `sort::search` on `s.data` and `s.len` | an inline call of it |
| `sort::heapsort<T>(data, n)` | sorts ascending; unstable | O(n log n) comparisons in every case, no recursion, no allocation; slower than `sort` on average |
| `sort::small_sort<T>(data, n)` | sorts ascending by `<`, for short ranges | Up to 32 elements: a 13- or 9-element sorting network on each half (on the whole range below 18) that has 9 elements or more, insertion of the rest of each half, and a merge of the halves through a stack buffer of 32 elements; at most 206 comparisons at 32 and 103 at 17. Insertion sort beyond 32 elements, or when 32 elements take more than 4,096 bytes: at most `n(n-1)/2` comparisons |

- Unstable: equal elements may change order, the same way for the same input. Break ties in `compare` (by a second
  field, or by an index stored in the element) when their order matters.
- The order is `<`: a `const char *` or any other object pointer sorts by address, not by the text it points to.
  Sort `Str` views (`string::view(p)`) to order C strings by their bytes.
- An order that is not total, a `double` NaN or a `compare` that contradicts itself, gives an unspecified order but
  never touches memory outside the `n` elements, and the elements are only rearranged.
- No allocation; at most `2 * floor(log2 n)` levels of partitioning, then `heapsort`.
- Each element is moved about twice per partition pass, so for elements of more than about 100 bytes, sort pointers or
  indices and compare through them.
- `data` may be null when `n` is 0, as in an empty `Slice` or a `List` that has not grown.
- `search` needs elements sorted by the same `<`; with several equal elements it gives the first.
- The functions are generic, so each module that sorts a type holds `static` copies of them for it (spec 8.5).
- The other exported functions (`quicksort`, `pseudo_median`, `median3`, `partition`, `insertion_sort`, `presort`,
  `network13`, `network9`, `swap_if_less`, `merge_halves`, `swap`) and the thresholds `SMALL_SORT` (32),
  `SMALL_SORT_STACK` (4096) and `PSEUDO_MEDIAN` (64) are steps of `sort`, exported because its copies call them
  (spec 8.1), and not meant for callers.
- `std::sort` has no `import c` line and adds no C file of its own.
