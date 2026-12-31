# Lists and slices

**Why.** `std::list`'s containers grow through one function that takes the list's fields and returns the new block. The function does not take the list's address, so a `List`'s address does not escape through it. `push`, `extend` and `reserve` are written `inline`, since `gcc -O2` otherwise often leaves them out of line, where the address escapes into them.

`SmallList` keeps a few elements inside the struct. Its capacity is a type argument read with `sizeof`, until integer generic parameters exist. `SegmentedList` keeps its elements in shelves that double, as Zig's `SegmentedList` does, so growth copies nothing and an element's address stays valid. An index finds its shelf with a count of leading zeros.

| Work | std | Other | Measured in |
| --- | --- | --- | --- |
| 400 million pushes, in C | a growth function that took values: 0.32 s | one that took the list's address: 0.98 s | the research report `goose-performance` |
| 2 million small adjacency lists | `SmallList`, in that report's prototype without an allocator pointer: 3.5 times faster, in 1.5 times less memory | a `List` on the heap per list | the same |
| two `SegmentedList`s pushed in turns into one arena | 1.34 times as fast in the release profile at default flags; 0.845 to 1.16 times in the page's other builds | two `List`s | [How std compares](../performance.md), both flag sets |
| random reads by `at` | 2.1 to 2.3 times the time | `List`'s `data()[i]` | the same, at default flags |
| random reads by `at` | 1.1 to 1.2 times as fast | `std::deque` | the same, at default flags |

The lists shift with `memmove` and append with `memcpy`, as libstdc++'s `std::vector` and Rust's `Vec` do for elements that copy as bytes. All three call glibc's functions, which pick AVX2 or AVX-512 code at run time, so std has no SIMD code of its own there.

| Work | std | Other | Measured in |
| --- | --- | --- | --- |
| an insert and a remove at the middle of 1,000 `int`s | 36.43 ns | `std::vector`: 37.13 | [How std compares](../performance/results.md), default flags, each pair together |
| the same | 36.92 ns | `Vec`: 36.88 | the same |
| extending a list by 8 `int`s at a time up to 4,096 | 988.42 ns | `std::vector`'s range insert: 2,085.23 | the same |
| the same | 944.56 ns | `Vec`'s `extend_from_slice`: 1,002.85 | the same |

std's extend takes 0.90 to 1.09 times `Vec`'s time across the page's builds ([Limits](../performance/limits.md)). Every method that adds elements grows through `grow_for`, to the largest of the need, twice the capacity and 4, as Rust's `Vec` grows. So adding in batches costs amortized constant time per element.

`std::slice`'s `Slice<T>` is how std passes a typed array: two words. The C ABIs of x86-64, AArch64 and RISC-V 64 pass and return those in two registers. So a function that takes a `Slice<const int>` compiled to the instructions of one that takes a `const int *` and a `size_t` (clang 20, `-O2`, 2026-12-06). Its read-only form is the element type's `const`, `Slice<const T>`, as in C++'s `std::span<const T>`. The containers whose elements lie side by side give them as one with `as_slice()`, by an impl of `std::slice`'s `AsSlice`. So a list passes to such a function as it is, `sum(list)` ([Arrays as slices](arrays-as-slices.md)).

**Cost.** A `List` is 32 bytes on 64-bit targets, and a `SmallList` carries its inline storage, used or not. A program that imports `std::list` holds its growth function, and each module holds a copy of each method it uses per instance. A `SmallList` tests whether it is inline on each element access. `insert` and `remove` move every element after the index with one `memmove`. `swap_remove`, `last` and `truncate` touch at most two elements, and `extend` is one `memcpy`.

`list[i]`, `at` and `at_mut` of all three check the index in every build, which costs one compare. So do `insert`, `remove` and `swap_remove`. Their compare is lost beside a `memmove` in the middle of a list, and adds up to 0.4 ns to a pair of calls at its end ([the timings](arrays-as-slices.md)). For reads and writes of one element, `at_unchecked(i)` leaves the compare out of release builds, for an index already proven ([Which form to use](arrays-as-slices.md#which-form-to-use)).

A `SegmentedList` is 56 bytes on 64-bit targets. Its `at` is a compare, a count of leading zeros, a load of the shelf's address and the element's load. Growth allocates a shelf and copies nothing but the table of shelf pointers.

A `Slice` is 16 bytes on 64-bit targets. `s[i]`, `at`, `x[a:b]` and `slice` check their bounds in every build. An index costs one compare, which clang removes in a loop up to `len`, and a range costs two. `std::slice`'s C file holds only the two functions that report a wrong index or range. Each module holds a copy of each method it uses per instance.

**Not chosen.**

- A growth method that takes the list's address: the address escapes into it. The same pushes took three times as long in C in the research report `goose-performance` (2026-11-21, Ryzen 9 7900).
- One inline capacity for every small list: with 4 inline, the same lists built only 1.76 times faster than lists on the heap in the same report. So the capacity is the caller's choice.
- Integer generic parameters for `SmallList<int, 8>`: deferred (spec 8). A capacity type gives one implementation for every capacity today.
- `Vec<T>` and `std::vec`, Rust's names for the growable array: `std::types` names its vector types `Vec4f`, `Vec16u8` and the like, so `Vec<T>` read as one of them.
- `remove(i)` returning `(T, bool)`, as `pop` does: an index out of range is a mistake in the caller, a precondition, and every build checks it. Every call would test a flag that is true whenever the caller's code is correct.
- Exact growth for `extend` and `resize`: adding in batches would reallocate on every call and cost quadratic time. `reserve(n)` stays exact for a caller who knows the total.
- An `extend` that forbids its own elements, as `String::append` does when it grows: the growth path of `extend` finds them again in the new block with a subtraction and a compare, so the rule goes away instead.
- An inline copy loop for short shifts: clang turns it into the same `memmove` call.
- A separate read-only view type beside `Slice<T>`: `Slice<const T>` already is one, with every method.
- An inline first segment for `SegmentedList`, as Zig's `SegmentedList(T, prealloc_item_count)` has: elements inside the struct would move with it, which breaks the one promise the type exists for. `SmallList` serves short lists that want inline storage.
- Fixed-size chunks for `SegmentedList`, as `std::deque`'s 512 bytes: an index is a shift and a mask instead of a count of leading zeros. But the table of chunks grows with the list, one pointer per chunk, and is copied as it grows. In an arena, that is the waste the type exists to avoid.
