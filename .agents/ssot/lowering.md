# Lowering

A lowering has the C23 meaning of the construct (spec 7.4); conversions go to the declared type as written; `auto` only where no conversion is needed.

## Decisions

A lowering must have the C23 meaning of the Cove construct, argued from the standard in spec 7.4: where Cove implies a conversion, the generated C converts to the declared type, printed as written (a typed temporary, a field initializer), so the frontend never needs to understand a type to convert into it. `auto` is only for a value that needs no conversion, such as a call's result struct.

## Plan choices

A file-scope `constexpr` object is `static`, as its internal linkage in C makes it (C23 6.2.2); an enumerator gives other modules a constant, as an exported `constexpr` would need its importers to define it (`plans/implemented/c-side-clashes.md`, 2026-12-02; spec 2.2).

From the generated-c-compile-fixes plan (2026-12-11): inside the arguments of a call that may be a macro's (`expands_as_macro`), a value Cove prints with commas of its own (a conversion to `Str` or `Slice`, a swizzle, a list with a spread item) is one expression in parentheses, a conversion never the braces alone, so the C preprocessor reads the arguments the Cove text has; outside them the output is unchanged, and a constant sub-slice is no longer always in parentheses.
