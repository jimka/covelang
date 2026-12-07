# Arena Additions — Implementation Plan

## Overview

`std::mem::arena` ([lib/std/mem/arena.cove](lib/std/mem/arena.cove)) gets two allocating methods and a check on its end in every build:

- **`a.make_n<T>(n)`**: room for `n` values of `T`, aligned for `T`, as `make<T>()` gives room for one.
- **`a.copy_str(s)`**: a copy of a `Str`'s bytes in the arena, returned as a `Str`. The compiler port keys its symbol tables by `Map<Str, V>` over arena bytes, since a map has no lookup by `Str` for `String` keys ([.agents/ssot/maps.md](.agents/ssot/maps.md)).
- **The reservation's end is checked in every build.** Today `alloc` checks it with an `assert` only ([lib/std/mem/arena.cove:91](lib/std/mem/arena.cove#L91)), so in a release build an allocation that skips the 1 MiB guard silently writes other memory. After this plan, every allocating method compares the request with the room left. A request that does not fit prints what it asked for and how much room was left, then aborts. `Builder<T>::push` gets the same check.

The check costs one subtract, one compare and one branch on the fast path. In this plan's measurements `make<Node>()` stays at 0.60 ns, level with Rust's bumpalo and with the unchecked arena of `main`. `make_n` runs faster than bumpalo and a plain C bump allocator. `copy_str` costs 0.2 ns more than an unchecked copy ([Addendum: Measurements](#addendum-measurements)). `bench/compare` gains two arena comparisons, and `docs/performance.md` their rows.

**Budget (hard):** 50 lines of code in `lib/std` (lines `git diff --numstat` adds that are neither blank nor only a comment, brace-only lines included; a changed line counts once), 100 with comments and blank lines. The prototype's diff has 46 and 91. Tests (`tests/std/`, about 110 lines), `bench/compare/` (about 190 lines) and the documents are outside the budget.

---

## Decisions Made by the User (2026-12-06)

The user answered this plan's questions on 2026-12-06 ("go with the recommendations"); where a section below still asks, this section decides.

- A request that does not fit aborts with the plan's message; `arena.allocator()` stays the path that returns `OUT_OF_MEMORY`.
- Zig is added to `bench/compare` by plan bench-compare-zig, so this plan adds a Zig row with `std.heap.ArenaAllocator` instead of a port (this replaces question 2).
- The implementer runs `cargo fetch` once with the network in `bench/compare/rust` to cache bumpalo; `Cargo.lock` then pins its checksum and later builds stay `--offline --locked`.
- **Benchmark figures:** each plan adds only its own rows to `docs/performance.md` and checks the figures it quotes against them; one full refresh of `docs/performance.md` runs at the end of the implementation stack, so no plan pastes a whole run.
- **Zig rows:** plan bench-compare-zig lands first; a plan that adds a `bench/compare` work also adds the Zig row where Zig's standard library has a counterpart, the fastest one by that plan's rule.

## Architecture Decisions

### Decisions made by the user (2026-12-06)

- These arena additions are planned in tier 1 (ROADMAP.md, "Completing tier 1").
- The performance standard, verbatim: "When doing new modules. We should always take a look at what's the fastest possible strategy out there, and try to hit parity or better. We compare performance against common implementations like we did when working on the simd pass." For the arena: compare its allocation speed with Zig's `ArenaAllocator` and `FixedBufferAllocator`, Rust's bumpalo and a plain bump allocator in C, and keep the guard fix cheap on the hot path, for example one compare against the reservation's end.
- Earlier choices are not fixed: "Don't treat those as 'fixed'. As long as we have good and performant results for the operations, it's fine." The release build's missing check was a plan choice of `plans/implemented/std-mem.md` ([.agents/ssot/memory.md](.agents/ssot/memory.md), Plan choices), so this plan replaces it.

### The arena keeps its shape; every allocating method checks the room left

The arena stays an upward bump over one reservation with an 8-aligned top, and keeps `mark`, `reset`, `grow_top`, `Builder<T>` and `allocator()`. The fix adds one compare to each allocating method, as bumpalo's fast path has one compare against its chunk's start.[^shape] The precedent for a check that leaves the hot path through an out-of-line call is `String::append`, whose growth is the exported `append_growing` ([.agents/ssot/strings.md](.agents/ssot/strings.md)).

| Method | Check | On failure |
| --- | --- | --- |
| `alloc(size)` | `size > _end - _top` | `overrun(1, size, ALIGNMENT)` |
| `alloc_aligned(size, align)`, `align > 8` only | `skip > room`, or `size > room - skip`, before the top moves | `overrun(1, size, align)` |
| `make<T>()` | through `alloc_aligned` | as `alloc_aligned` |
| `make_n<T>(n)` | `n > PTRDIFF_MAX / sizeof(T)`, a constant per `T`, then through `alloc_aligned` | `overrun(n, sizeof(T), alignof(T))` |
| `copy_str(s)` | through `alloc(s.len)` | as `alloc` |
| `grow_top(p, size)` | through `alloc` | as `alloc` |
| `Builder<T>::push(x)` | `_len == _cap` | `_arena.overrun(_len + 1, sizeof(T), alignof(T))` |

`_end - _top` is a multiple of 8, since both are 8-aligned, so a `size` that fits still fits once rounded up to 8, and the add that moves the top cannot overflow. The top therefore never passes `_end`, and the guard is left to catch writes past the end of the topmost allocation. `allocator()`'s functions keep their own checks, which return null with `OUT_OF_MEMORY` before `alloc_aligned` runs, so its check never fires there.

### A request that does not fit ends the program with a message

`Arena::overrun(count, size, align)` is a `[[noreturn]]`, `const`, out-of-line method. It flushes `stdout`, prints one line to `stderr` and calls `abort()`. It is exported, since the `inline` and generic copies call it (spec 7.5, 8.1), and its doc comment marks it internal, as `std::map` marks `NOT_FOUND` ([lib/std/map.cove:20](lib/std/map.cove#L20)). The line names the request and the room, which is `_end - _top` when it is called:

| Call | Line printed |
| --- | --- |
| `alloc(16)` with 8 bytes left | `arena: an allocation of size 16, aligned to 8, does not fit in the 8 bytes left` |
| `make<Wide>()`, `alignas(32)`, 8 bytes left below a multiple of 32 | `arena: an allocation of size 32, aligned to 32, does not fit in the 8 bytes left` |
| `make_n<int>((size_t)1 << 62)` on a fresh 1 MiB arena | `arena: an allocation of 4611686018427387904 elements of size 4, aligned to 4, does not fit in the 1048576 bytes left` |
| `alloc(1)` on a zero-initialized `Arena` | `arena: an allocation of size 1, aligned to 8, does not fit in the 0 bytes left` |

`count` of 1 prints the first form, any other `count` the second. Code that must recover from a full arena keeps using `arena.allocator()`, which reports `OUT_OF_MEMORY` and never aborts.[^abort] This changes "nothing aborts" of `plans/implemented/std-mem.md` (user decision 6, 2026-11-22) for the arena's own methods, so it is question 1 ([Questions for the User](#questions-for-the-user)).

### `make_n<T>(n)` returns uninitialized room, as `make<T>()` does

`make_n<T>(n)` is a generic method beside `make<T>()`, named as ROADMAP.md names it. It returns `T *`, uninitialized and aligned for `T`. `make_n<T>(0)` returns the top and takes no room, so the next allocation returns the same address. The overflow compare comes first, against a constant that clang folds per type, so `n * sizeof(T)` never wraps.[^make-n]

### `copy_str(s)` copies the bytes and adds no terminator

`copy_str` is an `inline` method: `alloc(s.len)`, then `memcpy` when `s.len != 0`, returning `(Str){ p, s.len }`. A `Str` whose `data` is null and whose `len` is 0 gives an empty `Str` at the top, as the rule for empty views requires ([docs/std/README.md](docs/std/README.md), Rules for every module). The copy is not null-terminated, as bumpalo's `alloc_str` and Zig's `dupe` are not; a caller that needs a C string builds a `String`.[^no-terminator]

`std::mem::arena` imports `std::string { Str }` and passes `Str` on, as a std module passes on the types its API returns ([.agents/ssot/memory.md](.agents/ssot/memory.md)). `std::libc::string` is then imported `as cstring`, since a file binds the module name `string` once.

### `Builder<T>` records its room at `start`

`Builder<T>` gets a field `_cap`, the elements that fit between `_data` and `_end`, computed once in `start` as `(size_t)(arena._end - (char *)data) / sizeof(T)`, a division by a constant. `push` compares `_len` with `_cap` and calls the arena's `overrun` when they are equal. The struct grows from three words to four.[^builder-cap]

### Comparisons in `bench/compare`, as every module since the SIMD pass

`bench/compare` gets `source/arena_test.cove`, with two works timed by `harness::measure` as the other comparisons are ([bench/compare/source/sort_test.cove](bench/compare/source/sort_test.cove)):

| Work | C | C++ | Rust |
| --- | --- | --- | --- |
| `Arena make<Node>`: a 16-byte node, linked to the previous one, reset every 1,024 | plain bump (`source/bump.h`) | `std::pmr::monotonic_buffer_resource` | bumpalo `Bump::alloc` |
| `Arena copy_str`: the 10,000 identifiers in turn, reset after each pass | plain bump and `memcpy` | `monotonic_buffer_resource` and `memcpy` | bumpalo `Bump::alloc_str` |

The plain bump allocator is C in a header of its own, `bench/compare/source/bump.h`, which `arena_test.cove` imports with `import c`, as `hash_test.cove` imports `rapidhash.h`; cove's build compiles it with std's flags. Zig is not a contender there: `bench/compare` has no Zig toolchain, and this plan's Zig figures come from C ports of Zig's fast paths ([Addendum: Measurements](#addendum-measurements)); whether to add one is question 2. bumpalo 3.20.4 joins the pinned crates.[^bumpalo]

---

## Public API

### `std::mem::arena` (`lib/std/mem/arena.cove`), added and changed

```cove
export { size_t, Allocator, Error, Str };    // Str added

impl Arena {
    T *make_n<T>(size_t n);                  // new
    inline Str copy_str(Str s);              // new
    [[noreturn]] void overrun(size_t count, size_t size, size_t align) const;    // new, internal
    // unchanged signatures, now checked in every build:
    inline void *alloc(size_t size);
    inline void *alloc_aligned(size_t size, size_t align);
}

struct Builder<T> {
    T *_data;
    size_t _len;
    size_t _cap;                             // new
    Arena *_arena;
}
```

---

## Internal Structure

The methods as the prototype has them, which the steps follow. `alloc`:

```cove
    inline void *alloc(size_t size) {
        char *p = self._top;

        // _end - p is a multiple of 8, so a size that fits still fits once rounded up, and the add cannot overflow.
        if (size > (size_t)(self._end - p)) {
            self.overrun(1, size, ALIGNMENT);
        }

        self._top = p + ((size + ALIGNMENT - 1) & ~(ALIGNMENT - 1));
        // the #ifndef NDEBUG store to _last stays as it is
        return p;
    }
```

`alloc_aligned`'s branch for `align > ALIGNMENT`:

```cove
            size_t skip = -(uintptr_t)self._top & (align - 1);
            size_t room = (size_t)(self._end - self._top);

            if (skip > room || size > room - skip) {    // before the top moves, so overrun reports the room as it was
                self.overrun(1, size, align);
            }

            self._top += skip;
```

`make_n`, `copy_str` and `overrun`:

```cove
    T *make_n<T>(size_t n) {
        if (n > (size_t)PTRDIFF_MAX / sizeof(T)) {    // a constant per T; above it n * sizeof(T) could wrap
            self.overrun(n, sizeof(T), alignof(T));
        }

        return self.alloc_aligned(n * sizeof(T), alignof(T));
    }

    inline Str copy_str(Str s) {
        char *p = self.alloc(s.len);

        if (s.len != 0) {    // memcpy needs a non-null source even for 0 bytes
            memcpy(p, s.data, s.len);
        }

        return (Str){ p, s.len };
    }

    [[noreturn]] void overrun(size_t count, size_t size, size_t align) const {
        fflush(stdout);

        if (count == 1) {
            fprintf(stderr, "arena: an allocation of size %zu", size);
        } else {
            fprintf(stderr, "arena: an allocation of %zu elements of size %zu", count, size);
        }

        fprintf(stderr, ", aligned to %zu, does not fit in the %zu bytes left\n", align,
                (size_t)(self._end - self._top));
        abort();
    }
```

`Builder<T>::start` and the new lines of `push`:

```cove
    static Builder<T> start(Arena *arena) {
        T *data = arena.alloc_aligned(0, alignof(T));

        return (Builder<T>){ data, 0, (size_t)(arena._end - (char *)data) / sizeof(T), arena };
    }

    // in push, after the existing assert of the top, in place of the overrun assert:
        if (self._len == self._cap) {
            self._arena.overrun(self._len + 1, sizeof(T), alignof(T));
        }
```

On a zero-initialized `Arena`, `_top` and `_end` are both null, so the room is `0` and any allocation of more than 0 bytes calls `overrun`.[^null-difference]

---

## Ordered Implementation Steps

1. **Imports, exports and comments** in [lib/std/mem/arena.cove](lib/std/mem/arena.cove):
    - Line 15: `import std::libc::string;` becomes `import std::libc::string as cstring;`. After it add `import std::libc::io;` (for `fflush`, `fprintf`, `stdout`, `stderr`), `import std::libc::stdlib;` (for `abort`) and `import std::string { Str };`.
    - Line 17: the export list becomes `export { size_t, Allocator, Error, Str };`, and the comment above it adds `arena::Str, the type copy_str takes and returns`.
    - Lines 6-7, the module comment: every build checks the reservation's end; debug builds also check misuse with `assert`, and `NDEBUG` removes those checks and `_last`.
    - Lines 30-31, `GUARD_SIZE`'s doc comment: drop "It catches only an overrun that touches it…"; say that allocation never passes the reservation's end, which every allocating method checks, so the guard catches a write past the end of the topmost allocation.
    - Check: `grep -n 'import std::libc::string;' lib/std/mem/arena.cove` prints nothing.
2. **`overrun`**: add the method of `## Internal Structure` to `impl Arena`, right after `make<T>()` (line 110), with a doc comment that starts with `Internal:` and says it prints the request and the room left, then aborts, and that it is exported because the allocating methods' copies call it (spec 7.5).
3. **`alloc` and `alloc_aligned`** (lines 88-107): replace `alloc`'s `assert` with the `if` of `## Internal Structure`, and `alloc_aligned`'s one-line skip with the `skip`/`room` block. Doc comments: `alloc` says it aborts through `overrun` when `size` does not fit; `alloc_aligned` that it aborts when the skip and `size` together do not fit.
4. **`make_n<T>` and `copy_str`**: add both between `make<T>()` and `overrun`, with the bodies of `## Internal Structure`. Doc comments: `make_n` returns room for `n` uninitialized `T` aligned for `T`, aborts through `overrun` when they do not fit, `n * sizeof(T)` past `PTRDIFF_MAX` included, and for `n` of 0 returns the top, which the next allocation also returns. `copy_str` returns a copy of `s`'s bytes, valid as `alloc`'s memory is, not null-terminated; an empty `s`, whose `data` may be null, gives an empty `Str` at the top.
5. **`Builder<T>`** (lines 181-210): the struct's doc comment says `push` appends after one compare with the room found at `start`; add `size_t _cap;      // the elements that fit between _data and the reservation's end` after `_len`; replace `start` and `push`'s second `assert` as `## Internal Structure` shows; `push`'s doc comment says it aborts through the arena's `overrun` when `x` does not fit, and that only debug builds check that nothing else was allocated since `start`.
    - Check: `grep -n 'debug builds only' lib/std/mem/arena.cove` prints only the asserts of `grow_top` and `push` about the latest allocation.
    - Check the budget: `git diff --numstat lib/std` and the code-line count of `## Verification` give at most 50 and 100.
6. **Tests** in [tests/std/source/mem/arena_test.cove](tests/std/source/mem/arena_test.cove): add the cases of `## Expected Behaviour`, each a `[[test]]` that runs in every build (no `test::debug_checks()` skip), with `test::expect_abort(<line>)` just before the statement that aborts. Add `Str` to the file's imports through `import std::string { Str };`. Run `cove test` in `tests/std` in debug, `--release` and `--release --cflag -UNDEBUG`.
7. **docs/std/mem.md**:
    - Line 76-78: the guard paragraph says every allocating method compares the request with the room left, in every build, and a request that does not fit prints one line, such as `arena: an allocation of size 16, aligned to 8, does not fit in the 8 bytes left`, then aborts; the guard catches a write past the end of the topmost allocation. `a.allocator()` stays the way to get `OUT_OF_MEMORY` instead; drop "and only it: its check assumes…".
    - The names table (line 86): `size_t`, `Error`, `Str`.
    - The functions table: `a.alloc(size)`'s cost becomes "inline; a subtract, a compare and a branch, an add, a mask, a store"; add rows for `a.make_n<T>(n)` (room for `n` `T`, uninitialized; `n` of 0 takes no room; a copy per type in each module; as `alloc_aligned` plus a compare with a constant; must use), `a.copy_str(s)` (a copy of the bytes, not null-terminated, as a `Str`; inline; as `alloc`, and `memcpy`; must use) and `a.overrun(count, size, align)` (internal: prints the request and the room left, then aborts; what the allocating methods call when a request does not fit). `b.push(x)`'s cost becomes "a copy; a compare, a store and an increment".
    - Line 115: "A release build checks nothing on the fast path" becomes: every build checks the reservation's end; a debug build also checks misuse with `assert`.
    - The misuse table: the rows "an allocation past the reservation" and "`push` past the reservation" become "prints the request and the room left, then aborts" in both columns.
    - Line 109, `bytes` of `0`: "none: any allocation of more than 0 bytes aborts".
8. **docs/rationale.md**, the standard library section: in the paragraph at line 1408, the arena allocates "by moving a pointer after one compare with the reservation's end", and the sentences on the release build say that every build checks the end and a request that does not fit aborts with a message, `arena.allocator()` returning `OUT_OF_MEMORY` instead; add `make_n` and `copy_str` in one sentence with their figures from `docs/performance.md`'s new rows, each figure naming its source as the paragraph's others do since commit d48e797a ("in [How std compares](performance.md#results)", or "in plan `std-arena-additions`'s measurements (2026-12-06, Ryzen 9 7900)" for a figure only the addendum has). In the cost paragraph (line 1410): "An arena allocation calls nothing: it is a subtract, a compare and a branch, an add, a mask and a store…". In "Not chosen" (line 1422), replace the capacity-check bullet with two: no check in release builds, as std's first arena had (an allocation that skipped the guard wrote other memory silently, and the compare costs nothing measurable on `make<Node>()`); and an `Error` from every allocation (every `make<Node>()` would need a destructuring and a test; `arena.allocator()` gives that path).
9. **docs/tour.md** line 474: after `arena.reset(mark)`, add that `arena.copy_str(s)` keeps a string's bytes in the arena. **docs/from-c.md**: after the arena row (line 190), add a row whose C column is "`strdup` into an obstack, or `obstack_copy`", whose Cove column is "`Str copy = arena.copy_str(s);`, `import std::mem::arena;`", and whose link is the rationale's standard library section, as the arena row's. **docs/std/map.md** line 148, "String keys": the bytes may live "in an arena of interned names, copied there with `arena.copy_str(s)`".
10. **bench/compare**, after reading [plans/implemented/std-benchmark-comparisons.md](plans/implemented/std-benchmark-comparisons.md):
    - `source/bump.h` (new, license header): a C bump allocator as C programs write one, `typedef struct Bump { char *base; size_t used; size_t cap; } Bump;` and `static inline void *bump_alloc(Bump *b, size_t size, size_t align)`, which aligns `used` up, aborts with `bump: out of memory` when `start > cap || size > cap - start`, and moves `used`.
    - `source/foreign.h`: declare `cxx_arena_nodes`, `cxx_arena_copy`, `rust_arena_nodes`, `rust_arena_copy`, each a `Loop`.
    - `source/arena_test.cove` (new): a `static Arena` reserved once with `Arena::reserve(GUARD_SIZE)` and a `static Bump` over one `malloc` of `GUARD_SIZE` bytes, both made by a `prepare` function the benchmarks and the test call first; `std_nodes`, `std_copy`, `c_nodes`, `c_copy`, two `[[bench]]` functions with three `harness::measure` pairs each, and a `[[test]]` that runs every loop of a work with `harness::run` and requires the same `in.result`. Each loop follows `## Expected Behaviour`'s definition of its result.
    - `cxx/compare.cpp`: `#include <memory_resource>`; the two loops over a `static` 1 MiB buffer and a `std::pmr::monotonic_buffer_resource(buffer, size, std::pmr::null_memory_resource())`, `release()` where the Cove loop resets.
    - `rust/src/lib.rs`: the two loops over a `thread_local!` `RefCell<Bump>` made once with `Bump::with_capacity(1 << 20)`, `reset()` where the Cove loop resets; nodes are `#[repr(C)] struct Node { next: *const Node, value: u64 }`.
    - `rust/Cargo.toml`: `bumpalo = "=3.20.4"` among the dependencies; run `cargo fetch` once in `bench/compare/rust` (it needs the network), which adds bumpalo to `Cargo.lock`; then `cargo build --offline --locked --release` must succeed.
    - Check: `cove test` in `bench/compare` passes, with `bench/compare/run.py`'s environment, before any benchmark.
11. **docs/performance.md**: run `make bench-compare` (heavy; under the project's memory guard and one heavy job at a time) and replace the results block with its output, pasted whole; the opening sentence's list of works adds arena allocation and string copies. The crates line comes from `Cargo.lock` and names bumpalo by itself.
12. **Records**:
    - [.agents/ssot/memory.md](.agents/ssot/memory.md): under Decisions, the user decisions of 2026-12-06 above, verbatim where quoted; under Plan choices, replace "and no capacity check in a release build" with this plan's choices: one compare per allocation in every build, `overrun`'s line and `abort()`, `make_n`'s overflow compare, `copy_str` without a terminator, `Builder`'s `_cap`.
    - [.agents/ssot/README.md](.agents/ssot/README.md), the Memory line: "`Arena` (one `mmap`, guard page, the end checked in every build, asserts)".
    - ROADMAP.md: the "The arena" item of "Completing tier 1" (line 59) says it is done, naming `plans/implemented/std-arena-additions.md`; the `std::mem` row (line 32) adds `make_n`, `copy_str` and the check.
    - NOTES.md: a row after the `std::mem` row (line 33), in its form: "`std::mem::arena`: `make_n`, `copy_str`, the end checked in every build", the link `[std-arena-additions.md](plans/implemented/std-arena-additions.md)`, and the branch `feature/std-arena-additions`.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `lib/std/mem/arena.cove` |
| Modify | `tests/std/source/mem/arena_test.cove` |
| Modify | `docs/std/mem.md` |
| Modify | `docs/rationale.md` |
| Modify | `docs/tour.md` |
| Modify | `docs/from-c.md` |
| Modify | `docs/std/map.md` |
| Create | `bench/compare/source/bump.h` |
| Create | `bench/compare/source/arena_test.cove` |
| Modify | `bench/compare/source/foreign.h` |
| Modify | `bench/compare/cxx/compare.cpp` |
| Modify | `bench/compare/rust/src/lib.rs` |
| Modify | `bench/compare/rust/Cargo.toml` |
| Modify | `bench/compare/rust/Cargo.lock` |
| Modify | `docs/performance.md` |
| Modify | `.agents/ssot/memory.md` |
| Modify | `.agents/ssot/README.md` |
| Modify | `ROADMAP.md` |
| Modify | `NOTES.md` |

---

## Expected Behaviour

All of these are unit tests in `tests/std/source/mem/arena_test.cove`, on a fresh arena from `Arena::reserve(1)` (1 MiB usable) unless a row says otherwise, and they pass in every build: debug, `--release`, `--release --cflag -UNDEBUG`, under UBSan and under QEMU. The prototype passed the first three and UBSan.

| Case | Result |
| --- | --- |
| `make_n<int>(3)`, then `make_n<int>(0)`, then `alloc(1)` | offsets 0, 16, 16: 12 bytes round up to 16, and `n` of 0 takes no room |
| then `make_n<Wide>(2)`, `Wide` with `alignas(32)` and 32 bytes | offset 32, a multiple of 32; the top at 96 |
| `copy_str` of a 5-byte local `"hello"`, then the local changed | the copy keeps `hello`, `len` 5, `data` differs from the local's; the top moved by 8 |
| `copy_str((Str){})` | `len` 0, `data` equal to `a.mark()`; the top does not move |
| `alloc(GUARD_SIZE - 8)`, then `alloc(8)` | both succeed: the last 8 bytes fit exactly |
| `alloc(GUARD_SIZE - 8)`, then `alloc(16)` | aborts: `arena: an allocation of size 16, aligned to 8, does not fit in the 8 bytes left` |
| `alloc(GUARD_SIZE - 8)`, then `make<Wide>()` | aborts: `arena: an allocation of size 32, aligned to 32, does not fit in the 8 bytes left` |
| `Arena z = {};`, then `z.alloc(1)` | aborts: `arena: an allocation of size 1, aligned to 8, does not fit in the 0 bytes left` |
| `make_n<int>((size_t)1 << 62)` | aborts: `arena: an allocation of 4611686018427387904 elements of size 4, aligned to 4, does not fit in the 1048576 bytes left` |
| a `Builder<uint64_t>` given `GUARD_SIZE / 8` pushes, then one more | the first 131,072 succeed; the next aborts: `arena: an allocation of 131073 elements of size 8, aligned to 8, does not fit in the 1048576 bytes left` |

The existing tests keep passing unchanged, `the_allocator_*` and `a_full_arena_reports_out_of_memory` included: `allocator()` still returns `OUT_OF_MEMORY` and never aborts.

The `bench/compare` loops write `in.result`, which the same-answer test compares:

- **nodes:** for `i` from 0 below `n`, allocate a node whose `next` is the previous node and whose `value` is `i`; after each 1,024th node, add the second-to-last node's `value` (`prev.next.value`) to a sum, reset the allocator and start a new chain. `in.result` is the sum.
- **copies:** for `i` from 0 below `n`, copy identifier `k`, where `k` counts 0, 1, … and wraps to 0 after `key_count - 1`, add the copy's first byte to a sum, and reset the allocator when `k` wraps. `in.result` is the sum. A wrapping counter rather than `i % key_count`, so no loop pays a division.

---

## Verification

- `cove test` in `tests/std` passes in debug, `--release` and `--release --cflag -UNDEBUG`, with the new tests running in all three.
- `make test`, the way the project runs it (through the memory guard), passes: it runs `tests/std` under UBSan and under QEMU for AArch64 and RISC-V 64, and `tests/project/test_vscode.sh`, which requires a doc comment on `make_n`, `copy_str`, `overrun` and `_cap`.
- Size: `git diff main -- lib/std | grep '^+' | grep -v '^+++' | grep -vE '^\+\s*$' | grep -vE '^\+\s*(//|/\*\*|\*)' | wc -l` prints at most 50, and the same without the last two filters at most 100.
- `grep -n 'not checked' docs/std/mem.md` prints no row about the reservation's end.
- `cove test` in `bench/compare` passes, and `make bench-compare` prints the two arena works in each table.
- `make docs` builds with `--strict`.

---

## Documentation Impact

- `docs/std/mem.md`: the guard paragraph, the names and functions tables, the release-build paragraph and the misuse table (step 7). The page's example program stays as it is.
- `docs/rationale.md`'s standard library section: why the check is there, its cost, and the two "Not chosen" bullets (step 8).
- `docs/tour.md`, `docs/from-c.md`'s C-patterns table and `docs/std/map.md`'s string keys (step 9).
- `docs/performance.md`: the new rows (step 11).
- No spec change: the arena is a library. No README change: its feature list names `std::mem` already.

---

## Potential Challenges

- **`[[noreturn]]` on a method:** the prototype compiled it with today's compiler, in a header copy and in generic copies; if a later compiler rejects it, stop and report rather than drop the attribute, since clang uses it to keep the call off the hot path.
- **Two imports named `string`:** `std::libc::string` must be imported `as cstring` before `import std::string { Str };`, or the build reports `'string' is already bound by another import in this file`.
- **`expect_abort` text:** the expected line must match the printed one exactly, and `overrun` flushes `stdout` first so test output stays in order.
- **Benchmark noise on `copy_str`:** its figure moved between 2.88 and 3.13 ns across runs, as did the contenders', since each copy is a call of glibc's `memcpy`; compare the pair figures of one run, not figures across runs.
- **`cargo fetch` needs the network once** (question 3): if the network is not available, stop at step 10 and report; do not drop the Rust contender.

---

## Critical Files

- [lib/std/mem/arena.cove](lib/std/mem/arena.cove): the module changed.
- [lib/std/string.cove](lib/std/string.cove): `String::append` and `append_growing`, the precedent for an out-of-line call from an `inline` fast path; `Str`.
- [lib/std/map.cove:20](lib/std/map.cove#L20): exported names marked internal.
- [lib/std/test.cove:355](lib/std/test.cove#L355): `expect_abort`, which the new tests use.
- [tests/std/source/mem/arena_test.cove](tests/std/source/mem/arena_test.cove): the tests extended.
- [bench/compare/source/sort_test.cove](bench/compare/source/sort_test.cove), [bench/compare/source/harness.cove](bench/compare/source/harness.cove), [bench/compare/cxx/compare.cpp](bench/compare/cxx/compare.cpp), [bench/compare/rust/src/lib.rs](bench/compare/rust/src/lib.rs): the comparison's shape, `keep` in each language, the identifiers.
- [plans/implemented/std-mem.md](plans/implemented/std-mem.md) and [plans/implemented/std-benchmark-comparisons.md](plans/implemented/std-benchmark-comparisons.md): the arena's design and the comparison's rules.
- [.agents/ssot/memory.md](.agents/ssot/memory.md), [.agents/ssot/strings.md](.agents/ssot/strings.md), [.agents/ssot/asserts.md](.agents/ssot/asserts.md).

---

## Non-Goals

- **A `Slice<T>` from `make_n`:** slices are std-slices' scope, planned in parallel; `make_n` returns `T *` as `make` does.
- **A `String` copied from a `Str`:** std-string-additions' scope.
- **Stable addresses beyond one arena:** std-segmented-list's scope.
- **An arena that grows by chaining reservations, as bumpalo and Zig's `ArenaAllocator` do:** one reservation of virtual memory, reserved large, stays the design; `overrun` reports exhaustion.
- **`try_` variants returning an `Error`:** `arena.allocator()` is that path; question 1 asks whether aborting is right.
- **Checking `grow_top`'s latest-allocation rule and `reset`'s mark in release builds:** they stay debug `assert`s, as documented; neither lets an allocation pass the reservation's end.
- **A Zig toolchain in `bench/compare`:** question 2.

---

## Questions for the User

1. **Should a request that does not fit abort, as planned, or return an `Error`?** Recommendation: abort with the message, and keep `arena.allocator()` as the path that returns `OUT_OF_MEMORY`. With aborting, the common call stays `Node *n = arena.make<Node>();`; with an `Error` it becomes `Node *n, Error e = arena.make<Node>();` and a test of `e` at every allocation. This changes "nothing aborts" (`plans/implemented/std-mem.md`, user decision 6, 2026-11-22) for the arena's own methods.
2. **Should `bench/compare` get a Zig toolchain, so Zig's arenas are measured rather than ported?** Recommendation: not in this plan. Zig 0.17.1 is a 57 MB toolchain that Ubuntu 24.04 does not package, and its two arenas are slower than std's in the C ports by margins (2.3 and 5.7 times on `make<Node>`) that Zig's own code generation is unlikely to close; one manual run of the scratch harness's `zig/contenders.zig` would confirm the ports, if you allow running the downloaded compiler.
3. **May the implementer run `cargo fetch` once with the network**, to cache bumpalo 3.20.4 for `bench/compare`? Recommendation: yes, or run it yourself in `bench/compare/rust`; after that every build stays `--offline --locked`.

---

## Addendum: Measurements

A scratch Cove project timed each loop with `std::bench::compare`, std's loop against one contender per pair, samples interleaved, in the release profile (`-O2`, LTO, no asserts, clang 20.1.2), on an AMD Ryzen 9 7900 under WSL2, 2026-12-06, against the prototype of this plan; "main" is a copy of today's arena in the same binary. Figures are ns per allocation, the median of 21 samples, from the last of five runs; the ratio is the contender's time ÷ std's in its own pair. Inputs: 16-byte nodes reset every 1,024; 1,024 random keys of 1 to 16 bytes, reset every 1,024 copies; `make_n<uint32_t>` of 1 to 32 elements, reset every 1,024.

| Work | std, checked | Contender | Contender's time | Ratio |
| --- | --- | --- | --- | --- |
| `make<Node>` | 0.62 | main's arena, unchecked | 0.60 | 0.976 |
| `make<Node>` | 0.61 | plain C bump, offset and capacity | 0.88 | 1.44 |
| `make<Node>` | 0.60 | plain C bump, unchecked | 0.54 | 0.901 |
| `make<Node>` | 0.60 | bumpalo 3.20.4 `alloc` (Rust 1.97) | 0.60 | 0.999 |
| `make<Node>` | 0.61 | `pmr::monotonic_buffer_resource` (clang++ 20, libstdc++ 13) | 2.20 | 3.62 |
| `make<Node>` | 0.60 | Zig 0.17.1 `FixedBufferAllocator`, C port, inlined | 1.37 | 2.26 |
| `make<Node>` | 0.60 | the same through a function-pointer table | 1.46 | 2.42 |
| `make<Node>` | 0.61 | Zig 0.17.1 `ArenaAllocator`, C port, inlined | 3.44 | 5.66 |
| `copy_str` | 3.11 | main's arena, `alloc` and `memcpy`, unchecked | 2.90 | 0.931 |
| `copy_str` | 3.10 | plain C bump and `memcpy` | 2.72 | 0.879 |
| `copy_str` | 3.10 | bumpalo `alloc_str` | 2.71 | 0.874 |
| `copy_str` | 3.10 | `pmr::monotonic_buffer_resource` and `memcpy` | 4.48 | 1.45 |
| `copy_str` | 3.10 | Zig `FixedBufferAllocator` `dupe`, C port | 2.71 | 0.869 |
| `copy_str` | 3.13 | Zig `ArenaAllocator` `dupe`, C port | 2.92 | 0.935 |
| `make_n<uint32_t>` | 0.73 | main's arena, `alloc_aligned`, unchecked | 0.63 | 0.858 |
| `make_n<uint32_t>` | 0.73 | plain C bump | 0.82 | 1.13 |
| `make_n<uint32_t>` | 0.73 | bumpalo `alloc_layout` | 0.89 | 1.21 |
| `make_n<uint32_t>` | 0.73 | Zig `FixedBufferAllocator`, C port | 1.56 | 2.13 |
| `make_n<uint32_t>` | 0.73 | Zig `ArenaAllocator`, C port | 4.16 | 5.67 |
| `Builder<uint64_t>::push`, 1,024 a round | 0.10 | main's builder, unchecked | 0.40 | 3.99 |

Across the five runs, `make<Node>` stayed at 0.59 to 0.62 against main's 0.59 to 0.68 and bumpalo's 0.59 to 0.61. `copy_str` ran 2.88 to 3.13, bumpalo 2.71 to 2.97 (in the three runs after its loops reused one `Bump`; of the two before, which made one per call, one measured 23 ns) and the plain C bump 2.72 to 3.10, and the gap to main's unchecked copy stayed 0.19 to 0.21 ns: the check, plus a load of `_end` after `memcpy`'s call. The checked builder vectorizes its stores, since the room bounds the loop, which the unchecked one did not.

- **The checked fast path** of `make<Node>()` is a load of `_end`, a subtract, a compare and a branch to the call of `overrun`, which clang places out of the loop: 4 instructions more than main's.
- **A combined compare in `make_n`**, `n > (_end - _top) / sizeof(T)` in place of the constant compare, measured 0.83 ns, since clang did not fold `alloc`'s check after it; the constant compare stays.
- **Zig's figures are C ports**, compiled by clang 20: `FixedBufferAllocator.alloc` (alignment by the pointer, then one compare of the new end) and the first-node path of `ArenaAllocator.alloc`, which in Zig 0.17.1 is thread-safe and pays an atomic add and a compare-and-swap per allocation. The Zig compiler itself was downloaded but not run in this session, so its own code generation, and whether it devirtualizes the `Allocator` table, was not measured. The scratch harness is at `/tmp/claude-1000/s/900594461387/scratchpad/plan-std-arena-additions-work/` (`zig/contenders.zig` holds the Zig contenders, unbuilt).

---

## Implementation Notes

- **Size.** `lib/std` adds 47 lines of code and 92 in all against the budget of 50 and 100; the prototype's diff had 46 and 91, and the audit's final round added one `assert`.
- **Drift, expected.** Plan std-slices, earlier on the stack, added `import std::slice { Slice };` and `Slice` to the arena's export list, and moved the line numbers the steps quote. `Str` joins the list beside `Slice` (`export { size_t, Allocator, Error, Slice, Str };`) and the comment above it names both; the other steps apply as written.
- **The test of the last 8 bytes** also checks that the top reaches `_end` exactly, reading the private field, as a test file may.
- **Work names.** The two works are named `Arena make, 16-byte node` and `Arena copy_str, identifier`, not `Arena make<Node>`: a `<Node>` in a Markdown table cell of `docs/performance.md` would be read as an HTML tag.
- **Zig rows.** Each work has two Zig rows, `FixedBufferAllocator` and `ArenaAllocator`, both through `std.mem.Allocator` (`create`, `dupe`): the plan's user decisions name both for the arena (Architecture Decisions, and `ArenaAllocator` explicitly in place of a port), while the comparison's general rule ([.agents/ssot/benchmarks.md](../../.agents/ssot/benchmarks.md)) asks for one row per work, the fastest. `FixedBufferAllocator` is the fastest; `ArenaAllocator` is kept as the decision names it. `ArenaAllocator` runs over `std.heap.page_allocator`, reset with `.retain_capacity`, so after its first pass it asks the page allocator for nothing. `foreign.h` declares the four Zig loops beside the C++ and Rust ones, which the plan's step 10, written before Zig joined, does not list.
- **Same-answer counts.** `allocates_alike` runs every loop with n of 1, 1,024, 5,000 and 20,001: below one chain, one chain, several chains, and more than two passes over the 10,000 identifiers.
- **`docs/performance.md`.** By the stack's rule (Decisions Made by the User, Benchmark figures), only the ten arena rows of each table, the intro's list of works and the Contenders table changed; the plan's step 11 asked for the whole run to be pasted, which the user's later decision replaces.
- **The rationale's cost sentence** says a debug build adds a store and an `assert`, as before: the `assert` that the top is not past the end stays (Audit final-round fixes, below), while the compare with the room is the check every build makes.
- **[.agents/ssot/memory.md](../../.agents/ssot/memory.md)**: the 2026-11-22 decision's "the overrun and latest-allocation checks are `assert`s" is kept, with a note that the overrun check is in every build since 2026-12-06.
- **Audit round 1 fixes.** Invariant restored: every cost cell of `docs/std/mem.md` names the operations its method's code runs, and every figure the rationale gives for the check compares the arena with and without it. `alloc_aligned`, `grow_top` and `Builder<T>::start` had kept their costs from before the check, since step 7 named only `alloc` and `push`; their cells now include the compare (and `start` the division that finds `_cap`), and the rationale's "costs nothing measurable" is limited to `make`, with the addendum's figures against the unchecked arena for `make`, `make_n` and `copy_str`. The only readers are the documents; no code changed. `make_n`'s row said `n` of 0 takes no room, which is wrong for `alignof(T) > 8`, where the top moves to the alignment; it now says what the doc comment says. The header's crates line of `docs/performance.md` names bumpalo 3.20.4, marked as in the `Arena` rows' run, since `run.py` prints every crate of `Cargo.lock` and the rest of the header is the earlier run's. The 2026-11-22 decision in `.agents/ssot/memory.md` notes that `alloc`'s missing capacity check changed on 2026-12-06.
- **Audit final-round fixes.** Invariant restored: a debug build stops at the first allocation whose top is past the reservation's end, as the `assert` this plan replaced did with its `p <= self._end` half. The plan's Internal Structure dropped that half, since its Non-Goals took `reset`'s mark to be checked by an `assert` of its own, which `reset` never had; a `reset` to a mark of another arena lying above this one's end made the room `_end - p` negative, read as a huge `size_t`, so the new compare let the allocation through in every build. `alloc` keeps `assert(p <= self._end)` before the compare, the only reader of the top it guards; release builds stay as the plan has them, a misuse row in `docs/std/mem.md` says so, and the test `a_top_past_the_end_is_caught`, written first and seen failing, runs in debug builds. `lib/std` grows by one line to 47 code lines and 92 in all, and step 5's check of `debug builds only` now prints three asserts, this one, `grow_top`'s and `push`'s. Two sentences of `docs/std/mem.md` that step 7 did not name are corrected: the arena passes on `Str` too, and `allocator()` reports `OUT_OF_MEMORY` instead of aborting.
- **Audit round 4 fixes.** Invariant restored: the rationale's cost of an arena allocation names what a debug build adds, a store and the `assert` the final round kept; the note on that sentence above says the same. The test of a top past the end orders the two arenas by their addresses as `uintptr_t`, since `<` on pointers into two different mappings is undefined in C. The audit stopped at its fourth round, past the cap of three, after these fixes, which a reviewer did not see again: the arena tests passed in debug, `--release` and `--release --cflag -UNDEBUG` after them, and the guarded `make test` (549 passed, 0 failed, 0 skipped) ran on the tree just before them.
- **`cargo fetch`** ran once in `bench/compare/rust`, with the user's approval, and pinned bumpalo 3.20.4 in `Cargo.lock`; every build after it ran `--offline --locked`.
- **Results.** `make PROFILE=release bench-compare` (2026-12-07, Ryzen 9 7900): at default flags `make` gives a node in 0.63 ns against bumpalo's 0.64 (ratio 1.02), the C bump allocator's 0.85 (1.34), `monotonic_buffer_resource`'s 2.32 (3.65), Zig's `FixedBufferAllocator`'s 1.37 (2.16) and `ArenaAllocator`'s 4.05 (6.4), and the x86-64-v3 table agrees within 0.01 ns. `copy_str` is level with bumpalo at default flags (2.81 against 2.81) and ahead of the C bump allocator (1.08), `monotonic_buffer_resource` (1.71) and both Zig allocators (1.51, 2.24); with x86-64-v3, bumpalo's `alloc_str` takes 0.815 of its time (2.45 ns against 3.00) and the C bump allocator 0.872, as the plan's addendum measured (0.874 and 0.879): the copy is a call of glibc's `memcpy` on every side; the addendum attributes its 0.2 ns gap at default flags to the check and a load of `_end` after the call, and the larger gap with x86-64-v3, 0.55 ns, where std's own copy got slower (3.00 against 2.81 at default flags), is not explained here: a question for the stack's report.

## Notes

[^shape]: Alternatives measured or read and not taken: a downward bump, as bumpalo's, has the same one compare and would reverse `grow_top`'s and `Builder`'s direction of growth; a guard as large as the largest request cannot close the gap, since many small allocations that are never written can walk the top past any guard; a release-build check only on sizes above `GUARD_SIZE` misses the same walk. The single compare against `_end` closes every case and measured free on `make<Node>()`.

[^abort]: An `Error` from `alloc` would make every `Node *n = arena.make<Node>();` a destructuring and a test (`Node *n, Error e = arena.make<Node>(); if (e.failed()) …`), and the arena exists for allocation that cheap; returning null would leave callers writing through a null pointer plus an offset, which is not caught for large offsets; `__builtin_trap()` would save the call but print nothing, against the rule that the user is told what happened. bumpalo's `alloc` also ends the program when no memory is left (it panics with `out of memory`), and offers `try_alloc`; Zig's allocators return `error.OutOfMemory`.

[^make-n]: Without the compare, `make_n<uint64_t>((size_t)1 << 61)` would wrap `n * 8` to 0, pass `alloc`'s check and return the top for a caller that then writes far past it. `PTRDIFF_MAX` bounds the size because the room `_end - _top` is a `ptrdiff_t` and never exceeds it, so a request above it cannot fit anyway. The name follows ROADMAP.md and `make<T>()`; C++'s `_n` suffix (`copy_n`, `fill_n`) means the same count.

[^no-terminator]: A terminator would cost one store per copy and 8 bytes of room whenever the length is a multiple of 8, for every key of a symbol table, which never passes them to C; std's rule is to pay only for what is used. `String`, always null-terminated, is the type for text bound for C.

[^builder-cap]: Without `_cap`, the check would divide the room by `sizeof(T)` on every push, or keep a pointer to the end, which is the same word. A `Builder` is a local of the function that fills it, so the fourth word costs no memory that lasts.

[^null-difference]: The difference of two null pointers is 0 in clang, and C2y defines it so (N3322); the `assert` it replaces computed the same difference, and UBSan's run of the prototype's tests reported nothing.

[^bumpalo]: bumpalo is the arena crate Rust code reaches for, and its version 3.20.4 needs Rust 1.71.1, so the toolchain `1.89` of the Rust LLVM 20 column builds it. Its dependencies are optional and stay off. The plan's measurements built it from its crate file as a path dependency, offline; `bench/compare` needs it in cargo's cache, as its other crates are, which takes one `cargo fetch`.
