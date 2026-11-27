# Allocator Alignment and Sized Free — Implementation Plan

## Overview

`std::mem`'s allocator interface gets an alignment argument on all three functions and a size argument on `free`. `AllocatorFunctions`' `allocate`, `resize` and `free`, and `Allocator`'s three methods, take `size_t align`, the block's alignment in bytes, a power of two; `free` also takes `size_t size`, the block's size ([lib/std/mem.cove:17](lib/std/mem.cove#L17), [lib/std/mem.cove:48](lib/std/mem.cove#L48)). `mem::heap` keeps `malloc`, `realloc` and `free` up to `malloc`'s alignment, `alignof(max_align_t)` (16 on x86-64 and AArch64 glibc), and uses C's `aligned_alloc` above it. The arena's `allocator()` aligns each block as asked, and its `free` now takes back the topmost block ([lib/std/mem/arena.cove:127](lib/std/mem/arena.cove#L127)). `Vec<T>` and `SmallVec<T, C>` pass `alignof(T)` through `vec::grow` ([lib/std/vec.cove:35](lib/std/vec.cove#L35)), pass their block's size and alignment to `free`, and lose the `static_assert` that rejects over-aligned elements today ([lib/std/vec.cove:88](lib/std/vec.cove#L88), [lib/std/vec.cove:188](lib/std/vec.cove#L188)). `Pool<T>` gets the same through its `Vec`. `String` passes `alignof(char)` and its block's size.

An *over-aligned* type is one whose alignment is above `alignof(max_align_t)`: a cache-line struct (`alignas(64)`), or a 32-byte vector such as `float [[vector(8)]]` with clang, or with gcc under `-mavx`. Today `Vec` of such a type fails to compile at `reserve`'s `static_assert`.[^today] After this change it gets blocks aligned for it from every std allocator. The work also updates std's behaviour tests (`tests/std`), two project tests, one diagnostics test, the pages `docs/std/mem.md`, `vec.md`, `pool.md` and `string.md`, the rationale, CLAUDE.md and NOTES.md. Neither the compiler nor the spec changes.

**Budget: 0 lines of `src/`. `lib/`: at most 30 more code lines than today (lines that are neither blank nor comments) and at most 40 more lines in all, net.** A prototype of exactly the library changes below added 56 code lines and removed 30 (net +26 code lines, +28 in all), and passed `tests/std` in all three runs of `make test`.[^prototype] The test changes are about 145 added lines.

---

## Decisions Made by the User

Made on 2026-11-26; not open.

1. The alignment goes into the `Allocator` interface now, before more of tier 1 is built on it, because changing it later breaks every allocator and container.
2. `free` takes the block's size as well as its alignment (sized deallocation), in the same change.

Everything else in this plan is a plan choice, open to change, and CLAUDE.md records it as one (Documentation Impact).

---

## Architecture Decisions

### The alignment is a `size_t` in bytes, after the size, as in `Arena::alloc_aligned`

Each function and method takes `size_t align` as its last parameter, after the sizes: `allocate(size, align)`, `resize(p, old_size, new_size, align)`, `free(p, size, align)`. The precedent is std's one existing alignment parameter, `Arena::alloc_aligned(size_t size, size_t align)` ([lib/std/mem/arena.cove:94](lib/std/mem/arena.cove#L94)): the size first, the alignment in bytes, a power of two. Generic callers pass `alignof(T)`, as `Arena::make<T>()` does ([lib/std/mem/arena.cove:103](lib/std/mem/arena.cove#L103)).[^bytes]

Any power of two is valid, 1 included. A block always has at least the alignment asked for; an allocator may give more (`mem::heap` gives 16 for `align` 1).

### `resize` and `free` take the block's alignment, and `free` its size

A block's *size* is the size its last successful `allocate` asked for, or the `new_size` of its last successful `resize`; its *alignment* is the one `allocate` was given. `resize(p, old_size, new_size, align)` and `free(p, size, align)` receive those values, and a caller must pass them exactly. `free`'s order matches `resize`'s: the block, its size, its alignment.

| Calls on one block | What `free` receives |
| --- | --- |
| `allocate(40, 8)`, `free(p, 40, 8)` | size 40, alignment 8 |
| `allocate(40, 64)`, `resize(p, 40, 400, 64)`, `free(q, 400, 64)` | size 400, alignment 64 |
| `free(nullptr, 0, 1)`, or null with any size and alignment | nothing happens |

`free` of a null pointer does nothing whatever its size and alignment, as C's `free(NULL)`. `resize` needs the alignment to know whether `realloc` keeps it. `free` takes both so that an allocator can find a block's size class or alignment pool without a header, and free over-aligned blocks with a different call.[^free-args] `mem::heap` ignores both in `free`; the arena uses the size.

### `mem::heap` calls `malloc` up to `malloc`'s alignment and `aligned_alloc` above it

| Call on `mem::heap` | C calls |
| --- | --- |
| `allocate(100, 8)` | `malloc(100)` |
| `allocate(100, 64)` | `aligned_alloc(64, 100)` |
| `resize(p, 100, 4096, 16)` | `realloc(p, 4096)` |
| `resize(p, 100, 4096, 64)` | `aligned_alloc(64, 4096)`, then on success `memcpy` of 100 bytes and `free(p)` |
| `free(p, 4096, 64)` | `free(p)` |

The test is `align <= alignof(max_align_t)`. Above it, `resize` cannot use `realloc`, which keeps only `malloc`'s alignment, so it allocates, copies the smaller of the two sizes and frees the old block. On failure it returns null and leaves `p` valid, which is `realloc`'s meaning, the interface's rule. `aligned_alloc` takes any size.[^aligned-alloc]

The path up to 16 costs one compare and one branch more than today, inside `heap_allocate` and `heap_resize`, before their tail call of `malloc` or `realloc`; no call, load or store is added.[^heap-cost]

### `Allocator`'s methods check the power of two with a debug `assert`

`Allocator::allocate` and `Allocator::resize` start with `assert(align != 0 && (align & (align - 1)) == 0);`, which `NDEBUG` removes, as std's other misuse checks are. `free` checks nothing: neither its size nor its alignment can be checked against anything the interface keeps. A caller that writes a constant alignment gets the check folded away by the C compiler; `vec::grow`, which receives it as a parameter, pays a test and a branch in debug builds only.

### Containers pass `alignof(T)` and their block's size, and the `static_assert`s go

`Vec::reserve` and `SmallVec::reserve` pass `alignof(T)` to `grow`. `Vec::free` and `SmallVec::free` pass `self._cap * sizeof(T)` and `alignof(T)` to `free`: the block holds exactly `_cap` elements, since `grow` asked for `need * size` and `reserve` then stores `_cap = n`. Both `static_assert(alignof(T) <= alignof(max_align_t), …)` lines are deleted.

`Pool<T>` keeps its slots in a `Vec<Slot<T>>`, and `Slot<T>`, a union holding a `T`, has `T`'s alignment, so `lib/std/pool.cove` does not change. `String` passes `alignof(char)`, which is 1, to `vec::grow`, and `self._cap + 1` and `alignof(char)` to `free`: its block holds the capacity plus the terminator, as `reserve` asks for `capacity + 1` bytes.

A `SmallVec`'s inline elements need nothing: they are a `T` array inside the struct, which C aligns.

### `vec::grow` takes the alignment as its last parameter

`grow(alloc, data, len, cap, need, size, align)` passes `align` to `allocate` and to `resize`. It stays one non-generic, never-inlined function shared by every element type (the Containers decision in CLAUDE.md). On x86-64 the seventh argument goes on the stack, which adds a push and two pops to each growth, a path that then calls the allocator; the loop that pushes without growing is unchanged.[^seventh]

### The arena's allocator aligns as asked and checks the skipped bytes against the room

`arena_allocate(context, size, align)` computes `skip`, the bytes that moving the top to a multiple of `align` passes over, and `room`, the bytes from the top to the end. It returns null when `skip > room || size > room - skip`, else `arena.alloc_aligned(size, align)`. `arena_resize` passes `align` on to `arena_allocate` on its moving path; its in-place path keeps the block's start, which already has the alignment.

| Through `arena.allocator()`, a fresh 1 MiB arena after `alloc(8)` | Result |
| --- | --- |
| `allocate(3, 1)` | the top itself: alignments up to 8 cost no skip, since the top is always 8-aligned |
| `allocate(64, 64)` | a block at a multiple of 64 |
| `allocate(GUARD_SIZE - 8, 8)` on a fresh arena, then `allocate(1, GUARD_SIZE)` | null and `OUT_OF_MEMORY` |

Blocks asked for with an alignment of 8 or less are no longer rounded to 16, so a `String` from an arena packs 8 bytes closer. The `skip > room` test replaces a comment that held only for alignments up to the page size.[^arena-skip]

### The arena's `free` takes back the topmost block

`arena_free(context, p, size, align)` moves the top back to `p` when `p` is not null and `p` plus `size` rounded up to 8 is the top, the test `arena_resize` already makes for its in-place path ([lib/std/mem/arena.cove:144](lib/std/mem/arena.cove#L144)). Any other block stays until `reset` or `release`, as today. The bytes skipped for alignment before the block are not taken back.

| Through `arena.allocator()`, a fresh arena | Top after |
| --- | --- |
| `x = allocate(10, 16)`, `y = allocate(10, 16)`, then `free(x, 10, 16)` | unchanged: `x` is not topmost |
| then `free(y, 10, 16)` | `y` |
| then `free(nullptr, 0, 1)` | unchanged |

A vector or `String` freed while it is the arena's latest allocation gives its block back, so a scratch container made and freed in a loop reuses one block.[^arena-free]

---

## Public API

### `std::mem` (`lib/std/mem.cove`)

```cove
struct AllocatorFunctions {
    void *(*allocate)(void *context, size_t size, size_t align);
    void *(*resize)(void *context, void *p, size_t old_size, size_t new_size, size_t align);
    void (*free)(void *context, void *p, size_t size, size_t align);
}

impl Allocator {
    inline (void *, Error) allocate(size_t size, size_t align) const;
    inline (void *, Error) resize(void *p, size_t old_size, size_t new_size, size_t align) const;
    inline void free(void *p, size_t size, size_t align) const;
}
```

`Allocator`, `heap` and the passed-on `size_t` and `Error` are unchanged.

### `std::vec` (`lib/std/vec.cove`)

```cove
[[gnu::noinline]] (void *, Error) grow(const Allocator *alloc, void *data, size_t len, size_t cap, size_t need, size_t size,
                                       size_t align);
```

Every method of `Vec<T>`, `SmallVec<T, C>`, `Pool<T>` and `String` keeps its signature.

---

## Internal Structure

`lib/std/mem.cove`'s heap functions, replacing [lib/std/mem.cove:32-41](lib/std/mem.cove#L32), with doc comments as the conventions ask:

```cove
static void *heap_allocate([[maybe_unused]] void *context, size_t size, size_t align) {
    if (align <= alignof(max_align_t)) {
        return malloc(size);
    }

    return aligned_alloc(align, size);
}

static void *heap_resize([[maybe_unused]] void *context, void *p, size_t old_size, size_t new_size, size_t align) {
    if (align <= alignof(max_align_t)) {
        return realloc(p, new_size);
    }

    void *moved = aligned_alloc(align, new_size);

    if (moved != nullptr) {
        memcpy(moved, p, old_size < new_size ? old_size : new_size);
        free(p);
    }

    return moved;
}

static void heap_free([[maybe_unused]] void *context, void *p, [[maybe_unused]] size_t size,
                      [[maybe_unused]] size_t align) {
    free(p);
}
```

`lib/std/mem/arena.cove`'s `arena_allocate`, replacing [lib/std/mem/arena.cove:127-138](lib/std/mem/arena.cove#L127), and `arena_free`, replacing [lib/std/mem/arena.cove:161-162](lib/std/mem/arena.cove#L161):

```cove
/** The arena context's top, aligned to align, moved by size; null when the alignment and size do not fit. */
static void *arena_allocate(void *context, size_t size, size_t align) {
    Arena *arena = context;
    size_t skip = -(uintptr_t)arena._top & (align - 1);    // 0 for align <= 8, since the top is 8-aligned
    size_t room = (size_t)(arena._end - arena._top);

    if (skip > room || size > room - skip) {
        return nullptr;
    }

    return arena.alloc_aligned(size, align);
}

/** Takes p back when it is the topmost block, so the top moves back to it; any other block waits for reset. */
static void arena_free(void *context, void *p, size_t size, [[maybe_unused]] size_t align) {
    Arena *arena = context;
    char *start = p;

    if (start != nullptr && start + ((size + ALIGNMENT - 1) & ~(ALIGNMENT - 1)) == arena._top) {
        arena._top = start;
    }
}
```

The null test comes first so that no arithmetic is done on a null pointer.

---

## Ordered Implementation Steps

1. **`lib/std/mem.cove`.**
    - After `import std::libc::stdlib;` (line 11) add `import std::libc::assert;` and `import std::libc::string;` (for `assert` and `memcpy`).
    - In `AllocatorFunctions` (lines 17-21) change the function pointers as Public API shows: `size_t align` last on each, and `size_t size` before it on `free`. In its doc comment (lines 13-16) add: "Each takes the block's alignment, a power of two; resize and free take the one the block was allocated with, and free the block's size, from its allocate or last resize. free of null does nothing."
    - `Allocator`'s doc comment (lines 23-26): replace "Blocks have malloc's alignment, alignof(max_align_t); sizes" with "Blocks have at least the alignment asked for; sizes".
    - Replace the three heap functions (lines 32-41) with Internal Structure's, with the doc comments "malloc of size bytes up to malloc's alignment, else aligned_alloc; the heap has no context.", "realloc of p up to malloc's alignment, which copies by itself; above it a new block, a copy and a free of p." and "free of p, which takes aligned_alloc's blocks too; the heap needs neither size nor alignment."
    - In `impl Allocator`: `allocate(size_t size, size_t align)` and `resize(void *p, size_t old_size, size_t new_size, size_t align)` start with `assert(align != 0 && (align & (align - 1)) == 0);    // a power of two; debug builds only` and pass `align` to the function pointer; `free(void *p, size_t size, size_t align)` passes both. Doc comments: `allocate`'s "aligned to alignof(max_align_t)" becomes "aligned to align, a power of two"; `resize`'s gains "align is the block's alignment"; `free`'s becomes "Gives back the block p of size bytes and alignment align, as allocated or last resized, to this allocator; null does nothing."
    - Check: `grep -n 'max_align_t' lib/std/mem.cove` prints only the two `heap_` tests.

2. **`lib/std/mem/arena.cove`.**
    - Replace `arena_allocate` (lines 127-138) and `arena_free` with its doc comment (lines 161-162) with Internal Structure's.
    - `arena_resize` (line 141): add `size_t align` as the last parameter and pass it at line 152, `arena_allocate(context, new_size, align)`.
    - `allocator()`'s doc comment (line 123) stays.
    - Check: `grep -n 'max_align_t' lib/std/mem/arena.cove` prints nothing.

3. **`lib/std/vec.cove`.**
    - `grow` (line 35): add `size_t align` as the last parameter, wrapped onto a second line aligned under the first parameter, as Public API shows. Pass it at line 43, `from.resize(data, cap * size, need * size, align)`, and line 46, `from.allocate(need * size, align)`. Its doc comment (lines 29-34): "A block of need elements of size bytes" becomes "A block of need elements of size bytes, aligned to align,".
    - Delete the `static_assert` line and the blank line after it in `Vec::reserve` (lines 88-89) and in `SmallVec::reserve` (lines 188-189).
    - Both `grow` calls (lines 94 and 198) end `n, sizeof(T), alignof(T));`.
    - `Vec::free` (line 140) calls `.free(self._data, self._cap * sizeof(T), alignof(T))` and `SmallVec::free` (line 248) `.free(self._heap, self._cap * sizeof(T), alignof(T))`.
    - Check: `grep -n 'static_assert\|max_align_t' lib/std/vec.cove` prints nothing.

4. **`lib/std/string.cove`.** `reserve`'s `vec::grow` call (lines 174-175) ends `capacity + 1, sizeof(char), alignof(char));`; `free` (line 293) calls `.free(self._ptr, self._cap + 1, alignof(char))`. Check: `grep -n 'alignof(char)' lib/std/string.cove` prints two lines.

5. **`tests/std`.** Apply Addendum: Test Changes. Check: from a copy of `tests/std`, `cove test`, `cove test --release` and `cove test --release --cflag -UNDEBUG` pass, the debug run with 96 tests and the plain release run skipping 4.

6. **`tests/project` and `tests/diagnostics`.**
    - `tests/project/test_std_vec.sh`: delete lines 37-42 (the blank line, the comment "An element aligned above an allocator's blocks does not compile." and its `for` loop), so the file ends with the `done` of line 36.
    - `tests/project/test_std_pool.sh`: delete lines 34-37 (the blank line, the comment, the `printf` of `wide.cove` and its `fails`), so the file ends with line 33.
    - `tests/diagnostics/std_vec_must_use/main.cove` line 29: `vec::grow(nullptr, nullptr, 0, 0, 1, 1, 1);`. `expected.txt` is unchanged: the warning keeps line 29, column 5.
    - Check: `grep -rn 'static assertion failed' tests/project/test_std_*.sh` prints nothing.

7. **The std pages** (Documentation Impact): `docs/std/mem.md`, `docs/std/vec.md`, `docs/std/pool.md`, `docs/std/string.md`. Check: after these edits, `grep -rn 'compile-time error at\|gives nothing back' docs/std/` prints nothing; `grep -n 'AllocatorFunctions' docs/std/mem.md` shows the new signatures; `make docs` builds.

8. **`docs/rationale.md`, `CLAUDE.md`, `NOTES.md`** (Documentation Impact). Check: `make test` passes.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `lib/std/mem.cove` |
| Modify | `lib/std/mem/arena.cove` |
| Modify | `lib/std/vec.cove` |
| Modify | `lib/std/string.cove` |
| Modify | `tests/std/source/mem_test.cove` |
| Modify | `tests/std/source/arena_only.cove` |
| Modify | `tests/std/source/mem/arena_test.cove` |
| Modify | `tests/std/source/vec_test.cove` |
| Modify | `tests/std/source/pool_test.cove` |
| Modify | `tests/std/source/string_test.cove` |
| Modify | `tests/project/test_std_vec.sh` |
| Modify | `tests/project/test_std_pool.sh` |
| Modify | `tests/diagnostics/std_vec_must_use/main.cove` |
| Modify | `docs/std/mem.md` |
| Modify | `docs/std/vec.md` |
| Modify | `docs/std/pool.md` |
| Modify | `docs/std/string.md` |
| Modify | `docs/rationale.md` |
| Modify | `CLAUDE.md` |
| Modify | `NOTES.md` |

---

## Expected Behaviour

All rows are unit-testable in `tests/std` (Addendum: Test Changes), in each of `make test`'s three runs unless a row says otherwise.

| Case | Expected |
| --- | --- |
| `mem::heap.allocate(16, 1)`, `resize(h, 16, 1024, 1)`, `free(h, 1024, 1)` | success; the bytes survive the resize (the existing test, with alignment 1) |
| `mem::heap.allocate(100, 64)` | a block whose address is a multiple of 64 |
| then `resize(h, 100, 100000, 64)` | a block at a multiple of 64 holding the first 100 bytes; `free(h, 100000, 64)` frees it |
| `mem::heap.allocate(16, 3)` | debug builds abort at the `assert`; the plain `--release` run skips the test |
| `Vec<float_x8>` (`typedef float float_x8 [[vector(8)]];`), 100 `push`es | after each, `data()` is a multiple of `alignof(float_x8)` (32 with clang, 16 with gcc without `-mavx`); element 99's lane 0 is 99 |
| `SmallVec<Line, Cap1>` (`struct Line { alignas(64) char bytes[64]; }`), 100 `push`es | after each, inline and on the heap, `data()` is a multiple of 64; element 99's first byte is 99 |
| `Vec<Line>` from a counting allocator: `reserve(1)`, `reserve(2)`, `free()` | the allocator's `allocate`, then `resize`, then `free` each receive alignment 64; `free` receives size `2 * sizeof(Line)` |
| `String` from a counting allocator, leaving the inline layout | the allocator's `allocate` receives alignment 1 |
| `Pool<Line>`, 20 `add`s | each item's address `q.at(h)` is a multiple of 64 |
| arena allocator after `alloc(8)`: `allocate(3, 1)` | the top itself (`a.mark()` before the call) |
| then `allocate(64, 64)` | a multiple of 64 |
| then `resize(bytes, 3, 100, 64)` | a new block at a multiple of 64 (`bytes` is not topmost) |
| arena allocator: `allocate(GUARD_SIZE - 8, 8)`, then `allocate(1, GUARD_SIZE)` | the first succeeds; the second returns null and `OUT_OF_MEMORY`, in every run, with no `assert` and no overrun |
| arena allocator: `x`, `y` = `allocate(10, 16)` twice; `free(x, 10, 16)` | the top is unchanged |
| then `free(y, 10, 16)`, then `free(nullptr, 0, 1)` | the top is `y`, and stays `y` |
| the existing arena-allocator tests, asking for alignment 16 | unchanged results: `x`, `z` and the moved block 16-aligned; the full-arena rows unchanged |
| `vec::grow` called directly, with `alignof(int)` or 1 as its last argument | the existing results unchanged |

---

## Verification

- `make test` passes. Its `tests/std` runs now count 96 tests in debug, 92 passed and 4 skipped in `--release`, and 96 in `--release --cflag -UNDEBUG`.
- `cd` into a copy of `tests/std` and run `cove test --cc clang-18`: 96 passed. clang aligns `float_x8` to 32, so this run exercises the vector row above `malloc`'s alignment.
- Three mutations, each in a copy of `lib/` used through `COVE_HOME`, must fail tests (all were checked on the prototype):
    - `heap_allocate` and `heap_resize` calling `malloc(size)` and `malloc(new_size)` instead of `aligned_alloc`: `mem_test::heap_blocks_above_mallocs_alignment` and `vec_test::over_aligned_elements_get_aligned_blocks` fail.
    - `arena_allocate` without `skip > room ||`: `arena_test::an_alignment_past_the_end_reports_out_of_memory` fails, with an `assert` in debug and a failed check in `--release`.
    - `arena_free` not moving the top: `arena_test::free_takes_back_only_the_topmost_block` fails.
- Cost, by hand: `cove emit` a file whose `fill(Vec<int> *v, int n)` pushes `n` ints, then `gcc -std=c2x -O2 -DNDEBUG -S` its C. `std__mem__heap_allocate` is `cmpq $16, %rdx`, a branch, and a tail jump to `malloc` or `aligned_alloc`. Against the same file built with today's `lib/`, `fill` differs only on its growth branch, by a `pushq`, two `popq` and a `subq` of the stack pointer for `grow`'s seventh argument.

---

## Documentation Impact

- **[docs/std/mem.md](docs/std/mem.md)**:
    - Names table, line 142: `AllocatorFunctions` becomes "the table: `allocate(context, size, align)`, `resize(context, p, old_size, new_size, align)` and `free(context, p, size, align)`, which return null when they fail".
    - Line 143: `heap` becomes "the `const Allocator` over `malloc`, `realloc` and `free`, and `aligned_alloc` above `malloc`'s alignment: a container takes `&mem::heap`".
    - Methods table, lines 150-152: `al.allocate(size, align)` ("a block aligned to `align`, a power of two: `void *p, Error e = al.allocate(n, alignof(T));`; …"), `al.resize(p, old_size, new_size, align)` and `al.free(p, size, align)` ("gives the block back; `size` and `align` as allocated or last resized; null does nothing"). Their Cost column adds "a debug `assert` of the power of two" to `allocate` and `resize`.
    - After the methods table, add the `mem::heap` table of the decision "`mem::heap` calls `malloc` up to `malloc`'s alignment and `aligned_alloc` above it", introduced by "`mem::heap` asks C for alignment only above `malloc`'s:", and after it the sentence: "Up to `alignof(max_align_t)` this costs one compare more than `malloc` alone; above it, every growth of a container copies, since `realloc` keeps only `malloc`'s alignment."
    - Lines 154-155: "its `free` does nothing, and `resize` grows" becomes "its `free` takes back the topmost block and leaves any other until `reset`, and `resize` grows".
    - Arena-allocator table, lines 157-164: the calls gain their alignment, `allocate(10, 16)`, `resize(x, 10, 100, 16)`, `allocate(8, 16)`, `resize(x, 100, 200, 16)`, `allocate(1 << 20, 16)`, `allocate(1, 16)`, `resize(block, 1 << 20, (1 << 20) + 1, 16)`. Rows follow from the arena decisions' tables: `allocate(3, 1)` after `alloc(8)`, the top itself; `allocate(64, 64)`, a multiple of 64; `allocate(1, GUARD_SIZE)` with 8 bytes left, null and `OUT_OF_MEMORY`; `free(y, 10, 16)` of the topmost block, the top moves back to `y`; `free(x, 10, 16)` of another, nothing.
    - Bullet at lines 168-169 becomes: "Every block has at least the alignment asked for, any power of two. `resize` and `free` take the block's alignment, and `free` its size, both as it was allocated or last resized; `free(nullptr, …)` does nothing. An allocator may give more alignment: `mem::heap` gives `malloc`'s 16 to `align` 1, while the arena's allocator moves in 8-byte steps up to `align` 8. `Allocator`'s methods check the power of two with a debug `assert`."
    - Bullet at lines 170-171: drop "`free(nullptr)` does nothing.", now in the bullet above.
    - The fragment at lines 179-186 becomes the one below, and line 188 stays.

        ```cove
        static void *counting_allocate(void *context, size_t size, size_t align) {
            size_t *count = context;
            ++*count;

            return align <= alignof(max_align_t) ? malloc(size) : aligned_alloc(align, size);
        }
        ```

- **[docs/std/vec.md](docs/std/vec.md)**:
    - Line 103, `grow`'s row: `grow(alloc, data, len, cap, need, size, align)`, "a block of `need` elements of `size` bytes, aligned to `align`, from `alloc`, …".
    - Line 148: "`free()` gives nothing back to an arena." becomes "`free()` gives the block back to an arena only while it is the arena's latest allocation."
    - Bullet at lines 153-154: its first sentence becomes "Elements of any alignment work: the containers pass `alignof(T)` to the allocator, and an element type aligned above `alignof(max_align_t)`, such as a 32-byte vector type or an `alignas(64)` struct, makes every growth on `mem::heap` allocate, copy and free, since `realloc` keeps only `malloc`'s alignment." The sentence on size 0 stays.
- **[docs/std/pool.md](docs/std/pool.md)**, lines 143-144: "An item type aligned above `alignof(max_align_t)` is a compile-time error at `add`, as in a `Vec`." becomes "An over-aligned item type gets slots aligned for it, as in a `Vec`."
- **[docs/std/string.md](docs/std/string.md)**:
    - Line 91: "calls it only to grow and in `free()`" becomes "calls it only to grow and in `free()`, with alignment 1".
    - Line 93: "`free()` gives nothing back, and" becomes "`free()` gives the block back only while it is the arena's latest allocation, and".
    - Line 170: "and `free()` gives nothing back" becomes "and `free()` gives back only the latest block".
- **[docs/rationale.md](docs/rationale.md)**, "The standard library":
    - **Why** (line 813), after "so its indirect call costs nothing measurable.": "Its functions take each block's alignment, so a container of 32-byte vectors or cache-line structs gets blocks aligned for them, and `free` takes the block's size too, so an allocator with size classes needs no header; `mem::heap` calls `malloc` up to `malloc`'s alignment and `aligned_alloc` above it, one compare on the common path."
    - **Not chosen**, after the bullet "An allocator trait with bounds" (line 825): "- Blocks of `malloc`'s alignment only, with over-aligned element types rejected at compile time, and a `free` without the size, std's first form: the first module that needed either would have changed every allocator and container."
- **[CLAUDE.md](CLAUDE.md)**, "Decisions already made":
    - Memory bullet (line 55): replace "which return null on failure, while" with "which return null on failure and take the block's alignment, `free` also its size (user decisions, 2026-11-26: before more of tier 1 is built on the interface), while"; delete "blocks have `malloc`'s alignment; "; in its last sentence replace "(`resize`'s meaning, the blocks' alignment, `allocator()`'s check," with "(`resize`'s meaning, `allocator()`'s check,"; and append: "Plan choices of `plans/implemented/allocator-alignment.md`, open to change: the alignment is a `size_t` in bytes after the sizes, any power of two, checked by a debug `assert` in `Allocator`'s `allocate` and `resize`; `free(p, size, align)` takes the size and alignment as allocated or last resized, and does nothing for null; `mem::heap` uses `aligned_alloc` above `alignof(max_align_t)`, and then `resize` allocates, copies and frees; the arena's allocator aligns as asked, in 8-byte steps up to 8, and its `free` takes back the topmost block; containers pass `alignof(T)` and `_cap * sizeof(T)`, and `String` passes 1 and `_cap + 1`."
    - Containers bullet (line 56): replace "and calls it only to grow, through `grow()`, and to free;" with "and calls it only to grow, through `grow()`, and to free, passing `alignof(T)`, so elements of any alignment work;".
- **[NOTES.md](NOTES.md)**: add a row to the plan table for this plan when it is merged. The test count in the status paragraph does not change: `tests/std` counts as three cases of `make test` however many tests it holds.
- ROADMAP.md (line 180, "`std::mem`'s alignment … is settled before it") is updated outside this plan; the main tree holds an uncommitted edit of it.
- The spec, the tour, From C to Cove and the README do not show the allocator's functions and do not change.

---

## Potential Challenges

- **gcc aligns a 32-byte vector to 16 without `-mavx`.** The `float_x8` row then passes on gcc without testing anything above 16; the `alignas(64)` rows cover the over-aligned path on every compiler, and the clang run in Verification covers the vector.
- **`aligned_alloc` and a size that is not a multiple of the alignment.** C11 required one; C17 and C23 do not, and glibc accepts any size, so pass the size unrounded.
- **A caller that passes `free` or `resize` a different size or alignment than the block has.** `mem::heap` does not notice. The arena's `free` then fails to recognise its topmost block and keeps it, which costs space until `reset` and nothing else; a size larger than the block can only match the top by chance when another block follows, which the caller's mistake allows. The docs state the rule, and a custom allocator that depends on it may check it itself.
- **The test files' counted `free` lines pass 120 columns** with two `[[maybe_unused]]` parameters (`pool_test.cove`, `string_test.cove`): wrap the parameter list after `void *p,` with the continuation aligned under `void *context`.

---

## Critical Files

- [lib/std/mem.cove](lib/std/mem.cove): the interface and `mem::heap`.
- [lib/std/mem/arena.cove](lib/std/mem/arena.cove): `alloc_aligned` (line 94), the precedent for `(size, align)`, `arena_resize`'s topmost test (line 144), which `arena_free` repeats, and the arena's allocator functions (lines 127-164).
- [lib/std/vec.cove](lib/std/vec.cove): `grow` and the two `reserve`s and `free`s.
- [lib/std/string.cove](lib/std/string.cove): `reserve` and `free`.
- [tests/std/source/vec_test.cove](tests/std/source/vec_test.cove) and [tests/std/source/mem/arena_test.cove](tests/std/source/mem/arena_test.cove): the counting allocator and the arena-allocator tests the new tests follow.
- [plans/implemented/std-mem.md](plans/implemented/std-mem.md), choice 10 and footnote `no-align`: the choice this plan replaces.

---

## Non-Goals

- **Pools by alignment or size class in `mem::heap`:** it stays `malloc`, `realloc`, `aligned_alloc` and `free`, and ignores `free`'s size and alignment.
- **Checking `free`'s size or alignment:** nothing in the interface keeps them to compare against.
- **An upper limit on the alignment:** an alignment `aligned_alloc` cannot serve returns null and `OUT_OF_MEMORY`, and one past the arena's end does the same.
- **The arena's own `alloc`, `alloc_aligned` and `make<T>()`:** unchanged.
- **A test build with `-mavx`:** the clang run covers 32-byte vectors.

---

## Addendum: Test Changes

Every changed test file keeps its license header and layout; new tests follow the file's style, with the blank line before `return` and between groups that the conventions ask for. The prototype ran exactly these changes.

**`tests/std/source/mem_test.cove`.** Add `import std::libc::stdint;` after line 6. In `heap_allocates_and_resizes_with_a_copy`, the calls become `heap.allocate(16, 1)`, `heap.resize(h, 16, 1024, 1)` and `heap.free(h, 1024, 1)`. Append:

```cove
[[test]] void heap_blocks_above_mallocs_alignment() {
    const Allocator *heap = &mem::heap;
    char *h, mem::Error e = heap.allocate(100, 64);
    test::succeeded(e);
    test::equal<uintptr_t>((uintptr_t)h % 64, 0);
    memcpy(h, "aligned", 8);
    h, e = heap.resize(h, 100, 100000, 64);
    test::require(!e.failed());
    test::equal<uintptr_t>((uintptr_t)h % 64, 0);
    test::equal_c_text(h, "aligned");
    heap.free(h, 100000, 64);
}

[[test]] void an_alignment_must_be_a_power_of_two() {
    if (!test::debug_checks()) {
        test::skip("built without asserts");
    }

    test::expect_abort();
    void *p, mem::Error e = mem::heap.allocate(16, 3);
    (void)p;
    (void)e;
}
```

**`tests/std/source/arena_only.cove`.** `al.allocate(16)` becomes `al.allocate(16, 16)` and `al.free(p)` becomes `al.free(p, 16, 16)`.

**`tests/std/source/mem/arena_test.cove`.** Each allocator call gains its alignment, 16, and `free` the block's size: `al.allocate(10, 16)`, `al.resize(x, 10, 100, 16)`, `al.allocate(8, 16)`, `al.resize(y, 100, 200, 16)`, `al.free(moved, 200, 16)`, `sa.allocate(GUARD_SIZE, 16)`, `sa.allocate(1, 16)`, `sa.resize(all, GUARD_SIZE, GUARD_SIZE + 1, 16)`. Before `arena_alone_gives_its_allocator` (line 144) add:

```cove
[[test]] void the_allocator_aligns_as_asked() {
    Arena a = fresh();
    (void)a.alloc(8);
    Allocator al = a.allocator();
    char *base = a.mark();
    char *bytes, Error e = al.allocate(3, 1);
    test::succeeded(e);
    test::check(bytes == base);
    void *line;
    line, e = al.allocate(64, 64);
    test::succeeded(e);
    test::equal<uintptr_t>((uintptr_t)line % 64, 0);
    void *moved;
    moved, e = al.resize(bytes, 3, 100, 64);
    test::succeeded(e);
    test::equal<uintptr_t>((uintptr_t)moved % 64, 0);
    a.release();
}

[[test]] void free_takes_back_only_the_topmost_block() {
    Arena a = fresh();
    Allocator al = a.allocator();
    char *x, Error e = al.allocate(10, 16);
    test::succeeded(e);
    char *y;
    y, e = al.allocate(10, 16);
    test::succeeded(e);
    char *top = a.mark();
    al.free(x, 10, 16);
    test::check(a.mark() == top);
    al.free(y, 10, 16);
    test::check(a.mark() == y);
    al.free(nullptr, 0, 1);
    test::check(a.mark() == y);
    a.release();
}

[[test]] void an_alignment_past_the_end_reports_out_of_memory() {
    Arena a = fresh();
    Allocator al = a.allocator();
    void *most, Error e = al.allocate(GUARD_SIZE - 8, 8);
    test::check(most != nullptr && !e.failed());
    void *more;
    more, e = al.allocate(1, GUARD_SIZE);
    test::check(more == nullptr);
    test::check(e.is(OUT_OF_MEMORY, STD));
    a.release();
}
```

**`tests/std/source/vec_test.cove`.**

- `Counter` (line 30) gains `size_t align;    // the alignment the last call passed` after `size`. Its doc comment (lines 26-29) says `size` is "the size allocate was last asked for, resize last gave or free last received".
- `counted_allocate(void *context, size_t size, size_t align)`, `counted_resize(void *context, void *p, size_t old_size, size_t new_size, size_t align)` and `counted_free(void *context, void *p, size_t size, size_t align)` each store `counter.align = align;` right after `Counter *counter = context;`; `counted_free` also stores `counter.size = size;` before it.
- The `vec::grow` calls gain a last argument: `alignof(int)` after `sizeof(int)` (lines 471, 481, 496), and `1` after the `1` at line 476. `counted.free(block)` (line 501) becomes `counted.free(block, 2 * sizeof(int), alignof(int))`.
- Replace `an_allocators_alignment_is_allowed` (lines 457-464) with:

```cove
/** A vector of 8 floats, 32 bytes, aligned to 32 by clang and by gcc with AVX. */
typedef float float_x8 [[vector(8)]];

/** A cache line. */
struct Line {
    alignas(64) char bytes[64];
}

[[test]] void over_aligned_elements_get_aligned_blocks() {
    Vec<float_x8> lanes = {};
    SmallVec<Line, Cap1> lines = {};

    for (int i = 0; i < 100; i++) {
        test::succeeded(lanes.push((float_x8){ (float)i }));
        test::succeeded(lines.push((Line){ { (char)i } }));
        test::equal<uintptr_t>((uintptr_t)lanes.data() % alignof(float_x8), 0);
        test::equal<uintptr_t>((uintptr_t)lines.data() % 64, 0);
    }

    test::equal<float>((*lanes.at(99))[0], 99.0f);
    test::equal<int>(lines.at(99).bytes[0], 99);
    lanes.free();
    lines.free();
}

[[test]] void the_allocator_receives_the_alignment() {
    Counter counter = {};
    Allocator counted = { &counter, &counted_functions };
    Vec<Line> lines = Vec<Line>::make(&counted);
    test::succeeded(lines.reserve(1));
    test::equal<size_t>(counter.align, 64);
    counter.align = 0;
    test::succeeded(lines.reserve(2));
    test::equal<size_t>(counter.align, 64);
    counter.align = 0;
    lines.free();
    test::equal<size_t>(counter.size, 2 * sizeof(Line));
    test::equal<size_t>(counter.align, 64);
}
```

**`tests/std/source/pool_test.cove`.**

- Add `import std::libc::stdint;` after `import std::libc::io;` (line 12).
- `counted_allocate` (line 46) and `counted_resize` (line 59) gain `[[maybe_unused]] size_t align` as their last parameter, and `counted_free` (line 77) gains `[[maybe_unused]] size_t size, [[maybe_unused]] size_t align`.
- Before the doc comment of `struct Counter` (line 39) add `/** A cache line, aligned above malloc's alignment. */` and `struct Line { alignas(64) char bytes[64]; }`, laid out on five lines as `vec_test`'s `Line` is, and a blank line.
- Before `sizes` (line 530) add:

```cove
[[test]] void over_aligned_items_get_aligned_slots() {
    Pool<Line> q = {};

    for (int i = 0; i < 20; i++) {
        Handle<Line> h, Error e = q.add((Line){ { (char)i } });
        test::succeeded(e);
        test::equal<uintptr_t>((uintptr_t)q.at(h) % 64, 0);
    }

    q.free();
}
```

**`tests/std/source/string_test.cove`.**

- `Counter` (line 26) gains `size_t align;    // the alignment the last allocate or resize passed` after `held`.
- `counted_allocate` (line 35) and `counted_resize` (line 57) gain `size_t align` as their last parameter and store `counter.align = align;` after `counter.calls++;`; `counted_free` (line 72) gains `[[maybe_unused]] size_t size, [[maybe_unused]] size_t align`.
- In `in_a_block_the_allocator_is_called_once_per_growth`, after `test::equal<size_t>(counter.asked, 31);` (line 347) add `test::equal<size_t>(counter.align, 1);`.

---

## Notes

[^today]: `Vec::reserve` and `SmallVec::reserve` start with `static_assert(alignof(T) <= alignof(max_align_t), …)` (`plans/implemented/std-vec.md`, "Elements aligned above `max_align_t` are a compile-time error"), and `tests/project/test_std_vec.sh` and `test_std_pool.sh` check that an `alignas(32)` element fails there. So an over-aligned `Vec` is a C compile error today, not undefined behaviour. Measured with gcc 13.3 and clang 18 on x86-64: `alignof` of `float` × 8 (32 bytes) is 16 with gcc, 32 with gcc `-mavx` and with clang at any flags; of `double` × 8 (64 bytes) it is 16 with gcc, 64 with gcc `-mavx512f` and with clang; an `alignas(64)` struct is 64 everywhere. With clang, `Vec<float [[vector(8)]]>` does not compile today.

[^prototype]: The prototype was a copy of `lib/` with the four library changes of steps 1-4 exactly as written here, and a copy of `tests/std` with Addendum: Test Changes, run through the main tree's `build/debug_checked/cove` (built from `main` at c65c208) with `COVE_HOME` set. `cove test` with `-Werror` and the strict C flags of `tests/run.sh` printed 96 passed in debug, 92 passed and 4 skipped in `--release`, and 96 passed in `--release --cflag -UNDEBUG`; `--cc clang-18` printed 96 passed. The three mutations of Verification each failed the tests named there. `tests/diagnostics/std_vec_must_use` with the seventh argument printed its expected warning lines, and `test_std_vec.sh` and `test_std_pool.sh` without their alignment blocks passed. The line counts are from `diff -ru` of `lib/` against `main`: 56 code lines added and 30 removed, 66 lines added and 38 removed in all.

[^bytes]: Zig passes the alignment as its base-2 logarithm in a `u8`, and Rust packs size and alignment into a `Layout`. A logarithm would make every caller and `mem::heap` convert (`1 << log2`, or `__builtin_ctz(alignof(T))`), while C's `alignof` and `aligned_alloc` both speak bytes; both forms take one register. A `Layout` struct is two words either way and would change every call site's shape for nothing C lacks.

[^free-args]: `resize` cannot work without the alignment. For `free`, the size and the alignment cost two values moved into registers on a path called once per container lifetime. An allocator with size classes finds a block's class from the size instead of a header before each block, an allocator that keeps pools per alignment finds the pool, and one that serves over-aligned blocks from a different source frees them there, as the Windows CRT's `_aligned_malloc` needs `_aligned_free`. Rust's `dealloc(ptr, layout)` and Zig's `free(slice)` with its alignment pass both for these reasons. Every caller in std knows both values: the containers hold `_cap`, `String` holds `_cap`, and the alignment is a constant at each call.

[^aligned-alloc]: `aligned_alloc` is ISO C (since C11), declared by `stdlib.h` under `-std=c2x`, so `std::libc::stdlib`, which `mem.cove` already imports, provides it; `posix_memalign` would need `_POSIX_C_SOURCE`, which `-std=c2x` hides, as it hides `MAP_ANONYMOUS`. C17 (DR 460) and C23 dropped C11's rule that the size be a multiple of the alignment, and glibc never enforced it. glibc frees `aligned_alloc`'s blocks with plain `free`. For an alignment that is not a power of two, glibc 2.38 and later return null; the debug `assert` catches it first.

[^heap-cost]: Containers call the allocator through `const Allocator *` loaded at run time (`self._alloc ?? &mem::heap`), so the C compiler cannot see which functions it calls, and `align`'s constant value does not reach `heap_allocate`: the test runs on each allocation. gcc 13 and clang 18 at `-O2` compile `heap_allocate` to `cmpq $16, %rdx`, one branch and a tail jump to `malloc` or `aligned_alloc` (checked on the prototype's generated C). One compare and a predicted branch cost about a cycle, beside a `malloc` call of tens of nanoseconds, so the common path is the same in every measurable sense; it is not literally zero instructions. Literally zero would need a second entry point (`allocate` and `allocate_aligned`) chosen by the caller, which doubles the interface and the work of every custom allocator.

[^seventh]: The x86-64 System V convention passes six integer arguments in registers; AArch64 passes eight, so there `grow` costs nothing more. On x86-64 the prototype's `fill` loop at `-O2` differed from today's only on its growth branch (a `subq $8, %rsp`, a `pushq $4`, two `popq`). Keeping `grow` at six parameters would mean packing two arguments into one, or a generic `grow`, which gives up the single shared copy.

[^arena-skip]: The old code subtracted `skip` from the room and relied on `_end` being page-aligned, so that `skip <= room` for any alignment up to the page size. With a caller's alignment above the page size, such as `GUARD_SIZE`, `skip` can exceed the room; the subtraction would wrap, the size check would pass, and `alloc_aligned` would move the top past the end, which a debug build's `assert` in `alloc` catches and a release build does not. The extra compare is on the allocator path, which already checks capacity.

[^arena-free]: The size makes this a compare and a store: without it, the arena could not tell where a block ends. It is the one use of the size inside std, six more code lines than today's empty `arena_free`, and `arena_test::free_takes_back_only_the_topmost_block` pins it. A debug build's `_last` may still name the freed block after `free`, which is then the top; the next allocation sets `_last` again, and `grow_top` on that address is harmless, since it is the top.

---

## Implementation Notes

- **Two more checks than Addendum: Test Changes lists (audit round 1).** The Addendum checked the size `free` receives only for `Vec`, so `String::free`'s `self._cap + 1` and `SmallVec::free`'s `self._cap * sizeof(T)` could be wrong with every test passing (the reviewer's mutations, `_cap` and `0`, both passed 96/96). The invariant: `free` receives the block's size as allocated or last resized. `arena_free`'s topmost test reads it, as would any allocator with size classes. `string_test.cove`'s `Counter` gains `freed`, which `counted_free` records (its `size` is no longer `[[maybe_unused]]`), and `in_a_block_the_allocator_is_called_once_per_growth` checks that `free` receives 136, the capacity 135 plus the terminator. `vec_test::the_allocator_receives_the_alignment` also frees a `SmallVec<Line, Cap1>` reserved to 3 and checks size `3 * sizeof(Line)` and alignment 64. Both mutations now fail those checks. The test count stays 96, since no test was added. The library is unchanged.
- **Two arena tests set the top deliberately (audit round 3, applied by the user's decision).** As the Addendum wrote them, two arena tests pinned nothing. In `the_allocator_aligns_as_asked`, `allocate(64, 64)` left the top at a multiple of 64, so `resize(bytes, 3, 100, 64)` landed 64-aligned whatever alignment `arena_resize` passed on; `arena_resize` passing `alignof(max_align_t)` passed 96/96. `an_alignment_past_the_end_reports_out_of_memory` caught a missing `skip > room` check only when `mmap`'s address was not 1 MiB-aligned. The invariant: the moving path of `arena_resize` aligns its new block as asked, and `arena_allocate` returns null whenever the skip passes the arena's end. Both are read by the allocator's callers. The first test now calls `(void)a.alloc(8);` before the resize, so the top is not a multiple of 64. The second asks for `2 * (end & -end)`, twice the lowest set bit of the arena's end. Its skip is then 8 more than that bit, past the 8 bytes left, on any mapping. Each mutation now fails its test, the `skip > room` one in debug and in `--release`. The library is unchanged.
