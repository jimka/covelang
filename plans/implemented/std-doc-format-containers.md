---
depends-on: [std-api-reference, module-and-trait-docs, std-doc-format-text]
---

# Doc Comments of std's Containers — Implementation Plan

## Overview

The second of four plans that write the doc comments of `lib/std` in the layouts the user decided on 2026-12-12, as `docs/conventions.md` states them: a function's description, `Parameters:`, `Returns:` and notes; a module doc comment with a description, `Example:` and `See:`; a function of a trait impl documented only where it differs from its trait's; a type's description, its members listed by the readers from their own comments; every `Example:` a whole file that `make test` compiles. Plan [module-and-trait-docs](module-and-trait-docs.md) made hover, completion, `cove query show` and the API pages show module doc comments, a trait function's doc for an impl function and a type's member list. Plan [std-doc-format-text](std-doc-format-text.md) added the tools this plan uses to `tools/docs/gen_api.py`: `--doc-format`, which checks the layouts against the index, and `--doc-dump`, which feeds `tools/docs/prose_check.py --before`.

This plan writes the doc comments of `std::list`, `std::deque`, `std::heap`, `std::slice`, `std::pool` and `std::sort`, each file in one pass. It changes comments only.

| Item | Count |
| --- | --- |
| Function doc comments in the layout | 173: 127 public, 46 internal |
| Functions of trait impls, kept and cut to what differs | 2: `Reverse<T>`'s `ops::Ord::compare` and `Handle<T>`'s `ops::Eq::equals` |
| Module doc comments | 6, all in full; no target files |
| Type doc comments | 16 structs, with their 39 fields' and 4 enumerators' comments |
| Traits | none in this group |

**Budget.** At most 2,200 added or changed comment lines in `lib/std` (an estimated 1,380 added and 410 rewritten for functions, 110 for module doc comments, 45 for type doc comments, 25 header lines moved); no code line; four line numbers in tests and documents; `docs/api/` regenerated.

---

## Architecture Decisions

### The text plan's rules and tools, applied to six more modules

Each function comment is rewritten by the table "How a comment is rewritten" of plan std-doc-format-text, and each module doc comment written from the file's header by its "A module doc comment from each file's header": every fact of the old comment stays, in the part where its reader looks for it. The check and the dump of that plan decide when the work is done. The precedent is that plan's rewrite of `std::string`.

### Two trait impl functions keep only what differs

Both add to their trait function's doc, so both keep a doc comment, cut to the addition; hover shows the trait's after it.

| Impl function | Its doc comment today | After |
| --- | --- | --- |
| `Reverse<T>`'s `ops::Ord::compare` | "Negative, 0 or positive as this value orders after, with or before `other` by T's `compare`." | "The opposite of `T`'s order: negative when this value orders after `other` by `T`'s `compare`, positive when before." |
| `Handle<T>`'s `ops::Eq::equals` | "Whether both name the same slot, or both are null." | "Equal when both name the same slot, or both are null." |

### Each module's example

| File | The example |
| --- | --- |
| `list.cove` | a `List<int>` pushed to, read by index and freed |
| `deque.cove` | a `Deque<int>` pushed at both ends and popped from the front |
| `heap.cove` | a `Heap<int>` popped least first |
| `slice.cove` | an array passed as a `Slice<const int>` and summed |
| `pool.cove` | a `Pool<T>` inserted into and read through its `Handle<T>` |
| `sort.cove` | an array sorted, then searched |

Each is a whole file of at most 12 lines, its imports included, with its statements in a function, and uses the module's main type as its guide page's first example does; `make test`'s `api/examples` compiles it.

### Type doc comments

Each type's doc comment is cut to its description, by plan std-doc-format-text's "A type's doc comment": what a value represents, its zero value, ownership and lifetime, and the rules between its fields, then optional `Example:` and `See:`; a member it lists in prose keeps that fact in the member's own comment, since hover lists the members.

### Internal names leave four public comments

Four public doc comments of this group name an internal name. Each describes the step in words instead:

| Declaration | Names today | In words |
| --- | --- | --- |
| `SegmentedList` | `_first_shelf_bits` | the size of the first shelf |
| `Slice::at` | `_at` | an out-of-line check that records the call's place |
| `Slice::slice` | `_slice` | the same |
| `small_sort` | `_quicksort` | the unstable sort's partitioning |

### The assert's line is quoted in four files

The comments above `List::at` grow, so its `assert` moves from the line std-code-conventions left it on. The commit that changes `list.cove` updates every place `grep -rn 'list.cove:[0-9]' tests docs` prints: `tests/project/test_asserts.sh` (three lines), `docs/spec/7-4-lowering.md`, `docs/std/libc.md` and `docs/build/projects.md`.

---

## Ordered Implementation Steps

1. **Re-read after the plans this one depends on have merged.**
    - The doc comments of the six modules' files. `feature/std-api-reference` moved facts from the tables of `docs/std/` into them, in today's prose form, and std-code-conventions moved the comments of one-line declarations onto their functions. They are this plan's starting text.
    - The header comments of the six files, which the module doc comments come from.
    - `docs/conventions.md`, "Doc comments", and plan std-doc-format-text's "How a comment is rewritten" and "A module doc comment from each file's header" (in `plans/implemented/` once it has merged).

    Check: `python3 tools/docs/gen_api.py --doc-format build/release/cove std::string` prints nothing, so the tools are in place.
2. **The old text.** Before any comment changes: `python3 tools/docs/gen_api.py --doc-dump build/release/cove std::list std::deque std::heap std::slice std::pool std::sort > <scratch>/old.md`, and each file's header, as plan std-doc-format-text's step 5 does.
3. **Rewrite,** one commit per row:

    | Commit | File | Functions | Module doc comments |
    | --- | --- | --- | --- |
    | 1 | `list.cove`, with the line numbers of [The assert's line](#the-asserts-line-is-quoted-in-four-files) | 67 | 1 |
    | 2 | `deque.cove`, `heap.cove` | 44, `Reverse<T>`'s `compare` cut | 2 |
    | 3 | `slice.cove`, `pool.cove` | 21, `Handle<T>`'s `equals` cut | 2 |
    | 4 | `sort.cove` | 43 | 1 |

    Also put every piece of code in backticks in the group's other doc comments (types, fields, constants), and fix the four comments of [Internal names leave four public comments](#internal-names-leave-four-public-comments). After each commit: `python3 tools/docs/gen_api.py --doc-format build/release/cove <its modules>` prints nothing, and `api/examples` builds the new examples.
4. **Facts kept.** Dump the six modules again into `<scratch>/new.md`, then `python3 tools/docs/prose_check.py --before <scratch>/old.md <scratch>/new.md`. Put back each item it lists, or name in `## Implementation Notes` where the fact now is. Then read `git diff --no-index --word-diff <scratch>/old.md <scratch>/new.md`, comment by comment, and each header's word diff: each fact is in the module doc comment or a `//` note.
5. **Last.** `make PROFILE=release api-docs`; `make docs`; `make test` through the memory-guarded wrapper. Check: no `FAIL` line; `test_asserts.sh` passes with the new line.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `lib/std/list.cove`, `deque.cove`, `heap.cove`, `slice.cove`, `pool.cove`, `sort.cove`: comments only |
| Modify | `tests/project/test_asserts.sh`, `docs/spec/7-4-lowering.md`, `docs/std/libc.md`, `docs/build/projects.md`: the assert's line |
| Modify | `docs/api/` (regenerated) |

---

## Verification

- `python3 tools/docs/gen_api.py --doc-format build/release/cove std::list std::deque std::heap std::slice std::pool std::sort` prints nothing.
- `prose_check.py --before` of the two dumps lists nothing that `## Implementation Notes` does not account for.
- By reading: the four public comments of [Internal names leave four public comments](#internal-names-leave-four-public-comments) name no `_` name.
- Hover over `std::list` in an import shows its module doc comment, and hover over `compare` in `Reverse<T>`'s impl shows its own sentence, then "From `Ord::compare`:" and the trait function's doc (manual).
- `make docs` and `make test` pass; `tests/std` runs as many tests as before.

---

## Potential Challenges

- **Generic methods with function-pointer parameters.** `sort_with`, `search_with` and the `Slice` methods take `inline int (*compare)(…)`. The parameter is listed by its name, `compare`, saying what it returns for which arguments; its own parameters are unnamed and need no items.
- **Return type lists.** `pop` returns `(T, bool)` and `search` returns `(size_t, bool)`: two items each, labelled as the signature writes them, `T` and `bool`, and `size_t` and `bool`.
- **The assert's line moves twice.** The module doc comment and the function comments above `List::at` both move it; the commit updates the four files once, to the final line.

---

## Critical Files

- `plans/implemented/std-doc-format-text.md`: the rewrite rules, the check and the dump.
- `docs/conventions.md`: the layout and its cases.

---

## Non-Goals

- **Code changes.** None.
- **Making the check part of `make test`:** plan std-doc-format-system.

---

## Implementation Notes

- **Internal names in public comments.** Of the four the plan lists, `SegmentedList`'s `_first_shelf_bits` and `small_sort`'s `_quicksort` were no longer in the public comments at the start point; `Slice::at` and `Slice::slice` named `_at` and `_slice`, and now say that Cove calls a twin that also takes the call's file and line. `sort.cove`'s constants are `static constexpr`, so internal by `docs/conventions.md`, and four public comments named them: `small_sort` (`SMALL_SORT`, `SMALL_SORT_STACK`), `sort_stable_with` (`STABLE_INSERTION`, `STABLE_STACK`), `sort_stable_scratch` and `Slice::sort_stable_scratch` (`STABLE_SCRATCH`). Each now gives the value: 32 elements, 4,096 bytes, 8 elements, 48 elements, which their cost paragraphs already stated.
- **Facts the dump comparison lists** (`prose_check.py --before` of the old and new dumps):
    - `i < len()` (12) and `i <= len()` (2): each `at`, `at_mut`, `remove`, `swap_remove` and `insert` now says it in the `i` item, "below `len()`" or "at most `len()`, which appends", with "only debug builds check it".
    - `==` and `!=`: cut from `Handle<T>`'s `equals`; `ops::Eq::equals`, shown after it, says that `==` calls it and `!=` negates it.
    - `start:end`, `*a`, `*b`, `*c`, `*pivot`, one `v[at]`: the internal `_range_failed`, `_median3`, `_pseudo_median`, `_swap`, `_swap_if_less` and `_partition` name these in their parameter items (`start`, `end`, `a`, `b`, `c`, `pivot`); `_partition_stable`'s `at` item keeps `v[at]`.
    - `_at`, `_slice`, `SMALL_SORT` (5 to 3), `SMALL_SORT_STACK`, `STABLE_SCRATCH` (4 to 2), `STABLE_STACK`: the internal names above, now in words or values; the internal comments keep theirs.
- **Headers.** Each file's old header is in its module doc comment, its guide reference in `See:`; `list.cove`'s and `deque.cove`'s notes on the growth functions and the `inline` hints stay `//` notes after the module doc comment.
- **Examples.** Each is at most 12 lines between its fences. To fit, `deque`, `heap` and `pool` take the container by a pointer parameter instead of declaring and freeing it, and `slice` sums recursively with `v[0]` and `v[1:]`. `api/examples` builds 18 examples, the six new ones among them.
- **`test_std_list.sh`.** Besides the four files the plan names, it quotes `List::at`'s and `SmallList::at`'s assert lines, now 247 and 702; the list commit updates it too.
- **Audit round 1 fix.** `sort.cove`'s ten `static constexpr` constants had `//` comments directly above them, which hover shows as their doc comments, with code outside backticks; the plan asks for backticks in the group's constants. Each is now a `/** */` doc comment, as std-doc-format-text made `fmt.cove`'s `BIG_LIMBS`, with its names, expressions and the Rust and driftsort constants in backticks. Rule restored: every declaration's doc comment in the six files is a `/** */` block or an end-of-line `//`, with code in backticks; only hover and completion read these, since the API reference leaves out statics.
- **Manual checks, by the tools behind hover.** `cove query show` of `Reverse<T>`'s `compare`, by its place, prints its own sentence, then "From `Ord::compare`" and the trait function's doc; `docs/api/std/list.md` opens with `std::list`'s module doc comment, its example as a fenced block. Hover itself, in VS Code, was not opened.
- **Sizes.** `lib/std`: 1,645 added and 417 removed comment lines, against 2,200; the code-unchanged check strips comments from the old and new files and finds the code the same. Function doc comments: 175, the two trait impl functions' included, as `--doc-dump` counts them before and after.
