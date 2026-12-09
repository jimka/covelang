---
depends-on: [std-licence-notes]
---

# Bool-Return BitSet Walk — Implementation Plan

## Overview

`bitset::Iter::next()` returns the next element, or `NOT_FOUND` after the last ([lib/std/bitset.cove:41-60](lib/std/bitset.cove#L41)). A walk of a half-full 1M-bit set takes 1.17 to 1.27 times the time of Rust's `bit-set` and Zig's `DynamicBitSet` ([docs/performance.md:59-60](docs/performance.md#L59), [lines 296-297](docs/performance.md#L296)). This plan changes `next` to `bool next(size_t *out)`: it writes the next element to `*out` and returns true, or returns false after the last. The caller loops `while (it.next(&i))`. Every caller changes with it: the tests in `tests/std`, the benchmark in `bench/compare`, and the walk shown in four documents. The plan also fixes `bench/compare/rust`'s `bits_walk`, which lets LLVM drop every other pass's sum with `x86-64-v3`.

**This plan is written against the tip of the unmerged stack, `feature/std-licence-notes` at e25d0d90, whose code differs from `main`'s.** `lib/std/bitset.cove`, its tests and `bench/compare` exist only there. Line numbers are those of e25d0d90.

**Budget, hard.** Counted as non-blank lines that are not comments, closing-brace lines included:

| Part | Lines changed or added | Net |
| --- | --- | --- |
| `lib/std/bitset.cove` | at most 6 | −1 (14 code lines in `next` become 13) |
| `tests/std/source/bitset_test.cove` | at most 30 | at most +12 |
| `bench/compare/source/bitset_test.cove` | at most 3 | +1 |
| `bench/compare/rust/src/lib.rs` | 1 | +1 |

No other source file changes. Comments and documents are outside the budget.

---

## Decisions Made by the User (2026-12-09)

- **BitSet's walk returns a bool.** Asked whether `next` should return a bool and write the index (measured 17% less at default flags and 12% less with `x86-64-v3`, 0.95 to 0.96 against Rust's `bit-set` and Zig's `DynamicBitSet`), the user chose "Bool-return walk (Recommended)". The convention changes for `BitSet` only. Every other walk keeps its convention: an address, then null.
- **Figures.** The plan adds no rows to `docs/performance.md`; one full refresh runs at the end of the stack. The plan checks the figures it quotes against single-bench runs of its own.

---

## Architecture Decisions

### `next` takes the element's address and returns whether it wrote one

```cove
inline bool next(size_t *out)
```

The name stays `next`, and `NOT_FOUND` stays, since `find` still returns it. When `next` returns false, it leaves `*out` as it was. The body is the study's `next_into`: today's body with `return false;` in place of `return NOT_FOUND;`, and `*out = self._base + ctz; return true;` in place of the index, its local and its `__builtin_assume` ([Internal Structure](#internal-structure)).

The walk shape, the fields and `iter()` stay those of `map::Iter` ([lib/std/map.cove:52](lib/std/map.cove#L52)), which `bitset::Iter` already follows. The out-pointer is a new pattern in std. A value with a flag is otherwise `(T, bool)`, as `Heap::pop` ([lib/std/heap.cove:73](lib/std/heap.cove#L73)) and `sort::search` return it, but a multi-value call cannot be a loop's condition ([multiple return values](.agents/ssot/multiple-return-values.md)).[^why-pointer]

### The rule for new containers: an index walk returns a bool

`iteration.md` gets one rule: a walk whose elements have addresses returns the address, then null; a walk whose elements have none, such as a bit set's integers, has `bool next(T *out)` and is written `while (it.next(&e))`. No other std walk changes.[^map-walk]

| Walk | Elements | `next` | Loop |
| --- | --- | --- | --- |
| `map::Iter<const Entry<K, V>>` | entries in slots | `const Entry<K, V> *next()`, null after the last | `for (auto *e = it.next(); e != nullptr; e = it.next())` |
| `Slice<const T>` | array elements | `const T *next()`, null after the last | the same |
| `bitset::Iter` | integers, no address | `bool next(size_t *out)`, false after the last | `size_t i; while (it.next(&i))` |

### Rust's `bits_walk` keeps each pass's sum

`bits_walk` ([bench/compare/rust/src/lib.rs:534-543](bench/compare/rust/src/lib.rs#L534)) assigns `sum` each pass and returns only the last. Add `keep(&sum);` after the assignment, inside the loop, as `rust_segmented_iter` does ([line 633](bench/compare/rust/src/lib.rs#L633)). The answer stays the last pass's sum, so `bit_sets_alike` still compares equal values. The change makes Rust's loop follow `docs/performance.md`'s rule that every loop passes its result to a `keep` ([line 572](docs/performance.md#L572)).[^rust-flaw]

---

## Public API

```cove
// std::bitset
struct Iter { /* unchanged private fields */ }

impl Iter {
    /** Writes the next element to `*out` and returns true, or returns false after the last, leaving `*out` alone. */
    inline bool next(size_t *out);
}
```

Removed: `inline size_t next()`. `BitSet::iter()`, `find` and `NOT_FOUND` keep their signatures.

---

## Internal Structure

`Iter::next` after the change ([lib/std/bitset.cove:41-60](lib/std/bitset.cove#L41)):

```cove
    /** Writes the next element to `*out` and returns true, or returns false after the last, leaving `*out` alone. */
    inline bool next(size_t *out) {
        while (self._bits == 0) {
            self._base += WORD_BITS;    // the first time, from one word before bit 0 to bit 0

            if (self._base >= self._end) {
                return false;
            }

            self._bits = self._words[self._base / WORD_BITS];
        }

        // The word's next state before the element: clang 20's walk loop then measured 10 to 16% faster.
        uint64_t bits = self._bits;
        self._bits = bits & (bits - 1);    // drops the lowest element
        *out = self._base + (size_t)__builtin_ctzll(bits);

        return true;
    }
```

A caller:

```cove
    auto it = s.iter();
    size_t i;

    while (it.next(&i)) {
        sum += i;
    }
```

---

## Ordered Implementation Steps

The study's variant is in `/tmp/claude-1000/s/900594461387/scratchpad/gaps/lib-bs/std/bitset.cove` (`next_into`) and `gaps/proj-bsinto/source/bitset_test.cove`. It is scratch space and may be gone; this plan holds everything needed.

1. **Measure the starting point.** Build (`make PROFILE=release`) and run step 9's procedure on the unchanged tree, once at default flags and once with `x86-64-v3`. Keep both outputs: they are the "before" of every figure this plan writes.
2. **`lib/std/bitset.cove`.**
    - Replace `Iter::next` (lines 41-60) with the body in [Internal Structure](#internal-structure).
    - Line 22, `NOT_FOUND`'s comment: "find's result when no element is at or above its start: no set has that many bits".
    - Lines 29-32, `Iter`'s doc comment: "`next(&i)` writes each one to `i` and returns true, then returns false."
    - Line 167, `iter()`'s doc comment: "A walk over the elements in increasing order: `next(&i)` writes each one to `i` and returns true, then returns false."
    - Check: `grep -n '__builtin_assume\|size_t next()' lib/std/bitset.cove` finds nothing.
3. **`tests/std/source/bitset_test.cove`.** Rewrite every walk; `NOT_FOUND` stays imported for `find`.
    - `walk_into` (line 87): `size_t i;` then `while (it.next(&i)) { … }`, the body unchanged.
    - `an_empty_set_allocates_nothing` (line 149): `size_t got = 0;` and `test::check(!s.iter().next(&got));`.
    - `a_walk_gives_the_elements_in_order` (lines 187-195): declare `size_t got = 0;`; in the loop, `test::check(it.next(&got));` then `test::equal<size_t>(got, want[k]);`. After it, `test::check(!it.next(&got));` twice, the second with the comment "a walk at its end stays there", then `test::equal<size_t>(got, 129);` with the comment "false leaves *out alone".
    - `resize_removes_and_adds_absent_integers` (line 212): `size_t got = 0;` and `test::check(!s.iter().next(&got));`.
    - `full_words_count_and_walk_every_integer` (lines 243-246): `size_t i;` then `while (it.next(&i))`, the body unchanged.
    - `read_only` (lines 430-434): after `auto it = c.iter();`, add `size_t first = SIZE_MAX;` and `bool walked = it.next(&first);` as statements of their own, and return `(size_t)c.contains(0) + c.count() + (size_t)walked + first + c.find(1) + c.size() + (size_t)c.is_subset(c)`. In `the_read_only_methods_take_a_const_set` (line 438) the expected sum becomes `1 + 4 + 1 + 0 + 7 + SMALL + 1`.[^sequenced]
    - `time_walks` (lines 490-493): `size_t i;` then `while (it.next(&i))`.
    - Check: `grep -n 'it.next()\|next(), NOT_FOUND' tests/std/source/bitset_test.cove` finds nothing; `flock … cove test --filter bitset_test` in `tests/std` passes 18 tests in debug and in `--release --cflag -UNDEBUG`.
4. **`bench/compare/source/bitset_test.cove`.** In `std_walk` (lines 114-120): `uint64_t sum = 0;`, `auto it = s.iter();`, `size_t e;`, then `while (it.next(&e)) { sum += e; }`. Line 9 becomes `import std::bitset { BitSet };`, since nothing else there uses `NOT_FOUND`. Check: `grep -n NOT_FOUND bench/compare/source/bitset_test.cove` finds nothing.
5. **`bench/compare/rust/src/lib.rs`.** In `bits_walk`, add `keep(&sum);` after line 539, inside the `for` loop. Leave the doc comment, which is still true.
6. **`.agents/ssot/bit-sets.md`.**
    - Summary line 3: "a walk whose `next(&i)` writes each element and returns true, then false" in place of "a walk giving indices, then `NOT_FOUND`".
    - `## Decisions`: a paragraph "Walk (user decision, 2026-12-09)" stating the decision as [Decisions Made by the User](#decisions-made-by-the-user-2026-12-09) gives it, with this plan's measured figures from step 9 and the date.
    - `## Plan choices`: replace "whose `next()` ends with `__builtin_assume` that the index is not `NOT_FOUND`" with "whose `next(size_t *out)` returns false after the last element, leaving `*out` alone (plan std-bitset-walk-speed)"; "`find(from)`, `NOT_FOUND` (`SIZE_MAX`) from `size()` up" stays.
7. **`.agents/ssot/iteration.md`.**
    - Summary line 3: add "a walk of elements with no address, a bit set's, returns a bool and writes the element".
    - `## Decisions`: a paragraph "Index walks (user decision, 2026-12-09)": `BitSet`'s walk is `while (it.next(&i))`; other containers keep addresses, then null.
    - After the table's introduction (line 15), add the rule of [the rule for new containers](#the-rule-for-new-containers-an-index-walk-returns-a-bool) in one sentence: a walk whose elements have addresses returns the address, then null; one whose elements have none has `bool next(T *out)`, false after the last, leaving `*out` alone.
    - Table row "bit set" (line 23): `iter()` "a walk whose `next(&i)` writes the next set bit's index to `i` and returns true, then false"; Notes: "its elements have no address; built: `bitset::Iter`, in `map::Iter`'s shape (plan std-bit-set), `bool next(size_t *out)` since plan std-bitset-walk-speed".
8. **`.agents/ssot/README.md`.** Line 42 (Bit sets): the walk as in step 6's summary. Line 46 (Iteration): add "a bit set's walk returns a bool and writes the index".
9. **Measure.** For each flag set, default and then `x86-64-v3`, in the worktree's `bench/compare`, every command under `flock /tmp/claude-1000/s/900594461387/scratchpad/heavy.lock`:

    ```sh
    export ZIG=/opt/zig/build/stage3/bin/zig PKG_CONFIG_PATH=/home/jika/cpp/covelang/build/simdutf/lib/pkgconfig
    python3 -c 'import sys, run; s = {x.name: x for x in run.flag_sets()[0]}[sys.argv[1]]; run.build_foreign(s, "/usr/lib/llvm-20/bin/clang++")' default
    ../../build/release/cove test --release --filter bitset_test::bit_sets_alike
    ../../build/release/cove test --bench --filter bitset_test::bit_sets_1m
    ```

    With `x86-64-v3`, pass `x86-64-v3` to the Python line and add `--cflag -march=x86-64-v3 --cflag -mpclmul` to both cove lines. Run it after step 5, and in step 1 on the unchanged tree. Expected: [Expected Behaviour](#expected-behaviour), "Manual". If std's dense walk at default flags takes less than 10% off step 1's figure, stop and report it with both outputs: the change then does not reproduce the study.
10. **Documents.** Make every change in [Documentation Impact](#documentation-impact), with step 9's figures where a document quotes one.
11. **Build and test.** `make` (clang-tidy clean), then `make test` through the guard, and `make docs`.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `lib/std/bitset.cove` |
| Modify | `tests/std/source/bitset_test.cove` |
| Modify | `bench/compare/source/bitset_test.cove` |
| Modify | `bench/compare/rust/src/lib.rs` |
| Modify | `docs/std/bitset.md` |
| Modify | `docs/std/README.md` |
| Modify | `docs/tour.md` |
| Modify | `docs/rationale.md` |
| Modify | `ROADMAP.md` |
| Modify | `.agents/ssot/bit-sets.md` |
| Modify | `.agents/ssot/iteration.md` |
| Modify | `.agents/ssot/README.md` |

---

## Expected Behaviour

Unit-testable in `tests/std` (`bitset_test.cove`):

| Set | Calls | Results | `*out` after |
| --- | --- | --- | --- |
| `small_set()`: 0, 7, 64, 129 | `next(&got)` 4 times | true each time | 0, 7, 64, 129 in turn |
| the same walk, at its end | `next(&got)` twice more | false, false | 129, unchanged |
| a zero-initialized set, size 0 | `iter().next(&got)` | false | 0, unchanged |
| a set resized to 0 | `iter().next(&got)` | false | 0, unchanged |
| full sets of 64 and 128 bits | `while (it.next(&i))` | every integer from 0 up, then false | — |
| 10,000 random inserts into 1,000,000 bits | `walk_into` | the model's elements in order | — |
| `small_set()` through a `const BitSet *` | `read_only` | `1 + 4 + 1 + 0 + 7 + SMALL + 1` | 0 |

`bench/compare`'s `bit_sets_alike` passes: std, C++, Rust and Zig give the same sums for both walks.

**Manual (step 9),** the "BitSet walk 50% of 1M" row in the release profile, clang 20:

- At default flags, std takes about 290,000 ns, 15 to 18% less than step 1's (about 348,000); the ratios against `bit-set` and `DynamicBitSet` rise from about 0.8 to 0.95 or above.
- With `x86-64-v3`, std takes about 214,000 to 227,000 ns, 8 to 13% less than step 1's (about 247,000); against `DynamicBitSet` about 0.97, and against `bit-set`, summing every pass, about 0.98.
- With `x86-64-v3`, Rust's figure rises from about 197,000 to about 223,000 ns once `bits_walk` sums every pass, and its ratio from about 0.8 to about 0.98 ([Addendum: Measurements](#addendum-measurements)). Zig's figure took 286,096 ns in that one run, against 212,912 in the study, with Zig's source unchanged; report Zig's figure as measured, and run the pair again if it lies outside 200,000 to 230,000.
- "BitSet walk 1% of 1M" stays within its spreads of step 1's figure.

---

## Verification

- `make` builds, clang-tidy clean.
- The size formula on the four source files of the budget, before and after (`git diff --numstat` with comments and blank lines left out): within the table in [Overview](#overview).
- `grep -rn 'it\.next()' lib/std/bitset.cove tests/std/source/bitset_test.cove bench/compare/source/bitset_test.cove docs/std/bitset.md docs/std/README.md docs/tour.md` finds nothing; `grep -n 'NOT_FOUND' docs/std/bitset.md` finds only the names table's row and `find`'s.
- `flock … cove test --filter bitset_test` in `tests/std` passes 18 tests in debug, `--release` and `--release --cflag -UNDEBUG`.
- Step 9's runs, both flag sets, with `bit_sets_alike` passing first.
- `make test`, through the guard, passes; it compiles `docs/std/bitset.md`'s `visited.cove` with the strict C flags and `-Werror`, and `tests/project/test_vscode.sh` finds the doc comment on `next`.
- `make docs` builds with `--strict`.

---

## Documentation Impact

- **[docs/std/bitset.md](docs/std/bitset.md).**
    - The example: line 15 `import std::bitset { BitSet };`; lines 43-47 become `auto it = seen.iter();`, `size_t i;`, `while (it.next(&i)) { io::printf(" %zu", i); }`. It still prints `7 odd multiples of 7: 7 21 35 49 63 77 91`.
    - Line 67, `NOT_FOUND`: "`SIZE_MAX`, what `find` gives when no element is at or above its start".
    - Line 72: `it.next(&i)` in place of `it.next()`.
    - Line 86, `s.iter()`: "a walk over the elements in increasing order, whose `next(&i)` writes each one to `i` and returns true, then returns false".
    - Line 87: the method `it.next(&i)`; Does "writes the next element to `i` and returns true; false after the last, leaving `i` as it was"; Cost unchanged; must use.
    - Lines 125-127, How it works: replace the `__builtin_assume` sentence with "It returns whether there was one and writes it through the pointer, so the caller's loop tests the walk's own result: returning the element or `NOT_FOUND` kept the index as a value of its own, and a walk of a half-full set took 12 to 17% longer (plan std-bitset-walk-speed, 2026-12-09)", with step 9's figures.
- **[docs/std/README.md:86-87](docs/std/README.md#L86):** "A `BitSet`'s elements are integers with no address, so its walk's `next(&i)` writes each one to `i` and returns true, then false: `size_t i; while (it.next(&i))`, and it has no `iter_mut()`."
- **[docs/tour.md:484](docs/tour.md#L484):** "and `auto it = s.iter(); size_t i; while (it.next(&i))` walks its elements".
- **[docs/rationale.md:1499](docs/rationale.md#L1499),** the standard library's Not chosen list, after "A walk that keeps a pointer to its container": "- A bit-set walk whose `next()` returns the element or `NOT_FOUND`, std's first form: the C compiler kept the index as a value of its own, and a walk of a half-full set took 12 to 17% longer than `while (it.next(&i))` (2026-12-09)", with step 9's figures.
- **[ROADMAP.md:64](ROADMAP.md#L64):** after "a walk of a half-full set 3.9 to 5.2 times as fast as `std::bitset`'s but taking 1.13 to 1.27 times the time of Rust's and Zig's", add "until plan `std-bitset-walk-speed`'s bool-return walk, after which it took …" with step 9's ratios.
- **[docs/performance.md](docs/performance.md):** no change. Its tables and the prose quoting the BitSet walk rows ([lines 655-656](docs/performance.md#L655), [684](docs/performance.md#L684)) are rewritten by the refresh at the end of the stack.
- No spec, `from-c.md` or README change: `from-c.md`'s bit-set row ([line 217](docs/from-c.md#L217)) shows no walk, and the README lists only the module.

---

## Potential Challenges

- **A read of `*out` in the same expression as `next(&out)`.** C leaves the order unspecified; keep the call in a statement of its own, as `read_only` does.[^sequenced]
- **Code alignment moves tight loops by up to 8%.** The study measured that with no source change. Judge step 9 on the default-flags gain, which is larger than that, and report any row that moves the wrong way with both runs.[^alignment]
- **A walk used as a temporary.** `s.iter().next(&got)` calls a method on a value that is not an lvalue, which Cove copies into a compound literal ([temporary receivers](.agents/ssot/temporary-receivers.md)); the test of today's `s.iter().next()` already relies on it.

---

## Critical Files

- [lib/std/bitset.cove:29-61](lib/std/bitset.cove#L29): `Iter` and `next`.
- [lib/std/map.cove:52](lib/std/map.cove#L52): `map::Iter::next`, the walk shape `bitset::Iter` follows.
- [tests/std/source/bitset_test.cove](tests/std/source/bitset_test.cove): every walk of the tests and the std benchmark.
- [bench/compare/source/bitset_test.cove:110-123](bench/compare/source/bitset_test.cove#L110) and [bench/compare/rust/src/lib.rs:533-543](bench/compare/rust/src/lib.rs#L533).
- [bench/compare/run.py:169](bench/compare/run.py#L169): `build_foreign`, which step 9 calls.
- [.agents/ssot/iteration.md](.agents/ssot/iteration.md), [.agents/ssot/bit-sets.md](.agents/ssot/bit-sets.md).

---

## Non-Goals

- **Changing any other walk.** The user decided the change for `BitSet` only; the map walk measured slower with it.[^map-walk]
- **Loop alignment as a default** (`-falign-loops=64`). It moved this row by 8% and would move others either way.[^alignment]
- **Rows in `docs/performance.md`.** One refresh runs at the end of the stack.
- **A `(size_t, bool)` walk.** It measured the same as the pointer, but cannot be a `while` condition.[^why-pointer]

---

## Addendum: Measurements

From the study (release profile, clang 20, `bench/compare`'s `bit_sets_1m`, 2026-12-09), "BitSet walk 50% of 1M", in ns:

| Flags | std, `next()` | std, `next(&i)` | `bit-set` (Rust) | `DynamicBitSet` (Zig) |
| --- | --- | --- | --- | --- |
| default | 346,770 to 349,267 | 289,219 to 292,599 | 280,525 | 276,192 |
| `x86-64-v3` | 246,642 to 248,167 | 214,096 to 220,981 | 197,418, half the passes summed | 212,912 |

The ratios (contender's time over std's): at default 0.809 and 0.791 before, 0.953 and 0.958 after; with `x86-64-v3` 0.796 and 0.863 before, 0.91 and 0.97 to 0.98 after. In a standalone C copy of the walk, per element: the `NOT_FOUND` form ran 10.41 instructions in 3.04 cycles at default and 9.41 in 2.30 with `x86-64-v3`; the bool form 8.37 in 2.71 and 7.37 in 2.10. Zig's loop is 7 instructions: `xor; tzcnt; blsr; add sum,base; add sum,tz; test; jne`. Even with `__builtin_assume(i != NOT_FOUND)`, LLVM keeps `i = base + ctz` as a value of its own and moves it through a register before adding it.

A confirmation run of this plan's research (2026-12-09, same machine and lock), with `x86-64-v3`: the study's `next_into` variant, its `bench/compare` copy calling it, and the foreign archives rebuilt with Rust's `bits_walk` fixed. `bit_sets_alike` passed. "BitSet walk 50% of 1M":

| Pair | std | contender | ratio |
| --- | --- | --- | --- |
| `std::bitset` (C++) | 225,038 ±3.5% | 1,313,066 ±2.6% | 5.83 |
| `bit-set` (Rust), every pass summed | 226,717 ±2.4% | 223,073 ±2.0% | 0.984 |
| `DynamicBitSet` (Zig) | 225,737 ±3.5% | 286,096 ±3.3% | 1.27 |

The 1% walk in the same run: 0.989 against Zig, 1.25 against Rust, 1.99 against C++. Zig's 50% figure is 34% above the study's with no change to Zig's code, so it is one run's layout or machine state, not a result; std's 225,000 to 227,000 lies within 5% of the study's 214,096 to 220,981.

---

## Notes

[^why-pointer]: The study (2026-12-09, `bench-gaps` research) measured both forms in `bench/compare`: an experimental `next_into(size_t *out)` and a `next_pair()` returning `(size_t, bool)` gave the same times. A multi-value call is allowed only as a destructuring source, `return g();` or a statement, so the pair form needs `for (;;) { size_t i, bool ok = it.next(); if (!ok) { break; } … }` at every caller. The user chose the pointer form, written `while (it.next(&i))`.

[^map-walk]: The study tried the same bool-return change on `Map`'s walk, and it was slower there (its row 5, "the bool-return map walk", under Not proposed). A map walk already returns an address, which needs no second value, so the convention for addresses stays.

[^rust-flaw]: With `x86-64-v3`, LLVM 22 unrolls `bits_walk`'s pass loop by two. Since only the last pass's `sum` is returned and nothing reads the others, the first copy keeps only `blsr; test; jne` per element and does not sum. std, C++ and Zig store `in.result` each pass, which the next pass's `keep` makes observable, so they do all the work. The `x86-64-v3` ratio against Rust therefore overstates std's gap; against Zig it is honest.

[^sequenced]: In `(size_t)it.next(&first) + first`, C does not say whether `first` is read before or after the call writes it, so the sum would be unspecified. Two statements fix the order.

[^alignment]: The study found the 30-byte inner loop crossing a 64-byte boundary in the bench binary at default flags. Building with `-falign-loops=64` took std from 348,753 to 321,795 ns with no source change. With `x86-64-v3` the loop already sat in one line.

---

## Implementation Notes

- **Commits.** The plan's step 5, Rust's `bits_walk`, is its own code commit before the walk's: it fixes a benchmark and would stand on a branch of its own. `.agents/ssot/` and `ROADMAP.md` are one commit after the documents', as plan std-fmt-int-speed split them.
- **`iteration.md`'s rule.** Step 7 adds the rule "after the table's introduction"; it is in that sentence instead, which then ends in the colon before the table, so no sentence stands between the colon and the table.
- **Step 9's runs relink.** Cove does not track an archive's contents (`run.py`'s `run_cove` removes the test executables for that reason), and step 9's commands do not remove them. Every run here relinked anyway: the "before" runs changed the flags, and the first "after" run followed the change to `lib/std/bitset.cove`. The archive swaps below removed `build/release-test/compare` first.
- **Measured** (release profile, clang 20, "BitSet walk 50% of 1M", ns; `bit_sets_alike` passed before each run). Before, one run per flag set; after, two:

    | Flags | std before | std after | Rust before | Rust after | Zig before | Zig after |
    | --- | --- | --- | --- | --- | --- | --- |
    | default | 350,419 to 354,232 | 294,039 to 303,921 | 292,593 (0.835) | 337,717, 338,533 (1.15, 1.13) | 278,859 (0.79) | 283,618, 284,064 (0.956, 0.935) |
    | `x86-64-v3` | 252,058 to 256,102 | 217,122 to 225,428 | 226,736 (0.90) | 216,975, 213,257 (0.975, 0.982) | 215,390 (0.841) | 220,813, 221,369 (0.98, 0.996) |

    std's means: 352,483 to 297,667 at default (16% less), 253,804 to 222,453 with `x86-64-v3` (12% less). "BitSet walk 1% of 1M" stayed within its spreads: std 12,624 to 12,899 before and 12,802 to 13,411 after at default, 12,930 to 13,407 and 12,368 to 12,838 with `x86-64-v3`.
- **Rust's default figure rose 15%, by layout.** With the fix, `bits_walk`'s inner loop is the same eight instructions at default flags (`lea; and; tzcnt; add; add; mov; test; jne`), with one store of the sum per pass added. In the linked bench binary it starts 48 bytes into a 64-byte line and crosses into the next; before the fix it started at a line's start. With the old archive swapped in, everything else unchanged, Rust took 287,302 and 292,560 ns; with the fixed one 338,575 and 343,459; with the fixed one built with `-C llvm-args=-align-loops=64`, 283,317 and 277,812 (0.952 and 0.935 of std's time). The plan's alignment note ([^alignment]) found the same effect on std's loop. The plan adds no alignment flag (Non-Goals), so the bench as committed shows Rust at 1.12 to 1.16 at default; the refresh of `docs/performance.md` at the end of the stack meets it.
- **Rust's `x86-64-v3` figure.** The old code, built here by cargo 1.97.1 (LLVM 22.1.6), has the `blsr; test; jne` loop that skips the sum, as the plan says, but its run took 226,736 ns, not the study's 197,418; after the fix it took 213,257 to 216,975. Zig's figure was 215,390 to 221,369 throughout, inside the plan's 200,000 to 230,000.
- **Stale in `docs/performance.md`, left for the refresh:** the "BitSet walk 50% of 1M" rows (lines 59-60, 296-297), the sentence at lines 655-656 on the 1% walk at `-O3`, and line 684's "`bit-set`'s insert, test, count and walks agree within 3%", since `bits_walk` now sums every pass.
- **Audit round 1, `docs/rationale.md`'s walk sentence.** The standard library's Why paragraph said every container's `next()` returns an address, then null; the plan's Documentation Impact named only the Not chosen line. Invariant restored: the paragraph states the walk convention every std container follows, in agreement with `iteration.md`'s rule and `docs/std/README.md`; it now adds that a `BitSet`'s `next(&i)` writes each element and returns true, then false, in the README's words. Only the documents read it.
