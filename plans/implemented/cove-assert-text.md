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

## Implementation Notes

1. **The helper is defined in a generated file of its own, `cove-assert.c`, and only declared in `cove_types.h`** (deviation, my choice pending the user's review). Drift: the plan's `emit_types_header` wrote the program's C headers into `cove_types.h`, so the helper's `<stdio.h>` and `<stdlib.h>` came after them. Since module-c-visibility, `cove_types.h` is `emit_prelude_header`'s prelude, which every generated file reaches before any C header; `<stdio.h>` there would come before every header of the program, so a header that defines `_GNU_SOURCE` or `_POSIX_C_SOURCE` before its own includes would silently lose it, and a `static inline` definition after the C headers would meet their macros (`#define line …`). The precedent is the mocks' hooks: declared in `cove_types.h` when printing used one, defined in the generated `cove-test-main.c`, whose name holds a `-` so that no module's file has it. `ASSERT_PROTOTYPE` goes into `cove_types.h` and `ASSERT_FILE`, with `ASSERT_DEFINITION`, into the output and `c_files` when `Instances::printed_assert`; `remove_stale_files` removes it when no assert prints any more.
2. **`(cond) || (cove_assert__(text, file, line, function), false)` inside C's `assert`** (deviation): the plan passed the condition into the helper, which returned it. With the helper out of line, that form would call it at every check that holds, without LTO; after `||` it is called only on failure, as glibc's `__assert_fail` is. The helper is `_Noreturn void` (audit round 1), as the printer writes a noreturn function, so the C compiler still knows after the assert that the condition holds, as it does after glibc's noreturn `__assert_fail`.
3. **The file and line are literals of the call, not `__FILE__` and `__LINE__`** (deviation), as `check_site_text` prints them for `std::test`'s checks, which `trustworthy-test-results`' `expect_abort` sits beside: `#line` marks inside a condition over several lines (spec 7.4's `#line` rule pads with newlines) would make `__LINE__` the later line.
4. **The condition's text is `Expr::macro_arg_text`** (deviation): the plan's `argument_source` lexed the call again; unseen-c-types and checked-macro-calls already give every argument of a function-like macro call its tokens as C's `#` spells them (`tokens_text`), which is what C's own `assert` would print, so no lexing was added. A comment in the condition is dropped and one space stays where the source has whitespace, as with `#`.
5. **NDEBUG needs no case of its own**: under `NDEBUG` the probes give `assert`'s argument the role Other (dropped, unseen-c-types Note 5), so it is an `ExprKind::MacroTokens`; `names_cove_function` requires an argument that is not, so the call prints as written, with no helper. tests/project/test_asserts.sh checks that `--cflag -DNDEBUG` leaves the call's `counted()` uncalled and writes no `cove-assert.c`.
6. **Only the `assert` that a system header defines** (beyond the plan, my choice pending the user's review): the plan took any C macro named `assert`. A header's or the module's own `#define assert(e) …` that logs and goes on would then abort on a false condition. `CName::system`, read from libclang (`clang_Location_isInSystemHeader`) when the headers are read and kept in the header cache, tells the C implementation's macros from a project's (audit round 1 replaced a test of the file's name, `assert.h`, which took a project's own `assert.h` for C's). test_asserts.sh pins a `source/assert.h` whose `assert` prints and goes on.
7. **The function's name comes from `Decl::name`** rather than `Symbol::name`: the same declared name, without a symbol to look through.
8. **Tests** (beyond the plan's list): test_asserts.sh also covers a failing `libc::assert`, the NDEBUG count with no helper and no `cove_assert__` in the C, the helper's files present and absent, a Cove function named `assert`, and a project's own `assert.h`. The tests were written before the code, but this worktree had no build yet, so their first run came after it; that they failed at the start point follows from glibc's message (`Assertion … failed`) and from `__FUNCTION__`, which gcc rejects under `-pedantic-errors` when it reaches C, and C's mangled `__func__` of `id<int>`.
9. **Size**: `src/` grows by 48 code lines net (55 added, 7 removed, by `## Verification`'s formula against bb6f745, after the audit's fixes) against the budget of 60, and 98 in all against about 95.
10. **Audit round 1 fixes**, each with the rule it changes and who reads it:
    - C's `assert` is the macro named `assert` that a system header defines (`CName::system`, item 6). Invariant: Cove rewrites only the C implementation's `assert`; any other macro of that name keeps its expansion's meaning. Readers: `names_cove_function`; the header cache's entry line, which gains one field (its key holds the cove executable, so an older cache is not read). Spec 7.4 now says so, and the known gap on an `assert.h` of one's own is gone.
    - `__func__` and gcc's names are rewritten only where Cove code writes them; in a macro's expansion they are C and give the C name. Spec 2.4, 3.6 and 7.4 now say "written in Cove code", and asserts.md records the gap, with the `#define __func__` alternative as a question for the user. No code change.
    - The helper is `_Noreturn void`, after `||` as `(cove_assert__(…), false)` (item 2). Invariant: after an assert the C compiler knows its condition holds, as after C's own. Readers: `ASSERT_PROTOTYPE`, `ASSERT_DEFINITION`, `assert_condition_text`, spec 7.4, the rationale.
    - Tests that could not fail (item 8): `libc::assert` now fails in a run of its own, the NDEBUG run checks that no `cove_assert__` and no `cove-assert.c` remain, and a Cove `assert` function prints as an ordinary call.
    - The docs' `score.cove` example puts the assert on line 5, as the block's `// score.cove` line counts.
    - `emit_prelude_header`'s parameter is `printed_assert`, not `asserts`, which named the profile key.
11. **Audit round 2 fix**: named-variadic-parameters.md's gap said `__func__` in such a function names the variant; one written in the body now gives the Cove name, and only one in a macro's expansion names the variant. Invariant: the ssot describes `__func__` as this branch prints it. Reader: the area file only.
12. **After the audit's cap** (round 3, the final round, was the last; these changes are unreviewed, my choice pending the user's review, each a small exact documentation fix): round 3's one BLOCKING finding (fix round 1), ARCHITECTURE.md item 6 did not name `CName::system`; it now does, and its list of the cache line's fields, stale at the base (`uses`, no `params`, `variadic` or roles), now gives them in the order `write_entries` writes them. Of its advisories, two were stale or misleading text this branch made: c-headers.md now says `cove_types.h` also holds `cove_assert__`'s prototype, and build.md's example line is std's `Vec` assert, which matches every document, rather than a `score.cove` line 5 that the docs' other `score` project (docs/std/test.md) has on line 12. The other advisories are not taken.
13. **Post-cap review fixes (2026-12-01)**, after rebasing onto checked-macro-calls' fix-ups:
    - Rebase: the header cache's entry line keeps checked-macro-calls' `uses` after this branch's `system` and the roles, in `read_entries`, `write_entries` and ARCHITECTURE.md item 6. No code here handled an `#include` in a body, so none became dead.
    - Finding 1: test_c_header_cache.sh's round-trip program imports `assert.h` and asserts, so a cached run that lost `CName::system` or `Program::c_assert_file` writes other C than the run that read the headers.
    - Finding 2: only `<assert.h>`'s `assert` prints Cove's text, not any system header's. `Program::c_assert_file` is the file that defines `assert` in a parse of `#include <assert.h>` alone with the build's flags (`HeaderReader::assert_file`, run at the first system macro `assert`, its files listed in the cache and the file kept as an `assert_file` line); `names_cove_function` requires `CName::system` and that `CName::file`. The file of the last definition is taken, the macro in effect after the include, as `record` keeps a name's last definition, so a wrapper `assert.h` that `#include_next`s the C library's finds the library's file. test_asserts.sh's `sys/vendor/assert.h`, of a `-isystem` directory, keeps its meaning, and test_c_header_cache.sh checks that an edit of a file only that parse reads, `sys/assert.h`, reads the headers again. Spec 7.4's two wordings now agree, and asserts.md and the rationale say so.
    - ARCHITECTURE.md item 6 described the cache line's `uses` as a 0 or 1 per parameter (from checked-macro-calls); it is the replacement list's identifiers, comma-separated.
    - Size (overrun, my choice pending the user's review): the fix-ups add 42 code lines net to `src/` (50 added, 8 removed), so the branch grows `src/` by 90 net (101 added, 11 removed, by `## Verification`'s formula against checked-macro-calls' tip 780515f) against the hard budget of 60. The extra lines are `assert_file` and its cache line, the exact answer finding 2 asks for, and `note_contents`, shared with `parse`.
