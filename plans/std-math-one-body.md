---
depends-on: [vector-family-impls]
---

# One body for float and double in std::math — Implementation Plan

## Overview

`lib/std/math.cove` holds a `float` half and a `double` half that repeat each other function by function. This plan writes each function once, for both element types, with the features of the three plans before it:

- `Vector<T>` and `Matrix<T>` take the bound `ops::Float`. Their impls become one family impl per shape, `impl<T: ops::Float> Vector<T> for T<3>` and `impl<T: ops::Float> Matrix<T> for T<3,3>`, and the inherent functions one family impl per shape, `impl<T: ops::Float> T<4,4> { … }`.
- The quaternions become one generic struct, `struct Quat<T: ops::Float> { T<4> v; }`, with `typedef Quat<float> Quatf;` and `typedef Quat<double> Quatd;`.
- A form measured for one element type stays, as a function in an impl on that type that hides the generic one (plan `vector-family-impls`, spec 8.6).
- `std::math::simd::portable`'s two 4×4 inverses, text twins, become one generic `inverse4<T>`, so `Mat4d`'s inverse is the generic one.

Callers keep every spelling: `Vec3f`, `Mat4d::perspective(…)`, `v.dot(w)`, `q.rotate(p)`, `Quatf::identity()`, `(Quatf){ v }`. The C the compiler makes for a call is the same; the plan checks this by comparing the assembly of every public function before and after ([Verification](#verification)).

`std::math::arrays` keeps its twins.[^arrays] So do the sine kernels, `_cot_half`'s two polynomials and the whole-array functions of `math.cove`, which differ by algorithm or call a loop per type.

The plan stacks on `feature/vector-family-impls` (plan 3), which stacks on `feature/float-type-parameters` and `feature/trait-type-parameters`, which branch from `feature/std-math-array-functions` (user decision, 2026-12-20). Line numbers below are at commit f7b2f2ec of `feature/std-math-array-functions`. Plan `trait-type-parameters` moves the lines of `math.cove` after its traits, so find each place by the symbol named beside it.

**Budget:**

- `src/`: 0 lines. This plan changes no compiler code.
- `lib/std/math.cove`: about 1,000 lines shorter than at plan 3's tip (about 3,740 lines there, 2,740 after), and at least 850 ([Addendum: Size](#addendum-size)).
- `lib/std/math/simd/portable.cove`: about 45 lines shorter; `simd.cove`, `simd.x86_64.cove` and `simd.aarch64.cove` change a few lines each.
- `std::math::arrays`: unchanged.
- `tests/`: at most 130 added lines.

---

## Architecture Decisions

### One rule picks each function's generic body

Each function is written once as a generic body. Which form becomes that body is decided in this order, the same way for every function:[^one-rule]

1. **The `float` form, re-typed,** when it checks as generic code under plans 1 to 3. The `double` type hides it only where the `double` copy of the generic body would compute something other than today's `double` form: another algorithm, other constants or another order of operations.
2. **Else the `double` form, re-typed,** when it checks. The `float` type hides it.
3. **Else a reference form:** the plainest correct body in generic code. No copy of it is ever made, since both types hide it. Its comment says so.

*Re-typed* means:

- `float` becomes `T`; `Vec3f` becomes `T<3>`, or `Self` for the receiver's type; `Mat4f` becomes `T<4,4>` or `Self`; `Quatf` becomes `Quat<T>` or `Self`.
- Floating literals lose their `f`. Plan `float-type-parameters` adopts them, and prints the `f` again in the `float` copy.
- A named `float` constant beside a `T` is written `(T)NAME`, which changes nothing in the `float` copy.
- A comparison of a `T` with a `double` constant casts the `T` side to `double`, which is the conversion C made in the `float` form.
- A call of a sine kernel that a `Vector` function of `T<4>` or `T<2>` wraps becomes a call of that function, unless it would call the function being written. So `_sincos_f(x)` becomes `x.sincos()`.

A call of any other per-type function (`simd::rsqrtf`, `simd::inverse4f`, `arrays::normalize_f`) or an integer mask (`Vec4i`, `Vec4i64`) is not re-typable.

| Function | `float` form | `double` form | Generic body | Hidden by |
| --- | --- | --- | --- | --- |
| `Vec3`'s `dot` | `p.x + p.y + p.z` | same | rule 1 | nobody |
| `Mat3`'s `inverse` | through `inverse_affine` | three cross products | rule 1: `float`'s | `Mat3d` |
| `Vec2`'s `sincos` | `_sincos2_f(*self)`, which would call itself | spread into a `Vec4d` | rule 2: `double`'s | `Vec2f` |
| `Vec4`'s `sincos` | `_sincos_f(*self)` | `_sincos_d(*self)` | rule 3: `__builtin_elementwise_sin` and `_cos` | `Vec4f` and `Vec4d` |
| `Vec3`'s `sin` | `_sincos_f((Vec4f)*self)`, sine only | the same through a brace list | rule 1: `self.sincos()`, sine only | nobody: each copy reaches its type's `sincos` |

### Where each function goes

The plan's precedents are plan 3's family impls with one hiding function ([plans/vector-family-impls.md](vector-family-impls.md), `## Overview` and Expected Behaviour's program) and spec 8.6's hiding on instances of a generic struct, which `Quat<T>` uses unchanged.[^precedent] The table applies the rule to every function. "Per type" marks a function that keeps a form per type and has no generic version.[^per-type]

| Function | Generic body | Per-type forms |
| --- | --- | --- |
| `Vector`: `dot`, `length`, `length_squared`, `distance`, `normalize`, `lerp`, `min`, `max`, `clamp`, `abs`, `sqrt`, `floor`, `ceil`, `round` on `T<2>`, `T<3>`, `T<4>` | rule 1 | none |
| `Vector`: `sin`, `cos`, `sin_fast`, `cos_fast` on each shape | rule 1: one result of `self.sincos()` or `self.sincos_fast()` | none |
| `Vector`: `sincos`, `sincos_fast` on `T<2>` | rule 2: `((T<4>){ *self, 0, 0 }).sincos()`, lanes `xy` | `Vec2f`: `_sincos2_f`, `_sincos2_fast_f` |
| `Vector`: `sincos`, `sincos_fast` on `T<3>` | rule 1: `((T<4>)*self).sincos()`, lanes `xyz` | `Vec3d`: `_sincos_d((Vec4d){ *self, 0 })` and the fast kernel |
| `Vector`: `sincos` on `T<4>` | rule 3: `return __builtin_elementwise_sin(*self), __builtin_elementwise_cos(*self);` | `Vec4f`: `_sincos_f`; `Vec4d`: `_sincos_d` |
| `Vector`: `sincos_fast` on `T<4>` | rule 3: `return self.sincos();` | `Vec4f`: `_sincos_fast_f`; `Vec4d`: `_sincos_fast_d` |
| `Vector`: `normalize_fast` on each shape | rule 3: `return *self * (1 / __builtin_elementwise_sqrt(self.dot(*self)));` | each `f` type: `simd::rsqrtf`; each `d` type: `simd::rsqrtd` |
| `T<3>`: `cross`, `translate_all`, `scale_all` | rule 1 | none |
| `Vec3f`, `Vec3d`: `normalize_all`, `normalize_all_fast`, `length_all` | none | per type, bodies as today |
| `Matrix` on `T<2,2>`: all three | rule 1 | none |
| `Matrix` on `T<3,3>`: `transpose`, `determinant` | rule 1 | none |
| `Matrix` on `T<3,3>`: `inverse` | rule 1: through `inverse_affine` | `Mat3d`: three cross products (decision 32) |
| `Matrix` on `T<4,4>`: `transpose` | rule 1 | none |
| `Matrix` on `T<4,4>`: `determinant` | rule 1: rotated cofactors | `Mat4d`: pairs of 2×2 minors |
| `Matrix` on `T<4,4>`: `inverse` | rule 1 after this plan's change to `simd`: `return simd::inverse4(self);` | `Mat4f`: `simd::inverse4f(self)`, which AArch64's file replaces |
| `T<2,2>`: `identity`; `T<3,3>`: `identity`, `load_packed`, `store_packed`, `to_quat` | rule 1 | none |
| `Mat3f`, `Mat3d`: `transform_all` | none | per type |
| `_quat_of_rotation_f`, `_quat_of_rotation_d` | one generic free function, `_quat_of_rotation<T: ops::Float>` | none |
| `T<4,4>`: `identity`, `translation`, `rotation`, `scaling`, `affine`, `look_at`, `perspective`, `perspective_gl`, `ortho`, `ortho_gl`, `inverse_affine`, `translate`, `scale`, `to_quat`, `project`, `project_gl`, `unproject`, `unproject_gl` | rule 1; `rotation` through `((T<2>){ angle }).sincos()` | none |
| `T<4,4>`: `_cot_half`, a new static that replaces `_cot_half_f` and `_cot_half_d` | rule 1: `float`'s polynomial | `Mat4d`: `double`'s polynomial |
| `T<4,4>`: `inverse_rigid` | rule 1: 4×4 transpose | `Mat4d`: 3×3 transpose |
| `Mat4f`, `Mat4d`: `affine_all`, `transform_points`, `transform_all`, `transform_matrices` | none | per type |
| `Quat<T>`: `identity`, `from_axis_angle`, `rotate`, `inverse`, `normalize`, `dot`, `nlerp`, `to_mat3`, `to_mat4` | rule 1; `from_axis_angle` through `((T<2>){ 0.5 * angle }).sincos()` | none |
| `Quat<T>`: `conjugate` | rule 3: `return (Self){ (T<4>){ -self.v.xyz, self.v.w } };` | `Quatf`, `Quatd`: the sign-bit `xor` |
| `Quat<T>`: `slerp` | rule 1, with `(T)SLERP_NEAR_F` | `Quatd`: C's `acos`, `SLERP_NEAR_D` |
| `Quat<T>`: `slerp_fast` | rule 1, with `(T)EBERLY_U_F[i]` and `(T)EBERLY_V_F[i]` | `Quatd`: the `double` constants |
| `Quatf`, `Quatd`: `rotate_all` | none | per type: it calls the per-type `transform_all` |
| `ops::Mul` for `Quat<T>` | rule 3: `float`'s product with lane `w` negated instead of its sign bit flipped | `impl ops::Mul for Quatf` and `for Quatd`, today's bodies, which win whole (spec 8.6) |

A hiding trait function, such as `Vec2f`'s `sincos`, goes in a partial trait impl on its type. Each such impl comes directly after the family impl it hides from: `impl Vector<float> for Vec2f { … }` and `impl Vector<double> for Vec2d { … }` after `impl<T: ops::Float> Vector<T> for T<2>`. A hiding inherent function goes in the type's inherent impl, `impl Mat4d { … }`, beside that type's per-type functions. The double half's kernels and constants move up, after the `float` kernels, so the file reads: constants and kernels, then vectors, then matrices, then quaternions.

### Doc comments

- **A generic function** keeps one doc comment, merged from its two twins by plan 1's rule. Text both share stays once. Where they differ, the merged text states both, the `float` text first, each introduced by its type: "In `float`, …", "In `double`, …". A `Returns:` item takes the type as the generic signature writes it: `Self`, `T`, `T<3>`, `Quat<T>`.
- **A hiding trait function** has no doc comment (conventions, "A function of a trait impl"). Its trait's `Cost:` already states each form's cost (plan 1).
- **A hiding inherent function** has a doc comment in the function layout. Its description names what it changes: "The `double` form of `slerp`: …". Its items read "as in the generic `slerp`", as `arrays.x86_64.cove`'s items read "as in `portable`" ([lib/std/math/arrays.x86_64.cove:44](../lib/std/math/arrays.x86_64.cove#L44)). Its `Cost:` is its own.[^hide-docs]
- **A reference body (rule 3)** carries the `//` comment: "No copy of this body is made: `float` and `double` each hide it with their own form below. It states what the function computes."
- **A per-type function** keeps today's doc comment.

### `std::math::simd::portable` gets one generic 4×4 inverse

`_mul2f`, `_adj_mul2f`, `_mul_adj2f` and `inverse4f` ([lib/std/math/simd/portable.cove:33](../lib/std/math/simd/portable.cove#L33)) and their `d` twins (line 147) become `_mul2<T>`, `_adj_mul2<T>`, `_mul_adj2<T>` and `inverse4<T>`, all `<T: ops::Float>`. `inverse4f` stays as a wrapper, `return inverse4(m);`, since the x86-64 file passes it on and the AArch64 file replaces it. `inverse4d` goes. The target files import and export `inverse4` in place of `inverse4d`. `rsqrtf` and `rsqrtd` stay as they are.[^simd]

### `Quat<T>` replaces `Quatf` and `Quatd`

`struct Quat<T: ops::Float> { T<4> v; }` and the typedefs keep every caller's spelling. `Quatf::identity()` passes `float` through the typedef (spec 3.4), and `(Quatf){ v }` is a compound literal of the instance. The C type becomes the instance's, named by spec 8.5's rule for instances (`struct std__math__Quat__float` in the form of its `box__Stack__int`). No C code, test or document names the C type. The debugger's `editors/vscode/debugger/` has no rule for quaternions; it shows the field `v` as before.

---

## Public API

```cove
// lib/std/math.cove
trait Vector<T: ops::Float> { … }                       // was trait Vector<T> (plan 1)
trait Matrix<T: ops::Float> { … }                       // was trait Matrix<T> (plan 1)

impl<T: ops::Float> Vector<T> for T<2> { … }            // likewise T<3>, T<4>
impl Vector<float> for Vec2f { … }                      // partial: the float forms of sincos, sincos_fast, normalize_fast
impl<T: ops::Float> T<3> { … }                          // cross, translate_all, scale_all
impl Vec3f { … }                                        // normalize_all, normalize_all_fast, length_all; Vec3d likewise
impl<T: ops::Float> Matrix<T> for T<2,2> { … }          // likewise T<3,3>, T<4,4>
impl<T: ops::Float> T<4,4> { … }                        // likewise T<2,2>, T<3,3>
struct Quat<T: ops::Float> { T<4> v; }
typedef Quat<float> Quatf;
typedef Quat<double> Quatd;
impl<T: ops::Float> Quat<T> { … }
impl<T: ops::Float> ops::Mul for Quat<T> { … }          // reference; Quatf's and Quatd's own impls win

// lib/std/math/simd/portable.cove
inline T<4,4> inverse4<T: ops::Float>(const T<4,4> *m);
inline Mat4f inverse4f(const Mat4f *m);                 // return inverse4(m);
```

A generic program can now take either precision of a vector, matrix or quaternion and call its methods: `T<3> turned<T: ops::Float>(math::Quat<T> q, T<3> p) { return q.rotate(p); }`. The whole-array functions stay functions of the concrete types only (`## Non-Goals`).

---

## Ordered Implementation Steps

1. **Branch and build.** Create `feature/std-math-one-body` from the tip of `feature/vector-family-impls` and run `make PROFILE=release` in it. Check that the three plans are in: `grep -n "trait Float" lib/std/ops.cove` finds one line, and `tests/run/vector_family_impls/` exists.

2. **The "before" assembly** ([Verification](#verification), Equivalence). Do this before any edit of `lib/`:
    - Extract the tip's `lib/` into a scratch directory.
    - Write the probe file there, then emit and compile it for the three targets with the extracted `lib/` first on `COVE_PATH`.
    - Keep the three `.s` files.

3. **`std::math::simd`.**
    - [lib/std/math/simd/portable.cove](../lib/std/math/simd/portable.cove): add `import std::ops;`. Replace the eight inverse functions (lines 33–256) with the four generic ones of the decision, each from the `float` one, re-typed (`Vec4f` to `T<4>`, `Mat4f` to `T<4,4>`). Merge each doc comment by the doc rule. Add `inverse4f` as the wrapper, its doc comment saying that it is `inverse4` for `float`, which the AArch64 file replaces. Update the module doc comment (lines 6–8) to name `inverse4`, `inverse4f`, `rsqrtf` and `rsqrtd`.
    - [simd.x86_64.cove:17](../lib/std/math/simd.x86_64.cove#L17) and line 23: `inverse4d` becomes `inverse4`. [simd.aarch64.cove:39](../lib/std/math/simd.aarch64.cove#L39) and line 45 likewise.
    - [simd.cove:6](../lib/std/math/simd.cove#L6): the module doc comment names `inverse4`, the 4×4 inverse of either element type, and `inverse4f`, its `float` form.
    - [tests/std/source/math/simd_test.cove:105](../tests/std/source/math/simd_test.cove#L105): `simd::inverse4(&m)` and `portable::inverse4(&m)`.
    - Check: `grep -rn "inverse4d" lib/ tests/` finds nothing.

4. **`math.cove`, constants and kernels.** Move the `double` constants, the fdlibm block, `_sincos_libm`, `_sincos_d` and `_sincos_fast_d` (lines 2082–2251) up, after `_sincos2_fast_f` (line 238's function), unchanged. Replace the header comment's lines 28–32 with:

    ```text
    // Every function is inline, so a call compiles into the caller as the vector code it is. A matrix is passed by
    // address, as a method's receiver; vectors and quaternions are passed by value. Two-vector shuffles are clang's
    // __builtin_shufflevector, one-vector shuffles swizzles. One body serves float and double: family impls on T<2> to
    // T<4> and T<2,2> to T<4,4>, and Quat<T> (spec 8.6). A form measured for one element type hides the generic function
    // in an impl on that type; where neither type's form can be generic code, the generic body is a reference that no
    // copy uses, and both types hide it. The sine kernels, _cot_half's polynomials and the whole-array loops differ by
    // algorithm and stay per type. The whole-array functions' loops are in std::math::arrays.
    ```

5. **`math.cove`, vectors.**
    - `trait Vector<T>` becomes `trait Vector<T: ops::Float>`.
    - Each `impl Vector<float> for VecNf` (lines 548, 644, 746) becomes `impl<T: ops::Float> Vector<T> for T<N>`, its bodies re-typed, with the generic bodies of the placement table.
    - After each, add the two partial impls with that shape's hiding functions, copied from today's `float` and `double` impls (lines 548–840 and 2533–2832). Delete the `double` impls.
    - `impl Vec3f` (line 842) splits: `cross`, `translate_all` and `scale_all`, re-typed, go into `impl<T: ops::Float> T<3>`. `normalize_all`, `normalize_all_fast` and `length_all` stay in `impl Vec3f`. `impl Vec3d` (line 2833) keeps only its three.
    - Check: `cove check` on a file importing `std::math` reports nothing.

6. **`math.cove`, matrices.**
    - `trait Matrix<T>` becomes `trait Matrix<T: ops::Float>`. In its doc example (plan 1's `determinant_of`), the bound becomes `<X: math::Matrix<T>, T: ops::Float>` with `import std::ops;`.
    - Each `impl Matrix<float> for MatNf` (lines 1012, 1032, 1063) becomes `impl<T: ops::Float> Matrix<T> for T<N,N>`. Add `impl Matrix<double> for Mat3d { inverse }`, `impl Matrix<double> for Mat4d { determinant }` and `impl Matrix<float> for Mat4f { inverse }`, the last returning `simd::inverse4f(self)`. Delete the `double` impls.
    - `impl Mat2f` and `impl Mat3f` become family impls `impl<T: ops::Float> T<2,2>` and `T<3,3>`, `Mat3f`'s `transform_all` staying in an `impl Mat3f` of its own. `_quat_of_rotation_f` becomes `_quat_of_rotation<T: ops::Float>`; delete `_quat_of_rotation_d` and the `double` copies.
    - `_cot_half_f` (line 1249) becomes `static inline (T, T) _cot_half(T fov_y)` in `impl<T: ops::Float> T<4,4>`, its literals without `f`. `perspective` and `perspective_gl` call `Self::_cot_half(fov_y)`. `_cot_half_d` becomes the static `_cot_half` of `impl Mat4d`.
    - `impl Mat4f` (line 1260) becomes `impl<T: ops::Float> T<4,4>`. Its four whole-array functions stay in `impl Mat4f`. `impl Mat4d` keeps its four whole-array functions, `_cot_half` and `inverse_rigid`, the last two as hiding functions with the doc comments of the doc rule.
    - The asserts of `rotation` and `from_axis_angle` read `assert((double)__builtin_elementwise_abs(axis.dot(axis) - 1) <= UNIT_TOLERANCE);`.

7. **`math.cove`, quaternions.**
    - `struct Quatf` (line 1762) becomes `struct Quat<T: ops::Float>`, its doc comment merged, its field `T<4> v`. Add the two typedefs after it, each with a `//` comment at its line's end. Delete `struct Quatd`.
    - `impl Quatf` becomes `impl<T: ops::Float> Quat<T>`, with `conjugate`'s reference body.
    - Add `impl Quatf { conjugate, rotate_all }` and `impl Quatd { conjugate, slerp, slerp_fast, rotate_all }`, from today's bodies.
    - Add `impl<T: ops::Float> ops::Mul for Quat<T>` with the reference product. Keep both `impl ops::Mul for Quatf` and `for Quatd`.
    - Delete the rest of the `double` half.

8. **`math.cove`, the module doc comment** (lines 5–9 as plan 1 leaves them): "…and the quaternions `Quat<T>`, `Quatf` and `Quatd`." Check: `grep -n "Quatd {" lib/std/math.cove` finds only `impl Quatd {` and `impl ops::Mul for Quatd {`.

9. **Tests** (`## Expected Behaviour`).
    - [tests/std/source/math_test.cove](../tests/std/source/math_test.cove): add `import std::ops;` if plan 2 did not. Plan 1's `determinant_of` takes `T: ops::Float`.
    - Add the five generic helpers and the test `a_generic_copy_runs_each_types_own_form` (cases 3 to 7).
    - Add `tests/diagnostics/math_trait_bound/` (`main.cove`, `expected.txt`) for case 8.
    - Run `cove test` in `tests/std` in debug and with `--release`.

10. **The "after" assembly.** Emit and compile the same probe with the worktree's `lib/`, diff against step 2's files, and record the result in the plan's Implementation Notes.

11. **Documents** (`## Documentation Impact`), then `make PROFILE=release api-docs`, then `cove fmt --check --libraries` in a copy of `tests/std`.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `lib/std/math.cove` |
| Modify | `lib/std/math/simd/portable.cove`, `lib/std/math/simd.cove`, `lib/std/math/simd.x86_64.cove`, `lib/std/math/simd.aarch64.cove` |
| Modify | `tests/std/source/math_test.cove`, `tests/std/source/math/simd_test.cove` |
| Create | `tests/diagnostics/math_trait_bound/main.cove`, `tests/diagnostics/math_trait_bound/expected.txt` |
| Modify | `docs/std/math.md`, `docs/conventions.md` |
| Modify | `docs/api/std/math.md`, `docs/api/std/math/simd.md`, `docs/api/std/math/simd/portable.md`, `docs/api/std/ops.md`, `docs/api/std/types/vector.md`, `docs/api/std/types/matrix.md` (written by `make api-docs`) |
| Modify | `.agents/ssot/std-math.md`, `.agents/ssot/simd-in-std.md`, `.agents/ssot/README.md` |

---

## Expected Behaviour

All cases run in `make test`'s checks, except case 2, the one-time assembly comparison of step 10.

| # | Input | Result |
| --- | --- | --- |
| 1 | `tests/std` (`math_test`, `math/arrays_test`, `math/simd_test`) in every run `make test` makes: debug, release, `-UNDEBUG`, UBSan, the wider instruction sets, `COVE_STD_NO_RUNTIME_SIMD`, AArch64 and RISC-V 64 under QEMU | pass, with no change but those of step 9 |
| 2 | the probe's assembly, before and after, at the default flags, at `-march=x86-64-v3` and for `--target=aarch64-linux-gnu` | the same instructions and constants for every wrapper |
| 3 | `T<4> spun<T: ops::Float>(T<4> v) { return v.sin(); }` on 1,000 `Vec4f` angles from -10 to 10, and on the same as `Vec4d` | each result equal, lane by lane, to `v.sin()`: the copy runs `_sincos_f` or `_sincos_d`, not the reference body's C library calls |
| 4 | `T<3> unit<T: ops::Float>(T<3> v) { return v.normalize_fast(); }` on 1,000 random `Vec3f` and `Vec3d` | equal to `v.normalize_fast()`: the copy runs `rsqrtf` or `rsqrtd` |
| 5 | `T<4,4> undo<T: ops::Float>(const T<4,4> *m) { return m.inverse(); }` on 100 random `Mat4f` and `Mat4d` | equal to `m.inverse()`; on AArch64 the `float` copy runs the NEON form |
| 6 | `math::Quat<T> between<T: ops::Float>(math::Quat<T> a, math::Quat<T> b, T t) { return a.slerp(b, t); }` on 100 pairs at `t` = 0.3, `Quatf` and `Quatd` | equal to `a.slerp(b, t)`: the `double` copy runs `Quatd`'s own `slerp` |
| 7 | `turned(q, p)` and `math::Quat<T> product<T: ops::Float>(math::Quat<T> a, math::Quat<T> b) { return a * b; }` on `Quatf` and `Quatd` | equal to `q.rotate(p)` and `a * b` |
| 8 | `T total<X: math::Matrix<T>, T>(const X *m) { return m.determinant(); }` in `tests/diagnostics/math_trait_bound/main.cove` | at `math::Matrix<T>`: `'T' does not satisfy the bound 'Float' of type parameter 'T' of 'Matrix': only 'float' and 'double', unqualified, satisfy 'Float' (spec 8.7, 8.8)`, worded as plans 1 and 2 word it |
| 9 | `Mat4d::perspective(1, 1.5, 0.1, 100)`, `Quatf::identity()`, `(Quatd){ (Vec4d){ 0, 0, 0, 1 } }.to_mat4()` and `bench/compare/source/math_test.cove`'s casts to `const Quatf *` | compile as before |

"Equal" in cases 3 to 7 means every lane equal: `close4f(a, b, 0)`, `close3f`, `close_m4f(a, b, 0)` and their `d` forms, the `Quat` cases through their `v`.

---

## Verification

- **Size:** `wc -l lib/std/math.cove` at plan 3's tip and after: at least 850 lines fewer, about 1,000 expected. `git diff <plan 3 tip> --stat -- src/` prints nothing. `git diff <plan 3 tip> --numstat -- tests/ | awk '{a+=$1} END {print a}'` is at most 130.
- **No twin left:** `grep -n "impl Vector<double>\|impl Matrix<double>" lib/std/math.cove` finds only the partial impls of the placement table. `grep -c "^impl" lib/std/math.cove` goes from 24 to about 31: the family impls, the hiding impls and the per-type impls of whole-array functions replace the twin impls.
- **Equivalence**, steps 2 and 10:
    - The probe is one Cove file of `[[export]]` wrappers, one per public function of `std::math` and per type that has it: every `Vector` function on all six vector types, `cross`, the whole-array functions, every `Matrix` function on all six matrix types, every function of the matrix types' impls, every quaternion function, and `*` on both quaternions. A wrapper is named `<type>_<function>`, such as `Vec3d_normalize`, takes the function's arguments and returns its result.
    - For each target: `COVE_PATH=<before lib> cove emit probe.cove -d <before dir> --cflag <target flags>`, then `clang -O2 -DNDEBUG <target flags> -S -I <before dir> <before dir>/<probe>.c -o before.s`, with the clang of `llvm-config-20`. The target flags are none, `-march=x86-64-v3`, and `--target=aarch64-linux-gnu`. "After" is the same with the worktree's `lib/` and without `COVE_PATH`.
    - Diff the two `.s` files after renaming local labels (`.LBB…`, `.LCPI…`, `.Ltmp…`) by order of first appearance. Every wrapper must be the same. A call left out of line to a generic copy shows as a differing name: that counts as a difference.
    - A difference is a defect of the generic body. Change it until the instructions match. Only if they cannot match, run `make bench-compare` for the rows of that function, alone, on a quiet machine (`.agents/ssot/benchmarks.md`), and report the figures to the user before going on.
- **Tests:** `cove test` in `tests/std`, debug and `--release`; the new `tests/diagnostics` check alone; then the whole `make test` through the memory-guarded wrapper (`guarded-test.sh <worktree> <log>`), one heavy run at a time.
- **API reference:** `python3 tools/docs/gen_api.py --check` after `make PROFILE=release api-docs`. The `std::math` page shows `struct Quat<T: ops::Float>`, the typedefs `Quatf` and `Quatd`, and `impl<T: ops::Float> Vector<T> for T<3>` with the hiding impls. `api/examples` builds the changed `Matrix` example.
- **Manual:** in VS Code, hover `normalize_fast` in `v.normalize_fast()` on a `Vec3d`, and go to its definition: the `double` hiding function. Hover `q.slerp(r, t)` on a `Quatd` and see the `double` form's doc comment.

---

## Documentation Impact

- **`docs/std/math.md`:**
    - "float and double": one source serves both. A generic function may take either precision, `<T: ops::Float>(T<3> v)` or `math::Quat<T>`, and calls run each type's own measured form.
    - "Quaternions", first sentence: "`Quatf` and `Quatd` are `Quat<float>` and `Quat<double>` of one generic struct, `Quat<T>`, and hold one vector, `v`, …".
    - "Whole arrays": one sentence saying they are functions of `Vec3f`, `Vec3d`, `Mat3f`, `Mat3d`, `Mat4f`, `Mat4d`, `Quatf` and `Quatd`, not of `T<3>` or `Quat<T>` in a generic function.
    - "How it works", the `std::math::simd` item: "the 4×4 inverse of either element type".
- **`docs/conventions.md`**, after the paragraph plan 3 adds to "Modules, types and traits" on family impls: "Where neither element type's form can be generic code, the family function's body is the plainest correct form, commented as one no copy uses, and both types hide it."
- **API reference:** `make PROFILE=release api-docs` rewrites the pages of the Files table.
- **`.agents/ssot/std-math.md`:**
    - The opening lines name `Vector<T>`, `Matrix<T>` and `Quat<T>`.
    - The plan-choices bullet "`double` is a per-type twin of every `float` declaration…" is replaced by this plan's choices, open to change: the one rule and its re-typing; the placement table's per-type forms; reference bodies where both types hide; whole-array functions and `rotate_all` per type; `Quat<T>` with typedefs; `_cot_half` as a static of `T<4,4>`; the generic `inverse4`.
    - Known gaps: the whole-array functions are not available in generic code; seven reference bodies are checked but never compiled to C.
- **`.agents/ssot/simd-in-std.md`**, the `std-math` plan-choices line: "`inverse4`, the 4×4 inverse by 2×2 blocks, generic over the element type, and `inverse4f`, its `float` form, which AArch64's file replaces".
- **`.agents/ssot/README.md`:** the std-math line names `Vector<T>`, `Matrix<T>` and `Quat<T>`.
- **Not changed:** the spec, the tour (its `math::Quatf` still holds), the rationale, `docs/from-c.md`, the README and `ARCHITECTURE.md`, since no language rule or compiler stage changes. `docs/performance/` keeps its figures when step 10 finds no difference.

---

## Potential Challenges

- **A `float` form that plan 2 rejects** (a vector comparison, a cast it does not allow): take the next form by the one rule, and record the function in Implementation Notes.
- **Static hiding inside a copy:** `Self::_cot_half` in `perspective`'s `double` copy must call `Mat4d`'s static. Spec 8.6 hides inherent functions inside copies, and math_test's `double` perspective error test fails at about 1e-7 if it does not. Check that test first when `perspective` changes.
- **The reference bodies are never compiled to C,** so a mistake in one shows only in Cove's check. Keep each to the one or two lines of the table.
- **Doc-comment checks:** `test_vscode.sh` requires a doc comment on every hiding inherent function, and `gen_api.py` requires the function layout on it and on the generic functions. A public doc comment may not name `_cot_half` or `_quat_of_rotation`, which are internal.
- **`math.cove`'s line numbers move** with every deletion: work section by section, and find each place by its symbol.
- **Plans 1 to 3 change while this one waits:** if a plan's tip moves, redo step 2 from the new tip, since "before" must be plan 3's `lib/` with this branch's compiler.
- **A parallel branch:** plans `cpu-attribute` and `cpu-gain-warning` are parallel work and may touch `docs/std/math.md` and `.agents/ssot/simd-in-std.md`. Expect text conflicts there at merge, and none in `lib/`.

---

## Critical Files

- [plans/vector-family-impls.md](vector-family-impls.md) — family heads, partial trait impls, hiding inside copies; the precedent.
- [plans/float-type-parameters.md](float-type-parameters.md) — what a body over `T: ops::Float` may do: literal adoption, `T<N>` operations, casts, the closed question for builtins.
- [plans/trait-type-parameters.md](trait-type-parameters.md) — the doc-merge rule and the traits as plan 1 leaves them.
- [lib/std/math.cove](../lib/std/math.cove) — both halves.
- [lib/std/math/simd/portable.cove](../lib/std/math/simd/portable.cove), [simd.x86_64.cove](../lib/std/math/simd.x86_64.cove), [simd.aarch64.cove](../lib/std/math/simd.aarch64.cove).
- [lib/std/math/arrays.x86_64.cove](../lib/std/math/arrays.x86_64.cove) — the "as in" doc items the hiding functions follow.
- [docs/conventions.md](../docs/conventions.md), "Doc comments" and "Modules, types and traits".
- [docs/spec/8-generics.md](../docs/spec/8-generics.md) 8.4 (casts of pointers to `T`) and 8.6 (**Hiding**).
- [.agents/ssot/std-math.md](../.agents/ssot/std-math.md) — decisions 29 to 32, the measured per-type forms.

---

## Non-Goals

- **Merging `std::math::arrays`' twins:** left alone, as the Overview's note says.
- **Whole-array functions in generic code:** they stay functions of the concrete types. A generic version would need a reference body and two hiding functions with doc comments each, more lines than the two per-type functions it replaces.[^per-type]
- **A body-less family function**, one that `float` and `double` must each define: it would replace the seven reference bodies but needs compiler work. It is a question for the user.
- **`simd::rsqrtf` and `rsqrtd`'s portable twins:** each target needs both names, so a generic one would add a function.
- **New measurements:** none, unless step 10 finds a difference. The forms are the measured ones.

---

## Addendum: Size

Line counts at f7b2f2ec. Plan 1 deletes the two `double` traits, about 330 lines, so plan 3's tip has about 3,740 lines.

| Part of the `double` half after plan 1 | Lines |
| --- | --- |
| Kernels and constants (moved, kept) | 170 |
| Everything else | 1,480 |
| Of that, kept: whole-array functions and `rotate_all` | 156 |
| Kept as hiding functions: `Mat3d`'s inverse, `Mat4d`'s determinant, `_cot_half`, `inverse_rigid`, `slerp`, `slerp_fast`, `conjugate`, its `Mul` | about 170 |
| Deleted | about 1,150 |

Added on the generic side: the six partial vector impls (about 72 lines), `Quatf`'s `conjugate` hide and the generic `Mul` (about 25), merged doc comments stating `double`'s figures (about 50), impl heads, the typedefs and the header comment (about 10). Net: about −1,000 in `math.cove`.

`simd/portable.cove`: its three `d` helpers and `inverse4d` (lines 147–256, 110 lines) go, `inverse4f` shrinks to a wrapper of about 12 lines with its doc comment, and the merged doc comments grow by about 10: about −45 lines.

The research report estimated about 1,500 lines for `math.cove` on this branch, the traits included, so about 1,170 after plan 1. This plan saves about 1,000 because the report's count of 46 differing code lines renamed every `_f` and `_d` helper to one name. Each call of a per-type kernel, `simd` function or `arrays` loop is a per-type line too: `normalize_fast`'s `rsqrtf` and `rsqrtd`, `Vec4`'s sine kernels, and the eight whole-array functions. They stay per type or hide in both types.

---

## Notes

[^arrays]: `arrays.x86_64.cove`'s twins cannot be one body with plans 1 to 3. Each calls a different portable loop, `portable::normalize_f` or `normalize_d`, which generic code cannot choose: plan 3's hiding works on impls, and these are free functions. The two also step from different counts (`n >= 8` against `n >= 4`). And a generic function's copies are `static inline` in each module that uses them (spec 8.5), where these are single out-of-line functions under `[[gnu::target("avx2")]]`. Plan `cpu-attribute` names moving `std::math::arrays` onto `[[cpu]]` as a plan of its own ([plans/cpu-attribute.md](cpu-attribute.md), Non-Goals), which is where these twins can go. Leaving the file alone also keeps this plan out of the parallel branch's way.

[^one-rule]: Plan 3 lets one type hide a family function, but its generic impl must still define every function of the trait. Where both types call kernels of their own, neither form is generic code, so some body is needed that no copy uses. The rule makes that body correct for any `T` and as short as possible, and it takes a real measured form wherever one checks, so a reference body appears only where nothing else can. Making the generic body a `float` form with pointer casts or `(float)` casts of vectors was rejected: plan 2 forbids casts of `T<4>` to `float<4>`, and a pointer pun would compute wrongly for `double` if a hiding function were ever deleted.

[^precedent]: Searched for: how a function written once serves several types while one type keeps its own form. Plan 3's `impl<T: ops::Float> T<3>` with `impl double<3> { sum }` and spec 8.6's `impl Stack<char> { push }` are that pattern, the second available today for `Quat<T>`. A trait impl on one instance winning whole (spec 8.6) already covers `Quatf`'s and `Quatd`'s `Mul`. No other pattern in `lib/` writes one body for two element types.

[^per-type]: A per-type inherent function with no generic version is today's form, and plan 3 lets it stand beside a family impl: only a name the family also has is hidden. The whole-array functions and `rotate_all` call per-type loops in both types. A generic version of each would add a reference body and turn the two functions into hiding inherent functions, which still need full doc comments (conventions; `test_vscode.sh` exempts only trait impl functions). That costs more lines than it saves, and gains only use from generic code, which no caller has asked for. `conjugate` is the exception: the generic `inverse` calls it, so it needs a generic version.

[^hide-docs]: A doc comment on a hiding inherent function is required by the checks: `test_vscode.sh` exempts only functions of trait impls, which hover shows with their trait function's doc. Teaching the index to show a hidden generic function's doc comment for its hiding function would need compiler work, which this plan does not make. The "as in" items keep the duplicate short, and the `Cost:` a hiding function states is its own, which is what a reader of that function needs.

[^simd]: Without this change, `Matrix`'s `inverse` on `T<4,4>` would need a reference body that is a whole 4×4 inverse, never compiled to C or run. The portable twins are code twins (a diff with `double` renamed to `float` shows only doc-comment differences), so one generic body serves both. `Mat4d`'s inverse then runs the generic copy, which is today's `inverse4d` code. `Mat4f` hides it, so that AArch64 keeps its NEON form. Keeping `inverse4f` as a wrapper lets `math.cove` name one function on every target.
