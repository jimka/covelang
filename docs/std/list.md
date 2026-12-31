# std::list

[The standard library](README.md)

`std::list` is containers. `List<T>` is a growable array, `SmallList<T, C>` keeps up to `sizeof(C)` elements inside the
struct before it moves them to a block, and [`SegmentedList<T>`](#segmentedlist) never moves its elements. Each keeps a
`const Allocator *` from [std::mem](mem.md) and calls it only to grow and, in `free()`, to give its blocks back; a
zero-initialized one is empty and allocates from `mem::heap`. Growth returns an `Error` from [std::error](error.md) that
the caller must use. `import std::list;` gives these names as `list::name`, and passes on `size_t`, `Error` and
[std::slice](slice.md)'s `Slice`, so `list::Error` and `e.failed()` need no other import.

```cove
// neighbours.cove
import std::io;
import std::error { Error };
import std::mem { Allocator };
import std::mem::arena { Arena };
import std::list { List, SmallList, Cap4 };

/** An edge of a directed graph, from one vertex to another. */
struct Edge {
    int from;
    int to;
}

int main() {
    const Edge edges[] = { { 0, 1 }, { 0, 2 }, { 1, 2 }, { 2, 0 }, { 2, 1 }, { 2, 3 }, { 2, 4 }, { 2, 5 }, { 3, 0 } };
    SmallList<int, Cap4> out[6] = {};

    for (size_t i = 0; i < sizeof(edges) / sizeof(edges[0]); i++) {
        Error pushed = out[edges[i].from].push(edges[i].to);

        if (pushed.failed()) {
            io::printf("%s\n", pushed.message());

            return 1;
        }
    }

    Arena arena, Error reserved = Arena::reserve((size_t)1 << 20);

    if (reserved.failed()) {
        io::printf("%s\n", reserved.message());

        return 1;
    }

    Allocator from_arena = arena.allocator();
    List<int> sinks = List<int>::make(&from_arena);

    for (int v = 0; v < 6; v++) {
        io::printf("%d:", v);

        for (size_t i = 0; i < out[v].len(); i++) {
            io::printf(" %d", out[v][i]);
        }

        io::printf("%s\n", out[v].capacity() > 4 ? " (spilled to the heap)" : "");

        if (out[v].len() == 0 && sinks.push(v).failed()) {
            return 1;
        }

        out[v].free();
    }

    io::printf("sinks, last first:");
    int sink, bool found = sinks.pop();

    while (found) {
        io::printf(" %d", sink);
        sink, found = sinks.pop();
    }

    io::printf("\n");
    arena.release();

    return 0;
}
```

It prints:

```console
0: 1 2
1: 2
2: 0 1 3 4 5 (spilled to the heap)
3: 0
4:
5:
sinks, last first: 5 4
```

The methods of `List<T>` and `SmallList<T, C>` are generic, so each module that uses them holds `static` copies
(spec 8.5). `push`, `extend` and `reserve` are written `inline`, a hint: what to inline is the C compiler's choice.
`[[inline]] list::Error e = v.push(x);` forces that one `push` and leaves its `reserve` a hint; see
[Inlining where it pays](../from-c/inlining-where-it-pays.md). The costs are the work of each method's body.

Whether that pays depends on the element's size. In loops of 100,000 pushes to a list with room reserved, each element
built in the loop, `[[inline]]` changed the time by (2026-12-30, Ryzen 9 7900, clang 20.1.2, default flags):

| Element | Without | With `[[inline]]` | Change |
| --- | --- | --- | --- |
| `uint64_t`, 8 bytes | 48.4 µs | 50.8 µs | +5% |
| `Str`, 16 bytes | 60.8 µs | 66.6 µs | +10% |
| a struct of 24 bytes | 80.8 µs | 75.4 µs | −7% |
| a struct of 32 bytes | 101 µs | 74.6 µs | −26% |
| a struct of 48 bytes | 143 µs | 85.2 µs | −40% |
| a struct of 64 bytes | 179 µs | 95.5 µs | −47% |

[The `std::list` reference](../api/std/list.md) gives each name, and each method with what it does and costs.

`reserve(n)` allocates exactly `n`; `push`, `insert`, `extend` and `resize` grow through `grow_for`:

| Container before | Call | `reserve` asks for | Capacity after |
| --- | --- | --- | --- |
| empty `List` (capacity 0) | `push` | 4 | 4 |
| `List` with 4 of 4 | `push` | 8 | 8 |
| `List` after `reserve(1)`, 1 of 1 | `push` | 4 | 4 |
| `SmallList<int, Cap8>`, 8 inline | `push` | 16 | 16, on the heap |
| `SmallList<int, Cap4>`, 4 inline | `push` | 8 | 8, on the heap |
| `List` with 4 of 4 | `extend` of 6 | 10 | 10 |
| `List` with 8 of 8 | `extend` of 2 | 16 | 16 |

- A failed `reserve`, `grow_for`, `push`, `insert`, `extend` or `resize` returns `OUT_OF_MEMORY` (or the allocator's
  `Error`) and leaves the container as it was; `reserve` also fails above `PTRDIFF_MAX` bytes, and a `SmallList`'s above
  `UINT32_MAX` elements. Since `push` doubles, a full container fails to `push` from half that limit on: a full
  `SmallList` with 2^31 or more elements.
- `list[i]` is element `i`, to read or to change, on each of the three containers
  ([spec 7.14](../spec/7-14-arrays-as-slices.md)). A wrong index prints a line such as
  `main.cove:12: index 9 is past the end of a List of length 3`, then aborts.
- `list[a:b]` is a slice of the elements from `a` up to `b`, on a `List` and a `SmallList`. Wrong bounds print
  `main.cove:12: range 2:9 is not within a slice of length 3`. `list[:]` is the whole list as a slice, for an
  initializer or a `return`. A `SegmentedList` has no `[a:b]`, as its elements lie in several shelves.
- Every build checks these, and also `at(i)`, `at_mut(i)`, `insert`, `remove` and `swap_remove`. `insert` takes an index
  up to `len()`, which appends.
- `list.at_unchecked(i)` and `list.at_unchecked_mut(i)`, on each of the three, give an element's address as `at` and
  `at_mut` do, but only debug builds check the index. In a release build, a wrong index reads or writes outside the
  elements, or outside the program's memory. `list[i]` stays the usual form.
    - Use `at_unchecked(i)` to reach one element by a proven index, where a measurement shows the check. Use `data()`,
      which a `List` and a `SmallList` have, where the code needs the pointer itself, such as for a call to C. No
      build checks the index in `list.data()[i]`.
    - For work on whole rows, such as a matrix product, take a slice of each row once before the inner loop. On a
      `List` that is about as fast as `at_unchecked`, and on a `SmallList` much faster
      ([the timings](../rationale/arrays-as-slices.md#which-form-to-use)).
- A function that only reads or changes the elements takes a slice, and a caller passes the list, as in `sum(list)`. With
  a `Slice<int>` parameter the function can change the list's elements.
  A function that has to `push` takes a `List<T> *`. There the element is `(*list)[i]`, as `list[i]` is a whole list:
  `[]` does not auto-deref. Cove cannot warn of `list[i].len()`, which counts the list, not the element.
- `extend` takes a `Slice<const T>`: `v.extend(w)` appends another list,
  `v.extend((Slice<const int>){ a, n })` an array. The slice may be the container's own elements in use: on growth
  `extend` finds it again in the new block.
- A `SmallList` that has moved to the heap stays there after `truncate`, `remove` or `clear`, until `free()`.
- A container has one owner. Copying the struct copies the block pointer, so only one copy may grow or be freed.
  `free()` leaves it empty and reusable, and a second `free()` does nothing.
- `data()`, `at(i)`, `at_unchecked(i)`, `as_slice()`, `iter()` and `last()`, and their `_mut` twins, are valid until the
  container grows, is freed or, for an inline `SmallList`, is moved, since its elements are inside the struct. The slice
  `list[a:b]` and the address `&list[i]` are valid as long. So `return small[0:2];` of a local inline `SmallList` gives
  a slice of elements that end with the list. Cove does not check that.
- In `list[0] = f(&list)`, C may take the element's address before it calls `f`. When `f` can grow the list, store its
  result first: `int x = f(&list);`, then `list[0] = x;`.
- The allocator must outlive the container. From an arena, a list that is the arena's latest allocation grows in
  place; any allocation after it makes the next growth copy, and the old block stays until the arena is reset or
  released. `free()` gives the block back to an arena only while it is the arena's latest allocation. Since `push`
  doubles, it can fail near the reservation's end where a smaller `reserve` would still fit.
- A capacity type is any type whose size is the count: `Cap4` to `Cap32`, or your own `struct Cap12 { char n[12]; }`.
  Choose it from the data: inline capacity helps only when most lists fit (measured with a prototype in the research
  report `goose-performance`, 2026-11-21, Ryzen 9 7900: 8 inline was 3.5 times faster than a `List` on the heap per
  list for graph adjacency lists, 4 inline only 1.76 times).
- Elements of any alignment work: the containers pass `alignof(T)` to the allocator, and an element type aligned above
  `alignof(max_align_t)`, such as a 32-byte vector type or an `alignas(64)` struct, makes every growth on `mem::heap`
  allocate, copy and free, since `realloc` keeps only `malloc`'s alignment. An element type of size 0, a GNU extension,
  is an error where the list would grow, as growth divides by the size, and in a `SegmentedList` also at `capacity`,
  `free`, `iter` and `iter_mut`. This holds for a [`Deque`](deque.md) and a
  [`Heap`](heap.md) too.
- `len()`, `capacity()`, `data()`, `as_slice()`, `at(i)`, `at_unchecked(i)` and `last()` are const in both containers,
  so they work on a `const` container, and give read-only pointers; `data_mut()`, `as_slice_mut()`, `at_mut(i)`,
  `at_unchecked_mut(i)` and `last_mut()` give writable ones and need a container that is not `const` ([the
  rules](README.md#rules-for-every-module)). `list[i]` and `list[a:b]` follow the list's `const`: on a `const` one, the
  elements are read-only.
- `std::list` has no `import c` line.

```cove
// edits.cove
import std::io;
import std::list { List, Slice };

/**
 * Prints the elements of a slice on one line after a label.
 *
 * Parameters:
 * - `label`: the label.
 * - `v`: the elements.
 */
static void show(const char *label, Slice<const int> v) {
    io::printf("%s:", label);

    for (size_t i = 0; i < v.len; i++) {
        io::printf(" %d", v.data[i]);
    }

    io::printf("\n");
}

int main() {
    const int primes[] = { 2, 3, 5, 7, 11 };
    List<int> v = {};

    if (v.extend((Slice<const int>){ primes, 5 }).failed() || v.insert(0, 1).failed()) {
        return 1;
    }

    show("extend, insert", v);
    int third = v.remove(2);
    int first = v.swap_remove(0);
    show("remove, swap_remove", v);
    io::printf("removed %d and %d, last %d\n", third, first, *v.last());
    v.truncate(2);

    if (v.resize(4, 0).failed()) {
        return 1;
    }

    show("truncate, resize", v);
    v.free();

    return 0;
}
```

It prints:

```console
extend, insert: 1 2 3 5 7 11
remove, swap_remove: 11 2 5 7
removed 3 and 1, last 7
truncate, resize: 11 2 0 0
```

## SegmentedList

`SegmentedList<T>` is a list whose elements never move. It keeps them in shelves, separately allocated blocks that
double in size, as Zig's `SegmentedList` does, so growing adds a shelf and copies nothing, and the address `push`
returns stays valid until that element is popped or the list is cleared or freed. Use it for objects that other
structures point to, and for lists in an arena, where a `List` that is not the arena's latest allocation copies itself
on each growth and leaves the old block behind. Use `List` for data that must be contiguous: it has `data()` and
`as_slice()`, which a segmented list cannot give, and the fastest `at`.

```cove
// segmented.cove
import std::io;
import std::error { Error };
import std::mem { Allocator };
import std::mem::arena { Arena };
import std::list { SegmentedList };

/** A node of a tree, with the address of its parent, or null at the root. */
struct Node {
    int id;
    const Node *parent;
}

int main() {
    Arena arena, Error reserved = Arena::reserve((size_t)1 << 20);

    if (reserved.failed()) {
        io::printf("%s\n", reserved.message());

        return 1;
    }

    Allocator from_arena = arena.allocator();
    SegmentedList<Node> nodes = SegmentedList<Node>::make(&from_arena);
    const Node *made[20] = {};

    // Node i's parent is node (i - 1) / 2, pushed earlier: its address stays valid as the list grows.
    for (int i = 0; i < 20; i++) {
        Node *node, Error pushed = nodes.push((Node){ i, i == 0 ? nullptr : made[(i - 1) / 2] });

        if (pushed.failed()) {
            io::printf("%s\n", pushed.message());

            return 1;
        }

        made[i] = node;
    }

    io::printf("%zu nodes, room for %zu\n", nodes.len(), nodes.capacity());
    auto walk = nodes.iter();

    for (const Node *n = walk.next(); n != nullptr; n = walk.next()) {
        if (n.id >= 15) {
            io::printf("%d:", n.id);

            for (const Node *p = n; p != nullptr; p = p.parent) {
                io::printf(" %d", p.id);
            }

            io::printf("\n");
        }
    }

    arena.release();

    return 0;
}
```

It prints:

```console
20 nodes, room for 28
15: 15 7 3 1 0
16: 16 7 3 1 0
17: 17 8 3 1 0
18: 18 8 3 1 0
19: 19 9 4 1 0
```

A `Node` is 16 bytes, so the first shelf holds 4, the next 8 and the third 16: 20 nodes take three shelves, room for
28.

Shelf `k` holds `2^(b + k)` elements, where `2^b` is the first shelf's count:

| Element | `sizeof` | First shelf | Capacity after 1, 2, 3 shelves |
| --- | --- | --- | --- |
| `char` | 1 | 64 | 64, 192, 448 |
| `int` | 4 | 16 | 16, 48, 112 |
| `uint64_t` | 8 | 8 | 8, 24, 56 |
| a 24-byte struct | 24 | 2 | 2, 6, 14 |
| a struct of 64 bytes or more | 64, 100 | 1 | 1, 3, 7 |

A *shelf lookup* finds element `i`'s shelf and address: an add, a count of leading zeros, a load from the table, a
subtract and a multiply. Adding a shelf and freeing the shelves are calls, never inlined; the call that adds a shelf
takes the table's fields and returns the new table, so a list's address never reaches it and the C compiler keeps a
local list's fields in registers through a loop of pushes.

[The reference](../api/std/list.md#SegmentedList) gives `SegmentedList`, its walk and each method with its cost.

- The address `push` returns, and those `at`, `at_unchecked`, their `_mut` twins and a walk give, stay valid until that
  element is popped or the list is cleared or freed: growing adds a shelf and moves nothing. Copying the struct does not
  move the elements either, since none are inside it; a list still has one owner, since a copy shares its shelves and
  its cursor.
- A walk is valid until the next `push`, `pop`, `clear` or `free`: a push that adds a shelf can move the table the walk
  reads. The addresses it gave stay valid as their elements do.
- A failed `push` returns null and `OUT_OF_MEMORY` (or the allocator's `Error`) and leaves the list as it was: when the
  shelf is allocated but the table cannot grow, the shelf is given back. A shelf above `PTRDIFF_MAX` bytes fails
  without allocating.
- From an arena, nothing is copied but the table of shelves, a few dozen pointers at most: two lists pushed in turns
  into one arena use their shelves' bytes, where two `List`s also leave every block they outgrew. `free()` gives a
  block back to an arena only while it is the arena's latest allocation, as `List::free` does; resetting or releasing
  the arena frees the rest.
- The last shelf can be up to half unused, as a `List`'s block can; in an `Arena`, whose reservation is
  `MAP_NORESERVE`, its untouched pages use no memory.
- Elements of any alignment work: each shelf is allocated with `alignof(T)`.
- In [How std compares](../performance.md), pushing a million 32-byte structs is 1.87 to 1.97 times as fast as into a
  `List`, which copies on growth, and 1.34 to 1.71 times as fast as into `std::deque`. A million `uint32_t` push at one
  of two levels, about 0.19 or 0.38 ms, by build
  ([the page's limits](../performance/limits.md)): as fast as into a `List` where both read the same level, and 1.2
  times as fast where the `List`'s read 0.23 ms. Random reads by `at` take 2.1 to 2.3 times the time of a `List`'s `data()[i]`, and
  are 1.1 to 1.2 times as fast as `std::deque`'s `operator[]`, both at default flags. Two lists pushed in turns into one
  arena are 1.34 times as fast as two `List`s in the release profile at default flags, and 0.845 to 1.16 times as fast
  in the page's other builds.
- `SegmentedList` has no target files: each of its operations touches one element, and the loop over the elements is
  yours. The C compiler vectorizes a loop over `iter()`: summing a million `uint32_t` takes the time a loop over a
  `List` does in both flag sets, at the same level, and a half to a tenth of `std::deque`'s. `at` built with
  `-march=x86-64-v3`, which turns the count of leading zeros into `lzcnt`, gains nothing: it takes 1.33 to 1.49 ns,
  against 1.19 to 1.35 at default flags.
