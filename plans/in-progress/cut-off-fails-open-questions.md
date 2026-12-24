---
depends-on: [finished-trait-answers]
---

# Cut-off Fails Open Questions — Implementation Plan

## Overview

A *trait question* asks whether a type implements a trait, and with which arguments (`implemented_arguments` and `satisfies` in [src/sema/impls.cpp:539](src/sema/impls.cpp#L539) and [:580](src/sema/impls.cpp#L580)). Answering one may ask others, through the bounds that decide an impl's parameters (spec 8.6). A *cut-off* ends a question that comes back to itself ("depends on itself") or that would be the 257th in progress at once (`MAX_OPEN_QUESTIONS`, [src/sema/impls.h:123](src/sema/impls.h#L123)). Today a cut-off answers only the question cut off; the questions in progress around it go on and may try another bound. The answers they then reach are not remembered (plan `finished-trait-answers`), so a chain asking two questions per link, such as a counter that wraps around, takes time doubling per link: 3.5 s at 4 bits, 115 s at 5, minutes at 8.

The user chose the new rule (2026-12-24): **a cut-off fails every trait question in progress.** Each one is answered no, for the cut-off's reason, without trying another bound or, for `ops::Key`, falling back on the type as its own key. A chain is then followed once. Every counter of the brief finishes in 0.03–0.04 s, with the errors it gives today. The change lives in `src/sema/impls.{h,cpp}`: one function, `answer_question`, becomes the only place a question is put in progress and taken out, and it ends the failing. The 8.3 inference error also gives a question's reason (`undecided_by_bounds` in `src/sema/check_infer.cpp`). Spec 8.3, 8.6 and 8.8 state the rule.

**Budget (hard), in `src/`: at most 50 added code lines and a net of at most +15; at most 90 added lines and a net of at most +25 with comments and blank lines. Nothing in `lib/`. A changed line counts as one added and one removed, as the Verification formulas measure.** A prototype of exactly these steps measured 42 added and 33 removed code lines (net +9), 56 and 41 in all before the doc comments are reworded.[^budget] If the implementation passes a limit, stop and report. Do not trim by adding special cases.

---

## Architecture Decisions

The user accepted the four questions of the report as recommended (2026-12-24): a type whose `ops::Key` impl is cut off is no longer its own key (row 7); programs that already fail may get another error (rows 9 and 10); the 8.3 inference error gives a question's reason, on `main`'s plain cycle too; of two cut-offs, the first one's reason is given (row 11). The user asked that the timings be checked: on `main` at ef6005b4, release build, core 7, the twin wrapping counter took 0.06 s at 3 bits, 3.85 s at 4 and over 189 s at 5, while the one-question wrapping counter of 4 bits gives the twin's error text in 0.03 s.

### The rule this plan changes

**"A cut-off answers only the question cut off"** (spec 8.6; `start_answering`, [src/sema/impls.cpp:463](src/sema/impls.cpp#L463)). It becomes: a cut-off fails every trait question in progress, until the last of them ends. A use's own deciding of an impl's parameters is not a trait question, so a use still tries its next bound after a question it asked was cut off.[^root-deciding]

Where the old rule is read, 12 places in 5 files:[^readers]

- the three places that put a question in progress and take it out: `applying_entry` ([:525](src/sema/impls.cpp#L525)), `implemented_arguments` ([:556](src/sema/impls.cpp#L556)) and `satisfies` ([:619](src/sema/impls.cpp#L619)). They become one, `answer_question`. `start_answering` keeps one caller, `answer_question`;
- `remembered`'s reuse condition, `root_cut_offs` ([:499](src/sema/impls.cpp#L499)): deleted, as the failing covers it;[^order]
- the readers of a question's reason, `decide_by_bound` ([src/sema/check_infer.cpp:205](src/sema/check_infer.cpp#L205)), `decided_arguments` ([src/sema/impls.cpp:330](src/sema/impls.cpp#L330)), `check_bounds` ([src/sema/check_type.cpp:295](src/sema/check_type.cpp#L295)) and `report_undecided_parameter` ([src/sema/check_impl.cpp:229](src/sema/check_impl.cpp#L229)): unchanged, since a failed question leaves the cut-off's reason in `ImplTable::cut_off` as a cut-off does today;
- `undecided_by_bounds` ([src/sema/check_infer.cpp:293](src/sema/check_infer.cpp#L293)), the 8.3 inference error: it now gives a question's reason (below);
- the tools: the index's three calls of `impl_applies` (`index.cpp:703`, `:1142`, `:1275`) and `cove query`, which reads the index. They read the core's answer and need no change.

### One place opens and closes a question

`answer_question(table, type, trait, answer)` puts `(type, trait)` in `ImplTable::answering` through `start_answering`, runs `answer`, and takes the question out. It answers no where the question is cut off, and where a cut-off happened inside, while `ImplTable::failing` is set. Then it leaves the cut-off's reason in `cut_off`. When the last question in progress ends, it clears `failing`. This follows the shape `remembered` already has, a function template taking the computation as a lambda, in the same file ([src/sema/impls.cpp:492](src/sema/impls.cpp#L492)).[^precedent]

### The failing and how it starts

`ImplTable::failing` holds the reason of the cut-off that fails every question in progress, empty when none does. `start_answering` refuses a question in three cases: while `failing` is set, when `MAX_OPEN_QUESTIONS` are in progress, and when the question is already in progress. The first refusal sets `failing` to its reason; every refusal counts in `cut_offs` and leaves `failing` in `cut_off`. While `failing` is set, every new question is refused at once, so the questions in progress end without asking anything new.[^linear]

| Moment | `answering` | `failing` | What happens |
|---|---|---|---|
| `Next` of `Wrap<0001>` asks, 15 links down, `Next` of `Wrap<0001>` | 16 questions | empty → "whether 'struct Wrap<…>' implements trait 'Next' depends on itself" | refused; the failing starts |
| the frame 15 asks `Other` of `Wrap<0001>` | 15 | set | refused at once, not followed down the chain |
| the first frame ends | 0 | cleared | answered no; `cut_off` is the reason |
| the use then asks `Other` of `Wrap<0001>` for its own next bound | 0 → 1 | empty | a new question, answered afresh |

### The questions of `ops::Key` sit in one frame

Today `applying_entry` puts `(type, Key)` in progress around `impl_applies`, takes it out, and `implemented_arguments` then falls back on the own key outside any frame. A failing that ended with that frame would let the own key through. So `implemented_arguments` holds one frame on `(type, trait)` around the whole computation: whether a `Key` impl applies, and then the own key or the impl's arguments. `applying_entry` opens no frame of its own. `satisfies` and `called_by_bound` call it outside a frame, where it reads the answer `implemented_arguments` just remembered.[^key-frame]

### What the reason is

A failed question leaves the cut-off's reason, the first cut-off met, in `cut_off`. That is the text a cut-off leaves today, so every reader gives it unchanged. Where a question was refused while failing, `start_answering` leaves the same reason, so a parameter left open by it gets that reason too.

### Remembering stays as it is

`remembered` keeps an answer no cut-off touched, by comparing `cut_offs` before and after, and uses it again where the questions it needs at once fit under `MAX_OPEN_QUESTIONS`. The condition `cut_offs == root_cut_offs` goes, since a question is only asked with others in progress after a cut-off while `failing` is set, and then the computation is refused anyway.[^order] `cut_offs` stays: a top-level question ends the failing inside its own computation, so `failing` cannot tell `remembered` afterwards that a cut-off touched it.[^cut-offs-kept] The depth cut of `decide_by_bound`, a decided type nesting past spec 8.5, stays what it is: not a cut-off, since it depends on the types alone (user decision on plan `finished-trait-answers`, 2026-12-24).

### The 8.3 inference error gives a question's reason

`undecided_by_bounds` asks `implemented_arguments` and, on a no, says that the type "has an impl of trait '…' that does not apply to it". It now saves and clears `cut_off` around that call, as `decide_by_bound` does, and gives the reason the question left when there is one. This is the reason `report_undecided_parameter` already gives for an impl's parameter. Without it, the inference errors that the new rule produces would name a false cause.[^infer-reason]

---

## Public API

All internal to the compiler.

```cpp
// src/sema/impls.h, in struct ImplTable: `root_cut_offs` is removed, and in its place
    mutable std::string failing;  // the reason of the cut-off that fails every question in progress, until the last ends
```

```cpp
// src/sema/impls.cpp, static, after start_answering
template <typename Answer>
static bool answer_question(const ImplTable &table, const SemType *type, const Symbol &trait, Answer answer);
```

---

## Internal Structure

`start_answering` ([src/sema/impls.cpp:459](src/sema/impls.cpp#L459)), whole:

```cpp
/**
 * Start answering whether `type` implements `trait`, for answer_question: false, the cut-off recorded, when that is
 * being answered, when MAX_OPEN_QUESTIONS are, as a chain of decided types may be finite but too long to follow, or
 * while a cut-off fails every question in progress (spec 8.6).
 */
static bool start_answering(const ImplTable &table, const SemType *type, const Symbol &trait) {
    auto question = [&] { return "whether '" + describe_type(type) + "' implements trait '" + trait.name + "'"; };

    if (table.failing.empty() && table.answering.size() < MAX_OPEN_QUESTIONS &&
        table.answering.insert({type, &trait}).second) {
        table.highest = std::max(table.highest, table.answering.size());

        return true;
    }

    if (table.failing.empty()) {
        table.failing = table.answering.size() == MAX_OPEN_QUESTIONS
                            ? "answering " + question() + " needs more than " + std::to_string(MAX_OPEN_QUESTIONS) +
                                  " such questions at once"
                            : question() + " depends on itself";
    }

    table.cut_offs++;
    table.cut_off = table.failing;

    return false;
}
```

The size test comes before the insert, as today, so the 257th question gets the 256-question reason even when it is also in progress.

`answer_question`, after it:

```cpp
/**
 * `answer`'s answer to whether `type` implements `trait`, with that question in progress (answering): no where it is
 * cut off, or where a cut-off within fails every question in progress, which leaves its reason in cut_off; the last
 * question in progress to end ends the failing (spec 8.6).
 */
template <typename Answer>
static bool answer_question(const ImplTable &table, const SemType *type, const Symbol &trait, Answer answer) {
    if (!start_answering(table, type, trait)) {
        return false;
    }

    bool yes = answer();
    table.answering.erase({type, &trait});
    bool failed = !table.failing.empty();
    table.cut_off = failed ? table.failing : table.cut_off;

    if (table.answering.empty()) {
        table.failing.clear();
    }

    return yes && !failed;
}
```

`applying_entry` ([:524](src/sema/impls.cpp#L524)) keeps its doc comment; its body becomes:

```cpp
    const TraitFunctions *entry = functions_of(table, type).implemented(trait);

    return entry == nullptr || !is_key_trait(trait) || impl_applies(table, types, *entry->impl, type, nullptr) ? entry
                                                                                                             : nullptr;
```

`implemented_arguments`: the lambda given to `remembered` ([:554](src/sema/impls.cpp#L554)) becomes:

```cpp
        ImplTable::Answer computed;
        computed.yes = is_key_trait(trait);  // its own key (spec 8.8)
        computed.arguments = {unqualified};

        if (functions_of(table, unqualified).implemented(trait) != nullptr) {
            computed.yes = answer_question(table, unqualified, trait, [&] {
                const TraitFunctions *entry = applying_entry(table, types, unqualified, trait);
                std::optional<std::vector<const SemType *>> args =
                    entry != nullptr ? entry->arguments(table, types, unqualified) : computed.arguments;
                computed.arguments = args.value_or(std::vector<const SemType *>{});

                return args.has_value();
            });
        }

        return computed;
```

A type with no impl of the trait opens no frame, as today, so it is never cut off.

`satisfies`: its last eight lines ([:619–626](src/sema/impls.cpp#L619)) become:

```cpp
    return answer_question(table, unqualified, trait,
                           [&] { return impl_applies(table, types, *entry->impl, unqualified, used); });
```

`remembered`: the condition at [:499–500](src/sema/impls.cpp#L499) becomes `if (found != table.answers.end() && open + found->second.depth <= MAX_OPEN_QUESTIONS) {`.

`undecided_by_bounds` ([src/sema/check_infer.cpp:305](src/sema/check_infer.cpp#L305)):

```cpp
            std::string before = std::exchange(table.cut_off, "");
            std::optional<std::vector<const SemType *>> implemented =
                implemented_arguments(table, types, decided, *bound.sym);
            std::string cut = std::exchange(table.cut_off, std::move(before));
```

and in its `return`, after the `implemented.has_value()` branch, a new branch `: !cut.empty() ? cut` before the `SemKind::Param` one.

---

## Ordered Implementation Steps

1. **Record the timing before any change.** In the worktree, build under the shared lock: `flock -s /tmp/claude-1000/s/378497031865/scratchpad/bench.lock make PROFILE=release`, then `cp build/release/cove /tmp/cove-before`. Keep it for step 8.
2. **`ImplTable::failing`.** `src/sema/impls.h`: replace `root_cut_offs` (line 182) by `failing`, as in Public API. Change the comment of `cut_offs` (line 181) to "the questions start_answering has refused so far". Rewrite `cut_off`'s doc comment (lines 157–163) to: "Why a question was answered no: a cut-off, a question met again or too many at once, sets it to its reason, and so does every question in progress that the cut-off then fails (failing); decided_arguments sets it to the reason of the parameter where deciding stopped (undecided_parameter), empty for one left open otherwise; implemented_arguments and impl_applies, answered no, set it to their reason, empty for none, and answered yes leave it as it was, as does anything else; so check_bounds clears it before asking and report_undecided_parameter reads it right after decided_arguments (spec 8.6)." Add to the doc comment of `implemented_arguments` (lines 375–380): "A cut-off fails it, and every question in progress, for the cut-off's reason (spec 8.6)." Check: `grep -rn root_cut_offs src` prints nothing once step 3 is done.
3. **One place opens a question.** `src/sema/impls.cpp`: replace `start_answering` and add `answer_question` after it (Internal Structure); change `remembered`'s condition, and in its doc comment replace "no cut-off since the questions in progress began, and room for the questions it needs at once" with "room for the questions it needs at once; after a cut-off no question starts until the questions in progress end (failing)"; change `applying_entry`, the lambda of `implemented_arguments` and the end of `satisfies` as shown. `called_by_bound` stays as it is. Check: `grep -n 'start_answering(' src/sema/impls.cpp` prints the definition and one call, in `answer_question`; `grep -rn 'answering\.\(insert\|erase\)' src` prints only lines in `start_answering` and `answer_question`; `make PROFILE=release` builds without warnings.
4. **The 8.3 error's reason.** `src/sema/check_infer.cpp`, `undecided_by_bounds`: as in Internal Structure. `src/sema/check_internal.h` (lines 258–263), its doc comment: after "has an impl of it that does not apply to it", insert ", or the reason its question was answered no where it left one (ImplTable::cut_off), such as a cut-off's (spec 8.6),". Check: the program of Expected Behaviour row 9 prints that row's error.
5. **Tests**, in `tests/project/test_impl_grid.sh` after its last line: the rows of Expected Behaviour, each a `decided` program and a `fails` (or `prints`) check, under `timeout 20` like the grid's other counters.
6. **Documentation** (Documentation Impact): spec 8.3, 8.6 and 8.8, the rationale's sentence, `ARCHITECTURE.md`, `.agents/ssot/generic-impls.md`.
7. **Targeted checks** (Verification 2).
8. **Measurements** (Verification 3 and 4), then the size (Verification 5).

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/impls.h` |
| Modify | `src/sema/impls.cpp` |
| Modify | `src/sema/check_infer.cpp` |
| Modify | `src/sema/check_internal.h` |
| Modify | `tests/project/test_impl_grid.sh` |
| Modify | `docs/spec/8-generics.md` |
| Modify | `docs/rationale/generics.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/generic-impls.md` |

---

## Expected Behaviour

The counters use the grid's `counter` program ([tests/project/test_impl_grid.sh:1158](tests/project/test_impl_grid.sh#L1158)) and its twin with `Other` (line 1169). A *wrapping* counter adds `impl Inc<End> for End { int inc() const { return 0; } }`, so the value after all ones is all zeros and the chain comes back to itself. Values are spelled least significant bit outermost, as the grid does: `Bit1<Bit0<Bit0<Bit0<End>>>>` is 1 of 4 bits. Each use is `w.next()` on `Wrap<0>`.

| # | Program | Before (measured) | After | Test |
|---|---|---|---|---|
| 1 | twin wrapping counter, 4 bits | 3.5 s | `cannot decide type parameter 'S' of the impl of 'Wrap::Next::next' for 'struct Wrap<struct Bit0<struct Bit0<struct Bit0<struct Bit0<struct End>>>>>': whether 'struct Wrap<struct Bit1<struct Bit0<struct Bit0<struct Bit0<struct End>>>>>' implements trait 'Next' depends on itself (spec 8.6)`, the same text as before, in under 0.1 s | grid, `timeout 20` |
| 2 | the same, 5 bits | 115 s | the same error for 5 bits, in under 0.1 s | grid, `timeout 20` |
| 3 | the same, 8 bits | over 30 s | `… for 'struct Wrap<…8 × Bit0…>': answering whether 'struct Bit1<…7 × Bit1…<struct End>…>' implements trait 'Inc' needs more than 256 such questions at once (spec 8.6)`, in under 0.1 s | grid, `timeout 20` |
| 4 | twin counter, 8 bits, not wrapping | over 30 s | the same 256-question error as row 3, in under 0.1 s | grid, `timeout 20` |
| 5 | one-question wrapping counter, 4 bits | 0.05 s | the same error as row 1 | grid |
| 6 | twin wrapping counter of 4 bits, uses `w0.next()` on `Wrap<0>` then `w1.next()` on `Wrap<5>`; then in the other order; then each alone | — | each use gets the same error in every order: for `Wrap<0>` row 1's, for `Wrap<5>` the reason names `Wrap<6>` | grid: compare the error lines per use |
| 7 | `impl<A: Elem<E>, B, E: ops::Key<L>, L> ops::Key<L> for Pair<A, B>`, `impl Elem<Pair<Plain, int>> for Plain`, `form_size(&p)` with `int form_size<K: ops::Key<L>, L>(const K *k)` and `Pair<Plain, int> p` | compiles; runs, returning `sizeof(Pair<Plain, int>)`, 8: the own key | `cannot infer type parameter 'L' of 'form_size': no argument decides it, and whether 'struct Pair<struct Plain, int>' implements trait 'Key' depends on itself; write the type arguments after its name, as in 'form_size<struct Pair<struct Plain, int>, int>(…)' (spec 8.3)` (question 1 of the report) | grid |
| 8 | the grid's `cycle`, `alt`, `impl Alt<int> for Keyed<Plain>` and `impl<K: Elem<E>, E: Measure<M> + Alt<M>, M> Measure<M> for Keyed<K>`; `k.size()` on a `Keyed<Plain>` | `'struct Keyed<struct Plain>' does not satisfy the bound 'Measure<int>' of type parameter 'E' of 'Keyed::Measure::size': whether 'struct Keyed<struct Plain>' implements trait 'Measure' depends on itself (spec 8.7)` | unchanged: the use's own deciding tries `Alt` | grid |
| 9 | row 8's impls, `f(&k)` with `int f<T: Measure<M>, M>(const T *t)` | the bound error of row 8, for `'T' of 'f'` | `cannot infer type parameter 'M' of 'f': no argument decides it, and whether 'struct Keyed<struct Plain>' implements trait 'Measure' depends on itself; write the type arguments after its name, as in 'f<struct Keyed<struct Plain>, int>(…)' (spec 8.3)` (question 2) | grid |
| 10 | row 8's impls, `f(&k)` with `int f<T: Measure<long>>(const T *t)` | `… does not satisfy the bound 'Measure<long>' of type parameter 'T' of 'f': it implements 'Measure<int>' (spec 8.7)` | `… of type parameter 'T' of 'f': whether 'struct Keyed<struct Plain>' implements trait 'Measure' depends on itself (spec 8.7)` (question 2) | grid |
| 11 | `cycle`; traits `Measure<M>`, `Two<T>`, `One<T>`; `impl<K: Elem<E>, E: Measure<M>, M> Two<M> for Keyed<K>`, `impl<K: Elem<E>, E: One<M>, M> One<M> for Keyed<K>`, `impl<K: Elem<E>, E: Two<G> + One<F>, F, G> Measure<F> for Keyed<K>`, `impl<T: Measure<M>, M> Box<T> { int f() const }`; `b.f()` on a `Box<Keyed<Plain>>` | `cannot decide type parameter 'M' of the impl of 'Box::f' for 'struct Box<struct Keyed<struct Plain>>': whether 'struct Keyed<struct Plain>' implements trait 'One' depends on itself (spec 8.6)` | the same, naming trait `'Measure'`: the first cut-off met (question 3) | grid |
| 12 | row 11's impls, `k.size()` on a `Keyed<Plain>` | `cannot decide type parameter 'F' of the impl of 'Keyed::Measure::size' for 'struct Keyed<struct Plain>': whether 'struct Keyed<struct Plain>' implements trait 'One' depends on itself (spec 8.6)` | unchanged | grid |
| 13 | every existing test: `tests/errors`, `tests/diagnostics`, `tests/run`, the grid (its 13-bit counter, the 9-bit order case, the twin counters of 5 and 7 bits, the chain to spec 8.5's depth, every "depends on itself" case), std | as now | unchanged; `cove check --tests` and `cove check --tests --index` on `tests/std` print the same bytes | existing |

Row 1's binary values: the reason names `Wrap<1>`, the first question put in progress, since the use's own deciding for `Wrap<0>` is not a question. Row 6 fails if remembering kept an answer a failing touched.

How a cut-off is reached, against what it now does (each cell names its row):

| Reached through | Question met again | 257th question at once | Depth cut (spec 8.5, not a cut-off) |
|---|---|---|---|
| a use's impl parameters (`report_undecided_parameter`) | rows 1, 2, 11, 12 | rows 3, 4 | unchanged, grid line 1103 |
| a bound check (`check_bounds`) | rows 8, 10 | the grid's 9-bit case (line 1194) | unchanged, grid line 1092 |
| an inference (spec 8.3, `undecided_by_bounds`) | row 9 | — | the clause gives the nesting's reason (question 3 of the report; not a test of this plan) |
| the own key of `ops::Key` | row 7 | — | unchanged |
| the index (`impl_applies` at the top) | reads the same answers | — | — |

---

## Verification

1. `make PROFILE=release` (under `flock -s` on the bench lock) and `make lint`.
2. Targeted checks: `make test ONLY='errors/* diagnostics/* run/* project/test_impl_grid project/test_generics project/test_generic_impls project/test_generic_bounds project/test_builtin_impls project/test_float_grid project/test_query project/test_index project/test_vscode std?debug'`. All pass. (The prototype passed these 543.)
3. Time, by hand, for rows 1–5: each `( ulimit -v 1000000; /usr/bin/time -f '%e s %M KB' timeout 20 build/release/cove check <dir>/main.cove )` prints its error in under 0.1 s and under 200,000 KB; with `/tmp/cove-before`, row 1 takes seconds and rows 2–4 run past 20 s.
4. Timing on std, alternating the binaries, under the bench lock: `flock -x /tmp/claude-1000/s/378497031865/scratchpad/bench.lock` around a loop of 11 rounds, each timing `taskset -c 7 /tmp/cove-before check --tests` and then `taskset -c 7 build/release/cove check --tests` in `tests/std` (`/usr/bin/time -o <file> -f %e`). The new median is no more than 2% above the old (prototype: 1.91 s against 1.90 s). Diff the two binaries' `check --tests` output and their `check --tests --index` output, which must be identical.
5. Size: `git diff main -- src | grep '^+' | grep -v '^+++' | grep -cvE '^\+\s*(//|/\*|\*|$)'` prints at most 50; that count minus the same with `'^-'` and `'^---'` is at most 15; `git diff main -- src | grep '^+' | grep -vc '^+++'` prints at most 90, and that minus `git diff main -- src | grep '^-' | grep -vc '^---'` is at most 25.
6. `grep -rn 'root_cut_offs' src ARCHITECTURE.md` prints nothing.
7. `make test` once at the end; `make test-checked` once on the stack's tip (CLAUDE.md).

---

## Documentation Impact

- **`docs/spec/8-generics.md`, 8.6** (line 307, the **Bound-decided parameters** bullet): replace the sentence from "A type decides nothing where the answer would come back" to "for the parameter it left open." with:

    "A type decides nothing where the answer would come back to the question being answered, as when its impl of a trait needs a decided type that is the type itself to implement that trait, nor where the answer needs more than 256 questions of whether a type implements a trait at once, which ends a chain too long to follow. Such a question is cut off, and every question of whether a type implements a trait still being answered fails with it: each is answered no for the cut-off's reason, with no other bound tried and no own key of `ops::Key` (8.8), so a chain is followed once, in time in proportion to its length. A use's own deciding is not such a question, and tries its next bound. A bound decides no type that nests deeper than a type argument may (8.5), which ends a chain of ever larger types; another bound may still decide that parameter. There the impl does not apply, and the error gives the reason for the parameter it left open."

    Then add, after the Use table and before "Where an instance's type does not decide them", this paragraph and table:

    "With `impl Elem<Keyed<Plain>> for Plain`, `impl Alt<int> for Keyed<Plain>` and `impl<K: Elem<E>, E: Measure<M> + Alt<M>, M> Measure<M> for Keyed<K>`, whose bound `E: Measure<M>` asks the question it answers:"

    | Use | Result |
    | --- | --- |
    | `k.size()`, `Keyed<Plain> k` | the use's `M` is `int`, from `Alt`; then `'struct Keyed<struct Plain>' does not satisfy the bound 'Measure<int>' of type parameter 'E' of 'Keyed::Measure::size': whether 'struct Keyed<struct Plain>' implements trait 'Measure' depends on itself (spec 8.7)` |
    | `f(&k)`, with `int f<T: Measure<M>, M>(const T *t)` | the question of `T`'s bound fails whole, `Alt` with it: `cannot infer type parameter 'M' of 'f': no argument decides it, and whether 'struct Keyed<struct Plain>' implements trait 'Measure' depends on itself; write the type arguments after its name, as in 'f<struct Keyed<struct Plain>, int>(…)' (spec 8.3)` |

    (Rows 8 and 9 of Expected Behaviour; indent the paragraph and table by four spaces, inside the list item.)
- **8.3** (line 147, the Errors table): after the row "the same, and the type implements the trait with arguments the bound's do not match", add a row: `| the same, and the question of whether the type implements the trait was answered no for a reason, such as a cut-off (8.6) | the function's name | \`cannot infer type parameter 'M' of 'f': no argument decides it, and whether 'struct Keyed<struct Plain>' implements trait 'Measure' depends on itself; write the type arguments after its name, as in 'f<struct Keyed<struct Plain>, int>(…)' (spec 8.3)\` |`.
- **8.8** (line 508, **Key forms**): after "A type to which no impl of `Key` applies is its own key, its form itself, and so is a type parameter with no `Key` bound (8.7);" insert "a type whose question of whether its impl of `Key` applies is cut off (8.6) is not, and does not implement `Key`;".
- **`docs/rationale/generics.md`** line 53, after "costs what the same function written for `Bag` costs.": "Deciding may ask about larger types or come back to the question it answers, so Cove cuts such a chain off at the question met again or at 256 questions at once, and every question in progress then fails with it: the compiler follows a chain once, rather than every path through it, which may double per link ([spec 8.6](../spec/8-generics.md#86-generic-impls))."
- **`ARCHITECTURE.md`** line 7, the impl table's sentence: replace "`implemented_arguments` and `satisfies` keep the questions they are answering in `ImplTable::answering` (`start_answering`), a question met again, or one past `MAX_OPEN_QUESTIONS` in progress, answering not implemented;" with "`implemented_arguments` and `satisfies` put the questions they are answering in `ImplTable::answering` through one function, `answer_question` (with `start_answering`), a question met again, or one past `MAX_OPEN_QUESTIONS` in progress, answering not implemented and failing every question in progress for its reason (`ImplTable::failing`), which no new question starts during, until the last ends; `implemented_arguments` holds one such question around `ops::Key`'s applying and own key;". In the same sentence, replace "and use one again only where asking afresh would not be cut off either: no cut-off since the questions in progress began (`root_cut_offs`) and room under `MAX_OPEN_QUESTIONS` for the questions it needs at once (`Answer::depth`)" with "and use one again only where asking afresh would not be cut off either: room under `MAX_OPEN_QUESTIONS` for the questions it needs at once (`Answer::depth`)". On line 8, replace "with the reason `undecided_by_bounds` reads from the bounds" with "with the reason `undecided_by_bounds` reads from the bounds, or the reason the bound's question left in `ImplTable::cut_off`, such as a cut-off's".
- **`.agents/ssot/generic-impls.md`**: after the paragraph of plan `finished-trait-answers` (line 27), add "Plan choices of plan `cut-off-fails-open-questions`, not the user's and open to change (2026-12-24): a cut-off fails every question of whether a type implements a trait in progress, for its reason, until the last ends (`ImplTable::failing`), and no question starts meanwhile; a use's own deciding of an impl's parameters is not such a question and tries its next bound; `implemented_arguments` holds one question around `ops::Key`'s applying and own key; the reason given is the first cut-off's; the 8.3 inference error gives the reason a question left." Delete the known gap at line 36 ("Bound-decided parameters: an answer a cut-off touched …"). Adjust both to the user's answers to the report's questions.

---

## Potential Challenges

- **The failing must outlive the `Key` frame.** If `applying_entry` kept its own frame, the failing would end there and the own key would follow; the one frame in `implemented_arguments` is what makes row 7 an error.
- **`failing` is empty whenever `answering` is.** Every refusal happens with a question in progress, and the last frame to end clears it. A `failing` left set would refuse every later question in the program; row 6 and the grid's order case catch that.
- **`cut_off` on a yes:** `answer_question` sets it only when failing; a yes leaves it as `answer` left it, which `remembered` then restores for its caller, as today.
- **Designated initializers** (`Answer{.yes = …}`) warn about the fields left out (`-Wmissing-designated-field-initializers`); set the two fields by assignment, as Internal Structure does.

---

## Critical Files

- `src/sema/impls.cpp` lines 455–700: `start_answering`, `remembered` (the precedent of `answer_question`), `applying_entry`, `implemented_arguments`, `satisfies`, `called_by_bound`, `bounds_hold`, `impl_applies`.
- `src/sema/impls.h` lines 118–184: `MAX_OPEN_QUESTIONS`, `ImplTable::answering`, `cut_off`, `answers`, the counters.
- `src/sema/check_infer.cpp` lines 198–320: `decide_by_bound`, `decide_by_bounds`, `undecided_by_bounds`.
- `src/sema/check_type.cpp` lines 288–312 (`check_bounds`) and `src/sema/check_impl.cpp` lines 224–238 (`report_undecided_parameter`): the reason's readers, unchanged.
- `tests/project/test_impl_grid.sh` lines 1022–1031 (`decided`) and 1075–1211 (the cut-off cases and counters).
- `plans/implemented/finished-trait-answers.md` (Addendum: why the reuse rule gives the answer a fresh question would) and `.agents/ssot/generic-impls.md` (bound-decided parameters).

---

## Non-Goals

- **Remembering the failed answer of a top-level question.** It would be exact, as nothing is in progress around it, but a failed question costs one walk down a chain of at most 256 questions, and the counters already finish in 0.04 s.[^linear]
- **Ending only the questions back to the one met again.** Rejected: its answers depend on what is in progress, so they cannot be remembered, and some shapes stay exponential.[^b2]
- **The depth cut** stays a per-parameter cut that another bound may make up for (user decision on plan `finished-trait-answers`).
- **The hint of the 8.3 error,** which spells an undecided argument as `int`, stays as it is.

---

## Addendum: Prototype measurements

Measured on a copy of `main` at 346988de with exactly the code of Internal Structure, release build, under `ulimit -v 4000000`.

| Program | `main` | prototype |
|---|---|---|
| twin wrapping counter, 3 / 4 / 5 / 8 bits | 0.06 s / 3.55 s / 114.7 s / over 28 s | 0.05 / 0.03 / 0.03 / 0.04 s |
| twin counter, 7 / 8 bits | 0.05 s / over 27 s | 0.03 / 0.04 s |
| one-question wrapping counter, 4 / 8 bits | 0.05 / 0.05 s | 0.03 / 0.03 s |
| `cove check --tests` in `tests/std`, median of 11, alternating, `taskset -c 7` | 1.90 s | 1.91 s |

The error text of every counter that finishes on `main` is byte-identical on the prototype (rows 1 and 5 compared by checksum). `cove check --tests` and `--index` on `tests/std` print the same output, paths aside. The targeted checks of Verification 2, `std?debug` included, passed: 542 checks without the 8.3 change, 541 with it (`test_vscode` not rerun), and `std debug` ran its 740 tests. The uses of row 6 in both orders gave each use the same error as alone, with the 4-bit wrapping counter and with three uses (values 7, 3, 12 in both orders).

---

## Notes

[^budget]: Code lines in the prototype, added and removed: `start_answering` 13 and 12; `answer_question` 14; `remembered` 1 and 2; `applying_entry` 2 and 7; the `implemented_arguments` lambda 11 and 9; `satisfies` 2 and 7; `impls.h` 1 and 1; `undecided_by_bounds` 3 and 0. With comments and blank lines, 56 added and 41 removed. The doc comments the steps reword (`cut_off`, `remembered`, `start_answering`, `implemented_arguments`, `undecided_by_bounds`) add about 14 lines and remove about 12, for about 70 and 53 in all, a net of about +17.

[^root-deciding]: The check of a use, `report_undecided_parameter`, and the index call `decided_arguments` or `impl_applies` with nothing in progress. The bound questions they ask are each the first question in progress, so a cut-off in one ends with it, and the use goes on to its next bound, as row 8 shows. This keeps a top-level `impl_applies` and a top-level `impl_arguments` in agreement: neither is a question, so both see each bound's question answered with nothing around it. Failing the use's whole deciding as well would make `impl_arguments` fail where `impl_applies` makes up for the cut-off, or would need every caller of `decided_arguments` to open a frame. A bound that a cut-off answered no is asked again by the impl's bound check, so the impl does not apply either way; only which error a use gets could differ.

[^readers]: Found with `grep -rn 'start_answering\|answering\.\|cut_off\|root_cut_offs\|cut_offs' src` and the callers of `implemented_arguments`, `satisfies`, `impl_applies` and `called_by_bound`: 7, 4, 6 and 2 call sites. The three frames, `remembered`, the five reason readers and the index's three calls, in `impls.cpp`, `check_infer.cpp`, `check_type.cpp`, `check_impl.cpp` and `index.cpp`; `cove query` reads the index's lines. `called_by_bound` reaches the rule only through `applying_entry`.

[^order]: The reuse proof of plan `finished-trait-answers` (its addendum) has two halves. The depth half stays as it is. The other half needed no cut-off since the questions in progress began, which `root_cut_offs` checked. Under the new rule a cut-off sets `failing`, which lasts until nothing is in progress, so whenever a question is asked with others in progress and `failing` is empty, no cut-off has happened since they began: the condition always holds there, and while `failing` is set every computation is refused, so a remembered answer used then only feeds a question that fails anyway. Answers seen by the checker are those of top-level questions, which have nothing around them, so they depend on the question alone, and the order of uses cannot change them; row 6 and the grid's 9-bit case check it.

[^linear]: Under the new rule, a top-level question's walk visits each question it computes afresh once before the first cut-off, and after the cut-off asks nothing new. A question computed afresh is either remembered afterwards, being untouched, or is on the path to the cut-off. A remembered answer too deep to use where it is asked (`Answer::depth`) is computed afresh, and that walk itself passes 256 questions, so it ends in the cut-off. So a top-level question costs at most one walk of up to 256 questions, each asking a few bounds, plus the questions it computes for the first time in the program.

[^precedent]: Searched `src/sema/` for a function template that runs a computation between a set-up and a tear-down of the impl table's bookkeeping: `remembered` is the one, taking `compute` as a lambda and restoring `highest` and `cut_off` around it. `answer_question` takes the same shape, for `answering` and `failing`. The three frames it replaces each repeated `start_answering`, the call and `answering.erase` by hand.

[^key-frame]: Today the frame of `(type, Key)` opened in `applying_entry` and the one opened by `implemented_arguments` around the impl's arguments hold the same question at different times; one frame around both puts the same questions in progress during each part, so no answer within the limit changes. `satisfies` reaches `applying_entry` only after `implemented_arguments` answered yes for the same type and trait. That yes means no cut-off touched it, so the `impl_applies` answer computed inside it was remembered, with room to use it with one question fewer in progress; `satisfies` reads that answer. `called_by_bound` runs for a copy whose `Key` bound was checked the same way. Keeping a frame in `applying_entry` would need it to return a third state, "failed", for `implemented_arguments` to tell apart from "does not apply".

[^cut-offs-kept]: `implemented_arguments` asked with nothing in progress runs `remembered`, whose computation opens the first frame; that frame clears `failing` when it ends, before `remembered` looks. Counting refusals in `cut_offs`, as today, tells `remembered` that a cut-off touched the answer. Refusals while failing count too, so nothing computed from a refused question is kept.

[^infer-reason]: Measured on the prototype: without this change, rows 7 and 9 say "'…', the type of 'T', has an impl of trait 'Measure' that does not apply to it", which names a false cause, as `main` already does for an inference through a plain cycle (`int f<T: Measure<M>, M>` on the grid's `cycle` with `impl<K: Elem<E>, E: Measure<M>, M> Measure<M> for Keyed<K>`). The change also gives the nesting's reason where an impl's decided parameter would nest past spec 8.5: `g(&b)` with `int g<T: Alt<A>, A>`, `b` a `Box<Deep>` and `impl<T: Elem<E>, E> Alt<int> for Box<T>` now reads "no argument decides it, and an impl's parameter 'E', which trait 'Elem' decides, would nest more than 32 levels deep", where `main` says the impl does not apply. No existing test has either error. The report asks the user (question 3).

[^b2]: Under that rule a question's answer depends on whether its walk meets a question in progress above it, so only untouched answers could be kept, and a chain whose cycles close at its middle links would recompute them along every path. It also needs to know which frame the question met again belongs to. Ending every question in progress needs one string and one test per frame.

---

## Implementation Notes

**Start point and binaries.** The branch starts at `feature/branching-copies-depth` at ca30b616, not `main`, so every "before" figure below is that commit's release build, kept at `build/release/cove-before` (step 1 named `/tmp/cove-before`); `build/release/cove-after` is the branch's, byte-identical to a clean rebuild after the counting builds.

**Correction to the Addendum.** Its `main` figure for the 5-bit twin wrapping counter, 114.7 s, does not reproduce, and neither does row 2's "115 s". The coordinator stopped `main`'s release build on that program unfinished after 30 minutes (core 7); here the before binary was stopped by `timeout 20` on it, on the 8-bit twin wrapping counter and on the 8-bit twin counter. The prototype the Addendum measured is gone, so none of its figures are used; the tables below were measured on this branch.

**Measurements** (release builds, `taskset -c 7` under `flock -x` on the bench lock, `ulimit -v 4000000`; wall time by a monotonic clock, median of 5 runs, 3 for the 4-bit before run, process start included; `/usr/bin/time` on this WSL machine gave times that disagreed with the wall clock, negative ones among them, so it gave only the peak memory, about 91,000 KB in every run, before and after):

| Program | before | after |
|---|---|---|
| twin wrapping counter, 3 / 4 bits | 0.046 / 4.10 s | 0.037 / 0.036 s |
| twin wrapping counter, 5 / 8 bits | over 20 s / over 20 s | 0.037 / 0.038 s |
| twin counter, 5 / 7 / 8 bits | 0.036 / 0.037 s / over 20 s | 0.037 / 0.038 / 0.039 s |
| one-question wrapping counter, 4 / 5 / 8 bits | 0.037 / 0.036 / 0.038 s | 0.036 / 0.037 / 0.038 s |
| `cove check --tests` in `tests/std`, median of 11 after one warm-up, alternating | 2.009 s (1.826 s CPU) | 1.981 s (1.808 s CPU) |

**Trait questions started** (calls of `start_answering`, counted by a temporary build of each tree that was not committed):

| Program | before | after |
|---|---|---|
| twin wrapping counter, 3 bits | 24,845 | 95 |
| twin wrapping counter, 4 bits | 11,691,717 | 183 |
| twin wrapping counter, 5 / 8 bits | unfinished in 20 s | 359 / 2,801 |
| one-question wrapping counter, 4 / 5 / 8 bits | 81 / 161 / 1,271 | 81 / 161 / 1,271 |
| twin counter, 5 / 7 bits | 155 / 635 | 155 / 635 |
| twin counter, 8 bits | unfinished in 20 s | 2,801 |
| `cove check --tests` in `tests/std` | 3,188 | 3,037 |

The fast results come from fewer questions: the twin wrapping counter now asks about twice the one-question counter's, where before it asked 11.7 million at 4 bits. The 151 fewer in `tests/std` are exactly the questions `applying_entry` used to open around `ops::Key`'s `impl_applies` (a count of its calls with an entry of `Key` on the after tree gave 151, with no cut-off in the run), which now share `implemented_arguments`' one frame.

**Same answers.** The error output of every program the before binary finishes is byte-identical after: the twin wrapping counters of 3 and 4 bits, the one-question wrapping counters of 4, 5 and 8 bits, and the twin counters of 5 and 7 bits. Where it does not finish, the after error message equals the before one of the one-question counter of the same width: the 5-bit twin wrapping counter's equals the 5-bit one-question counter's, and those of the 8-bit twin wrapping counter and the 8-bit twin counter equal the 8-bit one-question counter's. `cove check --tests` and `cove check --tests --index` in `tests/std` print the same bytes before and after.

**Size** (`git diff ca30b616 -- src`, Verification 5): 44 added and 35 removed code lines, net +9; 74 added and 51 removed in all, net +23. Within the budget.

**Deviations.**

- `ImplTable::failing`'s comment reads "the reason of the cut-off failing every question in progress, until the last ends": the plan's wording made the line 121 columns.
- Spec 8.8: after the inserted clause, "`Key` is the one trait every type satisfies" now reads "every other type satisfies", since a type whose `Key` question is cut off no longer does.
- `.agents/ssot/generic-impls.md`: the new paragraph also records that the reuse condition of plan `finished-trait-answers` goes, and lists the four answers the user accepted as decisions, not plan choices.
- Tests: the grid's `value` takes an optional width, so row 6 spells its 4-bit values with it rather than a second helper; row 6 uses the values 0 and 5, each alone and in both orders. The plan sketched rows 7 and 9 without bodies; their bodies avoid what a generic body may not do (spec 8.4): `compare_key` returns 0 and `f` returns 1. Row 7's program, printing `form_size(&p)`, printed 8 on the before binary.

**Audit round 1** found nothing blocking; these advisories were fixed, each folded into its commit:

- `applying_entry`'s doc comment said a type whose `Key` impl does not apply is its own key, which a failed question now denies. Invariant: whether a type is its own key is decided only in `implemented_arguments`, within its question on the type; `satisfies` and `called_by_bound` reach `applying_entry` only after that question's yes, so they read the remembered `impl_applies` answer. The comment now says so; no code reads it.
- Spec 8.6: "There the impl does not apply" followed "another bound may still decide that parameter" and read as if it applied to that case; it now reads "Where no bound decides a parameter, the impl does not apply". The rule is unchanged.
- Row 6's `uses` ran `fails` inside a command substitution, where `bash -e` does not stop on its failure; it now returns on failure, each use's output is assigned before comparing, so a failing use stops the script, and the checks match through "depends on itself (spec 8.6)".
- The 8.3 inference error on a plain cycle (the grid's `cycle` with `impl<K: Elem<E>, E: Measure<M>, M> Measure<M> for Keyed<K>`, `f(&k)` with `int f<T: Measure<M>, M>`), which the user accepted to change, had no test; one now pins "… depends on itself" (it gave "… has an impl of trait 'Measure' that does not apply to it" on the before binary). The depth case of footnote `infer-reason` stays untested, as Expected Behaviour says.
- Not changed: the plan's Overview, row 2 and Addendum keep "115 s"; the correction above stands for them, as the plan's body is not rewritten.

**The audit's final round** found that a type loses its own key of `ops::Key` when any cut-off happens inside its `Key` question, not only one that comes back to that question: with the grid's `cycle`, `impl<K: Elem<E>, E: Measure<M>, M> Measure<M> for Keyed<K>` and `impl<A: Measure<L>, B, L> ops::Key<L> for Pair<A, B>`, `form_size(&p)` on a `Pair<Keyed<Plain>, int>` ran on the before binary, returning 8 (the own key), and is now `cannot infer type parameter 'L' of 'form_size': no argument decides it, and whether 'struct Keyed<struct Plain>' implements trait 'Measure' depends on itself; …`. This is spec 8.6's rule as written, but it went past row 7 and question 1, and spec 8.8's clause and the ssot line said only "is cut off". The user accepted it (2026-12-24): spec 8.8 and the ssot line now say "fails with a cut-off within it (8.6)", the ssot records the decision, and the grid tests this program, which fails on the before binary.

**Base.** The coordinator restacked the branch onto `feature/branching-copies-depth` rebased on `main` at 9503abf0; the figures above were measured on ca30b616, whose `src/` is the same as the new base's (`git diff ca30b616 feature/branching-copies-depth -- src` is empty).
