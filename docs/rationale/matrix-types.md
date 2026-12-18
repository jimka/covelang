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
typedef struct cove_float_x4x4__ { V4 c[4]; } cove_float_x4x4__;    // in cove_types.h, one per shape, with the macros cove_x86__ and cove_avx__
typedef cove_float_x4x4__ matrices__Mat4;                         // in matrices.types.cove.h
matrices__Mat4 matrices__translation(V4 by) {
    return (matrices__Mat4){{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, [3] = {by[0], by[1], by[2], 1}}};
}
matrices__Mat4 matrices__combine(matrices__Mat4 a, matrices__Mat4 b) {
    return (cove_avx__((…), ((cove_float_x4x4__){ { cove_x86__((((a.c[0] * b.c[0][0] + a.c[2] * b.c[0][2]) + (a.c[1] * b.c[0][1] + a.c[3] * b.c[0][3]))),
                                                                  (a.c[0] * b.c[0][0] + a.c[1] * b.c[0][1] + a.c[2] * b.c[0][2] + a.c[3] * b.c[0][3])),
                                                       … } })));
}
V4 matrices__apply(matrices__Mat4 m, V4 p) {
    return (cove_avx__((…), (cove_x86__((((m.c[0] * p[0] + m.c[2] * p[2]) + (m.c[1] * p[1] + m.c[3] * p[3]))),
                                        (m.c[0] * p[0] + m.c[1] * p[1] + m.c[2] * p[2] + m.c[3] * p[3])))));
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

A product with a matrix on the left prints the form measured fastest for each target, and macros of the prelude choose it. With AVX, a paired form fills each 256-bit register with two columns, as cglm's AVX kernel does; without AVX, an optimized x86-64 build pairs 2-row `float` matrices in 128-bit registers. Where a sum over four columns is not paired on x86-64, it adds as two halves, which shortens the chain of dependent adds. Elsewhere the columns above stay. Speed decides the order of the additions, so a product can differ in its last bit between targets (spec 7.17).

**Cost.**

- A 4×4 product is 16 vector multiply-adds: about 2.8 ns at `-O2`. With AVX it is 8, two columns to a 256-bit register: 1.3 ns with `-march=x86-64-v3`, against 2.1 unpaired and 1.5 for cglm's AVX kernel. A 3×3 takes 1.0 ns there, against 1.3, and a 2×2 0.5 ns already with SSE2, against 0.75 (clang 20, Ryzen 9 7900, 2026-12-18).
- A matrix times a vector is 4 of them, about 0.7 ns. With AVX it is 2 and an add of halves, 0.6 ns against 0.8.
- Where a product's result feeds the next, adding four columns as two halves shortens the chain: a `double<4,4>` product takes 3.2 ns instead of 4.5 with `-march=x86-64-v3`.
- A vector times a matrix is the slower direction when the matrix changes with each vector: about 1.5 ns, twice the other, as gathering the rows costs shuffles. When one matrix transforms many vectors, clang gathers its rows once, and both directions cost 0.7 ns.
- A value read more than once costs a local, which clang keeps in registers.
- The prelude's 18 struct typedefs and the two macros that choose a product's form are in every generated file. A product prints each of its forms, about 3.4 KB of C for a 4×4 against 0.4, and 100 such products compile in 0.14 s at `-O2` against 0.12.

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
- One summation order on every target: each order is slower somewhere. The halved order costs Cortex-A76 and SiFive X280 a fifth of their throughput, and the columns' order makes a chain of `double<4,4>` products take 4.5 ns against 3.2 on x86-64.
- The paired form at `-O0`: clang keeps its union copies, 22.9 ns for a 4×4 product against 7.6.
- Pairs on AArch64 and RISC-V: Neon's 128-bit registers hold one `float<4>` column, and a 2×2 product took 13 instructions on AArch64 against 6.
- The halved order inside the paired form: it makes a 4×4 product 1.8 ns against 1.3 with `-march=x86-64-v3`.
- cglm's own kernel, which pairs column `i` with column `i + 1` in swapped halves: it needs a lane swap per pair, which repeating the column avoids.
- A vector times a matrix in pairs of rows: with AVX2 a 4×4 took 1.86 ns against 1.20; only 2×2 gained.
