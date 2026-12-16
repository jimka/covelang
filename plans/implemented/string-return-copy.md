---
depends-on: [posix-raw-hover-docs]
---

# `String` returns and `reserve` — Implementation Plan

## Overview

Plan std-path-normalize-speed left two `String` costs open ([plans/implemented/std-path-normalize-speed.md:354](plans/implemented/std-path-normalize-speed.md#L354)): a `String` returned by value reaches the caller in 1-, 2- and 4-byte pieces that the caller reads back as 8 bytes, and a `String::reserve` and `free` pair costs far more than `malloc` and `free`. This plan finds where both come from, keeps the copy, and makes the allocation path cheaper:

- **`Allocator`'s methods call `mem::heap`'s functions directly** ([lib/std/mem.cove:249](lib/std/mem.cove#L249), [276](lib/std/mem.cove#L276), [298](lib/std/mem.cove#L298)). Every other allocator still goes through its table.
- **`String::reserve` and `Builder::reserve` store `_alloc` as one 8-byte word** ([lib/std/string.cove:615](lib/std/string.cove#L615), [1196](lib/std/string.cove#L1196)) instead of `_alloc |= 1`, which clang compiles to a 1-byte `or`.
- **`String::reserve` copies only the bytes in use** out of the inline buffer and writes the terminator itself ([lib/std/string.cove:603](lib/std/string.cove#L603)), so reserving on an empty string calls no `memcpy`.

In the prototype, a `String::make`, `reserve` and `free` of eight lengths went from 88.3 to 63.8 ns, where `malloc` and `free` take 44.7 ns. `bench/compare`'s `path::normalize` row went from 222–224 to 182–183 ns ([Addendum: Measurements](#addendum-measurements)). The API, `String`'s 32-byte layout and every result stay. Cove's lowering of return values stays too: removing the copy saved no measurable time.

**This plan is written against commit `d6afa76a`**, the tip of `feature/posix-raw-hover-docs`. Every line number below is that commit's.

**Budget: 15 lines of code, net, in `lib/std/mem.cove` and `lib/std/string.cove` together**, counted by the formula in `## Verification`: lines that are not blank and not comment-only, closing-brace lines included. The prototype adds 9 (mem.cove 71 → 77, string.cove 505 → 508). Tests, the benchmark and documents are outside the budget.

---

## Architecture Decisions

### The return copy stays: no lowering change and no compiler flag

The copy comes from two things together, neither of them `String`'s layout:[^copy-origin]

1. **Cove's lowering copies the `String`.** `return out, e;` becomes `{ struct String cove_v0__ = out; …; return (struct f__ret){ cove_v0__, cove_v1__ }; }` ([src/backend/c_statements.cpp:94](src/backend/c_statements.cpp#L94)), and `String clean, Error e = f();` copies the call's `._0` into `clean`. Clang leaves out such a copy only for a named local returned on every path. After LTO inlines `normalize`, one 32-byte copy from `out` to `clean` remains, since both have their address taken.
2. **An LLVM x86 pass splits that copy.** X86AvoidStoreForwardingBlocks breaks a 16-byte copy into 8-, 4-, 2- and 1-byte pieces when narrower stores to the source come just before it. A `String` has three such stores: `_tag`'s 1-byte store, `append_byte`'s 2-byte store, and the 1-byte `or` of `_alloc |= 1`. The caller's next 8-byte read of `_ptr` or `_cap` then spans several pieces. The processor cannot forward those, so the read waits until the stores reach the cache. That wait is a *store-forwarding stall*.

The plan keeps the copy, since removing it measured no gain. A prototype of the lowering that leaves out both copies cut the stalls from 62 to 11 per 8 calls, but `normalize`'s time stayed within its spread from code layout. Turning the pass off (`-mllvm -x86-disable-avoid-SFB`) moved the stalls into the copy itself, with no change in time either. These stalls overlap other work.[^copy-cost] The plan records the finding in the ssot and the `std::string` guide, so it is not investigated again.

### `Allocator`'s methods call the heap directly

`allocate`, `resize` and `free` compare `self` with `&heap`. On a match they call the heap's function by name, else the table's function as today. A container's `alloc ?? &mem::heap` then reaches `malloc`, `realloc` and `free` with no indirect call, and LTO inlines the heap's functions. Every other allocator pays one compare and a branch.[^where-time]

The heap's three functions become exported and named with `_`: `_heap_allocate`, `_heap_resize` and `_heap_free`. The methods are `inline`, so a copy of each body goes into `mem`'s header, and that copy cannot call a `static` function. The precedent is `String::_append_growing` ([lib/std/string.cove:704](lib/std/string.cove#L704)), an exported `_` function that `append`, inline in other modules, calls. Comparing an interface pointer with one known instance has no precedent in std.[^no-precedent] The methods call the functions by name rather than through `heap.functions`, which only LTO would turn into a direct call.[^by-name]

### `reserve` stores `_alloc` as one word

`String::reserve` and `Builder::reserve` read `uintptr_t alloc = self._alloc & ~(uintptr_t)1;` before `list::_grow` and store `self._alloc = alloc | 1;` after it. The `_grow` call might change `_alloc` as far as clang can tell, so clang must store the whole word and cannot shrink it to a 1-byte `or`.[^or-stall] The `alloc` local also replaces the expression each `_grow` call spells today.

### `String::reserve` copies the bytes in use, then writes the terminator

`String::reserve` passes `len`, not `len + 1`, to `_grow`, and writes `block[len] = '\0'` after a successful growth. From inline bytes, `_grow` copies only `len` bytes, and none for an empty string ([lib/std/list.cove:109](lib/std/list.cove#L109)). On the heap, `_grow` resizes the block, which keeps its terminator, and writing it again is harmless. `Builder::reserve` already passes the text's length without a terminator ([lib/std/string.cove:1185](lib/std/string.cove#L1185)).

### A std benchmark measures the allocation path

`tests/std/source/string_test.cove` gets `[[bench]] void reserves_and_frees_against_malloc()`. It compares `String`'s `reserve` and `free` of eight lengths with `malloc` and `free` of the same sizes, by `bench::compare`, as `format_int_against_snprintf` does ([tests/std/source/fmt_test.cove:1386](tests/std/source/fmt_test.cove#L1386)). The lengths are those of `bench/compare`'s normalize paths, seven of them past the inline bytes.

### `docs/performance/results.md` gets new `path::normalize` rows only

The four `path::normalize, 8 paths` rows come from a run of their own, as plan std-path-normalize-speed did for the same rows. The rest of the page stays the full run of 2026-12-10.[^other-rows]

---

## Internal Structure

`Allocator`'s methods, in `impl Allocator` of `lib/std/mem.cove`. The blank line after each `assert` is required: `tools/style_check.py` wants one before a statement that spans lines.

```cove
    inline (void *, Error) allocate(size_t size, size_t align) const {
        assert(align != 0 && (align & (align - 1)) == 0);    // a power of two; debug builds only

        void *p = self == &heap ? _heap_allocate(nullptr, size, align)
                                : self.functions.allocate(self.context, size, align);
        …    // the rest as today
    }

    inline (void *, Error) resize(void *p, size_t old_size, size_t new_size, size_t align) const {
        assert(align != 0 && (align & (align - 1)) == 0);    // a power of two; debug builds only

        void *resized = self == &heap ? _heap_resize(nullptr, p, old_size, new_size, align)
                                      : self.functions.resize(self.context, p, old_size, new_size, align);
        …    // the rest as today
    }

    inline void free(void *p, size_t size, size_t align) const {
        if (self == &heap) {
            _heap_free(nullptr, p, size, align);
        } else {
            self.functions.free(self.context, p, size, align);
        }
    }
```

The middle of `String::reserve`, from `size_t len = self.len();` to the final `return`:

```cove
        size_t len = self.len();
        size_t held = (self._alloc & 1) != 0 ? self._cap + 1 : 0;
        uintptr_t alloc = self._alloc & ~(uintptr_t)1;

        // Inline (held 0), _grow copies the bytes into a new block; on the heap, it resizes it, terminator and all.
        char *block, Error e = list::_grow((const Allocator *)alloc, self.data_mut(), len, held, capacity + 1,
                                           sizeof(char), alignof(char));

        if (e.failed()) {
            return e;
        }

        // (today's two-line comment about _ptr, _len and _cap, unchanged)
        block[len] = '\0';
        self._ptr = block;
        self._len = len;
        self._cap = capacity;
        self._alloc = alloc | 1;    // one 8-byte store: a 1-byte `or` would hold up the next 8-byte read of _alloc
```

---

## Ordered Implementation Steps

1. **`lib/std/mem.cove`.**
    - Rename `heap_allocate` ([line 102](lib/std/mem.cove#L102)), `heap_resize` ([line 128](lib/std/mem.cove#L128)) and `heap_free` ([line 155](lib/std/mem.cove#L155)) to `_heap_allocate`, `_heap_resize` and `_heap_free`, and drop `static` from each. Re-indent `_heap_free`'s second parameter line under the first parameter. Update the table at [line 161](lib/std/mem.cove#L161) to `{ _heap_allocate, _heap_resize, _heap_free }`; the table stays `static`.
    - Add to the end of each of the three doc comments, after its `Cost:` paragraph and a blank comment line: `Named with '_', since `Allocator`'s methods, inline in other modules, call it for `mem::heap`.` This follows [lib/std/string.cove:704](lib/std/string.cove#L704).
    - Change the bodies of `allocate`, `resize` and `free` as `## Internal Structure` shows.
    - Change the `Cost:` paragraph of `allocate` ([line 247](lib/std/mem.cove#L247)) and `resize` ([line 274](lib/std/mem.cove#L274)) to: "A compare and a call, direct for `mem::heap` and indirect for any other allocator, then a test, and a debug `assert` of the power of two." Change `free`'s ([line 296](lib/std/mem.cove#L296)) to: "A compare and a call, direct for `mem::heap` and indirect for any other allocator."
    - Check: `grep -n 'heap_allocate\|heap_resize\|heap_free' lib/std/mem.cove` shows only `_heap_` names. `python3 tools/style_check.py lib/std/mem.cove` prints nothing.
2. **`lib/std/string.cove`.**
    - `String::reserve` ([lines 599-615](lib/std/string.cove#L599)): replace the lines from `size_t len = self.len();` to `self._alloc |= 1;` with the snippet of `## Internal Structure`. Keep the existing two-line comment before `self._ptr = block;`.
    - Its `Cost:` paragraph ([lines 587-588](lib/std/string.cove#L587)): replace "a copy of the inline bytes when leaving inline" with "a copy of the bytes in use when leaving inline".
    - `Builder::reserve` ([lines 1183-1196](lib/std/string.cove#L1183)): after the `size_t held = …;` line, add `uintptr_t alloc = self._alloc & ~(uintptr_t)1;`. Pass `(const Allocator *)alloc` as `_grow`'s first argument, wrapping the call as `String::reserve`'s is wrapped. Replace `self._alloc |= 1;` with `self._alloc = alloc | 1;    // one 8-byte store, as in String::reserve`.
    - Check: `grep -n '_alloc |= 1' lib/std/` finds nothing. `python3 tools/style_check.py lib/std/string.cove` prints nothing.
3. **`tests/std/source/mem_test.cove`.** After `heap_allocates_and_resizes_with_a_copy` ([line 21](tests/std/source/mem_test.cove#L21)), add `[[test]] void a_copy_of_the_heap_allocates_through_its_table()`. It declares `Allocator copy = mem::heap;`, then repeats that test's steps through `const Allocator *heap = &copy;`, which takes the indirect path.
4. **`tests/std/source/string_test.cove`.**
    - After `reserve_is_exact_above_the_capacity` ([line 503](tests/std/source/string_test.cove#L503)), add `[[test]] void reserve_terminates_an_empty_string()`: `String s = {};`, `test::succeeded(s.reserve(30));`, then `len()` is 0, `capacity()` is 30 and `test::equal_c_text(s.data(), "")`; `s.free();`.
    - After the two `find` benchmarks ([line 453](tests/std/source/string_test.cove#L453)), add the benchmark below, with its comment. `malloc` and `free` come from the file's `import std::libc::stdlib;`.

        ```cove
        // String::make, reserve and free of eight lengths, seven past the inline bytes, against malloc and free of the
        // same sizes: what std's allocation path adds to C's. The lengths are those of bench/compare's normalize paths.
        [[bench]] void reserves_and_frees_against_malloc() {
            size_t lengths[8] = { 26, 32, 24, 18, 49, 36, 27, 35 };
            bench::keep(lengths);
            bench::Bench b = bench::compare("String reserve and free, 8 lengths", "malloc and free, 8 lengths");

            for (size_t n = b.next(); n > 0; n = b.next()) {
                if (b.variant() == 0) {
                    for (size_t i = 0; i < n; i++) {
                        for (size_t k = 0; k < 8; k++) {
                            String s = {};
                            Error e = s.reserve(lengths[k]);
                            bench::keep(s.data());
                            bench::keep(&e);
                            s.free();
                        }
                    }
                } else {
                    for (size_t i = 0; i < n; i++) {
                        for (size_t k = 0; k < 8; k++) {
                            char *p = (char *)malloc(lengths[k] + 1);
                            bench::keep(p);
                            free(p);
                        }
                    }
                }
            }
        }
        ```

    - Check: in `tests/std`, `cove test --filter mem_test` and `cove test --filter string_test` pass in debug and with `--release --cflag -UNDEBUG`.
5. **Check the machine code once.** In a scratch project outside the repository, with `COVE_HOME` the worktree's `lib/`, write a `[[gnu::noinline]] size_t one(size_t len)` that makes a `String`, reserves `len`, reads `capacity()` and frees it, and a `main` that calls `one((size_t)argc + 30)`. Build it with `cove build --release`. `objdump -d` must show no `orb $0x1` anywhere, and `main__one` must call `free@plt` directly beside its `call *` for other allocators. Record both in `## Implementation Notes`, and commit nothing from it.
6. **Measure.** One measurement at a time, under the session's heavy-work lock if one is in use.
    - In `tests/std`: `cove test --bench --filter reserves_and_frees_against_malloc`. Expect about 64 ns for `String` against about 45 for `malloc`. Run it once more with `COVE_HOME` set to a copy of `lib/` from `d6afa76a`, plus the benchmark: about 88 ns. Above 70 ns with the change, stop and report.
    - In `bench/compare`: the `normalizes_paths` benchmark, with every variant of `make bench-compare`, as plan std-path-normalize-speed's Implementation Notes describe: a scratch script imports `bench/compare/run.py` and runs its `main()` with `--filter normalizes_paths` added to each `cove test --bench`, and `--filter file_system_works_alike` to each `cove test --release`. Set `ZIG=/opt/zig/build/stage3/bin/zig` and a `PKG_CONFIG_PATH` naming a `build/simdutf/lib/pkgconfig`. The same-answer test must pass. In `docs/performance/results.md`, replace the two `path::normalize, 8 paths` rows of each table ([lines 109-110](docs/performance/results.md#L109) and [lines 370-371](docs/performance/results.md#L370)) with this run's, as printed. Record every figure of the four rows in `## Implementation Notes`, and say in the commit message that the rows come from a run of their own.
7. **Documents.** Make the changes of `## Documentation Impact`, `make api-docs` among them.
8. **Build and test.** `make`, `make lint`, then `make test` through the guarded wrapper (the user's guarded-test rule), never two heavy runs at once.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `lib/std/mem.cove` |
| Modify | `lib/std/string.cove` |
| Modify | `tests/std/source/mem_test.cove` |
| Modify | `tests/std/source/string_test.cove` |
| Modify | `docs/std/mem.md` |
| Modify | `docs/std/string.md` |
| Modify | `docs/performance/results.md` |
| Modify | `docs/api/` (regenerated by `make api-docs`) |
| Modify | `.agents/ssot/memory.md` |
| Modify | `.agents/ssot/strings.md` |

---

## Expected Behaviour

Every case is unit-testable in `tests/std` unless marked otherwise.

| Case | Result |
| --- | --- |
| `&mem::heap`: allocate 16 bytes, write `"heap"`, resize to 1024 | the text kept; freed without error (existing test) |
| `Allocator copy = mem::heap;`, the same steps through `&copy` | the same result, through the table |
| `&mem::heap`, allocate 100 bytes aligned to 64, resize to 100,000 | both blocks 64-aligned, text kept (existing test) |
| `&mem::failing`: allocate, resize | null and `OUT_OF_MEMORY` (existing test) |
| A `String` on an arena's allocator grows past the arena | `OUT_OF_MEMORY`, string unchanged (existing tests near [string_test.cove:707](tests/std/source/string_test.cove#L707)) |
| `String s = {}; s.reserve(30)` | success; `len()` 0, `capacity()` 30, `data()` is `""` |
| `"abc"`, then `reserve(100)` | `capacity()` 100, `data()` is `"abc"` (existing test) |
| `reserve(SIZE_MAX)` or `reserve(PTRDIFF_MAX)` | `OUT_OF_MEMORY`, string unchanged (existing test) |
| `Builder` growth from a caller's buffer, then `finish()` | the same text as today (existing builder tests) |
| A release build of a `make`, `reserve`, `free` sequence (manual, step 5) | no `orb $0x1`; a direct `call` of `free@plt` |
| `reserves_and_frees_against_malloc` (manual, step 6) | about 64 ns for `String`, about 45 for `malloc`; 88 before |
| `bench/compare` `path::normalize, 8 paths` (manual, step 6) | about 182 ns at the default flags, from about 222 |

---

## Verification

- `make` and `make lint` pass.
- **Size.** Count the lines of `lib/std/mem.cove` and `lib/std/string.cove` that are not blank and not comment-only, before and after: `grep -cvE '^\s*(//|/\*|\*|$)' <file>`. At `d6afa76a` they are 71 and 505. The two differences add up to at most 15.
- In `tests/std`, `cove test` passes in debug and with `--release --cflag -UNDEBUG`. The prototype passed all 485 tests in both.
- `python3 tools/style_check.py lib/std/mem.cove lib/std/string.cove` prints nothing. `python3 tools/docs/gen_api.py --doc-format build/release/cove std::mem std::string` prints nothing, after `make PROFILE=release`.
- Step 5's disassembly shows no `orb $0x1` and a direct `free@plt` call.
- Step 6's figures are near the expected ones.
- `make api-docs`, then `python3 tools/docs/gen_api.py --check build/release/cove` finds `docs/api/` current.
- `make test` passes, through the guard. Its UBSan, AArch64 and RISC-V 64 runs of `tests/std` cover the new paths there.
- `make docs` builds with `--strict`.

---

## Documentation Impact

No language rule, public signature or feature changes, so the spec, tour, `from-c.md`, rationale and README stay.

- **`docs/std/mem.md`**, the paragraph after the heap's table ([lines 149-150](docs/std/mem.md#L149)): keep its sentence, then add: "`Allocator`'s methods call `mem::heap`'s functions directly, not through its table, so the heap, every container's default, costs no indirect call, and with LTO its functions are inlined. Any other allocator pays one compare before its indirect call. With the changes to `String::reserve` of the same plan, `reserve` and `free` of a `String` at eight lengths went from 88 to 64 ns, against 45 ns for `malloc` and `free` (plan `string-return-copy`, 2026-12-16, Ryzen 9 7900)."
- **`docs/std/string.md`**, after the bullet that ends "`reserve(n)` stays exact." ([line 134](docs/std/string.md#L134)), two bullets:
    - "`reserve` and `Builder::reserve` store `_alloc` as one 8-byte word. Written as `_alloc |= 1`, the store became a 1-byte `or`. The next 8-byte read of `_alloc`, in `len()` or `free()`, then had to wait until that byte reached the cache, since the processor cannot pass a narrower store's bytes to a wider read. `String::reserve` also copies only the bytes in use out of the inline buffer and writes the terminator itself, so reserving on an empty string calls no `memcpy`. With `mem::heap` called directly ([std::mem](mem.md)), `path::normalize` of `bench/compare`'s eight paths went from 222 to 182 ns (plan `string-return-copy`, 2026-12-16, Ryzen 9 7900)."
    - "A `String` returned with other values, as in `(String, Error)`, is copied on its way to the caller. Clang's x86 backend splits that copy around the string's last 1- and 2-byte stores, so the caller's first 8-byte reads of it wait for those stores. A prototype without the copy removed most of these waits but no measurable time, so the lowering stays (plan `string-return-copy`)."
- **`docs/performance/results.md`**: the four `path::normalize` rows, step 6.
- **`docs/api/`**: `make api-docs`, for the new `Cost:` lines and the moved source lines. The `_heap_` functions are internal, so the reference leaves them out.
- **`.agents/ssot/memory.md`**, `## Plan choices` ([line 15](.agents/ssot/memory.md#L15)), at the end of its first paragraph: "From plan `string-return-copy` (2026-12-16), not the user's: `Allocator`'s `allocate`, `resize` and `free` compare `self` with `&heap` and call `_heap_allocate`, `_heap_resize` and `_heap_free` by name, the table only for other allocators; the three are exported and named with `_`, since the inline methods, copied into other modules, call them."
- **`.agents/ssot/strings.md`**, `## Plan choices` ([line 9](.agents/ssot/strings.md#L9)), a new last paragraph: "Plan choices of `plans/implemented/string-return-copy.md` (2026-12-16), not the user's and open to change: `String::reserve` and `Builder::reserve` store `_alloc` as one word, `alloc | 1`, never `|= 1`, which clang compiles to a 1-byte `or` that stalls the next 8-byte read; `String::reserve` gives `_grow` the bytes in use without the terminator and writes the terminator into the block. The copy of a `String` returned in a return type list stays: LLVM's X86AvoidStoreForwardingBlocks splits it around `_tag`'s, `append_byte`'s and that `or`'s narrow stores, which makes the caller's 8-byte reads stall, but removing the copy (emulated in the generated C: the returned local as the results struct's field, and destructured names as the call's fields) or turning the pass off (`-x86-disable-avoid-SFB`) saved no measurable time."

---

## Potential Challenges

- **`list extend 8 to 4096 ints` gets about 9% slower at default code alignment.** Its timed loop never allocates. The difference disappears when loops or functions are aligned to 64 bytes, so it is code layout. Record the row's figures in `## Implementation Notes` and do not tune it.[^list-extend]
- **Clang could shrink the `_alloc` store again.** Step 5's disassembly catches it. If an `orb $0x1` appears, stop and report.
- **Noisy timings on WSL2.** Code layout alone moved `normalize`'s time by up to 15% between builds. Run each step 6 measurement twice before deciding.
- **`self == &heap` misses copies of `mem::heap`.** A copy goes through the table and gives the same blocks. The new test in step 3 covers it.

---

## Critical Files

- [lib/std/mem.cove:88-167](lib/std/mem.cove#L88): the heap's functions, its table and `mem::heap`.
- [lib/std/mem.cove:232-301](lib/std/mem.cove#L232): `impl Allocator`.
- [lib/std/string.cove:576-619](lib/std/string.cove#L576): `String::reserve`.
- [lib/std/string.cove:1159-1197](lib/std/string.cove#L1159): `Builder::reserve`.
- [lib/std/string.cove:690-722](lib/std/string.cove#L690): `_append_growing`, the precedent for an exported `_` function that inline code calls.
- [lib/std/list.cove:94-114](lib/std/list.cove#L94): `list::_grow`, which both `reserve`s call.
- [tests/std/source/fmt_test.cove:1386](tests/std/source/fmt_test.cove#L1386): a `bench::compare` benchmark against C.
- [plans/implemented/std-path-normalize-speed.md:411](plans/implemented/std-path-normalize-speed.md#L411): how its measurement was run.

---

## Non-Goals

- **A lowering without the return copy.** It would let a local returned in the same position by every `return` live in the results struct, and print destructured names as the call's fields. That changes spec 7.4, the debugger's view of destructured names and every multi-value function's C. It measured no gain ([The return copy stays](#the-return-copy-stays-no-lowering-change-and-no-compiler-flag)).
- **`-mllvm -x86-disable-avoid-SFB`.** It moves the stalls rather than removing them, and measured no gain.
- **A new `String` layout.** The 1- and 2-byte stores belong to the inline layout, and the copy they split costs no measurable time.
- **Inlining `list::_grow`.** The rest of the gap to `malloc`, about 19 ns for eight pairs, is that call, `reserve`'s compares and its stores. The earlier decision to keep `_grow` out of line (`.agents/ssot/strings.md`) stays.
- **`String::from`'s copy.** It gains about 8% from this plan. Its remaining cost is `memcpy` and the same return copy.

---

## Addendum: Measurements

All on the AMD Ryzen 9 7900 of `docs/performance/results.md`, clang 20, cove's release profile (`-O2`, LTO), with the release `cove` of `feature/posix-raw-hover-docs`. Each variant used `COVE_HOME` pointing at a copy of `lib/` with or without the changes. Each ran alone under the heavy-work lock.

**Scratch loops, ns per 8 operations**, `perf stat` over 10 million iterations, the median of 8 runs: four code layouts (default, loops aligned to 64, functions aligned to 64, both plus blocks aligned to 16) × 2 runs. Stalls are `ls_bad_status2.stli_other` per 8 operations.

| Variant | `normalize` | stalls | `reserve` + `free` | `from` + `free` |
| --- | --- | --- | --- | --- |
| today | 190 | 62–88 | 88.2 | 116 |
| this plan | 177 | 44–85 | 62.9 | 107 |
| today, copy removed (NRVO + destructured fields, emulated in C) | 184 | 10–13 | – | – |
| this plan, copy removed | 176 | 4–20 | – | – |
| today, `-x86-disable-avoid-SFB` | 190 | 59–79 | 88 | 116 |
| this plan, `-x86-disable-avoid-SFB` | 175 | 38–71 | 62 | 102 |
| `malloc` + `free` | – | – | 46 | – |

`normalize`'s per-layout spread was 172 to 223 ns, wider than any variant's gain, so only the medians compare. Only the copy-removed variants cut the stalls, and they did not cut the time.

**Each `reserve` change alone**, `reserve` + `free` of 8 lengths, one binary per variant, 2 runs × 2 passes: today 88–91; terminator written by `reserve` 81; heap called directly 70; whole-word `_alloc` 72–76; all three 63–64.

**`tests/std`'s new benchmark**, two runs each: today 88.35 and 88.19 ns against `malloc` and `free` 45.06 and 44.49; with the prototype's three changes 63.50 and 63.67 against 44.13 and 44.49; with this plan's exact code 63.81 against 44.65.

**`bench/compare`**, `cove test --bench`, default flags, the median of each row's std figures over two full runs, today → with the prototype: `path::normalize, 8 paths` 221.68 → 187.78 ns (0.847); `Builder printf, line` 29.88 → 28.14 (0.942); `Builder printf, 1000 lines` 32354 → 31063 (0.960); `OrderedMap put 1M u64` 0.939; `SegmentedList push 1M 32-byte` 0.943; `list extend 8 to 4096 ints` 1099 → 1188 (1.081). Every other row is within 0.95 to 1.03, which these runs cannot tell from noise. With this plan's exact code, `normalizes_paths` alone: today 222.00 and 223.76, after 181.63 and 183.09 ns.

**`list extend`** at three layouts, three samples each, today against the prototype: default 1098–1111 against 1198–1219; loops aligned to 64 1102–1124 against 1094–1108; functions aligned to 64 1093–1102 against 1102–1116.

---

## Notes

[^copy-origin]: Reproduced in a scratch Cove project and in a C file of 30 lines. In C, `String plain(void)` with `return out;` writes `out` straight into the caller's slot. A function returning `struct two { String _0; Error _1; }` through `(struct two){ v0, v1 }` keeps a stack copy, which leaves as 16 + 8 + 4 + 2 + 1 + 1 bytes. A function that fills a local `struct two r` and returns `r` has no copy. The LTO output of `main__make_one` is one 32-byte `llvm.memcpy` into the result slot, so the pieces come from the backend. Linking with `-Wl,-plugin-opt=-x86-disable-avoid-SFB` turns them back into two 16-byte moves, which identifies the pass. In `normalize`'s caller, the destination got pieces of 8 | 2, 4, 2 | 8 | 4, 2, 1, 1 bytes: the 2-byte store is `append_byte('.')` writing `'.'` and its terminator, and the 1-byte ones are `_tag` and `_alloc |= 1`. The pass also looks at blocks before the copy, so the rare `"."` result splits the copy for every path. 74% of the stall events fell on the caller's 8-byte read of `clean._ptr`. `String` has no bit-fields; its union of heap words and inline bytes is not the cause by itself.

[^copy-cost]: See `## Addendum: Measurements`. The copy-removed prototype was hand-edited generated C. `normalize` kept its result in `struct normalize__ret cove_ret__`, with `out` spelled `cove_ret__._0` and `return cove_ret__;` on every path. The caller spelled `clean` as `cove_r._0`. Removing only one of the two copies changed nothing, since after inlining one copy still joins two stack slots. The stalls fell from 62–88 to 10–13 per 8 calls, while the median time moved from 190 to 184 ns against a layout spread of 172–223. The stalled reads feed `bench::keep` and `free`, not the next iteration's work, so the processor runs on past them.

[^where-time]: Today's 88 ns for 8 `reserve` and `free` pairs against 45 for `malloc` and `free` splits as follows, by taking each change out alone. The 1-byte `or` stall costs about 16 ns: `free` reads `_alloc` as 8 bytes right after it. The two calls through the heap's table, each landing on a `jmp` to `malloc` or `free`, cost about 18 ns. The 1-byte `memcpy` call that copied an empty string's terminator costs about 7 ns. The changes overlap, so together they save 25 ns, not 41. The remaining 19 ns are `_grow`'s call, `reserve`'s capacity and `PTRDIFF_MAX` compares, the null-allocator choice and the stores. Alignment and size bookkeeping cost nothing measurable: the heap's alignment compare is a constant 1 against 16.

[^no-precedent]: Searched `lib/std` for `== &heap`, `== &mem::heap` and `functions.` call sites: the only calls through `AllocatorFunctions` are `Allocator`'s three methods. Containers spell the null default as `alloc ?? &mem::heap` at 19 sites, so changing the methods covers all of them in three places. A container-side test of null would need 19 changes.

[^by-name]: The first prototype wrote `heap.functions.allocate(nullptr, …)`. LTO folds that load of a constant into a direct call, and the measurements above are of that form. Without LTO, as in the debug profile, it stays an indirect call behind an extra compare. Calling `_heap_allocate` by name is a direct call in every profile, and inlined with LTO. This plan's exact code measured the same in both benchmarks (`## Addendum: Measurements`).

[^or-stall]: The `or` writes one byte inside the 8-byte `_alloc`. A later 8-byte read of `_alloc` overlaps that store only partly, so the processor cannot take the read's bytes from the pending store and waits until it is written. In the scratch loop, `free()`'s read of `_alloc` took 43% of the stall events, and the whole-word store alone took `reserve` + `free` from 88 to 72 ns. The prototype's disassembly has no `orb $0x1` left; today's build has four.

[^other-rows]: Apart from `path::normalize`, two full runs moved no row by more than about 6% in either direction except `list extend`, a layout effect (`## Potential Challenges`). The Builder `printf` rows gained 4 to 6%. Replacing only the four rows follows plan std-path-normalize-speed and keeps the page one run apart from those rows.

[^list-extend]: `std_extend` clears and refills one `List` per iteration, so after the first iteration it never grows, and nothing this plan changes runs in its loop. The changed `free` method adds code to the same function, which moves the loop.

---

## Implementation Notes

- **Base.** Written against `d6afa76a`; implemented on `1cf5aefc`, the tip of `feature/fs-remove-all-nofollow`. `git diff d6afa76a 1cf5aefc` is empty for every file the plan names, so no line number moved and there was no drift.
- **Size.** `grep -cvE '^\s*(//|/\*|\*|$)'` gives 77 for `lib/std/mem.cove` (71 before) and 508 for `lib/std/string.cove` (505 before): 9 lines of code net, within the budget of 15. The code is the prototype of `libs/final` line for line; only the doc comments the plan names changed besides.
- **Tests first.** The new tests pin behaviour the change must keep, so they pass on today's code as well: `a_copy_of_the_heap_allocates_through_its_table` takes the table path, which is today's only path, and `reserve_terminates_an_empty_string` checks the terminator that today's `_grow` copies and the new `reserve` writes. They were written before the code. In `tests/std`, `cove test --filter mem_test` (6 tests) and `--filter string_test` (56) pass in debug and with `--release --cflag -UNDEBUG`.
- **Benchmark comment (deviation in wording).** The plan's comment begins "String::make, reserve and free", but the benchmark makes its strings as `String s = {};`. The comment says "A String's reserve and free" instead.
- **Step 5, the machine code.** A scratch project outside the repository, built with `cove build --release` and `COVE_HOME` the worktree's `lib/`: `objdump -d` shows no `orb $0x1` anywhere, and `main__one` has a direct `call free@plt` beside its `call *0x10(%r8)` for other allocators. The same program on today's `lib/` has no `orb $0x1` either, since there clang reloads `_alloc` after the inlined `reserve`'s `_grow` call and stores it whole. The planner's scratch loop (`srb`), built the same way, has four `orb $0x1` on today's `lib/` and none on the new one.
- **Step 6, `tests/std`'s benchmark.** `cove test --bench --filter reserves_and_frees_against_malloc`, two runs each, `COVE_HOME` alternating between the worktree's `lib/` and a copy of `1cf5aefc`'s: with the change 65.24 and 64.38 ns against `malloc` and `free` 45.60 and 45.13; today 89.94 and 88.45 against 44.57 and 45.04. Below the plan's 70 ns limit.
- **Step 6, `bench/compare`.** Two runs of `run.py`'s `main()` with `--filter normalizes_paths` added to each `cove test --bench` and `--filter file_system_works_alike` to each `cove test --release`, every variant of `make bench-compare`, the clang 22 cove built in the worktree's `build/compare-clang22`. The same-answer test passed in every variant of both runs. `docs/performance/results.md` holds the first run's four rows, as printed. Figures in ns per 8 paths (std, std -O3, std clang 22, contender):
    - default, `lexically_normal (C++)`: run 1 211.25, 195.84, 188.41, 2308.34; run 2 209.24, 194.30, 188.64, 2308.42 (page before: 231.21, 196.34, 208.82).
    - default, `fs.path.resolveAllocPosix (Zig)`: run 1 210.73, 193.19, 189.59, 278.49; run 2 209.53, 193.97, 189.37, 274.02 (page before: 231.44, 196.42, 208.40).
    - x86-64-v3, `lexically_normal (C++)`: run 1 216.97, 181.77, 212.33, 2337.83; run 2 216.30, 175.06, 227.93, 2479.93 (page before: 232.36, 201.49, 200.13).
    - x86-64-v3, `fs.path.resolveAllocPosix (Zig)`: run 1 211.87, 177.20, 213.18, 395.30; run 2 216.29, 174.45, 231.25, 402.06 (page before: 233.52, 195.99, 202.53).
- **The default figure, side by side.** `run.py`'s default `std` column, about 210 ns, is above the plan's expected 182. Measured side by side instead, in two copies of `bench/compare` linked against the same archives, `normalizes_paths` alone at default flags, three passes interleaved: today 221.89, 221.27, 220.71, 220.32, 219.15, 219.53; with the change 185.68, 189.02, 184.92, 186.91, 187.86, 186.09. So the change saves 15%, and `bench/compare`'s own build sits about 20 ns higher for its code layout. `docs/std/string.md` states the side-by-side figures, 220 against 187 ns, rather than the plan's 222 and 182.
- **clang 22 at x86-64-v3, a layout effect.** That column got slower in both runs (212 to 231 ns, against 200 to 203 on the page). Side by side with the clang 22 cove at `-march=x86-64-v3 -mpclmul`, three passes: today 190.17 to 201.70, with the change 211.29 to 224.81. Each change alone is slower too (the `mem.cove` change 228.91 and 231.88, the `string.cove` changes 220.49 and 221.54), which no single change explains. With loops aligned to 64 bytes (`-Wl,-plugin-opt=-align-loops=64`), today takes 195.86 and 199.11 and the change 184.72 and 185.29. So, as with `list extend` in `## Potential Challenges`, the slower column is code layout, and it is not tuned.
- **`docs/rationale/memory-and-arenas.md` (deviation from `## Documentation Impact`).** The plan leaves the rationale as it is, but its sentence "so its indirect call costs nothing measurable" contradicts this plan's measurement, where the heap's indirect calls cost about 18 of 88 ns. The sentence now says that the methods call `mem::heap` directly and any other allocator through its table after one compare, with a link to `docs/std/mem.md`.
- **`docs/std/mem.md` and `docs/std/string.md`.** The plan's text is used, with its figures replaced by this run's (89 to 65 ns, 45 for `malloc`; 220 against 187 ns). The `mem.md` text is its own paragraph after the heap's table rather than an addition to the paragraph on alignment, and splits the plan's sentence on the heap's cost in two (WRITING.md, rule 1).
- **Audit round 1, fix 1: `tests/project/test_mocks.sh` (deviation from the Files table).** Its statics test compared `mem::heap_functions.allocate` with `mem::heap_allocate`, which the rename removed, so `make test` failed `project/test_mocks` (634 passed, 1 failed). The plan's check grepped only `lib/std/mem.cove`. Invariant restored: every reference to the heap's functions names them `_heap_allocate`, `_heap_resize` and `_heap_free`; a search of the repository outside `plans/` and `research/` finds no other old name. The test still checks that a static of std, `heap_functions`, is reachable from a test file, since it stays `static`. `test_mocks.sh` passes alone.
- **Audit round 1, advisories fixed (the coordinator asks that every changed doc comment state its cost exactly).** `String::reserve`'s `Cost:` now names the `PTRDIFF_MAX` compare and the stores after growth: the terminator and the four fields. The terminator's store moved above the comment on the field stores, which it was not part of. `docs/std/mem.md` says the direct path is taken for `&mem::heap`, that a copy of `mem::heap` goes through the table, and that LTO inlines the heap's functions in the release profile. Invariant: comments and guides only; the code and its results are unchanged. `make PROFILE=release api-docs` rewrote `reserve`'s entry, and `cove test --filter string_test` in `tests/std` passes 56 of 56 in debug and with `--release --cflag -UNDEBUG`.
- **Audit round 2.** Closed round 1's finding and found nothing new; its one advisory, a line of `docs/std/mem.md` left unwrapped by round 1's fix, was re-wrapped.
- **Audit round 3 (final), fix: `reserve_terminates_an_empty_string` could not fail.** The final round deleted `block[len] = '\0';` from a copy of `lib/` and the test still passed, since a fresh 31-byte block from `mem::heap` happened to start with a zero byte. Invariant restored: the test pins the terminator `reserve` writes, so the block it reserves must not hold one by chance. It now reserves through the file's counting allocator, whose blocks are filled with `'#'` (the precedent `in_a_block_the_allocator_is_called_once_per_growth` uses), and checks the 31 bytes asked. Against the copy without the store it fails; with the change it passes. Test only, after the last of the three rounds, so no further round reviewed it.
- **Audit round 3, advisories fixed.** The stale comment of `in_a_block_the_allocator_is_called_once_per_growth` ("The bytes and terminator are copied") now says the terminator is written after the bytes. `String::reserve`'s `Cost:` says the stores come after a growth that succeeds. `docs/std/string.md` says the `|= 1` store could become a 1-byte `or`, as it did in a loop of `path::normalize` calls, since step 5's small program had none on today's `lib/`. Its other advisories are settled by the user's decision of 2026-12-16 below.
- **User decision 2026-12-16: the missing test and the documents' problems are fixed.**
    - **`tests/project/test_mocks.sh`.** The statics test checks a second static function of std again: `mem::failing_functions.allocate == mem::failing_allocate`, two statics, beside `mem::heap_functions`'s check, which now reaches one. With `failing_functions` holding `_heap_allocate` in a copy of `lib/`, the script fails at that line; unmutated, it passes, run as `tests/run.sh` runs it, in a fresh copy of the fixture.
    - **`docs/std/mem.md`.** The first sentence of the new paragraph has one verb: "When the allocator is `&mem::heap`, `Allocator`'s methods call the heap's functions directly, not through its table." The next is split in two (WRITING.md, rule 1).
    - **`docs/std/string.md`.** The guide names no `_` field: `String`'s layout, its table, the bit 0 tests, `append_byte`'s stores, this plan's paragraph on the one 8-byte store, and `Builder`'s fields say "the first word", "the last byte", "the block's pointer, the length and the capacity", "the word that holds the allocator" and "the first failure" instead, with the same facts.
    - **`docs/performance/results.md`.** Two lines after the header's first say which rows come from later runs of their own, with the same machine and tools: `fs::read_file`, `fs::Dir` and `os::run` on 2026-12-15, and `path::normalize`, this plan's run, on 2026-12-16. The first line is word for word the one std-path-normalize-speed adds; the second differs from it only in the date, 2026-12-16 where that plan has 2026-12-15.
    - Checks: `make docs` builds with `--strict`, and `prose_check.py` finds no paragraph of the changed pages past 150 words.
- **User decision 2026-12-16: the plan's five choices are kept.** The return copy stays; `Allocator`'s methods call `mem::heap`'s functions directly, with `_heap_allocate`, `_heap_resize` and `_heap_free` exported; `reserve` stores the allocator word whole; `String::reserve` copies the bytes in use and writes the terminator; the new benchmark, `reserves_and_frees_against_malloc`, stays. [.agents/ssot/memory.md](.agents/ssot/memory.md) and [.agents/ssot/strings.md](.agents/ssot/strings.md) now record them as decisions rather than plan choices.
- **User decision 2026-12-16: the clang 22 `x86-64-v3` column stays as measured.** Its slower `path::normalize` figures, a code layout effect (above), stay recorded in `docs/performance/results.md` as printed, with no tuning and no note on the page.
- **Build and test (step 8).** `make` and `make lint` pass. `make test`, through the guard, at the final tree: 635 passed, 0 failed, 0 skipped in 22 min 48 s, with `simdutf`, `api-docs`, `api/examples`, the website's strict build, std's UBSan run and its AArch64 and RISC-V 64 runs under QEMU among them. The same run at round 3's tree gave 635 passed as well. `gen_api.py --doc-format` finds nothing in `std::mem` and `std::string`, and `python3 tools/style_check.py` nothing in `lib/`.
