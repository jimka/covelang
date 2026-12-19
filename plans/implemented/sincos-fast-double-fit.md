---
depends-on: [std-math-slow-rows]
---

# Cephes' Sine in the Fast Kernels — Implementation Plan

## Overview

Both fast sine and cosine kernels of `lib/std/math.cove` take Cephes' degree-7 sine in place of the degree-5 fit. They are `_sincos_fast_f` ([lib/std/math.cove:199](lib/std/math.cove#L199)), behind `FloatVector`'s `sin_fast`, `cos_fast` and `sincos_fast` for `Vec3f` and `Vec4f`, and `_sincos_fast_d` ([lib/std/math.cove:1929](lib/std/math.cove#L1929)), behind `DoubleVector`'s for `Vec2d`, `Vec3d` and `Vec4d`. In odd quadrants a kernel's cosine output is the sine polynomial's result (the quadrant's swap), so today both outputs carry the degree-5 sine's 9.39e-7. Cephes' sine is off by at most 5.6e-9, so the unchanged degree-6 cosine's 6.70e-8 becomes the bound of both outputs. A C copy of the kernels measured:

| Kernel | Error today | Error with Cephes' sine | Time, `-O2` / AVX2 |
| --- | --- | --- | --- |
| `_sincos_fast_d` | 9.39e-7 | 6.7e-8 up to 10^6, 8.5e-8 up to 2^28 | +5.5% / +6.5%, still over twice as fast as `_sincos_d` |
| `_sincos_fast_f` | 1.01e-6 | 1.5e-7, from `float` rounding | unchanged: no instruction added |

The code change is the `double` kernel's sine line, the `float` kernel's packed polynomial, and the deletion of `FAST_SIN1` and `FAST_SIN2`, which nothing uses afterwards. The rest is text: the kernels' doc comments, the `FloatVector` and `DoubleVector` doc comments that state their errors and costs, `docs/std/math.md`, the regenerated `docs/api/`, `.agents/ssot/std-math.md`, four test tolerances, a benchmark comment and the re-measured `Vec4 sincos_fast` and `Vec4d sincos_fast` rows of `docs/performance/results.md`.

**Budget (hard):** `lib/std/math.cove` goes from 1,310 to at most 1,307 code lines (the size formula of `## Verification`), with at most 5 code lines added in its diff; at most 3,494 lines in all (3,490 today). Nothing in `src/`. Tests change four tolerances, no new lines.

---

## Architecture Decisions

### User decisions this plan carries out

- **Decision 25** (2026-12-19): a later plan fits a tighter sine so that `_sincos_fast_d`'s cosine meets 1e-7. This plan is that plan.
- **Answer of 2026-12-19:** `_sincos_fast_f`'s packed polynomial takes Cephes' degree-7 sine in its zero-coefficient slot, at no instruction's cost, and the `float` fast forms' error falls from 1.01e-6 to about 1.5e-7. This replaces decision 13's degree-5 sine for the `float` fast forms; its degree-6 cosine stays. Step 12 records it in the ssot as decision 27.

### Cephes' degree-7 sine, the constants already in the file

Both fast kernels' sine becomes `r + r z (SIN1_F + SIN2_F z + SIN3_F z²)` with `z = r²`. `SIN1_F`, `SIN2_F` and `SIN3_F` ([lib/std/math.cove:78](lib/std/math.cove#L78)) are Cephes' `sinf` coefficients, which `_sincos_f` ([lib/std/math.cove:122](lib/std/math.cove#L122)) already evaluates and the file already credits. The precedent is `_sincos_f`, which pairs the same sine with a cosine after the same reduction; each fast kernel keeps its own reduction, cosine and select.[^why-cephes]

The fitting method is therefore a published fit: Cephes Math Library, by Stephen L. Moshier, whose terms say it may be used freely. Its credit at the file's header (line 54) and above the constants (line 77) gains the fast kernels.

`SIN1_F` to `SIN3_F` are `float` constants. In `_sincos_fast_d` a `float` scalar with a `Vec4d` operand converts to `double` without loss, so spec 7.11 allows it as written, and the polynomial evaluates in `double` with the coefficients' exact values.[^float-coefficients]

### The `float` kernel fills its zero slot

`_sincos_fast_f` evaluates `p = (C z + B) z + A` over eight lanes, the sine in lanes 0–3 and the cosine in lanes 4–7. Today `C`'s sine lanes are 0, so the sine is degree 5. With `SIN3_F` there, `SIN2_F` in `B`'s sine lanes and `SIN1_F` in `A`'s, the sine is degree 7 and the instruction sequence is the same: the constants change, not the operations.[^zero-slot]

### `FAST_SIN1` and `FAST_SIN2` go

After both kernels take Cephes' sine, nothing reads `FAST_SIN1` or `FAST_SIN2`, so both constants and `_sincos_fast_f`'s locals `s1` and `s2` are deleted. `FAST_COS1` and `FAST_COS2` stay, with `_sincos_fast_f`'s locals `c1` and `c2`.

### The cosine stays, and bounds both outputs

`FAST_COS1` and `FAST_COS2` keep the degree-6 cosine `1 − r²/2 + c1 r⁴ + c2 r⁶`, off by at most 6.70e-8. With the sine at 5.6e-9, each output is off by at most 6.70e-8 plus the reduction's and the arithmetic's errors, whichever quadrant feeds it.[^cosine-bound]

### The documented errors

The doc comments and the guide state the errors step 5 measures, as today's text does for 9.4e-7 and 1.01e-6. The expected figures are the larger of `-O2` and `-O2 -march=x86-64-v3`, from a C copy of the kernels over 20,000,000 random angles per range ([Addendum](#addendum-measurements)):

| Kernel | Angles up to | Error, sine and cosine | Text |
| --- | --- | --- | --- |
| `_sincos_fast_d` | 10^6 | 6.7e-8 (the cosine fit's 6.70e-8) | "at most 6.7e-8 up to 10^6" |
| `_sincos_fast_d` | 2^28 (2.68e8) | 8.5e-8 | "within 1e-7 below about 2^28", today's range, now for 1e-7 |
| `_sincos_fast_d` | 10^9 | 1.35e-7 | named as past the range |
| `_sincos_fast_f` | 4π and 6,400 | 1.5e-7 | "at most 1.5e-7", over `_sincos_f`'s range |

The `double` error grows with the angle because π/2 in one part, `HALF_PI_D`, and the product `k · HALF_PI_D` are rounded. Its doc comment states the measured figures rather than today's worst-case estimate, "up to about 1.5e-16 times the angle", which would put 2^28 at 1.07e-7 and contradict the measured range.[^range] The `float` error is the cosine fit's 6.7e-8 plus `float` rounding; the accurate `float` kernel's is 9.3e-8.

### Cost

`_sincos_fast_d` does two multiplies and six multiply-adds after the reduction, where today's does five. Its sine's chain after `z` becomes three multiply-adds, the cosine's length, so the extra one adds work but not latency. The C copy measured 1.32 → 1.39 ns an angle at `-O2` (+5.5%) and 0.49 → 0.52 ns with AVX2 (+6.5%), against 3.0 and 1.52 ns for `_sincos_d`, so the `double` fast forms stay 2.1 and 2.9 times as fast as the accurate ones. `_sincos_fast_f` measured 0.85 and 0.39 ns before and after.[^cost]

### Benchmark rows: `Vec4 sincos_fast` and `Vec4d sincos_fast`, at both flag sets

Only the two fast kernels change. `FloatVector`'s and `DoubleVector`'s fast forms call them, and two works of `make bench-compare` time those forms: `Vec4 sincos_fast 1,024` (contenders glm, glm SIMD and DirectXMath's estimate) and `Vec4d sincos_fast 1,024` (glm and glm SIMD). Step 10 runs the math rows, as plan `std-math-slow-rows` did, and pastes those two works' rows, at both flag sets, into `docs/performance/results.md`. A header bullet names their run, as the header already does for the `fs::` and `path::normalize` rows. The same run's `Vec4 sincos` and `Vec4d sincos` rows give the accurate forms' times to compare.

### Order with plan `vec2f-fast-sincos`

Plan `vec2f-fast-sincos` builds its two-lane fast kernel from `_sincos_fast_f`'s polynomial and its constants. It depends on this plan and runs after it, so it narrows the polynomial this plan writes (with `SIN1_F` to `SIN3_F`, not the deleted `FAST_SIN1` and `FAST_SIN2`) and states this plan's 1.5e-7.

---

## Implementation

`_sincos_fast_d`'s sine line, replacing line 1935; every other line of its body stays:

```cove
    Vec4d sine = ((SIN3_F * z + SIN2_F) * z + SIN1_F) * (z * r) + r;
```

`_sincos_fast_f`'s locals and polynomial, replacing lines 206–212 (`s1` to `c2` and `p`); the lines before and after stay:

```cove
    float c1 = (float)FAST_COS1;
    float c2 = (float)FAST_COS2;

    Vec8f32 p = ((Vec8f32){ SIN3_F, SIN3_F, SIN3_F, SIN3_F, c2, c2, c2, c2 } * z +
                 (Vec8f32){ SIN2_F, SIN2_F, SIN2_F, SIN2_F, c1, c1, c1, c1 }) * z +
                (Vec8f32){ SIN1_F, SIN1_F, SIN1_F, SIN1_F, -0.5f, -0.5f, -0.5f, -0.5f };
```

---

## Ordered Implementation Steps

1. **Branch.** Create the branch from `feature/std-math-slow-rows` (3090840b), where the fast kernels have today's form; `main` does not have them yet. Check: `grep -n 'Vec4d sine = (FAST_SIN2' lib/std/math.cove` finds line 1935.

2. **Kernels and constants** in `lib/std/math.cove`:
    - Replace line 1935 and lines 206–212 with the code of `## Implementation`.
    - Delete `FAST_SIN1` and `FAST_SIN2` (lines 85–86).
    - Line 84, "The fast forms' minimax fit on [0, π/4]: sine r + s1 r³ + s2 r⁵, cosine 1 - r²/2 + c1 r⁴ + c2 r⁶.", becomes "The fast kernels' cosine, a minimax fit on [0, π/4]: 1 - r²/2 + c1 r⁴ + c2 r⁶." `FAST_COS1` and `FAST_COS2` and their trailing comments stay.
    - Line 54: "_sincos_f's and _sincos2_f's polynomials are Cephes' sinf and cosf" becomes "_sincos_f's and _sincos2_f's polynomials, and the fast kernels' sine, are Cephes' sinf and cosf"; rewrap the comment to 120 columns.

    Check: `grep -n 'FAST_SIN' lib/std/math.cove` finds nothing.

3. **The kernels' doc comments** in `lib/std/math.cove`:
    - `_sincos_fast_f` (lines 183–198), description: "The sine and cosine of each lane, estimated: `_sincos_f`'s reduction, then Cephes' degree-7 sine, `_sincos_f`'s, and a degree-6 cosine fit on [-π/4, π/4] for this file: at most 1.5e-7 from the true values measured, over `_sincos_f`'s range." Its `Cost:` keeps its operation count ("two multiplies and three multiply-adds over eight lanes in place of three and four") with step 10's times.
    - `_sincos_fast_d` (lines 1910–1928), description:

        > The sine and cosine of each lane, estimated: `_sincos_fast_f`'s reduction by π/2, here in one part, and its polynomials in double lanes: at most 6.7e-8 from the true sine and cosine for angles up to 10^6 in size measured, the cosine fit's error, which the quadrant's swap gives both. Rounding in the one-part reduction adds an error that grows with the angle: 8.5e-8 measured up to 2^28 in size and 1.35e-7 up to 10^9 at `-O2`; angles of 2^51 · π/2 or more are not reduced.

        Its parameter line says "each below about 2^28 in size for an error within 1e-7, and below 2^51 · π/2 to be reduced". Its `Cost:` says "The reduction's two multiply-adds and a subtraction, two multiplies, six multiply-adds and the selects: … ns an angle at `-O2` on x86-64 and … ns with AVX2, four angles a call (`make bench-compare`)."

    Fill each "…" from step 10, and replace the error figures with step 5's where they differ. If step 5 measures more than 1e-7 up to 2^28 for `_sincos_fast_d`, write the largest power of two it measures within 1e-7 here and in steps 4, 8 and 12.

4. **`FloatVector`'s and `DoubleVector`'s doc comments** in `lib/std/math.cove`:
    - `FloatVector`'s `sin_fast` (lines 466–478): "The sine of each lane, estimated by Cephes' degree-7 sine and a degree-6 cosine polynomial: at most 1.5e-7 from the true value for `sin`'s angles measured." Its `Cost:` says "of degree 7 and 6" where it says "of degree 5 and 6", with step 10's times.
    - `FloatVector`'s `cos_fast` (lines 480–490): "The cosine of each lane, estimated by `sin_fast`'s polynomials, with its error."
    - `DoubleVector`'s trait doc comment (line 1953): "the `_fast` ones trade accuracy for speed, and are no more accurate than the float ones." becomes "the `_fast` ones trade accuracy for speed."[^trait-text]
    - `DoubleVector`'s `sin_fast` (lines 2195–2207): "The sine of each lane, estimated by the `float` fast polynomials in `double` lanes: at most 6.7e-8 from the true value for angles up to 10^6 in size measured, the cosine's error, and within 1e-7 below about 2^28." Its `Cost:` says "A reduction by π/2 and a degree-7 polynomial, with the cosine's degree-6 one: at most `sincos_fast`'s … ns a lane at `-O2` on x86-64, … ns with AVX2.", with step 10's times.
    - `DoubleVector`'s `cos_fast` (lines 2209–2218) keeps "estimated by the `float` fast polynomials in `double` lanes, with `sin_fast`'s error".

    `Vec2f`'s fast forms (lines 584–609) keep their doc comments: they return the accurate forms (decision 26). Check: `grep -n 'no more accurate\|degree-5\|1\.01e-6\|9\.4e-7' lib/std/math.cove` finds nothing.

5. **Accuracy.** Measure as plan `std-math-slow-rows` did: a scratch `.cove` file under the scratchpad that calls `Vec4d`'s and `Vec4f`'s `sincos_fast()`, which return the kernels' results unchanged, on 20,000,000 random angles per range. It keeps the largest absolute error of the sine and of the cosine against C's `sin` and `cos` in `double`, and runs with `cove run` at `-O2` and at `-O2 -march=x86-64-v3`. Ranges: `Vec4d` 1,000, 10^6, 2^28 and 10^9; `Vec4f` [-4π, 4π] and [-6400, 6400]. Record the table in the plan's implementation notes. A `double` figure above 6.8e-8 up to 10^6, or a `float` figure above 1.6e-7, is a finding to stop on.

6. **Tests** in `tests/std/source/math_test.cove`:
    - `float_kernels_within_their_error` (line 636): the two `_sincos_fast_f` tolerances `1.1e-6` become `1.6e-7`.
    - `the_fast_forms_are_within_their_error` (line 706): both `1.2e-6f` become `2.5e-7f`, since it compares with the accurate forms, which are off by up to 9.3e-8 themselves.
    - `the_fast_double_kernel_is_within_its_error` (line 1257): both tolerances `1e-6` become `1e-7`. Its ranges, half up to 1000 and half up to 2^28, stay.
    - `the_fast_forms_are_within_their_error_in_double` (line 1317): both tolerances `1e-6` become `1e-7`.

    Check: `build/release/cove test tests/std --filter math` (or the debug build) passes.

7. **Benchmark comment.** In `bench/compare/source/math_test.cove` line 936, the comment of `SINCOS_TOLERANCE` becomes "the fast polynomials against exact forms". The value stays.

8. **Guide.** In `docs/std/math.md`:
    - The table row at line 168 becomes `| `float` `sin_fast`, `cos_fast`, `sincos_fast` | Cephes' degree-7 sine and a degree-6 cosine fit; `Vec2f`'s are its accurate forms | 1.5e-7 | … / … |`.
    - The row at line 170 becomes `| `double` `sin_fast`, `cos_fast`, `sincos_fast` | the `float` fast polynomials in `double` lanes | 6.7e-8 up to 10^6, 1e-7 up to about 2^28 | … / … |`.
    - Both rows take step 10's times. The How it works bullet (lines 182–188) stays: "the `float` fast polynomials in `double` lanes" is still true.

9. **API reference.** Build the worktree's release cove under the lock and run `make PROFILE=release api-docs`, so `docs/api/` matches the new doc comments. Check: `python3 tools/docs/gen_api.py --check` passes.

10. **Benchmark.** Run the math rows alone, through the wrapper of `## Verification`, alone on the machine. Paste the `Vec4 sincos_fast 1,024` rows (glm, glm SIMD and DirectXMath; today lines 285–287 and 698–700) and the `Vec4d sincos_fast 1,024` rows (glm and glm SIMD; today lines 344–345 and 757–758) into `docs/performance/results.md` in place of today's. Add a header bullet after the math bullet (line 7): "The `Vec4 sincos_fast` and `Vec4d sincos_fast` rows come from a later run of their own, on <date>, with the same machine and tools." Put std's times, per angle, into steps 3, 4 and 8's "…". Record the `Vec4 sincos`, `Vec4 sincos_fast`, `Vec4d sincos` and `Vec4d sincos_fast` rows in the implementation notes. Stop and report if, at either flag set, `Vec4d sincos_fast` is not at least twice as fast as `Vec4d sincos`, `Vec4 sincos_fast` is not faster than `Vec4 sincos`, or `Vec4 sincos_fast`'s ratio against DirectXMath falls below 1.

11. **Generated code.** `cove emit` a scratch file calling `Vec4f`'s and `Vec4d`'s `sincos_fast()`, which inline the kernels, each in a function of its own. Compile it with clang 20 `-O2 -S` and `-O2 -march=x86-64-v3 -S`. Check that there is no call and no stack spill, that the `float` kernel's instruction count equals today's (52 and 29, from plan `std-math-slow-rows`'s notes), and record the `double` kernel's counts beside today's.

12. **ssot.** In `.agents/ssot/std-math.md`:
    - Decision 13 (lines 47–49) gains at its end: "Decision 27 replaces the fast forms' degree-5 sine."
    - Decision 25 (line 73) gains at its end: "Plan `sincos-fast-double-fit` (2026-12-19) does so with Cephes' degree-7 sine: both outputs are documented at 6.7e-8 up to 10^6 and within 1e-7 below about 2^28."
    - After decision 26, add under a heading line "User decision of 2026-12-19, on plan `sincos-fast-double-fit`:": "27. The fast kernels, `float` and `double`, take Cephes' degree-7 sine, the accurate `float` kernel's, in place of the degree-5 fit; their degree-6 cosine fit stays. In `_sincos_fast_f` the sine fills the packed polynomial's zero-coefficient slot at no instruction's cost, and the `float` fast forms' error falls from 1.01e-6 to 1.5e-7."
    - Plan choices, plan `std-math-slow-rows`'s line (line 107): "the fast kernels take the fit in `double` too" becomes "the fast kernels take the same polynomials in `double` too (Cephes' sine since decision 27)".

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `lib/std/math.cove` |
| Modify | `tests/std/source/math_test.cove` |
| Modify | `bench/compare/source/math_test.cove` |
| Modify | `docs/std/math.md` |
| Modify | `docs/api/` (regenerated by `make api-docs`) |
| Modify | `docs/performance/results.md` |
| Modify | `.agents/ssot/std-math.md` |

---

## Expected Behaviour

| Case | Expected |
| --- | --- |
| `_sincos_fast_d`, random angles in [-1000, 1000] (unit test) | sine and cosine each within 1e-7 of `sin` and `cos` (expected 6.7e-8) |
| `_sincos_fast_d`, random angles up to 2^28 in size (unit test) | both within 1e-7 (expected 8.5e-8) |
| `_sincos_fast_d((Vec4d){ -51.48, 2.0, 0.5, 3.0 })`, angles in quadrants 3, 1, 0 and 2 | both within 1e-7; −51.48 is the angle whose cosine, taken from the sine polynomial, was 8.4e-7 off before |
| `_sincos_fast_f((Vec4f){ 0.5f, 2, 3, -2 })` and random angles in [-4π, 4π] and [-6400, 6400] (unit test) | both within 1.6e-7 of `sin` and `cos` (expected 1.5e-7) |
| `v.sin_fast()`, `v.cos_fast()` against `v.sin()`, `v.cos()`, random `Vec4f` in [-4π, 4π] (unit test) | within 2.5e-7 |
| The same for random `Vec4d` (unit test) | within 1e-7 |
| `sincos_fast()` against `sin_fast()` and `cos_fast()`, all vector shapes (existing tests, lines 693 and 1286) | equal |
| `Vec2f`'s fast forms (existing test) | equal to its accurate forms, as today |
| Benchmark rows (manual, step 10) | `Vec4d sincos_fast` about 6% slower than today's 1.29 and 0.52 ns and at least twice as fast as `Vec4d sincos`; `Vec4 sincos_fast` at today's 0.87 and 0.43 ns within noise, faster than `Vec4 sincos` and DirectXMath's estimate |

The −51.48 case is covered by the random angles; it needs no test of its own.

---

## Verification

1. **Size:** `grep -cvE '^\s*($|//|/\*\*|\*)' lib/std/math.cove` gives at most 1,307; `wc -l < lib/std/math.cove` gives at most 3,494; `git diff -U0 3090840b -- lib/std | grep '^+[^+]' | grep -vE '^\+\s*($|//|/\*\*|\*)' | wc -l` gives at most 5; `git diff --stat 3090840b -- src` is empty.
2. **Style and docs:** `python3 tools/style_check.py` finds nothing in `lib/`; `python3 tools/docs/gen_api.py --check` passes after step 9; no public doc comment names `_sincos_fast_f` or `_sincos_fast_d`.
3. **Tests:** step 6's targeted run, then `make test` through the guard, which runs the math tests in every std configuration. That includes the AArch64 and RISC-V 64 QEMU runs, where `float<8>` is two registers.
4. **Accuracy and generated code:** steps 5 and 11.
5. **Benchmark, math rows only.** `bench/compare/run.py` has no filter, so run it through the wrapper of plan `std-math-slow-rows` (`plans/implemented/std-math-slow-rows.md`, `## Verification` item 5), which adds `--filter math` to each `cove test` call. Build `make bench-deps` and `build/compare-clang22` first, as the Makefile's `bench-compare` target does (line 246).
6. **Site:** `make docs` builds with `--strict`.

---

## Documentation Impact

- `lib/std/math.cove`: the doc comments of `_sincos_fast_f`, `_sincos_fast_d`, `FloatVector`'s `sin_fast` and `cos_fast`, `DoubleVector` and its `sin_fast`; the credit comment and the `FAST_` group comment (steps 2–4).
- `docs/api/`: regenerated (step 9); the `std::math` pages change where those doc comments do.
- `docs/std/math.md`: the sine and cosine table's two fast rows (step 8).
- `docs/performance/results.md`: the `Vec4 sincos_fast` and `Vec4d sincos_fast` rows and a header bullet (step 10).
- `.agents/ssot/std-math.md`: decision 27, the notes on decisions 13 and 25, and the plan choice (step 12).
- No spec, tour, rationale, README or `docs/from-c.md` text names the fast kernels' polynomials (`grep -rn 'sin_fast\|sincos_fast' docs/spec docs/rationale docs/tour.md docs/from-c.md README.md` finds nothing).

---

## Potential Challenges

- **Plan `vec2f-fast-sincos` runs after this one** and copies `_sincos_fast_f`'s polynomial. It must take this plan's constants and error, not the `FAST_SIN1`, `FAST_SIN2` and 1.01e-6 its text names today.
- **The `double` 1e-7 range depends on rounding at `-O2` without FMA,** where `k · HALF_PI_D` rounds. Step 5 measures both flag sets, and the larger figure goes into the text.
- **Benchmark noise** of a few percent can hide or exaggerate a one-multiply-add change. Step 10 runs alone on the machine and re-runs a row whose spread exceeds 2%.

---

## Critical Files

- `lib/std/math.cove`: `_sincos_f` (line 122, the precedent: Cephes' sine after the same reduction), `_sincos_fast_f` (line 199), `_sincos_fast_d` (line 1929), the constants (lines 74–88), `FloatVector`'s fast forms (lines 466–502), `DoubleVector` (line 1948).
- `.agents/ssot/std-math.md`: decisions 10, 13, 25 and 26.
- `plans/implemented/std-math-slow-rows.md`: its measurement method (step 9), its benchmark wrapper (`## Verification` item 5) and its implementation notes, which hold today's figures and instruction counts.
- `docs/conventions.md` (Doc comments): the layout of `Cost:` and the error statements.

---

## Non-Goals

- **A tighter cosine.** A refit with a free r² term reaches 3.22e-8 and would widen the `double` 1e-7 range, but both outputs already meet 1e-7 below the documented range.[^cosine-bound]
- **A two-part reduction in `double`.** It would hold the error at 6.7e-8 for every angle below 2^51 · π/2, for one more multiply-add; the brief asks for 1e-7, which one part meets below about 2^28, today's documented range.
- **A tighter `SINCOS_TOLERANCE`.** The benchmark's same-answer check stays at 2e-5 relative; it guards against wrong answers, not the documented error.

---

## Addendum: Measurements

**Fits.** Absolute error on [0, π/4] in exact arithmetic, from a Remez exchange in Python's `decimal` at 60 digits (Sollya is not installed). The exchange reproduces the file's current fits:

| Polynomial | Error |
| --- | --- |
| `FAST_SIN1`, `FAST_SIN2` (degree-5 sine, today's fast kernels) | 9.39e-7 |
| A degree-7 minimax sine, fit anew | 3.29e-9 |
| Cephes' `sinf`, `SIN1_F` to `SIN3_F` as `float` values | 5.63e-9 |
| `FAST_COS1`, `FAST_COS2` (degree-6 cosine, `1 − r²/2` fixed) | 6.70e-8 |
| Degree-6 cosine with the r² term free | 3.22e-8 |
| Degree-8 cosine, `1 − r²/2` fixed | 9.5e-11 |

**The kernels in C.** A C copy of today's and the new kernels with clang's vector extensions, 20,000,000 random angles per range, against glibc's `sin` and `cos` in `double`, `-O2` / `-O2 -march=x86-64-v3`:

| Kernel | Angles up to | Sine | Cosine |
| --- | --- | --- | --- |
| today's `_sincos_fast_d` | 1,000 | 9.39e-7 / 9.39e-7 | 9.39e-7 / 9.39e-7 |
| new `_sincos_fast_d` | 1,000 | 6.70e-8 / 6.70e-8 | 6.70e-8 / 6.70e-8 |
| new | 10^6 | 6.70e-8 / 6.70e-8 | 6.70e-8 / 6.70e-8 |
| new | 6.7e7 | 7.11e-8 / 6.87e-8 | 7.11e-8 / 6.88e-8 |
| new | 2^27 (1.34e8) | 7.54e-8 / 7.06e-8 | 7.55e-8 / 7.06e-8 |
| new | 2^28 (2.68e8) | 8.41e-8 / 7.43e-8 | 8.49e-8 / 7.44e-8 |
| new | 10^9 | 1.35e-7 / 9.45e-8 | 1.34e-7 / 9.43e-8 |
| today's `_sincos_fast_f` | 6,400 | 1.01e-6 / 9.97e-7 | 9.93e-7 / 1.00e-6 |
| new `_sincos_fast_f` | 4π | 1.41e-7 / 1.27e-7 | 1.50e-7 / 1.35e-7 |
| new `_sincos_fast_f` | 6,400 | 1.44e-7 / 1.35e-7 | 1.46e-7 / 1.35e-7 |

Time per angle over 1,024 angles in a loop of the benchmark's shape, best of 21 × 200 passes, on the Ryzen 9 7900 under WSL2:

| Kernel | `-O2` | `-O2 -march=x86-64-v3` |
| --- | --- | --- |
| accurate `_sincos_d` | 2.89–3.00 | 1.52–1.53 |
| today's `_sincos_fast_d` | 1.32 | 0.49 |
| new `_sincos_fast_d` | 1.39–1.40 | 0.52 |
| today's `_sincos_fast_f` | 0.85 | 0.39 |
| new `_sincos_fast_f` | 0.85 | 0.39 |

These agree with the `make bench-compare` rows of plan `std-math-slow-rows`: 3.04 and 1.57 ns for `Vec4d sincos`, 1.29 and 0.52 for `Vec4d sincos_fast`, 0.87 and 0.43 for `Vec4 sincos_fast`.

---

## Notes

[^why-cephes]: To meet 1e-7 in odd quadrants, the sine polynomial itself must be within 1e-7. A degree-5 sine on [0, π/4] reaches only 9.39e-7, so the degree must rise to 7. Of the degree-7 sines, Cephes' `sinf` is off by 5.63e-9 and a fresh minimax fit by 3.29e-9. Both are far below the cosine's 6.70e-8, which bounds both outputs. The fresh fit would therefore buy nothing measurable and would add three constants and their doc comments. Cephes' coefficients are already in the file, credited, and tested through `_sincos_f`.

[^float-coefficients]: The coefficients' `float` rounding is part of Cephes' polynomial: the 5.63e-9 above is measured with the `float` values, exactly converted to `double`. Writing them as `double` literals would add constants without changing the error.

[^zero-slot]: The multiply of `C` by `z` runs on all eight lanes whatever `C`'s sine lanes hold, so a nonzero `SIN3_F` there costs nothing. Measured: 0.85 ns at `-O2` and 0.39 with AVX2, before and after. The error falls to the cosine fit's 6.7e-8 plus `float` rounding, 1.5e-7 in all, against 9.3e-8 for the accurate `float` kernel, whose Estrin evaluation and degree-8 cosine cost one multiply and one multiply-add more over eight lanes.

[^cosine-bound]: The error of each output is the error of the polynomial that feeds it plus the error of `r`, which the sine and cosine pass on at most one to one. Even quadrants take the sine from the sine polynomial and the cosine from the cosine polynomial; odd quadrants trade them. So the bound of both is the larger of the two fits, now the cosine's 6.70e-8. A cosine refit with a free r² term reaches 3.22e-8 and would widen the `double` 1e-7 range past 10^9, but it adds a constant to both kernels for a range the brief does not ask for. In `float` it would gain little, since rounding is half the error there.

[^range]: The measured growth is about 6.7e-17 times the angle at `-O2`, and 2.8e-17 with FMA, where `angles - k · HALF_PI_D` contracts into one rounding. The worst case, half an ulp of `k · HALF_PI_D` plus `HALF_PI_D`'s own error times `k`, is about 1.5e-16 times the angle. It needs the fit's peak error and the worst rounding on the same angle, which 20,000,000 random angles per range did not meet. Plan `std-math-slow-rows` documented measured figures the same way (9.76e-7 up to 2.7e8). The test keeps checking 1e-7 on angles up to 2^28.

[^trait-text]: With the degree-7 sine the `double` fast forms are within 6.7e-8, against 1.5e-7 for the `float` ones, so "no more accurate than the float ones" would be false. `normalize_fast` for `Vec3d` (2.6 ulp of a `double`) was already more accurate than its `float` twin, so the clause goes rather than being reworded.

[^cost]: Today's `double` kernel after the reduction: `z = r · r` and `z · r` (two multiplies), two multiply-adds for the sine and three for the cosine. The new sine adds one multiply-add, `SIN3_F · z + SIN2_F`. The sine's dependent chain after `z` becomes three multiply-adds, the cosine's length, so the critical path does not grow. The cost is throughput: one 256-bit multiply-add per call with AVX2, or two multiplies and two adds on 128-bit halves at the default flags. The accurate `_sincos_d` does a compare, a three-part reduction (four multiplies, eight adds) and 14 multiply-adds. The `float` kernel's operations do not change ([^zero-slot]).

---

## Implementation Notes

Branch `feature/sincos-fast-double-fit` from 834ae0cd, `main`'s f6856796 plus one formatter fix, not from 3090840b: that
chain is merged to `main`, rebased, and `cove fmt` has laid `lib/std/math.cove` out again since. Recounted there, the
base is the plan's: 1,310 code lines, 3,490 in all. No drift.

### Size

`lib/std/math.cove`: 1,307 code lines (−3, budget −3), 3,485 in all (−5, budget +4), 4 code lines added in its diff
(budget 5); nothing in `src/`. `git diff 834ae0cd` takes the place of the plan's `git diff 3090840b`.

### Deviations and choices

- **10^9 is documented at 1.36e-7,** step 5's figure, where the plan expected 1.35e-7.
- **The guide's sentence on the fast `double` forms.** `docs/std/math.md` said "A `double` caller gains speed from the
  fast forms, not accuracy", the guide's form of "no more accurate than the float ones", which step 4 deletes from
  `DoubleVector`. It now says they keep about a `float`'s accuracy, not a `double`'s. The plan did not list it.
- **The math rows were run twice.** In the first run 22 of the 40 spreads in the two works' rows were above 2%, so the
  whole math run was repeated; 3 of 40 were in the second (at most 2.9%), whose rows `docs/performance/results.md`
  holds. Both runs meet step 10's conditions.
- **The `double` fast form costs more than the plan expected:** about 9% at the default flags and 7% at `x86-64-v3` in
  the pasted run, 8% and 12% in the first, against the 5.5% and 6.5% of the C copy. `Vec4d sincos`, whose code is
  unchanged, read the same as in the earlier rows at the default flags and 1% to 5% slower at `x86-64-v3`, so some of
  the `x86-64-v3` figure is the machine and the default figure is not. Step 10's conditions hold.

### Accuracy (step 5)

Maximum absolute error over 20,000,000 random angles per range against `sin` and `cos` in `double`, sine and cosine,
through `Vec4d`'s and `Vec4f`'s `sincos_fast()`:

| Form | Range | Before, `-O2` | `-O2` | `-O2 -march=x86-64-v3` |
| --- | --- | --- | --- | --- |
| `double` | [-1000, 1000] | 9.39e-7, 9.39e-7 | 6.70e-8, 6.70e-8 | 6.70e-8, 6.70e-8 |
| `double` | [-10^6, 10^6] | 9.39e-7, 9.39e-7 | 6.70e-8, 6.70e-8 | 6.70e-8, 6.70e-8 |
| `double` | [-2^28, 2^28] | 9.62e-7, 9.62e-7 | 8.45e-8, 8.47e-8 | 7.43e-8, 7.43e-8 |
| `double` | [-10^9, 10^9] | 1.03e-6, 1.03e-6 | 1.34e-7, 1.36e-7 | 9.42e-8, 9.44e-8 |
| `float` | [-4π, 4π] | 9.98e-7, 9.96e-7 | 1.41e-7, 1.45e-7 | 1.29e-7, 1.35e-7 |
| `float` | [-6400, 6400] | 1.01e-6, 9.94e-7 | 1.46e-7, 1.46e-7 | 1.35e-7, 1.34e-7 |

### Tests (step 6)

With the four new tolerances and the old kernels, exactly the four tests failed, `_sincos_fast_d`'s first at angle
-51.48, the one the plan names; with the new kernels all 96 math tests pass.

### Generated code (step 11)

Instructions per function, clang 20, before and after. No call and no spill; the `double` form at `-O2` loads its
32-byte argument from the stack, as before, since the ABI passes it in memory without AVX.

| Function | `-O2` | `-O2 -march=x86-64-v3` |
| --- | --- | --- |
| `Vec4f`'s `sincos_fast()` | 52, 52 | 29, 29 |
| `Vec4d`'s `sincos_fast()` | 106, 112 | 44, 46 |

### Benchmarks (step 10)

ns an angle (a pass over 1,024 divided by 1,024), std's figure beside each contender. "Before" is
`docs/performance/results.md` at 834ae0cd.

| Work | Flags | Contender | std before | std, run 1 | std, run 2 (pasted) | Ratio before | Ratio, run 2 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| Vec4 sincos | default | glm | 0.95 | 0.97 | 0.93 | 5.15 | 5.28 |
| Vec4 sincos | default | glm SIMD | 0.95 | 0.95 | 0.95 | 5.17 | 5.17 |
| Vec4 sincos | default | DirectXMath | 0.95 | 0.97 | 0.93 | 1.47 | 1.55 |
| Vec4 sincos_fast | default | glm | 0.86 | 0.85 | 0.83 | 5.66 | 5.87 |
| Vec4 sincos_fast | default | glm SIMD | 0.85 | 0.84 | 0.84 | 5.72 | 5.84 |
| Vec4 sincos_fast | default | DirectXMath | 0.87 | 0.87 | 0.83 | 1.18 | 1.29 |
| Vec4d sincos | default | glm | 3.04 | 3.02 | 3.05 | 4.56 | 4.56 |
| Vec4d sincos | default | glm SIMD | 3.04 | 3.00 | 3.04 | 4.58 | 4.44 |
| Vec4d sincos_fast | default | glm | 1.30 | 1.40 | 1.42 | 10.4 | 9.61 |
| Vec4d sincos_fast | default | glm SIMD | 1.29 | 1.41 | 1.42 | 10.3 | 9.43 |
| Vec4 sincos | v3 | glm | 0.49 | 0.50 | 0.49 | 9.81 | 9.94 |
| Vec4 sincos | v3 | glm SIMD | 0.49 | 0.52 | 0.49 | 9.98 | 9.98 |
| Vec4 sincos | v3 | DirectXMath | 0.49 | 0.51 | 0.50 | 1.26 | 1.29 |
| Vec4 sincos_fast | v3 | glm | 0.42 | 0.45 | 0.43 | 11.3 | 11.4 |
| Vec4 sincos_fast | v3 | glm SIMD | 0.42 | 0.44 | 0.43 | 11.4 | 11.4 |
| Vec4 sincos_fast | v3 | DirectXMath | 0.43 | 0.45 | 0.43 | 1.1 | 1.13 |
| Vec4d sincos | v3 | glm | 1.57 | 1.65 | 1.59 | 8.72 | 8.75 |
| Vec4d sincos | v3 | glm SIMD | 1.56 | 1.59 | 1.59 | 8.78 | 8.46 |
| Vec4d sincos_fast | v3 | glm | 0.52 | 0.59 | 0.56 | 26.1 | 25 |
| Vec4d sincos_fast | v3 | glm SIMD | 0.52 | 0.57 | 0.55 | 26.3 | 24.2 |

`Vec4d sincos_fast` is 2.14 times as fast as `Vec4d sincos` at the default flags and 2.84 to 2.87 times at
`x86-64-v3`; `Vec4 sincos_fast` is faster than `Vec4 sincos` and DirectXMath's estimate at both.

### Audit and tests

`make test`: 701 passed, 0 failed, 0 skipped. Audit round 1 found nothing blocking and four advisory points. One was an
unmet line of the Architecture Decisions, the fast kernels' credit above `SIN1_F`, added after the round and after the
test run: that comment is the only change to the code since. The other three, in the
texts, were fixed on the user's answer of 2026-12-20.
