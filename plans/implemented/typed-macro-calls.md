---
depends-on: [posix-raw-hover-docs]
---

# Typed Macro Calls — Implementation Plan

## Overview

The index gives no type to five calls that the `Returns:` label check in [tests/project/test_vscode.sh:1761](tests/project/test_vscode.sh#L1761) lists as untyped: `FD_ZERO(&set)` and `va_start`, `va_arg`, `va_copy` and `va_end` on a `va_list`. The user decided on 2026-12-16 that they become typed. This plan gives each call the type C gives it, `void` for the four statements and calls with no value and the type argument for `va_arg`. The test then checks their labels by type like every other call.

Three gaps cause it, all in the C questions of the type checker ([src/sema/check_macros.cpp](src/sema/check_macros.cpp)) and the C type reader ([src/sema/c_headers.cpp](src/sema/c_headers.cpp)):

1. On x86-64, `va_list` is `struct __va_list_tag[1]`. That record is one clang declares itself, and C source cannot name it, so a question's stand-in `typedef struct __va_list_tag __cove_arg_0[1];` declares a new, incomplete struct.[^why-incomplete] The fix spells the record through the typedef clang does declare, as `typeof(**(__builtin_va_list *)0)`.
2. A question's function is always `void __cove_value__(void)`, so `va_start` fails on every target with "'va_start' used in function with fixed args". The question's function now ends in `...` when the C function the call stands in does.
3. `FD_ZERO` expands to `do … while (0)`, a statement, which `__typeof__((…))` cannot hold. A call that C reads as a statement but not as an expression now has type `void`, and Cove reports it where a value is needed, as C would.

The same information also types `args`, a named variadic parameter, which the type checker leaves silently unknown today, so `va_arg(args, Node *).next` is not auto-dereferenced and nothing warns.

**Budget:** at most 45 added lines of code under `src/` (75 with comments and blank lines), counted by the formula in `## Verification`; at most 45 added test lines.

---

## Architecture Decisions

### The question asks C, as before; only what it writes changes

Every change stays inside the existing question model: `Checker::macro_call_type` ([src/sema/check_macros.cpp:144](src/sema/check_macros.cpp#L144)) writes stand-ins and a probe, and `CReader::ask` reads the answer. No new probe kind is read in `read_answer`. That model is the precedent: the statement question `void __cove_stmt__(void) { call; }` already exists ([src/sema/check_macros.cpp:161](src/sema/check_macros.cpp#L161)) and is reused for the statement test below.

### A record clang declares under its own name is spelled through `__builtin_va_list`

`TagInfo` gets a field `c_spelling`, the C spelling of a tag that C source cannot name. `HeaderReader::register_tag` sets it to `typeof(**(__builtin_va_list *)0)` for a record that has a name of its own and no file, which in clang 20 is only x86-64's `struct __va_list_tag`.[^own-named-record] `spelled()` in [src/sema/types.cpp:1238](src/sema/types.cpp#L1238), which every C spelling of a type goes through (question stand-ins, `c_declaration`, `c_type_spelling` for generic copies), prints `c_spelling` when it is set. Messages, hover and mangled names keep `TagInfo::name`, `struct __va_list_tag`.

This extends the rule `HeaderReader::convert` already has ([src/sema/c_headers.cpp:2080](src/sema/c_headers.cpp#L2080)): AArch64's `struct __va_list`, which `__builtin_va_list` names directly, is named `__builtin_va_list`. x86-64's record is the element of the array that typedef names, so it is spelled as that element.

| Target | `va_list ap` | Stand-in Cove writes for `ap` |
|---|---|---|
| x86-64 | `struct __va_list_tag[1]` | `typedef typeof(**(__builtin_va_list *)0) __cove_arg_0[1];` |
| AArch64 | `__builtin_va_list` (a struct) | `typedef __builtin_va_list __cove_arg_0;` (unchanged) |
| RISC-V 64 | `void *` | `typedef void *__cove_arg_0;` (unchanged) |

### A question's function has the `...` of the function the call stands in

`value_snippet` takes the parameter list of its function, and the statement question writes the same list. `Checker::question_parameters()` gives it: `...` where the checked body is printed into a C function that ends in `...`, else `void`.[^variadic-question] A function with a named variadic parameter, `...args`, prints its body into its va_list variant, which ends in `va_list args`, not `...`, so its questions get `void`.

| Call | In | Answer |
|---|---|---|
| `va_start(ap)` | `int f(int n, ...)` | `void` |
| `va_start(ap)` | `void g(void)` | cannot tell: libclang reports "'va_start' used in function with fixed args" |
| `va_start(args)` | `int h(int n, ...args)` | cannot tell, the same reason, as C rejects it in the variant |

### A call C takes as a statement but not as an expression has type `void`, and is an error where a value is needed

When the value question gives no value, `macro_call_type` asks two statement questions with the same stand-ins and parameter list. If `call;` is valid and `(void)0, call;` is not, the call is a statement:[^statement-probes] Cove reports `'FD_ZERO' expands to a statement, which has no value; C takes a call of it only as a statement of its own (spec 2.4)` at the macro's name and gives the call the type `void`.[^void-after-error] The error is exact: `macro_call_type` reaches the value question only for a call that is not its statement's whole expression, and C rejects a statement anywhere else, `typeof` included.

| Header macro | Cove | Result |
|---|---|---|
| `FD_ZERO(s)`: `do { … } while (0)` | `typeof(FD_ZERO(&set)) *p;` | error; `p` is `void *` |
| `FD_ZERO(s)` | `FD_ZERO(&set);` | no diagnostic: a statement, as today |
| `#define TAIL(x) ((x) + 1);` | `int t = TAIL(1);` | no diagnostic; the call's type is one Cove cannot tell, as today |
| `#define CAT(a, b) a##b` | `(void)CAT(a, b);` | no diagnostic, as today: `ab;` is no valid statement either |

### `args` has the target's `va_list` type

When the checker starts the body of a function with a named variadic parameter (the loop at [src/sema/check.cpp:88](src/sema/check.cpp#L88)), `Checker::va_param_type` records the parameter's type: the type of `__builtin_va_list` as a question `typedef __builtin_va_list __cove_type__;` gives it, adjusted as a parameter (`TypeTable::decayed`). It fills `_param_types` and `Param::sem` as `param_type` ([src/sema/check_type.cpp:493](src/sema/check_type.cpp#L493)) does for other parameters, so later `param_type` calls return it. Spec 7.6 already says `args` is a `va_list`; the module need not import `stdarg.h`.[^args-typed] On x86-64 `args` is a `struct __va_list_tag *`, on AArch64 a `__builtin_va_list` and on RISC-V 64 a `void *`.

---

## Internal Structure

New and changed declarations, all internal:

```cpp
// src/sema/types.h, struct TagInfo
std::string c_spelling;  // how C spells a tag it cannot name, x86-64's `struct __va_list_tag`; empty for any other

// src/sema/check_internal.h
std::string value_snippet(const std::string &text, const std::string &locals = "",
                          const std::string &parameters = "void");

// class Checker, src/sema/check_internal.h
std::string question_parameters() const;
void va_param_type(Param &param);
```

`question_parameters`:

```cpp
std::string Checker::question_parameters() const {
    bool variadic = _function != nullptr && _function->type->variadic && !_function->has_va_param();

    return variadic ? "..." : "void";
}
```

`macro_call_type` from its `text` line on (the lines between are unchanged):

```cpp
    std::string text = name + "(" + arguments + ")";
    std::string parameters = question_parameters();
    std::string head = question.declarations + question.definitions + question.stand_ins;
    auto ask_statement = [&](const std::string &body) -> const MacroAnswer & {
        return _program.c_reader->ask(*_module, head + "void __cove_stmt__(" + parameters + ") {\n    " + body +
                                                    ";\n}\n", question.tags);
    };
    const MacroAnswer &answer = statement ? ask_statement(text)
                                          : _program.c_reader->ask(*_module, head + value_snippet(text, "", parameters),
                                                                   question.tags);
    // … unchanged: macro_answer, addressable, null_pointer, the statement return, the blocking return …

    // A call C reads as a statement but not as an expression has no value; `(void)0, call;` tells it from an
    // expression its expansion ends with `;`, which C takes as a value (spec 2.4).
    if (answer.value == nullptr && ask_statement(text).problem.empty() &&
        !ask_statement("(void)0, " + text).problem.empty()) {
        error(call->lhs->loc, "'" + name + "' expands to a statement, which has no value; C takes a call of it only as "
                              "a statement of its own (spec 2.4)");

        return _types.builtin(BuiltinKind::Void);
    }

    return answer.value != nullptr ? answer.value : _types.untold(…);  // unchanged
```

`ask` returns a reference into an `std::unordered_map`, so `answer` stays valid across the later `ask_statement` calls.

`va_param_type`:

```cpp
void Checker::va_param_type(Param &param) {
    const MacroAnswer *answer = _program.c_reader != nullptr
        ? &_program.c_reader->ask(*_module, "typedef __builtin_va_list __cove_type__;\n", {}) : nullptr;
    const SemType *type = answer != nullptr && answer->type != nullptr ? answer->type : _types.unknown();
    param.sem = _param_types[&param] = _types.decayed(type);
}
```

---

## Ordered Implementation Steps

1. **`TagInfo::c_spelling`.** In [src/sema/types.h:83](src/sema/types.h#L83), add the field after `underlying`, with a doc comment: how C source spells a C tag that it cannot name, x86-64's `struct __va_list_tag`, which clang declares itself, through the typedef clang declares for it (`HeaderReader::register_tag`); empty for any other tag, which `name` spells.
   In `spelled()` ([src/sema/types.cpp:1238](src/sema/types.cpp#L1238)), make the `Tag` case print `type->tag->c_spelling` when it is not empty, else `tag_spelling(*type->tag)` as now. Leave `tag_spelling`, `mangled_type` and `type_text` alone.
   Check: `grep -n c_spelling src/sema/types.cpp` shows only `spelled()`.

2. **Set it in `register_tag`.** In [src/sema/c_headers.cpp:2289](src/sema/c_headers.cpp#L2289), inside `if (is_new)` after `entry->second->c_place = met.place;`, set `entry->second->c_spelling` to `"typeof(**(__builtin_va_list *)0)"` when `met.own_name && met.place.file.empty()`, else leave it empty. Comment: a record clang declares itself under a name of its own, x86-64's `struct __va_list_tag`, is the element of the array `__builtin_va_list` names, the only way C source can spell it. The cached `tag` line holds `own_name` and the file, so a context read from the header cache gets the same spelling. Update the comment of `convert` ([src/sema/c_headers.cpp:2053](src/sema/c_headers.cpp#L2053)) to say that such a record is spelled through `__builtin_va_list` (`TagInfo::c_spelling`).
   Check: after `make`, in a scratch project with `import std::libc;` and `void f(int n, ...) { va_list ap; va_arg(ap, int).x; }`, `cove check` reports `'.x' needs a struct or union, but the operand has type 'int'` and no longer `incomplete element type`.

3. **The question's parameter list.** In [src/sema/check_macros.cpp:18](src/sema/check_macros.cpp#L18), give `value_snippet` a third parameter `parameters`, default `"void"`, written as `void __cove_value__(<parameters>)`, and update its doc comment and its declaration in [src/sema/check_internal.h:60](src/sema/check_internal.h#L60). Add `Checker::question_parameters()` (Internal Structure) in `check_macros.cpp` before `macro_call_type`, declared in `check_internal.h` beside `macro_call_type` ([src/sema/check_internal.h:386](src/sema/check_internal.h#L386)), with a doc comment: `...` where the C function the checked body is printed into ends in `...`, so that `va_start` reads as there, else `void`; a body with a named variadic parameter is printed into its va_list variant, which takes a `va_list` instead (spec 2.4, 7.6).
   In `macro_call_type`, build the statement probe and the value probe with `question_parameters()` as Internal Structure shows. In `expansion_type` ([src/sema/check_macros.cpp:203](src/sema/check_macros.cpp#L203)), pass `question_parameters()` as `value_snippet`'s third argument. The other callers (`string_literal_type`, line 520, and [src/sema/check_expr.cpp:875](src/sema/check_expr.cpp#L875)) keep the default.
   Check: in the scratch project, `typeof(va_start(ap)) *p;` in `void f(int n, ...)` gives `p` the type `void *` in `cove check --index`.

4. **Statements have type `void`.** In `macro_call_type`, after the `blocking` return and before the final return, add the statement test of Internal Structure. Update `macro_call_type`'s doc comment: a call C reads as a statement but not as an expression is an error there and has type `void`.
   Check: `typeof(FD_ZERO(&set)) *p;` with `fd_set set = {};` gives the error and `p` the type `void *`; `FD_ZERO(&set);` alone gives no diagnostic.

5. **Type `args`.** Add `Checker::va_param_type(Param &param)` (Internal Structure) after `param_type` in [src/sema/check_type.cpp:493](src/sema/check_type.cpp#L493), declared beside `param_type` in [src/sema/check_internal.h:508](src/sema/check_internal.h#L508), with a doc comment: the type of a named variadic parameter, the va_list variant's parameter, so the target's `va_list` as libclang gives `__builtin_va_list` whatever the module imports, adjusted as a parameter (spec 7.6); unknown without libclang. In [src/sema/check.cpp:90](src/sema/check.cpp#L90), right after `_function = decl;`, call it when `decl->has_va_param()`, on `decl->type->va_param`. In [src/sema/index.cpp:1005](src/sema/index.cpp#L1005), pass `type.va_param.sem` as `declare`'s fourth argument, as the loop above it does for other parameters.
   Check: in `int h(int n, ...args) { return va_arg(args, int); }`, `cove check --index` gives the use of `args` a type: `struct __va_list_tag *` on x86-64.

6. **Run test.** In [tests/run/c_macros/main.cove](tests/run/c_macros/main.cove), after `sum_vecs`, add under one comment (va_arg's value has its type argument's type, so `.` auto-derefs a pointer, from a `va_list` the function starts and from a named variadic parameter, spec 2.4 and 7.6):

    ```cove
    int first_x(...) {
        va_list args;
        va_start(args);
        int x = va_arg(args, Vec *).x;
        va_end(args);

        return x;
    }

    int second_y(...args) {
        (void)va_arg(args, Vec *);

        return va_arg(args, Vec *).y;
    }
    ```

    In `main`, after the `sum_vecs` line: `io::printf("%d %d\n", first_x(&a), second_y(&a, &b));` with the comment `// 1 4`, and add the line `1 4` after line 3 of [tests/run/c_macros/expected.txt](tests/run/c_macros/expected.txt).
   Check: the test passes as `check_run` in [tests/run.sh:368](tests/run.sh#L368) runs it. Before steps 2 and 5 it fails: the C compiler rejects `.x` and `.y` on a pointer.

7. **Diagnostics test.** In [tests/diagnostics/macro_calls/shapes.h](tests/diagnostics/macro_calls/shapes.h), add `#define TAIL(x) ((x) + 1);` after `STATEMENT`. In [tests/diagnostics/macro_calls/main.cove](tests/diagnostics/macro_calls/main.cove), insert after line 46 (`(void)HALF(1).v;`) the two lines `    (void)STATEMENT(1);` and `    int tail = TAIL(1);`, so no earlier line moves, and extend the comment on lines 1–2 with "the error where a statement's call stands for a value". Add to [tests/diagnostics/macro_calls/expected.txt](tests/diagnostics/macro_calls/expected.txt), after the `main.cove:46:19:` line, `main.cove:47:11: error: 'STATEMENT' expands to a statement, which has no value; C takes a call of it only as a statement of its own (spec 2.4)`. `TAIL` adds no line.
   Check: the test passes as `check_diagnostic` ([tests/run.sh:400](tests/run.sh#L400)) runs it; if Cove prints the new line elsewhere in the order, move it there, as the order is Cove's.

8. **Label check.** In [tests/project/test_vscode.sh](tests/project/test_vscode.sh):
    - `probeIndex` ([line 1707](tests/project/test_vscode.sh#L1707)) also returns `errors: run.stderr.toString()`; its comment says it returns the index with its text and its diagnostics.
    - The table ([line 1761](tests/project/test_vscode.sh#L1761)): the comment above says that a third item, `'statement'`, marks a family whose calls are statements, `do … while (0)`, which the index types `void` and Cove reports where a value is needed, as in the probe's `typeof`. `FD_ZERO`'s line ends in `'statement'`; the three `varargs` lines lose their third item.
    - `checkLabels` ([line 1797](tests/project/test_vscode.sh#L1797)): read the third item as `kind` and set `statement: kind === 'statement'` in place of `untyped`. Call `probeIndex` with the regular expression `/^source\/main\.cove:\d+:\d+: error: '(\w+)' expands to a statement, which has no value/`, and assert that the names it matches in `errors`, in order, are those of the calls marked `statement`. Replace the guard at [line 1836](tests/project/test_vscode.sh#L1836) with one that asserts that no call's `typeof` line is `<unknown> *` or empty, placed before the label comparison, with the comment "Every call has a type, so a cove that cannot type one fails here." Drop `!call.untyped &&` from the comparison.
   Check: `grep -n untyped tests/project/test_vscode.sh` finds nothing; the script passes as `check_project` ([tests/run.sh:435](tests/run.sh#L435)) runs it.

9. **Documents.** Make the edits of `## Documentation Impact`.

10. **Size.** Run the formula of `## Verification` and stay within the budget.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/types.h` |
| Modify | `src/sema/types.cpp` |
| Modify | `src/sema/c_headers.cpp` |
| Modify | `src/sema/check_macros.cpp` |
| Modify | `src/sema/check_internal.h` |
| Modify | `src/sema/check_type.cpp` |
| Modify | `src/sema/check.cpp` |
| Modify | `src/sema/index.cpp` |
| Modify | `tests/run/c_macros/main.cove` |
| Modify | `tests/run/c_macros/expected.txt` |
| Modify | `tests/diagnostics/macro_calls/main.cove` |
| Modify | `tests/diagnostics/macro_calls/shapes.h` |
| Modify | `tests/diagnostics/macro_calls/expected.txt` |
| Modify | `tests/project/test_vscode.sh` |
| Modify | `docs/spec/2-modules.md` |
| Modify | `docs/spec/7-6-named-variadic-parameters.md` |
| Modify | `docs/rationale/macro-calls.md` |
| Modify | `docs/from-c.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/macro-calls.md` |
| Modify | `.agents/ssot/c-name-docs.md` |
| Modify | `.agents/ssot/named-variadic-parameters.md` |
| Modify | `.agents/ssot/README.md` |

---

## Expected Behaviour

Each case holds on x86-64, AArch64 and RISC-V 64 hosts, and under `--cflag --target=aarch64-linux-gnu` and `--target=riscv64-linux-gnu` on x86-64. Types are as `cove check --index` gives the `typeof` declaration; "error" and "warning" are Cove's diagnostics.

| # | Code | Expected | Test |
|---|---|---|---|
| 1 | `va_list ap;` in `void probe(int n, ...)`: `typeof(va_start(ap)) *f;` | `void *`, no diagnostic | label check |
| 2 | same: `typeof(va_arg(ap, int)) *f;` | `int *` | label check |
| 3 | same: `va_copy(ap, ap)`, `va_end(ap)` in `typeof` | `void *` each | label check |
| 4 | `va_arg(args, Vec *).x`, `args` a local `va_list` | `.x` printed as `->x`, no warning | run test `c_macros` |
| 5 | `va_arg(args, Vec *).y` in `int second_y(...args)` | `->y`, no warning | run test `c_macros` |
| 6 | `va_start(ap).x` in `void g(void)` with `va_list ap;` | warning: Cove cannot tell the type …: libclang reports "'va_start' used in function with fixed args" … | diagnostics `macro_calls` (in `int main(void)`) |
| 7 | `typeof(FD_ZERO(&set)) *f;` | error `'FD_ZERO' expands to a statement, …`; `f` is `void *` | label check |
| 8 | `FD_ZERO(&set);` | no diagnostic | `tests/run/macro_calls` (`STATEMENT(hits);`) |
| 9 | `(void)STATEMENT(1);` | the statement error at the macro's name | diagnostics `macro_calls` |
| 10 | `int tail = TAIL(1);`, `TAIL` ending in `;` | no diagnostic | diagnostics `macro_calls` |
| 11 | hover on a use of `args` in `...args` function | `struct __va_list_tag *` (x86-64) | manual |
| 12 | hover on `va_list ap` | `struct __va_list_tag[1]` (x86-64), unchanged | manual |
| 13 | a second `cove check` of the same project, which reads the header cache | the same answers as cases 1–7 | label check (its probes rerun in one project) |

---

## Verification

Run every build and test under the project's guarded-run rules (one heavy job at a time).

- `make` builds `build/debug_checked/cove`; `make lint` passes for the changed sources.
- The diagnostics test: in `tests/diagnostics/macro_calls`, `../../../build/debug_checked/cove emit main.cove -d <scratch dir> 2>&1 | grep -E '^[^ ]+:[0-9]+:[0-9]+: (error|warning|note): ' | diff - expected.txt` prints nothing.
- The run tests `c_macros`, `named_varargs` and `macro_calls`: `build/debug_checked/cove run <the STRICT_C flags of tests/run.sh:124> tests/run/<name>/main.cove | diff - tests/run/<name>/expected.txt` prints nothing for each.
- `tests/diagnostics/macro_arguments` and `tests/diagnostics/named_varargs` still pass, as `check_diagnostic` runs them.
- `tests/project/test_vscode.sh` passes in a fresh copy of `tests/project/fixture/` with `COVE` set, as `check_project` runs it.
- Cross-target: a scratch project with `import std::libc;` and the label probe's five calls in `void probe(int n, ...)` gives `void *` for `va_start`, `va_copy`, `va_end`, `int *` for `va_arg` and the statement error for `FD_ZERO` under `cove check --index --cflag --target=aarch64-linux-gnu` and `--target=riscv64-linux-gnu`.
- `python3 tools/docs/gen_api.py --check` finds `docs/api/` current; `make test` passes.
- `grep -rn "va_list_tag\|untyped" .agents/ssot/c-name-docs.md` finds nothing.
- Size: `git diff feature/posix-raw-hover-docs -- src | grep '^+' | grep -v '^+++' | grep -cvE '^\+\s*(//|/\*|\*|$)'` is at most 45, and `git diff feature/posix-raw-hover-docs -- src | grep '^+' | grep -vc '^+++'`, every added line, at most 75.

---

## Documentation Impact

- [docs/spec/2-modules.md:118](docs/spec/2-modules.md#L118): "a type, a statement that declares names, or an expression of the type C gives it" becomes "a type, a statement, which may declare names, or an expression of the type C gives it". After the bullet on statements that declare (line 120), add a bullet: a call that C reads as a statement but not as an expression, as `FD_ZERO(&set)`, whose expansion is `do … while (0)`, has no value: its type is `void`; it stands only as a statement of its own, and anywhere else it is an error, quoting the message; a macro whose expansion is an expression followed by `;` is no such statement, and a call of it where a value is needed has a type Cove cannot tell. In the bullet "Any other call is an expression …" (line 121), add that C reads the call as in the function where it stands, so in a function that ends in `...` `va_start(ap)` is a `void`, while C rejects it in one that does not; and that with `va_list ap`, `va_arg(ap, Node *)` is a `Node *`, so `va_arg(ap, Node *).next` is `va_arg(ap, Node *)->next` (4.1). Fragments only, no whole-file blocks.
- [docs/spec/7-6-named-variadic-parameters.md](docs/spec/7-6-named-variadic-parameters.md), the bullet "`args` is a parameter of type `va_list`": add that it is the target's `va_list` whether or not the module imports `stdarg.h`, so `va_arg(args, Node *).next` auto-derefs (4.1).
- [docs/rationale/macro-calls.md](docs/rationale/macro-calls.md): in **Why.**, a short paragraph: a call whose expansion is a statement, as `FD_ZERO`'s `do … while (0)`, has no value, so its type is `void`, and Cove reports it where a value is needed, which C would report only in the generated C; a question asks in a function with the same `...` as the call's and writes the target's `va_list` as C spells it, so `va_start` and `va_arg` read as in the program. In **Cost.**: a value question that C rejects asks two statement questions more.
- [docs/from-c.md:80](docs/from-c.md#L80): "a statement that declares, as `DECLARE_COUNTER(hits);`," becomes "a statement, which may declare, as `DECLARE_COUNTER(hits);`, or have no value, as `FD_ZERO(&set);`,".
- [ARCHITECTURE.md](ARCHITECTURE.md): item 4's sentence on `macro_call_type` (`grep -n "asks a statement question" ARCHITECTURE.md`) gains the parameter list (`question_parameters`) and the statement test with its error and `void`; item 6's sentence on `tag_of` and AArch64's `struct __va_list` (`grep -n "a record clang declares itself" ARCHITECTURE.md`) gains x86-64's `struct __va_list_tag`, spelled through `__builtin_va_list` by `register_tag` (`TagInfo::c_spelling`), which `spelled` prints; the sentence "of type `va_list` as written and never resolved (`Decl::has_va_param`)" gains that the checker types it as the target's `va_list` (`Checker::va_param_type`).
- [.agents/ssot/macro-calls.md](.agents/ssot/macro-calls.md): under Decisions, the user decision of 2026-12-16, typed calls for `va_list` arguments and statement macros as `void`, its means plan choices (`plans/typed-macro-calls.md`). Under Plan choices: the question's function's parameter list; the statement test with its two questions, the error and `void`; the spelling of clang's own-named record. Under Known gaps: a statement macro as a `for` loop's first clause, which Cove takes as a statement there, is left to the C compiler.
- [.agents/ssot/c-name-docs.md](.agents/ssot/c-name-docs.md): delete the first Known gaps line (the five untyped calls); decision 9 gains "every call has a type since 2026-12-16; `FD_ZERO` is checked as a statement, by Cove's error and its `void`".
- [.agents/ssot/named-variadic-parameters.md](.agents/ssot/named-variadic-parameters.md): drop "`args` has unknown type to the frontend" from Known gaps; add a plan choice: `args` has the type of `__builtin_va_list`, asked of libclang, adjusted as a parameter.
- [.agents/ssot/README.md](.agents/ssot/README.md): the Macro calls line gains "a statement's call `void`, an error where a value is needed".

Every prose edit follows [WRITING.md](WRITING.md).

---

## Potential Challenges

- **The header cache.** `c_spelling` is derived from the `own_name` and file of the cached `tag` line, so a run that reads `cove-c-headers` gets it too; case 13 checks it, as the label check's probes reuse one project.
- **A module whose C file has no headers** asks `typedef __builtin_va_list __cove_type__;` for `args`; the builtin needs none, and `check_expr.cpp:875` asks questions of any module the same way.
- **Unused imports.** The new questions reference nothing outside the question but the builtin typedef, which has no file; check that `warn_unused_imports` reports the same for `tests/run/named_varargs` before and after.
- **Two more parses per failing value question.** Only calls C rejects as values pay them, and the answers cache keeps them.

---

## Critical Files

- [src/sema/check_macros.cpp](src/sema/check_macros.cpp): `value_snippet`, `question_argument`, `macro_call_type`, `expansion_type`, the precedent for every question.
- [src/sema/c_headers.cpp:2053](src/sema/c_headers.cpp#L2053) (`convert`, the AArch64 rule), [2191](src/sema/c_headers.cpp#L2191) (`tag_of`), [2280](src/sema/c_headers.cpp#L2280) (`register_tag`), [3768](src/sema/c_headers.cpp#L3768) (`read_answer`).
- [src/sema/types.cpp:1213](src/sema/types.cpp#L1213) (`spelled`), [src/sema/types.h:83](src/sema/types.h#L83) (`TagInfo`).
- [src/sema/check_type.cpp:493](src/sema/check_type.cpp#L493) (`param_type`), [src/sema/check.cpp:88](src/sema/check.cpp#L88).
- [src/sema/check_expr.cpp:1491](src/sema/check_expr.cpp#L1491): where `statement` is decided.
- [tests/project/test_vscode.sh:1707](tests/project/test_vscode.sh#L1707)–1843: the label check.
- [docs/spec/2-modules.md:118](docs/spec/2-modules.md#L118)–122 and [.agents/ssot/macro-calls.md](.agents/ssot/macro-calls.md).

---

## Non-Goals

- **Types of macro calls that are whole statements.** `FD_SET(1, &set);` and `va_end(ap);` keep no type in the index, as every macro call statement today: a statement's value is not asked for (spec 2.4). The label check types calls through `typeof`.
- **Messages and hover for x86-64's `va_list`** keep clang's name, `struct __va_list_tag[1]`, not `va_list`: Cove's types resolve typedefs.
- **A statement macro in a `for` loop's first clause** stays a statement to Cove and an error only to the C compiler; recorded as a known gap.
- **Checking that `...e` forwards a `va_list`** stays the C compiler's (spec 7.6).

---

## Implementation Notes

- **`TagInfo::c_spelling`'s place and comment.** The plan put the field after `underlying` with a block doc comment; it sits after `c_definitions` with a trailing comment, as its neighbours have, which the plan's Internal Structure also shows. This kept the `src/` lines within the 75-line budget.
- **`va_param_type`** reads the answer's `type` directly instead of through a pointer to the answer, three lines in place of five; the behaviour is the plan's.
- **Size.** Under `src/` (`git diff ee641481 -- src`, the plan's formula against the branch's start point, which holds `feature/posix-raw-hover-docs`): 52 code lines and 87 in all before the name check, against 45 and 75; before the audit round 1 fix below, 45 and 75. Tests add 51 lines against 45, and 7 more by the user decision of 2026-12-16 below, 58 in all. The code budget is passed by 7 lines, 6 of them the round 1 fix, and the test budget by 13, the label check's error assertion and its comment, which step 8 asks for, the round 1 fix's test lines and the 7 of the missing tests. User decision 2026-12-16: the overrun is accepted, plus the name check's lines (below). With the name check alone (user decision 2026-12-16, "name check only, cannot-tell later"), `src/` adds 53 code lines and 89 in all against `dd081442`, the branch's base after re-chaining, and the tests 63 lines, the 15 expected lines that only moved down not counted.
- **Cross-target verification.** On this x86-64 host: a scratch project with the label probe's five calls in `void probe(int n, ...)` and `va_arg(args, Node *).v` in an `...args` function gives `void *` for `va_start`, `va_copy` and `va_end`, `int *` for `va_arg`, the statement error and `void *` for `FD_ZERO`, and `args` the types `struct __va_list_tag *`, `__builtin_va_list` and `void *`, under the host's flags, `--cflag --target=aarch64-linux-gnu` and `--cflag --target=riscv64-linux-gnu`. `tests/run/c_macros`, `named_varargs` and `macro_calls` print their `expected.txt` built for both targets and run under QEMU (`QEMU_LD_PREFIX=/usr/<triple>`), and `tests/diagnostics/macro_calls` prints its `expected.txt` with both targets' flags. A copy of `test_vscode.sh` whose `probeIndex` adds `--cflag --target=<triple>` to every probe passes in full for both targets. Not verified: a native AArch64 or RISC-V 64 host, whose system headers differ from the cross headers.
- **Audit round 1 fix: a statement macro's call as another macro's argument.** The plan held that `macro_call_type` asks the value question only where C rejects a statement, but a macro argument the role probes read as a value may stand where the outer macro puts it, as `RUN(FD_ZERO(&set))` with `#define RUN(s) do { s; } while (0)`, which C accepts and the first version reported. Invariant: the statement error fires only where Cove itself needs the call's value; a call that is a whole argument of a function-like macro's call is placed by that macro. `call_type` marks such an argument in `Checker::_macro_argument` while it checks it, saved and restored around each argument so nested calls see their own, and `macro_call_type` gives it a type Cove cannot tell, with the statement's reason, in place of the error and `void`. Readers: only `macro_call_type`'s statement test reads the mark, by identity with the call; a wrapped argument, as `ID((void)STATEMENT(1))`, is not the whole argument and keeps the error. The outer call's question writes the unknown argument as `0`, as for any argument Cove cannot type, so `RUN(STATEMENT(1));` stays silent and `FIRST(STATEMENT(1)).v` warns with the reason; `tests/diagnostics/macro_calls` pins both. This adds 6 code lines, past the 45-line budget. User decision 2026-12-16: keep the type Cove cannot tell for a statement macro's call that is a whole argument of another macro's call, with the error everywhere else.
- **Audit.** Round 1 found the blocking false error above; round 2 closed it and found nothing blocking. Advisories fixed: the size note, a Known gaps line in `.agents/ssot/macro-calls.md` for a statement macro's call that another macro places where C rejects it, and a comment's place. Advisory: `register_tag` could also check the record's name, `__va_list_tag`, so that another clang record of the same kind is not spelled as va_list's element; the user decided to add the check (below). The two missing tests the audit named are added, below.
- **User decision 2026-12-16: add the missing tests.** `tests/diagnostics/macro_calls` now pins the error for a statement macro's call wrapped inside another macro's argument, `ID((void)STATEMENT(1));` with `#define ID(x) x` in `shapes.h`, at `STATEMENT`, and Expected Behaviour row 6, `va_list ap;` and `va_start(ap).x;` in `int main(void)`, whose warning quotes libclang's "'va_start' used in function with fixed args". The test now imports `stdarg.h`, so its later lines and their expected lines move down by one. Each new line fails on a mutation of what it pins: exempting every call inside a macro's argument (`_macro_argument != nullptr` for `call == _macro_argument`) drops the error, and a question function that always ends in `...` types `va_start` as `void`, so `.x` is an error instead of the warning. The expected lines are the same under `--cflag --target=aarch64-linux-gnu` and `--cflag --target=riscv64-linux-gnu`.
- **User decision 2026-12-16: the name check.** `register_tag` spells only the own-named record with no file named `__va_list_tag` through `__builtin_va_list`. The audit's case is not only a future one: `__NSConstantString`, an implicit typedef clang declares in every C file on every target, names `struct __NSConstantString_tag`, which a header reaches as an own-named record with no file through `typeof(*(__NSConstantString *)0)`; without the check a question spelled it as va_list's element, so `ID(ns).length` was the error "'struct __va_list_tag' has no member named 'length'". With the check, the question spells it `struct __NSConstantString_tag`, which in C source declares another, incomplete tag, so `ID(ns).length` is the false error "'struct __NSConstantString_tag' is incomplete here: …". A first version made that exact (`TagInfo::c_nameless`, `MacroQuestion::nameless`, a type Cove cannot tell in `question_argument` and `expansion_local_type`, and no clash question in `standing_declaration`), 19 code lines and 32 in all more. User decision 2026-12-16 ("name check only, cannot-tell later"): keep the name check alone and remove that machinery; the false incomplete error, libclang's "variable has incomplete type" warning for a local an object-like macro names, the false clash error "conflicting types" for an `[[export]]` function a header declares alike with such a type, a generic struct's field of that type argument and a member a macro replaces are one Known gaps line in `.agents/ssot/macro-calls.md`, whose exact handling will be planned separately. `tests/diagnostics/macro_calls` keeps one line, `(void)ID(ns).length;` with `ns_tag_t`, that `typeof` in `shapes.h`, pinning the gap's error, which tells the name check apart: without the check it is the `__va_list_tag` error above (shown by the mutation). `make`, `make lint`, `tests/run/c_macros`, `named_varargs` and `macro_calls`, `tests/diagnostics/macro_calls`, `macro_arguments` and `named_varargs` and `tests/project/test_vscode.sh` pass, run as `tests/run.sh` runs them.
- **User decision 2026-12-16: the four plan choices are kept.** A va_list record spelled through `typeof`; the question function ends in `...` when the function holding the call does; a statement macro's call used as a value is an error typed `void`; `...args` has the target's va_list type. [.agents/ssot/macro-calls.md](.agents/ssot/macro-calls.md) and [.agents/ssot/named-variadic-parameters.md](.agents/ssot/named-variadic-parameters.md) now record them as decisions rather than plan choices.
- **Found on the way, not fixed** (outside the plan): `tests/run/c_macros`'s existing `Pair p = va_arg(args, Pair);`, with `Pair` a typedef of an anonymous Cove struct, warns that Cove cannot tell the call's type: libclang rejects the question's stand-in for `Pair` with "declaration of anonymous struct must be a definition". The warning is honest and predates this branch; the run test compares only standard output. User decision 2026-12-16: a plan of its own follows to fix it.

## Notes

[^why-incomplete]: Checked with the `posix-raw-hover-docs` build. Cove reads a C type as clang's canonical type: x86-64's `va_list` is `struct __va_list_tag[1]`, AArch64's `struct __va_list`, which `convert` names `__builtin_va_list`, and RISC-V 64's `void *`. clang puts `__builtin_va_list` in scope but not its own record, so `struct __va_list_tag` written in C declares a new, incomplete struct: libclang answers "array has incomplete element type 'struct __va_list_tag'" for `va_arg`, `va_copy` and `va_end`. Under `--cflag --target=aarch64-linux-gnu` and `riscv64-linux-gnu` those three are already typed, so the test's list of five untyped calls holds on x86-64 only and fails on CI's Arm job. `va_start` fails on all three targets, as the question's function takes no `...`.

[^own-named-record]: In clang 20, the only record clang declares itself under a name of its own that C code meets is `__va_list_tag`, the element of `__builtin_va_list`'s array on x86-64 (also on PowerPC and SystemZ, which Cove does not target). AArch64's `struct __va_list` is reached only through the typedef that names it, which `convert` passes to `tag_of` as its name, so it has no name of its own there. `typeof(**(__builtin_va_list *)0)` is that element: `*` gives the array, a second `*` its first element; it compiles under the strict flags of `tests/run.sh` in a typedef and a parameter. Two other designs were rejected. Setting the spelling where `convert` meets `__builtin_va_list`: libclang gives `vprintf`'s parameter as `struct __va_list_tag *`, the typedef lost, and a context read from the header cache runs no `convert`, so the spelling would depend on which use came first and on the cache; carrying it would need a new `MetTag` field and cache line, about 12 lines more. Naming the record by that spelling, as AArch64's is named: hover would show `typeof(**(__builtin_va_list *)0)[1]` for every `va_list`, and generic copies' names, made from the name, would hold `(`. The user's proposal of `va_list` as a complete type, read as a definition of the struct in the question, would make a struct other than clang's, which `__builtin_va_arg` rejects as no `va_list`.

[^variadic-question]: Always writing `...` would type `va_start` in a function without `...`, which C rejects ("'va_start' used in function with fixed args"), so the index would claim a type for an invalid call. `void f(...)` is valid C23, which libclang's `-std=c2x` parses; checked with clang 20 on all three targets.

[^statement-probes]: The value question alone cannot tell a statement from a macro whose expansion is an expression followed by `;`, as `#define TAIL(x) ((x) + 1);`: `__typeof__((((1) + 1);))` fails, and `TAIL(1);` is a valid statement, yet `int t = TAIL(1);` is valid C with a value. `(void)0, call;` is valid exactly when the expansion begins with an expression, so it is invalid for `do … while (0)`, a block or a declaration, and valid for `TAIL(1)`. Checked with clang 20 against glibc's `FD_ZERO` and `TAIL`. The test runs only after a value question failed, so a call C types pays nothing.

[^void-after-error]: An error usually leaves the silent unknown type, so that one mistake gives one diagnostic. Here the type is known: the call has no value, which C's `void` says, and the error concerns only where it stands. The label check reads that `void` for `FD_ZERO`, whose doc statement has no label for it.

[^args-typed]: Today `args`'s type is `va_list` as written, which name resolution leaves alone, so the checker sees the silent unknown: `va_arg(args, Node *).next` prints `.next` with no warning, and the C compiler rejects it. Asking libclang for `__builtin_va_list` gives the target's type without the module importing `stdarg.h`, which spec 7.6 does not require. Closing this gap is part of the user's request that `va_arg`'s value be its type argument.
