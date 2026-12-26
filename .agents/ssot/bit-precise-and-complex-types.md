# Bit-precise and complex types

`bitint(N)` keeps its width; it and the complex types are arithmetic built-in types with C23's usual arithmetic conversions; type arguments, operator traits (complex without `Ord`), no impls.

## Decisions

The user's decision of 2026-11-30 for the accuracy series (unseen-c-types): `_Complex` and `_BitInt` become types the frontend sees, so that `.`, arithmetic and type arguments work on accurate types instead of the unknown one.

Spelled `bitint(N)` and `complex` in Cove since 2026-12-18 (supported-c.md).

## Plan choices

Not the user's; open to change (`plans/implemented/unseen-c-types.md`).

- `SemType::bits` holds `N`; a width in Cove source is a decimal literal, as a vector's lane count is, at least 2 bits signed and 1 unsigned; a header's type is read from libclang's spelling, `_BitInt(N)`, as libclang 20 has no kind for it. A `wb` or `uwb` literal within 64 bits has its least width (C23 6.4.4.2, `plans/implemented/unknown-reasons.md`); one beyond is a type Cove cannot tell, as Cove's literal values hold 64 bits.
- An integer's rank orders by width, then a standard type above a bit-precise one, then `long long` above `long`; bit-precise types are not promoted; a complex operand makes the result complex, of the higher real type.
- Type arguments mangle as `bitint24`, `unsigned_bitint24`, `float_complex`, `double_complex`, `long_double_complex`, without the `__` a space would give.
- A bit-precise type meets all six operator traits, a complex one all but `Ord`; no impl attaches to either (spec 3.8).

## Known gaps

- The extended floating types (`_Float16`, `__float128`, `__bf16`) and a header's GNU complex integers and decimal floating types stay unknown (`gap:extended-floats-are-untold`); in Cove source the latter two are errors (supported-c.md).
- A width beyond the C compiler's `BITINT_MAXWIDTH` is the C compiler's to report (`gap:width-beyond-the-largest`).
