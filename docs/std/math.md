# std::math

[The standard library](README.md)

`std::math` is linear algebra over the vector and matrix types of [std::types](types.md), in `float` and in `double`.
It gives the vectors methods such as `v.dot(w)`, `v.normalize()` and `a.cross(b)`, and the square matrices
`m.transpose()`, `m.determinant()` and `m.inverse()`. It builds transforms and camera matrices, such as
`Mat4f::perspective(…)`, and it adds the quaternions `Quatf` and `Quatd`. Every function is `inline` vector code with
no allocation. `import std::math;` passes on the twelve types it works on: `Vec2f` to `Vec4f`, `Vec2d` to `Vec4d`,
`Mat2f` to `Mat4f` and `Mat2d` to `Mat4d`.

```cove
// orbit.cove
import std::math { Vec3f, Vec4f, Mat4f, Quatf };
import std::io;

int main() {
    // A camera 5 units out on z looking at the origin, a 1-radian field of view, an 800×600 window.
    Mat4f view = Mat4f::look_at((Vec3f){ 0, 0, 5 }, (Vec3f){}, (Vec3f){ 0, 1, 0 });
    Mat4f projection = Mat4f::perspective(1, 800.0f / 600, 0.1f, 100);
    Mat4f camera = projection * view;
    Vec4f viewport = { 0, 0, 800, 600 };
    Quatf turn = Quatf::from_axis_angle((Vec3f){ 0, 1, 0 }, 0.5f);
    Vec3f point = { 1, 1, 0 };

    for (int step = 0; step < 4; step++) {
        Vec3f window = camera.project(point, viewport);

        io::printf("step %d: x %.1f, y %.1f, depth %.4f\n", step, window.x, window.y, window.z);
        point = turn.rotate(point);
    }

    return 0;
}
```

It prints:

```console
step 0: x 509.8, y 409.8, depth 0.9810
step 1: x 488.0, y 400.2, depth 0.9827
step 2: x 450.8, y 394.0, depth 0.9839
step 3: x 406.5, y 391.6, depth 0.9843
```

[The `std::math` reference](../api/std/math.md) gives each function with what it does, its error where it rounds, and
its cost.

## What std::math is not

`std::math` covers vectors of 2 to 4 lanes, square matrices of 2×2 to 4×4 and quaternions. It is not a general linear
algebra library:

- It has no N×N matrices and no LU, QR, SVD or eigen decompositions.
- It has no solvers and no `long double` forms.
- Its 4×4 inverse uses the block cofactor method. That is fast, but less stable than LU with pivoting on a nearly
  singular matrix.

The scalar functions of `math.h`, such as `sinf`, are `std::libc::math`'s ([std::libc](libc.md)). Both modules bind
the name `math`, so a program that imports both renames one: `import std::libc::math as cmath;`.

## float and double

Every function exists for both element types. The names follow the lane type: `Vec3f` and `Vec3d`,
`Mat4f::perspective` and `Mat4d::perspective`, `Quatf` and `Quatd`. The `double` forms give about 16 digits where
`float` gives about 7, for work such as large worlds or simulations that accumulate.

A `double` vector takes twice the bytes. Without AVX in the C flags, the C compiler splits a `Vec4d` into two 16-byte
registers, and most `double` functions took 1.5 to 1.9 times as long as their `float` forms
([How std compares](../performance.md)). Choose `double` where the precision matters more than the time.

## Vectors

`FloatVector` and `DoubleVector` are the traits that `Vec2f` to `Vec4f` and `Vec2d` to `Vec4d` implement, so a generic
function can take any of them.

| Method | Does |
| --- | --- |
| `dot`, `length`, `length_squared`, `distance` | the scalar products and lengths |
| `normalize` | the vector of length 1 in the same direction |
| `lerp(other, t)` | the point a fraction `t` of the way to `other` |
| `min`, `max`, `clamp`, `abs`, `sqrt`, `floor`, `ceil`, `round` | lane by lane, through clang's elementwise builtins |
| `sin`, `cos`, `sincos` | lane by lane, in radians; `sincos` returns `(Self, Self)` |
| `normalize_fast`, `sin_fast`, `cos_fast`, `sincos_fast` | faster estimates, below |
| `cross` | `Vec3f` and `Vec3d` only |

A caller with one angle uses one lane: `Vec4f s, Vec4f c = (Vec4f){ angle }.sincos();`. `std::math` has no scalar
wrappers.

## Matrices

`FloatMatrix` and `DoubleMatrix` give `Mat2f` to `Mat4f` and `Mat2d` to `Mat4d` their `transpose()`,
`determinant()` and `inverse()`. The rest are functions of each type, called through it, such as `Mat4f::identity()` or
`math::Mat4f::identity()`:

| Function | Does |
| --- | --- |
| `identity()` | ones on the diagonal, for every square shape |
| `Mat4f::translation`, `rotation`, `scaling` | the transforms of an offset, of an angle about a unit axis, and of factors |
| `m.translate(v)`, `m.scale(v)` | `m` times a translation or a scaling, without the full product |
| `Mat4f::look_at(eye, target, up)` | the view of a camera |
| `Mat4f::perspective`, `perspective_gl` | the perspective projections, depth 0 to 1 and -1 to 1 |
| `Mat4f::ortho`, `ortho_gl` | the orthographic projections, depth 0 to 1 and -1 to 1 |
| `m.project`, `project_gl`, `unproject`, `unproject_gl` | a point to window coordinates and back |
| `m.inverse_affine()`, `m.inverse_rigid()` | cheaper inverses of an affine matrix and of a rotation with a translation |
| `m.to_quat()` | the rotation a `Mat3f` or `Mat4f` holds, as a quaternion |
| `Mat3f::load_packed`, `m.store_packed` | the copy to and from a packed `float[3][3]` |

`Mat3f` pads each column to four lanes, so it takes 48 bytes where cglm's and glm's `mat3` take 36.
`Mat3f::load_packed(p)` and `m.store_packed(p)` copy the nine elements at such a library's boundary; `Mat3d` has the
same pair for `double[3][3]`.

## Quaternions

`Quatf` and `Quatd` hold one vector, `v`, of `(x, y, z, w)`, `w` the real part, as glam, cglm and DirectXMath store
it. The field is public, so a quaternion uploads or swizzles as its vector. Its zero value is not a rotation:
`Quatf::identity()` is.

| Function | Does |
| --- | --- |
| `Quatf::from_axis_angle(axis, angle)` | the rotation by `angle` about a unit axis |
| `a * b` | Hamilton's product, `b`'s rotation first, through `std::ops::Mul` |
| `q.rotate(v)` | `v` rotated, without building a matrix |
| `conjugate`, `inverse`, `normalize`, `dot` | as their names say |
| `nlerp`, `slerp`, `slerp_fast` | the rotation a fraction `t` of the way to another, along the shorter arc |
| `to_mat3`, `to_mat4` | the rotation matrices |

## Conventions

- Vectors are columns, and `m * v` transforms `v`. `m[c][r]` is column `c`, row `r`, as GLSL's.
- Coordinates are right-handed: a camera looks down -z with +y up.
- `perspective` and `ortho` map depth to 0..1, for Vulkan, Direct3D, Metal, WebGPU and SDL3's GPU API. The `_gl` forms
  map it to -1..1, OpenGL's.
- Swapping `near` and `far` gives reverse-Z.
- Vulkan's y points down: flip it with `p[1].y = -p[1].y;` on the projection `p`.
- Angles are in radians.
- An axis and a quaternion passed for a rotation must have length 1. Debug builds assert it of the axis, within glam's
  2e-4 of 1.
- A singular matrix or a zero vector gives infinities or NaNs, as cglm, glm and DirectXMath do; `determinant()` tells
  a caller that must know.

## Fast forms

The plain names are the accurate functions. Each `_fast` form trades accuracy for speed, and the name tells the
reader of the call. The library's own functions, such as `Mat4f::rotation` and `slerp`, always use the accurate ones.

| Function | Error, measured | Time |
| --- | --- | --- |
| `normalize`, `Vec3f` | at most 2.5 ulp of each lane | |
| `normalize_fast`, `Vec3f` | at most 4.1 ulp on x86-64, 3.1 on AArch64 | about 0.6 of `normalize`'s |
| `normalize`, `Vec3d` | at most 2.5 ulp | |
| `normalize_fast`, `Vec3d` | at most 2.6 ulp; on x86-64 only while the squared length is within `float`'s range | about 0.85 of `normalize`'s |
| `slerp`, `Quatf` | at most 2.7e-7 | |
| `slerp_fast`, `Quatf` | at most 2.9e-5 from `slerp` | about a third of `slerp`'s |
| `slerp`, `Quatd` | at most 3.6e-16 | |
| `slerp_fast`, `Quatd` | at most 2.9e-5 from `slerp`, the polynomial's error | about a fifth of `slerp`'s |

`normalize_fast` takes the processor's reciprocal square root estimate and refines it: `rsqrtss` on x86-64, `frsqrte` on
AArch64. Its results differ between the two, so a program whose results must not depend on the processor's estimate uses
`normalize`. On other targets `normalize_fast` multiplies by `1 / sqrt` of the squared length, a rounding or two from
`normalize`.

## Sine and cosine

| Form | Polynomial | Error, measured | ns per angle, `-O2` / AVX2 |
| --- | --- | --- | --- |
| `float` `sin`, `cos`, `sincos` | DirectXMath's, degree 11 and 10 | at most 2.0e-7 in [-4π, 4π] | 1.2 / 0.83 |
| `float` `sin_fast`, `cos_fast`, `sincos_fast` | DirectXMath's, degree 7 and 6 | sine 1.7e-6, cosine 9.4e-6 | 0.90 / 0.59 |
| `double` `sin`, `cos`, `sincos` | fdlibm's, degree 13 and 14 | at most 0.80 ulp; glibc's are within 0.52 | 3.3 / 1.7 |
| `double` `sin_fast`, `cos_fast`, `sincos_fast` | the `float` fast polynomial in `double` lanes | sine 1.5e-6, cosine 9.2e-6 | 1.4 / 0.50 |

The times are per angle over 1,024 angles, four lanes a call, from [How std compares](../performance.md). The `float`
error grows with the angle as `float`'s spacing does, to 3.5e-6 in [-100, 100]. The `double` forms hand a call with a
lane of 2^20 or more in size, or infinite, to the C library's `sin` and `cos`, every lane of it. A `double` caller gains
speed from the fast forms, not accuracy.

## How it works

- **The 4×4 inverse** splits the matrix into four 2×2 blocks and builds the inverse from their determinants and
  adjugates, in vector operations with no branch. The 3×3 inverse takes its rows from three cross products.
- **Sine and cosine** reduce each lane to [-π, π] by rounding `x / 2π` with a magic number, so SSE2 needs no rounding
  instruction, reflect it into [-π/2, π/2] and evaluate a minimax polynomial. One evaluation gives four lanes, so
  `slerp`'s two sines cost one. `double` reduces by π/2 in three parts, as fdlibm does, before its kernels.
- **`slerp`** takes libm's `acosf` or `acos` for its angle. `slerp_fast` is David Eberly's polynomial estimate, with no
  inverse cosine.
- **`std::math::simd`**, a leaf module, holds what differs by architecture: the 4×4 inverses and the reciprocal square
  roots. Its portable file serves every target; `simd.x86_64.cove` and `simd.aarch64.cove` replace pieces of it
  ([Instruction sets](../build/compiling.md#instruction-sets)).

[How std compares](../performance.md) measures `std::math` against cglm, glm, DirectXMath and glam.
