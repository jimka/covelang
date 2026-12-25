# Silent Wrong Results — Implementation Plan

## Overview

This plan fixes six places where Cove gives a wrong answer today, several of them without a message, and corrects notes that are out of date. None needs a restructuring. They come from section 2 of [research/compiler-simplification.md](../research/compiler-simplification.md); each was run again for this plan.

1. A function-like macro's call gets the type of a header's name although a local of that name is what C reads ([src/sema/check_macros.cpp:221](../src/sema/check_macros.cpp#L221)).
2. `m::limit` reads a local named `limit` ([src/sema/resolve.cpp:741](../src/sema/resolve.cpp#L741)). It becomes an error.
3. `x, n = f();` may assign to a `const` in a generic's copy ([src/sema/check_results.cpp:199](../src/sema/check_results.cpp#L199)).
4. The value of a `constexpr` object is computed again at each use, so a chain of constants takes exponential time ([src/sema/check_constant.cpp:619](../src/sema/check_constant.cpp#L619)).
5. A macro argument that the parser tries and drops still appears in the editor index ([src/parse/parse_expr.cpp:568](../src/parse/parse_expr.cpp#L568)).
6. Go to Implementation finds no impl on a typedef of a vector or built-in type ([editors/vscode/navigation.js:122](../editors/vscode/navigation.js#L122)).

**Size budget (hard), added lines**, a changed line counting as one, by the commands in Verification:

| | Code | With comments and blank lines |
|---|---|---|
| `src/` | **115** | **175** |
| `editors/vscode/` | **6** | **10** |

About 40 lines of `src/` are removed or moved as well, so the net growth is about 75 lines of code.[^size] If a count passes its limit, stop and report.

---

## Architecture Decisions

### A question's C is written by the question itself

A *question* is a small piece of C that Cove gives to libclang to learn how C reads something. `MacroQuestion` collects what it needs: tag declarations, stand-ins for arguments, and `locals`, the stand-in declarations of the locals an expansion names. Today four places write the function around the probe by hand, and `macro_call_type` leaves `locals` out.

`MacroQuestion` gets one function, `in_function`, that writes the whole text: `head()`, the function's first line, `locals`, then the body. These four use it, and none reads `question.locals` itself any more:

| Writer today | After |
|---|---|
| `value_snippet` (check_macros.cpp:19) | takes the question instead of the locals' text, and calls `in_function` |
| `ask_statement`, the lambda in `macro_call_type` (:233) | calls `in_function` |
| `initializer_answer` (:394) | calls `in_function` |
| `constant_answer` (check_constant.cpp:551) | calls `in_function` |

The text of a question without locals does not change by a byte. `macro_member` (check_type.cpp:893) and `CReader::macro_call` (c_headers.cpp:5349) have no `MacroQuestion` and stay as they are.[^frame]

### A local without a stand-in blocks the answer only if C may have read it

Some locals cannot be declared to libclang, such as one whose type is a type parameter `T`. Such a local is left out of the question. The answer still holds when C gives a value and its `references` (the C declarations the question reached) do not include the local's name: the name was then a member or a variable of the macro's own. Otherwise the answer is the local's reason, "cannot tell".[^left-out]

With `T n` as a local, `extern long n;` in the header and `struct box { int n; };`:

| Macro | C's answer without the local | Result |
|---|---|---|
| `#define LEN(p) ((p)->n)` | `int`, no reference to `n` | `int`, as today |
| `#define PICK(i) ((i) ? n : n)` | `long`, references `n` | cannot tell: `the expansion of 'PICK' names 'n', whose type depends on 'T'` |
| `#define CUR(i) (cur[i])`, with `T *cur` and no `cur` in C | an error | cannot tell, with the same kind of reason |

`macro_call_type` and `expansion_type` (object-like macros) both use this rule, through one helper. Constant and initializer questions stay stricter: any blocked local stops them, as today.

### `m::name` hidden by a local is an error

Decided by the user on 2026-12-25: an error that names the local, never a rename in the generated C.

`m::name` for a C name prints as `name`. The error is given where that printed `name` would mean the local, so the rule follows the generated C. `bind_c_name` reports it, the one place that drops `m::`. It serves values, callees and types.

| Use, with the local | Generated C reads | Result |
|---|---|---|
| `m::limit`, `int limit` | the local | error |
| `m::fn(1)` or `(m::fn)(1)`, `int fn` | the local | error |
| `m::num x`, a C typedef `num`, `int num` | the local | error |
| `int limit = m::limit;` | itself, not yet set | error |
| `m::ID(m::limit)`, `int limit`, a value or type argument | the local | error, at the argument |
| `m::limit` in the body of a generic, `T limit` | the local, in each copy | one error, in the body |
| `m::limit` after `DECLARE_COUNTER(limit);` | the name the macro declares | error |
| `m::TWICE(2)`, a function-like macro, `int TWICE` | the macro | accepted |
| `m::OBJ`, an object-like macro, `int OBJ` | the macro | only today's error at the local: `'OBJ' cannot be a local …` |
| `m::VIA(1)`, whose expansion names `limit`, `int limit` | the local, inside the macro | accepted, as `VIA(1)` is[^expansion] |
| `m::STR(m::limit)`, an argument C looks nothing up in | the argument's text | accepted |
| `m::counter`, after `extern int counter;` in the block | the same C object | accepted |
| `m::num x` in `g<num>(…)` | the header's type; a type parameter is not printed | accepted |
| `m::limit`, a block-scope `struct limit { … }` | the header's name; C keeps tags apart | accepted |
| `m::limit` before `int limit` in the block, or after its block ends | the header's name | accepted |
| `int g(int LOW, int x = m::LOW)`, an enumerator `LOW` | the default's value is printed, no name | accepted |

The message, at `m::name`, with an example:

```text
'm::limit' names the C name 'limit', but the generated C would read the local 'limit' declared on line 3: rename the local (spec 2.5)
```

### Destructuring assignment records what it assigns to

`note_assigned` records that a generic's body assigns to a value holding a `T`, so that a copy with a `const` type is rejected (spec 8.4). `=` calls it. `check_destructuring_assignment` calls it too, for each target that is not `_`, at the target's place. No helper is added.[^stored]

### The value of a `constexpr` object is kept

A new `Checker::object_value` computes and keeps the value of one `constexpr` object, as `enum_values` keeps an enum's ([src/sema/check_constant.cpp:800](../src/sema/check_constant.cpp#L800), the precedent). `named_constant` calls it.

Two members change what an initializer gives, so they decide what is kept:

- `_length_of`, set while an array's length is computed: macros are then asked about differently, and in a deferred statement they have no value. The kept value's key therefore holds the object, whether `_length_of` is set, and whether that array is in a deferred statement.
- `_copy_args`, set in a copy's `static_assert`: `sizeof` may then be 0. While it is set, nothing is read from the kept values and nothing is kept.

A value is kept when it is `Known`, or when no enum is still open (`_open_enums` is empty). An enum's constants have no integer type while the enum is open, so a "no value" from then may change later.

A cycle, `constexpr int A = B + 1; constexpr int B = A + 1;`, needs no rule of its own beyond today's `_constants_in_progress`. An object that is met again while it is being evaluated gives `None`, the state for "no constant", and is not kept for that inner use. Every object on a cycle is `None` from wherever it is asked, so what is kept for the others is right.[^cycle]

### A trial parse removes what it made

`Parser::parses_as` tries an argument in a copy of the parser. The copy writes into the module's own `Ast` and its `type_words`. Both go back to their earlier size after the trial, with `Ast::drop_nodes_after`, which `parse_group_bodies` uses for the same purpose ([src/parse/parser.cpp:63](../src/parse/parser.cpp#L63), the precedent).[^trial]

### Go to Implementation reads the `alias` lines

The index already says which impls each typedef reaches: its `alias` lines, which `cove query impls` and hover read. `implementation` in `navigation.js` reads `index.aliases` too. No line of `src/` and no index line changes.[^alias]

---

## Internal Structure

`src/sema/check_internal.h`, in `MacroQuestion`; `value_snippet`'s declaration moves below the struct:

```cpp
/** The question's C: its head, then the function `name` taking `parameters`, its locals first, then `body`. */
std::string in_function(const std::string &name, const std::string &parameters, const std::string &body) const {
    return head() + "void " + name + "(" + parameters + ") {\n" + locals + body + "}\n";
}

std::string value_snippet(const std::string &text, const MacroQuestion &question = {},
                          const std::string &parameters = "void");
```

`src/sema/check_macros.cpp`, the shared rule, in the unnamed namespace:

```cpp
/**
 * Why `answer` does not tell about a use of the macro `path`: null when nothing blocked `question`, or when only locals
 * without a stand-in did and C gave a value without looking one of the expansion's locals up.
 */
const SemType *blocking_local(const NamePath &path, const MacroQuestion &question, const MacroAnswer &answer) {
    auto looked_up = [&](const auto &named) {
        return std::ranges::find(answer.references, named.first) != answer.references.end();
    };
    bool told = answer.value != nullptr && std::ranges::none_of(path.expansion_locals, looked_up);

    return told ? nullptr : question.blocking;
}
```

`src/sema/check_constant.cpp`:

```cpp
ConstantValue Checker::object_value(const Decl &object) {
    std::tuple asked{&object, _length_of != nullptr, _length_of != nullptr && _length_of->in_defer};
    auto kept = _object_values.find(asked);

    if (_copy_args == nullptr && kept != _object_values.end()) {
        return kept->second;
    }

    if (!_constants_in_progress.insert(&object).second) {
        return {};
    }

    // … today's evaluation from named_constant, its two returns made one `value` …

    if (_copy_args == nullptr && (value.state == State::Known || _open_enums.empty())) {
        _object_values.emplace(asked, value);
    }

    return value;
}
```

with `std::map<std::tuple<const Decl *, bool, bool>, ConstantValue> _object_values;` beside `_enum_values`.

---

## Ordered Implementation Steps

Before step 1, build the base and keep its binary for the comparison in Verification: `make PROFILE=release`, then `cp build/release/cove build/release/cove.base`.

Each of steps 1 to 6 is a commit of its own code, with its tests; its documents follow the commit layout of `/implement`.

### 1. Locals in a macro call's questions

1. In `src/sema/check_internal.h`, add `MacroQuestion::in_function`, and change and move `value_snippet`'s declaration, as above. Include nothing new.
2. In `src/sema/check_macros.cpp`, make `value_snippet` return `question.in_function("__cove_value__", parameters, <the three probe lines>)`. Its callers with one argument stay.
3. In `macro_call_type`:
    - Keep `question.blocking` after `macro_use_text` in `by_argument`. Then call `declare_expansion_locals(call->lhs->name, question)`.
    - Return early without a reader by `question.blocking`, as today.
    - Remove `head`. `ask_statement` asks `question.in_function("__cove_stmt__", parameters, "    " + body + ";\n")`. The value question is `value_snippet(text, question, parameters)`.
    - After the answer, set `blocking` to `by_argument` when that is not null, else to `blocking_local(call->lhs->name, question, answer)`. The rest of the function reads `blocking` as today.
4. In `expansion_type`, remove the early return for `question.blocking`; without a reader return `question.blocking` when set, else the unknown type. After the answer, return `blocking_local(path, question, answer)` when it is not null, before `expr->addressable` and `expr->null_pointer` are set. Pass `question` to `value_snippet`.
5. In `initializer_answer` and in `constant_answer` (`src/sema/check_constant.cpp`), use `in_function` with `void`.
6. Update the doc comments of `macro_call_type`, `expansion_type` and `declare_expansion_local`: a local without a stand-in is left out, and what that means for the answer.
7. Check: `grep -rn '\.locals' src/sema` shows `question.locals` only in `declare_expansion_local`, in `in_function`'s struct and in the `reads` line of `length_operand`; `grep -rn '"void __cove_' src/sema/check_macros.cpp src/sema/check_constant.cpp` finds nothing.
8. Tests: the rows of Expected Behaviour, in `tests/run/macro_calls` (values) and `tests/diagnostics/macro_calls` (messages). Use names of their own in `shapes.h`, such as `extern long width;`, since `n` is used all over both files.

### 2. `m::name` hidden by a local

All in `src/sema/resolve.cpp`.

1. Take the lookup `declared != _declared_uses.end() ? &declared->second : find_local(…)` out of `resolve_value_name` into `const LocalRef *local_at(const Ident &name) const`, keyed by `name.loc.offset`. `_declared_uses` holds the names in a declaring macro's own arguments, as in `DEF(limit, m::limit)`.
2. Take the lambdas `ordinary` and `linked` out of `redeclares` into static members `is_ordinary` and `has_linkage` over a `LocalRef`. `redeclares` calls them.
3. Extend `declared_line` to a `c_name` local (`ref.c_name->line`), the name a macro's statement declares.
4. Add a member `bool _in_default = false;`. `resolve_params` sets it around `resolve_initializer(param.default_value)`, with its comment: a default prints as its value, so no local captures a name in it.
5. Add `reject_hidden_by_local(const Loc &loc, const std::string &spelling, const NamePath &path)`. It returns at once when `path.c_decl` is null or a macro, `_in_default` is true, or `_printed` is `Printed::Nowhere`. Else it takes `local_at(path.segments[0])` and reports the error when that local is ordinary or has a `c_name`, and does not have linkage. A `c_name` local of kind `CKind::Function` has linkage: say so in `has_linkage`.
6. Call it in `bind_c_name` after `path.c_decl` is set, when `through != nullptr`, with the `loc` and `spelling` kept there from before `m::` is dropped. The name stays bound, so no second error follows.
7. Test: a new `tests/diagnostics/c_name_hidden_by_local/` with `names.h`, `m.cove` (which holds `import c "names.h";`, then `export c "names.h";`), `main.cove` and `expected.txt`. `main.cove` holds one line per row of the decision's table, the accepted ones too. Put the `OBJ` row's existing message in `expected.txt`.

### 3. Destructuring assignment

1. In `check_destructuring_assignment`, after `reject_lane_group_operation(targets[i], "=");`, add `note_assigned(target, targets[i]->loc);`.
2. Test: add to `tests/diagnostics/const_type_arguments/main.cove` a generic that assigns by destructuring, with a `T` target and a `Box<T>` member target, and its calls with `const int` in `main`. Lines added in `main` move the later lines, so update their numbers in `expected.txt`.

### 4. Kept constant values

1. Add `object_value` and `_object_values` as above, in `check_internal.h` and `check_constant.cpp`; `named_constant` returns `object_value(*decl)` when `constexpr_object` gives one. Include `<map>` and `<tuple>` where missing.
2. The doc comment of `object_value` states the key and the two cases where nothing is kept.
3. Test: in `tests/run/file_scope_later_constants/main.cove`, a chain of 10 constants, each the `^` of the one before nine times (which gives its value back), the last used as an array's length. Without the change it needs about 3.5 billion evaluations.

### 5. Trial parses

1. In `Parser::parses_as`, take `_ast.node_counts()` and `_type_words.size()` before the `try`, and after it call `_ast.drop_nodes_after(…)` and `_type_words.resize(…)`. Nothing that outlives the function points to the dropped nodes: the copy's result is its cursor and its diagnostics.
2. Extend its doc comment by that: the copy's nodes and type words are dropped.
3. Test: in `tests/project/test_index.sh`, the program under Expected Behaviour; no index line may name `a` at line 4.

### 6. Go to Implementation

1. In `implementation` of `editors/vscode/navigation.js`, for each index, take `new Set((index.aliases.get(placeKey(target)) ?? []).map(placeKey))`, and accept an impl whose `placeKey(impl)` is in the set, beside the two tests there. Update the function's doc comment: a typedef's impls also come from its `alias` lines.
2. In `docs/editors/checking-and-navigation.md:120`, say "for a struct, union or enum, or a typedef, also one of a built-in or vector type".
3. Test: in the navigation part of `tests/project/test_vscode.sh`, a small file of its own with `typedef float<3> Vec3;` and `impl Vec3 { … }`, checked and added to `navStore`, so that the places other rows expect do not move.

### 7. Notes and documents

1. Do Documentation Impact.
2. Edit the gap entries:

| File, entry | Edit |
|---|---|
| `.agents/ssot/macro-calls.md`, "A value question about a function-like macro's call does not declare the locals …" | remove; add to the decisions: the rule for a local without a stand-in |
| `.agents/ssot/re-exports.md`, "`m::name` for a C name prints as `name` …" | remove; add the user's decision of 2026-12-25 with the plan's choices for macros, `extern` locals and defaults. New gap: a name that a macro's statement declares `extern` is taken for a local, since libclang's answer does not say `extern`, so `m::name` after it is an error though both are one object; the unqualified name works |
| `.agents/ssot/string-literals-as-str.md`, "A string literal beside a `Str` in `?:` …" | remove: `check_stmt` reports it at the end of its statement, in line order |
| `.agents/ssot/generated-c.md`, "Copies and instances claim their C names while the backend prints them …" | `cove check` and the editor report such a clash too, but only once the program has no other error, since only then does `cove check` print |
| `.agents/ssot/preprocessor.md`, "… the conditionals cache does not notice a header …" | add that it is silent: `cove run` runs the old program until `cove clean`. Skip this row if the entry is gone, as the plan `c-questions-one-path` closes it |
| `.agents/ssot/enum-types.md` | new gap: a `constexpr` object whose value Cove does not know, as `sizeof(int)`, is written out in full at each use in a question, so a chain of them that each name the one before three times takes 0.8 s at 11 and 5.8 s at 13 in an enumerator's value |
| `.agents/ssot/agent-queries.md`, "A query takes about its longer check's time plus the answer, 0.6 to 0.7 s …" | "A query takes the time of its longer check, `cove check --index` of the same program, plus that of the answer, and ten or more times that under the debug build's sanitizers; it holds both checks' programs at once." |

3. In `CLAUDE.md` (Querying Cove code), replace "A release build answers a query of std in about 0.2 s and the debug build in about 3, so run" by "A query takes about as long as `cove check --index` of the same program, and a debug build many times as long as a release build, so run". No number stays in either file, so the plan `check-repeated-work` does not make them wrong again.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/check_internal.h`, `src/sema/check_macros.cpp`, `src/sema/check_constant.cpp` |
| Modify | `src/sema/resolve.cpp`, `src/sema/check_results.cpp`, `src/parse/parse_expr.cpp` |
| Modify | `editors/vscode/navigation.js` |
| Create | `tests/diagnostics/c_name_hidden_by_local/` (`names.h`, `m.cove`, `main.cove`, `expected.txt`) |
| Modify | `tests/run/macro_calls/`, `tests/diagnostics/macro_calls/` (`shapes.h`, `main.cove`, `expected.txt`) |
| Modify | `tests/diagnostics/const_type_arguments/` (`main.cove`, `expected.txt`) |
| Modify | `tests/run/file_scope_later_constants/` (`main.cove`, `expected.txt`) |
| Modify | `tests/project/test_index.sh`, `tests/project/test_vscode.sh` |
| Modify | `docs/spec/2-modules.md`, `docs/spec/8-generics.md`, `docs/from-c.md`, `docs/editors/checking-and-navigation.md` |
| Modify | `ARCHITECTURE.md`, `CLAUDE.md` |
| Modify | `.agents/ssot/`: `macro-calls.md`, `re-exports.md`, `string-literals-as-str.md`, `generated-c.md`, `preprocessor.md`, `enum-types.md`, `agent-queries.md` |

---

## Expected Behaviour

All are tests the suite can run.

**Macro calls**, with `extern long width;`, `struct box { int width; };`, and a method `show` on `int` and `long` that prints its type's name:

| Program | Result |
|---|---|
| `#define PICK(i) ((i) ? width : width)`, local `int width`, `PICK(1).show()` | prints `int`; today `long` |
| `#define FIELD(i) (cursor[i])`, local `Pair *cursor`, `FIELD(0).sum()` | calls `sum`, no warning; today a warning, then an error from clang |
| `#define LEN(p) ((p)->width)` in a generic with a parameter `T width` | `int`, no warning, as today |
| `PICK(1).show()` in that generic | the warning that Cove cannot tell the type, with `the expansion of 'PICK' names 'width', whose type depends on 'T'`; today silently `long` |
| `#define BUMP(i) do { cursor += (i); } while (0)`, local `cursor`, used as `auto x = BUMP(1);` | the error `'BUMP' expands to a statement, which has no value; …` |

**`m::name`**: the table under Architecture Decisions.

**Destructuring:**

| In the body, with `T` = `const int` | Result |
|---|---|
| `T x = v; x, n = gen<T>(v);` | `… cannot be copied: it assigns to a 'const int', which is const (spec 8.4)` at the call, with the note at `x` |
| `Box<T> b; b.v, n = gen<T>(v);` | the same, with the note at the target's place |
| `_, n = gen<T>(v);` | accepted |

**Constants:** the chain of 10 checks at once. A cycle keeps today's error, `'A' cannot be declared: Cove cannot order it before the declarations its type or initializer names (spec 7.4)`.

**Trial parse:** with `#define RANGE(x) { [x] = 7 }` and this program, the index has no `decl` line for the member `a` and no `number` line inside the argument, since the argument is kept as C text:

```cove
import c "t.h";

int main() {
    int w[4] = RANGE(sizeof(struct { int a; }) - 4 ... 2);

    return w[1] - 7;
}
```

**Go to Implementation** on `Vec3` gives the head of `impl Vec3`. A second typedef of `float<3>` gives the same impl, as `cove query impls` answers. The rows for a trait, a struct and a trait's function stay.

---

## Verification

1. Build: `make PROFILE=release` and `make lint`.
2. Targeted checks:

```sh
make test ONLY='run/macro_* run/reexports run/file_scope_later_constants run/exact_parameters run/default_arguments'
make test ONLY='diagnostics/macro_* diagnostics/c_name_* diagnostics/const* diagnostics/reexport_* errors/destructure_* errors/macro_*'
make test ONLY='project/test_index* project/test_vscode project/test_enum_types project/test_generics format/*'
```

3. Compare with the base over the existing tests, taken from the base commit so that the new cases do not count:

```sh
git worktree add "$OUT/tree" 973a9e41
for main in "$OUT"/tree/tests/run/*/main.cove "$OUT"/tree/tests/errors/*/main.cove "$OUT"/tree/tests/diagnostics/*/main.cove; do
    for cove in cove.base cove; do
        (cd "$(dirname "$main")" && "$REPO/build/release/$cove" emit -d "$OUT/c" main.cove && cat "$OUT"/c/*
         "$REPO/build/release/$cove" check --index main.cove) > "$OUT/$cove.txt" 2>&1
        rm -rf "$OUT/c"
    done
    cmp "$OUT/cove.base.txt" "$OUT/cove.txt" || echo "$main"
done
```

    `OUT` is an empty directory of its own and `REPO` this checkout. Then compare `cove check --tests --index` in `$OUT/tree/tests/std` the same way, and remove the worktree. Expected: no difference. Intended differences can only be: a macro call whose expansion names a local, an `m::name` hidden by a local, and index lines inside a macro argument that is kept as written. Explain any that appears.
4. Time: a chain of 15 `constexpr int` objects that each name the one before three times, the last an array's length, takes 1.0 s with `cove.base` and should take the time of a hello world. With `sizeof(int)` as the first value, the array's length is as fast.
5. Size: `git diff --numstat <base> -- src editors/vscode` for all lines; for code, count the added lines that are not blank and do not start with `//`, `/*` or `*`.

---

## Documentation Impact

- `docs/spec/2-modules.md:214`: after "lowers to plain `name`", add that a local, parameter or block-scope typedef of that name in scope is an error where the generated C would read it, and that a macro's name is not hidden.
- `docs/spec/8-generics.md:173`: add a target of `a, b = f();` to the table's assignments.
- `docs/from-c.md:79`: add that a local of that name must be renamed.
- `ARCHITECTURE.md`: item 2 (`parses_as` drops the copy's nodes), item 3 (`bind_c_name`, `reject_hidden_by_local`), item 4 (`in_function`, `value_snippet`, the locals of `macro_call_type`, `blocking_local`, `object_value`, `note_assigned` from the destructuring assignment), item 9 (`implementation` reads the `alias` lines).
- `lib/` does not change, so the API pages do not.

---

## Potential Challenges

- **A stand-in local that changes an existing answer.** The comparison shows it. An answer that changed is right only when the generated C has that local in scope there.
- **`misread`'s warning.** It warns when an argument kept as text reads a header's name that Cove binds. A stand-in is not a header's declaration, so it is not in `references`, and a call that now declares the local loses a warning that would be wrong.
- **A rejected program that means what it says.** The table's accepted rows guard against it; write them first.

---

## Critical Files

- `src/sema/check_macros.cpp:149-363` and `src/sema/check_internal.h:132`: the questions.
- `src/sema/resolve.cpp`: `resolve_type_name`, `bind_c_name` (`:741`), `resolve_value_name`, `declare_local` to `redeclares` (`:1464-1515`); `Printed` in `src/program.h:47`.
- `src/sema/check_constant.cpp:479-645` and `:800`: values, and the precedent for keeping them.
- `src/sema/check_expr.cpp:883`: `assign_type`, the precedent for `note_assigned`.
- `src/parse/parser.cpp:48-83`: the precedent for dropping nodes.
- `src/sema/query.cpp:1112`: the rule `implementation` follows.
- `tests/CLAUDE.md`, Targeted checks.

---

## Non-Goals

- The stale `#if` answer (row 1 of the report): the plan `c-questions-one-path`.
- Rows 4, 6, 7, 8 and 9 of the report, which need the later restructurings.
- Bounding the text of a constant whose value Cove does not know. Real chains are short; step 7 records it.
- Merging `expansion_type` into `macro_call_type`: their messages differ.
- `m::name` as an argument whose use libclang cannot tell. Cove warns there already that it cannot tell how the call uses the name.

---

## Notes

[^size]: Estimated per step, added code lines: step 1 about 41, step 2 about 40 of which 14 are moved from `redeclares` and `resolve_value_name`, step 3 one, step 4 about 26, step 5 about 4.

[^frame]: The bug came from one of five hand-written frames missing a part. With the frame written by the object that holds the parts, a caller cannot leave `locals` out once it has declared them. `initializer_answer` and `constant_answer` keep `void` as the parameter list, where `macro_call_type` uses `question_parameters()`, so that their questions stay as they are.

[^left-out]: `NamePath::expansion_locals` holds every identifier of the replacement list that spells a local, member names and the macro's own variables included. Blocking on each of them would make `LEN(b).show()` in a generic "cannot tell", which is right today. The expansion's tokens do not say which identifiers are looked up; libclang's `references` do. A name that C has not declared gives an error instead of a value, so both cases are covered. The question is asked even when it is blocked today, for the references that the unused-import check reads.

[^expansion]: C looks up the names of an expansion where the macro is used, so `m::VIA(1)` means what `VIA(1)` means: `m::` picks the macro, not what its expansion reaches. Cove types the call with that local after step 1.

[^stored]: The research notes proposed a helper `check_stored` for `note_assigned` and the check of vector lane groups. In `assign_type` the lane check depends on the operator and on swizzle writes, so the two calls would not share it.

[^cycle]: Every object on a cycle has the value `None`, whichever is asked first: an operand that is `None` makes every operator's result `None`, also under `&&` and `||` (`logical_constant`), and a macro call that holds one is not exact. So a `None` kept for one object of the cycle while another is being evaluated is the value it has anyway. The re-entered object's own inner `None` is returned before `emplace`. The program is an error in any case (spec 7.4).

[^trial]: Run on the program under Expected Behaviour, which compiles and is right: the index has `decl … 4 42 1 property` for the member `a` of an argument that Cove keeps as C text. The trial's `token_marks` need no reset, as they are set by token, and the parse that is kept sets the role of each token again.

[^alias]: The research notes proposed to write a typedef's place into the `impl` line when the type has no tag. That gives an impl one typedef, while two typedefs of `float<3>` both reach it. The `alias` lines have every typedef, for impls whose bounds hold, and the extension reads them already for hover. The gap entry in `editor-index.md` about `impl int` stays: a keyword has no declaration.

---

## Implementation Notes

Deviations from the plan, each decided while implementing and, but for the size, pending the user's review.

- **Structs behind a pointer are defined in a question.** The plan expects `FIELD(0).sum()`, with `#define FIELD(i) (cursor[i])` and a local `Pair *cursor`, to work once the local is declared. It did not: a value question only declared a Cove struct that a pointer reaches, so C could not index the pointer. `FIRST(p)` with a pointer argument failed alike before this plan. Constant questions already defined such structs, in a loop inside `written_type`. That loop is now `Checker::add_value_tags`, which `written_type`, `question_argument` and `declare_expansion_local` call. `initializer_answer` therefore looks for anonymous members only in the tags of its target, whose braces they concern.
- **A local without a stand-in is declared so that each use of it is an error**, in place of the plan's `blocking_local`, which looked for the local's name in the answer's `references`. The references gave wrong answers: a tag's key is `struct node`, which the bare name does not match, a tag that no header has is in none, and a stand-in the question itself declares, as one of a struct that holds an enum Cove cannot tell, is in none either. The first audit round found the first of these, a silent wrong type for a block-scope `struct node` beside a header's. The root was that the references are a list to interpret, where the question can ask C itself. `declare_expansion_local` now writes `int width __attribute__((__unavailable__));` or `struct __attribute__((__unavailable__)) node;`, for each kind of such a local, so C gives a value only where it reads none of them. Members keep working, as C looks them up apart. Invariant: a blocked question whose answer has a value reached no blocked local of `NamePath::expansion_locals`, which holds each local and tag the expansion spells. `macro_call_type` and `expansion_type` read it; constant and initializer questions are not asked when blocked.
- **A question's types stand inside its function, and a block's tag is recorded beside a variable of its name.** The second audit round found that a block-scope `struct node` beside a header's was a redefinition at the question's file scope, from which clang went on with the header's struct, and that a variable `node` hid the tag from `note_expansion_locals`. Both put the question's scopes at odds with the program's; object-like macros and arguments were wrong so before this plan too. `in_function` now writes a block's tags and the stand-ins of their types inside the function and every other tag and stand-in before it, so C's own scopes decide, also for a header's struct of that name that an argument, a local or a Cove struct's field has; two tags of one name, of nested blocks, block the question. A header's own struct of the block's name is told from it by where C declares it: `HeaderReader::tag_of` takes a block's tag only for a declaration of the question's own C.
- **`m::num` as a type argument is accepted**, as in `Box<m::num>` beside a local `num`: it prints as part of the copy's name. The plan's table does not have the row.
- **`is_ordinary` does not hold for a name a macro's statement declares**; `reject_hidden_by_local` asks for it separately. Otherwise `redeclares` would reject `extern int n;` after a macro that declares `n` `extern`.
- **The row `m::OBJ` has no test**: the error at the local is reported only in a program without errors from name resolution, which the test's other rows give. `m::TWICE` covers the same condition.
- **`m::limit` in a declaring macro's own arguments, `DEF(limit, m::limit)`, is an error by a rule of its own:** `m::name` in an argument of a macro call that declares `name` at the statement's level is always one, whatever order C reads the two in. So `DECLARE_AFTER(m::limit, limit)`, valid before, is an error too; renaming the declared name always works. The plan expected `_declared_uses` to tell, but libclang is asked about the call as written, where `m::limit` is no C, and gives no use. A first design asked again with the call rewritten into valid C, with up to four stand-ins for each argument. It was dropped, as every audit round found another macro form it missed. The forms the rule misses are gaps in `.agents/ssot/re-exports.md`.
- **Size:** `src/` adds 140 lines of code against 115, and 227 lines with comments against 175, about 30 of code for the first three points above, which the plan did not foresee. It removes 67 lines of code. `editors/vscode/` adds 5 lines of code and 10 in all, as budgeted. The user accepted this overrun (2026-12-25). Two fixes made after that figure, the struct of a header beside a block's and the name in a declaring call's own arguments, add 76 lines of code and 120 in all on top, and remove 28 and 41; the rule itself is 10 of the 76.
