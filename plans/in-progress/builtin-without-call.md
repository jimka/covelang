# Report a Clang Builtin Named Without Being Called — Implementation Plan

## Overview

A clang builtin is a function that only the C compiler knows, such as `__builtin_trap`; no header declares it. C accepts a builtin only as the callee of a call. clang 20 rejects every other use with `builtin functions must be directly called`.[^clang-behaviour] Today `cove check` passes `__builtin_trap;`, `sizeof(__builtin_trap)` and `void (*f)(void) = __builtin_trap;`, and only the C compiler rejects them later. After this plan, Cove reports such a use itself, at the name: `'__builtin_trap' is a clang builtin, which must be called (spec 2.4)`.

The information is already there. Plan `plans/implemented/builtin-hover.md` made libclang's answer to the C-name question tell a builtin apart (`CAnswer::Builtin`, [src/program.h:40](src/program.h#L40)). The type checker already reads that answer for every C name nothing declares, in `Checker::c_name_type` ([src/sema/check_expr.cpp:913](src/sema/check_expr.cpp#L913)). It also already knows which name is the callee of the call being checked (`_called_by`, [src/sema/check_internal.h:715](src/sema/check_internal.h#L715)) and whether it is inside a function-like macro's argument (`_macro_argument`, [src/sema/check_internal.h:709](src/sema/check_internal.h#L709)). The change is one check in `c_name_type`, a diagnostics test, and the docs.

The code builds on builtin-hover's, which is on `feature/builtin-hover`, stacked under `feature/vector-typedef-hover`. Start the branch from `main` once both are merged, else from `feature/vector-typedef-hover`.

**Budget (hard): at most 7 added lines of code in `src/`, and at most 15 added lines in all, comments and blank lines included, counting a changed line as added.** About 5 code lines and 12 lines in all are planned.[^budget] `editors/` gains no line. If the implementation passes a limit, stop and report instead of trimming.

---

## Architecture Decisions

### The check sits in `c_name_type`, beside the trait's "must be called" error

`Checker::c_name_type` reports the error when the C-name answer is `CAnswer::Builtin` and the name is neither the callee of `_called_by` nor inside a function-like macro's argument. It then returns the silent unknown, `_types.unknown()`, so no later warning repeats the problem. The precedent is the error for a trait function named without a call, `'Tr::m' must be called, with the receiver as its first argument (spec 3.4)`, which `Checker::name_type` reports the same way and follows with the silent unknown ([src/sema/check_expr.cpp:872](src/sema/check_expr.cpp#L872)). The callee test follows `generic_function_type`'s ([src/sema/check_expr.cpp:958](src/sema/check_expr.cpp#L958)), which compares the address of the callee's `NamePath` with `path`.[^why-checker]

### The callee is found through parentheses

The callee test strips parentheses: `&strip_parens(_called_by->lhs)->name == &path`. clang accepts `(__builtin_trap)()` and `((__builtin_trap))()` as calls. This is the one deviation from `generic_function_type`'s test, which compares `_called_by->lhs` as it is.[^parens]

A name inside the callee that is not the callee itself is still an error. For `(1, __builtin_trap)()` or `(*__builtin_trap)()`, the stripped callee is a comma or a `*`, never the name, and clang rejects both.

### A builtin inside a function-like macro's argument is left to the C compiler

When `_macro_argument` is set, the name stands somewhere in the argument of a function-like macro's call, and Cove reports nothing. The macro decides where its argument stands, so only the expansion tells whether it calls the builtin.[^macro-argument]

| Header macro | Call in Cove | Expansion | clang 20 |
|---|---|---|---|
| `#define CALL(f) f()` | `CALL(__builtin_trap);` | `__builtin_trap()` | accepted |
| `#define CALL(f) f()` | `CALL(x + __builtin_trap);` | `x + __builtin_trap()` | the builtin is called |
| `#define ID(x) (x)` | `ID(__builtin_trap);` | `(__builtin_trap)` | rejected |

The C compiler still rejects the last row with its own error, so the user is told. The row is a known gap recorded in `.agents/ssot/checked-names.md`.

### Every other use is an error, whatever its place

`sizeof`, `alignof`, `typeof`, `&`, an initializer, an operand, a `?:` branch, `_Generic`'s controlling expression and a type position all get the error. clang 20 rejects each of them with the same text, so there is no exception to make.[^clang-behaviour] A keyword builtin such as `__builtin_offsetof`, which the C-name question also answers `Builtin`, gets the same error: clang's own error differs (`expected '(' after '__builtin_offsetof'`), but Cove's text is true of it.

### The message names the builtin and says it must be called

The error is `'<name>' is a clang builtin, which must be called (spec 2.4)`, at the name's location (`path.loc()`).[^message]

## Internal Structure

In `Checker::c_name_type`, `src/sema/check_expr.cpp`, after the line `CAnswer answer = c_answer(path).value_or(CAnswer::Unknown);` ([src/sema/check_expr.cpp:940](src/sema/check_expr.cpp#L940)) and before the comment `// report_names warns where the compiler cannot tell, …`:

```cpp
    bool called = _called_by != nullptr && &strip_parens(_called_by->lhs)->name == &path;

    // C takes a builtin only as a callee; a macro's argument stands where the macro puts it (spec 2.4).
    if (answer == CAnswer::Builtin && !called && _macro_argument == nullptr) {
        error(path.loc(), "'" + name + "' is a clang builtin, which must be called (spec 2.4)");

        return _types.unknown();
    }
```

`name` is the local `c_name_type` already has (`path.segments.back().name`). `strip_parens` is the template of [src/parse/ast.h:1137](src/parse/ast.h#L1137), already used in this file. The return expression below keeps `CAnswer::Builtin` in its first test, since a called builtin still gets the "only the C compiler knows" type.

## Ordered Implementation Steps

1. **`src/sema/check_expr.cpp`**: insert the block of Internal Structure in `Checker::c_name_type`. Rewrite the function's doc comment ([src/sema/check_expr.cpp:907](src/sema/check_expr.cpp#L907)) to:

    ```cpp
    /**
     * The type of a name C gives, `path`, as a value or a type: its C declaration's, or why Cove cannot tell it (spec 2.4):
     * an object-like macro that C reads as no expression, with libclang's error there (macro_value); a name only the C
     * compiler knows or of which it cannot tell, by the C-name probe's answer; a name Cove leaves to it unasked. A clang
     * builtin anywhere but as the callee of `_called_by`, through parentheses, or in a function-like macro's argument is
     * an error, as C rejects it. The silent unknown where resolution, the probe or that error reported a problem.
     */
    ```

    Check: `grep -n "is a clang builtin, which must be called" src/sema/check_expr.cpp` — one match. `make` builds.

2. **`tests/diagnostics/builtin_without_call/`**: create the test of [Addendum: The Diagnostics Test](#addendum-the-diagnostics-test): `main.cove`, `calls.h` and `expected.txt`, exactly as given. Check: in a scratch copy of the directory, `build/debug_checked/cove emit main.cove` (the checkout's absolute path) prints exactly `expected.txt`'s five lines and exits non-zero.

3. **`docs/spec/2-modules.md`**: in spec 2.4, rule 4 ([docs/spec/2-modules.md:135](docs/spec/2-modules.md#L135)), after the sentence ending "`memcpy` in a module whose C file has no `string.h`, is a name it does not know.", insert:

    > A builtin is used only by calling it, as C requires, its name in parentheses or not, as in `(__builtin_trap)()`. Any other use, as `__builtin_trap;`, `sizeof(__builtin_trap)`, `&__builtin_popcount` or `void (*f)(void) = __builtin_trap;`, is an error, `'__builtin_trap' is a clang builtin, which must be called`. In a function-like macro's argument, which stands where the macro puts it, a builtin is left to the C compiler.

    Check: `grep -c "is a clang builtin, which must be called" docs/spec/2-modules.md` — 1.

4. **`docs/rationale/checked-names-and-calls.md`**: in the paragraph starting "Each of those is now information Cove has." ([docs/rationale/checked-names-and-calls.md:27](docs/rationale/checked-names-and-calls.md#L27)), after "…is an error without its header, as the C compiler would make it.", insert: "The same answer tells a builtin apart, so a builtin named but not called, as `__builtin_trap;`, is an error from `cove check` too."

5. **`docs/from-c.md`**: in the bullet "**Names and calls are checked.**" ([docs/from-c.md:82](docs/from-c.md#L82)), replace "a builtin such as `__builtin_expect` is accepted, since the C compiler is asked about names no header declares." with "a builtin such as `__builtin_expect` is accepted, since the C compiler is asked about names no header declares, and one named but not called, as `__builtin_trap;`, is an error, as in C."

6. **`ARCHITECTURE.md`**: in item 4, in the sentence on `c_name_type` ("by `Program::c_name_answers`, the C-name probe's answers, which `generate_c` asks before type checking, a name only the compiler knows or of which it cannot tell;"), replace "a name only the compiler knows or of which it cannot tell;" with "a name only the compiler knows or of which it cannot tell, and for a clang builtin (`CAnswer::Builtin`) that is neither the callee of `_called_by`, through parentheses, nor in a function-like macro's argument (`_macro_argument`), the error that it must be called, then the silent unknown;". Check: `grep -c "the error that it must be called" ARCHITECTURE.md` — 1.

7. **`.agents/ssot/checked-names.md`**: under `## Plan choices`, after the bullet starting "- The question", add: "- A clang builtin named but not called is an error (`plans/builtin-without-call.md`): `Checker::c_name_type` reports it from the `CAnswer::Builtin` answer, anywhere but as the callee of `_called_by`, found through parentheses as clang allows, and nothing in a function-like macro's argument (`_macro_argument`), as clang 20 rejects every other use with `builtin functions must be directly called`." Under `## Known gaps`, add: "- A builtin in a function-like macro's argument is left to the C compiler, as only the expansion tells whether the macro calls it: `ID(__builtin_trap);` with `#define ID(x) (x)` passes `cove check`, while `CALL(__builtin_trap);` with `#define CALL(f) f()` is valid. A keyword builtin called in parentheses, as `(__builtin_offsetof)(struct P, b)`, passes too, which clang rejects; the C-name question answers keyword and identifier builtins alike."

8. **`.agents/ssot/README.md`**: in the Checked names line ([.agents/ssot/README.md:95](.agents/ssot/README.md#L95)), after "a library function clang knows still needing its declaration", add "and a builtin named but not called an error".

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/check_expr.cpp` |
| Create | `tests/diagnostics/builtin_without_call/main.cove` |
| Create | `tests/diagnostics/builtin_without_call/calls.h` |
| Create | `tests/diagnostics/builtin_without_call/expected.txt` |
| Modify | `docs/spec/2-modules.md` |
| Modify | `docs/rationale/checked-names-and-calls.md` |
| Modify | `docs/from-c.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/checked-names.md` |
| Modify | `.agents/ssot/README.md` |

## Expected Behaviour

Each row is what clang 20 does with the same C, which Cove now matches. All are unit-testable through the diagnostics test; the line numbers are those of the addendum's `main.cove`.

| Use | clang 20 | `cove check` after |
|---|---|---|
| `__builtin_trap();` (line 7), `__builtin_popcount(value)` (line 10) | accepted | nothing |
| `(__builtin_trap)();` (line 8), `((__builtin_popcount))(value)` (line 10) | accepted | nothing |
| `__builtin_trap;` (line 14) | `builtin functions must be directly called` | error at 14:5 |
| `void (*handler)(void) = __builtin_trap;` (line 15) | the same | error at 15:29 |
| `sizeof(__builtin_trap)` (line 16) | the same | error at 16:33 |
| `&__builtin_popcount` (line 17) | the same | error at 17:22 |
| `__builtin_offsetof;` (line 18) | `expected '(' after '__builtin_offsetof'` | error at 18:5, Cove's text |
| `CALL(__builtin_trap);`, `CALL((__builtin_trap));` with `#define CALL(f) f()` (lines 22, 23) | accepted | nothing |
| `ID(__builtin_trap);` with `#define ID(x) (x)` | rejected | nothing; the C compiler reports it (known gap, not in the test) |
| `__builtin_expect(n, 1)` in `tests/diagnostics/checked_names` | accepted | nothing; that test's `expected.txt` is unchanged |
| `memcpy` called without `string.h` (`tests/errors/library_function_undeclared`) | rejected | unchanged: `'memcpy' is not declared (spec 2.4)` |

## Verification

- Step 2's check: the new test's diagnostics match `expected.txt` exactly.
- `tests/diagnostics/checked_names` and `tests/errors/library_function_undeclared` pass unchanged.
- `make test`, through the guard this machine requires: every check passes, the std runs included. No `lib/` file names a builtin without calling it,[^std-clean] so std's runs see no new error.
- `make lint` passes for `src/sema/check_expr.cpp`.
- Size: with `<base>` the commit the branch starts from, `git diff <base> -- src/ | grep '^+[^+]' | grep -cvE '^\+\s*($|//|/\*|\*)'` prints at most 7, and the same without the `grep -v` stage, `git diff <base> -- src/ | grep -c '^+[^+]'`, at most 15. `git diff --stat <base> -- editors/` prints nothing.
- Manual, in VS Code with `build/cove.vsix`: in a `.cove` file, `__builtin_trap;` shows the error squiggle at the name, and hover on it still shows the builtin's text.

## Documentation Impact

- `docs/spec/2-modules.md`, spec 2.4 rule 4: the rule sentence (step 3).
- `docs/rationale/checked-names-and-calls.md`: one sentence of the "Why" (step 4).
- `docs/from-c.md`: the "Names and calls are checked" bullet (step 5). Its C-patterns table has no row for builtins, so it is unchanged.
- `ARCHITECTURE.md`, item 4 (step 6).
- `.agents/ssot/checked-names.md` and its index line in `.agents/ssot/README.md` (steps 7 and 8).
- Unchanged: `README.md`'s feature line (it already says builtins are asked about), `docs/tour.md` (no builtin), `docs/conventions.md`, `docs/std/`, and `docs/api/`, since `lib/` does not change, so `make api-docs` is not run.

## Potential Challenges

- **A check run twice on one expression.** Some paths, such as a generic call's inference, check an expression more than once; `error` drops a repeat of the same message at the same place ([src/support/diag.cpp:117](src/support/diag.cpp#L117)), so the error prints once.
- **The role of `CALL`'s argument.** libclang may read `f` in `#define CALL(f) f()` as a value or as something else; either way the test expects no diagnostic on lines 22 and 23, since a value argument is checked with `_macro_argument` set and any other is not checked.
- **A sibling plan in the same area.** `library-function-header-note` changes `report_unknown` in `src/sema/names.cpp`; this plan touches only `c_name_type` in `check_expr.cpp`, so they do not overlap in code. If both edit the same ssot bullet list, keep both bullets.

## Critical Files

- [src/sema/check_expr.cpp:913](src/sema/check_expr.cpp#L913) — `Checker::c_name_type`, the function changed.
- [src/sema/check_expr.cpp:870](src/sema/check_expr.cpp#L870) — the trait case of `name_type`, the precedent for a "must be called" error followed by the silent unknown.
- [src/sema/check_expr.cpp:958](src/sema/check_expr.cpp#L958) — `generic_function_type`'s callee test through `_called_by`.
- [src/sema/check_expr.cpp:1727](src/sema/check_expr.cpp#L1727) and [src/sema/check_expr.cpp:1748](src/sema/check_expr.cpp#L1748) — `call_type`, which sets `_called_by` while it checks the callee and `_macro_argument` while it checks each argument of a function-like macro's call.
- [src/sema/check_internal.h:705](src/sema/check_internal.h#L705) — the comments of `_unread`, `_macro_argument` and `_called_by`.
- [src/backend/c_probe.cpp:212](src/backend/c_probe.cpp#L212) — `name_question`, where `CAnswer::Builtin` comes from.
- `plans/implemented/builtin-hover.md` — the plan that introduced `CAnswer::Builtin`; its advisory 5 is this plan's subject.
- `tests/diagnostics/anonymous_tag_macro_calls/` — a diagnostics test with its own header, the layout the new test follows.

## Non-Goals

- **Builtins inside a function-like macro's argument.** Left to the C compiler, which reports them; deciding needs the macro's expansion at the use (known gap, step 7).
- **A keyword builtin called in parentheses,** as `(__builtin_offsetof)(struct P, b)`, which clang rejects and Cove passes. The C-name question gives keyword and identifier builtins the same answer, so telling them apart needs another answer from it; that is a call written oddly, not a builtin named without a call (known gap, step 7).
- **Builtins in mocks and doc statements.** A doc statement already rejects a builtin ([src/sema/collect.cpp:604](src/sema/collect.cpp#L604)); a mock's target is a Cove function.

---

## Addendum: The Diagnostics Test

`tests/diagnostics/builtin_without_call/main.cove`:

```cove
// A clang builtin is used only by calling it, its callee in parentheses or not, as C requires; any other use is an
// error (spec 2.4). A function-like macro's argument stands where the macro puts it, so a builtin there is left to the
// C compiler.
import c "calls.h";

unsigned called(unsigned value) {
    __builtin_trap();
    (__builtin_trap)();

    return __builtin_popcount(value) + ((__builtin_popcount))(value);
}

void named(void) {
    __builtin_trap;
    void (*handler)(void) = __builtin_trap;
    unsigned long size = sizeof(__builtin_trap);
    void *address = &__builtin_popcount;
    __builtin_offsetof;
}

void in_macro_arguments(void) {
    CALL(__builtin_trap);
    CALL((__builtin_trap));
}

int main(void) {
    return 0;
}
```

`tests/diagnostics/builtin_without_call/calls.h`:

```c
#ifndef CALLS_H
#define CALLS_H
#define CALL(f) f()
#endif
```

`tests/diagnostics/builtin_without_call/expected.txt`:

```text
main.cove:14:5: error: '__builtin_trap' is a clang builtin, which must be called (spec 2.4)
main.cove:15:29: error: '__builtin_trap' is a clang builtin, which must be called (spec 2.4)
main.cove:16:33: error: '__builtin_trap' is a clang builtin, which must be called (spec 2.4)
main.cove:17:22: error: '__builtin_popcount' is a clang builtin, which must be called (spec 2.4)
main.cove:18:5: error: '__builtin_offsetof' is a clang builtin, which must be called (spec 2.4)
```

The columns were counted on this text. Before the change, `cove emit main.cove` of builtin-hover's build prints nothing for this file, so the five lines are the whole output after it.

---

## Notes

[^clang-behaviour]: Checked with `clang-20 -std=c23 -fsyntax-only` on one function per use. `builtin functions must be directly called` for: `__builtin_trap;`, `(void)__builtin_trap;`, `void (*f)(void) = __builtin_trap;`, `sizeof(__builtin_trap)`, `sizeof __builtin_trap`, `_Alignof(__builtin_trap)`, `__typeof__(__builtin_trap) *p;`, `&__builtin_trap`, `1 ? __builtin_trap : 0`, `__builtin_trap == 0`, `_Generic(__builtin_trap, default: 1)`, `(1, __builtin_trap)()`, `(*__builtin_trap)()`, and the non-call uses of `__builtin_popcount`, `__builtin_memcpy`, `__builtin_abs`, `__builtin_expect`, `__builtin_shufflevector`, `__atomic_signal_fence` and `__sync_synchronize`. Accepted: `(__builtin_trap)();` and `((__builtin_trap))();`. `__builtin_offsetof;` gives `expected '(' after '__builtin_offsetof'`, and `(__builtin_offsetof)(struct P, b)` and `(__builtin_types_compatible_p)(int, long)` give `expected '('`. With `#define CALL(f) f()` and `#define ID(x) (x)`: `CALL(__builtin_trap);` and `CALL((__builtin_trap));` are accepted, `CALL(x + __builtin_trap)` calls the builtin (its only error is `int` plus `void`), and `ID(__builtin_trap);` is rejected.

[^budget]: The block of Internal Structure is 9 lines, 5 of them code (`bool called`, the `if`, `error`, `return` and the closing brace). The doc comment's rewrite changes 3 lines. That makes about 12 lines in all. No other file of `src/` changes.

[^why-checker]: Resolution, which records the C-name findings, could also mark each finding as called or not, and `report_names` could report it. But resolution's callee marker (`_callee` in `src/sema/resolve.cpp`) does not see through parentheses and knows nothing of macro arguments at the finding, so it would need a new field on `NameFinding` and new state; the checker already has both facts and the precedent error. The error is reported during type checking, so it prints before `report_names`' findings, as the trait error does.

[^parens]: `generic_function_type` compares `_called_by->lhs` without stripping parentheses, so `(id)(1)` of a generic `id` does not infer its type arguments. That is a separate question for generics; for builtins, C's rule decides, and clang accepts the parenthesized callee.

[^macro-argument]: `_macro_argument` holds the whole argument of the function-like macro call being checked; `call_type` resets it to null for the arguments of a nested call of a function or object, so a builtin inside `MAC(g(__builtin_trap))` is still reported, which is right, as `g`'s parentheses enclose it whatever the macro does. Skipping only a builtin that is the whole argument was rejected: `CALL(x + __builtin_trap)` expands to a call of the builtin, so any position in the argument can end up as a callee. Asking libclang about the expanded call would close the gap, but `macro_call_type` passes a builtin argument to its question as written and ignores the problem of a statement's question, so reporting it would be a general "macro call that C rejects" error, outside this request.

[^message]: clang says "directly called", which reads as if parentheses were not allowed, though clang allows them. Cove's text names the builtin, as Cove's other messages name the name, and matches the trait error's "must be called".

[^std-clean]: `grep -rnE --include=*.cove "\b__(builtin|atomic|sync)_[a-z_0-9]+\b *[^ (a-z_0-9]" lib tests` finds only comments and `__builtin_va_list`, a type clang declares, which the C-name question answers `Known`.

## Implementation Notes

- Step 7's plan-choice bullet cites the plan as `plans/implemented/builtin-without-call.md`, not `plans/builtin-without-call.md`, as the plan ends there and the area's other bullets cite implemented plans by that path.
- The manual VS Code step was checked through the index the extension reads, not in the editor: `cove check --index` of the test's `main.cove` prints the five errors at the names and still writes the `worddoc` line of `__builtin_trap`, the builtin's hover text, with `word` lines at each use, the erroneous ones included.
- Follow-ups the user asked for after the run (2026-12-21): the test calls `CALL(value + __builtin_trap)`, which stays unreported as `_macro_argument` holds, and `CALL(handler_of(__builtin_trap))`, which is reported as [^macro-argument] says; spec 2.4, `ARCHITECTURE.md` and the area's bullets now name that exception, and spec 2.4's "A name it does not know" names libclang, as the builtin sentences before it made "it" unclear.
