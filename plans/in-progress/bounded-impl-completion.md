# Bounded Impl Completion — Implementation Plan

## Overview

The editor index (`cove check --index`) lists every function of a generic impl for every instance of its struct, even where the impl's bounds exclude the instance. Completion after `p.` on a `Box<P>`, where `P` does not meet `ops::Ord`, offers `least` from `impl<T: ops::Ord> Box<T>`; std has the same problem with `sort` from `impl<T: ops::Ord> Slice<T>` ([lib/std/sort.cove:1288](lib/std/sort.cove#L1288)). Calling the offered method then fails with `'struct P' does not satisfy the bound 'Ord' of type parameter 'T' of 'Box::least' (spec 8.7)`. The same wrong list reaches four more places: the `static` lines that completion after `Box<P>::` reads, and the `alias` lines that a typedef's hover (`Impls in scope:`), `cove query` and the API reference read. This was checked against the current build: `p.` gets `least` and `name` member lines, `Box<P>::` gets an `ordered` static line, and `PBox` gets alias lines for all three impls.

The fix gives the index the checker's own answer. Today `Checker::impl_applies` ([src/sema/check_type.cpp:319](src/sema/check_type.cpp#L319)) decides whether a generic impl applies to a type, and calls `Checker::satisfies`, `implemented_arguments` and `same_arguments`. These four functions move out of the `Checker` class into free functions in `src/sema/impls.cpp`, beside `functions_of` and `satisfies_intrinsically`. The index can then call `impl_applies` too. A new `applicable_functions(table, types, type)` replaces `TypeFunctions::every_function()`, which only the index reads. It returns the functions of `type`'s impls whose impl applies to `type`. The index's three readers (`own_members`, `statics_at`, `alias_lines`) switch to it, and `alias_lines` drops impl heads that do not apply. The VS Code extension needs no change, since it shows the lines as they come.

**Budget:** at most **30 net code lines** in `src/` (added minus removed; lines that are neither blank nor only a comment, a line holding only a closing brace included), and at most **120 added code lines**, since the move counts as added lines; at most **60 net lines in all**. The formulas are in Verification. Estimate: 69 code lines move into `impls.cpp`, and 55 leave `check_type.cpp` and 14 leave `every_function`. Then `impls.h` +10, `check_internal.h` −8 +1, `types.h` +3, `check_type.cpp` +4 for the helper, about +3 of wrapped call sites, and `index.cpp` +3. That comes to about +18 net code lines and about +95 added. Tests and documents are outside the budget.

---

## Architecture Decisions

### The index asks the checker's rule through shared free functions

`impl_applies`, `satisfies`, `implemented_arguments` and `same_arguments` become free functions of `src/sema/impls.h`. Each takes `(const ImplTable &table, TypeTable &types, …)`, as `functions_of`, `add_shared_functions` and `owner_instance` already do. The `Checker` members are deleted, not kept as wrappers. Every caller, the checker's and the index's, calls the free functions, so the rule has one place.[^why-free]

The precedent is `lookup_impl_function` ([src/sema/lookup.h](src/sema/lookup.h)). The index's `unreached_lines` ([src/sema/index.cpp:1085](src/sema/index.cpp#L1085)) already calls this function, the one the checker's `x.m()` and `T::f` use, rather than working out method lookup again. Plan `impl-resolution-one-source` set up the same seam for `functions_of`.

### The rule this changes, and every place that reads it

The rule that changes: "every function in `functions_of(type)` is a function of `type`". The checker never relied on it, since it reports a bound error at the call (`check_function_bounds`). But the index did. `TypeFunctions::every_function()` is read in 3 places, all in `src/sema/index.cpp`: `own_members` (line 645, `member` lines), `alias_lines` (line 1070, `alias` and `unreached` lines) and `statics_at` (line 1129, `static` lines). `alias_lines` also reads `TypeFunctions::impls` (line 1066), and nothing else outside `impls.cpp` reads it. `every_function` is removed, and its replacement, `applicable_functions`, filters by applicability, so no reader can still ask the old way.[^readers]

### Exact for type parameters too: their bounds decide

In a generic body, a receiver such as `Box<T>` has a type parameter as its argument. `impl_applies` already answers for this case: `satisfies` on a type parameter reads its own bounds (spec 8.7, first bullet of Satisfaction). That is the same answer the checker gives to `b.least()` there. So `bounded<T: ops::Ord>(Box<T> b)` gets `least`, and `unbounded<T>(Box<T> b)` does not. No receiver needs a "cannot tell" answer.[^no-unknown]

### Recording `Program::bound_impls` stays the checker's

Today `Checker::satisfies` adds each impl a bound rests on to `Program::bound_impls[_module]`, and unused imports read that set. The free `satisfies` and `impl_applies` take a last parameter `std::unordered_set<const ImplInfo *> *used = nullptr` and insert into it where `_program.bound_impls[_module]` was written. `impl_applies` passes `used` on to its own `satisfies` calls, as today's members do through `_module`. The checker passes `module_bound_impls()`, a new private helper that gives `&_program.bound_impls[_module]`, or null when `_module` is null. The index passes nothing. So the checker records exactly what it records today.

---

## Public API

`src/sema/impls.h`. Add `#include <optional>` and `#include <unordered_set>`. Put the new declarations after `satisfies_intrinsically` (line 262), in this order, with these doc comments. Each one either moves from `check_type.cpp` (adapt its wording) or is new:

```cpp
/**
 * The type arguments with which `type` implements `trait` (spec 3.3, 8.7): a type parameter's are those of its one
 * bound naming the trait, any other type's those of the impl that applies to it; none if it does not implement it.
 */
std::optional<std::vector<const SemType *>> implemented_arguments(const ImplTable &table, TypeTable &types,
                                                                  const SemType *type, const Symbol &trait);

/** True if two lists of type arguments are the same: each pair the same type, or either unknown, an earlier error's. */
bool same_arguments(const std::vector<const SemType *> &a, const std::vector<const SemType *> &b);

/**
 * True if `type` satisfies the bound `trait` with the arguments `args` (spec 8.7): … (today's text); `used`, when
 * given, gets each impl the answer rests on, which Program::bound_impls keeps for unused imports.
 */
bool satisfies(const ImplTable &table, TypeTable &types, const SemType *type, const Symbol &trait,
               const std::vector<const SemType *> &args, std::unordered_set<const ImplInfo *> *used = nullptr);

/**
 * True if `impl` applies to `type`: the arguments `type` gives a generic or family impl's parameters satisfy their
 * bounds (spec 8.6, 8.7); an impl without type parameters always applies. `used` as for satisfies.
 */
bool impl_applies(const ImplTable &table, TypeTable &types, const ImplInfo &impl, const SemType *type,
                  std::unordered_set<const ImplInfo *> *used = nullptr);

/**
 * Every function of `type`'s impls (functions_of) whose impl applies to it (impl_applies): what `x.m()` and `T::f`
 * can call on `type` without a bound error (spec 8.6, 8.7). Methods, static functions, then each trait's, in no fixed
 * order.
 */
std::vector<Symbol *> applicable_functions(const ImplTable &table, TypeTable &types, const SemType *type);
```

Removed: `TypeFunctions::every_function()` (`impls.h:95–96`, `impls.cpp:185–200`).

`src/sema/types.h` gets `is_unknown`, moved without change from `check_internal.h:268–271`. `same_arguments` needs it, and `impls.cpp` cannot include the checker's internal header. Every checker file still sees it, because `check_internal.h` includes `types.h`.

---

## Internal Structure

The only new logic is the `used` parameter and `applicable_functions`. The rest of `satisfies` moves as it is, with `_impls` and `_types` replaced by `table` and `types`:

```cpp
    const TraitFunctions *entry = functions_of(table, unqualified).implemented(trait);

    // A merged entry's functions may come from the generic's or family's impl, whose module the bound then uses.
    if (used != nullptr) {
        used->insert(entry->impl);

        for (const Symbol *function : entry->functions | std::views::values) {
            used->insert(function->impl);
        }
    }

    return impl_applies(table, types, *entry->impl, unqualified, used);
```

```cpp
std::vector<Symbol *> applicable_functions(const ImplTable &table, TypeTable &types, const SemType *type) {
    const TypeFunctions &functions = functions_of(table, type);
    std::vector<Symbol *> all;

    auto add = [&](Symbol *function) {
        if (impl_applies(table, types, *function->impl, type)) {
            all.push_back(function);
        }
    };

    // methods, statics, then each trait's functions, as every_function walked them
    ...
    return all;
}
```

Each function is judged by its own `function->impl`, not by its trait entry's `impl`. A partial own trait impl borrows functions from the generic trait impl, and each borrowed function's `impl` is the generic one, which conformance already requires to apply.

```cpp
// check_internal.h, private, beside the moved declarations' old place (lines 606–609, deleted):
std::unordered_set<const ImplInfo *> *module_bound_impls();

// check_type.cpp, where Checker::satisfies was:
/** Where the bounds of the module being checked record the impls they rest on (Program::bound_impls); null outside one. */
std::unordered_set<const ImplInfo *> *Checker::module_bound_impls() {
    return _module != nullptr ? &_program.bound_impls[_module] : nullptr;
}
```

---

## Ordered Implementation Steps

1. **`src/sema/types.h`, `src/sema/check_internal.h`:** move `is_unknown` (`check_internal.h:268–271`, doc comment included) to `types.h`, after the declaration of `SemType`/`SemKind`. Check: `grep -n "is_unknown" src/sema/check_internal.h` matches nothing.

2. **`src/sema/impls.h`, `src/sema/impls.cpp`:** add the includes and the five declarations of Public API. Move the bodies of `Checker::implemented_arguments`, `same_arguments`, `satisfies` and `impl_applies` (`check_type.cpp:250–334`) into `impls.cpp` after `satisfies_intrinsically`. Rename `_impls` to `table` and `_types` to `types`. Replace the `_program.bound_impls[_module]` block with the `used` block of Internal Structure, and pass `used` to each `satisfies` call inside `impl_applies`. Add `applicable_functions`, and delete `TypeFunctions::every_function` from both files. Leave the `TypeFunctions` comment as it is.

3. **`src/sema/check_internal.h`, `src/sema/check_type.cpp`:** delete the four member declarations (`check_internal.h:606–609`) and their bodies. Add `module_bound_impls()` as in Internal Structure. Change the calls:
    - `check_bounds` (`check_type.cpp:363`): `satisfies(_impls, _types, args[i], *bound.sym, required, module_bound_impls())`; line 367: `implemented_arguments(_impls, _types, args[i], *bound.sym)`; line 368's `same_arguments` stays as it is.
    - `check_impl.cpp:294`: `impl_applies(_impls, _types, *replaced->impl, type, module_bound_impls())`.
    - `check_impl.cpp:767`: `satisfies(_impls, _types, type, *implemented->impl->trait, {}, module_bound_impls())`.
    - `check_infer.cpp:207`, `:246`, `:344`: `implemented_arguments(_impls, _types, …)`. At line 344 the local `types` is a vector of the inference, so keep `types[decided]` as the type argument.
    - `check_impl.cpp:238`, `:422`, `:697`: the `same_arguments` calls stay as they are, now resolving to the free function.

    Check: `grep -rn "Checker::satisfies\|Checker::impl_applies\|Checker::implemented_arguments\|Checker::same_arguments" src` matches nothing. `make PROFILE=release` builds.

4. **`src/sema/index.cpp`:** three edits.
    - `own_members` (line 645): loop over `applicable_functions(_program.impls, _program.types, type)`.
    - `statics_at` (line 1129): the same.
    - `alias_lines` (lines 1066–1074): write an impl head's `alias` line only when `impl_applies(_program.impls, _program.types, *impl, type)`, and loop the functions over `applicable_functions(_program.impls, _program.types, type)`. `unreached_lines` keeps taking `functions`, the `TypeFunctions`, since `lookup_impl_function` reads the whole table as the checker does.

    Update the doc comments of `own_members` ("the methods it has (functions_of)" becomes "the methods of its impls that apply to it (applicable_functions)"), of `statics_at` and of `alias_lines` to match. Check: `grep -n "every_function" src -r` matches nothing.

5. **`src/program.h:397`:** the comment's `(Checker::satisfies)` becomes `(satisfies)`.

6. **`tests/project/test_index.sh`:** after the `ord` block (lines 1628–1636), add a `bounded` project with the fixture below. Check the grid of Expected Behaviour as one table: one `for` loop over `present` lines (`grep -qxF`) and one over `absent` lines (`! grep -qF`). Use the existing helper `members FILE LINE COL` (line 1108) for the member rows.

7. **Size check:** run Verification formula 1. If it is over the budget, simplify before going on.

8. **Documents and ssot**, as Documentation Impact lists.

9. **Targeted tests**, then `make PROFILE=release api-docs`, as Verification lists.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/impls.h` |
| Modify | `src/sema/impls.cpp` |
| Modify | `src/sema/types.h` |
| Modify | `src/sema/check_internal.h` |
| Modify | `src/sema/check_type.cpp` |
| Modify | `src/sema/check_impl.cpp` |
| Modify | `src/sema/check_infer.cpp` |
| Modify | `src/sema/index.cpp` |
| Modify | `src/program.h` |
| Modify | `tests/project/test_index.sh` |
| Modify | `ARCHITECTURE.md` |
| Modify | `docs/build/editor-index.md` |
| Modify | `docs/editors/imports-and-completion.md` |
| Modify | `docs/editors/checking-and-navigation.md` |
| Modify | `.agents/ssot/editor-index.md` |
| Modify | `.agents/ssot/editor-completion.md` |

---

## Expected Behaviour

The fixture, `bounded/source/main.cove` (with `[project]\nname = "bounded"` in `bounded/cove.project`), checks without errors:

```cove
import std::ops;

struct Box<T> {
    T value;
}

impl<T> Box<T> {
    int size() const {
        return 1;
    }

    static int make(void) {
        return 2;
    }
}

impl<T: ops::Ord> Box<T> {
    int least() const {
        return 3;
    }

    static int ordered(void) {
        return 4;
    }
}

trait Named {
    int name() const;
}

impl<T: ops::Ord> Named for Box<T> {
    int name() const {
        return 5;
    }
}

struct P {
    int x;
}

typedef Box<int> IntBox;
typedef Box<P> PBox;

int bounded<T: ops::Ord>(Box<T> b) {
    return b.size();
}

int unbounded<T>(Box<T> b) {
    return b.size();
}

int main() {
    Box<int> i = {};
    Box<P> p = {};

    return i.size() + p.size() + Box<int>::make() + Box<P>::make() + bounded(i) + unbounded(p);
}

struct Q {
    int x;
}

impl ops::Ord for Q {
    int compare(const Q *other) const {
        return self.x - other.x;
    }
}

int q_size(Box<Q> q) {
    return q.least();
}
```

The grid has one row for each way the index reaches a type's impl functions and one column for each kind of type argument. Places are `line:col` of `main.cove`. The functions sit at `size` 8:9, `make` 12:16, `least` 18:9, `ordered` 22:16 and `name` 32:9. The impl heads sit at 7:9 (`impl<T>`), 17:19 (`impl<T: ops::Ord>`) and 31:29 (`Named`).

| Path (index line → consumer) | `Box<int>`: meets `Ord` with no impl | `Box<Q>`: meets `Ord` by its impl | `Box<T>`, `T: ops::Ord` | `Box<P>`: does not meet it | `Box<T>`, `T` unbounded |
|---|---|---|---|---|---|
| `member` lines after `.` → completion | dot 56:13: `least`, `name`, `size`, `value` | dot 70:13: `least`, `name`, `size`, `value` | dot 45:13: `least`, `name`, `size`, `value` | dot 56:24: `size`, `value` only | dot 49:13: `size`, `value` only |
| `static` lines after `T::` → completion | at 56:34: `make`, `ordered` | none: no `Box<Q>::` written | none: no `Box<T>::` written | at 56:53: `make` only | none: no `Box<T>::` written |
| `alias` lines at a typedef → typedef hover, `cove query`, API reference | `IntBox` (41:18): heads 7:9, 17:19, 31:29 and functions 8:9, 12:16, 18:9, 22:16, 32:9 | none: no typedef | none: no typedef | `PBox` (42:16) and the spelling `struct Box<struct P>` (3:8): head 7:9 and functions 8:9, 12:16 only | none: no typedef |

In test form, written as the `index` helper prints them (tabs as `|`):

- present: `alias|source/main.cove|18|9|source/main.cove|41|18|IntBox`, `alias|source/main.cove|31|29|source/main.cove|41|18|IntBox::Named`, `alias|source/main.cove|7|9|source/main.cove|42|16|PBox`, `static|source/main.cove|56|34|ordered|source/main.cove|22|16|int (void)`, `static|source/main.cove|56|53|make|source/main.cove|12|16|int (void)`.
- absent (prefix match): `alias|source/main.cove|17|19|source/main.cove|42|16|`, `alias|source/main.cove|18|9|source/main.cove|42|16|`, `alias|source/main.cove|22|16|source/main.cove|42|16|`, `alias|source/main.cove|31|29|source/main.cove|42|16|`, `alias|source/main.cove|32|9|source/main.cove|42|16|`, `alias|source/main.cove|18|9|source/main.cove|3|8|struct Box<struct P>`, `static|source/main.cove|56|53|ordered|`.
- members: `members main.cove 56 24 | cut -d'|' -f1` is `size` then `value`; the same for 49 13; for 56 13, 70 13 and 45 13 it is `least`, `name`, `size`, `value`.

The checker's behaviour does not change: `p.least()`, `Box<P>::ordered()` and `p.name()` in `main`, and `b.least()` in `unbounded`, each still give `… does not satisfy the bound 'Ord' of type parameter 'T' of 'Box::least' (spec 8.7)` (or `'Box::ordered'`, `'Box::Named::name'`). The existing `tests/diagnostics` and `tests/errors` programs check this.

Manual (VS Code, with `build/cove.vsix` installed): in the fixture, typing `p.` offers `size` and `value`, and `i.` also offers `least` and `name`. Hover on `PBox` lists only `impl<T> Box<T>` under `Impls in scope:`. In a std program, `.` on a `Slice<P>` with `P` not meeting `ops::Ord` offers no `sort`.

---

## Verification

1. **Size:** with `B=feature/std-net-poll` (the plan's base):
    - net code lines: `git diff -U0 $B -- src | grep '^[+-][^+-]' | grep -v '^[+-]\s*$' | grep -v '^[+-]\s*//' | grep -v '^[+-]\s*/\?\*' | awk '/^\+/{a++} /^-/{r++} END{print a-r}'` gives at most 30;
    - added code lines: the same pipeline with `grep '^+[^+]'` instead of the first grep and `wc -l` instead of `awk` gives at most 120;
    - net lines in all: `git diff --numstat $B -- src | awk '{n+=$1-$2} END{print n}'` gives at most 60.
2. **Rule in one place:** `grep -rn "every_function\|Checker::satisfies\|Checker::impl_applies" src` matches nothing.
3. **Build:** `make PROFILE=release` (and `make lint`, which gates clang-tidy).
4. **Targeted tests** (the move touches every bound check, and the index change reaches the extension's parser): `make test ONLY='run/* errors/* diagnostics/* project/test_index project/test_impl_grid project/test_generic_impls project/test_generic_bounds project/test_typedef_statics project/test_query project/test_vscode project/test_api_docs api-docs'`. `test_vscode.sh` is required by tests/CLAUDE.md for any change to what `--index` writes.
5. **API reference:** `make PROFILE=release api-docs`, then `git status --short docs/api` shows no change, since std has no typedef of an instance with an impl that does not apply.[^api-docs] A change there means some page listed an impl that does not apply. Keep the regenerated pages, and name them in the plan's Implementation Notes.
6. **Full run:** one `make test` at the end, per the project's practice.

---

## Documentation Impact

- **`docs/build/editor-index.md`:**
    - In the paragraph after the `member` table (line 126), "for an instance of a generic struct those of the generic's impls but the ones an impl on the instance hides" gains "and those of an impl whose bounds its type arguments do not satisfy ([spec 8.7](../spec/8-generics.md#87-bounds)), a type parameter's arguments by its own bounds".
    - The `static` paragraph (line 175) says the same for static functions.
    - The `alias` paragraph (line 188) says that an impl, and its functions, get alias lines only for a typedef whose type the impl applies to.
- **`docs/editors/imports-and-completion.md` (line 22):** after "a generic struct's method with its instance's types, as in `v.at(0).`", add one sentence: a generic impl's methods, and its static functions after `T::`, are offered only for an instance whose type arguments satisfy the impl's bounds, a type parameter by its own bounds, as the call would be checked ([spec 8.7](../spec/8-generics.md#87-bounds)).
- **`docs/editors/checking-and-navigation.md` (line 27):** "then the impls in scope through it" becomes "then the impls in scope through it that apply to its type".
- **`ARCHITECTURE.md`:**
    - Stage 4 (line 8): `Checker::implemented_arguments`, `Checker::satisfies` and `Checker::impl_applies` become the free functions `implemented_arguments`, `satisfies` and `impl_applies` of `src/sema/impls.cpp`, which the index reads too. The sentence "`Checker::satisfies` records each trait impl a bound found under the module being checked (`Program::bound_impls`)" becomes "`satisfies` records each trait impl a bound found in the set the checker passes, `Program::bound_impls` of the module being checked (`Checker::module_bound_impls`)".
    - The index paragraph (line 11): `member` lines take "the methods with `self` of its `applicable_functions`", and `statics_at` and `alias_lines` read `applicable_functions`, `alias_lines` also skipping the heads of impls that do not apply (`impl_applies`).
- **`.agents/ssot/editor-completion.md` (line 15):** "a generic impl's methods with the instance's types" becomes "a generic impl's methods with the instance's types, only where the impl applies to it (`impl_applies`, plan `bounded-impl-completion`, 2026-12-23)".
- **`.agents/ssot/editor-index.md`:** a new section `## Plan choices of bounded-impl-completion` before `## Known gaps`: "Not the user's; open to change (`plans/implemented/bounded-impl-completion.md`, 2026-12-23): `member`, `static` and `alias` lines list only the functions and impls that apply to the type (`applicable_functions`, `impl_applies`), by the checker's own rule, moved out of `Checker` into `src/sema/impls.cpp`; a type parameter's arguments are judged by its bounds; `unreached` lines still compare with `lookup_impl_function` over the whole table, as the checker's lookup does."
- No spec, tour, rationale, README or `lib/` change: spec 8.6 and 8.7 already say when an impl applies, and this plan makes the editor follow them.

---

## Potential Challenges

- **An existing test expects a member, static or alias line from an impl that does not apply.** Such an expectation was wrong. Update it, and name it in Implementation Notes.
- **`satisfies` inside `check_bounds` while `_waiting_bounds` defers it.** The deferred lambda sets `_module` before it calls `check_bounds` again, so `module_bound_impls()` reads the right module when the call finally runs. Keep the call inside `check_bounds`; do not compute the pointer before deferring.
- **Headers.** `impls.h` needs no new project include: every new parameter is a reference or a pointer, and the forward declaration `class TypeTable;` (line 24) is already there. `impls.cpp` already includes `sema/types.h`, which gives `bind_type_params` and `is_unknown`.

---

## Critical Files

- [src/sema/check_type.cpp:250–334](src/sema/check_type.cpp#L250): the four functions that move.
- [src/sema/impls.h](src/sema/impls.h) and [src/sema/impls.cpp](src/sema/impls.cpp): `functions_of`, `impl_arguments`, `satisfies_intrinsically` and `TypeFunctions`, which hold the moved code's neighbours and signature style.
- [src/sema/index.cpp:627–676](src/sema/index.cpp#L627) (`own_members`, `bound_methods`), [:1058–1104](src/sema/index.cpp#L1058) (`alias_lines`, `unreached_lines`) and [:1124–1133](src/sema/index.cpp#L1124) (`statics_at`).
- [src/sema/lookup.h](src/sema/lookup.h) (`lookup_impl_function`): the precedent of a checker rule the index calls.
- [docs/spec/8-generics.md](docs/spec/8-generics.md), sections 8.6 and 8.7 (Satisfaction).
- [tests/project/test_index.sh:1628](tests/project/test_index.sh#L1628): the `ord` block the new test follows.

---

## Non-Goals

- **Methods of one name in two impls.** An inherent and a trait method of one name, or two trait impls' methods of one name, reach completion as one item. The extension keeps the first `member` line of a name, which is in place order, while `x.m()` takes the inherent method or reports the two traits as ambiguous (spec 3.4). This was true before this plan, has nothing to do with bounds, and is raised as a question for the user rather than solved here.
- **Changing the checker.** Method lookup still finds a function of an impl that does not apply and then reports the bound. That error names the bound, which tells the user more than "no method" would.
- **The extension.** `editors/vscode/` reads the lines as before, and fewer lines need no new code.

---

## Notes

[^why-free]: The `Checker` is the type checker's internal class (`check_internal.h`), and only `check*.cpp` include that header. Building a `Checker` inside the indexer to call one private member would break that boundary. It would also hand the index a stateful object whose `_module` and `_waiting_bounds` it must not touch. The four functions read only `ImplTable`, `TypeTable` and the bounds that `lower_trait_arguments` already lowered, so they were never really checker state. Only the recording into `Program::bound_impls` was, and it becomes the `used` parameter. A second option, having the checker record per type which functions apply, was rejected: the index needs answers for types the checker never asked about, such as the receiver of a `.` with no member name yet, and for every typedef.

[^readers]: Searched with `grep -rn "every_function\|\.impls\b" src`, and through the extension (`editors/vscode/index.js` parses `member`, `static`, `alias` and `unreached`), `src/sema/query.cpp:197` (alias lines) and `tools/docs/gen_api.py:271` (alias lines). The `list` and `item` lines behind signature help, and go to definition and hover on a call, follow the call as written and resolved, and the call's bound error is reported there, so they need no change. `impl` and `implements` lines are per impl block, not per instance.

[^no-unknown]: An instance never holds the silent unknown type as a top-level argument. `lower_type_args` turns an unusable argument into unknown, and `type_arguments` then makes no instance ([src/sema/check_type.cpp:195](src/sema/check_type.cpp#L195), [:450](src/sema/check_type.cpp#L450)). And `dots()` writes no `dot` line for an unknown operand. Wherever the index meets a type, the checker's rule gives a yes or no, the same answer the call would get.

[^api-docs]: `grep -rn "^\s*typedef [A-Za-z_:]*<" lib/std` finds only the vector typedefs of `lib/std/types/vector.cove`, whose family impls (`impl<T: ops::Float> T<3>`) apply to `float` and `double`, the only members a family has.

---

## Implementation Notes

- **Absent lines in the test.** The plan asks for `! grep -qF` over the absent lines. Under `bash -e`, a command negated with `!` never stops the script, so that loop could not fail. The test uses `[[ $out != *"$line"* ]]`, the form `test_index.sh` already uses for a line that must not appear, which does stop it. The member rows compare each place's names joined into one string.
- **`.agents/ssot/impls-and-traits.md`.** Not in the plan's file table: its record of plan `traits-with-type-parameters` named `Checker::implemented_arguments`, which no longer exists, so it now names `implemented_arguments`.
- **API reference.** `make PROFILE=release api-docs` changed no page under `docs/api`, as the plan expected.
- **Open question, out of scope as Non-Goals says.** When an inherent and a trait method share a name, or two trait impls' methods do, completion shows one item: the extension keeps the first `member` line of the name, in place order, while `x.m()` takes the inherent method or reports the two traits as ambiguous (spec 3.4). That predates this plan, but the plan changes one case of it: where the inherent method's impl does not apply and the trait method's does, or one of two traits' impls does not, `applicable_functions` drops the one whose impl does not apply, so completion now offers the other, while the call still reaches the inherent method and reports its bound, or reports the two traits as ambiguous; before, the item offered was the inherent one, the call's target. The checker looks the name up over the whole table and checks the bound after; the index filters each function first. Making the two agree means `member` lines that carry, per name and kind, the function `lookup_impl_function` reaches for each module and whether its impl applies, a change to the line's format and to `editors/vscode/index.js`; a follow-up plan will make `member` lines follow the checker's lookup (the coordinator's word, 2026-12-23).
- **Audit round 1, query subjects.** `cove query`'s `named` lets a subject `T::f` name a function through the `alias` lines at it, so a typedef now names only the functions of impls that apply to its type: `def PBox::ordered` answers `no declaration named 'PBox::ordered'`, where the code's `PBox::ordered()` reaches `Box::ordered` and reports the bound. The readers of `alias` lines are the typedef hover (`editors/vscode/index.js`), `gen_api.py`, and the query's `named` and `impls`; all now see one rule, the plan's: a typedef's impls are those that apply. The fix keeps that model and states it: `docs/build/queries.md` (subjects and `impls`) and `.agents/ssot/agent-queries.md` say so, and `test_query.sh` pins it. The other shape, `alias` lines for every impl with a field saying whether it applies, which the hover, the API reference and `impls` would filter on and `named` would not, was left to the user; the next entry replaces this fix.
- **Audit round 1, doc comments.** `applicable_functions` and `alias_lines` claimed the functions were what a call reaches without a bound error; with an inherent and a trait function of one name, lookup can still pick one whose impl does not apply (the Non-Goal's question). They now say only that each function's impl applies, `lookup_impl_function` still picking the one a call reaches; `Indexer::members`'s comment says the `alias` lines are for types the impl applies to.
- **Question 2: (a), at the coordinator's word** (2026-12-23, by the accuracy rule). The plan dropped the `alias` lines of impls that do not apply; they are back for every impl and function of `functions_of`, with a ninth field, `1` where the impl applies to the typedef's type (`impl_applies`), else `0`. So `TypeFunctions::every_function` is back, which `alias_lines` reads, and `applicable_functions` is now `every_function` less the functions whose impl does not apply. The rule this changes: an `alias` line meant "the typedef names this function and the impl applies"; now it means only the first, the field saying the second. Its readers: the typedef hover (`editors/vscode/index.js`, `aliases`) and the API reference (`gen_api.py`, `aliases`) keep only lines ending in `1`, so both list what they did under the plan; `cove query`'s `named` matches through either, so `def PBox::ordered` answers `Box::ordered` as the code's `PBox::ordered()` reaches it, with a note that the impl does not apply and a call reports its bounds; `impls` lists such an impl marked `(does not apply: …)`; one helper, `Querier::aliased`, answers both. `unreached` lines are written for every function again, as before the plan; the hover reads them only for functions it lists. Each reader checks the field count, now nine in all three (`FIELDS`). The test grid's alias rows show the field, the lines for `PBox` that the plan had absent now present with `0`, and `test_query.sh` pins the note and the mark. Size: the plan's limits were 30 net code lines, 120 added and 60 net in all; the branch ends at 47, 141 and 81, past them by the field's readers in `query.cpp` and `every_function`, which the coordinator allowed.
- **Review of (a), fixes.** Three findings, each fixed at its root. `gen_api.py` tested the field in its `elif`, so a line ending in `0` fell through to the `binding` branch; it now takes every `alias` line and keeps those ending in `1`. `typedef_names` gave each instance over a type parameter its spelling, and every impl's or function's `Box<T>` prints alike, so one spelling got lines saying both `1` and `0`: an instance whose arguments hold a type parameter is no one type, so it now gets no spelling, by `holds_param`, moved from `check_copies.cpp` into `types.h` so both read the one predicate (the rule: an `alias` line's typedef names one type; its readers are those listed above, and none named a type through such a spelling: the hover reads typedef places, `named` and `impls` the place of a typedef or a concrete instance). The hover's and the API reference's filters had no test, since the plan's grid had pinned the lines absent: `test_vscode.sh` now checks that `PBox`'s hover lists only `impl<T> Box<T>`, and `test_api_docs.sh` that `WayCrate`'s entry lists only `impl<T> Crate<T>`; each fails with its filter taken out, which was tried.
- **Review of (a), second round: a spelling shared by two types.** An instance's own spelling names no module, so `struct Box<struct P>` spells the instances over two modules' `P`, one meeting the bound and one not, and gets both a `1` and a `0` line; `named` checked the `1` lines first and dropped the note. The spelling cannot be made one type here, since module-qualified spellings change every answer, which is the user's to decide; so `named` now adds the note whenever a `0` line matches, worded for a type so spelled, which can only fire twice over for a shared spelling, since typedefs differ by name. Recorded as a known gap in `.agents/ssot/editor-index.md`, said in `docs/build/editor-index.md`, and pinned by a two-module project in `test_query.sh`. The third round found that this fix put the note on every subject of such a function, a bare `ordered` or `sort` in std included, since the suffix test matches any typedef's spelling then; `named` now takes the plain scope path first, with no note, and only then the `0` lines, and `test_query.sh` pins `def ordered` and `def Crate::ordered` without one.
- **Budget accepted by the user** (2026-12-23): 47 net code lines in `src/`, 141 added and 81 net in all, past the plan's 30, 120 and 60 and the 5 to 10 lines allowed for question 2's (a). Instance spellings that two modules' structs share get a module only where needed, in a follow-up plan the user chose (2026-12-23), which replaces the known gap recorded here.
