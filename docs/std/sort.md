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
`sort::sort_stable_scratch` sorts through a buffer the caller gives and cannot fail. All take the elements as a
[`Slice`](slice.md). An array converts to one, so `sort::sort(values)` needs no length; a `List` passes `list[:]`, and a
caller with a pointer passes `(Slice<int>){ p, n }`. A module that writes `values[:n]` or `Slice` itself also has
`import std::slice { Slice };`. `import std::sort;` gives `sort::sort`, `sort::sort_with`,
`sort::search`, `sort::search_with`, `sort::sort_stable`, `sort::sort_stable_with`, `sort::sort_stable_scratch`,
`sort::heapsort`, `sort::small_sort` and `sort::less`, and passes on `size_t` and `Error`. The same functions are
methods of a slice, for a caller that already has a slice expression, as in `list[1:].sort()`: `s.sort()`,
`s.search(key)`, `s.sort_stable()`, `s.sort_stable_with(alloc, compare)`, `s.sort_with(compare)`, `s.search_with<K>(key,
compare)`, `s.sort_stable_scratch(scratch, compare)`, `s.heapsort(compare)` and `s.small_sort(compare)`. An array
reaches them through its slice `a[:]`, as in `a[:].sort()`, since a receiver does not convert.

```cove
// words.cove
import std::io;
import std::sort;
import std::string { Str };

int main() {
    Str words[] = { "pear", "fig", "apple", "fig" };
    size_t n = sizeof(words) / sizeof(words[0]);
    sort::sort(words);

    for (size_t i = 0; i < n; i++) {
        io::printf("%.*s\n", (int)words[i].len, words[i].data);
    }

    size_t at, bool found = sort::search(words, "fig");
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
    inline int compare(const Self *other) const {
        return ops::compare(self.age, other.age);
    }
}

int main() {
    Person people[] = { { "Ada", 36 }, { "Bo", 25 }, { "Cy", 36 }, { "Di", 25 } };
    size_t n = sizeof(people) / sizeof(people[0]);
    sort::Error e = sort::sort_stable(people);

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
    inline int compare(const Self *other) const {
        return self.name.compare(other.name);
    }
}

/**
 * The order of two people by age.
 *
 * Parameters:
 * - `a`: one person.
 * - `b`: the other.
 *
 * Returns:
 * - `int`: negative, 0 or positive as `a` is younger than, as old as or older than `b`.
 */
static int by_age(const Person *a, const Person *b) {
    return ops::compare(a.age, b.age);
}

/**
 * The order of a person's age and an age.
 *
 * Parameters:
 * - `p`: the person.
 * - `age`: the age.
 *
 * Returns:
 * - `int`: negative, 0 or positive as the person is younger than, as old as or older than `*age`.
 */
static int age_is(const Person *p, const int *age) {
    return ops::compare(p.age, *age);
}

people[:].sort();    // people is a List<Person>; by name
sort::sort_with(people[:], by_age);
size_t at, bool found = sort::search_with(people[:], 42, age_is);    // the first aged 42 or more
```

`n` is the number of elements; a *comparison* is C's operator for a built-in `T`, else one direct call of `T`'s
`compare`, which the C compiler inlines when the impl is `inline`, or, with a comparator, one call of it, which the C
compiler inlines where it sees its body.

[The `std::sort` reference](../api/std/sort.md) gives each function and method with what it does and costs.

- `sort` and `sort_with` are unstable: equal elements may change order, the same way for the same input. Use
  `sort_stable` when their order matters, or break ties in `compare` (by a second field, or by an index stored in the
  element).
- Stable means that elements `compare` finds equal keep their input order. A stable sort of an arithmetic type gives
  the same result as `sort` (only `-0.0`, `0.0` and NaNs can tell them apart), and `sort` takes about three quarters
  of its time there.
- `sort_stable` and `sort_stable_with` with `alloc` null or left out take their scratch from `mem::heap`. On
  `OUT_OF_MEMORY` the elements are as they were, as a container is after a failed growth. `sort_stable_with` takes
  `alloc` before `compare`, so a call leaves it out by naming `compare`:
  `sort::sort_stable_with(people, .compare = by_name)` ([spec 7.16](../spec/7-16-named-arguments.md)).
- `sort_stable_scratch` needs at least `n - n / 2` and 48 scratch elements, which must not overlap the elements; up to
  `n` is faster. Every build checks the size, from 8 elements up, as fewer are sorted without the scratch. One too short
  prints the line of the call, `main.cove:9: the scratch has length 10 and needs at least 50`, and aborts. The function
  never allocates, so a caller that sorts often can keep one buffer, or take one from an `Arena`.
- The order is `<`: a `const char *` or any other object pointer sorts by address, not by the text it points to.
  Sort `Str` views (`p.to_str()`) to order C strings by their bytes; `String`s sort with `sort::sort<String>`.
  `sort::search(names, "ada")` among `const char *` elements is an error, as it would search for the literal's address
  ([spec 8.3](../spec/8-generics.md#83-type-arguments)).
- A comparator is negative, 0 or positive as its first argument orders before, with or after its second, as `qsort`'s
  and `ops::Ord`'s `compare` are; `sort_with` reads only whether it is negative, `search_with` also whether it is 0.
  Write [`ops::compare(a, b)`](ops.md#compare), not `a - b`, which overflows for ints far apart.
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
- An empty slice, whose `data` may be null, is sorted as it is: `(Slice<int>){}` or the slice of a `List` that has not
  grown.
- `search` needs elements sorted by the same `<`, and `search_with` sorted by an order that `compare` agrees with;
  with several equal elements each gives the first.
- The functions are generic, so each module that sorts a type holds `static` copies of them for it (spec 8.5).
- `sort` is `sort_with` over `less<T>`, -1 when `*a < *b`, else 0, which is enough for the sort but not for
  `search_with`'s `found`.
- `std::sort` has no `import c` line and adds no C file of its own; it imports `std::mem` and `std::error`, whose C
  files a program that imports it holds.
