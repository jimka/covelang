# Instance Depth Through Fields — Implementation Plan

## Overview

Two ways a program that breaks spec 8.5's 32-level limit still runs out of memory, both fixed here (user decision, 2026-12-24: one plan for both):

1. **An instance that grows through a field.** With `struct G<T> { T v; G<Pair<T, T>> *next; }` and a `G<int>`, the backend registers `G<int>`, then each instance its fields name, one level at a time. It spells each one's C name and message name as it registers it ([src/backend/instances.cpp:133](src/backend/instances.cpp#L133)), and the spelling doubles per level. `Instances::fits` only refuses an instance whose own arguments nest too deep, so the error comes after 32 levels and 2^32 parts. `cove check`, `cove build` and `cove check --index` all print C first, and all die after about 44 s at 3 GB. After this plan, `register_instance` follows an instance's fields depth-first before it registers or spells anything, and reports spec 8.5's error at once.
2. **The index spells instances no program has.** `Indexer::typedef_names` ([src/sema/index.cpp:1289](src/sema/index.cpp#L1289)) writes a `spelling` line and `alias` lines for every instance in the type table. That table also holds the instances a walk made on its way to a depth cut-off: the checker's walk of copies (`tests/errors/generic_endless_doubling`, `generic_endless_doubling_bound`) and a chain of bound-decided types (spec 8.6). Each is up to 32 levels deep, spelled in up to 2^32 parts, so `cove check --index` dies after about 22 s at 2 GB. After this plan, the index names an instance only when the generated C defines it or another line of the index spells it. Both limits are bounded by what the program already prints.

Types a program writes whose spelling doubles, as a chain of typedefs `Pair<P, P>`, stay a known gap (user decision); their C names double too.

**Budget (hard), in `src/`: at most 60 added code lines and a net of at most +50; at most 105 added lines and a net of at most +90 with comments and blank lines. Nothing in `lib/`. A changed line counts as one added and one removed, as the Verification formulas measure.** About 46 added and 4 removed code lines are planned.[^budget] A prototype of this design passed 543 targeted checks and std's debug and release runs, and changed no line of std's index.[^prototype] If the implementation passes a limit, stop and report. Do not trim by adding special cases.

---

## Architecture Decisions

### Rules this plan changes

1. **"The index names every instance the type table holds."** It becomes: the index names the instances the generated C defines (`Program::instances`) and those another of its lines spells (`Indexer::_spelled_instances`). One place reads the rule, `typedef_names`. The lines keep their formats, so their readers keep their code: `src/sema/query.cpp` (`parse_index`, `respelled`, `named`, `impls`), `editors/vscode/index.js` (`alias`, which uses only lines at a typedef's place), `tools/docs/gen_api.py` (`alias`), and `tests/project/test_index.sh`, `test_query.sh`, `test_vscode.sh` and `test_impl_grid.sh`. `tools/cove_mcp.py` reads no index line.
2. **"The backend refuses an instance only when its own arguments nest too deep"** (`Instances::fits`, called by `register_instance`). It becomes: `register_instance` refuses an instance when it, or any instance its fields reach, nests too deep (`Instances::endless_generic`). Every instance the backend makes goes through `register_instance` (4 callers: `Instances::name_text` and `note_struct_types` in `instances.cpp`, `TypeOrder::add_value_deps` and `note_instance` in `emit_c.cpp`), so no caller changes. `fits` stays for copies only (`copy_name`).

### The backend checks an instance's fields before it registers the instance

`register_instance` calls `endless_generic` on the instance's type before anything else. `endless_generic` walks the instance's parts and the types of its fields (`TypeTable::instance_fields`), and does the same for every instance it meets there, depth-first. It returns the generic of the first instance whose arguments nest too deep. Then `register_instance` reports `endless_instantiation(generic)` at that generic and does not register the instance, so its name is never spelled. The answer is remembered per type in `Instances::_endless`. The existing check is the precedent: `Instances::fits` refuses an instance in the same place ([src/backend/instances.cpp:123](src/backend/instances.cpp#L123)), and `_registered` remembers per instance.[^backend-not-checker]

| Program | Walk from the registered `G<int>` | Result |
|---|---|---|
| `struct G<T> { T v; G<T> *next; }` | `G<int>`, then `G<int>` again (already seen) | ends: registered as today |
| `struct G<T> { T v; G<Pair<T, T>> *next; }` | `G<int>`, `G<Pair<int, int>>`, … , then an instance whose argument nests 33 levels, in 33 steps | `instantiating 'G' does not end: … (spec 8.5)` at `G`, nothing registered |
| `struct G<T> { T v; G<Pair<T, int>> *left; G<Pair<int, T>> *right; }` | `left` all the way down first: 33 steps, not 2^32 instances | the same error |

Depth-first matters for the third row. Breadth-first would visit every distinct instance of each level, 2^k at level k.

An instance seen during a walk that failed is remembered with the failing generic only when it is on the path to the deep one. Others are remembered as ending. Every chain the backend registers later stops at the first instance remembered as failing, so no instance deeper than it is ever registered.[^memo]

The walk interns the concrete instances on its way, `G<Pair<int, int>>` and deeper. No C defines them and no index line spells them, so by rule 1 the index does not name them. That is why the two changes must ship together: with the backend change alone, `cove check --index` on the field program still runs out of memory.

### The index names the instances the program has

`emit_program` copies its registry of instances into `Program::instances` before it returns ([src/backend/emit_c.cpp:1599](src/backend/emit_c.cpp#L1599)), as it moves `debug_names` there. `Indexer::described`, which spells every type an index line shows, notes each instance in the type's parts in `_spelled_instances`, each type once (`_spelled_types`). `typedef_names` takes both sets before its loop and skips every tag in neither. The precedent is `Indexer::_numbers`/`_numbered`: types noted while records are written and read when `members` writes the later lines ([src/sema/index.cpp:2388](src/sema/index.cpp#L2388)).

| Program | Instance | Named by `spelling` and `alias` lines? | Why |
|---|---|---|---|
| `tests/std` (no errors) | `struct _Node<int>`, only in a copy's fields | yes, as today | the generated C defines it |
| `generic_endless_doubling` | `struct Pair<int, int>` and deeper, made by the walk of copies | no (was yes, then out of memory) | errors stop the C; no other line spells them |
| the field program above | `struct G<int>`, written in `main` | yes | its `decl` record spells it |
| the field program above | `struct G<struct Pair<int, int>>`, made by `endless_generic` | no | no C defines it; no line spells it |
| a chain of decided types too deep (spec 8.6) | `struct W<struct S<struct Pair<…>>>` | no (was yes, then out of memory) | no C, no line |
| a program with an unrelated type error | `struct Box<int>`, only inside a copy | no (was yes) | errors stop the C; no other line spells it |

The last row changes the index of a program with errors. `cove query` already says, for such a check, that its answers may be incomplete.[^errors]

`typedef_names` takes the sets before its loop because its own `spelling` lines call `described`. An instance's arguments are interned, and listed in the type table, before the instance. So a set that grew inside the loop would name an argument or not by the order of the table.

### The doubling tests run under a memory cap

`tests/run.sh` exports `MEMORY_CAP_KB`: 1,048,576 (1 GiB of virtual memory) for a cove without sanitizers, empty for one with them.[^cap] `check_error` runs `cove emit` under `ulimit -Sv "$MEMORY_CAP_KB"` when it is set, so every `tests/errors` row is capped, and a runaway row fails by a signal in seconds. `tests/project/lib.sh` gets `capped CMD...`, which does the same for a project script's command. `test_index.sh` runs the doubling and field programs' `cove check --index` and `cove build` through it.

---

## Public API

All internal to the compiler.

```cpp
// src/program.h, in struct Program, after debug_names
    /**
     * The instances the generated C defines, as emit_program registered them (spec 8.5); empty where errors stopped the
     * C. The index names these and the instances its other lines spell (Indexer::typedef_names).
     */
    std::vector<const TagInfo *> instances;
```

```cpp
// src/backend/instances.h, private, after fits
    const Symbol *endless_generic(const SemType *type);

    /** endless_generic's answer for each type it met, null for one whose instances end; one being walked has null. */
    std::unordered_map<const SemType *, const Symbol *> _endless;
```

```cpp
// src/sema/index.cpp, class Indexer, private, after _owners
    /** The types described has spelled, each walked once (note_spelled), and the instances among their parts. */
    mutable std::unordered_set<const SemType *> _spelled_types;
    mutable std::unordered_set<const TagInfo *> _spelled_instances;
```

---

## Internal Structure

`Instances::endless_generic`, in `instances.cpp` after `fits`:

```cpp
/**
 * The generic of the first instance whose arguments nest more than MAX_TYPE_ARGUMENT_DEPTH levels among `type`'s parts
 * and, for each instance met, the types of its fields, followed depth-first, so that an instance growing through its
 * fields is found in as many steps as it is deep (spec 8.5); null when there is none.
 */
const Symbol *Instances::endless_generic(const SemType *type) {
    auto [known, is_new] = _endless.try_emplace(type, nullptr);

    if (!is_new) {
        return known->second;
    }

    bool instance = type->kind == SemKind::Tag && !type->tag->type_args.empty();
    const Symbol *found =
        instance && std::ranges::any_of(type->tag->type_args, nests_too_deep) ? type->tag->sym : nullptr;

    for (const SemType *part : type_parts(type)) {
        found = found != nullptr ? found : endless_generic(part);
    }

    const std::vector<Field> *fields = instance && found == nullptr ? _types.instance_fields(*type->tag) : nullptr;

    for (size_t i = 0; fields != nullptr && found == nullptr && i < fields->size(); i++) {
        found = endless_generic((*fields)[i].type);
    }

    return _endless[type] = found;  // the recursion may have rehashed _endless, so `known` is stale
}
```

`register_instance`, its head:

```cpp
bool Instances::register_instance(TagInfo &instance) {
    auto [registered, is_new] = _registered.try_emplace(&instance, false);
    const Symbol *endless = is_new ? endless_generic(_types.tag_type(instance)) : nullptr;

    if (endless != nullptr) {
        error(endless->loc, endless_instantiation(*endless));
    }

    if (is_new && endless == nullptr) {
        // … unchanged: registered->second = true; _structs.push_back(&instance); … _printed.claim(…)
```

`Indexer::described` and its helper:

```cpp
    std::string described(const SemType *type) const {
        auto shared = [this](const Symbol &tag) { return _tag_keys.count(tag_key(tag)) > 1; };

        if (is_unknown(type)) {
            return "";
        }

        note_spelled(type);

        return describe_type(type, shared);
    }

    /** Note each instance among `type`'s parts in _spelled_instances, each part once, as described spells them. */
    void note_spelled(const SemType *type) const {
        if (!_spelled_types.insert(type).second) {
            return;
        }

        if (type->kind == SemKind::Tag && !type->tag->type_args.empty()) {
            _spelled_instances.insert(type->tag);
        }

        for (const SemType *part : type_parts(type)) {
            note_spelled(part);
        }
    }
```

`typedef_names`, its first loop:

```cpp
        // Taken now: the spelling lines below describe instances too (described).
        std::unordered_set<const TagInfo *> listed(_spelled_instances.begin(), _spelled_instances.end());
        listed.insert(_program.instances.begin(), _program.instances.end());

        for (TagInfo &tag : types.tags()) {
            if (listed.contains(&tag) && !tag.type_args.empty() && std::ranges::none_of(tag.type_args, holds_param)) {
```

`listed.contains` comes first, so `holds_param`, a walk of every part, never runs on an instance the plan leaves out.

---

## Ordered Implementation Steps

1. **The registry in `Program`.** `src/program.h`: add `instances` after `debug_names` (line 425) as in Public API. `src/backend/emit_c.cpp`, `emit_program`: before `set_active_instances(nullptr);` (line 1598), add `program.instances.assign(instances.structs().begin(), instances.structs().end());`. Check: `make PROFILE=release` builds.
2. **The depth-first walk.** `src/backend/instances.h`: declare `endless_generic` and add `_endless` after `fits` (line 230), as in Public API. `src/backend/instances.cpp`: add `endless_generic` after `fits` (Internal Structure). In `register_instance` (line 133), replace the condition `is_new && fits(instance.type_args, *instance.sym)` with the head shown in Internal Structure. Change `fits`'s doc comment (line 122) to: "True if a copy's `args` nest at most MAX_TYPE_ARGUMENT_DEPTH levels; else report that instantiating `generic` never ends. An instance is checked with its fields by endless_generic." Change `_registered`'s comment (`instances.h:245`) to: "Each instance met, and whether it was registered: one that nests too deeply, or reaches through its fields one that does (endless_generic), is reported once and left out." Check: `grep -n 'fits(' src/backend/instances.cpp` shows only the definition and `copy_name`'s call.
3. **The index's instances.** `src/sema/index.cpp`: add `_spelled_types` and `_spelled_instances` after `_owners` (line 2379), as in Public API; rewrite `described` (line 2324) and add `note_spelled` after it (Internal Structure); in `typedef_names` (line 1289), build `listed` before the first loop and add `listed.contains(&tag) &&` to its condition (Internal Structure). In `typedef_names`' doc comment (lines 1281–1288), replace "each instance's own spelling" with "the own spelling of each instance the generated C defines (Program::instances) or another line spells (_spelled_instances)", and add at its end: "An instance a walk made on its way to spec 8.5's limit is neither, so no line spells it in full, 2^32 parts for a doubling one." `index.cpp` already includes `<unordered_set>`; check with `grep -n 'unordered_set>' src/sema/index.cpp`, and add the include if it is missing. Check: `make PROFILE=release`, then step 3 of Verification.
4. **The memory cap.** `tests/run.sh`: in both branches of the `kind` test (lines 101–110), set `MEMORY_CAP_KB`: `export MEMORY_CAP_KB=1048576` without sanitizers, `export MEMORY_CAP_KB=` with them, with the comment "The virtual memory a check's cove may take, in KB, so a check whose memory runs away fails in seconds: 1 GiB, where a release cove takes under 400 MB on every tests/errors row (measured 2026-12-24); none for a sanitized cove, whose AddressSanitizer reserves terabytes of virtual memory." In `check_error` (line 573), run the command as `( [ -z "$MEMORY_CAP_KB" ] || ulimit -Sv "$MEMORY_CAP_KB"; exec "$COVE" emit "$dir/main.cove" -d "$work/out" ) >/dev/null 2>"$work/stderr"`, and add "under MEMORY_CAP_KB" to its comment and to the `tests/errors/<name>/` line of the file's header comment (line 9). `tests/project/lib.sh`: after `fails`, add:

    ```sh
    # capped CMD...: run CMD under tests/run.sh's memory cap (MEMORY_CAP_KB, none when unset or empty), so a command
    # whose memory runs away fails in seconds.
    capped() {
        ( [ -z "$MEMORY_CAP_KB" ] || ulimit -Sv "$MEMORY_CAP_KB"; exec "$@" )
    }
    ```

    Check: `make test ONLY='errors/*'` passes.
5. **Error rows.** Add `tests/errors/generic_endless_field/main.cove`:

    ```cove
    struct Pair<A, B> {
        A a;
        B b;
    }

    struct G<T> {
        T v;
        G<Pair<T, T>> *next;
    }

    int main() {
        G<int> g = { 1, nullptr };
        return g.v;
    }
    ```

    and its `expect`: `error: instantiating 'G' does not end: its type arguments nest more than 32 levels deep (spec 8.5)`. Add `tests/errors/generic_endless_field_branch/main.cove`, where the instance appears only in a copy's body and grows by two fields:

    ```cove
    struct Pair<A, B> {
        A a;
        B b;
    }

    struct G<T> {
        T v;
        G<Pair<T, int>> *left;
        G<Pair<int, T>> *right;
    }

    int f<T>(T x) {
        G<T> g = { x, nullptr, nullptr };
        return 0;
    }

    int main() {
        return f<int>(1);
    }
    ```

    with the same `expect`. Check: `make test ONLY='errors/generic_endless*'` passes.
6. **Index checks.** `tests/project/test_index.sh`: after the `spellings` block (it ends at line 2142), add a block with this comment: "A program that breaks spec 8.5's limit reports it at once with bounded memory, as an instance the walk of copies, a bound's decided chain (spec 8.6) or the check of an instance's fields made on the way has no C and no line that spells it, so the index names none of them; an instance a record spells keeps its lines." Write four single files under `deep/`: `doubling.cove` (the program of `tests/errors/generic_endless_doubling`), `bound.cove` (`generic_endless_doubling_bound`'s), `field.cove` (step 5's first program) and `decided.cove` (Expected Behaviour, row 5). For each, `fails "<its error>" capped timeout 20 "$COVE" check --index deep/<name>.cove`, with the error of the Expected Behaviour grid. Then capture the index with `out=$(capped timeout 20 "$COVE" check --index deep/<name>.cove 2>/dev/null | tr '\t' '|')` and check:
    - `doubling` and `bound`: `lacks -q '^spelling|' <<<"$out"`.
    - `field`: `grep -q '^spelling|struct G<int>|' <<<"$out"` and `lacks -q 'G<struct Pair' <<<"$out"`.
    - `decided`: `grep -q '^spelling|struct W<struct S<struct End>>|' <<<"$out"` and `lacks -q 'Pair<struct Pair' <<<"$out"`.

    Also `fails "instantiating 'G' does not end" capped timeout 20 "$COVE" build deep/field.cove`. Check: `make test ONLY='project/test_index'` passes.
7. **Documents** (Documentation Impact). Check: `make docs` builds.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/program.h` |
| Modify | `src/backend/emit_c.cpp` |
| Modify | `src/backend/instances.h` |
| Modify | `src/backend/instances.cpp` |
| Modify | `src/sema/index.cpp` |
| Modify | `tests/run.sh` |
| Modify | `tests/project/lib.sh` |
| Modify | `tests/project/test_index.sh` |
| Create | `tests/errors/generic_endless_field/main.cove`, `tests/errors/generic_endless_field/expect` |
| Create | `tests/errors/generic_endless_field_branch/main.cove`, `tests/errors/generic_endless_field_branch/expect` |
| Modify | `ARCHITECTURE.md` |
| Modify | `docs/build/editor-index.md` |
| Modify | `docs/build/queries.md` |
| Modify | `tests/CLAUDE.md` |
| Modify | `.agents/ssot/generics.md` |
| Modify | `.agents/ssot/editor-index.md` |

---

## Expected Behaviour

The grid is the test of steps 5 and 6. Each cell is the result under a 1 GiB cap. Every cell in rows 1–5 must take under 1 s; before this plan, each of those cells marked "was" ran out of memory after 20–45 s.

| # | Program | `cove check` / `cove build` | `cove check --index` |
|---|---|---|---|
| 1 | `generic_endless_doubling` (`grow<T>` calls `grow<Pair<T, T>>`) | `instantiating 'grow' does not end: its type arguments nest more than 32 levels deep (spec 8.5)`, as today | the same error; no `spelling` line (was: out of memory) |
| 2 | `generic_endless_doubling_bound` (the same with `T: Tr`) | the same error, as today | the same; no `spelling` line (was: out of memory) |
| 3 | step 5's `generic_endless_field` | `instantiating 'G' does not end: …` at `G` (was: out of memory) | the same error; `spelling` line for `struct G<int>`, none for `G<struct Pair…>` (was: out of memory) |
| 4 | step 5's `generic_endless_field_branch` | the same error at `G` (was: out of memory) | the same |
| 5 | a decided chain that doubles: `impl<K> Inc<W<S<Pair<K, K>>>> for S<K>`, `impl<K: Inc<R>, R: Next<T>, T> Next<T> for W<K>`, `w.next()` on a `W<S<End>>` (structs `End`, `Pair<A, B>`, `S<K>`, `W<C>`, each with one field; traits `Inc<R>` and `Next<T>`, each with one `int` method) | `cannot decide type parameter 'T' of the impl of 'W::Next::next' for 'struct W<struct S<struct End>>': an impl's parameter 'R', which trait 'Inc' decides, would nest more than 32 levels deep (spec 8.6)`, as today | the same error; `spelling` lines for `struct S<struct End>` and `struct W<struct S<struct End>>` only (was: out of memory) |
| 6 | `generic_endless_struct` (`G<T *> inner` by value) | the same error at `G`, as today | the same |
| 7 | `struct G<T> { T v; G<T> *next; }` with a `G<int>` | builds, as today | its lines as today |
| 8 | `tests/std` (`cove check --tests --index`) | as today | every line as today (260,909 lines, checked on the prototype) |

Rows 1–6 are in `tests/errors` and `test_index.sh` (steps 5 and 6). Rows 7 and 8 are covered by the existing `run/*`, `test_index.sh`, `test_query.sh` and std's runs, which must stay green. The time on std is checked by hand (Verification, step 4).

---

## Verification

1. `make PROFILE=release` and `make lint`.
2. Targeted checks (tests/CLAUDE.md, Targeted checks): `make test ONLY='errors/* diagnostics/* run/* project/test_index project/test_query project/test_vscode project/test_impl_grid project/test_generics project/test_generic_impls project/test_generic_bounds project/test_builtin_impls project/test_float_grid api-docs std?debug std?--release'`. All pass.
3. Memory and time, by hand, for each program of the grid's rows 1–5, never without a cap: `( ulimit -v 1000000; /usr/bin/time -f '%e s %M KB' build/release/cove check --index <file> >/dev/null )` prints its error in under 0.1 s and 200,000 KB (the prototype: 0.03–0.04 s, 91 MB); the same with `cove build` for rows 3 and 4.
4. Timing on std: before the change, copy `build/release/cove` to `/tmp/cove-before`. In `tests/std`, run `cove check --tests --index >/dev/null` nine times with each binary, alternating, so load on the machine shows in both. The new median is no more than 2% above the old (prototype: 3.028 s against 3.025 s). Also `diff` the two binaries' index output, with the library's path replaced by one placeholder: no difference.
5. Size: `git diff main -- src | grep '^+' | grep -v '^+++' | grep -cvE '^\+\s*(//|/\*|\*|$)'` prints at most 60; the same with `'^-'` and `'^---'` subtracted from it is at most 50; `git diff main -- src | grep '^+' | grep -vc '^+++'` prints at most 105, and that minus `git diff main -- src | grep '^-' | grep -vc '^---'` is at most 90.
6. `make test` once at the end. This stack changes `src/`, so `make test-checked` runs once on the stack's tip (CLAUDE.md).

---

## Documentation Impact

No spec change: spec 8.5's limit and its error are the same, now found before the instances are spelled. No tour, rationale, std guide or API page changes.

- `ARCHITECTURE.md` stage 5 (line 9): replace "`Instances::fits` refuses an instance, or a copy the checker's walk did not reach, whose arguments nest more than `MAX_TYPE_ARGUMENT_DEPTH` levels" with "`Instances::fits` refuses a copy the checker's walk did not reach whose arguments nest more than `MAX_TYPE_ARGUMENT_DEPTH` levels, and `register_instance` an instance that nests so, or reaches through its fields, depth-first, one that does (`endless_generic`, remembered per type in `_endless`), before it spells any name". After the sentence on `debug_names` there, or after the `emit_program` phases, add: "`emit_program` copies its registered instances into `Program::instances`, which the index reads."
- `ARCHITECTURE.md` stage 7 (line 11): replace "`typedef_names` keeps a `spelling` line per instance" with "`typedef_names` keeps a `spelling` line per instance the generated C defines (`Program::instances`) or another line spells (`Indexer::described` notes each in `_spelled_instances`), so an instance a walk made on its way to spec 8.5's limit gets none".
- `docs/build/editor-index.md` line 202 (`alias`): replace "Each instance of a generic struct adds its spelling" with "Each instance of a generic struct that the generated C defines, or that another line of the index spells, adds its spelling"; add after that sentence: "A check with errors generates no C, so there only the instances the other lines spell add theirs." Line 215 (`spelling`): replace "each instance of a generic struct that has an `alias` spelling" with "each instance of a generic struct that adds an `alias` spelling".
- `docs/build/queries.md` line 22: add after the sentence: "The instances a subject can name are those the index names ([Editor index](editor-index.md#the-editor-index)): those the generated C defines, and in a check with errors only those the index's other lines spell."
- `tests/CLAUDE.md`: in the sentence on `tests/errors/<name>/main.cove`, add "under a cap of 1 GiB of virtual memory for a cove without sanitizers (`MEMORY_CAP_KB`, which `capped` of `tests/project/lib.sh` applies to a project script's command)".
- `.agents/ssot/generics.md`, Known gaps, the third bullet (line 51): replace it with: "Types a program writes whose spelling doubles with each level, as a chain of typedefs `Pair<P, P>`, double in their C names and index lines too (user decision, 2026-12-24). An instance named only in an expression of a generic struct's member, as `sizeof(G<Pair<T, T>> *)` in an array's length, is registered by the backend level by level (`TypeOrder::collect_tag_deps`), not followed by `Instances::endless_generic`, so one growing that way still spells each level before spec 8.5's error (plan `instance-depth-through-fields`). A generic whose copies branch, `grow<T>` calling `grow<Pair<T, int>>` and `grow<Pair<int, T>>`, makes 2^k distinct copies by level k, which the checker's breadth-first walk of copies visits before it reaches spec 8.5's depth, so it runs out of memory (found 2026-12-24)." Then add the plan's choices under Plan choices: "Plan choices from plan `instance-depth-through-fields`, not the user's and open to change (2026-12-24): the backend checks an instance's fields depth-first before registering it (`Instances::endless_generic`), rather than the checker, which does not know the instances a copy's body names; the depth error is reported at the generic of the first instance found too deep."
- `.agents/ssot/editor-index.md`: add a section "## Plan choices of instance-depth-through-fields": "Not the user's; open to change (`plans/implemented/instance-depth-through-fields.md`, 2026-12-24): `spelling` and instance `alias` lines name only the instances the generated C defines (`Program::instances`) and those another line spells (`Indexer::_spelled_instances`), so none spells an instance a walk made on its way to spec 8.5's limit." Add a known gap: "With errors, the index names in its `spelling` and `alias` lines only the instances its other lines spell, so `cove query` does not find `Box<int>::get` for an instance only a copy makes; its note that the check found errors says the answers may be incomplete (plan `instance-depth-through-fields`)."

---

## Potential Challenges

- **`_endless` may rehash during the recursion.** Do not keep `known` across the recursive calls; write the answer with `_endless[type] = found`, as Internal Structure does.
- **`instance_fields` returns null while a generic's fields are not built.** In the backend every generic's fields are built, as `TypeOrder::visit_instance` dereferences the same call. `endless_generic` treats null as no fields.
- **`described` is `const` and called from `const` members** (`static_line`). Hence the two sets are `mutable`.
- **`ulimit -v` cannot cap a sanitized cove.** ASan reserves its shadow memory as virtual memory, so `MEMORY_CAP_KB` is empty under `make test-checked`, and only the release cove of `make test` is capped.
- **The cap must not fail a healthy row.** A release cove took under 400 MB of virtual memory on every `tests/errors` row (all 237 pass at 400,000 KB; at 300,000 KB one failed once). 1 GiB leaves room.

---

## Critical Files

- `src/backend/instances.cpp` lines 120–150 (`fits`, `register_instance`), 250–300 (`copy_name`), and `src/backend/instances.h` lines 220–250.
- `src/backend/emit_c.cpp` lines 230–310 (`TypeOrder::visit_instance`, `add_value_deps`), 405–425 (`note_instance`), 1569–1600 (`emit_program`, the `debug_names` move, the precedent for `Program::instances`).
- `src/sema/index.cpp` lines 1280–1325 (`typedef_names`), 2318–2330 (`described`), 2370–2395 (`_owners`, `_numbers`, `_numbered`, the precedent for noting while writing).
- `src/sema/types.cpp` lines 760–785 (`instance_fields`), 1069–1092 (`nests_too_deep`, `endless_instantiation`, `type_parts`, `holds_param`).
- `src/main.cpp` lines 755–785: `emit_program` runs only without errors, before `write_index`.
- `plans/implemented/finished-trait-answers.md`: `SemType::nesting`, the checker's report for copies, and its Implementation Notes on the index.
- `tests/run.sh` lines 86–125 and 570–585; `tests/project/lib.sh`; `tests/project/test_index.sh` lines 2023–2142.

---

## Non-Goals

- **Types a program writes whose spelling doubles** (user decision): their C names double too.
- **Instances named only in an expression of a member,** such as `sizeof(G<Pair<T, T>> *)` in an array's length. The backend registers those level by level through `collect_tag_deps`, not through fields, and following them needs a record of each struct's member expressions. Recorded as a known gap; the report asks the user.
- **Copies that branch.** `grow<T>` calling `grow<Pair<T, int>>` and `grow<Pair<int, T>>` still runs out of memory in the checker's breadth-first walk of copies (10 s, 2.7 GB before the cap). That walk is outside this plan's two problems. Recorded as a known gap; the report asks the user.
- **No change to the walk of copies or to trait answers:** they still make their instances. Only which of them the index names changes.

---

## Addendum: Measurements

Planning machine, release builds of `a2de6ed2`, each run under `ulimit -v` of 2–4 GB.

| Program | Command | Before | Prototype |
|---|---|---|---|
| field program (grid row 3) | `cove check`, `cove build`, `cove check --index` | `bad_alloc` after 44 s at 3.0 GB | 0.03–0.04 s, 91 MB |
| row 3 with the backend change alone | `cove check --index` | — | `bad_alloc` after 9 s |
| `generic_endless_doubling`, `_bound` | `cove check --index` | `bad_alloc` after 25 s at 2.0 GB | 0.03–0.04 s, 91 MB |
| decided doubling chain (row 5) | `cove check --index` | `bad_alloc` after 21 s at 1.9 GB | 0.03 s |
| branching fields (row 4's shape, in `main`) | all three | out of memory | 0.03 s |
| branching copies (Non-Goals) | `cove check` | `bad_alloc` after 10 s | unchanged |
| `sizeof` in a member's array length | `cove check` | — | `bad_alloc` after 14 s (Non-Goals) |
| `tests/std` | `cove check --tests --index`, median of 9, alternating | 3.025 s | 3.028 s; output identical |

On `tests/std`, the type table holds 206 concrete instances. The backend registers all 206, and the index's other lines spell 140 of them.

---

## Notes

[^budget]: Code lines, added and removed. `program.h` 1. `emit_c.cpp` 1. `instances.h` 2. `instances.cpp`: `endless_generic` 18, `register_instance` 5 for 1. `index.cpp`: the two sets 2, `note_spelled` 11, `described` 4 for 2, `typedef_names` 3 for 1. About 46 added and 4 removed. With the doc comments and blank lines, about 30 more added.

[^prototype]: A copy of the tree with both changes (`Program::instances`, `endless_generic`, `note_spelled` and the filter) passed `errors/*`, `diagnostics/*`, `run/*`, `project/test_index`, `test_query`, `test_vscode`, `test_impl_grid`, `test_generics`, `test_generic_impls`, `test_generic_bounds`, `test_builtin_impls`, `test_float_grid` and `api-docs` (543 checks), and `std debug` and `std --release` (740 tests each). It is not part of this plan; the implementation writes the code anew from the steps.

[^backend-not-checker]: The user's brief asked for the checker to find the error before anything spells the instances. The checker cannot see every instance the backend makes: the backend finds the instances a copy's body names while it prints the copy, and the checker records only a body's calls of generics (`CopyFacts::uses`). Following fields in the checker would need roots it does not have. Two other designs were rejected. One walks every generic struct from its own parameters at its definition, which would report a generic struct no program instantiates, a change to spec 8.5. The other walks every concrete instance in the type table, which misses `f<T>() { G<T> g; }` called as `f<int>()`, as `G<int>` is made only while printing. The backend's `register_instance` is the one place every instance passes through, and the walk runs there before any name is spelled. Grid rows 3 and 4 cover both cases. The report asks the user to accept this.

[^memo]: `endless_generic` puts null for a type before walking it, so a cycle, `G<T>` holding a `G<T> *`, ends. A type on the path to the deep instance gets that instance's generic when the walk returns through it. A type off that path keeps null, and its fields reach only instances that end or one on the path. When the backend later registers such an instance and follows its fields, `register_instance` meets the instance on the path, finds its generic in `_endless`, and stops there. So no instance deeper than one remembered as failing is registered or spelled. The error is reported once per generic, since diagnostics keep one error per file, offset and message.

[^errors]: Without errors, `Program::instances` holds every instance the old rule named: on `tests/std` all 206, with an identical index. With errors, `emit_program` does not run ([src/main.cpp:762](src/main.cpp#L762)), and the index names only what its other lines spell. These are the instances a user sees in hover, completion and answers, so a subject typed from them still resolves. Rejected: naming every instance but those a failed walk made. Deciding which instances a walk "made" needs bookkeeping in each walk that can be cut off, at least the walk of copies and the decided chains of spec 8.6, and undoing it where a later walk needs the same instance. Also rejected: lines that refer to an instance by an id. `cove query` would then have to match a typed subject against a graph of parts, with its tolerance for module paths and keywords, which is a larger change than this plan's two problems.

[^cap]: `ulimit -v` limits virtual memory, which ASan reserves by the terabyte for its shadow, so a sanitized cove cannot run under any cap that would stop a runaway. RSS limits (`ulimit -m`) are not enforced by Linux, and cgroups are not available in the Docker test stage. A 1 GiB cap leaves 2.5 times the most a release cove's virtual memory reached on an error row, and makes a doubling regression fail by `bad_alloc` in a few seconds, as the planning runs did at 1.5 GB in 4–9 s.

---

## Implementation Notes

- **The user's decisions (2026-12-24), given with the implementation run:** (1) the backend, in `register_instance`, finds the field-depth error, not the checker; this replaces the earlier "the checker checks instance depth through fields" (Note [^backend-not-checker] above). (2) A program with errors loses the `spelling` and `alias` lines of the instances only a copy names, a recorded gap. (3) Copies that branch (`grow<T>` calling `grow<Pair<T, int>>` and `grow<Pair<int, T>>`) stay a known gap here, for a small follow-up plan with its own timing. (4) An instance growing only through a member's expression (`char pad[sizeof(G<Pair<T, T>> *)]`) stays a known gap. (5) The 1 GiB memory cap applies to every `tests/errors` row. The ssot records them as the user's (`generics.md`, `editor-index.md`, `tests.md`); the plan's choice on the backend became decision (1), so only the depth-first order and the report at the first generic stay plan choices.
- **Step 6, the field program's check.** The plan's `lacks -q 'G<struct Pair' <<<"$out"` cannot hold: the index rightly spells the field `next`'s type twice, the generic's `decl` record `struct G<struct Pair<T, T>> *`, and the `member` line of `g.`'s completion, `struct G<struct Pair<int, int>> *`, one level, which is what completion shows. The test checks the grid's contract instead: no `spelling` line for `struct G<struct Pair…>` (`lacks -q '^spelling|struct G<struct Pair'`), and no instance two levels deep anywhere (`lacks -q 'Pair<struct Pair'`), which shows the walk's instances stay out.
- **`member` lines do not count as "another line".** `receiver_members` writes them after `alias_lines` has run, so an instance only a `member` line spells gets no `spelling` line, as `G<struct Pair<int, int>>` above, or `struct Other<int>`, the result of an unused method of `Box<int>`, in a program without errors. The latter is as before the plan (its type is made while the `member` lines are written), so no index changes; the docs (`docs/build/editor-index.md`) and the ssot gap say "`member` lines aside".
- **Tests' strength.** Each `fails` of the new `test_index.sh` block is followed by `[ "$status" -eq 1 ]`, as a cove that runs out of memory under the cap also fails, by `bad_alloc`'s abort, and may have printed the error first; without it the doubling rows passed on the old cove. The decided chain also checks the `spelling` line of `struct S<struct End>` (grid row 5). `capped` reads `${MEMORY_CAP_KB:-}`, so a script run by hand under `set -u` without tests/run.sh's variable still works.
- **`described`** keeps its `is_unknown` test (types.h) in place of the open-coded null-or-Unknown test it had; same meaning.
- **`queries.md`**: the sentence on the instances a subject can name goes after "Answers and notes name an instance with every module path…", not after line 22's sentence, which ends in a colon that opens its list.
- **Audit round 1, fix 1 (`Program::instances` only where the C is generated).** Invariant restored: `Program::instances` holds instances only when the generated C defines them, as its doc comment, the docs and the user's decision (2) say. `emit_program` assigned it before its own `error_count()` test, so after an error printing reported, spec 8.5's among them, the index still named every registered instance. The assignment now follows that test. Its one reader is `Indexer::typedef_names`; a check without errors gets the same set as before, and `write_debug_names` reads `debug_names`, not this.
- **Audit round 1, fix 2 (coverage of the defined instances).** No test pinned the half of the rule that names the instances the generated C defines: deleting `listed.insert(_program.instances…)` passed every targeted check. `test_index.sh` now checks a program without errors whose `Box<int>` only a copy names (its `spelling` and `alias` lines, and `cove query def 'Box<int>::get'`), and the same with the field program's error, which has no such line; the latter failed before fix 1.
- **After the final audit round, fix 1 (the note after a subject that names nothing).** Invariant restored: every query whose checks counted errors ends with the note that names each such check and says the answers may be incomplete, as the plan's [^errors] and the user's decision (2) assume. `cove query` returned `EXIT_COMPILE_ERROR` when `answer_query` failed, before the note loop, so a subject naming an instance the index left out got a flat "no declaration named" with no hedge. `run_query` now keeps `answer_query`'s result, prints the notes either way and returns 1 when it failed. The exit statuses stay as `docs/build/queries.md` gives them; only the notes are added on that path, which `queries.md` and `ARCHITECTURE.md` now say. The one other early return, with no index, already shows every check's diagnostics. `test_index.sh` checks the note and status 1 on `deep/copied_field.cove`.
- **After the final audit round, fix 2 (the wording of decision 2).** "A check with errors generates no C" over-claimed: an error found after the C is printed, as `-Werror` on an unused import, leaves the C, and its instances, in the index. The docs, the queries page and the ssot now say "a check whose errors stop the C, found before or while it is printed". This makes the recorded decision precise; it does not change it.
- **After the final audit round, fix 3 (no core file).** `check_error` and `capped` set `ulimit -Sc 0` in their subshell, so a cove that runs out of memory under the cap and aborts writes no core file of about 1 GiB.
