# 7.13 Exact parameters

A parameter declared `[[exact]] T v` takes no implicit conversion: its argument must already have type `T`, or be a constant that `T` holds exactly. An argument that would convert, as C converts an argument by assignment (C23 6.5.2.2), is an error at that argument. Of Cove's conversions to a language item, only a string literal's to `Str` (7.7) applies, which `equal_text` relies on; an array or a slice converts to no slice (7.14), so it must have the slice parameter's own type. Cove consumes the attribute, and the generated C is the same as without it. `std::test`'s `equal`, `equal_text` and `equal_c_text` mark both their parameters (7.8).

```cove
bool same([[exact]] long a, [[exact]] long b);
```

Parentheses around an argument are looked through, and each branch of a `?:` is judged on its own, since the result is one of the branches' values, once the `?:` has converted it to its own type (C23 6.5.15). That conversion must keep the branch's value: a constant branch must be one the `?:`'s type holds, and another branch of a type whose every value it holds, so `f ? 1u : -1` is an error, as its `-1` becomes 4294967295. An enum branch counts as its underlying type there (7.4). Each expression left, a leaf, passes when one of these holds:

1. **A constant of the parameter's own kind:** a character constant that holds one character or one escape sequence, such as `'a'` or `'\xC3'`, for a `char` parameter; `nullptr` for a pointer; an enumerator of the parameter's enum, a Cove one or a header's.
2. **A constant the parameter's type holds exactly,** for a parameter of an arithmetic built-in type (an integer type, `bool`, `char`, `_BitInt(N)` or a real floating type, not an enum): an integer constant whose value Cove knows (below), or a floating literal, under unary `+` and `-`, for a floating parameter. "Exactly" means on every 64-bit target: `char` holds only 0 to 127, as its sign differs by target, and `long double` holds what `double` holds. A `float` literal fits every real floating type, and a `double` one fits `double`, `long double`, and `float` when its value is a `float`'s; a `long double` literal is judged by its type, so it converts to `double`.
3. **The same type:** the leaf's type after lvalue conversion, without top-level qualifiers and with an array or function decayed to a pointer, is the parameter's without top-level qualifiers. Typedefs are seen through, so `size_t` is `unsigned long`; an enum is a type of its own, not its underlying type. Qualifiers below the top level and a function pointer's parameter types are not compared, as the C compiler checks them.
4. **An object pointer for a `void *`:** the leaf points to an object type and the parameter to `void`, a conversion that keeps the address (C23 6.3.2.3).

Anything else converts and is an error. A leaf or parameter that is a type parameter gets 8.4's error instead. A leaf whose type Cove cannot tell (2.4), such as a function-like macro call it cannot type, a decimal literal above `LONG_MAX` or a `_BitInt` literal beyond 64 bits, and a parameter whose type it cannot tell, get an error that says Cove cannot tell and why, which a cast of the argument answers: `take_int(HALF(i))`, with `#define HALF(x) ((_Float16)(x))`, cannot tell `since Cove does not know the argument's type (the C type '_Float16' is one Cove does not model)`. So does a constant for rule 2 when its type is one Cove cannot tell, an enum's (7.4) among them, or when it is a macro whose expansion references a constant of such an enum, as its value need not be one its type holds. One whose type an earlier error left unknown gets none.

**Constants.** Cove knows the value of an integer constant expression (C23 6.6) made of:

- integer literals, with the type of C23 6.4.4.1: the first of their suffix's list that holds the value, so `4294967296` is a `long` and `0xFFFFFFFF` an `unsigned int`, and a `_BitInt` literal within 64 bits the least width that holds it, at least 2 for `wb` and 1 for `uwb`: `5wb` is a `_BitInt(4)`, `5uwb` an `unsigned _BitInt(3)`;
- `true` and `false`, and character constants of one byte from 0 to 127 without a prefix;
- character constants with a prefix and one character, an escape sequence or one UTF-8 sequence, whose code point their type holds, the type the C compiler gives them, as libclang answers for the target: `char16_t` for `u`, `char32_t` for `U` and `wchar_t` for `L`; `L'ab'`, of several characters, has a value C leaves to the implementation, and `u'ab'` none;
- enumerators of Cove's enums: an enumerator with `= e` takes `e`'s value, which may name an enumerator before it, the first without takes 0 and each later one the previous plus 1. Their type is the C compiler's (7.4), which is that of C23 6.7.2.2, the enum's when it has a fixed underlying type, else `int` when every value fits `int`, else the enum's, but where clang before 20 types a constant that fits `int` as `int`; Cove cannot tell it while a value is one it does not evaluate;
- `constexpr` objects of integer type, at file or block scope, with their initializer's value;
- C names with a value: a header's object-like macros and enumeration constants, as libclang evaluates them, the constants with the C compiler's type, as Cove's (7.4);
- `+`, `-`, `~` and `!`, the binary arithmetic, bitwise, shift, comparison and logical operators, and casts to integer types, over those, as C computes them: unsigned results wrap, operands convert to their common type first, and `0 && e` and `1 || e` are 0 and 1 whatever `e`'s value, as C evaluates no `e`. `!`, `&&` and `||` depend only on whether a value is 0, so they have a value even where arithmetic on the same constant has none (below): `(_BitInt(200))1 || 0` is 1, though arithmetic on a `_BitInt(200)` has no value Cove gives. A cast of an operand whose value Cove does not evaluate gives a result judged by the cast's type, so `(size_t)N` answers the cannot-tell error below; a cast of a constant without a value in C keeps that error.

Any other expression, such as `sizeof`, a variable, a call, a `?:` inside arithmetic or a macro defined only on the command line, is no constant Cove evaluates, and is judged by its type. A constant without a value Cove can give is an error that says why: C leaves its value undefined (signed overflow, division by zero, a shift by a negative count or by the width or more, a left shift of a negative value); C leaves it to the implementation (a conversion to a signed type that does not hold the value, a right shift of a negative value); or Cove cannot tell, as it does not evaluate what the value depends on (an enumerator `= sizeof(int)`, the enumerators after it, arithmetic on an enum whose underlying type Cove cannot tell (7.4), a 128-bit value from 2 to the 127 up, arithmetic on a `_BitInt(N)` wider than 128 bits), which a cast answers.

**Which calls are checked.** `[[exact]]` is read from the called function's first declaration and its definition. Every call Cove resolves to a function checks it: a direct call, a call of a generic function's copy with the parameter types after substitution, a method call, `T::f(…)`, `Tr::m(p, …)`, and a call through a bound (8.7), which reads the trait's declaration. A trait function and each impl of it mark the same parameters (3.3). A call through a function pointer is not checked, `(*f)(…)` and `(&f)(…)` included, since a pointer's type carries no attribute, as C's `[[nodiscard]]` is not part of a type. The rule applies in every build and module; a generic body is checked once with its type parameters opaque (8.4), so its copies need no check of their own.

**Where it may be written.** `[[exact]]` goes only before a parameter's type and its other specifiers, as in `[[exact]] int v` or `[[exact]] const char *s`, of a function declared at file scope, in an impl or in a trait. Anywhere else it is an error: after a parameter's name or a specifier, as in `int [[exact]] v`, on a declaration, and on a parameter of a function pointer, a typedef of a function type, a type name or a block-scope function declaration, whose calls the rule cannot see.

| Call, with `static bool same<T: ops::Eq>([[exact]] T got, [[exact]] T expected)` | Result |
| --- | --- |
| `same<int>(i, 5)`, `same<size_t>(n, 5)` | passes: the same type, and 5 fits |
| `same<int>(n, 5)` for a `size_t n` | error: `unsigned long` converts to `int` |
| `same<long>(l, i)` for an `int i` | error: `int` converts to `long`, whether or not the value is kept |
| `same<uint8_t>(b, b + 1)` | error: `b + 1` is an `int` and no constant |
| `same<uint8_t>(b, UINT8_MAX)` / `same<uint8_t>(b, UINT8_MAX + 1)` | passes / error: the macro's value is 255, and 256 does not fit |
| `same<int>(i, HUGE)` / `same<long>(l, HUGE)` with `enum Big { HUGE = 3000000000 }` | error / passes: 3000000000 fits `long`, not `int` |
| `same<unsigned>(u, -1)` | error: `unsigned` does not hold -1 |
| `same<int>(i, INT_MAX + 1)` | error: signed overflow has no value in C |
| `same<long>(l, f ? 1u : -1)` | error: the `?:` converts `-1` to `unsigned int` |
| `same<bool>(f, i != 0)` | error: a comparison is an `int`; write `check(i != 0)` |
| `same<float>(x, 0.1)` | error: 0.1 is not exact in a `float`; write `0.1f` |
| `same<const void *>(p, s)` for an `int *p` and a `char *s` | passes: object pointers keep their address |
