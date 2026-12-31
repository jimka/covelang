# std::math

[The standard library](README.md)

`std::math` is linear algebra over the vector and matrix types of [std::types](types.md), in `float` and in `double`.
It gives the vectors methods such as `v.dot(w)`, `v.normalize()` and `a.cross(b)`, and the square matrices
`m.transpose()`, `m.determinant()` and `m.inverse()`. It builds transforms and camera matrices, such as
`Mat4f::perspective(…)`, and it adds the quaternions `Quatf` and `Quatd`. Every function is `inline` vector code with no
allocation, except that the loops of the [whole-array functions](#whole-arrays) are calls, and on x86-64 the [sine and
cosine](#sine-and-cosine) call their AVX2 and FMA copy where the processor has both. `import std::math;` passes on the
twelve types it works on, `Vec2f` to `Vec4f`, `Vec2d` to `Vec4d`, `Mat2f` to `Mat4f` and `Mat2d` to `Mat4d`, and
`Slice`, which the whole-array functions take.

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

One source serves both: each function is written once, in impls on the vector and matrix families and on `Quat<T>`
([spec 8.6](../spec/8-generics.md#86-generic-impls)), and a form measured for one element type replaces it for that
type. So a generic function may take either precision, `<T: ops::Float>(T<3> v)` or `math::Quat<T>`, and its calls run
each type's own measured form.

A `double` vector takes twice the bytes. Without AVX in the C flags, the C compiler splits a `Vec4d` into two 16-byte
registers, and most `double` functions took 1.5 to 1.9 times as long as their `float` forms
([How std compares](../performance.md)). Choose `double` where the precision matters more than the time.

## Vectors

`Vector<T>` is the trait that `Vec2f` to `Vec4f` implement as `Vector<float>` and `Vec2d` to `Vec4d` as
`Vector<double>`, so a generic function can take any vector of one lane type, `<V: math::Vector<float>>`, or of either,
`<V: math::Vector<T>, T: ops::Float>`, whose `T` a call reads from the vector's impl. Both traits take only `float` and
`double`, so a `T` they name is bounded by `ops::Float`.

| Method | Does |
| --- | --- |
| `dot`, `length`, `length_squared`, `distance` | the scalar products and lengths |
| `normalize` | the vector of length 1 in the same direction |
| `lerp(other, t)` | the point a fraction `t` of the way to `other` |
| `min`, `max`, `clamp`, `abs`, `sqrt`, `floor`, `ceil`, `round` | lane by lane, through clang's elementwise builtins |
| `sin`, `cos`, `sincos` | lane by lane, in radians; `sincos` returns `(Self, Self)` |
| `normalize_fast`, `sin_fast`, `cos_fast`, `sincos_fast` | faster estimates, below |
| `cross` | `Vec3f` and `Vec3d` only |

A caller with one or two angles uses a `Vec2f`, whose sine and cosine take one register:
`Vec2f s, Vec2f c = (Vec2f){ angle }.sincos();`. `std::math` has no scalar wrappers.

## Matrices

`Matrix<T>` gives `Mat2f` to `Mat4f`, as `Matrix<float>`, and `Mat2d` to `Mat4d`, as `Matrix<double>`, their
`transpose()`, `determinant()` and `inverse()`, so `<M: math::Matrix<T>, T: ops::Float>` takes a square matrix of
either element type. The rest are functions of each type, called through it, such as `Mat4f::identity()` or
`math::Mat4f::identity()`:

| Function | Does |
| --- | --- |
| `identity()` | ones on the diagonal, for every square shape |
| `Mat4f::translation`, `rotation`, `scaling` | the transforms of an offset, of an angle about a unit axis, and of factors |
| `Mat4f::affine(translation, rotation, factors)` | one matrix that scales, then rotates by a quaternion, then translates |
| `m.translate(v)`, `m.scale(v)` | `m` times a translation or a scaling, without the full product |
| `Mat4f::look_at(eye, target, up)` | the view of a camera |
| `Mat4f::perspective`, `perspective_gl` | the perspective projections, depth 0 to 1 and -1 to 1 |
| `Mat4f::ortho`, `ortho_gl` | the orthographic projections, depth 0 to 1 and -1 to 1 |
| `m.project`, `project_gl`, `unproject`, `unproject_gl` | a point to window coordinates and back |
| `m.inverse_affine()`, `m.inverse_rigid()` | cheaper inverses of an affine matrix and of a rotation with a translation |
| `m.to_quat()` | the rotation a `Mat3f` or `Mat4f` holds, as a quaternion |
| `Mat3f::load_packed`, `m.store_packed` | the copy to and from a packed `float[3][3]` |

`Mat4f::affine` is the way to build a matrix from a translation, a quaternion and scale factors. It takes 2.1 ns, where
the product `Mat4f::translation(t) * q.to_mat4() * Mat4f::scaling(s)` takes 5.0 and gives an equal matrix.

`Mat3f` pads each column to four lanes, so it takes 48 bytes where cglm's and glm's `mat3` take 36.
`Mat3f::load_packed(p)` and `m.store_packed(p)` copy the nine elements at such a library's boundary; `Mat3d` has the
same pair for `double[3][3]`.

## Quaternions

`Quatf` and `Quatd` are `Quat<float>` and `Quat<double>` of one generic struct, `Quat<T>`, and hold one vector, `v`, of
`(x, y, z, w)`, `w` the real part, as glam, cglm and DirectXMath store it. The field is public, so a quaternion uploads
or swizzles as its vector. Its zero value is not a rotation: `Quatf::identity()` is.

| Function | Does |
| --- | --- |
| `Quatf::from_axis_angle(axis, angle)` | the rotation by `angle` about a unit axis |
| `a * b` | Hamilton's product, `b`'s rotation first, through `std::ops::Mul` |
| `q * v`, `q.rotate(v)` | `v` rotated, without building a matrix; `*` takes a `Quatf` and a `Vec3f`, or a `Quatd` and a `Vec3d`, and `q * r * v` applies `r` first |
| `q.rotate_all(points, out)` | every vector of an array rotated, by way of the matrix ([Whole arrays](#whole-arrays)) |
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

An error given as within or at most a figure is a bound, derived or checked on every `float`; the others are the
largest found in random searches.

| Function | Error | Time |
| --- | --- | --- |
| `normalize`, `float` and `double` | within 2.5 ulp of each lane for two lanes, 3 for three, 3.5 for four, for a squared length from 1e-30 to 3.4e38, or from 1e-290 to 1.7e308 in `double` | |
| `normalize_fast`, `float` | within 9 ulp on any x86-64 processor and 5.1 on AArch64, for the same squared lengths; the largest found are 4.7 and 3.7 | about 0.6 of `normalize`'s |
| `normalize_fast`, `double` | within 3.1, 3.6 and 4.1 ulp for two, three and four lanes, for the same squared lengths; on x86-64 only while the squared length is within `float`'s range | about 0.67 of `normalize`'s in a loop of independent calls; no gain where each call waits for the last |
| `slerp`, `Quatf` | the largest found is 2.9e-7 from a `double` slerp on the same path | |
| `slerp_fast`, `Quatf` | the largest found is 2.9e-5 from `slerp` | under half of `slerp`'s |
| `slerp`, `Quatd` | the largest found is 5.6e-16 from a `long double` slerp on the same path | |
| `slerp_fast`, `Quatd` | the largest found is 2.9e-5 from `slerp`, the polynomial's error | about a quarter of `slerp`'s |

`normalize_fast` takes the processor's reciprocal square root estimate and refines it: `rsqrtss` on x86-64, `frsqrte` on
AArch64. Its results differ between the two, so a program whose results must not depend on the processor's estimate uses
`normalize`. On other targets `normalize_fast` multiplies by `1 / sqrt` of the squared length, a rounding or two from
`normalize`.

## Whole arrays

These functions do one thing to every element of an array, such as normalizing every normal of a mesh or moving every
point by one matrix. Most of them compute several elements at once, which a loop over the single calls cannot do.
They are functions of `Vec3f`, `Vec3d`, `Mat3f`, `Mat3d`, `Mat4f`, `Mat4d`, `Quatf` and `Quatd`, which a generic
function cannot reach. `translate_all` and `scale_all` are written once for `T<3>`, but as static functions they take
their lane type from a typedef, `Vec3f::scale_all` ([spec 8.6](../spec/8-generics.md#86-generic-impls)).

| Function | Does |
| --- | --- |
| `Vec3f::normalize_all(vectors, out)` | `normalize` of every vector, to the last bit |
| `Vec3f::normalize_all_fast(vectors, out)` | the same with one division per vector, within 4 ulp on every processor for the squared lengths of [`normalize`'s bound](#fast-forms) |
| `Vec3f::length_all(vectors, out)` | the length of every vector, to the last bit, into an array of `float` |
| `m.transform_points(points, out)` on `Mat4f` | every point times an affine matrix, one whose last row is 0, 0, 0, 1 |
| `m.transform_all(vectors, out)` on `Mat3f` | every vector times a 3×3 matrix, for directions and normals |
| `m.transform_all(vectors, out)` on `Mat4f` | every `Vec4f` times a 4×4 matrix, for points on their way into clip space |
| `m.transform_matrices(matrices, out)` on `Mat4f` | one matrix times every matrix, such as `view_projection * model[i]` |
| `Mat4f::affine_all(translations, rotations, factors, out)` | `Mat4f::affine` of every element of three arrays, to the last bit |
| `Vec3f::translate_all(points, offset, out)` | `p + offset` of every point |
| `Vec3f::scale_all(points, factors, out)` | `p * factors` of every point, one factor per axis |
| `q.rotate_all(points, out)` on `Quatf` | every point turned by one quaternion |

Arrays, slices and lists convert to the parameters in the call. The `[a:b]` form needs `import std::slice;` in the caller:

```cove
Vec3f::normalize_all(normals, normals);                          // an array, in place
world.transform_points(mesh, moved[0:mesh.len()]);               // a List<Vec3f> into an array
Vec3f::length_all(offsets, distances);                           // an array of float
view_projection.transform_all(corners, clip);                    // arrays of Vec4f
Mat4f::affine_all(positions, turns, sizes, models);              // the matrix of every object
view_projection.transform_matrices(models, models);              // and of every object on the screen
spin.rotate_all(normals, normals);                               // one quaternion over many vectors
```

The rules for `out`:

- It is at least as long as the input, or the call aborts, in every build. So does `affine_all` when `rotations` or
  `factors` is shorter than `translations`. The message names a line of `std::math`, such as `range 0:9 is not within a
  slice of length 4`; a debugger's backtrace names the call.
- It may be longer. The elements past the input's length keep their values.
- It is the same elements as the input, to work in place, or none of them. `length_all`'s and `affine_all`'s may not
  overlap an input at all. No build checks this.

Which call to use:

| Situation | Use |
| --- | --- |
| eight or more vectors in an array, the same work on each | the whole-array function |
| four to seven, `float` | the transforms; for normalizing and lengths, a plain loop costs the same |
| fewer | the single call |
| a loop that does more to each vector | the single calls; two passes over the data can cost more than they save |
| one quaternion over many vectors | `q.rotate_all(…)` from three in `float` and five in `double`; below that, a loop over `q.rotate(v)` can be faster |
| only an offset, or only factors | `translate_all` and `scale_all`, for convenience: about as fast as your own loop |
| two or three of scale, rotate and translate | one matrix from `Mat4f::affine`, then `transform_points`: one pass, for little more than the cost of one of them with AVX2 |
| the matrices of many objects | `Mat4f::affine_all`, then `view_projection.transform_matrices(…)` |
| normalizing where 4 ulp of error is as good as 3 | `normalize_all_fast`: about 0.8 of `normalize_all`'s time for `Vec3f` with AVX2 and 0.7 without; for `Vec3d`, 0.74 to 0.83 with AVX2 and 0.6 without |

What else to know:

- On x86-64 the functions ask the processor for AVX2, the 32-byte vector instructions, unless the build's flags
  already settle it. With AVX2 they take about half the time they take without, `Vec3d`'s `normalize_all_fast` two
  thirds and `Mat4d`'s `affine_all` three quarters. `translate_all` and `scale_all` do not ask.
  [Compiling](../build/compiling.md#instruction-sets) names the flag that gives every function AVX2, and the macro that
  stops the question.
- Importing `std::math` adds about 5 KB to an x86-64 release build that has no other module that asks the processor,
  even when no whole-array function is called. [Compiling](../build/compiling.md#instruction-sets) says why, and how
  to leave it out.
- A build gives the same bits whether or not the processor has AVX2, except in the sign and payload of a NaN, which
  may also differ from the single call's. Flags that enable FMA, such as
  `-march=x86-64-v3`, change the last bits of the transforms and of `transform_matrices`, as they change `m * v`'s.
- A transformed vector may differ from `m * v` in the last bits, and a rotated one from `q.rotate(v)`, but an element's
  result never depends on its place in the array.
- Over more data than the processor's cache holds, reading memory takes most of the time and the gain mostly goes.

## Sine and cosine

| Form | Polynomial | Error | ns per angle: default flags, processor without AVX2 and FMA / with both / `-march=x86-64-v3` |
| --- | --- | --- | --- |
| `float` `sin`, `cos`, `sincos` | Cephes', degree 7 and 8 after a reduction by π/2 | at most 9.5e-8 up to about 6,400 | 0.92 / 0.66 / 0.48 |
| `float` `sin_fast`, `cos_fast`, `sincos_fast` | Cephes' degree-7 sine and a degree-6 cosine fit | at most 1.51e-7 up to about 6,400 | 0.84 / 0.60 / 0.42 |
| `double` `sin`, `cos`, `sincos` | fdlibm's, degree 13 and 14 | the largest found is 0.84 ulp; glibc's are within 0.52 | 2.9 / 1.8 / 1.5 |
| `double` `sin_fast`, `cos_fast`, `sincos_fast` | the `float` fast polynomials in `double` lanes | at most 6.8e-8 up to 10^6, 1e-7 up to 2^27 | 1.4 / 0.87 / 0.55 |

The times are those of `Vec4f`'s and `Vec4d`'s `sincos` and `sincos_fast`, per angle over 1,024 angles, four lanes a
call (2026-12-24, Ryzen 9 7900, clang 20, release profile). The second and third columns come from the run of
[How std compares](../performance/results.md), the median of std's figures in its pairs. The first column comes from
loops shaped as that page's, built with `COVE_STD_NO_RUNTIME_SIMD`, which runs the same SSE2 code without the test of
the processor.

The `float` forms keep their error for angles below 2^12 · π/2, about 6,400, in size; past that the reduction loses
accuracy, and angles of 2^22 · π/2 or more are not reduced. The accurate `double` forms hand a call with a lane of 2^20
or more in size, or infinite, to the C library's `sin` and `cos`, every lane of it. The fast `double` forms keep about a
`float`'s accuracy, not a `double`'s.

- On x86-64, where the build's flags leave AVX2 or FMA out, the sine and cosine of every vector ask the processor.
  Where it has both, they run a copy of the kernel compiled for AVX2 and FMA ([Instruction
  sets](../build/compiling.md#instruction-sets)). So do `Mat4f::rotation`, both `from_axis_angle`s and both `slerp`s.
  `Mat4d::rotation` does not: a call of the copy cost it more than FMA saved, so on a processor with both its last
  bits may differ from `Vec2d`'s `sincos` for the same angle, within the error above.
- With the copy, a result's last bits depend on the processor, within the errors above. A build that defines
  `COVE_STD_NO_RUNTIME_SIMD` gives the same bits on every processor.

## How it works

- **The 4×4 inverse** splits the matrix into four 2×2 blocks and builds the inverse from their determinants and
  adjugates, in vector operations with no branch. The 3×3 inverse takes its rows from three cross products,
  and so does `inverse_affine`.
- **`perspective`** takes the cotangent of half the field of view as one quotient of two short polynomials, with no
  branch, accurate from 0 to π.
- **`look_at`** normalizes the view direction and the side vector at the same time, so the length of `up` times the
  distance to the target must stay within about 1e-18 to 1e19 in `float`.
- **Sine and cosine** reduce each lane by the nearest multiple of π/2, rounded with a magic number so SSE2 needs no
  rounding instruction, with π/2 in two parts; evaluate the sine and the cosine as one polynomial over twice the lanes;
  the quadrant swaps them and sets their signs. One evaluation gives up to four lanes; one or two angles take a
  two-lane form in one register. The accurate `double` forms reduce by π/2 in three parts, as fdlibm does, before
  its kernels; the `double` fast forms reduce by π/2 in one part, then evaluate the `float` fast polynomials in
  `double` lanes. Each kernel is a `[[cpu("avx2,fma")]]` function whose copies inline one body, so the AVX2 and FMA
  copy fuses the polynomials' multiplies and adds ([spec 7.18](../spec/7-18-copies-per-instruction-set.md)).
- **`slerp`** takes its angle from a degree-7 arc cosine computed in `double` (`Quatd` from C's `acos`), and divides
  by the angle's sine as the square root of `(1 - c)(1 + c)`. `slerp_fast` is David Eberly's polynomial estimate, with
  no inverse cosine.
- **The whole-array functions** for normalizing and lengths load eight `Vec3f`, or four `Vec3d`, and shuffle them into
  one vector of every x, one of every y and one of every z. They do the arithmetic on those and shuffle back. The
  vectors left over take the same arithmetic one at a time, so every result has the same bits.
- **Two copies of those loops** are in every x86-64 build. `std::math::arrays` compiles `std::math::arrays::portable`
  once for the build's flags and once for AVX2, and a call runs the AVX2 one where the processor has it. That copy uses
  no FMA, whose single rounding would give other last bits.
- **`std::math::simd`**, a leaf module, holds what differs by architecture: the 4×4 inverse of either element type and
  the reciprocal square roots. Its portable file serves every target; `simd.x86_64.cove` and `simd.aarch64.cove` replace
  pieces of it ([Instruction sets](../build/compiling.md#instruction-sets)).

[How std compares](../performance.md) measures `std::math` against cglm, glm, DirectXMath and glam.
