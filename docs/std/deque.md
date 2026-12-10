# std::deque

[The standard library](README.md)

`std::deque` is a double-ended queue. `Deque<T>` keeps its elements in one ring buffer whose capacity is a power of
two, so pushing or popping at either end costs O(1) and moves nothing else, and `d.at(i)` is an add and a mask. It
keeps a `const Allocator *` from [std::mem](mem.md), and a zero-initialized deque is empty and allocates from
`mem::heap`. Pushes return an `Error` from [std::error](error.md) that the caller must use. `import std::deque;` gives
these names as `deque::name`, and passes on `size_t`, `Error` and `Slice` ([std::slice](slice.md)), so
`deque::Error`, `e.failed()` and `deque::Slice` need no other import.

```cove
// maze.cove
import std::io;
import std::error { Error };
import std::deque { Deque };

enum { WIDTH = 10, HEIGHT = 5 };

/** The maze: S at the top left, E at the bottom right, walls `#`. */
static const char *const rows[HEIGHT] = {
    "S..#......",
    ".#.#.####.",
    ".#...#....",
    ".####.#.#.",
    "......#.#E",
};

/** The fewest steps from S to E, or -1 if there is no way, by a breadth-first search; the Error of a failed push. */
(int, Error) shortest() {
    const int moves[4][2] = { { 0, 1 }, { 1, 0 }, { 0, -1 }, { -1, 0 } };
    int steps[HEIGHT][WIDTH];

    for (int y = 0; y < HEIGHT; y++) {
        for (int x = 0; x < WIDTH; x++) {
            steps[y][x] = -1;
        }
    }

    Deque<int> queue = {};    // cells to visit, y * WIDTH + x, nearest first
    steps[0][0] = 0;
    Error e = queue.push_back(0);

    while (!e.failed()) {
        int cell, bool any = queue.pop_front();

        if (!any) {
            break;
        }

        int y = cell / WIDTH;
        int x = cell % WIDTH;

        for (int m = 0; m < 4 && !e.failed(); m++) {
            int ny = y + moves[m][0];
            int nx = x + moves[m][1];

            if (ny >= 0 && ny < HEIGHT && nx >= 0 && nx < WIDTH && rows[ny][nx] != '#' && steps[ny][nx] < 0) {
                steps[ny][nx] = steps[y][x] + 1;
                e = queue.push_back(ny * WIDTH + nx);
            }
        }
    }

    queue.free();

    return steps[HEIGHT - 1][WIDTH - 1], e;
}

int main() {
    int n, Error e = shortest();

    if (e.failed()) {
        io::printf("%s\n", error::message(e));

        return 1;
    }

    io::printf("%d steps\n", n);

    return 0;
}
```

It prints:

```console
17 steps
```

The elements run from the front to the end of the block, then on from its start. `d.as_slices()` gives the two runs,
front to back, the second empty unless the elements wrap. `d.make_contiguous()` moves them into one run without
allocating and returns it, so `d.make_contiguous().sort()` sorts a deque with [std::sort](sort.md) imported.

| Name | What it is |
| --- | --- |
| `Deque<T>` | a double-ended queue in a ring buffer: the block, the front's index, the length, the capacity and an allocator, 40 bytes on 64-bit targets; its fields are private, and a zero-initialized deque is empty |
| `Iter<E>` | a walk over a deque's elements, from `iter()` or `iter_mut()`; its fields are private |
| `MIN_CAPACITY` | 4, the first growth's capacity |
| `grow`, `rotate_bytes` | internal: growth, and `make_contiguous`'s rotation, public only because the generic methods' copies call them (spec 8.1) |
| `size_t`, `Error`, `Slice` | `stddef.h`'s, `std::error`'s and `std::slice`'s own, passed on |

The methods are generic, so each module that uses a deque of a type holds `static` copies of them (spec 8.5). The
pushes, `reserve`, `at`, `at_mut`, the pops and the walks are written `inline`, a hint: what to inline is the C
compiler's choice. The costs are the work of each method's body.

| Method | Does | Cost | Result |
| --- | --- | --- | --- |
| `Deque<T>::make(alloc)` | an empty deque that allocates from `alloc`, or from `mem::heap` when it is null | a copy; a few stores | must use |
| `d.len()` | the elements in the deque | a read of the length | must use |
| `d.capacity()` | the elements the deque holds before it must grow: 0, or a power of two | a read of the capacity | must use |
| `d.at(i)` | the address of element `i`, counted from the front, read-only (`const T *`); a debug `assert` that `i < len()` | an add, a mask and an address computation; debug builds add a compare | must use |
| `d.at_mut(i)` | the address of element `i`, writable (`T *`); the same debug `assert` | as `at(i)` | must use |
| `d.reserve(n)` | room for `n` elements in all: the capacity becomes the smallest power of two from 4 that holds `n`; an `Error` and no change when it cannot grow | a compare; when it grows, as a push | must use |
| `d.push_back(x)` | appends `x` at the back, doubling the capacity when full; an `Error` and no change when it cannot grow | a compare, a store and two field updates; when full, `grow`: the allocator's `resize`, then a copy of the shorter run if the elements wrap | must use |
| `d.push_front(x)` | puts `x` at the front, as `push_back` grows | as `push_back` | must use |
| `d.pop_back()` | the back element and true, or a zero-initialized `T` and false when the deque is empty | a compare, a load and two field updates | must use |
| `d.pop_front()` | the front element and true, or a zero-initialized `T` and false | as `pop_back` | must use |
| `d.runs()` | the lengths of the front run and of the back run | a few compares and subtractions | must use |
| `d.as_slices()` | the two runs, front to back, as two `Slice<const T>` | as `runs()` | must use |
| `d.as_slices_mut()` | the two runs, writable, as two `Slice<T>` | as `runs()` | must use |
| `d.iter()` | a walk over the elements, front to back, whose `next()` gives each element's address (`const T *`), then null | as `runs()` | must use |
| `d.iter_mut()` | the same walk, writable (`T *`) | as `runs()` | must use |
| `it.next()` | the next element's address, or null after the last | a test; at the end of the front run, a copy of the back run; then `Slice::next()`'s test, add and subtract | must use |
| `d.make_contiguous()` | moves the elements into one run, in order, without allocating, and returns it as a `Slice<T>` | nothing if the elements are one run; else O(`len()`): two `memcpy`/`memmove` calls, or one and a byte swap over the elements when fewer slots are free than either run holds | must use |
| `d.clear()` | empties the deque, keeping its capacity | two stores | |
| `d.free()` | gives the block back, leaves the deque empty and reusable | the allocator's `free`, then four stores | |

- The capacity is 0 or a power of two, so that an index wraps with a mask, and `reserve(n)` rounds up to one: a deque
  may hold up to twice what was reserved. `reserve(n)` once gives a bounded queue with one allocation.
- `at(i)` and `at_mut(i)` check `i < len()` with a debug `assert` only; `NDEBUG`, which a project's release build
  defines by default ([building programs](../build.md#coveproject)), removes it.
- The addresses `at`, the runs and the walks give point into the block: valid until the deque is changed, by a push,
  a pop, `reserve`, `make_contiguous` or `clear`, or freed.
- A failed push or `reserve` returns `OUT_OF_MEMORY` (or the allocator's `Error`) and leaves the deque as it was.
- A walk goes one element at a time and switches runs inside its loop, so it stays scalar. Bulk work loops over the
  two runs of `as_slices()`, which compile to vector code: summing 100,000 ints took 0.33 ns an element through a walk
  and 0.10 through the runs in plan `std-ring-buffer`'s prototype (2026-12-06, Ryzen 9 7900).
- Elements of any alignment work, as in a `List`. A deque has one owner, as a `List` does: copying the struct copies
  the block pointer, so only one copy may change the deque or be freed. `free()` leaves the deque empty and reusable,
  and a second `free()` does nothing. The allocator must outlive the deque. The block never shrinks until `free()`.
- `len()`, `capacity()`, `at(i)`, `runs()`, `as_slices()` and `iter()` may be called on a `const` value and give
  read-only elements; their `_mut` twins, on a deque that is not `const`, give writable ones
  ([the rules](README.md#rules-for-every-module)).
- `std::deque` has no `import c` line; it has a C file of its own, for `grow` and `rotate_bytes`.

[How std compares](../performance.md) measures `Deque` against a C ring buffer, C++'s `std::deque`, Rust's `VecDeque`
and Zig's `Deque`.
