# std::mem

[The standard library](README.md)

`std::mem` is allocation. `std::mem` itself holds `Allocator`, the interface std's containers take from their
caller to allocate, `mem::heap`, the allocator over `malloc`, and `mem::failing`, the allocator with no memory. `std::mem::arena` holds `Arena`, a bump allocator
over one large reservation, and `Builder<T>`, a vector built at the arena's top. `std::mem` has a module of its own
and this one submodule (spec 2.6). Both pass on `size_t` and [std::error](error.md)'s `Error`, as `mem::Error` and
`arena::Error`, so `e.failed()` needs no other import, and the arena passes on `Allocator`, `Slice` and `Str` too. The
arena is POSIX only for now.

```cove
// tree.cove
import std::io;
import std::error { Error };
import std::mem::arena { Arena, Builder };

struct Node {
    struct Node *left;
    struct Node *right;
}

/** A complete binary tree of the given depth, every node allocated from arena. */
Node *build(Arena *arena, int depth) {
    Node *node = arena.make<Node>();
    node.left = depth > 0 ? build(arena, depth - 1) : nullptr;
    node.right = depth > 0 ? build(arena, depth - 1) : nullptr;

    return node;
}

/** The number of nodes in the tree under node. */
int count(const Node *node) { return node == nullptr ? 0 : 1 + count(node.left) + count(node.right); }

int main() {
    Arena arena, Error e = Arena::reserve((size_t)1 << 30);

    if (e.failed()) {
        io::printf("no arena: %s\n", error::message(e));
        return 1;
    }

    for (int depth = 4; depth <= 8; depth += 2) {
        char *mark = arena.mark();
        io::printf("depth %d: %d nodes\n", depth, count(build(&arena, depth)));
        arena.reset(mark);
    }

    Builder<int> squares = Builder<int>::start(&arena);

    for (int i = 1; i <= 5; i++) {
        squares.push(i * i);
    }

    squares.finish();
    io::printf("%zu squares, the last %d\n", squares.len(), squares.data()[squares.len() - 1]);
    arena.release();

    return 0;
}
```

It prints:

```console
depth 4: 31 nodes
depth 6: 127 nodes
depth 8: 511 nodes
5 squares, the last 25
```

## std::mem::arena

An arena reserves its memory with one `mmap` call, hands it out by moving one pointer, the top, forward, and frees
everything after a saved top by moving the pointer back. The kernel gives it real memory only for the pages that are
touched. Every allocating method compares the request with the room left, in every build, and a request that does not
fit prints one line, such as `arena: an allocation of size 16, aligned to 8, does not fit in the 8 bytes left`, then
aborts. A 1 MiB `PROT_NONE` guard follows the reservation and catches a write past the end of the topmost allocation.
To get `OUT_OF_MEMORY` instead of the abort, allocate through [`a.allocator()`](#stdmem).

| Name | What it is |
| --- | --- |
| `Arena` | a bump allocator over one reservation; its fields are private, and a zero-initialized `Arena` holds none |
| `Builder<T>` | a vector of `T` built at an arena's top; its fields are private |
| `ALIGNMENT` | 8: every allocation starts and ends on a multiple of 8 |
| `GUARD_SIZE` | 1 MiB: the guard's size, and the step reservations round up to |
| `size_t`, `Error`, `Str` | `stddef.h`'s, `std::error`'s and [std::string](string.md)'s own, passed on; `Str` is the type `copy_str` takes and returns |
| `Allocator` | `std::mem`'s own, the type `allocator()` returns, passed on: a file that imports only the arena calls its methods |
| `Slice` | [std::slice](slice.md)'s own, the type `as_slice()` returns, passed on |

| Function | Does | Cost | Result |
| --- | --- | --- | --- |
| `Arena::reserve(bytes)` | an arena of `bytes` rounded up to 1 MiB, plus the guard; `ENOMEM` above `PTRDIFF_MAX - 2 * GUARD_SIZE`, else `mmap`'s or `mprotect`'s `errno` | a call; `mmap` and `mprotect`; no memory until pages are touched | must use |
| `a.release()` | unmaps, zeroes the arena; a second call does nothing | a call; `munmap` | |
| `a.alloc(size)` | the top; moves it by `size` rounded up to 8 | inline; a subtract, a compare and a branch, an add, a mask, a store | must use |
| `a.alloc_aligned(size, align)` | `alloc` after aligning the top to `align`, a power of two, when above 8 | inline; as `alloc`, plus, when `align > 8`, a negate, a mask, a subtract, two compares and branches and an add; a constant `align` decides at compile time | must use |
| `a.make<T>()` | room for one `T`: `alloc_aligned(sizeof(T), alignof(T))` | a copy per type in each module; as `alloc` for `alignof(T) <= 8` | must use |
| `a.make_n<T>(n)` | room for `n` `T`, uninitialized and aligned for `T`; `n` of 0 returns the top, which the next allocation also returns | a copy per type in each module; as `alloc_aligned`, plus a compare with a constant | must use |
| `a.copy_str(s)` | a copy of `s`'s bytes, not null-terminated, as a `Str`; an empty `s` gives an empty `Str` at the top | inline; as `alloc`, and `memcpy` | must use |
| `a.grow_top(p, size)` | the top becomes `p` plus `size` rounded up to 8; `p` must be the latest allocation since the last `reset` | inline; as `alloc` | |
| `a.mark()` | the top, for `reset` | inline; a load | must use |
| `a.reset(m)` | sets the top back to `m`, freeing everything allocated after the mark | inline; a store | |
| `a.allocator()` | the arena behind the `Allocator` interface ([below](#stdmem)) | a call; returns two words | must use |
| `a.overrun(count, size, align)` | internal: prints the request and the room left, then aborts; what the allocating methods call when a request does not fit | a call | |
| `Builder<T>::start(&a)` | an empty builder at the top | a copy; as `alloc_aligned(0, alignof(T))`, plus a subtract and a division by `sizeof(T)`, a constant | must use |
| `b.push(x)` | appends `x` | a copy; a compare, a store and an increment | |
| `b.finish()` | commits the elements: the arena's top moves past them | a copy; as `grow_top` | |
| `b.data()`, `b.data_mut()`, `b.len()` | the elements, read-only (`const T *`) and writable (`T *`); how many were pushed | a copy; a load | must use |
| `b.as_slice()`, `b.as_slice_mut()` | the elements pushed as a read-only [`Slice<const T>`](slice.md) and a writable `Slice<T>`, valid as `data()` is | a copy; two loads | must use |

`reserve` rounds up to `GUARD_SIZE`, so the guard starts on a page boundary:

| `bytes` | Usable bytes | Mapped |
| --- | --- | --- |
| `0` | none: any allocation of more than 0 bytes aborts | 1 MiB, the guard |
| `1` | 1 MiB | 2 MiB |
| `1 << 30` (1 GiB) | 1 GiB | 1 GiB + 1 MiB |
| `(1 << 20) + 1` | 2 MiB | 3 MiB |
| `SIZE_MAX` | none: `ENOMEM` in the `ERRNO` domain, without calling `mmap` | none |

Every build checks the reservation's end; a debug build also checks misuse with `assert`, which `NDEBUG` removes: a
project's release build defines it by default (`asserts`, [building programs](../build.md#coveproject)), and a single
file only with `--cflag -DNDEBUG`. `NDEBUG` also removes one field, so an `Arena` is three words instead of four, and
C code that includes the generated headers must agree on it: compile that code with `-DNDEBUG` when the Cove build
has no asserts.

| Misuse | Debug build | Release build |
| --- | --- | --- |
| an allocation past the reservation | prints the request and the room left, then aborts | prints the request and the room left, then aborts |
| `reset(m)` with a mark of another arena, past this one's end | `assert` in the next allocation | not checked: the next allocation's room is read as huge, and it writes past the reservation |
| `grow_top(p, …)` where `p` is not the latest allocation | `assert` in `grow_top` | the next allocation's bytes are overwritten once the grown area is written |
| `push` after another allocation from the same arena, or after a `finish` that committed elements | `assert` in `push` | the other allocation is overwritten |
| `push` past the reservation | prints the request and the room left, then aborts | prints the request and the room left, then aborts |

- An `Arena` has one owner: pass an `Arena *`. A copy of the struct is a second top over the same memory.
- Pointers into the arena are invalid after a `reset` to an earlier mark, or `release`, and nothing checks it. A
  builder's elements stay valid until a `reset` to a mark from before its `start`.
- One thread at a time uses an arena; one arena per thread is the pattern.
- `MAP_NORESERVE` makes a large reservation free until it is touched, except with `vm.overcommit_memory = 2`, where
  the kernel counts it and a large `reserve` can fail with `ENOMEM`.
- With glibc before 2.37, `-std=c2x` hides `MAP_ANONYMOUS`: pass `--cflag -D_DEFAULT_SOURCE`, or add it to
  `[build] cflags`.

## std::mem

| Name | What it is |
| --- | --- |
| `Allocator` | an allocator: `context`, its state, and `functions`, a `const AllocatorFunctions *` |
| `AllocatorFunctions` | the table: `allocate(context, size, align)`, `resize(context, p, old_size, new_size, align)` and `free(context, p, size, align)`, which return null when they fail |
| `heap` | the `const Allocator` over `malloc`, `realloc` and `free`, and `aligned_alloc` above `malloc`'s alignment: a container takes `&mem::heap` |
| `failing` | the `const Allocator` with no memory: `allocate` and `resize` return null, so its methods give `OUT_OF_MEMORY`, and `free` does nothing. A [`string::Builder`](string.md#builder) over a caller's array with `&mem::failing` is a fixed buffer, and a container made with it fails at its first growth, for tests of failure paths |
| `size_t`, `Error` | `stddef.h`'s and `std::error`'s own, passed on |

Methods of `Allocator`, all `const`:

| Method | Does | Cost | Result |
| --- | --- | --- | --- |
| `al.allocate(size, align)` | a block aligned to `align`, a power of two: `void *p, Error e = al.allocate(n, alignof(T));`; null and `OUT_OF_MEMORY` when none is left | inline; an indirect call and a test, and a debug `assert` of the power of two | must use |
| `al.resize(p, old_size, new_size, align)` | the block resized, possibly moved; null and `OUT_OF_MEMORY` on failure, and `p` still valid | inline; an indirect call and a test, and a debug `assert` of the power of two | must use |
| `al.free(p, size, align)` | gives the block back; `size` and `align` as allocated or last resized; null does nothing | inline; an indirect call | |

`mem::heap` asks C for alignment only above `malloc`'s:

| Call on `mem::heap` | C calls |
| --- | --- |
| `allocate(100, 8)` | `malloc(100)` |
| `allocate(100, 64)` | `aligned_alloc(64, 100)` |
| `resize(p, 100, 4096, 16)` | `realloc(p, 4096)` |
| `resize(p, 100, 4096, 64)` | `aligned_alloc(64, 4096)`, then on success `memcpy` of 100 bytes and `free(p)` |
| `free(p, 4096, 64)` | `free(p)` |

Up to `alignof(max_align_t)` this costs one compare more than `malloc` alone; above it, every growth of a container
copies, since `realloc` keeps only `malloc`'s alignment.

`a.allocator()` checks capacity, so a full arena reports `OUT_OF_MEMORY` instead of aborting; its `free` takes back
the topmost block and leaves any other until `reset`, and `resize` grows or shrinks the topmost block in place:

| Through `arena.allocator()`, each row on a fresh 1 MiB arena | Result |
| --- | --- |
| `x = allocate(10, 16)` | `x`, 16-aligned |
| `x = allocate(10, 16)`, `resize(x, 10, 100, 16)` | `x`: `x` is the topmost block |
| `x = allocate(10, 16)`, `allocate(8, 16)`, `resize(x, 10, 200, 16)` | a new block holding `x`'s 10 bytes; `x` is not topmost |
| `alloc(8)`, `allocate(3, 1)` | the top itself: alignments up to 8 cost no skip |
| `allocate(64, 64)` | a block at a multiple of 64 |
| `b = allocate(1 << 20, 16)` | `b`: it fits exactly |
| `b = allocate(1 << 20, 16)`, `allocate(1, 16)` | null and `OUT_OF_MEMORY` |
| `b = allocate(1 << 20, 16)`, `resize(b, 1 << 20, (1 << 20) + 1, 16)` | null and `OUT_OF_MEMORY`; `b` is unchanged |
| `allocate((1 << 20) - 8, 8)`, `allocate(1, 64)` | null and `OUT_OF_MEMORY`: the skip to a multiple of 64 passes the end |
| `x = allocate(10, 16)`, `y = allocate(10, 16)`, `free(x, 10, 16)` | nothing: `x` is not topmost |
| `x = allocate(10, 16)`, `y = allocate(10, 16)`, `free(y, 10, 16)` | the top moves back to `y` |

- `resize` has `realloc`'s meaning: it may move the block, copies `old_size` bytes or `new_size` if smaller, and on
  failure returns null and leaves the old block valid.
- Every block has at least the alignment asked for, any power of two. `resize` and `free` take the block's alignment,
  and `free` its size, both as it was allocated or last resized; `free(nullptr, …)` does nothing. An allocator may give
  more alignment: `mem::heap` gives `malloc`'s 16 to `align` 1, while the arena's allocator moves in 8-byte steps up to
  `align` 8. `Allocator`'s methods check the power of two with a debug `assert`.
- Sizes are greater than 0, and `resize` and `free` take only blocks the same allocator returned.
- The methods are `const`: they read only the `Allocator` struct, and the state they change is behind `context`. A
  container keeps a `const Allocator *`, the only pointer type that can point to `mem::heap`, and calls it only when
  it grows or is freed.

An allocator of your own is a table of three functions and a context. Each function follows C's convention, null on
failure, since a function pointer cannot have a return type list (spec 9):

```cove
static void *counting_allocate(void *context, size_t size, size_t align) {
    size_t *count = context;
    ++*count;

    return align <= alignof(max_align_t) ? malloc(size) : aligned_alloc(align, size);
}
```

A table `static const AllocatorFunctions counting = { counting_allocate, …, … };` and
`const Allocator counted = { &count, &counting };` make an allocator a container can take as `&counted`.

- `std::mem` and `std::mem::arena` have no `import c` line; `sys/mman.h` comes through
  [`std::posix::mman`](posix.md), which the arena imports without passing it on.
