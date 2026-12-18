# std::math

Linear algebra over the vector and matrix types in `float` and `double`: methods through `FloatVector`,
`DoubleVector`, `FloatMatrix` and `DoubleMatrix`, constructors as static functions of the matrix types, and the
quaternions `Quatf` and `Quatd` (plan `std-math`).

## Decisions

User decisions of 2026-12-17, from the matrix plan (`matrix-types.md`):

1. `*` is the linear product, `float<C,R>` is GLSL's notation, and `m[c][r]` indexes column then row. A scalar operand
   scales every element.
2. Identity and similar constructors are `std::math` functions, not language rules.
3. Quaternions are a `std::math` struct over `float<4>` whose `*` comes from `std::ops::Mul`, not a built-in type.
4. Padded 3-row columns stay. `std::math` provides conversions between `float<3,3>` and packed `float[3][3]`, a
   9-float copy at a packed library's boundary.

User decisions of 2026-12-18:

5. Scope is the cglm replacement: vector functions (dot, cross, length, normalize, lerp, lane-wise min, max, abs,
   sqrt, floor and similar), matrices (identity, transpose, determinant, inverse, translation, rotation and scale,
   look_at, perspective, ortho, project and unproject), quaternions (the struct with `*`, rotating a vector, slerp and
   nlerp, to and from matrices), and the `float<3,3>` ↔ `float[3][3]` conversions. Not scalar `math.h` wrappers, which
   `std::libc::math` already passes on, and not noise, a later roadmap addition.
6. Projections are right-handed with depth 0..1 by default, as SDL3's GPU API, Vulkan, Direct3D, Metal and WebGPU use,
   which also suits reverse-Z. A `_gl` variant maps depth to -1..1 for OpenGL. Vulkan's downward y stays the user's
   one-line flip.
7. Type names are short, in GLSL, glm and cglm vocabulary, always with the element suffix: `Vec3f`, `Mat4f`,
   `Mat3x4f`, `Quatf` and `Quatd`.
8. Speed is the top priority after correctness: each operation uses the fastest variant known, measured against the
   textbook form, its generated code checked, and benchmarked against cglm, glm, DirectXMath and glam with the target
   "at least as fast as the fastest of them per operation", plus batch benchmarks.
9. The standing rules for a new std module: the fastest strategy that exists, parity or better against the common
   implementations, portable code plus SIMD target files where the portable code is not at parity, zero cost, 64-bit
   targets only.
10. Full `double` coverage: every function exists for `double` as for `float`. Defaults are precise: the plain name is
    the accurate function, and a fast approximation is opt-in under a clearly named variant. `double` trigonometry is
    as accurate as libm's, within an ulp, or a polynomial shown to match that and to be faster; `float` trigonometry
    keeps the polynomial. std::math is not a general linear algebra library (no N×N, no decompositions, no
    `long double`), and its 4×4 inverse by cofactors is less stable than LU with pivoting on nearly singular matrices.

The user's answers to the plan's questions, 2026-12-18:

11. Constructors are static functions in the impls on the vector and matrix types, called through the type:
    `Mat4f::perspective(fov_y, aspect, near, far)`, `Mat4d::look_at(eye, target, up)`, `Mat4f::identity()`.
12. `double` sine and cosine by default are the fdlibm polynomial of at most 0.80 ulp, its doc comment stating the
    bound.
13. `float` sine and cosine keep the degree-11 polynomial as the default; `sin_fast`, `cos_fast` and `sincos_fast` give
    the degree-7 one, documented with its error and speed.
14. Plan `avx-matrix-product` owns the 4×4 `float` product's speed with AVX, and its parity row at
    `-march=x86-64-v3`.
15. `Vec3d`'s `normalize_fast()` with its `float`-range limit on x86-64 is accepted; its doc comment states the range
    and its error.
16. Arm: instruction counts and QEMU correctness for now; timing later, when Arm hardware is at hand, such as CI's
    `ubuntu-24.04-arm` runner.
17. DirectXMath stays vendored, and glm is benchmarked in its SIMD configuration too, as a separate contender built
    apart from the default one.

User decisions of 2026-12-19, on the plan's open questions:

18. `_sincos_f` reduces in two parts (2.0e-7 in [-4π, 4π]), where the one-part reduction was faster but erred 4.8e-7:
    the plain names stay the accurate ones.
19. AArch64's 4×4 `transpose` keeps the portable shuffles, 15 instructions against the 13 of a NEON `trn`/`zip` order,
    until Arm hardware can time the two (decision 16).
20. `make bench-compare` measures cglm 0.9.6 and glm 1.0.1, which `make bench-deps` fetches at commits the Makefile
    pins, as `make simdutf` does; Ubuntu 24.04 packages older releases.
21. The fix of the C printer for an operation as a vector spread item stays on this plan's branch.
22. The rows that are below parity for real (the known gap below) get a plan of their own, `std-math-slow-rows`.

## Plan choices

Plan choices of plan `std-math` (2026-12-18), not the user's and open to change:

- Methods through the traits `FloatVector` and `DoubleVector` (on `Vec2f` to `Vec4f` and `Vec2d` to `Vec4d`) and
  `FloatMatrix` and `DoubleMatrix` (on the square shapes), so a generic takes any of them; `cross` in plain impls on
  `Vec3f` and `Vec3d`.
- `double` is a per-type twin of every `float` declaration: Cove has no generics over a lane type, and the twins
  compile to the same code a generic would.
- Constructors are static functions of the matrix types' impls; matrices pass by address, as a method's receiver,
  vectors and quaternions by value.
- Two-vector shuffles are `__builtin_shufflevector`, one-vector shuffles swizzles; a shuffle whose fourth lane a
  `Vec3f` never reads leaves it undefined (`-1`), where a swizzle would zero it.
- Each operation's algorithm by measurement: the 4×4 inverse by 2×2 blocks (with an AArch64 form in cglm's NEON
  order), the 3×3 inverse by cross products, transpose as `_MM_TRANSPOSE4_PS`, the quaternion product by four swizzle
  products with the sign by an `xor`, `rotate` as `v + 2u × (u × v + w v)`, `to_mat4` from swizzle products of `q`
  and `2q`.
- The sine kernels: `_sincos_f` ports DirectXMath's `XMScalarSinCos` to four lanes, with 2π and π in two parts
  (below); `_sincos_fast_f` and `_sincos_fast_d` its `XMScalarSinCosEst`; `_sincos_d` ports fdlibm's kernels after a
  three-part Cody–Waite reduction, with glibc's `sin` and `cos` for a lane of 2^20 or more.
- The fast forms `normalize_fast`, `slerp_fast`, `sin_fast`, `cos_fast` and `sincos_fast`, each beside its accurate
  form; `slerp_fast` is Eberly's estimate with n = 8.
- The leaf `std::math::simd` holds the 4×4 inverses and `rsqrtf` and `rsqrtd`, a portable file and target files for
  x86-64 and AArch64.
- Rotations assert in debug builds that the axis has length 1 within glam's 2e-4 (`UNIT_TOLERANCE`).
- `Quatf` and `Quatd` store `(x, y, z, w)` in one vector `v`, as glam, cglm's `versor` and DirectXMath do; `identity()`
  names the identity.
- `_sincos_f` reduces by 2π and reflects by π each in two parts, the constant and its rounding excess, where
  DirectXMath uses one: one part gave 4.8e-7 in [-4π, 4π], two give 2.0e-7, for three more vector operations
  (decision 18).
- `rsqrtd`'s last Newton–Raphson step is written `y + y (0.5 - 0.5 x y²)` on x86-64 and AArch64. On AArch64 it gave
  0.99 ulp under QEMU, where a third `frsqrts` step gave 1.94 and `Vec3d::normalize_fast` 3.28 ulp.

## Known gaps

- AArch64 timing is not measured on hardware (decision 16); its correctness runs under QEMU in `make test`.
- Some rows of `make bench-compare` stay below parity (plan choice, 2026-12-18 run; the plan's Implementation Notes hold the table). Most come from the contenders' loops vectorizing across calls, which a batch benchmark rewards and one call does not get: cglm's look-at and Mat3 inverse, glm's determinant and `Vec3d` normalize, glam's `Quatd` product and `Vec3d` cross. The rest are real: one angle of trig (rotation, perspective) trails glam and DirectXMath, which call libm or a scalar sincos where std runs its four-lane polynomial for one lane; slerp trails cglm's `acosf` and `sinf`; `Vec4` sincos at `x86-64-v3` trails DirectXMath (0.76) by the two-part reduction's extra multiply-adds; Quat to Mat4 trails DirectXMath and Mat4 inverse rigid trails cglm at the default flags.
