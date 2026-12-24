# Finished Trait Answers — Implementation Plan

## Overview

Two hangs share one root: Cove walks a type, or a tree of questions about types, as a tree, where the thing walked is a graph that shares its parts. This plan makes each such walk linear.

1. **Trait questions.** "Does type X implement trait Tr, and with which arguments?" is answered afresh every time it is asked (`implemented_arguments` and `impl_applies` in [src/sema/impls.cpp:495](src/sema/impls.cpp#L495) and [:604](src/sema/impls.cpp#L604)). An impl whose bounds ask two such questions per link of a chain of decided types takes time doubling per link: the 5-bit counter of `.agents/ssot/generic-impls.md` line 34 runs for minutes. The impl table now remembers each finished answer that no cut-off touched (user decision, 2026-12-23), and uses it only where asking again would not be cut off either, so a remembered answer is always the answer a fresh one would give.
2. **Doubling types.** `grow<T>` calling `grow<Pair<T, T>>` builds a type 32 levels deep whose spelling has 2^32 parts. Four walks spelled or walked it in full before spec 8.5's error could be reported: each instance's name, spelled when the instance is made ([src/sema/types.cpp:684](src/sema/types.cpp#L684)), the 12–13 GB; `type_nesting` ([src/sema/types.cpp:1052](src/sema/types.cpp#L1052)); `own_symbol`, which mangles any type to look up its impls ([src/sema/impls.cpp:52](src/sema/impls.cpp#L52)); and the backend, which finds the error only while it prints copies, after spelling each copy's C name. The plan keeps a type's nesting on the interned `SemType`, spells an instance's name only when a message asks, lets `own_symbol` skip types deeper than any impl names, and has the checker's walk of copies report spec 8.5's error before the backend runs.

No diagnostic of an existing test changes. It touches `src/sema/impls.{h,cpp}`, `src/sema/types.{h,cpp}`, `src/sema/check_copies.cpp`, `src/sema/check_type.cpp`, `src/sema/collect_impls.cpp`, `src/backend/instances.cpp`, and about 20 other lines of `src/` that read a tag's name.

**Budget (hard), in `src/`: at most 150 added code lines and a net of at most +85; at most 230 added lines and a net of at most +135 with comments and blank lines. Nothing in `lib/`. A changed line counts as one added and one removed, as the Verification formulas measure.** About 131 added and 59 removed code lines are planned (a net of +72), 28 of each being the mechanical rename of a tag's name.[^budget] If the implementation passes a limit, stop and report. Do not trim by adding special cases.

---

## Architecture Decisions

### Rules this plan changes

1. **"Each trait question is answered afresh."** Every such question goes through two functions: `implemented_arguments` (the trait arguments a type implements a trait with) and `impl_applies` (the bounds of an impl hold for a type). `satisfies` ([src/sema/impls.cpp:532](src/sema/impls.cpp#L532)) and `applying_entry` ([:481](src/sema/impls.cpp#L481)) answer through them. Their callers, 7 of `implemented_arguments` (`check_type.cpp:302`, `check_infer.cpp:212`, `:306`, `:409`, `check_expr.cpp:2106`, `impls.cpp` `satisfies`), 6 of `impl_applies` (`impls.cpp` `applying_entry`, `satisfies`, `check_impl.cpp:333`, `index.cpp:702`, `:1141`, `:1274`) and 4 of `satisfies` (`check_type.cpp:297`, `check_impl.cpp:650`, `:866`, `impls.cpp` `impl_applies`), keep their code: the two functions remember inside, through one helper, `remembered`.
2. **"`ImplTable::cut_off` is left as it was by anything but a cut-off and `decided_arguments`"** ([src/sema/impls.h:152](src/sema/impls.h#L152)). It becomes: the two remembered questions, answered no, leave their reason in it (empty for none); answered yes, they leave it as it was. Its readers, `check_bounds` ([src/sema/check_type.cpp:294](src/sema/check_type.cpp#L294)), `decide_by_bound` ([src/sema/check_infer.cpp:208](src/sema/check_infer.cpp#L208)) and `report_undecided_parameter` ([src/sema/check_impl.cpp:233](src/sema/check_impl.cpp#L233)), need no change.[^reason-readers]
3. **"A type's nesting is found by walking it"** (`type_nesting`). It becomes a field of the interned type, `SemType::nesting`. `nests_too_deep` keeps its 3 callers (`instances.cpp:124`, `check_copies.cpp:116`, `check_infer.cpp:228`) and reads the field.
4. **"An instance's name is spelled when the instance is made"** (`TagInfo::name`, [src/sema/types.h:97](src/sema/types.h#L97)). It becomes `TagInfo::name()`, which spells an instance's name on first use. The field is renamed `own_name`, so the compiler lists every reader: 28 lines in 12 files.[^name-readers]
5. **"Spec 8.5's error for a copy is the backend's"** (the comment at [src/sema/check_copies.cpp:113](src/sema/check_copies.cpp#L113)). The checker's walk of copies now reports a copy too deep; the backend keeps its check for instances and for any copy the walk does not reach. Both build the message with one function, `endless_instantiation`.
6. **"`own_symbol` mangles every type it is asked about."** It now answers none, without mangling, for a type nesting deeper than any type an impl names (`ImplTable::type_symbols_nesting`).

### Where answers live

The impl table keeps them, beside the questions in progress (`answering`) and the cut-off's reason, in a pointer-keyed map: `ImplTable::answers`, keyed by `(type, trait, impl)`: `(type, &trait, nullptr)` for `implemented_arguments`, `(type, nullptr, &impl)` for `impl_applies`. Semantic types are interned by structure (`TypeTable::make`), so the pointer is the type, as `Checker::_views` already relies on ([src/sema/check_internal.h:822](src/sema/check_internal.h#L822), read by `view_in` at [src/sema/check_type.cpp:568](src/sema/check_type.cpp#L568)), the precedent this plan follows.[^precedent] `satisfies` and `applying_entry` need no entry of their own: everything they compute beyond a remembered question is constant time.

### Which answers are kept, and where one is used

- **Kept:** an answer during whose computation no question was cut off. `start_answering` counts its cut-offs, a question met again and the 257th question at once, in `ImplTable::cut_offs`; `remembered` compares the count before and after computing. The depth cut-off of `decide_by_bound`, a decided type nesting past spec 8.5, does not count: it depends on the types alone, so its answer is the same wherever it is asked.[^depth-cut]
- **Used:** a kept answer, only where asking again would not be cut off: when no question is in progress, or when no cut-off has happened since the questions in progress began (`ImplTable::root_cut_offs`), and the questions it needs at once still fit under `MAX_OPEN_QUESTIONS` (`Answer::depth`). Otherwise the question is answered afresh.[^reuse-proof]

| Asked | In progress | Remembered answer | Result |
|---|---|---|---|
| `Next` of `Wrap<Bit1<…>>` a second time, by the twin impl | 40 questions, no cut-off since they began | yes, needing 30 at once | the remembered yes |
| the same | 240 questions, no cut-off | yes, needing 30 at once | asked afresh: 270 would pass 256, so the cut-off answers no, as without remembering |
| `Elem` of `Bag` | 12 questions, after a question met again among them | no, needing 1 | asked afresh |
| `Elem` of `Bag`, from `check_bounds` | none | no | the remembered no and its reason |

The third row's rule keeps answers from depending on the order in which the program asks them.[^order]

### The reason a remembered answer leaves

`remembered` clears `cut_off` before computing, stores what the computation leaves as the answer's reason, and puts back the caller's `cut_off`. A no then sets `cut_off` to its reason, empty for none, both when computed and when remembered; a yes leaves `cut_off` as the caller had it, discarding whatever a question asked on the way left.[^reason-readers]

### The impls an answer rests on

`impl_applies` collects the impls its answer rests on into a set of its own every time it computes, stores them in the answer (`Answer::rests_on`), and adds them to its caller's `used` whenever one is given, remembered or not. `Program::bound_impls` therefore gets the same impls whichever caller asked first.

### Answers asked while trait arguments are lowered are forgotten

`impl_arguments` is exact only once `Checker::lower_trait_arguments` has lowered every list of trait arguments ([src/sema/impls.h:205](src/sema/impls.h#L205)). `lower_trait_arguments` clears `ImplTable::answers` right after the lists are lowered, before the waiting bound checks run ([src/sema/check_type.cpp:230](src/sema/check_type.cpp#L230)), so no answer read from an unlowered list is kept.

### A type's nesting is a field of the interned type

`TypeTable::make` computes `nesting` once, when it interns a new type: one more than the deepest of its parts (`type_parts`) for a pointer, a function or an instance, else the deepest of its parts. Every `SemType` comes from `make`, and its parts are interned before it, so the field is exact for every type and costs one pass over the parts.[^field]

### An instance's name is spelled on first use

`TypeTable::instance_tag` no longer spells the instance's arguments; it leaves `own_name` empty. `TagInfo::name()` returns `own_name`, first spelling an instance's as `instance_tag` did: `struct Pair<int, long>`. Only messages, the index and the names file ask, and those name types a program writes or a message must show. The text is the same as before, so no output changes.[^lazy-text]

### `own_symbol` skips types deeper than any impl names

`type_symbol` ([src/sema/collect_impls.cpp:52](src/sema/collect_impls.cpp#L52)) records the deepest nesting of a type it makes a symbol for in `ImplTable::type_symbols_nesting`. `own_symbol` answers none for a type that nests deeper, before `mangled_type`: two types with one mangled form have one structure, so they nest equally, and no key can match.[^own-symbol]

### The checker reports a copy too deep

`check_copies_of` already walks every copy a concrete use makes, as the backend resolves them, and skipped one too deep. Its `reach` now reports spec 8.5's error at the generic for a copy of a generic function whose arguments nest too deep, with the backend's text. The error stops the build before the backend spells any copy. `Instances::fits` stays for instances, which the walk does not follow through fields, and for a copy the walk would not reach.[^backend-fits]

---

## Public API

All internal to the compiler.

```cpp
// src/sema/types.h
struct SemType {
    // … existing fields …
    uint32_t nesting = 0;  // levels of pointers, function types and instances (nests_too_deep), set by TypeTable::make
};

struct TagInfo {
    TagKind kind = TagKind::Struct;

    /**
     * How messages name it: `struct tm`, `div_t` if named by a typedef, an instance's `struct Pair<int, long>`, which
     * is spelled on first use, as its spelling may double with each level of nesting (spec 8.5).
     */
    const std::string &name() const;

    mutable std::string own_name;  // name()'s text: given when the tag is made, an instance's empty until name()
    // … existing fields, without `name` …
};

/** Spec 8.5's error for a generic whose copies or instances would nest too deep, at the generic. */
std::string endless_instantiation(const Symbol &generic);
```

```cpp
// src/sema/impls.h, in struct ImplTable
    /** The deepest nesting of a type type_symbols has a symbol for; own_symbol mangles no deeper type. */
    size_t type_symbols_nesting = 0;

    /** A question remembered: the type, then the trait (implemented_arguments) or the impl (impl_applies). */
    using Question = std::tuple<const SemType *, const Symbol *, const ImplInfo *>;

    /** A finished answer of implemented_arguments or impl_applies (remembered in impls.cpp). */
    struct Answer {
        bool yes = false;                         // it implements the trait; the impl applies
        std::vector<const SemType *> arguments;   // implemented_arguments': the trait's arguments, for a yes
        std::vector<const ImplInfo *> rests_on;   // impl_applies': the impls its answer rests on (`used`)
        std::string cut_off;                      // a no's reason, which it leaves in cut_off
        size_t depth = 0;                         // the most questions it had in progress at once, beyond the asker's
    };

    /** Each finished answer no cut-off touched, asked once every list of trait arguments was lowered (spec 8.6). */
    mutable std::map<Question, Answer> answers;

    mutable size_t cut_offs = 0;       // the questions start_answering has cut off so far
    mutable size_t root_cut_offs = 0;  // cut_offs when the questions in progress began
    mutable size_t highest = 0;        // the most questions in progress at once since the innermost computation began
```

`std::map` with a tuple key follows `answering` (a `std::set` of pairs); `impls.h` gains `#include <map>` and `#include <tuple>`.

---

## Internal Structure

`remembered`, in `impls.cpp` before `applying_entry`, the one place that keeps and reuses answers:

```cpp
/**
 * `compute`'s answer to `question`, kept when no cut-off touched it, and used again only where asking afresh would not
 * be cut off either: no cut-off since the questions in progress began, and room for the questions it needs at once.
 * A no leaves its reason in cut_off, a yes leaves cut_off as the caller had it (spec 8.6).
 */
template <typename Compute>
static ImplTable::Answer remembered(const ImplTable &table, const ImplTable::Question &question, Compute compute) {
    auto found = table.answers.find(question);
    size_t open = table.answering.size();
    size_t prior = table.highest;
    ImplTable::Answer answer;

    if (found != table.answers.end() && (open == 0 || table.cut_offs == table.root_cut_offs) &&
        open + found->second.depth <= MAX_OPEN_QUESTIONS) {
        answer = found->second;
    } else {
        size_t cut_offs = table.cut_offs;
        table.highest = open;
        std::string outer = std::exchange(table.cut_off, "");
        answer = compute();
        answer.depth = table.highest - open;
        answer.cut_off = std::exchange(table.cut_off, std::move(outer));

        if (table.cut_offs == cut_offs) {
            table.answers.emplace(question, answer);
        }
    }

    table.highest = std::max(prior, open + answer.depth);

    if (!answer.yes) {
        table.cut_off = answer.cut_off;
    }

    return answer;
}
```

`start_answering` ([src/sema/impls.cpp:461](src/sema/impls.cpp#L461)) adds `table.cut_offs++;` before each of its two `table.cut_off = …` lines, and on a successful insert:

```cpp
    if (table.answering.insert({type, &trait}).second) {
        table.root_cut_offs = table.answering.size() == 1 ? table.cut_offs : table.root_cut_offs;
        table.highest = std::max(table.highest, table.answering.size());

        return true;
    }
```

`implemented_arguments`: the part after the type-parameter case (from `const TraitFunctions *entry = applying_entry(…)` to the end) becomes one remembered computation:

```cpp
    ImplTable::Answer answer = remembered(table, {unqualified, &trait, nullptr}, [&] {
        ImplTable::Answer computed;
        const TraitFunctions *entry = applying_entry(table, types, unqualified, trait);

        if (entry == nullptr) {
            computed.yes = is_key_trait(trait);  // its own key (spec 8.8)
            computed.arguments = {unqualified};
        } else if (start_answering(table, unqualified, trait)) {
            std::optional<std::vector<const SemType *>> args = entry->arguments(table, types, unqualified);
            table.answering.erase({unqualified, &trait});
            computed.yes = args.has_value();
            computed.arguments = args.value_or(std::vector<const SemType *>{});
        }

        return computed;
    });

    return answer.yes ? std::optional(std::move(answer.arguments)) : std::nullopt;
```

`impl_applies`: today's body moves unchanged into `static bool bounds_hold(const ImplTable &table, TypeTable &types, const ImplInfo &impl, const SemType *type, std::unordered_set<const ImplInfo *> *used)`, declared before `impl_applies`'s first caller in the file or defined above it; `impl_applies` becomes:

```cpp
bool impl_applies(const ImplTable &table, TypeTable &types, const ImplInfo &impl, const SemType *type,
                  std::unordered_set<const ImplInfo *> *used) {
    ImplTable::Answer answer = remembered(table, {type, nullptr, &impl}, [&] {
        ImplTable::Answer computed;
        std::unordered_set<const ImplInfo *> rests_on;
        computed.yes = bounds_hold(table, types, impl, type, &rests_on);
        computed.rests_on.assign(rests_on.begin(), rests_on.end());

        return computed;
    });

    if (used != nullptr) {
        used->insert(answer.rests_on.begin(), answer.rests_on.end());
    }

    return answer.yes;
}
```

`TypeTable::make` ([src/sema/types.cpp:448](src/sema/types.cpp#L448)), inside `if (made == nullptr)` before `_types.push_back`:

```cpp
        uint32_t deepest = 0;

        for (const SemType *part : type_parts(&type)) {
            deepest = std::max(deepest, part->nesting);
        }

        bool adds_level = type.kind == SemKind::Pointer || type.kind == SemKind::Function ||
                          (type.kind == SemKind::Tag && !type.tag->type_args.empty());
        type.nesting = deepest + (adds_level ? 1 : 0);
```

`TagInfo::name()`, in `types.cpp` beside `instance_tag`. It must not call `describe_type` on its own tag, whose `tag_spelling` reads `name()`; it spells the arguments:

```cpp
const std::string &TagInfo::name() const {
    // Only an instance's is empty: spelled now, as messages ask, since it may double with each level (spec 8.5).
    if (own_name.empty()) {
        std::string described;

        for (const SemType *arg : type_args) {
            described += (described.empty() ? "" : ", ") + describe_type(arg);
        }

        own_name = "struct " + sym->name + "<" + described + ">";
    }

    return own_name;
}
```

`make_tag` always gives a name (`struct <anonymous>` for none), so `own_name` is empty only for an instance after `instance_tag` clears it.

---

## Ordered Implementation Steps

1. **Record the timing before any change.** In the worktree, `make PROFILE=release`, then in `tests/std`: `for i in $(seq 9); do /usr/bin/time -f %e ../../build/release/cove check --tests 2>&1 >/dev/null | tail -1; done | sort -n | sed -n 5p`, the median of nine. Note it (about 1.3 s on the planning machine). Keep a copy of this binary (`cp build/release/cove /tmp/cove-before`) for step 11.
2. **Nesting on the type.** `src/sema/types.h`: add `SemType::nesting` as in Public API. `src/sema/types.cpp`: compute it in `TypeTable::make` (Internal Structure); delete `type_nesting` (lines 1051–1063, with its doc comment); `nests_too_deep` returns `type->nesting > MAX_TYPE_ARGUMENT_DEPTH`. Check: `grep -n type_nesting src -r` prints nothing; `make PROFILE=release` builds.
3. **Instance names on first use.** `src/sema/types.h`: rename the field `name` of `TagInfo` to `mutable std::string own_name` and add `const std::string &name() const;`, both with the comments of Public API. `src/sema/types.cpp`: `make_tag` writes `info.own_name`; `anonymous_c_tag` (line 815) reads and writes `tag.own_name`; `instance_tag` drops its loop over the arguments, makes the tag with `generic.name` and then sets `instance->own_name.clear();` with the comment "spelled by name() on first use (spec 8.5)"; add `TagInfo::name()` (Internal Structure). Build with `make PROFILE=release -k` and change every reader the compiler reports from `.name` to `.name()` (the list in [^name-readers]); a writer, if any besides the two above, writes `own_name`. Check: the build succeeds; `grep -rn 'own_name' src` lists only `types.h` and `types.cpp`.
4. **One message for spec 8.5.** `src/sema/types.h`, after `nests_too_deep`: declare `endless_instantiation` (Public API). `src/sema/types.cpp`, after `nests_too_deep`: define it returning `"instantiating '" + generic.name + "' does not end: its type arguments nest more than " + std::to_string(MAX_TYPE_ARGUMENT_DEPTH) + " levels deep (spec 8.5)"`. `src/backend/instances.cpp:127`: `error(generic.loc, endless_instantiation(generic));`. Check: `grep -rn 'does not end: its type' src` prints only `types.cpp`.
5. **The checker reports a copy too deep.** `src/sema/check_copies.cpp`, in `check_copies_of`'s `reach` (line 114): after `fits` is computed, add
    ```cpp
            if (copy && !fits && copy->function->is_generic()) {
                error(copy->function->loc, endless_instantiation(*copy->function));
            }
    ```
    and change the comment at line 113 to: "A copy too deep is spec 8.5's error, reported here before the backend spells any copy; a function that is not generic is ordinary code." Check: `build/release/cove check tests/errors/generic_endless/main.cove` still prints its one error.
6. **`own_symbol` skips deeper types.** `src/sema/impls.h`: add `type_symbols_nesting` after `type_symbols` (Public API). `src/sema/collect_impls.cpp`, `type_symbol` (line 52): after the `try_emplace`, `program.impls.type_symbols_nesting = std::max<size_t>(program.impls.type_symbols_nesting, type->nesting);`. `src/sema/impls.cpp`, `own_symbol`: extend the condition at line 45 to return `nullptr` also when `type->nesting > table.type_symbols_nesting`, and add to the comment above it: "and no impl names a type nesting deeper than type_symbols_nesting, whose mangled form may double with each level".
7. **The answers' fields.** `src/sema/impls.h`: add `Question`, `Answer`, `answers`, `cut_offs`, `root_cut_offs` and `highest` to `ImplTable` after `cut_off` (Public API), and the two includes. Rewrite `cut_off`'s doc comment (lines 152–157) to: "Why a question was answered no: a cut-off, a question met again or too many at once, sets it to its reason; decided_arguments sets it to the reason of the parameter where deciding stopped (undecided_parameter), empty for one left open otherwise; implemented_arguments and impl_applies, answered no, set it to their reason, empty for none, and answered yes leave it as it was, as does anything else; so check_bounds clears it before asking and report_undecided_parameter reads it right after decided_arguments (spec 8.6)." Add to the doc comments of `implemented_arguments` and `impl_applies` (lines 349–355 and 371–375): "A finished answer is remembered (ImplTable::answers)."
8. **Remember answers.** `src/sema/impls.cpp`: add `remembered` before `applying_entry`; change `start_answering`, `implemented_arguments` and `impl_applies` as in Internal Structure. `satisfies` and `applying_entry` stay as they are. Check: `make PROFILE=release`; the 5-bit counter of Expected Behaviour finishes in under a second.
9. **Forget answers read from unlowered lists.** `src/sema/check_type.cpp`, `lower_trait_arguments`: after `_waiting_bounds = nullptr;` (line 230), `_impls.answers.clear();` with the comment "answers asked while lists were lowered read unlowered ones (impl_arguments)".
10. **Tests** (Expected Behaviour): the two new `tests/errors` directories and the new cases of `tests/project/test_impl_grid.sh`.
11. **Documentation** (Documentation Impact): `ARCHITECTURE.md`, `.agents/ssot/generic-impls.md`, `.agents/ssot/generics.md`.
12. **Verification** in the order of the Verification section.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/types.h` |
| Modify | `src/sema/types.cpp` |
| Modify | `src/sema/impls.h` |
| Modify | `src/sema/impls.cpp` |
| Modify | `src/sema/check_copies.cpp` |
| Modify | `src/sema/check_type.cpp` |
| Modify | `src/sema/collect_impls.cpp` |
| Modify | `src/backend/instances.cpp` |
| Modify | the readers of a tag's name, `.name` to `.name()`: `src/backend/c_probe.cpp`, `src/backend/emit_c.cpp`, `src/sema/c_headers.cpp`, `src/sema/check_constant.cpp`, `src/sema/check_expr.cpp`, `src/sema/collect.cpp`, `src/sema/index.cpp` (and `check_type.cpp`, `collect_impls.cpp`, `impls.cpp`, `types.cpp`, listed above) |
| Create | `tests/errors/generic_endless_doubling/main.cove`, `tests/errors/generic_endless_doubling/expect` |
| Create | `tests/errors/generic_endless_doubling_bound/main.cove`, `tests/errors/generic_endless_doubling_bound/expect` |
| Modify | `tests/project/test_impl_grid.sh` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/generic-impls.md` |
| Modify | `.agents/ssot/generics.md` |

---

## Expected Behaviour

Each row is a test; the times are limits a regression would pass by orders of magnitude.

| # | Program | Before | After | Where |
|---|---|---|---|---|
| 1 | `grow<T>` calling `grow<Pair<T, T>>` with `struct Pair<A, B> { A a; B b; }`, from `grow<int>` | `std::bad_alloc` after 3 s under 1 GB of memory, 12–13 GB without a limit | `main.cove:<line>:<col>: error: instantiating 'grow' does not end: its type arguments nest more than 32 levels deep (spec 8.5)`, in under 0.1 s and under 200 MB | `tests/errors/generic_endless_doubling` |
| 2 | row 1 with `grow<T: Tr>`, `impl<A: Tr, B: Tr> Tr for Pair<A, B>`, `impl Tr for Leaf`, from `grow<Leaf>` (the body calls `t.tr()`) | runs past 60 s, 2 GB | the same error | `tests/errors/generic_endless_doubling_bound` |
| 3 | the existing `tests/errors/generic_endless` (`grow<T *>`) and `generic_endless_struct` (`G<T *>` through a field) | spec 8.5's error | unchanged; `generic_endless_struct` still from the backend | existing |
| 4 | the gap's counter: `Inc`, `Wrapped`, `Next`, `Other`, `Bit0`, `Bit1`, `Wrap`, with `impl<C: Inc<R>, R: Wrapped<W>, W: Next<S> + Other<T>, S, T> Next<S> for Wrap<C>` and its twin for `Other`, `w.next()` on `Wrap<Bit0^5<End>>` | over 100 s (4 bits: 0.5 s) | `cannot decide type parameter 'S' of the impl of 'Wrap::Next::next' for '…': 'struct Wrap<struct Bit1<…>>', the type of 'W', has an impl of trait 'Next' that does not apply to it (spec 8.6)`, as with 4 bits on main, in under 0.1 s | grid, `timeout 20` |
| 5 | row 4 with 7 bits, 128 links, the most within 256 questions at once | not measurable | the same error, in under 0.1 s | grid, `timeout 20` |
| 6 | a decided chain growing to spec 8.5's depth with two questions per link: `impl<K> Inc<W<S<S<K>>>> for S<K>`, `impl<K: Inc<R>, R: Next<T> + Other<U>, T, U> Next<T> for W<K>` and its twin for `Other`, `w.next()` on `W<S<End>>` | over 60 s | `cannot decide type parameter 'T' of the impl of 'W::Next::next' for 'struct W<struct S<struct End>>': an impl's parameter 'R', which trait 'Inc' decides, would nest more than 32 levels deep (spec 8.6)`, in under 0.1 s | grid, `timeout 20` |
| 7 | the grid's existing one-question counter of 13 bits, and every existing "depends on itself" case | as in the grid | unchanged | existing grid |
| 8 | the one-question counter of 9 bits, two uses in `main`: first `late.next()` on `Wrap<value 362>`, which finishes within 256 questions and is remembered, then `early.next()` on `Wrap<value 212>`, which reaches value 362 at about 150 questions in progress | early's error: `answering whether '…' implements trait 'Inc' needs more than 256 such questions at once (spec 8.6)` | the same: the remembered answer needs about 150 more, so it is asked afresh and cut off; with `early` alone the same error | grid |
| 9 | an unsatisfied bound with no cut-off asked at two calls, as `fetch(&q); fetch(&q);` where `Plain` does not implement the bound's trait | two errors | two identical errors, the second from the remembered answer, with the same reason | grid |

Row 8's values are 9-bit numbers spelled with the least significant bit outermost, `Bit1<Bit0<…<End>>>` for an odd one; value 212 starts 300 links before the counter overflows at 512 and value 362 starts 150 links before. Row 8 fails if the depth condition of `remembered` is dropped: the early error then names "has an impl of trait 'Next' that does not apply to it", a result that depends on the order of the two uses.

Not unit-testable, checked by the Verification: `cove check --tests` on `tests/std` is not slower; `Program::bound_impls`, and so `--warn-unused-imports`, is unchanged (covered by `tests/diagnostics/unused_imports`).

---

## Verification

1. `make PROFILE=release` and `make lint`.
2. Targeted checks (tests/CLAUDE.md, Targeted checks): `make test ONLY='errors/* diagnostics/* run/* project/test_impl_grid project/test_generics project/test_generic_impls project/test_generic_bounds project/test_builtin_impls project/test_float_grid project/test_query project/test_index project/test_vscode'`. `test_vscode` reads the names file, whose instance names come from `TagInfo::name()`. All pass.
3. Memory and time, by hand, for rows 1 and 2: `( ulimit -v 1000000; /usr/bin/time -f '%e s %M KB' build/release/cove check tests/errors/generic_endless_doubling/main.cove )` prints the error, under 0.1 s and 200,000 KB; the same for `generic_endless_doubling_bound`.
4. Timing on std: repeat step 1's median-of-nine command with the new binary, then once more with `/tmp/cove-before`, alternating, so load on the machine shows in both. The new median is no more than 2% above the old (on the planning machine both were about 1.3 s; `perf` does not run on the WSL kernel).
5. Size: `git diff main -- src | grep '^+' | grep -v '^+++' | grep -cvE '^\+\s*(//|/\*|\*|$)'` prints at most 150; the same with `'^-'` and `'^---'` subtracted from it is at most 85; `git diff main -- src | grep '^+' | grep -vc '^+++'` prints at most 230, and that minus `git diff main -- src | grep '^-' | grep -vc '^---'` is at most 135.
6. `grep -rn 'type_nesting' src` prints nothing; `grep -rn '\.name\b' src | grep -i 'tag'` shows no read of a `TagInfo` field `name`.
7. `make test` once at the end (the stack's tip; `make test-checked` once per stack, as CLAUDE.md says).

---

## Documentation Impact

No spec, guide or API page changes: remembering is invisible in results, and the messages are the same.

- `ARCHITECTURE.md` stage 4 (line 7, the impl table): after "a question met again, or one past `MAX_OPEN_QUESTIONS` in progress, answering not implemented", add: "`implemented_arguments` and `impl_applies` keep each finished answer no such cut-off touched in `ImplTable::answers` (`remembered`), counting cut-offs in `ImplTable::cut_offs`, and use one again only where asking afresh would not be cut off either: no cut-off since the questions in progress began (`root_cut_offs`) and room under `MAX_OPEN_QUESTIONS` for the questions it needs at once (`Answer::depth`); a no leaves its reason in `cut_off`, a yes leaves it as it was; `lower_trait_arguments` forgets the answers asked before every list is lowered". In the same paragraph, where `own_symbol` is described, add: "none, without mangling, for a type deeper than any `type_symbols` key (`type_symbols_nesting`)".
- `ARCHITECTURE.md` stage 4 (line 8): after "semantic types are interned by structure (`TypeTable::make`), so pointer identity is type identity", add "and `make` records each type's nesting (`SemType::nesting`, which `nests_too_deep` reads)"; after the description of `instance_tag`, add "whose name `TagInfo::name()` spells on first use"; in the copy walk's sentence, add "and reports a copy whose arguments nest too deep (`endless_instantiation`, spec 8.5) before the backend runs".
- `ARCHITECTURE.md` stage 5 (line 9): "`Instances::fits` refuses a copy or instance …" becomes "`Instances::fits` refuses an instance, or a copy the checker's walk did not reach, whose arguments nest more than …".
- `.agents/ssot/generic-impls.md`: append to the plan choices of plan `bound-decided-impl-parameters` a paragraph "Plan choices of plan `finished-trait-answers`, not the user's and open to change (2026-12-24): …" naming the remembered answers, the reuse rule, the depth cut not counting as a cut-off, the reason and `rests_on` replay, and `own_symbol`'s skip. Replace the known gap at line 34 with the narrower one: "Bound-decided parameters: an answer a cut-off touched, a question met again or the 257th at once, is not remembered, so a chain of decided types that comes back on itself, as a counter that wraps around, or runs past 256 questions at once, with two questions per link, still takes time doubling per link (4-bit wrapping counter: 6 s); remembered answers (plan `finished-trait-answers`) made every other chain linear." Adjust it to the user's answer to the report's questions.
- `.agents/ssot/generics.md` line 50: replace "and a use whose arguments nest deeper than 32 levels is not walked, which the backend reports when it prints" with "and a use whose arguments nest deeper than 32 levels is not walked: the walk reports spec 8.5's error there". Add a known gap: "An instance that grows through a field, `struct G<T> { G<Pair<T, T>> *next; }`, reaches spec 8.5's error only in the backend, which spells every instance on the way, 2^32 parts at the last, so the build runs out of memory; and the C names of a type a program writes whose spelling doubles with each level, as a chain of typedefs `Pair<P, P>`, double too." Adjust it to the user's answer.

---

## Potential Challenges

- **`std::exchange(x, cond ? a : x)`** moves `x` before reading it, so it leaves `x` empty: an early draft of `remembered` lost every reason this way. Write the steps as in Internal Structure.
- **`TagInfo::name()` recursing:** `tag_spelling` returns `tag.name()`, so `name()` must spell from `type_args` and never describe its own tag.
- **`remembered` re-entered:** a computation asks other remembered questions. Keep `answer`, `prior`, `open` and `outer` local, never static or in the table.
- **`highest` must be restored on both paths** (`table.highest = std::max(prior, …)` after the branch), or an outer computation's depth would miss a remembered inner one's.
- **An instance whose `sym` is null** does not exist (`instance_tag` sets it), so `name()` may read `sym->name`; a C tag never has an empty `own_name`.

---

## Critical Files

- `src/sema/impls.cpp` lines 455–630: `start_answering`, `applying_entry`, `implemented_arguments`, `satisfies`, `impl_applies`.
- `src/sema/impls.h` lines 116–159: `MAX_OPEN_QUESTIONS`, `ImplTable`, `answering`, `cut_off`.
- `src/sema/check_infer.cpp` lines 198–280: `decide_by_bound`, `decide_by_bounds`, the depth cut and the reasons.
- `src/sema/check_type.cpp` lines 207–237 and 275–312: `lower_trait_arguments`, `check_bounds`.
- `src/sema/check_impl.cpp` lines 225–238: `report_undecided_parameter`.
- `src/sema/check_type.cpp` lines 563–600 and `src/sema/check_internal.h:822`: `view_in` and `_views`, the precedent.
- `src/sema/types.cpp` lines 448–470 (`make`, `make_tag`), 684–700 (`instance_tag`), 945–960 (`tag_spelling`), 1050–1080 (`type_nesting`, `type_parts`).
- `src/sema/check_copies.cpp` lines 105–193 and `src/backend/instances.cpp` lines 122–145, 256–300.
- `.agents/ssot/generic-impls.md` (bound-decided parameters) and `plans/implemented/bound-decided-impl-parameters.md` (Implementation Notes on `MAX_OPEN_QUESTIONS` and `cut_off`).

---

## Non-Goals

- **Chains a cut-off touches stay exponential.** A chain of decided types that comes back on itself, or needs more than 256 questions at once, with two questions per link, recomputes the touched questions as today (4-bit wrapping counter: 6 s; 5 bits and the 8-bit counter: more than minutes). Remembering them exactly would need each answer's full set of questions; a different rule, ending every question on the way back once one is cut off, changes spec 8.6. The report asks the user.
- **Instances that grow through a field,** `struct G<T> { G<Pair<T, T>> *next; }`, still exhaust memory in the backend, on main and after this plan: the checker does not walk instances' fields. The report asks the user.
- **Types a program writes whose spelling doubles,** such as `typedef Pair<P1, P1> P2;` repeated: their C names double too, a property of C names, not of a walk.
- **`substitute`, `holds_param`, `view_in`, `same_type`** stay as they are: `substitute` and `holds_param` walk written patterns, linear in their text, and `view_in` is memoized per module and type.[^walks]
- **No size limit on type arguments** beside spec 8.5's depth: that is a spec decision.

---

## Addendum: Reproduction and the walks found

Measured with the release build of `main` at 8c93e998 and an experimental copy of the changes in this plan (outside the repo), under `ulimit -v`.

| Program | main | with the plan's changes |
|---|---|---|
| `grow<Pair<T, T>>` | `std::bad_alloc` at 1 GB after 3 s; backtrace: `TypeTable::instance_tag` spelling the name, from `Checker::copied_by` in `check_copies_of` | 0.04 s, 90 MB, spec 8.5's error |
| the same, with lazy names only | — | `std::bad_alloc` at 3 GB after 26 s; backtrace: `Instances::register_instance` → `spelled_arguments`, printing copies (`emit_generic_copies`) |
| with lazy names, `nesting` and the checker's report | — | 0.04 s |
| `grow<T: Tr>` over `Pair<T, T>` | over 60 s | with the above only: a hang in `own_symbol` → `mangled_type` from `copied_function`; with `type_symbols_nesting`: 0.03 s |
| `struct G<T> { T t; G<Pair<T, T>> *next; }` | `std::bad_alloc` at 3 GB, 32 s | the same, 46 s: `TypeOrder::visit_instance` → `note_struct_types` → `register_instance` → `spelled_arguments` (Non-Goals) |
| twin counter, 4 / 5 / 7 / 8 bits | 0.51 s / over 100 s / — / — | 0.04 / 0.03 / 0.03 s / over 30 s (256 questions reached: Non-Goals) |
| twin wrapping counter, 3 / 4 / 5 bits | — | 0.05 s / 5.8 s / over 20 s (Non-Goals) |
| twin chain to depth 32 (row 6) | over 60 s | 0.03 s; at 22 levels main gives the same message in 0.07 s |
| `cove check --tests` in `tests/std`, median of 9 | 1.32–1.42 s | 1.29 s; 159 answers remembered, 0 cut-offs |

The targeted checks of Verification step 2, but `test_vscode`, passed on the experimental copy (537 checks). `test_vscode` failed there only because the experiment had not renamed `TagInfo::name`, so the names file lost its arguments; step 3's rename closes that.

The walks found exponential on a type that shares its parts: the eager instance name; `type_nesting`; `own_symbol`'s `mangled_type`; the backend's copy names, `spelled_arguments` and `note_struct_types`, which spell or walk every instance and copy before the depth error is reached. The first three are fixed by representation; the fourth is avoided for copies by reporting in the checker, and remains for instances through fields.

## Addendum: Why the reuse rule gives the answer a fresh question would

Call an evaluation of a question *touched* when a question inside it is cut off. Every step of an evaluation is fixed by the answers to the questions it asks, so two untouched evaluations of one question, in any two contexts, ask the same questions and give the same answer (by induction on depth). A remembered answer, used at a moment when the questions in progress are O, therefore differs from a fresh one only if the fresh one would be touched there:

- **By the limit:** the fresh evaluation would need `|O| + depth` questions at once, where `depth` is what the remembered evaluation needed. `remembered` asks afresh when that passes `MAX_OPEN_QUESTIONS`.
- **By a question met again:** the fresh evaluation of Q would ask some B in O. B's evaluation, in progress, has reached Q; B's untouched evaluation, the one Q's remembered evaluation made or used, never reached Q (else that evaluation would be touched). So B's present evaluation already diverged from an untouched one before reaching Q, which needs a touched answer in it: a cut-off since the questions in O began, or an earlier reuse that differed, which by induction on the reuses also needs such a cut-off. `remembered` asks afresh once `cut_offs` has moved since then (`root_cut_offs`, set when the first question in progress starts).

When nothing is in progress, neither can happen. So a used answer equals a fresh one, and results do not depend on the order in which questions are asked; row 8 checks the limit's half.

---

## Notes

[^budget]: Code lines, added and removed. `types.h` 4 and 1 (`nesting`, `name()`, `own_name`, `endless_instantiation`). `types.cpp` 21 and 16 (`make` 7, `name()` 10, `endless_instantiation` 3, `instance_tag` 1; `type_nesting` 10, the spelling loop of `instance_tag` 5, `nests_too_deep` 1). The rename of a tag's name: 28 and 28. `impls.h` 14 (`Answer` 7, the map, three counters, `type_symbols_nesting`, two includes). `impls.cpp` 58 and 12 (`remembered` 22, `start_answering` 4, `implemented_arguments` 18 for 10, `impl_applies` 12 and the renamed body's head, `own_symbol` 2 for 2). `collect_impls.cpp`, `check_type.cpp` 1 each; `check_copies.cpp` 3; `instances.cpp` 1 and 2. About 131 added and 59 removed, a net of +72; with doc comments and blank lines about 200 added and 80 removed.

[^reason-readers]: `check_bounds` clears `cut_off`, calls `satisfies`, and on a no calls `implemented_arguments`, then appends `cut_off`. A no from `satisfies` comes from `implemented_arguments` or `impl_applies`, which set their reason; the second `implemented_arguments` call, answered yes, keeps it, and answered no, sets the same reason again, since it is the same question asked in the same empty context. `decide_by_bound` clears `cut_off`, asks `implemented_arguments` and takes what it leaves, which is now its reason exactly. `report_undecided_parameter` reads what `decided_arguments` itself leaves, unchanged. What the new rule drops: a yes used to leak a reason left on its way, such as an `ops::Key` impl that did not apply before the type became its own key, into a later message; no test showed one.

[^name-readers]: The readers the compiler reports once `TagInfo::name` is renamed, at 8c93e998: `src/backend/c_probe.cpp:301`, `src/backend/emit_c.cpp:645`, `src/sema/c_headers.cpp:1474`, `:1475`, `:2657`, `src/sema/check_constant.cpp:881`, `src/sema/check_expr.cpp:2630`, `:2643`, `:2671`, `:2696`, `:2703`, `:2717`, `src/sema/check_type.cpp:574`, `:887`, `src/sema/collect.cpp:703`, `src/sema/collect_impls.cpp:34`, `:35`, `:41`, `src/sema/impls.cpp:71`, `src/sema/index.cpp:153`, `:786`, `:894`, `:1798`, `src/sema/types.cpp:466` (writer), `:815` (reader and writer), `:950`, `:1358`. Readers that only see C tags could read `own_name` directly, but every reader calls `name()`, so no reader decides whether it may meet an instance.

[^precedent]: Searched for an existing memo over interned types: `Checker::_views` (`view_in`, per module and type) is one, a `std::map` keyed by pointers in the object that owns the question. `ImplTable` owns the trait questions and already keeps their bookkeeping (`answering`, `cut_off`) as `mutable` members of a table passed `const`, so the answers go beside them. A map in the `Checker` would miss `impl_applies` calls from the index and the backend, which have no checker.

[^depth-cut]: The user's decision says answers "which no cut-off touched". The plan reads it as the two cut-offs that depend on what else is being answered, the ones `start_answering` makes. The depth cut-off of `decide_by_bound` depends on the decided type alone (`nests_too_deep`), so its answer is the same wherever it is asked, and remembering it is exact. Counting it would keep row 6 exponential: a chain that ends at spec 8.5's depth with two questions per link takes over 60 s on main, 0.03 s with the depth cut remembered. The report names this reading for the user.

[^reuse-proof]: The argument is in the addendum "Why the reuse rule gives the answer a fresh question would". Without the depth half, row 8 changes with the order of the two uses (checked on the experimental copy). Rejected: keeping each answer's full set of questions and checking it against the questions in progress, which is exact for touched answers too but costs memory quadratic in a chain's length and about 15 lines more; caching touched answers for as long as the question they came back to is open, as Rust's trait solver does, which is not exact here, where deciding a parameter can try a second bound after the first one's question is cut off.

[^order]: Without it, a remembered yes could stand where answering afresh would come back to a question in progress and say no, so whether a later use reports an error would depend on what the program asked earlier.

[^field]: A pointer-keyed map, as `_views`, would also work, but each `nests_too_deep` call would pay a lookup, and the map would hold what the type's own parts already decide. The interning key does not include `nesting`, which is derived from fields it does include; `SemType copy = *type;` in `substitute` carries a stale value into `make`, which recomputes it for a new type and returns the interned one otherwise.

[^lazy-text]: The old eager text is `"struct " + generic.name + "<" + describe_type(arg)… + ">"` (`make_tag` adds `struct `). Each argument's description is fixed by the time instances exist: typedef names of anonymous C tags are given while headers are read, before any instance.

[^own-symbol]: `type_symbols` is keyed by `mangled_type` rather than by pointer because a C struct seen through two modules' views is two `TagInfo`s with one C name. Its keys are the types impl heads write, a few levels deep, so the skip leaves every real lookup alone and makes the lookup of a deep instance constant time.

[^backend-fits]: The walk mirrors the backend's resolution (`copied_by` through `copied_function`, `trait_function` and `impl_arguments`, "as the backend resolves them"), which spec 8.4's checks already rely on; the location and text are the backend's (`generic.loc`, the copied function), so existing tests see the same error. Removing the backend's check for copies would leave the build without an end if the two resolutions ever differed.

[^walks]: `substitute` replaces parameters in a type written in a generic body or impl head; a parameter's argument, however large, is put in whole. `holds_param` runs only on a use's written arguments (`is_concrete`). `view_in` returns `_views`' entry before walking. Interned types make `same_type` compare instances by their tag.

---

## Implementation Notes

- **Questions decided as the plan recommends, accepted by the user (2026-12-24), with both follow-up plans the recommendations named:** (1) the depth cut of `decide_by_bound` is not a cut-off for remembering; (2) chains a cut-off touches stay a known gap here, with a possible follow-up plan; (3) instances that grow through a field and types a program writes whose spelling doubles stay known gaps here, with a possible follow-up plan for the former. Recorded so in `.agents/ssot/generic-impls.md` and `.agents/ssot/generics.md`.
- **Two code commits:** the doubling types (steps 2–6) and the remembered answers (steps 7–9) are independent fixes of two hangs, so each has its own code commit, with its tests.
- **Row 9 has a second case:** besides `fetch(&q)` twice on `Keyed<Plain>`, whose reason is empty, the grid calls `fetch` twice on a type whose bound fails by the depth cut, so the second error shows that a remembered no gives its reason again.
- **Measured:** `cove check --tests` in `tests/std`, median of nine, alternating with the binary before the change: 1.86 s against 1.87 s. Rows 1 and 2: 0.05 s and 0.03 s, 91 MB each, under `ulimit -v 1000000`. The twin counter of 4, 5 and 7 bits: 0.11–0.13 s each, mostly reading `std::io`. Dropping the depth condition of `remembered` makes row 8's early use say "has an impl of trait 'Next' that does not apply to it", as the plan predicts.
- **Size in `src/`:** 140 code lines added and 59 removed, a net of +81; 190 added and 70 removed with comments and blank lines, a net of +120 (limits 150, +85, 230, +135).
- **Audit round 1, `rests_on` replay untested:** the invariant is that `Program::bound_impls` gets the impls an `impl_applies` answer rests on whichever asker computed it first, with or without `used`; its only reader is `needed_impls` (unused imports), which takes the union over modules. `tests/diagnostics/unused_imports` gains `kbox.cove`, a generic `ops::Key` impl bounded by `show::Show`, and `showlong.cove`, a free `Show` impl for `long` that main imports only for a key bound on `KBox<long>`: `applying_entry` asks the Key impl first with no `used`, so only the replay keeps `showlong` used. Passing `used` to `bounds_hold` instead of the answer's own set makes the check report `showlong` unused, so it pins the replay. No code changed.
- **Audit round 1, the index spells every instance:** `cove check --index` on rows 1 and 2 still runs out of memory after the spec 8.5 error, since `Indexer::typedef_names` spells every concrete instance in full, and the instances the walk of copies interned on the way reach 32 levels, 2^32 parts at the last; a depth skip would not help. Main dies earlier, in `instance_tag`, so it is no regression, but fixing it needs index lines that do not spell each instance in full, outside this plan and its budget. Recorded as a known gap in `.agents/ssot/generics.md` and left for the user to decide, possibly in the follow-up plan for instances growing through a field.
