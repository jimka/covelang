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
(spec 8.5). `push` and `reserve` are written `inline`, a hint: what to inline is the C compiler's choice.
`[[inline]] list::Error e = v.push(x);` forces that one `push` and leaves its `reserve` a hint; see
[Inlining where it pays](../from-c.md#inlining-where-it-pays). The costs are the work of each method's body.

| Method | Does | Cost | Result |
| --- | --- | --- | --- |
| `List<T>::make(alloc)`, `SmallList<T, C>::make(alloc)` | an empty container that allocates from `alloc` | a copy; a few stores; `SmallList`: also zeroes its inline storage | must use |
| `v.len()` | the elements in use | a read of the length | must use |
| `v.capacity()` | the elements it holds before it must grow | a read of the capacity; `SmallList`: and a test | must use |
| `v.data()` | the elements; for `List`, null before the first growth | a read of the pointer; `SmallList`: a test, and that read once on the heap | must use |
| `v.as_slice()` | the elements in use as a [`Slice<T>`](slice.md) | as `data()`, and a read of the length | must use |
| `v.at(i)` | the address of element `i`; a debug `assert(i < len())` | as `data()`, and an add; debug builds add a compare | must use |
| `v.reserve(n)` | room for `n` elements in all, exactly `n` when it grows; an `Error` and no change on failure | a compare with `capacity()` when it fits, else `grow` | must use |
| `v.push(x)` | appends `x`; when full, `reserve` of twice the length, at least `MIN_CAPACITY`; an `Error` and no change on failure | a compare with `capacity()`, a store through `data()` and an increment of the length; when full, `reserve` | must use |
| `v.pop()` | the last element and `true`, or a zero-initialized `T` and `false`: `int last, bool found = v.pop();` | a test of the length, a decrement and a read through `data()` | must use |
| `v.clear()` | length 0, capacity kept | a store | |
| `v.free()` | gives the block back, leaves the container empty and reusable | the allocator's `free` when it holds a block, then two or three stores | |

`reserve(n)` allocates exactly `n`; `push` on a full container asks for twice the length:

| Container before `push` | `reserve` asks for | Capacity after |
| --- | --- | --- |
| empty `List` (capacity 0) | 4 | 4 |
| `List` with 4 of 4 | 8 | 8 |
| `List` after `reserve(1)`, 1 of 1 | 4 | 4 |
| `SmallList<int, Cap8>`, 8 inline | 16 | 16, on the heap |
| `SmallList<int, Cap4>`, 4 inline | 8 | 8, on the heap |

- A failed `reserve` or `push` returns `OUT_OF_MEMORY` (or the allocator's `Error`) and leaves the container as it
  was; `reserve` also fails above `PTRDIFF_MAX` bytes, and a `SmallList`'s above `UINT32_MAX` elements. Since `push`
  doubles, a full container fails to `push` from half that limit on: a full `SmallList` with 2^31 or more elements.
- `at(i)` checks `i < len()` with `assert` in debug builds only: `NDEBUG`, which a project's release build defines by
  default ([building programs](../build.md#coveproject)), removes it. `v.data()[i]` checks nothing.
- A container has one owner. Copying the struct copies the block pointer, so only one copy may grow or be freed.
  `free()` leaves it empty and reusable, and a second `free()` does nothing.
- `data()`, `at(i)` and `as_slice()` are valid until the container grows, is freed or, for an inline `SmallList`, is moved, since its
  elements are inside the struct.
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
- `len()`, `capacity()` and `List`'s `data()`, `as_slice()` and `at(i)` may be called on a `const` container;
  `SmallList`'s `data()`, `as_slice()` and `at(i)` may not.
- `std::list` has no `import c` line.
