# ThreadSanitizer under `cove run`, and four messages — Implementation Plan

## Overview

`cove run --cflag -fsanitize=thread file.cove` runs the program, and four mistakes that a beginner makes get an error that says what to write. The user asked for the five fixes (2026-12-29); wording and design are this plan's. No program becomes valid or invalid. Budget: `src/` grows by at most 75 lines of code, 105 with comments and blank lines.

---

## Architecture Decisions

### A sanitized program keeps the descriptor it is run by

`exec_program` runs the program by descriptor, so that a cached program is the one just built whatever another run or the pruning does to its file, and so that a temporary directory is gone before the program starts. The descriptor is closed at the exec, so a program inherits none.

A sanitizer's runtime may start the program again, as ThreadSanitizer does where the addresses are too random for it. It does so by the path the kernel gave the program, `/dev/fd/<n>`, which is closed by then. So where a flag of the build starts with `-fsanitize=`, the descriptor stays open. The second start then reads the very file of the first.[^path]

### A `constexpr` initializer is judged where each value meets its type

`check_initializer` sees every value of an initializer with the type it initializes, at any depth of brace lists. In a `constexpr` object's initializer, it reports the first value that is the address of an object, a function or a string, also as a `Str` or a slice. The advice replaces the word `constexpr` by what gives an object of the same reach: `const`, with `static` at file scope, where a `constexpr` object is static.

### An unknown type without a reason has had its error

The checker already gives such a type to whatever follows an error. A destructuring declaration's own error comes only where the type is known or has a reason.

### A missing `&` is judged by trying the call with it

`check_conversion` already notes `&n` for a variable `n`. That becomes one function for any object with a name, and serves structs too. Inference, where no argument decides a type parameter, tries the call with the `&`s the parameters want: it shows them only where the parameters are then decided, satisfy their bounds and the arguments convert.

### `T a, e = f();` waits for the type of its call

The parser rejects the `,` before any type is known. Where every name after the `,` is declared and the value is a call, it keeps the statement instead, and the checker reports it at the `,`: with what to write for a call of several values, else as before.

---

## Ordered Implementation Steps

1. `tests/project/test_scripts.sh`, then `exec_program` and `exec_script`.
2. `tests/diagnostics/destructured_call_errors`, then `check_destructuring_declaration` and the emitter.
3. `tests/diagnostics/constexpr_addresses`, then `check_group` and `check_initializer`.
4. `tests/diagnostics/missing_address_of`, then `check_conversion` and `settle_type_args`.
5. `tests/diagnostics/destructured_after_declaring`, then the parser and `check_destructuring_declaration`.
6. The spec, `docs/build/`, the architecture pages and the area files of `.agents/ssot/`.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/main.cpp`, `src/backend/cc.h`, `src/backend/cc.cpp`, `src/backend/c_statements.cpp` |
| Modify | `src/sema/check_internal.h`, `src/sema/check.cpp`, `src/sema/check_results.cpp`, `src/sema/check_expr.cpp`, `src/sema/check_infer.cpp` |
| Modify | `src/parse/parse_decl.cpp`, `src/parse/parse_stmt.cpp`, `src/parse/parser_internal.h`, `src/parse/ast.h` |
| Create | the four directories of `tests/diagnostics/` above |
| Modify | `tests/project/test_scripts.sh`, `docs/spec/`, `docs/build/`, `architecture/`, `.agents/ssot/` |

---

## Expected Behaviour

| Input | Result |
|---|---|
| `cove run --cflag -fsanitize=thread`, cached and from a temporary directory | the program's output, exit status and `argv[0]`; no directory left |
| `cove run` without a sanitizer | the program inherits no descriptor, as before |
| `constexpr Str S = "a";`, `constexpr const char *P = "a";`, a member or an element of either | Cove's error, with what to write |
| `constexpr char T[] = "a";`, null pointers, a compound literal, a `bool` from an address | no error, as in C |
| `int a, Error e = nope(5);`, and a call with any other error | that error alone |
| `int a, Error e = low.n;` | the destructuring's error, as before |
| `f(low)` and `g<T>(T *p)` called `g(low)` | `&low` shown |
| `g(mk())`, `g(bits.n)`, a `const` object for a `T *` that is written to, a type without the bound's trait | no `&` |
| `int b, e = f();` with `e` declared and `f` returning two values | the error with `int b;` and `b, e = f();` |
| the same with `f` returning one value, or `e` not declared | the error as before |

---

## Verification

`make test ONLY='run/* errors/* diagnostics/* gaps/* project/* docs/spec*'` on release; errors, diagnostics and the scripts' project tests sanitized; `make lint`.

---

## Non-Goals

- `int b, e = f();` as a destructuring with a declared name.
- An error of Cove's for other `constexpr` initializers that C takes for no constant.

---

## Notes

[^path]: Starting a cached program by its path would also let ThreadSanitizer start it again, but another run may replace or remove the file between the two starts, and a temporary directory would have to outlive the program, which `cove`, replaced by it, cannot remove. Keeping the descriptor open for every program would pass it to programs that have no use for it, and to their children.

---

## Implementation Notes

- **`int b, e = f();` is reported by the parser**, not by the checker once it knows `f`. Keeping the statement took more code than the budget allowed, so the message shows `b, e = f();` with an "if", and only in a function, after a plain declaration, where `e` is a name that is no type and the value starts with a call.
- **Its test** is part of `tests/project/test_check.sh`, as `cove emit` stops at the first parse error while `cove check` goes on.
- **`return nope(3);` and `_, e = gen(3);`** had false second errors too, from the same cause, and are fixed with the destructuring.
- **The address note moved** from `check_conversion` to `convert_value`, where it holds for every object that has an address, not only for a variable of no struct type.
- **`member_target` counts `Expr::auto_derefs` anew.** The trial call checks a copied callee a second time, and the doubled count crashed cove.
- **A header's macro for a string in a `constexpr` object** stays the C compiler's error: asking what it expands to took more code than the budget allowed. It is a gap entry, with `?:` between addresses.
- **The review** found the advice for `int b, e = f();` given at file scope and in structs, where it cannot stand, and for `q[f(1)]`, cut short. Both are fixed and tested. It found no valid program refused.
- **Size:** `src/` grew by 75 lines of code, 105 with comments and blank lines.
