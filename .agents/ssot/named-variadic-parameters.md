# Named variadic parameters

`...args` is a `va_list` Cove starts and ends, with a variant `<C name>__va__`; `g(x, ...e)` forwards one.

## Decisions

Named variadic parameters (spec 7.6, user decisions, 2026-11-19): `int log(const char *fmt, ...args)`; `args` is a `va_list` Cove starts and ends, and every function defined with one gets a va_list variant `<C name>__va__` that holds its body; `g(x, ...e)` forwards any `va_list` `e` to `g`'s variant, as C passes one to `vprintf`, without a copy; plain `...` keeps C's meaning and has no variant; `inline` makes no copy of such a function and `[[inline]]` rejects its calls.

## Known gaps

- In a function with a named variadic parameter, the body is the variant's, so `__func__` there names the variant; `args` has unknown type to the frontend; the variant's attributes are matched by name, so `[[gnu::__format__(…)]]` reaches the variant unchanged and the C compiler reports it; whether `...e` is a `va_list` is left to the C compiler, while a forwarding call's argument count is checked (spec 7.6); a return type that is a typedef of `void` the frontend cannot see gives the wrapper a `void` temporary, which the C compiler reports.
