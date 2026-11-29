# Bounds and operator traits

Bodies checked once against bounds; six operator traits in `std::ops`; built-in types satisfy them as C does; a struct operator calls the impl, operands by address.

## Decisions

Bounds and operator traits (spec 8.7, 8.8, user decisions 2026-11-21): bodies are checked once against bounds, as in Rust; a bound is satisfied by a type parameter's own bound, by an operator trait as C defines it, or by an impl anywhere in the program, an instance's own before the trait impl for every instance, whose bounds must then hold; the six operator traits `Eq`, `Ord`, `Add`, `Sub`, `Mul`, `Div` live in `std::ops` (`bool equals(const Self *)`, `int compare(const Self *)`, `Self add(const Self *)` …) and are recognised by module and name; built-in types satisfy them as C defines (`Eq` arithmetic, enums, pointers; `Ord` also, but no function pointers; the others arithmetic builtins), and their copies keep C's operator; a bounded `T` uses an operator trait only through its operators; operators on two values of one struct type call the impl in ordinary code too, each operand by address when an lvalue qualified at most `const`, else copied, and any other mix is C's; a struct's bounds are repeated by whatever names it with a type parameter; trait impls for every instance (`impl<T: B> Tr for S<T>`), an instance's own trait impl winning; type parameters on trait functions, matched by number and bounds; a bound's static functions cannot be called yet.

## Details

- **Bounds and operator traits (2026-11-21):** bodies are checked once against bounds, as in Rust; the six operator traits live in `std::ops` and are recognised by module and name; built-in types satisfy them as C defines its operators and keep C's operator in their copies; a struct satisfies one by an impl found anywhere in the program, and its operators lower to direct calls of the impl's function in generic and ordinary code alike; the left operand is passed by address when it is a modifiable lvalue, else copied (since const methods, 2026-11-22, both operands go by address when they are lvalues qualified at most `const`); a bound on a struct is repeated by whatever names it with a type parameter; trait impls for every instance, with an instance's own impl winning; type parameters on trait functions, matched by number and bounds. The `src/` budget was again raised to the size after behaviour-preserving cuts (user decision); the numbers are in the plan's Implementation Notes.

## Known gaps

- Bounds: an `[[inline]]` statement does not count a bound call or a struct operator as a Cove call.
