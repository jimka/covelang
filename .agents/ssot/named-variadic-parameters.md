# Named variadic parameters

`...args` is a `va_list` Cove starts and ends, with a variant `<C name>__va__`; `g(x, ...e)` forwards one.

## Decisions

Named variadic parameters (spec 7.6, user decisions, 2026-11-19): `int log(const char *fmt, ...args)`; `args` is a `va_list` Cove starts and ends, and every function defined with one gets a va_list variant `<C name>__va__` that holds its body; `g(x, ...e)` forwards any `va_list` `e` to `g`'s variant, as C passes one to `vprintf`, without a copy; plain `...` keeps C's meaning and has no variant; `inline` makes no copy of such a function and `[[inline]]` rejects its calls.

`...args`'s type (user decision, 2026-12-16, keeping the choice of `plans/implemented/typed-macro-calls.md`): `args` has the type of `__builtin_va_list`, asked of libclang whatever the module imports, adjusted as a parameter: `struct __va_list_tag *` on x86-64, `__builtin_va_list` on AArch64, `void *` on RISC-V 64 (`Checker::va_param_type`).

## Plan choices

- Since `plans/implemented/clang-builtin-type-names.md`, `Checker::va_param_type` reads `__builtin_va_list` from the `CLANG_OWN` entry of the module's C file, which the probe parse fills whatever the module lists or imports, in place of a libclang question; the type is the same.

## Known gaps

- In a function with a named variadic parameter, the body is the variant's, so a `__func__` in a macro's expansion there names the variant, while one written in the body gives the function's Cove name (spec 7.4) (`gap:func-of-a-macro-names-the-variant`); whether `...e` is a `va_list` is left to the C compiler (`gap:forwarding-what-is-no-va-list`), while a forwarding call's argument count is checked (spec 7.6); a return type that is a typedef of `void` the frontend cannot see gives the wrapper a `void` temporary, which the C compiler reports (`gap:untold-typedef-of-void`).
