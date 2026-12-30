# 7.11 Vector types

A vector type holds a fixed number of lanes of one arithmetic type and has C's operators lane by lane, as the GCC and Clang vector extension defines them; the C compiler lowers them to SSE, AVX or NEON as its flags allow.

```cove
typedef float<3> Vec3;
typedef float<4> Vec4;
float<4> mix(float<4> a, float<4> b, float t);    // no typedef needed
typedef float V8f [[gnu::vector_size(32)]];       // C's form: 32 bytes, 8 lanes
```

- **Declaring.** A type followed by a lane count in angle brackets, `float<4>`, is a vector of that many lanes of that type. It works wherever a type does: in declarations, parameters, return types and return type lists, members, casts, compound literals, `sizeof`, `typeof`, impl heads such as `impl float<4>` and `impl int32_t<4>`, and type arguments such as `Pair<float<2>>`, whose `>>` closes both lists (8.3). The count is a decimal integer literal and follows all the declaration specifiers, which may come in any order (`unsigned char<16>`, `char unsigned<16>`, `long long<2>`); `const float<4>` and `float const<4>` are a `const` vector. Qualifiers and storage classes go before the type, so `float<4> const v` is an error. The type before `<` is a built-in type, a typedef name the file knows as a type (`int32_t<4>`, `Real<2>`) or a type parameter (`T<4>`). After a type, `<` followed by a number is a lane count and anything else type arguments; in an expression, `n < 4 > m` with a value `n` stays two comparisons. `[[gnu::vector_size(n)]]` after a typedef's name declares a vector of `n` bytes, as in C, also with a decimal integer literal; anywhere else it is an error (7.1). `[[vector(n)]]`, Cove's earlier spelling, is an error that shows the new one. A C header's vector types, such as `immintrin.h`'s `__m128` and `__m256i`, are vector types too; their names start with `__`, so an import lists them to make them visible (2.4): `import c "immintrin.h" { __m128, __m256i };`. Two counts, `float<3,4>`, make a matrix (7.17).
- **Lanes.** The lane type is an integer type other than `bool`, also through a typedef such as `int32_t`, `float` or `double`, or a type parameter bounded by `ops::Float` (8.4), which counts as `double`, 8 bytes, since a copy may make it one. The lane count is 3, or a power of two whose lanes take at most 64 bytes; `vector_size` counts bytes, which must be a power of two, so it takes no lane type `T`, whose bytes differ between the copies:

    | Type | Result |
    | --- | --- |
    | `float<4>` | 4 lanes |
    | `double<8>` | 8 lanes, 64 bytes |
    | `typedef int32_t I4 [[gnu::vector_size(16)]];` | 4 lanes of `int` |
    | `float<5>`, `double<16>`, `float<0>` | an error: no such lane count |
    | `typedef float V3 [[gnu::vector_size(12)]];` | an error; write `float<3>` |
    | `float<4u>`, `float<N>`, `typedef float V [[gnu::vector_size(4 * 4)]];` | an error: not a decimal integer literal |
    | `bool<4>`, `long double<2>`, `CharPtr<2>` with `typedef char *CharPtr;` | an error: no such lane type |
    | `T<4>`, `T<8>` with `T: ops::Float` | 4 and 8 lanes of `T` |
    | `T<16>` with `T: ops::Float` | an error: `T` counts as `double`, so 128 bytes |
    | `typedef T V [[gnu::vector_size(16)]];` with `T: ops::Float` | an error; write `T<2>` or `T<4>` |
    | `Vec4<2>` with `typedef float<4> Vec4;`, `T<4>` for a type parameter `T` without `ops::Float` | an error: a vector and such a type parameter are no lane type |

- **Three lanes.** A 3-lane vector is stored as 4 lanes: a `Vec3` takes 16 bytes and is aligned to 16. Nothing in Cove reads the fourth lane: no swizzle, no literal subscript, no comparison. Keep packed points in a `float[3]` or a struct, and spread them into a vector to compute.
- **Types.** Two vector types are the same when their lane types and counts agree; typedefs are transparent, so `Vec4` and `__m128` are one type, while `Vec3` and `Vec4` are two. Messages write a vector type as its lane type's built-in name and its count: `float<4>`, and `int<4>` for `int32_t<4>`.
- **Operators.** With `Vec4 v, w` and `Vec3 p`:

    | Operands | Result type |
    | --- | --- |
    | `v + w`, `v - w`, `v * w`, `v / w`, `v % w`, `v & w`, `v \| w`, `v ^ w`, `v << w`, `v >> w` | `Vec4`, the left operand's type |
    | `v * 2`, `2.0f - v` | `Vec4`: the scalar applies to each lane, when it converts to the lane type by itself (below) |
    | `v < w`, `v <= 1`, `v > w`, `v >= w` | the lane mask, `int<4>`: each lane -1 or 0 |
    | `v == w`, `v == 0` | `bool`: every lane equal |
    | `v != w` | `bool`: some lane differs |
    | `p + v`, `p == v` | an error: lane counts differ |
    | `v + n`, `v == n`, `n & u` with `int<4> n`, `unsigned<4> u` | an error: lane types differ |
    | `-v`, `+v`, `~v` | `Vec4` |

    The two operands must have the same lane count and the same lane type, and the result has the left one's type. C would read the bits of the one as lanes of the other, so Cove reports it: `'+' needs vectors of one lane type, but has 'float<4>' and 'int<4>'; '__builtin_convertvector(v, float<4>)' converts each lane's value, and a cast, as in '(float<4>)v', keeps the bits (spec 7.11)`. Integer lanes of one width and signedness count as one type under any name: `long` and `long long`, as `Vec2i64` and the lanes of `__m128i`, and `char` with `signed char` or `unsigned char`, whichever the target's `char` is. So the lane mask of a comparison of `uint32_t` lanes, which has `int` lanes, takes a cast to combine with them: `(Vec4u)(a < b) & a`. A shift is no such operator: as in C, its count is a vector of integer lanes of the value's lane width, signed or not.

    A scalar operand converts to the lane type by itself only without loss, which is clang's rule, in every operator but a shift and in its compound assignment:

    - its type is the lane type, or a type that ranks below it and whose every value a lane holds, as a `float` beside `double` lanes, a `short` beside `int` or `float` lanes;
    - or it is a constant whose value a lane holds exactly, `0.5` and `2` beside `float` lanes but not `0.1` or `16777217`. What counts as a constant here is what clang folds, more than C's constant expressions: `const double half = 0.5;` is one where its initializer is seen.

    Any other number is an error, as a `double` or `int` variable beside `float` lanes: `'*' does not convert the 'double' to the lane type of 'float<3>' by itself, as its value may change; a cast converts it, as in '(float)share' (spec 7.11)`. So is a number as wide as the whole vector, as a `double` beside a `float<2>`, which clang would take without a warning, reading its bytes as two lanes. An enum's variable needs a cast beside `int` and `unsigned` lanes too. Beside the lanes of a header's `ext_vector_type` vector, any real number converts. Where Cove cannot tell what clang folds, as for a member of a `const` structure or a value that `sizeof(T)` decides, the C compiler judges the operand.

    A structure beside a vector is an error, and beside lanes of a type parameter `T` it follows 8.4: a number literal becomes a `T`, a `double` is an error. Two vectors where a side has lanes of a type parameter must have one lane type: `v + fv` with `T<4> v` and `float<4> fv` is an error. On a vector of `T` lanes the comparisons `==`, `!=`, `<`, `<=`, `>` and `>=` are an error, as their lane mask has `int` lanes in the copy for `float` and `long` lanes in the copy for `double`, which a generic body cannot name: compare the lanes one by one. `%`, `~` and the bitwise operators are errors on it, as on `float<4>`: `'%' takes two integers, not 'float<4>' and 'float<4>' (C23 6.5.6, spec 7.11)`. The lane mask of 8-byte lanes has `long` lanes, of 4-byte lanes `int`, of 2-byte `short` and of 1-byte `signed char`. For a lane mask of equality, write `(a <= b) & (a >= b)`. A vector is an error as the condition of a statement. clang takes one as an operand of `!`, as either operand of `&&` or `||` beside a vector or a real number, and with integer lanes as the condition of `?:`, only where a header declares its type with `ext_vector_type`; there `!`, `&&` and `||` work lane by lane and give the lane mask, and any other vector is an error. Two vectors of different lane types under `&&` and `||` are left to the C compiler. The two kinds are otherwise one type to Cove, and a type argument is the plain vector: `!b.v` is an error for a `Box<X4f> b`.

- **Conversions.** A vector converts implicitly only to a vector of the same lane count and, as for operators, the same lane type: `Vec4 v = p;` with `Vec3 p` and `Vec4 v = n;` with `int<4> n` are errors, as an initializer, an item of a brace list, an argument, a returned value and the right operand of `=`, and as the branches of a `?:`. The rule holds through pointers too: `Vec4 *q = &p;` and `Vec4 *q = &n;` are errors. A vector and a number or a pointer do not convert to each other either: `v = 5`, `float f = v;` and `bool b = v > w;`, whose value is a lane mask, are errors, `cannot convert 'int' to 'float<4>': a vector converts only to and from a vector of its lane count and type; braces give each lane, 'v[0]' reads one, and '==' and '!=' give one 'bool' for all (spec 7.11)`; only a header's `ext_vector_type` vector takes a number, for all its lanes. `__builtin_convertvector(n, Vec4)` converts each lane's value, 1 to 1.0f, and has the type it names. In a generic body, a conversion that a type parameter behind a pointer decides, such as `Vec3 *q = p;` with a `T *p`, is judged in each copy with its type arguments put in, and an error is reported at the use that makes the copy (8.4). A cast keeps C's meaning and reinterprets the bits: `(IVec4)v` gives the bit patterns of `v`'s floats. Since a `T` or a vector of `T` lanes has as many bytes as its copy's argument gives, a cast between a vector and another type where either side is one is allowed only between two vectors of the same lane type with as many stored lanes: with `T<3> v3`, `T<4> v` and `float<4> fv`, `(T<4>)v3` is allowed, and `(float<4>)v`, `(T)v` and `(T<4>)fv` are errors, `cannot cast 'float<4>' to 'T<4>': a cast between a vector and another type keeps its bytes, and a 'T' or 'T<N>' has as many as the copy's 'float' or 'double' gives (spec 7.11, 8.4)`. A vector of `T` lanes converts implicitly only to and from its own type, as `T` does (8.4).
- **Subscripts.** `v[i]` is one lane, as in C. An integer constant whose value Cove knows (7.13) at or past the lane count is an error, so `p[3]` on a `Vec3` is, and so is `p[N]` with `#define N 3`.
- **Swizzles.** On a vector of up to 4 lanes, `.` followed by 1 to 4 of the letters `x`, `y`, `z` and `w`, lanes 0 to 3, names lanes:

    | `Vec4 v`, `Vec2 w` | Meaning |
    | --- | --- |
    | `v.x` | lane 0, an lvalue of the lane type: `v.x = 1`, `v.y++` |
    | `v.zyx`, `v.xxyy` | a new vector of that many lanes of the lane type; letters may repeat |
    | `v.zx = w` | stores `w`'s lanes into lanes 2 and 0; letters may not repeat |
    | `v.xy += w` | `v.xy = v.xy + w`, with `v` evaluated once |

    Read, a swizzle of several lanes gives a new vector, not an lvalue: only `=` and compound assignment store through it, as the table shows. So `&`, `++` and `--` on it are errors, as is any write into its lanes through another swizzle or a subscript, such as `v.xy.x = 1`, and a destructuring target that is one or reaches into one (6.3), such as `v.zw` in `n, v.zw = f();`. A lane, `v.x` or `v[0]`, has no address, as clang has it, so `&v.x` is an error and a method called on one receives a copy and must be const (3.4 step 6). A letter past the lane count (`p.w` on a `Vec3`), a swizzle of a vector of more than 4 lanes (use subscripts) and a swizzle after `?.` or `->` are errors. A swizzle counts as a field in member lookup (3.4): it comes before a method of the same name, so a method of an inherent impl named like one is an error. `v.zy()` calls the vector that `.zy` reads, which is no function, so it is an error too (3.4). Its object is evaluated once.

- **Brace lists.** A vector item without a designator in a vector's brace list gives all its lanes: `(Vec4){ p, 1 }`, `Vec4 h = { v.xy, v.zw };`; its lanes must be of the list's lane type, as `T<4> w = { v3, 1 };` with a `T<3> v3`, so `{ n.xy, 1, 2 }` with `int<4> n` is an error for a `Vec4`. Any other item converts to the lane type. The items may not give more lanes than the vector has: `(Vec3){ 1, 2, 3, 4 }` is an error. Missing lanes are zero, as in C. A vector member or element of an enclosing list has its own braces, as any aggregate (5.5).
- **Impls, generics, bounds.** A vector type takes impls as a built-in type does (3.8): `dot` in `impl Vec3` is `main__float_x3__dot`, and `impl float<3>` names the same type as `impl Vec3`, and a static function `zero` of either is called through any typedef of the type, `Vec3::zero()` (3.4). It may be a type argument (8.3), with the mangled form `float_x4` (8.5). It satisfies `Add`, `Sub`, `Mul` and `Div` through C's operators, and not `Eq` or `Ord` (8.8). A family impl, `impl<T: ops::Float> T<3>`, gives its functions to every `float` and `double` vector of one lane count (8.6).
- **Lowering.** A vector type prints as `typeof(float __attribute__((vector_size(4 * sizeof(float)))))`, 3 lanes as 4, its qualifiers before it and its lane type as written (`int32_t<4>` prints `typeof(int32_t __attribute__((vector_size(4 * sizeof(int32_t)))))`), and a typedef of one as `typedef typeof(…) main__Vec3;`; a typedef in C's form keeps its attribute. Each value read more than once goes in a temporary `[[maybe_unused]] <spelled type> cove_n<line>_<col>_<level>__;`, placed before the statement as in 7.4: level 0 for a mask, a swizzle's object or a written value, 1 for the address written into, 2 for a spread item. With `V2` and `V4` standing for the spelled types and `T t0;` for each temporary's declaration, in module `main`, with `Vec4 v, x`, `Vec2 u, w`, `Vec3 a, c, p`, `Vec4 *g()`, `Vec3 f()` and `Vec4 h()`:

    ```text
    Vec2 y = v.yx;                  main__Vec2 y = (V2){ v[1], v[0] };
    Vec2 b = h().ww;                T t0; main__Vec2 b = (t0 = main__h(), (V2){ t0[3], t0[3] });
    v.zx = w;                       T t0; (t0 = w, v[2] = t0[0], v[0] = t0[1]);
    v.xy += w;                      T t0; (t0 = (V2){ v[0], v[1] } + (w), v[0] = t0[0], v[1] = t0[1]);
    g().xy = w;                     T t1; T t0; (t1 = &(*main__g()), t0 = w, (*t1)[0] = t0[0], (*t1)[1] = t0[1]);
    u = v.zx = w;                   T t0; u = (t0 = w, v[2] = t0[0], v[0] = t0[1], t0);
    bool e = a == c;                T t0; bool e = ((t0 = (a == c)), (bool)((t0[0] & t0[1] & t0[2]) != 0));
    bool d = v != x;                T t0; bool d = ((t0 = (v != x)), (bool)((t0[0] | t0[1] | t0[2] | t0[3]) != 0));
    bool m = v == x;                T t0; bool m = ((t0 = (v == x)), (bool)((t0[0] & t0[1] & t0[2] & t0[3]) != 0));
    Vec4 k = { p, 1 };              main__Vec4 k = {p[0], p[1], p[2], 1};
    Vec4 q = (Vec4){ v.xy, v.zw };  main__Vec4 q = (main__Vec4){v[0], v[1], v[2], v[3]};
    Vec4 r = (Vec4){ f(), 1 };      T t2; main__Vec4 r = (main__Vec4)(t2 = main__f(), (V4){t2[0], t2[1], t2[2], 1});
    Vec4 s = { h().zy, 7, 8 };      T t0; main__Vec4 s = (t0 = main__h(), (V4){t0[2], t0[1], 7, 8});
    ```

    Why each form is C23-equivalent to its Cove meaning: each value read more than once is evaluated once, by the assignment to its temporary, which has the value's own type, so no conversion happens; the comma operator sequences that assignment before the reads; a brace list's items are evaluated in an unspecified order (C23 6.7.11), so a temporary is assigned before the list, in a comma expression, never inside it; an operand that names a variable is read directly, since reading it again has no effect, unless it is `volatile`, whose every read counts. A write whose value is thrown away leaves out the final `, t0`. A vector operation that needs a temporary is allowed only in a function body. The generated C passes `-Wno-psabi`: clang otherwise warns that a vector of 32 bytes or more passed by value without AVX changes the ABI, which matters only between objects built with different flags.
