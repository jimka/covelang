# std::math

Linear algebra over the vector and matrix types in `float` and `double`: methods through `Vector<T>` and `Matrix<T>`,
implemented once for both element types by family impls, constructors as static functions of the matrix types, and the
quaternions `Quat<T>`, `Quatf` and `Quatd` (plans `std-math` and `math-one-body`).

## Decisions

User decisions of 2026-12-17, from the matrix plan (`matrix-types.md`):

1. `*` is the linear product, `float<C,R>` is GLSL's notation, and `m[c][r]` indexes column then row. A scalar operand
   scales every element.
2. Identity and similar constructors are `std::math` functions, not language rules.
3. Quaternions are a `std::math` struct over a four-lane vector, `struct Quat<T: ops::Float> { T<4> v; }` with
   `Quatf` and `Quatd` its typedefs since plan `math-one-body` (2026-12-22, the wording accepted by the user), whose
   `*` comes from `std::ops::Mul`, not a built-in type.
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
12. `double` sine and cosine by default are the fdlibm polynomial, evaluated in Estrin's order, of at most 0.81 ulp
    (a later search found 0.84, plan `std-math-faster-forms`), its doc comment stating the figure (0.80 before
    2026-12-19, in Horner's order).
13. `float` sine and cosine reduce by π/2 and take Cephes' degree-7 sine and degree-8 cosine as the default;
    `sin_fast`, `cos_fast` and `sincos_fast` take a degree-5 and degree-6 minimax fit after the same reduction,
    documented with its error and speed (2026-12-19, replacing the degree-11 and degree-7 DirectXMath polynomials).
    Decision 27 replaces the fast forms' degree-5 sine.
14. Plan `avx-matrix-product` owns the 4×4 `float` product's speed with AVX, and its parity row at
    `-march=x86-64-v3`.
15. `Vec3d`'s `normalize_fast()` with its `float`-range limit on x86-64 is accepted; its doc comment states the range
    and its error.
16. Arm: instruction counts and QEMU correctness for now; timing later, when Arm hardware is at hand, such as CI's
    `ubuntu-24.04-arm` runner.
17. DirectXMath stays vendored, and glm is benchmarked in its SIMD configuration too, as a separate contender built
    apart from the default one.

User decisions of 2026-12-19, on the plan's open questions:

18. The `float` kernels reduce in two parts, π/2 as a 12-bit head and its tail, so `k` times the head is exact
    (2026-12-19, replacing the two-part reduction by 2π and reflection by π, 2.0e-7 in [-4π, 4π], where one part erred
    4.8e-7).
19. AArch64's 4×4 `transpose` keeps the portable shuffles, 15 instructions against the 13 of a NEON `trn`/`zip` order,
    until Arm hardware can time the two (decision 16).
20. `make bench-compare` measures cglm 0.9.6 and glm 1.0.1, which `make bench-deps` fetches at commits the Makefile
    pins, as `make simdutf` does; Ubuntu 24.04 packages older releases.
21. The fix of the C printer for an operation as a vector spread item stays on this plan's branch.
22. The rows that are below parity for real (the known gap below) get a plan of their own, `std-math-slow-rows`.
23. Cephes is credited in `math.cove`'s header comment and at the kernel's constants.
24. Quatd to Mat4d is in plan `std-math-slow-rows`'s scope, in DirectXMath's shape.
25. `_sincos_fast_d`, and so `Vector<double>`'s `_fast` forms, are documented at 9.4e-7 for both the sine and the cosine,
    since the quadrant's swap hands each output the sine fit's error; a later plan fits a tighter sine so the cosine
    meets 1e-7. Plan `sincos-fast-double-fit` (2026-12-19) does so with Cephes' degree-7 sine: both outputs are
    documented at 6.7e-8 up to 10^6 and within 1e-7 below about 2^28 as measured, 2^27 as a bound.
26. `Vec2f`'s `sin_fast`, `cos_fast` and `sincos_fast` returned its accurate forms, whose two-lane kernel costs less
    than the eight-lane fast one, until plan `vec2f-fast-sincos` (2026-12-19) gave them a two-lane fast kernel,
    `_sincos2_fast_f`, which makes them faster than the accurate forms.

User decision of 2026-12-19, on plan `sincos-fast-double-fit`:

27. The fast kernels, `float` and `double`, take Cephes' degree-7 sine, the accurate `float` kernel's, in place of the
    degree-5 fit; their degree-6 cosine fit stays. In `_sincos_fast_f` the sine fills the packed polynomial's
    zero-coefficient slot at no instruction's cost, and the `float` fast forms' error falls from 1.01e-6 to 1.5e-7.

User decision of 2026-12-19, on plan `vec2f-fast-sincos`:

28. `Vector`'s `sin` and `sin_fast`, in their `float` text, state their times per angle of a `Vec4f` call, four
    angles a call, and the cost of a `Vec3f` and a `Vec2f` call against it. On 2026-12-20 the user had them name what
    was measured: the time and the `Vec2f` ratio are those of `sincos` and `sincos_fast`, and the functions alone have
    figures of their own.

User decisions of 2026-12-20, on plan `std-math-faster-forms`:

29. `perspective`, `look_at`, the 4×4 determinants, `inverse_affine`, `Mat3f`'s inverse, the quaternions' `rotate` and
    `to_mat4`, `Quatd`'s product and the `double` `normalize_fast` on x86-64 take the faster forms, with their losses
    accepted: `look_at`'s narrower range for the length of `up` times the distance, `determinant`'s larger rounding
    error, and −0 or NaN in the last row of `inverse_affine`.
30. `perspective` takes the cotangent from one quotient with no branch, over the study's form, which chose between two
    quotients at a field of view of 90°. The user chose it with these largest errors of the y and the x scale: 4.43 and
    5.28 units of 2^-24 in `float`, over every field of view at one aspect, and 4.80 and 5.56 units of 2^-53 in
    `double`, from 25,000,000 random ones. Later searches found 5.59 for x in `float`, at another aspect, and 5.33 and
    6.08 in `double`. The derived bounds for any aspect are 5.73 in `float` and 8.2 in `double`, so the doc comments
    state 3.5e-7 and 1e-15 (plan choice).
31. `Vec3d`'s `normalize` keeps its three divisions, which one reciprocal division would beat at the default flags with
    a larger error. The plain names stay the precise ones.
32. `Mat3d`'s inverse stays out: the new form takes about 4 % longer at the default flags.

User decisions of 2026-12-20, on plan `std-math-array-functions`, the functions over whole arrays:

33. They hang on the types: `Vec3f::normalize_all(v, v)` and `m.transform_points(points, out)`.
34. `normalize_all_fast`, with one division per vector, is included.
35. They check for AVX2 while the program runs, so ordinary builds use it on processors that have it
    ([SIMD in std](simd-in-std.md)).
36. `out` may be longer than the input. An `out` that is too short always aborts.
37. The test of `std::math::simd`'s `rsqrtf` takes the documented bound as its limit, 6 ulp on x86-64, where it took 4.
38. Three functions more: a single call that builds a matrix from a translation, a unit quaternion and scale factors
    (`Mat4f::affine`), its whole-array form (`affine_all`), and one matrix times many (`transform_matrices`).
39. Array functions that only translate, only rotate or only scale points, for convenience.
40. Two more that gain from decision 35: `length_all`, and `transform_all` on `Mat4f` over `Vec4f`.

User decisions of 2026-12-24, on plan `math-runtime-fma`:

41. The sine and cosine run an AVX2 and FMA copy where an optimized x86-64 build's flags leave the choice open, and
    their last bits may then depend on the processor, within the documented errors. `Vec2d`'s `sincos` and `sincos_fast`
    and `Quatd::from_axis_angle` go through the copy, the fastest option measured; `Mat4d::rotation` calls the kernel's
    body inline, since through the copy it took about 11 % longer, so on a processor with AVX2 and FMA its last bits may
    differ from `Vec2d`'s `sincos` for the same angle, within the stated error.

## Plan choices

Plan choices of plan `std-math` (2026-12-18), not the user's and open to change:

- Methods through the traits `Vector<T>` (on `Vec2f` to `Vec4f` as `Vector<float>` and `Vec2d` to `Vec4d` as
  `Vector<double>`) and `Matrix<T>` (on the square shapes), so a generic takes any of them; one trait for both element
  types since plan `traits-with-type-parameters` (2026-12-21), which merged the vector traits and the matrix traits of
  one element type each, their doc comments stating both texts where they differ, the `float` one first, each
  introduced by "In `float`" and "In `double`"; `cross` in the family impl on `T<3>`.
- Plan choices of plan `math-one-body` (2026-12-22), open to change: each function is written once, by one rule: the
  `float` form re-typed (`float` to `T`, `Vec3f` to `T<3>` or `Self`, literals without `f`, a named `float` constant
  as `(T)NAME`, a kernel call as the `Vector` function that wraps it) where it checks as generic code, the `double`
  type hiding it where its algorithm, constants or order differ; else the `double` form, `float` hiding it; else a
  reference body, the plainest correct form, that no copy uses, both types hiding it (`normalize_fast`, `T<4>`'s
  `sincos` and `sincos_fast`, `conjugate`, `Quat<T>`'s `ops::Mul`). The measured per-type forms that stay: `Vec2f`'s
  two-lane kernels, `Vec3d`'s `sincos` with lane 3 set to 0, `Vec4f`'s and `Vec4d`'s kernels, each type's `rsqrt`,
  `Mat3d`'s inverse by three cross products, `Mat4f`'s inverse through `simd::inverse4f`, `Mat4d`'s determinant by
  2×2 minors, `_cot_half`'s `double` fit and `inverse_rigid`'s 3×3 transpose in `Mat4d`, `Quatd`'s `slerp` and
  `slerp_fast`, each quaternion type's sign-bit `conjugate` and `*`. The whole-array functions and `rotate_all` stay
  per type, as they call per-type loops. `Quat<T>` is a generic struct with the typedefs `Quatf` and `Quatd`, and its
  impls on one type name the typedef, `impl Quatf`; `_cot_half` is a static of `T<4,4>`; `std::math::simd` has one
  generic `inverse4`, `inverse4f` its `float` wrapper; `T<4>`'s reference `sincos` calls C's `sin` and `cos` lane by
  lane, since clang's elementwise sine has no text in the compiler's table of words.
- Constructors are static functions of the matrix types' impls; matrices pass by address, as a method's receiver,
  vectors and quaternions by value.
- Two-vector shuffles are `__builtin_shufflevector`, one-vector shuffles swizzles; a shuffle whose fourth lane a
  `Vec3f` never reads leaves it undefined (`-1`), where a swizzle would zero it.
- Each operation's algorithm by measurement: the 4×4 inverse by 2×2 blocks (with an AArch64 form in cglm's NEON
  order), `inverse_affine` by four-lane cross products, `Mat3f`'s inverse through it and `Mat3d`'s by its own,
  transpose as `_MM_TRANSPOSE4_PS`, `Quatf`'s product by four swizzle products with the sign by an `xor`, `rotate` as
  `v + w t + u × t`, `t = 2u × v`, `to_mat4` in DirectXMath's shape (plan `std-math-slow-rows`, below).
- The sine kernels: `_sincos_d` ports fdlibm's kernels after a three-part Cody–Waite reduction, with glibc's `sin` and
  `cos` for a lane of 2^20 or more; the `float` kernels are plan `std-math-slow-rows`'s (below).
- The fast forms `normalize_fast`, `slerp_fast`, `sin_fast`, `cos_fast` and `sincos_fast`, each beside its accurate
  form; `slerp_fast` is Eberly's estimate with n = 8.
- The leaf `std::math::simd` holds the 4×4 inverses and `rsqrtf` and `rsqrtd`, a portable file and target files for
  x86-64 and AArch64.
- Rotations assert in debug builds that the axis has length 1 within glam's 2e-4 (`UNIT_TOLERANCE`).
- `Quatf` and `Quatd` store `(x, y, z, w)` in one vector `v`, as glam, cglm's `versor` and DirectXMath do; `identity()`
  names the identity.
- Plan `std-math-slow-rows` (2026-12-19): the `float` kernels evaluate Cephes' polynomials packed, sine and cosine in
  one vector, by Estrin's scheme; `_sincos2_f` serves one or two angles in one `Vec4f`; the fast kernels take the same
  polynomials in `double` too (Cephes' sine since decision 27); `_sincos2_fast_f` serves `Vec2f`'s fast forms, as
  `_sincos2_f` its accurate ones (plan `vec2f-fast-sincos`); `Quatf::slerp` takes A&S 4.4.46 in `double`;
  `Mat4f::inverse_rigid` in cglm's shape, `Quatf::to_mat4` and `Quatd::to_mat4` in DirectXMath's; `Mat4d::inverse_rigid`
  unchanged, the new shape measuring no gain.
- `rsqrtd`'s last Newton–Raphson step is written `y + y (0.5 - 0.5 x y²)` on AArch64. It gave 0.99 ulp under QEMU,
  where a third `frsqrts` step gave 1.94 and `Vec3d::normalize_fast` 3.28 ulp. On x86-64 `rsqrtd` is the series to e⁴,
  bounded for any processor by `rsqrtss`'s documented error.
- Plan `std-math-faster-forms` (2026-12-20): `Mat4f`'s determinant by rotated cofactors and `Mat4d`'s by pairs of 2×2
  minors, each the fastest measured for its type; `perspective`'s cotangent as a quotient of polynomials fitted from 0
  to π; `Quatd`'s product by single lanes of the left operand; `Quatf::slerp`'s cosine converted to `double` as a
  vector, so no call waits for the last one's register.
- Plan `std-math-array-functions` (2026-12-20), the whole-array functions:
    - Input and output are `Slice<const Vec3f>` and `Slice<Vec3f>`, the input first. No form takes packed 12-byte
      vectors or separate arrays of x, y and z. `Slice` joins the module's exports.
    - `out` is the same elements as the input or none of them, and only its length is checked, by `out[0:n]`.
      `transform_matrices` copies its own matrix first, which may lie in `out`. `length_all`'s and `affine_all`'s `out`
      may not overlap an input.
    - `normalize_all`, `length_all` and `affine_all` give the bits of the single calls; their tails and steps repeat
      that arithmetic, since the leaf importing `std::math` would make an import cycle. Every other function gives an
      element the same bits at any place.
    - The leaf `std::math::arrays` holds four loops per element type for eight functions: normalize and length share
      the block turned sideways, `normalize_all_fast` is a `bool` of `normalize_all`'s loop, and the transforms of
      vectors and of matrices are one loop that adds up columns, in three copies by the kind of fourth column.
    - The matrix of three parts is `affine`, since `compose` is a keyword. `translations` gives `affine_all`'s count;
      `rotations`, `factors` and `out` are at least as long, or the call aborts.
    - `translate_all` and `scale_all` are plain loops with no AVX2 copy. `rotate_all` is `to_mat3` and `transform_all`,
      so a loop over `rotate` can be faster below three vectors in `float` and five in `double`.
    - Left out after measuring: `dot` and `cross` of pairs, a quaternion of its own per vector, and a wide form of
      `translate_all` and `scale_all`. The plan's last addenda have the figures.
- An error figure written "within" or "at most" is a bound, derived or checked on every `float`. Any other is called the
  largest error found, rounded up, and rises when a search finds a larger one.

- Plan `math-runtime-fma` (2026-12-24): each sine kernel is a `[[cpu("avx2,fma")]]` chooser under its old name, so
  every caller and test stays, over an inline `<kernel>_body` holding the arithmetic unchanged; the `double` kernels
  add `_sincos_d_halves` and `_sincos_fast_d_halves` between the two, taking two `Vec2d`. `T<4,4>`'s `rotation` takes
  its angle's sine and cosine from `_rotation_sincos`, `T<2>`'s `sincos`, which `Mat4d` hides with `_sincos_d_body`
  inline (decision 41). The rigid inverse's test allows 2e-6, 4 ulp of its translation column, where the copy's sine
  moved it to 3 ulp (accepted by the user (2026-12-24), as decision 37 did for `rsqrtf`).
- Plan `operators-on-two-types` (2026-12-29): `q * v` is `q.rotate(v)`, by one impl of `ops::Mul` for `Quatf` with
  `Vec3f` and one for `Quatd` with `Vec3d`, not `[[commutative]]`, since `v * q` is not how a rotation is written.
  `rotate` stays, as generic code over `Quat<T>` needs it.

## Known gaps

- `Mat4d::rotation` stays in SSE2 at the default flags (decision 41). On a processor with AVX2 and FMA, its sine and
  cosine may differ in the last bits from `Vec2d`'s `sincos` of the same angle, within the stated error; no test
  compares them.
- AArch64 timing is not measured on hardware (decision 16); its correctness runs under QEMU in `make test-checked`, CI and `make test ONLY='std*'`.
- The whole-array functions and `rotate_all` are not available in generic code, only on the concrete types; (`gap:array-functions-in-generic-code`)
  `translate_all` and `scale_all`, written once for `T<3>`, are static and take their lane type from a typedef of
  `float<3>` or `double<3>`, `Vec3f::scale_all`, or from `Self` in an impl.
- Seven reference bodies are checked but never compiled to C, so only Cove's check tests them.
- Equivalence of the one body (plan `math-one-body`, 2026-12-22): a probe of the 242 public functions and types,
  compiled before and after at the default flags, `-march=x86-64-v3` and for AArch64, differs only in the line numbers
  of 22 whole-array functions' abort calls and in `Mat4d::rotation` at x86-64-v3, the same instruction count with one
  `vblendpd` replaced by a `vmovq`. User decision 2026-12-21: benchmarked, with no difference, so the generic body
  stays; eight alternating rounds at x86-64-v3, `-O3`, only `lib/` swapped, took 1,024 rotations in a minimum of
  9,619 ns and a median of 9,659 before, 9,620 and 9,683 after, and about 10,700 ns both at the default flags.
- Some rows of `make bench-compare` stay below parity. Most come from the contenders' calls computed several at once,
  which a batch benchmark rewards and one call does not get, such as cglm's look-at and `Mat3` inverse, glm's
  determinants, `Mat3d` inverse and `Vec3` and `Vec3d` normalize, glam's look-at in `double`, `Quatd` product and,
  since the run of 2026-12-24, `Vec3d` normalize, and the `Vec3d` cross of both. Two are choices: `Vec3d` normalize at
  the default flags, from std's second SSE2 division (decision 31), and `Mat3d` inverse, which keeps its form
  (decision 32). In that run glam's `Mat4d` inverse, inverse affine and determinant and `Mat3d` inverse also fell below
  parity: since commit 381b8139 the Rust loops take the inputs by reference, so LLVM computes two of their calls at once
  (four with `x86-64-v3`); with one call per item std leads glam there by 1.05 to 1.50 (`docs/performance/limits.md`).
  The harness keeps the new loop, which matches the C++ loops (user decision, 2026-12-24).
- A whole-array function's abort on a short array names a line of `lib/std/math.cove`, not the caller's (`gap:abort-names-the-library`). Only
  the methods of `std::slice` and of std::string's `Str` report the caller's line, through a mechanism of the compiler that serves those alone.
- Some whole-array rows of `make bench-compare` are behind where both sides have the same instructions. In SSE2
  (`COVE_STD_NO_RUNTIME_SIMD`): `Vec3d normalize_all` at 0.56 to 0.60 (decision 31), `Mat4d affine_all`,
  `Mat4d transform_points` and `Mat3d transform_all` down to 0.83 to 0.86. With `x86-64-v3`: `Vec3d normalize_all` at
  0.84 to 0.87.
