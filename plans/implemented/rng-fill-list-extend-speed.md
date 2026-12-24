# Rng::fill and List::extend loops — Implementation Plan

## Overview

Two open gaps against Rust in [docs/performance/limits.md](docs/performance/limits.md#L9), each traced to one extra
instruction or branch in std's hot path, with code placement deciding the rest:

- **`Rng::fill`** ([lib/std/random.cove:208](lib/std/random.cove#L208)) counts `len` down beside its pointer, so
  clang's loop advances two registers and compares one, one more operation per two words than Rust's `fill_bytes`,
  whose loop is otherwise the same instructions. The loop runs to an end pointer instead.
- **`List::extend`** ([lib/std/list.cove:376](lib/std/list.cove#L376)) and **`SmallList::extend`**
  ([lib/std/list.cove:864](lib/std/list.cove#L864)) test for an empty slice after the room test. clang places that
  test in a block of its own, so each call takes three branches and the `memcpy` call where Rust's takes two and the
  call. The empty-slice test moves into the room compare, as `items.len - 1 >= room`, and is answered inside the
  growth branch.

What the changes give, measured in the benchmark's own loops at the default flags with clang 20:

| Work | Before | After | Rust |
| --- | --- | --- | --- |
| `Rng::fill` 32 KiB, five code placements | 2,617 to 2,684 ns | 2,500 to 2,613 ns (−2.6 to −5.0 %, every placement) | 2,414 to 2,488 ns |
| `List::extend` by 8 to 4,096 ints, six placements | 1,123 to 1,146 ns | 1,032 to 1,060 ns in three, 1,129 to 1,134 in three; never slower | 1,027 to 1,143 ns |

[Addendum: Measurements](#addendum-measurements) has the figures, the counters and the method.[^method]

**Budget (hard).** Counted by `## Verification`'s formulas. A trial of each change measured +1 code line and +2 lines
in all in `random.cove`, and +1 and +3 in `list.cove` for `List::extend` alone.

| File | Code lines | All lines |
| --- | --- | --- |
| `lib/std/random.cove` | at most +2 (108 → 110) | at most +4 (287 → 291) |
| `lib/std/list.cove` | at most +2 (507 → 509) | at most +8 (1,468 → 1,476) |
| any other file under `lib/` or `src/` | 0 | 0 |

Tests and documents are outside the budget. The base is `main` at 375ba134; line numbers are those of that commit.

---

## Architecture Decisions

### `fill` loops to an end pointer

`fill` computes the end of its whole words once, `bytes + (len & ~(size_t)7)`, keeps `len & 7` for the tail, and loops
while `bytes != end`. clang then keeps one register for the position and one compare per iteration, as it does for
Rust's `chunks_exact_mut` loop.[^fill-loop] The precedent is the loop it replaces: same body, same tail, same local copy
of the generator.

No `#pragma clang loop` is added. Unrolling stays clang's choice.[^no-pragma]

### `extend` answers an empty slice in its growth branch

The room test becomes `items.len - 1 >= self._cap - self._len`. An unsigned `items.len - 1` wraps to `SIZE_MAX` for an
empty slice, so one compare sends both an empty slice and a slice that does not fit into the growth branch. That branch
returns `(Error){}` at once for an empty slice, before `grow_for`; the `memcpy` after it then always has a non-empty
slice, whose data is never null, and loses its `if`.

| Call | `items.len` | Room | Branch taken | Result |
| --- | --- | --- | --- | --- |
| `{ p, 8 }` into len 4, cap 16 | 8 | 12 | none | 8 copied, no growth |
| `{ p, 8 }` into len 12, cap 16 | 8 | 4 | growth | `grow_for(20)`, then 8 copied |
| `{}` (data null) into len 4, cap 16 | 0 | 12 | growth | returns at once, unchanged |
| `{}` into a full list, len 16, cap 16 | 0 | 0 | growth | returns at once, no growth |

`SmallList::extend` gets the same shape with `self.capacity() - self._len`. Removing the test outright is rejected: it
passes a null pointer to `memcpy` for an empty slice, which C23 leaves undefined and std's UBSan runs report.[^no-test]

### What `limits.md` says afterwards

Both bullets keep the figures of the run `results.md` holds and gain what was found: the cause, the change, and that
the rest moves with code placement. The rows of `results.md` are not rerun by this plan.[^results]

---

## Ordered Implementation Steps

1. **`Rng::fill`**, [lib/std/random.cove:208-226](lib/std/random.cove#L208). Replace the body with:

    ```cove
    void fill(void *dest, size_t len) {
        uint8_t *bytes = dest;
        Rng r = *self;    // a local copy, which the byte stores cannot alias, so the state stays in registers

        // Each word's bytes in memory order, little-endian on every target std builds for. The loop runs to an end
        // pointer rather than counting len down, so that it advances one register per word.
        uint8_t *end = bytes + (len & ~(size_t)7);    // the end of the whole words
        len &= 7;                                     // the tail's 0 to 7 bytes, after end

        while (bytes != end) {
            uint64_t word = r.bits();
            memcpy(bytes, &word, 8);
            bytes += 8;
        }

        if (len > 0) {
            uint64_t word = r.bits();
            memcpy(bytes, &word, len);
        }

        *self = r;
    }
    ```

    The doc comment and its `Cost:` stay as they are. Check: `grep -n 'len -= 8' lib/std/random.cove` prints nothing.

2. **`List::extend`**, [lib/std/list.cove:376-397](lib/std/list.cove#L376). Replace the body with:

    ```cove
    inline Error extend(Slice<const T> items) {
        // Also taken by an empty slice, whose data may be null, which memcpy does not take: len - 1 wraps to SIZE_MAX.
        if (items.len - 1 >= self._cap - self._len) {
            if (items.len == 0) {
                return (Error){};
            }

            // Where items starts in the block, a byte offset below len * sizeof(T) when it is the list's own.
            size_t own = (uintptr_t)items.data - (uintptr_t)self._data;
            Error e = self.grow_for(self._len + items.len);

            if (e.failed()) {
                return e;
            }

            if (own < self._len * sizeof(T)) {
                items.data = self._data + own / sizeof(T);
            }
        }

        memcpy(self._data + self._len, items.data, items.len * sizeof(T));
        self._len += items.len;

        return (Error){};
    }
    ```

    In its doc comment, [lib/std/list.cove:372-374](lib/std/list.cove#L372), the `Cost:` becomes, on two lines as now:
    "A subtract and a compare with the room, a `memcpy` of `items.len` elements and an add; for an empty slice, a test
    instead of the copy; when they do not fit, `grow_for` and a compare."

3. **`SmallList::extend`**, [lib/std/list.cove:864-885](lib/std/list.cove#L864). The same change as step 2 on its
   body: the condition becomes `items.len - 1 >= self.capacity() - self._len` with the same comment line above it, the
   `if (items.len == 0) { return (Error){}; }` and its blank line open the branch, and the final `if (items.len != 0)`
   wrapper goes, leaving its `memcpy(self.data_mut() + self._len, …)` and `self._len += (uint32_t)items.len;` at the
   function's level. Its `Cost:` at [lib/std/list.cove:860-862](lib/std/list.cove#L860) gets step 2's text. Check:
   `grep -c 'items.len != 0' lib/std/list.cove` prints 0, and `grep -c 'items.len - 1 >=' lib/std/list.cove` prints 2.

4. **Tests of `fill`**, [tests/std/source/random_test.cove](tests/std/source/random_test.cove), after
   `fill_of_nothing_draws_nothing` (line 163): a test `fill_of_whole_words_and_of_a_tail_alone` with the cases of
   `## Expected Behaviour` for 16 and 7 bytes, written like `fill_has_known_bytes` (line 152), its expected bytes taken
   from `K42`.

5. **Tests of `extend`**, [tests/std/source/list_test.cove](tests/std/source/list_test.cove):
    - in `extend_appends_a_slice_and_the_lists_own_elements` (line 757), after the empty list's case: `{}` into
      `zero_to_three()` after `reserve(8)` (room left) and into a list whose length equals its capacity, each
      succeeding with length and capacity unchanged and `data()` the same pointer;
    - in `a_small_list_edits_inline_and_on_the_heap` (line 832), before the `extend` of its own elements (line 856):
      `{}` into the full inline list of four, succeeding with length 4, capacity 4 and `points_into(s.data(), &s,
      sizeof(s))` still true.

6. **API reference:** `make PROFILE=release api-docs`, since steps 1 to 3 move lines of `lib/` (root `CLAUDE.md`).

7. **Decisions and gaps:**
    - [.agents/ssot/random.md](.agents/ssot/random.md), Plan choices: after "`fill` and `shuffle` draw from a local copy
      of the generator …", add "From plan `rng-fill-list-extend-speed` (2026-12-24), open to change: `fill` loops to the
      end of its whole words rather than counting `len` down, one operation fewer per two words at the default flags,
      2.6 to 5 % faster in each of five code placements measured; no unroll pragma, since a loop clang does not unroll
      measured 2,425 to 2,856 ns by placement."
    - [.agents/ssot/containers.md](.agents/ssot/containers.md), line 13, after "`extend(Slice<const T>)` accepts the
      list's own elements;": "from plan `rng-fill-list-extend-speed` (2026-12-24), open to change: `extend` of `List`
      and `SmallList` tests `items.len - 1` against the room, so an empty slice takes the growth branch and returns
      there, one taken branch fewer per call than a separate test of the empty slice;".
    - [.agents/ssot/c-compiler.md](.agents/ssot/c-compiler.md), line 19, at the end of the `-fno-plt` bullet: "Measured
      again for `List::extend` by 8 ints (plan `rng-fill-list-extend-speed`, 2026-12-24): 1,127 ns with it against
      1,123 without."

8. **[docs/performance/limits.md](docs/performance/limits.md):** replace the bullets at lines 9-14 and 55-58 with the
   texts of [Addendum: The limits bullets](#addendum-the-limits-bullets).

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `lib/std/random.cove` |
| Modify | `lib/std/list.cove` |
| Modify | `tests/std/source/random_test.cove` |
| Modify | `tests/std/source/list_test.cove` |
| Modify | `docs/api/` (written by `make api-docs`) |
| Modify | `.agents/ssot/random.md` |
| Modify | `.agents/ssot/containers.md` |
| Modify | `.agents/ssot/c-compiler.md` |
| Modify | `docs/performance/limits.md` |

---

## Expected Behaviour

All unit-testable in `tests/std`; the output of both functions does not change.

| Call | Result |
| --- | --- |
| `make(42).fill(b, 16)` | `b` holds `K42[0]` then `K42[1]`, each little-endian; the next `bits()` is `K42[2]` |
| `make(42).fill(b, 7)` | `b` holds the low 7 bytes of `K42[0]`, little-endian; the next `bits()` is `K42[1]` |
| `make(42).fill(b, 11)` | unchanged: the existing `fill_has_known_bytes` |
| `make(42).fill(nullptr, 0)` | unchanged: draws nothing, the next `bits()` is `K42[0]` |
| `List` with len 4, cap 8, `.extend({})` | succeeds; len 4, cap 8, `data()` unchanged |
| full `List`, len == cap, `.extend({})` | succeeds; nothing allocated, len and cap unchanged |
| empty `List`, `.extend({})` | unchanged: succeeds, `data()` null |
| full inline `SmallList<int, Cap4>`, `.extend({})` | succeeds; stays inline, len 4, cap 4 |
| every existing `extend` case, own elements included | unchanged |

---

## Verification

1. **Size:**
    - code lines: `grep -cvE '^\s*($|//|/\*\*|\*)' lib/std/random.cove lib/std/list.cove`, 108 and 507 before;
    - all lines: `wc -l lib/std/random.cove lib/std/list.cove`, 287 and 1,468 before;
    - `git diff --stat 375ba134 -- src lib` lists only those two files.
2. **Tests:** `make test ONLY='std*'`, which runs std's tests in debug, release, release with asserts, under UBSan and
   on the target runs, AArch64 and RISC-V 64 included ([tests/CLAUDE.md](tests/CLAUDE.md), Targeted checks). The
   UBSan run is the one that would catch a null pointer reaching `memcpy`.
3. **Machine code**, in a release build of `bench/compare` (step 4's): `objdump -d -M intel
   --disassemble=random_test__std_fill build/release-test/compare` shows the inner loop ending in an add of the pointer,
   a `cmp` with a register and a `jne`, with no `add …,0xfffffffffffffff0`; `--disassemble=list_test__std_extend` shows
   no `test` of the chunk length between the room compare and the `memcpy` call.
4. **Speed**, in a run of its own as [Addendum: Measurements](#addendum-measurements) describes, at the default flags:
   std's `Rng::fill 32 KiB` at or below 2,560 ns in the median of three runs, and `list extend 8 to 4096 ints` no
   slower than 1,150 ns. A figure outside these goes to the user with the placement of the loop, since placement alone
   moves both works by up to 9 %.
5. **Documents:** `python3 tools/docs/gen_api.py --check` with the release compiler;
   `python3 tools/docs/prose_check.py docs/performance/limits.md`; `make docs`.
6. **Everything:** `make test`. No `make test-checked`, since nothing under `src/` changes (root `CLAUDE.md`).

---

## Potential Challenges

- **The figures move with code placement.** Any change elsewhere in the benchmark program can put either loop at a
  slower placement; step 4's thresholds have the margin of the five placements measured, and a figure outside them is
  reported, not chased.
- **`len - 1` on an unsigned length reads like a bug.** The comment above the compare says why it wraps; keep it.

---

## Critical Files

- [lib/std/random.cove](lib/std/random.cove): `Rng::bits` (line 119) and `fill` (line 208).
- [lib/std/list.cove](lib/std/list.cove): `List::extend` (line 376), `SmallList::extend` (line 864), `grow_for`.
- [bench/compare/source/random_test.cove](bench/compare/source/random_test.cove) and
  [bench/compare/source/list_test.cove](bench/compare/source/list_test.cove): the loops measured.
- [bench/compare/run.py](bench/compare/run.py): `build_foreign`, the commands step 4's run repeats.
- [docs/performance/limits.md](docs/performance/limits.md) and [docs/performance/results.md](docs/performance/results.md).

---

## Non-Goals

- **Other `if (len != 0) memcpy` sites in std,** such as the strings' appends: none was measured, and each needs its
  own placement test before a change.
- **Unroll pragmas or loop alignment flags.** A per-loop alignment does not exist in C, and `-falign-loops=64` would be a
  compiler-wide flag for one benchmark; it did not decide either work by itself.
- **The clang 22 columns.** The clang 22 cove was not built for this investigation; the full benchmark's next run
  measures them.
- **Rerunning `results.md`.** See the question in the report.

---

## Addendum: Measurements

**Method.** A copy of `bench/compare` holding only `harness.cove`, `foreign.cove`, `random_test.cove` and
`list_test.cove`, its C++, Rust (rustc 1.97.1) and Zig archives built by `run.py`'s `build_foreign` commands for each
flag set, std compiled by the release cove of 375ba134 (clang 20.1.2, `-O2`, LTO) from a copy of `lib/` per variant
through `COVE_HOME`. Each figure is the median of three to five runs of `cove test --bench --filter <work>` under
`taskset -c 7` and an exclusive lock, each run's figure being `std::bench`'s median of 21 samples, the variants
interleaved run by run. Code placement was varied by building the same source with `-falign-functions=64`,
`-falign-functions=32`, `-falign-loops=64` (with `-Wl,-plugin-opt=-align-loops=64` for the link-time code generation)
and `-O3`, each of which moves the loops to other addresses. Counters: `perf` 6.8 records `cycles`, `instructions`,
`de_no_dispatch_per_slot.*` and `de_dis_dispatch_token_stalls2.int_sch0..3_token_stall` per symbol on WSL2, which
passes the Ryzen 9 7900's counters through.

**`Rng::fill` 32 KiB, std's median in ns (Rust's in the same runs):**

| Placement | Before | End pointer (this plan) | Loop not unrolled |
| --- | --- | --- | --- |
| default | 2,617; 2,638 (2,435) | 2,500 (2,422) | 2,425; 2,445 |
| `-O3` | 2,656; 2,681 (2,414; 2,488) | 2,540 (2,506) | 2,856 |
| functions aligned to 64 | 2,643 (2,478) | 2,525 (2,486) | 2,833 |
| functions aligned to 32 | 2,684 (2,484) | 2,613 (2,478) | 2,474 |
| loops aligned to 64 | 2,643 (2,415) | 2,528 (2,473) | about 2,516, one run |
| `x86-64-v3` | 2,636; 2,751 (2,941; 3,042) | 2,781 (2,895) | 2,500 |

- Before, clang 20 unrolls the loop by two and keeps `len` and the pointer: `add rdi,0x10; add rdx,-0x10; cmp rdx,7;
  ja`. Rust's loop, from rand_core's `fill_bytes_via_next_word`, has the same 24 instructions for its two steps and
  stores, and `add r13,0x10; cmp rcx,r13; jne`. The end pointer gives std the latter form.
- Counters, before, default placement: std's loop ran 4.12 instructions a cycle against Rust's 4.24, and 41 % more
  dispatch slots stalled on the back end. Its integer schedulers 0 to 2 filled (token stalls 83 %, 64 % and 80 % of the
  process's, Rust's 1.5 %, 0.7 % and 1.4 %).
- The loop clang does not unroll is the fastest where it fits a 64-byte window or crosses one near its end, and 17 %
  slower where its first 16 bytes sit before a 64-byte boundary; the slow placements show the same scheduler stalls,
  the fast ones none. The same machine code took 2,445 ns at the default flags and 2,856 at `-O3`.
- With `x86-64-v3` clang unrolls by four in both forms and both already end in `add`, `cmp`, `jne`, so the end pointer
  changes no instruction count there; the 2,636 to 2,781 ns spread is placement. std leads Rust there either way.

**`List::extend` by 8 ints to 4,096, std's median in ns (Rust's in the same runs):**

| Placement | Before | Empty test folded (this plan) | Empty test removed |
| --- | --- | --- | --- |
| default | 1,123; 1,146 (1,067; 1,083) | 1,134 (1,132) | 1,031; 1,039 (1,027; 1,038) |
| functions aligned to 64 | 1,124 (1,040) | 1,060 (1,050) | 1,149 (1,058) |
| functions aligned to 32 | 1,140 (1,042) | 1,044 (1,143) | 1,120 (1,039) |
| loops aligned to 64 | 1,132 (1,074) | 1,032 (1,064) | 1,045 (1,105) |
| `x86-64-v3` | 1,136 (1,060) | 1,129 (1,068) | – |
| `-O3` | 1,141 (1,046) | 1,129 (1,058) | – |
| `-fno-plt` | 1,127 (1,065) | – | – |

- Before, the empty-slice test compiles to a block after the room compare, reached by a taken `jbe` and left by a
  `jmp`, so each call takes three branches and the call. Rust's `extend_from_slice` takes two and the call.
- The work is front-end bound: half its cycles are in glibc's `__memmove_avx512_unaligned_erms`, shared by every
  contender, and about 45 % of the dispatch slots get no operation from the front end. Such a loop runs at one of two
  levels, about 1,035 and about 1,130 ns here, by where its branches and their targets fall. The current code stayed at
  the higher level in all seven builds; either change reaches the lower one in some placements and is never slower.
- Rust's code is the same archive in every build, and its figure still moves from 1,027 to 1,143 ns as its address
  changes.
- `-fno-plt` makes the call go through the GOT, as Rust's does, and changes nothing measurable.

---

## Addendum: The limits bullets

The bullet at lines 9-14 becomes:

```text
- `List`'s `extend` by 8 ints took 1.08 to 1.30 times the time of Rust's `Vec` (`Ratio` 0.772 to 0.928) and 1.06 to
  1.20 times that of Zig's `ArrayList` (0.832 to 0.939), in the release profile, at `-O3` and on clang 22, in both
  flag sets. Each loop is a compare, a `memcpy` call and an add, and runs at one of two levels by where its branches
  fall: in a build of the benchmark's loops alone, std's took 1,123 to 1,146 ns in seven code placements and
  `Vec`'s, the same code each time, 1,027 to 1,143. std's test of an empty slice took a branch of its own, so its
  loop stayed at the higher level; since that test is part of the room compare, std's took 1,032 to 1,060 ns in three
  of six placements and 1,129 to 1,134 in the others. Calling `memcpy` through the GOT, as Rust does, changed nothing
  (1,127 against 1,123 ns). Both loops moved between the runs above: std's took 1,149.62 to 1,388.82 ns across the
  eight runs, and `Vec`'s 1,050.00 to 1,160.65 in Rust 1.97.1's six (944.53 and 1,067.80 in the `Rust LLVM 20` runs).
```

The bullet at lines 55-58 becomes:

```text
- `Rng::fill` of 32 KiB took 2,669.39 ns against 2,417.94 for Rust's `fill_bytes` of the same generator at default
  flags (`Ratio` 0.906, beyond both spreads; 0.936 at `-O3` and 0.933 against Rust on LLVM 20). With `x86-64-v3` std
  leads (1.1), and it leads Zig's `fill` in both sets (1.05 and 1.07). At default flags std's loop counted the length
  down beside its pointer, one operation more per two words than Rust's; it now runs to an end pointer, the same
  instructions as Rust's, and took 2,500 to 2,613 ns in five code placements against 2,617 to 2,684 before, Rust's
  2,414 to 2,506. What remains is placement: the processor's integer schedulers fill in some placements of the same
  code and not in others, and a loop left rolled took 2,425 ns in one and 2,856 in another.
```

---

## Implementation Notes

- **Tests first, already passing.** The new tests of `fill` and `extend` pin behaviour the old code had too, since
  both changes leave the output alone; each passed on the old code and passes on the new.
- **`limits.md`, the extend bullet split in two** (audit round 1). The addendum's text as one bullet measured 192
  words, past WRITING.md's 150 per paragraph, with a 98-word sentence. The ratios and the run-to-run spread of
  `results.md`'s runs form one bullet, the findings of the placement builds a second; the colon and the `;` became
  sentence breaks, "the same code each time, 1,027 to 1,143" gained "took", and "is part of" became "became part of".
  No figure or claim changed. Rule restored: each paragraph of the page at most 150 words; only `limits.md` reads it.
- **Decision clauses as sentences of their own** (audit round 1). Step 7 placed each new clause inside an older plan's
  list in `random.md` and `containers.md`, so the older clauses after it read as this plan's. Each is now a sentence
  "From plan `rng-fill-list-extend-speed` (2026-12-24), not the user's and open to change: …" at the end of its
  paragraph, as every other plan's choices there are. Rule restored: an attribution covers the text up to the next
  one; the clauses after the insertion point are the only readers, and they now fall under their own plan again.
- **`fill`'s end pointer guards null + 0** (audit round 3, fixed by the coordinator). Step 1's
  `bytes + (len & ~(size_t)7)` added 0 to a null pointer for `fill(nullptr, 0)`, which C23 leaves undefined and
  clang 20's UBSan does not report in C; the old loop did no pointer arithmetic below 8 bytes. The line is now
  `len < 8 ? bytes : bytes + (len & ~(size_t)7)`, as `Slice::_slice` guards its start, with one comment line.
  Rule restored: std does no arithmetic on a pointer that may be null; `fill_of_nothing_draws_nothing` is its reader.
- **Tests run:** `make test ONLY='std* api-docs api/examples site'`, every std run, the UBSan, TSan, AArch64 and
  RISC-V 64 runs included (738 tests each), all passing; `prose_check.py` on `limits.md`.
- **Size.** `random.cove` 108 → 109 code lines, 287 → 291 in all; `list.cove` 507 → 509 and 1,468 → 1,474; nothing
  else under `src/` or `lib/`.
- **Machine code**, in the release build of the measured copy: `std_fill`'s inner loop ends in `add r10,0x10; cmp
  r10,r11; jne`, against `add rdi,0x10; add rdx,-0x10; cmp rdx,7; ja` before; `std_extend`'s room compare (`cmp
  rax,rcx; jb`) goes straight to the `memcpy` block, where before a taken `jbe` led to a `test` of the chunk length.
- **Speed on the branch tip** (2026-12-24), measured as the addendum says at the default flags and placement, three
  runs interleaved, the std figure of each run being the one beside Rust's, Rust's in brackets:
  `Rng::fill 32 KiB` before 2,647, 2,716, 2,577 ns (2,423, 2,498, 2,418), median 2,647; after 2,515, 2,648, 2,491
  (2,463, 2,532, 2,461), median 2,515, within the 2,560 threshold. `list extend 8 to 4096 ints` before 1,110, 1,165,
  1,121 (1,067, 1,091, 1,074), median 1,121; after 1,132, 1,124, 1,111 (1,145, 1,135, 1,140), median 1,124, within
  the 1,150 threshold. In this placement extend stays at the higher level, level with before, while Rust's same
  archive moved from about 1,075 to about 1,140 ns between the two builds.

## Notes

- **The plan's choices, accepted by the user (2026-12-24):** the `extend` part is kept; `results.md`'s rows came from a filtered run of their own on 2026-12-24, before the merge; the speed check judges by thresholds.

[^method]: The figures come from a build of the benchmark's random and list loops alone, so the loops sit at other
    addresses than in the full program, and each change was built at six code placements to tell its effect from the
    placement's. Placement alone moves `fill` by up to 17 % and `extend` by up to 11 %, the contenders' unchanged code
    included.

[^fill-loop]: The loop body, the xoshiro step and an 8-byte store, is 12 instructions in both programs. Before, std's
    two-step loop ends in four instructions that run as three operations, Rust's in three that run as two. With
    `x86-64-v3`, clang already gave the old loop the two-operation ending, so the change does nothing there.

[^no-pragma]: `#pragma clang loop unroll(disable)` gave the fastest figure, 2,425 ns, but only where the loop's 50 bytes
    fit a 64-byte window or cross one near their end; at two of five placements it took 2,833 and 2,856 ns, slower
    than today. `unroll_count(4)` with the end pointer took 2,575 ns at the default placement, slower than clang's own
    unroll by two (2,500).

[^no-test]: Removing the test reached the lower level in two of four placements, as the folded compare did in three of
    six; it is not faster. glibc declares `memcpy`'s pointers `__nonnull`, so UBSan's `nonnull-attribute` check fires
    on the `extend` of `(Slice<const int>){}` that `extend_appends_a_slice_and_the_lists_own_elements` already makes.
    clang 20 and 22 do not yet drop a later null test on that ground, but C23 leaves the call undefined.

[^results]: `results.md` holds whole runs as printed, each row group naming its run; the `Rng::` rows came from a run of
    their own on 2026-12-23. A run of the two works in all four columns needs the clang 22 cove and the full harness,
    so the plan leaves it to the next run of `make bench-compare`, and the report asks whether to add one.
