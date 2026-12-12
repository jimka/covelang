# 7.10 128-bit integers

`int128_t` and `uint128_t` are built-in types: signed and unsigned integers of 128 bits, for products and sums that overflow 64 bits.

```cove
uint128_t product = (uint128_t)a * b;    // a and b are uint64_t
uint64_t low = (uint64_t)product;
uint64_t high = (uint64_t)(product >> 64);
```

- **Names.** `int128_t` and `uint128_t` are keywords (7.1) and need no import. Declaring either name is an error, also as a typedef pasted from C, `typedef unsigned __int128 uint128_t;`: delete such a typedef.
- **C's spelling.** `__int128`, the GCC and Clang extension, is accepted: `__int128` and `signed __int128` are `int128_t`, and `unsigned __int128` is `uint128_t`. They combine with no other type keyword: `long __int128` and `unsigned int128_t` are errors. Diagnostics, mangled names and the generated C name the types `int128_t` and `uint128_t`, however they were written.
- **Conversions.** They are integer types of rank above `long long`, so the usual arithmetic conversions treat them as C treats `__int128`: `uint64_t * uint128_t` is `uint128_t`, `int128_t + unsigned long` is `int128_t`.
- **Literals.** No literal has a 128-bit type. A literal keeps its C type, at most `unsigned long long`; a wider constant is a cast and a shift, `(uint128_t)1 << 100`.
- **C headers.** A header's `__int128` and `unsigned __int128`, also through a typedef or GCC's `__int128_t` and `__uint128_t`, have these types (2.4); in a Cove file `__int128_t` and `__uint128_t` are errors that name `int128_t` and `uint128_t` (7.1).
- **Elsewhere.** They are arithmetic built-in types like the others: an impl may attach to them (3.8, `impl uint128_t` with symbols `<module>__uint128_t__m`), they may be type arguments (8.3, copies `…__uint128_t`), and they satisfy the operator traits as C defines their operators (8.8).
- **Bit-precise and complex types.** `_BitInt(N)` and `unsigned _BitInt(N)`, whose width `N` is a decimal literal of at least 2 bits signed and 1 unsigned, and `float _Complex`, `double _Complex` and `long double _Complex`, written in Cove or read from a header, are arithmetic built-in types with C23's usual arithmetic conversions. A bit-precise type ranks above every standard type of less width and below the standard types of its width, and is not promoted, so `_BitInt(24) + int` is `int`, `_BitInt(8) + _BitInt(8)` is `_BitInt(8)` and `unsigned _BitInt(64) + long` is `unsigned long`. A complex operand makes the result complex, of the higher real type: `float _Complex * double` is `double _Complex`. They may be type arguments (8.3, copies `…__bitint24`, `…__unsigned_bitint24`, `…__double_complex`), and they satisfy the operator traits as C defines their operators, a complex type all but `Ord`, since C has no `<` on complex numbers (8.8). No impl attaches to them (3.8). The C compiler checks a width against its limit.
- **Lowering.** `cove_types.h` declares both names before any `import c` header:

    ```c
    #ifdef __SIZEOF_INT128__
    __extension__ typedef __int128 int128_t;
    __extension__ typedef unsigned __int128 uint128_t;
    #endif
    ```

    and every 128-bit type prints as one of them. `__extension__` keeps `-pedantic-errors` from rejecting `__int128`. A C header may declare the same typedef with the same type, which C allows; one that declares either name as another type is reported by the C compiler. On a target without a 128-bit integer, a program that uses the types fails in the C compiler, and one that does not compiles; Cove targets 64-bit platforms.
