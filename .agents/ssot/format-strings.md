# Format strings

Cove checks the arguments of a call against its `printf` or `scanf` format, by clang's own judgment; each mismatch and each unused argument is an error; a format in a variable stays allowed.

## Decisions

Checked formats (user decisions, 2026-12-31, on [research/compile-time-format.md](../../research/compile-time-format.md)):

- `printf`'s syntax stays, with no `{}` placeholders.
- A mismatch is an error, not a warning.
- An argument that no conversion uses is an error too, although C allows and ignores it.
- A format in a variable stays allowed, and its other arguments are not judged. A struct, union, vector or matrix passed under one is an error, since no conversion takes one.
- `%s` takes a `Str`, also in `io::printf`, which there stops at a zero byte as `%.*s` does (implemented by `plans/implemented/str-under-percent-s.md`). A `Str` under a format in a variable stays an error.
- `Builder::printf` with a literal format is not lowered to appends: planned, measured and dropped, since the gain is small for its cost and only the benchmarks would notice it (Measurements below). A hot loop writes the appends itself.
- `%s` takes every type that converts to a `Str` parameter (spec 7.7), such as `String`, `Utf8` and a user's type with an impl of `AsStr`: a `Utf8` passes for a `Str` without a written call, so `%s` works the same way. This replaced the plan's rule of `Str` and `String` only (implemented by `plans/implemented/string-and-precision-under-s.md`).
- `%.3s` with such a text prints at most three bytes: the smaller of the precision and the text's length (same plan).
- Decided but not built: cove tells a function that forwards its `...args` to one with a format, but declares no `gnu::format` itself, to declare it.

## Plan choices

Plan choices of `plans/implemented/printf-format-check.md` (2026-12-31), not the user's and open to change: clang judges the format and Cove words the finding, so Cove has no table of conversions; one question for all calls of a module, after every body is checked, so a module's format errors come after its others; `scanf` formats are checked too, as they cost nothing more; a call whose arguments' types depend on a type parameter is judged in each copy; `%d` for an `unsigned` and other warnings that clang leaves off by default stay silent.

Plan choices of `plans/implemented/str-under-percent-s.md` (2026-12-31), not the user's and open to change:

- Clang's finding about the struct tells which `%s` a `Str` goes under, so Cove reads no format. The call lowers to `%.*s` with a temporary, evaluated first, its length cut to `INT_MAX`.
- A call through a function pointer or a header's macro stays unchecked (known gaps). A macro that hides the C function of its name is checked where its `...` starts at the format, since a hardened build's `printf` is one, which would else print a `Str` wrongly without a word.

Plan choices of `plans/implemented/string-and-precision-under-s.md` (2026-12-31), not the user's and open to change:

- `%.*s` and an argument number with a text are errors, as another branch of a `?:` format may print the `*`'s `int` as a number. So are two branches that cut a text to different lengths, as one length is passed.
- The impl of `AsStr` must be in scope as for a `Str` parameter, but not where a type parameter decides the type, as for a bound's method (spec 8.7).
- A number or a pointer keeps C's meaning under `%s`, also where its type implements `AsStr`: clang takes a `const char *` there, and its finding about a number does not tell a `printf` format from a `scanf` one, as that about a struct does.
- An `[[inline]]` statement in a generic whose format has an argument of a type parameter's type is told that it inlines nothing only once a copy is judged, so not in a generic that nothing copies, nor before the program's other errors are fixed.
- A `String` that a call returns prints and leaks, as with `as_str()` written out.

## Measurements

The lowering that was dropped, 2026-12-31: Ryzen 9 7900, WSL 2, clang 20, `-O2` (the times with `-flto`), on a machine doing other work, so differences under about 10 % mean nothing. The lowered forms were written by hand; no compiler prototype was made. "Lowered" appends literal pieces in place and has one function per text or number.

| Format | Now, ns | Lowered, ns | Now, bytes a call | Lowered, bytes a call |
|---|---|---|---|---|
| `%s:%d:%d: error: unknown name '%.*s'\n` | 29.9 | 18.1 | 77 | 510 |
| `%s:%d: ` | 13.8 | 9.4 | 27 | 226 |
| `%d %d\n` | 12.6 | 8.4 | 10 | 225 |
| `\n%s\n` | 9.6 | 6.2 | 24 | 153 |

- The first format with every append inlined took 14.3 ns and 1,276 bytes; one reservation followed by plain writes took 18.5 to 20.4 ns and about 360 bytes.
- Clang took about 2.7 ms for one call of the first format lowered, against 0.26 ms now.
- `lib/` had eight calls that it would change, all in `std::cli::parser`'s help and error texts.

## Known gaps

Unless its line says otherwise, the C compiler still judges each of these when it builds the program:

- A format in a `const char` or `constexpr` array, or in an object-like macro of a header, is one Cove does not know, although clang reads it, so its arguments are not judged (`gap:format-in-a-constant`).
- A call by a function-like macro of a header that calls `printf` is not checked (`gap:format-through-a-macro`), so a text under its `%s`, a `Str` or a value of another string type, is passed as a struct.
- A call through a function pointer is not checked, by the C compiler neither unless the pointer has a format attribute, so a text under its `%s` is passed as a struct without a warning (`gap:format-through-a-pointer`).
- A Cove function that passes its `...args` on to a `printf` but has no `gnu::format` itself is not checked, by the C compiler neither, so a text under a `%s` of its format is passed as a struct without a warning (`gap:format-without-the-attribute`).
- With `-fno-builtin` or `-ffreestanding` among the C flags, clang knows no format for C's own functions, unless their header gives one, so their calls are not checked and a text under `%s` is passed as a struct without a warning (`gap:format-without-builtins`). `io::printf` and every function with `gnu::format` are checked.
- A `Str` whose `data` is null passes a null pointer with precision 0, which C leaves undefined; glibc and musl print nothing.
- A bit-field of a type wider than `int` gets a warning that Cove cannot tell its type, since `Expr` does not have its width, and is not judged; in a call that each copy of a generic judges, such an argument gets no warning.
- A call that leaves the format, or an argument it describes, to a default is not checked (`gap:format-with-a-default`), and neither is one of a C function that takes a struct or union by value before its format (`gap:format-after-a-struct`).
- An expression over a name that only the C compiler knows, as `__LINE__ - 1` or `(__FILE__)`, gets a warning that Cove cannot tell its type, although the call may be right (`gap:format-of-a-c-name-expression`); the name alone is checked.
- `%w32d` and `%w64d` (C23 7.23.6.1) are errors, right as they are, as clang 20 does not know them (`gap:format-with-a-w-length`).
