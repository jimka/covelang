---
depends-on: [doc-examples-groundwork]
---

# Examples for the Containers — Implementation Plan

## Overview

The containers and the functions over slices get their examples: 225 of them, all plain Cove.

This is a group plan of phase 1. It is carried out as [How a group plan is carried out](implemented/doc-examples-groundwork.md#how-a-group-plan-is-carried-out) says; that section moves with its plan to `plans/implemented/` and is required reading. This plan adds the worklist, the hazards and the budget.

**Budget:** 4,300 lines added under `lib/std`, a hard limit, for 225 examples. The pilot's examples took 17.4 lines each, the three lines around the code included. No line of code changes, and `docs/api/` is generated and not counted.

---

## Architecture Decisions

The precedent is the pilot, [implemented/doc-example-section.md](implemented/doc-example-section.md).

### A `portable` module is used by its own path

`std::bitset::popcount::portable` and `std::map::group::portable` are imported as such, so the example is the same on every processor. The example says in a comment what the function is a step of, as its doc comment does.

### What sets near-identical functions apart

| Family | What each example shows |
| --- | --- |
| `List`, `SmallList`, `SegmentedList`, with the same function names | `List`: the plain use. `SmallList`: elements within the inline capacity, with the allocator `mem::failing` to show that no block is needed. `SegmentedList`: an element's address stays valid while others are pushed |
| `at`, `at_mut`; `iter`, `iter_mut`; `data`, `data_mut` | the first reads; the second changes the element in place, and the example reads the change back |
| `remove`, `swap_remove`, `truncate`, `pop`, `clear` | which elements stay, and in what order |
| `insert`, `put` of the maps | what happens when the key is there already |
| `sort`, `sort_stable`, `heapsort`, `small_sort`, and their `_with` forms | `sort_stable`: equal keys keep their order; `_with`: an order that `ops::Ord` does not give, such as descending; `sort_stable_scratch`: the caller's buffer |
| `Slice::sort` beside `sort::sort` | the method on a part of a list, the function on a whole array |

### Examples that do not run

None. Every example of this group runs.

---

## Worklist

Counted from the index on 2026-12-24. `--doc-format` prints the names of a module once it is in `EXAMPLE_MODULES`.

| Module | Functions | Types and variables | Examples |
| --- | --- | --- | --- |
| `std::list` | 62 | 8 | 70 |
| `std::bitset` | 17 | 2 | 19 |
| `std::bitset::popcount::portable` | 1 | 0 | 1 |
| `std::deque` | 19 | 2 | 21 |
| `std::heap` | 19 | 2 | 21 |
| `std::map` | 14 | 3 | 17 |
| `std::map::group::portable` | 6 | 1 | 7 |
| `std::set` | 11 | 1 | 12 |
| `std::slice` | 6 | 1 | 7 |
| `std::ordered` | 27 | 4 | 31 |
| `std::sort` | 19 | 0 | 19 |
| **Total** | 201 | 24 | **225** |

## Ordered Implementation Steps

1. Take the modules in the order of the worklist. For each: add it to `EXAMPLE_MODULES`, write its examples, and run `make test ONLY='api/examples'`. Check: `python3 -B tools/docs/gen_api.py --doc-format build/release/cove <module>` prints nothing.
2. Do the comment review over all of them.
3. Run `make PROFILE=release api-docs` and commit `docs/api/` alone.
4. Write the Implementation Notes: the comments read and changed, names added to the list above, findings in std.

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `lib/std/bitset.cove` |
| Modify | `lib/std/bitset/popcount/portable.cove` |
| Modify | `lib/std/deque.cove` |
| Modify | `lib/std/heap.cove` |
| Modify | `lib/std/list.cove` |
| Modify | `lib/std/map.cove` |
| Modify | `lib/std/map/group/portable.cove` |
| Modify | `lib/std/ordered.cove` |
| Modify | `lib/std/set.cove` |
| Modify | `lib/std/slice.cove` |
| Modify | `lib/std/sort.cove` |
| Modify | `tools/docs/gen_api.py`: lines of `EXAMPLE_MODULES`, and of `NO_EXAMPLE` if one is needed |
| Modify | `docs/api/`, by `make api-docs` |

## Verification

- `make test ONLY='api* tools project/test_vscode'` passes.
- `git diff -U0 <start> -- lib | grep '^[-+][^-+]' | grep -v '^+ *\*'` prints nothing but the opening and closing lines of one-line comments that became blocks, so no code changed.
- `git diff --numstat <start> -- lib` against the budget.
- `grep -c 'Example (not run):'` over the files gives 0.

## Potential Challenges

- **A pointer or slice that dangles.** A `push` may move the elements. Take no pointer across a call that grows the container, except where the example shows `reserve`'s promise.
- **Order.** `Map`, `Set` and their walks promise slot order only. Sum the values, or sort them, before asserting.
- **Capacity.** Assert `capacity() >= n`, never the exact number, except for `SmallList`'s inline capacity.
- **Preconditions.** Debug builds assert an index or a length, so an example that breaks one aborts. `small_sort` and `push_last` have such preconditions: read them first.
- **Leaks.** Every container is freed by `defer`. LeakSanitizer fails an example that forgets.

## Critical Files

- [doc-examples-groundwork.md](implemented/doc-examples-groundwork.md): the common part.
- [docs/conventions.md](../docs/conventions.md#examples-and-markdown).
- The pilot: [lib/std/pool.cove](../lib/std/pool.cove), [lib/std/os.cove](../lib/std/os.cove), [lib/std/posix/wait.cove](../lib/std/posix/wait.cove).

## Non-Goals

- Changes to std's behaviour, and changes to other sections of a doc comment.
- Changes to documents other than this plan: `doc-examples-required` updates them once.
- Examples for the modules' C types, constants and trait impls, which need none.

## Implementation Notes

- **The budget holds after a second pass.** The first draft of the 225 examples was about 180 lines over it. The longest ones were then shortened, and calls that fail alike now share one `assert`, as the pilot's do. The branch adds 4,299 lines under `lib/std` and removes 6, of the one-line comments that became blocks.
- **A capacity of 0 is asserted for an empty or freed container.** The plan allows no exact capacity but `SmallList`'s inline one. 0 is no growth policy: it says that the container holds no block. Every other capacity is compared with `>=`, or with the one read before.
- **`Deque::capacity` also asserts a power of two,** which its doc comment promises.
- **`popcount::portable::count` is not called a step of `BitSet::count`,** although the plan asks for it. On x86-64 a target file replaces it, so its example says that it counts as `BitSet::count` does.
- **No `Example (not run):`** and no new entry of `NO_EXAMPLE`.
- **The comment review** read all comments of the 225 examples, 334 at the tip. The writer's own reading changed 12, one of them false: `Slice::sort_stable`'s example sorted 7 elements and said that they fit in the buffer on the stack, but below 8 elements the sort inserts and uses no buffer.
- **The independent review's first round** had six blocking findings, all fixed:
    - `put` was called with keys and values that own memory, for which its doc comment names `insert`: `Map::remove`, `Map::free`, `OrderedMap::free`.
    - `Slice::sort_stable`'s example showed no equal elements. It now sorts cards of equal rank.
    - The comment on `popcount::portable::count` above was false on x86-64.
    - `SmallList::data`'s comment said that an empty `List` gives null, which holds only before its first growth.
    - `portable::load`'s example did not import `size_t`.
    - Four examples advanced a walk inside an `assert`, which a release build drops.
- **The second round** had no blocking finding. It found that the set examples dropped `insert`'s `found` for keys that own memory, as `put` does; four examples now test it.
- **No bug in std was found.**
