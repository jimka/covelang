# Arrays as slices

An array becomes a `std::slice::Slice`, a pointer and a length, where the compiler sees that a slice is wanted. A `Slice<T>` becomes a `Slice<const T>` there. On a slice, `s[i]` reads element `i`, with its index checked in every build. On a `Str`, std's view of a text, `s[i]` reads byte `i` and `s[a:b]` gives a part, checked in the same way. On a `List`, `list[i]` is element `i` to read or to change, and `list[a:b]` is a slice of a part. A `SmallList` has both too, and a `SegmentedList` and a `Deque` have `[i]`. Every type that gives a slice of its elements, such as a `Heap`, has `[a:b]`. Rules: [spec 7.14](../spec/7-14-arrays-as-slices.md).

```cove
// sums.cove
import std::io;
import std::slice { Slice };

static const int primes[] = { 2, 3, 5, 7 };

long total(Slice<const int> s) {
    long sum = 0;

    for (size_t i = 0; i < s.len; i++) {
        sum += s[i];
    }

    return sum;
}

int main() {
    int counts[] = { 1, 2, 3 };
    Slice<int> all = counts;

    io::printf("%ld %ld\n", total(primes), total(all));

    return 0;
}
```
```c
// generated C, abridged
static const int sums__primes[] = {2, 3, 5, 7};
long sums__total(struct std__slice__Slice__const_int s) {
    long sum = 0;
    for (size_t i = 0; i < s.len; i++) {
        sum += std__slice__Slice___at__const_int(&s, i, "sums.cove", 11)[0];
    }
    return sum;
}
int main(void) {
    int counts[] = {1, 2, 3};
    struct std__slice__Slice__int all = { counts, 3 };
    std__io__printf("%ld %ld\n", sums__total((struct std__slice__Slice__const_int){ sums__primes, 4 }),
                   sums__total(((union { struct std__slice__Slice__int from; struct std__slice__Slice__const_int to; }){ all }).to));
    return 0;
}
```

`x[a:b]` gives the elements from `a` up to `b` as a slice, on an array or a slice. `x[:b]`, `x[a:]` and `x[:]` leave a bound out. Cove checks the bounds in every build. On an array with constant bounds, `x[a:b]` is a brace list that the compiler checks when compiling: a constant that a static initializer can hold. Otherwise it calls `slice` or `slice_from` with the call's place:

| Cove, in `sums.cove`, with `static int keep[6]`, `int counts[4]` and `size_t n`, on line 30 | Generated C |
| --- | --- |
| `static Slice<int> part = keep[1:3];` | `static struct std__slice__Slice__int sums__part = { (sums__keep) + (1), (3) - (1) };` |
| `Slice<int> mid = counts[1:n];` | `struct std__slice__Slice__int mid = std__slice__Slice___slice__int(&(struct std__slice__Slice__int){ counts, 4 }, 1, n, "sums.cove", 30);` |

std's functions take a typed array of the caller's as a slice: `sort::sort(values)`, `heap::heapify(items)`, `f.read_line(line)`. The array brings its length. A caller with a pointer writes the slice with its length, `f.read_line((Slice<char>){ p, n })`. A part of an array or a list is a slice too: `sort::sort(list[1:])`. `FileWriter::make` takes a pointer and a size, since it can also be given no buffer, and `FileWriter::over` takes the slice.

Bytes have two types of their own. Bytes to write, send or hash are a `Str`, and a buffer to read bytes into is a `Slice<char>`. For an array of any type, `bytes_of(numbers)` gives the `Str` and `room_of(numbers)` the slice, to which a `char` array also converts by itself. No slice converts to a slice of another element type by itself, since its length would change its meaning: 4 `int`s are 16 bytes. Where a function fills the whole array or fails, as `f.read_exact(numbers)` and `rng.fill(numbers)` do, it returns no count, so it takes a slice of any type.

A function that writes text into a buffer of a fixed least size, such as `fmt::format_int`, `Address::format` or `utf8::encode`, takes a `Slice<char>` and checks its length in every build. A buffer that is too short is reported at the first call, whatever the value, and not overrun by the first long text.

A container passes to a slice parameter as it is. It becomes the call of its own `as_slice()`, or of `as_slice_mut()` where the callee may change the elements:

| Cove, in `sums.cove`, with `List<int> list` and `import std::sort;` | Generated C |
| --- | --- |
| `total(list)` | `sums__total(std__list__List__std__slice__AsSlice__as_slice__int(&list))` |
| `sort::sort(list)` | `std__sort__sort__int(std__list__List__std__slice__AsSliceMut__as_slice_mut__int(&list))` |

A `List`, a `SmallList`, a `Heap` and an arena's `Builder` do this, and so does a type of your own with an impl of `std::slice`'s `AsSlice` or `AsSliceMut`. The same impls give these types `x[a:b]`, a part of the slice:

| Cove, in `sums.cove`, with `Heap<int> heap`, on line 40 | Generated C |
| --- | --- |
| `total(heap[:3])` | `sums__total(std__slice__Slice___slice__const_int((struct std__slice__Slice__const_int[1]){ std__heap__Heap__std__slice__AsSlice__as_slice__int(&heap) }, 0, 3, "sums.cove", 40))` |

**Why.** A slice exists to prevent one mistake: an array's length written by hand beside it. Such a length is written as in `{ counts, sizeof(counts) / sizeof(counts[0]) }`, or kept as a count that drifts from the array. The compiler can count it where the slice is made. `*s.at(i)` was the checked form, and it was longer to write than the unchecked `s.data[i]`, so code took the unchecked one. `s[i]` makes the checked form the short one.

Every language with built-in slices turns an array into a slice without its length written: Go, Rust, Zig, D, Odin and C3. Rust, Zig, D and C3 do it implicitly. All of them index a slice with `[]`.

The bounds of a sub-range, `f(a + i, j - i)`, are the second place where a hand-written length goes wrong. `x[:]` gives a slice where no target type is written, as with `auto` or a receiver. `slice` checks in every build, so that the check of `s[i]` can trust a slice's length. Unchecked, `s[0:9]` on four elements would make a slice whose `s[6]` passes its check and reads past the array.

`Str` has the same forms for the same reason: what a reader writes first, `word[0]` and `word[0:3]`, should work and be checked. `Str::slice` checked nothing before. It now does, as `s[a:b]` is `s.slice(a, b)`, and `s[i]` trusts the length that `slice` gave. Where the bounds are proven and a measurement shows the check, `(Str){ s.data + a, b - a }` is the unchecked form.

A `List` has them too, since `list[0]` is what a reader writes first there as well. A `List` owns its elements, where a slice only views them. So the list's own `const` decides whether `list[i]` can be written: it calls `at` on a `const` list and `at_mut` on any other. That is C's rule for an array, whose elements are `const` when the array is. `list[a:b]` is a part of the list's slice, so `list[:]` is the slice of a whole list where an initializer or a `return` wants one. `List::at` checked in debug builds only before. It now checks in every build, as `list[i]` is `*list.at_mut(i)`.

A list as an argument needs no `[:]`, for the reason that an array needs none and a `String` passes for a `Str`: the parameter's type already says what is wanted. `sort::sort(list)` changes the list and nothing at the call shows it. `sort::sort(array)` does the same. A `const` container stays unchanged, as only its read-only slice converts.

`SmallList`, `SegmentedList` and `Deque` have `[i]` by the same rules, since a reader who knows `list[0]` expects it on every container with positions. `at` and `at_mut` of all four check in every build, and so do `insert`, `remove` and `swap_remove` of the two lists that have them. In a release build before, `list.remove(7)` on two elements wrote outside the list's block, and the program ended later with `double free or corruption`.

`[a:b]` is a slice, a pointer and a length, so the elements must lie side by side. A type says that they do with an impl of `AsSlice` or `AsSliceMut`, so the traits that let it pass as an argument also decide whether it has `[a:b]`. A `Heap` has only the first, so `heap[0:3]` is read-only. A `SegmentedList` keeps its elements in several shelves, and a `Deque`'s may wrap around the end of its block. No single slice covers them, so `d[a:b]` is an error. `d.as_slices()` gives a deque's two runs, and `d.make_contiguous()[a:b]` moves the elements into one run first.

**Cost.** None for the conversions: the length is a constant, the `const` conversion is a union read that compiles to nothing, and a container's is the call you would write. The index check costs this much, as measured in `research/language-slices.md`, section 4:

| Code | Cost of the index check |
| --- | --- |
| A loop up to `s.len` | nothing, since clang removes the check |
| A binary search | about 4 to 5% |
| A gather by data-dependent indices | about 55% |

`s.data[i]` skips the check where the index is already proven. A sub-slice costs two compares and a cold call. Clang removes the compares and the call when it can prove the bounds. On an array with constant bounds, a sub-slice costs nothing at all.

On a `Str`, a loop up to `s.len` over `s[i]` takes as long as one over `s.data[i]`. The check of `slice` is in std's own functions too, which call it. This is their time before and after, in a program built in the release profile on a Ryzen 9 7900 with clang 20.1:

| Work | `slice` unchecked | `slice` checked |
| --- | --- | --- |
| `cut` at each space, per word | 3.68 ns | 3.68 ns |
| `cut` at each comma and `ascii::trim`, per field | 4.62 ns | 3.74 ns |
| `utf8::decode` and `rest.slice(n, rest.len)`, per 2-byte character | 1.09 ns | 1.19 ns |
| `path::file_name`, `extension` and `parent`, per path | 8.3 ns | 8.3 ns |
| `path::normalize`, per path | 10.5 ns | 8.8 ns |
| `utf8::validate` of 60 kB of 2-byte characters | 2.45 µs | 2.45 µs |
| `fmt::parse_int`, per number | 3.18 ns | 3.22 ns |

Where the checked form is faster, the compiler laid the code out differently; the check itself gains nothing. A walk that shortens its text by a few bytes a step pays about 0.1 ns a step.

On a `List`, `list[i]` was timed against the unchecked `list.data()[i]` in a program built in the release profile, on the same machine with clang 20.1. Each time is the best of up to 20,000 rounds, pinned to a core. The ranges cover fourteen runs of three builds, while other programs ran:

| Work | `list.data()[i]` | `list[i]` |
| --- | --- | --- |
| sum of 4,096 `uint32_t`, up to `len()` | 118 to 215 ns | 118 to 215 ns |
| random reads by indices, in the L1 cache, each | 0.20 to 0.21 ns | 0.21 to 0.40 ns |
| random reads over 64 MiB, each | 5.0 to 5.5 ns | 4.5 to 5.2 ns |
| 64 × 64 matrix product, `m[row * 64 + column]` | 15.9 to 16.7 µs | 31.9 to 33.5 µs |
| the same product over row slices, `m[row * 64:(row + 1) * 64]` | 15.5 to 15.8 µs | 15.5 to 15.8 µs |
| insertion sort of 256 `uint32_t` by swaps | 4.8 to 5.7 µs | 4.8 to 5.9 µs |
| `push` of the sum of the last two, 4,094 times | 3.6 to 3.8 µs | 3.5 to 3.7 µs |
| binary search in 4,096, per key | 7.4 to 8.5 ns | 7.4 to 8.4 ns |

In each run, the sum took the same time both ways within 1 ns. The spread is between builds, which place the loop differently. The matrix product takes twice as long at this size.

The check costs the product 4 to 5 ns a row, about the same for a row of 16 as for one of 512. clang vectorizes the inner loop with the check in it too. But the loop can then also end at a failed check, so clang leaves the last one to eight elements of each row to scalar code, and sets up more before the loop. The longer the row, the less that matters. A slice of the row, taken once before the loop, removes nearly all of it. These are times per row in a release build with the default flags (2026-12-29, the same machine):

| Elements in a row | Unchecked | Checked | Row slices | Checked against unchecked |
| --- | --- | --- | --- | --- |
| 16 | 1.8 ns | 5.8 ns | 2.1 ns | 3.2 times |
| 64 | 3.9 ns | 8.0 ns | 4.4 ns | 2.1 times |
| 65 | 4.7 ns | 6.4 ns | 5.3 ns | 1.4 times |
| 128 | 7.1 ns | 11.3 ns | 7.8 ns | 1.6 times |
| 256 | 14.2 ns | 19.0 ns | 15.6 ns | 1.3 times |
| 512 | 32.2 ns | 36.7 ns | 33.2 ns | 1.1 times |

A row of 65 loses only 1.7 ns, as it leaves one element to scalar code where a row of 64 leaves eight.

The other three containers were timed in the same way (2026-12-27), and so were the methods that insert and remove. Both builds came from one source with `c[i]`, and std's `at` and methods checked nothing in the first. Each figure is the median of six runs, each of which kept the best of up to 4,000 rounds. The runs of one build mostly lay within 10% of each other, so smaller differences mean nothing:

| Work | Unchecked | Checked |
| --- | --- | --- |
| `SmallList`, 8 inline: sum up to `len()`, each | 0.25 ns | 0.23 ns |
| the same: random reads, each | 0.20 ns | 0.24 ns |
| `SmallList`, 4,096 on the heap: sum up to `len()`, each | 0.11 ns | 0.11 ns |
| the same: random reads, each | 0.23 ns | 0.28 ns |
| the same: 64 × 64 matrix product | 135 µs | 162 µs |
| `SegmentedList` of 4,096: sum up to `len()`, each | 0.41 ns | 0.41 ns |
| the same: random reads, each | 0.60 ns | 0.63 ns |
| `SegmentedList` of a million: random reads, each | 0.80 ns | 0.93 ns |
| `Deque` of 4,096 that wraps: sum up to `len()`, each | 0.20 ns | 0.21 ns |
| the same: random reads, each | 0.24 ns | 0.33 ns |
| the same: 64 × 64 matrix product | 85 µs | 123 µs |
| `Deque` of 100,000: random reads, each | 0.40 ns | 0.51 ns |
| `List` of 1,000: `insert` and `remove` in the middle | 36.8 ns | 37.8 ns |
| the same: `insert` and `remove` at the end | 4.0 ns | 4.4 ns |
| the same: `push` and `swap_remove` | 0.81 ns | 1.04 ns |
| `SmallList` of 6: `insert` and `remove` in the middle | 7.8 ns | 7.9 ns |
| the same: `insert` and `remove` at the end | 4.4 ns | 4.2 ns |
| the same: `push` and `swap_remove` | 0.92 ns | 1.02 ns |

A loop up to `len()` pays nothing, as clang removes the check. A random read pays about 0.03 to 0.13 ns. The matrix products are slow in both forms, since each access of a `SmallList` also tests whether it is inline, and each of a `Deque` wraps its index. `small.data()`, taken once before the loop, or a slice of the row, is the fast form for a `SmallList`, and `as_slices()` for a `Deque`.

### Which form to use

`c[i]` is the usual form on every type. The unchecked forms are for an index already proven, where a measurement shows the check:

| Type | Unchecked forms |
| --- | --- |
| `Slice`, `Str` | `s.data[i]` |
| `List`, `SmallList` | `*list.at_unchecked(i)`, `list.data()[i]` |
| `SegmentedList`, `Deque` | `*c.at_unchecked(i)` |

`at_unchecked(i)` returns the element's address, as `at(i)` does, and `at_unchecked_mut(i)` is its writable twin. Debug builds `assert` the index. In a release build, a wrong index reads or writes outside the elements, or outside the program's memory. In a `Deque` it wraps around the block, so it may silently read or overwrite another element.

Use `at_unchecked(i)` to reach one element by a proven index, as debug builds still check it. Use `data()` where the code needs the pointer itself, such as for a call to C. No build checks the index in `data()[i]`.

These timings show what each form gains. They come from a machine that was doing other work, so they are a guide and not a published benchmark as those of [How std compares](../performance/results.md) are. Each figure is the lowest of ten runs in the release profile (clang 20.1, Ryzen 9 7900, 2026-12-27). Medians lay within 4% of the lowest, so smaller differences mean nothing:

| Work | `c[i]` | `at_unchecked` | Another form |
| --- | --- | --- | --- |
| `List` of 4,096: random reads, each | 0.210 ns | 0.207 ns | `data()[i]`: 0.207 ns |
| `List` of 100,000: random reads, each | 0.409 ns | 0.406 ns | `data()[i]`: 0.404 ns |
| `List`: 64 × 64 matrix product | 32.6 µs | 16.9 µs | `data()[i]`: 16.9 µs; row slices: 16.3 µs |
| `SmallList`, 8 inline: random reads, each | 0.247 ns | 0.210 ns | `data()[i]`: 0.210 ns |
| `SmallList`, 4,096 on the heap: random reads, each | 0.280 ns | 0.234 ns | `data()[i]`: 0.234 ns |
| `SmallList`, 100,000 on the heap: random reads, each | 0.417 ns | 0.409 ns | `data()[i]`: 0.406 ns |
| `SmallList` on the heap: 64 × 64 matrix product | 165 µs | 138 µs | `data()[i]`: 138 µs; row slices: 17.0 µs |
| `SegmentedList` of 4,096: random reads, each | 0.637 ns | 0.613 ns | none |
| `SegmentedList` of 100,000: random reads, each | 0.750 ns | 0.659 ns | none |
| `SegmentedList`: 64 × 64 matrix product | 240 µs | 226 µs | none |
| `Deque` of 4,096 that wraps: random reads, each | 0.344 ns | 0.248 ns | picking the run of `as_slices()`: 0.385 ns |
| `Deque` of 100,000 that wraps: random reads, each | 0.522 ns | 0.420 ns | picking the run of `as_slices()`: 0.514 ns |
| `Deque` that does not wrap: 64 × 64 matrix product | 125 µs | 88 µs | row slices of `as_slices()`: 15.4 µs |

For work on whole rows, take a slice of each row once, before the inner loop. How much that gains over `at_unchecked` depends on the container:

- On a `List`, the two are equally fast, within the noise. Every build still checks a slice's index.
- On a `SmallList`, the slices are 8 times as fast.
- On a `Deque` that does not wrap, slices of the runs of `as_slices()` are nearly 6 times as fast. Where the elements wrap, a row may lie in both runs, and then no single slice holds it.

So `at_unchecked` is mostly for reads at scattered positions.

**Not chosen.**

- New type syntax, `T[]`, `[]T` or `T a[..]`: `Slice<T>` already is the type. And C readers read `T[]` as an array parameter, which is a pointer.
- The check under `asserts`, off in release builds, which the research report recommended: Cove checks a slice's index in every build, as users of slices expect (user decision, 2026-12-10).
- A profile key to turn the check off: `s.data[i]` and `*c.at_unchecked(i)` are the unchecked forms, per access, where the index is proven. A key can come later if a real program needs it.
- `as_const()` calls for the `const` conversion at every call: noise for a conversion C itself makes for pointers. `as_const()` stays for other places.
- `ops::Index`, a trait for `[]` on any type: it needs traits with associated types, for the element type (spec 8.7).
- `x[a..b]` for sub-slices: the lexer reads `1..3` as one preprocessing number (`research/language-slices.md`, section 5.5).
- A container's slice in an initializer, an assignment or a `return`: the slice would outlive the statement, and a list that then grows or is freed leaves it pointing at freed memory. There `list[:]` shows where the view is taken.
- A table of container types in the compiler instead of the two traits, for arguments or for `[a:b]`: a type of your own could not join it.
- `[i]` through the two traits: it would call `as_slice` for each element. `heap[:][i]` works, and a loop takes the slice once.
- One trait with both methods: a `Heap` can only give a slice to read.
- An inclusive end, as C3 has: with an exclusive one, `x[a:b]` holds `b - a` elements and `x[:n]` the first `n`.
- `slice` checked under `asserts` only: a sub-slice longer than its array would make every later `s[i]` check trust a wrong length.
- An unchecked `Str::slice` beside a checked `s[a:b]`: the two would differ on a `Str` and agree on a `Slice`, and a view with a wrong length made by one would pass the other's check.
- `at` or `at_mut` for `list[i]` by how the element is used: the qualifiers of the list's type answer it exactly, where the use may be a pointer passed on. Reading through `at_mut` compiles to the same code as through `at`.
- `at_unchecked(i)` returning the element by value, so that the call is the element itself: the pointer keeps one shape for `at` and `at_unchecked`, so either can replace the other in a line (user decision, 2026-12-27).
- `[a:b]` on a `Deque` that gives two slices, or that moves the elements first: the one is no slice, and the other hides a copy behind a subscript.
- `[]` on a `String`: it is an error that names the type. Index `s.as_str()`, taken once before a loop.
- `x[a:b] = s` copying elements, as Python's slice assignment: a sub-slice is a new slice, as in Go, so it is no lvalue, and a copy stays a call.
