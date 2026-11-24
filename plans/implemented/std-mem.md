---
depends-on: [std-error, const-self]
---

# std::mem — Implementation Plan

## Overview

The standard library gets memory allocation in two modules and one header module:

- **`std::mem`** ([lib/std/mem.cove](lib/std/mem.cove), new): `Allocator`, the allocator interface that later std containers (`std::vec`, `String`) will take from their caller (ROADMAP.md principle 5), and `mem::heap`, the allocator over `malloc`, `realloc` and `free`.
- **`std::mem::arena`** ([lib/std/mem/arena.cove](lib/std/mem/arena.cove), new): `Arena`, a bump allocator modelled on Goose's data stacks, `Builder<T>`, a vector built at the arena's top, and `arena.allocator()`, the arena behind the `Allocator` interface.
- **`std::posix::mman`** ([lib/std/posix/mman.cove](lib/std/posix/mman.cove), new): a module that only imports `sys/mman.h`, as `std::libc::io` only imports `stdio.h`.

A *bump allocator* hands out memory by moving one pointer, the *top*, forward through a large block, and frees everything after a saved top by moving the pointer back. The arena reserves its block with one `mmap` call. The kernel gives it real memory only for pages that are touched. A `PROT_NONE` page range after the block, the *guard*, makes an overrun fault instead of writing into other memory. The work also adds one run test, the pages `docs/std/mem.md` and `docs/std/posix.md` with their index lines, and short additions to the tour, the rationale, From C to Cove, the README, CLAUDE.md, NOTES.md and ROADMAP.md. Neither the compiler nor the spec changes.

The design was checked with a prototype of all three modules, built against the compiler from `main` (5cd69ca) with a prototype of `std::error`, without the `const` on methods.[^prototype]

**Budget: 0 lines of `src/`.** The three `.cove` files together: at most 170 lines of code (lines that are neither blank nor comments, braces included) and 370 lines in all. Per file: `lib/std/mem.cove` at most 45 code and 100 in all; `lib/std/mem/arena.cove` at most 123 code and 266 in all; `lib/std/posix/mman.cove` 2 lines. The prototype has 34, 109 and 1 code lines. The test is about 110 lines, the docs about 280.

---

## Decisions Made by the User

Made on 2026-11-22; not open, except what is marked as a plan choice (relabelled 2026-11-22).

1. POSIX only for now (`mmap`, `munmap`, `mprotect`); Windows later.
2. The check that only the topmost allocation grows in place (a `last` field and `assert(p == last)`) exists in debug builds only, compiled out under `NDEBUG`. Plan choice, not the user's and open to change: the overrun check too is debug-only, so a release build has no capacity check. The plan claimed that an overrun faults on the guard, which is false for one that skips it; the user decided on 2026-11-22 to document that limit, with no code change.
3. The arena vector is a builder that keeps its own top (its length) and commits it to the arena with an explicit `finish()`.
4. Allocation steps are 8 bytes: sizes round up to a multiple of 8, so the top stays 8-aligned. `make<T>()` aligns further only for a type whose `alignof` is greater than 8, decided at compile time. `alloc(size)` returns 8-aligned memory.
5. The allocator interface is a struct of a context pointer and a pointer to a table of functions, as in Zig. There is a heap implementation over `malloc`, `realloc` and `free` and an arena implementation. Containers keep a pointer to an `Allocator` and call it only when they grow. Hot node allocation calls the arena directly (`arena.make<T>()`, inlined).
6. Errors follow `std::error` (`plans/std-error.md`): a failed reservation returns an `Error` in the `errno` domain, made with `from_errno()`. Allocation through the allocator interface reports `error::OUT_OF_MEMORY`. Nothing aborts.
7. Containers keep a `const Allocator *`, since `Allocator`'s methods are `const` and `mem::heap` is a `const` object.
8. POSIX headers get the namespace `std::posix::<name>`, one module per header that imports nothing else, starting with `std::posix::mman` for `sys/mman.h`, with its own page `docs/std/posix.md` and an index line.
9. Constants and enumerators are C's uppercase (`ALIGNMENT`, `GUARD_SIZE`). ROADMAP.md's open question and the naming rule in `docs/std/README.md` are updated outside this plan; do not edit them here.
10. Plan choices, not the user's and open to change (first recorded as accepted by the user, who was not asked): `resize` has `realloc`'s meaning and copies when the block cannot grow in place; blocks from the interface have `alignof(max_align_t)` alignment and the interface takes no alignment argument; the arena allocator checks capacity and reports `OUT_OF_MEMORY`; `grow_top` returns `void`; `alloc_aligned` is public; `Arena`'s fields start with `_`; `_last` is compiled out with `#ifndef NDEBUG`; `trim`, `make_packed`, `MADV_NOHUGEPAGE` and the halving retry are dropped.
11. Every std module whose API returns an `Error` passes it on, as `std::io` does (`plans/std-io-errors.md`): `std::mem` and `std::mem::arena` each write `export import std::error { Error };`, so `mem::Error` and `arena::Error` work and `e.failed()` needs no other import. `std::mem::arena`'s re-export was confirmed separately, since its `reserve` returns an `Error`.
12. `Builder<T>` follows std's container style, as `Vec` does (`plans/std-vec.md`, user decision 9): its fields are private (`_data`, `_len`, `_arena`), and the result is read through `data()` and `len()`, both `const`.

---

## Architecture Decisions

### Follow `std::string` and `std::text`'s shape

Each module is built as [lib/std/string.cove](lib/std/string.cove) is: a header comment, the listed re-export `export import std::libc::stddef { size_t };` ([lib/std/string.cove:4](lib/std/string.cove#L4)), structs whose private fields start with `_` ([lib/std/string.cove:24](lib/std/string.cove#L24)), an anonymous enum with a fixed underlying type for constants ([lib/std/string.cove:15](lib/std/string.cove#L15)), `inline` functions where the body is a few expressions, and `impl` blocks. C headers come only through header modules, never `import c` in a facade. `free()` leaving the struct zeroed, so a second call does nothing, copies `String::free` ([lib/std/string.cove:219](lib/std/string.cove#L219)).

The docs follow [docs/std/text.md](docs/std/text.md), the page of a namespace with submodules, and [docs/std/string.md](docs/std/string.md) for the tables. The test copies [tests/run/std_string/main.cove](tests/run/std_string/main.cove).

### Two modules: the interface apart from the arena

`std::mem` holds only the interface and the heap, and imports no POSIX header. A container that takes an `Allocator *` imports `std::mem` alone, so its importers do not read `sys/mman.h` when the header cache misses. `std::mem::arena` imports `std::mem` for the interface.

### Both modules pass on `Error`

Each module writes `export import std::error { Error };` (user decision 11), which binds `Error` unqualified and the module name `error` in its own file, so bodies write `Error` and `error::OUT_OF_MEMORY`. The codes are written `error::…`: listing them in that line would pass them on too, and a file imports a module only once (spec 2.2). `std::mem::arena` imports `std::mem` with the list `{ Allocator, AllocatorFunctions }`, which does not bind `Error` a second time: binding one name through two imports of a file is an error even when both name the same declaration.[^one-binding]

### `sys/mman.h` comes through `std::posix::mman`

`lib/std/posix/mman.cove` is two lines, a comment and `import c "sys/mman.h";`, like each `std::libc::<topic>` module ([lib/std/libc/io.cove](lib/std/libc/io.cove)). `std::mem::arena` imports it without `export`, so the arena's importers do not see `mmap` and the `PROT_` and `MAP_` names. POSIX headers get their own namespace `std::posix::<name>` (user decision 8), because `std::libc` is the C standard library only (CLAUDE.md's libc decision). It imports no other module, as a libc topic imports none.[^posix]

### No feature macro is needed

Under `-std=c2x`, glibc 2.37 and later declare everything the arena uses: `mmap`, `munmap`, `mprotect`, `PROT_READ`, `PROT_WRITE`, `PROT_NONE`, `MAP_PRIVATE`, `MAP_ANONYMOUS`, `MAP_NORESERVE` and `MAP_FAILED`. Only `madvise` would need `_DEFAULT_SOURCE`, and the arena does not call it (Non-Goals: `trim`). The page tells a user of an older glibc to pass `--cflag -D_DEFAULT_SOURCE`, the program-wide answer of ROADMAP.md's compiler gap 3.[^feature-macros]

### The arena: one reservation, a top, no capacity check

```cove
struct Arena {
    char *_top;     // the next free byte, always 8-aligned
    char *_base;    // the start of the reservation
    char *_end;     // the end of the reservation, where the guard starts
#ifndef NDEBUG
    char *_last;    // the start of the topmost allocation, the only one grow_top may grow
#endif
}
```

`Arena::reserve(bytes)` rounds `bytes` up to a multiple of `GUARD_SIZE` (1 MiB), maps that plus `GUARD_SIZE` with `PROT_READ | PROT_WRITE` and `MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE`, then makes the last `GUARD_SIZE` bytes `PROT_NONE` with `mprotect`. `MAP_NORESERVE` means the reservation costs nothing until pages are touched, so reserving gigabytes is normal.[^guard]

| `bytes` | Usable bytes | Mapped |
| --- | --- | --- |
| `1` | 1 MiB | 2 MiB |
| `1 << 30` (1 GiB) | 1 GiB | 1 GiB + 1 MiB |
| `(1 << 20) + 1` | 2 MiB | 3 MiB |
| `SIZE_MAX` | none: `ENOMEM` in the `ERRNO` domain, without calling `mmap` | none |

### Debug checks are `assert`s; `_last` is compiled out with `#ifndef NDEBUG`

Preprocessor lines inside a struct body and a function body pass through to the C unchanged, so `#ifndef NDEBUG` around `_last` and around each store to it works in `cove_types.h`, in the module's `.c` and in the header copies of `inline` methods.[^ndebug] The frontend always sees `_last`; the module never names it outside `#ifndef NDEBUG`. The checks:

| Misuse | Debug build | Release build |
| --- | --- | --- |
| an allocation past the reservation | `assert` in `alloc` | faults on the guard when the memory is written from its start |
| `grow_top(p, …)` where `p` is not the latest allocation | `assert(p == _last)` in `grow_top` | the next allocation's bytes are overwritten once the grown area is written |
| `push` after another allocation from the same arena, or after `finish` | `assert` in `push` | the other allocation is overwritten |
| `push` past the reservation | `assert` in `push` | faults on the guard |

`assert` follows `NDEBUG` given on the C compiler's command line (`--cflag -DNDEBUG`), as the `std::libc` page already says.

### Allocation rounds to 8 bytes; `make<T>()` aligns only above 8

`alloc(size)` returns the top and moves it by `size` rounded up to 8. `alloc_aligned(size, align)` first moves the top to a multiple of `align` when `align > ALIGNMENT`, then calls `alloc`; `align` is a power of two. `make<T>()` is `alloc_aligned(sizeof(T), alignof(T))`. In each copy `alignof(T)` is a constant, so the test folds away for any `T` aligned to 8 or less, and `make<Node>()` compiles to a load, an add and a store.[^fold] From a fresh arena, with offsets from the start:

| Calls, in order | Returns (offset) | Top after |
| --- | --- | --- |
| `make<Node>()`, `Node` two pointers | 0 | 16 |
| `make<Node>()` | 16 | 32 |
| `alloc(3)` | 32 | 40 |
| `alloc(1)` | 40 | 48 |
| `make<Wide>()`, `Wide` with `alignas(32)` | 64 | 96 |

`alloc_aligned` is a public method because `make<T>()` and `Builder<T>::start` are generic, and a generic body may not call a `static` function of its module (spec 8.1).

### `grow_top`, `mark` and `reset`

- `grow_top(p, size)` sets the top to `p` plus `size` rounded to 8, through `alloc`, so it may also shrink. `p` must be the latest allocation (debug `assert`).
- `mark()` returns the top as a `char *`; `reset(m)` sets the top back to `m`, freeing everything allocated after the mark in one store. In a debug build, `reset` also sets `_last` to null, so `grow_top` needs a new allocation first.
- `release()` unmaps the reservation and zeroes the arena; a second `release()` does nothing.

### The builder keeps its length and commits at `finish`

```cove
struct Builder<T> {
    T *_data;         // the elements, at the arena's top
    size_t _len;      // the elements pushed
    Arena *_arena;    // the arena whose top the builder grows
}
```

`Builder<T>::start(arena)` is `arena.alloc_aligned(0, alignof(T))`: a zero-size allocation that makes `_data` the latest allocation and the top. `push(x)` stores `_data[_len++] = x` and checks nothing in a release build. The arena's top does not move until `finish()`, which calls `_arena.grow_top(_data, _len * sizeof(T))`. In a loop, `_data` and `_len` stay in registers and `_len` is stored once.[^builder] The result is read through `b.data()` and `b.len()` (user decision 12), `const` methods of one statement each; `data()` returns `T *` from a `const` receiver, as `Vec`'s does, since `_data` is a pointer field. The elements stay valid until a `reset` to a mark before `start` or `release`.

`Builder` has no growth path, so no generic function needs a return type list, and this plan does not depend on `plans/generic-results.md`.

### The interface: a context and a table of functions

```cove
struct AllocatorFunctions {
    void *(*allocate)(void *context, size_t size);
    void *(*resize)(void *context, void *p, size_t old_size, size_t new_size);
    void (*free)(void *context, void *p);
}

struct Allocator {
    void *context;
    const AllocatorFunctions *functions;
}
```

The table's functions follow C's convention: null means the allocation failed. `Allocator`'s methods wrap them in std's convention: `allocate` and `resize` return `(void *, Error)`, with `(Error){ error::OUT_OF_MEMORY, error::STD }` when the function returned null. A function pointer cannot have a return type list (spec 9), which is why the table keeps C's convention.

- **`resize` has `realloc`'s meaning:** it may move the block, copies `old_size` bytes or `new_size` if smaller, and on failure returns null and leaves the old block valid.[^resize]
- **Alignment is `malloc`'s:** every block from the interface is aligned to `alignof(max_align_t)`. The interface takes no alignment argument.[^no-align]
- **Sizes are greater than 0**, and `resize` and `free` take only pointers that the same allocator returned. `free(nullptr)` does nothing.
- **The methods are `const`** (`const-self`): they read only the `Allocator` struct, and the state they change is behind `context`. Containers will therefore keep a `const Allocator *` (user decision 7).[^const-pointer]

### The heap allocator is the exported object `mem::heap`

`const Allocator heap = { nullptr, &heap_functions };`, where `heap_functions` is a `static const AllocatorFunctions` of three `static` functions that call `malloc`, `realloc` and `free`, ignoring `context`. A container takes `&mem::heap`. The object has a fixed address, so callers need no variable of their own.[^heap-object]

### The arena allocator checks capacity

`arena.allocator()` returns `(Allocator){ self, &arena_functions }`. It is not `inline`, since its body names the module's `static` table (spec 7.5). Its functions, `static` in `arena.cove`:

- **`arena_allocate`**: returns null when `size` does not fit between the top, aligned to `alignof(max_align_t)`, and `_end`; otherwise `alloc_aligned(size, alignof(max_align_t))`. This is the slow path, so the check costs nothing measurable, and a full arena reports `OUT_OF_MEMORY` instead of faulting.
- **`arena_resize`**: when `p` plus `old_size` rounded to 8 is the top and `new_size` fits before `_end`, sets the top back to `p` and returns `alloc(new_size)`, so the block grows or shrinks in place. Otherwise it calls `arena_allocate` and copies; the old block stays allocated until a `reset` or `release`.
- **`arena_free`**: does nothing.

| Through `arena.allocator()`, fresh 1 MiB arena | Result |
| --- | --- |
| `allocate(10)` | `x`, 16-aligned |
| `resize(x, 10, 100)` | `x`: `x` is the topmost block |
| `allocate(8)`, then `resize(x, 100, 200)` | a new block holding `x`'s 100 bytes; `x` is not topmost |
| `allocate(1 << 20)` on a fresh 1 MiB arena | a block: it fits exactly |
| then `allocate(1)` | null and `OUT_OF_MEMORY` |
| then `resize(block, 1 << 20, (1 << 20) + 1)` | null and `OUT_OF_MEMORY`; the block is unchanged |

### Constants are uppercase, in one anonymous enum

```cove
enum : size_t {
    ALIGNMENT = 8,                  // every allocation starts and ends on a multiple of 8 (user decision 4)
    GUARD_SIZE = (size_t)1 << 20,   // 1 MiB: see below
};
```

`GUARD_SIZE`'s comment says why: a multiple of every Linux page size (4, 16 and 64 KiB), so the guard starts on a page boundary as `mprotect` requires, and large enough that an allocation step past the end lands in it. Constants are C's uppercase (user decision 9), as `std::string`'s `NOT_FOUND` and `std::error`'s codes are.

---

## Public API

### `std::posix::mman` (`lib/std/posix/mman.cove`)

```cove
// sys/mman.h, one POSIX header; see the standard library reference, docs/std/posix.md in the Cove repository.
import c "sys/mman.h";
```

### `std::mem` (`lib/std/mem.cove`)

```cove
export import std::libc::stddef { size_t };
export import std::error { Error };

struct AllocatorFunctions {
    void *(*allocate)(void *context, size_t size);
    void *(*resize)(void *context, void *p, size_t old_size, size_t new_size);
    void (*free)(void *context, void *p);
}

struct Allocator {
    void *context;
    const AllocatorFunctions *functions;
}

const Allocator heap;    // = { nullptr, &heap_functions }

impl Allocator {
    inline (void *, Error) allocate(size_t size) const;
    inline (void *, Error) resize(void *p, size_t old_size, size_t new_size) const;
    inline void free(void *p) const;
}
```

### `std::mem::arena` (`lib/std/mem/arena.cove`)

```cove
export import std::libc::stddef { size_t };
export import std::error { Error };

enum : size_t { ALIGNMENT = 8, GUARD_SIZE = (size_t)1 << 20, };

struct Arena { char *_top; char *_base; char *_end; /* debug: */ char *_last; }

impl Arena {
    static (Arena, Error) reserve(size_t bytes);
    void release();
    inline void *alloc(size_t size);
    inline void *alloc_aligned(size_t size, size_t align);
    T *make<T>();
    inline void grow_top(void *p, size_t size);
    inline char *mark() const;
    inline void reset(char *m);
    Allocator allocator();
}

struct Builder<T> { T *_data; size_t _len; Arena *_arena; }

impl<T> Builder<T> {
    static Builder<T> start(Arena *arena);
    T *data() const;
    size_t len() const;
    void push(T x);
    void finish();
}
```

### What each function does and costs

| Function | Does | Cost |
| --- | --- | --- |
| `Arena::reserve(bytes)` | reserves `bytes` rounded up to 1 MiB, plus the guard; `ENOMEM` above `PTRDIFF_MAX - 2 * GUARD_SIZE`, else `mmap`'s or `mprotect`'s `errno` | a call; `mmap` and `mprotect`; no memory until pages are touched |
| `a.release()` | unmaps, zeroes the arena | a call; `munmap` |
| `a.alloc(size)` | the top; moves it by `size` rounded to 8 | inline; an add, a mask, a store |
| `a.alloc_aligned(size, align)` | `alloc` after aligning the top to `align` when above 8 | inline; as `alloc`, plus a negate, a mask and an add when `align > 8`; a constant `align` decides at compile time |
| `a.make<T>()` | a `T *` from `alloc_aligned(sizeof(T), alignof(T))` | a copy per type in each module, inlined from `-O1`; as `alloc` for `alignof(T) <= 8` |
| `a.grow_top(p, size)` | the top becomes `p` plus `size` rounded to 8 | inline; an add, a mask, a store |
| `a.mark()`, `a.reset(m)` | the top; the top set back to `m` | inline; a load; a store |
| `a.allocator()` | the arena behind the interface | a call; returns two words |
| `Builder<T>::start(&a)` | an empty builder at the top | a copy; as `alloc_aligned(0, alignof(T))` |
| `b.data()`, `b.len()` | the elements; how many were pushed | a copy, inlined from `-O1`; a load |
| `b.push(x)` | appends `x` | a copy, inlined from `-O1`; a store and an increment |
| `b.finish()` | commits the elements to the arena | a copy; as `grow_top` |
| `al.allocate(n)`, `al.resize(p, old, n)` | the table's function, then null becomes `OUT_OF_MEMORY` | inline; an indirect call and a test |
| `al.free(p)` | the table's function | inline; an indirect call |
| `mem::heap`'s functions | `malloc`, `realloc`, `free` | the C call |
| `arena.allocator()`'s functions | allocate: a capacity check and `alloc_aligned`; resize: in place at the top, else allocate and `memcpy`; free: nothing | a call each |

Debug builds add the checks of the decision "Debug checks are `assert`s" and one store of `_last` per allocation; `NDEBUG` removes them and makes `Arena` three words instead of four.

---

## Internal Structure

### `lib/std/mem.cove`, in order

1. Header comment: `// std::mem: Allocator, the allocator interface std containers take from their caller, and mem::heap over malloc;`, `// see the standard library reference, docs/std/mem.md in the Cove repository. The arena allocator is` and `// std::mem::arena. Its thin methods are inline (spec 7.5).`
2. Imports: `export import std::libc::stddef { size_t };`, `export import std::error { Error };` (with the comment `// Importers get mem::Error, the type of every failure here, with its methods.`), `import std::libc::stdlib;`.
3. `AllocatorFunctions`, `Allocator`, the three heap functions, `heap_functions`, `heap`, then `impl Allocator`. Every declaration gets a `/** */` comment; the heap functions mark `context` and the unused `old_size` `[[maybe_unused]]`.

```cove
impl Allocator {
    /** A block of size bytes, size > 0, aligned to alignof(max_align_t); null and OUT_OF_MEMORY when none is left. */
    inline (void *, Error) allocate(size_t size) const {
        void *p = self.functions.allocate(self.context, size);

        if (p == nullptr) {
            return nullptr, (Error){ error::OUT_OF_MEMORY, error::STD };
        }

        return p, (Error){};
    }

    // resize: the same shape around self.functions.resize(self.context, p, old_size, new_size).

    /** Gives back the block p from this allocator; null does nothing. */
    inline void free(void *p) const { self.functions.free(self.context, p); }
}
```

### `lib/std/mem/arena.cove`, in order

1. Header comment: `// std::mem::arena: Arena, a bump allocator over one mmap reservation, after Goose's data stacks, and Builder<T>;`, `// see the standard library reference, docs/std/mem.md in the Cove repository. Debug builds check misuse with` and `// assert; NDEBUG removes the checks and the _last field.`
2. Imports: `export import std::libc::stddef { size_t };`, `import std::mem { Allocator, AllocatorFunctions };`, `export import std::error { Error };` (with the comment `// Importers get arena::Error, with its methods.`), `import std::posix::mman;`, `import std::libc::assert;`, `import std::libc::errno;`, `import std::libc::stdint;` (for `PTRDIFF_MAX` and `uintptr_t`), `import std::libc::string;` (for `memcpy`).
3. The constants' enum, `struct Arena`, `impl Arena`, the three `static` arena functions and `arena_functions`, `struct Builder<T>`, `impl<T> Builder<T>`. `allocator()` names `arena_functions` before its declaration, which works since declarations are collected first; the prototype did this.

The bodies whose details matter:

```cove
static (Arena, Error) reserve(size_t bytes) {
    if (bytes > (size_t)PTRDIFF_MAX - 2 * GUARD_SIZE) {
        return (Arena){}, (Error){ ENOMEM, error::ERRNO };
    }

    size_t size = (bytes + GUARD_SIZE - 1) & ~(GUARD_SIZE - 1);
    char *base = mmap(nullptr, size + GUARD_SIZE, PROT_READ | PROT_WRITE,
                      MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);

    if (base == MAP_FAILED) {
        return (Arena){}, error::from_errno();
    }

    if (mprotect(base + size, GUARD_SIZE, PROT_NONE) != 0) {
        Error failure = error::from_errno();    // before munmap, which may change errno
        munmap(base, size + GUARD_SIZE);

        return (Arena){}, failure;
    }

    return (Arena){ ._top = base, ._base = base, ._end = base + size }, (Error){};
}

inline void *alloc(size_t size) {
    char *p = self._top;
    assert(p <= self._end && size <= (size_t)(self._end - p));    // overrun; debug builds only
    self._top = p + ((size + ALIGNMENT - 1) & ~(ALIGNMENT - 1));
#ifndef NDEBUG
    self._last = p;
#endif

    return p;
}

inline void *alloc_aligned(size_t size, size_t align) {
    if (align > ALIGNMENT) {
        self._top += -(uintptr_t)self._top & (align - 1);
    }

    return self.alloc(size);
}

T *make<T>() { return self.alloc_aligned(sizeof(T), alignof(T)); }

inline void grow_top(void *p, size_t size) {
    assert((char *)p == self._last);    // only the latest allocation may grow; debug builds only
    self._top = p;
    (void)self.alloc(size);
}
```

The designated initializer in `reserve` leaves `_last` null in debug builds and never names it. The `p <= self._end` half of `alloc`'s assert catches an `alloc_aligned` with an alignment above the page size that moved the top past the end.

```cove
static void *arena_allocate(void *context, size_t size) {
    Arena *arena = context;
    size_t skip = -(uintptr_t)arena._top & (alignof(max_align_t) - 1);

    // _end is page-aligned and _top 8-aligned, so _end - _top >= skip.
    if (size > (size_t)(arena._end - arena._top) - skip) {
        return nullptr;
    }

    return arena.alloc_aligned(size, alignof(max_align_t));
}

static void *arena_resize(void *context, void *p, size_t old_size, size_t new_size) {
    Arena *arena = context;
    char *start = p;

    if (start + ((old_size + ALIGNMENT - 1) & ~(ALIGNMENT - 1)) == arena._top && new_size <= (size_t)(arena._end - start)) {
        arena._top = start;

        return arena.alloc(new_size);
    }

    void *moved = arena_allocate(context, new_size);

    if (moved != nullptr) {
        memcpy(moved, p, old_size < new_size ? old_size : new_size);
    }

    return moved;
}
```

`Builder<T>`:

```cove
static Builder<T> start(Arena *arena) { return (Builder<T>){ arena.alloc_aligned(0, alignof(T)), 0, arena }; }

T *data() const { return self._data; }

size_t len() const { return self._len; }

void push(T x) {
    assert(self._arena._top == (char *)self._data);    // nothing else allocated since start; debug builds only
    assert(self._len < (size_t)(self._arena._end - (char *)self._data) / sizeof(T));    // overrun; debug builds only
    self._data[self._len++] = x;
}

void finish() { self._arena.grow_top(self._data, self._len * sizeof(T)); }
```

`release()`: when `_base` is not null, `munmap(self._base, (size_t)(self._end - self._base) + GUARD_SIZE)`; then `*self = (Arena){};`.

---

## Ordered Implementation Steps

1. **Check the dependencies.** `test -f lib/std/error.cove` must succeed, and a scratch file with `struct P { int x; } impl P { int get() const { return self.x; } } int main() { const P p = { 1 }; return p.get() - 1; }` must build with `-Werror`. If either fails, stop: `std-error` and `const-self` must land first (frontmatter). Write `const` methods as `const-self` finally defines them.
2. **Create `lib/std/posix/mman.cove`** (Public API). Check: a scratch file that imports `std::posix::mman` and returns `PROT_NONE` builds with the strict flags of `tests/run.sh` and `-Werror`.
3. **Create `lib/std/mem.cove`** per Public API and Internal Structure. Check: a scratch file that imports `std::mem { Allocator }`, allocates 16 bytes through `&mem::heap`, prints `e.failed()` and frees the block prints `0` with the strict flags.
4. **Create `lib/std/mem/arena.cove`** per Public API and Internal Structure. Check: `cove run` of the docs example `tree.cove` (Documentation Impact) prints its four lines with the strict flags, once as is and once with `--cflag -DNDEBUG`.
5. **Create `tests/run/std_mem/main.cove` and `expected.txt`** covering Expected Behaviour, printing with `io::printf`. Check: `make test` passes `run/std_mem`.
6. **Create `docs/std/mem.md` and `docs/std/posix.md`** and add their index lines to [docs/std/README.md](docs/std/README.md) (Documentation Impact). Check: `make test` compiles `tree.cove` from the page.
7. **Update the tour, rationale, From C to Cove, README, CLAUDE.md, NOTES.md and ROADMAP.md** (Documentation Impact). Check: `make test` passes; `grep -ln 'std::mem' README.md docs/tour.md docs/rationale.md docs/from-c.md CLAUDE.md NOTES.md ROADMAP.md docs/std/README.md` lists all eight files.
8. **Count the budget.** For each of the three files, `grep -cvE '^\s*$|^\s*//|^\s*/?\*' <file>` and `wc -l < <file>` stay within the Overview's limits. `git diff --stat main -- src docs/spec.md` is empty.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Create | `lib/std/posix/mman.cove` |
| Create | `lib/std/mem.cove` |
| Create | `lib/std/mem/arena.cove` |
| Create | `tests/run/std_mem/main.cove` |
| Create | `tests/run/std_mem/expected.txt` |
| Create | `docs/std/mem.md` |
| Create | `docs/std/posix.md` |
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

All cases are unit-testable in `tests/run/std_mem/`, whose generated C compiles with `-pedantic-errors -Werror` and the other strict flags. The test imports `std::io`, `std::libc::errno`, `std::libc::stdint`, `std::libc::string as cstring`, `std::error { Error, ERRNO, STD, OUT_OF_MEMORY }`, `std::mem { Allocator }` and `std::mem::arena { Arena, Builder, GUARD_SIZE }`; none of the lists but `std::error`'s names `Error`. It declares `struct Node { struct Node *left; struct Node *right; }` and `struct Wide { alignas(32) char bytes[32]; }`. It reads no `_` field; offsets are from `char *base = a.mark();` right after the first `reserve`. The rows run in order on one arena `a`, except where a row says otherwise. `e` is declared by the first row as `arena::Error`, the re-export, and assigned `Error` values by later ones (`x, e = …`), since a destructuring declares a new name only once; the test compiles only if the two name one type.

| Code | Prints |
| --- | --- |
| `Arena a, arena::Error e = Arena::reserve(1);` then `e.failed()` | `0` |
| `n1 = a.make<Node>(); n2 = a.make<Node>();` then `n1 - base`, `n2 - n1` (as `char *`) | `0 16` |
| `p = a.alloc(3); q = a.alloc(1);` then `p - base`, `q - p`, `(uintptr_t)q % 8` | `32 8 0` |
| `w = a.make<Wide>();` then `w - base`, `(uintptr_t)w % 32` | `64 0` |
| `m = a.mark(); (void)a.alloc(100); a.reset(m);` then `a.alloc(1) == m` | `1` |
| `g = a.alloc(8); a.grow_top(g, 64);` then `(char *)a.alloc(1) - g` | `64` |
| `Builder<int> b = Builder<int>::start(&a);` push 1 to 5, `b.finish();` then `b.len()`, the sum of `b.data()`, `(char *)a.alloc(1) - (char *)b.data()` | `5 15 24` |
| an empty builder: `start`, then `finish` at once; then `empty.len()`, `a.mark() == (char *)empty.data()`, and through `const Builder<int> *view = &empty;` `view.len()` | `0 1 0` |
| `const Allocator *heap = &mem::heap;` `h, e = heap.allocate(16);` copy `"heap"` in, `h, e = heap.resize(h, 16, 1024);` then `e.failed()`, `h`; `heap.free(h);` | `0 heap` |
| `Allocator al = a.allocator();` `x, e = al.allocate(10);` copy `"arena"` (6 bytes) in, `y, e = al.resize(x, 10, 100);` then `e.failed()`, `y == x`, `(uintptr_t)x % 16` | `0 1 0` |
| `z, e = al.allocate(8); moved, e = al.resize(y, 100, 200);` then `e.failed()`, `moved != y && moved != z`, `moved`; `al.free(moved);` | `0 1 arena` |
| `a.release(); a.release();` then `a.mark() == nullptr` | `1` |
| a second arena: `small, e = Arena::reserve(1); Allocator sa = small.allocator(); all, e = sa.allocate(GUARD_SIZE);` then `e.failed()` | `0` |
| `more, e = sa.allocate(1);` then `more == nullptr`, `e.is(OUT_OF_MEMORY, STD)`, `error::message(e)` | `1 1 out of memory` |
| `more, e = sa.resize(all, GUARD_SIZE, GUARD_SIZE + 1);` then `more == nullptr`, `e.is(OUT_OF_MEMORY, STD)`; then `small.release();` | `1 1` |
| `huge, e = Arena::reserve(SIZE_MAX);` then `e.is(ENOMEM, ERRNO)`, `huge.mark() == nullptr` | `1 1` |
| `sizeof(Allocator) == 2 * sizeof(void *)` | `1` |

The `const Allocator *heap` row needs `const-self`: it compiles without a warning only with `const` on `Allocator`'s methods.

The debug checks cannot run in `tests/run/`, which expects exit status 0. They are checked by hand (Verification) with these three misuse programs, each on `Arena a, _ = Arena::reserve(GUARD_SIZE);`:

| Misuse | Debug build | With `--cflag -DNDEBUG` |
| --- | --- | --- |
| `a.alloc(GUARD_SIZE)`, then `char *q = a.alloc(64); q[0] = 1;` | `assert` in `alloc` fails, exit 134 | segmentation fault on the guard, exit 139 |
| a builder, `push(1)`, `(void)a.alloc(8)`, `push(2)` | `assert` in `push` fails, exit 134 | exits 0, the 8 bytes overwritten |
| `p = a.alloc(16); q = a.alloc(16); a.grow_top(p, 64);` | `assert` in `grow_top` fails, exit 134 | exits 0 |

---

## Verification

- `make` then `make test`: all tests pass, including `run/std_mem` and the whole-file block of `docs/std/mem.md`.
- `tests/run/std_mem/main.cove` gives the same output with `--cflag -DNDEBUG --cflag -O2`, with `--cc clang-18 --cflag -O2`, and with `--cc clang-18 --cflag -fsanitize=address,undefined --cflag -fno-sanitize-recover=all` (no report). The prototype passed all three.
- The three misuse programs of Expected Behaviour, run with `cove run`, exit as the table says. The prototype matched it.
- Folding: `cove emit` a file with `Node *leaf(Arena *a) { Node *n = a.make<Node>(); n.left = nullptr; n.right = nullptr; return n; }`, compile its `main.c` with `gcc -std=c2x -O2 -DNDEBUG -S`; `main__leaf` holds no `neg` or `and` for alignment, only a load, an add of 16 and a store of the top. The prototype passed this.
- Budget: step 8.

---

## Documentation Impact

CLAUDE.md requires, for a new std module: its own `docs/std/` page and an index line, a page for a new top-level module, the README feature list, and the tour, rationale and From C to Cove where they cover it. The spec does not change. Each edit below is found by its words, since `std-error` edits the same lists first.

- **`docs/std/mem.md` (new)**, laid out as [docs/std/text.md](docs/std/text.md) and [docs/std/string.md](docs/std/string.md): the back link `[The standard library](README.md)`; an intro paragraph (`std::mem` is the allocator interface and `mem::heap`; `std::mem::arena` the arena and its builder; `std::mem` has a module of its own and one submodule; both pass on `size_t` and `std::error`'s `Error`, as `mem::Error` and `arena::Error`; POSIX only); this whole-file example, which prints `depth 4: 31 nodes`, `depth 6: 127 nodes`, `depth 8: 511 nodes` and `5 squares, the last 25`:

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

  Then a `## std::mem::arena` section: the names table (`Arena`, `Builder<T>`, `ALIGNMENT`, `GUARD_SIZE`, `size_t` and `Error` passed on), the functions and methods table with the Cost column of Public API and a Result column (`reserve`, `alloc`, `alloc_aligned`, `make`, `mark`, `data`, `len` must use), the reservation table of the decision "The arena: one reservation, a top, no capacity check", the misuse table of the decision "Debug checks are `assert`s", and bullets: an `Arena` has one owner, pass `Arena *` (copying the struct gives two tops over the same memory); pointers into the arena are invalid after a `reset` to an earlier mark or `release`, and nothing checks it; one thread at a time; `MAP_NORESERVE` makes a large reservation free until touched, except with `vm.overcommit_memory = 2`, where the kernel counts it and a large `reserve` can fail with `ENOMEM`; with glibc before 2.37, `-std=c2x` hides `MAP_ANONYMOUS`, so pass `--cflag -D_DEFAULT_SOURCE` or add it to `[build] cflags`. Then a `## std::mem` section: the names table (`Allocator`, `AllocatorFunctions`, `heap`, `size_t` and `Error` passed on), the methods table, the arena-allocator table of the decision "The arena allocator checks capacity", the rules of the decision "The interface: a context and a table of functions" as bullets, and this fragment of a custom allocator's shape:

  ```cove
  static void *counting_allocate(void *context, size_t size) {
      size_t *count = context;
      ++*count;

      return malloc(size);
  }
  ```

  ending with: a table `static const AllocatorFunctions counting = { counting_allocate, …, … };` and `const Allocator counted = { &count, &counting };` make an allocator a container can take as `&counted`. Closing bullet: `std::mem` and `std::mem::arena` have no `import c` line; `sys/mman.h` comes through [`std::posix::mman`](posix.md).
- **`docs/std/posix.md` (new)**, laid out as the Topics section of [docs/std/libc.md](docs/std/libc.md): the back link; one paragraph: `std::posix::<name>` modules each import one POSIX header and nothing else, for raw C names a facade does not wrap; `std::posix` has no module of its own; POSIX only, Linux tested; a table with one row, `std::posix::mman` | `sys/mman.h`; a bullet that its last segment qualifies the names (`mman::mmap`) and that under `-std=c2x` glibc declares only POSIX's names, so `madvise` needs `--cflag -D_DEFAULT_SOURCE`.
- **[docs/std/README.md](docs/std/README.md)**: after the `std::error` line that `std-error` adds (after the `std::text` line), add `- [`std::mem`](mem.md), allocation: the `Allocator` interface for containers, `mem::heap`, and `std::mem::arena`'s `Arena` and `Builder<T>`.` and `- [`std::posix`](posix.md), POSIX headers by name, such as `std::posix::mman` for `sys/mman.h`.`
- **[docs/tour.md](docs/tour.md)**: in section 7, after the bullet that starts `- **Strings:**`, add: "- **Memory:** `import std::mem::arena;` gives `Arena`, which allocates by moving a pointer through one large reservation: `Node *n = arena.make<Node>();`, and `arena.reset(mark)` frees everything allocated after `arena.mark()` at once. `std::mem`'s `Allocator` is what std's containers take to allocate. [The reference](std/mem.md) has the details." In section 10, the standard library line lists `std::mem` too.
- **[docs/rationale.md](docs/rationale.md), "The standard library"**: the first paragraph also lists `std::mem`, allocation. Add to **Why**: "`std::mem::arena` is Goose's data stack: one `mmap` reservation, allocation by moving a pointer with no capacity check, and freeing by moving it back. Measured against `malloc` and `free`, it built binary trees 5 to 12 times faster with 1.8 times less memory, and eight million small vectors 5.4 times faster. Debug builds check misuse with `assert`; release builds rely on a guard region. `Allocator` is a context and a table of functions, called only when a container grows, so its indirect call costs nothing measurable." Replace the **Not chosen** bullet "An allocator parameter on `String`: it waits for generics and containers." with "An allocator parameter on `String` now: `String` moves to `std::mem`'s `Allocator` in a later plan." and add: "An allocator trait with bounds: every container would be generic over its allocator, one copy per allocator type; the function table gives one copy." and "A capacity check on every arena allocation: the guard region catches an overrun for free, and debug builds check it."
- **[docs/from-c.md](docs/from-c.md), C-patterns table**: after the `-1` and `errno` row that `std-error` adds after the `isdigit` row, add `| Many `malloc`ed nodes freed together, or an obstack | `Node *n = arena.make<Node>();` and `arena.reset(mark)`, `import std::mem::arena;` | [The standard library](rationale.md#the-standard-library) |`.
- **[README.md](README.md)**: the standard library line lists `std::mem` too.
- **[CLAUDE.md](CLAUDE.md), "Decisions already made"**: after the Errors bullet that `std-error` adds after the Strings bullet, add: "Memory (user decisions, 2026-11-22): `std::mem` (`lib/std/mem.cove`) holds `Allocator`, a `context` and a `const AllocatorFunctions *` of `allocate`, `resize` (`realloc`'s meaning) and `free`, which return null on failure, while `Allocator`'s `const` methods return `(void *, Error)` with `OUT_OF_MEMORY`; blocks have `malloc`'s alignment; `mem::heap` is `malloc`, `realloc` and `free`; containers will keep a `const Allocator *` and call it only to grow. `std::mem::arena` (`lib/std/mem/arena.cove`) holds `Arena`, Goose's data stack: one `mmap` reservation with `MAP_NORESERVE` and a 1 MiB `PROT_NONE` guard, `alloc` in 8-byte steps with no capacity check, `make<T>()` aligning further only above 8, `grow_top` for the latest allocation, `mark` and `reset`; the overrun and latest-allocation checks are `assert`s, and the `_last` field is compiled out with `#ifndef NDEBUG`; `Builder<T>` keeps its length in private fields, read through `const` `data()` and `len()`, and commits it with `finish()`; `arena.allocator()` checks capacity and reports `OUT_OF_MEMORY`; both modules pass on `Error`. POSIX only; `std::posix::<name>` modules import one POSIX header each, `std::posix::mman` for the arena." (Relabelled 2026-11-22: choice 10 and no capacity check in a release build are plan choices, not user decisions.)
- **[NOTES.md](NOTES.md)**: in the status paragraph, after the `std::error` sentence that `std-error` adds after the `std::text` sentence, add "`std::mem` has the `Allocator` interface and `mem::heap`, and `std::mem::arena` a bump allocator with a vector builder." Add a row to the plan table for this plan when it is merged.
- **[ROADMAP.md](ROADMAP.md)**: the "Today std holds" line lists `std::mem`. The `std::mem` row's Contents become "The `Allocator` interface (a context and a table of functions), a heap allocator over `malloc`, an arena allocator with a vector builder. Planned in `plans/std-mem.md`." The open question "How allocators are passed" becomes "Decided 2026-11-22: a container keeps a `const Allocator *` from its caller and calls it only to grow." The open question "Portability" adds "`std::mem` is POSIX only for now (decided 2026-11-22)."

No existing page refers to a renamed or removed name.

---

## Potential Challenges

- **An anonymous `enum` needs its `;`** (spec 7.2): the constants' enum ends in `};`.
- **`#ifndef NDEBUG` is invisible to the frontend.** A designated initializer that named `._last`, or a use of `_last` outside `#ifndef NDEBUG`, would break the release build only. Run the test with `--cflag -DNDEBUG` (Verification).
- **`-Wmissing-field-initializers`** fires on a positional brace list that leaves fields out; `reserve` uses a designated initializer, and `(Arena){}` is empty.
- **`errno` after `mprotect` fails** must be read before `munmap`, which may change it; `reserve` keeps it in a local first.
- **Older glibc** hides `MAP_ANONYMOUS` under `-std=c2x`; the docs give the flag. This machine has glibc 2.39.
- **A generic body may not call a `static` function** of its module (spec 8.1): `make<T>()`, `start` and `push` call only exported methods and read fields.
- **`const-self` may change its syntax before it lands.** Step 1 checks; write `const` the way `const-self` defines it.

---

## Critical Files

- [lib/std/string.cove](lib/std/string.cove): the module shape, listed re-export, anonymous enum, `_` private fields and `free()` that zeroes.
- [lib/std/libc/io.cove](lib/std/libc/io.cove): the header-only module `std::posix::mman` copies.
- [docs/std/text.md](docs/std/text.md), [docs/std/string.md](docs/std/string.md), [docs/std/libc.md](docs/std/libc.md) and [docs/std/README.md](docs/std/README.md): page layouts and the index.
- `plans/std-error.md`: `Error`, `from_errno()`, `OUT_OF_MEMORY`, and the convention of values first and the `Error` last.
- `plans/const-self.md`: the trailing `const` on methods.
- [docs/spec.md](docs/spec.md) sections 6.2–6.4 (multiple return values and destructuring), 7.5 (what a copied body may use) and 8.1, 8.4–8.6 (generic functions, generic bodies, copies, generic impls).
- [tests/run/std_string/main.cove](tests/run/std_string/main.cove) and [tests/run.sh](tests/run.sh): test style, the strict C flags, and how doc blocks are compiled.

---

## Non-Goals

- **`trim()` with `madvise(MADV_DONTNEED)`, `MADV_NOHUGEPAGE`, and retrying a failed reservation at half the size:** the measurements did not need them, and `madvise` would need a feature macro.
- **Windows (`VirtualAlloc`):** user decision 1.
- **An alignment argument on the interface, and over-aligned blocks from it:** blocks have `malloc`'s alignment; `Arena::alloc_aligned` serves larger alignments directly.
- **Moving `String` to `Allocator`, and `std::vec`:** later plans.
- **Poisoning reset memory for AddressSanitizer, and checking pointers that outlive the arena:** Cove has no lifetimes, and the docs state the rule.
- **A growing `Builder` or a heap vector:** the builder lives at the arena's top and grows into the reservation; a container with its own growth path is `std::vec`'s plan.
- **Thread safety:** an arena is used by one thread at a time; one arena per thread is the pattern.

---

## Notes

[^prototype]: The prototype was the three modules as described here, without `const` on methods and with public field names (`Builder`'s `data` and `len` read directly, with no `data()` or `len()`), in a copy of `lib/` used through `COVE_HOME`, together with `lib/std/error.cove` written from `plans/std-error.md`'s Public API. The test program of Expected Behaviour (its heap row through a non-`const` copy of `mem::heap`) and the `tree.cove` example both built and ran under every strict flag of `tests/run.sh` and `-Werror`, with gcc 13 and clang-18, debug and `-DNDEBUG -O2`, and under ASan and UBSan, printing the outputs given. The misuse programs exited 134, 139 or 0 as the table says, and the `-O2` check showed `make<Node>()` as a load, an add and a store, and a `push` loop keeping `data` and `len` in registers and storing `len` once. The prototype was kept in `/tmp/claude-1000/-home-jika-cpp-covelang/fb3424b1-2cbd-4f9a-98d3-1a836536719f/scratchpad/mem-plan/home/std/`, which may since have been cleared; the bodies under Internal Structure are its code. The prototype imported `std::error` without `export`; passing `Error` on with a listed `export import`, with `e.failed()` then working through the re-export alone, was checked by `plans/std-io-errors.md`'s prototype of `std::io`.

[^posix]: Putting `import c "sys/mman.h";` in `std::mem::arena` itself would pass every name of `sys/mman.h` on to the arena's importers, since std modules read headers with C's transitive meaning (docs/std/README.md). Every facade so far (`std::io`, `std::string`, `std::error`) avoids that by importing a header module. Adding `sys/mman.h` as a `std::libc` topic would stretch "the C standard library" to POSIX; tier 2 (`std::fs`, `std::os`, `std::net`) will need more POSIX headers, which fit the same `std::posix::<name>` pattern.

[^feature-macros]: glibc 2.37's NEWS lists bug 29375, "don't hide MAP_ANONYMOUS behind _GNU_SOURCE"; on this machine (glibc 2.39), `sys/mman.h` compiled under `-std=c2x -pedantic-errors` with every name above and failed only on `madvise` and `MADV_DONTNEED`. The research prototype needed `-D_DEFAULT_SOURCE` for its own `clock_gettime`, not for the arena. A std module cannot define a feature macro itself: the headers are included through `cove_types.h` before any line of the module, and `<features.h>` has been read by then (ROADMAP.md, compiler work, gap 3; `plans/std-error.md` chose `strerror` over `strerror_r` for the same reason).

[^guard]: Rounding to `GUARD_SIZE` makes `_base + size` page-aligned, which `mprotect` requires, without asking for the page size; the prototype ignored `mprotect`'s result and failed silently for sizes that were not page multiples. The guard is mapped with the reservation so nothing else can be placed right after it. An allocation larger than the guard that is written only far from its start could skip it, which the docs' wording ("when the memory is written from its start") covers.

[^ndebug]: Checked with the compiler from `main`: `#ifndef NDEBUG` inside a struct body reaches `cove_types.h` unchanged, and inside an `inline` method's body it reaches both the module's `.c` and the header copy. A `last` field kept in release builds would cost one store per allocation; user decision 2 removes it.

[^fold]: `alloc_aligned`'s `align > ALIGNMENT` test, with `alignof(T)` constant in each copy, is decided by the C compiler. The research's alignment experiment found 8-byte steps as fast as 16-byte rounding and as dense as packing by each type's own alignment.

[^builder]: The research measured this builder at 4.8 times a naive `realloc` vector on 400 million pushes, with no capacity check and no copy. A vector that writes the arena's top on every push measured the same, but a builder that keeps its length leaves the arena untouched until `finish`, which is user decision 3.

[^resize]: Zig splits in-place `resize` (which returns a `bool`) from moving `remap`. With `realloc`'s meaning, a container needs one call and one error check on its growth path, and `mem::heap` is `realloc` itself. The arena still grows in place whenever the block is topmost, which a vector growing alone at the top always is.

[^no-align]: An alignment argument would let a container hold types aligned above 16, at the cost of `aligned_alloc` and a copy on every resize in `mem::heap`, since `realloc` keeps only `malloc`'s alignment. No planned container needs it; adding it later is an API change to every allocator, which the user has accepted for `String` already (ROADMAP.md principle 5).

[^const-pointer]: User decision 5 first said containers keep an `Allocator *`; decision 7 makes it `const`. With `const` methods, a `const Allocator *` serves every allocator, and it is the only pointer type that can point to `mem::heap`, which is `const`. An allocator's own state stays changeable through `context`, a `void *`.

[^one-binding]: `bind_name` in [src/sema/collect.cpp](src/sema/collect.cpp) reports "'Error' is already bound by another import in this file" for a second binding of a name, without comparing the declarations (spec 2.5: a clash with another unqualified imported name is an error). So each std module lists `Error` in its `export import std::error` line only, and imports other std modules whole or with lists that leave `Error` out.

[^heap-object]: A function `mem::heap()` returning an `Allocator` by value would make every caller keep a variable for the container to point to. A non-`const` object would let any module replace the heap's functions program-wide.

---

## Implementation Notes

- **The test's `e`.** Expected Behaviour has one `e`, declared by the first row as `arena::Error` and assigned by later rows with `x, e = …`. A destructuring either declares every element or assigns every element ("a declaration declares only one name in Cove", spec 7.3, for `void *y, e = …`), so a row whose value is new declares it first (`void *y;` then `y, e = al.resize(…);`). The test groups the rows into one function per area (allocation, builder, heap, arena allocator, failures); each function that needs an `Error` declares its own `Error e`, and `main` keeps the `arena::Error e` of the first row and assigns it again in the `Arena::reserve(SIZE_MAX)` row, which moved from the failures function to `main` for that. The rows, their order and their output are the plan's.
- **Manual checks** (Verification), run by hand since `tests/run/` expects exit status 0: the three misuse programs exit 134, 134 and 134 in a debug build and 139, 0 and 0 with `--cflag -DNDEBUG`; `make<Node>()` in a `leaf` function compiles with `gcc -std=c2x -O2 -DNDEBUG` to a load, an add of 16 and a store of the top, with no alignment code; `tests/run/std_mem` prints its expected output with `--cflag -DNDEBUG --cflag -O2`, with `--cc clang-18 --cflag -O2` and under clang-18's ASan and UBSan.
- **Budget.** `lib/std/mem.cove` 36 code lines of 72, `lib/std/mem/arena.cove` 113 of 190, `lib/std/posix/mman.cove` 1 of 2: 150 code lines and 264 in all, against 170 and 370. No `src/` or spec change.
- **Audit round 1 fixes.** `ALIGNMENT`'s comment cited the plan's path, which moves at the implemented step and means nothing in an installed std; it now states its reason in place, as `GUARD_SIZE`'s does (the rule restored: a constant's comment carries its own why; nothing reads the comment). The tour said std's containers take an `Allocator`, which none does yet; it now says they will, as `docs/std/mem.md` does (the rule: the docs describe what exists; the tour links to the reference rather than repeating it).
- **Audit advisory fixes** (the user asked for them in this run). `arena_resize`'s 124-character condition names its first half `topmost`, which reads no differently. The heap row declares its error as `mem::Error`, so the re-export of `std::mem` is exercised as `arena::Error` already was (the invariant: both modules pass on one `Error` type; the test compiles only if `mem::Error` is it). `tests/project/test_std_mem.sh` runs the run test with `-DNDEBUG -O2` and expects the same output, which turns the manual release-build check into a test: a use of `_last` outside `#ifndef NDEBUG` now fails `make test` (checked by moving `reset`'s store out of its guard). `docs/std/mem.md` adds `reserve(0)`, which maps only the guard, to the reservation table, and limits the "`push` after `finish`" row to a `finish` that committed elements, since an empty builder's `finish` leaves the top where `push` expects it. The rationale's Cost paragraph gives the arena's cost; ROADMAP.md gets the missing comma, and its principle 5 no longer says `std::mem` does not exist. Left as is: `push`'s overrun `assert` line is 121 characters, which no rule limits and other std files pass too.
- **Final audit round fixes.** The arena-allocator rows of Expected Behaviour checked 16-byte alignment only on `x`, which a top already 16-aligned gave whatever `arena_allocate` did; the `allocate(8)` and `resize(y, 100, 200)` row now also prints `z` and the moved block modulo 16 (`0 1 0 0 arena` instead of `0 1 arena`), both allocated from a top 8 past a multiple of 16, so dropping the alignment from `arena_allocate` fails the test (checked by that mutation). The invariant: every block from the interface is `alignof(max_align_t)`-aligned; only `arena_allocate` provides it, and `arena_resize`'s moved path goes through it. `tests/project/test_std_mem.sh` builds with `-pedantic-errors -Werror -Wall -Wextra` and Cove's `-Werror`, so a warning only `NDEBUG` brings fails too. `docs/std/mem.md` says `grow_top`'s `p` is the latest allocation since the last `reset` (a debug build's `reset` clears `_last`), that a `reserve(0)` arena overruns on any allocation of more than 0 bytes, and that C code including the generated headers must agree on `NDEBUG`, which changes `Arena`'s size; ROADMAP.md says `std::mem::arena`, not `std::mem`, is POSIX only; two blank lines the whitespace convention asks for were added. Left as the plan wrote them: `arena_resize` copies when shrinking a block that is not topmost (`realloc`'s meaning allows it), and the test's unused `std::libc::string as cstring` import.
- **`std::mem::arena` passes on `Allocator`** (user decision, 2026-11-22, on the final audit round's first BLOCKING finding: a std module passes on the types its API returns, as it does `Error`). The plan imported `std::mem { Allocator, AllocatorFunctions }` without `export`, so a file that imported only the arena could neither name the type `allocator()` returns nor call its methods (spec 3.5). The arena now writes `export import std::mem { Allocator };` and names the table as `mem::AllocatorFunctions`, so no name is bound twice in the file; `tests/run/std_mem/arena_only.cove`, a module that imports only `std::mem::arena`, names `arena::Allocator` and calls `allocate` and `free` on `a.allocator()` (it failed to compile before the change), and `main.cove` prints its result as one more row. `docs/std/mem.md` lists `Allocator` among the arena's names, `docs/std/README.md`'s errors rule says a module passes on every type its API returns, and CLAUDE.md's memory decision records it.
