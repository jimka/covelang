# C that Cove rejects

Cove holds a fixed list of C23 ([the rationale](../rationale/supported-c.md) explains why, and [the syntax changes](../rationale/syntax-changes.md) the rest); the forms ported C meets most:

| C you have | Write in Cove | Rule |
|---|---|---|
| An identifier named `import`, `impl`, `trait`, `compose`, `defer`, `self`, `Self`, `atomic`, `complex` or `bitint` | Rename it | [spec 7.1](../spec/7-1-supported-c.md) |
| `struct A { … } a;` | `struct A { … }` and a separate `A a;` | [spec 7.2](../spec/7-2-definitions-end-at-the-closing-brace.md) |
| `int a, b;` or `float x, y;` as members | One declaration per name | [spec 7.3](../spec/7-3-one-declarator-per-declaration.md) |
| `for (int i = 0, j = n; …)` | Declare `j` before the loop | [spec 7.3](../spec/7-3-one-declarator-per-declaration.md) |
| `typedef int A, *B;` | One `typedef` per name | [spec 7.3](../spec/7-3-one-declarator-per-declaration.md) |
| A declared name containing `__` | Rename it; names from C headers are unaffected | [spec 7.1](../spec/7-1-supported-c.md) |
| `typedef unsigned __int128 uint128_t;`, or an identifier named `int128_t` or `uint128_t` | Delete the typedef, since both names are built in; rename the identifier | [spec 7.10](../spec/7-10-128-bit-integers.md) |
| `__attribute__((cold))` and other GNU attributes | `[[gnu::cold]]` | [spec 7.1](../spec/7-1-supported-c.md) |
| A union declared `__attribute__((transparent_union))` and the functions that take it | Both in a C header, brought in with `import c`; a Cove call passes a value of any member's type, as in C | [spec 7.1](../spec/7-1-supported-c.md) |
| `_Generic(x, int: f, double: g)(x)` | The function for the type, or a generic function | [spec 7.1](../spec/7-1-supported-c.md) |
| `int n = len; char buf[n];`, a variable-length array, or a parameter `int a[n]` | A constant length or an allocation; a pointer parameter, `int *a` | [spec 7.1](../spec/7-1-supported-c.md) |
| `register int i;` | `int i;` | [spec 7.1](../spec/7-1-supported-c.md) |
| `int f(int);` before `int f(int x) { … }` | Delete the prototype: a name may be used before its declaration | [spec 7.1](../spec/7-1-supported-c.md) |
| `_Noreturn void die(void);` | `[[noreturn]] void die(void);` | [spec 7.1](../spec/7-1-supported-c.md) |
| `_Bool`, `_Static_assert`, `_Alignas` and the other C11 spellings | `bool`, `static_assert`, `alignas` | [spec 7.1](../spec/7-1-supported-c.md) |
| `_Atomic int`, `double _Complex`, `_BitInt(24)` | `atomic int`, `double complex`, `bitint(24)`; C headers keep C's spelling | [spec 7.1](../spec/7-1-supported-c.md) |
| `__typeof__(x)`, `__inline__` and the other GCC spellings | `typeof(x)`, `inline` | [spec 7.1](../spec/7-1-supported-c.md) |
| `({ … })`, `case 1 ... 3:`, `a ?: b` and the other GNU forms | An `inline` function, one `case` each, `a ? a : b` | [spec 7.1](../spec/7-1-supported-c.md) |
| `#line 10 "x.c"` | Nothing: Cove writes the `#line` directives itself | [spec 7.1](../spec/7-1-supported-c.md) |
| `#pragma pack(1)` before a struct | `[[gnu::packed]]` on the struct; a `#pragma` stays only inside a function body | [spec 7.1](../spec/7-1-supported-c.md) |
| `typedef float v4 __attribute__((vector_size(16)));` | `typedef float v4 [[gnu::vector_size(16)]];`, or `float<4>` (`typedef float<4> Vec4;` for a name) | [spec 7.11](../spec/7-11-vector-types.md) |
| A vector `a == b` used as a lane mask | `(a <= b) & (a >= b)`; `==` gives one `bool` | [spec 7.11](../spec/7-11-vector-types.md) |
| `free(p)` with a `const char *p`, or another pointer conversion that drops `const` or `volatile` | `free((void *)p)`: only a cast drops a qualifier; or add the qualifier to the pointer that takes the value | [spec 7.1](../spec/7-1-supported-c.md) |
| `p == 0xB8000` or `on ? p : 5`, a pointer beside an integer; `s == b` with a `char *s` and an `unsigned char *b`, pointers to different types | Cast one first: `p == (uint16_t *)0xB8000`, `s == (char *)b`; `p == 0`, and `==` with a `void *`, stay | [spec 7.1](../spec/7-1-supported-c.md) |
| `strlen(b)` with an `unsigned char *b`, `bind(fd, &in, len)` with a `struct sockaddr_in in`, or another pointer of the wrong type | Cast it: `strlen((char *)b)`, `bind(fd, (struct sockaddr *)&in, len)`; `void *` needs no cast. A flag such as `-Wno-pointer-sign` does not turn the error off | [spec 7.1](../spec/7-1-supported-c.md) |
| Vectors of different lane types in one operator: `v + n` with `float` and `int` lanes, `n & u` with `int` and `unsigned` lanes | A cast keeps the bits, `v + (float<4>)n`; `__builtin_convertvector(n, float<4>)` converts the values | [spec 7.11](../spec/7-11-vector-types.md) |
| A `double` or `int` variable, or `0.1`, beside a `float` vector: `v * x` | `v * (float)x`, `v * 0.1f`; `v * 0.5` and `v * 2` stay, as a `float` holds them exactly | [spec 7.11](../spec/7-11-vector-types.md) |
| A call that ignores a result | Use it, cast it to `(void)`, or mark the function `[[discardable]]` | [spec 6.1](../spec/6-return-values.md#61-must-use-results) |
| A file with CRLF line endings | Convert it to LF | [spec 7.1](../spec/7-1-supported-c.md) |
| `(alignas(16) int[4]){ … }`, a compound literal with an alignment | A declared object, `alignas(16) int a[4] = { … };` | [spec 7.1](../spec/7-1-supported-c.md) |
| A typedef and a struct tag with the same name but different types | Rename one | [spec 7.1](../spec/7-1-supported-c.md) |
| `struct Outer o = { "one", 1, 2 };`, a brace list that leaves out a nested struct's, union's or array's braces | Braces for each nested aggregate, `{ { "one", 1 }, 2 }`, which the error shows; `{0}` and `{}` stay | [spec 5.5](../spec/5-composition.md#55-initializers) |
| `#include "geo.cove"`, `#include <stdio.h>`, or an `#include` anywhere, such as an X-macro list in a body | `import geo;`, `import c "stdio.h";` at the top; a list macro in a header, expanded in the body; an include under `#ifdef` in a C header of your own, imported | [spec 2.4](../spec/2-modules.md#24-c-headers-and-the-preprocessor) |
| `#define LIMIT 64` | `constexpr int LIMIT = 64;`, or an `enum` | [spec 2.4](../spec/2-modules.md#24-c-headers-and-the-preprocessor) |
| `#define MAX(a, b) ((a) > (b) ? (a) : (b))` | An `inline` function, or a generic for several types | [spec 2.4](../spec/2-modules.md#24-c-headers-and-the-preprocessor) |
| `#define u8 unsigned char` | `typedef unsigned char u8;` | [spec 2.4](../spec/2-modules.md#24-c-headers-and-the-preprocessor) |
| `#define _GNU_SOURCE` at the top of the file, or another feature-test or configuration macro | `-D_GNU_SOURCE` in `cflags` | [spec 2.4](../spec/2-modules.md#24-c-headers-and-the-preprocessor) |
| `#define _DEFAULT_SOURCE` or `#define _POSIX_C_SOURCE 200809L` at the top of the file | Nothing: Cove passes `-D_DEFAULT_SOURCE` | [spec 2.4](../spec/2-modules.md#24-c-headers-and-the-preprocessor) |
| A macro that has to stay a macro, an `#undef`, or `#pragma push_macro` and `pop_macro` | The same lines in a C header, brought in with `import c` | [spec 2.4](../spec/2-modules.md#24-c-headers-and-the-preprocessor) |
| `q.at(1)`, a member call that a header's function-like macro replaces, as `#define at(i) v[i]` | What the macro expands to, `q.v[1]`; or `(q.at)(1)` for a member `at` the macro hides | [spec 2.4](../spec/2-modules.md#24-c-headers-and-the-preprocessor) |

[Spec 7.1](../spec/7-1-supported-c.md) lists the C a Cove file holds, and [spec 2.4](../spec/2-modules.md#24-c-headers-and-the-preprocessor) the rules for C headers.
