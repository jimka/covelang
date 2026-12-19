---
depends-on: [matrix-type-names, static-calls-on-vector-types]
---

# std::math — Implementation Plan

## Overview

A new standard-library module, `std::math` (`lib/std/math.cove`), replaces cglm for Cove programs and serves double-precision work as well. It works on the built-in vector and matrix types of spec 7.11 and 7.17 under std's names, `Vec2f` to `Vec4f`, `Vec2d` to `Vec4d`, `Mat2f` to `Mat4f` and `Mat2d` to `Mat4d`, and adds two quaternion structs, `Quatf` and `Quatd`. Every function exists for `float` and for `double`. It holds the vector functions (`dot`, `cross`, `length`, `normalize`, `lerp`, and lane-wise `min`, `max`, `clamp`, `abs`, `sqrt`, `floor`, `ceil`, `round`, `sin`, `cos` and `sincos`), the matrix functions (`transpose`, `determinant`, `inverse`, cheaper affine and rigid inverses, `project` and `unproject`, and the constructors, static functions called as `Mat4f::perspective(…)`: identity, translation, rotation and scaling, look-at, perspective and orthographic projections, each projection in a depth-0..1 form and a `_gl` form), the quaternion functions (`*`, `rotate`, `slerp`, `nlerp`, conversions to and from matrices), and the conversions between `Mat3f` or `Mat3d` and a packed `float[3][3]` or `double[3][3]`. A small leaf module, `std::math::simd`, holds the pieces whose fastest form differs by architecture: the 4×4 inverses and reciprocal square root estimates. It has a `portable` submodule and target files for x86-64 and AArch64, as `std::map::group` has ([lib/std/map/group.cove:1](lib/std/map/group.cove#L1)).

**What std::math is not.** It is the linear algebra of graphics, physics and geometry on vectors of 2 to 4 lanes, matrices of 2×2 to 4×4 and quaternions. It is not a general linear algebra library: no N×N matrices, no LU, QR, SVD or eigen decompositions, no solvers, and no `long double`. Its 4×4 inverse uses the 2×2 block (cofactor) method, which is fast and exact for well-conditioned matrices but less stable than LU decomposition with pivoting on nearly singular ones; a program that inverts such matrices needs a numerical library. The guide page says the same.

The plan starts its branch `feature/std-math` from `main` after two plans have landed, and waits for both: `matrix-type-names` adds `std::types::matrix` with `Mat2f`, `Mat3f`, `Mat4f`, `Mat3x4f` and their `d` forms, which std::math is written against, and `static-calls-on-vector-types` lets `T::f()` call an impl's static function where `T` names a vector or matrix type or a Cove typedef of one, which std::math's constructors need (decision 11). It has no compiler change of its own. Plan `avx-matrix-product` owns the 4×4 `float` product's speed with AVX (decision 14); std::math neither waits for it nor changes the product. Besides the new modules it adds std tests, `make bench-compare` rows against cglm, glm, DirectXMath and Rust's glam, a guide page, and the lines the documents give a new std module.

**Budget (hard): 0 lines in `src/`; at most 1,550 lines of code added under `lib/std/`, and at most 4,400 lines in all there**, by the formulas in `## Verification` (code: lines that are not blank and not only a comment, closing braces included). The estimate is about 1,475 code lines: `math.cove` about 1,295 (670 for `float`, 625 for `double`), the leaf's four files about 180. Doc comments dominate the rest, about 2,700 lines, since every function documents its parameters, results and cost, once per element type. Tests (about 1,250 lines), `bench/compare` (about 1,800 lines, plus vendored DirectXMath headers) and documents are outside the budget. If the implementation passes either limit, stop and report rather than trimming by special cases.[^budget]

---

## Decisions Made by the User

From 2026-12-17 (the matrix plan, `.agents/ssot/matrix-types.md`):

1. `*` is the linear product, `float<C,R>` is GLSL's notation, and `m[c][r]` indexes column then row. A scalar operand scales every element.
2. Identity and similar constructors are `std::math` functions, not language rules.
3. Quaternions are a `std::math` struct over `float<4>` whose `*` comes from `std::ops::Mul`, not a built-in type.
4. Padded 3-row columns stay. `std::math` provides conversions between `float<3,3>` and packed `float[3][3]`, a 9-float copy at a packed library's boundary.

From 2026-12-18:

5. Scope is the cglm replacement: vector functions (dot, cross, length, normalize, lerp, lane-wise min, max, abs, sqrt, floor and similar, for example through clang's elementwise builtins), matrices (identity, transpose, determinant, inverse, translation, rotation and scale, look_at, perspective, ortho, project and unproject), quaternions (the struct with `*`, rotating a vector, slerp and nlerp, to and from matrices), and the `float<3,3>` ↔ `float[3][3]` conversions. Not scalar math.h wrappers, which `std::libc::math` already passes on, and not noise, a later roadmap addition to std::math.
6. Projections are right-handed with depth 0..1 by default, as SDL3's GPU API, Vulkan, Direct3D, Metal and WebGPU use, which also suits reverse-Z. A `_gl` variant maps depth to -1..1 for OpenGL: `perspective` and `perspective_gl`. Vulkan's downward Y stays the user's one-line flip.
7. Type names are short, in GLSL, glm and cglm vocabulary, always with the element suffix: `Vec3f`, `Mat4f`, `Mat3x4f`, and the quaternions `Quatf` and `Quatd`. std::types' `Vec…` names are not renamed (plan `matrix-type-names`).
8. Speed is the top priority after correctness: std::math is the base of later work, so each operation uses the fastest variant known, measured against the textbook form with the repo's clang, its generated code checked, and benchmarked against cglm, glm, DirectXMath and glam with the target "at least as fast as the fastest of them per operation", plus batch benchmarks.
9. The standing rules for every new std module: start from the fastest strategy that exists, not the textbook one, and aim for parity or better; measure against the common implementations; a portable implementation plus SIMD versions in target files behind the same API, where measurement shows the portable vector code is not already at parity; zero cost, a caller paying only for what it uses; 64-bit targets only.
10. std::math has full `double` coverage, so it serves high-precision work that is not performance-sensitive too: every function exists for `double` as for `float`, on `Vec2d` to `Vec4d`, every `Mat…d` shape the `float` functions take, and `Quatd` beside `Quatf`; tests and benchmarks cover both. Defaults are precise: the plain name is the accurate function, and a fast approximation is opt-in under a clearly named variant; which form is the default still goes to the user with numbers. `double` trigonometry is as accurate as libm's by default (glibc's `sin` and `cos`, within an ulp, or a polynomial shown to match that and to be faster, measured); `float` trigonometry keeps the polynomial. The plan and the guide page state what std::math is not: a general linear algebra library (no N×N, no LU, QR, SVD or eigen decompositions, no `long double`), and that its 4×4 inverse by cofactors is fast but less stable than LU with pivoting on nearly singular matrices. The mechanism for the two element types (generics, per-type definitions, or impls on each type) is the simplest one with no cost, and the plan says why.

The user's answers to the plan's questions, 2026-12-18:

11. Constructors are static functions in the impls on the vector and matrix types, called through the type: `Mat4f::perspective(fov_y, aspect, near, far)`, `Mat4d::look_at(eye, target, up)`, `Mat4f::identity()`. The spec changes first, in plan `static-calls-on-vector-types`, which lets `T::f()` call an impl's static function where `T` names a vector or matrix type or a Cove typedef of one; std::math's branch waits for it. `Quatf::from_axis_angle(…)` already works, `Quatf` being a struct.
12. `double` sine and cosine by default are the fdlibm polynomial of at most 0.80 ulp, its doc comment stating the bound.
13. `float` sine and cosine keep the degree-11 polynomial as the default, and `sin_fast`, `cos_fast` and `sincos_fast` give the degree-7 one, documented with its error and speed.
14. A compiler plan for the 4×4 product's AVX lowering follows, `avx-matrix-product`; the parity row of the `float` product at `-march=x86-64-v3` belongs to it.
15. `Vec3d`'s `normalize_fast()` with its `float`-range limit on x86-64 is accepted; its doc comment states the range and its 2.3 ulp.
16. Arm: instruction counts and QEMU correctness for now; timing later, when Arm hardware is at hand, for example CI's `ubuntu-24.04-arm` runner.
17. DirectXMath stays vendored, and glm is benchmarked in its SIMD configuration (`GLM_FORCE_INTRINSICS` and aligned types) too, as a separate contender built apart from the default-configuration one.

Everything else below is this plan's choice, open to change.

---

## Architecture Decisions

### One module of methods on the built-in types, with traits for what every shape shares

std::math attaches methods to the built-in types through impls, as spec 3.8 allows: `v.dot(w)`, `m.inverse()`, `q.rotate(v)`. A function whose first parameter is the type it works on is a method, as `docs/conventions.md` (Functions) says. What every `float` vector shape has in common is the trait `FloatVector`, implemented for `Vec2f`, `Vec3f` and `Vec4f`, and what every `double` one has is `DoubleVector`, for `Vec2d`, `Vec3d` and `Vec4d`; what every square matrix has is `FloatMatrix` (`Mat2f`, `Mat3f`, `Mat4f`) and `DoubleMatrix` (`Mat2d`, `Mat3d`, `Mat4d`). Each trait function is documented once, on the trait, so its impls need no doc comments of their own. The precedent is `std::hash`'s `trait Hash` with one impl per built-in type ([lib/std/hash.cove:66](lib/std/hash.cove#L66), [lib/std/hash.cove:134](lib/std/hash.cove#L134)); `std::string`'s `impl char *` ([lib/std/string.cove:855](lib/std/string.cove#L855)) is the precedent for inherent methods on a built-in type. The traits also let a user write generic code over the shape, `T: math::FloatVector`, at no cost.[^traits]

Functions that only some shapes have are inherent methods: `cross` on `Vec3f` and `Vec3d`; `store_packed` and `to_quat` on `Mat3f` and `Mat3d`; the cheap inverses, `translate`, `scale`, `to_quat`, `project` and `unproject` on `Mat4f` and `Mat4d`.

Functions that build a matrix from scalars or vectors are static functions of inherent impls on the matrix types (decision 11): `impl Mat4f { static Mat4f perspective(…); … }`, called as `Mat4f::perspective(…)`, `Mat4d::look_at(eye, target, up)`, `Mat3f::load_packed(p)`, `Mat2f::identity()`, as glam's `Mat4::perspective_rh`. The type keeps the `f` and `d` forms apart, so each has the plain name. Today a static function of an impl on a built-in type can be called only as `Self::f()` inside the impl (spec 3.8; `Mat4f::identity()` is the error "'Mat4f' … is not a struct or trait", checked 2026-12-18); plan `static-calls-on-vector-types` lifts that for vector and matrix types and their Cove typedefs, which is why std::math waits for it. A caller that imports only `std::math` writes `math::Mat4f::perspective(…)`, or imports the type by name. `Quatf` and `Quatd` are structs, so their constructors are static functions already: `Quatf::identity()`, `Quatd::from_axis_angle(axis, angle)`.

| Call | What it is |
| --- | --- |
| `v.dot(w)`, `v.normalize()` with `Vec3f v` | `FloatVector`'s functions in `impl math::FloatVector for Vec3f` |
| the same with `Vec3d v` | `DoubleVector`'s, in `impl math::DoubleVector for Vec3d` |
| `a.cross(b)` | inherent `impl Vec3f` or `impl Vec3d` |
| `m.inverse()` with `Mat4f m` | `FloatMatrix`'s, which calls `simd::inverse4f(m)` |
| `m.inverse_rigid()`, `vp.project(p, viewport)` | inherent `impl Mat4f` or `impl Mat4d` |
| `Mat4f::perspective(fov_y, aspect, near, far)` | a static function of `impl Mat4f` |
| `v.sin()`, `v.sincos_fast()` with `Vec4f v` | `FloatVector`'s lane-wise trigonometry |
| `Quatd::from_axis_angle(axis, angle)`, `a * b` with `Quatd a, b` | a static function of `impl Quatd`; `impl ops::Mul for Quatd` |

### `double` mirrors `float`, written out per element type

Every `float` declaration has a `double` twin with the same name, on the `d` type, and the same body with the lane type changed: `DoubleVector` beside `FloatVector`, `impl Vec3d` beside `impl Vec3f`, `Mat4d::look_at` beside `Mat4f::look_at`, `Quatd` beside `Quatf`, `simd::inverse4d` beside `simd::inverse4f`. This is the simplest mechanism with no cost; the others do not work in Cove today:

- **Generics over the lane type** cannot be written: spec 7.11 makes `T<4>` an error for a type parameter `T` ("a vector and a type parameter are no lane type"; checked 2026-12-18 with `T dot3<T>(T<3> a, T<3> b)`), so no generic body can name `Vec3f` and `Vec3d` as one.
- **Generics over the vector type** cannot name the lane type for `dot`'s or `determinant`'s result: spec 8.4 allows a body only what works for every type, swizzles and `a[0]` among the errors, and spec 8 has no associated types and no traits with type parameters. Type-argument inference (spec 8.3, merged 2026-12-18) lets a call of a generic free function leave its type out, `math::dot(a, b)`, but the body still has no way to name the lane type of the result, so inference does not lift this limit.
- **One trait for both element types** cannot declare `float dot(Self)` and `double dot(Self)` at once. Splitting each trait in two, the lane-free functions (`normalize`, `min`, `abs`, …) in one trait for all six vector types and the lane-typed ones (`dot`, `length`, `lerp`, …) in a trait per element type, would save about 150 doc lines but put one concept in two traits by a language limit, and generic code needing `normalize` and `dot` would need two bounds.
- **Generating the `double` text** from the `float` text, by a macro or a script, is not available: a `.cove` file has no macros of its own (spec 7.1), and a generator under `tools/` would make `lib/std` partly generated code, a second source of truth.

Per-type definitions cost source lines, about 625 code lines and 1,150 doc lines more than `float` alone, and nothing at run time: each call is a direct call of an `inline` function. If Cove later gains generics over the lane type, the twins can merge without changing a call.[^double]

The `double` types have twice the width: `Vec2d` is one 128-bit register, `Vec3d` and `Vec4d` 32 bytes, one AVX register with `-march=x86-64-v3` and two SSE2 or Neon registers otherwise, and `Mat4d` 128 bytes. The `float` algorithms carry over unchanged, measured where the table below says.

### Matrices travel by address, vectors and quaternions by value

Every function that takes a matrix takes it as its receiver, so it gets `const Mat4f *self`; no std::math function takes a matrix parameter by value. Vectors and `Quatf` (one `Vec4f`, 16 bytes) and `Quatd` (one `Vec4d`, 32 bytes) are passed and returned by value, in registers where the ABI allows. Measured on SysV with calls that are not inlined, a 4×4 `float` product took 4.17 ns by value against 3.25 ns by pointer at `-O2`, and a quaternion product 1.39 against 1.40 ns.[^abi] This rule is why `Quatf::from_mat3` became `Mat3f::to_quat()`, and why `project` and `unproject` are methods of the matrix. The leaf's `inverse4f` and `inverse4d` take `const Mat4f *` and `const Mat4d *` for the same reason.

Every function is `inline` (spec 7.5), so its body is copied into the caller's module and clang inlines it; the probes measured every operation inlined into its loop. No function needs `[[inline]]`.[^inline]

### Two-vector shuffles are `__builtin_shufflevector`; one-vector shuffles are swizzles

A rearrangement of one vector's lanes is a swizzle (`a.yzx`), which spec 7.11 lowers to a brace list of lanes. A rearrangement that takes lanes from two vectors, such as a transpose's interleave, is clang's `__builtin_shufflevector(a, b, 0, 4, 1, 5)`, which Cove passes to clang and which works on `float<3>` and `float<4>` values (checked 2026-12-18); on `double<4>` the probes used it the same way. clang maps it straight to `unpcklps`, `movlhps` and `shufps` on x86-64 and `zip1`, `trn1`, `uzp1` and `ext` on AArch64. The brace-list form of the same shuffle cost more: a 4×4 transpose was 28 instructions against 22 at `-O2` on x86-64, and 16 against 13 on AArch64. A sign change of chosen lanes is an `xor` with a mask through a cast to `Vec4i` or `Vec4i64` (`(Vec4f)((Vec4i)t ^ sign)`), which spec 7.11 defines as reinterpreting the bits; a lane select is `&`, `|` and `~` with the lane mask a comparison such as `x < y` gives (spec 7.11, Operators).[^shuffles]

### Each operation's algorithm, by measurement

Each row names the technique chosen, where it comes from, and what it was measured against. All times are ns per operation over 1,024 independent inputs, the best of 7 runs, clang 20 at `-O2` / `-O2 -march=x86-64-v3`, on this x86-64 machine; the probes are C with the same vector code Cove emits ([Addendum: Measurements](#addendum-measurements)).

| Operation | Chosen technique (source) | Chosen | Fastest contender | Textbook or other form |
| --- | --- | --- | --- | --- |
| `Mat4f` inverse | 2×2 block (Schur complement) method, Eric Zhang's "Fast 4x4 Matrix Inverse with SSE SIMD", in the portable and x86-64 code; cglm's NEON cofactor order on AArch64 | 6.8 / 5.3 | cglm SSE 6.8 / 5.4 | scalar cofactors 9.5 / 11.1; cglm's SSE order as brace lists 9.5 / 9.0 |
| `Mat4f` inverse, affine | inverse of the 3×3 by cross products, then `-R⁻¹t` (glm's `affineInverse`) | 4.2 / 3.3 | glm 3.4 / 3.4 | general inverse 6.8 / 5.3 |
| `Mat4f` inverse, rigid | transpose of the 3×3, then `-Rᵀt` (cglm's `glm_inv_tr`) | 1.4 / 1.1 | cglm 1.7 / 1.6 | general inverse |
| `Mat3f` inverse | rows are `c1×c2`, `c2×c0`, `c0×c1` over `c0·(c1×c2)`, transposed by shuffles | 2.4 / 2.2 | cglm 2.4 / 2.3 | brace-list transpose 2.8 / 2.4; scalar cofactors in lanes 4.1 / 3.1 |
| transpose | `unpcklps`/`unpckhps` then `movlhps`/`movhlps`, as `_MM_TRANSPOSE4_PS` (zip and trn on AArch64) | 22 / 18 instructions | DirectXMath 0.78 / 0.94 | brace lists, 28 / 22 instructions, 0.98 / 0.87 |
| `cross` | one shuffle pair and a subtraction, then one `yzx`: `(a * b.yzx - a.yzx * b).yzx` | 0.44 / 0.38 | DirectXMath 0.51 / 0.43 | two shuffle pairs 0.50 / 0.41 |
| `Quatf` `*` | four swizzle products, the sign of lane w by an `xor` mask (glam's and DirectXMath's shape) | 0.96 / 0.74 | cglm 1.04 / 0.73 | sign by multiplication 1.02 / 0.80 |
| `rotate` | `v + 2w(u×v) + 2u×(u×v)` as `v + 2·u×(u×v + w·v)`, `u` the vector part | 1.47 / 0.96 | glm 2.21 / 1.89 | via the matrix 4.0 / 2.4 |
| `to_mat3`, `to_mat4` | columns from swizzle products of `q` and `2q` | 2.07 / 1.32 | DirectXMath 2.04 / 1.56 | scalar formula 3.19 / 1.98 |
| `slerp` | `sin((1-t)θ)`, `sin(tθ)` over `sqrt(1-c²)`, θ from `acosf`, the two sines in one polynomial evaluation | 12.0 / 12.0 (with libm's `sinf`) | cglm 11.6 / 11.3 | three libm sines 14.5 / 14.0 |
| `slerp_fast` | David Eberly, "A Fast and Accurate Estimate for SLERP": a degree-8 polynomial, no trigonometry | 6.6 / 5.1 | (no contender) | — |
| `nlerp` | lerp on the short path, then normalize | 2.0 / 1.7 | cglm 2.6 / 2.3 | — |
| `normalize` | `v / sqrt(dot(v, v))` | 1.64 / 1.61 | glm 1.72 / 1.72 | `v * (1 / sqrt)` 2.07 / 1.65 |
| `normalize_fast` | `rsqrtss` and one Newton–Raphson step (x86-64); `frsqrte` and two steps (AArch64) | 1.05 / 0.90 | — | — |
| `Mat4f::rotation`, `Quatf::from_axis_angle`, `Mat4f::perspective` | sine and cosine by DirectXMath's `XMScalarSinCos` polynomial (degree 11 and 10), one call for both | rotation 6.9 / 6.0 with libm | DirectXMath 9.2 / 7.3 | `sincosf` 7.1 / 6.2 |
| `Mat4f::look_at`, `Mat4f::perspective`, `Mat4f::ortho` | columns written directly, no matrix product | 10.6 / 10.8; 5.2 / 5.2 with libm `tanf` | glm 5.5 / 3.9 for look-at, DirectXMath 5.5 / 3.7 for perspective | — |
| `m * v`, one matrix over many points | the language's `*` | 0.69 / 0.44 | DirectXMath 0.67 / 0.42 | — |
| `a * b`, 4×4 | the language's `*` (spec 7.17) | 2.84 / 2.21 | cglm AVX 2.79 / 1.56 | — |

The `double` operations use the same techniques. The probes measured those whose cost the wider lanes might change; cglm and DirectXMath have no `double` forms, so glm (default configuration) is the contender here, and glm's SIMD configuration and glam's `DMat4` and `DQuat` join it in `make bench-compare`:

| Operation | Chosen technique | Chosen | glm | Other form |
| --- | --- | --- | --- | --- |
| `Mat4d` inverse | the 2×2 block method on `Vec4d`, every target | 10.5 / 8.9 | 16.1 / 15.6 | scalar cofactors 9.6 / 11.3 |
| `a * b`, `Mat4d` | the language's `*` | 4.46 / 2.35 | 6.98 / 3.87 | — |
| `Quatd` `*` | as `Quatf`'s, the mask `Vec4i64` | 1.44–1.54 / 0.87–0.89 | 1.32 / 0.94 | scalar lanes 1.82 / 1.43 |
| `normalize`, `Vec3d` | `v / sqrt(dot(v, v))` | 4.47 / 3.00 | 1.47 / 1.24 | `v * (1 / sqrt)` 3.30 / 3.31 |
| `normalize_fast`, `Vec3d` | `float` estimate and three Newton–Raphson steps in `double` (x86-64); `frsqrte` for `double` and three steps (AArch64) | 2.78 / 2.59 | — | — |
| sine and cosine | fdlibm's `__kernel_sin` and `__kernel_cos` after a three-part Cody–Waite reduction by π/2 (`_sincos_d`) | 5.72 / 3.84 | glibc `sincos` 7.91 / 7.82 | glibc `sin` and `cos` 12.86 / 12.63 |
| sine and cosine, fast | DirectXMath's degree-7 and degree-6 polynomials of `XMScalarSinCosEst` in `double` lanes (`_sincos_fast_d`) | 2.75 / 1.36 | — | — |
| `Mat4d::rotation`, `Quatd` `slerp` | `_sincos_d`; `slerp` with libm's `acos` (3.9 ns) | not probed | 26.3 / 22.6; 22.3 / 21.5 | — |

On AArch64 the `double` block inverse compiles to 128 instructions against 144 for scalar cofactors, and on x86-64 to 214 / 90 against 227 / 196, so it is the only `double` inverse; its 2×2 blocks are whole registers where a register holds two `double`s, so a NEON-order port would gain little.

Four rows miss the target, and std::math cannot close them by itself:

- **The 4×4 `float` product at `-march=x86-64-v3`** is the compiler's lowering, not a std::math function: cglm's AVX kernel computes two columns in one 256-bit register (1.56 ns against 2.21). Plan `avx-matrix-product` owns this row (decision 14): its parity is that plan's target, and std::math's implementation notes record the ratio as measured without counting it against this plan.[^avx-product]
- **Look-at** at 10.6 ns trails glm's 3.9 to 5.5 ns only in this benchmark of 1,024 independent calls, where clang vectorizes glm's scalar code across loop iterations; DirectXMath's 4-wide code takes 12.6 / 14.8 ns, as ours does. The polynomial sine and division-free form below shorten it; the `bench/compare` row shows what remains.[^look-at]
- **`Vec3d` `normalize`** at 4.47 / 3.00 ns trails glm's 1.47 / 1.24 ns. glm's `dvec3` is a packed 24-byte struct of scalars, so clang very likely vectorizes its calls across loop iterations as it does `lookAt`, four square roots in one `vsqrtpd`; the probe did not read glm's generated code, which step 9 does for this row.
- **The `Quatd` product at `-O2`** trails glm by 9 to 17% (1.44–1.54 against 1.32 ns) and leads it with `-march=x86-64-v3` (0.87 against 0.94). Without AVX a `Vec4d` is two SSE2 registers, and the swizzles that cross them cost moves; scalar lanes were slower still (1.82). Step 9 reports the row as measured.

### Trigonometry: a polynomial for each element type, no table

The vector traits give lane-wise `sin()`, `cos()` and `sincos()`, the last returning `(Self, Self)`, and their fast forms `sin_fast()`, `cos_fast()` and `sincos_fast()` (decision 13; decision 10 gives `double` the same six). A caller with one angle uses one lane, `(Vec4f){ a }.sincos()`; std::math has no scalar wrappers (decision 5). Each calls one internal kernel per element type and accuracy:

| Kernel | Polynomial | Used by | ns, `-O2` / v3 | Error |
| --- | --- | --- | --- | --- |
| `_sincos_f(Vec4f)` | DirectXMath's `XMScalarSinCos`, degree 11 and 10 | `float` `sin`, `cos`, `sincos`, and every `float` function that needs a sine | 0.74 / 0.20 | 1.9e-7 absolute |
| `_sincos_fast_f(Vec4f)` | DirectXMath's `XMScalarSinCosEst`, degree 7 and 6 | `float` `sin_fast`, `cos_fast`, `sincos_fast` | 0.53 / 0.16 | sine 1.5e-6, cosine 9.2e-6 absolute |
| `_sincos_d(Vec4d)` | fdlibm's kernels, degree 13 and 14, after the Cody–Waite reduction | `double` `sin`, `cos`, `sincos`, and every `double` function that needs a sine | 5.72 / 3.84 (one angle) | 0.80 ulp |
| `_sincos_fast_d(Vec4d)` | the same degree-7 and degree-6 polynomials as `_sincos_fast_f`, in `double` lanes | `double` `sin_fast`, `cos_fast`, `sincos_fast` | 2.75 / 1.36 (one angle) | sine 1.5e-6, cosine 9.2e-6 absolute: the polynomial's error, not rounding's |

The library's own functions (`Mat4f::rotation`, `Quatf::from_axis_angle`, the perspectives, `slerp`) always use the accurate kernels; the fast forms are for a caller who chooses them. Each fast function's doc comment states its error and its speed beside the accurate form's, and that a `double` caller gains speed, not accuracy, from the fast forms.

`Mat4f::rotation`, `Quatf::from_axis_angle`, `Mat4f::perspective`, `Mat4f::perspective_gl` and `Quatf::slerp` take sines and cosines from one internal function, `_sincos_f(Vec4f x)`, which returns `(Vec4f, Vec4f)`, the sine and cosine of each lane. It is DirectXMath's `XMScalarSinCos`, ported, its source named: the angle reduced to [-π, π] by rounding `x / 2π` with the magic number 12,582,912 (1.5 · 2²³, so SSE2 needs no `roundps`), reflected into [-π/2, π/2], then the degree-11 sine and degree-10 cosine minimax polynomials. One evaluation serves up to four angles, so `slerp`'s two sines cost one. The coordinator's measurement (2026-12-18, 4,096 angles in [0, 2π)): 0.74 ns at `-O2` and 0.20 ns at `-march=x86-64-v3`, maximum absolute error 1.9e-7, against libm's `sinf` at 2.4 to 2.6 ns and 3e-8. A 4,096-entry table lost at AVX2 (0.32 ns, error 1.5e-3, or 0.41 ns and 4.8e-7 with interpolation) and takes 16 KB of L1, so std::math has none. The degree-7 polynomial (0.53 / 0.16 ns, sine error 1.6e-6 in the coordinator's measurement and 1.5e-6 in mine, cosine 9.2e-6) is `_sincos_fast_f`, behind the `_fast` names. `slerp` keeps libm's `acosf` for its angle.[^trig]

The `double` functions take theirs from `_sincos_d(Vec4d x)`, which returns `(Vec4d, Vec4d)`: fdlibm's `__kernel_sin` and `__kernel_cos` (degree 13 and 14 on [-π/4, π/4]) after the medium-range reduction of fdlibm's `__ieee754_rem_pio2`, `x - n·π/2` with π/2 in three parts of 33 bits and a tail, so that `n·part` is exact, and the bits the subtraction loses carried into the kernels. The quadrant `n` comes from the magic number 1.5 · 2⁵², as the `float` form rounds, and selects and negates lanes by masks, with no branch. For any lane with `|x| ≥ 2²⁰` the function returns glibc's `sin` and `cos` for every lane instead, a branch a caller with ordinary angles never takes. Measured on 2,000,000 angles each in [-π/4, π/4], [-2π, 2π], [-10⁵, 10⁵] and [-10⁶, 10⁶] against `sinl` and `cosl`: at most 0.80 ulp, against glibc's 0.515; 5.72 / 3.84 ns for both, against 7.91 / 7.82 for glibc's `sincos` (a GNU extension, not C23) and 12.86 / 12.63 for `sin` plus `cos`. That meets decision 10's bar, within an ulp and faster, and decision 12 makes it the default; its doc comment states the 0.80 ulp bound beside glibc's 0.52. `slerp` keeps libm's `acos`, and `Mat4d::perspective` takes the cotangent as `cos / sin` from `_sincos_d`, at most about 2 ulp, as `float` does.[^trig-d]

### The fast variants are opt-in, beside the exact ones

`normalize`, `slerp`, `sin`, `cos` and `sincos` are the accurate forms, by decision 10. `normalize_fast`, `slerp_fast`, `sin_fast`, `cos_fast` and `sincos_fast` are separate functions, named so that a reader of the call knows it trades accuracy for speed; the trigonometric pairs are in the table above:

| Function | ns, `-O2` / `-march=x86-64-v3` | Error, measured |
| --- | --- | --- |
| `normalize`, `Vec3f` | 1.64 / 1.61 | at most 2.49 ulp of each lane (the dot product's rounding) |
| `normalize_fast`, `Vec3f` | 1.05 / 0.90 | at most 4.0 ulp on x86-64, 3.25 ulp on AArch64 (under QEMU, whose `frsqrte` is the architecture's exact table) |
| `normalize`, `Vec3d` | 4.47 / 3.00 | at most 1.64 to 1.86 ulp (two samples) |
| `normalize_fast`, `Vec3d` | 2.78 / 2.59 | at most 2.34 / 2.14 ulp on x86-64 |
| `slerp`, `Quatf` | 12.0 / 12.0 | at most 3.1e-7 absolute |
| `slerp_fast`, `Quatf` | 6.6 / 5.1 | at most 3.7e-5 absolute (coefficient error 1.9e-5 with Eberly's μ = 1.85298109240830) |
| `slerp_fast`, `Quatd` | not probed | the same 1.9e-5 coefficient error: the polynomial's, not rounding's |

`normalize_fast` gets its estimate from the leaf, `simd::rsqrtf` or `simd::rsqrtd`: on x86-64 SSE's `rsqrtss` with one Newton–Raphson step for `float`, and the same `float` estimate refined by three steps in `double` for `double`; on AArch64 `frsqrte` with two steps for `float` and its `double` form with three for `double`; and `1 / sqrt` in the portable code, so on other targets it equals `normalize`. Its results differ between x86-64 and AArch64; its doc comment says so. On x86-64 the `double` estimate goes through `float`, so it holds only while the squared length lies in `float`'s normal range, 1.2e-38 to 3.4e38; outside it the lanes come out zero, infinite or NaN. `DoubleVector::normalize_fast`'s doc comment states that range and its 2.3 ulp (decision 15). `Quatd::slerp_fast` keeps Eberly's polynomial, whose error does not shrink with `double`; its doc comment says so, and that `nlerp` is the cheaper choice where 2e-5 is too much.[^fast]

### The leaf `std::math::simd` holds what differs by architecture

| File | `inverse4f(const Mat4f *m)` | `inverse4d(const Mat4d *m)` | `rsqrtf(float x)`, `rsqrtd(double x)` |
| --- | --- | --- | --- |
| `lib/std/math/simd/portable.cove` | the block method, written with `__builtin_shufflevector` | the block method on `Vec4d` | `1 / __builtin_elementwise_sqrt(x)` |
| `lib/std/math/simd.x86_64.cove` | passed on from `portable` | passed on from `portable` | `rsqrtss` and one step; for `double`, the same estimate and three steps |
| `lib/std/math/simd.aarch64.cove` | cglm's NEON cofactor order, written with `__builtin_shufflevector` | passed on from `portable` | `vrsqrtes_f32` and two `vrsqrtss_f32` steps; `vrsqrted_f64` and three `vrsqrtsd_f64` steps |
| `lib/std/math/simd.cove` | passes on `portable` | passes on `portable` | passes on `portable` |

On x86-64 the portable block method is at parity with cglm's SSE inverse (6.77 / 5.32 against 6.79 / 5.36 in one run), so the x86-64 file reuses it. On AArch64 the `float` block method compiles to 102 instructions, 21 of them lane moves and 9 `fneg`, where cglm's NEON order compiles to 70 with no lane moves, as cglm's own NEON function (71). That port was correct to 6e-8 against cglm and ran at 7.0 / 5.8 ns on x86-64, a few percent behind the block method there, so each architecture gets the faster of the two. The `double` block method is the shortest `double` inverse on every target measured. AArch64 timing needs Arm hardware, which this machine lacks; by decision 16 the instruction counts and the QEMU tests are the evidence for now, and timing follows when Arm hardware is at hand, for example CI's `ubuntu-24.04-arm` runner.[^leaf]

`std::math` calls the leaf's functions; the leaf imports `std::types::vector` and `std::types::matrix` only. As the std rules say for a leaf, its interface keeps plain names, and its module doc comment says it is std::math's machinery.

### Preconditions are stated, and only the axis is asserted

No function tests for a singular matrix, a zero vector or a zero quaternion: `inverse` of a singular matrix and `normalize` of a zero vector give infinities or NaNs, as cglm, glm and DirectXMath do, and each doc comment says so. `determinant()` is there for a caller that must know. `Mat4f::rotation`, `Mat4d::rotation` and the two `from_axis_angle` take a unit axis and `assert` in debug builds that `|axis·axis - 1| ≤ 2e-4`, glam's tolerance (`UNIT_TOLERANCE`, one `static constexpr double` both element types compare against), since passing an axis such as `(1, 1, 0)` is the common mistake. Release builds check nothing (`docs/conventions.md`, Functions: "check what a caller can get wrong").[^asserts]

### Projections, by user decision 6

All projections are right-handed: the camera looks down -z. The depth-0..1 forms map the near plane to 0 and the far plane to 1; the `_gl` forms map them to -1 and 1. Swapping `near` and `far` in `Mat4f::perspective` gives reverse-Z (near to 1, far to 0), with no separate function. Look-at does not depend on the depth range. `project` and `unproject` are methods of the view-projection matrix and of its inverse, with a viewport `(x, y, width, height)` whose y grows upward, as OpenGL's and glm's do; `unproject` takes the inverse so that a caller picking many points inverts once. The `d` forms behave the same.

| Call | Maps | To |
| --- | --- | --- |
| `Mat4f::perspective(fov_y, aspect, 1, 10)` | `(0, 0, -1, 1)`, `(0, 0, -10, 1)` | depth 0, depth 1 |
| `Mat4f::perspective_gl(fov_y, aspect, 1, 10)` | the same points | depth -1, depth 1 |
| `Mat4f::perspective(fov_y, aspect, 10, 1)` (reverse-Z) | the same points | depth 1, depth 0 |
| `Mat4f::ortho(-1, 1, -1, 1, 1, 10)` / `Mat4f::ortho_gl(…)` | `(0, 0, -1, 1)`, `(0, 0, -10, 1)` | 0 and 1 / -1 and 1 |

Vulkan's downward y is the user's flip, `p[1].y = -p[1].y`, which the guide page shows.

### `Quatf` and `Quatd` store `(x, y, z, w)` in one vector

`struct Quatf { Vec4f v; }` and `struct Quatd { Vec4d v; }`, `w` the real part in lane 3, as glam, glm's memory order with `GLM_FORCE_QUAT_DATA_XYZW`, cglm's `versor` and DirectXMath store it. The field is public, so a quaternion uploads or swizzles as its vector. Its zero value is not a rotation, so each type gives `identity()`; the name follows glam's `Quat::IDENTITY` and the module's `Mat4f::identity()`, not the convention's `make`, since `make` would not say which value it builds.[^quat-names]

### Benchmarks in `make bench-compare`

`bench/compare` gets `math_test.cove` with these works, each over 1,024 inputs per iteration, against cglm (C, compiled by cove's build with the run's flags, its SIMD paths on as the flags allow), glm (C++) in its default configuration and in its SIMD configuration (`GLM_FORCE_INTRINSICS` and `GLM_FORCE_DEFAULT_ALIGNED_GENTYPES`, decision 17), DirectXMath (C++, vendored headers) and glam (Rust). Zig's standard library has no matrix or quaternion types, so Zig has no column.[^contenders]

The two glm configurations come from one source file, `cxx/math_glm.cpp`, compiled twice into two objects of the C++ archive: once as it is, its loops named `cxx_math_glm_<work>`, and once with `-DGLM_FORCE_INTRINSICS -DGLM_FORCE_DEFAULT_ALIGNED_GENTYPES -Dglm=glm_simd -DGLM_LOOP_PREFIX=cxx_math_glm_simd_`. The `-Dglm=glm_simd` renames glm's namespace in the second object, so every glm function there gets another mangled name, and the two configurations' inline functions cannot collide at link time, which one plain archive with both would make them do; a header name such as `<glm/glm.hpp>` is not macro-expanded, so the includes are unchanged. Probed on 2026-12-18: the two objects linked into one program shared no weak symbol, the SIMD object saw glm's SIMD macros set and inlined its inverse (116 instructions, where the default object calls the out-of-line `glm::inverse`), and both gave equal inverses and quaternion products; step 8 confirms from the generated code that the SIMD object uses glm's SSE functions. The table's glm column stands for both configurations, each its own contender row.

| Work | One iteration | cglm | glm | DirectXMath | glam |
| --- | --- | --- | --- | --- | --- |
| `Mat4 product 1,024 pairs` | `a[i] * b[i]` | `glm_mat4_mul` | `*` | `XMMatrixMultiply` | `*` |
| `Mat4 transform 1,024 points` | one matrix times each `Vec4f` | `glm_mat4_mulv` | `*` | `XMVector4Transform` | `mul_vec4` |
| `Mat4 inverse 1,024` | `inverse()` | `glm_mat4_inv` | `inverse` | `XMMatrixInverse` | `inverse` |
| `Mat4 inverse affine 1,024` | `inverse_affine()` | — | `affineInverse` | — | `Affine3A::inverse` |
| `Mat4 inverse rigid 1,024` | `inverse_rigid()` | `glm_inv_tr` | — | — | — |
| `Mat4 transpose 1,024` | `transpose()` | `glm_mat4_transp` | `transpose` | `XMMatrixTranspose` | `transpose` |
| `Mat4 determinant 1,024` | `determinant()` | `glm_mat4_det` | `determinant` | `XMMatrixDeterminant` | `determinant` |
| `Mat3 inverse 1,024` | `inverse()` | `glm_mat3_inv` | `inverse` | — | `inverse` |
| `Quat product 1,024 pairs` | `a[i] * b[i]` | `glm_quat_mul` | `*` | `XMQuaternionMultiply` | `*` |
| `Quat rotate 1,024 points` | `q[i].rotate(v[i])` | `glm_quat_rotatev` | `*` | `XMVector3Rotate` | `mul_vec3` |
| `Quat to Mat4 1,024` | `to_mat4()` | `glm_quat_mat4` | `mat4_cast` | `XMMatrixRotationQuaternion` | `Mat4::from_quat` |
| `Quat slerp 1,024 pairs` | `slerp(…, 0.3)`; `slerp_fast` as a second std row | `glm_quat_slerp` | `slerp` | `XMQuaternionSlerp` | `slerp` |
| `Vec3 normalize 1,024` | `normalize()`; `normalize_fast` as a second std row | `glm_vec3_normalize` | `normalize` | `XMVector3Normalize` | `normalize` |
| `Vec3 cross 1,024 pairs` | `cross` | `glm_vec3_cross` | `cross` | `XMVector3Cross` | `cross` |
| `Rotation from axis and angle 1,024` | `Mat4f::rotation` | `glm_rotate_make` | `rotate(mat4(1), …)` | `XMMatrixRotationNormal` | `Mat4::from_axis_angle` |
| `Look-at 1,024 cameras` | `Mat4f::look_at` | `glm_lookat_rh` | `lookAtRH` | `XMMatrixLookAtRH` | `Mat4::look_at_rh` |
| `Perspective 1,024 projections` | `Mat4f::perspective` | `glm_perspective_rh_zo` | `perspectiveRH_ZO` | `XMMatrixPerspectiveFovRH` | `Mat4::perspective_rh` |

Each work runs again on the `d` types, named with `d` (`Mat4d product 1,024 pairs`, …), against glm's `dmat4`, `dmat3`, `dquat` and `dvec3` and glam's `DMat4`, `DAffine3`, `DMat3`, `DQuat` and `DVec3`; cglm and DirectXMath have no `double` forms, so their columns show "–" there, as a missing contender does today. That makes 34 works, with up to six contenders each. Two more works time the lane-wise trigonometry, `Vec4 sincos 1,024` and `Vec4d sincos 1,024`, std's `sincos` and `sincos_fast` against glm's `sin` and `cos` on `vec4` and `dvec4` and DirectXMath's `XMVectorSinCos` and `XMVectorSinCosEst`: 36 works.

The two batch works the user asked for are `Mat4 product 1,024 pairs` and `Mat4 transform 1,024 points`, with their `d` rows. Each work's answer is a checksum, and its same-answer test compares each contender's outputs with std's within a relative 1e-5 for `float` and 1e-12 for `double` (1e-4 for `slerp_fast` and `normalize_fast` in `float`, 1e-4 and 1e-12 in `double`, 2e-5 for `sincos_fast` in both, whose rows compare with std's exact form), not bit for bit, since the libraries round differently. The parity target is a ratio of 1 or more against the fastest contender of each row in both flag sets, the `Mat4 product` row at `-march=x86-64-v3` excepted, which plan `avx-matrix-product` owns (decision 14). A row that falls short is reported as it is in `docs/performance/results.md`, and named in the implementation notes, rather than fixed by code outside this plan's design.

---

## Public API

`lib/std/math.cove`, module `std::math`. Signatures only; every function is `inline`. Doc comments follow `docs/conventions.md`; the `Cost:` of each is in `## Internal Structure`. The `float` set is given in full; the `double` set follows it, the same functions with `double` for `float`, `Vec…d` for `Vec…f`, `Mat…d` for `Mat…f`, and `Quatd` for `Quatf`. The constructors are static functions of the matrix types' inherent impls, called as `Mat4f::perspective(…)` (decision 11, plan `static-calls-on-vector-types`).

```cove
import std::types::vector { Vec2f, Vec3f, Vec4f, Vec4i, Vec2d, Vec3d, Vec4d, Vec2i64, Vec4i64 };
import std::types::matrix { Mat2f, Mat3f, Mat4f, Mat2d, Mat3d, Mat4d };
import std::libc::stdint { INT32_MIN, INT64_MIN };
import std::libc::assert;
import std::libc::math { acosf, acos, sin, cos };
import std::ops;
import std::math::simd;

// Importers get the vector and matrix types the API takes and returns.
export { Vec2f, Vec3f, Vec4f, Vec2d, Vec3d, Vec4d, Mat2f, Mat3f, Mat4f, Mat2d, Mat3d, Mat4d };

static constexpr double UNIT_TOLERANCE = 2e-4;    // glam's |axis·axis - 1| bound for a unit axis

/** The functions every float vector shape has; implemented for Vec2f, Vec3f and Vec4f. */
trait FloatVector {
    float dot(Self other) const;               // the lanes' products summed, in lane order
    float length() const;
    float length_squared() const;
    float distance(Self other) const;
    Self normalize() const;                    // self / length(); a zero vector gives NaNs
    Self normalize_fast() const;               // self times simd::rsqrtf(length_squared())
    Self lerp(Self other, float t) const;      // self * (1 - t) + other * t, GLSL's mix: exact at t = 0 and 1
    Self min(Self other) const;                // __builtin_elementwise_min
    Self max(Self other) const;                // __builtin_elementwise_max
    Self clamp(Self low, Self high) const;     // min(max(self, low), high)
    Self abs() const;
    Self sqrt() const;
    Self floor() const;
    Self ceil() const;
    Self round() const;                        // half away from zero, as C's round
    Self sin() const;                          // lane-wise, radians; _sincos_f, 1.9e-7
    Self cos() const;
    (Self, Self) sincos() const;               // both from one evaluation
    Self sin_fast() const;                     // _sincos_fast_f: degree 7, 1.5e-6
    Self cos_fast() const;                     // degree 6, 9.2e-6
    (Self, Self) sincos_fast() const;
}

impl FloatVector for Vec2f { … }
impl FloatVector for Vec3f { … }
impl FloatVector for Vec4f { … }

impl Vec3f {
    Vec3f cross(Vec3f other) const;
}

/** The functions every square float matrix has; implemented for Mat2f, Mat3f and Mat4f. */
trait FloatMatrix {
    Self transpose() const;
    float determinant() const;
    Self inverse() const;                      // a singular matrix gives infinities or NaNs
}

impl FloatMatrix for Mat2f { … }
impl FloatMatrix for Mat3f { … }
impl FloatMatrix for Mat4f { … }               // inverse() is simd::inverse4f(self)

impl Mat2f {
    static Mat2f identity();
}

impl Mat3f {
    static Mat3f identity();
    static Mat3f load_packed(const float packed[3][3]);    // column c from packed[c]
    void store_packed(float packed[3][3]) const;           // packed[c][r] = self[c][r]
    Quatf to_quat() const;                                 // of a rotation matrix
}

impl Mat4f {
    static Mat4f identity();
    static Mat4f translation(Vec3f offset);
    static Mat4f rotation(Vec3f axis, float angle);        // unit axis (debug assert), angle in radians, right-handed
    static Mat4f scaling(Vec3f factors);
    static Mat4f look_at(Vec3f eye, Vec3f target, Vec3f up);                         // right-handed view
    static Mat4f perspective(float fov_y, float aspect, float near, float far);       // depth 0..1
    static Mat4f perspective_gl(float fov_y, float aspect, float near, float far);    // depth -1..1
    static Mat4f ortho(float left, float right, float bottom, float top, float near, float far);
    static Mat4f ortho_gl(float left, float right, float bottom, float top, float near, float far);
    Mat4f inverse_affine() const;              // last row (0, 0, 0, 1)
    Mat4f inverse_rigid() const;               // a rotation and a translation, no scale
    Mat4f translate(Vec3f offset) const;       // self * Mat4f::translation(offset)
    Mat4f scale(Vec3f factors) const;          // self * Mat4f::scaling(factors)
    Quatf to_quat() const;                     // of the upper-left 3×3, a rotation
    Vec3f project(Vec3f point, Vec4f viewport) const;         // self is the view-projection; depth 0..1
    Vec3f project_gl(Vec3f point, Vec4f viewport) const;      // depth -1..1 mapped to 0..1, as glm's projectNO
    Vec3f unproject(Vec3f window, Vec4f viewport) const;      // self is the inverse view-projection
    Vec3f unproject_gl(Vec3f window, Vec4f viewport) const;
}

/** A rotation as a unit quaternion (x, y, z, w) of floats, w the real part. */
struct Quatf {
    Vec4f v;    // (x, y, z, w): the vector part in x, y, z and the real part in w
}

impl Quatf {
    static Quatf identity();                               // (0, 0, 0, 1)
    static Quatf from_axis_angle(Vec3f axis, float angle); // unit axis (debug assert)
    Vec3f rotate(Vec3f point) const;                       // a unit quaternion
    Quatf conjugate() const;
    Quatf inverse() const;                                 // conjugate / dot(self, self)
    Quatf normalize() const;
    float dot(Quatf other) const;
    Quatf nlerp(Quatf other, float t) const;               // on the short path
    Quatf slerp(Quatf other, float t) const;               // on the short path
    Quatf slerp_fast(Quatf other, float t) const;          // Eberly's estimate, on the short path
    Mat3f to_mat3() const;
    Mat4f to_mat4() const;
}

impl ops::Mul for Quatf {
    Quatf mul(const Quatf *other) const;                   // the Hamilton product: self * other applies other first
}

/** Internal: the sine and cosine of each lane, DirectXMath's XMScalarSinCos polynomial. */
(Vec4f, Vec4f) _sincos_f(Vec4f angles);

/** Internal: the same, DirectXMath's XMScalarSinCosEst polynomial of degree 7 and 6. */
(Vec4f, Vec4f) _sincos_fast_f(Vec4f angles);
```

The `double` set, in the same file after the `float` set:

```cove
/** The functions every double vector shape has; implemented for Vec2d, Vec3d and Vec4d. */
trait DoubleVector {
    double dot(Self other) const;
    double length() const;
    double length_squared() const;
    double distance(Self other) const;
    Self normalize() const;
    Self normalize_fast() const;               // simd::rsqrtd; on x86-64 the squared length in float's normal range
    Self lerp(Self other, double t) const;
    Self min(Self other) const;
    Self max(Self other) const;
    Self clamp(Self low, Self high) const;
    Self abs() const;
    Self sqrt() const;
    Self floor() const;
    Self ceil() const;
    Self round() const;
    Self sin() const;                          // _sincos_d, 0.80 ulp
    Self cos() const;
    (Self, Self) sincos() const;
    Self sin_fast() const;                     // _sincos_fast_d: 1.5e-6, faster, not more accurate than float's
    Self cos_fast() const;
    (Self, Self) sincos_fast() const;
}

impl DoubleVector for Vec2d { … }
impl DoubleVector for Vec3d { … }
impl DoubleVector for Vec4d { … }

impl Vec3d {
    Vec3d cross(Vec3d other) const;
}

/** The functions every square double matrix has; implemented for Mat2d, Mat3d and Mat4d. */
trait DoubleMatrix {
    Self transpose() const;
    double determinant() const;
    Self inverse() const;
}

impl DoubleMatrix for Mat2d { … }
impl DoubleMatrix for Mat3d { … }
impl DoubleMatrix for Mat4d { … }              // inverse() is simd::inverse4d(self)

impl Mat2d {
    static Mat2d identity();
}

impl Mat3d {
    static Mat3d identity();
    static Mat3d load_packed(const double packed[3][3]);
    void store_packed(double packed[3][3]) const;
    Quatd to_quat() const;
}

impl Mat4d {
    static Mat4d identity();
    static Mat4d translation(Vec3d offset);
    static Mat4d rotation(Vec3d axis, double angle);
    static Mat4d scaling(Vec3d factors);
    static Mat4d look_at(Vec3d eye, Vec3d target, Vec3d up);
    static Mat4d perspective(double fov_y, double aspect, double near, double far);
    static Mat4d perspective_gl(double fov_y, double aspect, double near, double far);
    static Mat4d ortho(double left, double right, double bottom, double top, double near, double far);
    static Mat4d ortho_gl(double left, double right, double bottom, double top, double near, double far);
    Mat4d inverse_affine() const;
    Mat4d inverse_rigid() const;
    Mat4d translate(Vec3d offset) const;
    Mat4d scale(Vec3d factors) const;
    Quatd to_quat() const;
    Vec3d project(Vec3d point, Vec4d viewport) const;
    Vec3d project_gl(Vec3d point, Vec4d viewport) const;
    Vec3d unproject(Vec3d window, Vec4d viewport) const;
    Vec3d unproject_gl(Vec3d window, Vec4d viewport) const;
}

/** A rotation as a unit quaternion (x, y, z, w) of doubles, w the real part. */
struct Quatd {
    Vec4d v;
}

impl Quatd {
    static Quatd identity();
    static Quatd from_axis_angle(Vec3d axis, double angle);
    Vec3d rotate(Vec3d point) const;
    Quatd conjugate() const;
    Quatd inverse() const;
    Quatd normalize() const;
    double dot(Quatd other) const;
    Quatd nlerp(Quatd other, double t) const;
    Quatd slerp(Quatd other, double t) const;              // libm's acos and _sincos_d
    Quatd slerp_fast(Quatd other, double t) const;         // Eberly's estimate: error 2e-5, as in float
    Mat3d to_mat3() const;
    Mat4d to_mat4() const;
}

impl ops::Mul for Quatd {
    Quatd mul(const Quatd *other) const;
}

/** Internal: the sine and cosine of each lane, fdlibm's kernels; glibc's sin and cos past 2^20. */
(Vec4d, Vec4d) _sincos_d(Vec4d angles);

/** Internal: _sincos_fast_f's polynomials in double lanes. */
(Vec4d, Vec4d) _sincos_fast_d(Vec4d angles);
```

`lib/std/math/simd/portable.cove`, module `std::math::simd::portable`, and the target files with the same names and signatures:

```cove
import std::types::vector { Vec4f, Vec4d };
import std::types::matrix { Mat4f, Mat4d };

// Importers get the types of the API.
export { Vec4f, Vec4d, Mat4f, Mat4d };

Mat4f inverse4f(const Mat4f *m);    // a singular matrix gives infinities or NaNs
Mat4d inverse4d(const Mat4d *m);
float rsqrtf(float x);              // 1 / sqrt(x): exact here, an estimate in the target files
double rsqrtd(double x);
```

`lib/std/math/simd.cove`: `import std::math::simd::portable;` and `export std::math::simd::portable;`, as `lib/std/map/group.cove` does.

---

## Internal Structure

Short forms of the non-obvious bodies; the rest follow from the Public API comments. `S` below stands for `__builtin_shufflevector`. Each `double` body is its `float` twin's with the lane type changed, `Vec4i64` and `INT64_MIN` for `Vec4i` and `INT32_MIN` in sign masks, and `double` constants; only `_sincos_d` differs in substance. A trait function on `Vec2f` or `Vec3f` that needs a kernel of four lanes spreads its value into a `Vec4f` (`(Vec4f){ *self, 0, 0 }`; a `Vec3f` casts for free) and takes its lanes back by a swizzle.

### `_sincos_f`, ported from DirectXMath's `XMScalarSinCos`

```cove
inline (Vec4f, Vec4f) _sincos_f(Vec4f angles) {
    // Reduce to [-π, π]: round angles / 2π by adding and subtracting 1.5 · 2^23, then reflect into [-π/2, π/2],
    // where cosine's sign flips. Coefficients: DirectXMath's, which its doc comment names.
    Vec4f q = (angles * INV_TWO_PI + ROUNDER) - ROUNDER;
    Vec4f x = angles - TWO_PI * q;
    …    // reflect: x' = copysign(π, x) - x where |x| > π/2 (the lane mask of a comparison), sign = -1 there
    Vec4f x2 = x * x;
    Vec4f s = x * (1 + x2 * (S1 + x2 * (S2 + x2 * (S3 + x2 * (S4 + x2 * S5)))));    // degree 11
    Vec4f c = sign * (1 + x2 * (C1 + x2 * (C2 + x2 * (C3 + x2 * (C4 + x2 * C5)))));    // degree 10

    return s, c;
}
```

Its constants are `static constexpr float`s with DirectXMath's values (`docs/conventions.md` allows a ported function's constants with the source's values). Its doc comment states the error, 1.9e-7 for angles in [-4π, 4π], and that the reduction holds while `|angle| / 2π` stays below 2²², with the error growing with the angle's size as float spacing does.

### `_sincos_d`, ported from fdlibm

```cove
inline (Vec4d, Vec4d) _sincos_d(Vec4d angles) {
    if ((__builtin_elementwise_abs(angles) >= LARGE) != 0) {    // some lane at or past 2^20, or infinite
        return _sincos_libm(angles);                            // glibc's sin and cos of each lane
    }
    Vec4d t = angles * INV_PIO2 + ROUNDER_D;                    // 1.5 · 2^52: n in t's low mantissa bits
    Vec4i64 quadrant = (Vec4i64)t & 3;
    Vec4d n = t - ROUNDER_D;
    Vec4d r = angles - n * PIO2_1;                              // exact: PIO2_1 has 33 bits and |n| < 2^20
    …    // y = r - n * PIO2_2 - n * PIO2_3, carrying the bits each subtraction loses in tail (fdlibm's medium path)
    …    // s = __kernel_sin(y, tail), c = __kernel_cos(y, tail): degree 13 and 14 in y², fdlibm's coefficients
    Vec4i64 swap = -(quadrant & 1);                             // all ones where sine and cosine trade places
    …    // sine = select(swap, c, s) ^ ((quadrant & 2) << 62); cosine = select(swap, s, c) ^ (((quadrant + 1) & 2) << 62)

    return sine, cosine;
}
```

`LARGE` is 2²⁰, `PIO2_1`, `PIO2_2`, `PIO2_3` and the tail are fdlibm's `pio2_1`, `pio2_2`, `pio2_3` and `pio2_3t`, and the coefficients `S1` to `S6` and `C1` to `C6` its `__kernel_sin` and `__kernel_cos` ones, each a `static constexpr double` with the source's value. An infinite lane takes the libm branch, which returns NaN as C does; a NaN lane fails the comparison and comes out of the polynomial as NaN. The file's `//` notes give fdlibm's origin and its notice ("Developed at SunPro, a Sun Microsystems, Inc. business. Permission to use, copy, modify, and distribute this software is freely granted, provided that this notice is preserved."), as `docs/conventions.md` (Comments and numbers) requires for ported code. Its doc comment states the error, at most 0.80 ulp measured, against glibc's 0.52. `_sincos_libm`, a `_` helper beside it, fills both results lane by lane from `sin` and `cos`, out of the hot path.

### `_sincos_fast_f` and `_sincos_fast_d`, DirectXMath's `XMScalarSinCosEst`

The same reduction and reflection as `_sincos_f`, then DirectXMath's degree-7 sine and degree-6 cosine minimax polynomials, `x(1 + x²(E1 + x²(E2 + x² E3)))` and `sign(1 + x²(F1 + x²(F2 + x² F3)))`, three multiply-adds each where the accurate kernel has five. `_sincos_fast_d` evaluates the same coefficients on `Vec4d` with the `double` reduction by 2π (rounded by 1.5 · 2⁵²), so it is faster than `_sincos_d` (2.75 / 1.36 against 5.72 / 3.84 ns for one angle) and no more accurate than the `float` form: sine 1.5e-6 and cosine 9.2e-6 absolute in [-2π, 2π], the polynomials' own error. The reduction holds while `|angle| / 2π` stays below 2²² for `float` and 2⁵¹ for `double`.

### `cross` and the `Quatf` product

```cove
inline Vec3f cross(Vec3f other) const {
    Vec3f c = *self * other.yzx - self.yzx * other;

    return c.yzx;
}

inline Quatf mul(const Quatf *other) const {
    Vec4f a = self.v;
    Vec4f b = other.v;
    Vec4i sign = { 0, 0, 0, INT32_MIN };    // flips lane w of the middle terms
    Vec4f middle = a.xyzx * b.wwwx + a.yzxy * b.zxyy;

    return (Quatf){ a.wwww * b + (Vec4f)((Vec4i)middle ^ sign) - a.zxyz * b.yzxz };
}
```

### `rotate`, `to_mat4`

```cove
inline Vec3f rotate(Vec3f point) const {
    Vec3f u = self.v.xyz;
    Vec3f t = u.cross(point) + self.v.w * point;

    return point + 2.0f * u.cross(t);
}
```

`to_mat3` builds each column from two swizzle products of `q` and `q2 = q + q` plus a constant, as the probe's vector form did: column 0 is `(1, 0, 0) + (yy2, xy2, xz2)·(-1, 1, 1) + (zz2, wz2, wy2)·(-1, 1, -1)`, columns 1 and 2 alike. `to_mat4` is `to_mat3`'s columns with lane 3 zero and the column `(0, 0, 0, 1)`.

### The 4×4 inverse, portable (block method)

```cove
// A, B, C, D: the 2×2 blocks, each a Vec4f in the order (m00, m10, m01, m11) of its columns.
Vec4f a = S(m[0], m[1], 0, 1, 4, 5);
Vec4f b = S(m[0], m[1], 2, 3, 6, 7);
Vec4f c = S(m[2], m[3], 0, 1, 4, 5);
Vec4f d = S(m[2], m[3], 2, 3, 6, 7);
Vec4f det = S(m[0], m[2], 0, 2, 4, 6) * S(m[1], m[3], 1, 3, 5, 7) - S(m[0], m[2], 1, 3, 5, 7) * S(m[1], m[3], 0, 2, 4, 6);
// det holds |A|, |B|, |C|, |D|. With three 2×2 helpers, block_mul, adj_mul and mul_adj (each two swizzles, two
// products and an add or subtract), the inverse's blocks are
//   X = |D|A - B(D#C),  W = |A|D - C(A#B),  Y = |B|C - D(A#B)#,  Z = |C|B - A(D#C)#
// and |M| = |A||D| + |B||C| - tr((A#B)(D#C)). Each block times (1, -1, -1, 1) / |M|, then the columns are
// S(X, Y, 3, 1, 7, 5), S(X, Y, 2, 0, 6, 4), S(Z, W, 3, 1, 7, 5), S(Z, W, 2, 0, 6, 4).
```

The function comes from Eric Zhang's article, written for row-major matrices; it inverts a column-major one unchanged, since the inverse of a transpose is the transpose of the inverse. The doc comment names the source in a `See:` note. `inverse4d` is the same on `Vec4d`, with `double` helpers of its own (the probe matched scalar cofactors to 2.2e-16 and `inverse * m` to the identity within 6.7e-16). The 4×4 `determinant()` of each element type uses the same first steps and stops at `|M|`. Each doc comment of `inverse` says that the block method is less stable than LU with pivoting on nearly singular matrices.

### The 4×4 inverse, AArch64 (cglm's NEON order)

cglm's `glm_mat4_inv_neon` (cglm 0.9.6, MIT, `include/cglm/simd/neon/mat4.h`, the second definition), each NEON shuffle written as `S`: `vzipq_f32(a, b)` is `S(a, b, 0, 4, 1, 5)` and `S(a, b, 2, 6, 3, 7)`, `vextq_f32(a, b, 2)` is `S(a, b, 2, 3, 4, 5)`, `vrev64q_f32(a)` is `a.yxwz`, the pairwise sums `vpaddq_f32` are two swizzles and an add, and the final sign masks are multiplications by `(1, -1, 1, -1)` and `(-1, 1, -1, 1)`. The probe of this port matched cglm to 6e-8 and compiled to 70 AArch64 instructions. The file's `//` notes give cglm's project, tag v0.9.6 and its MIT notice, as `docs/conventions.md` (Comments and numbers) requires for ported code.

### The 3×3 inverse and the affine inverse

```cove
Vec3f r0 = m[1].cross(m[2]);
Vec3f r1 = m[2].cross(m[0]);
Vec3f r2 = m[0].cross(m[1]);
float inv = 1.0f / m[0].dot(r0);
// Transpose (r0, r1, r2) by S, with a zero vector as the fourth row, then scale by inv.
```

`inverse_affine` is this inverse of the upper-left 3×3 (`m[c].xyz`), then column 3 is `-(R⁻¹ * t)` with `t = m[3].xyz`, and lane 3 of the columns is `(0, 0, 0, 1)`. `inverse_rigid` transposes the 3×3 in place of inverting it.

### `slerp`, `slerp_fast`

```cove
// slerp: c = dot(a, b); on c < 0, b = -b and c = -c (the short path). s = sqrt(1 - c * c). Below s = 1e-3
// (an angle under about 0.06°) nlerp gives the same result to float precision and avoids dividing by s.
// θ = acosf(c); one _sincos_f of ((1 - t) θ, t θ, 0, 0) gives both sines; result (a sin((1-t)θ) + b sin(tθ)) / s.

// slerp_fast: Eberly's estimate with n = 8 and μ = 1.85298109240830: for x = c (after the short-path flip),
// u_i = 1 / (i (2i + 1)), v_i = i / (2i + 1), u_8 and v_8 times μ; b_i(t) = (u_i t² - v_i)(x - 1);
// coefficient(t) = t (1 + b_1 (1 + b_2 (… (1 + b_8)))). The result is a·coefficient(1 - t) + b·coefficient(t).
// Compute the coefficients for t and 1 - t together, as the two lanes of a Vec2f, eight multiply-adds deep.
```

The 1e-3 threshold and μ are named `static constexpr` constants with comments citing cglm (for the threshold) and Eberly (for μ, the value of his paper's FPU table for n = 8). `Quatd::slerp` uses `acos` and one `_sincos_d` of `((1 - t) θ, t θ)`, and its threshold is 1e-6, below which nlerp agrees to `double` precision (the doc comment and the test check it).

### `to_quat` (Shepperd's method)

The largest of `trace`, `m00`, `m11` and `m22` picks one of four branches, each with one `sqrt`, as glm's `quat_cast` does; this keeps the result accurate for rotations near 180°, where the trace form divides by a value near zero.

### Look-at, perspective, ortho, project

Each writes its columns directly, as GLSL-convention references give them (glm's `lookAtRH`, `perspectiveRH_ZO`, `perspectiveRH_NO`, `orthoRH_ZO`, `orthoRH_NO`, `projectZO`, `projectNO`):

| Function | Columns |
| --- | --- |
| `Mat4f::look_at(eye, target, up)` | `f = normalize(target - eye)`, `s = normalize(f × up)`, `u = s × f`; columns `(s.x, u.x, -f.x, 0)`, `(s.y, u.y, -f.y, 0)`, `(s.z, u.z, -f.z, 0)`, `(-s·eye, -u·eye, f·eye, 1)` |
| `Mat4f::perspective(fov_y, aspect, n, f)` | `g = cos(fov_y / 2) / sin(fov_y / 2)` from one `_sincos_f`; `(g / aspect, 0, 0, 0)`, `(0, g, 0, 0)`, `(0, 0, f / (n - f), -1)`, `(0, 0, n f / (n - f), 0)` |
| `Mat4f::perspective_gl` | as `Mat4f::perspective`, with column 2 `(0, 0, (f + n) / (n - f), -1)` and column 3 `(0, 0, 2 n f / (n - f), 0)` |
| `Mat4f::ortho(l, r, b, t, n, f)` | `(2 / (r - l), 0, 0, 0)`, `(0, 2 / (t - b), 0, 0)`, `(0, 0, 1 / (n - f), 0)`, `(-(r + l) / (r - l), -(t + b) / (t - b), n / (n - f), 1)` |
| `Mat4f::ortho_gl` | as `Mat4f::ortho`, with column 2 `(0, 0, 2 / (n - f), 0)` and column 3's z `(f + n) / (n - f)` |
| `Mat4f::rotation(axis, angle)` | `s, c` from one `_sincos_f`, `k = 1 - c`; column j is `axis[j] * k * axis + c·e_j + s·(axis × e_j)`, lane 3 zero; column 3 `(0, 0, 0, 1)` |
| `p.project(point, vp)` | `h = *self * (Vec4f){ point, 1 }`, `ndc = h.xyz / h.w`; `(vp.x + (ndc.x + 1) / 2 · vp.z, vp.y + (ndc.y + 1) / 2 · vp.w, ndc.z)`; `project_gl` maps z by `(ndc.z + 1) / 2` |
| `inv.unproject(window, vp)` | `ndc = ((window.x - vp.x) / vp.z · 2 - 1, (window.y - vp.y) / vp.w · 2 - 1, window.z)`, `h = *self * (Vec4f){ ndc, 1 }`, `h.xyz / h.w`; `unproject_gl` maps z by `window.z · 2 - 1` |

The `d` forms are the same with `_sincos_d`. Look-at divides by the lengths through `__builtin_elementwise_sqrt`, not libm's `sqrtf`, which needs no `errno` path; every square root in the module does the same.

### Costs for the `Cost:` sections

State each as a count of operations, without nanoseconds, as other std modules do: `dot` "a multiply and two adds (three for `Vec4f`)"; `normalize` "a dot product, a square root and a division of each lane"; `normalize_fast` "a dot product, a reciprocal square root estimate and one to three Newton–Raphson steps; on targets without one, as `normalize`"; `inverse` (4×4) "about 30 vector multiplies or multiply-adds, 20 shuffles and one division"; `inverse_rigid` "a 3×3 transpose by shuffles and one matrix-vector product"; `rotate` "two cross products, three multiply-adds"; `slerp` "a dot product, a square root, C's `acosf` (`acos` for `Quatd`), whose cost the C library decides, one `_sincos_f` (`_sincos_d`) and a division"; `Mat4f::perspective` "one `_sincos_f`, two divisions, and the stores of four columns". A `double` function's cost names the same operations; its doc comment adds "on `double` lanes, twice the registers of the `float` form without AVX" where the `Vec4d` is the operand.

---

## Ordered Implementation Steps

1. **Branch.** After plans `matrix-type-names` and `static-calls-on-vector-types` are both on `main`, create the worktree `.worktrees/std-math` on `feature/std-math` from `main` (`~/.claude/skills/_shared/worktree.md`). Check: `grep -n 'Mat4d' lib/std/types/matrix.cove` finds the typedef, and a scratch file with `impl float<4,4> { static float<4,4> zero() { return (float<4,4>){}; } }`, a `typedef float<4,4> M;` and a call `M::zero()` compiles.
2. **The leaf's portable code.** Create `lib/std/math/simd/portable.cove`: the license header, a module doc comment ("the portable form of std::math's architecture-specific pieces"), the imports and export of `## Public API`, the block-method `inverse4f` and `inverse4d` with their `inline` 2×2 helpers for each element type (each documented), `rsqrtf` and `rsqrtd`. Create `lib/std/math/simd.cove`, shaped as `lib/std/map/group.cove`. Check: `cove check` of a scratch file importing `std::math::simd` and calling all four.
3. **The leaf's target files.** Create `lib/std/math/simd.x86_64.cove` (imports `std::math::simd::portable { inverse4f, inverse4d }`, exports them, and defines `rsqrtf` and `rsqrtd` with `import c "xmmintrin.h" { __m128 };` and `_mm_rsqrt_ss`, one Newton–Raphson step `y * (1.5 - 0.5 x y²)` for `float` and three in `double` for `double`) and `lib/std/math/simd.aarch64.cove` (the NEON-order `inverse4f`, `inverse4d` passed on from `portable`, and `rsqrtf` and `rsqrtd` with `import c "arm_neon.h";`, `vrsqrtes_f32` with two `vrsqrtss_f32` steps and `vrsqrted_f64` with three `vrsqrtsd_f64` steps), each with a module doc comment of one sentence and the `See:` links, as `lib/std/map/group.x86_64.cove` has. Check: `cove check --cflag --target=aarch64-linux-gnu` on the scratch file compiles the AArch64 file.
4. **`std::math`, `float`.** Create `lib/std/math.cove` in the order `docs/conventions.md` gives: header, module doc comment (description of at most 60 words, naming the `float` and `double` forms and what the module is not, a 12-line `Example:`, `See:` links to `https://covelang.org/std/math/` and `https://covelang.org/api/std/math/`), imports and export, `UNIT_TOLERANCE` and the kernels' and slerp's constants, `_sincos_f` and `_sincos_fast_f`, `FloatVector`, its impls, `impl Vec3f`, `FloatMatrix`, its impls, `impl Mat2f`, `impl Mat3f`, `impl Mat4f` (each impl's static functions first), `Quatf`, `impl Quatf`, `impl ops::Mul for Quatf`. The kernels come first since the others call them. Check: `python3 tools/style_check.py lib/std/math.cove lib/std/math` prints nothing.
5. **`std::math`, `double`.** After the `float` set, in the same order: `_sincos_d`'s constants, `_sincos_libm`, `_sincos_d` and `_sincos_fast_d`, then `DoubleVector` through `impl ops::Mul for Quatd`, each the twin of its `float` declaration with the changes `## Internal Structure` names. Check: the style check again, and a scratch file calling `_sincos_d` on 100,000 angles against `sinl` and `cosl` stays within 1 ulp.
6. **Generated code.** For `inverse`, `transpose`, `cross`, `*` on `Quatf` and `Quatd`, `rotate`, `to_mat4`, `normalize`, `normalize_fast`, the four kernels and `Mat4f::perspective`, on both element types, emit a scratch file that calls each in a function of its own (`cove emit`), compile its C with clang 20 `-O2 -S`, `-O2 -march=x86-64-v3 -S` and `-O2 --target=aarch64-linux-gnu -S`, and compare the instruction counts with `## Addendum: Measurements`, which lists the counts per function it has. A count more than 10% above the table's, a call of a libm function other than `acosf`, `acos` and `_sincos_d`'s large-angle `sin` and `cos`, or a spill to the stack in a `float` function is a finding to fix before going on; `double` functions without AVX may spill a `Mat4d`'s columns, and the notes record how many. Record the counts, including those of the rows the addendum lacks, in the plan's implementation notes.
7. **Tests.** Create `tests/std/source/math_test.cove` with the cases of `## Expected Behaviour` (std::math) and `tests/std/source/math/simd_test.cove` with those for the leaf, which compares `simd`'s functions with `simd::portable`'s, as `docs/conventions.md` (Tests and benchmarks) asks of a module with a faster implementation. Check: `cove test --filter math` in `tests/std`, debug and `--release`, passes; one run at a time.
8. **Benchmarks.** In `bench/compare`:
    - `source/foreign.h`: add to `Inputs`, before `result` ([bench/compare/source/foreign.h:95](bench/compare/source/foreign.h#L95)), `const float *matrices` (2,048 column-major 4×4 matrices, 16-byte aligned, the first 1,024 invertible and well conditioned), `const float *affine` (1,024 affine ones), `const float *rigid` (1,024 rigid ones), `const float *quats` (2,048 unit quaternions), `const float *points` (1,024 `Vec4f` with w = 1), `const float *angles` (1,024), the same six as `const double *` with the suffix `_d` (32-byte aligned), `size_t math_count`, `float *math_out` and `double *math_out_d` (room for 1,024 matrices each). Mirror the fields in Rust's `Inputs` ([bench/compare/rust/src/lib.rs:58](bench/compare/rust/src/lib.rs#L58)) and Zig's ([bench/compare/zig/compare.zig:27](bench/compare/zig/compare.zig#L27)), whose `inputs_have_one_layout` test checks the sizes. Declare the C++ and Rust loops of the table in `## Architecture Decisions`, `cxx_math_<work>` and `rust_math_<work>`, each `void (Inputs *, size_t)`, for both element types.
    - `source/harness.cove`'s `prepare` ([bench/compare/source/harness.cove:260](bench/compare/source/harness.cove#L260)) fills the new inputs from its random generator, the `double` arrays from the same values as the `float` ones.
    - `source/math_test.cove`: std's loops, cglm's loops through `import c "cglm/cglm.h" pkg "cglm";` (compiled by cove's build with the run's flags, as `c_ring.h` is), a `[[bench]]` per work and contender pair as `bitset_test.cove` has, and one same-answer `[[test]]` per work with the tolerances above.
    - `cxx/math_glm.cpp` (new): glm's loops (`#include <glm/glm.hpp>`, `<glm/gtc/quaternion.hpp>`, `<glm/gtc/matrix_transform.hpp>`, `<glm/gtc/matrix_inverse.hpp>`; `glm::mat4` and `glm::dmat4` and the rest), each named by a macro `LOOP(work)` that pastes `GLM_LOOP_PREFIX` (default `cxx_math_glm_`) before the work's name. `run.py` compiles it twice into the C++ archive, as `## Architecture Decisions` (Benchmarks) says: once plainly, once with `-DGLM_FORCE_INTRINSICS -DGLM_FORCE_DEFAULT_ALIGNED_GENTYPES -Dglm=glm_simd -DGLM_LOOP_PREFIX=cxx_math_glm_simd_`; `foreign.h` declares both sets; `math_test.cove` gives each set its own contender name, `glm` and `glm SIMD`. Read the SIMD object's generated inverse and quaternion product once and confirm they use glm's SSE functions (`glm_mat4_inverse`, `_mm_shuffle_ps` sequences); if they do not, stop and report.
    - `cxx/compare.cpp`: DirectXMath's loops (`#include "third_party/DirectXMath/DirectXMath.h"`, `float` only), including `XMVectorSinCos` and `XMVectorSinCosEst` for the two `sincos` works.
    - `cxx/third_party/DirectXMath/`: DirectXMath's `DirectXMath.h`, `DirectXMathConvert.inl`, `DirectXMathMatrix.inl`, `DirectXMathMisc.inl`, `DirectXMathVector.inl` and `LICENSE` from tag `oct2024`, unchanged, and a `sal.h` of the ten empty SAL macros DirectXMath uses on Linux (`_In_`, `_In_reads_(n)`, `_In_reads_bytes_(n)`, `_Out_`, `_Out_opt_`, `_Out_writes_(n)`, `_Out_writes_bytes_(n)`, `_Success_(x)`, `_Use_decl_annotations_`, `_Analysis_assume_(x)`), with a comment naming its purpose; `run.py`'s C++ build adds `-Icxx/third_party/DirectXMath`.
    - `rust/Cargo.toml`: `glam = "=0.34.3"` (rust-version 1.85, within the pinned toolchain 1.89); run `cargo fetch` once with the network to cache it and update `Cargo.lock`; `rust/src/lib.rs`: glam's loops, `Mat4` and `DMat4` and the rest.
    - `run.py`: `check_dependencies` ([bench/compare/run.py:103](bench/compare/run.py#L103)) adds `(["pkg-config", "--exists", "cglm"], "cglm not found by pkg-config; install libcglm-dev")` and a check that `clang++ -E` of `#include <glm/glm.hpp>` succeeds ("glm not found; install libglm-dev"); `describe_setup` names cglm's and glm's versions, glm's two configurations, DirectXMath's tag and glam's version.
    Check: `python3 bench/compare/run.py --check <clang++>` passes; the same-answer tests pass (`cove test` in `bench/compare` with the foreign archives built, as `run.py` does).
9. **Run the comparison.** `make bench-compare`, alone on the machine (no other heavy run), and paste its tables into `docs/performance/results.md` as printed. Compare each row with the parity target; record each row below 1 in the implementation notes with its ratio, and the `Mat4 product` row at v3 as plan `avx-matrix-product`'s, not this plan's. For `Vec3d normalize` and `Look-at`, read the generated code of glm's loop and record whether clang vectorized it across calls.
10. **Documents** (`## Documentation Impact`), then `make PROFILE=release api-docs`, which writes `docs/api/std/math.md`, `docs/api/std/math/simd.md` and `docs/api/std/math/simd/portable.md` and the index lines it keeps.
11. **Decisions file.** Create `.agents/ssot/std-math.md` and its index line (`## Documentation Impact`).
12. **Full run.** `make test` through the guard (`guarded-test.sh`), never directly, as the user's rule says; then `make docs`.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Create | `lib/std/math.cove` |
| Create | `lib/std/math/simd.cove` |
| Create | `lib/std/math/simd/portable.cove` |
| Create | `lib/std/math/simd.x86_64.cove` |
| Create | `lib/std/math/simd.aarch64.cove` |
| Create | `tests/std/source/math_test.cove` |
| Create | `tests/std/source/math/simd_test.cove` |
| Create | `bench/compare/source/math_test.cove` |
| Modify | `bench/compare/source/foreign.h` |
| Modify | `bench/compare/source/harness.cove` |
| Modify | `bench/compare/cxx/compare.cpp` |
| Create | `bench/compare/cxx/math_glm.cpp` |
| Create | `bench/compare/cxx/third_party/DirectXMath/` (five headers, `LICENSE`, `sal.h`) |
| Modify | `bench/compare/rust/Cargo.toml`, `bench/compare/rust/Cargo.lock`, `bench/compare/rust/src/lib.rs` |
| Modify | `bench/compare/zig/compare.zig` (the `Inputs` fields only) |
| Modify | `bench/compare/run.py` |
| Modify | `bench/CLAUDE.md` |
| Create | `docs/std/math.md` |
| Modify | `docs/std/README.md`, `docs/std/types.md`, `mkdocs.yml` |
| Modify | `README.md`, `docs/tour.md`, `docs/from-c.md`, `docs/rationale/the-standard-library.md` |
| Modify | `docs/build/compiling.md` |
| Modify | `docs/performance.md`, `docs/performance/contenders.md`, `docs/performance/results.md`, `docs/performance/limits.md` |
| Modify | `ROADMAP.md` |
| Create | `docs/api/std/math.md`, `docs/api/std/math/simd.md`, `docs/api/std/math/simd/portable.md` (by `make api-docs`) |
| Modify | `docs/api/` index pages `make api-docs` rewrites |
| Create | `.agents/ssot/std-math.md` |
| Modify | `.agents/ssot/README.md`, `.agents/ssot/simd-in-std.md`, `.agents/ssot/benchmarks.md` |

---

## Expected Behaviour

Unit tests in `tests/std/source/math_test.cove` unless marked. `close(a, b, tol)` is a helper of the test, one per element type: every lane within `tol` absolutely. Exact cases use `==`. The tables give the `float` cases with their tolerance; the last table gives each case's `double` twin, with its own tolerance.

**Vectors**

| Case | Result |
| --- | --- |
| `(Vec3f){ 1, 2, 3 }.dot((Vec3f){ 4, 5, 6 })` | `32`, exactly |
| `(Vec4f){ 1, 2, 3, 4 }.dot((Vec4f){ 1, 1, 1, 1 })` | `10` |
| `(Vec3f){ 3, 4, 0 }.length()`, `.length_squared()`, `.normalize()` | `5`, `25`, `(0.6, 0.8, 0)` within 1e-7 |
| `(Vec3f){}.normalize()` | every lane NaN (documented, not trapped) |
| `normalize_fast()` of 10,000 random vectors | each lane within 5e-7 relative of `normalize()`'s (4 ulp) |
| `(Vec3f){ 1, 0, 0 }.cross((Vec3f){ 0, 1, 0 })` | `(0, 0, 1)`, exactly |
| `a.cross(b)` for random `a`, `b` | within 1e-6 of the scalar formula; `a.cross(b).dot(a)` within 1e-6 of 0 |
| `a.lerp(b, 0)`, `a.lerp(b, 1)` | `a` and `b`, exactly |
| `(Vec3f){ 0, 0, 0 }.lerp((Vec3f){ 2, 4, 6 }, 0.5f)` | `(1, 2, 3)` |
| `(Vec3f){ -1, 0.5f, 2 }.clamp((Vec3f){ 0, 0, 0 }, (Vec3f){ 1, 1, 1 })` | `(0, 0.5, 1)` |
| `(Vec4f){ -1.5f, 2.5f, 0.4f, -0.4f }.round()`, `.floor()`, `.ceil()`, `.abs()` | `(-2, 3, 0, -0)`, `(-2, 2, 0, -1)`, `(-1, 3, 1, -0)`, `(1.5, 2.5, 0.4, 0.4)` |
| `(Vec2f){ 4, 9 }.sqrt()`, `.min((Vec2f){ 5, 1 })`, `.max(…)` | `(2, 3)`, `(4, 1)`, `(5, 9)` |
| a generic `sum_lengths<T: math::FloatVector>(T a, T b)` with `Vec2f` and `Vec4f`, called with its type argument inferred, `sum_lengths(a, b)` (spec 8.3), and once written, `sum_lengths<Vec4f>(a, b)`; and one bounded by `math::DoubleVector` with `Vec3d`, inferred | compiles and gives the two lengths summed |

**Matrices**

| Case | Result |
| --- | --- |
| `Mat4f::identity().inverse()`, `Mat3f::identity().inverse()`, `Mat2f::identity().inverse()` | the identity, exactly |
| `(Mat2f){ { 1, 2 }, { 3, 4 } }.determinant()`, `.inverse()` | `-2`; `{ { -2, 1 }, { 1.5, -0.5 } }` |
| `m.inverse() * m` for 1,000 random well-conditioned `Mat4f` (diagonal plus 3) | within 1e-5 of `Mat4f::identity()` |
| the same for `Mat3f` | within 1e-5 |
| `m.determinant()` for `Mat4f` `{ {2,0,0,0}, {0,3,0,0}, {0,0,4,0}, {1,2,3,1} }` | `24` |
| `(Mat4f){}.inverse()` | non-finite elements, no trap |
| `m.transpose()[c][r] == m[r][c]` for every `c`, `r`, all three shapes | true, exactly |
| `Mat4f::translation((Vec3f){ 1, 2, 3 }).inverse_rigid()` | `Mat4f::translation((Vec3f){ -1, -2, -3 })`, exactly |
| `r.inverse_rigid()` and `r.inverse_affine()` for `r = Mat4f::rotation(axis, 0.7) * Mat4f::translation(t)` | within 1e-6 of `r.inverse()` |
| `a.inverse_affine()` for `a = Mat4f::translation(t) * Mat4f::scaling((Vec3f){ 2, 3, 4 })` | within 1e-6 of `a.inverse()` |
| `m.translate(t)`, `m.scale(s)` | equal to `m * Mat4f::translation(t)` and `m * Mat4f::scaling(s)` within 1e-6 |
| `Mat4f::rotation((Vec3f){ 0, 0, 1 }, π / 2) * (Vec4f){ 1, 0, 0, 1 }` | `(0, 1, 0, 1)` within 1e-6 |
| `Mat4f::rotation((Vec3f){ 1, 1, 0 }, 1)` in a debug build | aborts on the `assert` (`test::expect_abort`), skipped under `--release` |
| `Mat3f::load_packed(p)` then `store_packed(q)` | `q` equals `p`; `Mat3f::load_packed(p)[2].y == p[2][1]` |

**Camera**

| Case | Result |
| --- | --- |
| `Mat4f::look_at((Vec3f){ 0, 0, 5 }, (Vec3f){}, (Vec3f){ 0, 1, 0 }) * (Vec4f){ 0, 0, 0, 1 }` | `(0, 0, -5, 1)` within 1e-6 |
| `Mat4f::perspective(π / 2, 1, 1, 10)` times `(0, 0, -1, 1)` and `(0, 0, -10, 1)`, divided by w | z `0` and `1` within 1e-6 |
| `Mat4f::perspective_gl(π / 2, 1, 1, 10)`, the same points | z `-1` and `1` |
| `Mat4f::perspective(π / 2, 1, 10, 1)` (reverse-Z), the same points | z `1` and `0` |
| `Mat4f::ortho(-1, 1, -1, 1, 1, 10)` / `Mat4f::ortho_gl(…)`, the same points | z `0`, `1` / `-1`, `1` |
| `Mat4f::identity().project((Vec3f){ 0, 0, 0.5f }, (Vec4f){ 0, 0, 800, 600 })` | `(400, 300, 0.5)` |
| `Mat4f::identity().project_gl(…)` of the same point | `(400, 300, 0.75)` |
| `vp.inverse().unproject(vp.project(p, view), view)` for a perspective times a look-at `vp` and 100 points inside the frustum | `p` within 1e-4 |
| the same with `project_gl` and `unproject_gl` | `p` within 1e-4 |

**Quaternions**

| Case | Result |
| --- | --- |
| `Quatf::identity() * q` and `q * Quatf::identity()` | `q` within 1e-7 |
| `Quatf::from_axis_angle((Vec3f){ 0, 0, 1 }, π / 2).rotate((Vec3f){ 1, 0, 0 })` | `(0, 1, 0)` within 1e-6 |
| `(a * b).rotate(v)` | `a.rotate(b.rotate(v))` within 1e-5 |
| `q.rotate(v)` and `q.to_mat3() * v` for 1,000 random unit `q`, `v` | equal within 1e-6 |
| `q * q.inverse()`, `q * q.conjugate()` for unit `q` | the identity within 1e-6 |
| `m.to_quat().to_mat3()` for rotations by 0°, 90°, 179.9° and 180° about x, y, z and `(1, 1, 1) / √3` | `m` within 1e-5 (each of Shepperd's four branches runs) |
| `a.slerp(b, 0)`, `a.slerp(b, 1)` | `a`, `b` within 1e-6 |
| `a.slerp(b, t)` for 1,000 random pairs, t = 0, 1/16, …, 1 | within 4e-7 of a `double` slerp on the short path |
| `a.slerp(b.v * -1, t)` | equal to `a.slerp(b, t)` within 1e-6 (the short path) |
| `a.slerp(a, 0.5f)` | `a` (the nlerp branch, no division by zero) |
| `a.slerp_fast(b, t)`, same pairs | within 4e-5 of `slerp` |
| `a.nlerp(b, t)` | unit length within 1e-6, on the short path |
| `_sincos_f` of 100,000 angles in [-4π, 4π] | within 2.5e-7 of libm's `sin` and `cos` in `double` |
| `_sincos_fast_f`, the same angles | sine within 2e-6, cosine within 1e-5 |
| `(Vec4f){ 0, π / 6, π / 2, π }.sin()`, `.cos()` | `(0, 0.5, 1, 0)` and `(1, √3/2, 0, -1)` within 2.5e-7 |
| `v.sincos()` for random `Vec2f`, `Vec3f`, `Vec4f` | equal to `(v.sin(), v.cos())`, exactly; the same for `sincos_fast` |
| `v.sin_fast()` against `v.sin()` for 10,000 random `Vec4f` in [-4π, 4π] | within 2e-6; `cos_fast` against `cos` within 1e-5 |

**`double`**

| Case | Result |
| --- | --- |
| every case of the four tables above on the `d` types and functions (`Vec3d`, `Mat4d::perspective`, `Quatd`, …) | exact cases exact; the others within the tolerances below |
| a tolerance of 1e-7 or 1e-6 in `float` (`normalize`, `cross`, transforms, `rotate`, camera points, slerp's end points) | 1e-15 |
| a tolerance of 1e-5 in `float` (inverses, `to_quat`, composed rotations) | 1e-13 |
| the unproject round trips | `p` within 1e-10 |
| `Quatd::slerp` for the 1,000 random pairs | within 1e-15 of a `long double` slerp |
| `Quatd::slerp_fast`, same pairs | within 4e-5 of `slerp` (Eberly's error, not rounding's) |
| `normalize_fast()` of 10,000 random `Vec3d` | each lane within 3 ulp of `normalize()`'s on x86-64 and AArch64, equal elsewhere |
| `_sincos_d` of 100,000 angles each in [-2π, 2π] and [-2²⁰, 2²⁰], and of the nearest `double`s to kπ/2 for k = 1 to 10,000 | each lane within 1 ulp of C's `sinl` and `cosl` |
| `_sincos_d` of `(2²⁰, 3, 0, 1)`, `(1e300, 0, 0, 0)`, `(INFINITY, 0, 0, 0)` | `sin` and `cos` of each lane exactly as glibc gives them (the libm branch); NaN for the infinite lane |
| `_sincos_d` of `(NAN, 0, 0, 0)` | NaN in lane 0; the other lanes within 1 ulp of `sinl(0)` and `cosl(0)` |
| `_sincos_fast_d` of 100,000 angles in [-4π, 4π] | sine within 2e-6, cosine within 1e-5 of `sin` and `cos` |
| `Mat4d::rotation(axis, a)` against `Mat4f::rotation` for 100 angles | within 1e-6 (the `float` form's error) |

**Leaf** (`tests/std/source/math/simd_test.cove`)

| Case | Result |
| --- | --- |
| `simd::inverse4f(&m)` and `simd::portable::inverse4f(&m)` for 1,000 random matrices | within 1e-6 relative; identical on targets with no file of their own |
| `simd::inverse4d(&m)` and `simd::portable::inverse4d(&m)` | identical: every target passes on `portable`'s |
| `simd::rsqrtf(x)` for 100,000 positive `x` from 2⁻²⁰ to 2²⁰ | within 4 ulp of `1 / sqrt(x)` |
| `simd::rsqrtd(x)` for 100,000 positive `x` from 2⁻¹⁰⁰ to 2¹⁰⁰ | within 2 ulp of `1 / sqrt(x)` |
| `simd::portable::rsqrtf(x)`, `simd::portable::rsqrtd(x)` | `1 / sqrt(x)`, exactly |

`make test` runs both files in debug, release, under UBSan, with x86-64-v2, v3 and v4 flags, and under QEMU for AArch64, where the AArch64 file is the one compiled, and RISC-V 64, where the portable code is.

**Manual:** step 6's instruction counts, and step 9's ratios.

---

## Verification

1. **Size:** `git diff --numstat main -- lib/std` gives at most 4,400 added lines. `git diff -U0 main -- lib/std | grep '^+[^+]' | grep -v '^+\s*$' | grep -v '^+\s*//' | grep -v '^+\s*/\?\*' | wc -l` gives at most 1,550. `git diff --stat main -- src` is empty.
2. **Style and docs:** `python3 tools/style_check.py` finds nothing in `lib/`; `python3 tools/docs/gen_api.py --doc-format build/release/cove std::math std::math::simd std::math::simd::portable` finds every doc comment in its layout, the module's `Example:` builds (`api/examples`), and no public doc comment names `_sincos_f`, `_sincos_fast_f`, `_sincos_d`, `_sincos_fast_d`, `_sincos_libm`, `UNIT_TOLERANCE` or a `static` helper.
3. **Tests:** step 7's targeted runs, then `make test` through the guard, never directly and never beside another heavy run. It must run the new tests on every std configuration it has, including the AArch64 QEMU run, which compiles `simd.aarch64.cove`.
4. **Generated code:** step 6's counts within 10% of the addendum's, with no `float` spills and no libm call but `acosf`, `acos` and `_sincos_d`'s large-angle branch.
5. **Benchmarks:** step 9's run, its tables in `docs/performance/results.md`, each row below the parity target named in the implementation notes.
6. **Site:** `make docs` builds with `--strict`, `std/math.md` in `nav`; `make api-docs` leaves `docs/api/` as `gen_api.py --check` expects.

---

## Documentation Impact

- **`docs/std/math.md`** (new), shaped as `docs/std/bitset.md`: what std::math is and what `import std::math;` passes on (the twelve types); a section "What std::math is not", with decision 10's text: the linear algebra of 2- to 4-lane vectors, 2×2 to 4×4 matrices and quaternions, not a general linear algebra library (no N×N, no LU, QR, SVD or eigen decompositions, no solvers, no `long double`), and its 4×4 inverse by the block cofactor method, fast but less stable than LU with pivoting on nearly singular matrices; a whole-file example `// orbit.cove` that builds a perspective times a look-at camera, rotates a point by a quaternion, projects it and prints the window position, compiled by `make test`; the `float` and `double` forms and their naming (`Vec3f` and `Vec3d`, `Mat4f::perspective` and `Mat4d::perspective`, `Quatf` and `Quatd`), with when `double` is worth its cost; tables of the vector, matrix, camera and quaternion functions with Does and Cost columns; the conventions: column vectors, `m[c][r]`, right-handed, depth 0..1 with the `_gl` forms, reverse-Z by swapping `near` and `far`, Vulkan's y flip (`p[1].y = -p[1].y`), radians, unit axes and quaternions, and that a singular matrix or a zero vector gives non-finite results; the fast variants with the error table of `### The fast variants are opt-in`; the lane-wise trigonometry, its accuracy and speed for each element type and form, from the kernel table of `### Trigonometry`; that the constructors are called through the type, `Mat4f::perspective(…)` or `math::Mat4f::perspective(…)`; the `Mat3f` ↔ `float[3][3]` and `Mat3d` ↔ `double[3][3]` conversions for cglm's and glm's packed `mat3`; "How it works": the block inverse, the polynomial sines, the leaf `std::math::simd` and its target files.
- **`docs/std/README.md`:** after the `std::types` line ([docs/std/README.md:11](docs/std/README.md#L11)), add "- [`std::math`](math.md), linear algebra over the vector and matrix types in `float` and `double`: vector and matrix functions, camera matrices and the quaternions `Quatf` and `Quatd`, in place of cglm."
- **`mkdocs.yml`:** after `- std/types.md` ([mkdocs.yml:167](mkdocs.yml#L167)), add `- std/math.md`.
- **`docs/std/types.md`:** replace "functions such as `dot` belong to a later `std::math`" ([docs/std/types.md:94](docs/std/types.md#L94)) with a link to [std::math](math.md) for `dot`, `cross`, `inverse` and the rest.
- **`README.md`:** in the standard-library feature line ([README.md:99](README.md#L99)), add `std::math` after `std::types`.
- **`docs/tour.md`:** after the vector and matrix types bullets (around [docs/tour.md:665](docs/tour.md#L665)), add a bullet: "**Math:** `import std::math;` gives `v.dot(w)`, `v.normalize()`, `a.cross(b)`, `m.inverse()`, `Mat4f::perspective(…)`, `Mat4f::look_at(…)` and `math::Quatf` with `*`, `rotate` and `slerp`, each also for `double`." Add `std::math` to the list at [docs/tour.md:1047](docs/tour.md#L1047).
- **`docs/from-c.md`:** extend the cglm rows ([docs/from-c.md:283](docs/from-c.md#L283), [:286](docs/from-c.md#L286)) with `std::math`'s names, and add a row: "cglm's `glm_mat4_inv`, `glm_lookat`, `glm_perspective`, `glm_quat_mul`, `glm_quat_rotatev`, `glm_quat_slerp`" | "`m.inverse()`, `Mat4f::look_at`, `Mat4f::perspective` (depth 0..1) or `Mat4f::perspective_gl`, `a * b`, `q.rotate(v)`, `a.slerp(b, t)`, with `import std::math;`" | [The standard library](rationale/the-standard-library.md).
- **`docs/rationale/the-standard-library.md`:** add "`std::math`: linear algebra over the vector and matrix types, in `float` and `double`" to the module list (around line 27), and one Cost sentence: "`std::math` is inline vector code with no allocation; its `float` 4×4 inverse has an AArch64 form of its own, and `normalize_fast` uses the processor's reciprocal square root estimate on x86-64 and AArch64."
- **`docs/build/compiling.md`**, Instruction sets: add before `| any other target |` ([docs/build/compiling.md:26](docs/build/compiling.md#L26)): "| x86-64, any flags | SSE's `rsqrtss` for [`normalize_fast`](../std/math.md) |" and "| AArch64, any flags | Neon's `frsqrte` for `normalize_fast`, and the `float` 4×4 inverse in cglm's NEON order |".
- **`docs/performance.md`:** add "vector, matrix and quaternion math in `float` and `double`" to the intro's list of works; **`docs/performance/contenders.md`:** rows for cglm (libcglm-dev's version, "C header compiled with the run's flags; `float` only", SIMD "SSE2, AVX with the flags, NEON"), glm (libglm-dev's version, "headers compiled with the run's flags", in two rows: default configuration, and SIMD with `GLM_FORCE_INTRINSICS` and aligned types, its namespace renamed so both link into one program), DirectXMath (`oct2024`, "vendored headers, SSE or AVX by the flags; `float` only") and glam (0.34.3, "compiled with the run's flags"); **`docs/performance/limits.md`:** that a work of independent calls lets clang vectorize scalar code across calls, which favours glm's `lookAt` and `dvec3` functions; **`docs/performance/results.md`:** step 9's tables.
- **`bench/CLAUDE.md`:** add cglm (`libcglm-dev`), glm (`libglm-dev`), the vendored DirectXMath and the crate glam 0.34.3 to the dependencies `run.py --check` checks.
- **`ROADMAP.md`:** mark std::math done where the roadmap plans it: the cglm sentence ([ROADMAP.md:184](ROADMAP.md#L184)) and step 12's "then `std::math` over them" ([ROADMAP.md:264](ROADMAP.md#L264)), each with "(done, `plans/implemented/std-math.md`)". The noise sentence (line 182) stays.
- **`.agents/ssot/std-math.md`** (new): decisions 1 to 17 above with their dates; plan choices, "not the user's and open to change": methods with the traits `FloatVector`, `DoubleVector`, `FloatMatrix` and `DoubleMatrix`, `double` as per-type twins and why, the constructors as static functions of the matrix types' impls, matrices by address, `__builtin_shufflevector` for two-vector shuffles, each operation's algorithm and its measurement, the sine kernels, the fast variants and their errors, the leaf `std::math::simd`, the axis assert's tolerance, the quaternions' layout and names; known gaps: the 4×4 `float` product at AVX speed (plan `avx-matrix-product`), look-at and `Vec3d` `normalize` against glm's vectorized batch, the `Quatd` product without AVX, AArch64 timing not yet measured on hardware (decision 16: when Arm hardware or CI's `ubuntu-24.04-arm` runner is at hand). **`.agents/ssot/README.md`:** after the Type names line, "- [std::math](std-math.md): methods on the vector and matrix types through `FloatVector`, `DoubleVector`, `FloatMatrix` and `DoubleMatrix`, `Quatf` and `Quatd`, constructors as `Mat4f::perspective(…)`, right-handed with depth 0..1 and `_gl` forms; every function for `float` and `double`; precise defaults, fast variants opt-in; `std::math::simd` for the inverses and `rsqrt` by architecture". **`.agents/ssot/simd-in-std.md`:** add the leaf and its two target files. **`.agents/ssot/benchmarks.md`:** add the math contenders, glm's two configurations from one source by the namespace rename, and the `double` rows.
- `make api-docs` writes the API pages; no page is edited by hand.

---

## Potential Challenges

- **`std::math` and `std::libc::math` both bind `math`.** A program that imports both writes `import std::libc::math as cmath;`, as with `std::io` and `std::libc::io`; the guide page says so. Inside `std::math`, `std::libc::math`'s names come in by its import list, so they need no prefix.
- **An inline copy may not call a `static` function of its module.** The 2×2 helpers in the leaf and `_sincos_f` and `_sincos_d` are called by inline code of other modules' copies, so they are `_` names or exported, never `static`, as `words_for` stayed exported in `std::bitset`.
- **`float<3>` swizzles and shuffles.** `__builtin_shufflevector` on `float<3>` works on the 4-lane storage in C; index the fourth lane only where the code means the padding, and cast with `(Vec4f)v` where a full four-lane value is wanted (free, the same register; checked 2026-12-18). The same holds for `double<3>`.
- **`-ffp-contract`.** clang contracts `a * b - c * d` into FMAs at `-march=x86-64-v3`, which changes the last bits of results between flag sets; tests use tolerances, never exact equality, for anything but the cases the tables mark exact. `_sincos_d`'s reduction relies on `n * PIO2_1` being exact and on the subtraction after it; a contracted FMA keeps both exact, so its error bound holds in both flag sets, which the tests check in each.
- **`long double` references on QEMU.** AArch64 and RISC-V 64 have a 128-bit `long double` in software, so the `double` tests' 100,000 `sinl` calls run slowly under QEMU; if one takes over a few seconds, the count drops to 10,000 on those targets by a target check in the test, not in the library.
- **The static calls std::math needs.** Callers write `Mat4f::perspective(…)` with `Mat4f` imported from `std::types::matrix` or passed on by `std::math`, and `math::Mat4f::perspective(…)`; plan `static-calls-on-vector-types` must cover a typedef imported from another module and the module-qualified form. Step 1 checks the plain typedef form; the tests use all three spellings, and if one fails, stop and report rather than renaming the constructors.
- **`DoubleVector::normalize_fast` on x86-64** goes through a `float` estimate, so its range is `float`'s; the doc comment states it, and the test keeps its inputs inside.
- **DirectXMath on Linux** needs the `sal.h` stub and `-std=c++17` or later, which `compare.cpp` already uses; it was built and run with clang 20 on 2026-12-18.
- **cglm through pkg-config.** If `libcglm-dev`'s `cglm.pc` is missing, `run.py --check` stops with its message; cglm is header-only, so nothing links.
- **glam needs the network once** for `cargo fetch`; afterwards `run.py` builds offline as before.
- **Bench run time.** 36 works with up to six contenders each lengthen `make bench-compare` by a minute or two; each work's 1,024 inputs keep one pass short.

---

## Critical Files

- [lib/std/hash.cove:66](lib/std/hash.cove#L66): a trait implemented for each built-in type, documented once.
- [lib/std/map/group.cove](lib/std/map/group.cove), [lib/std/map/group.x86_64.cove](lib/std/map/group.x86_64.cove), `lib/std/map/group/portable.cove`: the leaf with target files.
- [lib/std/string.cove:855](lib/std/string.cove#L855): inherent methods on a built-in type.
- [lib/std/types/vector.cove](lib/std/types/vector.cove) and plan `matrix-type-names`'s `lib/std/types/matrix.cove`: the type names.
- [lib/std/libc/math.cove](lib/std/libc/math.cove): `acosf`, `acos`, `sin`, `cos`, and `sinl` and `cosl` for the tests.
- [docs/spec/7-11-vector-types.md](docs/spec/7-11-vector-types.md), [docs/spec/7-17-matrix-types.md](docs/spec/7-17-matrix-types.md), [docs/spec/3-impl-blocks-and-traits.md](docs/spec/3-impl-blocks-and-traits.md) (3.8), [docs/spec/8-generics.md](docs/spec/8-generics.md) (8.4).
- [docs/conventions.md](docs/conventions.md) and [docs/std/README.md](docs/std/README.md): the layouts and the rules for every module.
- [bench/compare/source/bitset_test.cove](bench/compare/source/bitset_test.cove), [bench/compare/source/c_ring.h](bench/compare/source/c_ring.h), [bench/compare/source/foreign.h](bench/compare/source/foreign.h), [bench/compare/run.py](bench/compare/run.py): the benchmark shape.
- [plans/implemented/std-bit-set.md](plans/implemented/std-bit-set.md): the precedent plan for a new std module with a leaf and bench rows.

---

## Non-Goals

- **General linear algebra** (decision 10): N×N matrices, LU, QR, SVD and eigen decompositions, linear solvers, and `long double` forms.
- **Non-square matrix functions** (`Mat3x4f` transposes and the like): the operators of spec 7.17 cover their uses; cglm's rarely used `mat2x3` family is not ported.
- **Scalar math.h wrappers**, **noise** (decision 5) and **lookup tables** for trigonometry.
- **A faster 4×4 product under AVX**: the language's lowering, plan `avx-matrix-product` (decision 14).
- **Euler angles, frustum planes, AABBs, rays**: cglm has them; they are outside decision 5's list and can follow.
- **The language change for `Mat4f::perspective(…)`**: plan `static-calls-on-vector-types`, which this plan waits for (decision 11).

---

## Addendum: Measurements

Probes of 2026-12-18 on this machine (x86-64, WSL2), clang 20.1 from `llvm-config-20`, C with the vector code Cove emits for each design, `static inline` functions inlined into a loop over 1,024 independent inputs, a compiler barrier per pass, best of 7 runs; ns per operation, `-O2` / `-O2 -march=x86-64-v3`. The machine was shared with other agents, so runs varied by up to 10%; rows from one binary are comparable, rows from different binaries less so. Libraries: cglm 0.9.6 (SIMD on: SSE2, AVX with v3), glm 1.0.1 default and with `GLM_FORCE_INTRINSICS GLM_FORCE_DEFAULT_ALIGNED_GENTYPES` ("glm SIMD"), DirectXMath `oct2024` (SSE intrinsics), glibc's libm. Scripts and outputs: `/tmp/claude-1000/s/905697008003/scratchpad/std-math/b1/`, `b2/` and `b3/`.

**`float`**

| Operation | std::math design | cglm | glm | glm SIMD | DirectXMath |
| --- | --- | --- | --- | --- | --- |
| 4×4 product (language) | 2.84–2.91 / 2.10–2.21 | 2.79 / 1.53–1.56 | 5.15 / 4.40 | 3.05 / 2.28 | 2.68 / 2.15 |
| 4×4 times vector, one matrix | 0.69 / 0.44 | — | — | — | 0.67 / 0.42 |
| 4×4 inverse, block | 6.77–7.49 / 5.25–6.85 | 6.72–8.10 / 5.36–6.70 | 15.09 / 14.98 | 6.24 / 6.10 | 9.35 / 6.85 |
| 4×4 inverse, NEON-order port | 7.01–7.47 / 5.84 | | | | |
| 4×4 inverse, scalar cofactors | 9.5–11.9 / 11–14 | | | | |
| affine inverse | 4.17 / 3.33 | — | 3.42 / 3.43 | 3.34 / 3.45 | — |
| rigid inverse | 1.36 / 1.05 | 1.71 / 1.58 | — | — | — |
| 3×3 inverse | 2.39 / 2.23 | 2.40 / 2.25 | | | |
| transpose | 0.98 / 0.87 | | 1.08 / 0.95 | 0.80 / 0.81 | 0.78 / 0.94 |
| cross | 0.44 / 0.38 | 0.77 / 0.58 | 0.70 / 0.51 | 0.89 / 0.73 | 0.51 / 0.43 |
| quaternion product | 0.96 / 0.74 | 1.00–1.04 / 0.71–0.75 | 2.04 / 1.65 | 5.94 / 4.83 | 1.01 / 0.83 |
| quaternion rotate | 1.47 / 0.96 | 6.96 / 5.57 | 2.21 / 1.89 | 2.67 / 2.06 | 2.57 / 2.10 |
| quaternion to 4×4 | 2.07 / 1.32 | | 2.33 / 2.11 | 2.29 / 2.06 | 2.04 / 1.56 |
| slerp | 11.99 / 12.03 | 11.5–12.1 / 11.3–11.9 | 13.91 / 13.17 | 15.18 / 14.27 | 28.40 / 14.78 |
| slerp, Eberly | 6.61 / 5.12 | | | | |
| nlerp | 2.01 / 1.68 | 2.63 / 2.29 | | | |
| normalize | 1.64 / 1.61 | 2.13 / 1.80 | 1.72 / 1.72 | 1.73 / 1.73 | 1.93 / 1.80 |
| normalize, rsqrt and Newton–Raphson | 1.03–1.05 / 0.90 | | | | |
| rotation from axis and angle (libm) | 6.90 / 6.02 | | 22.72 / 17.17 | 12.78 / 11.27 | 9.22 / 7.33 |
| look_at | 10.6–12.3 / 10.5–10.9 | | 5.50 / 3.90 | 13.33 / 12.36 | 12.59 / 14.79 |
| perspective (libm `tanf`) | 5.19 / 5.23 | | 5.13 / 4.80 | 5.00 / 4.82 | 5.51 / 3.69 |
| libm `sinf` plus `cosf` | 4.92 / 4.81 | | | | |

**`double`** (glm default configuration; cglm and DirectXMath have no `double` forms)

| Operation | std::math design | glm | Other forms |
| --- | --- | --- | --- |
| 4×4 inverse, block | 10.49 / 8.86 | 16.11 / 15.60 | scalar cofactors 9.59 / 11.32 |
| 4×4 product (language's lowering) | 4.46 / 2.35 | 6.98 / 3.87 | |
| quaternion product, `xor` sign | 1.44–1.54 / 0.87–0.89 | 1.32 / 0.94 | scalar lanes 1.82 / 1.43 |
| quaternion rotate | | 1.47 / 1.21 | |
| normalize, `v / sqrt` | 4.47–4.48 / 3.00–3.26 | 1.47 / 1.24 | `v * (1 / sqrt)` 3.30 / 3.31 |
| normalize, `float` estimate and three steps | 2.78 / 2.59 | | |
| slerp | | 22.27 / 21.50 | |
| rotation from axis and angle | | 26.34 / 22.55 | |
| sine and cosine, fdlibm polynomial | 5.72 / 3.84 | | glibc `sincos` 7.91 / 7.82; `sin` plus `cos` 12.86 / 12.63 |
| sine and cosine, DirectXMath's degree-7 and degree-6 in `double` | 2.75–2.83 / 1.36 | | |
| glibc `tan`, `acos` | | | 7.06 / 7.17; 3.94 / 3.77 |

glm in two configurations in one program (probe `b4/`): `a.cpp` with the default configuration and `b.cpp` with `GLM_FORCE_INTRINSICS`, `GLM_FORCE_DEFAULT_ALIGNED_GENTYPES` and `#define glm glm_simd`, each in its own static archive, linked into one C program: no weak symbol in common, equal results for a 4×4 inverse and a quaternion product, the SIMD object's inverse inlined at 116 instructions against the default object's call of the out-of-line `glm::inverse`.

Calls not inlined (SysV): 4×4 `float` product by value 4.17 / 6.89, by pointer 3.25 / 5.56; transpose by value 2.57, by pointer 1.87 (`-O2`); quaternion product by value 1.39 / 1.17, by pointer 1.40 / 1.22.

Instruction counts of a function holding the one operation (loads and stores included), x86-64 `-O2` / `-O2 -march=x86-64-v3` / AArch64 `-O2`; lane moves (`mov v.s[i]`, `ins`, `insertps`) in brackets where present:

| Function | x86-64 | x86-64-v3 | AArch64 |
| --- | --- | --- | --- |
| 4×4 inverse, block (shufflevector) | 116 | 75 | 102 (21 lane moves) |
| 4×4 inverse, NEON order (shufflevector) | 108 | 69 | 70 |
| cglm's own inverse (SSE / NEON) | 103 | — | 71 |
| 4×4 inverse, `double`, block / scalar cofactors | 214 / 227 | 90 / 196 | 128 / 144 |
| transpose, shufflevector / brace lists | 22 / 28 | 18 / 22 | 13 / 16 |
| quaternion product | 24 | 15 | 22 (5) |
| quaternion rotate | 27 | 17 | 28 (3) |
| quaternion to 4×4, vector / scalar | 49 / 66 | 35 / 46 | 58 (8) / 48 (12) |
| cross, one pair / two pairs | 8 / 11 | 6 / 7 | 13 / 14 |
| normalize | 11 | 9 | 9 |

Accuracy: slerp 3.1e-7 (`-O2`) and 1.7e-7 (v3) maximum absolute error against `double` over 1,024 pairs and 17 values of t; Eberly n = 8 3.7e-5 (μ = 1.90110745351730037) and 2.8e-5 (μ = 1.85298109240830), its coefficient alone 1.9e-5 with the latter, 3.5e-4 without the correction (μ = 1). `float` normalize: 1.46 ulp exact against 2.35 ulp fast over random vectors in [-0.5, 0.5]; 2.49 against 4.00 (x86-64, one step) and 3.25 (AArch64 under QEMU, two steps) over 2,000,000 vectors spanning 2⁻²⁰ to 2²⁰. `double` normalize against a `long double` reference over 1,024 vectors in [-0.5, 0.5]: `v / sqrt` 1.64 and 1.86 ulp (two samples), `v * (1 / sqrt)` 2.01, the `float` estimate with three steps 2.34 (`-O2`) and 2.14 (v3). fdlibm `_sincos_d` design against `sinl` and `cosl`, 2,000,000 angles per range: 0.749 ulp in [-π/4, π/4], 0.772 in [-2π, 2π], 0.792 in [-10⁵, 10⁵], 0.802 in [-10⁶, 10⁶]; glibc's `sin` and `cos` 0.515 in each. DirectXMath's degree-7 sine and degree-6 cosine evaluated in `double` over 2,000,000 angles in [-2π, 2π]: 1.51e-6 and 9.20e-6 absolute (probe `b3/dt7.c`). `double` block inverse against scalar cofactors 2.2e-16, `inverse * m` against the identity 6.7e-16. Quaternion rotate against the matrix path: 1.8e-7. `float` 4×4 inverses against cglm: 7.5e-9 to 6e-8.

---

## Notes

[^budget]: The `float` estimate counts the Public API's functions at their bodies' sizes in the probes: about 140 code lines for the three `FloatVector` impls (15 functions, one to three lines each, plus braces), 45 for the three `FloatMatrix` impls and their helpers in `math.cove`, 75 for the methods of `impl Mat3f` and `impl Mat4f`, 120 for their static constructors and `impl Mat2f`, 110 for `Quatf`, 25 for `_sincos_f` and 15 for `_sincos_fast_f` with their constants, 60 for the six trigonometric functions in three impls (a `Vec2f` spreads into a `Vec4f` and back), 25 for the traits and 60 for imports, the struct and the remaining braces: about 670. The `double` set repeats all but the imports, with `_sincos_d` at about 45 lines (the reduction, the two kernels, the selects) and `_sincos_libm` at 10: about 625. The leaf: 45 in `portable.cove` for `float` and 40 for `inverse4d` and its helpers, 25 in the x86-64 file, 60 in the AArch64 file, 2 in `simd.cove`, and the `rsqrt` pairs: about 180. About 120 documented functions at 12 to 16 comment lines each, three module doc comments of about 25 lines and the two target files' short ones, and blank lines between steps give the rest. The 75-line margin over the estimate covers `to_quat`'s four branches, `slerp`'s edge cases and `_sincos_d`, the bodies least certain in size.

[^traits]: Inherent impls per shape were the alternative: the same code lines, but each of the 15 vector functions documented six times and each matrix function six times, about 1,000 more comment lines than the four traits, all saying the same thing. The traits cost nothing at run time: a call through a trait impl on a concrete type is a direct call of that impl's function (spec 3.4 step 4), and the functions are `inline`. Checked with the matrix-types compiler on 2026-12-18: a trait over `float<3>` with `inline` impl functions, `v.min(w)` and `v.sqrt()` through `__builtin_elementwise_min` and `__builtin_elementwise_sqrt`, a generic `total_length<T: Vector>`, and inherent methods on `float<4,4>` all compile and run.

[^double]: The probe of 2026-12-18, `T dot3<T>(T<3> a, T<3> b)` with the matrix-types compiler, gave "a vector's lanes are an integer type other than 'bool', 'float' or 'double', not 'T' (spec 7.11)" for each `T<3>`. glam writes its `f32` and `f64` types from one template by a code generator at build time, and glm by C++ templates; Cove has neither for lane types. The twins are text copies, so a fix to one is a fix to make in the other; the tests run every case on both element types, which catches a twin left behind.

[^abi]: SysV passes a 64-byte struct by value in memory, copied onto the stack, and returns it through a hidden pointer; a struct holding one `__m128` travels in `xmm0`, and one holding a 32-byte vector in `ymm0` only when AVX is on, else in memory. AAPCS64 passes a struct of up to four vectors of one type in vector registers (a homogeneous aggregate), so on AArch64 a `Mat4f` by value would travel in `v0` to `v3`; a method's `self` pointer costs a load there, which the inlining removes. With every function inline, the difference shows only in calls clang chooses not to inline.

[^inline]: All probe numbers are of `static inline` C functions inlined into the measuring loop, which is what Cove's `inline` gives a caller in another module (spec 7.5: a copy in the header). The 4×4 inverses (about 70 to 214 instructions) are the largest; clang inlined them in the probes. A forced `[[inline]]` is for a call site and is the caller's choice.

[^shuffles]: The brace-list form `(Vec4f){ a[0], b[0], a[1], b[1] }` is what a swizzle lowers to, and clang usually finds the same instruction, but with several in a row its shuffle combiner merged and re-split them into longer sequences: the cglm SSE inverse ported as brace lists took 127 instructions and 9.5 ns against cglm's 103 and 7.7 ns. `__builtin_shufflevector` names the two-source shuffle exactly. Cove accepted it in a `.cove` file on 2026-12-18, on `float<4>` and `float<3>` operands, and so did a vector cast `(float<4>)((int32_t<4>)w ^ m)`.

[^avx-product]: cglm's `glm_mat4_mul_avx` loads two columns of each matrix into one 256-bit register, broadcasts with `vpermilps` and accumulates two result columns at once. A portable `float<8>` formulation of the same idea, written as brace lists, ran at 2.34 ns, no better than the current lowering's 2.18, so the fix needs a lowering that emits the AVX shape when the flags enable AVX; that is plan `avx-matrix-product`'s work (decision 14), not this plan's. The `double` product, whose columns fill a 256-bit register by themselves, already leads glm's (2.35 against 3.87 ns with v3).

[^look-at]: glm's scalar `lookAt` on packed 12-byte `vec3`s is vectorized by clang across the 1,024 independent calls of the loop, eight cameras per AVX iteration; DirectXMath's and glm SIMD's 4-wide code, like ours, cannot be, and they take 12 to 15 ns. A program builds one or a few view matrices per frame, so the per-call cost is what matters there; the benchmark row still reports the ratio as measured. Two square roots and two divisions dominate one call; look-at has no trigonometry to cut.

[^trig]: Measured by the coordinator on 2026-12-18 with `/tmp/claude-1000/s/905697008003/scratchpad/lut/lut.c` (4,096 angles in [0, 2π), clang 20): libm `sinf` 2.4–2.6 ns (3e-8); DirectXMath's degree-11 minimax after the magic-number reduction 0.74 / 0.20 ns (1.9e-7); degree 7 0.53 / 0.16 ns (1.6e-6; my probe of the same polynomials in `double` found sine 1.5e-6 and the degree-6 cosine 9.2e-6, which the doc comments state); a 4,096-entry table, nearest 0.39 / 0.32 ns (1.5e-3), interpolated 0.72 / 0.41 ns (4.8e-7). My probe found glibc's `sincosf` no faster than `sinf` plus `cosf` (7.12 against 6.90 ns for a whole rotation), and `sincosf` is not C23, so the polynomial replaces both. `acosf` stays libm's: slerp needs one, and its cost is shared with the two sines the polynomial now makes cheap.

[^trig-d]: Probe `b3/dt.c`: the kernels' coefficients are fdlibm's (`k_sin.c`, `k_cos.c`), the reduction constants its `e_rem_pio2.c`'s, and the cosine keeps fdlibm's `1 - hz` correction for arguments near π/4. The 2²⁰ bound keeps `n` below 2²⁰, so `n · PIO2_1` and `n · PIO2_3` are exact, each part having 33 bits; past it fdlibm switches to Payne–Hanek reduction, which glibc's `sin` already does, so the branch hands those lanes to it. The probe measured the scalar form, one angle per call; `_sincos_d` takes two lanes so that `slerp` gets both sines from one call, and step 6 records its counts. glibc's `sincos` would serve as a faster default than `sin` plus `cos`, but it is a GNU extension that `std::libc::math` does not pass on.

[^fast]: `normalize_fast` cannot be portable Cove: no clang builtin gives the estimate instruction, so it lives in the leaf's target files. Its results differ by architecture (x86-64's `rsqrtss` is a 12-bit estimate refined once, AArch64's `frsqrte` an 8-bit one refined twice; for `double`, refined three times on both), which a program that needs the same bits on every target must avoid; the default `normalize` is the same on every target. Eberly's estimate is portable vector code with no table and no branch beyond the short-path sign. The DirectXMath slerp at 28 ns (`-O2`) is its scalar `XMScalarSinCos` path chosen per call; with v3 it took 14.8 ns.

[^leaf]: A target file for x86-64 holding a copy of the portable inverse was the alternative to re-exporting it; the export line keeps one copy. Writing the AArch64 inverse with NEON intrinsics was the other alternative; the `__builtin_shufflevector` port reached cglm's NEON instruction count (70 against 71) with no intrinsic, so it stays in Cove's own vector code, and lives in the AArch64 file only because it is a few percent slower on x86-64. Timing on Arm hardware may still change the choice; the counts make the NEON order the better bet. For `double`, scalar cofactors beat the block method by 9% at `-O2` on x86-64 (9.59 against 10.49 ns) and lose by 22% with v3 (11.32 against 8.86), with more instructions on every target; one algorithm for every target is the simpler choice, and step 9's row shows the `-O2` cost against glm and glam.

[^asserts]: 2e-4 on `axis·axis - 1` is glam's `is_normalized` bound (`glam_assert!` in `from_axis_angle`), the same for its `f32` and `f64` types. An assert on quaternion inputs of `rotate`, `slerp` and the rest was left out: those are often called in hot loops on values that drift slightly from unit length by design, which a tolerance would have to allow anyway.

[^quat-names]: glam's `Quat::from_axis_angle` and `IDENTITY`, cglm's `glm_quatv` and `glm_quat_identity`, and DirectXMath's `XMQuaternionRotationNormal` and `XMQuaternionIdentity` all name the identity. Storing (w, x, y, z), glm's old default, was not chosen: every GPU-facing library and shader convention above uses (x, y, z, w).

[^contenders]: cglm and glm come from Ubuntu 24.04's packages, as Abseil and {fmt} do; cglm is a C header library, so its loops are Cove calling it through `import c`, compiled with the run's flags, as `c_ring.h` is. glm's SIMD configuration is a second compile of the same loops with its namespace renamed by `-Dglm=glm_simd`, probed on 2026-12-18 ([Addendum: Measurements](#addendum-measurements)); a separate benchmark binary was the alternative, but the harness runs every contender from one Cove test binary, and the rename gives the same isolation with one more compile line. DirectXMath has no Linux package, so its five headers are vendored as `third_party/rapidhash.h` is, with a 10-line `sal.h` stub; it built and ran with clang 20 on 2026-12-18. glam 0.34.3 is the newest release (2026-11-08); its rust-version 1.85 fits the pinned toolchain 1.89, and its `DMat4`, `DQuat` and `DVec3` are the `f64` contenders. Zig's `std.math` is scalar, with no matrix or quaternion type; zmath, a third-party Zig library, is not a standard library and would need fetching.

## Implementation Notes

Recorded by the implementing worker, 2026-12-18.

### Deviations

- **A compiler fix, against the budget of 0 lines in `src/`.** A vector brace list with an operation as a spread item, such as `(Vec4f){ q * 2, 1 }`, crashed cove: the printer took any non-empty temporary list as holding levels 0 and 1. std::math needs the form, so the branch fixes it first (commit "Fix the crash on an operation as a vector spread item", 13 lines added and 5 removed in `src/backend/c_printer.cpp`, with a `tests/run/vector_types` case). Put to the user (answered below): whether the fix may stay on this branch, chose to keep it because every rewrite around it would have cost std::math code lines and the crash hits any user writing the same form.
- **`_sincos_f`'s reduction in two parts.** The plan's one-part port of `XMScalarSinCos` gave up to 4.8e-7 in [-4π, 4π] (the plan's 1.9e-7 was measured on [0, 2π)), so the `float` kernel test at 2.5e-7 failed at 9.82 rad. 2π and π now each come as the constant and its rounding excess (`TWO_PI_EXCESS_F`, `PI_EXCESS_F`): 2.0e-7 in [-4π, 4π], 3.5e-6 in [-100, 100], for three more vector operations. Put to the user (answered below): two parts at a small cost, or DirectXMath's one part and its 4.8e-7 — chose two parts because decision 10 makes the plain names the accurate ones; `Vec4 sincos` at `x86-64-v3` is where the cost shows (below).
- **`rsqrtd`'s last step** is written `y + y (0.5 - 0.5 x y²)` on x86-64 and AArch64, where the plan wrote three plain steps. On x86-64 it gave 1.23 ulp at most against 2.08; on AArch64 a third `frsqrts` step gave 1.94 ulp and `Vec3d::normalize_fast` 3.28 ulp, over the plan's 3-ulp test bound, and the written step gives 0.99 and 2.30.
- **Doc-comment figures are the ones measured here**, not the plan's: `float` sine and cosine 2.0e-7 in [-4π, 4π] (plan 1.9e-7); `Vec3d::normalize_fast` 2.6 ulp on x86-64 and AArch64 (decision 15 says 2.3: 2.51 measured at `-O2`, 2.33 at v3); `Vec3f::normalize_fast` 4.1 ulp on x86-64 and 3.1 on AArch64; `Quatf::slerp` 2.7e-7; `slerp_fast` 2.9e-5; `Quatd::slerp` 3.6e-16 against a `long double` slerp.
- **`cross`, `rotate`, `to_mat4` and `to_mat3`** were reworked after step 6's counts: `cross` keeps lane 3 undefined through `__builtin_shufflevector(…, -1)` (11 / 9 / 13 instructions, x86-64 `-O2` / v3 / AArch64, against 13 / 10 / 16 with swizzles), `rotate` takes `u` as `(Vec3f)self.v` (24 / 17 / 23 against 30 / 20), and `to_mat4` builds 4-lane columns from swizzle products (48 / 35 against 79 / 44); `to_mat3` takes `to_mat4`'s columns.
- **Test tolerances.** The cheap inverses in `double` compare at 1e-13, not 1e-15: at `x86-64-v3` the translation's elements near 8 came 1.8e-15 apart. The kernels' long angle tests run `LONG_ANGLE_CASES`, the full count on x86-64 and 10,000 elsewhere, since QEMU makes 100,000 `sinl` calls slow.
- **Benchmarks.** DirectXMath's loops are in `cxx/math_dxm.cpp`, not `cxx/compare.cpp`, so that they and glm's compile with `NDEBUG`, as Cove's release build has no asserts: DirectXMath's aligned loads and glm's `operator[]` assert otherwise. glam 0.34.3 has no `Mat4::look_at_rh` or `perspective_rh`; its loops call `glam::camera::rh::view::look_at_mat4` and `glam::camera::rh::proj::directx::perspective` (`dcamera` for `f64`). The fast forms are rows of their own (`Quat slerp_fast`, `Vec3 normalize_fast`, `Vec4 sincos_fast` and their `d` rows), against the contenders' accurate functions. The same-answer test takes a quaternion and its negation as the same rotation, since cglm's `glm_quat_slerp` returns either. `harness::run` clears `math_out` and `math_out_d` too.
- **cglm 0.9.6 and glm 1.0.1, not Ubuntu's packages.** `libcglm-dev` and `libglm-dev` are not installed on this machine and the worker has no root, so the checks and the run used the probes' copies, through a `cglm.pc` on `PKG_CONFIG_PATH` and `CPLUS_INCLUDE_PATH`; Ubuntu 24.04 ships cglm 0.9.2 and glm 0.9.9.8. `describe_setup` prints the versions found. User decision of 2026-12-19: pin these releases as `make simdutf` pins simdutf; `make bench-deps` (orchestrator, after the run) fetches cglm v0.9.6 at 144d1e7c and glm 1.0.1 at 0af55cce into `build/bench-deps`, `BENCH_ENV` puts them first on `PKG_CONFIG_PATH` and `CPLUS_INCLUDE_PATH`, and `run.py --check` names `make bench-deps` where it named the packages. glm 0.9.9.8's quaternion layout is (w, x, y, z); the loops build quaternions through their members, so they read the same in both.
- **glm SIMD's quaternion product is scalar.** Step 8 asks to confirm that the SIMD object uses glm's SSE functions: its 4×4 inverse does (inlined, 25 shuffles, where the default object calls `glm::detail::compute_inverse`), but glm 1.0.1 comments out its SSE `compute_quat_mul`, so both configurations compute the quaternion product in scalar code. That is glm's, not the configuration's, so the run went on.

### Generated code (step 6)

Instructions per function, x86-64 `-O2` / `-O2 -march=x86-64-v3` / AArch64 `-O2`, clang 20, each function alone; lane moves and stack references where there are any:

| Function | `float` | `double` |
| --- | --- | --- |
| 4×4 `inverse` | 114 / 74 / 72 (2 lane moves) | 206 (21 stack) / 83 / 130 (12 lane moves, 4 stack) |
| 3×3 `inverse` | 50 / 35 / 46 (8 lane moves) | 66 / 41 / 50 (4 lane moves) |
| `transpose` | 21 / 17 / 15 (2 lane moves) | 29 / 26 / 18 |
| `cross` | 11 / 9 / 13 | 17 / 10 / 13 |
| quaternion `*` | 24 / 16 / 23 (3 lane moves) | 38 / 17 / 23 (2 lane moves) |
| `rotate` | 24 / 17 / 23 | 42 / 18 / 26 |
| `to_mat4` | 48 / 35 / 61 (8 lane moves) | 80 / 36 / 59 (2 lane moves) |
| `normalize` | 13 / 11 / 11 | 17 / 12 / 11 |
| `normalize_fast` | 19 / 15 / 16 | 40 / 26 / 21 |
| `_sincos_f`, `_sincos_d` | 56 / 50 / 83 | 234 (11 stack) / 106 (2) / 234 (7), calling only `_sincos_libm` |
| `_sincos_fast_f`, `_sincos_fast_d` | 48 / 42 / 69 | 91 / 38 / 109 |
| `Mat4f::perspective`, `Mat4d::perspective` | 78 / 69 / 105 (7 lane moves) | 151 (15 stack) / 131 (9) / 198 (11), calling `_sincos_libm` |
| `slerp` | 119 (4 stack) / 98 (6) / 127 (9 stack, 3 lane moves), calling only `acosf` | 294 (15) / 148 (6) / 284 (13), calling `acos` and `_sincos_libm` |

No function calls a libm function but `acosf`, `acos` and `_sincos_libm` (the large-angle branch). The `float` stack references are `slerp`'s, around its `acosf` call. Against the addendum, two counts are more than 10% above, and neither was changed:

- `cross` takes 11 / 9 against the addendum's 8 / 6 for one shuffle pair. The function here loads two vectors, stores one and returns, four instructions the addendum's count leaves out; its body is the same three `shufps` (`vshufps`), two multiplies and a subtraction (a multiply and an `vfmsub231ps` with v3). AArch64's 13 is the addendum's.
- AArch64's `transpose` takes 15 against 13: LLVM lowers the second stage's `(0, 1, 4, 5)` shuffles to `mov v.d[1], v.d[0]`, an insert, which overwrites its operand, so two register copies come with it, where `zip1` on 64-bit lanes would need none. Writing those two shuffles on `Vec2d` reinterpretations would force `zip1`, but moves x86-64's shuffles into the `double` domain. Put to the user (answered below): keep the portable shuffles and the two copies, or reinterpret — chose to keep them, since AArch64 timing waits for hardware (decision 16) and two register copies do not justify a change that touches x86-64.

### Rows below parity (step 9)

The run of 2026-12-18 (math rows only, all four variants of both flag sets, 22:39 to 22:59, load average at most 1.63, the machine otherwise quiet) put std below a ratio of 1 in the rows below, each contender named with its `-O2` ratio; `docs/performance/results.md` holds the full tables. The `Mat4 product` row at `x86-64-v3`, plan `avx-matrix-product`'s (decision 14), came out at 1.18 and above against every contender.

| Work | default | x86-64-v3 |
| --- | --- | --- |
| Mat4 product 1,024 pairs | cglm 0.984, glam 0.976 | – |
| Mat4 transform 1,024 points | cglm 0.987, glam 0.971 | – |
| Mat4 inverse 1,024 | – | – |
| Mat4 inverse affine 1,024 | glam 0.945 | glam 0.99 |
| Mat4 inverse rigid 1,024 | cglm 0.878 | – |
| Mat4 transpose 1,024 | cglm 0.989 | cglm 0.99 |
| Mat4 determinant 1,024 | cglm 0.878, glm 0.68, glm SIMD 0.906, DirectXMath 0.796, glam 0.94 | cglm 0.893, glm 0.753, DirectXMath 0.773 |
| Mat3 inverse 1,024 | cglm 0.858, glm 0.858, glm SIMD 0.858, glam 0.948 | cglm 0.763, glm 0.77, glm SIMD 0.775, glam 0.918 |
| Quat product 1,024 pairs | – | cglm 0.999 |
| Quat rotate 1,024 points | glm 0.995 | – |
| Quat to Mat4 1,024 | DirectXMath 0.914 | – |
| Quat slerp 1,024 pairs | cglm 0.803, glm 0.956, glm SIMD 0.899, glam 0.907 | cglm 0.903, glm SIMD 0.998, glam 0.86 |
| Quat slerp_fast 1,024 pairs | – | – |
| Vec3 normalize 1,024 | glam 0.97 | glm 0.5, glm SIMD 0.5 |
| Vec3 normalize_fast 1,024 | – | glm 0.903, glm SIMD 0.894 |
| Vec3 cross 1,024 pairs | – | glam 0.962 |
| Rotation from axis and angle 1,024 | cglm 0.921, DirectXMath 0.879, glam 0.777 | DirectXMath 0.894 |
| Look-at 1,024 cameras | cglm 0.564 | cglm 0.471 |
| Perspective 1,024 projections | DirectXMath 0.772, glam 0.59 | DirectXMath 0.759, glam 0.777 |
| Vec4 sincos 1,024 | – | DirectXMath 0.762 |
| Vec4 sincos_fast 1,024 | – | DirectXMath 0.833 |
| Mat4d product 1,024 pairs | – | – |
| Mat4d transform 1,024 points | glam 0.967 | glam 0.847 |
| Mat4d inverse 1,024 | – | – |
| Mat4d inverse affine 1,024 | – | – |
| Mat4d transpose 1,024 | – | – |
| Mat4d determinant 1,024 | glm 0.602, glm SIMD 0.607, glam 0.964 | glm 0.527, glm SIMD 0.528, glam 0.895 |
| Mat3d inverse 1,024 | glm 0.805, glm SIMD 0.806 | glm 0.665, glm SIMD 0.667 |
| Quatd product 1,024 pairs | glm 0.84, glm SIMD 0.834, glam 0.818 | glm 0.842, glm SIMD 0.842 |
| Quatd rotate 1,024 points | glam 0.89 | glm 0.941, glm SIMD 0.943 |
| Quatd to Mat4d 1,024 | glm 0.927, glm SIMD 0.928, glam 0.772 | – |
| Quatd slerp 1,024 pairs | glm 0.85, glm SIMD 0.84, glam 0.882 | – |
| Quatd slerp_fast 1,024 pairs | – | – |
| Vec3d normalize 1,024 | glm 0.736, glm SIMD 0.731, glam 0.738 | glm 0.386, glm SIMD 0.384 |
| Vec3d normalize_fast 1,024 | glm 0.988, glm SIMD 0.934, glam 0.925 | glm 0.489, glm SIMD 0.495 |
| Vec3d cross 1,024 pairs | glm 0.788, glm SIMD 0.809, glam 0.787 | – |
| Rotation in double from axis and angle 1,024 | glam 0.926 | – |
| Look-at in double 1,024 cameras | glam 0.518 | glm 0.93, glm SIMD 0.934, glam 0.475 |
| Perspective in double 1,024 projections | glm 0.895, glm SIMD 0.869, glam 0.864 | – |
| Vec4d sincos 1,024 | – | – |
| Vec4d sincos_fast 1,024 | – | – |

Three causes account for most of them:

- **Vectorization across calls.** In a loop of 1,024 independent calls clang vectorizes a contender's scalar code across iterations, which one call in real code does not get. Read from the `x86-64-v3` binary: cglm's look-at (495 instructions, 96 on `ymm` registers) and Mat3 inverse, glm's determinant (49 `ymm`), glm SIMD's `Mat3d` inverse (73), glam's `Quatd` product (87) and `Vec3d` cross (26). Step 9's two reads: glm's `Vec3d normalize` loop is vectorized across calls (25 `ymm` instructions), which explains its 0.38; glm's `float` look-at is not (scalar code, ratio about 1 in both flag sets), so the look-at rows below 1 are cglm's and glam's. The default-flag binary was not read; the same works trail there by less (for example Mat3 inverse 0.86, `Quatd` product 0.82, `Vec3d` cross 0.79), as 128-bit registers would give.
- **One angle of trig.** glam's rotation and perspective call libm's `sincosf`, `sinf` and `cosf`, and DirectXMath's its scalar `XMScalarSinCos`, which beat std's four-lane polynomial run for one lane (rotation 0.78 against glam, perspective 0.59). cglm's `slerp` calls `acosf`, two `sinf` and `sqrtf`, faster than std's `acosf` and four-lane kernel (0.80).
- **The two-part reduction.** At `x86-64-v3` DirectXMath's `XMVectorSinCos` (0.76) rounds with `roundps` and reads its constants from memory, where std's kernel broadcasts them and pays the two-part reduction's extra multiply-adds (Deviations above).

The rest: Quat to Mat4 against DirectXMath (0.91) and Mat4 inverse rigid against cglm (0.88) at the default flags, and rows between 0.97 and 1 that stay within the run's noise of a few percent. None was fixed by code outside the plan's design, as `## Architecture Decisions` (Benchmarks) asks; `.agents/ssot/std-math.md` records them as a known gap.

### Audit, round 1

The first `make test` failed one check, `test_vscode.sh`'s doc-comment check: 25 constants of `lib/std/math.cove` (`EBERLY_U_F`, `EBERLY_V_F`, the `double` constants and fdlibm's) had no doc comment. Each now has one, a comment on its line or directly above. The round's fixes, each with the rule it restores:

- **`Vec3d`'s `sin`, `cos` and `sincos` read the fourth lane.** Rule: nothing in Cove reads a `Vec3`'s fourth lane (spec 7.11), which `cross` leaves undefined. Its one reader was `_sincos_d`'s test for the C library path, which looks at all four lanes, so an infinite or poison fourth lane sent the call to libm. The three accurate functions now spread a 0 into it, `(Vec4d){ *self, 0 }`, as `Vec2d`'s do; the fast forms and `Vec3f`'s keep the free cast, as their kernels have no branch. A test finds an angle whose sine the polynomial and glibc round apart and checks that a `Vec3d` of it with an infinite fourth lane gives the polynomial's result; it failed before the fix in debug and release builds. A first form of the test mocked `_sincos_libm`, but `make test` requires std's `-UNDEBUG` release runs to skip nothing, and mocks skip under `--release`, so no std test mocks.
- **Doc claims the code did not keep.** The accurate functions do not give the same bits on every target: clang fuses multiply-adds where FMA exists, as the plan's Potential Challenges says, so `FloatVector`, `DoubleVector` and the two `sin` docs now promise the stated error and say the last bits may differ. `rsqrtf` and `rsqrtd` on x86-64 and AArch64 give NaN for 0 (0 times the estimate's infinity), not infinity; their docs say so, and a test checks it on each target and infinity from `portable`. `normalize_fast` on other targets multiplies by `1 / sqrt`, a rounding or two from `normalize`, not equal to it as the plan's Expected Behaviour said: the docs and the guide say what it does, and the test keeps its 3-ulp bound. The guide's libm path now says that one large or infinite lane sends every lane of the call to libm.
- **The general 4×4 determinant was untested.** The only case had a zero block, which zeroes the trace term written apart from the inverse's. A matrix with every block filled, of small integers so every step is exact and unlike its transpose so a swapped index shows (round 2 found the first one symmetric), now checks `float` and `double` against the cofactor value, 261.
- **The guide's note on `import std::libc::math as cmath;`**, which `## Documentation Impact` asks for, was missing; it follows the pointer to `std::libc::math`.
- **User answers, 2026-12-19.** The fix of the C printer stays on this branch. The two-part reduction is chosen over the one-part one. Plan `std-math-slow-rows`, later in this chain, then replaces both with a two-part reduction by π/2, with the user's approval. AArch64's `transpose` keeps the portable shuffles until Arm hardware can time it. cglm and glm are pinned with `make bench-deps`. The rows below parity for real get plan `std-math-slow-rows`. `.agents/ssot/std-math.md` records these as decisions 18 to 22.
