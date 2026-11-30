---
depends-on: [agent-queries]
---

# Cove Assert Text — Implementation Plan

## Overview

A failed `assert` in Cove code prints the generated C today. For `assert(i < self._len)` in `Vec`'s method `at`, glibc prints `app: …/std/vec.cove:83: std__vec__Vec__at__int: Assertion 'i < self->_len' failed.`: the right file and line, thanks to `#line`, but C's spelling of the condition and the mangled C name of a generic copy. After this plan the same failure prints `…/std/vec.cove:83: at: assertion failed: i < self._len`: the place, the function as Cove declares it, and the condition as written in Cove. The predefined identifier `__func__` (and gcc's `__FUNCTION__` and `__PRETTY_FUNCTION__`) in Cove code gives the same Cove name, `"at"`, in place of the C name.

Both run on one mechanism. The type checker records the enclosing function on the expression (`Expr::in_function`). The printer then writes Cove's text where C would write the generated C's. For an assert, it wraps the condition in a helper, `cove_assert__`, that the shared types header `cove_types.h` defines whenever a program has an assert. The helper prints the Cove line and aborts. C's own `assert` stays around it, so `NDEBUG` keeps C's exact meaning. The change touches `check_expr` ([src/sema/check_expr.cpp:65](../src/sema/check_expr.cpp#L65)), `call_text` and `expr_text` ([src/backend/c_printer.cpp:354](../src/backend/c_printer.cpp#L354), [:866](../src/backend/c_printer.cpp#L866)), `emit_types_header` ([src/backend/emit_c.cpp:494](../src/backend/emit_c.cpp#L494)), `Expr` ([src/parse/ast.h](../src/parse/ast.h)) and `Instances` ([src/backend/instances.h:37](../src/backend/instances.h#L37)). Spec 3.6 and 7.4, `docs/std/libc.md`, `docs/build.md`, `docs/rationale.md`, `ARCHITECTURE.md` items 4 and 5 and `.agents/ssot/asserts.md` change with it. Plan [trustworthy-test-results](trustworthy-test-results.md) builds on it: `expect_abort`'s text matches this line.

**Size budget (hard).** `src/`: at most **60 code lines** of net growth (no blank lines or comments), about 95 in all with the doc comments and blank lines the conventions add. Tests and documents are not counted. The estimate is 46.[^budget]

---

## Decisions Made by the User

1. A failed `assert` shows its condition as written in Cove and the Cove function name, not the generated C (2026-11-30). This comes first, before `trustworthy-test-results`, so that `expect_abort(text)` matches Cove text.
2. The accuracy series and its approach (2026-11-30): give the developer accurate information; where information is missing at a decision, design how it gets there; prefer simple, holistic code. One mechanism is preferred for every place where generated C names reach what the program prints.

Every other choice below is this plan's and may be changed.

---

## Architecture Decisions

### The checker records the function; the printer writes Cove's text

`Checker::check_expr` sets `expr->in_function = _function` in two cases:

- a call of C's `assert`: a callee `Name` with no Cove symbol, bound to a C macro (`name.c_decl->is_macro`), whose last segment is `assert`;
- a `Name` spelled `__func__`, `__FUNCTION__` or `__PRETTY_FUNCTION__` with no symbol, local or C declaration.

The printer, which has no notion of the function it is printing, reads that field. This follows the precedent of the language items the backend already recognizes at print time and gives Cove text: `check_site_text` wraps `std::test`'s checks with the call's file, line and source line ([src/backend/c_printer.cpp:329](../src/backend/c_printer.cpp#L329), spec 7.8), and a string literal becomes a `Str` by `Expr::str_literal`, which the checker sets (spec 7.7).[^why-checker]

### An assert's condition goes through a helper inside C's `assert`

A call `assert(<cond>)` prints as:

```c
assert(cove_assert__(<cond in C>, "<cond as written in Cove>", __FILE__, __LINE__, "<function>"))
```

When the condition is false, `cove_assert__` prints `<file>:<line>: <function>: assertion failed: <cond>` to stderr and calls `abort`. When it is true, it returns true, so C's `assert` never fails by itself. Under `NDEBUG` C's `assert` discards its argument unevaluated, so the condition's side effects go as they do in C today, wherever `NDEBUG` is set.[^inside-assert]

| Cove | Printed | Printed on failure |
|---|---|---|
| `assert(i < self._len);` in `Vec<T>::at` | `assert(cove_assert__(i < self->_len, "i < self._len", __FILE__, __LINE__, "at"));` | `…/std/vec.cove:83: at: assertion failed: i < self._len` |
| `assert(score >= 0);` in `tens` | `assert(cove_assert__(score >= 0, "score >= 0", __FILE__, __LINE__, "tens"));` | `source/score.cove:12: tens: assertion failed: score >= 0` |
| `assert(a ==`, next line `       b);` | `… "a == b" …` | `…: assertion failed: a == b` |

The condition's text is the source between the call's `(` and its matching `)`, each run of blanks and newlines made one space and the ends trimmed. The line format follows `std::test`'s `<file>:<line>: check failed: <text>`.

### `__func__` is the Cove function's name

`__func__`, `__FUNCTION__` and `__PRETTY_FUNCTION__` in a Cove function print as the string literal of the function's name as declared (`Symbol::name`): `"at"` in `impl Box { int at(int i) … }`, `"id"` in every copy of `T id<T>(T x)`, `"main"` in `main`. C23 6.4.2.2 defines `__func__` as the name of the enclosing function, and the Cove function's name is the declared one, not its mangled C symbol. The assert helper gets the same name, so the two always agree.

### `cove_types.h` defines the helper when the program has an assert

The printer sets `Instances::printed_assert` when it prints an assert. `emit_types_header` then writes `#include <stdio.h>`, `#include <stdlib.h>` and the `static inline` helper after the program's C headers. This follows the mock hooks that the types header declares only when printing used one ([src/backend/emit_c.cpp:534](../src/backend/emit_c.cpp#L534)), and the `#include <stdarg.h>` that the printer adds only where a lowering needs it ([src/backend/emit_c.cpp:605](../src/backend/emit_c.cpp#L605)). The helper is generated C in the program's own header, so Cove keeps having no runtime library. A test's mock never reaches the helper, since mocks replace names in Cove code only (spec 7.9).

```c
static inline bool cove_assert__(bool ok, const char *text, const char *file, int line, const char *function) {
    if (!ok) {
        fprintf(stderr, "%s:%d: %s: assertion failed: %s\n", file, line, function, text);
        abort();
    }

    return true;
}
```

---

## Public API

`src/parse/ast.h`, in `Expr`:

```cpp
/**
 * Type checking: for a call of C's `assert` or a use of `__func__`, `__FUNCTION__` or `__PRETTY_FUNCTION__`, the
 * function the code is in, whose Cove name the printer writes (spec 7.4); else null.
 */
const Decl *in_function = nullptr;
```

`src/backend/instances.h`, in `Instances`:

```cpp
/** Set when an assert prints, so that the types header defines cove_assert__ (spec 7.4). */
bool printed_assert = false;
```

---

## Ordered Implementation Steps

Work in a worktree on `feature/cove-assert-text`, from the tip of `feature/agent-queries`. Build with `make` after each compiler step. Bracketed numbers are each step's estimated share of the budget, in code lines.

1. **`src/parse/ast.h`** [1]: `Expr::in_function`, after `str_literal`.

2. **`src/sema/check_expr.cpp`** [10]: in `check_expr`, after the type is computed (line 76), `if (_function != nullptr && names_cove_function(*expr)) { expr->in_function = _function; }`. Add `names_cove_function(const Expr &)` in the file's anonymous namespace. It is true for a `Call` whose callee is a `Name` with `name.sym == nullptr`, `name.c_decl != nullptr`, `name.c_decl->is_macro` and last segment `assert`. It is also true for a `Name` with no `sym`, no `local` and no `c_decl` whose one segment is in a `FUNCTION_NAMES` array (`__func__`, `__FUNCTION__`, `__PRETTY_FUNCTION__`). Check: `grep -n in_function src/sema/check_expr.cpp` shows the one assignment.

3. **`src/backend/instances.h`** [1]: `Instances::printed_assert`.

4. **`src/backend/c_printer.cpp`** [22]: add `#include "lex/lexer.h"`.
    - `argument_source(const Expr &call)`: lex from `call.lhs`'s place (`Lexer lexer(*loc.file, loc.offset)`, as `last_operand` in [src/sema/extract.cpp:160](../src/sema/extract.cpp#L160) does). Skip to the first `(`. Take the bytes from the next token's offset to the offset of the `)` that brings the depth back to 0, collapse each run of `' '`, `'\t'` and `'\n'` to one space, and trim.
    - In `call_text` (line 354), when `expr->in_function != nullptr`, print the one argument as `"cove_assert__(" + expr_text(arg) + ", " + c_string(argument_source(*expr)) + ", __FILE__, __LINE__, " + c_string(expr->in_function->sym->name) + ")"` and set `active_instances().printed_assert`.
    - In `expr_text`'s `Name` case (line 870), when `expr->in_function != nullptr`, return `mark + c_string(expr->in_function->sym->name)`.
    - Update the doc comments of `call_text` and `expr_text`.

5. **`src/backend/emit_c.cpp`** [12]: a constant `ASSERT_HELPER` holding the two includes and the helper of Architecture Decisions, with a doc comment citing spec 7.4. In `emit_types_header` (line 494), write it after the hoisted includes (lines 505-507) when `instances.printed_assert`. Check: `cove emit` of a file with an assert shows `cove_assert__` in `c/cove_types.h`; one without an assert does not.

6. **Tests.**
    - `tests/project/test_asserts.sh`: `fails "Assertion"` (lines 36, 43, 53) becomes `fails "at: assertion failed: i < self._len"`. Add a case with an assert of the user's own over two lines in a method, `fails "source/main.cove:<line>: at: assertion failed: x == 2"`.
    - `tests/project/test_std_vec.sh:34`: `fails "assertion failed: i < self._len"`.
    - New `tests/run/function_names/main.cove` and `expected.txt`: `__func__` printed from a free function `f`, a method `at`, a copy `id<int>` and `main`, giving `f`, `at`, `id`, `main`. Its C compiles under the strict flags. `tests/run/std_libc`'s `main` line stays.

7. **Documents**, as Documentation Impact lists, with `ARCHITECTURE.md` items 4 and 5 and `.agents/ssot/asserts.md`.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/parse/ast.h` |
| Modify | `src/sema/check_expr.cpp` |
| Modify | `src/backend/instances.h` |
| Modify | `src/backend/c_printer.cpp` |
| Modify | `src/backend/emit_c.cpp` |
| Modify | `tests/project/test_asserts.sh` |
| Modify | `tests/project/test_std_vec.sh` |
| Create | `tests/run/function_names/main.cove` |
| Create | `tests/run/function_names/expected.txt` |
| Modify | `docs/spec.md` |
| Modify | `docs/std/libc.md` |
| Modify | `docs/build.md` |
| Modify | `docs/rationale.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/asserts.md` |

---

## Expected Behaviour

- `Vec<int> v = {}; (void)v.at(0);` after `reserve(8)`, debug: stderr holds `…/std/vec.cove:83: at: assertion failed: i < self._len` and the process ends by `SIGABRT`. With `--cflag -DNDEBUG` it runs on (`test_std_vec.sh`).
- `assert(x ==\n        2);` in method `check` of `impl Box`, with `x` 1: `source/main.cove:<line of assert>: check: assertion failed: x == 2`.
- `assert(f() == 1)` under `NDEBUG`: `f` is not called, as in C (a `tests/run` program that counts calls of `f` would show 0; manual check: `cove run --cflag -DNDEBUG`).
- A program without an assert: `c/cove_types.h` holds no `cove_assert__` and no added `#include <stdio.h>`.
- `__func__` in `f`, in method `at`, in `id<int>` and in `main` prints `f`, `at`, `id`, `main` (`tests/run/function_names`).
- `assert` from `std::libc` reached as `libc::assert(x)`: the same line, since the last segment decides.
- A Cove function named `assert` (a Cove symbol, not the C macro): printed as an ordinary call.

---

## Verification

- `make`; `make test` only through the memory-guarded wrapper (`guarded-test.sh` from `/home/jika/.claude/projects/-home-jika-cpp-covelang/memory/guarded-test-runs.md`, `run_in_background`, one heavy run at a time). It covers `test_asserts.sh`, `test_std_vec.sh`, `tests/run/function_names`, `tests/std` in its three modes, and every generated C under the strict flags.
- Budget: `git diff feature/agent-queries -- src/ | grep '^+' | grep -v '^+++' | grep -vE '^\+\s*(//|/\*|\*|$)' | wc -l` minus the same count for `^-` lines is at most 60.
- `grep -rn '"Assertion"' tests/` prints nothing.

---

## Documentation Impact

- `docs/spec.md` 7.4: a bullet after the `defer` one: a call of C's `assert` prints its condition inside `cove_assert__`, with the condition as written in Cove and the function's name, inside C's `assert`, so `NDEBUG` keeps its C meaning; a failure prints `<file>:<line>: <function>: assertion failed: <condition>` and aborts; `cove_types.h` defines the helper when the program has an assert. Give the first row of the table above as its example.
- `docs/spec.md` 3.6 (line 298): "predefined identifiers such as `__func__`" becomes "predefined identifiers such as `__LINE__`", followed by a sentence: `__func__`, `__FUNCTION__` and `__PRETTY_FUNCTION__` in a Cove function give its name as declared (7.4).
- `docs/std/libc.md`, the `assert` bullet (line 13): what a failed assert prints, with the `Vec` example.
- `docs/build.md`, the `asserts` paragraph: one sentence with the line a failed assert prints.
- `docs/rationale.md`: a section `## Asserts` before `## Tests`: what, the Cove call beside its generated C (the table's first row), why (the developer reads Cove, and `expect_abort` matches the line), cost (none when the condition holds beyond C's own assert; one helper in the types header), not chosen (see the footnotes).
- `ARCHITECTURE.md` item 4: `in_function`, set by `check_expr`. Item 5: the assert lowering and `__func__` in `call_text` and `expr_text`, and `ASSERT_HELPER` in `emit_types_header`.
- `.agents/ssot/asserts.md`: the user's decision (2026-11-30). Plan choices: the line format, the helper inside C's `assert`, the helper in `cove_types.h` only with an assert, and `__func__` as the declared name. Known gaps: an assert in a C header's inline function or in a macro's expansion keeps C's text, as it is C.
- No tour, `from-c.md` or README change.

---

## Potential Challenges

- **`-Wunused-function`**: an unused `static inline` function in a header draws no warning from gcc or clang, so a module that includes `cove_types.h` without calling the helper still compiles under the strict flags; `tests/run` checks it.
- **`bool` before C23**: the helper uses `bool`, which `PRELUDE` provides on older compilers through `<stdbool.h>`; it is written after `PRELUDE`.
- **The condition's C type**: any scalar converts to the helper's `bool`, as C's `assert` accepts any scalar; `-Wconversion` does not flag a conversion to `bool`.
- **A condition from a macro argument or a header**: only Cove code's calls are rewritten; `assert` inside a C macro's expansion stays C's.

---

## Critical Files

- `src/backend/c_printer.cpp:323-390`, `:866-875`: `check_site_text`, `call_text` and `expr_text`; the precedent for Cove text at a call.
- `src/backend/emit_c.cpp:36-80`, `:494-545`: `PRELUDE` and `emit_types_header`, with the mock hooks' conditional lines.
- `src/sema/check_expr.cpp:64-83`: `check_expr` and its call hooks.
- `src/sema/extract.cpp:156-180`: `last_operand`, lexing from an offset.
- `src/sema/c_headers.h:18-35`: `CName::is_macro`.
- `tests/project/test_asserts.sh`.

---

## Non-Goals

- Function names in sanitizer reports, debuggers and stack traces: they come from the C compiler's symbols and debug information, which hold C names. `#line` maps places, not names.
- `static_assert`'s failure: a compile-time diagnostic of the C compiler, outside a program's run.
- Asserts in C headers and in macro expansions: C code, printed by C's `assert`.
- The output of `std::test`: it already prints Cove text (the source line of each check) and test names as `module::name`.

---

## Notes

[^budget]: Estimated shares: `ast.h` 1; `check_expr.cpp` 10 (`names_cove_function` 7, `FUNCTION_NAMES` 1, the assignment 2); `instances.h` 1; `c_printer.cpp` 22 (`argument_source` 14, `call_text` 5, `expr_text` 2, the include 1); `emit_c.cpp` 12 (the helper's 9 lines and the includes in the constant, its write 2); about 46. Precedent: `check_site_text` with its `c_string` is about 20 lines.

[^why-checker]: The printer prints a function's body in several places: its definition, an `inline` copy in the header, and each module's copies of a generic. A "current function" kept by the printer would need setting at each. The checker visits each body once, with `_function` already set, and generic bodies are checked once (spec 8.4), so one field set there serves every copy.

[^inside-assert]: Printing `((cond) ? (void)0 : failure(...))` without C's `assert` would need Cove to know whether `NDEBUG` is set at that place, which only the C preprocessor knows (`-DNDEBUG`, `asserts`, a header). Calling glibc's `__assert_fail` with Cove's text would keep glibc's format with no helper, but it is a libc internal: musl declares it differently and macOS has `__assert_rtn`. Passing the Cove text as a string inside the condition, `assert(("i < self._len", cond))`, keeps C's text in the message beside it. Making the `assert` macro a Cove keyword was not chosen: `assert.h` stays the user's header, and `std::libc::assert` stays a plain import.
