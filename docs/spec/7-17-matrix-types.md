# 7.17 Matrix types

A matrix type holds 2 to 4 columns. Each column is a vector (7.11) of 2 to 4 `float` or `double` lanes. The notation and the layout are GLSL's, and `*` is the linear-algebra product.

```cove
typedef float<4,4> Mat4;
typedef float<3,4> Mat3x4;    // 3 columns of float<4>, GLSL's mat3x4

float<2,2> rotation(float c, float s) {
    return (float<2,2>){ { c, s }, { -s, c } };
}
```

- **Declaring.** `float<C,R>` is a matrix of C columns of `float<R>`, so GLSL's `mat3x4` is `float<3,4>`. The element type is the keyword `float` or `double`, with qualifiers and other specifiers in any order before `<` (`const double<3,3>`, `float const<4,4>`), or a type parameter bounded by `ops::Float` (8.4), `T<4,4>`, which each copy makes its argument's matrix. A typedef name before two counts is an error, a typedef of a type parameter included; a typedef of the whole matrix names it instead. Each count is a decimal integer literal from 2 to 4. A matrix type works where a vector type does (7.11), casts aside: in declarations, parameters, return types, members, compound literals, `sizeof`, `typeof`, impl heads and type arguments. A matrix cannot be `atomic` (`atomic float<4,4>`, `atomic(Mat4)`, `atomic Mat4`), an error where `atomic` is written: C would load and store it through libatomic, which takes a hidden lock for any matrix over 16 bytes, every shape but `float<2,2>`, and needs `-latomic`.

    | Written | Result |
    | --- | --- |
    | `float<4,4>`, `double<2,3>`, `float const<4,4>` | a matrix |
    | `T<4,4>` with `T: ops::Float` | a matrix of `T` elements |
    | `Real<4,4>` with `typedef float Real;` or `typedef T Real;` | an error: `a matrix's elements are written 'float' or 'double', or as a type parameter bounded by 'ops::Float', as in 'float<4,4>' or 'T<4,4>'; a typedef names the whole matrix: 'typedef float<4,4> Mat4;' (spec 7.17)` |
    | `int<4,4>`, `long double<2,2>`, `bitint(8)<2,2>`, `U<2,2>` for a `U` without `ops::Float` | an error: the elements are `float`, `double` or a type parameter bounded by `ops::Float` |
    | `float<5,4>`, `float<4,1>` | an error: 2 to 4 columns and 2 to 4 rows |
    | `float<4,4u>`, `float<4, N>` | an error: the counts are decimal integer literals |
    | `float<4, 4, 4>` | an error: `>` must close the list after two counts |

- **Layout.** A matrix is column-major: its columns in order, each a vector. A 3-row column is stored as 4 lanes, as a 3-lane vector is (7.11), so a `float<3>` column takes 16 bytes and a `double<3>` column 32. A matrix is aligned as its column vector, and the target decides a vector's alignment. A 32-byte column, `double<3>` or `double<4>`, is aligned to 32 on x86-64 and RISC-V 64 and to 16 on AArch64. The other columns have the same alignment on all three targets.

    | Type | Size | Alignment |
    | --- | --- | --- |
    | `float<2,2>` | 16 | 8 |
    | `float<3,3>` | 48 | 16 |
    | `float<4,4>` | 64 | 16 |
    | `float<4,3>` | 64 | 16 |
    | `double<2,2>` | 32 | 16 |
    | `double<4,4>` | 128 | 32 on x86-64 and RISC-V 64, 16 on AArch64 |

    This is GLSL's std430 layout for every shape. It is also std140's for 3 and 4 rows; std140 gives a 2-row column 16 bytes. glm's and cglm's `mat2` and `mat4` have this layout, while their `mat3` packs into 36 bytes.

- **Types.** Two matrix types are the same when their element types and both counts agree. Typedefs are transparent. Messages write a matrix type as `float<3,4>`.
- **Columns and elements.** `m[c]` is column `c`, an lvalue of the column vector type, qualified as the matrix is: a column of a `const` matrix is `const`, and a write to it or to one of its lanes is an error (7.1). `0[m]` is an error too: a matrix stands before its index. So `m[c] = v`, `&m[c]`, a swizzle such as `m[3].xyz = pos`, and a method on a column all work. `m[c][r]` is a lane of that column, with a lane's rules (7.11): it has no address, and a method called on it gets a copy. A constant column index at or past the column count is an error; an index computed at run time is not checked. `[]` keeps C's meaning on a pointer, so a method reads a column of its matrix as `(*self)[c]`.
- **Operators.** With `float<C,R> a`, `float<K,C> b`, `float<C> v`, `float<R> w`, a scalar `s` of an arithmetic type other than a complex one, and `Mat2` for `float<2,2>`:

    | Operands | Result | Meaning |
    | --- | --- | --- |
    | `a * b` | `float<K,R>` | the product: column `k` is `a * b[k]` |
    | `a * v` | `float<R>` | the product: the sum of `a[i] * v[i]` |
    | `w * a` | `float<C>` | GLSL's row-vector product: lane `c` is `dot(w, a[c])`, the same numbers as `transpose(a) * w` |
    | `a + a2`, `a - a2`, both `float<C,R>` | `float<C,R>` | element by element |
    | `a * s`, `s * a`, `a / s`, `s / a`, `a + s`, `s + a`, `a - s`, `s - a` | `float<C,R>` | each element with `s` |
    | `-a`, `+a` | `float<C,R>` | element by element |
    | `&a` | `float<C,R> *` | as for any object |
    | `Mat2 * float<3,2>`, `float<3> * float<2,2>`, `a / a`, `a == a`, `a < a`, `a % s`, `a & a`, `a && s` | an error | |
    | `!a`, `~a`, `++a`, `--a`, `a++`, `a--`, `*a` | an error | |
    | `a *= b`, `a += b`, any compound assignment with a matrix | an error | write `m = m * n` |

    In a product, `b`'s rows must equal `a`'s columns, `v`'s lanes `a`'s columns, and `w`'s lanes `a`'s rows. The element types must agree in a product, in `+` and `-`, and between a matrix and a vector. A scalar converts to the element type as by assignment, so beside `T` elements a number literal becomes a `T` and a `double` is an error (8.4). A matrix is no condition.

- **Conversions.** A matrix converts only to and from its own type, qualifiers aside. `float<4,4> m = 1;` is an error, since a scalar has no diagonal meaning; so is `float<4,4> m = n;` with a `float<3,3> n`. The rule holds through pointers too, as for vectors (7.11), and through the arrays behind them, qualifiers aside. With a `float<3,4> a`, a `float<3,4> *pa` and a `float<3,4> arr[2]`, `float<4,3> *p = &a;`, `double<3,4> *d = &a;`, `float *f = &a;`, `float<4> *col = &a;`, `int *ip = &pa;` and `float *g = &arr;` are errors, and so are the reverse directions, such as `float<3,4> *q = f;`. A pointer to a matrix converts to and from `void *`, one pointer level deep only, so `void **vv = &pa;` is an error. `const float<3,4> *k = &a;` adds a qualifier and is allowed. A cast, such as `(float *)&a`, converts a pointer to a matrix to any pointer type, as in C. A cast to or from a matrix is an error, as for a structure (7.1, C23 6.5.5). In a generic body, a conversion that a type parameter behind a pointer decides, such as `float *f = p;` with a `T *p`, is judged in each copy with its type arguments put in, and an error is reported at the use that makes the copy (8.4).
- **Brace lists.** A matrix's brace list holds its columns in order. Each column is a brace list of its own, a vector's, so a vector item spreads (7.11), or a column vector value. `[c] =` designates a column, and missing columns are zero. A matrix member or element of an enclosing list has its own braces (5.5).

    | Cove | Result |
    | --- | --- |
    | `float<2,2> r = { { 0, 1 }, { -1, 0 } };` | columns `(0, 1)` and `(-1, 0)` |
    | `float<4,4> t = { [3] = { 5, 6, 7, 1 } };` | column 3 set, the others zero |
    | `float<2,2> z = {};` | every element zero |
    | `float<2,2> e = { 1, 0, 0, 1 };` | an error: `[0]` needs braces of its own |

- **Impls, generics, bounds.** A matrix type takes impls as a vector type does (3.8): `trace` in `impl float<2,2>` in module `main` is `main__float_x2x2__trace`; a static function is called through a typedef, `Mat2::identity()` (3.4). It may be a type argument (8.3), with the mangled form `float_x4x4` (8.5). It satisfies no operator trait (8.8). A family impl, `impl<T: ops::Float> T<4,4>`, gives its functions to both matrices of one shape (8.6).
- **Lowering.** The prelude, `cove_types.h`, declares a struct for each element type and shape, 18 in all: `typedef struct cove_float_x3x4__ { <float<4>> c[3]; } cove_float_x3x4__;`, its member `c` the array of columns, each spelled as 7.11 spells a vector, and two macros that choose a product's form (below). A matrix type prints as that struct's name, its qualifiers before it; one of `T` elements prints in each copy as its argument's, `T<2,2>` as `cove_float_x2x2__` in the copy for `float` and `cove_double_x2x2__` in the copy for `double`. Each operator prints as vector arithmetic on the columns. With `float<2,2> r, n`, `float<2> x`, `float<2,2> f()`, `T t0;` for each temporary's declaration, `M` for `cove_float_x2x2__` and `V` for `float<2>`'s spelled type, in module `main`:

    ```text
    float<2> y = r * x;             V y = (cove_x86__((…), (r.c[0] * x[0] + r.c[1] * x[1])));
    float<2> z = x * r;             V z = ((V){ r.c[0][0], r.c[1][0] } * x[0] + (V){ r.c[0][1], r.c[1][1] } * x[1]);
    M p = r * n;                    M p = (cove_x86__((…), ((M){ { r.c[0] * n.c[0][0] + r.c[1] * n.c[0][1], r.c[0] * n.c[1][0] + r.c[1] * n.c[1][1] } })));
    M q = f() * n;                  T t0; M q = (t0 = main__f(), cove_x86__((…), ((M){ { t0.c[0] * n.c[0][0] + t0.c[1] * n.c[0][1], … } })));
    M s = r * 2;                    [[maybe_unused]] float t1; M s = (t1 = 2, (M){ { r.c[0] * t1, r.c[1] * t1 } });
    M d = r - n;                    M d = ((M){ { r.c[0] - n.c[0], r.c[1] - n.c[1] } });
    M g = -r;                       M g = ((M){ { -r.c[0], -r.c[1] } });
    float e = r[1][0];              float e = r.c[1][0];
    r[1].y = 5;                     r.c[1][1] = 5;
    float<2,2> u = { { 0, 1 } };    M u = {{{0, 1}}};
    ```

    A designator that indexes a matrix inside an enclosing list prints `.c` before its index: `{ .m[1] = { 1, 1 } }` prints `{.m.c[1] = {1, 1}}`.

    `w * a` sums, over the rows `i`, a vector literal of lane `i` of each column times `w[i]`, so it never reads a 3-row column's padding lane. Each operand read more than once is held in a temporary declared before the statement, as in 7.11: level 0 for the left or only operand, level 1 for the right. A scalar operand is always held, with the element type. An operand that names a variable that is not `volatile` is read directly.

    A matrix times a matrix or a vector prints the forms measured fastest for each target, and the prelude's macros choose among them. `cove_x86__(F, O)` is `F` where `__OPTIMIZE__` and `__SSE2__` are both defined, that is in an optimized x86-64 build, and `O` otherwise. `cove_avx__(F, O)` is `F` where `__OPTIMIZE__` and `__AVX__` are both defined, and `O` otherwise.

    A sum over four columns, a column of `a * b` or the whole of `m * v`, prints `cove_x86__(((t0 + t2) + (t1 + t3)), (t0 + t1 + t2 + t3))`, where `ti` is the term of column `i` above. A product that C computes at run time also prints a paired form `P`, in which one vector twice a column's width holds two columns. That covers every product in a function body, except in the initializer of a `static`, `thread_local` or `constexpr` object. With `X` the form above, it prints `cove_x86__((P), (X))` where two of the left matrix's stored columns take 16 bytes (`float<2>` columns), and `cove_avx__((P), (X))` where they take 32 (`float<3>`, `float<4>` and `double<2>` columns). With 64 bytes (`double<3>` and `double<4>` columns), it prints `X` alone.

    In `P` for `a * b`, pair `j` holds result columns `2j` and `2j + 1`. It sums over `i`, in order, `a`'s column `i` repeated in both halves times lane `i` of `b`'s column `2j` spread over the low half and of `b`'s column `2j + 1` over the high half. `b`'s columns are read as such pairs through a union of `b`'s struct and an array of double-width vectors, and the result through a union of an array of the pairs and the result's struct. An odd last result column is `X`'s, repeated in both halves of the last pair. In `P` for `m * v`, `m`'s columns `2j` and `2j + 1` share a vector, multiplied by lanes `2j` and `2j + 1` of `v`. These products are summed over `j`, the two halves are added, and an odd last column's term is added last.

    Cove does not fix the order in which a product adds its terms: each target takes the order that computes it fastest. A product's result can therefore differ in the last bit between targets, between optimization levels, and between a constant initializer and the same product at run time. It can also differ between `(a * b)[k]` and `a * b[k]` in one build. The C compiler may also contract a multiply and an add (C23 7.12.2), as for any C expression.

    Why each form is C23-equivalent to its Cove meaning: the assignments to the temporaries run before the reads, sequenced by the comma operator. Each temporary has its operand's type, or the element type, to which the scalar converts as by assignment. A compound literal of the struct holds the result's columns in order. The paired and halved forms read each operand more than once; each is a variable or a temporary, as above. A union written as one member and read as another reinterprets the bytes (C23 6.5.3.4). Two adjacent columns are adjacent elements of `c`, so they fill one double-width vector. An operation that needs a temporary is allowed only in a function body.
