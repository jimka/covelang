---
depends-on: [std-find-any-speed]
---

# Arena Copies Without a memcpy Call — Implementation Plan

## Overview

`Arena::copy_str` ([lib/std/mem/arena.cove:149-157](lib/std/mem/arena.cove#L149)) bumps the arena's top and calls `memcpy` for the string's bytes. For the identifiers of `bench/compare`, 3 to 14 bytes, the call into glibc's `memcpy` is most of the time: std took 2.66 ns per copy against bumpalo's `alloc_str` at 2.46 ns, a ratio of 0.927 at default flags ([docs/performance.md:41](docs/performance.md#L41)). This plan copies 8 to 32 bytes inline with two copies of a fixed size that overlap in the middle, and keeps the `memcpy` call for every other length. A copy of a fixed size compiles to one load and one store, so the common case calls nothing. In the study's prototype, std's time fell 37 to 41%, to 1.6 to 1.8 ns, and the ratio against bumpalo rose to 1.48 to 1.62 in both flag sets. In this plan's measurements of single lengths, 8 to 32 bytes take 39 to 58% of today's time, and lengths that still call `memcpy` take up to 0.24 ns (11%) more ([Addendum: Measurements](#addendum-measurements)), a cost the user accepted on 2026-12-09.

The change is in `copy_str` alone, in portable Cove code, with no target file. The copy's address, its 8-byte alignment, the room it takes and its missing terminator stay as today. `tests/std`'s arena tests gain two tests at the 7/8, 16/17 and 32/33 boundaries, and `docs/std/mem.md` and `.agents/ssot/memory.md` record the new cost and the decision. `docs/performance.md` gets no new rows: one full refresh runs at the end of the stack.

This plan is written against `feature/std-find-any-speed` (commit 7705f8b9), the tip of the unmerged stack, whose `lib/std` differs from `main`'s. It was drafted at e25d0d90 (`feature/std-licence-notes`); every file it cites with a line number is the same at 7705f8b9.

**Budget (hard):** 18 lines of code in `lib/std` (lines the diff adds that are neither blank nor only a comment, brace-only lines included; a changed line counts once), 26 with comments and blank lines. The prototype of `## Internal Structure` has 16 and 23. Tests (`tests/std/`, about 45 lines) and the documents are outside the budget.

---

## Decisions Made by the User (2026-12-09)

- Plan the fix the study proposed: `Arena::copy_str` copies 8 to 32 bytes with an inline overlapping copy instead of a `memcpy` call, and so do other small copies the arena makes if they share its path.
- Portable Cove code: no C files in std, 64-bit only.
- What clang makes of it is checked at `-O2` and with `x86-64-v3`. Lengths 0 to 7 and above 32 stay correct and as fast as today. Whether the copy is null-terminated, and its alignment, stay exactly as today.
- `tests/std`'s arena tests keep passing and gain cases at the 7/8 and 32/33 boundaries.
- No rows are added to `docs/performance.md`; one full refresh runs at the end of the stack. The plan checks the figures it quotes in the documents and the ssot.
- **The cost on other lengths is accepted** (answer to this plan's question, 2026-12-09, "Accept the small cost (Recommended)"). Lengths that still call `memcpy`, 1 to 7 and 33 to 64 bytes, pay up to 0.24 ns more per copy, 1.00 to 1.11 of today's time, after the two range tests. The 8-to-32-byte path ships as planned. The implementer records that cost in the plan's Implementation Notes and in `.agents/ssot/memory.md`'s plan choices, with this date.

---

## Architecture Decisions

### Two overlapping fixed-size copies, as std's short hashes and compares read

For 8 to 16 bytes, `copy_str` loads the first 8 bytes and the last 8 bytes into two `uint64_t`, then stores both. For 17 to 32 bytes it does the same with two `Vec16u8`, std's 16-byte vector type. The two halves overlap in the middle, or meet at 16 and 32, so together they cover every byte exactly once or twice, and no byte outside `[s.data, s.data + s.len)` is read or `[p, p + s.len)` written. Each `memcpy` of a fixed size compiles to one load or one store.[^codegen]

| `s.len` | First copy | Second copy | Bytes written twice |
| --- | --- | --- | --- |
| 8 | bytes 0 to 7 | bytes 0 to 7 | 8 |
| 11 | bytes 0 to 7 | bytes 3 to 10 | 5 (3 to 7) |
| 16 | bytes 0 to 7 | bytes 8 to 15 | none |
| 17 | bytes 0 to 15 | bytes 1 to 16 | 15 |
| 32 | bytes 0 to 15 | bytes 16 to 31 | none |

The precedent is std's own short reads: `rapidhash` reads the first and last 8 bytes of a key of 8 to 16 bytes ([lib/std/hash.cove:215-230](lib/std/hash.cove#L215)), and `same_bytes` compares a last word that overlaps the ones before ([lib/std/string/search/portable.cove:89-123](lib/std/string/search/portable.cove#L89)). Both load through `memcpy` into a local of fixed size, as this plan does.

### Both loads come before either store

Each branch loads its two halves into locals first and stores them after. A source that overlaps the destination, such as a `Str` that still points at the top after a `reset`, then copies correctly.[^loads-first]

### Lengths 0 to 7 and above 32 keep the `memcpy` call

The two branches sit before today's `if (s.len != 0)` test, which becomes their `else`. A length of 0 still calls nothing, since an empty `Str`'s `data` may be null. Lengths 1 to 7 and 33 up pay two more compares and branches before the call. Measured, that is level to 0.24 ns more per copy, up to 11%: within the spread at default flags in one run of two, and 5 to 11% in both runs with `x86-64-v3`. At 200 bytes it is level. The user accepted this cost on 2026-12-09.[^other-lengths]

### The conditions are written as ranges

The branches test `s.len >= 8 && s.len <= 16` and `s.len >= 17 && s.len <= 32`. clang folds each pair into one subtract and one unsigned compare, the code the study's `s.len - 8 <= 8` gave.[^codegen]

### Only `copy_str` changes

The arena's only other copy is `arena_resize`'s `memcpy` ([lib/std/mem/arena.cove:228](lib/std/mem/arena.cove#L228)). It moves a container's block when the container grows, behind the `Allocator` interface's indirect call, and does not share `copy_str`'s path, so it stays.[^resize]

---

## Internal Structure

`copy_str` after the change. The doc comment gains one sentence; the body's first branch carries the comment that explains both.

```cove
    /**
     * A copy of s's bytes in the arena, valid as alloc's memory is, not null-terminated. An empty s, whose data may be
     * null, gives an empty Str at the top. 8 to 32 bytes are copied by two overlapping copies of a fixed size, which
     * call nothing; other lengths call memcpy.
     */
    inline Str copy_str(Str s) {
        char *p = self.alloc(s.len);

        // 8 to 16 bytes, one or two uint64_t: the first 8 and the last 8, which overlap or meet, both loaded before
        // either is stored. A memcpy of a fixed size compiles to one load or store, of a variable size to a call.
        if (s.len >= 8 && s.len <= 16) {
            uint64_t head;
            uint64_t tail;
            memcpy(&head, s.data, sizeof(head));
            memcpy(&tail, s.data + s.len - sizeof(tail), sizeof(tail));
            memcpy(p, &head, sizeof(head));
            memcpy(p + s.len - sizeof(tail), &tail, sizeof(tail));
        } else if (s.len >= 17 && s.len <= 32) {    // 17 to 32 bytes: the first 16 and the last 16, in vectors
            Vec16u8 head;
            Vec16u8 tail;
            memcpy(&head, s.data, sizeof(head));
            memcpy(&tail, s.data + s.len - sizeof(tail), sizeof(tail));
            memcpy(p, &head, sizeof(head));
            memcpy(p + s.len - sizeof(tail), &tail, sizeof(tail));
        } else if (s.len != 0) {    // memcpy needs a non-null source even for 0 bytes
            memcpy(p, s.data, s.len);
        }

        return (Str){ p, s.len };
    }
```

The file already imports `std::libc::stdint` and `std::libc::string as cstring` ([lib/std/mem/arena.cove:15-16](lib/std/mem/arena.cove#L15)), which give `uint64_t` and `memcpy`. It gains `import std::types::vector { Vec16u8 };` after the `std::string` import (line 19), as [lib/std/string/search/portable.cove:19](lib/std/string/search/portable.cove#L19) imports it. The import passes nothing on: the export line at line 22 stays.

---

## Ordered Implementation Steps

Start from `feature/std-find-any-speed` (or `main` once the stack is merged). This plan's prototype is `/tmp/claude-1000/s/900594461387/scratchpad/arena-copy/lib/std/mem/arena.cove`, `## Internal Structure` as written, and its tests are in `/tmp/claude-1000/s/900594461387/scratchpad/arena-copy/tstd/source/mem/arena_test.cove`; the micro-benchmark of the addendum is `/tmp/claude-1000/s/900594461387/scratchpad/arena-copy/proj/`. They are scratch space and may be gone.

1. **`lib/std/mem/arena.cove`.** Add the `Vec16u8` import after line 19. Replace `copy_str`'s doc comment and body (lines 145-157) with `## Internal Structure`'s. Check: `grep -c 'memcpy(' lib/std/mem/arena.cove` prints 10 (9 calls in `copy_str`, 1 in `arena_resize`).
2. **`tests/std/source/mem/arena_test.cove`.** After `copy_str_of_an_empty_view_takes_no_room` (line 126), add `COPY_LENGTHS` and the two tests of `## Expected Behaviour`, as sketched in `## Tests`. Run `cove test` in `tests/std` in debug, `--release` and `--release --cflag -UNDEBUG`; the arena file then counts 27 tests in each, of which `--release`, which has no asserts, skips 2 as today (`cove test --filter arena_test` prints `27 passed`, `25 passed, 0 failed, 2 skipped` and `27 passed`).
3. **Code generation.** In a scratch project that calls `copy_str` from an exported function, build with `cove build --release`, once at default flags and once with `--cflag -march=x86-64-v3 --cflag -mpclmul`, and disassemble that function (`objdump -d --no-show-raw-insn`). Check that each build has one `call` to `memcpy` (the `else` branch) and none in the two short branches, which are two 8-byte loads and stores (`mov`) and two 16-byte ones (`movups`, `vmovups` with `x86-64-v3`). The addendum lists what the prototype compiled to.
4. **Timing.** Run the arena benchmark of `bench/compare` alone, as `## Verification` describes, at default flags and with `x86-64-v3`, under the project's lock for heavy jobs. std's copy should take about 1.6 to 1.8 ns and lead bumpalo's `alloc_str` by 1.4 or more. If the micro-benchmark project still exists, run it once per flag set too (`cove test --bench` in it, with `COVE_HOME` set to the `lib` of a checkout without this change, since it takes today's `copy_str` from std and holds the new one as `copy_vec`, in the `vec16` rows), and check that 8 to 32 bytes take at most 0.6 of today's time and the other lengths at most 1.12 of it. Record the figures in the plan's Implementation Notes, with the accepted cost on 1 to 7 and 33 to 64 bytes as measured; they go into no document.
5. **`docs/std/mem.md`.** In the functions table (line 99), `a.copy_str(s)`'s cost becomes "inline; as `alloc`, then for 8 to 32 bytes two overlapping loads and stores of 8 or 16 bytes, else a call of `memcpy` (none for 0 bytes)". The "Does" cell stays.
6. **`.agents/ssot/memory.md`.** Under `## Decisions`, after the "Arena additions" paragraph (line 9), add the paragraph of `## Documentation Impact`. Under `## Plan choices`, append this plan's choices to the paragraph at line 13, the accepted cost on other lengths with its date included.
7. **Figures.** Run the grep of `## Verification` that finds every figure for `copy_str` in the documents and the ssot, and confirm that only `docs/performance.md`'s pasted tables, which the stack's last refresh replaces, and step 6's paragraphs quote one.
8. **Build and test everything.** `make`, then `make test` through the project's memory guard. `make test` runs `tests/std` under UBSan and, for AArch64 and RISC-V 64, under QEMU, where the portable code is the same.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `lib/std/mem/arena.cove` |
| Modify | `tests/std/source/mem/arena_test.cove` |
| Modify | `docs/std/mem.md` |
| Modify | `.agents/ssot/memory.md` |

---

## Expected Behaviour

All unit-testable in `tests/std`, in every build. The source bytes are distinct (byte `i` holds `i + 1`), so a half copied to the wrong place shows.

| `s.len` | Path | `copy.data` | Top moves by | Bytes after the copy, up to the room's end |
| --- | --- | --- | --- | --- |
| 0 | none | the top | 0 | (none) |
| 1 | `memcpy` | the top | 8 | 7, untouched |
| 7 | `memcpy` | the top | 8 | 1, untouched |
| 8 | 8-byte halves, the same bytes | the top | 8 | none |
| 9 | 8-byte halves, overlapping by 7 | the top | 16 | 7, untouched |
| 15 | 8-byte halves, overlapping by 1 | the top | 16 | 1, untouched |
| 16 | 8-byte halves, meeting | the top | 16 | none |
| 17 | 16-byte halves, overlapping by 15 | the top | 24 | 7, untouched |
| 31 | 16-byte halves, overlapping by 1 | the top | 32 | 1, untouched |
| 32 | 16-byte halves, meeting | the top | 32 | none |
| 33 | `memcpy` | the top | 40 | 7, untouched |
| 64 | `memcpy` | the top | 64 | none |

- **`copy_str_copies_each_length_exactly`**: for each length of the table from 1, the copy's bytes equal the source's, `copy.len` is the length, `copy.data` is the top before the call, the top moves by the length rounded up to 8, and no byte from `copy.data + len` to 72 bytes past the old top changes (no terminator, nothing written in the rounding).
- **`copy_str_reads_no_byte_past_the_view`**: for each length of the table from 1, a source whose last byte is the last byte of another arena's reservation, so the next byte is that arena's `PROT_NONE` guard, copies without a fault and with the source's bytes. A read past the view's end would end the test by a signal.
- `copy_str_keeps_the_bytes` (5 bytes, top moves by 8) and `copy_str_of_an_empty_view_takes_no_room` pass unchanged.

### Tests

```cove
/** Lengths at each edge of copy_str's paths: memcpy below 8, 8-byte halves to 16, 16-byte halves to 32, then memcpy. */
static const size_t COPY_LENGTHS[] = { 1, 7, 8, 9, 15, 16, 17, 31, 32, 33, 64 };

[[test]] void copy_str_copies_each_length_exactly() {
    Arena a = fresh();
    char source[64];    // the longest of COPY_LENGTHS

    for (size_t i = 0; i < sizeof(source); i++) {
        source[i] = (char)(i + 1);
    }

    for (size_t k = 0; k < sizeof(COPY_LENGTHS) / sizeof(COPY_LENGTHS[0]); k++) {
        size_t len = COPY_LENGTHS[k];
        char *top = a.mark();
        memset(a.alloc(72), '#', 72);    // 72: the longest copy's room, 64, and one more 8-byte step
        a.reset(top);

        Str copy = a.copy_str((Str){ source, len });
        test::check(copy.data == top);
        test::equal<size_t>(copy.len, len);
        test::check(memcmp(copy.data, source, len) == 0);
        test::equal<ptrdiff_t>(a.mark() - top, (ptrdiff_t)((len + 7) & ~(size_t)7));    // 8-byte steps

        for (size_t i = len; i < 72; i++) {
            test::check(top[i] == '#');
        }

        a.reset(top);
    }

    a.release();
}
```

`copy_str_reads_no_byte_past_the_view` reserves a second arena `b` with `fresh()`, takes its whole reservation with `char *end = (char *)b.alloc(GUARD_SIZE) + GUARD_SIZE;` (`fresh()` reserves exactly `GUARD_SIZE` usable bytes, and the guard starts at `end`), writes `i + 1` into the 64 bytes before `end`, and for each length copies `(Str){ end - len, len }` into `a`, checking the bytes with `memcmp`. It releases both arenas.

---

## Verification

- `cove test` in `tests/std` passes in debug, `--release` and `--release --cflag -UNDEBUG`, with 27 arena tests in each, 2 of them skipped in `--release` as today.
- `make test`, through the project's memory guard, passes, the UBSan and QEMU runs of `tests/std` included.
- Size: `git diff feature/std-find-any-speed -- lib/std | grep '^+' | grep -v '^+++' | grep -vE '^\+\s*$' | grep -vE '^\+\s*(//|/\*\*|\*)' | wc -l` prints at most 18, and the same without the last two filters at most 26.
- Step 3's disassembly: no `memcpy` call on the 8-to-32-byte paths in either flag set.
- Timing, under the lock and alone: in a copy of `bench/compare` whose `cove.project` links archives of the matching flag set, `cove test --bench --filter arena_test::copies_identifiers`, then the same with `--cflag -march=x86-64-v3 --cflag -mpclmul` against the `x86-64-v3` archives. The study's archives are `/tmp/claude-1000/s/900594461387/scratchpad/gaps/foreign-default` and `foreign-v3` (scratch, may be gone); else build them in the copy with `python3 -c 'import sys; sys.path.insert(0, "."); import run; run.build_foreign(run.FlagSet("default", [], "", "baseline"), "clang++-20")'`, its `FlagSet` as `bench/compare/run.py:141` and `:152` define the two sets, and `ZIG` set as `docs/performance.md`'s "Running it" says.
- Figures: `grep -rn 'copy_str\|alloc_str\|bumpalo' docs .agents/ssot README.md` finds a figure for `copy_str` only in `docs/performance.md`'s two pasted tables and in the new paragraphs of `.agents/ssot/memory.md`, whose figures (37 to 41%, 1.48 to 1.62, 0.24 ns and 1.00 to 1.11) are the addendum's.
- `make docs` builds with `--strict`.

---

## Documentation Impact

- `docs/std/mem.md`, line 99: the cost cell of step 5. No other page states `copy_str`'s cost; `docs/tour.md:474`, `docs/from-c.md:201` and `docs/std/map.md:152` name it without one.
- `.agents/ssot/memory.md`, under `## Decisions`: "Arena copies (user decision, 2026-12-09, plan `std-arena-copy-speed`): `copy_str` copies 8 to 32 bytes by two overlapping copies of a fixed size instead of a `memcpy` call, in portable Cove code, and every other length as before; the copy's address, alignment, room and missing terminator stay. The bench-gaps study measured 37 to 41% less time on `bench/compare`'s identifiers, 1.48 to 1.62 times bumpalo's `alloc_str` speed in both flag sets (2026-12-09, Ryzen 9 7900)."
- `.agents/ssot/memory.md`, under `## Plan choices`, appended to the paragraph at line 13: "From plan `std-arena-copy-speed` (2026-12-09), not the user's: the halves are `uint64_t` and `Vec16u8` locals, both loaded before either is stored; the conditions are ranges, which clang folds into one compare each; lengths 1 to 7 keep the `memcpy` call; `arena_resize`'s copy is unchanged. Lengths that still call `memcpy`, 1 to 7 and 33 to 64 bytes, pay up to 0.24 ns more per copy, 1.00 to 1.11 of the time before, for the two range tests; the user accepted that cost on 2026-12-09."
- `docs/performance.md`: no change. Its rows for `copy_str` (lines 39-42 and 276-279) stay until the stack's last refresh.
- The spec, the tour, `docs/rationale.md`, `docs/from-c.md` and the README describe no part of `copy_str` this plan changes.

---

## Potential Challenges

- **An unaligned 8-byte load on RISC-V 64.** clang emits byte loads where the target has no fast unaligned access; the copy stays correct under QEMU, and the speed target is x86-64 and AArch64.
- **Layout noise in the benchmark.** The study saw one build's figures move by about 0.2 ns from code layout alone, so compare std with bumpalo in the same run, never across runs.
- **The test writes past a fresh top.** `memset(a.alloc(72), …)` takes the room through `alloc` first, so a debug build's `_last` and the end check see an ordinary allocation, and `reset` gives it back.

---

## Critical Files

- [lib/std/mem/arena.cove](lib/std/mem/arena.cove): `copy_str`, `alloc` and the imports.
- [lib/std/hash.cove:203-233](lib/std/hash.cove#L203): the precedent, `rapidhash`'s two overlapping reads.
- [lib/std/string/search/portable.cove:89-123](lib/std/string/search/portable.cove#L89): `same_bytes`, the precedent's other half.
- [tests/std/source/mem/arena_test.cove](tests/std/source/mem/arena_test.cove): `fresh()`, the `copy_str` tests at lines 102-126.
- [bench/compare/source/arena_test.cove:104-167](bench/compare/source/arena_test.cove#L104): `std_copy` and `copies_identifiers`, the timed loop.
- [.agents/ssot/memory.md](.agents/ssot/memory.md) and [docs/std/mem.md](docs/std/mem.md).

---

## Non-Goals

- **A 1-to-7-byte case** (two overlapping 4-byte copies, and the first, middle and last byte below 4), which would catch the shortest identifiers too. The user's decision names 8 to 32 bytes, and the one build measured slowed lengths above 32 (addendum); it can follow on its own measurement.
- **Copies above 32 bytes** without the call. Two halves no longer cover them, and a loop is what `memcpy` already is.
- **A shared short-copy helper** for `String`'s appends, `Builder::append` or `FileWriter`'s `write`. The study measured no gain for `FileWriter`'s 50-byte lines, and the user's decision covers the arena only.
- **`arena_resize`'s `memcpy`**, which does not share `copy_str`'s path (`## Architecture Decisions`).
- **New rows in `docs/performance.md`**, by the user's decision.

---

## Questions for the User

None open. The one question this plan raised was answered on 2026-12-09: lengths that still call `memcpy` (1 to 7 and 33 to 64 bytes) pay up to 0.24 ns more per copy, 1.00 to 1.11 of today's time, after the two range tests. The user chose "Accept the small cost (Recommended)": the 8-to-32-byte path ships as planned, and the implementer records the cost in the Implementation Notes and in `.agents/ssot/memory.md`'s plan choices with that date.

---

## Addendum: Measurements

All on the Ryzen 9 7900 under WSL2 of `docs/performance.md`, 2026-12-09, release profile (`-O2`, LTO, no asserts), clang 20.1.2; "v3" is `-march=x86-64-v3 -mpclmul`. Each figure is `std::bench`'s median of 21 samples, ns per copy.

**The study's prototype on `bench/compare`'s row** (`arena_test::copies_identifiers`, identifiers of 3 to 14 bytes, `char[16]` halves, conditions `s.len - 8 <= 8` and `s.len - 17 <= 15`; logs in `/tmp/claude-1000/s/900594461387/scratchpad/gaps/out/ar-*.txt` and `ar3-*.txt`):

| Flags | std today | std with the change | bumpalo `alloc_str`, same runs | Ratio with the change |
| --- | --- | --- | --- | --- |
| default, 3 runs | 2.67 to 2.71 | 1.69 to 1.82 | 2.75 to 2.78 | 1.54 to 1.62 |
| v3, 2 runs | 2.65 to 2.80 | 1.57 to 1.65 | 2.40 to 2.44 | 1.48 to 1.53 |

In the first default run the change also led the C bump allocator with `memcpy` (2.56 ns, 1.47), `monotonic_buffer_resource` (4.39, 2.5) and Zig's `FixedBufferAllocator` (3.56, 2.04).

**This plan's micro-benchmark, by length.** A scratch project copies one fixed length per pair from a 4 KiB source, at offsets 0 to 7 in turn, 1,024 copies to a reset, today's `copy_str` and the new one interleaved in one binary; "mixed" draws each length from 1 to 40 by xorshift. Two builds per flag set. Run 1's new copy had `char[16]` halves, run 2's `Vec16u8`; below 8 and above 32 the two run the same code. Each cell is the new copy's time as a fraction of today's in the same pair.

| Length | Today, default | Default, run 1 | Default, run 2 | v3, run 1 | v3, run 2 |
| --- | --- | --- | --- | --- | --- |
| 3 | 2.31 to 2.44 | 1.08 | 1.01 | 1.09 | 1.10 |
| 5 | 2.75 to 2.78 | 1.06 | 1.01 | 1.08 | 1.09 |
| 7 | 2.48 to 2.78 | 1.10 | 1.00 | 1.05 | 1.08 |
| 8 | 2.52 | 0.389 | – | 0.420 | – |
| 12 | 2.69 to 2.77 | 0.395 | 0.477 | 0.422 | 0.512 |
| 16 | 2.48 | 0.430 | – | 0.462 | – |
| 17 | 2.49 | 0.526 | – | 0.581 | – |
| 24 | 2.39 to 2.48 | 0.530 | 0.508 | 0.572 | 0.554 |
| 32 | 2.49 | 0.508 | – | 0.551 | – |
| 33 | 2.54 to 2.65 | 1.07 | 0.985 | 1.08 | 1.09 |
| 64 | 2.31 to 2.39 | 1.09 | 1.01 | 1.95 | 1.11 |
| 200 | 3.27 | 1.01 | – | 0.988 | – |
| mixed, 1 to 40 | 2.91 to 3.27 | 0.654 | 0.629 | 0.629 | 0.679 |

v3's run 1 at 64 bytes (4.08 ns against 2.09) did not repeat in run 2 and is taken as that build's layout. In the same binaries, `Vec16u8` halves took 0.935 to 0.989 of `char[16]` halves' time at 17, 24 and 32 bytes.

**Code generation.** The C that the new `copy_str` lowers to, with `alloc` beside it, was compiled with clang 20 at `-O2`, at `-O2 -march=x86-64-v3` and for `aarch64-linux-gnu` (`/tmp/claude-1000/s/900594461387/scratchpad/arena-copy/asm/`). On x86-64 each range test is a `lea` and one `cmp`/`ja`, the same as `s.len - 8 <= 8`. 8 to 16 bytes are two `movq` loads and two stores; 17 to 32 two `movups` loads and two stores, `vmovups` with v3; on AArch64 `ldr`/`ldur` of `x` and `q` registers. Only the `else` branch calls `memcpy`. With `char[16]` halves clang kept the tail in a stack slot (`movaps %xmm0, (%rsp)` and back) at `-O2` and with v3; `Vec16u8` halves stay in registers. The prototype's arena tests, `## Tests`' two included, passed in debug, `--release`, `--release --cflag -UNDEBUG` and debug under `-fsanitize=undefined` (27, 25 with 2 skipped, 27 and 27).

**Variants measured and not chosen** (one build per flag set, same micro-benchmark): one range test for 8 to 32 with the 8-or-16 choice inside cost the same as two tests on every length (0.99 to 1.02 of today's at default and 1.08 to 1.10 with v3 below 8 and above 32). Inlining 1 to 7 bytes too, 4 to 7 as two 4-byte halves and 1 to 3 as the first, middle and last byte, made 3 to 7 bytes 0.62 to 0.83 of today's at default and 0.76 to 1.01 with v3, and mixed lengths 0.54 and 0.73, but 33 and 64 bytes 1.08 to 1.13 at default and 1.49 to 1.52 with v3.

---

## Notes

[^codegen]: Checked on the C the method lowers to, with clang 20 at `-O2`, with `x86-64-v3` and for AArch64 ([Addendum: Measurements](#addendum-measurements), Code generation). `Vec16u8` rather than a `char[16]` array, because clang kept a `char[16]` tail half in a stack slot between its load and its store; `Vec16u8` stays in a register and measured 1 to 6% faster at 17 to 32 bytes. `Vec16u8` is a portable vector type (`std::types::vector`), one SSE2 or Neon register, scalar code where a target has no vectors, so the method needs no target file.

[^loads-first]: A `Str` that points at memory at or above the top is a view of freed memory, so this is a misuse, but it costs nothing to get right: the prototype loads first too. `memcpy` itself, in the other branch, has undefined behaviour for overlapping buffers, as today.

[^other-lengths]: The figures are the addendum's micro-benchmark. One range test with the 8-or-16 choice inside measured the same as two tests, so the plan keeps the simpler two-branch chain. Making 1 to 7 bytes inline too sped those lengths up but slowed 33 and 64 bytes by up to 52% with `x86-64-v3` in its build; it also goes past the user's 8 to 32, so it is not part of this plan (`## Non-Goals`).

[^resize]: `arena_resize` runs when a `List` or `String` over `arena.allocator()` grows, copying the old block, whose size starts at a container's first capacity and doubles. Its call already goes through `AllocatorFunctions`, and its lengths are not the identifiers' 3 to 32 bytes.

---

## Implementation Notes

- **The plan file.** The plan commit first reached the branch cut short: the edit that recorded the user's answer searched for `## Questions for the User`, found the Overview's mention of it first, and dropped everything from there to the Addendum. The coordinator restored the whole plan on `main` (371c675b) and amended this branch's plan commit (23c89f12) before any implementation started; nothing here was built from the shortened file.
- **Code.** `copy_str` and the `Vec16u8` import are `## Internal Structure`'s as written. Size against 23c89f12: 16 lines of code (budget 18) and 20 with comments and blank lines (budget 26); `grep -c 'memcpy(' lib/std/mem/arena.cove` prints 10.
- **Tests.** The two tests of `## Tests` are as written, after `copy_str_of_an_empty_view_takes_no_room`. They pass on the old `copy_str` too, since the change keeps its behaviour; to see them catch a wrong copy, the 16-byte tail's load was moved to `s.data + 16`, and both failed (`copy_str_copies_each_length_exactly` by a check, `copy_str_reads_no_byte_past_the_view` by a segmentation fault at the guard). `cove test --filter arena_test` in `tests/std` gives 27 passed in debug, 25 passed and 2 skipped in `--release`, 27 passed with `--release --cflag -UNDEBUG`.
- **Code generation (step 3).** In a scratch project LTO inlines the exported wrapper into `main` and folds a constant length or a zeroed static source, so the length was `argc * 9` and the source `argv[0]`. At default flags and with `x86-64-v3 -mpclmul`, each range test is a `lea` and a `cmp`/`ja`; 8 to 16 bytes are two `mov` loads and two stores, 17 to 32 two `movups` (`vmovups`) loads and two stores, and the one `memcpy` call is in the `else` branch.
- **Timing (step 4), bench/compare's row.** The study's archives predate two commits to the foreign sources, so the C++, Rust and Zig archives were built again from this branch's `bench/compare` (default cargo toolchain, clang++-20), one copy per flag set. std's `lib` at 23c89f12 against this branch's, two rounds each, alone under the lock, 2026-12-10, release profile; std's copy in ns, and the ratio against bumpalo's `alloc_str` in the same run:

    | Flags | std before | bumpalo ratio before | std after | bumpalo ratio after |
    | --- | --- | --- | --- | --- |
    | default | 2.62 to 2.77 | 0.993 to 1.00 | 1.43 to 1.47 | 1.69 to 1.73 |
    | v3 | 2.63 to 2.71 | 0.986 to 1.03 | 1.53 to 1.58 | 1.53 to 1.54 |

    After the change the same runs put std at 1.85 to 1.98 times the C bump allocator with `memcpy`, 2.82 to 3.07 times `monotonic_buffer_resource` and 2.34 to 2.5 times Zig's `FixedBufferAllocator`. std's time fell 45 to 47% at default flags and 41 to 44% with v3, a little more than the study's 37 to 41%; the ssot keeps the study's figures, which the plan quotes.
- **Timing (step 4), by length.** The addendum's micro-benchmark, trimmed to today's `copy_str` against `copy_vec` (the shipped code) at lengths 3 to 200 and mixed 1 to 40, std's `lib` at 23c89f12, two runs at default flags and one with v3. As a fraction of today's time: 8 to 32 bytes 0.385 to 0.437 at default and 0.389 to 0.431 with v3; mixed lengths 0.606 to 0.619 and 0.64; 200 bytes 1.03 to 1.05 and 1.02. **The accepted cost on lengths that still call `memcpy`**: 3, 5, 7, 33 and 64 bytes took 1.06 to 1.10 of today's time at default flags, 0.14 to 0.22 ns more per copy, and 0.993 to 1.01 with v3, within the 0.24 ns and 1.00 to 1.11 the user accepted on 2026-12-09.
- **Figures (step 7).** `docs/performance.md`'s pasted rows (39-42 and 276-279), the two new paragraphs of `.agents/ssot/memory.md` and one sentence of `docs/rationale.md` give a figure for `copy_str`. That sentence (line 1444, the standard library's **Why.**) quotes the default row, "an identifier in 2.66 ns against bumpalo's `alloc_str`'s 2.46", and so says std is behind, which this change reverses; the plan's Documentation Impact missed it. It is left as it is, with the rows it quotes and links to, for the stack's last refresh, which should re-check it as the refresh of `plans/implemented/bench-compare-zig.md` re-checked every figure `docs/rationale.md` takes from the run (its Verification, **Figures**); the report names it so that the refresh does (audit round 1; invariant: a figure quoted from `docs/performance.md` changes with the table it quotes, so they never disagree). No sentence of `docs/performance.md` itself becomes stale.
