# std::slice

[The standard library](README.md)

`std::slice` is typed arrays. `Slice<T>` is a pointer and a length, the way std passes an array of `T`: two words,
which the C ABIs Cove targets pass and return in two registers. It does not own its elements. `Slice<const T>` is its
read-only form, a type of its own whose `data` is a `const T *`, to which a `Slice<T>` converts where one is wanted.

An array converts to a slice where one is wanted, `Slice<int> s = a;` ([spec 7.14](../spec/7-14-arrays-as-slices.md)),
`a[1:3]` is a sub-slice of an array or a slice, a slice is written as a brace list, `Slice<int> s = { p, n };`, or
taken from a [`List`](list.md) or a `SmallList` as `list[:]` and `small[:]`. These two and an arena's
[`Builder`](mem.md) also give one with `as_slice()`, read-only, or `as_slice_mut()`. [std::sort](sort.md) sorts and
searches one with `s.sort()`,
`s.search(key)`, `s.sort_stable()`, `s.sort_stable_with(alloc, compare)`, `s.sort_with(compare)`,
`s.search_with<K>(key, compare)`, `s.sort_stable_scratch(scratch, compare)`, `s.heapsort(compare)` and
`s.small_sort(compare)`. `import std::slice;` gives `slice::Slice`, and passes on `size_t`.

```cove
// totals.cove
import std::io;
import std::list { List };
import std::slice { Slice };
import std::sort;

/**
 * The sum of a slice's elements.
 *
 * Parameters:
 * - `v`: the elements.
 *
 * Returns:
 * - `long`: their sum.
 */
static long total(Slice<const int> v) {
    long sum = 0;

    for (size_t i = 0; i < v.len; i++) {
        sum += v[i];
    }

    return sum;
}

int main() {
    int fixed[] = { 5, 3, 8 };
    Slice<int> all = fixed;
    List<int> scores = {};

    for (int i = 0; i < 6; i++) {
        if (scores.push(i * 7 % 10).failed()) {
            return 1;
        }
    }

    Slice<int> mine = scores.as_slice_mut();
    mine.sort();
    size_t at, bool found = mine.search(8);

    io::printf("array %ld, list %ld, middle four %ld\n", total(all), total(scores.as_slice()), total(mine[1:5]));
    io::printf("8 at %zu, %s\n", at, found ? "found" : "not found");
    scores.free();

    return 0;
}
```

It prints:

```console
array 16, list 25, middle four 17
8 at 5, found
```

The methods of `Slice<T>` are generic and `inline`, so each module that uses them holds `static` copies (spec 8.5),
which the C compiler inlines.

[The `std::slice` reference](../api/std/slice.md) gives each method with what it does and costs.

- A slice is valid as long as its elements are: a slice of a `List` until the list grows or is freed, of a
  `SmallList` also until an inline one is moved, of a `Builder` as its `data()` is, and of an array while the array
  lives.
- `at(i)` and `s[i]` check the index in every build ([spec 7.14](../spec/7-14-arrays-as-slices.md)): one past the end
  prints the index, the length and the Cove line of the call, then aborts. `slice(start, end)`, `slice_from(start)` and
  `x[a:b]` check their bounds in every build too: bounds that cross or pass the end print them, the length and the
  Cove line, then abort. A sub-slice of an array with constant bounds is checked when compiling and calls nothing.
  `s.data[i]` checks nothing.
- A slice is its own walk: `for (const int *x = s.next(); x != nullptr; x = s.next())` uses up `s`, so walk a copy
  (`s.iter()`) to keep it. At `-O2` the loop compiles to the instructions of an index loop over `s.data`, vectorized
  where an index loop is.
- Every method of `Slice` but `next`, `std::sort`'s included, is const, and `at` returns a `T *`: the elements
  are not the slice's own, so a `const Slice<int>` cannot point elsewhere but its elements stay writable and sortable,
  as with C's `int *const` and C++'s `const std::span<int>`. Read-only access is the element type's: a `Slice<const int>`'s `at` gives `const int *`.
  An array and a `Slice<T>` convert to a `Slice<const T>` where one is the target, as an argument, initializer, return
  value or right operand of `=` ([spec 7.14](../spec/7-14-arrays-as-slices.md)); `as_const()` stays for other places,
  and on a `Slice<const int>` gives a `Slice<const int>` again.
- `slice(0, 0)` on an empty slice whose `data` is null gives null and 0: it adds `start` only when `start` is not 0,
  since C23 leaves `null + 0` undefined.
- `import std::sort;` adds `s.sort()`, `s.search(key)` and `s.sort_stable()` to every `Slice<T>` whose `T` has
  `ops::Ord`, and `s.sort_stable_with(alloc, compare)` to every `Slice<T>`, with the type argument taken from the
  slice: `v.as_slice_mut().sort()`. Its `alloc` defaults to null, `mem::heap`, and a call leaves it out by naming
  `compare`: `s.sort_stable_with(.compare = by_name)` ([spec 7.16](../spec/7-16-named-arguments.md)). A `Slice` of
  another type keeps its other methods; `.sort()` on it is Cove's bound error. Sorting a `Slice<const T>` would write
  through `const T *`, which Cove reports at the call, naming the line of `std::sort` that writes
  ([spec 8.4](../spec/8-generics.md#84-checking-generic-bodies)).
- `List<T>::as_slice()`, `SmallList<T, C>::as_slice()` and `Builder<T>::as_slice()` give the elements in use as a
  `Slice<const T>`, and their `as_slice_mut()` as a `Slice<T>`, as their `data()` and `data_mut()` give the elements
  ([the rules](README.md#rules-for-every-module)). So a function that only reads takes `v.as_slice()` with no
  `as_const()`, as it takes an array, and `std::list` and `std::mem::arena` pass `Slice` on.
- `c[i]` on one of std's lists or on a `Deque` is checked as a slice's is, and so is `list[a:b]` on a `List` or a
  `SmallList`, which is a `Slice` ([spec 7.14](../spec/7-14-arrays-as-slices.md)). So `list[:]` is the short form of
  `list.as_slice_mut()`, or of `list.as_slice()` on a `const` list ([std::list](list.md)).
- `Str` stays std's view of bytes, with the same `s[i]`, `x[a:b]`, `at`, `slice` and `slice_from`, checked as a slice's
  are ([std::string](string.md)). Functions that write, send or hash untyped bytes, such as
  `hash::rapidhash` and `file.write`, take a `Str`, which `bytes_of(slice)` of `std::string` gives. The
  functions that read bytes into a buffer, such as `file.read_bytes`, take a `Slice<char>`, which `room_of(slice)`
  gives.
- `std::slice` imports `std::libc::io` and `std::libc::stdlib`, and has a C file of its own for the functions that
  report an index past the end and bounds out of range, which every check of `at`, `slice`, `slice_from`, `s[i]` and
  `x[a:b]` calls, also those of `Str`, std's lists and `Deque`, and the lists' `insert`, `remove` and `swap_remove`.
