# std::heap

[The standard library](README.md)

`std::heap` is priority queues. `Heap<T>` gives the least element by `<` first, from its `ops::Ord` for a struct, and
keeps its elements as a 4-ary heap in a [`List`](list.md). So a heap keeps a `const Allocator *` from
[std::mem](mem.md), and a zero-initialized heap is empty and allocates from `mem::heap`. `push` and `reserve` return an
`Error` from [std::error](error.md) that the caller must use. The steps that keep the order are public over a
[`Slice`](slice.md) too, by `<` or by a comparator, for a heap in memory you own, such as a stack array or an arena
block. `import std::heap;` gives these names as `heap::name`, and passes on `size_t`, `Error`, `List` and `Slice`, so
`heap::Error`, `e.failed()`, `heap::List` and `heap::Slice` need no other import.

```cove
// routes.cove
import std::io;
import std::error;
import std::ops;
import std::heap { Heap };

/** A road from one town to another, in minutes. */
struct Road {
    int from;
    int to;
    int minutes;
}

/** A town reached in `minutes` from the start: the queue's element, ordered by minutes. */
struct Reached {
    int minutes;
    int town;
}

impl ops::Ord for Reached {
    /** Negative, 0 or positive as this town was reached sooner than, as soon as or later than `other`. */
    int compare(const Reached *other) const {
        return (self.minutes > other.minutes) - (self.minutes < other.minutes);
    }
}

int main() {
    const char *towns[] = { "Ash", "Birch", "Cedar", "Elm", "Fir" };
    const Road roads[] = { { 0, 1, 7 }, { 0, 2, 9 }, { 0, 4, 14 }, { 1, 2, 10 }, { 1, 3, 15 }, { 2, 3, 11 },
                           { 2, 4, 2 }, { 3, 4, 6 } };
    int best[5] = { 0, -1, -1, -1, -1 };    // -1 until a town is reached
    Heap<Reached> queue = {};
    heap::Error e = queue.push((Reached){ 0, 0 });

    // Dijkstra's shortest paths: the town reached soonest is final. A town is queued again when a shorter way to it
    // is found, and its older, longer entry is skipped when it comes up, in place of a decrease-key.
    while (!e.failed()) {
        Reached r, bool any = queue.pop();

        if (!any) {
            break;
        }

        if (r.minutes > best[r.town]) {
            continue;
        }

        for (size_t k = 0; k < sizeof(roads) / sizeof(roads[0]); k++) {
            const Road *road = &roads[k];
            int next = road.from == r.town ? road.to : road.to == r.town ? road.from : -1;

            if (next >= 0 && (best[next] < 0 || r.minutes + road.minutes < best[next])) {
                best[next] = r.minutes + road.minutes;
                e = queue.push((Reached){ best[next], next });
            }
        }
    }

    queue.free();

    if (e.failed()) {
        io::printf("%s\n", error::message(e));

        return 1;
    }

    for (int t = 0; t < 5; t++) {
        io::printf("%s %d\n", towns[t], best[t]);
    }

    return 0;
}
```

It prints:

```console
Ash 0
Birch 7
Cedar 9
Elm 17
Fir 11
```

The same steps work on an array you own: `heapify` orders it, `pop_to_last` moves the least element behind the others,
and `push_last` takes its last element into the heap before it:

```cove
int a[] = { 5, 3, 9, 1, 7 };
heap::heapify<int>((heap::Slice<int>){ a, 5 });        // a[0] is 1, the least
heap::pop_to_last<int>((heap::Slice<int>){ a, 5 });    // a[4] is 1; a[0] to a[3] are a heap of the other four
```

With a comparator, the same steps keep a queue in your own `List` in any order; every step over it must be given the
same comparator. Here jobs come out by the hour they are due:

```cove
// deadlines.cove
import std::io;
import std::error;
import std::heap;

/** A job and the hour it is due. */
struct Job {
    const char *name;
    int due;
}

/** Negative, 0 or positive as job `a` is due before, with or after job `b`. */
static int by_due(const Job *a, const Job *b) {
    return (a.due > b.due) - (a.due < b.due);
}

int main() {
    const Job jobs[] = { { "report", 17 }, { "backup", 2 }, { "review", 11 }, { "deploy", 9 } };
    heap::List<Job> queue = {};
    heap::Error e = {};

    // A queue by due hour in a List: push, then push_last_with; pop_to_last_with, then pop. Every step passes by_due.
    for (size_t i = 0; i < sizeof(jobs) / sizeof(jobs[0]) && !e.failed(); i++) {
        e = queue.push(jobs[i]);

        if (!e.failed()) {
            heap::push_last_with<Job>(queue.as_slice_mut(), by_due);
        }
    }

    while (queue.len() > 0) {
        heap::pop_to_last_with<Job>(queue.as_slice_mut(), by_due);
        Job job, _ = queue.pop();
        io::printf("%2d %s\n", job.due, job.name);
    }

    queue.free();

    if (e.failed()) {
        io::printf("%s\n", error::message(e));

        return 1;
    }

    return 0;
}
```

It prints:

```console
 2 backup
 9 deploy
11 review
17 report
```

| Name | What it is |
| --- | --- |
| `Heap<T>` | a priority queue of `T`, the least first: a `List<T>`, 32 bytes on 64-bit targets; its field is private, and a zero-initialized heap is empty |
| `Reverse<T>` | a `T` ordered the other way round by `T`'s `<`, so a `Heap<Reverse<T>>` gives the greatest first; its field `value` is the `T` |
| `heapify<T>(s)` | orders the elements of the `Slice<T>` `s` into a heap in place, in O(n) |
| `push_last<T>(s)` | takes the last element of `s` into the heap the elements before it form, in O(log n) |
| `pop_to_last<T>(s)` | moves the least element of the heap `s` forms to its last place and leaves the others a heap, in O(log n) |
| `heapify_with<T>(s, compare)` | `heapify` by `compare`, a pointer to `int compare(const T *a, const T *b)`, negative when `a` comes first, as `sort::sort_with`'s; each function passed gets its own copy, so it is a direct call, inlined where the C compiler sees its body, as [`sort_with`](sort.md)'s is |
| `push_last_with<T>(s, compare)` | `push_last` by `compare`; the elements before the last must be a heap by the same `compare` |
| `pop_to_last_with<T>(s, compare)` | `pop_to_last` by `compare`: moves the element `compare` puts first to the last place |
| `ARITY` | the children of each node, 4 |
| `sift_up`, `sift_down`, `least_child` | internal: the steps, public only because the generic methods' copies call them (spec 8.1) |
| `size_t`, `Error`, `List`, `Slice` | `stddef.h`'s, `std::error`'s, `std::list`'s and `std::slice`'s own, passed on |

The methods and functions are generic, so each module that uses a heap of a type holds `static` copies of them, with
the type's `<` inlined (spec 8.5). A `_with` step gets a copy of its own for each function passed as its comparator
(spec 8.1), so the comparator is a direct call, which the C compiler inlines where it sees its body: a function of the
calling module, or any with link-time optimization, on by default in release builds; a variable passed there calls
the shared copy, each comparison through the pointer. The costs are the work of each method's body; `n` is the heap's
length, and each level of the heap is a group of up to 4 children, so `push` and `pop` cost O(log₄ n) steps.

| Method | Does | Cost | Result |
| --- | --- | --- | --- |
| `Heap<T>::make(alloc)` | an empty heap that allocates from `alloc`, or from `mem::heap` when it is null | a copy; a few stores | must use |
| `Heap<T>::from_list(items)` | a heap of the `List<T>` `items`, ordered in place; it takes the list's block and allocator, and the list must not be used after | `heapify`'s O(n) | must use |
| `h.len()` | the elements in the heap | a read of the length | must use |
| `h.capacity()` | the elements the heap holds before it must grow | a read of the capacity | must use |
| `h.peek()` | the least element, read-only (`const T *`), or null when the heap is empty | a compare and a read of the block's pointer | must use |
| `h.as_slice()` | the elements in heap order, the least first, as a `Slice<const T>` | two reads | must use |
| `h.iter()` | the same `Slice<const T>`, as a walk whose `next()` gives each element's address, then null | two reads | must use |
| `h.reserve(n)` | room for `n` elements in all; an `Error` and no change when it cannot grow | `List`'s `reserve` | must use |
| `h.push(x)` | adds `x`; an `Error` and no change when it cannot grow | `List`'s `push`, then a compare and a move per level that `x` rises, usually one or two | must use |
| `h.pop()` | the least element and true, or a zero-initialized `T` and false when the heap is empty | 3 compares and a move per level down to a leaf, then a compare per level back up, usually one or two | must use |
| `h.sort()` | sorts the elements ascending in place with [`sort::sort`](sort.md) and returns them as a `Slice<const T>`; an ascending array is a heap, so the heap stays valid | `sort::sort`'s O(n log n) | must use |
| `h.clear()` | empties the heap, keeping its capacity | a store | |
| `h.free()` | gives the block back, leaves the heap empty and reusable | `List`'s `free` | |

- Equal elements come out in an unspecified order. A caller who needs the order they went in adds a sequence number
  to the key.
- `peek()`'s pointer and the slices of `as_slice()`, `iter()` and `sort()` point into the heap's block: valid until
  the heap changes. They are read-only, and there is no `peek_mut`, `as_slice_mut` or `iter_mut`: writing an element
  could break the heap's order.
- There is no decrease-key. It would need each element's place kept in a second table, a store per level of every
  `push` and `pop`, which every user would pay. A search such as Dijkstra's pushes a node again when it finds a
  shorter way and skips the older entry when it comes up, as `routes.cove` does. A program that needs decrease-key can
  keep its own table of places and use the slice steps over its own array.
- There is no replace-top (`pop` and `push` in one pass): with the `pop` below, the `push` after it usually stops
  after one compare, so a replace measured no faster.
- `Reverse<T>` gives the greatest first: `Heap<heap::Reverse<int>>`, pushed as `h.push((heap::Reverse<int>){ x })`,
  and the popped value read as `r.value`. A heap of `Reverse<uint32_t>` measured as fast as one of `uint32_t`.
- `push_last`, `pop_to_last` and their `_with` forms need a slice that is not empty, which only debug builds check
  with an `assert`; `NDEBUG`, which a project's release build defines by default
  ([building programs](../build.md#coveproject)), removes it. `heapify` and `heapify_with` take any slice, an empty
  one included. `Heap<T>`'s methods have no preconditions.
- `Heap<T>` orders by `ops::Ord` only, through the type, so its order is the same at every call; a different order is
  a struct with its own `impl ops::Ord`, as `Reached` above, or `Reverse<T>`. The slice steps also take a comparator,
  as `deadlines.cove` does. The steps cannot check that every call over the same elements passes the same one; a
  different comparator leaves elements that are a heap by neither, which then come out in an unspecified order, never
  outside the slice. `heapify`, `push_last` and `pop_to_last` are the `_with` steps by `sort::less<T>`, which costs
  nothing: their copies compile to the same instructions as steps written with `<`.
- Why 4 children: a 4-ary heap has half the levels of a binary heap, and its 4 children are adjacent in memory. The
  least of them is found by a tournament of selects two compares deep, so the loop branches only on its length. In a
  C prototype it was the fastest of 2, 4 and 8 children in nearly every workload: 100,000 random `uint32_t`s pushed
  and popped took 27.7 ns per element against 36.7 with 2 children and 46.6 with 8, and a pop and push on a heap of
  100,000 pairs 39.9 ns against 63.2 with 2 (plan `std-binary-heap`'s measurements, 2026-12-06, Ryzen 9 7900).
  Rust's `BinaryHeap`, libstdc++'s `std::priority_queue` and Zig's `PriorityQueue` are binary heaps;
  [How std compares](../performance.md) measures `Heap` against all three.
- Why Floyd's `pop`: it moves the free place at the top down to a leaf along the least children, then the old last
  element up from there, as Rust's `BinaryHeap` and libstdc++'s heap do. The last element nearly always belongs near a
  leaf, so this saves the compare against it at every level for a few on the way back up: 21% fewer comparisons per
  pop on identifier keys (23.2 against 29.5), with the time within 5% of the plain way on cheap keys in the same
  measurements. `heapify` and `from_list` use the same step for each parent, from the last to the first.
- No SIMD: a vector minimum of the 4 children with SSE4.1, or of 8 with AVX2, was slower than the scalar tournament
  in every case measured, on `uint32_t` keys at `-march=x86-64-v3`: 21.8 and 23.0 ns a pop and push on 1,000 keys
  against 18.4 scalar, and 31.2 and 42.4 on 100,000 against 27.0. The horizontal minimum adds more to each level than
  two selects, and a heap usually holds records, not bare integer keys. `std::heap` has no target files.
- A heap has one owner, as a `List` does: copying the struct copies the block pointer, so only one copy may change the
  heap or be freed. `free()` leaves the heap empty and reusable, and a second `free()` does nothing. The allocator
  must outlive the heap.
- `len()`, `capacity()`, `peek()`, `as_slice()` and `iter()` may be called on a `const` value
  ([the rules](README.md#rules-for-every-module)).
- `std::heap` has no `import c` line and adds no C file of its own.
