---
depends-on: [check-repeated-work, silent-wrong-results, c-questions-one-path, types-before-static-calls]
---

# Checker Context — Implementation Plan

## Overview

The type checker (`src/sema/check*.cpp`) types a file-scope declaration the first time anything asks for its type. It does so in the state of whoever asks: that code's module, function and statement. The first answer is kept, so an error, the generated C or the output of a program can depend on which declaration was checked first.

This plan puts that state into one struct, `Checker::Place`, held in one member, `_at`. A declaration that can be asked for ahead of its turn is always checked in its own place. An enum inside a function body, which the checker decides before any body today, is decided where it stands.

The change is in `src/sema/check*.cpp` and `check_internal.h`, with one new flag that name resolution sets in `src/parse/ast.h`.

**Size budget (hard), `src/`:** at most **310** added lines, and at most **60** more lines added than removed. All lines count: code, comments, blank lines and lines with only a brace. About 120 of the added lines only change `_module` to `_at.module` and the like. `## Verification` has the command. If a limit is passed, stop and report.[^size]

---

## Wrong Results Today

Each row was run with `build/release/cove` of the base branch, `feature/c-questions-one-path` at f3e99d2e. The programs are in `## Expected Behaviour`.

| # | What goes wrong | State that leaks |
|---|---|---|
| 1 | A false `'[]' … needs 'import std::slice;'` in a module that has the import (`q/A`) | module |
| 2 | The same error is missing in a module without the import, when its user has it (`q/B`) | module |
| 3 | The same false error for a struct's field, typed by another module's use of the struct | module |
| 4 | The same false error for a trait's function, typed by another module's impl | module |
| 5 | `sizeof(*head)` of an incomplete C struct passes `cove check` and fails in clang, as the user's headers define the struct | module |
| 6 | `typeof((v == w) ? 1 : 2) h` passes `cove check` and fails in clang, when a function above it uses `h` | statement |
| 7 | `typeof(helper()) h` with a static `helper` passes `cove check` and fails in clang, when a function above it uses `h` | function's place in place of the header's |
| 8 | A header prints `h` before the method its type calls, so clang fails, when `typeof(h) x` stands above `h` | header declaration |
| 9 | A false `cannot inline 'slow()'`, for a call in the type of a variable that an `[[inline]]` statement uses | inline statement |
| 10 | A clang builtin named without a call passes `cove check` and fails in clang, when a macro's argument uses the variable first | macro argument |
| 11 | `typeof(sizeof(__func__)) h` is printed with the name of the function that uses `h` first | function |
| 12 | A false "allowed only in a function body" for `auto same = v == w;` in a function, when an enum below it names `same` | statement missing |
| 13 | `auto got = n?.next;` fails in clang, when an enum below it names `got` | statement missing |
| 14 | `auto name = __func__;` holds the C name `b__bad`, not `bad`, when an enum below it names `name`. **The program runs and prints the wrong text.** | function missing |
| 15 | `enum E { A = sizeof(typeof(__func__)) }` has the size of the C name. **The program runs with the wrong value.** | function missing |
| 16 | A false `'[[inline]]' statement calls no Cove function it can inline`, when an enum below names the variable the statement declares | inline statement missing |

Rows 1 to 11 are file-scope declarations typed for someone else. Rows 12 to 16 come from `decide_enum_types`, which decides every enum of the program first. For an enum in a body it types the locals the enum names, before their function is checked.

---

## Architecture Decisions

### One struct says where the checker is

`Checker::Place` holds every member that describes where the expression being checked stands. `Checker::_at` is the only one. The separate members go.

The precedent for a scope that sets state and gives it back is `Instances::Scope` ([src/backend/instances.h:225](../src/backend/instances.h#L225)), and for a single field `StatementStart` ([src/parse/parser_internal.h:63](../src/parse/parser_internal.h#L63)). The name `Context` is not used, as `Module::c_context` has that type already.

| Field of `Place` | Member today |
|---|---|
| `module`, `constant`, `function`, `statement` | `_module`, `_constant`, `_function`, `_statement` |
| `in_header`, `in_initializer`, `in_inline_statement` | the same with `_` |
| `multi_value_call`, `misplaced_calls` | the same with `_` |
| `unread`, `macro_argument`, `called_by` | the same with `_` |
| `length_of`, `copy_args` | the same with `_` |
| `literal_beside_str`, `slice_conditionals` | the same with `_` |

### One way switches it

- **`Enter`** replaces the whole of `_at` until the end of its scope. Before it gives the old place back, it settles the waiting `?:`s of its own place.
- **`Scoped`** sets one field until the end of its scope. `Enter` uses it for `_at` itself.

A field that is not named when a place is entered has its default. So a new entry point cannot forget one, and a new field cannot leak.

No statement assigns to `_at` or a field of it outside these two classes, except `misplaced_calls++` and the calls that fill and empty the two lists.

### A declaration outside a body has its own place; one in a body is checked in its turn

| What is asked for | Where it is checked |
|---|---|
| A declaration at file scope, in an impl or in a trait | the place `place_of` builds from its group |
| The fields or enumerators of a type outside a body | `{.module = …}` of the module that writes it |
| Anything declared inside a function body | the present place, as its declaration comes before every use |

`DeclGroup::in_body` and `TagDecl::in_body` tell the two apart. Name resolution sets both from its `_in_function`.[^flag]

### An enum in a body is decided where it stands

`decide_enum_types` still registers every enum first. It then decides only the enums outside bodies. `TypeTable::decide_enum`, the hook that decides an open enum when its type is first made, stays set while the bodies are checked, so an enum in a body is decided at its own declaration. There the locals it names are already typed, and the function and statement are the right ones.

After the bodies, a second pass keeps the enumerators' values for the index and decides an enum that no check reached.

### Whether constants are placed is a phase, not a place

`note_static_use` and `header_declaration` read `_constant` to learn that the constants have no place yet (`place_constants`). With on-demand declarations in their own places, `_constant` no longer tells that. A member `_constants_placed`, set by `place_constants`, does.

### What stays a member

| Member | Why it is not in `Place` |
|---|---|
| `_jump_scopes`, `_label_scopes`, `_goto_scopes` | Only statements read them. A declaration checked on demand has none. |
| `_waiting_bounds`, `_constants_placed`, `_deciding_enums` | They say which phase of the check runs, for the whole program |
| `_inline_calls`, `_copy_facts`, `_copy_roots`, `_constants` and the memo tables | They are results |

`TypeTable::cut_off`, which `check_infer.cpp` saves and restores, is an answer of the type table, not a place. It stays as it is.

`spelling_module` stays. It answers which module's file holds a name, also for a part of another module's enumerator that a question writes. Its parameter becomes a `Loc`, so that it answers for declarations too.

---

## Internal Structure

**`src/sema/check_internal.h`**, before `class Checker`:

```cpp
/** Sets a field to a value until the end of the scope, then gives it its earlier value back. */
template <typename T> class Scoped {
public:
    Scoped(T &field, std::type_identity_t<T> value) : _field(field), _outer(std::exchange(field, std::move(value))) {}
    ~Scoped() { _field = std::move(_outer); }
    Scoped(const Scoped &) = delete;
    Scoped &operator=(const Scoped &) = delete;

private:
    T &_field;
    T _outer;
};
```

**In `Checker`, private:**

```cpp
/** Where the expression being checked stands. A field left out has the value it has outside every declaration. */
struct Place {
    const Module *module = nullptr;
    // … one field per row of the table above, each with the doc comment of the member it replaces
    int misplaced_calls = 0;
    std::vector<const Expr *> literal_beside_str;
    std::vector<Expr *> slice_conditionals;
};

/** Checks in `place` until the end of the scope, then settles the `?:`s that wait there and goes back. */
class Enter {
public:
    Enter(Checker &checker, Place place) : _checker(checker), _outer(checker._at, std::move(place)) {}
    ~Enter() { _checker.settle_conditionals(); }
    Enter(const Enter &) = delete;
    Enter &operator=(const Enter &) = delete;

private:
    Checker &_checker;
    Scoped<Place> _outer;
};
```

The destructor's body runs before `_outer` is destroyed, so the `?:`s are settled in the place that holds them.

**`src/sema/check.cpp`:**

```cpp
/** The place of `group`, declared at file scope, in an impl or in a trait, whoever asks for it first. */
Checker::Place Checker::place_of(const DeclGroup &group) {
    const Decl *decl = group.decls.empty() ? nullptr : group.decls.front();

    return {.module = spelling_module(group.loc),
            .constant = defined_constant(group),
            .in_header = decl != nullptr ? header_declaration(*decl) : nullptr,
            .in_initializer = decl != nullptr && decl->type->kind == TypeKind::Inferred};
}
```

`in_initializer` is true for an inferred type, as only the initializer gives it.

**A declaration that may stand in a body** (`decl_type`, `fields_of`, `enum_values`, `decide_enum`):

```cpp
std::optional<Enter> own;

if (!decl->group->in_body) {
    own.emplace(*this, place_of(*decl->group));
}
```

---

## Ordered Implementation Steps

0. **Keep the old compiler.** Before the first edit, run `make PROFILE=release` in the worktree and `cp build/release/cove build/release/cove-old`. In the same directory it finds the same `lib/`. Record the times of `## Verification` with it.

1. **Tests first.** Add the tests of `## Expected Behaviour`. Each fails with the old compiler, except the cases marked as already right.

2. **The flag.** In `src/parse/ast.h`, add `bool in_body = false;` to `DeclGroup` and `TagDecl`, documented as "Resolution: declared inside a function body, so it is checked in its turn there". In `src/sema/resolve.cpp`, set `group->in_body = _in_function;` as the first statement of `resolve_group`, and `tag->in_body = _in_function;` as the first statement of `resolve_tag`.

3. **`Place`, `Scoped` and `Enter`** in `check_internal.h`, as above. Include `<type_traits>` and `<utility>`. Move each member's doc comment to its field. Delete the members and add `Place _at;`. Replace `_module` with `_at.module` and so on in all `check*.cpp`. The names `_module`, `_function`, `_unread` and `_macro_argument` in `index.cpp`, `resolve.cpp`, `collect.cpp`, `module_names.cpp` and `unused_imports.cpp` belong to other classes: leave them.

4. **`spelling_module` takes a `const Loc &`.** Its five callers pass `path.loc()`. Update its doc comment.

5. **One call settles the `?:`s.** Add `settle_conditionals()`, which calls `report_literals_beside_str` and then `settle_slice_conditionals`. `check_stmt` and `~Enter` are its only callers. `check_module` no longer calls the two.

6. **Single fields.** Replace each save and restore with a `Scoped`:

    | Function | Field | Note |
    |---|---|---|
    | `check_unread` | `unread` | |
    | `call_type` | `called_by` | in a block around `check_expr(expr->lhs)` |
    | `call_type` | `macro_argument` | inside the `if` |
    | `check_expr_allowing` | `multi_value_call` | |
    | `check_array_length`, `constant_count` | `length_of` | in a block around the one call |
    | `constant_answer` | `module` | |
    | `check_stmt` | `statement`, `in_inline_statement` | for the whole function; drop `_in_inline_statement = false`, as a nested statement sets its own |
    | `check_default` | `in_header`, null | from before `check_expr(value)` to the end |
    | `check_group` | `in_header` and `in_initializer` | in a block around `check_initializer` |
    | `check_tag` | `in_header`, null | in a block around the loop over the members |

    `check_group` no longer computes `in_header` or restores it. `place_of` gives it for a group outside a body, and it is null in a body.

7. **Whole places.** Put an `Enter` in each of these:

    | Function | Place |
    |---|---|
    | `check_constants`, per constant | `place_of(*group)` |
    | `check_module`, per item of a trait | `place_of(*item)` |
    | `check_definitions`, around `reject_inline_attribute` and `check_group` | `place_of(*group)` |
    | `check_definitions`, per body | `{.module = spelling_module(group->loc), .function = decl}` |
    | `decl_type`, once the memo and the cycle are ruled out | `place_of(*decl->group)`, unless `in_body` |
    | `fields_of`, in the `NotBuilt` branch | `{.module = spelling_module(tag.def->loc)}`, unless `in_body` |
    | `enum_values`, once the memo is ruled out | `{.module = spelling_module(tag.loc)}`, unless `in_body` |
    | `decide_enum`, once the enum is taken from the open ones | `{.module = spelling_module(tag.def->loc)}`, unless `in_body` |
    | `object_value`, around `constant_value(object.init->expr)` | `place_of(*object.group)` with `length_of` and `copy_args` copied from `_at`, unless `in_body` |
    | `check_impls`, per impl | `{.module = impl.module}` |
    | `lower_trait_arguments`, per impl and per module, and the closure in `check_bounds` | `{.module = …}` |
    | `check_copy_needs`, per root | `{.module = spelling_module(root.loc)}` |
    | `broken_need`, around the `static_assert`'s `constant_value` | `{.module = spelling_module(need.loc), .copy_args = &substitution}` |

    In `decl_type`, end the scope before `return view(result)`: the result is kept as the declaration's own module reads it, and returned as the asking module does. Drop the exchange of `_constant` there and shorten its comment. In `object_value`, `length_of` and `copy_args` go along because they belong to the question, not to the place; its memo's key and rules read them from the asking place, as today.

8. **The phase of the constants.** Add `bool _constants_placed = false;`. `place_constants` sets it after its first loop.
    - `header_declaration`: replace `sym != _constant` with `_constants_placed`.
    - `note_static_use`: replace `_constant != nullptr` in `waits` with `!_constants_placed`.

9. **Enums.** In `check_constant.cpp`:
    - `_open_enums` becomes a `std::unordered_set<TagInfo *>`. The registering loop needs no module.
    - Split the second loop out as `decide_enums(bool in_body)`: for each enum with a body whose `in_body` equals the parameter, enter `{.module = module.get()}`, call `lower_tag` and `keep_enum_values`.
    - `decide_enum_types` registers, sets the hook, calls `decide_enums(false)`, then sets `_deciding_enums`, which starts as true, to false. It no longer clears the hook.
    - `check_types` calls `checker.decide_enums(true)` directly after the loop over `check_module`, then sets `program.types.decide_enum = nullptr`.
    - `object_value`: replace `_open_enums.empty()` with `!_deciding_enums`. An enum in a body that is still open cannot give a file-scope constant a type later.

10. **Check the invariants** of `## Verification`, then compare the output of the old and new compilers.

11. **Documents**, as `## Documentation Impact` says.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/parse/ast.h`, `src/sema/resolve.cpp` |
| Modify | `src/sema/check_internal.h`, `check.cpp`, `check_compose.cpp`, `check_constant.cpp`, `check_copies.cpp`, `check_defer.cpp`, `check_exact.cpp`, `check_expr.cpp`, `check_impl.cpp`, `check_inline.cpp`, `check_macros.cpp`, `check_results.cpp`, `check_type.cpp` (all in `src/sema/`) |
| Modify | `src/sema/types.h` (the comment of `decide_enum`) |
| Create | `tests/diagnostics/declaration_places/` (`main.cove`, `lib.cove`, `slices.cove`, `user.cove`, `without.cove`, `d.h`, `full.h`, `m.h`, `expected.txt`) |
| Create | `tests/run/declaration_places/` (`main.cove`, `lib.cove`, `expected.txt`) |
| Modify | `ARCHITECTURE.md`, `.agents/ssot/enum-types.md`, `.agents/ssot/checked-names.md`, `.agents/ssot/array-slices.md` |

---

## Expected Behaviour

All cases are testable. The sources below are the probes that gave today's results; merge them into the two tests, with names that do not clash. `slices.cove` holds `int data[3] = { 1, 2, 3 };` and `Slice<int> g(void) { return data; }`.

### `tests/diagnostics/declaration_places`

The user comes first in each case: modules are checked in the order they are loaded, the importer before what it imports. Four modules give the two directions:

| Module | `import std::slice;` | Uses |
|---|---|---|
| `main.cove` | no | `lib`, `user` |
| `lib.cove` | yes | |
| `user.cove` | yes | `without` |
| `without.cove` | no | |

| Row | Declaration | First user | Expected |
|---|---|---|---|
| 1 | `typeof(g()[0]) h;` in `lib` | `main` uses `h` | no error |
| 2 | `typeof(g()[0]) h;` in `without` | `user` uses `h` | `'[]' on 'struct Slice<int>' needs 'import std::slice;'` at `without`'s line |
| 3 | `struct Rec { typeof(data[0:2][0]) x; };` in `lib` | `main` reads `r.x` | no import error; the error of spec 7.4 it hides is not shown here[^types-header] |
| 4 | `trait Show { int show(typeof(g()[0]) x); }` in `lib` | `main` has `impl Show for Point` | no error |
| 5 | `typeof(mk()) head;` and `typeof(sizeof(*head)) size;` in `without`, whose `d.h` only declares `struct node` | `user`, whose `full.h` defines it, uses `size` | `'struct node' is incomplete here: …` at `size`'s line |
| 6 | `typeof((v == w) ? 1 : 2) h = 1;`, `float<4> v, w` at file scope | a function above it | `this vector or matrix operation stores a value in a temporary, so it is allowed only in a function body` |
| 7 | `static int helper(void)`, `typeof(helper()) h = 4;` | a function above them | `'helper' is static in its module, but the module's header prints it in the declaration of 'h'` |
| 7b | the same in `lib`, with `typeof(h) x;` in `main` | `x` | the same error, naming `h` and not `x` |
| 9 | `int slow(int n, ...)`, `typeof(slow(1)) h = 4;` | `[[inline]] int n = one() + h;` with `inline int one(void)` | no error |
| 10 | `typeof(sizeof(__builtin_popcount)) h = 4;` | `ID(h)`, with `#define ID(x) (x)` in `m.h` | `'__builtin_popcount' is a clang builtin, which must be called` |

### `tests/run/declaration_places`

| Row | Program | Expected |
|---|---|---|
| 8 | `typeof(h) x;` above `typeof(p.get()) h = 4;`, `struct Pair p;` and the impl with `get` | compiles and runs |
| 12 | `auto same = v == w; enum Size { SAME = sizeof(same) };` | `SAME` is 1 |
| 13 | `auto got = n?.next; enum Size { GOT = sizeof(got) };` with `struct Node *n = nullptr;` | `GOT` is 8 |
| 14 | in `lib`: `int bad(void) { auto name = __func__; enum E { A = sizeof(name) }; …` prints `name` | prints `bad`, not `lib__bad` |
| 15 | in `lib`: `enum E { A = sizeof(typeof(__func__)) };` in `bad` | `A` equals `sizeof(typeof(__func__))` beside it, 4 |
| 16 | `[[inline]] auto k = one(1); enum F { B = sizeof(k) };` with `inline int one(int a)` | compiles; `B` is 4 |
| — | an enum in a deferred statement, and one in a struct in a body | values as today |

Row 11 is not tested: at file scope `__func__` has no function, and clang warns of it, as it does today when `h` stands above its user.

### Intended changes elsewhere

- An error in the values of an enum inside a body is reported with the errors of that body, in order, and no longer before every other error of the check. In a test's `expected.txt` only the order of lines may change. `tests/diagnostics/enum_underlying_asked` and `enum_types` are the likely ones.
- An error about a waiting `?:` in a function's signature comes before the errors of its body.

---

## Verification

**Size**, against the commit the branch starts from:

```sh
git diff --numstat <base>...feature/checker-context -- src |
    awk '{ a += $1; d += $2 } END { print "added", a, "net", a - d }'
```

Added is at most 310, net at most 60.

**Invariants:**

- `grep -nE '\b_(constant|in_header|in_initializer|multi_value_call|statement|in_inline_statement|called_by|length_of|copy_args|misplaced_calls)\b' src/sema/check*` finds nothing, and neither does the same for `_module`, `_function`, `_unread`, `_macro_argument`, `_literal_beside_str` and `_slice_conditionals`.
- `grep -nE '_at(\.[a-z_]+)? = ' src/sema/check*` finds nothing.
- `grep -n 'std::exchange' src/sema/check*` finds `Scoped`, the loops that exchange `changed`, the two that empty a list of `?:`s, `cut_off`, `question.blocking` and the cast's initializer, and nothing else.

**Same output.** For each `tests/run/*/main.cove` and `tests/diagnostics/*/main.cove`, with the test's `flags` file, run in the test's directory with `cove-old` and `cove`, each with its own `XDG_CACHE_HOME`:

- `emit -d <out>`, then `diff -r` of the two directories and `diff` of the two stderr texts;
- `check --index`, then `diff` of the two outputs.

Do the same once for a copy of `tests/std` with `cove check --tests --index`. Only the intended changes above may differ. Read each difference; one that this plan does not name is a defect until it is explained.

**Time.** On a copy of `tests/std`, with nothing else running, take the median of 5 warm runs of `cove check --tests` with each compiler. The new median is at most 3 % above the old.

**Targeted checks:**

```sh
make test ONLY='run/* diagnostics/* errors/* project/test_enum_types project/test_index* project/test_mocks project/test_cove_test project/test_check project/test_query project/test_extract project/test_vscode'
```

`make lint` for the changed sources.

---

## Documentation Impact

No language rule changes: every new error is one the spec already gives, so the spec, the tour and `docs/` stay as they are.

- **`ARCHITECTURE.md`, item 4:** add a short paragraph on `Place`, `Enter` and `in_body`. Replace `Checker::_constant` and `Checker::_in_header` with the fields. Say that an enum in a body is decided at its declaration.
- **`.agents/ssot/enum-types.md`, Plan choices:** "Every Cove enum with a body is decided in module order before the modules are checked" holds only for enums outside bodies now. Say when the others are decided and why (rows 12 to 16). No gap entry closes: the wrong results above were not recorded. The first known gap stays.
- **`.agents/ssot/checked-names.md`:** add the plan choice that a declaration outside a body is checked in its own place, whoever asks first, and that new state about where the checker is goes into `Place`.
- **`.agents/ssot/array-slices.md`, Known gaps:** add the slice `?:` in a `constexpr` object's `sizeof`, as `## Non-Goals` describes it.

---

## Potential Challenges

- **Two branches below change nearby lines.**
    - `feature/types-before-static-calls` adds lines to `TagDecl`'s neighbours in `src/parse/ast.h` and to `resolve.cpp`, but not to the first statements of `resolve_group` or `resolve_tag`.
    - `feature/silent-wrong-results` changes `MacroQuestion` in `check_internal.h`, and `macro_call_type` and `initializer_answer` in `check_macros.cpp`, where `_module` and `_macro_argument` are renamed here. In a conflict, take its lines and rename in them. It also adds to `resolve.cpp`.
- **`_at.module` is null outside every place.** The passes after the bodies ran with the last module left over. `check_inline_calls` and `check_c_names` read no module but through `view`, which returns the type unchanged for null, so a declaration's type is then as its own module reads it. That is the meaning `check_c_name` wants. `view_in` also records owners in `Program::c_tag_owners`, which today gains entries for the last module. If the comparison shows a changed `#include`, that is the cause; report it as a further intended change.
- **A second conversion of a settled `?:`.** `decl_type` of an inferred type now settles its `?:` before `check_group` converts the initializer to that same type. The second conversion must change nothing. `tests/run/sub_slices` and `slice_conversions` cover it.
- **`std::optional<Enter>`** must be destroyed before `view(result)` in `decl_type`: call `own.reset()`.

---

## Critical Files

- [src/sema/check_internal.h:778](../src/sema/check_internal.h#L778) — the members today, to line 895
- [src/sema/check.cpp:22](../src/sema/check.cpp#L22) — `check_constants`, `check_module`, `check_definitions`, `check_group`, `header_declaration`
- [src/sema/check_type.cpp:534](../src/sema/check_type.cpp#L534) — `decl_type`, and `fields_of` below it
- [src/sema/check_constant.cpp:858](../src/sema/check_constant.cpp#L858) — `enum_values`; `decide_enum_types` and `decide_enum` from line 986
- [src/sema/check_inline.cpp:170](../src/sema/check_inline.cpp#L170) — `note_static_use`
- [src/backend/instances.h:225](../src/backend/instances.h#L225) and [src/parse/parser_internal.h:63](../src/parse/parser_internal.h#L63) — the precedents
- `.agents/ssot/enum-types.md`, `tests/CLAUDE.md`

---

## Non-Goals

- **Enum values typed by the checker itself** (report 3.6). This plan makes it possible. The order of impls and file-scope enums stays.
- **One lowering of types** (report 3.5), which waits for its design study.
- **Dropping `spelling_module` for C names.** It is a lookup by file, not state.
- **`constexpr int k = sizeof(1 ? a : b)` with a `Slice<int>` and a `Slice<const int>`** passes `cove check` and fails in clang, as the types header lacks the instance's definition. It fails in every order of checking, so it is another defect. Record it in `.agents/ssot/array-slices.md`, Known gaps, in step 11.

---

## Notes

[^size]: The base has 166 uses of the members in `check*.cpp`; about 45 of those lines disappear and 120 are renamed. New lines: `Place` with the moved comments 50, `Scoped` and `Enter` 34, `place_of` 12, the places entered 45, enums and phases 25, the flag 6. Lines that go, besides the renamed ones: the members and their comments 50, saves, restores and their comments 60. No prototype was built, so the estimate has a margin of about 20 lines.

[^flag]: A symbol does not tell the two apart. `Decl::sym` is null for a local, but also for a trait's function and a struct's member, and a tag without a name has no symbol at file scope either. A place kept with each local declaration, its function and statement, was considered for rows 12 to 16. Deciding the enum in its turn needs nothing kept, and is the order the reader sees.

[^types-header]: A struct's field cannot name a function or variable in its type: the types header comes before both (spec 7.4). `emit` reports that while it writes the C, which it does only when the check found no error. The test has other errors, so its `expected.txt` holds no line for row 3. Alone, the program goes from the false import error to the two errors of spec 7.4 that it gets today when `main` does not use the struct.

---

## Implementation Notes

- **`Enter` takes `in_body`.** The plan's `std::optional<Enter>` with an `if` around it would have stood at five places (`decl_type`, `fields_of`, `enum_values`, `decide_enum`, `object_value`). `Enter` has a third parameter, `in_body`, instead, which leaves the present place alone, so the rule is written once. `decl_type` reads the asking module before it enters and returns `view_in(asking, result)`, so its scope need not end early.
- **`check_tag` decides a body's enum before its values are checked.** The plan left the moment within the declaration open. Checked first, `enum { A = 1, B = sizeof(typeof(table[A])) }` would decide the enum while `table[A]` is being typed, and lose its underlying type. `check_tag` asks for the type through `lower_tag`, as it does for a struct's fields, so a body's enum goes through the same two steps, in the same order, as one outside.
- **One test held a leak.** In `tests/diagnostics/member_macro_calls`, `int typed(typeof(gq.at) x)` names the static `gq`, which is row 7's error; a function above it asked for the type first and hid it. `typed` is `static` now, which is not what the test is about, and only a column of its `expected.txt` changed.
- **The slice `?:` gap has another cause than the plan says.** `constexpr int k = sizeof(1 ? a : b);` fails as the conversion prints a compound literal whose initializer is not constant at file scope, not for lack of a definition. The gap in `array-slices.md` says so.
- **An initializer's designators are not header text (audit round 1).** The rule: while an initializer is checked, `in_header` stays set only for a `constexpr`, whose initializer the header prints. `check_group` applied it, but `decl_type`, which types a designator's index to complete an array's length, did not, so `int a[] = { [sizeof(key)] = 1 };` with a static `key` got row 7's error. The base compiler gave it too when no use stood above the array. `initializer_header` holds the rule now, and both read it; they are the only two places that check an initializer of a declaration outside a body, an inferred type's apart, which `report_repeated_tag` refuses in a header unless it is a `constexpr`'s.
- **Measured against the base compiler.** The C, the diagnostics and the index of every program of `tests/run`, `tests/diagnostics` and `tests/errors` are the same but for this plan's two tests, and so is the index of `tests/std`. `cove check --tests` on a copy of `tests/std`, 9 warm runs each, alternating, at a load of about 2.4 to 3: median 1.09 s with both.
