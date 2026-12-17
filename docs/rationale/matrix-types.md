# Matrix types

`float<4,4>` is a matrix of four columns of `float<4>`, and `*` is the matrix product. Rules: [spec 7.17](../spec/7-17-matrix-types.md).

```cove
// matrices.cove
typedef float<4,4> Mat4;

Mat4 translation(float<3> by) {
    return (Mat4){ { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 }, [3] = { by, 1 } };
}

Mat4 combine(Mat4 a, Mat4 b) {
    return a * b;
}

float<4> apply(Mat4 m, float<4> p) {
    return m * p;
}

float<4> apply_row(float<4> p, Mat4 m) {
    return p * m;
}
```
```c
// generated C, abridged; V4 is typeof(float __attribute__((vector_size(4 * sizeof(float)))))
typedef struct cove_float_x4x4__ { V4 c[4]; } cove_float_x4x4__;    // in cove_types.h, one per shape
typedef cove_float_x4x4__ matrices__Mat4;                         // in matrices.types.cove.h
matrices__Mat4 matrices__translation(V4 by) {
    return (matrices__Mat4){{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, [3] = {by[0], by[1], by[2], 1}}};
}
matrices__Mat4 matrices__combine(matrices__Mat4 a, matrices__Mat4 b) {
    return ((cove_float_x4x4__){ { a.c[0] * b.c[0][0] + a.c[1] * b.c[0][1] + a.c[2] * b.c[0][2] + a.c[3] * b.c[0][3],
                                   …,
                                   a.c[0] * b.c[3][0] + a.c[1] * b.c[3][1] + a.c[2] * b.c[3][2] + a.c[3] * b.c[3][3] } });
}
V4 matrices__apply(matrices__Mat4 m, V4 p) {
    return (m.c[0] * p[0] + m.c[1] * p[1] + m.c[2] * p[2] + m.c[3] * p[3]);
}
V4 matrices__apply_row(V4 p, matrices__Mat4 m) {
    return ((V4){ m.c[0][0], m.c[1][0], m.c[2][0], m.c[3][0] } * p[0] + (V4){ m.c[0][1], m.c[1][1], m.c[2][1], m.c[3][1] } * p[1] +
            (V4){ m.c[0][2], m.c[1][2], m.c[2][2], m.c[3][2] } * p[2] + (V4){ m.c[0][3], m.c[1][3], m.c[2][3], m.c[3][3] } * p[3]);
}
```

**Why.** Cove takes GLSL's notation and layout. `float<C,R>` is C columns of `float<R>`, and `m[c][r]` is one element. This gives the same names and bytes as GLSL's std430 blocks, glm and cglm, so code that feeds shaders ports with no conversion and no renaming.

A matrix lowers to a struct of column vectors, and each operator to vector arithmetic on the columns, which clang compiles to SSE, AVX or NEON. Measured with clang 20.1.2, in ns per operation:

| Operation | Struct of columns | clang's `matrix_type` | `float[4][4]` |
| --- | --- | --- | --- |
| 4×4 × 4×4, `-O2` | 2.9 | 2.9 | 6.0 |
| 4×4 × 4×4, `-O2 -march=x86-64-v3` | 2.3 | 2.4 | 3.3 |
| 3×3 × 3×3, `-O2` | 1.6 | 2.9 | — |
| 4×4 × vector, `-O2` | 0.72 | 0.70 | — |

`*` is the product because that is what game math means by it. `v * m` is GLSL's row-vector product, the implicit transpose of vᵀM, since GLSL and HLSL take it. A scalar keeps its vector meaning: `m * 2.0f` scales every element.

`v * m` gathers each row of the matrix from its columns and sums the rows times the vector's lanes. That reads only the real lanes of a 3-row column, never its padding.

**Cost.**

- A 4×4 product is 16 vector multiply-adds: about 3 ns at `-O2`, and 2.3 ns with AVX2 and FMA.
- A matrix times a vector is 4 of them, about 0.7 ns.
- A vector times a matrix is the slower direction when the matrix changes with each vector: about 1.5 ns, twice the other, as gathering the rows costs shuffles. When one matrix transforms many vectors, clang gathers its rows once, and both directions cost 0.7 ns.
- A value read more than once costs a local, which clang keeps in registers.
- The prelude's 18 struct typedefs are in every generated file.

**Not chosen.**

- clang's `matrix_type` extension: it packs a 3-row matrix into 36 bytes, indexes rows first, and has no column subscript and no matrix × vector operator.
- `float[4][4]`: half the speed at `-O2`.
- A scalar as a diagonal matrix, `float<4,4> m = 1;`: a scalar keeps its vector meaning.
- Row-major `m[r][c]`: it breaks the match with GLSL, glm and cglm.
- A built-in quaternion type: a `std::math` struct over `float<4>` with `std::ops::Mul` does the job.
- `_Atomic` matrices: C would load and store them through libatomic, which takes a hidden lock for any matrix over 16 bytes; a mutex says so openly.
- `m++` as GLSL's add one to every element: `m = m + 1` says it, and `m *= n` is an error too.
- A helper function per product: slower at `-O0`, 11 ns against 8, and no simpler.
- `v * m` as a dot product per lane: clang compiles it to horizontal sums, slower at `-O2`, 1.7 ns against 1.5 for 4×4 and 1.5 against 1.2 for 3×3.
