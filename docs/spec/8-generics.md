# 8. Generics

A generic function or struct takes type parameters, and each use names its type arguments. Each list of type arguments gets its own copy in the generated C (8.5), so a generic costs what the same code written by hand for each type costs, and nothing at run time.

```cove
T max<T>(T a, T b, bool (*less)(T, T)) {
    return less(a, b) ? b : a;
}

struct Stack<T> {
    T items[4];
    size_t count;
}

Stack<int> s = {};
int m = max<int>(3, 5, less_int);
```

Type parameters may have trait bounds (8.7), and operator traits give a bounded `T` and structs C's operators (8.8). Impls on built-in and pointer types are in 3.8. Not part of Cove yet: integer parameters (`Array<T, 16>`) and specialisation beyond hiding single functions (8.6). A call may leave out a function's own type arguments, which its arguments decide (8.3); every other use writes them, up to the defaults of 8.2, so the rest can be added later without changing the meaning of existing code.

## 8.1 Generic functions

`<T, U>` after a function's name declares its type parameters, which are type names in its return type, parameters and body. A call may leave out the type arguments, which its arguments then decide: `max(a, b)` calls `max<int>` for two `int`s (8.3).

- A generic function is defined at file scope or in an impl (8.6), with its body; a declaration without a body, a block-scope declaration and a typedef are errors. It may be `static`. A function declared in a trait may have type parameters without a body (8.7).
- It may have a return type list (6.2), as may a function of a generic impl. It cannot have a named variadic parameter (7.6) yet, nor can a function of a generic impl.
- Its body is copied into every module that uses it (8.5), so it follows the rules of a copied body (7.5): no `static` local that is not `const`, and, unless the function is `static`, no use of a `static` function or variable of its module but a file-scope `constexpr` object its types header defines.
- A function name is either generic or not: another declaration of a generic function's name is an error.
- Its own type parameters may have defaults, as a struct's do (8.2), where it is declared at file scope or in an inherent impl. A call by name or through `.` may then stop its type arguments before them: with `size_t width<T, I = uint32_t>()`, `width<char>()` calls `width<char, uint32_t>()`.
- **`inline` on a parameter** whose type is a pointer to a function gives each function a call passes there a copy of the generic of its own (8.5), so the C compiler sees one function in each copy and can inline it, as C++ does for a lambda: `void sort_with<T>(Slice<T> items, inline int (*compare)(const T *, const T *))`. It is a hint, as on a function (7.5), and goes among the parameter's specifiers, of a generic function defined at file scope or in an impl, with type parameters of its own or of its impl. Anywhere else it is an error, as is `[[inline]]` before a parameter:

    | Source | Result |
    | --- | --- |
    | `void sort_with<T>(Slice<T> s, inline int (*compare)(const T *, const T *))` | accepted |
    | `int apply<T>(T x, inline int f)` | error: not a pointer to a function |
    | `int apply(int x, inline int (*f)(int))` | error: `apply` is not generic, so it has no copies |
    | `void each<T>(T *d, size_t n, int (*f)(inline int (*g)(int)))` | error: a parameter of a function pointer |
    | `int apply<T>(T x, [[inline]] int (*f)(T))` | error: write `inline` |

    A trait's function and a trait impl's function take none either, nor does a typedef or a block-scope declaration.

## 8.2 Generic structs

`<T, U>` after a struct's tag declares its type parameters, which are type names in its body: `struct Pair<A, B> { A first; B second; }`.

- A generic struct is defined at file scope, with its body. A union or enum cannot have type parameters.
- Its type parameters may have bounds, `struct Sorted<T: ops::Ord>`, checked at each instance (8.7).
- Its body cannot define a struct, union or enum, except an anonymous member (`union { T a; int b; };`): declare the type at file scope instead.
- Impls on a generic struct, for every instance or for one, are described in 8.6.
- **Defaults:** `= type` after a type parameter, and after its bounds, gives it a default, which a use that leaves the parameter out takes: with `struct Pool<T, I: Index = uint32_t>`, `Pool<int>` is `Pool<int, uint32_t>`. A generic function's own type parameters take defaults by the same rules (8.1).

    - Only a struct's type parameters, and a function's own where the function is declared at file scope or in an inherent impl, generic or not, take defaults. An impl's, a trait's, and those of a function declared in a trait or defined in a trait impl, take none (3.3, 8.6, 8.7). The operator traits of `std::ops` alone are declared with defaults, each of them `Self`, the first parameter's included: `trait Mul<Other = Self, Result = Self>` (8.8).
    - The first type parameter takes none, so a generic is still named, and a generic function still called, with at least one type argument (8.3). After a parameter with a default, every later one has one.
    - A default is a type an impl on one instance can name (8.6): a built-in type other than a bit-precise one (7.10), a struct, union or enum, an instance, a pointer to any of these, a Cove typedef of one or a C typedef of any type, qualifiers allowed. A header's macro that names such a type counts behind a typedef, `typedef MYINT M;`, but not written directly, and `typeof` in neither place. A `struct`, `union` or `enum` it spells by its tag is a Cove type the file sees by that name or a tag a C file or header declares, not the incomplete tag such a spelling declares elsewhere (2.4). It is read in its generic's module, once, whatever module uses it. It names no type parameter, its own generic's or an enclosing impl's, nor `Self`, and does not lead back to itself, directly or through other defaults and typedefs. A default that takes another default in error is an error too.
    - A default must be a usable type argument (8.3) and satisfy its parameter's bounds (8.7). Both are checked at the declaration, and the bounds again at each use that takes the default, as for any type argument. At the declaration, the other type parameters a bound names stand for themselves, so the default must satisfy the bound whatever they are: `struct Grid<T, X: Holder<T> = Stack<int>>`, with `impl<T> Holder<T> for Stack<T>`, is an error at `X`, `'struct Stack<int>' does not satisfy the bound 'Holder<T>' of type parameter 'X' of 'Grid': it implements 'Holder<int>' (spec 8.7)`.

    | Declaration | Result |
    | --- | --- |
    | `struct Pool<T, I: Index = uint32_t>` | accepted |
    | `struct Map<K, V, H = Hasher, A = Heap *>` | accepted: `Map<int, int>`, `Map<int, int, Mine>` and all four |
    | `T id<T, U = int>(T x)`, at file scope or in `impl Store` or `impl<T> Box<T>` | accepted |
    | `struct Pair<A, B = int, C>` | an error: `C` needs a default |
    | `struct Box<T = int>`, `T make<T = int>()` | an error: the first parameter takes no default |
    | `impl<T, I = int> Pool<T, I>`, `trait Tr<T, U = int>`, `int m<U, V = int>() const;` in a trait or a trait impl | an error: only a struct's or such a function's parameters take a default |
    | `struct Own<T, U = T *>`, `void g<T, U = T *>()` | an error: names a type parameter |
    | `struct Grid<T, X: Holder<T> = Stack<int>>` | an error: `Stack<int>` implements `Holder<int>`, not `Holder<T>` for every `T` |
    | `int f<U, V = Self *>()` in `impl Pool<int>` | an error: names `Self` |
    | `struct Loop<T, U = Loop<int> *>`, or `struct A<T, U = B<int> *>` beside `struct B<T, V = A<int> *>` | an error: leads back to itself, at each default of the cycle |
    | `struct Odd<T, U = typeof(1)>`, `struct Fn<T, U = int (*)(int)>` | an error: not a type an impl on one instance can name |
    | `struct Keyed<T, K: ops::Ord = Point>`, `Point` not `Ord` | an error at `K`, and again at each `Keyed<int>` |

- An instance is a struct like any other: its members are the generic's with the arguments put in, and `compose`, member promotion (5.2) and designated initializers (5.5) work on it.

## 8.3 Type arguments

A generic is named with its type arguments, as many as it has parameters, or fewer, down to those before the first default (8.2), for a struct and a function alike: `max<int>`, `Stack<Vec2>`, `geo::Pair<int, Stack<int>>`. Only a call may leave out a function's own type arguments, which it infers (**Inference** below). A non-generic name with type arguments is an error.

- The defaults fill the arguments a use leaves out. With `struct Pool<T, I = uint32_t>`, `Pool<int>` and `Pool<int, uint32_t>` are one type, which messages and the editor print with every argument, `Pool<int, unsigned int>`; with `size_t width<T, I = uint32_t>()`, `width<char>()` and `width<char, uint32_t>()` call one copy.

- After a type name, `<` always starts type arguments, since `<` cannot follow a type name in C. After a name in an expression, it starts them only when the name denotes a generic function or a trait, and no local declaration hides it: with `int max = 1;` in scope, `max < n` compares. A trait's arguments come before the `::` of a call through it, `Matrix<float>::determinant(&m)` (3.3, 3.4).
- A `>>` that ends two lists of type arguments closes both: `Stack<Stack<int>>`. Elsewhere `>>` is a shift.
- Typedefs are transparent: `Stack<size_t>` and `Stack<unsigned long>` are one type where `size_t` is `unsigned long`, and so are `Stack<Index>` and `Stack<int>` with `typedef int Index;`. Qualifiers count: `Stack<const int>` and `Stack<int>` are different types.
- A type argument may be any type that any module can spell and a copy can hold by value:

    | Type argument | Result |
    | --- | --- |
    | `int`, `const char *`, `size_t`, `FILE *`, `Vec2`, `geo::Vec2`, `Stack<int>`, `int (*)(int)`, a vector type such as `float<4>`, `Vec4` or `__m128` (7.11), a matrix type such as `float<4,4>` (7.17), a type parameter of the enclosing generic | accepted |
    | `void`, a function type | an error; a pointer to one is accepted |
    | an array type, or a type containing one | an error |
    | an incomplete struct, such as a declared but never defined `struct Fwd` or an opaque C struct | an error; a pointer to one is accepted |
    | a struct declared at block scope or without a tag (`typedef struct { … } P;`), even behind a pointer | an error |
    | `typeof(nullptr)`, or a C type the frontend cannot see | an error |

**Inference.** A call of a function with type parameters of its own may leave out all of its own type arguments, never some: `max(a, b)`, `box::max(a, b)`, `s.map(half)`, `Stack<int>::from(a, 3, f)`, `a.apply(half)` on a bounded `T` and `Mapper::apply(&n, half)`. The call's arguments decide them. A generic impl's parameters still come from the receiver, from the struct's arguments before `::` or from `Self`, and from their bounds (8.6), so `Stack::from(a, 3, f)` stays an error. The callee may be in parentheses, as in `(max)(1, 2)` (3.4). Any other use of a generic function, `&max` or `int (*f)(int) = id;`, writes its type arguments. Inference never looks at the type a result goes to.

- **Which arguments take part:** each argument written for a parameter, by position or by name (7.16). A parameter left out for its default (7.15) and the arguments of `...` take no part.
- **Matching:** each argument's type is matched with its parameter's declared type, the impl's parameters and a trait's `Self` put in, part by part: through pointers, function types with as many parameters, and instances of one generic struct. Where the parameter's type is one of the function's type parameters, the parameter gets the argument's type at that place without the qualifiers the parameter's type writes there. The argument's own qualifiers go first, as a value has none, and an array or a function becomes a pointer, except an array beside a `Slice<…>` parameter, which is matched by its element type (7.14). A container there is matched by the element type of the slice it gives, writable where it gives one that is. An argument decides by the type it has before the call converts it. Parts that differ in kind or shape decide nothing, and the call's check of its arguments then reports them, as for the call with its type arguments written.

    | Parameter type | Argument | Gives |
    | --- | --- | --- |
    | `T` | `const int n` | `T = int` |
    | `const T *` | `Item *` or `const Item *` | `T = Item` |
    | `T *` | `const Item *` | `T = const Item`, which 8.4's needs then check |
    | `Ref<T, I>` | `Ref<Item, uint32_t>` | `T = Item`, `I = unsigned int` |
    | `Slice<const T>` | `int arr[8]` | `T = int` |
    | `Slice<T>` | `const int arr[8]` | `T = const int` |
    | `Slice<T>` or `Slice<const T>` | `List<int> list` | `T = int` |
    | `Slice<T>` | `const List<int> list` or `Heap<int> heap` | `T = const int`, as their slices are read-only |
    | `Slice<T>` | a pointer to a container, `&list` with `List<int> list` | `T = int`; then the conversion error of 7.14, whose note shows `list[:]` |
    | `U (*f)(int)` | `half`, a `double (int)` | `U = double` |
    | `int (*)(const T *, const T *)` | `by_age`, an `int (const Person *, const Person *)` | `T = Person` |
    | `T *` | `5` | nothing |

- **Bounds:** after the arguments that are no constants and before the constants, each type parameter they decided gives, for each of its bounds `Tr<A…>`, the type arguments with which its type implements `Tr` (3.3), those of its impl or, for a type parameter, of its bound naming `Tr`. They are matched with `A…` as an argument's type is matched with its parameter's, until no more parameters are decided. A bound fills only the parameters still open: it never changes one decided already, nor clashes with it, and a bound the decided types then fail is reported as such (8.7), once, rather than as a clash between two arguments. With `trait Matrix<T> { T determinant() const; }` and `impl Matrix<double> for Mat3d`:

    | Call | Gives |
    | --- | --- |
    | `total(&m)`, `Mat3d m`, `T total<X: Matrix<T>, T>(const X *m)` | `X = double<3,3>` from argument 1, then `T = double` from its impl |
    | `scaled(&m, 2)`, `T scaled<X: Matrix<T>, T>(const X *m, T k)` | `T = double` from the impl; the constant 2, like `2.0f`, must then keep its value in `double` |
    | `scaled(&m, k)`, `float k` | `T = float` from argument 2; then the bound error `'double<3,3>' does not satisfy the bound 'Matrix<float>' of type parameter 'X' of 'scaled': it implements 'Matrix<double>' (spec 8.7)` |
    | `both(&a, &m)`, `Mat2f a`, `T both<X: Matrix<T>, Y: Matrix<T>, T>(const X *a, const Y *b)` | `T = float` from `X`'s impl; then the bound error for `Y`, which implements `Matrix<double>` |
    | `same(&p)`, `T same<X: Pair<T, T>, T>`, `impl Pair<int, long> for Point` | `T = int`; then `'struct Point' does not satisfy the bound 'Pair<int, int>' … it implements 'Pair<int, long>'` |
    | `total(m)` in `U outer<Y: Matrix<U>, U>(const Y *m)` | `X = Y`, then `T = U` from `Y`'s bound |

- **Constants decide last:** a constant argument decides a type parameter only where no other argument and no bound does, then by its own C type. A constant argument is, after parentheses and unary `+` and `-`, a literal (integer, floating, character, string, `true`, `false`, `nullptr`), or a constant Cove evaluates (7.13): an enumerator, a `constexpr` object, a macro or a macro's call with a value, and arithmetic and casts over them.

    | Call | Gives |
    | --- | --- |
    | `test::equal(n, 3)`, `size_t n` | `equal<unsigned long>`: `n` decides, 3 does not |
    | `max(l, 2)`, `long l` | `max<long>` |
    | `max(1, 2)` | `max<int>`: only constants, so their types decide |
    | `max(1, 2L)` | an error: the two constants give different types |
    | `box::max("pear", "apple", less_str)`, `bool less_str(const char *, const char *)` | `max<const char *>`: `less_str` decides |
    | `same(s, "abc")`, `Str s`, `bool same<T>(T a, T b)` | `same<Str>`: `s` decides, and the literal converts to `Str` (7.7) |

- **Compared texts:** a string literal given for a type parameter whose values the function compares is an error, as its address says nothing about its text. The call is one where all of these hold:

    - an argument is a string literal, in parentheses or not, or a `?:` with an unprefixed string literal as a branch;
    - its parameter's type is the type parameter itself, `T` or `const T`, not `T *` or `Slice<T>`;
    - `T` has the bound `ops::Eq` or `ops::Ord` (8.8);
    - `T` is inferred as a pointer to the literal's character type, qualifiers aside, from the literal or from another argument.

    With `bool same<T: ops::Eq>(T a, T b)` and `const char *s, *t`, the calls `same("a", "b")` and `same(s, "a")` are errors. Two variables, `same(s, t)`, compare their addresses, as in C. So does a call with its type arguments written, `same<const char *>(s, "a")`, and `same<Str>("a", "b")` compares the texts.

- **Defaults:** a type parameter no argument decides takes its default (8.2): `arena.ref(p)` with `Ref<T, I> ref<T, I: Index = uint32_t>(const T *p)` calls `ref<Item, uint32_t>` for an `Item *p`.
- **The call:** an inferred call is the call with its type arguments written, with the same bounds (8.7), the same needs of its copies (8.4), the same copy and C name (8.5) and the same check and conversions of its arguments, with one rule more. A constant argument that decides no type parameter, where its parameter's type is a type parameter the other arguments decide, must keep its value in the type they chose, as the argument of an `[[exact]]` parameter must (7.13). So `max(u, -1)` with an `unsigned int u` is an error, while `max<unsigned int>(u, -1)` converts `-1` as C does. A constant for a parameter whose type only contains the type parameter, as `0` for `T *p`, converts as C does. The error is 7.13's, naming `its parameter`, followed by the type inferred, where it came from and the call to write. It came from an argument, or, for a type parameter a bound decided, from the decided type, which the ending names with the parameter it is the type of and the arguments it implements the bound's trait with:

    ```text
    main.cove:9:24: error: argument 2 of 'max' is the constant -1, which its parameter of type 'unsigned int' does not hold exactly on every 64-bit target; 'T' of 'max' is 'unsigned int', from argument 1, so the constant must keep its value; write 'max<unsigned int>(…)' to convert it as C does (spec 7.13)
    ```

- **Errors:** a call that cannot be inferred gets one error, the first that applies, which shows the call with its type arguments written, each spelled as found, its default, or `int`:

    | Case | Where | Message |
    | --- | --- | --- |
    | two arguments give one parameter different types, qualifiers counted | the second argument | `cannot infer type parameter 'T' of 'max': argument 1 gives 'int' and argument 2 gives 'long'; write the type arguments after its name, as in 'max<int>(…)' (spec 8.3)` |
    | no argument decides a parameter without a default | the function's name | `cannot infer type parameter 'T' of 'make': no argument decides it, and it has no default; write the type arguments after its name, as in 'make<int>(…)' (spec 8.3)` |
    | the same, where the call is right once the `&` before an object given for a pointer is added, as `swap(a, b)` with `void swap<T>(T *a, T *b)` | the function's name | `cannot infer type parameter 'T' of 'swap': no argument decides it, and it has no default; where the parameter is a pointer, pass '&a' and '&b' (spec 8.3)` |
    | no argument decides a parameter that a bound's arguments name, and the type of the bound's parameter does not implement the trait | the function's name | `cannot infer type parameter 'T' of 'total': no argument decides it, and 'struct P', the type of 'X', does not implement trait 'Matrix'; write the type arguments after its name, as in 'total<struct P, int>(…)' (spec 8.3)` |
    | the same, and the type implements the trait with arguments the bound's do not match | the function's name | `cannot infer type parameter 'T' of 'pointed': no argument decides it, and 'struct Stack<int>', the type of 'S', implements 'Holder<int>', which does not match 'Holder<T *>'; write the type arguments after its name, as in 'pointed<struct Stack<int>, int>(…)' (spec 8.3)` |
    | the same, and the question of whether the type implements the trait was answered no for a reason, such as a cut-off (8.6) | the function's name | `cannot infer type parameter 'M' of 'f': no argument decides it, and whether 'struct Keyed<struct Plain>' implements trait 'Measure' depends on itself; write the type arguments after its name, as in 'f<struct Keyed<struct Plain>, int>(…)' (spec 8.3)` |
    | the type found cannot be a type argument | the argument that gave it | `cannot infer type parameter 'T' of 'first': argument 1 gives 'int[4]', which cannot be a type argument: an array type cannot be copied; write the type arguments after its name, as in 'first<int>(…)' (spec 8.3)` |
    | a string literal is given for a parameter that compares its address (**Compared texts**) | the first literal of the first such type parameter | `argument 1 of 'compare' passes a text in quotes, but 'T' is 'char *', which 'Ord' compares by address; to compare texts, write 'ops::compare<Str>("b", "a")' (spec 8.3)` |
    | the same, where another argument is no string literal, or the call spans lines | the same | `argument 1 of 'same' passes a text in quotes, but 'T' is 'char *', which 'Eq' compares by address; to compare texts, write 'same<Str>(…)', with 'string::view(s)' for a C string 's' given as a 'Str' (spec 8.3)` |

    The call to write is left out, from `; to compare texts` on, where it might not compile or might still compare an address: for a prefixed literal, `L"a"`; where `T` has a bound other than `Eq` and `Ord`, or another of the function's own type parameters has a bound; where a parameter's type holds `T` inside another type, as `Slice<const T>` does; where another type parameter's type is not built in, a type parameter, or a pointer to one of these; where the callee spans lines; and in a module where `Str` names something else than std::string's, a C name included, or is ambiguous.

    A named argument is spelled `argument '.value'`. So `show()`, with `void show<T>(const T *p = nullptr)`, is the second error, since a parameter left out decides nothing, and a `?:` of two arrays, which is a pointer, decides nothing for a `Slice<…>` parameter.

## 8.4 Checking generic bodies

A generic body is checked once, with each type parameter standing for every type at once, not once per copy. With no bounds, a body may do with a value of type `T` only what works for every type: copy it, assign it with `=`, take its address, take its size and alignment, pass it and return it. An operand whose own type is `T` is checked; a pointer to `T` has every operation of a pointer, except as the operand of `_Generic`: a selection on a type that holds a `T`, or with one among its association types, is an error.

With `T a, b` and `T *p`:

| Allowed | Error |
| --- | --- |
| `T c = a;` `c = b;` `T *q = &a;` | `a + b`, `a < b`, `a == b`, `a && b`, `!a`, `-a`, `~a`, `*a`, `a++`, `++a`, `a += b` |
| `sizeof(T)`, `sizeof a`, `alignof(T)` | `a[0]`, `a()`, `(int)a`, `a.x`, `p->x`, `p.x` |
| `f(a)` for a parameter of type `T`, `return a;` | `if (a)`, `while (a)`, `a ? x : y`, `switch (a)`, `_Generic(a, …)`, `_Generic(p, …)`, `_Generic(0, T: …)` |
| `(void)a;` `(T){0}` `*p` `p[1]` `p + 1` `p == q` `c ? a : b` | `T z = 0;`, `int n = a;`, `return 0;` in a function returning `T`, `c ? a : 0` |
| `max<T>(a, b, less)`, `Stack<T> s;`, `push<T>(&s, a)` | |

A type parameter converts only to and from itself: initializing, assigning, passing, returning or choosing between a `T` and a value of another type is an error, also for a value of `return a, b;` and an element or target of a destructuring (6.2, 6.3): with `(T, int) pair<T>(T x)`, `T e, int n = pair<T>(x);` is allowed and `int a, int n = pair<T>(x);` is an error. A conversion through pointers is judged in each copy (below), but for a pointee's lost qualifier (7.1). That one is judged in the body as written, whatever the type arguments: with `const T *a`, `T *b = a;` and `void *v = a;` are errors. A structure or union converts only to a compatible one in a body too, with its type arguments as written (7.1): with `Box<T> b`, `Box<int> c = b;` is an error, as the two are compatible only in the copy for `int`.

**What a body needs of its arguments.** A type argument keeps its qualifiers (8.3), so in a copy `T` is its argument as given, `const int` included. Checking a body once also records what its copies need of each argument where C rejects a qualified one:

| The body, with `T a, b; T *p;` | Need of `T`'s argument |
| --- | --- |
| `a = b`, `*p = b`, `p[i] = b`, `s = t` with `Box<T> s, t`, or a target of `a, n = f();`: an assignment to a value holding a `T` by value, not under `const` | modifiable: not `const`, nor a struct or union with a `const` member at any depth |
| `free(p)`, `memcpy(p, q, n)`, `void *v = p;`, `return p;` in a function returning `void *`: a `T *` converted to a pointer to another type | no qualifier that type's pointee lacks, `atomic` apart, which C converts to `void *` and an error for any other pointee (7.1): `void *` takes none, `const void *` takes `const` |
| `float *f = p;`, `T *q = f;` with `float *f`, `void **v = &p;`, `float<3> *w = p;`: a conversion as if by assignment whose types hold a type parameter behind a pointer | an argument with which the conversion keeps the rules of 7.1, 7.11 and 7.17: a pointer converts only to one to a compatible type, a vector converts only to a vector of its lane count and type, a matrix only to and from its own type, and to and from `void *` one level deep |
| `p == q`, `p < q`, `p - q` with a `U *q` of another type, `int *` or `Box<int> *` for a `Box<T> *`: a comparison or difference of pointers whose pointees hold a type parameter | an argument with which the two pointees are compatible, as 7.1 asks outside a generic: with `bool eq<T>(T *a, int *b) { return a == b; }` a `long *` is an error, `'main::eq<long>' cannot be copied: it applies '==' to 'long *' and 'int *', pointers to incompatible types; cast one first (spec 7.1)`, and `(int *)a == b` needs nothing |
| `a.show()` with `show` not const on a receiver that is an lvalue, `a.swap_with(&b)` with a `Self *other` parameter (8.7) | no qualifier: the impl's `Self` is the type without qualifiers |
| `a.area()` with a const `area`, `a.near(&b)` with a `const Self *other` parameter (8.7), where the copy calls an impl's function | no qualifier but `const` |
| `static_assert(sizeof(T) > 0, "…");`: a `static_assert` whose condition Cove can value in the copy (below) | an argument with which the condition is not 0 |

Reading, initializing (`T c = a;`), taking the address, passing and returning need nothing, and an explicit cast converts with C's meaning and needs nothing. Each use of a generic whose type arguments hold no type parameter, wherever it is written, is checked against the copies it makes, as 8.5 prints them: through the function that hides a generic impl's function (8.6) and the impls that bound calls and operators call (8.7, 8.8). A need its argument breaks is an error at the use, with a note for each use on the way and one at the line with the need. With `ro`, a `Slice<const int>` of a `Slice<T>` whose `sort` calls `sort::sort<T>`, `ro.sort()` reports, `<std>` standing for the library's directory and `…` for a line and column in it:

```text
main.cove:10:8: error: 'Slice<const int>::sort' cannot be copied: it assigns to a 'const int', which is const (spec 8.4)
main.cove:5:44: note: through 'std::sort::sort<const int>', used here
<std>/std/sort.cove:…: note: through 'std::sort::sort_with<const int>', used here
<std>/std/sort.cove:…: note: through 'std::sort::_swap<const int>', used here
<std>/std/sort.cove:…: note: 'std::sort::_swap<const int>' assigns here
```

With `T first<T>(const T *p) { return *p; }`, `void peek<T>(T *p) { const void *q = p; (void)q; }`, `void copy_box<T>(Box<T> *a, const Box<T> *b) { *a = *b; }`, `void zero<T>(T *p) { float *f = p; *f = 0; }`, `void narrow<T>(T *p) { float<3> *q = p; (void)q; }` and `struct C { const int k; }`:

| Use | Result |
| --- | --- |
| `first<const int>(&n)` | allowed: reading needs nothing |
| `peek<const int>(&n)` | allowed: `const void *` keeps `const` |
| `copy_box<C>(&d, &e)` | an error: `struct C` has a `const` member |
| `zero<float>(&x)` | allowed: a `float *` to a `float *` |
| `zero<int>(&n)` | an error: `'main::zero<int>' cannot be copied: it converts a 'int *' to a 'float *', and a pointer converts only to 'void *' or a pointer to a compatible type without a cast (C23 6.5.17.2)` |
| `zero<float<4,4>>(&m)` | an error: `'main::zero<float<4,4>>' cannot be copied: it converts a 'float<4,4> *' to a 'float *', and a matrix converts only to and from its own type (spec 7.17)` |
| `narrow<float<4>>(&v)` | an error: `… it converts a 'float<4> *' to a 'float<3> *', and a vector converts only to a vector of its lane count (spec 7.11)` |

**A `static_assert` in a body.** The C compiler checks a body's `static_assert` in each copy. Cove judges it too, for each use, and reports one whose condition is 0 as it reports any other need. Cove computes no sizes, so in such a condition it knows of a `sizeof` only whether it is 0. These types have size 0:

| Type | Size 0 when |
| --- | --- |
| an array | its length is 0 or not given, as in a last member `int f[]`, or its element has size 0 |
| a struct or union that Cove defines, an instance included | every member has size 0, and every unnamed bit-field has width 0 |
| a struct or union that a C header defines | clang gives its definition the size 0 |
| any `atomic` type | never: clang gives it at least a byte |
| any other type | never |

An alignment does not matter, and a typedef has the size of its type. The rest of a condition has the values of [7.13](7-13-exact-parameters.md), so one that needs any other size, divides by 0, or holds a `?:` has no value Cove knows. `sizeof(A) > 0 && sizeof(B) > 0` is 0 when `A` has size 0, and has no value Cove knows when only `B` has. Nor has one that depends on the size of an array whose length Cove does not compute, unless the array's element has size 0. The C compiler alone checks such a condition, when the copy is compiled, and its error names the generic's line. With `struct Empty {}`, `size_t bytes<T>() { static_assert(sizeof(T) > 0); return sizeof(T); }` and `size_t small<T>() { static_assert(sizeof(T) <= 4); return sizeof(T); }`:

| Use | Result |
| --- | --- |
| `bytes<int>()` | allowed |
| `bytes<Empty>()` | an error: `'main::bytes<struct Empty>' cannot be copied: it fails a 'static_assert' (spec 8.4)` |
| `small<long>()` | the C compiler's error, in the copy |

A message is part of the error, as written. `List` of `std::list` asserts where it grows, so with `List<Empty> l = {};`, `(void)l.push((Empty){});` reports:

```text
main.cove:7:13: error: 'List<struct Empty>::push' cannot be copied: it fails a 'static_assert', "an element's size must not be 0" (spec 8.4)
<std>/std/list.cove:…: note: through 'List<struct Empty>::grow_for', used here
<std>/std/list.cove:…: note: through 'List<struct Empty>::reserve', used here
<std>/std/list.cove:…: note: 'List<struct Empty>::reserve' asserts here
```

A bound adds what its trait declares: its methods (8.7) and, for an operator trait, its operators (8.8).

**A real floating `T`.** The bound `ops::Float` (8.8) makes `T` a real floating type, which every copy, for `float` or `double`, compiles as C does. It adds `+`, `-`, `*`, `/`, their compound assignments and the comparisons with another `T` or a number literal, which becomes a `T` as below, `+`, `-`, `*` and `/` also with a vector or matrix of `T`; unary `-` and `+`; and casts to and from any arithmetic type; `T<4>` is a vector of `T` lanes (7.11) and `T<4,4>` a matrix of `T` elements (7.17). With `T: ops::Float`, `T a, b` and `T *p`:

| Allowed | Error |
| --- | --- |
| `a + b`, `a * 2`, `a < b`, `-a`, `a += b`, `(T)n`, `(int)a`, `T z = 0;`, `T<4> v;`, `T<4,4> m;` | `a % b`, `!a`, `~a`, `a++`, `a && b`, `a << 1`, `if (a)`, `a ? x : y`, `a[0]`, `a + p`, `(T)p` |

An error names the operation and what the bound adds: `'%' is not available for type parameter 'T'; its bound 'ops::Float' adds '+', '-', '*', '/', their compound assignments and the comparisons with another 'T' or a number literal, '+', '-', '*' and '/' also with a vector or matrix of 'T', unary '-' and '+', and casts to and from any arithmetic type (spec 8.4)`.

The rule that a type parameter converts only to and from itself holds for a real floating `T` too, with one exception: a number literal, under parentheses and unary `-` and `+`, but for an unsigned one under `-`, which C negates modulo its range, becomes a `T` wherever it converts to one, as the operand beside a `T` of a binary operator, a compound assignment or a `?:`, an initializer, an argument or a returned value. `float`, which `T` may be, must hold it: an integer literal exactly, and a floating literal finite, and nonzero unless it is zero. A copy for `float` prints a floating literal with the suffix `f`: `x * 0.5` is `x * 0.5f` there and `x * 0.5` in the copy for `double`.

| Value converted to `T` | Result |
| --- | --- |
| `0`, `2`, `-1`, `0.5`, `0.1`, `1e10`, `(0.5)`, `0.5f`, `2u` | a `T` |
| `16777217` | an error: `the literal '16777217' cannot be a 'T': 'T' may be 'float', which does not hold it exactly (spec 8.4)` |
| `1e300`, `1e-50` | an error: `the literal '1e300' cannot be a 'T': 'T' may be 'float', where it would be infinite or zero (spec 8.4)` |
| `1.0L`, `'a'`, `-2u`, `n`, a `constexpr double k`, `1.0 / 3.0`, `2 * 3` | an error: `cannot convert 'double' to 'T': a type parameter converts only to and from itself; a number literal becomes a 'T' bounded by 'ops::Float', and a cast converts any other arithmetic value, as in '(T)x' (spec 8.4)`, naming the value's type |

`0.1` becomes a `T`, as `float x = 0.1;` rounds it in C; only an `[[exact]]` parameter and a default judge its exactness (7.13).

## 8.5 Lowering

- **A generic function** becomes a `[[maybe_unused]] static` copy for each list of type arguments, in the `.c` file of each module that uses it: its prototype after the module's declarations and before its code, or, when one of the declarations calls it (7.4), before that declaration, its definition after the code. Its prototype and its definition each get, for the names the body spells, those their macros' expansions use and those a `##` forms from a call the body spells, the macros its generic's module has in its `.c`, each undefined and defined again around them where the module has another, and the file's own restored after (2.4): so the macros of the module's headers do not reach a copy of another module's generic, which means what its generic's module checked. Where a `##` takes its operands from another macro's expansion, as `CAT` in `#define BASE_OF CAT(BA, SE)`, Cove cannot tell the names it forms, and each call that copies the function warns: `Cove cannot tell which names 'CAT' forms with '##' in the expansion of 'BASE_OF', so a macro of this module's C file spelled so may reach the copy of 'lib::pick<int>'`; so does a header declaration or type that spells such a macro. Each module has its own copies, so the C compiler can inline them without link-time optimization, and adding a use compiles only that module again. A generic function or method written `inline` has `static inline` copies, a hint to the C compiler as in 7.5. The address of a copy, `&max<int>`, can therefore differ between modules, and names the shared copy, not one a call makes for the function it passes to an `inline` parameter (**Inline parameters** below). A module that declares only generics has no `.c` file of its own. A copy that calls a function of its generic's module includes that module's header, even in a module that does not import it. A call that `[[inline]]` forces calls a copy of its own, `[[gnu::always_inline, maybe_unused]] static inline`, named after the copy with `__always_inline__` appended: `box__max__int__always_inline__` (7.5). It is printed, guarded and, for several results, given its struct as any copy is, under that name.
- **Inline parameters:** a call whose argument for an `inline` parameter (8.1) names a function calls a copy of its own for that function. An argument names a function when, without parentheses and one unary `&`, it is the name of a Cove function, of a copy of a generic function (`less<T>`) or of a C function, or, in a copy, an `inline` parameter whose argument named one. The copy's C name is the usual one followed, for each `inline` parameter in order, by `__fn__` and the C name of the function, or by `__fn__` alone where the argument names none, then by `__always_inline__` for a forced call. The copy's body is the generic's: it still calls through the parameter, and as every call of the copy passes the same function, the C compiler replaces the parameter with it and can inline it. Any other argument, such as a variable, calls the shared copy, which keeps its usual name and is still correct, only not specialised for one function. A mock of the generic (7.9) replaces every copy for its type arguments. In module `main`, with `sort_with<T>(Slice<T> items, inline int (*compare)(const T *, const T *))` in `std::sort`:

    | Call | Copy called |
    | --- | --- |
    | `sort::sort_with<int>(a, by_age)` | `std__sort__sort_with__int__fn__main__by_age` |
    | `sort::sort_with<int>(a, &by_name)` | `std__sort__sort_with__int__fn__main__by_name` |
    | `sort::sort_with<int>(a, pick)`, `pick` a variable | `std__sort__sort_with__int` |
    | `_quicksort<T>(items.data, items.len, nullptr, limit, compare)` in the copy for `by_age` | `std__sort___quicksort__int__fn__main__by_age` |
    | `sort_with<T>(items, less<T>)` in the copy of `sort<int>` | `std__sort__sort_with__int__fn__std__sort__less__int` |

- **Several results:** a copy of a function with a return type list (6.2) returns a struct of its own, named after the copy: in module `box`, the copy of `(T, bool) first<T>(…)` for `int` returns `struct box__first__int__ret { int _0; bool _1; }`, and `pop` of `impl<T> Vec<T>` on a `Vec<int>` returns `struct box__Vec__pop__int__ret`. The struct is defined just before the copy's prototype, and both are skipped where `<copy name>__copy__` is already defined (see **Copies in headers**), so a translation unit defines the struct once.
- **A generic struct** becomes one struct per list of type arguments, defined in each generated file whose text spells it, a types header, a module header or a `.c` file, with the instances its definition spells, after those it uses by value, and forward-declared there. Each definition is guarded by `#ifndef <instance name>__instance__`, so a translation unit defines it once, and two definitions in two translation units are one C type (C23 6.2.7). So a new instance compiles again only the modules whose files spell it.
- **Names:** the C name of a copy or an instance is the generic's (3.6), its `[[export]]` name if it has one, `__`, and each argument's mangled form, joined by `__`. A builtin is its spelling with spaces as `_`; a vector its lane type's form, `_x` and its lane count, `float_x4`, `float_x3` (7.11); a matrix its element type's form, `_x`, its column count, `x` and its row count, `float_x3x4` (7.17); a Cove struct, union or enum its C name; an instance its C name, and `_end` inside another form, so a `_ptr` after it applies to the instance: `Box<P> *` is `…Box__P_end_ptr` and `Box<P *>` is `…Box__P_ptr`; a C tag its tag name, or its typedef name if it has no tag; a pointer its pointee's form, `_ptr`, and `_const`, `_volatile`, `_restrict` or `_atomic` for its own qualifiers; any other qualified type its form after `const_`, `volatile_`, `restrict_` or `atomic_`; a function type `fn_`, its parameters' forms joined by `_and_` (`void` for none, then `_va` if variadic), `_to_`, its result's form and `_end`, which keeps `int (*)(long, long)` apart from `int (*)(long long)` and `int *(*)(int)` from `int (**)(int)`. As in C, the own qualifiers of a function's result and parameters are not part of its type, also where a type argument puts them there, so `void (*)(const int)` is `void (*)(int)` and `const int (*)(void)` is `int (*)(void)`. In module `box`, with `Vec2` from module `main`:

    | Use | C name |
    | --- | --- |
    | `max<int>` | `box__max__int` |
    | `max<Vec4>` | `box__max__float_x4` |
    | `max<Mat4>` | `box__max__float_x4x4` |
    | `max<size_t>` (LP64) | `box__max__unsigned_long` |
    | `max<const char *>` | `box__max__const_char_ptr` |
    | `max<char *const>` | `box__max__char_ptr_const` |
    | `Stack<Vec2>` | `struct box__Stack__main__Vec2` |
    | `Pair<int, Pair<int, double>>` | `struct box__Pair__int__box__Pair__int__double_end` |
    | `max<Stack<int> *>`, `max<Stack<int *>>` | `box__max__box__Stack__int_end_ptr`, `box__max__box__Stack__int_ptr_end` |
    | `Stack<FILE *>` (glibc) | `struct box__Stack___IO_FILE_ptr` |
    | `Stack<int (*)(int)>` | `struct box__Stack__fn_int_to_int_end_ptr` |
    | `Pool<int>`, with `struct Pool<T, I = uint32_t>` | `struct box__Pool__int__unsigned_int` |
    | `width<char>`, with `size_t width<T, I = uint32_t>()` | `box__width__char__unsigned_int` |

    Two names that clash, which only a type or module named like part of a mangled form can cause (a C tag `int_ptr`, a struct `and_x` or `P_end`), are reported by the C compiler for instances and copies, and by Cove for the functions of two impls in one module whose types share a form (3.8), as an `f` of `impl Box<P> *` and one of `impl Box<P_end *>` do, `the C symbol name … of function 'struct Box<struct P_end *>::f' collides with function 'struct Box<struct P> *::f'` (3.6).

- **Spelling:** in a copy or an instance, `T` prints as its argument, made from the argument's type, so a typedef prints as what it names: bare for an unqualified builtin, struct, union or enum, else as `typeof(<type name>)`, which keeps declarators right for pointers and function pointers:

    | `T` is | `T x;` | `const T x;` |
    | --- | --- | --- |
    | `int` | `int x;` | `const int x;` |
    | `Vec2` | `struct main__Vec2 x;` | `const struct main__Vec2 x;` |
    | `size_t` (LP64) | `unsigned long x;` | `const unsigned long x;` |
    | `const char *` | `typeof(const char *) x;` | `const typeof(const char *) x;` |
    | `int (*)(int)` | `typeof(int (*)(int)) x;` | `const typeof(int (*)(int)) x;` |
    | `Vec4` | `typeof(float __attribute__((vector_size(4 * sizeof(float))))) x;` | `const typeof(float __attribute__((vector_size(4 * sizeof(float))))) x;` |

- **Termination:** a generic whose copies need ever deeper type arguments, as `grow<T>` calling `grow<T *>`, would never finish. A type argument may nest at most 32 levels of pointers, function types and instances; past that, the build stops with an error at the generic. The error names the generic that recurs without end. On the chain of copies and instances that led to the one too deep, a generic recurs without end from one of its copies to its last one there when the uses and members between them, made again from the last copy, make new copies of it until one passes the limit, and, where the types they write decide those copies, nest one of its type parameters ever deeper. Of these generics, the one whose last copy is nearest the copy too deep is named; with none, the generic of the copy too deep. So with `e<T>` calling `x<T, char>` and `e<T *>`, and `x<A, B>` calling `g<B **>` and `x<B, A>`, the error names `e`: `x` only swaps its arguments.
- **Copies in headers:** an exported `inline` function's copy, or an `[[inline]]` callee's, is in its module's header (7.5) and may call generic functions. That header then also holds the copies they call, prototypes before the inline copies and definitions after them. Each copy's prototype is wrapped in `#ifndef <copy name>__copy__`, `#endif`, and its definition in `#ifndef <copy name>__copy__`, `#define <copy name>__copy__`, `#endif`, in headers and `.c` files alike, so a `.c` file that includes such a header and uses the same copy defines it once.

## 8.6 Generic impls

An impl of a generic struct is either generic, for every instance, or for one instance. An impl may also be generic over a family of vector or matrix types, for each of its `float` and `double` members.

```cove
impl<T> Stack<T> {
    static Stack<T> new() {
        Stack<T> s = {};

        return s;
    }

    void push(T x) {
        self.items[self.count++] = x;
    }

    Stack<U> map<U>(U (*f)(T)) {
        …
    }
}

impl Stack<int> {    // one instance
    int total() {
        …
    }
}

impl Show for Stack<int> {    // a trait impl on one instance
    void show() {
        …
    }
}

Stack<int> s = Stack<int>::new();
s.push(3);
Stack<double> h = s.map<double>(half);
```

- **A generic impl** is written `impl<T, U> S<T, U>`, with the struct's type parameters in order, each once, then only parameters their bounds decide (**Bound-decided parameters** below); they are type names in the whole impl, and `Self` is `S<T, U>`, which takes no type arguments of its own: `Self<int>` and `Self<int>::new()` are errors, in any impl or trait. Any other head with type parameters, such as `impl<T> S<int>` or `impl S` without arguments, is an error, and so are type parameters on the impl of a struct that is not generic. The impl's parameters may have bounds, and must repeat those of the struct (8.7).
- **Bound-decided parameters:** after the struct's, an impl may list type parameters that the arguments of a bound name: `impl<K: Elem<E>, V, E> Shelf<K, V>`. A type implements a trait once (3.3), so the struct's arguments decide them. Each instance reads them from the arguments its type implements the bound's trait with, matched part by part until nothing more is decided, as a call's **Bounds** step reads a function's (8.3). The first bound that decides a parameter wins, and any other is checked as a bound (8.7). A parameter decided so may decide others in turn, `<K: Elem<E>, V, E: Unit<U>, U>`, and a trait impl's arguments may name one, `impl<K: Elem<E>, E> Measure<E> for Keyed<K>`. In a generic body, a type parameter decides them through its own bound naming the trait. A type decides nothing where the answer would come back to the question being answered, as when its impl of a trait needs a decided type that is the type itself to implement that trait, nor where the answer needs more than 256 questions of whether a type implements a trait at once, which ends a chain too long to follow. Such a question is cut off, and every question of whether a type implements a trait still being answered fails with it: each is answered no for the cut-off's reason, with no other bound tried and no own key of `ops::Key` (8.8), so a chain is followed once, in time in proportion to its length. A use's own deciding is not such a question, and tries its next bound. A bound decides no type that nests deeper than a type argument may (8.5), which ends a chain of ever larger types; another bound may still decide that parameter. Where no bound decides a parameter, the impl does not apply, and the error gives the reason for the parameter it left open. An impl on a family takes none. With `struct Shelf<K, V>`:

    | Head | Result |
    | --- | --- |
    | `impl<K: Elem<E>, V, E> Shelf<K, V>` | accepted |
    | `impl<K: Elem<E>, V, E: Unit<U>, U> Shelf<K, V>` | accepted: `U` through `E` |
    | `impl<K: Elem<E *>, V, E> Shelf<K, V>` | accepted |
    | `impl<K: Elem<E>, V, E> Measure<E> for Shelf<K, V>` | accepted |
    | `impl<K, V, E> Shelf<K, V>` | `type parameter 'E' of the impl is not a parameter of 'Shelf', and no bound decides it from them (spec 8.6)` at `E` |
    | `impl<K: Elem<E>, V, E, F> Shelf<K, V>` | the same error at `F` |
    | `impl<K, V, A: Elem<B>, B: Elem<A>> Shelf<K, V>` | the same error at `A` and at `B` |

    With `impl Elem<int> for Bag`, `impl Elem<char> for Word`, `struct Plain` with no impl and `struct Pair<A, B>`:

    | Use | Result |
    | --- | --- |
    | `b.head()`, `Shelf<Bag, long> b` | `E = int` |
    | `Shelf<Word, int>::of(&w.key)` | `E = char` |
    | `typedef Shelf<Bag, long> BagShelf;` then `BagShelf::of(&b.key)` | `E = int` |
    | `s.head()` in `E head_of<K: Elem<E>, V, E>(const Shelf<K, V> *s)` | `E` of `head_of`, from `K`'s bound |
    | `p.head()`, `Shelf<Plain, int> p` | `cannot decide type parameter 'E' of the impl of 'Shelf::head' for 'struct Shelf<struct Plain, int>': 'struct Plain', the type of 'K', does not implement trait 'Elem' (spec 8.6)` |
    | `Shelf<Plain, int>::of(&q)` | the same error, naming `Shelf::of` |
    | `k.f()` on a `Keyed<Bag>`, with `impl<K: Elem<E *>, E> Keyed<K>` | `cannot decide type parameter 'E' of the impl of 'Keyed::f' for 'struct Keyed<struct Bag>': 'struct Bag', the type of 'K', implements 'Elem<int>', which does not match 'Elem<E *>' (spec 8.6)` |
    | `x.f()` on a `Pair<Bag, Word>`, with `impl<A: Elem<E>, B: Elem<E>, E> Pair<A, B>` | `'struct Word' does not satisfy the bound 'Elem<int>' of type parameter 'B' of 'Pair::f': it implements 'Elem<char>' (spec 8.7)` |

    With `impl Elem<Keyed<Plain>> for Plain`, `impl Alt<int> for Keyed<Plain>` and `impl<K: Elem<E>, E: Measure<M> + Alt<M>, M> Measure<M> for Keyed<K>`, whose bound `E: Measure<M>` asks the question it answers:

    | Use | Result |
    | --- | --- |
    | `k.size()`, `Keyed<Plain> k` | the use's `M` is `int`, from `Alt`; then `'struct Keyed<struct Plain>' does not satisfy the bound 'Measure<int>' of type parameter 'E' of 'Keyed::Measure::size': whether 'struct Keyed<struct Plain>' implements trait 'Measure' depends on itself (spec 8.7)` |
    | `f(&k)`, with `int f<T: Measure<M>, M>(const T *t)` | the question of `T`'s bound fails whole, `Alt` with it: `cannot infer type parameter 'M' of 'f': no argument decides it, and whether 'struct Keyed<struct Plain>' implements trait 'Measure' depends on itself; write the type arguments after its name, as in 'f<struct Keyed<struct Plain>, int>(…)' (spec 8.3)` |

    Where an instance's type does not decide them, the impl does not apply to it (8.7): its functions are not called, its trait is not implemented, and an impl on that instance hides them without their signature. The error at a use names the parameter where deciding stopped, the first open one that a decided parameter's bound names, and why.

- **Its functions** are generic functions (8.1) whose type parameters are the impl's, followed by their own: a method's receiver gives the impl's (`s.push(3)` on a `Stack<int>`), a static function's are written before `::` (`Stack<int>::new()`, `Self::new()` inside the impl) or given by a typedef of the instance (`IntStack::new()` with `typedef Stack<int> IntStack;`, 3.4), the bounds give those they decide, and a function's own follow its name (`s.map<double>(f)`, `Stack<double>::from<int>(a, 3, f)`) or are inferred from the call's arguments (8.3: `s.map(f)`, `Stack<double>::from(a, 3, f)`). `Stack::from(a, 3, f)` stays an error, since the struct's arguments choose the impls searched. Each list of arguments gets a copy (8.5), named after the impl's arguments, then the function's own: `box__Stack__push__int`, `box__Stack__map__int__double`, the decided ones among the impl's: `main__Shelf__head__main__Bag__long__int`. A function with type parameters of its own may be a method or a static function, also in a trait impl (8.7). A function's own type parameter may not be named like one of the impl's. `Self` takes no type arguments of its own: it always names `S<T, U>` with the impl's parameters, or the instance. Writing a static function of a generic impl without the struct's type arguments, `Stack::new()`, is an error.
- **A trait impl for every instance**, `impl<T: ops::Eq> ops::Eq for Stack<T>`, conforms to the trait with `Self` as `S<T>` and applies to each instance whose arguments satisfy its bounds (8.7). A struct has at most one impl of a trait for every instance, which follows the orphan rule (3.5) with the generic struct's module.
- **An impl on one instance**, `impl S<int>` or `impl Tr for S<int>`, takes as type arguments the types a default may be (8.2): built-in types other than bit-precise ones, structs, unions and enums, instances, pointers to these, Cove typedefs of them and C typedefs, no macro or `typeof` written directly (8.2), and attaches to that instance only, as an impl attaches to a struct. A Cove typedef of the instance names it too: with `typedef Box<int> IntBox;`, `impl IntBox` is `impl Box<int>`, and `Self` in it is `Box<int>`. An inherent one may be in any module (3.5); a trait impl must be in the module that declares the generic struct or the one that declares the trait.
- **Defaults** (8.2), with `struct Pool<T, I = uint32_t>`:

    - A generic impl's head lists every parameter, defaulted ones included, and the impl's parameters take no default: `impl<T, I> Pool<T, I>` is the generic impl, and `impl<T> Pool<T>` an error. Inside it, `Pool<T>` is `Pool<T, uint32_t>`, not `Self`. A value of one converts to the other only as compatible structures do, so Cove reports a mix (8.4), and so it does for a pointer to one converting to a pointer to the other (7.1). The same holds in a struct's body: in `struct Node<T, I = uint32_t> { Node<T> *next; }`, `next` points to a `Node<T, uint32_t>` whatever `I` is.
    - An impl on one instance may stop before the defaults: `impl Pool<char>` attaches to `Pool<char, uint32_t>`. So may the arguments before `::`: `Pool<int>::new()` is `Pool<int, uint32_t>::new()`.
    - In an inherent impl, a function's own parameters may have defaults (8.1), which a call that stops before them takes: with `Ref<T, I> ref<T, I: Index = uint32_t>(const T *p) const` in `impl Store`, `s.ref<int>(p)` is `s.ref<int, uint32_t>(p)`.
    - A function that hides a generic impl's (**Hiding** below) gives its own parameters the hidden one's defaults, so that a call such as `x.f<int>()` fills in the same type inside the generic's copies and outside them.

- **Families of vector and matrix types:** `impl<T: ops::Float> T<3>` is an impl on the family of three-lane vectors: its functions belong to `float<3>` and `double<3>`, with `T` as their lane type, and those of `impl<T: ops::Float> T<4,4>` to `float<4,4>` and `double<4,4>`, with `T` as their element type. `Self` is `T<3>`, and a trait impl conforms with `Self` as `T<3>` (3.3). The head is the impl's one type parameter, unqualified, with one or two counts, and no pointer; any other head that writes an impl's type parameter before counts, `impl<T, U> T<3>`, `impl<T> const T<3>` or `impl<T> T<3> *`, is an error, `an impl on a family of vector or matrix types is written 'impl<T: ops::Float> T<3>' or 'impl<T: ops::Float> T<3,3>': one type parameter, as the unqualified lane type, and no pointer (spec 8.6)`. The parameter needs the bound `ops::Float` for the head to be a vector or matrix type, else the head gets the error of 7.11 or 7.17; more bounds narrow the members, so with `impl<T: ops::Float + Extra> T<3>`, only a member whose lane type satisfies `Extra` takes its functions. Messages name the family `T<3>` whatever the parameter is called, so `impl<T: ops::Float> T<3>` and `impl<U: ops::Float> U<3>` are impls on one family, whose functions follow 3.2 and 3.3 together. A family belongs to no module, so any module may implement a trait for one (3.5), and C defines its operators (8.8). Its functions are named after the family's form, `main__T_x3__f`, and their copies after the member's lane type, `main__T_x3__f__float` (8.5). A generic function calls them on a vector of its own `T: ops::Float`: `x.f()` with `const T<3> *x`. An impl on one member, `impl double<3>` or `impl Named for double<3>`, hides the family's functions one by one (**Hiding**).
- **Hiding:** an impl on one instance, or on one member of a family, hides the generic impl's functions one by one, for that type: in member calls, `T::f`, `Tr::m(p)`, bounds and operators alike, in every module, and inside the generic's copies too, which call the type's function wherever they are printed. Every other instance or member uses the generic functions. An inherent function hides the generic impl's inherent function of the same name. A function of an own trait impl hides the generic trait impl's function of the same name, and the type keeps the generic impl's other functions of that trait, so an own trait impl may leave functions out (3.3). A function it leaves out comes from the generic impl, whose bounds must then hold for the type; else it is an error, `impl of trait 'Measure' for 'float<3>' is missing 'unit', which the generic impl of 'Measure' would give, but its bounds do not hold for 'float<3>' (spec 3.3, 8.6)`. An own trait impl that defines every function borrows nothing, and needs nothing of the instance's arguments. With `impl<T: Show> Show for Stack<T>` and `impl Show for Stack<int>` defining `show`, `Stack<int>` uses its own `show` and needs nothing of `int`. Beside `impl<T> Named for Box<T>`, which defines `name` and `kind`, `impl Named for Box<int>` defining only `name` gives `Box<int>` its own `name` and the generic `kind`, and `impl Named for Box<int> {}` borrows both. Beside the family impls `impl<T: ops::Float> T<3>` and `impl<T: ops::Float> Named for T<3>`:

    | Own impls of `double<3>` | Family impls | `double<3>` has |
    | --- | --- | --- |
    | `impl double<3> { f }` | `impl<T: ops::Float> T<3> { f, s, calls }` | its own `f`; the family's `s` and `calls`, whose copy for `double` calls its `f` |
    | `impl Named for double<3> { name }` | `impl<T: ops::Float> Named for T<3> { name, kind }` | its own `name`; the family's `kind` |
    | none | `impl<T: ops::Float> Named for T<3>` | the family's `name` and `kind` |

    An own trait impl gives the trait the arguments the generic impl gives that type (3.3), since generic code was checked against them: beside `impl<T> Measure<T> for Stack<T>`, `impl Measure<int> for Stack<char>` is an error, `'struct Stack<char>' implements 'Measure<int>', but the generic impl whose functions it hides gives 'Measure<char>' (spec 8.6)`. The hiding function must have the hidden one's signature: the same static-ness, the same number of type parameters of its own, and the generic function's type with the type's arguments in place of the impl's parameters, since a generic body that calls it was checked against the generic one. In a test build a test file's function may not hide one of a module under test (7.8). Code that does not import the hiding impl's module gets the error and hint of 3.5, not the generic function. Only a generic's or a family's functions are hidden so: a C struct's impls and those of its declaration in another C file are one type's (2.4). With `impl<T> Stack<T> { void push(T x); }` in module `box`:

    | Impls | `c.push('x')` on a `Stack<char>` | `s.push(1)` on a `Stack<int>` |
    | --- | --- | --- |
    | only the generic impl | the copy `box__Stack__push__char` | `box__Stack__push__int` |
    | plus `impl Stack<char> { void push(char x) }` in `main` | `main__box__Stack__char__push`, also inside a generic copy for `char` | `box__Stack__push__int` |
    | plus `impl Stack<char> { long push(char x) }` | an error: not the generic `push`'s signature | |

- **`<` after a member name or a qualified name** that does not denote a generic function starts type arguments when the token after it starts a type name and the matching `>` is directly followed by `(`. A type name is never an operand of a comparison, so no C expression changes meaning; the only Cove expression read differently is `x.m < A > (y)` with `A` a type. `Stack<int>::` always starts an expression, also at the start of a statement:

    | Source in a body | Parsed as |
    | --- | --- |
    | `Stack<int> s = Stack<int>::new();` | the static function `new` of `Stack<int>` |
    | `Stack<double>::from<int>(a, 3, f)` | the struct's arguments `<double>`, the function's `<int>` |
    | `Vec2::scaled<float>(2)` | type arguments of an impl function of a struct that is not generic |
    | `x = s.get<Pair<int, int>>(k);` | type arguments; `>>` closes both lists |
    | `bool b = a.n < c > (d);` with variables `c` and `d` | two comparisons, as in C |
    | `bool b = a.n < size;` | a comparison: no `>` follows |
    | `Stack<int>::of(8).show();` | an expression statement |

- **Lowering:** a generic impl prints nothing itself, and a module with nothing else to compile has no `.c` file. A method call of a generic impl's function calls its copy, `box__Stack__push__int(&s, 4)`; a receiver that is not an lvalue is copied as the instance, `(struct box__Stack__int[1]){ … }`. An impl on one instance prints like any impl, its functions named `<impl module>__<instance>__m` (3.6): `main__box__Stack__int__total`. A copy that calls a hiding function of a module it does not import includes that module's header.

## 8.7 Bounds

`<T: Tr>` bounds a type parameter by a trait, and `+` joins several: `<T: ops::Ord + show::Show>`. Bounds may be written on the type parameters of generic functions, structs and impls, and of functions declared in traits and defined in impls. A function declared in a trait or defined in a trait impl takes no type-parameter default (8.2).

```cove
import std::ops;

T max<T: ops::Ord>(T a, T b) {
    return a < b ? b : a;
}

struct Sorted<T: ops::Ord> {
    T items[8];
    size_t count;
}

impl<T: ops::Ord> Sorted<T> {
    void insert(T x) {
        …
    }
}

impl<T: ops::Eq> ops::Eq for Stack<T> {
    bool equals(const Self *other) const {
        …
    }
}

trait Mapper {
    U apply<U>(U (*f)(int));
}
```

A bound names a trait (3.3), possibly through its module; anything else is an error. A bound on a trait with type parameters gives it its type arguments, as many as it has parameters, `X: Matrix<float>`, and a bound on one without gives none: `X: Matrix` is an error at the trait's name, `'Matrix' takes 1 type argument, but 0 were given (spec 8.3)`. An operator trait of `std::ops` takes none in a bound, since the operators of a bounded `T` are between two values of type `T`: `T: ops::Mul<int>` is an error, `a bound on 'Mul' from std::ops takes no type arguments yet: its operator takes two values of one type (spec 8.7)`. A type parameter names a trait in at most one bound, since a type implements a trait once: `X: Matrix<float> + Matrix<double>` is an error, `type parameter 'X' names trait 'Matrix' in two bounds (spec 8.7)`. Its arguments are any type arguments (8.3), and may name any type parameter of the list, before or after it: `T total<X: Matrix<T>, T>(const X *m)`. They are checked against the trait's bounds where the bound is written: with `trait Ordered<T: ops::Ord>`, `X: Ordered<T>` needs `T: ops::Ord`.

**Satisfaction.** A type satisfies a bound if:

- it is a type parameter that has the same bound, with the same type arguments;
- the bound is a trait of `std::ops` the type satisfies with no impl (8.8): an operator trait as C defines its operators, or `ops::Float`, which only unqualified `float` and `double` and a type parameter bounded by it satisfy;
- the bound is `ops::Key<A>` and no impl of `Key` applies to the type, its own key (8.8): `A` is the type, qualifiers aside, and for a type parameter with no `Key` bound, `A` is the parameter; or
- an impl of the trait applies to it, anywhere in the program, with the bound's type arguments: the type's own, the functions it leaves out given by the generic impl (8.6), or for an instance or a family's member with none of its own the generic trait impl (8.6), when the instance's arguments or the member's lane type satisfy that impl's bounds, its arguments then read with those put in.

`Point` has `impl ops::Ord for Point` and `impl Show for Point`, `Vec2` has no impls, `Stack<T>` has `impl<T: ops::Eq> ops::Eq for Stack<T>`, and `Mat2f` has `impl Matrix<float> for Mat2f`:

| Type argument | `ops::Eq` | `ops::Ord` | `ops::Add` | `Show` | `Matrix<float>` |
| --- | --- | --- | --- | --- | --- |
| `int`, `const int`, `double` | yes | yes | yes | no | no |
| `enum Color` | yes | yes | no | no | no |
| `const char *` | yes | yes | no | no | no |
| `int (*)(int)` | yes | no | no | no | no |
| `Point` | no | yes | no | yes | no |
| `Vec2` | no | no | no | no | no |
| `Stack<int>` | yes, `int` is `Eq` | no | no | no | no |
| `Stack<Vec2>` | no, `Vec2` is not `Eq` | no | no | no | no |
| `Mat2f` | no | no | no | no | yes |
| `T: ops::Ord` | no | yes | no | no | no |
| `T: ops::Float` | yes | yes | yes | no | no |
| `X: Matrix<float>` | no | no | no | no | yes |
| `X: Matrix<double>` | no | no | no | no | no: it implements `Matrix<double>` |

A type that lacks a trait is reported once in a program, at the first place Cove checks, which may stand after another in the file, since declarations are checked before function bodies. With `struct Square` and no impls for it, `Set<Square> s = {};`, `s.insert(q)` and `s.len()` give one error for `Hash` and one for `Eq`, though each method has the bounds too. Another type, another trait, and the same trait with other arguments have errors of their own.

Any other type argument of `U: ops::Float`, `const float`, `long double`, `int` or `float<4>`, gets an error that says so: `'const float' does not satisfy the bound 'Float' of type parameter 'U' of 'half': only 'float' and 'double', unqualified, satisfy it (spec 8.7)`. A type argument keeps its qualifiers (8.3), while inference drops a value's own, so `half(cx)` with a `const float cx` infers `float`.

A type that implements the trait with other arguments gets an error that names them: `'double<3,3>' does not satisfy the bound 'Matrix<float>' of type parameter 'X' of 'invertible': it implements 'Matrix<double>' (spec 8.7)`. With `impl<T> Holder<T> for Stack<T>`, `Stack<int>` satisfies `Holder<int>` and not `Holder<long>`.

With `impl<T: Show> Show for Stack<T>`, `Stack<Point>` satisfies `Show` and `Stack<int>` does not; adding `impl Show for Stack<int>` makes it satisfy `Show` through its own impl, whatever the generic impl needs of `int`.

**Where bounds are checked.** Wherever type arguments are given, each must satisfy every bound of the parameter it is given for, else the build stops with an error naming the type, the bound, the parameter and the generic:

| Use | Checked against |
| --- | --- |
| `max<Point>(…)`, `Stack<int>::from<double>(…)` | the impl's parameters, then the function's own |
| `Sorted<Vec2> s;`, `Sorted<T> *p` in a generic | the struct's parameters |
| `s.largest()`, `s.map<U>(f)`, `p.apply<double>(f)`, `Mapper::apply<double>(&p, f)` | the impl's parameters with the receiver's arguments, then the function's own |
| `impl<T> Sorted<T>`, `impl Sorted<int>`, `impl Sorted<int> *`, `impl Box<Sorted<int>>` | the struct's parameters, once at the impl head, for every instance it names |
| `impl Ordered<int> for Item`, `X: Ordered<T>` | the trait's parameters, at the impl head or the bound (3.3) |

A bound's type arguments that name type parameters name the arguments given for them where the bound is checked: with `struct Grid<T, X: Holder<T> = Stack<int>>`, `Grid<int>` is accepted and `Grid<long>` is an error, `'struct Stack<int>' does not satisfy the bound 'Holder<long>' of type parameter 'X' of 'Grid': it implements 'Holder<int>' (spec 8.7)`. Every impl head's and bound's arguments are read before any bound is checked, so a check that needs the arguments it checks gets its exact answer: with `struct Box<T: Tr<int>>` and `struct Xs`, `impl Tr<Box<Xs>> for Xs` is an error at `Box<Xs>`, `'struct Xs' does not satisfy the bound 'Tr<int>' of type parameter 'T' of 'Box': it implements 'Tr<struct Box<struct Xs>>' (spec 8.7)`.

A struct's bounds are repeated by whatever names it with a type parameter: `void f<T>(Sorted<T> *p)` is an error, `void f<T: ops::Ord>(Sorted<T> *p)` is not, and `impl<T> Sorted<T>` is reported once at its head, not again at `Self` inside it. A body is checked once against its bounds, never per copy.

**Calling a bound's methods.** With `T a` and `const T *p`, `a.m(args)` and `p.m(args)` call method `m` of the bound that declares it; exactly one of `T`'s bounds must declare `m`. On `p`, `m` must be const (3.4). Its type is the trait's declaration with `Self` as `T` and the trait's type parameters as the bound's arguments, so with `X: Matrix<float>`, `m.determinant()` is a `float`; type arguments of its own follow its name as for a method (8.6), `a.apply<double>(half)`, or are inferred from the call's arguments (8.3), `a.apply(half)`, and are checked against its bounds. `->` keeps its C meaning and cannot call it, a bound's static functions cannot be called yet, and an operator trait's methods are reached only through their operators, except `ops::Ord`'s `compare` (8.8). `Tr::m(p)` with `p` a pointer to a `T` is an error; `p.m()` calls the bound's method. A call's result must be used (6.1). A method that is not const, called on a `T`, needs an argument without qualifiers, and a const one an argument with none but `const` (8.4). In each copy the call calls the function of the impl for the copy's type, its inline copy (7.5), or its own copy for a generic function: with `T: show::Show`, `x.show()` in the copy for `Point` is `geo__Point__show__Show__show(&x)`.

**Trait functions with type parameters.** An impl's function must have as many type parameters as the trait's, with the same set of bounds at each position, each bound with the same arguments once the trait's type parameters are read as the impl's arguments (3.3), and the trait's type once its parameters are read as the impl's. With `trait Mapper { U apply<U>(U (*f)(int)); }` and `trait Picker { U pick<U: ops::Ord>(U a, U b); }`:

| Impl for `Point` | Result |
| --- | --- |
| `V apply<V>(V (*f)(int)) { … }` | conforms: `V` reads as `U` |
| `double apply(double (*f)(int)) { … }` | an error: no type parameter |
| `U pick<U>(U a, U b) { … }` | an error: the bound `Ord` is missing |
| `U pick<U: ops::Ord + ops::Eq>(U a, U b) { … }` | an error: the bounds differ |

Such a function is generic: `p.apply<double>(half)` and `Mapper::apply<double>(&p, half)` both call the copy `geo__Point__geo__Mapper__apply__double`, as do `p.apply(half)` and `Mapper::apply(&p, half)`, which infer `double` (8.3).

## 8.8 Operator traits

The standard module `std::ops` declares six operator traits, whose functions give structs and bounded type parameters C's operators, the trait `Float`, which has no functions and makes a type parameter a real floating type (8.4), and the trait `Key`, the form a key is looked up by (**Key forms**, below):

```cove
trait Eq<Other = Self> {
    bool equals(const Other *other) const;
}

trait Ord<Other = Self> {
    int compare(const Other *other) const;
}

trait Add<Other = Self, Result = Self> {
    Result add(const Other *other) const;    // Sub, Mul and Div alike: sub, mul, div
}

trait Float {}

trait Key<L> {
    L key() const;
    int compare_key(const L *form) const;
}
```

| Operator | Trait | Lowering of `a op b` | Type |
| --- | --- | --- | --- |
| `==` | `Eq` | `equals(a, b)` | `int` |
| `!=` | `Eq` | `!equals(a, b)` | `int` |
| `<`, `<=`, `>`, `>=` | `Ord` | `(compare(a, b) < 0)`, with the operator in place of `<` | `int` |
| `+`, `-`, `*`, `/` | `Add`, `Sub`, `Mul`, `Div` | `add(a, b)`, `sub(a, b)`, `mul(a, b)`, `div(a, b)` | the impl's `Result`: the operands' type, unless an impl for two types names another |

An impl that gives no type arguments is for two values of its type: in `impl ops::Mul for Quatf`, `Other` and `Result` are both `Self`. One that names another type is for an operator **between two types** (below).

The compiler knows these traits, `Float` and `Key` among them, `std::string`'s `AsStr` (below) and `std::slice`'s `AsSlice` and `AsSliceMut` (7.14), by their module and name; no user module can be called `std::ops` (2.6).

**Built-in types** satisfy them as C defines the operators, with no impl: `Eq` arithmetic types, enums and pointers; `Ord` arithmetic types but complex ones (7.10), enums and pointers to objects; `Add`, `Sub`, `Mul` and `Div` arithmetic built-in types. Vector types satisfy `Add`, `Sub`, `Mul` and `Div` as C defines their operators, lane by lane, and neither `Eq` nor `Ord`, since their `==` gives one `bool` (7.11). Matrix types satisfy none of them (7.17). A copy for a built-in or vector type keeps C's operator, its result converted to `T` where C promotes it (**Results**, below). `Float` is satisfied by `float` and `double`, unqualified, and nothing else; a type parameter bounded by it satisfies all seven, as `float` and `double` do. No type takes an impl of `Float`: `impl ops::Float for P` is an error, `'P' takes no impl of 'Float' from std::ops: only 'float' and 'double' satisfy it (spec 8.8)`.

**Operands.** In a generic body, an operator in the table with an operand of type `T` needs both operands of type `T`, qualifiers aside, and a bound of `T` that is the operator's trait; with `T: ops::Ord`, `a < b` and `*p < a` are allowed, `a == b` needs `ops::Eq`, and `a < 1` is an error. Other operators (`%`, compound assignment, unary `-`, the bitwise operators) keep the rules of 8.4. A `T` bounded by `ops::Float` follows C's rules instead, beside another `T` or a number literal, which becomes a `T`, and for `+`, `-`, `*` and `/` a vector or matrix of `T` (8.4). In any code, generic or not, an operator in the table with an operand of a struct type calls the function of an impl for its two types, where one takes them (**Operators between two types**, below). Otherwise it calls the function of the impl of its trait that applies to the struct type (8.7), found anywhere in the program, the left operand's type when both are structs; with none, it is an error. The other operand converts to that type as if by assignment, as a call's argument does (7.1), so a string literal beside a `Str` becomes one (7.7): with `Str got`, `got == "abc"` and `"abc" < got` call `Str`'s impls. A value that does not convert is the conversion error of 7.1 at that operand, with a note that names the impl's function: `got == p`, with `const char *p`, and `p == 3` for a struct `p`. A *string type* is `Str` or a type with an impl of `std::string`'s trait `AsStr`, `Str as_str() const`, whose `as_str()` is a view of its bytes; `Str`, `String` and `std::text::utf8`'s `Utf8` implement it. A value of one also passes as its view where a `Str` parameter is declared (7.7). A comparison (`==`, `!=`, `<`, `<=`, `>`, `>=`) whose struct operands are each of a string type, and are not both of one type with an impl of its trait, compares `Str`s: each operand of a string type other than `Str` becomes `x.as_str()`, a call of the `as_str` of its impl of `AsStr`, which no inherent `as_str`, other trait's `as_str` or `as_str` promoted from a composed field (5.2) replaces, and the rule above calls `Str`'s impl. That impl must be in scope as a method's (3.5): out of scope, the comparison is an error that names the impl's module. With `String s, t`, `Str got`, `Utf8 u` and `const char *c`: `s == "abc"`, `"abc" < s`, `s == got`, `got >= s`, `u == "abc"` and `u < u` compare views; `s == t` and `s < t` call `String`'s own impls; `s == c` is the conversion error at `c`, whose note names `to_str()` (7.7); `p == s`, for a struct `p` of another type, and `s + got` keep the rule above. Any other operator with a structure or union operand is an error (7.1). An operator whose operands are no structures or unions keeps C's rules, such as `p < 3` for a pointer `p`.

**Operators between two types.** `impl ops::Mul<int64_t> for Money` defines `Money * int64_t`: `Money` is the left operand's type, and the trait's first argument the right one's. `Add`, `Sub`, `Mul` and `Div` take the result's type as a second argument, which is the left operand's type if it is left out. With `Money price`:

```cove
impl ops::Mul<int64_t> for Money {
    [[commutative]] Self mul(const int64_t *count) const {
        return (Self){ self.cents * *count };
    }
}

impl ops::Sub<Instant, Duration> for Instant {    // the difference is no Instant
    Duration sub(const Instant *other) const {
        return self._ns - other._ns;
    }
}

Money total = price * 3;    // main__Money__std__ops__Mul__mul__long(&price, (long[1]){ 3 })
Money same = 3 * price;     // the same call
```

*Types.* One of the two types is a struct; C defines the operators of the others. The other is any type that the head of an impl on one instance can name (8.6), its qualifiers dropped, or a vector or matrix type. The impl stands in the module that declares one of the two types, or in any module if one of them is a C struct (3.5). A type may have several such impls of a trait, one for each other type, beside its impl for two values of its own.

*Both orders.* An impl of `Add` or `Mul` serves the order of its head, `price * 3`. With the attribute `[[commutative]]` before its function it serves the other order, `3 * price`, by the same call. An impl of `Sub` or `Div` serves one order only. An impl of `Eq` or `Ord` always serves both: `5 < price` calls `price.compare(5)` and tests the result with `>`. The operands are evaluated in an unspecified order, as a call's arguments are.

*Which impl.* The first of these that finds an impl decides:

1. The impls that take exactly the operands' types, qualifiers aside.
2. The impls that take them after a number converted without loss, by the rule for a number beside a vector's lanes (7.11), which converts no `T`, or a string literal became a `Str` (7.7).
3. If both operands have one struct type, the impl for two values of it. If the operator compares views of string types (**Operands**, above), that comparison.

More than one impl in step 1 or 2 is an error, as is none in all three. In a program with no impl for two types of the operator's trait on the struct, only the rule of **Operands** holds. With `Mul<int64_t>`, marked, and `Mul<Rate>`, unmarked, for `Money`, and `Add<int>` and `Add<float>` for `Rate`:

| Operator | Result |
| --- | --- |
| `price * 3`, and `price * n` with `int n` | `Mul<int64_t>`, as an `int64_t` holds every `int` |
| `price * rate` | `Mul<Rate>` |
| `rate + 2` | `Add<int>`, exactly its type, though a `float` holds 2 too |
| `price * 2.5` | an error: `'*' does not convert the 'double' to 'long' by itself, as its value may change; a cast converts it, as in '(long)2.5' (spec 8.8)` |
| `rate * price` | an error: `'*' takes no 'struct Rate' and 'struct Money': the impl of 'Mul' takes them in the other order; '[[commutative]]' before its 'mul' makes it serve both (spec 8.8)` |
| `rate + (short)2` | an error: `'+' has more than one impl of 'Add' that fits 'struct Rate' and 'short'; a cast picks one (spec 8.8)` |
| `price * weight` with a struct `weight` | an error: `'*' takes no 'struct Money' and 'struct Weight': no impl of 'Mul' is for them (spec 8.8)` |

Each of these errors has a note at every impl of the trait for the struct and another type.

*The operator only.* Such an impl satisfies no bound, and its function cannot be called by name, as a type may have several: `price.mul(3)` is an error, `'struct Money' has no member named 'mul': its impl of 'Mul' for two types serves the operator only, no bound and no call by name`. An impl anywhere in the program serves the operator, with no import of its module. Compound assignment, `price *= 3`, does not call one.

*Errors at an impl.*

| Impl | Error |
| --- | --- |
| `impl ops::Mul<int> for double` | `'Mul<int>' for 'double' needs a struct among its two types: C defines the operators of the others (spec 8.8)` |
| `impl ops::Add<Money> for Money` | `'Add<struct Money>' for 'struct Money' is written 'Add', without type arguments (spec 8.8)` |
| `impl<T> ops::Add<T> for Pair<T>` | `an impl of 'Add' for two types cannot be generic yet: write one for each instance, such as 'Pair<int>' (spec 8.8)` |
| `impl ops::Mul<B> for A` beside `impl ops::Mul<A> for B`, one of them `[[commutative]]`, or two such impls of `Eq` or `Ord` | `'Mul<struct B>' for 'struct A' and 'Mul<struct A>' for 'struct B' serve the same operands: a '[[commutative]]' one serves both orders (spec 8.8)`; for the two traits it ends in `a comparison serves both orders` |
| `[[commutative]]` anywhere but before `add` or `mul` in an impl of `Add` or `Mul` for two different types | `'[[commutative]]' goes before 'add' or 'mul' in an impl of 'Add' or 'Mul' from std::ops for two types, as in 'impl ops::Mul<int> for Money' (spec 8.8)` |

**Results.** `+`, `-`, `*` and `/` on two `T`s, a `?:` whose branches are `T`s and a `??` that gives a `T` have the type `T` in every copy. C computes such an operator in another type, its promoted one, when the argument is `bool`, a `char` type, a `short` type or an enum (C23 6.3.1.1). The copy for such an argument then converts the result to the argument, as a cast does, at each operator: `a + b + c` is `(unsigned char)((unsigned char)(a + b) + c)` for `uint8_t`. A copy for any other type has no conversion. The operands are still computed as C computes them, so an `int` overflow in `a * b` of two `unsigned short`s is undefined, as in C. With `T a = 200, b = 100, c = 2`:

| In the copy | For `uint8_t` | For `int` |
| --- | --- | --- |
| `(a + b) / c`, and `s / c` after `auto s = a + b;` | 22 | 150 |
| `a + b` passed after a `...` | 44 | 300 |
| `sizeof(a + b)`, `sizeof(n ? a : b)` | 1 | 4 |

**Three-way compare.** With `T: ops::Ord`, `T a, b` and `const T *p, *q`, `a.compare(&b)` and `p.compare(q)` call `compare` as a bound's method (8.7), with type `int`: in a struct's copy, the function of its impl; in a copy for a type that satisfies `Ord` as C does, `-1`, `0` or `1`, each operand evaluated once into a temporary declared before the statement, the argument converted to `const T *`, with the qualifiers `T`'s type argument brings, as a call's is, then `t0 < t1 ? -1 : t0 > t1`, so a NaN gives `0` and pointers compare as `<` does. Since it needs a statement to declare its temporaries before, a bound's `compare` outside a function body, such as in a parameter's array length, is an error. `equals`, `add`, `sub`, `mul` and `div` stay reachable only through their operators.

**Key forms.** A key's *form* is the type a map or set is looked up by: `std::string`'s `String` has `impl ops::Key<Str>`, so its form is `Str`, as is `Utf8`'s. A type to which no impl of `Key` applies is its own key, its form itself, and so is a type parameter with no `Key` bound (8.7); a type whose question of whether its impl of `Key` applies fails with a cut-off within it (8.6) is not, and does not implement `Key`; `Key` is the one trait every other type satisfies. std's `Map`, `Set`, `OrderedMap` and `OrderedSet` look keys up by their form, through an impl whose parameter `L` a bound `K: ops::Key<L>` decides (8.6), and a lookup's argument converts to that form (7.7): with `Map<String, int> m`, `m.get(name)` with a `String name` is `m.get(name.key())`, and `m.get(view)` and `m.get("ada")` pass a `Str`. A bound's `key()` and `compare_key()` are its methods (8.7): `key()` gives the form, which a hash lookup hashes and compares by `L`'s `==`, and `compare_key(f)` orders the key against a form, negative, `0` or positive, as `compare` does. In a copy where the key is its own form, the bound's type parameter and its form having the same type argument, qualifiers aside, and no impl of `Key` that applies to that type (8.7) giving it that form, qualifiers aside, `key()` is the value and `compare_key(f)` is `Ord`'s `compare` (above), so with `K: ops::Key<L>, L: ops::Ord`, `k.compare_key(f)` needs a form that satisfies `Ord`, else it is an error, `'compare_key' on 'K' needs its key form 'L' to satisfy 'Ord' from std::ops (spec 8.8)`, and like `compare` it is allowed only in a function body. A key and its form hash alike, compare equal alike and order alike, which an impl of `Key` promises; a debug build's insert into a `Map` or `Set` asserts the hash. For `L form_of<K: ops::Key<L>, L>(const K *k) { return k.key(); }` and `int order_of<K: ops::Key<L>, L: ops::Ord>(const K *k, const L *f) { return k.compare_key(f); }`:

| Copy | `k.key()` | `k.compare_key(f)` |
| --- | --- | --- |
| `K = String`, `L = Str` | `String`'s `key` | `String`'s `compare_key`, by 8-byte words |
| `K = Str`, `L = Str` | `(*(k))` | `Str`'s `compare` |
| `K = P`, `L = P`, with `impl ops::Key<P> for P` | `P`'s `key` | `P`'s `compare_key` |
| `K = int`, `L = int`, or an enum | `(*(k))` | `-1`, `0` or `1` through two temporaries, as `compare` |
| `K = String`, `L = String`, from a `T` with no `Key` bound | `(*(k))` | `String`'s `compare` |

**Lowering.** The operator becomes a direct call of the impl function, which the C compiler can inline. Each operand is passed as its address when it is an lvalue qualified at most `const`, else as a copy in a one-element array, `(struct T[1]){ a }`, as a method's receiver is (3.4); the trait's functions are const methods taking a `const Other *`. A bit-field, a vector's lane and a number that converts are copied too. An operand's qualifiers count those of an object it is a member of (`h.p` with `const Holder h`) and, in a copy, those a type argument brings (`a` in `max<volatile Point>`). In module `box`, with `T max<T: ops::Ord>(T a, T b) { return a < b ? b : a; }` and `Point` in module `geo`, `t0` and `t1` standing for a compare's temporaries `cove_n<line>_<col>_0__` and `cove_n<line>_<col>_1__`, at its `(`:

| Source | For `int` | For `Point` |
| --- | --- | --- |
| `return a < b ? b : a;` | `return a < b ? b : a;` | `return (geo__Point__std__ops__Ord__compare(&a, &b) < 0) ? b : a;` |
| `return *x != *y;` with `const T *x, *y` | `return *x != *y;` | `return !geo__Point__std__ops__Eq__equals(&*x, &*y);` |
| `return a + b + c;` | `return a + b + c;`; for `uint8_t`, `return (unsigned char)((unsigned char)(a + b) + c);` | `return geo__Point__std__ops__Add__add((struct geo__Point[1]){ geo__Point__std__ops__Add__add(&a, &b) }, &c);` |
| `bool lt = p < q;` in ordinary code | | `bool lt = (geo__Point__std__ops__Ord__compare(&p, &q) < 0);` |
| `p * 3` and `3 * p` with a marked `impl ops::Mul<int> for Point`, in ordinary code | | `geo__Point__std__ops__Mul__mul__int(&p, (int[1]){ 3 })` |
| `3 < p` with `impl ops::Ord<int> for Point`, in ordinary code | | `(geo__Point__std__ops__Ord__compare__int(&p, (int[1]){ 3 }) > 0)` |
| `s == t` with `Stack<int> s, t` | | `box__Stack__std__ops__Eq__equals__int(&s, &t)` |
| `return a.compare(&b);` | `return ((t0 = *(&a)), (t1 = *(const typeof(int) *){ &b }), t0 < t1 ? -1 : t0 > t1);` | `return geo__Point__std__ops__Ord__compare(&a, &b);` |

Each form has the C23 meaning of the operator or call (7.4): an operator's call converts nothing but a number to the type of an impl for two types, which initializes the one-element array without loss, since both operands otherwise have their parameter's type already, a string literal beside a `Str` having become 7.7's compound literal, whose address is passed, a `compare`'s argument converts to `const T *`, `T` with the qualifiers its type argument brings, as a call's does, the array copy lives until the end of the enclosing block, `!` and `compare(…) < 0` give an `int` as C's comparisons do, and a generic trait impl's function is called through its copy (8.6). An exported `inline` impl function is called through its inline copy.
