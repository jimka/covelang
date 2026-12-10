---
depends-on: [bench-compare-refresh]
---

# Const Receiver Hint — Implementation Plan

## Overview

A call of a method that is not const on a const receiver is an error, reported by `Checker::check_const_receiver` ([src/sema/check_impl.cpp:327](src/sema/check_impl.cpp#L327)). Today its message always ends with the same hint:

```text
main.cove:44:13: error: method 'at_mut' is not const, so it cannot be called on a const receiver; if it does not modify 'self', declare it with 'const' after its parameter list (spec 3.1)
```

That hint is wrong when the user cannot change the method: a method of std or of another library outside the project's source root, or a method whose constness a library's trait fixes. For std's writable `_mut` twins (`at_mut`, `get_mut`, `iter_mut`, …) it is wrong twice, since the fix is to call the read-only twin (`at`) or to have a writable receiver. This plan makes the hint fit the method. The user decided "Fix now" (2026-12-09); the rule below is a plan choice.

The change is in one function and its three call sites in `src/sema/check_impl.cpp`, its declaration in `src/sema/check_internal.h`, one new diagnostics test, and a few lines of documentation. The plan is written against `5f60820b`, the tip of the unmerged stack (`feature/bench-compare-refresh`), whose code differs from `main`'s; line numbers are that commit's.

**Budget:** in `src/`, at most 50 added lines and a net growth of at most 35 lines (`git diff --numstat 5f60820b -- src/`), comments, blank lines and closing braces included. The estimate is about 46 added and 17 removed. Tests and docs are separate.

---

## Architecture Decisions

### The hint depends on who decides the method's constness

The declaration that decides a method's constness is its trait's, when the method belongs to a trait (an impl of a trait has the trait's constness exactly, spec 3.3), else its inherent impl's.[^trait-decides] Call that trait or impl the method's *owner*. The hint is chosen in this order; the first that applies wins:

1. **Twin.** The method's name ends in `_mut`, and the owner has a const method (with `self`) whose name is the method's without `_mut`. The hint names it: `; for read-only access, call 'at', a const method of the same impl`, or `… a const method of trait 'Cells'` when the owner is a trait.
2. **Own code.** The owner's module is in the source root (`Module::in_source_root`, [src/program.h:175](src/program.h#L175)). The hint stays as it is today: `; if it does not modify 'self', declare it with 'const' after its parameter list`.
3. **Library.** Otherwise there is no hint. The message ends `…cannot be called on a const receiver (spec 3.1)`.

| Call on a const receiver | Owner | Hint |
|---|---|---|
| `v.at_mut(0)`, `v` a `const List<int> *` | std's `impl<T> List<T>`, which has a const `at` | rule 1: call `'at'`, a const method of the same impl |
| `c.value_mut()`, the project's `impl Counter` with a const `value` | project impl | rule 1: call `'value'` |
| `c.step_mut()`, the project's `step` not const | project impl | rule 2: declare it const |
| `c.cell_mut()` or `Cells::cell_mut(c)`, the project's `trait Cells` with a const `cell` | project trait `Cells` | rule 1: call `'cell'`, a const method of trait `'Cells'` |
| `v.tidy()`, from the project's `impl List<int> { void tidy() … }` | project impl (on a std type) | rule 2 |
| `v.clear()`, `d.make_contiguous()` | std impl, no twin | rule 3: none |

The precedent for a hint suffix chosen from the impl's module is `out_of_scope_hint` ([src/sema/impls.cpp:268](src/sema/impls.cpp#L268)), which builds the `; '…' is defined in an impl in module '…'` ending from `ImplInfo::module`. The precedent for "the project's own code" is `Module::in_source_root`, which index lines read to tell a project's callee from a library's ([src/sema/index.cpp:1238](src/sema/index.cpp#L1238)) and unused-import warnings read to skip library modules ([src/sema/unused_imports.cpp:647](src/sema/unused_imports.cpp#L647)).[^accuracy]

### The twin is looked up in the owner only

For an impl, the twin is `ImplInfo::functions` of the same impl block; for a trait, `find_trait_function` ([src/sema/impls.h:178](src/sema/impls.h#L178)) on the trait's declaration. The hint names where the twin is (`the same impl`, `trait 'Cells'`), so it stays exact even when composition would make a plain `x.at()` find another struct's `at`.[^same-impl]

### `_mut` is a named constant

`MUT_SUFFIX = "_mut"` goes in the anonymous namespace of `check_impl.cpp`, as `TEST_MODULE_SUFFIX` is in [src/modules/module_graph.cpp:40](src/modules/module_graph.cpp#L40). Its comment points at the twin rule of `docs/std/README.md` (Rules for every module), which the suffix comes from.

### No spec change

Spec 3.4 step 6 already states the rule (the method must be const, else it is an error); hints are not spec rules, so the spec stays as it is.[^no-spec]

---

## Internal Structure

`check_const_receiver` gains the owner as two pointers: `impl`, null only for a bound, where `trait` is set, and `trait`, null only for an inherent impl's method, where `impl` is set. So `impl` is never null when `trait` is.

```cpp
void Checker::check_const_receiver(uint8_t quals, const Decl &method, const ImplInfo *impl, const Symbol *trait,
                                   const Loc &loc) {
    if ((quals & QUAL_CONST) == 0 || method.const_self) {
        return;
    }

    const std::string &name = method.name.name;
    std::string plain = name.ends_with(MUT_SUFFIX) ? name.substr(0, name.size() - MUT_SUFFIX.size()) : "";

    const Decl *twin = plain.empty()                     ? nullptr
                       : trait != nullptr                ? find_trait_function(*trait->trait_def, plain)
                       : impl->functions.contains(plain) ? impl->functions.at(plain)->decl
                                                         : nullptr;

    const Module &owner_module = trait != nullptr ? *trait->module : *impl->module;
    std::string owner = trait != nullptr ? "trait '" + trait->name + "'" : "the same impl";

    std::string hint = twin != nullptr && twin->has_self && twin->const_self
                           ? "; for read-only access, call '" + plain + "', a const method of " + owner
                       : owner_module.in_source_root
                           ? "; if it does not modify 'self', declare it with 'const' after its parameter list"
                           : "";

    error(loc, "method '" + name + "' is not const, so it cannot be called on a const receiver" + hint + " (spec 3.1)");
}
```

`plain.empty()` guards the lookups so a name without `_mut` never looks up `""`.

---

## Ordered Implementation Steps

1. **`src/sema/check_impl.cpp`, constant.** In the anonymous namespace that opens at line 34, add:

    ```cpp
    /** The end of a writable method's name whose read-only twin has the name without it (docs/std/README.md). */
    constexpr std::string_view MUT_SUFFIX = "_mut";
    ```

    Check: `grep -n MUT_SUFFIX src/sema/check_impl.cpp` shows the definition.

2. **`src/sema/check_impl.cpp`, `check_const_receiver`** (lines 320–332, doc comment included). Replace the function with the body of `## Internal Structure`. Replace its doc comment with:

    ```cpp
    /**
     * Report a call of `method`, whose `self` is not const, on a receiver whose object is const (spec 3.1). The method's
     * trait decides its constness, which an impl of the trait must have (spec 3.3), else its inherent impl does. The
     * hint names the const method of that trait or impl whose name is the method's without `_mut`; else, when the trait
     * or impl is in the source root, it says to declare the method const; else, in a library, there is none.
     *
     * @param quals - the qualifiers of the object `self` would point to.
     * @param method - the impl function, or for a bound the trait's declaration.
     * @param impl - the impl defining `method`; null for a bound.
     * @param trait - the trait declaring `method`; null for an inherent impl's.
     * @param loc - where the error is reported: the method's name, or the first argument of `Tr::m(p)`.
     */
    ```

    The message text before the hint, and ` (spec 3.1)` after it, stay exactly as today.

3. **`src/sema/check_internal.h:504`.** Change the declaration to `void check_const_receiver(uint8_t quals, const Decl &method, const ImplInfo *impl, const Symbol *trait, const Loc &loc);`, wrapped at 120 columns.

4. **`src/sema/check_impl.cpp`, the three call sites.**
    - Line 422, `method_call_type`: `check_const_receiver(receiver_quals(member), *function.decl, function.impl, function.impl->trait, member->member.loc);`
    - Line 532, `bound_method_call_type`: `check_const_receiver(receiver_quals(member), *found.declared, nullptr, &trait, member->member.loc);` (`trait` is the local `const Symbol &trait = *found.trait;`).
    - Line 604, `trait_call_type`: `check_const_receiver(addressed ? object_quals(address->lhs) : receiver->base->quals, *function.decl, impl, &trait, first->loc);` (`impl` is the local `const ImplInfo *`, `trait` the local `const Symbol &`).

    Wrap each at 120 columns. Check: `grep -c "check_const_receiver(" src/sema/check_impl.cpp` prints 4 (three calls, one definition).

5. **Build.** `flock /tmp/claude-1000/s/900594461387/scratchpad/heavy.lock make` in the worktree; clang-tidy is an error gate there.

6. **New test `tests/diagnostics/const_receiver_hints/`.** Create `main.cove` and `expected.txt` exactly as in `## Expected Behaviour`. Test programs carry no license header.

7. **Existing tests.** `tests/diagnostics/const_methods/expected.txt` does not change: every method there is the project's, none ends in `_mut`, and its traits `Grow`, `Show` and `Plain` are the project's. `tests/project/test_std_element_access.sh` (the `walk_mut.cove` check) matches the message up to `const receiver`, so it keeps passing with the new ending. Run both (see `## Verification`).

8. **`ARCHITECTURE.md`, line 8** (type checker stage). After "`Checker::check_const_receiver` rejects a method that is not const on a receiver whose object `object_quals` finds `const`, in method calls, bound calls and `Tr::m(p)` (spec 3.1, 3.4)", add: ", its hint chosen by the method's trait, else its inherent impl: that trait's or impl's const method named as the method without `MUT_SUFFIX` (`at` for `at_mut`), else, when the trait or impl is in the source root (`Module::in_source_root`), declaring the method const, else none".

9. **`.agents/ssot/const-methods.md`.**
    - Under `## Decisions`, add a paragraph: "Const receiver hint (user decision "Fix now", 2026-12-09): the hint after a call of a method that is not const on a const receiver must not tell the user to change a method that std or another library decides."
    - Add a `## Plan choices` section, before `## Known gaps`: "Plan choices of `plans/implemented/mut-twin-const-hint.md`, not the user's and open to change: the method's trait decides its constness, else its inherent impl; the hint names that trait's or impl's const method whose name is the method's without `_mut` (`call 'at', a const method of the same impl`), else, when the trait or impl is in the source root, says to declare the method const, else is left out."
    - Update the summary line under the title to end: "…; an impl has the trait's constness exactly; the error's hint names a const `_mut` twin, or declaring the method const only in the project's own code."

10. **`.agents/ssot/element-access.md`.** At the end of the first `## Plan choices` paragraph, add: "Calling a `_mut` twin on a const receiver is Cove's error, whose hint names the plain accessor ([Const methods](const-methods.md), plan `mut-twin-const-hint`)."

11. **`.agents/ssot/README.md`.** Extend the Const methods line: "…; an impl has the trait's constness exactly; the error's hint names a const `_mut` twin, or says to declare the method const only in the source root."

12. **`docs/std/README.md`, lines 99–104** (the accessor rule). After "…cannot change the elements without the C compiler reporting it.", add: "Calling a `_mut` twin on a `const` receiver is Cove's error, which names the plain accessor to call instead." Reflow the item to the file's 120 columns, indented as the item is.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/check_impl.cpp` |
| Modify | `src/sema/check_internal.h` |
| Create | `tests/diagnostics/const_receiver_hints/main.cove` |
| Create | `tests/diagnostics/const_receiver_hints/expected.txt` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/const-methods.md` |
| Modify | `.agents/ssot/element-access.md` |
| Modify | `.agents/ssot/README.md` |
| Modify | `docs/std/README.md` |

---

## Expected Behaviour

All cases are unit-testable through `tests/diagnostics/const_receiver_hints`, run as `cove emit main.cove`, so `main.cove`'s directory is the source root and std comes from the system directory. The positions below were taken from this exact file with the compiler at `5f60820b`, whose messages differ only after `const receiver`.

`tests/diagnostics/const_receiver_hints/main.cove`:

```cove
// The hint after a call of a method that is not const on a const receiver (spec 3.1): the const method of the same
// impl or trait named as the method without `_mut`, else, where that impl or trait is in the source root, to declare
// the method const, else none, as std's methods cannot be changed.
import std::list { List };
import std::map { Map };
import std::deque { Deque };

struct Counter { int n; }

impl Counter {
    int value() const { return self.n; }
    int *value_mut() { return &self.n; }
    void step() { self.n++; }
    void step_mut() { self.n++; }
    void reset() { self.n = 0; }
}

trait Cells {
    const int *cell() const;
    int *cell_mut();
}

impl Cells for Counter {
    const int *cell() const { return &self.n; }
    int *cell_mut() { return &self.n; }
}

impl List<int> {
    void tidy() { self.clear(); }
}

void cells<T: Cells>(const T *p) { (void)p.cell_mut(); }

void project(const Counter *c, const List<int> *v) {
    (void)c.value_mut();
    c.step_mut();
    c.reset();
    (void)c.cell_mut();
    (void)Cells::cell_mut(c);
    v.tidy();
}

void library(const List<int> *v, const Map<int, int> *m, const Deque<int> *d) {
    (void)v.at_mut(0);
    (void)m.get_mut(1);
    (void)v.iter_mut();
    v.clear();
    (void)d.make_contiguous();
}

int main(void) { return 0; }
```

`tests/diagnostics/const_receiver_hints/expected.txt`, one line per call:

```text
main.cove:32:44: error: method 'cell_mut' is not const, so it cannot be called on a const receiver; for read-only access, call 'cell', a const method of trait 'Cells' (spec 3.1)
main.cove:35:13: error: method 'value_mut' is not const, so it cannot be called on a const receiver; for read-only access, call 'value', a const method of the same impl (spec 3.1)
main.cove:36:7: error: method 'step_mut' is not const, so it cannot be called on a const receiver; if it does not modify 'self', declare it with 'const' after its parameter list (spec 3.1)
main.cove:37:7: error: method 'reset' is not const, so it cannot be called on a const receiver; if it does not modify 'self', declare it with 'const' after its parameter list (spec 3.1)
main.cove:38:13: error: method 'cell_mut' is not const, so it cannot be called on a const receiver; for read-only access, call 'cell', a const method of trait 'Cells' (spec 3.1)
main.cove:39:27: error: method 'cell_mut' is not const, so it cannot be called on a const receiver; for read-only access, call 'cell', a const method of trait 'Cells' (spec 3.1)
main.cove:40:7: error: method 'tidy' is not const, so it cannot be called on a const receiver; if it does not modify 'self', declare it with 'const' after its parameter list (spec 3.1)
main.cove:44:13: error: method 'at_mut' is not const, so it cannot be called on a const receiver; for read-only access, call 'at', a const method of the same impl (spec 3.1)
main.cove:45:13: error: method 'get_mut' is not const, so it cannot be called on a const receiver; for read-only access, call 'get', a const method of the same impl (spec 3.1)
main.cove:46:13: error: method 'iter_mut' is not const, so it cannot be called on a const receiver; for read-only access, call 'iter', a const method of the same impl (spec 3.1)
main.cove:47:7: error: method 'clear' is not const, so it cannot be called on a const receiver (spec 3.1)
main.cove:48:13: error: method 'make_contiguous' is not const, so it cannot be called on a const receiver (spec 3.1)
```

What each line pins:

- 32: a bound's method (`bound_method_call_type`), whose twin is in the trait.
- 35: a project inherent impl's twin (rule 1).
- 36: a `_mut` name whose plain method is not const falls to rule 2.
- 37: a project method with no twin (rule 2).
- 38, 39: a trait impl's method through `.` and through `Tr::m(p)`; the owner is the trait.
- 40: a project impl on a std type: the impl's module decides, not the type's.
- 44–46: std's twins (rule 1).
- 47, 48: std methods without a twin (rule 3, no hint).

`tests/diagnostics/const_methods/expected.txt` is unchanged (all rule 2).

---

## Verification

1. Build: `flock /tmp/claude-1000/s/900594461387/scratchpad/heavy.lock make` in the worktree (debug_checked, clang-tidy gate).
2. The two diagnostics cases, as `check_diagnostic` of `tests/run.sh` runs them, under the lock, for `d` in `tests/diagnostics/const_receiver_hints` and `tests/diagnostics/const_methods`:

    ```sh
    flock /tmp/claude-1000/s/900594461387/scratchpad/heavy.lock bash -c 'd=tests/diagnostics/const_receiver_hints
      build/debug_checked/cove emit $d/main.cove -d /tmp/claude-1000/s/900594461387/scratchpad/out 2>&1 >/dev/null |
        grep -E "^[^ ]+:[0-9]+:[0-9]+: (error|warning|note): " | sed "s|^$d/||" | diff - $d/expected.txt'
    ```

    Expect no output, for each of the two directories.
3. The element-access project script: copy `tests/project/fixture/` into a scratch directory and run `COVE=$PWD/build/debug_checked/cove bash -e tests/project/test_std_element_access.sh` from inside the copy, under the lock; expect exit 0.
4. Size: `git diff --numstat 5f60820b -- src/` — added at most 50, added minus removed at most 35.
5. `grep -rn "declare it with 'const'" src/` — exactly one match, in `check_const_receiver`.
6. The full `make test`, through the guard this machine requires, before merging.

---

## Critical Files

- [src/sema/check_impl.cpp:320](src/sema/check_impl.cpp#L320) — `check_const_receiver` and its three callers (`method_call_type` 422, `bound_method_call_type` 532, `trait_call_type` 604).
- [src/sema/impls.cpp:268](src/sema/impls.cpp#L268) — `out_of_scope_hint`, the precedent for a hint suffix chosen from an impl's module.
- [src/sema/impls.h:27](src/sema/impls.h#L27) — `ImplInfo` (`module`, `trait`, `functions`); [src/sema/impls.h:178](src/sema/impls.h#L178) — `find_trait_function`.
- [src/program.h:175](src/program.h#L175) — `Module::in_source_root`.
- [tests/diagnostics/const_methods/main.cove](tests/diagnostics/const_methods/main.cove) — the existing cases, which keep rule 2.
- [docs/std/README.md:99](docs/std/README.md#L99) — the twin rule the suffix comes from.

---

## Non-Goals

- **A twin in another impl block.** A project's `impl List<int> { int *first_mut() … }` whose `first` is only in the generic impl finds no twin and gets rule 2, which is still true. Every std pair is in one impl block.[^same-impl]
- **Spelling the twin as the call form.** For `Tr::m(p)` the hint says `call 'cell'`, not `call 'Cells::cell'`; the owner named in the hint says which `cell`.
- **A fuller rule-2 hint for a project trait.** Declaring a trait's method const also needs each impl changed; the conformance error (`'more' is not const in trait 'Grow' but const in this impl`) already says so when the user gets there.
- **`volatile` and `_Atomic` receivers, and writes through a read-only accessor's result.** Both stay with the C compiler, as `.agents/ssot/const-methods.md` and `element-access.md` record.
- **The copy error of a qualified type argument** (`… cannot be copied: it assigns to a 'const long'`, spec 8.4) is a different message with no hint, and does not change.

---

## Notes

[^trait-decides]: Spec 3.3 and `check_trait_function` ([src/sema/check_impl.cpp:285](src/sema/check_impl.cpp#L285)) require an impl's method to have its trait's constness exactly. So for a project's impl of a library trait, "declare it const" would only trade this error for a conformance error, and the impl's own module is the wrong thing to ask. Today every std trait's method is const (`std::ops`, `std::hash::Hash`, `std::test::Show`), so with std the case cannot arise, but a library on `COVE_PATH` can have one; asking the trait's module covers it with no extra code.

[^accuracy]: The project rule "accurate information for the developer comes first" (CLAUDE.md, 2026-11-30) is what makes the old hint a defect: it names a fix the user cannot apply. Each new outcome states only facts the checker holds: the twin's name, that it is const and has `self`, and where it is declared; or that the method's owner is in the source root. Where neither holds, the message says only what is true, that the method is not const; the missing hint is not a guess and not a gap, so no `## Known gaps` line is needed. The twin is found by the `_mut` naming rule of `docs/std/README.md`, but the hint claims nothing the rule implies beyond the name: it says the method is const, which is what "read-only access" to `self` means.

[^same-impl]: A search of `lib/std` at `5f60820b` for every `_mut` method found 27, in `List`, `SmallList`, `SegmentedList`, `Map`, `Set`, `OrderedMap`, `OrderedSet`, `Deque`, `Pool`, `String` and `arena::Builder`; each has its const twin in the same impl block. `make_contiguous` is the one writable accessor with no `_mut` and no twin. Looking the twin up through the full member lookup (pointer levels, then composition) was rejected: `find_member` checks the receiver and reports errors, so running it again for a second name would repeat its side effects, and a side-effect-free copy would duplicate its walk. Naming the owner in the hint keeps it exact without that lookup.

[^no-spec]: The spec states that the call is an error (3.4 step 6, and section 9's "Decided: const self"); it does not fix the wording of any diagnostic, which lives in the code and in `tests/diagnostics`. The tour, `docs/from-c.md`, `docs/rationale.md` and the README do not quote the message, so they need no change; `docs/rationale.md:164`'s "a Cove error that names the method" stays true.

---

## Implementation Notes

- **A library trait's case in `tests/project/test_const_methods.sh`** (audit round 1). The plan's Expected Behaviour put every case in `tests/diagnostics/const_receiver_hints`, but there the only trait is the project's, so trait and impl share a module and no test showed that the trait, not the impl, decides the hint; std cannot supply the case, as every std trait's method is const. The invariant the test pins: for a method of a trait, `check_const_receiver` reads the trait's module (`trait->module`), never the impl's, so a project's impl of a library trait gets no "declare it const" hint and the trait's const twin is still named. Only `check_const_receiver` reads it; `src/` is unchanged. The script, outside the plan's file table, writes the trait to the fixture's `path/` and sets `COVE_PATH`, as `test_module_search_path.sh` does, since a diagnostics test has no `COVE_PATH`. Replacing the owner's module with `*impl->module` makes the new check fail, and the shipped code passes it.
