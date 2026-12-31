# Format strings

Cove checks the arguments of a call against its `printf` or `scanf` format, by clang's own judgment; each mismatch and each unused argument is an error; a format in a variable stays allowed.

## Decisions

Checked formats (user decisions, 2026-12-31, on [research/compile-time-format.md](../../research/compile-time-format.md)):

- `printf`'s syntax stays, with no `{}` placeholders.
- A mismatch is an error, not a warning.
- An argument that no conversion uses is an error too, although C allows and ignores it.
- A format in a variable stays allowed, and its other arguments are not judged. A struct, union, vector or matrix passed under one is an error, since no conversion takes one.
- `%s` takes a `Str`, also in `io::printf`, which there stops at a zero byte as `%.*s` does (implemented by `plans/implemented/str-under-percent-s.md`). A `Str` under a format in a variable stays an error.
- A later phase lowers `Builder::printf` with a literal format to appends.

## Plan choices

Plan choices of `plans/implemented/printf-format-check.md` (2026-12-31), not the user's and open to change: clang judges the format and Cove words the finding, so Cove has no table of conversions; one question for all calls of a module, after every body is checked, so a module's format errors come after its others; `scanf` formats are checked too, as they cost nothing more; a call whose arguments' types depend on a type parameter is judged in each copy; `%d` for an `unsigned` and other warnings that clang leaves off by default stay silent.

Plan choices of `plans/implemented/str-under-percent-s.md` (2026-12-31), not the user's and open to change:

- Clang's finding about the struct tells which `%s` a `Str` goes under, so Cove reads no format. The call lowers to `%.*s` with a temporary, evaluated first, its length cut to `INT_MAX`.
- Only a `Str`: `String` and other types with `AsStr` stay errors under `%s`.
- A precision or an argument number with a `Str` is an error.
- A call through a function pointer or a header's macro stays unchecked (known gaps). A macro that hides the C function of its name is checked where its `...` starts at the format, since a hardened build's `printf` is one, which would else print a `Str` wrongly without a word.

## Known gaps

Unless its line says otherwise, the C compiler still judges each of these when it builds the program:

- A format in a `const char` or `constexpr` array, or in an object-like macro of a header, is one Cove does not know, although clang reads it, so its arguments are not judged (`gap:format-in-a-constant`).
- A call by a function-like macro of a header that calls `printf` is not checked (`gap:format-through-a-macro`), so a `Str` under its `%s` is passed as a struct.
- A call through a function pointer is not checked, by the C compiler neither unless the pointer has a format attribute, so a `Str` under its `%s` is passed as a struct without a warning (`gap:format-through-a-pointer`).
- A Cove function that passes its `...args` on to a `printf` but has no `gnu::format` itself is not checked, by the C compiler neither, so a `Str` under a `%s` of its format is passed as a struct without a warning (`gap:format-without-the-attribute`).
- With `-fno-builtin` or `-ffreestanding` among the C flags, clang knows no format for C's own functions, unless their header gives one, so their calls are not checked and a `Str` under `%s` is passed as a struct without a warning (`gap:format-without-builtins`). `io::printf` and every function with `gnu::format` are checked.
- A `Str` whose `data` is null passes a null pointer with precision 0, which C leaves undefined; glibc and musl print nothing.
- A bit-field of a type wider than `int` gets a warning that Cove cannot tell its type, since `Expr` does not have its width, and is not judged; in a call that each copy of a generic judges, such an argument gets no warning.
- A call that leaves the format, or an argument it describes, to a default is not checked (`gap:format-with-a-default`), and neither is one of a C function that takes a struct or union by value before its format (`gap:format-after-a-struct`).
- An expression over a name that only the C compiler knows, as `__LINE__ - 1` or `(__FILE__)`, gets a warning that Cove cannot tell its type, although the call may be right (`gap:format-of-a-c-name-expression`); the name alone is checked.
- `%w32d` and `%w64d` (C23 7.23.6.1) are errors, right as they are, as clang 20 does not know them (`gap:format-with-a-w-length`).
