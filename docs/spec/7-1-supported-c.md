# 7.1 Supported C

A `.cove` file holds the C this section lists, beside Cove's additions, and each construct means what ISO C23 says unless this specification says otherwise. Any other C is an error at its token or line that names the form to write, or says there is none. A rule of the lexical elements and of which preprocessor lines a file holds applies on a line the build skips too, as the file is the same in every build, and the build stops once every file is lexed; where a `#pragma` stands is judged on the lines the build keeps. C headers read with `import c` are full C, and so is what a header's macro expands to: `tgmath.h`'s `sqrt(x)` keeps its `_Generic`.

**Lexical elements**

- Comments, `//` and `/* */`. A `//` comment does not end in `\`.
- Identifiers of ASCII letters, digits and `_`. A character beyond ASCII and a universal character name stand only in literals and comments (a Unicode design is open).
- C23's keywords (6.4.1) but `register`, `_Generic`, `_Imaginary`, `_Noreturn`, `_Decimal32`, `_Decimal64`, `_Decimal128`, the C11 spellings `_Alignas`, `_Alignof`, `_Bool`, `_Static_assert` and `_Thread_local`, and `_Atomic`, `_BitInt` and `_Complex`, which Cove spells `atomic`, `bitint` and `complex` (below); `__int128` (7.10); Cove's keywords (below).
- Integer constants: decimal, octal, `0x` hexadecimal and `0b` binary, with `'` digit separators and the suffixes `u`, `l`, `ll`, `wb` and `uwb` in C23's combinations, in either case. Floating constants: decimal ones, and hexadecimal ones with a `p` exponent, with the suffixes `f` and `l` in either case.
- Character constants of one character, plain or with `u8`, `u`, `U` or `L`, with C23's escape sequences; a plain or `u8` constant's characters are its bytes, and a `u8` one holds one UTF-8 code unit, so not `u8'\u00e9'` (C23 6.4.4.5). String literals, plain or with `u8`, `u`, `U` or `L`, joined when adjacent, and a header macro's name as a piece of one (2.4).
- C23's punctuators but the digraphs `<:`, `:>`, `<%`, `%>` and `%:`, and Cove's `::`, `??` and `?.` (4.4).
- A backslash-newline only inside a preprocessor line.

**Preprocessor lines:** `#if`, `#ifdef`, `#ifndef`, `#elif`, `#elifdef`, `#elifndef`, `#else` and `#endif`, which the C compiler decides first (2.4); `#error` and `#warning`; and, inside a function body, `#pragma`, but `push_macro` and `pop_macro`. They stay where they stand in the module's `.c`. A `#pragma` is not checked. One outside a function body is an error, as it would not reach what Cove prints elsewhere: a type definition, an exported declaration and a copy of a generic or `inline` function are printed into headers (5, 7.5, 8.5), so a `#pragma pack` before a struct would not change it; write `[[gnu::packed]]` or `[[gnu::aligned(n)]]` for a layout, and a flag in `cflags` for a diagnostic. A body's `#pragma` goes with the body into its copies.

**Declarations:**

- `typedef`, `extern`, `static`, `thread_local`, `constexpr` objects (2.2, 7.4), `inline` (7.5), `auto` without a type (C23's inference; a file-scope variable that its module's header declares spells its type, 7.4), `const`, `volatile`, `restrict` and `atomic`;
- in the initializer of a `constexpr` object, no address: a pointer in it can only be null (C23 6.7.2). So a string, which is an array and is held by its address in a `const char *`, a `Str` or a slice, is an error there, as is the address of an object or a function: `constexpr Str NAME = "a.txt";` gives `a 'constexpr' object cannot hold the address of a string, object or function (C23 6.7.2); write 'static const' in place of 'constexpr'`. A `constexpr char NAME[] = "a.txt";` holds the characters themselves and is allowed;
- `alignas` of a type or a constant on an object or a member;
- `static_assert` with or without a message;
- declarators of pointers, arrays and functions, nested ones included, as in `int (*f)(int)`, and abstract ones in type names;
- array parameters with `static` and qualifiers, as `int a[static 4]`;
- struct, union and enum definitions, unnamed ones in a typedef or a member, `struct X;`, flexible array members, bit-fields, anonymous members, and enums with a fixed underlying type;
- `f()` as a prototype of no parameters;
- block-scope `extern` declarations;
- a typedef of a function type, and a function declared through it;
- an attribute declaration only as a doc statement, `[[doc(memcpy)]];` (2.8).

A file-scope name is declared once in its module: a prototype before the definition, a tentative definition again or an `extern` before the definition is an error, since a name may be used before its declaration (2.3).

**Types:**

- `void`, `bool`, `char`, the integer and real floating types in C23's combinations;
- `bitint(N)` and `unsigned bitint(N)` (7.10);
- `float complex`, `double complex` and `long double complex`;
- `int128_t`, `uint128_t` and `__int128` (7.10);
- vector types (7.11);
- matrix types (7.17);
- `typeof` and `typeof_unqual`.

`_Float16`, `__bf16`, `__float128` and the `_FloatN` names are names only the C compiler knows (2.4). An array's length is an integer constant expression (C23 6.6), and a negative one that Cove computes, a macro's included, is an error. An operand that makes it none, as a local, a parameter, a variable that is not `constexpr`, a function's call or a header macro that expands to one, is an error: a variable-length array, and any variably modified type, `[*]` included, is not Cove.

A header's macro, its call and a name only the C compiler knows are judged as libclang reads them where they stand, so `char b[CMSG_SPACE(sizeof(int))];` and `char b[offsetof(struct Pair, b)];` have constant lengths. A macro that C takes for no constant expression, but whose value the C compiler still knows, as where it reads only `const` objects with constant initializers, has that value as its length. With `static const int k = 5;` and `#define K k` in a header, `char b[K];` is an array of 5 elements, and the generated C has the C compiler compute that length, `sizeof(struct { char length[__builtin_constant_p(0) ? (K) : 0]; })`, as `K` alone would make the array's length variable: a member's length must be constant, and clang computes this one wherever it knows the value. The object may be the call's argument, `char b[SPACE(k)];`. A `volatile` object, an object the header only declares and an expansion with side effects give no such length, and the object's own name, `char b[k];`, is an error. A cast to an integer type right over a macro is judged as one, as C takes a floating constant only there: with `#define RATE 2.5`, `char b[(int)RATE];` has 2 elements.

A length that Cove cannot ask libclang about exactly as the program has it is printed in the same way, and the C compiler judges it, in each copy of a generic: `SPACE(sizeof(T))` in a generic body and a macro over the size of a Cove struct. A macro that names what the generated C does not declare, as a Cove enumerator by its Cove name, is an error, `'LENGTH' names 'kd', which the generated C does not declare: a macro reads C names, not Cove's`. One that is not constant is then an error of the build, `fields must have a constant size`, at the array's line, which `cove check` does not report. So no array in the generated C has a variable length.

**Statements:** blocks, `if`, `else`, `while`, `do`, `for` with a declaration, `switch`, `case`, `default`, `break`, `continue`, `return`, `goto` and labels, C23's labels before declarations and at a block's end included, expression and null statements, a call of a macro that expands to a loop's head with its body (2.4), and Cove's `defer` (7.12).

**Expressions and initializers:**

- C23's operators, the comma operator included;
- calls, whose argument list takes no trailing comma, as in C: `f(1,)` is an error;
- casts and compound literals;
- `sizeof` of a value or a type, and `alignof` of a type;
- `nullptr`, `true` and `false`;
- `__func__` (7.4);
- names only the C compiler knows, as `__builtin_expect` and `__LINE__` (2.4);
- brace lists with `.f =` and `[i] =` designators, nested ones, `{}` and `{0}`, each nested aggregate with its own braces (5.5).

**Nesting.** A token stands inside at most 10,000 levels of blocks, statements, parentheses, operators, declarators, types and brace lists; one deeper is an error. In a chain, as `a + b + c`, `a, b, c` or `else if`, each link is a level. C23 5.2.4.1 asks a compiler for 63 nested parentheses and 127 nested blocks, and the C compiler has limits of its own, as clang's 256 nested brackets.

**Conversions.** A value converted as if by assignment, as an initializer or a brace list item, an argument for a parameter of the callee's prototype, the value of `return`, the right operand of `=`, a value of `return a, b;` or a destructured element or target (6.2, 6.3), converts as C23 6.5.17.2 allows. Where the value, after array and function decay, or the type it converts to is a structure or union, the other must be a compatible structure or union, qualifiers aside, and anything else is an error at the value, at the `=` of an assignment: `cannot convert 'struct B' to 'struct A': a structure or union converts only to and from a compatible structure or union (C23 6.5.17.2)`. An argument for a parameter whose type is a union a C header declares with `transparent_union`, as glibc's `__SOCKADDR_ARG` under `-D_GNU_SOURCE`, a GNU extension clang accepts, may also be a value that converts as if by assignment to the type of one of the union's own members, a member flattened from an anonymous one aside, as clang takes it. With `typedef union { int *ints; struct Wrap wrap; } Target __attribute__((transparent_union));` and `int f(Target t);`, `f(&i)` and `f(w)`, `w` a `struct Wrap`, are valid, and `f(o)`, `o` a `struct Other`, is an error: `cannot convert 'struct Other' to 'Target': a transparent union parameter takes the union or a value that converts to one of its members' types, where a structure or union converts only to and from a compatible one, a pointer only to 'void *' or a pointer to a compatible type, a matrix only to and from its own type and a vector only to a vector of its lane count and type (C23 6.5.17.2, spec 7.1, 7.11, 7.17)`. A pointer for a pointer member is judged as at a pointer parameter, also in each copy of a generic function (8.4): by the rule for pointers below, 7.17's matrix rule and 7.11's lane rule. A qualifier that the member's pointee lacks is the C compiler's to report. Only an argument takes a member's value: `Target t = &i;` is an error. Where Cove cannot tell the value's type (2.4), a warning gives the reason and the C compiler judges the conversion. Every conversion that neither this paragraph nor the ones below judge, as one between two numbers, and a `return` with a value in a `void` function, is the C compiler's to judge, which reports it at its Cove line.

A pointer to an instance of a generic struct converts, as if by assignment, only to a pointer to that instance, through as many pointers as both have: `Pool<int> *` to `Pool<int, uint64_t> *` is an error at the value, though C only warns (8.2, 8.3).

A pointer converts, as if by assignment, only to a pointer whose pointee has every qualifier of its own pointee, `atomic` aside (C23 6.5.17.2). With a `const P c`, `int *p = &c.x;` is an error at the value, though C compilers only warn: `cannot convert 'const int *' to 'int *': the conversion discards a qualifier of the type pointed to, which only a cast may do`. A cast converts it: `int *p = (int *)&c.x;`. Where the types pointed to are not compatible either, the error for that comes instead (below). The qualifiers of an array are its elements' (C23 6.7.4.1), so a `const int[2][3]` does not convert to an `int (*)[3]`. The rule reads the first pointer level only: `const int **` to `int **` is the C compiler's to judge, and so is a pointee whose type Cove cannot tell (2.4).

A pointer and a number do not convert to each other as if by assignment (C23 6.5.17.2). A number is a value of any arithmetic type, `bool` and enums included, and a pointer includes a function pointer and `nullptr`. There are two exceptions:

- A null pointer constant, such as `0`, `NULL` or `nullptr`, converts to a pointer.
- A pointer converts to `bool`.

Any other such conversion is an error at the value. With an `int n` and an `int *p`, `p = n` gives `cannot convert 'int' to 'int *': only a pointer or a null pointer constant converts to a pointer without a cast, as in '(int *)n'`. `n = p` gives `cannot convert 'int *' to 'int': a pointer converts to no number but a 'bool' without a cast`. Where Cove cannot tell whether an integer is a null pointer constant, as with a header's `const` object, the C compiler judges the conversion.

A pointer converts, as if by assignment, only to `void *`, from `void *`, or to a pointer to a compatible type (C23 6.5.17.2, 6.2.7). Any other conversion between pointers is an error at the value, though C compilers only warn. With a `char *s`, `int *p = s;` gives `cannot convert 'char *' to 'int *': a pointer converts only to 'void *' or a pointer to a compatible type without a cast, as in '(int *)s'`. These follow from the rule:

- Integer types that differ in sign are not compatible, so a `char *` does not convert to an `unsigned char *`. Neither are `long` and `long long`.
- `int64_t *` converts to `long *` where the C library's `int64_t` is `long`, and a pointer to an enum to one to its underlying type.
- `void *` is an exception at the first pointer level only: `int **` does not convert to `void **`.
- Two function types are compatible only where their parameters are. A function that takes two `const int *` is no comparator for `qsort`.
- `atomic int *` and `int *` do not convert to each other.
- Pointers to vectors follow 7.11, which lets `long<2>` and `long long<2>` convert.

The message shows no cast where the conversion drops a qualifier too, as the cast would hide that. In a generic, a conversion whose pointees hold a type parameter is judged in each copy (8.4). The C compiler judges the qualifiers below the first pointer level, and a pointee whose type Cove cannot tell (2.4).

**Casts.** A cast's type is `void` or a scalar type and its operand a scalar (C23 6.5.5), and a cast to or from a structure or union otherwise is an error at the cast's `(`: `cannot cast 'struct A' to 'int': …`, also `(A)a` of a value of its own type, which clang accepts. A cast to a union from a value of one of its member types, `const`, `volatile` and `restrict` aside, a GNU extension clang accepts, stays allowed: `(U)i` with `union U { int i; float f; }`, but not `(U)e` of an enum `e` whose underlying type is `int`, nor a value for an `atomic int` member, as a value is never atomic. Between scalar types, a cast takes a number to a number, an integer, a pointer or `nullptr` to a pointer, a pointer to an integer, and `nullptr` to `bool`; any other is an error, as `(double)p` with an `int *p`. A cast between scalar and vector types keeps its meaning (7.11). A cast to a structure is an error whatever its operand, also one Cove cannot tell the type of, and so is a cast of a structure or union to a C type Cove does not model but knows by its spelling (2.4), as `_Float16`. Where Cove cannot tell whether a union takes the operand, a warning gives the operand's reason, and a cast of a structure or union to a type Cove cannot tell at all, as a `typeof` of a name only the C compiler knows, warns with that type's reason, unless a warning gave it already; the C compiler then judges the cast. Cove computes the length of a string literal without a prefix and the length a brace list gives an array of unknown length, 5 in `int a[] = { 1, [4] = 2 };` and in `(int[]){ 1, [4] = 2 }`. Where an array length Cove does not compute, as `int (*)[sizeof(int) - 1]`, or that of a list with an item that neither Cove nor libclang can count, as a macro for several items that calls a Cove function, or a member's type it cannot tell, keeps it from telling whether a member has the operand's type, a warning names the union and says so, and the C compiler judges the cast.

**Operands.** Which operands an operator takes, and the type it gives, are C's rules (C23 6.5), and Cove reports what breaks them, at the operator, with the operand types and C's clause:

| Written | Error |
| --- | --- |
| `d % 2` with a `double d` | `'%' takes two integers, not 'double' and 'int' (C23 6.5.6)` |
| `p + q` with an `int *p, *q` | `'+' takes two numbers, or a pointer and an integer, not 'int *' and 'int *' (C23 6.5.7)` |
| `*n` with an `int n` | `'*' takes a pointer, not 'int' (C23 6.5.4.2)` |
| `n[0]` with an `int n` | `'[]' takes a pointer or an array and an integer, or an integer after a vector or matrix, not 'int' and 'int' (C23 6.5.3.2)` |
| `if (a)` with a `struct A a` | `a condition takes a number or a pointer, not 'struct A' (C23 6.8.5, 6.8.6)` |
| `n->x` with an `int n` | `'->x' needs a pointer to a struct or union, but the operand has type 'int' (C23 6.5.3.4)` |

The rules hold for the prefix, postfix and binary operators, compound assignment, subscripts, `->`, and the conditions of `?:`, `if`, `switch`, `while`, `do` and `for`. An operator of 8.8's table with a struct operand calls the struct's impl instead (8.8). What clang accepts as an extension or with a warning is no error of Cove's: arithmetic on a `void *` or a function pointer, and `~` on a complex number. Two of clang's warnings are errors, under `==`, `!=`, `<`, `<=`, `>` and `>=`: a pointer beside an integer that is no null pointer constant, `'==' takes two numbers, two pointers to compatible types, or a pointer and a 'void *' or null pointer, not 'int *' and 'int'; cast one first, as in '(int *)3' (C23 6.5.10)`, as `c ? p : 5` is (4.1); and two pointers to types that are not compatible, qualifiers aside, such as an `int *` and a `float *`, or an `unsigned char *` and a `char *`. `==` and `!=` take a `void *` beside any pointer; the orderings do not (C23 6.5.9), so cast it first. In a generic, pointers whose pointees hold a type parameter are judged in each copy (8.4). `p == 0`, `p == NULL` and `p == nullptr` are valid, and so is a macro, an enumerator or a `constexpr` object of value 0. What clang refuses though C23 has it is one: `+=` and `-=` on an `atomic` pointer (C23 6.5.17.3).

**Written objects.** The left operand of an assignment and the operand of `++` and `--` must be a modifiable lvalue (C23 6.3.2.1): no value, array or function, and nothing `const`, nor a structure with a `const` member. With a `const int c`, `c = 1` is an error, `'=' cannot write to an object of type 'const int' (C23 6.5.17.1)`, and so are `f() = 1` and `(a + b)++`. `&` takes no value, bit-field or vector lane, and `sizeof` and `typeof` no bit-field.

**Inferred types.** `auto` takes the type of its initializer's value (C23 6.7.10), so an initializer that gives none is an error: a `void` value, a brace list, an expression that names the declared name itself, as `auto a = a;`, and a bit-field, as `auto q = f.a;`: `'q' takes its type from its initializer, which is a bit-field; write the type (C23 6.7.10)`. The value of a bit-field in an expression, `+f.a`, has a type.

An operand Cove cannot tell the type of is the C compiler's to judge. A macro may give an operator other operands than the source shows: with `#define AT(x) x[0]`, `AT(2 * p)` is `2 * p[0]`, which is valid. Where one may, Cove reports an error only if C has one in that operator, and leaves any other to the C compiler. An operator beside a macro whose expansion is not one operand has the type and the value C gives it: with `#define SUM 1 + 2`, `-SUM` is 1, and `(char)SUM` has the type `int`. What a macro expands to follows the rules for written objects: with `#define ZERO 0`, `ZERO = 1` is an error, `'=' cannot write to what 'ZERO' expands to (C23 6.5.17.1)`.

**Attributes:** C23's standard attributes in C23's places, with C23's `__name__` spellings of attribute names and prefixes; Cove's (`export`, `discardable`, `inline`, `test`, `bench`, `exact`, `cpu`, `commutative`, and `doc` and `optional` only in a doc statement, 2.8); and a compiler's, with its prefix, as `[[gnu::cold]]`, but `gnu::mode`, `gnu::transparent_union` and `gnu::cleanup`, and `gnu::vector_size` other than after a typedef's name (7.11).

**Not in Cove.** Each of these is an error that says what to write:

| C | Write instead |
| --- | --- |
| `#include`, `#include_next` | `import c "header.h";`, or `import name;` for a Cove module, at the top; a conditional include in a C header of your own, imported (2.4) |
| `#define`, `#undef`, `#pragma push_macro`, `#pragma pop_macro` | `constexpr`, an `enum`, an `inline` function, a generic, a `typedef`, a `-D` flag, or a C header (2.4) |
| `#line`, `#embed`, `#ident`, `#assert`, a null `#`, `_Pragma` | nothing for `#line`, which Cove writes itself; a C header for `#embed`; `#pragma` for `_Pragma`; none for the rest |
| a `#pragma` outside a function body | `[[gnu::packed]]` or `[[gnu::aligned(n)]]`; a flag in `cflags` (above) |
| `_Bool`, `_Alignas`, `_Alignof`, `_Static_assert`, `_Thread_local` | `bool`, `alignas`, `alignof`, `static_assert`, `thread_local` |
| `_Atomic`, `_Complex`, `_BitInt` | `atomic`, `complex`, `bitint` (below) |
| `__typeof__`, `__typeof_unqual__`, `__complex__`, `__auto_type`, `__alignof__`, `__inline__`, `__restrict__`, `__const__`, `__volatile__`, `__signed__`, `__thread`, `__int128_t`, `__uint128_t`, `__FUNCTION__`, `__PRETTY_FUNCTION__`, and their forms without the trailing `__` | `typeof`, `typeof_unqual`, `complex`, `auto`, `alignof`, `inline`, `restrict`, `const`, `volatile`, `signed`, `thread_local`, `int128_t`, `uint128_t`, `__func__` |
| `_Noreturn` | `[[noreturn]]` |
| `register` | nothing: delete it |
| `_Generic` | a function for the type, or a generic function (8) |
| `_Imaginary`, a complex integer type | a `complex` floating type |
| `_Decimal32`, `_Decimal64`, `_Decimal128` and their `df`, `dd`, `dl` literals | none in Cove; a C header may declare them |
| `__attribute__((…))`, `__declspec(…)` | `[[gnu::…]]`; none for `__declspec` |
| `[[gnu::mode]]`, `[[gnu::transparent_union]]` | the type it would give, as `int8_t`; a C header for a transparent union |
| `[[gnu::cleanup(f)]]` | `defer f(&x);` (7.12) |
| `[[gnu::vector_size(n)]]` but after a typedef's name | `float<4>` (7.11) |
| `__extension__`, `__label__`, `__real__`, `__imag__`, `__asm__` | nothing for `__extension__`; `creal`, `cimag`; none for `__label__`; a C header's `inline` function for `__asm__` |
| statement expressions `({ … })`, case ranges `case 1 ... 3:`, computed `goto *p` and `&&label`, `a ?: b`, range designators `[0 ... 9] =`, designators `x: 1` | an `inline` function or a generic; one `case` each; a `switch`; `a ? a : b`, or `a ?? b` for a pointer (4.4); each index; `.x = 1` |
| a K&R definition `int f(a) int a; { … }` | `int f(int a) { … }` |
| `auto int x;` | `int x;`, or `auto x = …;` |
| `int (x);`, a declarator name in parentheses | `int x;` |
| `alignas` on a function | none |
| a struct, union or enum defined in a type name or a parameter list, `sizeof(struct { int a; })` | a definition before it, named there |
| `alignof(x)` of a value | `alignof(typeof(x))` |
| a variable-length array, `[*]`, a variably modified type | a constant length, an allocation, or a pointer parameter (above) |
| a second file-scope declaration of a name, as a prototype before its definition | one declaration (above) |
| `int a, b;` and other declaration lists | one declarator per declaration (7.3) |
| `struct A { … } a;` | `struct A { … }` and `A a;` (7.2) |
| `typedef const struct A A;` at file scope | `typedef const struct A ConstA;` (below) |
| a brace list that leaves out a nested aggregate's braces | its braces, `{ { "one", 1 }, 2 }` (5.5) |
| `(alignas(16) int[4]){ … }` | a declared object, `alignas(16) int a[4] = { … };` |
| `'ab'`, `L'ab'`, a plain `'é'` | one character, a string, or `U'é'` |
| a universal character name of too few digits, as `'\u12'` | 4 hexadecimal digits after `\u`, 8 after `\U` |
| a number with another suffix or form, as `1.0f16`, `2.0i`, `1q`, `09`, `0x1.0`, `0xp1` | a cast, as `(_Float16)1.0`, or the number in C23's form |
| a digraph | the plain token |
| a character beyond ASCII or a universal character name in a name | an ASCII name |
| a backslash-newline outside a preprocessor line, a `//` comment ending in `\` | one line; no `\` |
| an attribute without a prefix that is neither C23's nor Cove's, as `[[noinline]]` | the prefix, `[[gnu::noinline]]` |

**Changed meanings:**

- **New keywords.** `import`, `export` (2.2), `impl`, `trait`, `compose`, `defer` (7.12), `self`, `Self`, `int128_t` and `uint128_t` (7.10), and `atomic`, `complex` and `bitint` (below) are keywords.
- **Tags.** A struct, union or enum tag declared in Cove, by a definition or by `struct Node;`, is a type name (`Node n;` means `struct Node n;`), but naming a tag, as in `struct stat st;`, does not make it one. The type name is the tag itself, so at file scope `typedef struct Node Node;` is allowed and adds nothing, and the same typedef with a qualifier or an attribute, as `typedef const struct Node Node;`, is an error: `'Node' names 'struct Node' itself, so this typedef cannot give it 'const'; give the typedef another name (spec 7.1)`. An attribute belongs on the tag's definition. A tag's `[[export]]` name (3.6) may stand on any of its declarations, and two different ones are an error. In a block, and in a C header, such a typedef is a name of its own.
- **Must-use results.** A non-void result is must-use (6.1).
- **Operators.** `::` qualifies a name (2.5), and `??` and `?.` are null-safe access (4.4), where `?.` before a digit keeps its C meaning (`c?.5:1`).
- **Names.** A name declared in Cove has no `__`, while a C name may, as `__builtin_expect`.
- **Files.** A source file uses LF line endings, and a first line starting with `#!` is ignored (2.1).
- **Imports.** `import` comes only at the top.
- **Vectors.** `==` and `!=` on two vectors give one `bool` (7.11).
- **Matrices.** `*` between two matrices, or a matrix and a vector on either side, is the product (7.17).
- **C's lowercase spellings.** `atomic`, `complex` and `bitint` are C's `_Atomic`, `_Complex` and `_BitInt`, with C's meanings: `atomic int *p` is a pointer to an atomic `int` and `atomic(int *) p` an atomic pointer, `double complex` a complex type, and `bitint(24)` and `unsigned bitint(24)` bit-precise types, whose width is a decimal literal. An operator on an `atomic` object is sequentially consistent, as in C; another memory order is a call of `std::thread`'s functions, such as `thread::load(&n, thread::ACQUIRE)` ([std::thread](../std/thread.md)), or of the `_explicit` functions of `stdatomic.h`. Diagnostics and hover spell the types as Cove does, `atomic int *`, `int *atomic`, `double complex`, `bitint(24)`; mangled names join the same words, `atomic_int_ptr`, `double_complex`, `bitint24` (8.5); and the generated C spells them as C does. `complex.h`'s macro `complex` names the same type. A C name spelled `atomic`, `complex` or `bitint` cannot be named in Cove, as for every keyword.
- **Conditionals.** A file's `#if` lines are decided before Cove reads it, so code on a line the build skips is not checked (2.4).
- **Macros.** A function-like macro's call where only a type may come names one (2.4). A local, parameter, label or field does not have a macro's name (2.4). A member call that a function-like macro replaces is an error (2.4).
