---
depends-on: [std-error, std-mem, generic-results, const-self]
---

# std::vec — Implementation Plan

## Overview

The standard library gets its first containers, in one module, `std::vec` ([lib/std/vec.cove](lib/std/vec.cove), new):

- **`Vec<T>`**, a growable array: a pointer to the elements, a length, a capacity and a `const Allocator *`, 32 bytes on 64-bit targets, all private and read through methods (`len()`, `data()`, `capacity()`).
- **`SmallVec<T, C>`**, a *small vector*: it keeps up to `sizeof(C)` elements inside the struct and moves them to a block from its allocator only when more come. `C` is a *capacity type*, a struct whose size is the inline capacity. std predefines `Cap4`, `Cap8`, `Cap16` and `Cap32`, so `SmallVec<int, Cap8>` holds 8 `int`s inline.
- **`grow()`**, the one growth path both containers share. It is an ordinary exported function, kept out of line, that takes and returns values: the vector's address never reaches it, so in a push loop the C compiler keeps the vector's fields in registers.

The work also adds one run test, the page `docs/std/vec.md` with its index line, and short additions to the tour, the rationale, From C to Cove, the README, CLAUDE.md, NOTES.md and ROADMAP.md. Neither the compiler nor the spec changes. The design was checked with a prototype of the module on prototypes of `std::error`, `std::mem` and `std::mem::arena`, built with the compiler from `main` at 8e643f7 (after the generics cleanup), without `const` methods and without `pop`, which need the plans this one depends on.[^prototype]

**Budget: 0 lines of `src/`.** `lib/std/vec.cove`: at most 155 lines of code (lines that are neither blank nor comments, braces included) and 250 lines in all. The draft this plan was written from has 145 code lines and 237 in all. The test is about 140 lines, the docs about 200.

---

## Decisions Made by the User

Made on 2026-11-22; not open, except what is marked as a plan choice (relabelled 2026-11-22).

1. Scope: `Vec<T>` and a small vector with inline capacity, sharing growth code where they can. Pools and handles are a separate plan (`std-pool`).
2. A container holds a `const Allocator *` (8 bytes) and calls it only when it grows; `v.push(x)` stays short.
3. Element access (`at(i)`) is checked by a debug `assert` only, with nothing in a release build; direct access to the elements stays available.
4. Integer generic parameters stay deferred. Plan choice, not the user's and open to change, the capacity types: the small vector carries its capacity in a type argument read with `sizeof`: `struct Cap8 { char n[8]; }` and `SmallVec<T, C>` with `T _small[sizeof(C)]`. std predefines a few capacity types.
5. A failed allocation returns an `Error` (`OUT_OF_MEMORY`) that the caller must use; nothing aborts.
6. Constants and enumerators are uppercase, types CamelCase, functions snake_case.
7. The container rule of the option the user picked: the growth path is separate and `self` does not escape.
8. A null allocator pointer means `mem::heap`, so a zero-initialized container is empty and allocates from the heap. This is the rule for all of std: `String` and the pools follow it in their own plans.
9. Methods, not public fields: every field is private (`_data`, `_len`, `_cap`, `_alloc`, as in `String`), and the containers are read through `len()`, `data()` and `capacity()`, as `String` and `Str` are read through `len()`. Methods that only read are `const`.
10. Every std module whose API returns an `Error` passes it on: `std::vec` writes `export import std::error { Error };`, as `std::io` does, so `vec::Error` works and `e.failed()` needs no other import.

Plan choices, not the user's and open to change (relabelled 2026-11-22): exact `reserve`, `SmallVec`'s 32-bit length, and the capacity types of decision 4.

---

## Architecture Decisions

### Follow `std::string`'s shape

`lib/std/vec.cove` is built as [lib/std/string.cove](lib/std/string.cove) is: a header comment, the listed re-export `export import std::libc::stddef { size_t };` ([lib/std/string.cove:4](lib/std/string.cove#L4)), an anonymous enum with a fixed underlying type for its constant ([lib/std/string.cove:15](lib/std/string.cove#L15)), private fields that start with `_`, a `free()` that leaves the container empty and reusable so a second call does nothing ([lib/std/string.cove:219](lib/std/string.cove#L219)), and a growth policy of exact `reserve` and doubling on append ([lib/std/string.cove:143](lib/std/string.cove#L143), [lib/std/string.cove:194](lib/std/string.cove#L194)). C headers come through `std::libc::<topic>` modules, never `import c`.

`std::vec` passes on `std::error`'s `Error` with `export import std::error { Error };` (user decision 10). That line binds `Error` and the module name `error` in the file, so bodies write `error::OUT_OF_MEMORY` and `error::STD`: listing the codes in that line would pass them on too, and a file imports a module only once (spec 2.2). `import std::mem { Allocator };` does not list `Error`, although `std::mem` passes it on too, since a name bound by two imports of one file is an error even when both name the same declaration.

The containers follow `String`'s style too (user decision 9): private fields that start with `_`, read through `len()`, `data()` and `capacity()` (`String::len()`, [lib/std/string.cove:128](lib/std/string.cove#L128)). The docs page copies [docs/std/string.md](docs/std/string.md), and the test copies [tests/run/std_string/main.cove](tests/run/std_string/main.cove).

### One growth path, `grow()`, that takes and returns values

```cove
[[gnu::noinline]] (void *, Error) grow(const Allocator *alloc, void *data, size_t len, size_t cap, size_t need, size_t size);
```

`grow` returns a block of `need` elements of `size` bytes from `alloc`. With `cap` 0, `data` is not the allocator's (null, or a small vector's inline elements): `grow` allocates a new block and copies `data`'s `len` elements into it. Otherwise `data` is the allocator's block of `cap` elements and `grow` resizes it, with `realloc`'s meaning. On failure it returns null and the allocator's `Error`, and `data` is unchanged. Both containers call it from `reserve`, and `push` calls `reserve` only when full.

| Caller | `data` | `len` | `cap` | What `grow` does |
| --- | --- | --- | --- | --- |
| an empty `Vec` | null | 0 | 0 | allocates; copies nothing |
| a full `Vec` | its block | `len` | `len` | resizes the block |
| a full `SmallVec`, inline | its inline array | `sizeof(C)` | 0 (its `_cap` field) | allocates and copies the inline elements |
| a full `SmallVec`, on the heap | its block | `len` | `len` | resizes the block |

Four rules make it what the measured rule needs:[^measured]

- **It is an exported, non-generic function in `std::vec`'s C file**, so there is one copy in the program, and a generic body may call it: a generic body may not call a `static` function of its module (spec 8.1).
- **It takes values and returns values.** `reserve` passes the fields and stores the result, so `self` never leaves the inlined `push`.
- **`[[gnu::noinline]]`** keeps it out of line under link-time optimization too (`plans/release-lto.md`); without LTO it is in another translation unit anyway.
- **It returns two values**, a pointer and an 8-byte `Error`, which come back in two registers on x86-64. The new capacity is `need`, which the caller already has.

### The growth policy: `reserve(n)` allocates exactly `n`; `push` doubles the length

`reserve(n)` makes room for `n` elements in all and allocates exactly `n` when it must grow, as `String::reserve` allocates exactly what it is asked for. `push` on a full container calls `reserve` with twice the length, at least `MIN_CAPACITY` (4). A full container's length equals its capacity, and a full inline `SmallVec`'s length is `sizeof(C)`, so one expression serves both.

| Container before `push` | `reserve` asks for | Capacity after |
| --- | --- | --- |
| empty `Vec` (capacity 0) | 4 | 4 |
| `Vec` with 4 of 4 | 8 | 8 |
| `Vec` after `reserve(1)`, 1 of 1 | 4 | 4 |
| `SmallVec<int, Cap8>`, 8 inline | 16 | 16, on the heap |
| `SmallVec<int, Cap4>`, 4 inline | 8 | 8, on the heap |

### A null allocator means `mem::heap`, so a zero-initialized container works (user decision 8)

`Vec<int> v = {};` is an empty vector that allocates from `mem::heap`, as `String s = {};` is an empty string. `grow` and `free` read the allocator as `alloc ?? &mem::heap`. That test runs only on the growth and free paths, never in `push`'s fast path. `Vec<T>::make(alloc)` and `SmallVec<T, C>::make(alloc)` give an empty container with another allocator, such as an arena's.

### `Vec<T>`: private fields, read through methods

```cove
struct Vec<T> {
    T *_data;                   // the elements; null until the first growth
    size_t _len;                // the elements in use
    size_t _cap;                // the elements _data holds
    const Allocator *_alloc;    // where _data comes from; null for mem::heap
}
```

`v.len()`, `v.data()` and `v.capacity()` read the fields (user decision 9). `v.data()[i]` is the direct access of user decision 3, unchecked; a loop that hoists `int *items = v.data();` reads with no call even at `-O0`.

### `SmallVec<T, C>`: a union of the inline array and the block, with 32-bit counts

```cove
struct SmallVec<T, C> {
    const Allocator *_alloc;    // where the block comes from; null for mem::heap
    uint32_t _len;              // the elements in use
    uint32_t _cap;              // 0 while the elements are inline, else the elements _heap holds
    union {
        T _small[sizeof(C)];    // the inline elements, while _cap is 0
        T *_heap;               // the allocator's block, once _cap is not 0
    };
}
```

`_cap` 0 marks the inline state, so a zero-initialized `SmallVec` is empty and inline. The anonymous union lets the block pointer share the inline array's bytes; spec 8.2 allows an anonymous member in a generic struct. `_len` and `_cap` are 32-bit, so the header is 16 bytes and a `SmallVec<int, Cap8>` is 48 bytes on 64-bit targets.[^small-layout] `reserve` refuses more than `UINT32_MAX` elements with `OUT_OF_MEMORY`, so the counts never wrap.

`data()` returns `_cap != 0 ? _heap : _small`, and `len()` returns `_len` as a `size_t`, as `Vec`'s does. Elements are read through `s.data()[i]` or `*s.at(i)`.

### Capacity types: `Cap4`, `Cap8`, `Cap16` and `Cap32`

Each is `struct CapN { char n[N]; }`, whose size is exactly `N` since `char` has alignment 1. Any type works as `C`, and the docs show a user's own `struct Cap12 { char n[12]; }`. Four powers of two cover the common cases: 8 suits the measured adjacency lists, 4 helps less, and 16 and 32 suit short lists of small elements.[^cap-set]

### Methods that only read are `const`

With `const-self`, `len()` and `capacity()` on both containers, and `Vec`'s `data()` and `at(i)`, are `const` methods. `Vec`'s `data()` and `at(i)` can return `T *` from a `const` receiver because `_data` is a pointer field, as in C's shallow `const`, so one method each serves `const` and non-`const` receivers. `SmallVec`'s `data()` and `at(i)` stay non-`const`: through a `const` receiver, `_small` is a `const T` array, and returning it as `T *` needs a cast that `-Wcast-qual` reports.[^small-const]

### `pop` returns the element and whether there was one

`(T, bool) pop()` returns the last element and `true`, or a zero-initialized `T` and `false` when the container is empty, following the convention of values first (`plans/std-error.md`). It needs `plans/generic-results.md`, whose own test has the same method. The result is must-use; `(void)v.pop();` drops it, and `clear()` empties the container.

### Elements aligned above `max_align_t` are a compile-time error

Allocator blocks are aligned to `alignof(max_align_t)` (`plans/std-mem.md`). Each `reserve` starts with `static_assert(alignof(T) <= alignof(max_align_t), "…")`, so `Vec<Wide>` with `alignas(32)` fails to compile at that line in the copy, and costs nothing otherwise.[^static-assert]

---

## Public API

### `std::vec` (`lib/std/vec.cove`)

```cove
export import std::libc::stddef { size_t };
export import std::error { Error };

enum : size_t { MIN_CAPACITY = 4, };

struct Cap4 { char n[4]; }
struct Cap8 { char n[8]; }
struct Cap16 { char n[16]; }
struct Cap32 { char n[32]; }

[[gnu::noinline]] (void *, Error) grow(const Allocator *alloc, void *data, size_t len, size_t cap, size_t need, size_t size);

struct Vec<T> { T *_data; size_t _len; size_t _cap; const Allocator *_alloc; }

impl<T> Vec<T> {
    static Self make(const Allocator *alloc);
    size_t len() const;
    size_t capacity() const;
    T *data() const;
    T *at(size_t i) const;
    Error reserve(size_t n);
    Error push(T x);
    (T, bool) pop();
    void clear();
    void free();
}

struct SmallVec<T, C> { const Allocator *_alloc; uint32_t _len; uint32_t _cap; union { T _small[sizeof(C)]; T *_heap; }; }

impl<T, C> SmallVec<T, C> {
    static Self make(const Allocator *alloc);
    size_t len() const;
    size_t capacity() const;
    T *data();
    T *at(size_t i);
    Error reserve(size_t n);
    Error push(T x);
    (T, bool) pop();
    void clear();
    void free();
}
```

### What each function does and costs

Costs are for `gcc -O2`. The generic functions are `static` copies in each module that uses them (spec 8.5), so the C compiler inlines them without `inline`.

| Function | Does | Cost |
| --- | --- | --- |
| `grow(alloc, data, len, cap, need, size)` | a block of `need` elements: a new one with `len` elements copied when `cap` is 0, else `data` resized; null and the `Error` on failure | a call, never inlined; a compare, then the allocator's `allocate` and a `memcpy`, or its `resize` |
| `make(alloc)` | an empty container that allocates from `alloc` | a copy; a few stores |
| `v.len()` | the elements in use | inlined; a load |
| `v.capacity()` | the elements it holds before it must grow | inlined; a load; for `SmallVec`, a load and a conditional move |
| `v.at(i)` | the address of element `i`; debug `assert(i < len)` | inlined; an add; debug builds add a compare |
| `v.data()` | the elements; for `Vec`, null before the first growth | inlined; a load; for `SmallVec`, a load and a conditional move |
| `v.reserve(n)` | room for `n` in all, exactly `n` when it grows; an `Error` and no change on failure | inlined; a compare when it fits, else `grow` |
| `v.push(x)` | appends `x`; when full, `reserve(max(2 * len, MIN_CAPACITY))`; an `Error` and no change on failure | inlined; `Vec`: a compare, a store and an increment, with the fields in registers in a loop; `SmallVec`: two loads, a compare, a store and an increment |
| `v.pop()` | the last element and `true`, or a zero `T` and `false` | inlined; a compare, a decrement and a load |
| `v.clear()` | length 0, capacity kept | inlined; a store |
| `v.free()` | gives the block back, leaves the container empty and reusable | the allocator's `free` when it holds a block, then two or three stores |

A program that contains `std::vec` holds its C file, with `grow` alone.

---

## Internal Structure

### `lib/std/vec.cove`, in order

1. Header comment, three lines: `// std::vec: Vec<T>, a growable array, and SmallVec<T, C>, which keeps up to sizeof(C) elements inline before it`, `// moves them to an allocator's block; see the standard library reference, docs/std/vec.md in the Cove repository.` and `// Both grow through grow(), which takes and returns values, so a vector's fields stay in registers in a push loop.`
2. Imports: `export import std::libc::stddef { size_t };`, `export import std::error { Error };` (with the comment `// Importers get vec::Error, the result of every growth, with its methods.`), `import std::mem { Allocator };` (which also binds `mem::heap`), `import std::libc::assert;`, `import std::libc::stdint;` (for `PTRDIFF_MAX` and `UINT32_MAX`), `import std::libc::string;` (for `memcpy`).
3. The constant's enum, ending in `};` (spec 7.2): `MIN_CAPACITY = 4,` with the comment `// the capacity push gives an empty vector, skipping steps 1 and 2; Rust's Vec starts at 4 too`.
4. The four capacity types, under one `/** */` comment.
5. `grow`, `struct Vec<T>`, `impl<T> Vec<T>`, `struct SmallVec<T, C>`, `impl<T, C> SmallVec<T, C>`. Every declaration gets a `/** */` comment.

### `grow`

```cove
[[gnu::noinline]] (void *, Error) grow(const Allocator *alloc, void *data, size_t len, size_t cap, size_t need, size_t size) {
    if (need > PTRDIFF_MAX / size) {
        return nullptr, (Error){ error::OUT_OF_MEMORY, error::STD };
    }

    const Allocator *from = alloc ?? &mem::heap;

    if (cap != 0) {
        return from.resize(data, cap * size, need * size);
    }

    void *block, Error e = from.allocate(need * size);

    if (!e.failed() && len != 0) {
        memcpy(block, data, len * size);
    }

    return block, e;
}
```

The `PTRDIFF_MAX` test keeps every block below C's largest object size and makes `need * size` unable to overflow; `reserve(SIZE_MAX)` fails there without calling the allocator. `return from.resize(…);` returns the allocator's two results as they are (spec 6.4). `len != 0` keeps `memcpy` away from a null `data`.

### `Vec<T>`'s growth and removal

```cove
static Self make(const Allocator *alloc) { return (Self){ ._alloc = alloc }; }

Error reserve(size_t n) {
    static_assert(alignof(T) <= alignof(max_align_t), "an allocator's blocks are aligned to alignof(max_align_t)");

    if (n <= self._cap) {
        return (Error){};
    }

    void *data, Error e = grow(self._alloc, self._data, self._len, self._cap, n, sizeof(T));

    if (e.failed()) {
        return e;
    }

    self._data = data;
    self._cap = n;

    return (Error){};
}

Error push(T x) {
    if (self._len == self._cap) {
        Error e = self.reserve(2 * self._len > MIN_CAPACITY ? 2 * self._len : MIN_CAPACITY);

        if (e.failed()) {
            return e;
        }
    }

    self._data[self._len++] = x;

    return (Error){};
}

(T, bool) pop() {
    if (self._len == 0) {
        T none = {};

        return none, false;
    }

    self._len--;

    return self._data[self._len], true;
}

void free() {
    if (self._cap != 0) {
        (self._alloc ?? &mem::heap).free(self._data);
    }

    self._data = nullptr;
    self._len = 0;
    self._cap = 0;
}
```

`make` uses a designated initializer, so `-Wmissing-field-initializers` stays quiet. `free` keeps `_alloc`, so the vector is reusable with the same allocator. `len()`, `capacity()`, `data()`, `at(i)` (`assert(i < self._len);` then `return &self._data[i];`) and `clear()` are one statement each.

### `SmallVec<T, C>`'s growth

```cove
size_t capacity() const { return self._cap != 0 ? self._cap : sizeof(C); }

T *data() { return self._cap != 0 ? self._heap : self._small; }

Error reserve(size_t n) {
    static_assert(alignof(T) <= alignof(max_align_t), "an allocator's blocks are aligned to alignof(max_align_t)");

    if (n <= self.capacity()) {
        return (Error){};
    }

    if (n > UINT32_MAX) {
        return (Error){ error::OUT_OF_MEMORY, error::STD };
    }

    void *data, Error e = grow(self._alloc, self.data(), self._len, self._cap, n, sizeof(T));

    if (e.failed()) {
        return e;
    }

    self._heap = data;    // after grow copied the inline elements, which _heap overlaps
    self._cap = (uint32_t)n;

    return (Error){};
}

Error push(T x) {
    if (self._len == self.capacity()) {
        size_t doubled = 2 * (size_t)self._len;
        Error e = self.reserve(doubled > MIN_CAPACITY ? doubled : MIN_CAPACITY);

        if (e.failed()) {
            return e;
        }
    }

    self.data()[self._len++] = x;

    return (Error){};
}
```

The `(size_t)` cast makes the doubling 64-bit, so it cannot wrap at `uint32_t`. `make`, `at`, `pop`, `clear` and `free` are `Vec`'s with `self.data()` for `self._data`, and `len()` returns `self._len`; `free` frees `self._heap` when `_cap != 0` and sets `_len` and `_cap` to 0, which makes the container inline again.

---

## Ordered Implementation Steps

1. **Check the dependencies.** `test -f lib/std/error.cove && test -f lib/std/mem.cove && test -f lib/std/mem/arena.cove` must succeed; a scratch file with `struct P { int x; } impl P { int get() const { return self.x; } } int main() { const P p = { 1 }; return p.get() - 1; }` must build with `-Werror`; and one with `struct B<T> { T x; } impl<T> B<T> { (T, bool) get() { return self.x, true; } } int main() { B<int> b = { 3 }; int v, bool ok = b.get(); return v - 3 + !ok; }` must build. If any fails, stop: `std-error`, `std-mem`, `const-self` and `generic-results` must land first (frontmatter). Read `lib/std/mem.cove` for the final names of `Allocator`'s methods and `mem::heap`.
2. **Create `lib/std/vec.cove`** per Public API and Internal Structure. Check: `build/debug_checked/cove run` of a scratch file that pushes 100 `int`s into `Vec<int> v = {};`, prints `v.len()` and `v.capacity()` and frees it prints `100 128`, with the strict flags of `tests/run.sh` and `-Werror`.
3. **Check the fast path.** `cove emit` the scratch file of Verification's assembly check, compile its `main.c` with `gcc -std=c2x -O2 -DNDEBUG -S`, and read it as Verification says. If it calls `push` or `reserve`, stop and report.
4. **Create `tests/run/std_vec/main.cove` and `expected.txt`** covering Expected Behaviour, printing with `io::printf`. Check: `make test` passes `run/std_vec`.
5. **Create `docs/std/vec.md`** and edit [docs/std/README.md](docs/std/README.md) (Documentation Impact). Check: `make test` compiles `neighbours.cove` from the page.
6. **Update the tour, rationale, From C to Cove, README, CLAUDE.md, NOTES.md and ROADMAP.md** (Documentation Impact). Check: `make test` passes; `grep -ln 'std::vec' README.md docs/tour.md docs/rationale.md docs/from-c.md CLAUDE.md NOTES.md ROADMAP.md docs/std/README.md` lists all eight files.
7. **Count the budget.** `grep -cvE '^\s*$|^\s*//|^\s*/?\*' lib/std/vec.cove` is at most 155 and `wc -l < lib/std/vec.cove` at most 250. `git diff --stat main -- src docs/spec.md` is empty.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Create | `lib/std/vec.cove` |
| Create | `tests/run/std_vec/main.cove` |
| Create | `tests/run/std_vec/expected.txt` |
| Create | `docs/std/vec.md` |
| Modify | `docs/std/README.md` |
| Modify | `docs/tour.md` |
| Modify | `docs/rationale.md` |
| Modify | `docs/from-c.md` |
| Modify | `README.md` |
| Modify | `CLAUDE.md` |
| Modify | `NOTES.md` |
| Modify | `ROADMAP.md` |

---

## Expected Behaviour

All cases are unit-testable in `tests/run/std_vec/`, whose generated C compiles with `-pedantic-errors -Werror` and the other strict flags. The test imports `std::io`, `std::error { Error, OUT_OF_MEMORY, STD }` (the only list that names `Error`), `std::mem { Allocator }`, `std::mem::arena { Arena, GUARD_SIZE }`, `std::vec { Vec, SmallVec, Cap4, Cap8 }` and `std::libc::stdint`, and declares `struct Point { int x; int y; }`. Every push the table does not mark as failing is written `if (v.push(x).failed()) { return 1; }`. `e` is declared by the first row that needs it, as `vec::Error`, the re-export, and assigned `Error` values by later ones, so the test compiles only if the two name one type; a destructuring declares `int last, bool found` once and assigns them later (`last, found = v.pop();`). The rows run in order.

**`Vec` on the heap**, `Vec<int> v = {};`:

| Code | Prints |
| --- | --- |
| `v.len()`, `v.capacity()`, `v.data() == nullptr` | `0 0 1` |
| push `i * i` for `i` from 0 to 99; then `v.len()`, `v.capacity()`, `*v.at(9)`, `v.data()[99]` | `100 128 81 9801` (six blocks: 4, 8, 16, 32, 64, 128) |
| `int last, bool found = v.pop();` then `last`, `found`, `v.len()` | `9801 1 99` |
| `vec::Error e = v.reserve(1000);` then `e.failed()`, `v.capacity()`, `v.data()[98]` | `0 1000 9604` |
| `e = v.reserve(10);` then `e.failed()`, `v.capacity()` | `0 1000` |
| `e = v.reserve(SIZE_MAX);` then `e.is(OUT_OF_MEMORY, STD)`, `v.capacity()`, `v.len()` | `1 1000 99` |
| `const Vec<int> *view = &v;` then `view.at(0) == v.data()`, `view.len()`, `view.capacity()` | `1 99 1000` |
| `v.clear();` then `v.len()`, `v.capacity()` | `0 1000` |
| `last, found = v.pop();` then `last`, `found` | `0 0` |
| `v.free(); v.free();` then `v.len()`, `v.capacity()`, `v.data() == nullptr` | `0 0 1` |
| push 7; then `v.data()[0]`, `v.capacity()`; `v.free();` | `7 4` |

**`Vec` of structs**, `Vec<Point> points = {};`:

| Code | Prints |
| --- | --- |
| push `(Point){ 1, 2 }`; `points.at(0).y = 5;` then `points.data()[0].x`, `points.data()[0].y` | `1 5` |
| `Point p, bool got = points.pop();` then `p.y`, `got` | `5 1` |
| on the now empty vector, `p, got = points.pop();` then `p.x`, `p.y`, `got`; `points.free();` | `0 0 0` |

**`Vec` from an arena**, `Arena a, Error made = Arena::reserve(GUARD_SIZE);` (1 MiB), `Allocator al = a.allocator();`, `Vec<int> w = Vec<int>::make(&al);`:

| Code | Prints |
| --- | --- |
| push `(int)n` for `n` from 0 until a push fails, keeping that push's `Error`; then `n`, `error::message(e)`, `w.len()`, `w.data()[w.len() - 1]`, `w.capacity()` | `262144 out of memory 262144 262143 262144` |
| `w.free(); a.release();` | nothing |

The block grows in place at the arena's top until it fills the arena: 262144 `int`s are 1 MiB. The failed push leaves the vector as it was.

**`SmallVec` on the heap**, `SmallVec<int, Cap8> s = {};`:

| Code | Prints |
| --- | --- |
| `s.capacity()`, `sizeof(s) == sizeof(void *) + 2 * sizeof(uint32_t) + 8 * sizeof(int)` | `8 1` |
| push 0 to 7; then `s.len()`, `s.capacity()`, whether `s.data()` points inside `s` (`(char *)s.data() >= (char *)&s && (char *)s.data() < (char *)(&s + 1)`) | `8 8 1` |
| push 8; then `s.len()`, `s.capacity()`, whether `s.data()` points inside `s`, `*s.at(0)`, `*s.at(8)` | `9 16 0 0 8` |
| `last, found = s.pop();` then `last`, `found`, `s.len()` | `8 1 8` |
| `e = s.reserve((size_t)UINT32_MAX + 1);` then `e.is(OUT_OF_MEMORY, STD)`, `s.capacity()` | `1 16` |
| `s.clear();` then `s.len()`, `s.capacity()` | `0 16` |
| `s.free(); s.free();` then `s.len()`, `s.capacity()` | `0 8` |

**`SmallVec` from an arena**, a second `Arena b` of `GUARD_SIZE`, `Allocator bl = b.allocator();`, `SmallVec<int, Cap4> t = SmallVec<int, Cap4>::make(&bl);`, `char *before = b.mark();`:

| Code | Prints |
| --- | --- |
| push 0 to 3; then `b.mark() == before`, `t.capacity()` | `1 4` |
| push 4; then `b.mark() != before`, `t.capacity()`, `*t.at(4)`, `(char *)t.data() >= before`, and through `const SmallVec<int, Cap4> *ct = &t;` `ct.capacity()` | `1 8 4 1 8` |
| `e = t.reserve(GUARD_SIZE);` (4 MiB of `int`s) then `e.is(OUT_OF_MEMORY, STD)`, `t.len()`, `t.capacity()`, `*t.at(4)` | `1 5 8 4` |
| `b.release();` | nothing |

The `const Vec<int> *view` and `const SmallVec<int, Cap4> *ct` rows need `const-self`, and every `pop` row needs `generic-results`.

The debug check of `at` cannot run in `tests/run/`, which expects exit status 0. It is checked by hand (Verification): a `Vec<int>` with 1 element after `reserve(8)`, then `io::printf("%d\n", *v.at(1));`, exits 134 from the failed `assert` in a debug build, and exits 0 with `--cflag -DNDEBUG`.

---

## Verification

- `make` then `make test`: all tests pass, including `run/std_vec` and the whole-file block of `docs/std/vec.md`.
- `tests/run/std_vec/main.cove` gives the same output with `--cflag -DNDEBUG --cflag -O2`, with `--cc clang-18 --cflag -O2`, and with `--cc clang-18 --cflag -fsanitize=address,undefined --cflag -fno-sanitize-recover=all` (no report). The prototype passed all three.
- The `at` misuse program of Expected Behaviour exits as stated.
- **Assembly check** (changed 2026-11-22, since with one `push` site it could not fail): `cove emit` a file with three functions, two that `push` in a loop on a vector of their own and one that calls `reserve` before such a loop, once with `Vec<uint32_t>` and once with `SmallVec<uint32_t, Cap8>`. Compile its C with `gcc -std=c2x -O2 -DNDEBUG -S` and with `clang-18 -std=c2x -O2 -DNDEBUG -S`. Neither may call a copy of `push` or `reserve`, so `self` does not escape into them. `inline` is a hint, so this checks these compilers on this program and promises nothing for others.[^measured]
- Budget: step 7.

---

## Documentation Impact

CLAUDE.md requires, for a new std module: its own `docs/std/` page and an index line, the README feature list, and the tour, rationale and From C to Cove where they cover it. The spec does not change. Each edit below is found by its words, since `std-error` and `std-mem` edit the same lists first.

- **`docs/std/vec.md` (new)**, laid out as [docs/std/string.md](docs/std/string.md): the back link `[The standard library](README.md)`; an intro paragraph (`Vec<T>` is a growable array and `SmallVec<T, C>` keeps up to `sizeof(C)` elements inline before it moves them to a block; both keep a `const Allocator *` from [std::mem](mem.md) and call it only to grow; a zero-initialized one is empty and allocates from `mem::heap`; growth returns an `Error` from [std::error](error.md) that the caller must use; `import std::vec;` gives the names as `vec::name` and passes on `size_t` and `Error`, so `vec::Error` and `e.failed()` need no other import); this whole-file example, which prints the seven lines `0: 1 2`, `1: 2`, `2: 0 1 3 4 5 (spilled to the heap)`, `3: 0`, `4:`, `5:` and `sinks, last first: 5 4`:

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

  Then tables: names (`Vec<T>`, `SmallVec<T, C>`, `Cap4` to `Cap32`, `MIN_CAPACITY`, `size_t` and `Error` passed on), `grow`, and the methods of each container with the Cost column of Public API and a Result column (`make`, `len`, `capacity`, `data`, `at`, `reserve`, `push`, `pop` must use). Then the growth table of the decision "The growth policy". Then bullets:
  - A failed `reserve` or `push` returns `OUT_OF_MEMORY` (or the allocator's `Error`) and leaves the container as it was; `reserve` also fails above `PTRDIFF_MAX` bytes, and a `SmallVec`'s above `UINT32_MAX` elements.
  - `at(i)` checks `i < len()` with `assert` in debug builds only; `-DNDEBUG` removes it. `v.data()[i]` checks nothing.
  - A container has one owner. Copying the struct copies the block pointer, so only one copy may grow or be freed. `free()` leaves it empty and reusable, and a second `free()` does nothing.
  - `data()` and `at(i)` are valid until the container grows, is freed or, for an inline `SmallVec`, is moved, since its elements are inside the struct.
  - The allocator must outlive the container. From an arena, a vector that is the arena's latest allocation grows in place; any allocation after it makes the next growth copy, and the old block stays until the arena is reset or released. `free()` gives nothing back to an arena.
  - A capacity type is any type whose size is the count: `Cap4` to `Cap32`, or your own `struct Cap12 { char n[12]; }`. Choose it from the data: inline capacity helps only when most lists fit (measured: 8 inline was 3.5 times faster than a heap vector per list for graph adjacency lists, 4 inline only 1.76 times).
  - An element type aligned above `alignof(max_align_t)` is a compile-time error at `reserve`, since allocator blocks have that alignment.
  - `len()`, `capacity()` and `Vec`'s `data()` and `at(i)` may be called on a `const` container; `SmallVec`'s `data()` and `at(i)` may not.
  - `std::vec` has no `import c` line.
- **[docs/std/README.md](docs/std/README.md)**: at the end of the Modules list, add `- [`std::vec`](vec.md), containers: the growable array `Vec<T>` and `SmallVec<T, C>` with inline capacity.` In the intro paragraph, delete the sentence `Containers wait for generics.` (lines 6–7).
- **[docs/tour.md](docs/tour.md)**: in section 7, after the `- **Memory:**` bullet that `std-mem` adds, add: "- **Containers:** `import std::vec;` gives `Vec<T>`, a growable array, and `SmallVec<T, C>`, which keeps `sizeof(C)` elements inline first (`SmallVec<int, vec::Cap8>`). `Vec<int> v = {};` is empty and allocates from the heap; `v.push(x)` returns an `Error` you must use, `v.len()` is the length and `v.data()[i]` an element. [The reference](std/vec.md) has the details." In section 10, the standard library line lists `std::vec` too.
- **[docs/rationale.md](docs/rationale.md), "The standard library"**: the first paragraph also lists `std::vec`, containers. Add to **Why**: "`std::vec`'s containers grow through one function that takes the vector's fields and returns the new block, rather than the vector's address, so in a push loop the C compiler keeps the fields in registers: in C, 400 million pushes took 0.98 s with a growth function that took the vector's address and 0.32 s with one that took values. `push` is a compare, a store and an increment. `SmallVec` keeps a few elements inside the struct, which built 2 million small adjacency lists 3.5 times faster, in 1.5 times less memory, than a heap vector per list. Its capacity is a type argument read with `sizeof`, until integer generic parameters exist." Add to **Not chosen**: "A growth method that takes the vector's address: the address escapes, and every push reloads and stores the fields." "One inline capacity for every small vector: with 4 inline the same lists built only 1.76 times faster than heap vectors, so the capacity is the caller's choice." "Integer generic parameters for `SmallVec<int, 8>`: deferred (spec 8); a capacity type gives one implementation for every capacity today." "Bounds checks on every element access: `at(i)` checks in debug builds only."
- **[docs/from-c.md](docs/from-c.md), C-patterns table**: after the row that `std-mem` adds for the arena (which follows `std-error`'s `-1` and `errno` row, after the `isdigit` row), add `| `int *items; size_t n, cap;` grown with `realloc` | `Vec<int>` with `push`, `import std::vec;` | [The standard library](rationale.md#the-standard-library) |`.
- **[README.md](README.md), line 70**: the standard library line lists `std::vec` too.
- **[CLAUDE.md](CLAUDE.md), "Decisions already made"**: after the Memory bullet that `std-mem` adds, add: "Containers (user decisions, 2026-11-22): `std::vec` (`lib/std/vec.cove`) holds `Vec<T>` and `SmallVec<T, C>`, with private fields read through `len()`, `data()` and `capacity()` (`const` where they only read, except `SmallVec`'s `data()`); `SmallVec` keeps `sizeof(C)` elements inline in a union with its block pointer, `_cap` 0 meaning inline, with 32-bit `_len` and `_cap`; the capacity type `C` stands in for integer generic parameters, and std has `Cap4`, `Cap8`, `Cap16` and `Cap32`; each container keeps a `const Allocator *`, null meaning `mem::heap` (the rule for all of std), so a zero-initialized one is empty, and calls it only through `grow()`, one exported `[[gnu::noinline]]` function that takes and returns values so `push` keeps the fields in registers; `reserve(n)` is exact and `push` doubles the length, at least `MIN_CAPACITY` (4); failures return `OUT_OF_MEMORY`, leaving the container unchanged, and `std::vec` passes on `Error`; `at(i)` checks only with a debug `assert`; `pop` returns `(T, bool)`. Pools and handles are a later plan (`std-pool`)." (Relabelled 2026-11-22: exact `reserve`, the 32-bit length and the capacity types are plan choices, and the bullet's allocator and register clauses are corrected; see Implementation Notes.)
- **[NOTES.md](NOTES.md)**: in the status paragraph (line 7), after the `std::mem` sentence that `std-mem` adds, add "`std::vec` has the containers `Vec<T>` and `SmallVec<T, C>`." Add a row to the plan table for this plan when it is merged.
- **[ROADMAP.md](ROADMAP.md)**: the "Today std holds" line (line 5) lists `std::vec`. The tier 1 row `std::vec`, `std::map`, `std::set` (line 37) ends its Contents cell with "`std::vec` (`Vec<T>`, `SmallVec<T, C>`) is planned in `plans/std-vec.md`."

No existing page refers to a renamed or removed name.

---

## Potential Challenges

- **An anonymous `enum` needs its `;`** (spec 7.2): the constant's enum ends in `};`.
- **`self._heap = data` must come after `grow`:** `_heap` overlaps the inline elements that `grow` copies. The comment on that line says so.
- **`std-mem` may finish with other names** for `Allocator`'s methods or `mem::heap`. Step 1 reads `lib/std/mem.cove`; use its names.
- **`2 * self._len` in `SmallVec::push`** would be 32-bit unsigned arithmetic and could wrap; the `(size_t)` cast is required.
- **`-Wformat=2` rejects a format string that is not a literal**, so the docs example prints its optional text through `"%s\n"`.
- **The arena row's 262144** depends on `std::mem::arena`'s `arena_resize` growing the topmost block in place up to the reservation's end, as `plans/std-mem.md` specifies. If the final arena differs, the count changes; fix the expected text only after checking that the vector grew in place.

---

## Critical Files

- [lib/std/string.cove](lib/std/string.cove): the module shape, listed re-export, anonymous enum, `_` private fields, exact `reserve`, doubling `append` and the reusable `free()`.
- `plans/std-mem.md` and `lib/std/mem.cove`, `lib/std/mem/arena.cove` once landed: `Allocator`, `mem::heap`, `arena.allocator()`.
- `plans/std-error.md` and `lib/std/error.cove`: `Error`, `OUT_OF_MEMORY`, `STD` and the convention of values first.
- `plans/generic-results.md` and `plans/const-self.md`: `(T, bool) pop()` in a generic impl, and trailing `const` methods.
- [docs/spec.md](docs/spec.md) sections 6.2–6.4 (return type lists, destructuring), 7.5 (what a copied body may use), 8.1–8.6 (generic functions, structs, type arguments, checking, copies, generic impls) and 4.4 (`??`).
- [docs/std/string.md](docs/std/string.md) and [docs/std/README.md](docs/std/README.md): the page layout and the index.
- [tests/run/std_string/main.cove](tests/run/std_string/main.cove) and [tests/run.sh](tests/run.sh): test style, the strict C flags (line 31) and how doc blocks are compiled.

---

## Non-Goals

- **Pools, slot maps and handles:** the separate `std-pool` plan (user decision 1).
- **Integer generic parameters:** deferred (spec 8, user decision 4); `SmallVec` uses capacity types.
- **More methods** (insert, remove at an index, slices, iteration, sorting, `shrink_to_fit`, append of many): each waits for a user; `data()` and `len()` serve loops, and `std::sort` is its own module (ROADMAP tier 1).
- **Element types the copies cannot assign**, such as `Vec<const int>`: `push` assigns into the array, and the C compiler reports it.
- **A `const` `data()` or `at(i)` on `SmallVec`:** it would need a cast that `-Wcast-qual` reports; a `const` reader uses `len()`, `capacity()` or a non-`const` pointer.
- **Moving `String` to `std::mem`'s `Allocator`:** a later plan, as `plans/std-mem.md` says.
- **Elements aligned above `max_align_t`:** rejected at compile time, since the allocator interface takes no alignment.

---

## Notes

[^prototype]: The prototype was `lib/std/vec.cove` as described here, minus `pop` and the `const` qualifiers (on methods and on the allocator pointer, since the prototype `Allocator`'s methods were not `const`), in a copy of `lib/` used through `COVE_HOME`, with the `std::error`, `std::mem` and `std::mem::arena` prototypes from the `std-mem` planning. Built with the compiler of `main` at 8e643f7, every Expected Behaviour row that needs neither `pop` nor `const` printed the stated output with gcc 13.3 under every strict flag of `tests/run.sh` except `-Wcast-qual` (which only the missing `const` methods tripped), with `-O2 -DNDEBUG`, and with clang 18 under ASan and UBSan. The docs example, without its `pop` lines, printed its first six lines and built with `-Werror`. `static_assert(alignof(T) <= alignof(max_align_t), …)` in a generic method compiled for `int` and failed at its line for an `alignas(32)` struct. `(Self){ ._alloc = alloc }` worked in both `make` functions, and `alloc ?? &mem::heap` worked in a generic copy. The prototype imported `std::error` without `export`; passing `Error` on with a listed `export import`, with `e.failed()` then working through the re-export alone, was checked by `plans/std-io-errors.md`'s prototype of `std::io`.

[^measured]: Measured in the Goose research (scratchpad `goose-research-report.md`, sections 5b and 5d), gcc -O2. A plain C vector whose growth function took the vector's address ran 400 million pushes in 0.98 s, against 0.32 s when the fields were kept in locals; `push` then reloaded `data` and `cap` and stored `len` on every iteration because the address escaped. The Cove prototype `HVec2`, whose growth function took and returned values, ran in 0.343 s against 1.098 s for the naive `HVec`. This plan's `grow` is that pattern, with the allocator added: the prototype's loop compiled to the same instructions and ran 400 million pushes in 0.35 to 0.46 s on a noisy machine. For small vectors, 2 million adjacency lists (12 million edges): 8 inline built and walked in 1.17 s and 106 MB against 4.14 s and 161 MB for a heap vector per list (3.5 and 1.5 times); 4 inline took 2.35 s (1.76 times).

[^small-layout]: With `size_t` counts the header would be 24 bytes, and a `SmallVec<int, Cap8>` 56 instead of 48. The measured memory saving of small vectors over heap vectors came from a 40-byte struct (no allocator pointer); 32-bit counts keep the struct close to it. A small vector that needs more than 4 billion elements is a `Vec`.

[^cap-set]: Rust's `smallvec` crate and LLVM's `SmallVector` let the caller pick any count; Cove cannot until integer generic parameters exist, so std offers the counts most code wants and documents how to declare another, such as `struct Cap2 { char n[2]; }`. The measurements covered 4 and 8 only; 16 and 32 are there for short lists of bytes or small integers, where they still fit a cache line.

[^small-const]: `-Wcast-qual` is among the strict flags of `tests/run.sh`, and std's generated C must compile under them. A pair of methods (`data()` and a `const` `cdata()`) would add API for a rare case.

[^static-assert]: Without it, `Vec<Wide>` with `alignas(32)` would compile and store elements at 16-byte-aligned addresses, which is undefined behaviour and faults for aligned vector loads. The check is one line in each `reserve`, which every growth passes through, and it fires only in the copy for such a type.

---

## Implementation Notes

- **The user's answers of 2026-11-22**, given when the first audit stopped on them. *A: keep inline*: generic copies keep a written `inline`, and `push` and `reserve` are marked, which exceeds this plan's "0 `src/`, no spec change" by the line in `generic_copy_head` and a sentence of spec 8.5. *Apply all*: the register claims deleted, CLAUDE.md's containers and memory bullets corrected, the two test rows for `SmallVec::reserve`, the gcc warning recorded as a known gap, then a fresh audit. *Correct the docs*: the arena's guard is documented as catching only overruns that touch it, with no code change. *Relabel*: choices that had been recorded as the user's, though the user was not asked, are marked as plan choices here, in `plans/implemented/std-mem.md`, in `plans/implemented/std-io-errors.md` and in CLAUDE.md; none changes.
- **Decision 7's wording.** It is quoted from the answer it comes from: to "Containers (plan 6): which go in scope?" the user picked "std::vec + small vec + pools", "A general growable vector built with the container rules (growth path separate, no escaping self), the small vector on the same code, and handles plus slot pools. Probably two plans: vectors, then pools." The rest of the old wording is not the answer's and has left the decision: this plan's way to meet the rule (a growth function that is not inlined and takes and returns values, under Architecture Decisions), its advice that a small vector's inline capacity suit the data, and two assumptions that proved false, that gcc inlines `push` without `inline` and that the fields then stay in registers. No requirement changes: `grow` is still `[[gnu::noinline]]` and takes and returns values, and CLAUDE.md still describes it so.
- **Superseded passages.** Where the plan says the copies are inlined without `inline`, that a vector's fields stay in registers, that the allocator is called only through `grow()`, or that neither the compiler nor the spec changes, the answers above replace it. Step 3 and Verification's assembly check are changed accordingly, and step 7's last check now finds the approved two changes.
- **The test's declarations.** Expected Behaviour declares `vec::Error e` and `int last, bool found` once and assigns them in later rows. The test groups the rows into one function per table, as `tests/run/std_mem` does, so each function declares what it needs at its first use: the heap `Vec` function declares `vec::Error e` and assigns it `Error` values from `reserve`, which checks that the two name one type. The rows, their order and their output are the plan's, and the audit's rows follow them.
- **Beyond the plan's files and texts.** `tests/project/test_std_vec.sh` checks that `push` and `reserve` carry the hint, and `tests/project/test_generics.sh` the compiler change; each failed before its change. `docs/std/mem.md`'s intro and the tour's Memory bullet no longer say that containers "will" take an `Allocator`, and that page no longer says that a generic's copy is inlined from `-O1`. ROADMAP.md says `std::vec` has the two containers in place of "is planned in `plans/std-vec.md`", which the implemented move makes stale. The page's example has the blank lines before `return` that the conventions ask for. NOTES.md's plan table has this plan's row now, as `std-mem` did.
- **Why `inline` is needed.** gcc 13.3 `-O2` inlines a `static` function unasked up to `max-inline-insns-auto` (15), and `Vec`'s `push` needs 19 and `SmallVec`'s 24. Without the hint a second `push` site, or one `reserve` beside a push loop, left a call into which `self` escapes, against decision 7. Rejected by the user's answer: `push` calling `grow` itself, which fails again with two `reserve`s, and accepting the calls. `inline` is still a hint: of 20 pushes in straight-line code gcc calls 10.
- **Manual checks** (Verification), run by hand on the final code. The assembly check: no call of `push` or `reserve` with gcc 13.3 and clang 18 at `-O2 -DNDEBUG`, where gcc without the hint had 4 for each container. 400 million pushes, median user seconds of 5 runs, without and with the hint:

  | Program | gcc 13.3 | clang 18 |
  | --- | --- | --- |
  | `Vec`, two loops | 1.380, 0.129 | 0.136, 0.135 |
  | `Vec`, one `reserve` and a loop | 0.684, 0.091 | 0.073, 0.092 |
  | `Vec`, two `reserve`s and a loop | 0.729, 0.149 | 0.081, 0.090 |
  | `SmallVec<…, Cap8>`, two loops | 1.519, 0.775 | 0.976, 0.961 |
  | `SmallVec<…, Cap8>`, one `reserve` and a loop | 0.802, 0.742 | 0.981, 0.992 |
  | `SmallVec<…, Cap8>`, two `reserve`s and a loop | 0.796, 0.719 | 0.947, 0.965 |

  `tests/run/std_vec` prints its expected output without a diagnostic under the strict flags with gcc and clang at `-O0` and at `-O2`, with and without `NDEBUG`, gcc at `-O2` needing `-Wno-array-bounds` (the known gap: 2 warnings), and under both compilers' ASan and UBSan. The `at` misuse program exits 134 in a debug build and 0 with `-DNDEBUG`, and a `Vec` of an `alignas(32)` struct fails at `reserve`'s `static_assert`. The arena's defect reproduces: with `-O2 -DNDEBUG` a 2 MiB `alloc` in a 1 MiB arena lets the next one overwrite another arena's data with exit 0, and a debug build asserts; `allocator()` after such an overrun also succeeds, which the docs say. Not exercised, since it needs 2^31 elements: the `(size_t)` cast that keeps `SmallVec::push`'s doubling from wrapping.
- **Second audit's fixes** (rounds 1 and 2; invariants, with no library code changed):
  - *What the tests pin* (not a claim that every sentence of the page has a test): for each row of the page's tables, the function's result, effect and failure, the size limits at their boundaries, must-use (`tests/diagnostics/std_vec_must_use`, after `std_string_must_use`), `Vec`'s size and `MIN_CAPACITY`; of its bullets, failure without change, `at`'s `assert`, a free of an empty or freed container, growth from an arena, capacity types, the alignment limit from both sides and the const methods. 54 broken copies of the library each fail the run test, the project test or the diagnostics test. Costs, the ownership and validity rules, and the limits of a wrapping `push` have none.
  - *A test ends on a broken library:* the arena row's loop is bounded, after two broken copies in reviews ran away in it.
  - *A cost names each division and any work that grows with the storage:* `grow` divides, and `SmallVec::make` zeroes the inline storage.
  - *Advisories:* the page says that size-0 elements are not supported and where doubling stops; the rationale drops `SmallVec`'s partial size formula; the test compares unrelated addresses as integers; ROADMAP.md, NOTES.md and the std::io plan's heading agree with the answers. Left: CLAUDE.md's two descriptions of copies as `static` without the `inline` case and spec 7.5's older looseness about generics, which the answers do not cover; the project test's two deliberate aborts, which are the contract it checks; and the relabelling of CLAUDE.md in the bookkeeping commit, as the answer says.
- **Second audit, round 3** (the cap): no BLOCKING finding and nothing found later. Its advisories are fixed and were not reviewed again: the page's wording of where doubling stops, two test rows (an empty `pop` on the heap, and `grow` copying `len` elements), a test comment and a stale note. Left for the user: whether CLAUDE.md's containers bullet should also mark `grow`'s by-value, `noinline` form as a plan choice, as it is no longer in decision 7.
- **Budget.** `src/`: 2 lines added and 1 removed, approved. `lib/std/vec.cove`: 145 code lines of 155 and 250 lines of 250. `lib/std/mem/arena.cove`: a comment only. The run test is longer than the plan's estimate of 140 lines for the audit's coverage.
- **First audit's fixes** (three rounds, stopped on the questions above), with their invariants, none read by code:
  - *The run test reads back what it checks:* a counting allocator that can fail and non-zero elements, compared after each spill and failure.
  - *The docs promise neither inlining nor registers:* a cost is the work of a method's body, an inline `SmallVec`'s address may reach `grow`, and a module holds a copy per instance.
  - *A container calls its allocator to grow and to free.*
  - *Advisories:* constants' comments give their reasons, the small-vector figures are labelled as a research prototype's, the rationale's bullets go last, and the page says that doubling can fail near an arena's end.
