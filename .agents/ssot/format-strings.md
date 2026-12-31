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
- Cove tells a function that forwards its `...args` to one with a format, but declares no `gnu::format` itself, to declare it (implemented by `plans/implemented/format-forwarding-hint.md`).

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

Plan choices of `plans/implemented/format-forwarding-hint.md` (2026-12-31), not the user's and open to change:

- A warning, not an error, since the function may take a raw text on one path. An author who wants the calls unchecked passes the format on by a variable.
- A `va_list` parameter counts as `...args` does, since the function that calls with one would else stay unreported.
- The warning stands at a trait's function, not its impl's, as calls are checked by the trait's.
- A wrapper of a wrapper is told once the inner one has the attribute.
- Calls are not checked by what the body does: an error would come from another function's body, and nothing in the declaration would say so.
- A function is told only where each use of its `va_list`s passes them on with the one format. One that also sums them, or passes them on with another format, as `one` and `many` of a plural, is not: a right call would be an error under the attribute. For the same reason a trait's function is not told where two impls need different attributes, or where an impl that passes no format on uses its arguments. The user approved about 10 more lines in `src/` for the latter on 2027-01-01.
- An impl that leaves its arguments alone, as a logger that prints nothing, does not stop the warning. It reads nothing that the attribute could describe wrongly, and a call through the trait must fit the impl that prints. `(void)args` counts as leaving them alone, in any function; a header's macro that does it, as `UNUSED(args)`, does not.
- A call of the function itself, or of the trait's function by an impl that wraps another, counts as one with the attribute, since it will have it.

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
- A call by a function-like macro of a header that calls `printf` is not checked (`gap:format-through-a-macro`), so a text under its `%s`, a `Str` or a value of another string type, is passed as a struct. Neither is a function told that passes its format to `vprintf` by such a macro.
- A call through a function pointer is not checked, by the C compiler neither unless the pointer has a format attribute, so a text under its `%s` is passed as a struct without a warning (`gap:format-through-a-pointer`).
- A function that passes a format on without `gnu::format` stays unchecked without a warning where Cove cannot tell that the function's own format describes its arguments: the body changes the format (`gap:format-changed-before-it-is-passed`), passes on a variable, uses its arguments in another way too, reads an argument first (`gap:format-after-a-read-argument`), or calls a C function without a format attribute (`gap:format-to-a-plain-c-function`). The attribute might be wrong there, and there is nothing else to write. Two functions that pass the format on to each other are not told either, although the attribute would be right for both, as neither call has a format until the other function has the attribute. Nor is a trait's function with a `va_list` parameter where one impl passes on only a copy of it and another passes nothing on, as the second does not show which parameter is the list.
- A macro that pastes the name of the format or of the `va_list` together, and changes or reads it, goes unseen, so the function is told to declare the attribute although it may not fit (`gap:format-changed-by-a-pasted-name`).
- With `-fno-builtin` or `-ffreestanding` among the C flags, clang knows no format for C's own functions, unless their header gives one, so their calls are not checked and a text under `%s` is passed as a struct without a warning (`gap:format-without-builtins`). `io::printf` and every function with `gnu::format` are checked.
- A `Str` whose `data` is null passes a null pointer with precision 0, which C leaves undefined; glibc and musl print nothing.
- A bit-field of a type wider than `int` gets a warning that Cove cannot tell its type, since `Expr` does not have its width, and is not judged; in a call that each copy of a generic judges, such an argument gets no warning.
- A call that leaves the format, or an argument it describes, to a default is not checked (`gap:format-with-a-default`), and neither is one of a C function that takes a struct or union by value before its format (`gap:format-after-a-struct`).
- An expression over a name that only the C compiler knows, as `__LINE__ - 1` or `(__FILE__)`, gets a warning that Cove cannot tell its type, although the call may be right (`gap:format-of-a-c-name-expression`); the name alone is checked.
- `%w32d` and `%w64d` (C23 7.23.6.1) are errors, right as they are, as clang 20 does not know them (`gap:format-with-a-w-length`).
