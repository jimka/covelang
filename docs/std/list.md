# std::list

[The standard library](README.md)

`std::list` is containers. `List<T>` is a growable array, and `SmallList<T, C>` keeps up to `sizeof(C)` elements inside
the struct before it moves them to a block. Both keep a `const Allocator *` from [std::mem](mem.md) and call it only
to grow and, in `free()`, to give the block back; a zero-initialized one is empty and allocates from `mem::heap`.
Growth returns an `Error` from [std::error](error.md) that the caller must use. `import std::list;` gives these names as
`list::name`, and passes on `size_t`, `Error` and [std::slice](slice.md)'s `Slice`, so `list::Error` and `e.failed()`
need no other import.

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
            io::printf("%s\n", error::message(pushed));

            return 1;
        }
    }

    Arena arena, Error reserved = Arena::reserve((size_t)1 << 20);

    if (reserved.failed()) {
        io::printf("%s\n", error::message(reserved));

        return 1;
    }

    Allocator from_arena = arena.allocator();
    List<int> sinks = List<int>::make(&from_arena);

    for (int v = 0; v < 6; v++) {
        io::printf("%d:", v);

        for (size_t i = 0; i < out[v].len(); i++) {
            io::printf(" %d", *out[v].at(i));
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

| Name | What it is |
| --- | --- |
| `List<T>` | a growable array: the elements, a length, a capacity and an allocator, 32 bytes on 64-bit targets; its fields are private, and a zero-initialized `List` is empty |
| `SmallList<T, C>` | a growable array that keeps up to `sizeof(C)` elements inline; its fields are private, and a zero-initialized `SmallList` is empty and inline |
| `Cap4`, `Cap8`, `Cap16`, `Cap32` | capacity types: `struct CapN { char n[N]; }`, so `SmallList<int, Cap8>` keeps 8 `int`s inline |
| `MIN_CAPACITY` | 4: the capacity `push` gives an empty container |
| `size_t`, `Error`, `Slice` | `stddef.h`'s, `std::error`'s and `std::slice`'s own, passed on; `Slice` is the type `as_slice()` returns |

| Function | Does | Cost | Result |
| --- | --- | --- | --- |
| `grow(alloc, data, len, cap, need, size, align)` | a block of `need` elements of `size` bytes, aligned to `align`, from `alloc`, or `mem::heap` when it is null: a new one with `data`'s `len` elements copied when `cap` is 0, else `data` resized; null and the `Error` on failure | a call, never inlined; a division and a compare, then the allocator's `allocate` and a `memcpy`, or its `resize` | must use |

`grow` is the growth path both containers share; a container of your own may call it too. It takes the fields and
returns the new block, so a `List`'s address never reaches it. An inline `SmallList` passes the address of its elements,
which are inside the struct.

Methods of `List<T>` and `SmallList<T, C>`. They are generic, so each module that uses them holds `static` copies
(spec 8.5). `push`, `extend` and `reserve` are written `inline`, a hint: what to inline is the C compiler's choice.
`[[inline]] list::Error e = v.push(x);` forces that one `push` and leaves its `reserve` a hint; see
[Inlining where it pays](../from-c.md#inlining-where-it-pays). The costs are the work of each method's body.

| Method | Does | Cost | Result |
| --- | --- | --- | --- |
| `List<T>::make(alloc)`, `SmallList<T, C>::make(alloc)` | an empty container that allocates from `alloc` | a copy; a few stores; `SmallList`: also zeroes its inline storage | must use |
| `v.len()` | the elements in use | a read of the length | must use |
| `v.capacity()` | the elements it holds before it must grow | a read of the capacity; `SmallList`: and a test | must use |
| `v.data()` | the elements, read-only (`const T *`); for `List`, null before the first growth | a read of the pointer; `SmallList`: a test, and that read once on the heap | must use |
| `v.data_mut()` | the elements, writable (`T *`) | as `data()` | must use |
| `v.as_slice()` | the elements in use as a read-only [`Slice<const T>`](slice.md) | as `data()`, and a read of the length | must use |
| `v.as_slice_mut()` | the elements in use as a writable `Slice<T>` | as `as_slice()` | must use |
| `v.iter()` | a read-only walk over the elements: `as_slice()`, whose `next()` gives each one's address | as `as_slice()` | must use |
| `v.iter_mut()` | the same, writable: `as_slice_mut()` | as `as_slice_mut()` | must use |
| `v.at(i)` | the address of element `i`, read-only (`const T *`); a debug `assert(i < len())` | as `data()`, and an add; debug builds add a compare | must use |
| `v.at_mut(i)` | the address of element `i`, writable (`T *`); the same debug `assert` | as `at(i)` | must use |
| `v.reserve(n)` | room for `n` elements in all, exactly `n` when it grows; an `Error` and no change on failure | a compare with `capacity()` when it fits, else `grow` | must use |
| `v.push(x)` | appends `x`; when full, `grow_for(len() + 1)`; an `Error` and no change on failure | a compare with `capacity()`, a store of `x` and an increment of the length; when full, `grow_for` | must use |
| `v.grow_for(n)` | room for `n` elements in all; when it must grow, the largest of `n`, twice the capacity and `MIN_CAPACITY`; an `Error` and no change on failure | a compare with `capacity()` when it fits, else two selects and `reserve` | must use |
| `v.extend(items)` | appends the elements of a [`Slice<const T>`](slice.md), which may be the container's own; grows as `grow_for`; an `Error` and no change on failure | a compare with the room, a `memcpy` of `items.len` elements and an add; when it does not fit, `grow_for` and a compare | must use |
| `v.insert(i, x)` | inserts `x` before element `i`, so `i == len()` appends; a debug `assert(i <= len())`; grows as `push` | a compare, a `memmove` of the `len() - i` elements from `i`, a store and an increment; when full, `grow_for` | must use |
| `v.remove(i)` | removes element `i` and returns it, the elements after it moved down; a debug `assert(i < len())` | a read, a decrement and a `memmove` of the `len() - i - 1` elements after `i` | discardable |
| `v.swap_remove(i)` | removes element `i` and returns it, the last element moved into its place, so the order changes; a debug `assert(i < len())` | a read, a decrement and a copy of one element | discardable |
| `v.last()` | the address of the last element, read-only (`const T *`), or null when empty | a test of the length and an add | must use |
| `v.last_mut()` | the address of the last element, writable (`T *`), or null when empty | as `last()` | must use |
| `v.truncate(n)` | length `n` when `n < len()`, else nothing; capacity kept | a compare and a store | |
| `v.resize(n, x)` | length `n`: shortens as `truncate`, or appends copies of `x`, growing as `grow_for`; an `Error` and no change on failure | a compare and a store; when longer, `grow_for` and a store per new element, which clang turns into vector stores | must use |
| `v.pop()` | the last element and `true`, or a zero-initialized `T` and `false`: `int last, bool found = v.pop();` | a test of the length, a decrement and a read of the last element | must use |
| `v.clear()` | length 0, capacity kept | a store | |
| `v.free()` | gives the block back, leaves the container empty and reusable | the allocator's `free` when it holds a block, then two or three stores | |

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
- `at(i)` and `at_mut(i)` check `i < len()` with `assert` in debug builds only: `NDEBUG`, which a project's release
  build defines by default ([building programs](../build.md#coveproject)), removes it. `v.data()[i]` checks nothing.
  `insert`, `remove` and `swap_remove` check their index the same way.
- `extend` takes a `Slice<const T>`: `v.extend(w.as_slice())` appends another list,
  `v.extend((Slice<const int>){ a, n })` an array. The slice may be the container's own elements in use: on growth
  `extend` finds it again in the new block.
- A `SmallList` that has moved to the heap stays there after `truncate`, `remove` or `clear`, until `free()`.
- A container has one owner. Copying the struct copies the block pointer, so only one copy may grow or be freed.
  `free()` leaves it empty and reusable, and a second `free()` does nothing.
- `data()`, `at(i)`, `as_slice()`, `iter()` and `last()`, and their `_mut` twins, are valid until the container grows,
  is freed or, for an inline `SmallList`, is moved, since its elements are inside the struct.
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
  is not supported: `grow` divides by the size.
- `len()`, `capacity()`, `data()`, `as_slice()`, `at(i)` and `last()` are const in both containers, so they work on a
  `const` container, and give read-only pointers; `data_mut()`, `as_slice_mut()`, `at_mut(i)` and `last_mut()` give
  writable ones and need a container that is not `const` ([the rules](README.md#rules-for-every-module)).
- `std::list` has no `import c` line.

```cove
// edits.cove
import std::io;
import std::list { List, Slice };

/** Prints the elements of `v` on one line after `label`. */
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

    show("extend, insert", v.as_slice());
    int third = v.remove(2);
    int first = v.swap_remove(0);
    show("remove, swap_remove", v.as_slice());
    io::printf("removed %d and %d, last %d\n", third, first, *v.last());
    v.truncate(2);

    if (v.resize(4, 0).failed()) {
        return 1;
    }

    show("truncate, resize", v.as_slice());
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
