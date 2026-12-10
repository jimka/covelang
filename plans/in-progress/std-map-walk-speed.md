---
depends-on: [std-licence-notes]
---

# Map walk and rehash a group at a time — Implementation Plan

## Overview

Two changes to `lib/std/map.cove`, which `Map` and `std::set`'s `Set` share. First, the walk `Iter<E>` keeps a pointer to the first slot of the group it is walking, set when it loads a group, so `next()` computes each slot as that pointer plus the mask's lowest bit. Second, `_Table::rehash` walks the old table a group at a time with `group::match_full`'s mask instead of one control byte at a time through `_Table::next`. `_Table::next` then has no caller in `lib/std` and is removed. Its one other caller, the white-box test helper `group_of` in `tests/std/source/map_test.cove`, moves to `m.iter()`. The walk convention stays as it is: `iter()` and `iter_mut()` return a walk whose `next()` gives addresses, then null.

The plan is written against `feature/std-licence-notes` at c51e6637, the tip of the unmerged stack, whose `lib/std/map.cove` is the one quoted here. Line numbers are that commit's.

**Budget: at most 8 added lib lines and a net change of at most 0 lines in `lib/std/map.cove`**, counted by the formula in `## Verification` (closing-brace lines included). The estimate is +5 lines (one field, one store, three for the nested rehash loop) and -9 lines (`_Table::next` and its doc comment and blank line), so about -4 net. Tests: `group_of` is rewritten at about the same size, 10 lines. Docs and ssot: about 10 changed lines.

---

## Architecture Decisions

### The walk keeps the current group's first slot

`Iter<E>` gains a field `E *_group`, the first slot of the group being walked. `next()` sets it to `self._slots + self._base` right after it loads a group's mask, and computes `E *slot = self._group + group::lowest(self._full);`. `_slots`, `_ctrl`, `_cap` and `_base` stay, so the end test and the first step from one group before slot 0 stay as they are.

The precedent is std's own probe: `_Table::find` keeps its group's first slot rather than the group's number (`maps.md`, plan `std-map-speed`: "the probe keeps its group's first slot rather than the group's number, saving a shift and a register"). Hashbrown's `RawIterRange` keeps a running data pointer the same way. Today's `next()` adds `_slots + _base` again for every element, so clang 20 emits two `lea`s per element for the base, and clang 22 places the refill block inside the element path.[^cause]

### The default-flags trade-off is a plan choice

The group pointer is measured faster in three of the four builds and was measured 2% slower in the fourth, clang 20 at default flags. This plan accepts that trade-off. It is a plan choice, not the user's, and open to change.[^tradeoff] The figures:

| build | before | after | change |
| --- | --- | --- | --- |
| clang 20, default (study) | 5.74 to 5.81 µs | 5.88 to 5.90 µs | about 2% more |
| clang 20, default (this plan, busy machine) | 5.98 to 6.30 µs | 5.63 to 6.13 µs | within noise |
| clang 20, `x86-64-v3` | 5.30 to 5.54 µs | 5.00 to 5.14 µs | 6 to 12% less |
| clang 22, default | 8.09 to 8.35 µs | 6.11 to 6.29 µs | 24 to 26% less |
| clang 22, `x86-64-v3` | 8.26 to 8.52 µs | 5.10 to 5.52 µs | 35 to 40% less |

The first row is from the bench-gaps study. The other rows are from one run each of `map_test::walks_10000_entries` for this plan, on a machine that other work was loading: in one pair, Rust's walk moved from 5.99 to 7.94 µs with no change on its side. Two other shapes measured slower in every build and are not used.[^variants]

### rehash walks the old table a group at a time

The loop over the old table in `_Table::rehash` becomes two nested loops. The outer one steps `base` over the first slots of groups. The inner one takes `group::match_full(group::load(self.ctrl + base))` and visits each set bit, as `_Table::find`'s tag loop does ([lib/std/map.cove:144](lib/std/map.cove#L144)). The order of the slots it visits is the same as today's, slot order, so every key lands in the same slot of the new table as before.[^rehash]

### `_Table::next` is removed

After the rehash change, `_Table::next` has no caller in `lib/std` (`cove query refs _Table::next` in `tests/std` lists only `rehash` and `group_of`). It is removed. `group_of` finds the key by a walk from `m.iter()` and computes the slot index from the entry's address.

---

## Internal Structure

The walk after the change (doc comments unchanged except where step 1 says otherwise):

```cove
struct Iter<E> {
    E *_slots;               // the table's slots
    const uint8_t *_ctrl;    // the table's control bytes
    size_t _cap;             // the table's slots: 0, or a power of two at least group::WIDTH
    size_t _base;            // the first slot of the group being walked; one group before slot 0 at the start
    uint64_t _full;          // the full slots of that group not yet returned, marked as group::match_full marks them
    E *_group;               // _slots + _base, set when the group is loaded, so each slot is one add from it
}

        while (self._full == 0) {
            self._base += group::WIDTH;    // the first time, from one group before slot 0 to slot 0

            if (self._base >= self._cap) {
                return nullptr;
            }

            self._full = group::match_full(group::load(self._ctrl + self._base));
            self._group = self._slots + self._base;
        }

        E *slot = self._group + group::lowest(self._full);
```

The rehash loop:

```cove
        for (size_t base = 0; base < self.cap; base += group::WIDTH) {
            for (uint64_t full = group::match_full(group::load(self.ctrl + base)); full != 0; full &= full - 1) {
                size_t i = base + group::lowest(full);
                uint64_t hash = ((const K *)(const void *)(self.slots + i * size)).hash(0);
                size_t j = t.free_slot(hash);
                t.ctrl[j] = (uint8_t)(hash >> TAG_SHIFT);
                memcpy(t.slots + j * size, self.slots + i * size, size);
            }
        }
```

---

## Ordered Implementation Steps

1. **`lib/std/map.cove`, `Iter<E>`** ([lib/std/map.cove:39](lib/std/map.cove#L39)): add the field `E *_group;` last, with the comment shown in `## Internal Structure`. In `next()` ([lib/std/map.cove:52](lib/std/map.cove#L52)), add `self._group = self._slots + self._base;` after the `match_full` load, and change the slot line to `E *slot = self._group + group::lowest(self._full);`. Check: `grep -n '_slots + self._base + group::lowest' lib/std/map.cove` finds nothing.
2. **`lib/std/map.cove`, `_Table::iter`** ([lib/std/map.cove:88](lib/std/map.cove#L88)): add `nullptr` as the last element of the compound literal: `(Iter<E>){ (E *)(void *)self.slots, self.ctrl, self.cap, (size_t)0 - group::WIDTH, 0, nullptr }`. `_group` is never read before the first load sets it.
3. **`lib/std/map.cove`, `_Table::rehash`** ([lib/std/map.cove:222](lib/std/map.cove#L222)): replace the `for (size_t i = self.next(0); …)` loop with the nested loops shown in `## Internal Structure`.
4. **`lib/std/map.cove`, `_Table::next`** ([lib/std/map.cove:99](lib/std/map.cove#L99)): delete its doc comment, its body and the blank line after it. Check: `grep -n 'next(size_t' lib/std/map.cove` finds nothing.
5. **`tests/std/source/map_test.cove`, `group_of`** ([tests/std/source/map_test.cove:379](tests/std/source/map_test.cove#L379)): rewrite it on a walk, and change its doc comment to "The group of the slot that holds key `n` in `m`, found by a walk; the key is in the map.":

    ```cove
    static size_t group_of(const Map<Homed, int> *m, int n) {
        auto it = m.iter();
        const Entry<Homed, int> *e = it.next();

        while (e.key.n != n) {
            e = it.next();
        }

        return (size_t)(e - (const Entry<Homed, int> *)(const void *)m._table.slots) / group::WIDTH;
    }
    ```

    Check: `grep -rn '_table\.next' tests/ lib/` finds nothing.
6. **Docs and ssot**, as `## Documentation Impact` lists.
7. Run `## Verification`.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `lib/std/map.cove` |
| Modify | `tests/std/source/map_test.cove` |
| Modify | `docs/std/map.md` |
| Modify | `docs/std/set.md` |
| Modify | `.agents/ssot/iteration.md` |
| Modify | `.agents/ssot/maps.md` |

---

## Expected Behaviour

No behaviour changes; the existing tests pin it (unit-testable, `tests/std`):

- A walk visits each entry once, in slot order, then returns null: `iteration_visits_each_entry_once`, `set_iteration_visits_each_key_once`.
- A walk of an empty map or set returns null at once and allocates nothing: `a_walk_of_an_empty_map_allocates_nothing`, `s.iter().next() == nullptr`.
- A walk skips groups that removals emptied: `a_walk_skips_emptied_groups`.
- Removing the entry just returned does not disturb the walk; `iter_mut` changes values and frees string keys: the `iter_mut_*` tests.
- Growth keeps every entry and places keys as before, since the rehash visits the old slots in the same order: `capacity_grows_by_doubling`, `churn_reuses_slots_without_growing`, `probes_visit_groups_in_triangular_order` (through the new `group_of`), and the failed-growth tests.

---

## Verification

1. **Size:** `git diff -U0 c51e6637 -- lib/std/map.cove | grep -E '^[+-]' | grep -vE '^(\+\+\+|---)' | grep -vE '^[+-]\s*(//.*)?$'` — count `+` and `-` lines. At most 8 `+` lines, and `+` minus `-` at most 0.
2. **std's tests, as `make test` runs them** (each wrapped in the machine's heavy lock, never `make test` itself): in `tests/std`, `cove test --filter map_test` and `cove test --filter set_test`, in debug, `--release` and `--release --cflag -UNDEBUG`. Once more in debug in a copy of `tests/std` whose `cove.project` adds `-fsanitize=undefined` to `[build]`'s `cflags` and `ldflags`. Every run passes.
3. **Timings** (single benches only, release profile, under the lock): in a copy of `bench/compare` linked to its foreign archives, `cove test --bench --filter map_test::walks_10000_entries` before and after the change, in the four builds of the table above: clang 20 and the clang 22 cove that `bench/compare/run.py` builds into `build/compare-clang22`, each at default flags and with `--cflag -march=x86-64-v3 --cflag -mpclmul`. Then `--filter map_test::puts_10000_keys` at default flags, before and after. Expect the walk figures of the table and puts 3 to 5% lower. Record the figures in `## Implementation Notes`; they go into no document.

---

## Documentation Impact

- **`docs/std/map.md`**, cost table: `m.iter()`'s cost "a copy of five words" becomes "a copy of six words" (line 128). The rebuild row (line 127) adds "a load of each group of the old table's control bytes" before "and per entry a hash, a probe and a copy of the slot".
- **`docs/std/set.md`**, line 72: "a copy of five words" becomes "a copy of six words".
- **`.agents/ssot/iteration.md`**, plan choices (line 11): replace "`_Table::next(at)` stays for `rehash`." with "`_Table::next(at)` was removed when `rehash` moved to the group walk (plan std-map-walk-speed)." Add after "as Abseil's and hashbrown's iterators do": "The walk keeps the current group's first slot, so each element is one add from it (plan std-map-walk-speed, 2026-12-09), accepted with the figures of that plan's table, 2% slower than before at default flags on clang 20 in the study that proposed it, faster elsewhere." Known gap (line 29): keep the bullet and add at its end: "Plan std-map-walk-speed added the group pointer (12% less with `x86-64-v3` and 25% less on clang 22 in its measurements); the stack's refresh of `docs/performance.md` measures the gap again."
- **`.agents/ssot/maps.md`**, plan choices of `std-map-speed`: after "the probe keeps its group's first slot rather than the group's number, saving a shift and a register;" add "the walk and `rehash` read the table a group at a time with `group::match_full`'s mask, and the walk keeps its group's first slot (plan std-map-walk-speed, 2026-12-09);".
- **Not changed, for the stack's refresh:** `docs/performance.md`'s `Map walk 10000` and `Map put 10000 u64` rows, and its LLVM bullet "Walking a 10,000-entry `Map` takes 24 to 37% longer on clang 22…" (line 635), which this change makes stale: clang 22 then walks within a few percent of clang 20. The end-of-stack refresh rewrites that bullet from its new run. `docs/rationale.md`'s walk cost sentence (0.64 ns an entry, plan std-iteration-convention's prototype) quotes a dated measurement and stays.

---

## Potential Challenges

- **Layout noise.** A tight loop's figure moves by up to 8% with its address alone, and other planners load the machine. Run each timing at least twice and compare ratios to Rust's walk in the same run, not raw figures across runs.
- **A walk struct grows to six words.** No API exposes its fields, and no debugger script reads `map::Iter` (`editors/vscode/debugger/` covers `Str`, `String`, `List`, `SmallList` and `Error`).

---

## Critical Files

- [lib/std/map.cove](lib/std/map.cove): `Iter<E>`, `_Table::iter`, `_Table::next`, `_Table::rehash`, and `_Table::find`, the precedent for keeping a group's first slot and for the mask loop.
- [lib/std/set.cove](lib/std/set.cove): uses `_Table` and `Iter` unchanged.
- [tests/std/source/map_test.cove](tests/std/source/map_test.cove) and [tests/std/source/set_test.cove](tests/std/source/set_test.cove).
- [.agents/ssot/maps.md](.agents/ssot/maps.md), [.agents/ssot/iteration.md](.agents/ssot/iteration.md).

---

## Non-Goals

- No new rows in `docs/performance.md`; one full refresh runs at the end of the stack.
- No count of entries left to stop the walk after the last entry, as hashbrown does: not asked for, and not measured.
- No advice in `docs/std/map.md` to `reserve` before a known number of puts, which the study measured at 87% less on the put row: a separate documentation change.
- No change to the walk convention, the group width or `std::map::group`.

---

## Notes

[^cause]: From the bench-gaps study (sections 5 and 6), on clang 20 at default flags: today's per-element path is 12 instructions and one taken jump, with `lea r,[rbx+2*rbx]; lea r,[r10+8*r]` recomputing the group's base for each element. On clang 22 the same C gives 15 instructions and two taken jumps, because the refill block sits inside the element path. With the group pointer, clang 22 places the refill out of line.

[^tradeoff]: The user's decision of 2026-12-09 asked for this change and for the 2% at default flags on clang 20 to be settled: by a variant without it, or else by stating the trade-off as a plan choice. No variant tried avoided it (see the next note). Std's goal is the fastest result on both compilers, so the plan takes the change: it is 6 to 40% faster in three builds and at most about 2% slower in one, and in this plan's own run at default flags on clang 20 it read within the noise of the build before it. Only clang 20 builds std in `make test` and in users' builds (`c-compiler.md`); clang 22 matters for the bench's clang 22 column and for a later move to a newer LLVM.

[^variants]: Tried and rejected. In the study, walking two groups per step (6.9 to 7.06 µs at default flags) and a walk returning a bool and writing the address (5% slower at default flags, 20% slower with `x86-64-v3`). For this plan, a walk of four words in hashbrown's shape: a pointer to the group after the current one, the next group's control bytes, the groups left and the mask, with the slot at `_group - WIDTH + lowest`. It measured slower than today's walk in three of the four builds (6.46 to 6.77 µs at default flags, 5.87 to 6.30 with `x86-64-v3`), because clang kept the `- WIDTH` as a separate add in the element path. A shape that loads the first group in `iter()`, so the pointer names the current group, was written but not measured before this plan was finished. An implementer with time may measure it, but the plan does not depend on it.

[^rehash]: From the bench-gaps study, section 10: in a bench binary holding only the put pairs, `_Table::rehash` took 32% of the samples, where hashbrown's `reserve_rehash` took 14%. Std's loop tests one control byte at a time (`cmp byte; jns`), a branch the processor cannot predict at 40 to 80% full. In the full binary, one run, the group loop measured 116,461 to 119,559 ns before and 111,014 to 115,171 ns after, 3 to 5% less. It passed `tests/std`'s map and set tests.

---

## Implementation Notes

**Size.** `## Verification`'s formula counts 12 `+` and 14 `-` lines in `lib/std/map.cove`, net -2, against the budget of at most 8 `+` and a net of at most 0. The four `+` lines over the budget are the rehash loop's four statements, unchanged but indented one level deeper inside the inner loop the plan specifies; `git diff -w` gives 8 `+` and 10 `-`. The plan's estimate counted the new lines only, so the shape it specifies is kept as written rather than bent to avoid the indentation.

**Timings.** Each figure is the range of the medians `std::bench` printed for `Map walk 10000` (five per run) over two runs of `map_test::walks_10000_entries`, in the release profile, each run alone under the heavy lock (2026-12-10, Ryzen 9 7900, WSL2), in copies of `bench/compare` linked to foreign archives built with the matching flags; the clang 22 builds use a cove built in the worktree's `build/compare-clang22` from the branch's sources. The ratio is Rust's `HashMap` with SipHash over std in the same run, higher meaning std faster.

| build | before | after | Rust / std before | Rust / std after |
| --- | --- | --- | --- | --- |
| clang 20, default | 5.49 to 5.83 µs | 5.65 to 5.87 µs | 0.936, 0.949 | 0.908, 0.908 |
| clang 20, `x86-64-v3` | 4.97 to 5.15 µs | 4.50 to 4.67 µs | 0.948, 0.959 | 1.03, 1.06 |
| clang 22, default | 5.74 to 5.89 µs | 5.57 to 5.69 µs | 0.940, 0.892 | 0.928, 0.896 |
| clang 22, `x86-64-v3` | 5.28 to 5.59 µs | 4.44 to 4.67 µs | 0.898, 0.874 | 1.05, 1.05 |
| puts, clang 20, default | 113.0 to 121.3 µs | 103.9 to 114.1 µs | 1.95, 2.00 | 2.03, 2.04 |

So the walk takes about 9% less with `x86-64-v3` on clang 20, about 16% less with it on clang 22, level at default flags on clang 22 (3% less in raw figures, within the runs' noise by the ratios), and about 3% more at default flags on clang 20, a little more than the study's 2%, consistent in both runs against Rust's figure. The trade-off is the one the plan accepted (its `[^tradeoff]` note). The clang 22 builds before the change measured 5.3 to 5.9 µs, not the 8.1 to 8.5 µs of the plan's table: the stack's tip already walks within a few percent of clang 20 on clang 22, so the gain there is smaller than the plan expected. The rebuild took about 6% less on the put benchmark (medians 103.9 to 114.1 µs against 113.0 to 121.3), as the plan expected, 3 to 5%.

**Not tried.** The plan's untried shape that loads the first group in `iter()` was not measured: it needs more lines than the budget leaves.

**Stale text for the stack's refresh.** `docs/performance.md`'s `Map walk 10000` and `Map put 10000 u64` rows, and its LLVM bullet on the map walk taking 24 to 37% longer on clang 22, which this branch's before figures already contradict.

**Audit round 1.** The ssot's known-gap sentence in `.agents/ssot/iteration.md` had copied the plan's expected gains (12% and 25%), which these measurements contradict. Invariant restored: a figure the ssot attributes to this plan is one this plan measured; the plan-choice sentence and the known-gap sentence now quote the Timings table above (the plan-choice sentence names the Implementation Notes, not the plan's opening table, whose figures were not reproduced), and nothing else reads them.
