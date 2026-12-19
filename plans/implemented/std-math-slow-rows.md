---
depends-on: [std-math]
---

# std::math slow rows — Implementation Plan

## Overview

Several `make bench-compare` rows of `std::math` are below parity against a contender for reasons in std's own code, not because a contender's loop was vectorized across calls: rotation, perspective and slerp, each in `float` and `double`, `Vec4` sincos at `x86-64-v3`, and, at the default flags, Quat to Mat4, Quatd to Mat4d and Mat4 inverse rigid. This plan changes only [lib/std/math.cove](lib/std/math.cove), its tests, its guide page and the records. It replaces the `float` sine kernels with a reduction by π/2 and packed polynomials, adds a two-lane kernel for one or two angles, computes slerp's angle inline, and reshapes `perspective`, `Mat4f::inverse_rigid`, `Quatf::to_mat4` and `Quatd::to_mat4`. The plan starts from `feature/std-math` at fcd0f614 and lands at the end of that chain.

Measured on scratch copies of `lib/std` (`## Addendum: Measurements`), every in-scope row reaches a ratio of 1 or more at both flag sets, with three exceptions, which the user accepted as known gaps (2026-12-19). Perspective in `float` (0.90) and in `double` (0.98) at the default flags trail glam because glibc picks an FMA form of `sincosf`, `sin` and `cos` at run time, which std's inline SSE2 code cannot use. With that run-time choice turned off, std leads (1.04 and 1.19). Quat to Mat4 at the default flags stays at 0.96 against DirectXMath, from two shuffles clang 20 adds for the zero lanes. Accuracy improves everywhere except `double` `sin` and `cos`, whose measured bound moves from 0.796 to 0.804 ulp.

**Budget (hard): 0 lines in `src/`; `lib/std/math.cove` grows by at most 95 code lines (from 1,245 to at most 1,340) and by at most 115 lines in all (from 3,393 to at most 3,508); at most 200 code lines added in its diff**, by the formulas in `## Verification`. The estimate is +81 code lines: about 157 added, 76 removed. Tests, `bench/compare` and documents are outside the budget. If the implementation passes a limit, stop and report rather than trimming by special cases.

---

## Decisions Made by the User

From `.agents/ssot/std-math.md`:

- Decisions 8 and 9: each operation uses the fastest variant known, with parity or better against cglm, glm, DirectXMath and glam per operation; portable code plus SIMD target files where portable code is not at parity.
- Decision 10: the plain names are the accurate functions; `_fast` forms are cheaper and less accurate, and opt-in. Full `double` coverage.
- Decision 19: AArch64's 4×4 `transpose` keeps the portable shuffles.
- Decision 22: the rows below parity for real get this plan.
- Rows where a contender wins only because clang vectorizes its scalar code across the 1,024-call loop are a known gap and out of scope.

The user's answers to this plan's questions, 2026-12-19:

1. The `float` kernels reduce by π/2 in two parts (a 12-bit head and its tail), with Cephes' degree-7 sine and degree-8 cosine as the default polynomials and this plan's degree-5 and degree-6 fit for the `_fast` forms. This replaces decisions 13 and 18.
2. `_sincos_d` evaluates fdlibm's polynomials in Estrin's order, with the documented bound 0.81 ulp. This replaces decision 12's 0.80.
3. Cephes is credited (Stephen L. Moshier, Cephes Math Library, "may be used freely") in a `//` note at the kernel and in `math.cove`'s header comment.
4. Perspective at the default flags (glibc's run-time FMA choice) and Quat to Mat4 at the default flags (0.96, clang's two shuffles) are known gaps, recorded in the ssot and `docs/performance/limits.md`.
5. Quatd to Mat4d (0.772 against glam at the default flags) joins the scope, in the DirectXMath shape `Quatf::to_mat4` gets, measured against the parity target. `Mat4d::inverse_rigid` follows the same shape only if it helps.

---

## Architecture Decisions

### The `float` kernels take `_sincos_d`'s shape: a reduction by π/2, then quadrant selects

`_sincos_f`, a new `_sincos2_f` and `_sincos_fast_f` reduce each angle by the nearest multiple of π/2 and evaluate a sine and a cosine polynomial on [-π/4, π/4]. Then the quadrant swaps them and sets their signs. The precedent is std's own `_sincos_d` ([lib/std/math.cove:1781](lib/std/math.cove#L1781)), which does the same in `double`: quadrant from the rounded quotient's low bits, swap on bit 0, sine sign from bit 1, cosine sign from bit 1 of the quadrant plus 1.[^why-octant]

The rounding uses the existing magic number `ROUNDER_F` (1.5 · 2^23): `t = angle · 2/π + ROUNDER_F` holds the quotient `k` in its low mantissa bits, `t - ROUNDER_F` is `k` as a float, and `(Vec4i)t` gives `k`'s low bits, negative `k` included. π/2 comes in two parts, `PIO2_HI_F = 1.57080078125f` (3217 / 2048, 12 significant bits, so `k · PIO2_HI_F` is exact for |k| < 4,096, angles up to about 6,400) and `PIO2_LO_F = -4.45445510338e-6f` (π/2 minus the head).[^two-part]

| Angle | k | Reduced r | q & 1 (swap) | sine | cosine |
| --- | --- | --- | --- | --- | --- |
| 0.5 | 0 | 0.5 | 0 | S(r) = 0.4794 | C(r) = 0.8776 |
| 2.0 | 1 | 0.4292 | 1 | C(r) = 0.9093 | −S(r) = −0.4161 |
| 3.0 | 2 | −0.1416 | 0 | −S(r) = 0.1411 | −C(r) = −0.9900 |
| −2.0 | −1 | −0.4292 | 1 | −C(r) = −0.9093 | S(r) = −0.4161 |

S and C are the sine and cosine polynomials. The sine's sign is bit 1 of `q`; the cosine's is bit 1 of `q + 1`.

### Sine and cosine are one packed polynomial

Each kernel evaluates the sine and the cosine as one polynomial over twice the lanes: the angle's lanes twice, the first half for the sine and the second for the cosine, with a coefficient vector holding the sine's coefficients in the first half and the cosine's in the second. The lanes hold `base = (r…, 1…)`, and each lane computes `v = base + (base · z) · P(z)` with `z = r²`:

- sine half: `r + r z (s1 + s2 z + s3 z²)`, Cephes' `sinf`, its z³ coefficient 0;
- cosine half: `1 + z (−0.5 + c1 z + c2 z² + c3 z³)`, Cephes' `cosf`.

`P` is evaluated as `(D z + C) z² + (B z + A)` (Estrin's scheme), so two multiply-adds run side by side. The quadrant select then swaps the two halves (one shuffle) under a mask `(q << 31) >> 31`, which is all ones where `q` is odd, and XORs the signs.[^packed]

- `_sincos_f(Vec4f)` packs into `Vec8f32` (`float<8>`), one AVX register or two SSE2 ones. `Vec3f` and `Vec4f` trigonometry call it.
- `_sincos2_f(Vec2f)` packs two angles into one `Vec4f`, `(a0, a1, a0, a1)`. It serves every function that needs one or two angles: `Vec2f` trigonometry, `Mat4f::rotation`, `Quatf::from_axis_angle`, `Mat4f::perspective`, `Mat4f::perspective_gl` and `Quatf::slerp`.[^two-lane]
- `_sincos_fast_f(Vec4f)` is `_sincos_f` with a shorter polynomial: sine `r + r z (s1 + s2 z)` (degree 5), cosine `1 + z (−0.5 + c1 z + c2 z²)` (degree 6), evaluated `(C z + B) z + A`. Its coefficients are a minimax fit on [0, π/4] made for this plan.[^fast-fit]
- `_sincos_fast_d(Vec4d)` takes the same reduction in `double`, with π/2 in one part (`HALF_PI_D`), and the fast polynomials' coefficients as `double` constants. It evaluates the sine and the cosine separately, not packed, since `Vec4d` already fills an AVX register.

`_reflect_f` and `_reflect_d` and the constants only they use are deleted.

### slerp computes its angle in `double`, inline

`Quatf::slerp` drops `acosf`. It computes the angle with the arc cosine of Abramowitz and Stegun 4.4.46, `acos(c) = sqrt(1 − c) · P7(c)`, as DirectXMath's `XMScalarACos` does, but in `double`. In the same `double` square root it computes `1 / sin θ = 1 / sqrt((1 − c)(1 + c))`. It then takes `sin((1 − t)θ)` and `sin(tθ)` from `_sincos2_f`, and returns `self.v · (s.x · inv) + b · (s.y · inv)`.[^slerp-acos]

The arc cosine needs no clamp or negative branch: `c` is at least 0 after the short-path flip, and any `c` at or above 1 has already returned through the `nlerp` branch, since `(1 − c)(1 + c)` is then below `SLERP_NEAR_F²`.

`Quatd::slerp` keeps C's `acos`, since 4.4.46 is not accurate enough for `double`. It changes only the division: `inv = 1 / __builtin_elementwise_sqrt(sin2)` from the existing `(1 − c)(1 + c)`, and two sines from `_sincos_d`, not three.

### Perspective divides in parallel

`perspective` and `perspective_gl`, `float` and `double`, compute `g = c.x / s.x` and `ga = c.x / (s.x · aspect)`, two divisions that do not wait on each other, in place of `g / aspect` after `g`.

### `Mat4f::inverse_rigid` in cglm's shape, `Quatf::to_mat4` and `Quatd::to_mat4` in DirectXMath's

- `Mat4f::inverse_rigid` transposes the matrix with column 3 replaced by `(0, 0, 0, 1)`, using `Mat4f`'s existing `transpose` (the portable AArch64 transpose stays). It forms `t = r[0] · m[3].x + r[1] · m[3].y + r[2] · m[3].z` and returns `(r[0], r[1], r[2], (0, 0, 0, 1) − t)`, as cglm's `glm_inv_tr` does. The result is unchanged: lane 3 of `r[0..2]` is 0, and lane 3 of the last column is 1.
- `Quatf::to_mat4` follows DirectXMath's `XMMatrixRotationQuaternion` ([bench/compare/cxx/third_party/DirectXMath/DirectXMathMatrix.inl:1874](bench/compare/cxx/third_party/DirectXMath/DirectXMathMatrix.inl#L1874)): the diagonal from two shuffles of `q · 2q`, two swizzle products added and subtracted for the off-diagonal terms, and five two-vector shuffles to place them (`## Internal Structure`).
- `Quatd::to_mat4` takes the same shape with `Vec4d` in place of `Vec4f` (user answer 5): 2.75 → 2.00 ns at the default flags against glam's 2.15, 2.02 → 1.66 at `x86-64-v3` against glm's 2.05.
- `Mat4d::inverse_rigid` stays as it is: cglm's shape measured no gain in `double`.[^double-rigid]

### `_sincos_d` evaluates fdlibm's polynomials by Estrin's scheme

`_sincos_d` keeps fdlibm's coefficients and formulas. Only the order of evaluation changes, so `sin_poly` and `cos_poly` have half the dependency chain: `z2 = z · z`, `sin_poly = (S2 + z S3) + z2 ((S4 + z S5) + z2 S6)`, `cos_poly = z ((C1 + z C2) + z2 (C3 + z C4) + (z2 z2)(C5 + z C6))`. The measured bound moves from 0.796 to 0.804 ulp, still within the test's 1 ulp.[^estrin-d]

### Credits

The comment block at [lib/std/math.cove:33](lib/std/math.cove#L33) changes to match what the file now takes from others:

- DirectXMath's MIT notice stays, for slerp's arc cosine coefficients (`XMScalarACos`) and the `to_mat4` shape (`XMMatrixRotationQuaternion`).
- A new paragraph credits the `float` kernels' polynomials (user answer 3): "`_sincos_f`'s and `_sincos2_f`'s polynomials are Cephes' `sinf` and `cosf`, from the Cephes Math Library by Stephen L. Moshier (netlib.org/cephes), whose terms say it may be used freely."
- A `//` note above the Cephes constants repeats the credit in one line: `// Cephes' sinf and cosf on [-π/4, π/4] (Stephen L. Moshier, Cephes Math Library; may be used freely).`

---

## Public API

No declaration is added, removed or renamed in the public API. The doc comments of these declarations change their error and cost text (`## Documentation Impact`): `FloatVector`'s `sin`, `cos`, `sincos`, `sin_fast`, `cos_fast`, `sincos_fast`; `DoubleVector`'s `sin`, `sin_fast`, `cos_fast`; `Quatf::slerp`, `Quatd::slerp`.

Internal declarations (`static`-free, as the existing kernels are):

```cove
inline (Vec4f, Vec4f) _sincos_f(Vec4f angles);        // body replaced
inline (Vec2f, Vec2f) _sincos2_f(Vec2f angles);       // new
inline (Vec4f, Vec4f) _sincos_fast_f(Vec4f angles);   // body replaced
inline (Vec4d, Vec4d) _sincos_fast_d(Vec4d angles);   // body replaced
// deleted: _reflect_f, _reflect_d
```

---

## Internal Structure

New constants, replacing `TWO_PI_F`, `INV_TWO_PI_F`, `PI_F`, `HALF_PI_F`, `TWO_PI_EXCESS_F`, `PI_EXCESS_F` ([lib/std/math.cove:70](lib/std/math.cove#L70)) and `TWO_PI_D`, `INV_TWO_PI_D`, `PI_D` ([lib/std/math.cove:1694](lib/std/math.cove#L1694)); `HALF_PI_D` stays. The `float` names carry the file's `_F` suffix; the `FAST_` constants carry none, since both fast kernels share them:

```cove
static constexpr float TWO_OVER_PI_F = 0.636619772f;       // 2/π
static constexpr float PIO2_HI_F = 1.57080078125f;         // π/2's head, 3217 / 2048: k · PIO2_HI_F is exact for |k| < 2^12
static constexpr float PIO2_LO_F = -4.45445510338e-6f;     // π/2 - PIO2_HI_F, rounded
// Cephes' sinf and cosf on [-π/4, π/4] (Stephen L. Moshier, Cephes Math Library; may be used freely).
static constexpr float SIN1_F = -1.6666654611e-1f;
static constexpr float SIN2_F = 8.3321608736e-3f;
static constexpr float SIN3_F = -1.9515295891e-4f;
static constexpr float COS1_F = 4.166664568298827e-2f;
static constexpr float COS2_F = -1.388731625493765e-3f;
static constexpr float COS3_F = 2.443315711809948e-5f;
// The fast forms' minimax fit on [0, π/4]: sine r + s1 r³ + s2 r⁵, cosine 1 - r²/2 + c1 r⁴ + c2 r⁶.
static constexpr double FAST_SIN1 = -0.16662833806931746;
static constexpr double FAST_SIN2 = 0.008152992341813778;
static constexpr double FAST_COS1 = 0.041661278626438716;
static constexpr double FAST_COS2 = -0.0013652450220911576;
```

The fast constants are `double` so `_sincos_fast_d` keeps their digits; `_sincos_fast_f` writes them as `(float)FAST_SIN1` and so on in its vector literals.

`_sincos2_f`, the two-lane kernel, as measured. `_sincos_f` is the same with `Vec8f32` and `Vec8i32` lanes, `angles` shuffled `0, 1, 2, 3, 0, 1, 2, 3`, `base` from lanes `0–3` of `r` and lanes `12–15` of the ones vector, coefficient vectors of four sine lanes then four cosine lanes, halves swapped by `4, 5, 6, 7, 0, 1, 2, 3`, sign offsets `{ 0, 0, 0, 0, 1, 1, 1, 1 }`, and results from lanes `0–3` and `4–7`:

```cove
inline (Vec2f, Vec2f) _sincos2_f(Vec2f angles) {
    Vec4f a = __builtin_shufflevector(angles, angles, 0, 1, 0, 1);
    Vec4f t = a * TWO_OVER_PI_F + ROUNDER_F;
    Vec4f k = t - ROUNDER_F;
    Vec4f r = (a - k * PIO2_HI_F) - k * PIO2_LO_F;
    Vec4f z = r * r;
    Vec4f base = __builtin_shufflevector(r, (Vec4f){ 1, 1, 1, 1 }, 0, 1, 6, 7);
    Vec4f high = (Vec4f){ 0, 0, COS3_F, COS3_F } * z + (Vec4f){ SIN3_F, SIN3_F, COS2_F, COS2_F };
    Vec4f low = (Vec4f){ SIN2_F, SIN2_F, COS1_F, COS1_F } * z + (Vec4f){ SIN1_F, SIN1_F, -0.5f, -0.5f };
    Vec4f v = base + (base * z) * (high * (z * z) + low);
    Vec4i q = (Vec4i)t;
    Vec4i swap = (q << 31) >> 31;
    Vec4i sign = ((q + (Vec4i){ 0, 0, 1, 1 }) & 2) << 30;
    Vec4f out = (Vec4f)((((Vec4i)v.zwxy & swap) | ((Vec4i)v & ~swap)) ^ sign);

    return out.xy, out.zw;
}
```

`_sincos_fast_f` is `_sincos_f` with `v = base + (base * z) * p` where `p = (C * z + B) * z + A`, `C = { 0 ×4, FAST_COS2 ×4 }`, `B = { FAST_SIN2 ×4, FAST_COS1 ×4 }`, `A = { FAST_SIN1 ×4, -0.5 ×4 }`.

`_sincos_fast_d`, separate polynomials in `Vec4d`:

```cove
    Vec4d t = angles * INV_PIO2 + ROUNDER_D;
    Vec4d k = t - ROUNDER_D;
    Vec4d r = angles - k * HALF_PI_D;
    Vec4d z = r * r;
    Vec4d sine = (FAST_SIN2 * z + FAST_SIN1) * (z * r) + r;
    Vec4d cosine = ((FAST_COS2 * z + FAST_COS1) * z - 0.5) * z + 1;
    // then _sincos_d's select: quadrant = (Vec4i64)t & 3, swap, sine_sign, cosine_sign
```

`Quatf::slerp`, after the existing short-path flip:

```cove
        float sin2 = (1 - c) * (1 + c);
        if (sin2 < SLERP_NEAR_F * SLERP_NEAR_F) {
            return self.nlerp(other, t);
        }

        // acos(c) = sqrt(1 - c) P7(c), Abramowitz and Stegun 4.4.46 (DirectXMath's XMScalarACos), in double.
        double cd = c;
        Vec2d roots = __builtin_elementwise_sqrt((Vec2d){ 1 - cd, (1 - cd) * (1 + cd) });
        double c2 = cd * cd;
        double p = ((-0.0012624911 * cd + 0.0066700901) * c2 + (-0.0170881256 * cd + 0.0308918810)) * (c2 * c2)
            + ((-0.0501743046 * cd + 0.0889789874) * c2 + (-0.2145988016 * cd + 1.5707963050));
        float angle = (float)(p * roots.x);
        float inv = (float)(1 / roots.y);    // 1 / sin(angle)
        Vec2f s, _ = _sincos2_f((Vec2f){ (1 - t) * angle, t * angle });

        return (Quatf){ self.v * (s.x * inv) + b * (s.y * inv) };
```

`Quatf::to_mat4` (the shuffles' lane 4 is `zero`'s lane 0, or the second vector's first lane in general):

```cove
        Vec4f q = self.v;
        Vec4f q2 = q + q;
        Vec4f sq = q * q2;
        Vec4f zero = {};
        Vec4f diag = (Vec4f){ 1, 1, 1, 0 } - __builtin_shufflevector(sq, zero, 1, 0, 0, 4)
            - __builtin_shufflevector(sq, zero, 2, 2, 1, 4);    // 1 - 2yy - 2zz, 1 - 2xx - 2zz, 1 - 2xx - 2yy, 0
        Vec4f v0 = q.xxyw * q2.zyzw;
        Vec4f v1 = q.wwww * q2.yzxw;
        Vec4f sum = v0 + v1;    // 2xz + 2wy, 2xy + 2wz, 2yz + 2wx, …
        Vec4f diff = v0 - v1;   // 2xz - 2wy, 2xy - 2wz, 2yz - 2wx, …
        Vec4f p = __builtin_shufflevector(sum, diff, 1, 2, 4, 5);
        Vec4f u = __builtin_shufflevector(sum, diff, 0, 6, 0, 6);
        Vec4f c0 = __builtin_shufflevector(diag, p, 0, 4, 6, 3);
        Vec4f c1 = __builtin_shufflevector(diag, p, 7, 1, 5, 3);
        Vec4f c2 = __builtin_shufflevector(u, diag, 0, 1, 6, 7);

        return (Mat4f){ c0, c1, c2, { 0, 0, 0, 1 } };
```

`Quatd::to_mat4` is the same code with `Vec4d` for `Vec4f` and `Mat4d` for `Mat4f`; the shuffle indices are the same.

The columns must be locals: a brace list whose items are `__builtin_shufflevector` calls makes Cove warn that it cannot tell which member each item fills.

---

## Ordered Implementation Steps

1. **Branch.** Create the worktree `.worktrees/std-math-slow-rows` on `feature/std-math-slow-rows` from the tip of the chain that holds `feature/std-math` (fcd0f614 or later; `~/.claude/skills/_shared/worktree.md`), and build `make PROFILE=release` there. Check: `grep -n '_reflect_f' lib/std/math.cove` finds line 106.
2. **Constants and credits.** In `lib/std/math.cove`, replace the six `float` reduction constants (lines 70–75) with `TWO_OVER_PI_F`, `PIO2_HI_F`, `PIO2_LO_F`, the six Cephes constants and the four `FAST_` constants of `## Internal Structure`. Delete `TWO_PI_D`, `INV_TWO_PI_D` and `PI_D` (lines 1694–1696). Rewrite the credit block at line 33 as `### Credits` says. In the imports (lines 55 and 59), add `Vec8f32, Vec8i32` to `std::types::vector`'s list and drop `acosf` from `std::libc::math`'s. Check, after step 4: `grep -n 'TWO_PI\|PI_EXCESS\|\bPI_F\b\|HALF_PI_F' lib/std/math.cove` finds nothing.
3. **`float` kernels.** Delete `_reflect_f` and its doc comment (lines 88–114). Replace the bodies of `_sincos_f` and `_sincos_fast_f`, and add `_sincos2_f` between them, as `## Internal Structure` shows. Give `_sincos2_f` a doc comment in the layout of `_sincos_f`'s (description, `Parameters:`, `Returns:`, `Cost:`). Rewrite the three doc comments: the reduction by π/2 in two parts, the Cephes polynomials or the fit, the error measured in step 9, and the angle range. The range is "each below 2^12 · π/2 (about 6,400) in size for the stated error; larger angles lose accuracy as `k · PIO2_HI_F` stops being exact, and angles of 2^22 · π/2 or more are not reduced".
4. **`double` fast kernel.** Delete `_reflect_d` and its doc comment (lines 1820–1840). Replace `_sincos_fast_d`'s body as `## Internal Structure` shows, with `_sincos_d`'s select lines. Rewrite its doc comment: the same reduction and fit as `_sincos_fast_f`, in `double` lanes, with its own measured error. Check: `grep -n '_reflect' lib/std/math.cove` finds nothing.
5. **`_sincos_d`.** Replace the two polynomial lines (1802 and 1806) with the Estrin forms of `### _sincos_d evaluates fdlibm's polynomials by Estrin's scheme`, adding `Vec4d z2 = z * z;` before them. Change the doc comment's bound to step 9's measurement (0.81 ulp expected).
6. **Call sites.**
    - `Vec2f`'s `sin`, `cos` and `sincos` (lines 515–530) call `_sincos2_f(*self)`. The `_fast` forms keep `_sincos_fast_f`.
    - `Mat4f::rotation` (line 1084) and `Quatf::from_axis_angle` (line 1450) take `Vec2f s, Vec2f c = _sincos2_f((Vec2f){ angle })` (or `0.5f * angle`) and keep reading `s.x` and `c.x`.
    - `Mat4f::perspective` and `perspective_gl` (lines 1150, 1174) take `_sincos2_f((Vec2f){ 0.5f * fov_y })` and compute `g` and `ga` as `### Perspective divides in parallel` says. `Mat4d::perspective` and `perspective_gl` (lines 2855, 2879) compute `g` and `ga` the same way and keep `_sincos_d`.
    - `Quatf::slerp` (line 1572) takes the body of `## Internal Structure`.
    - `Quatd::slerp` (line 3276) computes `double sin2 = (1 - c) * (1 + c);` once, uses it in the `nlerp` test, computes `double inv = 1 / __builtin_elementwise_sqrt(sin2);`, the square root the file uses everywhere, takes `Vec4d s, _ = _sincos_d((Vec4d){ (1 - t) * angle, t * angle });` and returns `self.v * (s.x * inv) + b * (s.y * inv)`.

    Update each changed function's `Cost:` text (slerp: "a dot product, a degree-7 arc cosine and a square root of two lanes in `double`, one two-lane sine evaluation and two multiply-adds of `Vec4f`"). Check: `grep -n 'acosf\|_sincos_f((Vec4f){ \(angle\|0.5f\)' lib/std/math.cove` finds nothing.
7. **Matrices.** Replace `Mat4f::inverse_rigid`'s body (line 1265), `Quatf::to_mat4`'s body (line 1657) and `Quatd::to_mat4`'s body (line 3362) as `### Mat4f::inverse_rigid in cglm's shape, Quatf::to_mat4 and Quatd::to_mat4 in DirectXMath's` and `## Internal Structure` say. `Mat4d::inverse_rigid` (line 2969) does not change. Each `to_mat4`'s comment names the diagonal and the off-diagonal sums, not the old signs' lane 3. Check: `python3 tools/style_check.py lib/std/math.cove` prints nothing.
8. **Tests** in `tests/std/source/math_test.cove`, the cases of `## Expected Behaviour`:
    - `the_float_kernels_match_libm` (line 570) draws half its cases from [-4π, 4π] and half from [-1000, 1000]. It checks `_sincos_f` within 1e-7, `_sincos2_f` on lanes `x.xy` and `x.zw` within 1e-7 and equal to `_sincos_f`'s lanes, and `_sincos_fast_f` within 1.1e-6 for both sine and cosine.
    - `sin_and_cos_of_known_angles`: bound 1e-7.
    - `the_fast_forms_are_within_their_error` (line 617): bounds 1.2e-6 from `sin` and `cos`.
    - `the_fast_double_kernel_is_within_its_error` (line 1139): angles in [-1000, 1000], bounds 1e-6 (sine) and 1e-7 (cosine).
    - `slerp_matches_a_double_slerp` (line 538): bound 3e-7. A new case `slerp_just_past_the_nlerp_threshold` checks pairs whose `(1 − c)(1 + c)` lies between `SLERP_NEAR_F²` and four times that, against `slerp_reference`, within 3e-7.
    - The `Quatd` slerp case keeps 1e-15.
    - A new case `quatd_to_mat4_has_an_exact_last_row_and_column`, and its `Quatf` twin, checks that lane 3 of columns 0–2 is exactly 0 and column 3 is exactly `(0, 0, 0, 1)` for random unit quaternions.

    Check: `cove test --filter math` in `tests/std`, debug and then `--release`, passes; one run at a time.
9. **Accuracy figures.** Measure, as the earlier plan's numbers were measured (a scratch file of 20,000,000 random angles against `sin` and `cos` in `double`, and against `sinl` and `cosl` for `_sincos_d`), at `-O2` and at `-O2 -march=x86-64-v3`: `_sincos_f` and `_sincos2_f` in [-4π, 4π] and [-1000, 1000]; `_sincos_fast_f` and `_sincos_fast_d` in [-1000, 1000]; `_sincos_d` as its test does; `Quatf::slerp` and `Quatd::slerp` against their references. Put the larger figure of the two flag sets into each doc comment and into `docs/std/math.md`. Figures above the test bounds of step 8 are a finding to stop on.
10. **Generated code.** Emit a scratch file calling `_sincos_f`, `_sincos2_f`, `_sincos_fast_f`, `Mat4f::perspective`, `Quatf::slerp`, `Quatf::to_mat4` and `Quatd::to_mat4` in functions of their own (`cove emit`), compile with clang 20 `-O2 -S`, `-O2 -march=x86-64-v3 -S` and `-O2 --target=aarch64-linux-gnu -S`. Check that there is no libm call (no `acosf`, no `sinf`), no stack spill in a `float` function, and that the select uses `blendvps` at `x86-64-v3`. Record the instruction counts in the plan's implementation notes.
11. **Benchmark.** Run the math rows only, alone on the machine, with the wrapper of `## Verification`, and paste the math tables into `docs/performance/results.md` in place of the math rows, updating its header line on the math run's date. Record every row still below 1 in the implementation notes with its ratio. If a row this plan targets is below 1 for a cause other than the three named in `## Overview`, stop and report.
12. **Documents** (`## Documentation Impact`), then `make PROFILE=release api-docs`.
13. **Decisions file** (`## Documentation Impact`).
14. **Full run.** `make test` through the guard, never directly, alone on the machine; then `make docs`.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `lib/std/math.cove` |
| Modify | `tests/std/source/math_test.cove` |
| Modify | `bench/compare/source/math_test.cove` (the comment of `SINCOS_TOLERANCE`, line 936: "the degree-5 and degree-6 polynomials") |
| Modify | `docs/std/math.md` |
| Modify | `docs/performance/results.md` |
| Modify | `docs/performance/limits.md` |
| Modify | `docs/api/std/math.md` (written by `make api-docs`) |
| Modify | `.agents/ssot/std-math.md` |

---

## Expected Behaviour

All unit-testable in `tests/std/source/math_test.cove` unless marked.

| Case | Expected |
| --- | --- |
| `_sincos_f` on 0.5, 2.0, 3.0, −2.0 | sine 0.4794, 0.9093, 0.1411, −0.9093; cosine 0.8776, −0.4161, −0.9900, −0.4161; each within 1e-7 of `sin` and `cos` |
| `_sincos_f`, random angles in [-4π, 4π] and [-1000, 1000] | within 1e-7 of `sin` and `cos` (measured 9.4e-8 at `-O2`, 7.7e-8 with FMA) |
| `_sincos2_f((Vec2f){ a, b })` | equal to lanes 0 and 1 of `_sincos_f((Vec4f){ a, b, … })`, both within 1e-7 |
| `x.sin()` for x = 0, π/6, π/2, π | 0, 0.5, 1, 0 within 1e-7 |
| `_sincos_fast_f`, random angles in [-1000, 1000] | within 1.1e-6 of `sin` and `cos` (measured 1.0e-6 for both, at both flag sets) |
| `v.sin_fast()` against `v.sin()` | within 1.2e-6 |
| `_sincos_fast_d`, random angles in [-1000, 1000] | sine within 1e-6, cosine within 1e-7 (the fit's errors, 9.4e-7 and 6.7e-8) |
| `_sincos_d`, the existing cases | within 1 ulp of `sinl` and `cosl` (measured up to 0.804 ulp) |
| `a.slerp(b, t)`, random unit pairs, t = 0 … 1 | within 3e-7 of the `double` reference (measured 2.4e-7 at `-O2`, 2.1e-7 with FMA) |
| `a.slerp(b, t)` with `(1 − c)(1 + c)` just above `SLERP_NEAR_F²` | within 3e-7 of the reference |
| `a.slerp(flipped, t)` with `flipped` = −`b` | as today: the short path, within 1e-6 of `a.slerp(b, t)` |
| `Quatd` slerp, random pairs | within 1e-15 of the `long double` reference |
| `Mat4f::perspective(fov, aspect, n, f)` | the existing cases pass; `[0][0]` equals `[1][1] / aspect` within float rounding |
| `m.inverse_rigid()` of a translation | exactly the opposite translation (existing case) |
| `r.inverse_rigid()` of a rotation | within 1e-6 of `r.inverse()` (existing case) |
| `q.to_mat4() * (v, 1)` | within 1e-6 of `q.rotate(v)` (existing case) |
| `Quatd` `q.to_mat4() * (v, 1)` | within 1e-15 of `q.rotate(v)` (existing case, line 981) |
| `Quatd` `q.to_mat4()` lane 3 of columns 0–2 and column 3 | exactly 0 and `(0, 0, 0, 1)` (new case `quatd_to_mat4_has_an_exact_last_row_and_column`; the same case for `Quatf`) |
| Benchmark ratios (manual, step 11) | every in-scope row ≥ 1 at both flag sets, Quatd to Mat4d included, except perspective `float` and `double` and Quat to Mat4 at the default flags |

---

## Verification

1. **Size:** `grep -cvE '^\s*($|//|/\*\*|\*)' lib/std/math.cove` gives at most 1,340 (base 1,245); `wc -l < lib/std/math.cove` gives at most 3,508 (base 3,393); `git diff -U0 feature/std-math -- lib/std | grep '^+[^+]' | grep -vE '^\+\s*($|//|/\*\*|\*)' | wc -l` gives at most 200; `git diff --stat feature/std-math -- src` is empty.
2. **Style and docs:** `python3 tools/style_check.py` finds nothing in `lib/`; `make PROFILE=release api-docs` leaves `docs/api/` as `python3 tools/docs/gen_api.py --check` expects; no public doc comment names `_sincos_f`, `_sincos2_f`, `_sincos_fast_f`, `_sincos_d` or `_sincos_fast_d`.
3. **Tests:** step 8's targeted runs, then `make test` through the guard. It runs the math tests in every std configuration, the AArch64 and RISC-V 64 QEMU runs included, which check that the packed kernels and the select are correct where `float<8>` is two Neon registers.
4. **Generated code:** step 10's checks.
5. **Benchmarks, math rows only.** `bench/compare/run.py` has no filter, so run it through a wrapper that adds `--filter math` to each `cove test` call, with the arguments `make bench-compare` passes (Makefile line 247) and the environment `bench/CLAUDE.md` lists: cglm 0.9.6 and glm 1.0.1 from `make bench-deps`, Zig, `LLVM22_CONFIG`:

    ```text
    import importlib.util, sys
    spec = importlib.util.spec_from_file_location("run", "<worktree>/bench/compare/run.py")
    run = importlib.util.module_from_spec(spec); spec.loader.exec_module(run)
    original = run.run_cove
    run.run_cove = lambda cove, args, project=run.HERE, env=None: original(cove, [args[0], "--filter", "math", *args[1:]], project, env)
    sys.argv = ["run.py", "<worktree>/build/release/cove", "/usr/lib/llvm-20/bin/clang++", "<worktree>/build/compare-clang22/release/cove"]
    run.main()
    ```

    Run `make bench-deps` and build `build/compare-clang22` first, as the Makefile's `bench-compare` target does (line 246).
6. **Site:** `make docs` builds with `--strict`.

---

## Documentation Impact

- **`lib/std/math.cove` doc comments:**
    - `FloatVector`'s `sin` (line 379): "at most 1e-7 from the true value for angles up to about 6,400 in size", with step 9's figure. Its cost: "a reduction by π/2 and one packed polynomial for the sine and cosine together, so `sin`, `cos` and `sincos` cost the same", with step 11's times.
    - `sin_fast` and `cos_fast` (lines 415, 428): "a degree-5 sine and degree-6 cosine polynomial, at most 1.0e-6 from the true value", with step 11's times, and no "two thirds" claim unless step 11 measures it.
    - `DoubleVector`'s `sin` (line 2078): the 0.81 ulp bound. `sin_fast` and `cos_fast` (lines 2116, 2130): "the `float` fast polynomials in `double` lanes", with their own errors.
    - `Quatf::slerp` (line 1558): the new error and cost. `Quatd::slerp` (line 3262): step 9's error; today's text says 3.6e-16, and the test bound is 1e-15.
- **`docs/std/math.md`:**
    - Fast forms table (lines 153 and 155): `slerp`, `Quatf`, and `slerp`, `Quatd`, take step 9's figures.
    - Sine and cosine table (lines 167–170): `float` "Cephes', degree 7 and 8 after a reduction by π/2 | at most 1e-7 up to about 6,400 | step 11's ns"; `float` fast "a minimax fit, degree 5 and 6 | 1.0e-6"; `double` "at most 0.81 ulp"; `double` fast "the `float` fast polynomials in `double` lanes | sine 9.4e-7, cosine 6.7e-8", each with step 9's and 11's figures.
    - Line 173: replace "error grows … to 3.5e-6 in [-100, 100]" with the range of the `float` kernels.
    - How it works, sine and cosine (line 182): "reduce each lane by the nearest multiple of π/2, rounded with a magic number so SSE2 needs no rounding instruction, with π/2 in two parts; evaluate the sine and the cosine as one polynomial over twice the lanes; the quadrant swaps them and sets their signs. One evaluation gives up to four lanes; one or two angles take a two-lane form in one register."
    - The `slerp` bullet (line 184): "takes its angle from a degree-7 arc cosine computed in `double` (`Quatd` from C's `acos`)".
- **`docs/performance/limits.md`:** after the math bullet (line 57), add: "glibc picks an FMA form of `sinf`, `cosf`, `sincosf`, `sin` and `cos` at run time on a processor that has FMA, so glam and cglm, which call them, get FMA in the default-flag build, where std's inline code is SSE2. That decides the default-flag Perspective rows: with the choice turned off (`GLIBC_TUNABLES=glibc.cpu.hwcaps=-AVX2,-FMA,-FMA4,-AVX`), std leads them."
- **`docs/performance/results.md`:** step 11's math tables.
- **`.agents/ssot/std-math.md`** (line numbers at fcd0f614):
    - Decision 12 (line 46) becomes: "`double` sine and cosine by default are the fdlibm polynomial, evaluated in Estrin's order, of at most 0.81 ulp, its doc comment stating the bound (0.80 before 2026-12-19, in Horner's order)."
    - Decision 13 (line 48) becomes: "`float` sine and cosine reduce by π/2 and take Cephes' degree-7 sine and degree-8 cosine as the default; `sin_fast`, `cos_fast` and `sincos_fast` take a degree-5 and degree-6 minimax fit after the same reduction, documented with its error and speed (2026-12-19, replacing the degree-11 and degree-7 DirectXMath polynomials)."
    - Decision 18 (line 61) becomes: "The `float` kernels reduce in two parts, π/2 as a 12-bit head and its tail, so `k` times the head is exact (2026-12-19, replacing the two-part reduction by 2π and reflection by π, 2.0e-7 in [-4π, 4π], where one part erred 4.8e-7)."
    - Add, under the 2026-12-19 decisions: "23. Cephes is credited in `math.cove`'s header comment and at the kernel's constants. 24. Quatd to Mat4d is in plan `std-math-slow-rows`'s scope, in DirectXMath's shape."
    - Plan choices: the sine kernels line (line 87) and the two-part reduction line (line 97) become "plan `std-math-slow-rows` (date): the `float` kernels evaluate Cephes' polynomials packed, sine and cosine in one vector, by Estrin's scheme; `_sincos2_f` serves one or two angles in one `Vec4f`; the fast kernels take the fit in `double` too; `Quatf::slerp` takes A&S 4.4.46 in `double`; `Mat4f::inverse_rigid` in cglm's shape, `Quatf::to_mat4` and `Quatd::to_mat4` in DirectXMath's; `Mat4d::inverse_rigid` unchanged, the new shape measuring no gain".
    - Known gaps (line 106): drop "one angle of trig …", "slerp trails …", "`Vec4` sincos at `x86-64-v3` …" and "Quat to Mat4 … Mat4 inverse rigid …". Add (user answer 4): "Perspective in `float` and `double` at the default flags trails glam because glibc picks FMA forms of `sincosf`, `sin` and `cos` at run time; Quat to Mat4 at the default flags trails DirectXMath (0.96 measured) by the two shuffles clang 20 adds for the zero lanes."
- `docs/api/std/math.md` by `make api-docs`; no page is edited by hand.
- The spec, the tour, `docs/from-c.md`, the README and `docs/rationale/` do not describe the kernels and do not change.

---

## Potential Challenges

- **`float<8>` on SSE2 is two registers.** The Vec4 kernel then computes eight lanes in two halves; the measurement shows it still beats DirectXMath (0.90 against 1.33 ns). Do not add an SSE2-only form.
- **`sin` alone no longer drops the cosine.** The packed polynomial computes both, so `sin()` costs what `sincos()` does (measured 0.90 ns, about what the old degree-11 `sin` took). The doc comment says so.
- **Clang folds and-masks into shuffles.** Writing `to_mat4`'s lane clears as an `and` with a constant mask gave the same code; keep the shuffles.
- **QEMU's `float<8>`.** On AArch64 and RISC-V 64, `Vec8f32` is two registers or a scalable vector; step 14's QEMU runs check the results. Timing there is out of scope (decision 16).
- **Noise.** WSL2 rows vary by a few percent; judge a row by its best of three runs and the spread the table prints, and re-run a row near 1 alone before recording it.

---

## Critical Files

- [lib/std/math.cove:1781](lib/std/math.cove#L1781), `_sincos_d`: the precedent for the reduction and the selects.
- [lib/std/math.cove:134](lib/std/math.cove#L134), `_sincos_f`, and its callers at lines 515–746, 1084, 1150, 1174, 1450, 1588.
- [tests/std/source/math_test.cove:570](tests/std/source/math_test.cove#L570), the kernel tests.
- [bench/compare/source/math_test.cove:1025](bench/compare/source/math_test.cove#L1025), the sincos rows and their tolerances.
- [bench/compare/cxx/third_party/DirectXMath/DirectXMathMisc.inl:2452](bench/compare/cxx/third_party/DirectXMath/DirectXMathMisc.inl#L2452), `XMScalarACos`, the arc cosine's coefficients.
- [bench/compare/cxx/third_party/DirectXMath/DirectXMathMatrix.inl:1874](bench/compare/cxx/third_party/DirectXMath/DirectXMathMatrix.inl#L1874), `XMMatrixRotationQuaternion`.
- [plans/implemented/std-math.md](plans/implemented/std-math.md), its Implementation Notes: the earlier rows below parity and how they were measured.
- [docs/conventions.md](docs/conventions.md), the doc comment layouts.

---

## Non-Goals

- **Run-time dispatch to FMA code** (an IFUNC, as glibc does) for the default-flag build. std is inline vector code compiled for the build's flags; a program wanting FMA builds with `-march`. The default-flag perspective rows stay a known gap.
- **Changes to the benchmark loops** (for example, a dependency between calls so contenders cannot vectorize across them, or a single-call latency work). That would be a separate proposal to the user; this plan changes only the `SINCOS_TOLERANCE` comment.
- **An inline arc cosine for `Quatd`.** 4.4.46 is accurate to about 2e-8, far from `double`; the row is at parity with C's `acos`.
- **Rows outside the brief**, such as those that vectorize across calls.
- **`Mat4d::inverse_rigid`**, whose cglm shape measured no gain.
- **A `double` two-lane kernel.** A `Vec2d` copy of `_sincos_d` for one or two angles measured no gain (perspective in double 8.71 against 8.75 ns), so it is not added.

---

## Addendum: Measurements

Probe: `cove emit` of a scratch file with one loop per work over the benchmark's inputs (1,024 calls a pass), compiled with clang 20 `-O2` and std's flags, linked with cglm, DirectXMath, glm and glam's `libcompare_rust.a` from `bench/compare`. Each figure is the best of 21 × 200 passes over two or three runs, in ns per call, on the Ryzen 9 7900 under WSL2, 2026-12-19. "Before" is `feature/std-math` at 2b2d10c1, whose `lib/std/math.cove` fcd0f614 keeps unchanged; "after" is the plan's design. The ratio is the best contender's time over std's.

| Work | Flags | Before | After | Best contender | Ratio after |
| --- | --- | --- | --- | --- | --- |
| rotation | default | 9.3 | 7.06 | glam 7.22 | 1.02 |
| rotation | v3 | 6.2 | 4.69 | DirectXMath 5.47 | 1.17 |
| perspective | default | 6.3 | 4.25 | glam 3.81 | 0.90 |
| perspective | v3 | 4.4 | 2.92 | DirectXMath 3.37 | 1.15 |
| slerp | default | 13.6 | 10.04 | cglm 11.31 | 1.13 |
| slerp | v3 | 12.3 | 8.13 | glam 10.71 | 1.32 |
| Vec4 sincos | default | 1.19 | 0.90 | DirectXMath 1.33 | 1.48 |
| Vec4 sincos | v3 | 0.75 | 0.46 | DirectXMath 0.58 | 1.26 |
| Vec4 sincos_fast | default | 0.86 | 0.82 | DirectXMath 0.98 | 1.20 |
| Vec4 sincos_fast | v3 | 0.52 | 0.38 | DirectXMath 0.45 | 1.18 |
| Quat to Mat4 | default | 1.77 | 1.71 | DirectXMath 1.65 | 0.96 |
| Quat to Mat4 | v3 | 1.54 | 1.47 | DirectXMath 1.57 | 1.07 |
| Mat4 inverse rigid | default | 1.86 | 1.17 | cglm 1.36 | 1.16 |
| Mat4 inverse rigid | v3 | 1.33 | 0.89 | cglm 0.99 | 1.11 |
| rotation, double | default | 11.2 | 9.71 | glam 10.36 | 1.07 |
| rotation, double | v3 | – | 9.0 | glam 10.47 | 1.16 |
| perspective, double | default | 9.6 | 8.75 | glam 8.61 | 0.98 |
| perspective, double | v3 | – | 7.5 | glam 8.7 | 1.16 |
| slerp, double | default | 26.2 | 21.71 | glm SIMD 22.06 | 1.02 |
| slerp, double | v3 | – | 15.85 | glam 22.0 | 1.39 |
| Quatd to Mat4d | default | 2.75 | 2.00 | glam 2.15 | 1.08 |
| Quatd to Mat4d | v3 | 2.02 | 1.66 | glm 2.05 | 1.23 |
| Mat4d inverse rigid (no contender row) | default | 1.65 | 1.66 (cglm shape, not adopted) | – | – |
| Mat4d inverse rigid (no contender row) | v3 | 1.57 | 1.58 (cglm shape, not adopted) | – | – |

The default-flag rows with glibc's FMA forms turned off (`GLIBC_TUNABLES=glibc.cpu.hwcaps=-AVX2,-FMA,-FMA4,-AVX`): perspective std 4.23 against glam 4.39 (1.04); perspective in double std 8.75 against glam 10.41 (1.19).

Where each gain comes from, by the variants measured one after another:

| Change | Effect |
| --- | --- |
| π/2 reduction with Cephes polynomials, separate | Vec4 sincos 1.19 → 0.89 (default), 0.75 → 0.66 (v3); error 2.0e-7 → 7.8e-8 |
| Packed polynomial, `_sincos2_f` for one or two angles | rotation 7.3 → 7.4 (default), 5.07 → 4.84 (v3); perspective 5.13 → 4.40, 4.12 → 2.9; Vec4 sincos at v3 0.66 → 0.46 |
| Estrin's scheme in the packed kernels | rotation 7.06, 4.69; perspective 4.25 |
| slerp: arc cosine inline, divide by `sqrt((1 − c)(1 + c))` | 12.5 → 10.04 (default), 10.8 → 8.13 (v3); in `float` it was 8.56 and 6.6 but 3.5e-7 off, so `double` |
| Parallel divisions in perspective | perspective in double 9.6 → 8.7 with the Estrin `_sincos_d` |
| cglm-shaped `inverse_rigid` | 1.86 → 1.17, 1.33 → 0.89 |
| DirectXMath-shaped `to_mat4` | 1.77 → 1.71, 1.54 → 1.47 |
| Estrin in `_sincos_d` | rotation in double 10.16 → 9.71, slerp in double 22.4 → 21.7 (default) |

Accuracy, maximum absolute error over 20,000,000 random angles (kernels) or the test's pairs (slerp), `-O2` / `-O2 -march=x86-64-v3`:

| Function | Range | Before | After |
| --- | --- | --- | --- |
| `_sincos_f` | [-4π, 4π] | 1.7e-7 / 2.0e-7 | ≤ 9.4e-8 / ≤ 7.7e-8 |
| `_sincos_f` | [-100, 100] | 3.4e-6 / – | ≤ 9.4e-8 / ≤ 7.7e-8 |
| `_sincos_f` | [-1000, 1000] | – / 1.66e-7 | ≤ 9.4e-8 / ≤ 7.7e-8 |
| `_sincos_fast_f` | [-4π, 4π] | sine 1.64e-6, cosine 9.39e-6 | 1.0e-6 / 9.9e-7 |
| `_sincos_fast_f` | [-1000, 1000] | 3.0e-5 / 1.6e-6 (sine) | 1.0e-6 / 9.9e-7 |
| `_sincos_d` | test cases | 0.796 ulp | 0.804 ulp |
| `Quatf::slerp` | test pairs | 2.5e-7 / 2.3e-7 | 2.4e-7 / 2.1e-7 |
| perspective's cotangent, relative | fov 0.005 … 3.1 | 5.5e-6 | 2.0e-7 |

`_sincos_fast_d` was not measured in the new form; the fit's own errors are 9.39e-7 (sine) and 6.70e-8 (cosine), which step 9 checks.

---

## Notes

[^why-octant]: The old kernel reduced by 2π, reflected by π into [-π/2, π/2] and evaluated DirectXMath's degree-11 and degree-10 polynomials there. The reflection costs a copysign, a subtract, a compare and a select per lane; the larger interval needs the higher degree. Reducing by π/2 leaves [-π/4, π/4], where Cephes' degree-7 sine and degree-8 cosine reach float precision, and the quadrant select replaces the reflection. Measured on Vec4 sincos at the default flags: 1.19 → 0.89 ns from this change alone, with the error falling from 2.0e-7 to 7.8e-8.

[^two-part]: The 2026-12-19 decision kept the two-part reduction because one part gave 4.8e-7 in [-4π, 4π]. The π/2 reduction keeps two parts for the same reason: `angle − k · π/2` with π/2 in one float part loses `k · 4.4e-8` to π/2's rounding. A head of 12 significant bits makes `k · PIO2_HI_F` exact without FMA for |k| < 4,096; the tail's own rounding adds about `k · 2e-13`, which stays below 1e-9 in that range. At `x86-64-v3` clang contracts the reduction into FMAs, which are exact anyway. Measured: at most 9.4e-8 up to [-1000, 1000] at both flag sets, where the old kernel reached 3.4e-6 in [-100, 100] at `-O2`.

[^packed]: Separate sine and cosine polynomials in `Vec4f` lanes (measured first) gave Vec4 sincos 0.66 ns at `x86-64-v3`, still below DirectXMath's 0.58, because the benchmark loop is bound by the latency and count of floating-point operations per call. Packing both into one `float<8>` halves the vector operations at AVX width: 0.46 ns. The mask `(q << 31) >> 31` is a sign splat, which clang lowers to `blendvps` at SSE4.1 and above; `-(q & 1)` gave `and`, `andnot` and `or`. Estrin's scheme replaced Horner's for the packed polynomial because the loop is latency-bound: rotation 7.4 → 7.06 ns and perspective 4.40 → 4.25 ns at the default flags.

[^two-lane]: The caller's proposal was a scalar sine and cosine path for single angles. A two-lane packed kernel does the same work in one 128-bit register, sine and cosine together, and serves slerp's two angles too, so one kernel covers every one- and two-angle caller. Before it, every such caller ran the four-lane kernel for one or two lanes, which is the cause the earlier plan's notes give for the rotation and perspective rows.

[^fast-fit]: The fast kernels must stay cheaper than the accurate ones, which now cost what the old fast ones did (0.90 against 0.86 ns at the default flags). On [-π/4, π/4] a degree-5 sine and degree-6 cosine reach about 1e-6, inside the old fast bounds (1.7e-6 and 9.4e-6). The coefficients are a Remez fit made for this plan, in Python with exact arithmetic: sine absolute error 9.39e-7, cosine 6.70e-8 with `1 − r²/2` fixed. A degree-4 cosine reached only 1.23e-5, past the old bound, so it was rejected. Measured packed in `float<8>`: 0.82 ns at the default flags and 0.38 at `x86-64-v3`, against DirectXMath's estimate at 0.98 and 0.45; the error is 1.0e-6 for both sine and cosine, from float rounding. Moving `_sincos_fast_d` to the same reduction lets `_reflect_d` go too, so std has one reduction scheme.

[^slerp-acos]: The old slerp called `acosf` (glibc's is not dispatched to FMA and takes about 4 ns), then ran the four-lane kernel for three angles and divided by the third. 4.4.46's polynomial has an absolute error of 2e-8 on [0, 1]. Computed in `float` it made slerp's error 3.5e-7, over the documented 2.7e-7, so it is computed in `double`: one `sqrtpd` for both roots, and the error is 2.4e-7, below the old 2.5e-7. Dividing by `sqrt((1 − c)(1 + c))` instead of a computed sine of the angle removes the third angle from the kernel, so `_sincos2_f` suffices. The error in the angle barely moves the result when the angle is small, since the result there is close to `(1 − t) a + t b`.

[^double-rigid]: `double` is a per-type twin of every `float` declaration (plan choice of `std-math`), which is about which functions exist, not the bodies; the 4×4 inverse already differs by target. `Mat4d::inverse_rigid` in cglm's shape took 1.66 ns at the default flags and 1.58 at `x86-64-v3`, against 1.65 and 1.57 for today's `Mat3d` transpose, so the simpler choice is to leave it. The bench has no Mat4d inverse rigid row, so no contender sets a target there.

[^estrin-d]: Horner's form makes each polynomial a chain of six dependent multiply-adds; Estrin's makes it three, with independent pairs. The polynomial's coefficients and fdlibm's tail terms are unchanged, but the rounding order differs, which moved the largest error over the test's angles from 0.796 to 0.804 ulp. Without this change slerp in double at the default flags measured 22.37 against glm SIMD's 22.29 ns (0.996), and rotation in double 10.16.

---

## Implementation Notes

Branch `feature/std-math-slow-rows` from af976c54 (the tip of `feature/typedef-instance-static-calls`, whose
`lib/std/math.cove` is fcd0f614's: 3,393 lines, 1,245 code lines, as the plan's base). No drift: every line the plan
names held what it says.

### Size

`lib/std/math.cove`, after the audits' fixes: 1,310 code lines (+65, budget 1,340), 3,490 lines (+97, budget 3,508);
150 code lines added and 85 removed in its diff (budget 200 added); nothing in `src/`.

### Deviations and choices

- **Put to the user (answered below): `_sincos_fast_d`'s cosine bound.** The plan expected the cosine within 1e-7
  (the cosine polynomial's own 6.7e-8) and the sine within 1e-6. In odd quadrants the select hands the sine polynomial's result to
  the cosine and the cosine polynomial's to the sine, so each output carries both polynomials' errors: the first run
  failed at angle -51.48, whose cosine came from the sine polynomial, 8.4e-7 off. Chose to test both at 1e-6 and to
  document 9.4e-7 for both (measured 9.39e-7 for each), because the information the plan's figure needs (which
  polynomial feeds which output) does not exist apart from the quadrant; a separate bound per output would need a
  degree-6 sine fit as good as the cosine's, which is a new polynomial and outside the plan.
- `_sincos_fast_f` names its four `float` coefficients as locals (`s1`, `s2`, `c1`, `c2` from the `FAST_` constants)
  so its vector literals fit a line; the plan wrote the casts inside the literals. Same code.
- `Quatf::to_mat3`'s and `Quatd::to_mat3`'s `Cost:` texts change with `to_mat4`'s (they call it), and `slerp_fast`'s
  relative times change with `slerp`'s: "under half of its time" for `Quatf` (0.41 to 0.46 measured), "about a
  quarter" for `Quatd` (0.22 to 0.26), where they said a third and a fifth. The plan listed neither; both texts would
  otherwise be wrong.
- `docs/std/math.md`'s advice for one angle names a `Vec2f`, `(Vec2f){ angle }.sincos()`, which now takes the
  two-lane kernel, where it named a `Vec4f`.
- The packed select's `(q << 31) >> 31` and `(… & 2) << 30` shift into the sign bit of `int32_t` lanes. clang emits a
  plain `shl` for vector shifts (no `nsw`, checked in its IR) and UBSan does not instrument them, so the lanes wrap as
  the plan's measurement assumed.
- Perspective with glibc's FMA choice turned off: the plan measured std leading glam (1.04) in `float`; this branch's
  run read 0.997 (std 4.75 against glam 4.74 µs a pass, spreads ±0.5% and ±1.7%), level, not ahead, and 1.18 in
  `double`. `docs/performance/limits.md` and the ssot say so, not "std leads them".
- `_sincos_d` against `long double`, as the plan measured: 0.800 ulp at `-O2` and 0.797 at `x86-64-v3` over 5,000,000
  angles in each of its test's ranges plus the 10,000 nearest doubles to kπ/2. The doc comments keep the user's 0.81.

### Accuracy (step 9)

Maximum absolute error over 20,000,000 random angles against `sin` and `cos` in `double` (`_sincos_d`: ulp against
`sinl` and `cosl`), `-O2` / `-O2 -march=x86-64-v3`:

| Function | Range | Error |
| --- | --- | --- |
| `_sincos_f` (sine, cosine) | [-4π, 4π] | 8.6e-8, 9.1e-8 / 7.3e-8, 7.6e-8 |
| `_sincos_f` | [-1000, 1000] | 9.2e-8, 9.2e-8 / 7.9e-8, 7.6e-8 |
| `_sincos_f` | [-6400, 6400] | 9.3e-8, 9.1e-8 / 7.7e-8, 7.6e-8 |
| `_sincos2_f` | each range | equal to `_sincos_f`'s lanes in every call |
| `_sincos_fast_f` | [-4π, 4π] | 9.9e-7, 1.0e-6 / 9.9e-7, 9.9e-7 |
| `_sincos_fast_f` | [-6400, 6400] | 1.01e-6, 9.9e-7 / 1.0e-6, 1.0e-6 |
| `_sincos_fast_d` | [-1000, 1000] | 9.39e-7, 9.39e-7 at both |
| `_sincos_d` | its test's angles | 0.800 ulp / 0.797 ulp |
| `Quatf::slerp` | 1,000 and 1,000,000 random pairs, 17 steps | 2.38e-7 at both |
| `Quatd::slerp` | 1,000 / 1,000,000 random pairs | 3.3e-16 / 4.4e-16 at both |

### Generated code (step 10)

Instructions per function of a scratch file, clang 20 `-O2` / `-O2 -march=x86-64-v3` / `-O2
--target=aarch64-linux-gnu`. No function calls a libm routine; no `float` kernel touches the stack (`inverse_rigid`'s
three or four stack loads at x86-64 are its 64-byte argument, passed in memory); each sine select is one `vblendvps`
at `x86-64-v3`.

| Function | x86-64 | x86-64-v3 | AArch64 |
| --- | --- | --- | --- |
| `_sincos_f` | 59 | 32 | 63 |
| `_sincos2_f` | 41 | 30 | 48 |
| `_sincos_fast_f` | 52 | 29 | 54 |
| `Mat4f::perspective` | 69 | 51 | 73 |
| `Quatf::slerp` (with the `nlerp` path) | 133 | 100 | 129 |
| `Quatf::to_mat4` | 41 | 29 | 36 |
| `Quatd::to_mat4` | 65 | 34 | 48 |
| `Mat4f::inverse_rigid` | 33 | 24 | 18 |

### Benchmarks (step 11)

The math rows alone, through the plan's wrapper, on 2026-12-19, alone on the machine; ns a call (a pass over 1,024
divided by 1,024), the best contender's ratio. "Before" is `docs/performance/results.md` at af976c54 (the 2026-12-18
run).

| Work | Flags | std before | Ratio before | std after | Best contender after | Ratio after |
| --- | --- | --- | --- | --- | --- | --- |
| Rotation from axis and angle | default | 10.88 | 0.777 (glam) | 7.29 | glam 7.64 | 1.05 |
| Rotation from axis and angle | v3 | 6.75 | 0.894 (DirectXMath) | 5.04 | DirectXMath 5.87 | 1.16 |
| Perspective | default | 6.97 | 0.59 (glam) | 4.77 | glam 4.10 | 0.859 |
| Perspective | v3 | 4.96 | 0.759 (DirectXMath) | 3.23 | DirectXMath 3.60 | 1.12 |
| Quat slerp | default | 16.27 | 0.803 (cglm) | 10.78 | cglm 12.31 | 1.14 |
| Quat slerp | v3 | 13.76 | 0.86 (glam) | 8.88 | glam 11.75 | 1.32 |
| Vec4 sincos | default | 1.25 | 1.14 (DirectXMath) | 0.95 | DirectXMath 1.41 | 1.47 |
| Vec4 sincos | v3 | 0.84 | 0.762 (DirectXMath) | 0.49 | DirectXMath 0.62 | 1.26 |
| Vec4 sincos_fast | default | 0.93 | 1.11 (DirectXMath) | 0.87 | DirectXMath 1.03 | 1.18 |
| Vec4 sincos_fast | v3 | 0.60 | 0.833 (DirectXMath) | 0.43 | DirectXMath 0.48 | 1.1 |
| Quat to Mat4 | default | 2.02 | 0.914 (DirectXMath) | 1.80 | DirectXMath 1.74 | 0.963 |
| Quat to Mat4 | v3 | 1.67 | 1 (DirectXMath) | 1.56 | DirectXMath 1.66 | 1.07 |
| Mat4 inverse rigid | default | 2.05 | 0.878 (cglm) | 1.28 | cglm 1.80 | 1.41 |
| Mat4 inverse rigid | v3 | 1.44 | 1.23 (cglm) | 1.04 | cglm 1.77 | 1.7 |
| Rotation in double from axis and angle | default | 12.16 | 0.926 (glam) | 10.62 | glam 11.12 | 1.05 |
| Rotation in double from axis and angle | v3 | 10.02 | 1.14 (glam) | 9.54 | glam 11.35 | 1.19 |
| Perspective in double | default | 11.09 | 0.864 (glam) | 9.40 | glam 9.17 | 0.976 |
| Perspective in double | v3 | 9.22 | 1 (glam) | 8.21 | glam 8.79 | 1.07 |
| Quatd slerp | default | 27.86 | 0.84 (glm SIMD) | 22.50 | glm 22.79 | 1.01 |
| Quatd slerp | v3 | 17.83 | 1.29 (glm) | 16.92 | glm 22.25 | 1.32 |
| Quatd to Mat4d | default | 3.12 | 0.772 (glam) | 2.06 | glam 2.23 | 1.08 |
| Quatd to Mat4d | v3 | 2.12 | 1.11 (glam) | 1.76 | glam 2.20 | 1.25 |
| Vec4d sincos | default | 3.30 | 4.19 (glm SIMD) | 3.04 | glm 13.85 | 4.56 |
| Vec4d sincos | v3 | 1.66 | 8.29 (glm) | 1.57 | glm 13.69 | 8.72 |
| Vec4d sincos_fast | default | 1.42 | 9.79 (glm SIMD) | 1.29 | glm SIMD 13.36 | 10.3 |
| Vec4d sincos_fast | v3 | 0.50 | 27.1 (glm) | 0.52 | glm 13.69 | 26.1 |

Every in-scope row is at 1 or more at both flag sets except the three the user accepted as known gaps: Perspective at
the default flags against glam, 0.859 in `float` and 0.976 in `double` (glibc's run-time FMA choice: with it turned
off, 0.997 and 1.18), and Quat to Mat4 at the default flags against DirectXMath, 0.963 (0.961 and 0.966 in a later run
of the default rows, with and without glibc's FMA choice, which DirectXMath does not use there).

The rows near 1, re-run twice alone at the default flags: Quatd slerp read 1.01 and 1.00 against glm SIMD (1.01 in
the full run), level with glm and at parity rather than ahead; Rotation 1.06 and 1.05 against glam; Quatd to Mat4d
1.07 and 1.09 against glam.

Rows below 1 outside the plan's scope, at their worst contender (default / `x86-64-v3`), all of the kinds the ssot's
known gap names or within a few percent: Mat4 product 0.973 / –, Mat4 transform 0.981 / –, Mat4 inverse affine
0.935 / –, Mat4 transpose – / 0.999, Mat4 determinant 0.699 / 0.755, Mat3 inverse 0.869 / 0.765, Quat rotate 0.986 / –,
Vec3 normalize – / 0.501, Vec3 normalize_fast – / 0.892, Vec3 cross 0.988 / 0.969, Look-at 0.563 / 0.474, Mat4d
transform 0.955 / 0.835, Mat4d determinant 0.59 / 0.518, Mat3d inverse 0.804 / 0.658, Quatd product 0.829 / 0.845,
Quatd rotate 0.873 / 0.933, Vec3d normalize 0.74 / 0.385, Vec3d normalize_fast 0.923 / 0.491, Vec3d cross 0.771 / –,
Look-at in double 0.51 / 0.471.

### Audit round 1 fixes

- **Doc comments on the new constants.** Invariant: every `lib/std` declaration has a doc comment, and a `//` line
  above a group attaches only to its first declaration (`doc_comment`, `src/support/source.cpp`), so
  `test_vscode.sh` found `SIN2_F` to `COS3_F` and `FAST_SIN2` to `FAST_COS2` without one. Each constant now takes a
  trailing `//`, as the fdlibm constants do; the Cephes credit line stays above the group. Nothing reads the comments
  but hover, completion and the API reference.
- **`Vec2f`'s fast forms.** Invariant: a `_fast` form costs no more than its accurate form (decision 10). With the
  accurate `Vec2f` forms on the two-lane kernel, the fast ones on the eight-lane `_sincos_fast_f` cost more (the
  reviewer measured 3.43 against 3.05 ns at `-O2`). They now return `sin`, `cos` and `sincos`, which are within the
  fast forms' documented 1.01e-6; `FloatVector`'s `sin_fast` doc comment and the guide say so, and
  `sincos_is_sin_and_cos` checks that `Vec2f`'s fast results equal its accurate ones. The plan's step 6 kept the fast
  forms on `_sincos_fast_f`; a two-lane fast kernel was the alternative, about 15 lines for one fewer multiply-add of
  four lanes, so the simpler shape was taken.
- **Perspective's `[0][0]`.** The Expected Behaviour row "`[0][0]` equals `[1][1] / aspect`" had no test; the new
  `the_projections_scale_x_by_the_aspect` and its `double` twin check, over fields of view 0.1 to 3.1 and aspects
  0.35 to 3.35, that `[1][1]` is `1 / tan(fov / 2)` and `[0][0]` is `[1][1] / aspect` within float or double rounding
  (3e-7 and 1e-15 relative), and that `perspective_gl` has the same two elements.
- **`to_mat4`'s cost text** counts what the body does: an add, three products, four adds or subtractions and 11
  shuffles or swizzles.

### Audit round 2 fixes

- **`Vec2f`'s fast forms documented on themselves.** Invariant: a trait's doc comment states what holds for every
  impl, and a fact about one impl goes in that impl function's own doc comment, which hover shows before the trait's
  (as `impl Show for float` in `lib/std/test.cove` does). Round 1 had put the `Vec2f` clause in `FloatVector`'s
  `sin_fast`, where `Vec3f` and `Vec4f` showed it and `cos_fast` still named a degree-6 polynomial for `Vec2f`. Each of
  `Vec2f`'s `sin_fast`, `cos_fast` and `sincos_fast` now has a one-line doc comment naming the accurate kernel it takes,
  and the trait's text is as before round 1. The `FAST_` constants' trailing comments name their terms, since hover
  shows them alone, and the ssot's plan choices record the `Vec2f` choice.

### After audit round 3

Round 3 found that the round 2 fix left `Vec2f`'s fast forms without a `Cost:`, so they showed the trait's eight-lane
figures (docs/conventions.md: an impl function states a `Cost:` where its cost differs). Each now has the sectioned
layout with "As `sin`'s." (`cos`'s, `sincos`'s), as `impl Hash for String` does. This fix came after the third and last
review round, so no reviewer has read it; it changes doc comments only.

### Follow-ups after the user's answers

- The final round's six advisories are fixed: the cost texts of `perspective` and `perspective_gl` (five or six
  multiplies, a subtraction), `_sincos_f` (three multiplies, five shuffles) and `_sincos_fast_f`, and
  `Mat4f::inverse_rigid` (three broadcasts, a multiply, two multiply-adds); `_sincos_fast_d`'s range, measured at
  9.39e-7 up to 10^6, 9.76e-7 up to 2.7e8 and 1.03e-6 up to 10^9 at `-O2` (9.43e-7, 9.49e-7 and 9.75e-7 at `x86-64-v3`), so
  its doc comments and the guide say 9.4e-7 up to 10^6 and within 1e-6 below about 2^28; the guide's reduction text
  for the `double` fast forms and its fast-form row's `Vec2f` exception; the kernel test's second half widened to
  [-6400, 6400], which the 9.3e-8 and 1.01e-6 measured there pass; and `limits.md`'s ratios, 0.385 to 0.765 in this
  run.
- User answers, 2026-12-19: (1) `_sincos_fast_d` keeps 9.4e-7 for both outputs on this branch; a later plan fits a
  tighter sine so the cosine meets 1e-7 (decision 25). (2) `Vec2f`'s fast forms keep returning the accurate forms on
  this branch; a later plan writes a two-lane fast kernel so they are faster than the accurate ones, and decision 26
  holds until it lands. (3) The user confirmed fixing the final round's text advisories on this chain (above). The
  post-cap `Cost:` fix of `Vec2f`'s fast forms was read by the orchestrator and is covered by this round's audit.
- Audit round 4, one round on the follow-ups and the post-cap `Cost:` fix, found four BLOCKING, all fixed: the
  double fast kernel's test drew angles only up to 1000, below its documented range, and now draws half up to 2^28,
  which the 9.62e-7 measured there passes; the float fast forms' "at most 1.0e-6" was below the 1.01e-6 measured over
  `_sincos_f`'s range, and now says 1.01e-6 in their doc comments and the guide; the guide's libm fallback sentence
  now names the accurate `double` forms, since the fast ones have none; and `_sincos_fast_d`'s cost counts its two
  multiplies. Of its advisories, the one-part reduction's error now reads "up to about 1.5e-16 times the angle" (half
  an ulp of the product plus `HALF_PI_D`'s error per quadrant), its parameter says "about 2^28" as its description
  does, the `double` fast-form test's tolerances drop from 2e-6 and 1e-5 to 1e-6, and the size above counts the
  follow-ups' doc lines. The table row's `Vec2f` note, which repeats the paragraph under it, stays so the row reads
  whole.
