# Asserts

A profile key `asserts`, off in release (`NDEBUG`), removing the user's `assert`s too; a failed assert prints its Cove condition and function.

## Decisions

Asserts (user decisions, 2026-11-22): each profile's key `asserts`, true by default in debug and false in release, where it defines `NDEBUG` (`docs/build.md`); a key of its own, so that a profile's `cflags` do not bring the asserts back; it removes the user's own `assert`s too, side effects included.

Assert text (user decision, 2026-11-30): a failed `assert` shows its condition as written in Cove and the Cove function's name, not the generated C, before `trustworthy-test-results`, so that `expect_abort(text)` matches Cove text (spec 7.4).

## Plan choices

Plan choices, not the user's: the flag's place, before every package and user cflag, and a single file, which has no profiles, keeping its asserts.

Plan choices of `plans/implemented/cove-assert-text.md`, not the user's: the line `<file>:<line>: <function>: assertion failed: <condition>`, after `std::test`'s `check failed` line; the condition as C's `#` spells its tokens (`ExprDetails::macro_arg_text`); the file and line printed as literals of the `assert` call, as `std::test`'s checks are, rather than `__FILE__` and `__LINE__`; `(cond) || (cove_assert__(…), false)` inside C's `assert`, with a `_Noreturn` helper, so nothing is called while the condition holds, the C compiler knows it holds after the assert, and `NDEBUG` keeps its C meaning; only the `assert` of the system header in which `#include <assert.h>` defines it with the build's flags, as libclang tells (`CName::system`, and `CName::file` equal to `Program::c_assert_file`, kept in the header cache), so any other macro named `assert`, of one's own or of a system directory, even in a file named `assert.h`, keeps its meaning; the helper declared in `cove_types.h` and defined in a generated `cove-assert.c`, only when an assert prints, so `<stdio.h>` and `<stdlib.h>` reach no other translation unit; `__func__` written in Cove code as the function's declared name; gcc's `__FUNCTION__` and `__PRETTY_FUNCTION__` are errors (supported-c.md).

## Known gaps

- An assert in a C header's inline function or in a macro's expansion keeps C's text, as it is C (`gap:assert-in-header`).
- `__func__`, `__FUNCTION__` and `__PRETTY_FUNCTION__` in a macro's expansion give the function's C name, `std__list__List__at__int` in a copy (spec 7.4) (`gap:func-in-macro`): only a `#define` or declaration of the reserved identifier `__func__` could change what the expansion names, which the lowering's C23 meaning rules out.
