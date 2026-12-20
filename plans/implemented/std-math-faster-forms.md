---
depends-on: [std-math-slow-rows, vec2f-fast-sincos]
---

# std::math faster forms — Implementation Plan

## Overview

Nine functions of `std::math` get faster algorithms, `Quatf::slerp` loses a stall that depended on the compiler's luck, and every error figure the documents state becomes true. The code is in [lib/std/math.cove](lib/std/math.cove) and [lib/std/math/simd.x86_64.cove](lib/std/math/simd.x86_64.cove). No declaration changes, and nothing in `src/`.

| Function | Types | New form |
| --- | --- | --- |
| `perspective`, `perspective_gl` | float, double | one quotient of two short polynomials in place of a sine and a cosine |
| `look_at` | float, double | two normalizations side by side, then a transpose |
| `determinant` of a 4×4 | float, double | cofactors by rotation (float), pairs of 2×2 minors (double) |
| `inverse_affine` | float, double | four-lane cross products left unrotated until the transpose |
| `inverse` of `Mat3f` | float only | through `inverse_affine` |
| `rotate` of a quaternion | float, double | one shuffle fewer |
| `to_mat4`, and so `to_mat3` | float, double | a zero lane from a multiply, not from shuffles |
| `*` of `Quatd` | double | products by single lanes |
| `normalize_fast` of `Vec2d`, `Vec3d`, `Vec4d` on x86-64 | double | a series in place of three Newton–Raphson steps |
| `slerp` of `Quatf` | float | the same arithmetic in two-lane vectors |

**Budget (hard).** A trial of all the code below measured +34 code lines and +73 lines in all.

| File | Code lines | All lines | Code lines added in the diff |
| --- | --- | --- | --- |
| `lib/std/math.cove` | at most +40 (1,327 → 1,367) | at most +100 (3,513 → 3,613) | at most 120 |
| `lib/std/math/simd.x86_64.cove` | 0 (15) | at most +4 (65 → 69) | at most 4 |
| `lib/std/math/simd.aarch64.cove` | 0 | at most +2 (162 → 164) | 0 |
| `src/` | 0 | 0 | 0 |

`## Verification` has the commands that count. Tests and documents are outside the budget.

Every line number below is of commit 4ed0e086.

---

## Decisions Made by the User

Answers of 2026-12-20, carried out here:

1. The functions in the table above are included, `Mat3f`'s inverse for `float` only. `Mat3d`'s inverse stays, since the new form is about 4 % slower at the default flags.
2. `perspective`'s larger rounding error is accepted, and so are the other small losses: `look_at`'s narrower range, `determinant`'s larger error, and `inverse_affine`'s −0 and NaN in the last row.
3. `normalize` of `Vec3d` keeps its three divisions. The plain names stay the precise ones.
4. The plan corrects the documented error bounds and the benchmark explanations, tests the new forms for AArch64 under QEMU, and looks into `slerp`.

`slerp`'s change is this plan's answer to the fourth point: a cause was found and it has a small fix ([Addendum: slerp's stall](#addendum-slerps-stall)).

---

## Architecture Decisions

### Every change is inside a function body

Each function keeps its signature, its callers and its contract. The change is the arithmetic. The precedent is plan `std-math-slow-rows`, which replaced `to_mat4` ([lib/std/math.cove:1760](lib/std/math.cove#L1760)), `inverse_rigid` ([lib/std/math.cove:1355](lib/std/math.cove#L1355)) and `slerp` ([lib/std/math.cove:1649](lib/std/math.cove#L1649)) the same way. `double` is a twin of `float`, written out ([.agents/ssot/std-math.md](.agents/ssot/std-math.md), plan choices). Two functions differ between the types on purpose: `determinant`, where each type's form is the fastest measured for it, and `inverse` of a 3×3, by the user's decision.

### `perspective` takes the cotangent from one quotient, with no branch

Two internal functions, `_cot_half_f` and `_cot_half_d`, return the cotangent of half the field of view as a numerator and a denominator. `perspective` and `perspective_gl` divide the numerator by the denominator, and by the denominator times the aspect. Each helper stands just before its type's `impl` block, as `_quat_of_rotation_f` ([lib/std/math.cove:1036](lib/std/math.cove#L1036)) does before `impl Mat3f`.

The study behind this plan proposed two formulas, one for each side of 90°, with a branch between them. This plan uses a single formula that holds from 0 to π.[^no-branch] The derivation and the fit are in [Addendum: The cotangent](#addendum-the-cotangent).

### `look_at` normalizes the side before the view direction is ready

Today the side vector waits for the normalized view direction. The new form takes the side from the direction before its normalization, so the two square roots and divisions overlap. The matrix is then a `transpose` of the three axes, and the translation three multiply-adds, as `inverse_rigid` does it.[^look-form]

One limit changes. The second normalization now squares the product of two lengths, the distance from `eye` to `target` and the length of `up`. Before, it squared `up`'s length alone.

| Type | Range of the distance, and of its product with `up`'s length |
| --- | --- |
| float | about 1e-18 to 1e19 |
| double | about 1e-153 to 1e154 |

Example in `float`: a distance of 1e9 with an `up` of length 1e9 works, since the product is 1e18. A distance of 1e10 with an `up` of length 1e10 gives a wrong matrix. An `up` of length 1 never adds a limit.

### `inverse_affine` carries four lanes, and `Mat3f`'s inverse calls it

The three cross products run on whole columns, whose fourth lane is 0, and stay rotated by one lane. The transpose that follows puts them in order. `Mat3f::inverse` builds an affine matrix with no translation and takes three columns of its `inverse_affine`, as `to_mat3` takes three columns of `to_mat4` ([lib/std/math.cove:1745](lib/std/math.cove#L1745)).[^inv3]

The last row now comes out of the arithmetic instead of being written as constants:

| Input | Last row today | Last row after |
| --- | --- | --- |
| an invertible affine matrix, determinant above 0 | (0, 0, 0, 1) | (0, 0, 0, 1) |
| the same, determinant below 0 | (0, 0, 0, 1) | (−0, −0, −0, 1), which compares equal to it |
| a singular 3×3 or an infinite element | (0, 0, 0, 1) | may hold NaN |

### `rsqrtd` on x86-64 uses a series whose error holds on every processor

`rsqrtss` gives an estimate `y` whose relative error is at most 1.5 · 2^-12 on every x86-64 processor, by its documentation. With `e = 1 − x y²`, the exact result is `y / sqrt(1 − e)`. The new form evaluates that series up to `e⁴`. The error bound follows from the documented estimate alone, not from one processor's table: 1.04 ulp, documented as "within 1.1 ulp" ([Addendum: The reciprocal square root](#addendum-the-reciprocal-square-root)).

AArch64's `rsqrtd` and both `rsqrtf` keep their code.

### `slerp` converts with a vector conversion

`Quatf::slerp` converts the cosine to `double` with a scalar conversion. On x86-64 that instruction keeps the upper half of its destination register, so it can wait for the previous call's result. clang usually clears the register first, but not always. `__builtin_convertvector` on two lanes writes the whole register, so nothing can wait. The polynomial and the square roots keep their formulas.

### An error figure is a bound, or is called the largest found

The documents say "at most 2.5 ulp" for figures that came from random searches, and larger searches exceed several of them. From here on:

- **A bound** is derived, or comes from checking every `float`. It is written "within" or "at most".
- **Anything else** is written "the largest error found", rounded up.

The same rule covers every error figure of `std::math`, AArch64's included. The texts are in [Public API](#public-api), the figures in [Addendum: Error figures](#addendum-error-figures).

### `Vec3d`'s `normalize` and the rows that stay behind

A loop of independent calls lets clang compute several calls of a scalar function at once, which a program that makes one call does not get. Some contenders' rows stay ahead of std for that reason. No scalar twin of a function is added for such loops.[^scalar-forms]

---

## Public API

No signature changes. These doc comments change. Wrap them at 120 columns as the file does; where a row covers `float` and `double`, write each type's.

| Place in `lib/std/math.cove` | New text |
| --- | --- |
| `_sincos_f`, line 102 | "at most 9.5e-8 from the true values, checked on every angle below 2^12 · π/2 (about 6,400) in size" |
| `_sincos_fast_f`, line 183 | "at most 1.51e-7 from the true values, checked on every angle of `_sincos_f`'s range" |
| `normalize`, lines 325 and 2041 | "each lane divided by the length, within 2.5 ulp of the exact quotient for two lanes, 3 for three and 3.5 for four, unless the squared length overflows or underflows" |
| `normalize_fast` float, line 338 | "It is about 1.6 times as fast, within 9 ulp of the exact quotient on any x86-64 processor and 5.1 on AArch64, where the largest errors found are 4.3 and 3.2, and its results differ between the two." |
| `normalize_fast` double, line 2054 | "refined to `double` precision, within 3.1 ulp of the exact quotient for two lanes, 3.6 for three and 4.1 for four on x86-64 and AArch64, whose results differ"; the cost: "A dot product, a reciprocal square root estimate, its refinement (eight multiplies and five adds on x86-64, three Newton–Raphson steps on AArch64) and a multiply of each lane, on `double` lanes, twice the registers of the `float` form without AVX." |
| `sin` float, lines 465–466 | "at most 9.5e-8 from the true value for every angle up to about 6,400 in size, on every target" |
| `sin_fast` float, line 504 | "at most 1.51e-7 from the true value for `sin`'s angles" |
| `_sincos_d`, line 1876, and `sin` double, line 2182 | "the largest error found is 0.83 ulp, where glibc's is within 0.52" |
| `_sincos_fast_d`, lines 1936–1938 | "at most 6.8e-8 from the true sine and cosine for angles up to 10^6 in size, the cosine fit's error, which the quadrant's swap gives both, and within 1e-7 up to 2^27. The one-part reduction's rounding grows with the angle: the largest errors found are 8.5e-8 up to 2^28 in size and 1.36e-7 up to 10^9, at `-O2`"; line 1942: "each below 2^27 in size for an error within 1e-7" |
| `sin_fast` double, line 2220 | "at most 6.8e-8 from the true value for angles up to 10^6 in size, and within 1e-7 up to 2^27" |
| `determinant`, cost, lines 894–896 and 2613–2615 | float: "and for 4×4 eight vector multiplies, ten shuffles and a sum of lanes"; double: "and for 4×4 ten multiplies of four and two lanes, six shuffles and a sum of lanes" |
| `look_at`, `up` | "the direction toward the top of the view, not along `target - eye`. Its length does not matter while its product with the distance to `target` is about 1e-18 to 1e19." (double: "about 1e-153 to 1e154") |
| `look_at`, cost | "Two normalizations, which overlap, two cross products, a 4×4 transpose by shuffles, three multiplies or multiply-adds and a subtraction." |
| `perspective` and `perspective_gl` float, after the first paragraph's text | "Its x and y scales are within 3.3e-7 of the exact ones, relative to their size, for every field of view." |
| the same, double | "The largest error found in its x and y scales is 6.3e-16 of their size." |
| `perspective` and `perspective_gl`, cost | "Three divisions, two of them side by side, and about 22 multiplies, adds and subtractions." Use 22 and 24 in float, 26 and 28 in double, for `perspective` and `perspective_gl`. |
| `inverse_affine`, returns | "the inverse, whose last row equals (0, 0, 0, 1), though a 0 may be −0; for a matrix that is not affine, a matrix that means nothing; for a singular 3×3 or an infinite element, infinities or NaNs, which the last row may hold too." |
| `inverse_affine`, cost | "About 13 vector multiplies or multiply-adds, nine shuffles and one division." |
| `rotate`, first paragraph | "A point rotated by this unit quaternion, without building a matrix: `v + w t + u × t` with `t = 2 u × v`, where `u` is the vector part and `w` the scalar one." |
| `rotate`, returns | "the rotated point; for a quaternion that is not of length 1, a point that means nothing."[^rotate-scale] |
| `rotate`, cost | "Two cross products, two multiplies and two adds." |
| `slerp` float, line 1649 | "the largest difference found from a `double` slerp is 2.9e-7" |
| `slerp` double, line 3367 | "the largest difference found from a `long double` slerp is 5.4e-16" |
| `to_mat4`, cost | "Four products, four adds or subtractions and 11 shuffles or swizzles." |
| `*` of `Quatd`, cost | "Four swizzle products, three adds and three XORs." |

`slerp_fast`'s "at most 2.9e-5 from `slerp` measured" holds (2.885e-5 is the largest found) and becomes "the largest difference found from `slerp` is 2.9e-5".

In `lib/std/math/simd.x86_64.cove`:

- `rsqrtf`: "within 6 ulp of `1 / sqrt(x)` on any x86-64 processor, and 2.7 on an AMD Ryzen 9 7900, where every `float` was checked". Its code stays.
- `rsqrtd`: "SSE's `rsqrtss` of `x` as a float, then the series of `1 / sqrt(1 - e)` in `double`, within 1.1 ulp of `1 / sqrt(x)` on any x86-64 processor". The range sentence stays. Cost: "Two conversions, an `rsqrtss`, eight multiplies and five adds or subtractions."
- The `//` comment, lines 13–16, is in [Internal Structure](#internal-structure).
- The module doc comment, line 7: "refined by Newton–Raphson steps" becomes "refined by a Newton–Raphson step for `float` and a short series for `double`".

In `lib/std/math/simd.aarch64.cove`:

- `rsqrtf`: "at most 2 ulp from `1 / sqrt(x)`, checked on every `float` under QEMU, whose `frsqrte` is the architecture's exact table".
- `rsqrtd`: "within 1.1 ulp of `1 / sqrt(x)`".
- The `//` comment, line 37: "which adds a small correction to y: within 1.1 ulp, where a third frsqrts step gave 1.94 over 4,000,000 inputs".

---

## Internal Structure

The bodies below compiled, passed the math tests in every configuration named in `## Verification`, and gave the figures of this plan. Take them as written. The `double` twin of a body replaces `f` by `d` in the types and drops the `f` of literals, unless it is shown.

**The cotangent.** Give each helper a doc comment with the usual sections:

- the first paragraph: the text on `_cot_half_f` below;
- `Parameters:`, `fov_y`: "an angle in radians, between 0 and π.";
- `Returns:`, two items: "the quotient's numerator." and "its denominator.";
- `Cost:`: "Eight multiplies and nine adds or subtractions." For `double`, ten and eleven.

```cove
/**
 * The cotangent of half a field of view, for `perspective`, as a quotient with no branch: cot(h) is (π/2 - h) / h
 * times a factor that is smooth from 0 to π/2, fitted as (q + p) / (q - p) with p odd and q even in h - π/4.
 * …
 */
inline (float, float) _cot_half_f(float fov_y) {
    float h = 0.5f * fov_y;
    float o = (1.57079637f - h) - 4.37113883e-8f;    // π/2 - h, π/2 in two parts
    float x = h - 0.785398163f;                      // h - π/4
    float z = x * x;
    float p = (-0.0119012754f * z + 0.273239544f) * x;
    float v = (0.000848222654f * z - 0.0968649801f) * z;    // q - 1

    return o + o * (v + p), h + h * (v - p);
}

inline (double, double) _cot_half_d(double fov_y) {
    double h = 0.5 * fov_y;
    double o = (HALF_PI_D - h) + 6.123233995736766e-17;    // π/2 - h, π/2 in two parts
    double x = h - 0.7853981633974483;                     // h - π/4
    double z = x * x;
    double p = ((0.00015928700441998964 * z - 0.016510361784182151) * z + 0.27323954473516227) * x;
    double v = ((-5.8910783848923024e-06 * z + 0.0023302533010013662) * z - 0.11373325198309295) * z;    // q - 1

    return o + o * (v + p), h + h * (v - p);
}
```

In `perspective` and `perspective_gl`, the first three lines become:

```cove
        float c, float s = _cot_half_f(fov_y);
        float g = c / s;
        float ga = c / (s * aspect);
```

**`look_at`.**

```cove
        // The side from the direction before its normalization, so the two normalizations run side by side.
        Vec3f d = target - eye;
        Vec3f f = d.normalize();
        Vec3f s = d.cross(up).normalize();
        Vec3f u = s.cross(f);
        Mat4f r = (Mat4f){ (Vec4f)s, (Vec4f)u, (Vec4f)-f, { 0, 0, 0, 1 } }.transpose();

        return (Mat4f){ r[0], r[1], r[2], (Vec4f){ 0, 0, 0, 1 } - (r[0] * eye.x + r[1] * eye.y + r[2] * eye.z) };
```

The casts from three lanes to four leave lane 3 of the first three columns undefined. `transpose` moves those lanes into `r[3]`, which the result does not use. Lane 3 of `r[0]` to `r[2]` comes from the fourth column, so it is 0.

**`inverse_affine`.**

```cove
        // The rows are the cross products of the other two columns over the determinant. Each product is left in lanes
        // (z, x, y, 0), and the transpose puts its lanes in order; the zeros of the last row carry through to lane 3.
        Mat4f m = *self;
        Vec4f r0 = m[1] * m[2].yzxw - m[1].yzxw * m[2];
        Vec4f r1 = m[2] * m[0].yzxw - m[2].yzxw * m[0];
        Vec4f r2 = m[0] * m[1].yzxw - m[0].yzxw * m[1];
        Vec4f p = m[0].zxyw * r0;
        float d = 1 / (p.x + p.y + p.z);
        Vec4f t0 = __builtin_shufflevector(r0, r1, 0, 1, 4, 5);
        Vec4f t1 = __builtin_shufflevector(r0, r1, 2, 3, 6, 7);
        Vec4f x = __builtin_shufflevector(t0, r2, 1, 3, 5, 7) * d;
        Vec4f y = __builtin_shufflevector(t1, r2, 0, 2, 6, 7) * d;
        Vec4f z = __builtin_shufflevector(t0, r2, 0, 2, 4, 7) * d;

        return (Mat4f){ x, y, z, (Vec4f){ 0, 0, 0, 1 } - (x * m[3].x + y * m[3].y + z * m[3].z) };
```

**`Mat3f::inverse`.** `Mat3d::inverse` does not change.

```cove
        // inverse_affine with no translation; lane 3 of each column, which a Mat3f never reads, stays undefined.
        Mat3f m = *self;
        Mat4f r = (Mat4f){ (Vec4f)m[0], (Vec4f)m[1], (Vec4f)m[2], { 0, 0, 0, 1 } }.inverse_affine();

        return (Mat3f){ (Vec3f)r[0], (Vec3f)r[1], (Vec3f)r[2] };
```

**`determinant`.** `Mat4f`, then `Mat4d`:

```cove
        // Cofactors by rotation: the 2×2 minors of columns 2 and 3 in rows i, i + 1 and i, i + 2, then column 1's
        // lanes i + 1 to i + 3 against them, and column 0's against the sums, whose signs alternate.
        Mat4f m = *self;
        Vec4f p = m[2] * m[3].yzwx - m[2].yzwx * m[3];    // rows 01, 12, 23, 30
        Vec4f q = m[2] * m[3].zwxy - m[2].zwxy * m[3];    // rows 02, 13, 20, 31
        Vec4f d = m[0] * (m[1].yzwx * p.zwxy - m[1].zwxy * q.yzwx + m[1].wxyz * p.yzwx);

        return (d.x + d.z) - (d.y + d.w);
```

```cove
        // Laplace's expansion by the 2×2 minors of columns 0 and 1 and of columns 2 and 3: rows i, i + 1 in p and q,
        // rows 02 and 13 in a and b, which fill one SSE2 register each.
        Mat4d m = *self;
        Vec4d p = m[0] * m[1].yzwx - m[0].yzwx * m[1];    // rows 01, 12, 23, 30
        Vec4d q = m[2] * m[3].yzwx - m[2].yzwx * m[3];
        Vec2d a = m[0].xy * m[1].zw - m[0].zw * m[1].xy;
        Vec2d b = m[2].xy * m[3].zw - m[2].zw * m[3].xy;
        Vec4d d = p * q.zwxy;
        Vec2d sums = d.xy + d.zw;
        Vec2d e = a * b.yx;

        return (sums.x - sums.y) - (e.x + e.y);
```

**`rotate`.**

```cove
        // Vec3f's cross twice, the first product left in lanes (z, x, y), which saves a shuffle; -1 is an unread lane.
        Vec4f u = self.v;
        Vec4f p = (Vec4f)point;
        Vec4f u1 = __builtin_shufflevector(u, u, 1, 2, 0, -1);
        Vec4f u2 = __builtin_shufflevector(u, u, 2, 0, 1, -1);
        Vec4f t = 2.0f * (u * __builtin_shufflevector(p, p, 1, 2, 0, -1) - u1 * p);    // 2 u × point
        Vec4f t1 = __builtin_shufflevector(t, t, 1, 2, 0, -1);
        Vec4f t2 = __builtin_shufflevector(t, t, 2, 0, 1, -1);

        return (Vec3f)(p + u.w * t1 + (u1 * t - u2 * t2));
```

**`to_mat4`.** `q2`, `sq`, `zero` and `diag` become the three lines below, and the comment above ends at "and five shuffles placing them." The rest stays.

```cove
        Vec4f q2 = q * (Vec4f){ 2, 2, 2, 0 };    // the 0 is the diagonal's lane 3; nothing else reads it
        Vec4f sq = q * q2;
        Vec4f diag = (Vec4f){ 1, 1, 1, 0 } - sq.yxxw - sq.zzyw;    // 1 - 2yy - 2zz, 1 - 2xx - 2zz, 1 - 2xx - 2yy, 0
```

**`Quatd`'s `mul`.** `Quatf`'s does not change.

```cove
        // Hamilton's product by a's lanes: w b + x (b.w, -b.z, b.y, -b.x) + y (b.z, b.w, -b.x, -b.y) +
        // z (-b.y, b.x, b.w, -b.z). x and z share their last sign change.
        Vec4d a = self.v;
        Vec4d b = other.v;
        Vec4i64 odd = { 0, SIGN_BIT_D, 0, SIGN_BIT_D };    // the sign bits of lanes y and w
        Vec4i64 low = { SIGN_BIT_D, SIGN_BIT_D, 0, 0 };
        Vec4i64 high = { 0, 0, SIGN_BIT_D, SIGN_BIT_D };
        Vec4d xz = a.xxxx * b.wzyx + a.zzzz * (Vec4d)((Vec4i64)b.yxwz ^ low);

        return (Quatd){ a.wwww * b + a.yyyy * (Vec4d)((Vec4i64)b.zwxy ^ high) + (Vec4d)((Vec4i64)xz ^ odd) };
```

**`Quatf::slerp`.** These lines replace `double cd = c;` up to and including `double p = …;`. The `//` comment on Abramowitz and Stegun above them stays, and so does everything from `float angle = (float)(p * roots.x);`.

```cove
        // The vector conversion writes its whole register, where a scalar one keeps the upper lane and so, in a loop,
        // can wait for the last call's result.
        Vec2d x = __builtin_convertvector((Vec2f){ c, c }, Vec2d);
        Vec2d x2 = x * x;
        Vec2d roots = __builtin_elementwise_sqrt((1 - x) * (Vec2d){ 1, 1 + x.x });

        // P7's halves: the terms from c⁴ in lane 0, and those below in lane 1.
        Vec2d halves = ((Vec2d){ -0.0012624911, -0.0501743046 } * x + (Vec2d){ 0.0066700901, 0.0889789874 }) * x2 +
                       ((Vec2d){ -0.0170881256, -0.2145988016 } * x + (Vec2d){ 0.0308918810, 1.5707963050 });

        double p = halves.x * (x2.x * x2.x) + halves.y;
```

**`rsqrtd` in `simd.x86_64.cove`,** with the `//` comment of lines 13–16:

```cove
// rsqrtss gives 12 of float's 24 bits. rsqrtf adds one Newton–Raphson step, y' = y (1.5 - 0.5 x y²), which about
// doubles them. rsqrtd multiplies y by the series of 1 / sqrt(1 - e) for e = 1 - x y², which rsqrtss's documented
// error, 1.5 · 2^-12, keeps below 7.33e-4 in size on any processor. The series stops at e⁴: its e⁵ term, over that
// range, is folded into the e and e³ terms, the 2.2e-14 and 1.652e-7 below. y has 24 bits, so y² is exact.
```

```cove
    double y = _mm_cvtss_f32(_mm_rsqrt_ss(_mm_set_ss((float)x)));
    double e = 1 - x * (y * y);
    double p = (0.5 - 2.2e-14 + 0.375 * e) + (e * e) * ((0.3125 + 1.652e-7) + 0.2734375 * e);

    return y + (y * e) * p;
```

---

## Ordered Implementation Steps

1. **Set up.** In the feature's worktree, record the base commit and the sizes by the formulas of `## Verification`. Run `make PROFILE=release`, `make bench-deps` and `make simdutf`. Copy `lib/` to a folder outside the tree, called `<old-lib>` below; `COVE_HOME=<old-lib>` makes the same compiler use the old library. Check: `cove test --filter math` in `tests/std` passes 96 tests.

2. **Tests.** Write the tests of `## Expected Behaviour` into `tests/std/source/math_test.cove`. Check with today's library: exactly `perspective_keeps_its_error_from_0_to_pi` fails, at the field of view 3.1415925, where today's error is about 2.2e-6; the other 107 pass.

3. **`perspective`.** Add `_cot_half_f` before `impl Mat4f` (line 1126) and `_cot_half_d` before `impl Mat4d` (line 2845), and change the four functions (lines 1236, 1262, 2955 and 2981), with their doc comments. Check: all 108 tests pass.

4. **`look_at`,** lines 1211 and 2930, with their doc comments. Check: the `look_at` and `unproject` tests pass.

5. **`inverse_affine`,** lines 1337 and 3056, then **`Mat3f::inverse`,** line 955, with their doc comments. Check: the inverse tests pass; `git diff` shows no change to `Mat3d::inverse` (line 2674).

6. **`determinant`** of `Mat4f` (line 981) and `Mat4d` (line 2700), and the cost in both traits. Check: the determinant tests pass.

7. **The quaternions:** `rotate` (lines 1559 and 3277), `to_mat4` (lines 1760 and 3470), `Quatd`'s `mul` (line 3503), with their doc comments. Check: the quaternion tests pass.

8. **`rsqrtd`** in `simd.x86_64.cove`, with both comments. Check: the `normalize` tests pass.

9. **`Quatf::slerp`,** lines 1682–1687. Check: the `slerp` tests pass, and `grep -n 'double cd' lib/std/math.cove` finds nothing.

10. **Error figures.** Write the remaining texts of `## Public API`: the sine and cosine texts, both `normalize`s, `rsqrtf`, and AArch64's two. Check: `grep -nE '2\.5 ulp from|4\.1 ulp from|9\.3e-8|0\.81 ulp|2\.4e-7|4\.4e-16|1\.3 ulp|1\.9 ulp|0\.99 ulp|1\.23 ulp' lib/std/math.cove lib/std/math/simd.*.cove` finds nothing.

11. **Format and size.** Run `cove fmt` on the changed files, `python3 tools/style_check.py`, and the size formulas. Over the budget, stop and simplify.

12. **Accuracy.** Write a throwaway program outside the tree that measures the figures of [Addendum: Error figures](#addendum-error-figures) through the real functions, at `-O2` and `-O2 -march=x86-64-v3`. Every result must stay within its "Documented" column. If one does not, correct the text to the truth, not the test to the text, and record it in the implementation notes.

13. **Other targets.** Run the math tests under UBSan, for AArch64 and for RISC-V 64 as `## Verification` says.

14. **Speed.** Run the old and the new library alternately, then the full math run, as `## Verification` says. Compare with [Addendum: Speed](#addendum-speed).

15. **Documents.** Make the changes of `## Documentation Impact`, then `make PROFILE=release api-docs` and `make docs`.

16. **Full test.** Run `make test` through the guarded wrapper the user's notes describe, one heavy run at a time.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `lib/std/math.cove` |
| Modify | `lib/std/math/simd.x86_64.cove` |
| Modify | `lib/std/math/simd.aarch64.cove` (comments only) |
| Modify | `tests/std/source/math_test.cove` |
| Modify | `docs/std/math.md` |
| Modify | `docs/performance/limits.md` |
| Modify | `docs/performance/results.md` |
| Modify | `.agents/ssot/std-math.md` |
| Regenerate | `docs/api/` (`make PROFILE=release api-docs`) |

---

## Expected Behaviour

All cases are unit tests in `tests/std/source/math_test.cove`, each for `float` and, with the suffix `_in_double`, for `double`. They passed with the new code and, but for the one named in step 2, with today's. Random inputs come from the file's generators.

| Test | Case | Expected, float / double |
| --- | --- | --- |
| `normalize_and_normalize_fast_are_within_their_errors`, in place of `normalize_fast_is_within_four_ulp_of_normalize` and its `double` sibling | 10,000 random vectors as `Vec2`, `Vec3` and `Vec4`, against a `double` / `long double` quotient | `normalize` within 2.5, 3 and 3.5 ulp; `normalize_fast` within 9 / 4.1 |
| `the_4x4_determinant_matches_its_minors` | 1,000 matrices of `random_mat4d`, against an expansion by 3×3 minors written in the test with `cross` and `dot` | within 2e-4 / 1e-12 |
| `inverse_affine_undoes_the_matrix` | 1,000 random affine matrices, the first column negated in every second one so the determinant is below 0 | the product with the matrix is the identity within 1e-5 / 1e-13; the last row `== (0, 0, 0, 1)` |
| `a_singular_inverse_affine_is_not_finite_and_does_not_trap` | a zero 3×3 with translation (1, 2, 3) | elements `[0].x` and `[3].x` not finite |
| `look_at_matches_the_double_one` (float only) | 1,000 eyes and targets in [-5, 5), `up` in [-1, 1) | `Mat4d::look_at` of the same inputs, within 1e-5 over the sine of the angle between `up` and the view direction |
| `look_at_frames_the_target_in_double` (double only) | the same ranges | within 1e-13: the eye goes to the origin, the target to (0, 0, −distance), `eye + up` to x = 0 with y above 0, at `up`'s length; the determinant is above 0 |
| `look_at_takes_the_lengths_its_range_allows` | distance and `up`'s length both 1e9 and both 1e-9 / both 1e76 and both 1e-76, from the origin along x | equal to the matrix for lengths 1 |
| `perspective_keeps_its_error_from_0_to_pi` | the fields of view 2^-20, 1e-3, the three floats around π/2, 3.14 and 3.1415925 (double: 2^-40, 1e-3, the three doubles around π/2, 3.14 and 3.14159265358), then random ones in [1e-3, 3.1415): 100,000, or 10,000 in double off x86-64; aspect 1.6 | x and y scales within 3.3e-7 / 1e-15 of `1 / tan`'s, relative; `perspective_gl`'s scales equal `perspective`'s |

`LONG_ANGLE_CASES`, the count for tests that use `long double`, moves from line 1209 up to the other counts, so the `perspective` test can use it.

These existing tests pin the rest and do not change: `rotate_matches_the_rotation_matrix`, `quatf_to_mat4_has_an_exact_last_row_and_column`, `a_product_rotates_by_its_right_factor_first`, `slerp_matches_a_double_slerp` (3e-7 / 1e-15), `the_3x3_inverse_undoes_the_matrix`, and the two determinant tests with exact results 24 and 261.

---

## Verification

1. **Size,** with `<base>` the commit of step 1:
    - code lines: `grep -cvE '^\s*($|//|/\*\*|\*)' lib/std/math.cove`, 1,327 at 4ed0e086;
    - all lines: `wc -l < lib/std/math.cove`, 3,513 at 4ed0e086;
    - code lines added: `git diff -U0 <base> -- lib/std/math.cove | grep '^+[^+]' | grep -vE '^\+\s*($|//|/\*\*|\*)' | wc -l`;
    - `git diff --stat <base> -- src` is empty.
2. **Tests on the host,** in `tests/std`: `cove test --filter math`, then with `--release`, then with `--release --cflag -march=x86-64-v3`. Debug passes 108; each release run passes 106 and skips 2, which need asserts.
3. **UBSan and the other targets.** Copy `tests/std` outside the tree and append a `[build]` section to the copy's `cove.project` with the same entry in `cflags` and `ldflags`. A `--cflag` on the command line does not reach the link, which is why the study's UBSan run failed. The entries:
    - `["-fsanitize=undefined"]`;
    - `["--target=aarch64-linux-gnu"]`, run with `QEMU_LD_PREFIX=/usr/aarch64-linux-gnu QEMU_CPU=max` and `--timeout 60`, debug and `--release`;
    - `["--target=riscv64-linux-gnu"]`, likewise.

    `make test` runs the same configurations ([tests/run.sh:248](tests/run.sh#L248)). This step finds a failure sooner. All of them passed with the trial code.
4. **Speed, old against new.** Alone on an idle machine, through the wrapper in [Addendum: Speed](#addendum-speed), at least three runs each, in the order old, new, old, new. Judge by the ratio of contender to std, which is measured in one interleaved pair, not by std's time, which drifts between runs.
    - Every targeted row gains about what the table there shows.
    - No other row's median ratio falls by more than 5 %. If one does, run it again before looking for a cause.
5. **Speed, the published run.** `run.py`'s own `main`, through the wrapper's second form, measures `-O2`, `-O3`, clang 22 and Rust on LLVM 20. The new forms have not been run at `-O3` or with clang 22. A targeted row that is slower there than in today's `docs/performance/results.md` goes into the implementation notes and to the user.
6. **Documents:** `python3 tools/docs/gen_api.py --check`, `python3 tools/docs/prose_check.py docs/std/math.md docs/performance/limits.md`, `make docs`.
7. **Everything:** `make test` through the guarded wrapper.

AArch64's speed cannot be measured here, since no Arm hardware is at hand (`.agents/ssot/std-math.md`, decision 16). QEMU shows that the results are right, not how fast they are.

Each benchmark row calls one function, and no function of the table in `## Overview` appears in another's row. One run with every change therefore shows each change alone. `Mat3 inverse` calls `inverse_affine`, and the two have rows of their own.

---

## Documentation Impact

**`docs/std/math.md`**

- The Fast forms table (lines 147–156): the second column's title becomes "Error", and the rows:

    | Function | Error | Time |
    | --- | --- | --- |
    | `normalize`, `float` and `double` | within 2.5 ulp of each lane for two lanes, 3 for three, 3.5 for four | |
    | `normalize_fast`, `float` | within 9 ulp on any x86-64 processor and 5.1 on AArch64; the largest found are 4.3 and 3.2 | about 0.6 of `normalize`'s |
    | `normalize_fast`, `double` | within 3.1, 3.6 and 4.1 ulp for two, three and four lanes; on x86-64 only while the squared length is within `float`'s range | about 0.67 of `normalize`'s in a loop of independent calls; no gain where each call waits for the last |
    | `slerp`, `Quatf` | the largest found is 2.9e-7 | |
    | `slerp_fast`, `Quatf` | the largest found is 2.9e-5 from `slerp` | under half of `slerp`'s |
    | `slerp`, `Quatd` | the largest found is 5.4e-16 | |
    | `slerp_fast`, `Quatd` | the largest found is 2.9e-5 from `slerp`, the polynomial's error | about a quarter of `slerp`'s |

- One sentence before that table: "An error given as within a figure is a bound, derived or checked on every `float`; the others are the largest found in random searches."
- "refines it" in the paragraph after the table stays true.
- The Sine and cosine table (lines 165–170): the title becomes "Error", and its four figures, from the top:
    - "at most 9.5e-8 up to about 6,400";
    - "at most 1.51e-7 up to about 6,400";
    - "the largest found is 0.83 ulp; glibc's are within 0.52";
    - "at most 6.8e-8 up to 10^6, 1e-7 up to 2^27".
- How it works: "The 3×3 inverse takes its rows from three cross products" gains "and so does `inverse_affine`". Two new bullets:
    - "**`perspective`** takes the cotangent of half the field of view as one quotient of two short polynomials, with no branch, accurate from 0 to π."
    - "**`look_at`** normalizes the view direction and the side vector at the same time, so the length of `up` times the distance to the target must stay within about 1e-18 to 1e19 in `float`."
- The `slerp` bullet stays true.

**`docs/performance/limits.md`,** lines 57–69, the three math bullets, become these. Fill the ratios from the published run:

- "A math work makes 1,024 independent calls a pass, so clang may compute several calls of a contender's scalar code at once, which a program that calls once per frame does not get. In both flag sets it does so for cglm's look-at and 3×3 inverse, glm's 4×4 determinant and `Mat3d` inverse, and glam's look-at in `double` and `Quatd` product. With `x86-64-v3` it also does so for glm's `Vec3` and `Vec3d` normalize. std's functions are vector code within one call, so they cannot be combined across calls. std's remaining rows below 1 are mostly of this kind. The lowest is glm's `Vec3d` normalize with `x86-64-v3`, at `Ratio` <ratio> (0.382 in this plan's runs)."
- "`Vec3d` normalize at the default flags takes 1.35 times the contenders' time for another reason: std divides each of the three lanes, two SSE2 divisions, where they divide once and multiply, with a larger rounding error."
- "glibc picks an FMA form of `sinf`, `cosf`, `sincosf`, `sin` and `cos` at run time on a processor that has FMA, so glam and cglm, which call them, get FMA in the default-flag build, where std's inline code is SSE2."

The bullet on Quat to Mat4 goes, since the two extra shuffles are gone.

**`docs/performance/results.md`:** replace the math rows by the published run's. The header's two bullets on math rows (lines 7–13) become one, with the run's date.

**`.agents/ssot/std-math.md`**

- Decision 12: after "of at most 0.81 ulp" add "(a later search found 0.83, plan `std-math-faster-forms`)". Decision 25: "within 1e-7 below about 2^28" gains "as measured, 2^27 as a bound".
- New decisions under "User decisions of 2026-12-20, on plan `std-math-faster-forms`", from the next free number: the faster forms with their accepted losses, `Vec3d`'s `normalize` keeping its three divisions, and `Mat3d`'s inverse left out.
- Plan choices:
    - "the 3×3 inverse by cross products" becomes "`inverse_affine` by four-lane cross products, `Mat3f`'s inverse through it and `Mat3d`'s by its own";
    - "`rotate` as `v + 2u × (u × v + w v)`" becomes "`rotate` as `v + w t + u × t`, `t = 2u × v`";
    - "the quaternion product by four swizzle products with the sign by an `xor`" now holds for `Quatf` alone.

    Add the determinants, `perspective`'s branch-free cotangent, and the rule on error figures. The `rsqrtd` bullet keeps its AArch64 half; x86-64 becomes "the series to e⁴, bounded for any processor".
- Known gaps, line 132: rewrite. Rows below parity come from contenders' calls computed several at once, `Vec3d` normalize at the default flags from std's second division (decision of this plan), and `Mat3d` inverse. Perspective and Quat to Mat4 leave the list.

**Unchanged:** the spec, the tour, `docs/from-c.md`, the README, `docs/rationale/` and `docs/conventions.md` describe none of these bodies or figures.

---

## Potential Challenges

- **A search finds an error above a documented "largest found".** Expected over time. Raise the text's figure; the tests hold the bounds, not the figures.
- **FMA changes the last bits.** The same source gives other rounding with `x86-64-v3` and on AArch64. No test may compare these forms for equality across flags.
- **std's time drifts between runs.** Up to 15 % was seen on untouched rows on a busy machine. Compare ratios, and repeat.
- **`random_mat4d`'s matrices are well conditioned.** The tolerances of the inverse tests rely on it; do not use them on arbitrary matrices.

---

## Critical Files

- [lib/std/math.cove](lib/std/math.cove): `inverse_rigid` (line 1355), the precedent for a transpose with a translation; `to_mat3` (line 1745) over `to_mat4`; `_quat_of_rotation_f`, an internal helper before its `impl`.
- [lib/std/math/simd.x86_64.cove](lib/std/math/simd.x86_64.cove) and [lib/std/math/simd.aarch64.cove](lib/std/math/simd.aarch64.cove).
- [tests/std/source/math_test.cove](tests/std/source/math_test.cove), its helpers at lines 21–144.
- [.agents/ssot/std-math.md](.agents/ssot/std-math.md); [docs/conventions.md](docs/conventions.md), Doc comments; [WRITING.md](WRITING.md).
- [plans/implemented/std-math-slow-rows.md](plans/implemented/std-math-slow-rows.md), the last plan of this kind.

---

## Non-Goals

- **`Mat3d`'s inverse:** about 4 % slower at the default flags with the new form (user decision).
- **`Vec3d`'s `normalize` by one reciprocal division:** faster at the default flags, but less exact (user decision).
- **Choosing FMA at run time:** `perspective` no longer needs it.
- **Scalar forms for loops of many calls:** they make the single call slower.[^scalar-forms]
- **AArch64 timing,** and an AArch64 form of any of these functions: no hardware to measure on.
- **A test that a too long `up` fails in `look_at`:** the doc comment states the range; the result outside it is not a promise.

---

## Addendum: The cotangent

With `h` half the field of view and `x = h − π/4`, the function `R(x) = cot(h) · h / (π/2 − h)` is smooth and positive on all of [−π/4, π/4], since the quotient takes away cot's pole at 0 and its zero at π/2. Replacing `x` by `−x` swaps `h` and `π/2 − h`, so `R(−x) = 1 / R(x)`. Every such function can be written `(q + p) / (q − p)` with `p` odd and `q` even, where

`p / q = T(x) = (x − (π/4) tan x) / (π/4 − x tan x)`.

`T(x) / x` runs only from 0.27324 at 0 to 0.2827 at the ends, so short polynomials in `x²` fit it. The coefficients come from a Remez exchange for `T(x) / x ≈ P(z) / Q(z)`, `z = x²`, `Q(0) = 1`, on [0, π/4], in 45-digit arithmetic. The error is weighted by `2x / (1 − T²)`, which turns an error of `T / x` into the relative error of the cotangent.

| Type | Terms of P and Q after `Q(0) = 1` | Fit's largest relative error |
| --- | --- | --- |
| float | 2 and 2 | 6.3e-11 |
| double | 3 and 3 | 5.4e-17, half a unit of 2^-53 |

The rest of the error is rounding. `π/2 − h` is taken with π/2 in two parts, so its relative error stays small as the field of view nears π, where today's sine and cosine lose accuracy.

Largest relative error of the y scale, `[1][1]`, and of the x scale, `[0][0]`, in units of 2^-24 and 2^-53:

| Type and range | Flags | Today, y / x | New, y / x |
| --- | --- | --- | --- |
| float, every field of view from 2^-20 to 3.1415925 | default | 36.7 / 36.8 | 4.43 / 5.28 |
| float, 0.1 to 3 | default | 3.51 / 4.30 | 4.25 / 4.98 |
| float, every field of view | `x86-64-v3` | 36.7 / – | 4.17 / 4.90 |
| double, 25,000,000 random | default | 2.73 / 3.33 | 4.80 / 5.56 |
| double, 25,000,000 random | `x86-64-v3` | 2.73 / – | 4.76 / 5.29 |

The x scale has one rounding more than the y scale, `s * aspect`, so for any aspect it stays within 4.43 + 1 units, 3.24e-7. The documents say 3.3e-7.

---

## Addendum: The reciprocal square root

Let `y` be `rsqrtss`'s estimate for the float nearest `x`. Its error of at most 1.5 · 2^-12 and the rounding of `x` to `float` give `|e| = |1 − x y²| ≤ 7.326e-4`, below `E = 7.33e-4`.

The series is `1 / sqrt(1 − e) = 1 + e/2 + 3/8 e² + 5/16 e³ + 35/128 e⁴ + 63/256 e⁵ + …`. On [−E, E], the Chebyshev polynomial of degree 5 gives `e⁵ ≈ 5/4 E² e³ − 5/16 E⁴ e`, with an error of at most `E⁵ / 16`. So the `e³` coefficient rises by `63/256 · 5/4 E² = 1.652e-7`, the `e` coefficient falls by `63/256 · 5/16 E⁴ = 2.2e-14`, and what is left out is at most `63/256 · E⁵ / 16 = 3.3e-18`, 0.03 units of 2^-53.

Rounding: `y²` is exact, since `y` has 24 bits. The product `x y²` is rounded once and the subtraction is exact, so `e` is off by at most 2^-53, which counts half. The last addition adds half an ulp. The sum is at most about 1.04 ulp.

A C copy run from every float start within `rsqrtss`'s documented error, for 440,000 values of `x`, gave at most 1.027 ulp, and 0.53 with FMA. Today's form gives 1.24.

`rsqrtf` by the same method: one Newton–Raphson step leaves `1.5 · (1.5 · 2^-12)²`, 3.4 units of 2^-24, and its roundings add at most 2 units and half an ulp, 5.9 ulp in all. The same simulation gave 5.5.

---

## Addendum: slerp's stall

The study saw `Quatf::slerp` take 10.2 ns in one loop and 14 in another, at the default flags, with the same arithmetic. The cause is one instruction. The slow loop lacks an `xorps` that clears the register before `cvtss2sd`, the conversion of the cosine to `double`. `cvtss2sd` writes only the lower half of its register and so waits for whatever wrote the register last, which in a loop is the previous call's result. clang inserts the `xorps` only where its own estimate asks for it.

Removing that single instruction from the fast loop's assembly made it take 14.0 ns, the slow loop's time. With `x86-64-v3` both take 8.3.

The vector conversion `cvtps2pd` has no such input. The new form has about as many instructions as the old. It takes 10.4 to 10.6 ns at the default flags and 8.3 with `x86-64-v3`, the good case's times, in every loop tried. So the benchmark's row does not get faster; a caller's loop no longer depends on the compiler's choice. `Quatd::slerp` shows no such gap.

---

## Addendum: Error figures

Measured on an AMD Ryzen 9 7900 through the trial code, and on AArch64 under QEMU. "Every float" is an exhaustive check. The rest are random searches: 10^8 vectors, quaternion pairs or more at the default flags, 4 · 10^8 angles for `_sincos_d`, and fewer under QEMU.

| Function | Said today | Found, default flags | Found, `x86-64-v3` | Found, AArch64 | Documented from now on |
| --- | --- | --- | --- | --- | --- |
| `normalize`, float, 2 / 3 / 4 lanes, ulp | 2.5 | 2.38 / 2.73 / 2.76 | lower | lower | 2.5 / 3 / 3.5, derived |
| `normalize`, double | 2.5 | 2.38 / 2.60 / 2.80 | lower | lower | 2.5 / 3 / 3.5, derived |
| `normalize_fast`, float | 4.1; AArch64 3.1 | 4.16 / 4.29 / 4.16 | 4.12 / 4.05 / 4.10 | 3.07 / 3.15 / 3.13 | 9, AArch64 5.1, derived |
| `normalize_fast`, double | 2.6 | 2.56 / 2.75 / 2.81 (old form 2.65 / 2.78 / 2.97) | 2.10 / 2.40 / 2.60 | 2.24 / 2.48 / 2.66 | 3.1 / 3.6 / 4.1, derived |
| `rsqrtf`, every float, ulp | 2.5; AArch64 1.9 | 2.62 | 2.39 | 1.973 | 6, derived; AArch64 2 |
| `rsqrtd`, ulp | 1.3; AArch64 0.99 | 1.03 | 0.53 | 0.995 | 1.1, derived |
| `_sincos_f`, every float up to 6,433.98, sine / cosine | 9.3e-8 | 9.28e-8 / 9.45e-8 | 7.9e-8 | as `x86-64-v3` | 9.5e-8 |
| `_sincos_fast_f`, the same | 1.5e-7 | 1.475e-7 / 1.503e-7 | 1.38e-7 | as `x86-64-v3` | 1.51e-7 |
| `_sincos_d`, ulp | 0.81 | 0.816 / 0.826 | – | 0.79 | largest found 0.83 |
| `_sincos_fast_d`, up to 10^6 | 6.7e-8 | 6.705e-8 | – | – | 6.8e-8, derived |
| `Quatf::slerp` | 2.4e-7 | 2.84e-7 | 2.61e-7 | – | largest found 2.9e-7 |
| `Quatd::slerp` | 4.4e-16 | 5.3e-16 | – | – | largest found 5.4e-16 |
| `slerp_fast`, float / double | 2.9e-5 | 2.885e-5 / 2.862e-5 | – | – | largest found 2.9e-5 |

How the bounds follow, with `u` half the distance from 1 to the next number (2^-24 or 2^-53) and `n` lanes:

- **`normalize`:** the squared length is off by at most `n u`, its square root by half of that plus `u`. A relative error of `k u` is at most `k` ulp, and the division adds half an ulp: `(n + 3) / 2`. FMA only removes roundings.
- **`normalize_fast`:** the same `n / 2`, the estimate's own error in units of `u`, and half an ulp for the multiply. The estimate's is 6.4 for `rsqrtf` on x86-64, 2.6 on AArch64, and 1.54 for `rsqrtd` on both. In four lanes that gives 8.9, 5.1 and 4.04 ulp.
- **`_sincos_fast_d`:** the cosine fit's 6.70e-8 plus at most 1.5e-16 times the angle, from the rounding of the one-part reduction: 6.72e-8 at 10^6 and 8.7e-8 at 2^27, but 1.07e-7 at 2^28. So 1e-7 is a bound only up to 2^27. At 2^28 the largest found is 8.5e-8.

The other changed functions, default flags, in units of 2^-24 or 2^-53:

| Function, and what the error is relative to | float, today → new | double, today → new |
| --- | --- | --- |
| `look_at`, elements; eye and target in [-5, 5] | 15.2 → 11.4 | 15.0 → 12.8 |
| `determinant`, the sum of its terms' sizes | 5.21 → 5.56 | 4.86 → 5.02 |
| `determinant`, the same, `x86-64-v3` | 3.88 → 4.69 | 3.43 → 4.34 |
| `inverse_affine` | 6.14, unchanged | 6.13, unchanged |
| `rotate`, the point's length | 7.78 → 6.72 | 7.33 → 7.02 |
| `Quatd` product | – | 2.27 → 1.99 |

---

## Addendum: Speed

The repository's own harness at `-O2`, every change together, on an AMD Ryzen 9 7900 under WSL2 on 2026-12-20: three runs of today's library and three of the new one, in turn, each started on an idle machine. Times are medians, per call. "Gain" is the ratio of contender to std after, over the same ratio before: the median over the row's contenders. "Lowest ratio" is after the change, against the contender named; above 1, std is faster.

| Row | Default: ns before → after | Gain | Lowest ratio | `x86-64-v3`: ns before → after | Gain | Lowest ratio |
| --- | --- | --- | --- | --- | --- | --- |
| Perspective | 4.69 → 2.38 | 1.93 | 1.65 (glam) | 3.23 → 1.88 | 1.65 | 1.83 (DirectXMath) |
| Perspective in double | 9.21 → 2.79 | 3.31 | 3.21 (glam) | 8.25 → 2.25 | 3.62 | 3.93 (glam) |
| Look-at | 11.27 → 5.51 | 1.99 | 1.11 (cglm) | 11.08 → 5.21 | 2.10 | 0.99 (cglm) |
| Look-at in double | 14.15 → 8.83 | 1.58 | 0.81 (glam) | 14.40 → 7.05 | 2.02 | 0.94 (glam) |
| Mat4 determinant | 2.77 → 1.89 | 1.45 | 1.00 (glm) | 2.42 → 1.66 | 1.42 | 1.06 (glm) |
| Mat4d determinant | 3.76 → 2.41 | 1.54 | 0.91 (glm) | 3.28 → 2.08 | 1.59 | 0.82 (glm SIMD) |
| Mat4 inverse affine | 5.01 → 3.19 | 1.55 | 1.47 (glam) | 3.92 → 2.77 | 1.40 | 1.37 (glam) |
| Mat4d inverse affine | 5.26 → 5.07 | 1.02 | 1.07 (glam) | 4.33 → 3.30 | 1.33 | 1.50 (glam) |
| Mat3 inverse | 2.87 → 2.56 | 1.10 | 0.94 (glm) | 2.72 → 2.54 | 1.06 | 0.81 (cglm) |
| Quat rotate | 1.24 → 1.10 | 1.11 | 1.11 (glm) | 0.93 → 0.87 | 1.05 | 1.14 (glm) |
| Quatd rotate | 2.02 → 1.91 | 1.06 | 0.92 (glam) | 1.14 → 1.00 | 1.15 | 1.08 (glm) |
| Quat to Mat4 | 1.80 → 1.49 | 1.17 | 1.14 (DirectXMath) | 1.53 → 1.41 | 1.07 | 1.15 (DirectXMath) |
| Quatd to Mat4d | 2.10 → 2.06 | 1.02 | 1.09 (glam) | 1.74 → 1.63 | 1.07 | 1.38 (glam) |
| Quatd product | 1.64 → 1.45 | 1.11 | 0.92 (glm) | 0.97 → 0.90 | 1.08 | 0.91 (glm) |
| Vec3d normalize_fast | 3.13 → 2.63 | 1.15 | 1.06 (glm) | 2.21 → 1.85 | 1.19 | 0.58 (glm) |
| Quat slerp | 10.79 → 10.70 | 0.99 | 1.13 (cglm) | 8.71 → 8.64 | 1.01 | 1.33 (glam) |

- The 50 rows of functions this plan does not touch moved by −4 % to +5 % by the same measure. The largest fall is `Mat4 inverse rigid` with `x86-64-v3`, whose code does not change and whose time went from 1.02 to 1.03 ns.
- `slerp`'s row is level, as [slerp's stall](#addendum-slerps-stall) explains.
- Two earlier pairs of runs overlapped a graphics driver's installation. Their gains agree with these within 8 %, but single times in them were up to 1.85 times too long, so they are not in the table.
- The study measured its own forms a few hours earlier. Its gains agree with these within 5 % on every row but three. Float `perspective` gained 1.86 there with `x86-64-v3`, where its branch is learned, against 1.65 here. `Mat3d`'s inverse is left out here. Double `perspective` gains more here at the default flags, 3.31 against 2.97.

Latency, where each call waits for the last one's result, from a C loop over the emitted functions, ns a call, default flags and `x86-64-v3`:

| Function | Before | After |
| --- | --- | --- |
| `perspective`, float | 15.6, 13.6 | 11.7, 10.9 |
| `perspective`, double | 20.2, 18.7 | 13.3, 12.7 |
| `look_at`, float | 25.6, 26.2 | 18.4, 19.1 |
| `look_at`, double | 24.5, 32.3 | 18.3, 23.2 |
| `determinant`, float | 9.2, 9.2 | 9.1, 9.6 |
| `determinant`, double | 10.8, 11.8 | 9.4, 10.6 |
| `normalize_fast`, `Vec3d` | 16.5, 15.2 | 14.2, 12.9 |

**The wrapper.** `bench/compare/run.py` has no filter, so a small script outside the tree adds one. It needs the environment of [bench/CLAUDE.md](bench/CLAUDE.md): `ZIG`, `LLVM22_CONFIG`, and `PKG_CONFIG_PATH` and `CPLUS_INCLUDE_PATH` as the Makefile's `BENCH_ENV` sets them.

```text
import importlib.util, sys
ROOT, OUT = sys.argv[1:3]
spec = importlib.util.spec_from_file_location("run", ROOT + "/bench/compare/run.py")
run = importlib.util.module_from_spec(spec); sys.modules["run"] = run; spec.loader.exec_module(run)
original = run.run_cove
run.run_cove = lambda cove, args, project=run.HERE, env=None: original(cove, [args[0], "--filter", "math", *args[1:]], project, env)
cove, cxx = ROOT + "/build/release/cove", "/usr/lib/llvm-20/bin/clang++"

if OUT == "publish":    # the published run: every variant, the header and the tables on standard output
    sys.argv = ["run.py", cove, cxx, ROOT + "/build/compare-clang22/release/cove"]
    run.main()
else:                   # one -O2 run of both flag sets, for old against new
    run.check_dependencies(cxx)
    with open(OUT, "a") as out:
        for flag_set in run.flag_sets()[0]:
            run.build_foreign(flag_set, cxx)
            for p in run.measure(cove, [a for f in flag_set.cflags for a in ("--cflag", f)]):
                print(flag_set.name, p.work, p.contender, p.std, p.other, p.ratio, sep="\t", file=out)
```

Run it as `COVE_HOME=<old-lib> python3 wrapper.py <worktree> old1.tsv` and `COVE_HOME=<worktree>/lib python3 wrapper.py <worktree> new1.tsv`, and so on in turn. The published run needs `build/compare-clang22`, which the Makefile's `bench-compare` target builds.

---

## Notes

[^no-branch]: The study's form chose between two quotients by whether the field of view is below 90°. Its benchmark reused 8,192 angles, which the processor's branch predictor learned. With 1,048,576 angles that never repeat, half of them on each side of 90°, the study's form took 6.5 ns a call in float, against 4.9 for today's code and 3.6 for this plan's (6.5, 4.3 and 3.8 with `x86-64-v3`). In double the three took 8.3, 10.2 and 6.6 (8.1, 10.3 and 7.4). A real camera's field of view rarely crosses 90° between calls, but the branch-free form costs almost nothing in the repeated case and is shorter. Its largest float error is 4.43 units of 2^-24 against the branch form's 4.00, and in double 4.80 units of 2^-53 against 4.83.

[^look-form]: The transpose form takes the same time as a longer one that builds each column by hand, with a third of its lines. Its error is lower than today's, since the side no longer inherits the rounding of the normalized direction.

[^inv3]: A body of its own, the affine code without the translation, measured the same as the call to `inverse_affine`: clang removes the unused translation. For `double` the new form takes about 4 % longer than today's at the default flags, where four `double` lanes need two registers.

[^rotate-scale]: Today's comment says a quaternion that is not of length 1 scales the point by its squared length. It does not: the quaternion (0, 0, 0, 2) leaves the point as it is, with today's formula and the new one. Only the sandwich product `q v q*` would scale it by 4.

[^scalar-forms]: Scalar forms were tried in the study. The scalar 4×4 determinant in `double` gets faster in a loop with AVX2, 1.77 ns against 2.04, but one call that cannot be combined takes 3.19. The scalar float determinant was not combined at all, and the scalar 3×3 inverse was slower both ways.

---

## Implementation Notes

### The bound of `perspective` in `double`

The plan documents "the largest error found in its x and y scales is 6.3e-16", from 25,000,000 fields of view. A search over 2.5 · 10^9 found more, in units of 2^-53:

| Flags | y scale | x scale |
| --- | --- | --- |
| default | 5.33 | 6.08 |
| `x86-64-v3` | 5.18 | 5.76 |

So the doc comments state a bound instead, as `float`'s do: "within 1e-15 of the exact ones". This is the rule of [An error figure is a bound, or is called the largest found](#an-error-figure-is-a-bound-or-is-called-the-largest-found). The code is the plan's, and the test checks 1e-15 as planned. [The `float` bound](#the-bound-of-perspective-in-float) is below.

The derivation, with `u` = 2^-53, `H` and `L` the two parts of π/2, `Q` the `double` π/4, and `hu(r)` half an ulp of the largest size that a result `r` can have:

1. `h = fov_y / 2` is exact.
2. `H − h` is exact for `h ≥ H/2`, by Sterbenz's lemma, and off by at most `hu` below that. Adding `L` rounds once more. `H + L` differs from π/2 by 1.5e-33, which is 0.2 `u` of the smallest `o`, 6.1e-17.
3. `x = h − Q` is off by `|Q − π/4|`, 3.1e-17, and by a rounding, which is absent for `Q/2 ≤ h ≤ 2Q`.
4. Every multiply and add of `z`, `p`, `v`, `v + p` and `v − p` adds its `hu`, and the errors of its operands pass through it. The errors of `p` and `v` move the numerator and the denominator together. So `p`'s counts `1/(1 + v + p) + 1/(1 + v − p)` times and `v`'s the difference of those two.
5. The products `o (v + p)` and `h (v − p)` and the two last additions each add their `hu`.
6. The quotient rounds once, at most 1 `u`. The x scale has one more rounding, `s * aspect`, at most 1 `u` for any aspect.
7. The fit's error, with the coefficients as the `double`s they are, is at most 8.6e-17, 0.78 `u`, by 60-digit arithmetic at 4,000 points. The plan's 5.4e-17 does not include the coefficients' rounding.
8. FMA drops roundings of this list and adds none.

A script added these up with upper bounds over each of 198,946 intervals of `h`, which cover 2^-52 to π/2 − 2^-47, and over each of the 64 `double`s nearest π/2. Below 2^-52 `x` and `o` no longer change, and the other roundings repeat with each power of two of `h`. The result is 7.13 `u` for y and 8.13 `u` for x, 9.03e-16. The two products of small errors that the sum leaves out are below 1e-14 `u`. The bound assumes that the scales, `s * aspect` and `h (v − p)` are normal numbers. That excludes only fields of view below about 1e-307 and aspects of such sizes.

### The bound of `perspective` in `float`

The plan documents 3.3e-7 for the x scale with any aspect, from the y scale's 4.43 units of 2^-24 and one more for `s * aspect`. That is false, since 4.43 includes a division whose rounding can cancel a part of the error, and the x scale has a division of its own. The audit found 5.59 units, 3.3303e-7, at a field of view of `0x1.c57cfep-9` and an aspect of `0x1.01d268p+0`. The plan's 5.28 is for one aspect.

The error of `c / s` before any division is at most 3.73 units by default and 3.31 with `x86-64-v3`, over every `float` field of view from 2^-100 to 3.1415925. The product and the quotient add at most one unit each, so the x scale is within 5.73 units, 3.42e-7, for any aspect that leaves `s * aspect` and the scale normal numbers. The doc comments say 3.5e-7. The test checks that figure with random aspects too, and has the pair above as a case, which fails with 3.3e-7.

### Other figures raised

The plan expects a larger search to raise a "largest found" figure. These did, with the searches run through the real functions:

| Text | Plan | Found | Documented |
| --- | --- | --- | --- |
| `normalize_fast` in `float`, x86-64 | 4.3 ulp | 4.603, `Vec4f`, the audit's search near powers of two | 4.7 |
| `normalize_fast` in `float`, AArch64 | 3.2 ulp | 3.69, `Vec4f`, 2 · 10^8 vectors under QEMU | 3.7 |
| `_sincos_d` and `DoubleVector`'s `sin` | 0.83 ulp | 0.837, 4 · 10^8 angles | 0.84 |
| `Quatd::slerp` | 5.4e-16 | 5.58e-16, 10^9 pairs | 5.6e-16 |

The bounds of 9, 5.1, 3.1 to 4.1, 6 and 1.1 ulp held in every search, in the ranges below. So did 9.5e-8 and 1.51e-7 on every `float` angle, also on AArch64, whose results equal `x86-64-v3`'s bit for bit.

The derived bounds needed three additions, which the audit's first two rounds led to:

- **Ranges:** the derivation takes each rounding relative to its result, which fails where a result is subnormal. A lane's square can be subnormal while the squared length is not. So `normalize` and `normalize_fast` now give the squared lengths their bounds hold for, from 1e-30, or 1e-290 in `double`. Such a rounding is then below 2e-8 of a unit. `rsqrtss` takes a subnormal number for 0, so `normalize_fast` in `float` gives infinite lanes there.
- **`0.5 * x`:** it loses a bit when `x` is in the lowest power of two of the normal range. `rsqrtf` on x86-64 has 3.54 ulp there against 2.62 for every `float` from 2^-125 up, so its text starts at 2^-125. `rsqrtd` on AArch64 starts at 2^-1021 for the same reason. Taking the half of `y` in place of `x` would remove the limit of `rsqrtf` with the same number of operations, but the plan keeps that code.
- **Powers of two:** the bounds count ulps of the result. Where the exact quotient is just below a power of two and the result at or above it, the last rounding can be a whole ulp of the exact quotient. In its ulps the derivation allows half an ulp more there. The largest errors found at such places are 2.23, 2.65 and 2.82 for `normalize` in `float`, below the bounds in those ulps too.

On AArch64, `rsqrtd`'s 1.1 is half an ulp for the rounding of `0.5 x y²` before the fused subtraction, half for the last fused add, and under 0.01 for the square of the second step's error.

`slerp`'s two texts say "on the same path". Two quaternions at a dot product of almost 0 have two equally short paths, and a `float` slerp may then take the other one than the `double` slerp. The search met such a pair. The old form behaves the same way.

Some figures of the addendum that no document states rose with a longer search too. These are the largest of 10^9 random inputs a function at the default flags, the same inputs for both forms, in units of 2^-24 or 2^-53:

| Function | float, old → new | double, old → new |
| --- | --- | --- |
| `determinant` of a 4×4 | 4.98 → 5.65 | 5.15 → 5.68 |
| `look_at` | 18.2 → 13.6 | 19.1 → 14.3 |
| `rotate` | 7.76 → 6.99 | 7.36 → 7.33 |
| `Quatd` product | – | 2.28 → 2.07 |
| `inverse_affine` | 6.42, unchanged | 6.54, unchanged |

### Speed

Three runs of each library in turn, at `-O2` on an idle machine, gave the gains of the plan's table within 0.04. No other row's median ratio fell by more than 2 %. `Quat slerp`'s row is level, as planned: 0.98 and 1.00.

At `-O3` the published run compares with the tables of 2026-12-19. The factors are about those at `-O2`. Two rows are level, as at `-O2`: `Mat4d inverse affine` at the default flags, 1.00, and `Quat slerp`, 0.98 and 1.01. The determinants gain less at the default flags, 1.39 for both types, because clang compiles the old forms better at `-O3`. With clang 22 two of the changed rows are a little slower than before, so they were measured again, old and new in turn, twice each:

| Row, with clang 22 | ns before → after | Gain |
| --- | --- | --- |
| Quat rotate, `x86-64-v3` | 0.94 → 0.98 | 0.93 |
| Quatd rotate, default | 2.01 → 2.08 | 0.96 |

Cove compiles with clang 20, where the same rows gain 1.05 and 1.05. `rotate` keeps the plan's form.

The math rows were published twice, since something else on the machine disturbed both runs at times. `docs/performance/results.md` holds the first, which had fewer figures with a spread above 6 %: 47, against 82.
