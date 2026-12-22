# A Builtin Used as a Type, and a Callee's Name in Parentheses — Implementation Plan

## Overview

This plan closes the two advisories that the audit of `plans/implemented/builtin-without-call.md` left.

1. **A builtin used as a type.** A clang builtin is a function only the C compiler knows, such as `__builtin_trap`. Written where Cove reads a type, as in `__builtin_trap x;`, a parameter's or field's type or `alignof(__builtin_trap)`, it gets today's value error, `'__builtin_trap' is a clang builtin, which must be called (spec 2.4)`. A C function used the same way gets `'printf' is not a type (spec 2.4)`. After this plan a builtin gets the same message: `'__builtin_trap' is not a type (spec 2.4)`.[^type-positions]
2. **A callee's name in parentheses.** C reads `(f)(x)` as `f(x)`. Cove already does so for every call form but two, which give errors:
    - `(id)(1)` of a generic `id` is `'id' is generic; write its type arguments, as in 'id<int>' (spec 8.3)` instead of inferring `id<int>`.
    - `(Tr::m)(&p)` is `'Tr::m' must be called, with the receiver as its first argument (spec 3.4)`, which is false: it is called, with its receiver.

    After this plan both call what they call without parentheses. A member in parentheses, `(p.get)()`, keeps its present meaning and error (see the third decision).[^survey]

The code changes are in `src/sema/resolve.cpp`, `src/sema/check_expr.cpp`, `src/sema/check_internal.h`, `src/sema/check_type.cpp` and `src/sema/names.cpp`. Tests: three diagnostics tests and one run test. Docs: spec 2.4, 3.4 and 8.3, one rationale sentence, `ARCHITECTURE.md` items 3 and 4, and `.agents/ssot`.

**Budget (hard): at most 16 added lines of code in `src/`, and at most 36 added lines in all, comments and blank lines included, counting a changed line as added.** A prototype of the code below, without its comment changes, measured 14 code lines and 16 lines in all; the comment changes add about 14.[^prototype] `editors/` and `lib/` gain no line. If the implementation passes a limit, stop and report instead of trimming.

---

## Architecture Decisions

### A builtin used as a type is reported by `report_unknown`, like any other Unknown finding

Resolution records a type name that nothing declares as a `NameProblem::Unknown` finding with `as_type` set. libclang then answers each such name (`CAnswer`), and `report_unknown` ([src/sema/names.cpp:146](src/sema/names.cpp#L146)) reports the finding by that answer: it already says `is not a declared type` for an unknown name used as a type. It gains one branch: a `CAnswer::Builtin` answer for an `as_type` finding is the error `'<name>' is not a type (spec 2.4)`. That is the text `report_finding` gives a visible C function used as a type (`NameProblem::WrongKind`, [src/sema/names.cpp:198](src/sema/names.cpp#L198)).

`Checker::lower_named` ([src/sema/check_type.cpp:140](src/sema/check_type.cpp#L140)) returns the silent unknown for such a name instead of calling `c_name_type`, so the checker reports nothing. The precedent is the Unknown answer itself: `c_name_type` gives it the silent unknown, and `report_unknown` reports it.[^why-report-unknown]

| Use | clang 20 | `cove check` after |
|---|---|---|
| `void as_types(__builtin_trap handler)` | `unknown type name '__builtin_trap'` | `'__builtin_trap' is not a type (spec 2.4)` |
| `__builtin_trap value;` | `builtin functions must be directly called` | the same Cove error |
| `alignof(__builtin_popcount)` | the same as above (GNU's `_Alignof` of an expression) | `'__builtin_popcount' is not a type (spec 2.4)` |
| `void (*h)(void) = __builtin_trap;`, `sizeof(__builtin_trap)`, `typeof(__builtin_trap)` | `builtin functions must be directly called` | unchanged: `… is a clang builtin, which must be called (spec 2.4)` |
| `printf w;` with `stdio.h` | `unknown type name` | unchanged: `'printf' is not a type (spec 2.4)` |

`sizeof(…)` and `typeof(…)` of a lone unknown name read it as an expression in Cove, as in C. `alignof` always takes a type in Cove (spec 7.1), so its lone name is a type.[^type-positions]

### The callee is found through parentheses in the resolver and the checker

Two places record which name is a call's callee. Both compare it without parentheses after this plan:

- **Resolution:** `Resolver::_callee` ([src/sema/resolve.cpp:1622](src/sema/resolve.cpp#L1622)) becomes `strip_parens(expr->lhs)`, so `resolve_type_args` lets a parenthesized generic callee leave out its type arguments.
- **Type checking:** a new `Checker::call_of(path)` returns `_called_by` when `path` is its callee, parentheses aside, and null otherwise. `generic_function_type`, which infers a callee's type arguments, and `c_name_type`, which lets a called builtin pass, both call it. Today each compares by itself, one through parentheses and one not.

The precedent is `Checker::called_function` ([src/sema/check.cpp:613](src/sema/check.cpp#L613)), which finds the function a call names through parentheses for default and named arguments, `...` forwarding and checks. Must-use (`check.cpp:583`), multiple return values (`check_results.cpp`), mocks (`tests.cpp:334`), the printer (`call_text`) and the index (`callee_of`) strip parentheses too.[^survey]

| Call | Before | After |
|---|---|---|
| `(id)(1)`, `((id))(2)` | `'id' is generic; write its type arguments, as in 'id<int>' (spec 8.3)` | calls `id<int>` |
| `(box::max)(2, 8)` | the same error | calls `box::max<int>`: 8 |
| `(c, id)(c)` | the same error | unchanged: the callee is a comma expression, so `id` is no callee |
| `&id`, `int (*f)(int) = id;` | the same error | unchanged |

### `call_type` drops the parentheses around a trait function's name

In `Checker::call_type` ([src/sema/check_expr.cpp:1798](src/sema/check_expr.cpp#L1798)), a callee that is a trait function's name once its parentheses are stripped is put back as the call's callee (`expr->lhs = named`) before `trait_call_type` runs. Every later reader then sees `Tr::m(p)`: `trait_call_type`, `report_missing_trait_impl`, the emitter's use report (`emit_c.cpp:512`) and the printer, which prints the impl function's C name, never the written callee.[^rewrite] The precedent for the checker rewriting a call is `Checker::sub_slice_type` ([src/sema/check_expr.cpp:2085](src/sema/check_expr.cpp#L2085)), which turns `x[a:b]` into the call `x.slice(a, b)`.

### A member in parentheses stays a member value

`(p.get)()` reads `p.get` as a member value, as C reads `(s.f)(x)`. For a method `get`, which is not a value, it keeps today's error, `'get' is a method of 'struct P'; call it, as in 'x.get()' (spec 3.4)`. Spec 3.4 says so.[^member]

### Spec 3.4 states the rule once

Spec 3.4's paragraph on calls, which holds for every call form, gains the rule with its examples. Spec 2.4 adds the builtin-as-type sentence, and spec 8.3 drops `(max)(1, 2)` from its list of uses that must write type arguments and points to 3.4.

## Internal Structure

`Checker::call_of`, in `src/sema/check_expr.cpp`, placed just before `Checker::generic_function_type`:

```cpp
/** `_called_by` if `path` is its callee, parentheses aside, as C reads `(f)(x)` as `f(x)`; null for any other use. */
const Expr *Checker::call_of(const NamePath &path) const {
    return _called_by != nullptr && &strip_parens(_called_by->lhs)->name == &path ? _called_by : nullptr;
}
```

The trait branch of `call_type`, replacing the present `if (callee->kind == ExprKind::Name && …Trait) { return trait_call_type(expr); }` ([src/sema/check_expr.cpp:1805](src/sema/check_expr.cpp#L1805)). The local `callee` keeps the callee as written, since the macro checks below it must see the parentheses: `(MAC)(x)` is no macro call in C.

```cpp
    Expr *named = strip_parens(expr->lhs);

    // `(Tr::m)(p)` is `Tr::m(p)`, which prints the impl function's C name: its parentheses go (spec 3.4).
    if (named->kind == ExprKind::Name && named->name.sym != nullptr && named->name.sym->kind == SymbolKind::Trait) {
        expr->lhs = named;

        return trait_call_type(expr);
    }
```

The end of `Checker::lower_named`. `c_answer` scans the module's findings, so it runs only for a name with no C declaration:

```cpp
    // A macro whose expansion is not a type, `VEC` or `ALIGNED`, names one Cove cannot see; a builtin is a function,
    // which report_names reports as not a type (spec 2.4).
    bool typed = path.c_decl != nullptr && (path.c_decl->kind != CKind::Macro || path.c_decl->names_type);

    return typed ? view_in(spelling_module(path), path.c_decl->type)
                 : path.c_decl != nullptr || c_answer(path) == CAnswer::Builtin ? _types.unknown()
                                                                               : c_name_type(path);
```

The new branch of `report_unknown`, between the `CAnswer::Unknown` branch and the type-arguments branch:

```cpp
    } else if (answer == CAnswer::Builtin && finding.as_type) {
        error(path.loc(), "'" + name + "' is not a type (spec 2.4)");
    } else if (!path.type_args.empty()) {
```

## Ordered Implementation Steps

1. **`src/sema/resolve.cpp`**: at line 1622 replace `_callee = expr->lhs;` with `_callee = strip_parens(expr->lhs);`. Rewrite the comment of `_callee` (line 1961) to `/** The callee of the call being resolved, parentheses aside, a generic function named by which may leave out its list (spec 8.3). */`, wrapped at 120 columns as the file wraps. Check: `grep -n "_callee = strip_parens(expr->lhs);" src/sema/resolve.cpp` — one match.

2. **`src/sema/check_internal.h`**: after `const SemType *c_name_type(const NamePath &path);` (line 476) add `const Expr *call_of(const NamePath &path) const;`. Rewrite the comment of `_called_by` (lines 751–754) to:

    ```cpp
    /**
     * The call whose callee is being checked; call_of tells the name that is that callee, parentheses aside, where a
     * generic function without its own type arguments infers them from the call's (spec 8.3) and a builtin may stand
     * (spec 2.4). Null elsewhere.
     */
    ```

3. **`src/sema/check_expr.cpp`**:
    - Add `Checker::call_of` of Internal Structure just before the doc comment of `Checker::generic_function_type` (line 1002).
    - In `generic_function_type`, replace line 1009 with `const Expr *call = call_of(path);`. In its doc comment, replace "for the callee of `_called_by`," with "for a call's callee (call_of),".
    - In `c_name_type`, delete the line `bool called = _called_by != nullptr && &strip_parens(_called_by->lhs)->name == &path;` (line 984) and the blank line after it, and write the `if` below it as `if (answer == CAnswer::Builtin && call_of(path) == nullptr && _macro_argument == nullptr) {`. In its doc comment (lines 948–954), replace "A clang builtin anywhere but as the callee of `_called_by`, through parentheses, or in a function-like macro's argument is an error, as C rejects it." with "A clang builtin used as a value anywhere but as a call's callee (call_of) or in a function-like macro's argument is an error, as C rejects it; one used as a type does not get here (lower_named)."
    - In `call_type`, replace the trait branch with the block of Internal Structure. In its doc comment (line 1797), replace "`Tr::m(p)`," with "`Tr::m(p)`, its name in parentheses or not,".

    Check: `grep -c "call_of(path)" src/sema/check_expr.cpp` — 2. `grep -n "_called_by->lhs" src/sema/check_expr.cpp` — one match, in `call_of`.

4. **`src/sema/check_type.cpp`**: replace the end of `Checker::lower_named` (lines 182–186, from the comment `// A macro whose expansion is not a type` to the end of the `return`) with the block of Internal Structure.

5. **`src/sema/names.cpp`**: add the branch of Internal Structure to `report_unknown`, before `} else if (!path.type_args.empty()) {` (line 172). In its doc comment (lines 142–145), replace "or declared by C but given type arguments." with "a builtin used as a type, which is not one, or declared by C but given type arguments." Check: `make PROFILE=release` builds.

6. **`tests/diagnostics/builtin_without_call/`**: in `main.cove`, replace the first three comment lines with:

    ```cove
    // A clang builtin is used only by calling it, its callee in parentheses or not, as C requires; any other use is an
    // error (spec 2.4), and a builtin, a function, is never a type. A function-like macro's argument stands where the macro
    // puts it, so a builtin there is left to the C compiler, unless it is an argument of a function's call there.
    ```

    After the closing brace of `in_macro_arguments` (line 30) insert a blank line and:

    ```cove
    void as_types(__builtin_trap handler) {
        __builtin_trap value;
        unsigned long align = alignof(__builtin_popcount);
    }
    ```

    so that the function sits on lines 32–35 and `main` starts on line 37. Append to `expected.txt`:

    ```text
    main.cove:32:15: error: '__builtin_trap' is not a type (spec 2.4)
    main.cove:33:5: error: '__builtin_trap' is not a type (spec 2.4)
    main.cove:34:35: error: '__builtin_popcount' is not a type (spec 2.4)
    ```

    These print after the six present lines, since `report_names` runs after type checking.

7. **`tests/diagnostics/generics_names/`**: in `main.cove` line 22, replace `int d = (id)(c);` with `int d = (c, id)(c);`. In `expected.txt`, replace `main.cove:22:14:` with `main.cove:22:17:` on the last line, the message unchanged.

8. **`tests/diagnostics/parenthesized_callees/`**: create the test of [Addendum: The New Diagnostics Test](#addendum-the-new-diagnostics-test), `main.cove` and `expected.txt`, exactly as given.

9. **`tests/run/type_argument_inference/`**: in `main.cove`, after the `io::printf(…);` statement that ends on line 40, add:

    ```cove
        // A callee's name in parentheses is the same callee (spec 3.4).
        io::printf("%d %g\n", (box::max)(2, 8), (box::Mapper::apply)(&n, half));
    ```

    Append the line `8 4.5` to `expected.txt`. The second call is both a trait call in parentheses and a generic one whose own type argument, `double`, is inferred.

10. **`docs/spec/2-modules.md`**, spec 2.4 rule 4 ([docs/spec/2-modules.md:135](docs/spec/2-modules.md#L135)): after the sentence ending "unless it is an argument of a function's call there, as in `CALL(g(__builtin_trap))`.", insert: "A builtin is a function, never a type: as a type, as in `__builtin_trap x;`, a parameter's type or `alignof(__builtin_trap)`, it is an error, `'__builtin_trap' is not a type`, as a C function is."

11. **`docs/spec/3-impl-blocks-and-traits.md`**, spec 3.4 ([docs/spec/3-impl-blocks-and-traits.md:117](docs/spec/3-impl-blocks-and-traits.md#L117)): at the start of the paragraph that begins "A call passes as many arguments as the callee's prototype has parameters", insert: "A callee's name may be in parentheses, as C allows: `(f)(x)`, `(Tr::m)(p)` and `(max)(1, 2)` call what `f(x)`, `Tr::m(p)` and `max(1, 2)` call, the type arguments of a generic inferred alike (8.3), while a function-like macro's name in parentheses is not expanded, as in C (2.4). A member in parentheses is the member's value, as C reads `(s.f)(x)`, so `(p.get)()` with a method `get` is an error, `'get' is a method of 'struct P'; call it, as in 'x.get()'`."

12. **`docs/spec/8-generics.md`**, spec 8.3 ([docs/spec/8-generics.md:94](docs/spec/8-generics.md#L94)): replace "Any other use of a generic function, `&max`, `(max)(1, 2)` or `int (*f)(int) = id;`, writes its type arguments." with "The callee may be in parentheses, as in `(max)(1, 2)` (3.4). Any other use of a generic function, `&max` or `int (*f)(int) = id;`, writes its type arguments." Check: `grep -c "(max)(1, 2)" docs/spec/8-generics.md` — 1.

13. **`docs/rationale/checked-names-and-calls.md`** ([docs/rationale/checked-names-and-calls.md:27](docs/rationale/checked-names-and-calls.md#L27)): replace "so a builtin named but not called, as `__builtin_trap;`, is an error from `cove check` too." with "so a builtin named but not called, as `__builtin_trap;`, or used as a type, as `__builtin_trap x;`, is an error from `cove check` too."

14. **`ARCHITECTURE.md`**:
    - Item 3: replace "except that a call's callee, which `Resolver::_callee` marks," with "except that a call's callee, parentheses aside, which `Resolver::_callee` marks,". Replace "an Unknown one by the compiler's answer: nothing when it knows the name," with "an Unknown one by the compiler's answer: nothing when it knows the name, but the error that it is not a type for a builtin used as a type,".
    - Item 4: replace "`generic_function_type`, for the callee of the call `call_type` puts in `Checker::_called_by`," with "`generic_function_type`, for the callee, parentheses aside (`Checker::call_of`), of the call `call_type` puts in `Checker::_called_by`,". Replace "and for a clang builtin (`CAnswer::Builtin`) that is neither the callee of `_called_by`, through parentheses, nor in a function-like macro's argument" with "and for a clang builtin (`CAnswer::Builtin`) used as a value that is neither the callee of `_called_by` (`call_of`) nor in a function-like macro's argument". After "the error that it must be called, then the silent unknown;" insert " a builtin used as a type, which `lower_named` keeps from it and gives the silent unknown, as `report_names` reports it;". After "a called local whose name a function-like macro replaces is reported in `call_type`." insert " `call_type` also drops the parentheses around a trait function's name, so `(Tr::m)(p)` is `Tr::m(p)` from there on."

    Check: `grep -c "call_of" ARCHITECTURE.md` — 2.

15. **`.agents/ssot/checked-names.md`**, under `## Plan choices`:
    - In the bullet starting "- A clang builtin named but not called is an error", replace "anywhere but as the callee of `_called_by`, found through parentheses as clang allows," with "used as a value anywhere but as the callee of `_called_by`, found through parentheses as clang allows (`Checker::call_of`),". At the bullet's end add: " A builtin used as a type, as `__builtin_trap x;`, a parameter's type or `alignof(__builtin_trap)`, is `'__builtin_trap' is not a type`, the text a C function used as a type gets: `report_unknown` reports it from the same answer, and `lower_named` gives it the silent unknown (`plans/implemented/callee-follow-ups.md`)."
    - Add a bullet after it: "- A callee's name in parentheses is the same callee (`plans/implemented/callee-follow-ups.md`), as in C: `Resolver::_callee` and `Checker::call_of` strip the parentheses, so `(id)(1)` infers its type arguments, and `call_type` drops those around a trait function's name, so `(Tr::m)(p)` is `Tr::m(p)` for every later stage. A function-like macro's name in parentheses is not expanded, as in C. A member in parentheses, `(p.get)()`, stays a member value, as C reads `(s.f)(x)` and as spec 2.4 tells a member a function-like macro replaces to be called, so a method there keeps the error that it is called as `x.get()`."

16. **`.agents/ssot/generics.md`**, line 29: replace "only a call's callee may leave out its list, never `&max`, `(max)(1, 2)` or a function passed as a value" with "only a call's callee, parentheses aside, may leave out its list, never `&max` or a function passed as a value (`(max)(1, 2)` infers since `plans/implemented/callee-follow-ups.md`)".

17. **`.agents/ssot/README.md`**, the Checked names line ([.agents/ssot/README.md:97](.agents/ssot/README.md#L97)): replace "a builtin named but not called an error;" with "a builtin named but not called, or used as a type, an error; a callee's name in parentheses the same callee;".

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/resolve.cpp` |
| Modify | `src/sema/check_internal.h` |
| Modify | `src/sema/check_expr.cpp` |
| Modify | `src/sema/check_type.cpp` |
| Modify | `src/sema/names.cpp` |
| Modify | `tests/diagnostics/builtin_without_call/main.cove` |
| Modify | `tests/diagnostics/builtin_without_call/expected.txt` |
| Modify | `tests/diagnostics/generics_names/main.cove` |
| Modify | `tests/diagnostics/generics_names/expected.txt` |
| Create | `tests/diagnostics/parenthesized_callees/main.cove` |
| Create | `tests/diagnostics/parenthesized_callees/expected.txt` |
| Modify | `tests/run/type_argument_inference/main.cove` |
| Modify | `tests/run/type_argument_inference/expected.txt` |
| Modify | `docs/spec/2-modules.md` |
| Modify | `docs/spec/3-impl-blocks-and-traits.md` |
| Modify | `docs/spec/8-generics.md` |
| Modify | `docs/rationale/checked-names-and-calls.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/checked-names.md` |
| Modify | `.agents/ssot/generics.md` |
| Modify | `.agents/ssot/README.md` |

## Expected Behaviour

All rows are unit-testable through the tests of steps 6–9, and the prototype gave each one.[^prototype]

The grid of callee forms, written plainly and in parentheses:

| Callee | Plain | In parentheses |
|---|---|---|
| a function, `add` (default, named arguments, must-use, multiple values) | works | works today, unchanged |
| a generic function, `id` | infers `id<int>` | infers `id<int>` (new; `parenthesized_callees` lines 30–31, run test) |
| a generic with written arguments, `id<int>` | works | works today, unchanged |
| a trait function, `Tr::m` | calls the impl's `m` | calls the impl's `m` (new; `parenthesized_callees` line 32, run test) |
| a generic trait function, `box::Mapper::apply` | infers `double` | infers `double` (new; run test: `4.5`) |
| a builtin, `__builtin_trap` | works | works today, unchanged |
| a method, `p.get` | calls it | error 3.4, unchanged (`parenthesized_callees` line 33:16) |
| a function-like macro, `MAC` | expands | not expanded, as in C: the declaration the macro hides, as `(halve)(4)`, else `'TWICE' names only a function-like macro, which C expands only where '(' follows its name`, also as `m::name` and for a name the module's C file declares but does not make visible (new; `parenthesized_callees` lines 39–49; see Implementation Notes) |
| a comma expression, `(c, id)` | — | `id` is no callee: `'id' is generic …` at 22:17 (`generics_names`) |

Builtins in type positions are the table of the first decision. `builtin_without_call`'s six present lines, `tests/diagnostics/checked_names` and `tests/errors/trait_method_not_called` (`int (*f)(P *) = Shape::area;`) are unchanged.

## Verification

- Steps 6–9: each changed test gives its expected output. In a scratch copy of each diagnostics directory, `build/release/cove emit main.cove` (the checkout's absolute path) prints exactly `expected.txt`'s diagnostic lines. `tests/run/type_argument_inference` prints its two lines and compiles under `tests/run.sh`'s strict C flags.
- `make test`, through the guard this machine requires: every check passes. No `lib/` file parenthesizes a generic or trait callee or names a builtin as a type, so std's runs see no change.
- `make lint` passes for the five changed `src/` files.
- Size: with `<base>` the commit the branch starts from, `git diff <base> -- src/ | grep '^+[^+]' | grep -cvE '^\+\s*($|//|/\*|\*)'` prints at most 16, and `git diff <base> -- src/ | grep -c '^+[^+]'` at most 36. `git diff --stat <base> -- editors/ lib/` prints nothing.

## Documentation Impact

- Spec 2.4 rule 4, 3.4 and 8.3 (steps 10–12); `docs/rationale/checked-names-and-calls.md` (step 13).
- `ARCHITECTURE.md` items 3 and 4 (step 14); `.agents/ssot/checked-names.md`, `generics.md` and the index (steps 15–17).
- Unchanged: `README.md`, `docs/tour.md` and `docs/from-c.md`, which mention neither case; `docs/rationale/generics.md`, which does not discuss parentheses; `docs/conventions.md`, `docs/std/` and `docs/api/`, as `lib/` does not change.

## Potential Challenges

- **The rewrite in `call_type` and a second check.** If a call is checked again, its callee is already the bare name, so the trait branch takes it the same way; the rewrite needs no guard.
- **The macro checks of `call_type`.** The local `callee` must stay `expr->lhs` as written: the local-replacing-macro check and `const CName *macro = …` below it read it, and a parenthesized macro name is no macro call in C. Only the new `named` is stripped.
- **`expected.txt` order.** Checker errors print before `report_names`' errors, so step 6's three lines go after the present six, not by line number.

## Critical Files

- [src/sema/check_expr.cpp:955](src/sema/check_expr.cpp#L955) `c_name_type`, [:1008](src/sema/check_expr.cpp#L1008) `generic_function_type`, [:1798](src/sema/check_expr.cpp#L1798) `call_type`.
- [src/sema/check_expr.cpp:2032](src/sema/check_expr.cpp#L2032) `sub_slice_type`: the precedent for the checker rewriting a call's form.
- [src/sema/check.cpp:613](src/sema/check.cpp#L613) `called_function`: the precedent for finding a callee through parentheses.
- [src/sema/check_impl.cpp:620](src/sema/check_impl.cpp#L620) `trait_call_type`, which reads `call->lhs` as the trait's name.
- [src/sema/check_type.cpp:140](src/sema/check_type.cpp#L140) `lower_named`.
- [src/sema/names.cpp:146](src/sema/names.cpp#L146) `report_unknown`, [src/sema/names.cpp:192](src/sema/names.cpp#L192) `report_finding` (the WrongKind text matched).
- [src/sema/resolve.cpp:1604](src/sema/resolve.cpp#L1604) `resolve_expr`, which sets `_callee`.
- `plans/implemented/builtin-without-call.md`, whose footnote `[^parens]` and audit raised both cases.

## Non-Goals

- **A method called through parentheses,** `(p.get)()`. It keeps its error (third decision).[^member]
- **A builtin in a function-like macro's argument whose role is a type,** as `va_arg(ap, __builtin_trap)`. It is a type name, so it gets the new error, `not a type`, as clang's `unknown type name` says. Nothing more is planned for it.
- **Other `call->lhs` readers about macros** (`check_macros.cpp`, `calls_c` in `check_constant.cpp`, `extract.cpp`, `unused_imports.cpp`, `expands_as_macro`, `resolve_call_arguments`). They must see the parentheses, which keep C's preprocessor from expanding a function-like macro.

---

## Addendum: The New Diagnostics Test

`tests/diagnostics/parenthesized_callees/main.cove`:

```cove
// A callee's name in parentheses is the same callee, as in C (spec 3.4): a generic function infers its type arguments
// (spec 8.3) and a trait function takes its receiver. A member in parentheses is the member's value, as C reads it, so
// a method there is an error.
T id<T>(T x) {
    return x;
}

struct P {
    int v;
}

impl P {
    int get() const {
        return self.v;
    }
}

trait Tr {
    int m() const;
}

impl Tr for P {
    int m() const {
        return self.v;
    }
}

int main(void) {
    P p = { .v = 1 };
    int a = (id)(p.v);
    int b = ((id))(2);
    int c = (Tr::m)(&p);
    int d = (p.get)();

    return a + b + c + d;
}
```

`tests/diagnostics/parenthesized_callees/expected.txt`:

```text
main.cove:33:16: error: 'get' is a method of 'struct P'; call it, as in 'x.get()' (spec 3.4)
```

---

## Notes

[^type-positions]: Checked on main's release build (07cdfef4). The value error reaches a type position because `lower_named` calls `c_name_type` for a type name with no C declaration (`check_type.cpp:186`), and `c_name_type` cannot tell a type use from a value use. Type positions that reach it: a declaration's type (`__builtin_trap x;`, which Cove's parser reads as a declaration, as it reads `name name`), a parameter's, a field's and a return type, `alignof`'s lone name (`parse_alignof` takes a lone undeclared name as a type), and a type-role argument of a function-like macro (`va_arg`, `offsetof`). Not type positions: `typeof(__builtin_trap)`, `sizeof(__builtin_trap)` and `__builtin_trap *p;`, which Cove reads as expressions, as C does, so the value error stays right for them. `(__builtin_trap) 1` is a syntax error in Cove, since the name is no known type. With `clang-20 -std=c23 -fsyntax-only`: a parameter's, a field's, `va_arg`'s and `offsetof`'s builtin give `unknown type name '__builtin_trap'`. `__builtin_trap x;` gives `builtin functions must be directly called`, as clang reads an expression there. `_Alignof(__builtin_trap)` gives that too, after a GNU-extension warning. Cove's `alignof` takes only a type (spec 7.1), and for `alignof(printf)` Cove says `'printf' is not a type`, so `not a type` is the consistent text in all of these.

[^survey]: Every reader of a call's callee was checked on main's release build, with `(f)(…)` for each form. Default arguments `(add)(1)`, named arguments `(add)(.a = 1, .b = 5)`, must-use `(add)(1, 2);` (warns), destructuring `int f, int g = (two)();`, written type arguments `(id<int>)(3)`, builtins `(__builtin_trap)()`, mocks and `...` forwarding (`called_function`) already strip parentheses. `(id)(1)` was the resolver's `'id' is generic` error, and `(Tr::m)(&p)` the checker's `must be called` error from `name_type`'s trait case, since `call_type` sends only an unparenthesized trait name to `trait_call_type`.

[^why-report-unknown]: Reporting in the checker instead would need `c_name_type` to know that it lowers a type, through a new parameter, and would write a second copy of the `is not a type` text outside `names.cpp`. The finding already has `as_type`, and `report_unknown` is where an Unknown finding meets libclang's answer. libclang's question cannot tell a type from a value (it asks `__typeof__(name)`, which takes both), so `Known` stays untold in a type position. `Builtin` is the one answer that says the name is a function.

[^rewrite]: The other way is `strip_parens(call->lhs)` at each reader: `trait_call_type`, `report_missing_trait_impl`, `emit_c.cpp`'s use report (which spells `expr->lhs->name`) and `call_text`, which spells `expr->lhs->name.type_arg_types` for a generic trait function's copy. That is four readers kept right only by care, and a future one would miss it. A trait call has no C meaning for its parentheses, since it prints the impl function's C name, so dropping them loses nothing. The index and the formatter are unaffected: the index strips parentheses itself (`callee_of`), and the formatter reads tokens.

[^member]: Treating `(x.m)(…)` as a method call would send a parenthesized member to `member_call_type`, which passes `called = true` to `find_member`. `check_written_member` would then report a C struct's member that a function-like macro replaces, as in `(s.at)(1)`, which is the form spec 2.4 tells the user to write to avoid that macro. Avoiding that needs a `called` that tells written parentheses apart, plus `strip_parens` in `member_call_type`, `method_call_type`, `bound_method_call_type`, `check_infer.cpp:130`, `check_copies.cpp:99`, `check_results.cpp:293`, `receiver_text` and `call_text`. That is outside the budget and outside C's rule, as a method member is no value in Cove. The present error says how to call it.

[^prototype]: The code of Internal Structure and steps 1–5, without the doc comment changes, was built in a scratch copy of main (07cdfef4) with `make PROFILE=release`. It measured 14 code lines and 16 lines in all by Verification's formulas. With the tests of steps 6–9, every `tests/diagnostics` program printed its `expected.txt`, every `tests/errors` program failed with its `expect`, and every `tests/run` program printed its `expected.txt`. `type_argument_inference` also compiled with the strict C flags. The comment changes of steps 1–5 add about 14 lines, about 30 in all.

## Implementation Notes

- The follow-up round (2026-12-23) changed the plan's rule for a function-like macro's name with no `(` after it. The plan left it to C, unchanged; but Cove bound such a name to the macro, which C does not expand there, so `(TWICE)(3)` and `int g = TWICE;` got no error from Cove and were left to the C compiler. The rule now has one home, `replacing_macro` (`c_headers.cpp`): a macro of the module's C file replaces a name where C expands it, an object-like one anywhere and a function-like one only where `(` follows the name or in another function-like macro's argument. `bind_c_name`, `resolve_value_name` and `check_bound` take an `expanded` flag and ask it. Where no macro replaces the name, it binds the declaration the macro hides, as `(halve)(4)` calls the `static inline` function. Where only such a macro has the name, it is the new `NameProblem::Unexpanded` finding: `'TWICE' names only a function-like macro, which C expands only where '(' follows its name (spec 2.4)`. This holds for `m::name`, which otherwise keeps its own errors, and for a name the module's C file declares but does not make visible, which binds the hidden declaration with the usual warning. In a function-like macro's argument, `APPLY(TWICE, 3)`, the name stays the macro: `Resolver::_macro_argument` comes from the call's `Expr::preprocessor_split`, which the parser sets for exactly the calls whose callee is a function-like macro in effect.
- `Resolver::_callee` stays the callee as written, not `strip_parens(expr->lhs)` as Architecture Decisions gives: `resolve_type_args` strips the parentheses where it compares, and the macro rule needs to know whether the name is the whole callee.
- A type argument with no known type gets one error. `unusable_type_argument` returns no reason for the silent unknown, since an error already followed it, so a call with an undeclared argument does not also get `Cove cannot see its type`. That premise needed one more change: `check_bound` returned early for any `m::name` that `bind_c_name` bound to C, so `Box<m::VALUE>` with `#define VALUE 3`, `m::cvar *` for a variable `cvar` and `int x = m::my_int;` for a typedef got the silent unknown with no error, and the first two compiled wrongly. `check_bound` now places such a name as it places the unqualified one, whose declarations the module sees through its import of m, so a C name of the other kind is the `WrongKind` error; it still returns early for a name lookup reported and, unqualified only, for an ambiguous import, which `m::` settles (`tests/diagnostics/unknown_reasons`, lines 144–147, with `vals.cove` and `vals.h`). The example that an inference error suggests writes `int` for any argument that holds an unknown type, through `holds_unknown` in `check_infer.cpp`, so it never prints `<unknown>` (`tests/diagnostics/unknown_reasons`, line 138).
- Files touched beyond the plan's table: `src/program.h` (`Unexpanded`), `src/sema/check_infer.cpp`; `tests/diagnostics/parenthesized_callees/` gained `callees.h`, `macros.cove` (an `export c` module, for `macros::TWICE`), `wrapper.h` and `wrapped.h` (a header another includes without making it visible); `tests/diagnostics/string_pieces` (`"a" FMT`, with `FMT` a function-like macro, is now the `Unexpanded` error, reported with the name findings, instead of the string-joining error); `tests/diagnostics/unknown_reasons`.
- Size: the Verification formula prints 44 code lines and 85 in all, against a budget of 16 and 36, an overrun the user approved (34 and 69 before the follow-up round's audit fixes, 45 and 84 before the `m::name` change, 14 in the prototype). The plan's own steps fit; the macro rule and the one-error type argument added the rest. 20 code lines and 39 in all are removed in the same diff.
