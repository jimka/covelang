# Impls on built-in and pointer types

Allowed; an impl on a pointer level wins over auto-deref; static functions only as `Self::f()`; no `std::ops` impls.

## Decisions

Impls on built-in and pointer types (spec 3.8, user decisions 2026-11-21): allowed, including pointer types such as `impl char *` and `impl Hash for const char *`, where an impl on a pointer level wins over auto-deref, outermost first, for method calls only; the types are an unqualified arithmetic built-in or an unqualified pointer to a built-in, `void`, a struct or another such pointer, named as in a type name or by a C or Cove typedef (`impl size_t`); the receiver must have the impl's type apart from its own top-level qualifiers; static functions only as `Self::f()`; trait impls in any module, once per trait and type, and no `std::ops` trait; C names `<impl module>__<mangled type>__m` (`main__unsigned_long__doubled`, `main__char_ptr__len`). The `src/` budget was raised to the measured size (user decision, 2026-11-21).

## Details

- **Impls on built-in and pointer types (2026-11-21):** an impl may attach to an unqualified built-in arithmetic type or an unqualified pointer type (spec 3.8), named as a type name or by a typedef, and gets plan A's type symbol, so impl lookup, trait conformance and bounds work unchanged; an impl on a pointer level wins over auto-deref, outermost first, for calls only; any module may implement a trait for such a type or a C struct, once per trait and type program-wide, and `std::ops` traits only for C structs. The `src/` budget was raised to the measured size, keeping the static-function hint and the strict check of allowed pointees (user decision); the numbers are in the plan's Implementation Notes.

## Known gaps

- Impls on built-in and pointer types: a static function of an impl on a pointer type is not found through `.`, so `s.make()` reports that the pointer type has no method `make` rather than the `Self::make()` hint.
