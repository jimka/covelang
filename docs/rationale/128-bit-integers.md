# 128-bit integers

`int128_t` and `uint128_t` are built-in 128-bit integers, and C's `__int128` spells the same types. Rules: [spec 7.10](../spec/7-10-128-bit-integers.md).

```cove
// mulhi.cove
import std::types;

uint64_t multiply_high(uint64_t a, uint64_t b) {
    uint128_t product = (uint128_t)a * b;

    return (uint64_t)(product >> 64);
}
```
```c
// generated C, abridged
__extension__ typedef unsigned __int128 uint128_t;    // in cove_types.h
uint64_t mulhi__multiply_high(uint64_t a, uint64_t b) {
    uint128_t product = (uint128_t)a * b;
    return (uint64_t)(product >> 64);
}
```

**Why.** Fast hashing (rapidhash, foldhash) and number formatting (Dragonbox, Schubfach, fast_float) are built on the full 128-bit product of two 64-bit values. C reaches it only through `__int128`, an extension. Both gcc and clang compile `(uint128_t)a * b` to one multiply instruction. The names follow the pattern of `<stdint.h>`, which C23 reserves for such types. As keywords, they need no import and no header. Cove accepts `__int128` so that pasted C and C headers keep their types.

C23's bit-precise and complex types are arithmetic types in the same way, whether written in Cove or read from a header. `_BitInt(N)` keeps its width in its type, since `_BitInt(8)` and `_BitInt(64)` differ in every operation. The usual arithmetic conversions follow C23's ranks. So with `_BitInt(24) a`, `(a + 1).x` reports an `int`, and `Box<_BitInt(24)>` is a type ([spec 7.10](../spec/7-10-128-bit-integers.md)).

**Cost.** None at run time: the type is the C compiler's own. `cove_types.h` carries two `__extension__` typedefs.

**Not chosen.**

- `i128` and `u128`: they would decide the naming of fixed-width types, which is deferred.
- `unsigned _BitInt(128)`: gcc 13 has no `_BitInt`.
- The product from four 32-bit multiplies: it is portable, but gcc and clang leave it at four multiplies and 24 to 30 instructions. The 128-bit product takes one multiply and 4 to 5.
- A helper header in C: std would hold C code beside Cove.
- Names a declaration can shadow, as a typedef can be: pasted `typedef unsigned __int128 uint128_t;` would keep compiling, at the cost of a second way to look up a type name.
