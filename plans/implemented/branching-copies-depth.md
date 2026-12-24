# Branching Copies Depth — Implementation Plan

## Overview

A generic whose copies branch still runs out of memory before it reports spec 8.5's error. With `grow<T>` calling both `grow<Pair<T, int>>` and `grow<Pair<int, T>>`, every level doubles the number of distinct copies. After every body, `Checker::check_copies_of` ([src/sema/check_copies.cpp:109](src/sema/check_copies.cpp#L109)) walks each concrete use's copies breadth-first, so it visits all 2^k copies of level k before it meets the first copy deeper than 32 levels. Under the 1 GiB cap of `tests/errors`, `cove check`, `cove build` and `cove check --index` all abort with `bad_alloc` after about 3 s at 870 MB, by a function, a generic impl's method, a trait impl's method or a bound's call.[^measure]

After this plan, `check_copies_of` first walks a root's copies depth-first (`Checker::endless_copy`, new). That walk reports spec 8.5's error at the first copy too deep, in as many steps as the chain is deep, and stops. It also notes whether any copy it meets breaks a need of spec 8.4. Only then, and only when one does, the existing breadth-first walk runs to report the nearest broken need with its path. A valid program is walked once, as today, and `tests/std` checks in the same time. Spec 8.5's error text stays as it is, and the plan adds no keyword, attribute, std declaration, error code, index line kind or message.

**Budget (hard), in `src/`: at most 40 added code lines and a net of at most +33; at most 60 added lines and a net of at most +50 with comments and blank lines. Nothing in `lib/`. A changed line counts as one added and one removed, as the Verification formulas measure.** A prototype of this design added 37 code lines and removed 7 (55 and 10 with comments and blanks).[^budget] If the implementation passes a limit, stop and report. Do not trim by adding special cases.

---

## Architecture Decisions

The user accepted the plan's two questions as recommended (2026-12-24): a root whose copies both break a need and reach a copy too deep reports spec 8.5's error only, and the breadth-first walk runs only after the depth-first walk found a broken need, rather than a separate depth-first pass.

### Rule this plan changes

**"The walk of copies is breadth-first and reports spec 8.5 wherever it meets a copy too deep, then goes on."** It becomes: each root's copies are walked depth-first first, and that walk alone reports spec 8.5, at the first copy too deep, and stops the root. One place reads the depth rule in the checker's walk, the `reach` lambda of `check_copies_of` ([src/sema/check_copies.cpp:113](src/sema/check_copies.cpp#L113)); this plan moves that test into `endless_copy` and removes it from `reach`. `check_copy_needs` ([src/sema/check_copies.cpp:99](src/sema/check_copies.cpp#L99)) is its one caller and does not change. Three other readers of `nests_too_deep` stay as they are, as none walks copies: the backend's `Instances::fits` for a copy the walk did not reach and `Instances::endless_generic` for instances ([src/backend/instances.cpp:126](src/backend/instances.cpp#L126), [:141](src/backend/instances.cpp#L141)), and spec 8.6's decided parameters ([src/sema/check_infer.cpp:228](src/sema/check_infer.cpp#L228)). No tool outside the compiler reads the walk.

### The first walk is depth-first and stops at the first copy too deep

`endless_copy` follows a use to its copy, then each use of that copy's body, recursively, each copy once per root (`seen`). It returns the generic of the first copy whose arguments nest more than `MAX_TYPE_ARGUMENT_DEPTH` levels, and `check_copies_of` reports `endless_instantiation` at that generic and returns. The precedent is `Instances::endless_generic` ([src/backend/instances.cpp:141](src/backend/instances.cpp#L141)): a recursive member function, depth-first, that returns the generic of the first instance found too deep, written for the same doubling in the backend.[^why-depth]

| Program | Breadth-first, today | Depth-first, this plan |
|---|---|---|
| `grow<T>` calls `grow<T *>` (`tests/errors/generic_endless`) | 33 copies, one per level | the same 33 |
| `grow<T>` calls `grow<Pair<T, int>>` and `grow<Pair<int, T>>` | 2^k copies at level k: `bad_alloc` | the first use all the way down: 33 copies |
| the same with a third use, `grow<Box<T>>` | 3^k copies at level k: `bad_alloc` | 33 copies |

### The breadth-first walk runs only for a broken need

`endless_copy` also checks each copy's needs with `broken_need`, as the breadth-first walk does, and sets `breaks` at the first that fails. `check_copies_of` returns after the first walk unless `breaks` is set. Then it clears `seen` and runs today's breadth-first walk, which reports the nearest broken copy with a `through` note per step (spec 8.4), so those messages do not change.[^one-walk]

The breadth-first walk meets only copies the first walk met, and that walk met every copy the root reaches without finding one too deep. So `reach` drops its depth test and its error, and the second walk ends.[^bfs-bounded]

### Spec 8.5 comes before spec 8.4 for a root

When a root's copies both break a need and reach a copy too deep, the root reports spec 8.5's error only. Its spec 8.4 error shows once the generic ends. A breadth-first walk after a copy too deep could be as large as the one this plan removes.[^winner]

| Program | Today | This plan |
|---|---|---|
| `grow<T>` assigns to a `T` and calls `grow<Pair<T, T>>`, used as `grow<const int>` | `'mixed::grow<const int>' cannot be copied: it assigns to a 'const int', which is const (spec 8.4)` only | `instantiating 'grow' does not end: … (spec 8.5)` only |
| `grow<T>` assigns to a `T`, used as `grow<const int>`, no recursion | the spec 8.4 error | the same |
| two roots, one endless and one with a broken need | both errors | both errors: each root is walked on its own |

---

## Public API

All internal to the compiler.

```cpp
// src/sema/check_internal.h, before CopyFacts' doc comment
/** The copies a walk of copies has met, each a generic and its arguments (Checker::check_copies_of). */
using CopySet = std::set<std::pair<const Symbol *, std::vector<const SemType *>>>;
```

```cpp
// src/sema/check_internal.h, class Checker, after check_copies_of
    const Symbol *endless_copy(const CopyUse &use, const Substitution &substitution, CopySet &seen, bool &breaks);
```

`bool &breaks` follows `judge_conversion`'s `bool &undecided` ([src/sema/check_internal.h:518](src/sema/check_internal.h#L518)).

---

## Internal Structure

`Checker::endless_copy`, in `check_copies.cpp` before `copied_by`'s doc comment:

```cpp
/**
 * The generic of the first copy too deep for spec 8.5 that `use` makes with `substitution` put in, walking the copies
 * depth-first, each once (`seen`), so that copies that branch reach the limit in as many steps as it is deep; null
 * when there is none. Sets `breaks` when a copy met needs of its arguments what they lack (spec 8.4).
 */
const Symbol *Checker::endless_copy(const CopyUse &use, const Substitution &substitution, CopySet &seen,
                                    bool &breaks) {
    std::optional<CopiedFunction> copy = copied_by(use, substitution);

    if (!copy || !copy->function->is_generic()) {
        return nullptr;
    }

    if (std::ranges::any_of(copy->args, nests_too_deep)) {
        return copy->function;
    }

    if (!seen.insert({copy->function, copy->args}).second) {
        return nullptr;
    }

    Substitution inner = bind_function_type_args(*copy->function, copy->args);
    const CopyFacts &facts = _copy_facts[copy->function->definition];
    auto broken = [&](const CopyNeed &need) { return !broken_need(need, inner).empty(); };
    breaks = breaks || std::ranges::any_of(facts.needs, broken);

    for (const CopyUse &next : facts.uses) {
        if (const Symbol *endless = endless_copy(next, inner, seen, breaks)) {
            return endless;
        }
    }

    return nullptr;
}
```

The order of the three tests is today's `reach`: a use with no copy, or of a function that is not generic, is ordinary code; a copy too deep is reported before `seen` would hold it.

`check_copies_of`, its doc comment and head up to `reach(root, {}, 0);`:

```cpp
/**
 * Walk the copies `root` makes depth-first, each once, and report the first too deep for spec 8.5 (endless_copy); when
 * none is and one breaks a need, walk them again breadth-first and report the nearest such one: an error at the root,
 * a note per use on the way, and one where the body needs it (spec 8.4).
 */
void Checker::check_copies_of(const CopyUse &root) {
    std::vector<CopyStep> steps;
    CopySet seen;
    bool breaks = false;
    const Symbol *endless = endless_copy(root, {}, seen, breaks);

    if (endless != nullptr) {
        error(endless->loc, endless_instantiation(*endless));
    }

    if (endless != nullptr || !breaks) {
        return;
    }

    seen.clear();

    // A function that is not generic is ordinary code.
    auto reach = [&](const CopyUse &use, const Substitution &substitution, size_t from) {
        std::optional<CopiedFunction> copy = copied_by(use, substitution);

        if (copy && copy->function->is_generic() && seen.insert({copy->function, copy->args}).second) {
            steps.push_back(CopyStep{*copy, from, use.loc});
        }
    };

    reach(root, {}, 0);
    // … unchanged from here: the breadth-first loop over steps
```

---

## Ordered Implementation Steps

1. **The declarations.** `src/sema/check_internal.h`: add `#include <set>` after `#include <optional>` (line 11). Add `CopySet` with its doc comment before the doc comment of `CopyFacts` (line 325), as in Public API. Declare `endless_copy` after `check_copies_of` (line 716). Check: `grep -n 'CopySet' src/sema/check_internal.h` shows the alias and the declaration.
2. **The depth-first walk.** `src/sema/check_copies.cpp`: add `endless_copy` (Internal Structure) before `copied_by`'s doc comment (line 165). Replace `check_copies_of`'s doc comment and its lines up to `reach(root, {}, 0);` (lines 105–128) with the version in Internal Structure; the loop after it does not change. Remove `#include <set>` (line 7), as the file now names the set only as `CopySet`. Check: `make PROFILE=release` builds, and `grep -n 'nests_too_deep\|endless_instantiation' src/sema/check_copies.cpp` shows one of each, both for `endless_copy`.
3. **Error rows.** Add the five `tests/errors` rows of Expected Behaviour, each a `main.cove` with the program shown there and an `expect` holding its error. Check: `make test ONLY='errors/generic_endless*'` passes.
4. **Documents** (Documentation Impact). Check: `make docs` builds.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/check_internal.h` |
| Modify | `src/sema/check_copies.cpp` |
| Create | `tests/errors/generic_endless_branch/main.cove`, `tests/errors/generic_endless_branch/expect` |
| Create | `tests/errors/generic_endless_branch_three/main.cove`, `tests/errors/generic_endless_branch_three/expect` |
| Create | `tests/errors/generic_endless_branch_method/main.cove`, `tests/errors/generic_endless_branch_method/expect` |
| Create | `tests/errors/generic_endless_branch_trait/main.cove`, `tests/errors/generic_endless_branch_trait/expect` |
| Create | `tests/errors/generic_endless_before_need/main.cove`, `tests/errors/generic_endless_before_need/expect` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/generics.md` |

---

## Expected Behaviour

Every new row runs under `tests/errors`' 1 GiB cap. Each must print its error in under 1 s; before this plan, each but the last aborts with `bad_alloc` after about 3 s, a failure by a signal.

| # | Row | Program | `expect` |
|---|---|---|---|
| 1 | `generic_endless_branch` | two uses, a function | `error: instantiating 'grow' does not end: its type arguments nest more than 32 levels deep (spec 8.5)` |
| 2 | `generic_endless_branch_three` | three uses, a function | the same |
| 3 | `generic_endless_branch_method` | two uses, a generic inherent impl's method | the same |
| 4 | `generic_endless_branch_trait` | three uses, a generic trait impl's method through its own trait | the same |
| 5 | `generic_endless_before_need` | the mixed program of the decision above | the same (today: the spec 8.4 error only, in 0.03 s) |

Row 1, `generic_endless_branch/main.cove`:

```cove
struct Pair<A, B> {
    A a;
    B b;
}

void grow<T>(T x, int n) {
    if (n > 0) {
        Pair<T, int> l = { x, n };
        Pair<int, T> r = { n, x };
        grow<Pair<T, int>>(l, n - 1);
        grow<Pair<int, T>>(r, n - 1);
    }
}

int main() {
    grow<int>(1, 3);
    return 0;
}
```

Row 2, `generic_endless_branch_three/main.cove`: row 1 with `struct Box<T> { T v; }` after `Pair`, and in `grow`'s `if` a `Box<T> b = { x };` after `r` and a `grow<Box<T>>(b, n - 1);` after the other two calls.

Row 3, `generic_endless_branch_method/main.cove`:

```cove
struct Pair<A, B> {
    A a;
    B b;
}

struct Node<T> {
    T v;
}

impl<T> Node<T> {
    void grow(int n) {
        if (n > 0) {
            Node<Pair<T, int>> l = { { self.v, n } };
            Node<Pair<int, T>> r = { { n, self.v } };
            l.grow(n - 1);
            r.grow(n - 1);
        }
    }
}

int main() {
    Node<int> node = { 1 };
    node.grow(3);
    return 0;
}
```

Row 4, `generic_endless_branch_trait/main.cove`:

```cove
trait Grow {
    void grow(int n);
}

struct Pair<A, B> {
    A a;
    B b;
}

struct Box<T> {
    T v;
}

impl Grow for int {
    void grow(int n) {
    }
}

impl<A: Grow, B: Grow> Grow for Pair<A, B> {
    void grow(int n) {
        if (n > 0) {
            Pair<Pair<A, B>, int> l = { *self, n };
            Pair<int, Pair<A, B>> r = { n, *self };
            Pair<Box<Pair<A, B>>, int> b = { { *self }, n };
            l.grow(n - 1);
            r.grow(n - 1);
            b.grow(n - 1);
        }
    }
}

impl<T: Grow> Grow for Box<T> {
    void grow(int n) {
        self.v.grow(n);
    }
}

int main() {
    Pair<int, int> p = { 1, 2 };
    p.grow(3);
    return 0;
}
```

Row 5, `generic_endless_before_need/main.cove`:

```cove
struct Pair<A, B> {
    A a;
    B b;
}

void grow<T>(T x, int n) {
    T y = x;
    y = x;

    if (n > 0) {
        Pair<T, T> p = { x, x };
        grow<Pair<T, T>>(p, n - 1);
    }
}

int main() {
    grow<const int>(1, 3);
    return 0;
}
```

Unchanged, covered by the existing checks, which must stay green: every `tests/errors` and `tests/diagnostics` row, the spec 8.4 messages with their `through` notes among them (`diagnostics/const_type_arguments`, `generics_bodies`, `exact_parameters` and others); `generic_endless`, `generic_endless_doubling`, `generic_endless_doubling_bound`, `generic_endless_field`, `generic_endless_field_branch` and `generic_endless_struct`; `tests/std`, whose `cove check --tests --index` output is byte for byte the same (260,909 lines on the prototype).

---

## Verification

1. `make PROFILE=release` and `make lint`.
2. Targeted checks (tests/CLAUDE.md, Targeted checks): `make test ONLY='errors/* diagnostics/* run/* project/test_index project/test_query project/test_generics project/test_generic_impls project/test_generic_bounds project/test_builtin_impls project/test_impl_grid std?debug std?--release'`. All pass (the prototype: 543 checks, 740 std tests in each run).
3. Memory and time by hand, never without a cap: for each new row, `( ulimit -v 1048576; /usr/bin/time -f '%e s %M KB' build/release/cove <cmd> tests/errors/<row>/main.cove >/dev/null )` with `<cmd>` each of `check`, `build` and `check --index`. Each prints its error in under 0.1 s and 200,000 KB (the prototype: 0.03–0.04 s, 91 MB).
4. Timing on std. Before the change, copy `build/release/cove` to `build/release/cove-before`; after it, to `build/release/cove-after`. In `tests/std`, under `flock -x /tmp/claude-1000/s/378497031865/scratchpad/bench.lock` and with `taskset -c 7`, run each of `cove check --tests`, `cove check --tests --index` and `cove test --filter a_set_holds_each_key_once` 15 times per binary, alternating. Take builds under `flock -s` on the same lock. Each new median, wall and user time, is no more than 2% above the old. `tests/std` has no entry file, so `cove build` does not apply there; the filtered `cove test` is its build: check, generate C, compile what changed, link and run one test. Also `diff` the two binaries' `cove check --tests --index` output: no difference.
5. Size: `git diff main -- src | grep '^+' | grep -v '^+++' | grep -cvE '^\+\s*(//|/\*|\*|$)'` prints at most 40; that minus `git diff main -- src | grep '^-' | grep -v '^---' | grep -cvE '^-\s*(//|/\*|\*|$)'` is at most 33; `git diff main -- src | grep '^+' | grep -vc '^+++'` prints at most 60, and that minus `git diff main -- src | grep '^-' | grep -vc '^---'` is at most 50.
6. `make test` once at the end. This change is under `src/`, so `make test-checked` runs once on the stack's tip (CLAUDE.md).

---

## Documentation Impact

No spec change: spec 8.5's limit and its error stay as they are, found sooner. No tour, rationale, `docs/from-c.md`, std guide or API page changes.

- `ARCHITECTURE.md` stage 4 (line 8): replace "and after every body `check_copy_needs` walks each concrete use's copies breadth-first (`check_copies_of`, `copied_by` through `copied_function`, `trait_function` and `impl_arguments`, as the backend resolves them), reports a copy whose arguments nest too deep (`endless_instantiation`, spec 8.5) before the backend runs, and reports the first broken need at the use" with "and after every body `check_copy_needs` walks each concrete use's copies (`check_copies_of`, `copied_by` through `copied_function`, `trait_function` and `impl_arguments`, as the backend resolves them): depth-first first (`endless_copy`), which reports the first copy whose arguments nest too deep (`endless_instantiation`, spec 8.5) before the backend runs, in as many steps as it is deep when copies branch, and notes whether a copy breaks a need; then, only when one does, breadth-first, which reports the nearest broken need at the use".
- `.agents/ssot/generics.md`, Known gaps, the third bullet (line 55): remove its last sentence, "A generic whose copies branch, … for a small follow-up plan with its own timing)."
- `.agents/ssot/generics.md`, Plan choices: after the paragraph of plan `instance-depth-through-fields` (line 39), add: "Plan choices from plan `branching-copies-depth`, not the user's and open to change (2026-12-24): each concrete use's copies are walked depth-first first (`Checker::endless_copy`), which reports spec 8.5's error at the first copy too deep, so copies that branch reach it in as many steps as the chain is deep, and notes whether a copy breaks a need; the breadth-first walk then runs only when one does, to report the nearest; a use whose copies both break a need and reach a copy too deep reports spec 8.5's error only, as a breadth-first walk past a copy too deep is unbounded; each use is walked on its own, with no answer kept across uses."

---

## Potential Challenges

- **`_copy_facts[…]` may insert during the recursion.** `std::unordered_map` keeps references to its elements across a rehash, so `facts` stays valid while deeper calls look up other bodies; do not change the map's type.
- **`seen` holds the first walk's copies.** Clear it before the breadth-first walk, as Internal Structure does, or that walk reaches nothing.
- **Recursion depth.** Each frame is one copy on the current chain, and each copy is entered once per root, so a valid program recurses at most as deep as its longest chain of distinct copies, and a program that breaks the limit about 33 frames for the rows above. `Instances::endless_generic` recurses the same way.

---

## Critical Files

- `src/sema/check_copies.cpp` lines 99–163 (`check_copy_needs`, `check_copies_of`), 165–199 (`copied_by`), 200–245 (`broken_need`).
- `src/sema/check_internal.h` lines 300–330 (`CopyNeed`, `CopyUse`, `CopyFacts`), 711–720 (the walk's declarations), 791–795 (`_copy_facts`, `_copy_roots`).
- `src/backend/instances.cpp` lines 135–176 (`endless_generic`, `register_instance`): the precedent.
- `src/sema/types.cpp` lines 1070–1077 (`nests_too_deep`, `endless_instantiation`).
- `plans/implemented/instance-depth-through-fields.md` and `plans/implemented/const-type-arguments.md` (the walk and its spec 8.4 messages).
- `tests/run.sh` lines 576–594 (`check_error`, the cap).

---

## Non-Goals

- **A memo across uses,** as `endless_generic`'s `_endless`. Each use is walked on its own, as today.[^no-memo]
- **Detecting endless generics from the call graph** without walking copies. Spec 8.5's rule is the 32-level limit on what a program instantiates.[^no-static]
- **The gaps `instance-depth-through-fields` left:** a type a program writes whose spelling doubles, and an instance named only in a member's expression (user decisions, 2026-12-24).

---

## Addendum: Measurements

Planning machine, release builds of `346988de` and of the prototype, each run of an invalid program under `ulimit -v 1048576`.

| Program | Command | Before | Prototype |
|---|---|---|---|
| row 1 (two uses) | `cove check`, `cove build`, `cove check --index`, `cove emit` | `bad_alloc` after 3.2 s at 874 MB | 0.03–0.04 s, 91 MB |
| row 2 (three uses) | the same | `bad_alloc` after 3.1 s at 874 MB | 0.03–0.04 s, 91 MB |
| row 3 (inherent impl's method) | the same | `bad_alloc` after 3.6 s at 887 MB | 0.03–0.04 s, 91 MB |
| row 4 (trait impl's method) | the same | `bad_alloc` after 2.8 s at 788 MB | 0.04 s, 91 MB |
| two uses through a bound's call in a function | the same | `bad_alloc` after 3.3 s at 893 MB | 0.03–0.04 s, 91 MB |
| row 5 (mixed) | `cove emit` | spec 8.4's error, 0.03 s | spec 8.5's error, 0.04 s |

`tests/std`, medians of 15 runs per binary, alternating, under the bench lock on core 7; wall time on this WSL machine has outliers, so user time is given too:

| Command | Before: wall, user | Prototype: wall, user |
|---|---|---|
| `cove check --tests` | 2.10 s, 1.65 s | 2.08 s, 1.61 s |
| `cove check --tests --index` | 3.42 s, 2.91 s | 3.43 s, 2.91 s |
| `cove test --filter a_set_holds_each_key_once` (incremental build) | 2.16 s, 1.69 s | 2.13 s, 1.66 s |

The walk itself, timed around `check_copy_needs` in an instrumented build, took 4.5–5.5 ms per `cove check --tests` both before and with the prototype. The index output was identical.

---

## Notes

[^measure]: Measured on release builds of `346988de` under `ulimit -v 1048576`, the cap `tests/run.sh` puts on every `tests/errors` row. Without the cap, the instance-depth plan saw 10 s and 2.7 GB. The figures for each form are in the Addendum.

[^budget]: Code lines, added and removed. `check_internal.h`: `#include <set>` 1, `CopySet` 1, the declaration 1. `check_copies.cpp`: `endless_copy` 23; `check_copies_of` 10 added and 1 removed, the removed one and one added being `seen`'s changed type; `reach` 1 changed and 4 more removed (the depth test and its error); `#include <set>` 1 removed. About 37 added and 7 removed; with the doc comments and blank lines, about 18 more added and 3 more removed.

[^why-depth]: Breadth-first order alone cannot be fixed by stopping at the first copy too deep: with two uses per copy, that copy is at level 32, behind 2^31 copies at level 31. Depth-first, the walk follows one use to the end before it tries the next, so a chain that grows reaches the limit in about 33 steps however many uses each copy makes. A valid program's copies are finite, and either order visits each once.

[^one-walk]: Rejected: a depth-first pass for spec 8.5 alone before the breadth-first walk, as the instance-depth planner suggested. It saves the `breaks` flag, about 4 lines, but walks every valid program twice, about 5 ms more per check of `tests/std`, which the flag avoids. Also rejected: making the one walk depth-first throughout. It would report a farther broken copy, with a longer chain of `through` notes, where today's walk reports the nearest, which changes existing diagnostics.

[^bfs-bounded]: Both walks start from the same root, resolve each use with the same `copied_by`, and enter each copy once. The first walk returned without a copy too deep, so it entered every copy the root reaches; the second enters the same copies, in another order, and stops at the first broken one.

[^winner]: Today's walk reports whichever error it meets first in breadth-first order, so a need broken in the root's own copy hides spec 8.5's error. Reporting both would need the breadth-first walk after a copy too deep, which is unbounded when copies branch, or limited to the copies the first walk met, which could report a broken copy that is not the nearest. Each error is true, and the other shows once it is fixed. The report asks the user to accept this.

[^no-memo]: A memo across uses would remember a copy off the path to the copy too deep as ending even when its uses lead back to a copy on that path, which was still being walked. A later use reaching that copy would then run the breadth-first walk into the endless branch. Keeping each use's walk apart costs nothing measurable: the whole walk takes about 5 ms on `tests/std`.

[^no-static]: A static rule, such as the finite-instantiation check of ECMA-335 that reports a cycle of generic calls that grows its arguments, would report generics no program instantiates and change spec 8.5's rule, which needs a user decision and a spec change.

---

## Implementation Notes

**User decision, 2026-12-24: spec 8.5's error names the generic that recurs.** Audit round 1 found that the plan's `endless_copy` returned the generic of the first copy too deep, whichever use came first in the source. So `f<T>` calling `g<T **>(&p)` and then `f<T *>(p, n - 1)` reported only `g`, where the walk before this plan reported both `g` and `f`, and with the calls swapped, only `f`. The user chose to name the generic that recurs on the chain. `endless_copy` now takes `chain`, the generics of the copies the depth-first walk has entered from the root, pushed when a copy is entered and popped when it is left. At the copy too deep it names the nearest generic on the chain, that copy's own included, that the chain holds twice, else that copy's own generic. Invariant: at any call, `chain` holds exactly the copies between the root and the use being followed. An early return leaves it unpopped only while every caller returns at once, and nothing reads it after `check_copies_of` returns. Only `check_copies_of` reads `endless_copy`'s answer. The backend's `Instances::endless_generic` still names the first instance it finds too deep (`struct S<T> { G<T **> g; S<T *> *next; }` reports `G`). The user kept that as a gap in `.agents/ssot/generics.md`, for a separate follow-up plan.

**Budget, passed with the user's agreement (2026-12-24).** The chain costs 7 more code lines. The branch adds 44 code lines and removes 7, a net of +37, against 40 and +33. With comments and blank lines it adds 69 and removes 12, a net of +57, against 60 and +50. The user accepted passing 40 added code lines for this, as small as the rule needs.

**Exact diagnostics for the walk's answers.** `tests/errors` matches a substring of the output, so it could not show that a root reports spec 8.5's error *only*. Audit round 1 asked for exact checks, so `tests/diagnostics/generic_endless_roots` pins the whole output of four cases:

- the mixed program reports spec 8.5's error only;
- two roots, one endless and one with a broken need, report both errors;
- the `f`/`g` program in both orders, one module each, names `f` both times.
