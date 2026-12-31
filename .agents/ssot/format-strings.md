# Format strings

Cove checks the arguments of a call against its `printf` or `scanf` format, by clang's own judgment; each mismatch and each unused argument is an error; a format in a variable stays allowed.

## Decisions

Checked formats (user decisions, 2026-12-31, on [research/compile-time-format.md](../../research/compile-time-format.md)):

- `printf`'s syntax stays, with no `{}` placeholders.
- A mismatch is an error, not a warning.
- An argument that no conversion uses is an error too, although C allows and ignores it.
- A format in a variable stays allowed, and its other arguments are not judged. A struct, union, vector or matrix passed under one is an error, since no conversion takes one.
- In a later phase `%s` takes a `Str`, also in `io::printf`, which there stops at a zero byte as `%.*s` does. Until then a `Str` under `%s` is an error whose message says what to write.

## Plan choices

Plan choices of `plans/implemented/printf-format-check.md` (2026-12-31), not the user's and open to change: clang judges the format and Cove words the finding, so Cove has no table of conversions; one question for all calls of a module, after every body is checked, so a module's format errors come after its others; `scanf` formats are checked too, as they cost nothing more; a call whose arguments' types depend on a type parameter is judged in each copy; `%d` for an `unsigned` and other warnings that clang leaves off by default stay silent.

## Known gaps

The C compiler still judges each of these, except the last, when it builds the program:

- A format in a `const char` or `constexpr` array, or in an object-like macro of a header, is one Cove does not know, although clang reads it, so its arguments are not judged (`gap:format-in-a-constant`).
- A call by a function-like macro of a header that calls `printf` is not checked (`gap:format-through-a-macro`).
- A bit-field of a type wider than `int` gets a warning that Cove cannot tell its type, since `Expr` does not have its width; in a call that each copy of a generic judges, such an argument leaves the call to the C compiler without a warning.
- A call that leaves the format, or an argument it describes, to a default is not checked (`gap:format-with-a-default`), and neither is one of a C function that takes a struct or union by value before its format (`gap:format-after-a-struct`).
- An expression over a name that only the C compiler knows, as `__LINE__ - 1` or `(__FILE__)`, gets a warning that Cove cannot tell its type, although the call may be right (`gap:format-of-a-c-name-expression`); the name alone is checked.
- `%w32d` and `%w64d` (C23 7.23.6.1) are errors, as clang 20 does not know them (`gap:format-with-a-w-length`).
