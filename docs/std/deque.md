# std::deque

[The standard library](README.md)

`std::deque` is a double-ended queue. `Deque<T>` keeps its elements in one ring buffer whose capacity is a power of
two, so pushing or popping at either end costs O(1) and moves nothing else, and `d[i]` is a compare, an add and a mask. It
keeps a `const Allocator *` from [std::mem](mem.md), and a zero-initialized deque is empty and allocates from
`mem::heap`. Pushes return an `Error` from [std::error](error.md) that the caller must use. `import std::deque;` gives
these names as `deque::name`, and passes on `size_t`, `Error` and `Slice` ([std::slice](slice.md)), so
`deque::Error`, `e.failed()` and `deque::Slice` need no other import.

```cove
// maze.cove
import std::io;
import std::error { Error };
import std::deque { Deque };

enum {
    WIDTH = 10,
    HEIGHT = 5,
};

/** The maze: S at the top left, E at the bottom right, walls `#`. */
static const char *const rows[HEIGHT] = {
    "S..#......",
    ".#.#.####.",
    ".#...#....",
    ".####.#.#.",
    "......#.#E",
};

/**
 * The fewest steps from S to E, by a breadth-first search.
 *
 * Returns:
 * - `int`: the steps, or -1 if there is no way.
 * - `Error`: the `Error` of a failed push, or success.
 */
(int, Error) shortest() {
    const int moves[4][2] = { { 0, 1 }, { 1, 0 }, { 0, -1 }, { -1, 0 } };
    int steps[HEIGHT][WIDTH];

    for (size_t y = 0; y < HEIGHT; y++) {
        for (size_t x = 0; x < WIDTH; x++) {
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

        for (size_t m = 0; m < 4 && !e.failed(); m++) {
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

[The `std::deque` reference](../api/std/deque.md) gives each name.

The methods are generic, so each module that uses a deque of a type holds `static` copies of them (spec 8.5). The
pushes, `reserve`, `at`, `at_unchecked`, their `_mut` twins, the pops and the walks are written `inline`, a hint: what
to inline is the C compiler's choice. The costs are the work of each method's body.

[The reference](../api/std/deque.md#impl-T-Deque-T) gives each method with what it does and costs.

- The capacity is 0 or a power of two, so that an index wraps with a mask, and `reserve(n)` rounds up to one: a deque
  may hold up to twice what was reserved. `reserve(n)` once gives a bounded queue with one allocation.
- `d[i]` is element `i` counted from the front, to read or to change ([spec 7.14](../spec/7-14-arrays-as-slices.md)).
  `d[i]`, `at(i)` and `at_mut(i)` check the index in every build: a wrong one prints a line such as
  `main.cove:12: index 9 is past the end of a Deque of length 3`, then aborts. Through a pointer to a deque, write
  `(*d)[i]`, as `[]` does not auto-deref.
- `d.at_unchecked(i)` and `d.at_unchecked_mut(i)` give the element's address as `at` and `at_mut` do, but only debug
  builds check the index. In a release build, a wrong index wraps around the block, so it silently reads or
  overwrites another element or an unused slot. On a deque without a block, it reads or writes outside the program's
  memory. `d[i]` stays the usual form. Use these to reach one element by a proven index, where a measurement shows the
  check. For work on a range, such as the rows of a matrix, take slices of the runs of `as_slices()` once
  before the inner loop. On a deque that does not wrap, that is much faster
  ([the timings](../rationale/arrays-as-slices.md#which-form-to-use)). Where the elements wrap, a row may lie in both
  runs, and then no single slice holds it.
- A deque has no `d[a:b]`, as its elements may wrap around the end of the block, where no single slice holds them. Use
  the two runs of `d.as_slices()`, or `d.make_contiguous()[a:b]`, which first moves the elements into one run.
- The addresses `at`, `at_unchecked`, the runs and the walks give point into the block: valid until the deque is
  changed, by a push, a pop, `reserve`, `make_contiguous` or `clear`, or freed.
- A failed push or `reserve` returns `OUT_OF_MEMORY` (or the allocator's `Error`) and leaves the deque as it was.
- A walk goes one element at a time and switches runs inside its loop, so it stays scalar. Bulk work loops over the
  two runs of `as_slices()`, which compile to vector code: summing 100,000 ints took 0.33 ns an element through a walk
  and 0.10 through the runs in plan `std-ring-buffer`'s prototype (2026-12-06, Ryzen 9 7900).
- Elements of any alignment work, as in a `List`. A deque has one owner, as a `List` does: copying the struct copies
  the block pointer, so only one copy may change the deque or be freed. `free()` leaves the deque empty and reusable,
  and a second `free()` does nothing. The allocator must outlive the deque. The block never shrinks until `free()`.
- `len()`, `capacity()`, `at(i)`, `at_unchecked(i)`, `runs()`, `as_slices()` and `iter()` may be called on a `const`
  value and give read-only elements; their `_mut` twins, on a deque that is not `const`, give writable ones ([the
  rules](README.md#rules-for-every-module)).
- `std::deque` has no `import c` line; it has a C file of its own, for its growth and `make_contiguous`'s rotation.

[How std compares](../performance.md) measures `Deque` against a C ring buffer, C++'s `std::deque`, Rust's `VecDeque`
and Zig's `Deque`.
