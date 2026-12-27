# Asserts

A profile key `asserts`, off in release (`NDEBUG`), removing the user's `assert`s too; a failed assert prints its Cove condition and function.

## Decisions

Asserts (user decisions, 2026-11-22): each profile's key `asserts`, true by default in debug and false in release, where it defines `NDEBUG` (`docs/build.md`); a key of its own, so that a profile's `cflags` do not bring the asserts back; it removes the user's own `assert`s too, side effects included.

Assert text (user decision, 2026-11-30): a failed `assert` shows its condition as written in Cove and the Cove function's name, not the generated C, before `trustworthy-test-results`, so that `expect_abort(text)` matches Cove text (spec 7.4).

Checks of memory in std (user decision, 2026-12-27): `BitSet`'s integers and sizes, the empty slice of `heap::push_last` and `pop_to_last` and their `_with` forms, and the scratch of `sort_stable_scratch` are checked in release builds too. Until then only a debug `assert` checked them. The index checks of the slices and containers came before ([Arrays as slices](array-slices.md)).

Lengths given to a text (user decision, 2026-12-27): `Builder::commit` and `String::set_len` check their length in every build. Until then a debug `assert` checked `commit`, and nothing checked `set_len`.

Output buffers of a fixed least size (user decision, 2026-12-27): std::fmt's `format_` functions, `Address::format`, `DateTime::format` and `utf8::encode` check their buffer's length in every build ([Arrays as slices](array-slices.md)). Until then nothing checked it.

## Plan choices

Plan choices of `std-release-checks`, not the user's: each of these checks prints the caller's line through a twin (spec 7.4) and aborts, by one failure function per kind of message, `bitset::_integer_failed`, `bitset::_sizes_failed` and `slice::_short_failed`; the rule of `docs/conventions/functions-and-errors.md`, that a wrong argument which would read or write outside memory is checked in every build, and an `assert` is for the rest. What a release build still leaves unchecked, among others, each with its reason in the function's doc comment:

- a `Pool`'s handles: every step along a chain of handles would pay the compare, and a stale handle would pass it;
- an `Arena`'s `Ref`s: following one stays one load, and making one a subtract, a shift and an add;
- an `Arena`'s marks: a mark past the end is found at the next allocation in debug builds, and every allocation would pay the compare;
- the allocation given to `Arena::grow_top`: only debug builds record the latest one, which keeps a release build's `Arena` at three words;
- `arena::Builder::push`, that nothing else was allocated since `start`: every element would pay the compare.

Plan choices of `string-length-checks`, not the user's: `commit` compares with the room after the text, not with what `spare` was asked for, which the builder does not keep; one failure function, `string::_room_failed`, serves both; and std::fmt's number appends add to the length without `commit`, safe by their own test that the room holds `BUFFER_SIZE` bytes, since with the check clang does not inline `append_int`.

Plan choice of `output-buffer-slices`, not the user's: std::fmt's appends into a builder's room call the unchecked `_write_int` and its likes, safe by the same test of the room.

Plan choices, not the user's: the flag's place, before every package and user cflag, and a single file, which has no profiles, keeping its asserts.

Plan choices of `plans/implemented/cove-assert-text.md`, not the user's: the line `<file>:<line>: <function>: assertion failed: <condition>`, after `std::test`'s `check failed` line; the condition as C's `#` spells its tokens (`ExprDetails::macro_arg_text`); the file and line printed as literals of the `assert` call, as `std::test`'s checks are, rather than `__FILE__` and `__LINE__`; `(cond) || (cove_assert__(…), false)` inside C's `assert`, with a `_Noreturn` helper, so nothing is called while the condition holds, the C compiler knows it holds after the assert, and `NDEBUG` keeps its C meaning; only the `assert` of the system header in which `#include <assert.h>` defines it with the build's flags, as libclang tells (`CName::system`, and `CName::file` equal to `Program::c_assert_file`, kept in the header cache), so any other macro named `assert`, of one's own or of a system directory, even in a file named `assert.h`, keeps its meaning; the helper declared in `cove_types.h` and defined in a generated `cove-assert.c`, only when an assert prints, so `<stdio.h>` and `<stdlib.h>` reach no other translation unit; `__func__` written in Cove code as the function's declared name; gcc's `__FUNCTION__` and `__PRETTY_FUNCTION__` are errors (supported-c.md).

## Known gaps

- An assert in a C header's inline function or in a macro's expansion keeps C's text, as it is C (`gap:assert-in-header`).
- `__func__`, `__FUNCTION__` and `__PRETTY_FUNCTION__` in a macro's expansion give the function's C name, `std__list__List__at__int` in a copy (spec 7.4) (`gap:func-in-macro`): only a `#define` or declaration of the reserved identifier `__func__` could change what the expansion names, which the lowering's C23 meaning rules out.
