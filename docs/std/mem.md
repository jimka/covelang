# std::mem

[The standard library](README.md)

`std::mem` is allocation. `std::mem` itself holds `Allocator`, the interface std's containers take from their
caller to allocate, `mem::heap`, the allocator over `malloc`, and `mem::failing`, the allocator with no memory. `std::mem::arena` holds `Arena`, a bump allocator
over one large reservation, and `Builder<T>`, a vector built at the arena's top. `std::mem` has a module of its own
and this one submodule (spec 2.6). Both pass on `size_t` and [std::error](error.md)'s `Error`, as `mem::Error` and
`arena::Error`, so `e.failed()` needs no other import. The arena passes on `Allocator`, so a file that imports only the
arena calls its methods; it passes on `Slice` and `Str` too. The arena is POSIX only for now.

```cove
// tree.cove
import std::io;
import std::error { Error };
import std::mem::arena { Arena, Builder };

struct Node {
    struct Node *left;
    struct Node *right;
}

/**
 * A complete binary tree, every node allocated from an arena.
 *
 * Parameters:
 * - `arena`: the arena.
 * - `depth`: the tree's depth.
 *
 * Returns:
 * - `Node *`: the root.
 */
Node *build(Arena *arena, int depth) {
    Node *node = arena.make<Node>();
    node.left = depth > 0 ? build(arena, depth - 1) : nullptr;
    node.right = depth > 0 ? build(arena, depth - 1) : nullptr;

    return node;
}

/**
 * The number of nodes in a tree.
 *
 * Parameters:
 * - `node`: the tree's root; null for an empty tree.
 *
 * Returns:
 * - `int`: the number of nodes under `node`, itself included.
 */
int count(const Node *node) {
    return node == nullptr ? 0 : 1 + count(node.left) + count(node.right);
}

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

[The `std::mem::arena` reference](../api/std/mem/arena.md) gives each name with what it does and costs.

`reserve` rounds up to `GUARD_SIZE`, so the guard starts on a page boundary:

| `bytes` | Usable bytes | Mapped |
| --- | --- | --- |
| `0` | none: any allocation of more than 0 bytes aborts | 1 MiB, the guard |
| `1` | 1 MiB | 2 MiB |
| `1 << 30` (1 GiB) | 1 GiB | 1 GiB + 1 MiB |
| `(1 << 20) + 1` | 2 MiB | 3 MiB |
| `SIZE_MAX` | none: `ENOMEM` in the `ERRNO` domain, without calling `mmap` | none |

Every build checks the reservation's end; a debug build also checks misuse with `assert`, which `NDEBUG` removes: a
project's release build defines it by default (`asserts`, [building programs](../build/projects.md#coveproject)), and a single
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

## std::mem

[The `std::mem` reference](../api/std/mem.md) gives each name; the methods of `Allocator` are all const.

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

When the allocator is `&mem::heap`, `Allocator`'s methods call the heap's functions directly, not through its table. So
the heap, every container's default, costs no indirect call. In the release profile, LTO inlines its functions. Any
other allocator, a copy of `mem::heap` among them, pays one compare before its indirect call. Together with the changes
to `String::reserve` in [std::string](string.md), this took `reserve` and `free` of a `String` at eight lengths from 89
to 65 ns, against 45 ns for `malloc` and `free` (plan `string-return-copy`, 2026-12-16, Ryzen 9 7900).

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
