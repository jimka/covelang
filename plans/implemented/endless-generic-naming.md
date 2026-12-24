---
depends-on: [branching-copies-depth]
---

# Endless Generic Naming — Implementation Plan

## Overview

Spec 8.5's error, `instantiating 'X' does not end: its type arguments nest more than 32 levels deep (spec 8.5)`, should name the generic that recurs without end. Today each of the two walks that report it picks the name by a rule of its own, and both can name the wrong generic:

- The checker's depth-first walk of copies, `Checker::endless_copy` ([src/sema/check_copies.cpp:179](src/sema/check_copies.cpp#L179)), names the nearest generic that appears twice on its chain. With `e<T>` calling `x<T, char>` and `e<T *>`, and `x<A, B>` calling `g<B **>` and `x<B, A>`, it names `x`, which only swaps its arguments and ends after two copies. `e` is the one that does not end.
- The backend's walk of instances, `Instances::endless_generic` ([src/backend/instances.cpp:141](src/backend/instances.cpp#L141)), names the generic of the first instance it finds too deep. `struct S<T> { G<T **> g; S<T *> *next; }` is reported at `G`, not `S`.

After this plan, one function decides the name for both walks: `endless_generic_of` in `src/sema/types.cpp`, beside `nests_too_deep` and `endless_instantiation`. Each walk hands it its chain and a way to make each step of the chain again; the rule itself lives only there. The error text, what is reported and when stay as they are; only the generic named changes. The plan adds no keyword, attribute, std declaration, error code, index line kind or message.

**Budget (hard), in `src/`, measured against the plan's start point `31be9d6f` (the tip of `feature/branching-copies-depth`): at most 130 added code lines and a net of at most +110; at most 200 added lines and a net of at most +175 with comments and blank lines. Nothing in `lib/`. A changed line counts as one added and one removed, as the Verification formulas measure.** A prototype of this design added 127 code lines and removed 21 (192 and 24 with comments and blanks).[^budget] If the implementation passes a limit, stop and report. Do not trim by dropping one of the rule's two tests.

---

## Architecture Decisions

The user accepted the plan's three questions as recommended (2026-12-24): copies the written types do not decide are judged by the copies test alone; `Instances::fits` stays as it is; and the budget of at most 130 added code lines and a net of at most +110 in `src/`.

### Rule this plan changes

**"Each walk names the generic of spec 8.5's error by its own rule."** It becomes: both walks ask `endless_generic_of`, which applies the rule below to the walk's chain. Three places read the old rules today:

1. `Checker::endless_copy`, the `twice` lambda and `std::find_if` ([src/sema/check_copies.cpp:187-192](src/sema/check_copies.cpp#L187)). This plan deletes them.
2. `Instances::endless_generic`, `found = … type->tag->sym` ([src/backend/instances.cpp:149-150](src/backend/instances.cpp#L149)), which `register_instance` reports ([src/backend/instances.cpp:165-171](src/backend/instances.cpp#L165)). This plan deletes that answer.
3. `Instances::fits` ([src/backend/instances.cpp:126](src/backend/instances.cpp#L126)) names the generic of a function copy it refuses. It stays as it is (Non-Goals).[^fits]

No tool outside the compiler derives the name: the editor index, `cove query` and the extension show the error as the compiler reports it.

### The rule

Three terms, used throughout:

- **The chain**: the copies of generic functions (checker) or the instances of generic structs (backend) the depth-first walk is inside when it meets the first copy too deep, from the root to that copy.
- **A stretch**: the part of the chain from a copy of a generic `G` to a later copy of `G`.
- **Repeating a stretch**: making its steps again, starting from some arguments of `G`. In the checker a step is the use that made the next copy, resolved by `copied_by` with the arguments put in. In the backend it is the part or field the walk followed, by its index in `followed_types`. A step fails when it makes no copy of the generic the chain has there.

`G` **recurs without end through a stretch** when both tests hold:

1. **The copies test.** Repeating the stretch from its later copy, again and again, never fails, and makes a copy of `G` that nests too deep before it makes a copy of `G` already made. The stretch's own two copies count as made.
2. **The written-types test.** If the stretch can also be repeated from `G`'s own type parameters, with no step failing, then within `n` repetitions (`n` is `G`'s number of type parameters, its impl's included) some parameter ends up strictly inside what the repetitions make of it. Qualifiers alone do not count: `const T` does not hold `T` inside it. When some step fails from the parameters, this test does not apply.

`endless_generic_of` takes the chain's copies as the later copy, from the copy too deep back to the root's second, and for each the earlier copies of the same generic, nearest first. The generic of the first stretch through which it recurs is named. With none, the generic of the copy too deep is named, as for a chain that only nests deep without recursing.[^one-rule]

| Program | Chain at the copy too deep | Stretch tried, and result | Named |
|---|---|---|---|
| `e<T>` calls `x<T, char>`, then `e<T *>`; `x<A, B>` calls `g<B **>`, then `x<B, A>` | `e<int>` … `e<int *31>`, `x<int *31, char>`, `x<char, int *31>`, `g<int *33>` | `x`: written types give `(B, A)`, then `(A, B)`: nothing inside itself, so no. `e`: `T` becomes `T *`; repeating from `e<int *31>` makes `e<int *33>` | `e` (was `x`) |
| `x<A, B>` calls `x<B *, B>`, then `g<B **>`; `e<T>` calls `x<char, T>`, then `e<T *>` | … `x<char, int *31>`, `x<int *32, int *31>`, `g<int *33>` | `x`: `(B *, B)`, then `(B *, B)` again: no | `e` (was `x`) |
| `x<A, B, C>` calls `x<B *, C *, char>`, then `g<C **>`; `e<T>` calls `x<char, char, T>`, then `e<T *>` | … `x<char, char, int *31>`, `x<char *, int *32, char>`, `g<int *34>` | `x`: repeating from its later copy makes `x<int *33, char *, char>`, new and too deep, but the written types settle at `(char **, char *, char)` within 3 repetitions: no | `e` (was `x`) |
| `x<A, B>` calls `h<B **>`, then `x<B, A *>`; the root is `x<int *30, char>` | `x<int *30, char>`, `x<char, int *31>`, `h<int *33>` | `x`: `(B, A *)`, then `(A *, B *)`: `A` inside `A *`; repeating reaches `x<char **, int *33>` | `x` |
| `struct S<T> { G<T **> g; S<T *> *next; }`, an `S<int>` | `S<int>` … `S<int *31>`, `G<int *33>` | `S`: field `next`, then its pointee: `T` becomes `T *` | `S` (was `G`) |
| A trait impl of `Box<T>` calls `self.v.grow()`; one of `Wrap<A>` calls `grow` on a `Box<Wrap<Wrap<A>>>` | `Wrap<int>::grow`, `Box<Wrap<Wrap<int>>>::grow`, … | `Box`'s `grow`: from its parameters, `self.v` has the type `T`, whose impl no written type decides, so the written-types test does not apply; repeating from the later copy reaches the limit | `Box`'s `grow` |
| `Node<T>`'s `grow` calls `grow` on a `Node<T *>`, then `g<T **>`; an impl of `Node<int *32>` hides that `grow` | `e<int>`, `Node<int>`'s `grow` … `Node<int *31>`'s, `g<int *33>` | `Node`'s `grow`: repeating from `Node<int *31>` reaches the hiding function: the step fails | `g` (was `Node`'s `grow`) |

`*31` stands for 31 asterisks. Every row is a case of Expected Behaviour.

### Two tests, because written types do not always decide the copies

The written-types test is the definition of "recurs without end": the stretch's uses, as written, nest a parameter ever deeper however often they are repeated.[^static-exact] It cannot always be asked: a bound's call whose impl the argument's value picks, or a function an impl on one instance hides, makes a copy that the written types alone do not decide, and from `G`'s parameters such a step fails. There the copies test, which repeats the real steps with the real arguments, decides by spec 8.5's limit.[^limit-decides] Where the written-types test does apply, the copies test still runs, so that a hiding function the repetition would meet before the limit ends the recursion, as it does in the program.[^both]

The copies test starts from the stretch's later copy, not its earlier one. So a copy that is too deep but repeats itself, as `x<int *33, int *32>` from `x<B *, B>`, does not name its generic.[^from-later]

### One shared function; each walk supplies its steps

`endless_generic_of(TypeTable &, const std::vector<GenericCopy> &chain, const RepeatStep &step)` holds the whole rule. `GenericCopy` is a generic and its arguments; `RepeatStep` is a `std::function` that makes step `i` of the chain again from given arguments. The precedent is twofold. `nests_too_deep` and `endless_instantiation` ([src/sema/types.cpp:1070-1077](src/sema/types.cpp#L1070)) already give both walks one definition of spec 8.5's limit and message. `EnumTypeAnswers` ([src/sema/check.h:31](src/sema/check.h#L31)) is the codebase's `std::function` alias for a question one stage answers for another. Each walk's `step` uses the walk's own resolution, `copied_by` in the checker and `followed_types` in the backend, so a repeated step goes where the walk went.

### The checker's chain keeps the use that made each copy

`endless_copy`'s `chain` becomes a `CopyChain`: for each copy entered, the use that made it and the iterator of its entry in `seen`. Nothing is copied on the way down, so a valid program's walk does no more work than today. Only at the copy too deep does `endless_copy` build the `GenericCopy` list and call `endless_generic_of`.

### The backend follows one list per type and walks an endless type again

`Instances::followed_types(type)` returns what `endless_generic` follows from a type: its `type_parts`, then, for an instance, its fields' types. `endless_generic` walks that one list in place of its two loops, and pushes each type with its index in its parent's list onto `_endless_path`, so the path to the instance too deep is known when it is met. `endless_named` then reads the instances on the path as the chain.

`_endless` keeps one meaning per value: null for a type whose instances end or that is being walked, non-null for one that leads to an instance too deep. A non-null type is walked again rather than answered from `_endless`, so that a later instance reaching it is named by its own path.[^rewalk] A valid program has no non-null entry, so this costs it nothing.

---

## Public API

All internal to the compiler.

```cpp
// src/sema/types.h, after endless_instantiation
/** A copy of a generic function or an instance of a generic struct, as a walk meets it: its generic and arguments. */
struct GenericCopy {
    const Symbol *generic = nullptr;
    std::vector<const SemType *> args;
};

/**
 * A step of a walk's chain made again: from `args`, arguments of the generic of the chain's copy `i`, the arguments
 * of the copy that the use or member leading from copy `i` to copy `i + 1` makes from them; none when it makes no
 * copy of copy `i + 1`'s generic.
 */
using RepeatStep =
    std::function<std::optional<std::vector<const SemType *>>(size_t, const std::vector<const SemType *> &)>;

/**
 * The generic spec 8.5's error names for `chain`, a walk's copies from its root to the first too deep, whose steps
 * `step` makes again: of the generics that recur without end through a stretch of the chain, the one whose later copy
 * is nearest the last, else the last copy's own (spec 8.5).
 */
const Symbol *endless_generic_of(TypeTable &types, const std::vector<GenericCopy> &chain, const RepeatStep &step);
```

```cpp
// src/sema/check_internal.h, after CopySet
/** The copies a depth-first walk of copies has entered from its root, each with the use that made it (endless_copy). */
using CopyChain = std::vector<std::pair<const CopyUse *, CopySet::const_iterator>>;

// class Checker: endless_copy's `std::vector<const Symbol *> &chain` becomes `CopyChain &chain`
    const Symbol *endless_copy(const CopyUse &use, const Substitution &substitution, CopySet &seen, CopyChain &chain,
                               bool &breaks);
```

```cpp
// src/backend/instances.h, class Instances, private: endless_generic(const SemType *) becomes
    std::vector<const SemType *> followed_types(const SemType *type);
    const Symbol *endless_generic(const SemType *type, size_t index);
    const Symbol *endless_named();

// after _endless, whose doc comment changes (step 5)
    /** The types endless_generic is in, from the instance it was asked about, each with its followed_types index. */
    std::vector<std::pair<const SemType *, size_t>> _endless_path;
```

---

## Internal Structure

`src/sema/types.cpp`, before `type_parts`' doc comment, with `#include <set>` added after `#include <limits>`:

```cpp
namespace {

/** True if `type` is or holds `param`. */
bool holds(const SemType *type, const TypeParam *param) {
    auto in = [param](const SemType *part) { return holds(part, param); };

    return (type->kind == SemKind::Param && type->param == param) || std::ranges::any_of(type_parts(type), in);
}

/** `args`, arguments of the generic of a chain's copy `from`, made again through its steps up to copy `to`. */
std::optional<std::vector<const SemType *>> repeat(const RepeatStep &step, size_t from, size_t to,
                                                   std::optional<std::vector<const SemType *>> args) {
    for (size_t i = from; i < to && args.has_value(); i++) {
        args = step(i, *args);
    }

    return args;
}

/**
 * True if the generic of `chain`'s copies `from` and `to` recurs without end through the stretch between them (spec
 * 8.5): repeated from the later copy, it makes a new copy too deep before one already made; and, where it also goes
 * through from the generic's own parameters, some parameter ends up inside itself within as many repetitions as there
 * are parameters, so the written types nest it ever deeper.
 */
bool recurs(TypeTable &types, const std::vector<GenericCopy> &chain, const RepeatStep &step, size_t from, size_t to) {
    const Symbol &generic = *chain[to].generic;
    std::vector<const SemType *> own;

    for (const std::vector<TypeParam> *list : {generic.impl_type_params(), generic.type_params()}) {
        for (size_t i = 0; list != nullptr && i < list->size(); i++) {
            own.push_back(types.type_param((*list)[i]));
        }
    }

    std::optional<std::vector<const SemType *>> power = own;
    bool grows = false;

    for (size_t m = 0; m < own.size() && power.has_value() && !grows; m++) {
        power = repeat(step, from, to, power);

        for (size_t i = 0; power.has_value() && i < own.size(); i++) {
            const SemType *made = (*power)[i];
            bool itself = made->kind == SemKind::Param && made->param == own[i]->param;
            grows = grows || (!itself && holds(made, own[i]->param));
        }
    }

    if (power.has_value() && !grows) {
        return false;
    }

    std::set<std::vector<const SemType *>> made = {chain[from].args, chain[to].args};

    for (std::optional<std::vector<const SemType *>> args = chain[to].args;;) {
        args = repeat(step, from, to, args);

        if (!args.has_value() || !made.insert(*args).second) {
            return false;
        }

        if (std::ranges::any_of(*args, nests_too_deep)) {
            return true;
        }
    }
}

} // namespace

const Symbol *endless_generic_of(TypeTable &types, const std::vector<GenericCopy> &chain, const RepeatStep &step) {
    for (size_t to = chain.size(); to-- > 1;) {
        for (size_t from = to; from-- > 0;) {
            if (chain[from].generic == chain[to].generic && recurs(types, chain, step, from, to)) {
                return chain[to].generic;
            }
        }
    }

    return chain.back().generic;
}
```

Order inside `recurs`: the written-types test first, as it is cheap and decides most stretches; `power` stays set only when every step went through from the parameters, which is when the test applies. The copies loop ends: each repetition either fails, repeats a copy, or makes a new one, and new copies within the limit are finitely many.[^ends]

`Checker::endless_copy`, from its test for a copy too deep to the push onto `chain` (replacing [src/sema/check_copies.cpp:187-199](src/sema/check_copies.cpp#L187)):

```cpp
    if (std::ranges::any_of(copy->args, nests_too_deep)) {
        std::vector<GenericCopy> copies;

        for (const auto &[made_by, entered] : chain) {
            copies.push_back({entered->first, entered->second});
        }

        copies.push_back({copy->function, copy->args});

        // The use that made copy i + 1, resolved from copy i's generic with `args` put in, as the walk resolves it.
        auto step = [&](size_t i, const std::vector<const SemType *> &args) -> std::optional<std::vector<const SemType *>> {
            const CopyUse &next = i + 1 < chain.size() ? *chain[i + 1].first : use;
            std::optional<CopiedFunction> made = copied_by(next, bind_function_type_args(*copies[i].generic, args));

            return made && made->function == copies[i + 1].generic ? std::optional(made->args) : std::nullopt;
        };

        return endless_generic_of(_types, copies, step);
    }

    auto [entered, is_new] = seen.insert({copy->function, copy->args});

    if (!is_new) {
        return nullptr;
    }

    chain.emplace_back(&use, entered);
```

The rest of `endless_copy`, its `chain.pop_back()` included, does not change. `copied_by` with `G`'s own parameters put in resolves a use whose written types decide its copy (a function, a generic impl's function on a receiver whose type is written, a trait impl's function on such a receiver), and returns none or another function where they do not, which is when the written-types test does not apply.

`Instances::followed_types`, `endless_generic` and `endless_named`, replacing `endless_generic` and its doc comment ([src/backend/instances.cpp:135-163](src/backend/instances.cpp#L135)):

```cpp
/** The types endless_generic follows from `type`: its parts (type_parts), then for an instance its fields' types. */
std::vector<const SemType *> Instances::followed_types(const SemType *type) {
    std::vector<const SemType *> types = type_parts(type);
    bool instance = type->kind == SemKind::Tag && !type->tag->type_args.empty();
    const std::vector<Field> *fields = instance ? _types.instance_fields(*type->tag) : nullptr;

    for (size_t i = 0; fields != nullptr && i < fields->size(); i++) {
        types.push_back((*fields)[i].type);
    }

    return types;
}

/**
 * The generic spec 8.5's error names for the first instance whose arguments nest more than MAX_TYPE_ARGUMENT_DEPTH
 * levels among `type`, the `index`th of followed_types of the type before it on _endless_path, and what it follows,
 * followed depth-first, so that an instance growing through its fields is found in as many steps as it is deep
 * (endless_named); null when there is none.
 */
const Symbol *Instances::endless_generic(const SemType *type, size_t index) {
    auto [known, is_new] = _endless.try_emplace(type, nullptr);

    // A type that leads to an instance too deep is walked again, for the path from this instance.
    if (!is_new && known->second == nullptr) {
        return nullptr;
    }

    known->second = nullptr;
    _endless_path.emplace_back(type, index);
    bool instance = type->kind == SemKind::Tag && !type->tag->type_args.empty();
    const Symbol *found =
        instance && std::ranges::any_of(type->tag->type_args, nests_too_deep) ? endless_named() : nullptr;
    std::vector<const SemType *> followed = found == nullptr ? followed_types(type) : std::vector<const SemType *>{};

    for (size_t i = 0; found == nullptr && i < followed.size(); i++) {
        found = endless_generic(followed[i], i);
    }

    _endless_path.pop_back();

    return _endless[type] = found;  // the recursion may have rehashed _endless, so `known` is stale
}

/** The generic spec 8.5's error names for the instances on _endless_path, the last too deep (endless_generic_of). */
const Symbol *Instances::endless_named() {
    std::vector<GenericCopy> chain;
    std::vector<size_t> at;

    for (size_t i = 0; i < _endless_path.size(); i++) {
        const SemType *type = _endless_path[i].first;

        if (type->kind == SemKind::Tag && !type->tag->type_args.empty()) {
            chain.push_back({type->tag->sym, type->tag->type_args});
            at.push_back(i);
        }
    }

    // From instance i with `args`, the types the path followed to instance i + 1, by their indexes.
    auto step = [&](size_t i, const std::vector<const SemType *> &args) -> std::optional<std::vector<const SemType *>> {
        const SemType *type = _types.tag_type(_types.instance_tag(*chain[i].generic, args));

        for (size_t p = at[i] + 1; type != nullptr && p <= at[i + 1]; p++) {
            std::vector<const SemType *> followed = followed_types(type);
            type = _endless_path[p].second < followed.size() ? followed[_endless_path[p].second] : nullptr;
        }

        bool reached = type != nullptr && type->kind == SemKind::Tag && type->tag->sym == chain[i + 1].generic &&
                       !type->tag->type_args.empty();

        return reached ? std::optional(type->tag->type_args) : std::nullopt;
    };

    return endless_generic_of(_types, chain, step);
}
```

`register_instance` calls `endless_generic(_types.tag_type(instance), 0)`; the index of the instance asked about is never read.

---

## Ordered Implementation Steps

1. **The shared rule.** `src/sema/types.h`: add `GenericCopy`, `RepeatStep` and `endless_generic_of` with their doc comments after `endless_instantiation` (line 323), as in Public API. `src/sema/types.cpp`: add `#include <set>` after `#include <limits>` (line 10), and the block of Internal Structure before `type_parts`' doc comment (line 1079). Check: `make PROFILE=release` builds (nothing calls it yet).
2. **The checker.** `src/sema/check_internal.h`: add `CopyChain` after `CopySet` (line 327), and change `endless_copy`'s declaration (lines 721-722) as in Public API. `src/sema/check_copies.cpp`: in `check_copies_of`, `std::vector<const Symbol *> chain;` (line 112) becomes `CopyChain chain;`; change `endless_copy`'s parameter (line 180) to `CopyChain &chain`; replace lines 187-199 with the snippet of Internal Structure. Replace `endless_copy`'s doc comment (lines 172-178) with: "The generic spec 8.5's error names for the first copy too deep that `use` makes with `substitution` put in (endless_generic_of, given the copies on the chain to it: `chain`, the root's first, each with the use that made it); null when no copy is too deep. The copies are walked depth-first, each once (`seen`), so that copies that branch reach the limit in as many steps as it is deep. Sets `breaks` when a copy met needs of its arguments what they lack (spec 8.4)." In `check_copies_of`'s doc comment (lines 104-107), "at the generic that recurs on its chain (endless_copy)", which runs over a line break, becomes "at the generic endless_generic_of names (endless_copy)"; rewrap the comment at 120 columns. Check: `make PROFILE=release`; `grep -n 'twice\|find_if' src/sema/check_copies.cpp` prints nothing; `make test ONLY='errors/generic_endless* diagnostics/generic_endless_roots'` passes.
3. **The backend.** `src/backend/instances.h`: replace `endless_generic`'s declaration (line 231) with the three of Public API; add `_endless_path` after `_endless` (line 252); `_endless`'s doc comment becomes "endless_generic's answer for each type it met: null for one whose instances end or that is being walked, else non-null, and such a type is walked again." `src/backend/instances.cpp`: replace lines 135-163 with Internal Structure's three functions; in `register_instance` (line 167), `endless_generic(_types.tag_type(instance))` becomes `endless_generic(_types.tag_type(instance), 0)`; `fits`' doc comment (line 124), "An instance is checked with its fields by endless_generic." stays. Check: `make PROFILE=release`; `make test ONLY='errors/generic_endless*'` passes.
4. **Diagnostics rows.** Add `tests/diagnostics/generic_endless_naming/` and `tests/diagnostics/generic_endless_naming_fields/` as Expected Behaviour gives them, each `expected.txt` holding exactly the lines its table gives. Check: `make test ONLY='diagnostics/generic_endless*'` passes.
5. **Documents** (Documentation Impact). Check: `make docs` builds.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/types.h` |
| Modify | `src/sema/types.cpp` |
| Modify | `src/sema/check_internal.h` |
| Modify | `src/sema/check_copies.cpp` |
| Modify | `src/backend/instances.h` |
| Modify | `src/backend/instances.cpp` |
| Create | `tests/diagnostics/generic_endless_naming/` (`main.cove`, 13 modules, `expected.txt`) |
| Create | `tests/diagnostics/generic_endless_naming_fields/` (`main.cove`, 7 modules, `expected.txt`) |
| Modify | `docs/spec/8-generics.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/generics.md` |

---

## Expected Behaviour

Both rows run through `cove emit`, as every `tests/diagnostics` row does, and each module gives one error. The checker reports before the backend runs, so the backend's cases have a row of their own. A module's `run()` holds its root, and `main.cove` imports every module and calls each `run()`; in the fields row, `main.cove` declares one variable per module.

### `tests/diagnostics/generic_endless_naming` (the checker)

Thirteen modules. The first nine are new cases; the last four are branching-copies-depth's `tests/errors` rows, as modules, so their answers are pinned exactly too.

| Module | Program | `expected.txt` line | Before |
|---|---|---|---|
| `swap` | `g<T>(T x)`; `x<A, B>(A a, B b, int n)` calls `g<B **>(&p)` with `B *p = &b;`, then `x<B, A>(b, a, n - 1)`; `e<T>(T v, int n)` calls `x<T, char>(v, 'c', n)`, then `e<T *>(&v, n - 1)`; `run()` calls `e<int>(1, 3)` | `swap.cove:12:6: … 'e' …` | `swap.cove:4:6`, `x` |
| `deeper_31` | `x<A, B>` calls `x<B *, B>(p, b, n - 1)`, then `g<B **>(q)`; `e<T>` calls `x<char, T>('c', v, n)`, then `e<T *>` | `deeper_31.cove:13:6: … 'e' …` | `deeper_31.cove:4:6`, `x` |
| `deeper_32` | `x<A, B>` calls only `x<B *, B>`; `e<T>` calls `x<char, T *>('c', p, n)` with `T *p = &v;`, then `e<T *>(p, n - 1)` | `deeper_32.cove:8:6: … 'e' …` | `deeper_32.cove:1:6`, `x` |
| `transient` | `x<A, B, C>` calls `x<B *, C *, char>`, then `g<C **>`; `e<T>` calls `x<char, char, T>`, then `e<T *>` | `transient.cove:14:6: … 'e' …` | `transient.cove:4:6`, `x` |
| `period` | `h<T>`; `x<A, B>` calls `h<B **>`, then `x<B, A *>`; `run()` calls `x<int *30, char>(v, 'c', 3)` with `v` an `int *30` set to `nullptr` | `period.cove:4:6: … 'x' …` | the same |
| `alternate` | `x<A, B>` calls `x<B *, char>(p, 'c', n - 1)`, then `x<char, A>('c', a, n - 1)`; `run()` calls `x<int, int>(1, 2, 3)` | `alternate.cove:1:6: … 'x' …` | the same |
| `dispatch` | trait `Grow`; `Box<T>`, `Wrap<A>`; `impl Grow for int` (empty); `impl<T: Grow> Grow for Box<T>`'s `grow` calls `self.v.grow(n)`; `impl<A: Grow> Grow for Wrap<A>`'s `grow` calls `grow(n - 1)` on a `Box<Wrap<Wrap<A>>>`; `run()` calls `grow(3)` on a `Wrap<int>` | `dispatch.cove:19:10: … 'grow' …` (`Box`'s) | the same |
| `visitor` | trait `Visitor { void visit<U, W: Visitor>(U u, W w, int n); }`; `impl<X> Visitor for MyV<X>`'s `visit` calls `walk<U, W>(u, w, n)`; `walk<T, V: Visitor>` calls `v.visit<Pair<T, T>, V>(p, v, n - 1)`; `run()` calls `walk<int, MyV<int>>(1, v, 3)` | `visitor.cove:15:10: … 'visit' …` | the same |
| `hidden` | `Node<T>`; `g<T>`; `impl<T> Node<T>`'s `grow` calls `grow(n - 1)` on a `Node<T *>`, then `g<T **>(q)`; `impl Node<int *32>` has an empty `grow`; `e<T>` calls `grow(n)` on a `Node<T>`, then `e<T *>` | `hidden.cove:5:6: … 'g' …` | `hidden.cove:9:10`, `Node`'s `grow` |
| `branch_two` | `tests/errors/generic_endless_branch` | `branch_two.cove:6:6: … 'grow' …` | the same |
| `branch_three` | `tests/errors/generic_endless_branch_three` | `branch_three.cove:10:6: … 'grow' …` | the same |
| `branch_method` | `tests/errors/generic_endless_branch_method` | `branch_method.cove:11:10: … 'grow' …` | the same |
| `branch_trait` | `tests/errors/generic_endless_branch_trait` | `branch_trait.cove:20:10: … 'grow' …` | the same |

`…` stands for `error: instantiating` before the name and `does not end: its type arguments nest more than 32 levels deep (spec 8.5)` after it; `expected.txt` holds the whole lines, in the order `cove emit` prints them, which on the prototype was the modules' names in alphabetical order. Line and column are those of the generic's name in the module as the table describes it, laid out as the programs of Addendum: Test Programs; write the modules from there.

What each new case pins: `swap` and `deeper_31` are the swap flaw and its auditor's variant; `deeper_32` is a copy too deep that repeats itself; `transient` needs the written-types test, without which it names `x`; `period` is a recursion of period two that the chain shows only once; `alternate` needs a stretch that is not between neighbouring copies; `dispatch` and `visitor` need the copies test, as no written type decides their impls; `hidden` needs the copies test to fail at a hiding function.

### `tests/diagnostics/generic_endless_naming_fields` (the backend)

| Module | Program | `main.cove` declares | `expected.txt` line | Before |
|---|---|---|---|---|
| `grows` | `G<T> { T v; }`, `S<T> { G<T **> g; S<T *> *next; }` | `grows::S<int> s;` | `grows.cove:5:8: … 'S' …` | `grows.cove:1:8`, `G` |
| `swaps` | `G<T>`, `X<A, B> { G<B **> g; X<B, A> *swap; }`, `E<T> { X<T, char> x; E<T *> *next; }` | `swaps::E<int> e;` | `swaps.cove:10:8: … 'E' …` | `swaps.cove:1:8`, `G` |
| `param` | `G<T>`, `W<U> { U v; }`, `A<T> { G<T **> g; W<A<T *>> *w; }` | `param::A<int> a;` | `param.cove:9:8: … 'A' …` | `param.cove:1:8`, `G` |
| `period` | `G<T>`, `X<A, B> { G<B **> g; X<B, A *> *next; }` | `period::X<int *30, char> x;` | `period.cove:5:8: … 'X' …` | `period.cove:1:8`, `G` |
| `doubles` | `tests/errors/generic_endless_field`'s structs | `doubles::G<int> d;` | `doubles.cove:6:8: … 'G' …` | the same |
| `inner` | `G<T> { T v; G<T *> inner; }` | `inner::G<int> i;` | `inner.cove:1:8: … 'G' …` | the same |
| `branches` | `tests/errors/generic_endless_field_branch`'s structs and `f<T>`, with `int run() { return f<int>(1); }` | `main` returns `branches::run()` | `branches.cove:6:8: … 'G' …` | the same |

On the prototype the lines came in the order of the table: the variables in declaration order, then `run()`'s instance.

### Unchanged, covered by existing checks

Every `tests/errors` and `tests/diagnostics` row, among them all eleven `generic_endless*` rows and `diagnostics/generic_endless_roots`; `tests/std`, whose `cove check --tests --index` output is byte for byte the same (260,909 lines on the prototype). Each new row prints its errors in under 0.1 s and 100 MB (the prototype: 0.04-0.05 s, 91 MB).

---

## Verification

1. `make PROFILE=release` and `make lint`.
2. Targeted checks (tests/CLAUDE.md, Targeted checks): `make test ONLY='errors/* diagnostics/* run/* project/test_index project/test_query project/test_generics project/test_generic_impls project/test_generic_bounds project/test_builtin_impls std?debug std?--release'`. All pass.
3. Memory and time by hand, never without a cap: for each new row, `( ulimit -v 1048576; /usr/bin/time -f '%e s %M KB' build/release/cove emit main.cove >/dev/null )` in its directory, and the same with `check` and `check --index`. Each prints its errors in under 0.1 s and 100,000 KB.
4. Timing on std. Before the change, copy `build/release/cove` to `build/release/cove-before`; after it, to `build/release/cove-after`. In `tests/std`, under `flock -x /tmp/claude-1000/s/378497031865/scratchpad/bench.lock` and with `taskset -c 7`, run each of `cove check --tests`, `cove check --tests --index` and `cove test --filter a_set_holds_each_key_once` 15 times per binary, alternating; take builds under `flock -s` on the same lock. Each new median, wall and user time, is no more than 2% above the old; on a machine other sessions load, compare user times and run again. Also `diff` the two binaries' `cove check --tests --index` output: no difference.
5. Size, with `BASE=31be9d6f`: `git diff $BASE -- src | grep '^+' | grep -v '^+++' | grep -cvE '^\+\s*(//|/\*|\*|$)'` prints at most 130; that minus `git diff $BASE -- src | grep '^-' | grep -v '^---' | grep -cvE '^-\s*(//|/\*|\*|$)'` is at most 110; `git diff $BASE -- src | grep '^+' | grep -vc '^+++'` prints at most 200, and that minus `git diff $BASE -- src | grep '^-' | grep -vc '^---'` is at most 175.
6. `make test` once at the end. The change is under `src/`, so `make test-checked` runs once on the stack's tip (CLAUDE.md).

---

## Documentation Impact

No tour, rationale, `docs/from-c.md`, README, std guide or API page covers which generic the error names.

- `docs/spec/8-generics.md`, 8.5, the **Termination** bullet (line 265): after "past that, the build stops with an error at the generic." add: "The error names the generic that recurs without end. On the chain of copies and instances that led to the one too deep, a generic recurs without end from one of its copies to a later one when the uses and members between them, made again from the later copy, make new copies of it until one passes the limit, and, where the types they write decide those copies, nest one of its type parameters ever deeper. Of these generics, the one whose later copy is nearest the copy too deep is named; with none, the generic of the copy too deep. So with `e<T>` calling `x<T, char>` and `e<T *>`, and `x<A, B>` calling `g<B **>` and `x<B, A>`, the error names `e`: `x` only swaps its arguments."
- `ARCHITECTURE.md`, stage 4 (line 8): replace "at the generic that recurs on the chain to it, the nearest the chain holds twice, else that copy's own," with "at the generic `endless_generic_of` names, given the chain of copies to it (`CopyChain`, each copy with the use that made it, which the shared function makes again through `copied_by`),".
- `ARCHITECTURE.md`, stage 5 (line 9): replace "and `register_instance` an instance that nests so, or reaches through its fields, depth-first, one that does (`endless_generic`, remembered per type in `_endless`), before it spells any name, reporting it (spec 8.5)." with "and `register_instance` an instance that nests so, or reaches through its fields, depth-first, one that does (`endless_generic` over `followed_types`, remembered per type in `_endless`, where a type that leads to one too deep is walked again for its path, `_endless_path`), before it spells any name, reporting it at the generic `endless_generic_of` names for that path (`endless_named`). `endless_generic_of` (`src/sema/types.cpp`) holds spec 8.5's naming rule for both walks: a generic recurs through a stretch of the chain when repeating its steps from the later copy makes a new copy too deep before one already made, and, where repeating them from its own type parameters goes through, a parameter ends up inside itself within as many repetitions as it has parameters; the nearest such generic is named, else the copy too deep's own (spec 8.5)."
- `.agents/ssot/generics.md`, Known gaps, the third bullet (line 57): remove its last two sentences, from "`Instances::endless_generic` reports the generic of the first instance it finds too deep" to the end.
- `.agents/ssot/generics.md`, Plan choices, the paragraph of plan `instance-depth-through-fields` (line 39): replace "; the depth error is reported at the generic of the first instance found too deep." with "; the depth error is reported at the generic plan `endless-generic-naming`'s rule names."
- `.agents/ssot/generics.md`, Plan choices, the paragraph of plan `branching-copies-depth` (line 41): after "is reported at `f` whatever the order of its calls" add " (the rule that picks it is plan `endless-generic-naming`'s since 2026-12-24)".
- `.agents/ssot/generics.md`, Plan choices, after that paragraph, add: "Plan choices from plan `endless-generic-naming`, not the user's and open to change (2026-12-24), closing the two gaps the user left for it (both walks name the generic that recurs without end, decided in one place): `endless_generic_of` (`src/sema/types.cpp`) names, for the chain of copies or instances that led to the one too deep, the generic whose later copy is nearest that one among those that recur through a stretch of the chain from one of their copies to a later one, else the generic of the copy too deep; a generic recurs through a stretch when both tests hold: repeating the stretch's steps from its later copy (`copied_by` in the checker, `Instances::followed_types` in the backend) never fails and makes a copy too deep before one already made, the stretch's two copies counted, and, where repeating them from its own type parameters goes through, some parameter is strictly inside what n repetitions make of it, n its count of type parameters, qualifiers aside; where no written type decides a step's copy, a bound's call whose impl the argument picks or a hiding function, only the first test applies, so spec 8.5's limit decides there; `Instances::fits`, which has no chain, still names the generic of the copy it refuses; the backend walks a type that leads to an instance too deep again rather than answering from `_endless`, so the path is the asking instance's."

---

## Potential Challenges

- **`copied_by` with type parameters put in.** It runs `copied_function`, `trait_function` and `impl_arguments` on types that hold `G`'s parameters, as checking a generic body does; where no impl is found it returns none, which is the written-types test not applying. If one of them reports an error or fails an assertion for such a type, stop and report: do not special-case the type.
- **`instance_tag` with type parameters in the backend.** The written-types test creates instances such as `S<T>` and `S<T *>` in the backend's `TypeTable`; only `register_instance` registers an instance for printing, so they are never spelled. Step 2 of Verification shows it.
- **`known` goes stale.** `_endless` may rehash during the recursion; `endless_generic` writes `known->second` only before it recurses, and the final store goes through `_endless[type]`, as today.
- **`holds` on a type that doubles.** It visits every path of a type, so a written `Pair<T, T>` repeated `m` times has `2^m` paths; `m` is at most the generic's parameter count, and the copies test uses `nests_too_deep`, which reads `nesting`.
- **Lambda return types.** Both `step` lambdas return `std::optional<std::vector<const SemType *>>` explicitly, as `std::nullopt` and `std::optional(made->args)` differ in type.

---

## Critical Files

- `src/sema/check_copies.cpp` lines 99-215 (`check_copy_needs`, `check_copies_of`, `endless_copy`) and 217-250 (`copied_by`): the walk and its resolution.
- `src/sema/check_internal.h` lines 300-340 (`CopyUse`, `CopySet`, `CopyFacts`) and 716-725.
- `src/backend/instances.cpp` lines 120-185 (`fits`, `endless_generic`, `register_instance`), and `src/backend/instances.h` lines 226-253.
- `src/sema/types.cpp` lines 1070-1092 (`nests_too_deep`, `endless_instantiation`, `type_parts`, `holds_param`): the precedent for one definition shared by both walks; `src/sema/check.h` line 31 (`EnumTypeAnswers`), the `std::function` alias precedent.
- `src/sema/types.cpp` lines 1584-1593 (`bind_function_type_args`) and `src/sema/impls.cpp` lines 395-405 (`copied_function`).
- `plans/implemented/branching-copies-depth.md` (Implementation Notes) and `plans/implemented/instance-depth-through-fields.md`.
- `tests/diagnostics/generic_endless_roots/` (a row with modules) and `tests/run.sh` lines 596-620 (`check_diagnostic`).

---

## Non-Goals

- **`Instances::fits`.** It refuses a function copy the checker's walk did not make, and names that copy's generic.[^fits]
- **An endless generic off the chain.** When nothing on the chain recurs, as in `hidden`, the copy too deep is named, as its arguments do pass the limit; a generic that recurs elsewhere is reported once that copy is fixed. Finding it would mean walking on past the first copy too deep, which branching-copies-depth stopped doing.
- **Deciding a stretch whose copies the written types do not decide without the limit.** In general that is running the program's trait dispatch for ever.[^limit-decides]
- **The gaps `instance-depth-through-fields` left**: a type whose spelling doubles, and an instance named only in a member's expression (user decisions, 2026-12-24).

---

## Addendum: Test Programs

Each module of `tests/diagnostics/generic_endless_naming` is the named program without its `main`, followed by `void run()` holding the root. Line numbers in Expected Behaviour assume exactly these layouts.

`swap.cove`:

```cove
void g<T>(T x) {
}

void x<A, B>(A a, B b, int n) {
    if (n > 0) {
        B *p = &b;
        g<B **>(&p);
        x<B, A>(b, a, n - 1);
    }
}

void e<T>(T v, int n) {
    if (n > 0) {
        x<T, char>(v, 'c', n);
        e<T *>(&v, n - 1);
    }
}

void run() {
    e<int>(1, 3);
}
```

`deeper_31.cove`:

```cove
void g<T>(T x) {
}

void x<A, B>(A a, B b, int n) {
    if (n > 0) {
        B *p = &b;
        x<B *, B>(p, b, n - 1);
        B **q = &p;
        g<B **>(q);
    }
}

void e<T>(T v, int n) {
    if (n > 0) {
        x<char, T>('c', v, n);
        e<T *>(&v, n - 1);
    }
}

void run() {
    e<int>(1, 3);
}
```

`deeper_32.cove`:

```cove
void x<A, B>(A a, B b, int n) {
    if (n > 0) {
        B *p = &b;
        x<B *, B>(p, b, n - 1);
    }
}

void e<T>(T v, int n) {
    if (n > 0) {
        T *p = &v;
        x<char, T *>('c', p, n);
        e<T *>(p, n - 1);
    }
}

void run() {
    e<int>(1, 3);
}
```

`transient.cove`:

```cove
void g<T>(T x) {
}

void x<A, B, C>(A a, B b, C c, int n) {
    if (n > 0) {
        B *pb = &b;
        C *pc = &c;
        x<B *, C *, char>(pb, pc, 'c', n - 1);
        C **q = &pc;
        g<C **>(q);
    }
}

void e<T>(T v, int n) {
    if (n > 0) {
        x<char, char, T>('a', 'b', v, n);
        e<T *>(&v, n - 1);
    }
}

void run() {
    e<int>(1, 3);
}
```

`period.cove` (`v`'s type and the type argument each have 30 asterisks):

```cove
void h<T>(T x) {
}

void x<A, B>(A a, B b, int n) {
    if (n > 0) {
        B **q = nullptr;
        h<B **>(q);
        A *p = &a;
        x<B, A *>(b, p, n - 1);
    }
}

void run() {
    int ****************************** v = nullptr;
    x<int ******************************, char>(v, 'c', 3);
}
```

`alternate.cove`:

```cove
void x<A, B>(A a, B b, int n) {
    if (n > 0) {
        B *p = &b;
        x<B *, char>(p, 'c', n - 1);
        x<char, A>('c', a, n - 1);
    }
}

void run() {
    x<int, int>(1, 2, 3);
}
```

`dispatch.cove`:

```cove
trait Grow {
    void grow(int n);
}

struct Box<T> {
    T v;
}

struct Wrap<A> {
    A a;
}

impl Grow for int {
    void grow(int n) {
    }
}

impl<T: Grow> Grow for Box<T> {
    void grow(int n) {
        self.v.grow(n);
    }
}

impl<A: Grow> Grow for Wrap<A> {
    void grow(int n) {
        if (n > 0) {
            Box<Wrap<Wrap<A>>> b = { { { *self } } };
            b.grow(n - 1);
        }
    }
}

void run() {
    Wrap<int> w = { 1 };
    w.grow(3);
}
```

`visitor.cove`:

```cove
trait Visitor {
    void visit<U, W: Visitor>(U u, W w, int n);
}

struct MyV<X> {
    X x;
}

struct Pair<A, B> {
    A a;
    B b;
}

impl<X> Visitor for MyV<X> {
    void visit<U, W: Visitor>(U u, W w, int n) {
        walk<U, W>(u, w, n);
    }
}

void walk<T, V: Visitor>(T t, V v, int n) {
    if (n > 0) {
        Pair<T, T> p = { t, t };
        v.visit<Pair<T, T>, V>(p, v, n - 1);
    }
}

void run() {
    MyV<int> v = { 1 };
    walk<int, MyV<int>>(1, v, 3);
}
```

`hidden.cove` (the impl on one instance names `int` with 32 asterisks):

```cove
struct Node<T> {
    T v;
}

void g<T>(T x) {
}

impl<T> Node<T> {
    void grow(int n) {
        if (n > 0) {
            Node<T *> next = { nullptr };
            next.grow(n - 1);
            T **q = nullptr;
            g<T **>(q);
        }
    }
}

impl Node<int ********************************> {
    void grow(int n) {
    }
}

void e<T>(T v, int n) {
    if (n > 0) {
        Node<T> node = { v };
        node.grow(n);
        e<T *>(&v, n - 1);
    }
}

void run() {
    e<int>(1, 3);
}
```

`branch_two.cove`, `branch_three.cove`, `branch_method.cove` and `branch_trait.cove`: the `main.cove` of `tests/errors/generic_endless_branch`, `_branch_three`, `_branch_method` and `_branch_trait`, with `main` replaced by a `void run()` holding its body without the `return 0;`.

`main.cove`:

```cove
import alternate;
import branch_method;
import branch_three;
import branch_trait;
import branch_two;
import deeper_31;
import deeper_32;
import dispatch;
import hidden;
import period;
import swap;
import transient;
import visitor;

int main() {
    swap::run();
    deeper_31::run();
    deeper_32::run();
    transient::run();
    period::run();
    alternate::run();
    dispatch::run();
    visitor::run();
    hidden::run();
    branch_two::run();
    branch_three::run();
    branch_method::run();
    branch_trait::run();
    return 0;
}
```

The modules of `tests/diagnostics/generic_endless_naming_fields` hold only the structs Expected Behaviour lists, each struct written as in the `grows` module below, one member per line, with `branches.cove` adding `f<T>` and `run()`:

```cove
struct G<T> {
    T v;
}

struct S<T> {
    G<T **> g;
    S<T *> *next;
}
```

Its `main.cove` imports `branches`, `doubles`, `grows`, `inner`, `param`, `period` and `swaps`, declares the six variables of the table in its order at file scope, and has `int main() { return branches::run(); }` laid out on three lines.

---

## Addendum: Measurements

Planning machine, release builds of `31be9d6f` (before) and of the prototype (after), each run of an invalid program under `ulimit -v 1048576`.

| Program | Before | After |
|---|---|---|
| the checker row's 13 roots, `cove emit` | 0.04 s, 92 MB | 0.05 s, 91 MB |
| the fields row's 7 instances, `cove emit` | 0.04 s, 91 MB | 0.04 s, 88 MB |
| the prototype without the written-types test | | `transient` named `x`; every other line the same |

`tests/std`, medians of 15 runs per binary, alternating, under the bench lock on core 7. Other sessions loaded the machine during both runs (load average 9-16), so wall times are noisy; user times are the steadier measure:

| Command | Before: wall, user | After: wall, user |
|---|---|---|
| `cove check --tests` | 2.08 s, 1.54 s | 2.05 s, 1.54 s |
| `cove check --tests --index` | 3.09 s, 2.75 s | 3.18 s, 2.62 s |
| the same, 21 more runs each | 4.10 s, 3.46 s | 4.13 s, 3.41 s |
| `cove test --filter a_set_holds_each_key_once` | 1.63 s, 1.12 s | 1.59 s, 1.08 s |

The index output was identical (260,909 lines). The targeted checks of Verification step 2, without `project/test_query`, `project/test_builtin_impls` and `std?debug`, passed on the prototype: 544 checks, 740 std tests in the `--release` run.

---

## Notes

[^budget]: Code lines added by the prototype, per file: `types.cpp` 54 (the rule), `types.h` 7, `instances.cpp` 44 with 8 removed (`followed_types` 8, `endless_generic` reworked, `endless_named` 22), `instances.h` 4, `check_copies.cpp` 16 with 9 removed, `check_internal.h` 2. The budget leaves about 3 lines of room. Two cheaper designs were measured and rejected: the copies test alone (about 15 lines fewer) names `x` in `transient`, and the written-types test alone (about 10 fewer) names `Node`'s `grow` in `hidden` and cannot decide `visitor`.

[^fits]: The backend makes function copies from a queue (`Instances::_functions`), not by a walk, so a copy has no chain to name a recurring generic from. `fits` refuses only a copy the checker's walk did not make; the walk resolves each use with `copied_by`, which mirrors `copy_name`, and since the checker's errors stop the build before the backend, no program known reaches `fits`' error. Giving queued copies their ancestry would cost more code for a path no test can reach. The report asks the user to accept this.

[^one-rule]: Each walk supplies only how to make one step again; the tests, the order of stretches and the fallback live in `endless_generic_of`. So a change to the rule changes both walks at once, and neither can drift.

[^static-exact]: For steps the written types decide, repeating a stretch from `G`'s parameters gives a map from each parameter to a type over the parameters. Repeating it for ever nests some argument ever deeper exactly when some cycle of "parameter P's image holds parameter Q" passes a step where Q is strictly inside, not the whole image. Such a cycle has at most `n` parameters, so some parameter on it is strictly inside its own image after at most `n` repetitions; and a parameter strictly inside its own image means such a cycle. With only plain renamings on every cycle, the map settles into a cycle of permutations, which ends. `x<A, B>` calling `x<B, A *>` needs two repetitions: `(B, A *)`, then `(A *, B *)`.

[^limit-decides]: Trait dispatch picks an impl by the argument's type, and impls can build larger types and dispatch again, so whether such a recursion goes on for ever is a question about an arbitrary program, which no finite test answers in general. Spec 8.5 already settles termination by the limit; where the written types cannot decide, the copies test applies that limit to the generic's own repetition. The report asks the user to accept this.

[^both]: The written-types test reads the step's function from `copied_by` with type parameters put in, which sees no hiding function, as none applies to a type parameter. A hiding function applies to one instance, which the real repetition may meet before the limit, as in `hidden`; the copies test meets it there and fails the step.

[^from-later]: Starting from the earlier copy would count the later copy itself, `x<int *33, int *32>`, which is new and too deep, and name `x`. From the later copy, the first repetition makes `x<int *33, int *32>` again, which is already made, so `x` is not named.

[^ends]: A copy too deep ends the loop, and copies within the limit, made of the finitely many types a program names, are finitely many, so a repetition that neither fails nor goes too deep repeats a copy. This is the bound that ends the walk itself.

[^rewalk]: Answering from a remembered name would give a later instance the name chosen for the first instance's path, which may differ. So only types found to end are remembered (`Instances::_ends`), and only by a walk from an instance that found none too deep, as such a walk followed all its types lead to; within one walk a type met again ends there (`_endless_walked`), as the walk follows what it leads to once. Any other type is walked again, skipping the types already found to end; a walk that found an instance too deep remembers nothing, so a later instance's walk follows the side branches that end again too, a cost only programs with spec 8.5's error pay. (Corrected 2026-12-24 after the final audit; see Implementation Notes.)

---

## Implementation Notes

**Start point and line references.** The branch starts at `26255d53`, the tip of `feature/cut-off-fails-open-questions`, chained on `feature/branching-copies-depth`. The cut-off branch changed `src/sema/impls.{h,cpp}`, `check_infer.cpp` and `check_internal.h` (one comment line), none of the code this plan replaces, so every snippet applied as written; only line numbers moved. Sizes are measured against `26255d53`.

**Size.** Against `26255d53`, `src/` gains 156 code lines and loses 28, a net of +128; with comments and blank lines it gains 251 and loses 43, a net of +208. The first implementation stayed within the plan's code budget (128 and +106) and passed the 200 added lines by 3 comment lines; the final audit's fixes take it past the code budget of 130 added lines, to about the 25 more code lines the user allowed for them (2026-12-24: at most about 155 added and +135 net code lines, comments as needed): one added line past 155, the net 7 under +135.

**Lambda return types.** Potential Challenges asked for an explicit return type on both `step` lambdas. Each has a single `return` whose conditional joins `std::optional(…)` and `std::nullopt`, and the conditional's type is the `std::optional`, so the deduced type is the one `RepeatStep` returns; the trailing return types were left out, which also keeps the checker's lambda on one line.

**Doc comment wording.** `_endless`'s doc comment says what step 3 gives in one line: "endless_generic's answer per type: null if its instances end or it is being walked, else it is walked again." `endless_copy`'s says "given the chain to it: `chain`, the root's copy first, each with the use that made it" where step 2 has "given the copies on the chain to it: `chain`, the root's first, …", so that it fits four lines.

**Audit round 1: a module that pins walking a type again.** The round found nothing wrong in the code but that no check pinned the backend's walking again of a type known to lead to an instance too deep (`Instances::endless_generic`): every fields-row module declared one root, so answering from `_endless` passed every check. The invariant: a type whose `_endless` entry is non-null is walked again, so each instance that reaches it is named by its own path; only `endless_generic` reads `_endless`, and no code changed. The fields row gains an eighth module, `shared` (the `swaps` structs), whose `main.cove` declares `shared::X<int *31, char> first;` before `shared::E<int> later;`: `first` is reported at `G`, as nothing on its chain recurs, and `later`, which reaches `first`'s type, at `E`. With the cache answered instead, the `E` line goes missing (checked by building that variant).

**Measurements of the first implementation** (release builds of `26255d53` and of the branch as audit rounds 1 and 2 saw it; the final figures are under the final audit round below). `tests/std`, medians of 15 alternating runs per binary under the bench lock on core 7, wall and user time, the machine loaded by other sessions (load average 13 at the start): `cove check --tests` 1.92 s, 1.42 s before and 1.92 s, 1.44 s after; `cove check --tests --index` 3.08 s, 2.51 s before and 3.11 s, 2.59 s after, and 21 more runs each, under heavier load, 4.41 s, 3.66 s before and 4.37 s, 3.65 s after; `cove test --filter a_set_holds_each_key_once` 2.01 s, 1.48 s both. The index output is byte for byte the same (260,909 lines). Under `ulimit -v 1048576`, `cove emit` of the checker row prints its 13 errors in 0.05-0.06 s and 91 MB, and of the fields row its 9 errors in 0.04 s and 91 MB, as do `cove check` and `cove check --index`.

**Final audit round (round 3) and the user's decision.** The final round found three things, all present since round 1: naming took time cubic in the chain on a program that fails spec 8.5, as every pair of copies of a generic replayed its stretch to the step that failed (the rot programs of 16 parameters ran past 300 s); the backend's name depended on unrelated declarations, as walking a known type again set its entry to null and a path that cycled back to it stored null for a type that leads too deep; and the new `holds` copied the one of `check_infer.cpp`. The user decided (2026-12-24) to fix all three on this branch, with up to about 25 more code lines past the budget, and a fourth audit round and more until clean, up to two beyond the third. What changed, each a deviation from Internal Structure:

- **The rule's search** (`endless_generic_of`, `src/sema/types.cpp`). The invariant: the generic named is decided by the stretches the chain shows, now only those that end at a generic's last copy on the chain, and each test reads the chain's own steps. Each generic is tried once, from its last copy back to its first (`first`, `tried`), and its stretches from each earlier copy of it to the last are tried nearest first; the generic whose last copy is nearest the end and that recurs is named. Every row of Expected Behaviour and every `tests/errors` row named a stretch ending at the generic's last copy before this change (checked by printing the stretch each named), and the auditors' probes name what they named, so no known program's answer changed; the spec, ARCHITECTURE.md and the ssot say "its last copy" where they said "a later copy". Trying every `to` is what made the search cubic, since a stretch's replay from a copy far from the end runs to the end.
- **The written-types test.** In place of replaying the stretch from the generic's own parameters up to `n` times, each step is made once from its generic's own parameters (`step(from, own_params(...))`), and the written types of a stretch are composed back over the chain by substitution (`TypeTable::substitute` with `bind_function_type_args`), one step per position per generic tried. The test reads the composed image: a parameter whose image is not a parameter and from which the images lead back to it (`nests_ever_deeper`, a closure of "holds" over the parameters), which is footnote `[^static-exact]`'s condition, with no bound on repetitions to choose. A step that fails from parameters leaves the copies test alone to decide, as before.
- **The copies test** (`repeats_too_deep`) is the old one, with `repeat` folded into it; it now runs only from each generic's last copy.
- **The backend's answers** (`Instances::endless_generic`). The invariant: an answer is remembered only when no walk still in progress can change it. `_endless` became `_ends`, the set of types found to end; non-null answers were never read, since a type not known to end is walked anyway. A walk from an instance meets each type once (`_endless_walked`); met again, it ends there, as the walk follows what it leads to. Only a walk that found no instance too deep adds what it met to `_ends`, as it followed all its types lead to. `ur3_1` now prints only its `G` line, as before the branch; the fields row gains a ninth module, `cut`, with `ur3_1`'s structs and three declarations, which fails with the round-1 build (it adds the `W` line).
- **`holds`** moved from `check_infer.cpp` beside `holds_param` (`src/sema/types.{h,cpp}`); both files call it.
- **A timed row.** `tests/project/test_generics.sh` ends with the rot program of 16 parameters under `timeout 20`, as the grid's rows are; the round-1 build times out there.

Figures for the final build (release, under `ulimit -v 1048576`): the rot programs at 4, 8, 12 and 16 parameters, `cove emit`, take 0.04, 0.05, 0.06 and 0.10 s, against 0.04 s each for the start point's build (the round-1 build: 2.4 s at 4, 40 s at 8, past 120 s at 16), at 91 MB; the checker row 0.04 s and the fields row 0.04 s, as before. `tests/std`, medians of 15 alternating runs per binary on core 7, wall and user time, before and after: `cove check --tests` 2.10 s, 1.60 s and 2.11 s, 1.59 s; `cove check --tests --index` 3.81 s, 3.17 s and 3.88 s, 3.17 s; `cove test --filter a_set_holds_each_key_once` 2.18 s, 1.58 s and 2.13 s, 1.53 s. The index output is byte for byte the start point's.

**Audit round 4.** It closed the backend's dependence on unrelated declarations and the duplicate `holds`, and found the docs still naming `_endless` and the old rule (ARCHITECTURE.md stage 5, two ssot paragraphs, `endless_generic_of`'s doc comment), now reworded. It ruled the cubic time PARTIAL: the search no longer tries every stretch, and the rot programs take 0.04-0.10 s, but the copies test still makes a stretch's steps again once for each earlier copy of the generic, from its last copy, so where every such replay fails late the cost is quadratic in the chain. Its reproducer, the rot shape whose `grow` first calls `h<P0>()`, which nests 16 levels more, so the chain leaves `Node` at about 17 rotations per parameter while the hiding impl sits at 31, takes, under `cove check`, 0.87 s at 16 parameters, 2.9 s at 32 and 19.6 s at 48, against 0.04-0.06 s for the start point's build (my measurements, `r4/v_16_16_510.cove`, `v_32_16_992.cove`, `v_48_16_1488.cove` in the auditors' scratch directory). The fix the round names, remembering each step's answer by what decides it, is made in the checker's `step`: each use is resolved once for its generic and arguments (`resolved`, keyed by the use and the pair `CopySet` holds), so the replays of a generic's stretches, which make the same steps again, cost a lookup each. The invariant: `copied_by` answers by the use and the substitution alone, and the substitution is the generic's binding of the arguments, so a remembered answer is the one asking again would give. No design without the replays fits: the replays from the different copies of a generic start at different steps and share nothing but those steps, which the memo makes once each. The backend has none: its steps follow a type part or field by index and fail only where an argument's shape differs from the one the walk met, which, with no struct specialisation, shows within a stretch's first pass, so its replays do not fail late (no program was found that does). The reproducer now takes 0.07, 0.22 and 0.58 s at 16, 32 and 48 parameters (the start point: 0.04-0.06 s), and the auditor's cycle of 80 functions 0.23 s (0.40 s at round 4, 0.04 s at the start point); the remaining cost is lookups, quadratic in the chain only for such programs. To fit the allowance, `first` became a `std::ranges::find` and the code lines are 156 added and 28 removed (net +128). The claims of linear time were corrected: the ssot now says the copies test can be quadratic, and the timed row's comment no longer says linear. `[^rewalk]` now also says that a walk that found an instance too deep remembers nothing, so a later instance's walk follows the side branches that end again.

**Audit round 5.** It closed the stale docs and found the memo exact, as `copied_by` reads only the use, the substitution and tables fixed after collection; nothing blocking. Of its advisories: the reasons above for adopting the memo and for the backend needing none are now worded as it asked; the step's `copy`, which hid the copy too deep, is now `made`; and a second timed row in `tests/project/test_generics.sh` pins the memo with the reproducer at 48 parameters under `timeout 10`, which a build that resolves every step anew runs past (0.73 s now, 0.07 s at the start point, 19.6 s at round 4). The code lines stay 156 added and 28 removed (net +128), one past the "about 155" the user allowed and inside the net.
