# Memory and arenas

**Why.** `std::mem::arena` is Goose's data stack: one `mmap` reservation. It allocates by moving a pointer after one compare with the reservation's end, and frees by moving the pointer back. The research report `goose-performance` measured it against `malloc` and `free`:

| Work | std | Other | Measured in |
| --- | --- | --- | --- |
| binary trees | 5 to 12 times faster, 1.8 times less memory | `malloc` and `free` | research report `goose-performance`, 2026-11-21, Ryzen 9 7900 |
| eight million small vectors | 5.4 times faster | `malloc` and `free` | the same |

Every build checks the end. A request that does not fit prints what it asked for and the room left, then aborts. Code that must recover from a full arena allocates through `arena.allocator()`, which returns `OUT_OF_MEMORY` instead. Debug builds also check misuse with `assert`. A release build removes those `assert`s, since it defines `NDEBUG` by default ([building programs](../build/projects.md#coveproject)).

The compare costs nothing measurable on `make`. `make_n<T>(n)` gives room for `n` values. `copy_str` keeps a `Str`'s bytes for a symbol table keyed by `Str`.

| Work | std | Other | Measured in |
| --- | --- | --- | --- |
| `make` | 0.62 ns | the unchecked arena it replaced: 0.60 | plan `std-arena-additions`, 2026-12-06, Ryzen 9 7900 |
| `make`, a 16-byte node | 0.73 ns | Rust's bumpalo: 0.63 | [How std compares](../performance/results.md), default flags, each pair together |
| `make`, a 16-byte node | 0.70 ns | a plain C bump allocator: 0.82 | the same |
| `make_n`, 1 to 32 `uint32_t` | 0.73 ns, 0.10 ns more than the unchecked arena | bumpalo: 0.89; the C bump allocator: 0.82 | plan `std-arena-additions`, 2026-12-06, Ryzen 9 7900 |
| `copy_str` | about 0.2 ns more than an unchecked copy | an unchecked copy | the same |
| `copy_str`, an identifier | 1.65 ns | bumpalo's `alloc_str`: 2.52 | [How std compares](../performance/results.md), default flags, each pair together |

The 0.73 ns and 0.70 ns of `make` on a 16-byte node are a high reading: std took 0.61 to 0.64 ns in the page's other runs ([Limits](../performance/limits.md)).

`Allocator` is a context and a table of functions, called only when a container grows or is freed. Its methods call `mem::heap`, every container's default, directly, and any other allocator through its table after one compare ([std::mem](../std/mem.md)). Its functions take each block's alignment, so a container of 32-byte vectors or cache-line structs gets blocks aligned for them. `free` takes the block's size too, so an allocator with size classes needs no header. `mem::heap` calls `malloc` up to `malloc`'s alignment and `aligned_alloc` above it, one compare on the common path.

**Cost.** An arena allocation calls nothing: it is a subtract, a compare and a branch, an add, a mask and a store. A debug build adds a store and an `assert` that the top is not past the end. `make_n` adds a compare with a constant, and a builder's `push` a compare with the room it found at `start`.

**Not chosen.**

- An allocator trait with bounds: every container would be generic over its allocator, one copy per allocator type. The function table gives one copy.
- Blocks of `malloc`'s alignment only, with over-aligned element types rejected at compile time, and a `free` without the size, std's first form: the first module that needed either would have changed every allocator and container.
- No check of the arena's end in release builds, as std's first arena had: an allocation that skipped the guard wrote other memory silently, and the compare costs nothing measurable on `make`.
- An `Error` from every arena allocation: every `make<Node>()` would need a destructuring and a test. `arena.allocator()` gives that path.
