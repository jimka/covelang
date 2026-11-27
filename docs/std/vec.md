# std::vec

[The standard library](README.md)

`std::vec` is containers. `Vec<T>` is a growable array, and `SmallVec<T, C>` keeps up to `sizeof(C)` elements inside
the struct before it moves them to a block. Both keep a `const Allocator *` from [std::mem](mem.md) and call it only
to grow and, in `free()`, to give the block back; a zero-initialized one is empty and allocates from `mem::heap`.
Growth returns an `Error` from [std::error](error.md) that the caller must use. `import std::vec;` gives these names as
`vec::name`, and passes on `size_t` and `Error`, so `vec::Error` and `e.failed()` need no other import.

```cove
// neighbours.cove
import std::io;
import std::error { Error };
import std::mem { Allocator };
import std::mem::arena { Arena };
import std::vec { Vec, SmallVec, Cap4 };

/** An edge of a directed graph, from one vertex to another. */
struct Edge {
    int from;
    int to;
}

int main() {
    const Edge edges[] = { { 0, 1 }, { 0, 2 }, { 1, 2 }, { 2, 0 }, { 2, 1 }, { 2, 3 }, { 2, 4 }, { 2, 5 }, { 3, 0 } };
    SmallVec<int, Cap4> out[6] = {};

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
    Vec<int> sinks = Vec<int>::make(&from_arena);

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
| `Vec<T>` | a growable array: the elements, a length, a capacity and an allocator, 32 bytes on 64-bit targets; its fields are private, and a zero-initialized `Vec` is empty |
| `SmallVec<T, C>` | a growable array that keeps up to `sizeof(C)` elements inline; its fields are private, and a zero-initialized `SmallVec` is empty and inline |
| `Cap4`, `Cap8`, `Cap16`, `Cap32` | capacity types: `struct CapN { char n[N]; }`, so `SmallVec<int, Cap8>` keeps 8 `int`s inline |
| `MIN_CAPACITY` | 4: the capacity `push` gives an empty container |
| `size_t`, `Error` | `stddef.h`'s and `std::error`'s own, passed on |

| Function | Does | Cost | Result |
| --- | --- | --- | --- |
| `grow(alloc, data, len, cap, need, size, align)` | a block of `need` elements of `size` bytes, aligned to `align`, from `alloc`, or `mem::heap` when it is null: a new one with `data`'s `len` elements copied when `cap` is 0, else `data` resized; null and the `Error` on failure | a call, never inlined; a division and a compare, then the allocator's `allocate` and a `memcpy`, or its `resize` | must use |

`grow` is the growth path both containers share; a container of your own may call it too. It takes the fields and
returns the new block, so a `Vec`'s address never reaches it. An inline `SmallVec` passes the address of its elements,
which are inside the struct.

Methods of `Vec<T>` and `SmallVec<T, C>`. They are generic, so each module that uses them holds `static` copies
(spec 8.5). `push` and `reserve` are written `inline`, a hint: what to inline is the C compiler's choice.
`[[inline]] vec::Error e = v.push(x);` forces that one `push` and leaves its `reserve` a hint; see
[Inlining where it pays](../from-c.md#inlining-where-it-pays). The costs are the work of each method's body.

| Method | Does | Cost | Result |
| --- | --- | --- | --- |
| `Vec<T>::make(alloc)`, `SmallVec<T, C>::make(alloc)` | an empty container that allocates from `alloc` | a copy; a few stores; `SmallVec`: also zeroes its inline storage | must use |
| `v.len()` | the elements in use | a read of the length | must use |
| `v.capacity()` | the elements it holds before it must grow | a read of the capacity; `SmallVec`: and a test | must use |
| `v.data()` | the elements; for `Vec`, null before the first growth | a read of the pointer; `SmallVec`: a test, and that read once on the heap | must use |
| `v.at(i)` | the address of element `i`; a debug `assert(i < len())` | as `data()`, and an add; debug builds add a compare | must use |
| `v.reserve(n)` | room for `n` elements in all, exactly `n` when it grows; an `Error` and no change on failure | a compare with `capacity()` when it fits, else `grow` | must use |
| `v.push(x)` | appends `x`; when full, `reserve` of twice the length, at least `MIN_CAPACITY`; an `Error` and no change on failure | a compare with `capacity()`, a store through `data()` and an increment of the length; when full, `reserve` | must use |
| `v.pop()` | the last element and `true`, or a zero-initialized `T` and `false`: `int last, bool found = v.pop();` | a test of the length, a decrement and a read through `data()` | must use |
| `v.clear()` | length 0, capacity kept | a store | |
| `v.free()` | gives the block back, leaves the container empty and reusable | the allocator's `free` when it holds a block, then two or three stores | |

`reserve(n)` allocates exactly `n`; `push` on a full container asks for twice the length:

| Container before `push` | `reserve` asks for | Capacity after |
| --- | --- | --- |
| empty `Vec` (capacity 0) | 4 | 4 |
| `Vec` with 4 of 4 | 8 | 8 |
| `Vec` after `reserve(1)`, 1 of 1 | 4 | 4 |
| `SmallVec<int, Cap8>`, 8 inline | 16 | 16, on the heap |
| `SmallVec<int, Cap4>`, 4 inline | 8 | 8, on the heap |

- A failed `reserve` or `push` returns `OUT_OF_MEMORY` (or the allocator's `Error`) and leaves the container as it
  was; `reserve` also fails above `PTRDIFF_MAX` bytes, and a `SmallVec`'s above `UINT32_MAX` elements. Since `push`
  doubles, a full container fails to `push` from half that limit on: a full `SmallVec` with 2^31 or more elements.
- `at(i)` checks `i < len()` with `assert` in debug builds only: `NDEBUG`, which a project's release build defines by
  default ([building programs](../build.md#coveproject)), removes it. `v.data()[i]` checks nothing.
- A container has one owner. Copying the struct copies the block pointer, so only one copy may grow or be freed.
  `free()` leaves it empty and reusable, and a second `free()` does nothing.
- `data()` and `at(i)` are valid until the container grows, is freed or, for an inline `SmallVec`, is moved, since its
  elements are inside the struct.
- The allocator must outlive the container. From an arena, a vector that is the arena's latest allocation grows in
  place; any allocation after it makes the next growth copy, and the old block stays until the arena is reset or
  released. `free()` gives the block back to an arena only while it is the arena's latest allocation. Since `push`
  doubles, it can fail near the reservation's end where a smaller `reserve` would still fit.
- A capacity type is any type whose size is the count: `Cap4` to `Cap32`, or your own `struct Cap12 { char n[12]; }`.
  Choose it from the data: inline capacity helps only when most lists fit (measured with a research prototype: 8 inline
  was 3.5 times faster than a heap vector per list for graph adjacency lists, 4 inline only 1.76 times).
- Elements of any alignment work: the containers pass `alignof(T)` to the allocator, and an element type aligned above
  `alignof(max_align_t)`, such as a 32-byte vector type or an `alignas(64)` struct, makes every growth on `mem::heap`
  allocate, copy and free, since `realloc` keeps only `malloc`'s alignment. An element type of size 0, a GNU extension,
  is not supported: `grow` divides by the size.
- `len()`, `capacity()` and `Vec`'s `data()` and `at(i)` may be called on a `const` container; `SmallVec`'s `data()`
  and `at(i)` may not.
- A known gap: with optimization, gcc's `-Warray-bounds` (in `-Wall`) can report correct code that indexes a `SmallVec`
  past its inline capacity once it is on the heap, so `-Werror` stops that build unless `-Wno-array-bounds` is given.
- `std::vec` has no `import c` line.
