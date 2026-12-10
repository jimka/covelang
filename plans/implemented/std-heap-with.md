---
depends-on: [std-binary-heap, std-sort-with]
---

# std::heap's Comparator Steps — Implementation Plan

## Overview

`std::heap` gets `heapify_with`, `push_last_with` and `pop_to_last_with`: its three steps over a caller's `Slice<T>`, each ordered by a comparator the caller passes, as `sort::sort_with` sorts by one. A comparator is a pointer to a function `int compare(const T *a, const T *b)` that is negative when `a` orders before `b`. The parameter is `inline`, so each function passed gets its own copy of the step, and the C compiler inlines it as it inlines `<` (spec 8.1, 8.5). The work is in [lib/std/heap.cove](../lib/std/heap.cove), its tests in [tests/std/source/heap_test.cove](../tests/std/source/heap_test.cove), its page [docs/std/heap.md](../docs/std/heap.md), and it closes the open plan choice "No comparator variants yet" of [.agents/ssot/heaps.md:16](../.agents/ssot/heaps.md#L16).

The existing `heapify`, `push_last` and `pop_to_last` become the `_with` steps called with `sort::less<T>`, as `sort` is `sort_with` over `less<T>` ([lib/std/sort.cove:44](../lib/std/sort.cove#L44)). So the module keeps one set of steps: `sift_up`, `sift_down` and `least_child` lose their `ops::Ord` bound and take the comparator last. `Heap<T>`'s methods pass `sort::less<T>` to them. Measured in a prototype, every copy built this way compiles to the same instructions as today's, for `int`, `Str` and a 32-byte record.[^same-code] `Heap<T>` itself takes no comparator.

**Budget (hard):** `lib/std/heap.cove` at most **120** code lines and **225** lines in all, by the formulas in `## Verification` (today 108 and 196; the prototype of this plan's file has 117 and 222). No other file in `lib/std` or `src/` changes. Tests and documents are outside the budget.

---

## Decisions Made by the User

- 2026-12-06: "`_with` variants once std-sort-with lands": std::heap's comparator variants follow `sort::sort_with`.
- 2026-12-08: yes to this follow-up plan, which adds `heapify_with`, `push_last_with` and `pop_to_last_with` over a `Slice`.
- Standing: the simplest design within a hard budget; std's zero-cost rule (a caller pays only for what they use); accurate developer information; each plan adds only its own benchmark rows to `docs/performance.md`, plus Zig rows for any new comparison.

## Architecture Decisions

### The steps take an `inline` comparator, as `sort_with` does

Each `_with` step takes `inline int (*compare)(const T *, const T *)` as its last parameter, three-way and by `const` pointer, the type `sort_with` takes ([lib/std/sort.cove:52](../lib/std/sort.cove#L52)). The steps read it only by whether it is negative. So `sort::less<T>`, which returns -1 or 0, serves them, and any three-way comparator a caller already wrote for `sort_with` serves both modules.[^precedent]

### One set of steps: the plain steps are the `_with` steps over `sort::less<T>`

`heapify<T: ops::Ord>(items)` calls `heapify_with<T>(items, sort::less<T>)`, and `push_last` and `pop_to_last` call their `_with` steps the same way. `sift_up`, `sift_down` and `least_child` drop `: ops::Ord` and take the comparator last. Every comparison in them changes from `a < b` to `compare(&a, &b) < 0`. `Heap<T>::push` and `Heap<T>::pop` pass `sort::less<T>` to `sift_up` and `sift_down`. This costs nothing: the prototype's copies gave identical machine code at `-O2`, and a `_with` step by a descending comparator took the time of the plain step.[^same-code]

| Today, in `least_child` | After |
|---|---|
| `first + (data[first + 1] < data[first])` | `first + (compare(&data[first + 1], &data[first]) < 0)` |
| `data[right] < data[left] ? right : left` | `compare(&data[right], &data[left]) < 0 ? right : left` |
| `if (!(x < data[parent]))` in `sift_up` | `if (!(compare(&x, &data[parent]) < 0))` |

### The debug `assert`s move into the `_with` steps

`push_last_with` and `pop_to_last_with` hold the `assert(items.len > 0);` that `push_last` and `pop_to_last` hold today, with the same text. The plain steps reach it through the call, so the existing tests that expect the abort text `items.len > 0` keep passing.

### `Heap<T>` keeps `ops::Ord` and takes no comparator

`Heap<T>`'s order stays its element type's `ops::Ord`, the same at every call. A queue in another order is either a key type with its own `impl ops::Ord` (`Reverse<T>`, `routes.cove`'s `Reached`), at no cost, or a `List<T>` driven by `push` then `push_last_with`, and `pop_to_last_with` then `pop`, which `docs/std/heap.md` shows. A comparator inside `Heap<T>` would not be free, so this plan does not add one.[^heap-comparator]

### One std benchmark, no `docs/performance.md` rows

`tests/std` gets one `[[bench]]`, `pops_100000_ints_to_last_with`, which compares the `_with` steps by a descending comparator with the plain steps on the same 100,000 random `int`s. That pins "costs the same" with a number, as `sorts_100000_ints_with` does for `sort_with` ([tests/std/source/sort_test.cove:1014](../tests/std/source/sort_test.cove#L1014)). `bench/compare` gets no new work, so `docs/performance.md` gets no row, Zig's included.[^no-compare]

### Names stay; plan std-internal-names renames them later

This plan keeps the names `sift_up`, `sift_down` and `least_child`, and the "internal" row of `docs/std/heap.md`. Plan std-internal-names runs after this one and gives exported internal steps a leading `_`. Its tables were written before `std::heap` existed and list no heap names, so its implementer must apply its rule to these three (see Potential Challenges).[^internal-names]

---

## Public API

`std::heap`, new (doc comments as written here):

```cove
/**
 * Orders the elements of items into a heap in place in O(n), first the element that `compare` orders before the
 * others; `compare` is negative when its first element orders before its second, as `sort::sort_with`'s is. Each
 * function `compare` names gets its own copy, so the C compiler can inline it.
 */
void heapify_with<T>(Slice<T> items, inline int (*compare)(const T *, const T *));

/**
 * Adds the last element of items to the heap that the elements before it form by `compare`, in O(log n), as
 * `push_last` does by `<`; items must not be empty.
 */
void push_last_with<T>(Slice<T> items, inline int (*compare)(const T *, const T *));

/**
 * Moves the first element of the heap that items forms by `compare` to its last place, in O(log n), leaving the
 * elements before it a heap by `compare`, as `pop_to_last` does by `<`; items must not be empty.
 */
void pop_to_last_with<T>(Slice<T> items, inline int (*compare)(const T *, const T *));
```

Changed, same meaning, now through the `_with` steps:

```cove
/** Orders the elements of items into a heap in place, the least first, in O(n): `heapify_with` by `sort::less`. */
void heapify<T: ops::Ord>(Slice<T> items);
void push_last<T: ops::Ord>(Slice<T> items);      // doc comment unchanged
void pop_to_last<T: ops::Ord>(Slice<T> items);    // doc comment unchanged

// The steps, still exported because the copies call them; doc comments unchanged.
void sift_up<T>(T *data, size_t top, size_t hole, T x, inline int (*compare)(const T *, const T *));
void sift_down<T>(T *data, size_t n, size_t hole, T x, inline int (*compare)(const T *, const T *));
inline size_t least_child<T>(const T *data, size_t first, size_t n, inline int (*compare)(const T *, const T *));
```

Unchanged: `Heap<T>` and its methods (still `impl<T: ops::Ord>`), `Reverse<T>`, `ARITY`, the passed-on names.

---

## Implementation

The plain steps keep `sort`'s three-line shape ([lib/std/sort.cove:44-46](../lib/std/sort.cove#L44)), and each `_with` step is today's body with `compare` passed to the steps:

```cove
void heapify<T: ops::Ord>(Slice<T> items) {
    heapify_with<T>(items, sort::less<T>);
}

void heapify_with<T>(Slice<T> items, inline int (*compare)(const T *, const T *)) {
    if (items.len < 2) {
        return;
    }

    for (size_t i = (items.len - 2) / ARITY + 1; i-- > 0;) {
        sift_down<T>(items.data, items.len, i, items.data[i], compare);
    }
}

void pop_to_last_with<T>(Slice<T> items, inline int (*compare)(const T *, const T *)) {
    assert(items.len > 0);    // debug builds only
    T least = items.data[0];
    sift_down<T>(items.data, items.len - 1, 0, items.data[items.len - 1], compare);
    items.data[items.len - 1] = least;
}
```

Order in the file: `heapify`, `heapify_with`, `push_last`, `push_last_with`, `pop_to_last`, `pop_to_last_with`, then the steps. The comment before the steps ([lib/std/heap.cove:143](../lib/std/heap.cove#L143)) becomes, as sort's does at [lib/std/sort.cove:236](../lib/std/sort.cove#L236):

```cove
// The steps of the heap, exported because its copies call them (spec 8.1). They read a comparator only by whether it
// is negative, which is all sort::less promises.
```

The C names of the copies follow spec 8.5: in a module `main`, `heap::heapify<int>` calls `std__heap__heapify_with__int__fn__std__sort__less__int`, and `heap::heapify_with<int>(s, descending)` calls `std__heap__heapify_with__int__fn__main__descending`.

---

## Ordered Implementation Steps

1. **Check the base.** The worktree is on top of `feature/std-binary-heap` with std-sort-with in: `grep -n 'inline int less<T: ops::Ord>' lib/std/sort.cove` finds one line, and `lib/std/heap.cove` exists. Build the worktree's compiler with `make` (one heavy job at a time, as the user's guarded-test-runs rule says). If plan std-internal-names has landed already, use its names for the three steps (`_sift_up` and so on) everywhere below.

2. **Edit `lib/std/heap.cove`.**
    - The module comment ([lines 5-7](../lib/std/heap.cove#L5)): "and the same steps over a caller's Slice<T>" becomes "and the same steps over a caller's Slice<T>, by `<` or by a comparator".
    - `Heap<T>::push` ([line 66](../lib/std/heap.cove#L66)): `sift_up<T>(self._items.data_mut(), 0, self._items.len() - 1, x, sort::less<T>);`. `Heap<T>::pop` ([line 83](../lib/std/heap.cove#L83)): `sift_down<T>(data, n, 0, last, sort::less<T>);`.
    - Replace `heapify`, `push_last` and `pop_to_last` ([lines 115-141](../lib/std/heap.cove#L115)) by the six functions of Public API and Implementation, `push_last` and `pop_to_last` keeping their doc comments, `heapify` taking the new one-line comment.
    - In `sift_up`, `sift_down` and `least_child` ([lines 145-196](../lib/std/heap.cove#L145)): drop `: ops::Ord`, add the parameter `inline int (*compare)(const T *, const T *)` last, pass `compare` to every step they call, and rewrite every `<` between elements as the table in Architecture Decisions shows. Comments and doc comments stay.
    - Check: `grep -n 'ops::Ord' lib/std/heap.cove` lists only the module comment, the `impl<T: ops::Ord> Heap<T>`, `Reverse`'s impl and the three plain steps (6 lines); `grep -c 'sort::less<T>' lib/std/heap.cove` gives 5; no line is over 120 columns; the size formulas of Verification, item 1.

3. **Add tests to `tests/std/source/heap_test.cove`** (the cases of Expected Behaviour). The module comment ([lines 5-6](../tests/std/source/heap_test.cove#L5)) adds "and their `_with` forms by a comparator". New helpers, each with a doc comment:
    - `static int descending(const int *a, const int *b)`, `(*a < *b) - (*a > *b)`, as `sort_test.cove`'s `descending`;
    - `static bool in_descending_heap_order(Slice<const int> s)`, `in_heap_order` with `>`;
    - `static int by_second_word(const Record *a, const Record *b)`, three-way on `payload[1]`, which `record_of` sets to `k ^ 0x5555`, an order of keys other than `<`;
    - `static int never_called(...)`, which calls `test::check(false)` and returns 0, as [tests/std/source/sort_test.cove:256](../tests/std/source/sort_test.cove#L256).

    New tests: `pop_to_last_with_leaves_each_array_ascending_by_a_descending_comparator`, `push_last_with_joins_the_heap_before_it_by_the_comparator`, `a_list_of_records_pops_by_another_field_with_their_payloads`, `heapify_with_of_none_or_one_never_compares`, `push_last_with_checks_its_slice`, `pop_to_last_with_checks_its_slice` (both shaped as `push_last_checks_its_slice`), and the bench `pops_100000_ints_to_last_with`: `bench::compare("heap::pop_to_last_with<int>", "heap::pop_to_last<int>")`, each iteration copying `input` into `output` and then running `heapify` and `LARGE` calls of `pop_to_last` in the plain or the `descending` form, then `bench::keep(output)`. Test loops count in `size_t`, the type of the bounds they are compared with. Check: the runs of step 4.

4. **Run the tests in `tests/std`** with the worktree's `build/debug_checked/cove`: `cove test --filter heap_test`, then `cove test --release --cflag -UNDEBUG --filter heap_test`, both all passing (25 tests), then `cove test --bench --filter pops_100000_ints_to_last_with`. Then the manual `objdump` check of Expected Behaviour.

5. **Edit `docs/std/heap.md`** (Documentation Impact).

6. **Edit `docs/rationale.md` and `docs/from-c.md`** (Documentation Impact).

7. **Edit `.agents/ssot/heaps.md`, `.agents/ssot/README.md` and `ROADMAP.md`** (Documentation Impact).

8. **Run `make test`** through the guard script, as the user's guarded-test-runs rule says. It compiles the new whole-file example, runs std's tests under UBSan, with the wider instruction sets and under QEMU, and checks the new doc comments (`tests/project/test_vscode.sh`).

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `lib/std/heap.cove` |
| Modify | `tests/std/source/heap_test.cove` |
| Modify | `docs/std/heap.md` |
| Modify | `docs/rationale.md` |
| Modify | `docs/from-c.md` |
| Modify | `.agents/ssot/heaps.md` |
| Modify | `.agents/ssot/README.md` |
| Modify | `ROADMAP.md` |

---

## Expected Behaviour

Unit-testable in `tests/std` unless marked manual:

| Case | Result |
|---|---|
| Every length 0 to 40 of random ints below 50: `heapify_with` by `descending`, then `pop_to_last_with` by `descending` on lengths n down to 1 | after `heapify_with`, no element is greater than its parent's; at the end the array is ascending, equal to `sort::sort`'s result |
| 40 random ints, each added with `push_last_with` by `descending` | after each, the prefix is in descending heap order |
| 1,000 records of keys `i * 7919 % 1000` in a `List<Record>`: `push` then `push_last_with` by `by_second_word`; then `pop_to_last_with` then `pop` 1,000 times | pops come out with `payload[1]` strictly increasing, each record equal to `record_of(its key)`; the list ends empty |
| `heapify_with` on an empty slice and on one element, by `never_called` | returns; the comparator is never called; the element is unchanged |
| `push_last_with` or `pop_to_last_with` on an empty slice, debug build | aborts with `items.len > 0`; skipped without asserts |
| The 19 existing heap tests, `push_last_checks_its_slice` and `pop_to_last_checks_its_slice` included | pass unchanged |
| `pops_100000_ints_to_last_with` | the two variants within the bench's spread of each other (the prototype: 1.01 to 1.02 times) |
| Manual: `objdump -d` of the release test executable of `tests/std` | no indirect call or jump in any function whose name contains `std__heap` and `__fn__`; the heap tests' functions have only the indirect calls the build before this change has (the allocator's `call *0x10(%rax)` and jump tables) |

---

## Verification

1. **Size:** `wc -l lib/std/heap.cove` gives at most 225, and `grep -v '^\s*$' lib/std/heap.cove | grep -v '^\s*//' | grep -v '^\s*/\?\*' | wc -l` gives at most 120. `git diff --stat feature/std-binary-heap -- lib/std src` lists only `lib/std/heap.cove`.
2. **Tests:** step 4's runs, then `make test` through the guard (step 8).
3. **Doc comments:** `cove check --index` in `tests/std` prints a `doc` line for `heapify_with`, `push_last_with` and `pop_to_last_with` (`test_vscode.sh` checks it inside `make test`).
4. **Website:** `make test` builds it with `mkdocs build --strict`; the new example's code fence is labelled `cove`, its output `console`.

---

## Documentation Impact

- **`docs/std/heap.md`:**
    - The intro's sentence on the slice steps ([lines 8-9](../docs/std/heap.md#L8)): "public over a [`Slice`](slice.md) too" becomes "public over a [`Slice`](slice.md) too, by `<` or by a comparator".
    - After the slice fragment ([lines 98-105](../docs/std/heap.md#L98)), add: "With a comparator, the same steps keep a queue in your own `List` in any order; every step over it must be given the same comparator. Here jobs come out by the hour they are due:", then this whole file, then "It prints:" and its output, all at the page's top level, not indented as here. The prototype built it under `tests/run.sh`'s strict flags and printed this output.

        ```cove
        // deadlines.cove
        import std::io;
        import std::error;
        import std::heap;

        /** A job and the hour it is due. */
        struct Job {
            const char *name;
            int due;
        }

        /** Negative, 0 or positive as job `a` is due before, with or after job `b`. */
        static int by_due(const Job *a, const Job *b) {
            return (a.due > b.due) - (a.due < b.due);
        }

        int main() {
            const Job jobs[] = { { "report", 17 }, { "backup", 2 }, { "review", 11 }, { "deploy", 9 } };
            heap::List<Job> queue = {};
            heap::Error e = {};

            // A queue by due hour in a List: push, then push_last_with; pop_to_last_with, then pop. Every step passes by_due.
            for (size_t i = 0; i < sizeof(jobs) / sizeof(jobs[0]) && !e.failed(); i++) {
                e = queue.push(jobs[i]);

                if (!e.failed()) {
                    heap::push_last_with<Job>(queue.as_slice_mut(), by_due);
                }
            }

            while (queue.len() > 0) {
                heap::pop_to_last_with<Job>(queue.as_slice_mut(), by_due);
                Job job, _ = queue.pop();
                io::printf("%2d %s\n", job.due, job.name);
            }

            queue.free();

            if (e.failed()) {
                io::printf("%s\n", error::message(e));

                return 1;
            }

            return 0;
        }
        ```

        ```console
         2 backup
         9 deploy
        11 review
        17 report
        ```

    - Names table, after the `pop_to_last<T>(s)` row ([line 113](../docs/std/heap.md#L113)): `| heapify_with<T>(s, compare) | heapify by compare, a pointer to int compare(const T *a, const T *b), negative when a comes first, as sort::sort_with's; each function passed gets its own copy, so it inlines |`, `| push_last_with<T>(s, compare) | push_last by compare; the elements before the last must be a heap by the same compare |` and `| pop_to_last_with<T>(s, compare) | pop_to_last by compare: moves the element compare puts first to the last place |`, each name and code in backticks as the other rows.
    - The generics paragraph ([line 118](../docs/std/heap.md#L118)): "with the type's `<` inlined (spec 8.5)" becomes "with the type's `<`, or the comparator a `_with` step is given, inlined (spec 8.1, 8.5)".
    - The assert bullet ([lines 151-153](../docs/std/heap.md#L151)): "`push_last` and `pop_to_last`" becomes "`push_last`, `pop_to_last` and their `_with` forms"; "`heapify` takes any slice" becomes "`heapify` and `heapify_with` take any slice".
    - The order bullet ([lines 154-156](../docs/std/heap.md#L154)) becomes: "`Heap<T>` orders by `ops::Ord` only, through the type, so its order is the same at every call; a different order is a struct with its own `impl ops::Ord`, as `Reached` above, or `Reverse<T>`. The slice steps also take a comparator, as `deadlines.cove` does. The steps cannot check that every call over the same elements passes the same one; a different comparator leaves elements that are a heap by neither, which then come out in an unspecified order, never outside the slice. `heapify`, `push_last` and `pop_to_last` are the `_with` steps by `sort::less<T>`, which costs nothing: their copies compile to the same instructions as steps written with `<`."
- **`docs/rationale.md`**, the standard library section: after "…so the module has no target files." in [line 1439](../docs/rationale.md#L1439), add "`heapify_with`, `push_last_with` and `pop_to_last_with` take a comparator for the steps over a slice, each function passed getting its own copy as `sort_with`'s does, and `heapify`, `push_last` and `pop_to_last` are those steps by `sort::less<T>`, compiled to the same instructions as before in plan `std-heap-with`'s prototype (2026-12-08, clang 20, `-O2`)." In Not chosen, after the SIMD-minimum bullet ([line 1521](../docs/rationale.md#L1521)), add: "- A comparator inside `Heap<T>`: an `inline` parameter belongs to a call, not a struct, so a stored comparator is a function pointer called at every comparison; a key type with its own `ops::Ord`, as `Reverse<T>`, orders a `Heap` at no cost, and the `_with` steps over a `List` give a queue in any order."
- **`docs/from-c.md`**, the C-patterns row "A hand-written binary heap over an array" ([line 210](../docs/from-c.md#L210)): the middle cell adds ", or `heap::push_last_with` and `heap::pop_to_last_with` by a comparator over your own array".
- **`.agents/ssot/heaps.md`:** the summary line ([line 3](../.agents/ssot/heaps.md#L3)) "the same steps over a `Slice`" becomes "the same steps over a `Slice`, by `ops::Ord` or an `inline` comparator (`_with`)". Decisions: add "Comparator steps (user decision, 2026-12-08): yes to a follow-up plan that adds `heapify_with`, `push_last_with` and `pop_to_last_with` over a `Slice`, after the 2026-12-06 decision that `_with` variants follow std-sort-with." Replace the plan choice "No comparator variants yet" ([line 16](../.agents/ssot/heaps.md#L16)) with plan choices of `plans/implemented/std-heap-with.md` (2026-12-08), not the user's and open to change: each `_with` step takes `inline int (*compare)(const T *, const T *)` last, read only by whether it is negative, as `sort_with`'s; the plain steps are the `_with` steps by `sort::less<T>`, and `sift_up`, `sift_down` and `least_child` take the comparator, so the module has one set of steps, whose copies compiled to the same instructions as before for `int`, `Str` and a 32-byte record (clang 20, `-O2`), and `pops_100000_ints_to_last_with` measured the `_with` steps by a descending comparator at 1.01 to 1.02 times the plain steps' speed; the asserts in the `_with` steps; `Heap<T>` takes no comparator, since a stored one is an indirect call per comparison, a key type's `ops::Ord` or a `List` with the `_with` steps giving other orders; no `bench/compare` work, no `docs/performance.md` row. Use the figures step 4 measured if they differ.
- **`.agents/ssot/README.md`**, the Heaps line ([line 42](../.agents/ssot/README.md#L42)): "steps over a `Slice`" becomes "steps over a `Slice`, by `ops::Ord` or an `inline` comparator".
- **`ROADMAP.md`** ([line 37](../ROADMAP.md#L37)): "and its steps over a `Slice` (`plans/implemented/std-binary-heap.md`)" becomes "and its steps over a `Slice`, by `<` or a comparator (`plans/implemented/std-binary-heap.md`, `plans/implemented/std-heap-with.md`)".
- No spec, tour or README change: the spec states no std API, the tour does not cover `std::heap`, and the README's feature list names the module only.

---

## Potential Challenges

- **Plan std-internal-names lists no heap names.** It was written before `std::heap` existed, so its tables have no rows for `sift_up`, `sift_down` and `least_child`; by its one rule they become `_sift_up`, `_sift_down` and `_least_child` (exported for copies, so not `static`), and `docs/std/heap.md`'s internal row goes. `sort::less`, which this plan calls from `std::heap`, is on its keep list, and `ARITY` is a documented constant that stays. Its implementer applies the rule to std::heap as a pure rename over this plan's signatures.
- **A comparator named through a module (`sort::less<T>`) must split copies.** The prototype showed it does: the copies are `…__fn__std__sort__less__<type>`. If a copy is named without `__fn__`, the call fell back to the shared copy; stop and check `Instances::function_named`.
- **Benchmark noise.** The two variants of `pops_100000_ints_to_last_with` differ by a few percent from run to run; the machine code decides, as plan std-sort-with's notes say.

---

## Critical Files

- [lib/std/sort.cove](../lib/std/sort.cove): the precedent, `sort` over `sort_with` and `less<T>` (lines 44-52, 236-242).
- [lib/std/heap.cove](../lib/std/heap.cove): the module changed.
- [tests/std/source/heap_test.cove](../tests/std/source/heap_test.cove) and [tests/std/source/sort_test.cove](../tests/std/source/sort_test.cove): the tests' helpers and `sort_with`'s tests and bench.
- [plans/implemented/std-sort-with.md](implemented/std-sort-with.md): the `inline` parameter and its copy names.
- [plans/implemented/std-binary-heap.md](implemented/std-binary-heap.md): the module's design and size formula.
- [.agents/ssot/heaps.md](../.agents/ssot/heaps.md) and [.agents/ssot/sorting.md](../.agents/ssot/sorting.md).

---

## Non-Goals

- **A comparator in `Heap<T>`**, as a field or as a parameter of each method: not free (see the decision above).
- **`Slice` methods for the steps** (`s.heapify()`): `std::heap` has none today, and the steps are called as functions.
- **A `heap::less`**: `sort::less<T>` is public and documented, and serves both modules.
- **Renaming the steps:** plan std-internal-names' work.

---

## Notes

[^same-code]: The prototype (2026-12-08, Ryzen 9 7900, clang 20, release profile at `-O2`, built with `feature/std-binary-heap`'s compiler) put this plan's `heap.cove` beside today's in one program. With addresses masked, `objdump` gave identical instructions for: 100,000 pushes and pops through `Heap<int>`; `heapify`, `pop_to_last` and `push_last` over `int` and over a 32-byte record; `heapify` and `pop_to_last` over `Str`; and the out-of-line `sift_down` copies for the record and `Str`. Copies by other comparators (descending `int`s, a record by a payload word) had no indirect call. A `[[bench]]` of `heapify` then 100,000 `pop_to_last`s measured the `_with` steps by a descending comparator at 2.60 to 2.66 ms against the plain steps' 2.66 to 2.68 ms (1.01 to 1.02 times). The 19 existing heap tests and the new tests of step 3 passed against it in debug and in `--release --cflag -UNDEBUG`.

[^precedent]: `sort_with` set the comparator's type and the `inline` parameter on 2026-12-06 (`.agents/ssot/sorting.md`, plan choices of `std-sort-with`; `.agents/ssot/generics.md`, line 11). Using the same type means a comparator written for `sort::sort_with` orders a heap too, and `sort::less<T>` is enough for both, since neither reads 0 or a positive value apart.

[^heap-comparator]: An `inline` parameter belongs to a call: each call site's function picks a copy. A struct field holding the comparator would be read at run time, and a call through it is an indirect call per comparison unless the C compiler can see the one function stored, which plan std-sort-with measured at 1.25 to 3.9 times `sort`'s time where it could not. A comparator passed to each method (`h.push_with(x, cmp)`) would let two calls disagree on the order of one heap, which the type's `ops::Ord` rules out today. A zero-cost comparator as a type argument needs traits with type parameters, which Cove does not have (docs/rationale.md, generics' Not chosen).

[^no-compare]: The user's rule adds `docs/performance.md` rows only for a plan's own `bench/compare` work, and Zig rows only for a new comparison. The `_with` steps run the same code as the steps `Heap` already uses, which the existing heap rows measure against Rust's `BinaryHeap`, `std::priority_queue` and Zig's `PriorityQueue`; C++'s `std::push_heap` with a comparator is the same binary heap as `priority_queue`. So a new comparison would measure nothing new.

[^internal-names]: Renaming here would do half of plan std-internal-names' work for one module and leave its rule to be stated twice. Keeping the names also keeps this plan's diff to the comparator, so the later rename is mechanical.

---

## Implementation Notes

- **Base.** The plan was written on `feature/std-binary-heap` (e2fafc80); the branch starts four phases later (std::deque, std::bitset, `SegmentedList`, std::ordered), none of which touched `lib/std/heap.cove`, `tests/std/source/heap_test.cove` or `docs/std/heap.md`. The plan's line references still held, except `sort`'s body, now at `lib/std/sort.cove:45`, and the from-c row, now at line 211. Verification's `git diff --stat feature/std-binary-heap -- lib/std src` was run against the branch's start point, 557e3c99, instead, and lists only `lib/std/heap.cove`. Plan std-internal-names has not landed, so the steps keep their names.
- **Size.** `lib/std/heap.cove` has 222 lines, 117 of them code, as the prototype had.
- **Figures.** `pops_100000_ints_to_last_with`, three runs of `cove test --bench` (2026-12-08, Ryzen 9 7900): the `_with` steps by `descending` took 2.68 to 2.78 ms and the plain steps the same, 0.999 to 1.004 times, against the prototype's 1.01 to 1.02; `.agents/ssot/heaps.md` quotes these runs. The manual `objdump` check: no `std__heap…__fn__` copy is left out of line in the release test executable of `tests/std` (each is inlined into its caller), the heap tests' indirect calls and jumps are the eight the build before the change has (three `call *0x10(%rax)`, five jump tables), and with addresses masked all 28 heap functions the old build has compile to the same instructions.
- **Commits.** The plan's step 7 files are split as the earlier phases split them: `.agents/ssot/heaps.md`, `.agents/ssot/README.md` and `ROADMAP.md` in their own commit after the documentation commit, as "Record ordered maps in the decisions and the roadmap" did.
- **Audit round 1 fix.** `docs/std/heap.md`'s `heapify_with` row and its generics paragraph said, as the plan's Documentation Impact worded them, that the comparator always inlines. The rule restored: the page states the mechanism as `docs/std/sort.md` does for `sort_with`, a copy per function passed and so a direct call, inlined where the C compiler sees the comparator's body (a function of the calling module, or any with link-time optimization), and a variable passed calling the shared copy through the pointer. Nothing else reads those two sentences; the doc comment of `heapify_with` already said "can inline".
