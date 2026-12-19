---
depends-on: [sincos-fast-double-fit]
---

# Vec2f fast sine and cosine — Implementation Plan

## Overview

`Vec2f`'s `sin_fast`, `cos_fast` and `sincos_fast` return its accurate forms today (decision 26 in [.agents/ssot/std-math.md](.agents/ssot/std-math.md#L76)). The two-lane accurate kernel `_sincos2_f` ([lib/std/math.cove:165](lib/std/math.cove#L165)) costs less than the eight-lane fast kernel `_sincos_fast_f` ([lib/std/math.cove:199](lib/std/math.cove#L199)) on two angles. This plan adds `_sincos2_fast_f`, the two-lane fast kernel: `_sincos2_f`'s reduction and quadrant select around the packed polynomial that `_sincos_fast_f` evaluates. `Vec2f`'s three fast forms then call it. The plan changes [lib/std/math.cove](lib/std/math.cove), its tests, the guide page [docs/std/math.md](docs/std/math.md), the API reference and the ssot.

The plan runs after the sibling plan [sincos-fast-double-fit](sincos-fast-double-fit.md) and starts from the tip of its branch, `feature/sincos-fast-double-fit`, which itself starts from `feature/std-math-slow-rows` (3090840b). On the user's decision, that plan puts Cephes' degree-7 sine into `_sincos_fast_f`'s packed polynomial, in the slot whose sine lanes multiply by zero today. The `float` fast forms' error then falls from 1.01e-6 to about 1.5e-7, at no cost in instructions. `_sincos2_fast_f` takes that updated polynomial: a degree-7 sine and the degree-6 cosine fit. Line numbers below are at 3090840b; the sibling plan moves some, so find each by the text quoted with it.

Measured on a probe of the kernels with today's fast polynomial (`## Addendum: Measurements`), the new kernel takes 2.76 ns a call against `_sincos2_f`'s 2.92 to 3.03 at `-O2` (5 to 9 % less), and 1.49 against 1.72 with AVX2 (13 % less), in a loop of independent calls. In a chain where each call waits on the last, it gains nothing at `-O2` and 3 % with AVX2, since both polynomials have the same depth of dependent operations. Cephes' sine fills a slot the probe already multiplied by zero, so it adds no instruction, and step 7 measures the gain again on the updated polynomial. If that gain is below about 5 % at both the default flags and `x86-64-v3`, the implementer stops and asks the user (user decision, 2026-12-19). The results are bit for bit `_sincos_fast_f`'s lanes, so `_sincos2_fast_f` has the `float` fast forms' error, the bound the sibling plan documents.

**Budget (hard): 0 lines in `src/`; over the tip of `feature/sincos-fast-double-fit` (the base step 1 records), `lib/std/math.cove` grows by at most 25 code lines and by at most 40 lines in all; at most 30 code lines added in its diff**, by the formulas in `## Verification`. The estimate is +20 code lines and +24 lines in all:

- the kernel, 18 code lines: two `float` locals where today's fast polynomial has four, and its `p` line wrapped in two, since `SIN1_F` to `SIN3_F` do not fit 120 columns on one;
- two more code lines in `Vec2f`'s `sin_fast` and `cos_fast`;
- in all, the kernel and its doc comment add 34 lines, the longer cost texts about 4, and `Vec2f`'s fast forms, losing their three doc comments, 14 fewer.

Tests and documents are outside the budget. If the implementation passes a limit, stop and report.

---

## Decisions Made by the User

From [.agents/ssot/std-math.md](.agents/ssot/std-math.md):

- Decision 10: the plain names are the accurate functions; a `_fast` form is cheaper and less accurate, and opt-in.
- Decision 13: the fast forms take a fit after the reduction by π/2; plan `sincos-fast-double-fit` changes its sine to Cephes' degree 7 (answer 3 below).
- Decision 16: Arm is checked by instruction counts and QEMU correctness, not timed.
- Decision 26 (2026-12-19): a later plan writes a two-lane fast kernel for `Vec2f`, so its fast forms are faster than its accurate ones. This plan is that later plan.

The user's answers to this plan's questions, 2026-12-19:

1. Go ahead with the two-lane fast kernel.
2. The rewrite of the trait's cost texts (step 8) is in scope.
3. The kernel follows plan `sincos-fast-double-fit`, which puts Cephes' degree-7 sine into `_sincos_fast_f`'s zero-coefficient slot. This plan starts from that plan's branch, builds `_sincos2_fast_f` from the updated polynomial, and documents the `float` fast forms' new bound.
4. At implementation, the gain over `_sincos2_f` is measured again. If it is below about 5 % at both the default flags and `x86-64-v3`, the implementer stops and asks the user.

---

## Architecture Decisions

### `_sincos2_fast_f` is `_sincos2_f` with `_sincos_fast_f`'s polynomial

The new kernel copies `_sincos2_f` line for line and replaces its polynomial lines (`high`, `low` and `v`) with `_sincos_fast_f`'s as plan `sincos-fast-double-fit` leaves them (its `float` locals, `p` and `v`), narrowed from eight lanes to four. The precedent is the pair already in the file: `_sincos_f` and `_sincos_fast_f` ([lib/std/math.cove:122](lib/std/math.cove#L122), [lib/std/math.cove:199](lib/std/math.cove#L199)) are two whole kernels that differ only in the polynomial. The new pair, `_sincos2_f` and `_sincos2_fast_f`, follows the same shape.[^copy]

The polynomial, per lane, with `z = r²` and `base = (r, r, 1, 1)`:

| Lanes | Holds | `p` | `v = base + base · z · p` |
| --- | --- | --- | --- |
| 0, 1 | sine | `(SIN3_F · z + SIN2_F) · z + SIN1_F` | `r + SIN1_F r³ + SIN2_F r⁵ + SIN3_F r⁷`, Cephes' |
| 2, 3 | cosine | `(c2 · z + c1) · z − 0.5` | `1 − r²/2 + c1 r⁴ + c2 r⁶` |

Both kernels evaluate their polynomial in two dependent multiply-adds, so a call that waits on the last call's result gains nothing. The fast kernel has one multiply and one multiply-add fewer, which a loop of independent calls gains. The sine's `SIN3_F` replaces a zero coefficient, so it costs no instruction.[^depth]

### `Vec2f`'s fast forms call it and lose their own doc comments

`Vec2f`'s `sin_fast`, `cos_fast` and `sincos_fast` take the shape of `Vec2f`'s `sin`, `cos` and `sincos` ([lib/std/math.cove:568](lib/std/math.cove#L568)), with `_sincos2_fast_f` for `_sincos2_f`. Their three doc comments, which say they return the accurate forms, are deleted. The trait's `sin_fast` text then describes them as it does `Vec3f`'s and `Vec4f`'s, as `Vec2f`'s accurate forms have no doc comment of their own.

### The trait's times name the `Vec4f` call they were measured on, and give `Vec2f`'s

`FloatVector`'s `sin` and `sin_fast` doc comments give a time "a lane", measured on `Vec4f`, four angles a call ([lib/std/math.cove:440](lib/std/math.cove#L440), [lib/std/math.cove:475](lib/std/math.cove#L475)). A `Vec2f` call costs 0.8 to 0.95 of a `Vec4f` call, so a lane of it costs more than the stated time. This was already wrong for `Vec2f`'s accurate forms, and it would become wrong for its fast ones. Both texts change to state the time per angle of a `Vec4f` call and the ratio of a `Vec2f` call to it, with the figures of step 7 (user answer 2).[^trait-cost]

### No `make bench-compare` row

The plan adds no benchmark row. Step 7 measures `Vec2f`'s forms with a scratch probe, recorded in the implementation notes.[^no-row]

---

## Public API

No declaration is added, removed or renamed in the public API. These doc comments change: `FloatVector`'s `sin` and `sin_fast` (their `Cost:` text); `Vec2f`'s `sin_fast`, `cos_fast` and `sincos_fast` (deleted).

Internal declaration, `static`-free as the other kernels are, so the tests can call it:

```cove
inline (Vec2f, Vec2f) _sincos2_fast_f(Vec2f angles);    // new
```

---

## Internal Structure

`_sincos2_fast_f`, on the updated polynomial. Every line but the two locals, `p` and `v` is `_sincos2_f`'s. The polynomial lines are the expected form of `_sincos_fast_f`'s after plan `sincos-fast-double-fit`, with `SIN1_F` to `SIN3_F` in the sine lanes and the cast `FAST_COS1` and `FAST_COS2` in the cosine lanes. If that plan writes them otherwise (other local names, or the constants inline), copy its lines exactly, narrowed to four lanes: step 4's bit-equality check pins the two kernels together.

```cove
inline (Vec2f, Vec2f) _sincos2_fast_f(Vec2f angles) {
    Vec4f a = __builtin_shufflevector(angles, angles, 0, 1, 0, 1);
    Vec4f t = a * TWO_OVER_PI_F + ROUNDER_F;
    Vec4f k = t - ROUNDER_F;
    Vec4f r = (a - k * PIO2_HI_F) - k * PIO2_LO_F;
    Vec4f z = r * r;
    Vec4f base = __builtin_shufflevector(r, (Vec4f){ 1, 1, 1, 1 }, 0, 1, 6, 7);
    float c1 = (float)FAST_COS1;
    float c2 = (float)FAST_COS2;
    Vec4f p = ((Vec4f){ SIN3_F, SIN3_F, c2, c2 } * z + (Vec4f){ SIN2_F, SIN2_F, c1, c1 }) * z +
              (Vec4f){ SIN1_F, SIN1_F, -0.5f, -0.5f };
    Vec4f v = base + (base * z) * p;
    Vec4i q = (Vec4i)t;
    Vec4i swap = (q << 31) >> 31;
    Vec4i sign = ((q + (Vec4i){ 0, 0, 1, 1 }) & 2) << 30;
    Vec4f out = (Vec4f)((((Vec4i)v.zwxy & swap) | ((Vec4i)v & ~swap)) ^ sign);

    return out.xy, out.zw;
}
```

Its doc comment, in `_sincos2_f`'s layout:

```cove
/**
 * The estimated sine and cosine of one or two angles: `_sincos_fast_f`'s reduction and polynomials over the four lanes
 * of one register, the two angles twice, with `_sincos_fast_f`'s results and error.
 *
 * Parameters:
 * - `angles`: two angles in radians, each below 2^12 · π/2 in size for the stated error.
 *
 * Returns:
 * - `Vec2f`: the sine of each lane.
 * - `Vec2f`: the cosine of each lane.
 *
 * Cost:
 * `_sincos2_f`'s with two multiplies and three multiply-adds over four lanes in place of three and four.
 */
```

`Vec2f`'s fast forms:

```cove
    inline Vec2f sin_fast() const {
        Vec2f s, _ = _sincos2_fast_f(*self);

        return s;
    }

    inline Vec2f cos_fast() const {
        _, Vec2f c = _sincos2_fast_f(*self);

        return c;
    }

    inline (Vec2f, Vec2f) sincos_fast() const {
        return _sincos2_fast_f(*self);
    }
```

---

## Ordered Implementation Steps

1. **Branch.** Create the worktree `.worktrees/vec2f-fast-sincos` on `feature/vec2f-fast-sincos` from the tip of `feature/sincos-fast-double-fit`, once that plan is implemented (`~/.claude/skills/_shared/worktree.md`), and build `make PROFILE=release` there. Record the base: that tip's commit, `grep -cvE '^\s*($|//|/\*\*|\*)' lib/std/math.cove` and `wc -l < lib/std/math.cove`, in the implementation notes; `## Verification` measures against them. Check: `grep -n '_sincos2_f(Vec2f' lib/std/math.cove` finds the two-lane kernel, `grep -c '_sincos2_fast_f' lib/std/math.cove` gives 0, and `_sincos_fast_f`'s polynomial has `SIN3_F` in its sine lanes. If it does not, the sibling plan has not landed on this branch; stop.
2. **Kernel.** In `lib/std/math.cove`, insert `_sincos2_fast_f` and its doc comment from `## Internal Structure` after `_sincos_fast_f`'s closing brace (line 222 at 3090840b), with one blank line before it. Check: `grep -n '_sincos2_fast_f' lib/std/math.cove` finds the definition between `_sincos_fast_f` and `trait FloatVector`.
3. **`Vec2f`'s fast forms.** Replace lines 584–612 at 3090840b (the three doc comments and bodies of `sin_fast`, `cos_fast` and `sincos_fast` in `impl FloatVector for Vec2f`) with the bodies of `## Internal Structure`, no doc comments. Check: `grep -n 'two-lane accurate kernel costs less' lib/std/math.cove` finds nothing; `grep -c '_sincos2_fast_f(\*self)' lib/std/math.cove` gives 3.
4. **Tests** in `tests/std/source/math_test.cove`:
    - `float_kernels_within_their_error` (line 636): add `Vec2f fs01, Vec2f fc01 = math::_sincos2_fast_f(x.xy);` and the same for `x.zw` after the `_sincos_fast_f` call. Extend the bit-equality check (line 654) so that `(Vec4f){ fs01, fs23 } != fs || (Vec4f){ fc01, fc23 } != fc` also fails, with a message naming the two-lane fast kernel.
    - `sincos_is_sin_and_cos` (line 686): replace line 703, `test::check(f2 == s2 && g2 == c2);` and its comment, with `test::check(f2 == f4.zw && g2 == g4.zw);    // Vec2f's fast forms are the fast kernel's lanes` (`v2` is `v4.zw`).

    Check: `cove test --filter math` in `tests/std`, debug and then `--release`, passes; one run at a time.
5. **Accuracy.** Over 20,000,000 random pairs, one angle in [-6400, 6400] and one in [-4π, 4π], check that `_sincos2_fast_f` equals `_sincos_fast_f((Vec4f){ a, a })`'s lanes 0 and 1 bit for bit, at `-O2` and at `-O2 -march=x86-64-v3`, and record its largest error against `sin` and `cos` in `double`. Any difference is a finding to stop on, since the doc comment claims `_sincos_fast_f`'s results; an error above the bound the sibling plan documents for the `float` fast forms (about 1.5e-7) is one too.
6. **Generated code.** `cove emit` a scratch file calling `_sincos2_f` and `_sincos2_fast_f` in functions of their own, and compile it with clang 20 `-O2 -S`, `-O2 -march=x86-64-v3 -S` and `-O2 --target=aarch64-linux-gnu -S`. Check that neither touches the stack, the select is one `vblendvps` at `x86-64-v3`, and `_sincos2_fast_f` has fewer instructions than `_sincos2_f` at each (36 against 41, 27 against 30, 44 against 48 measured with today's polynomial; `SIN3_F` in place of the zero should not change them). Record the counts in the implementation notes.
7. **Timing.** Alone on the machine, run a scratch probe built as `## Addendum: Measurements` describes, through `cove run --release`, once with the default flags and once with `--cflag -march=x86-64-v3`. Record each figure in the implementation notes. Compute the gain, `1 − fast / accurate`, in the independent-call loop at each flag set. **If the gain is below about 5 % at both the default flags and `x86-64-v3`, stop and ask the user whether to go on (user decision, 2026-12-19).** One flag set at 5 % or more is enough to go on. The probe measured 5 to 9 % and 13 % with today's polynomial. Compute the ratio of a `Vec2f` call to a `Vec4f` call, accurate and fast, for step 8.
8. **Trait cost texts.** In `FloatVector`'s `sin` doc comment (lines 439–440 at 3090840b), replace "0.95 ns a lane at `-O2` on x86-64, 0.49 ns with AVX2." with "0.95 ns an angle at `-O2` on x86-64 and 0.49 ns with AVX2 for a `Vec4f`, four angles a call. A `Vec3f` call costs what a `Vec4f` call does, and a `Vec2f` call, on a kernel of half the width, about 0.8 of it at `-O2` and 0.9 with AVX2." In `sin_fast`'s (lines 475–476 at 3090840b), make the same change with the times the sibling plan leaves there (0.86 and 0.42 today) and the fast ratios (0.8 and 0.95 expected); leave its description, which the sibling plan rewrites for Cephes' sine, as that plan leaves it. Use step 7's ratios, rounded to a tenth or to 0.95. Check: `python3 tools/style_check.py lib/std/math.cove` prints nothing.
9. **Documents** (`## Documentation Impact`), then `make PROFILE=release api-docs`.
10. **Decisions file** (`## Documentation Impact`).
11. **Full run.** `make test` through the guard, never directly, alone on the machine; then `make docs`.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `lib/std/math.cove` |
| Modify | `tests/std/source/math_test.cove` |
| Modify | `docs/std/math.md` |
| Modify | `docs/api/std/math.md` (written by `make api-docs`) |
| Modify | `.agents/ssot/std-math.md` |

---

## Expected Behaviour

Unit-testable in `tests/std/source/math_test.cove` unless marked.

| Case | Expected |
| --- | --- |
| `_sincos2_fast_f((Vec2f){ a, b })` | equal, bit for bit, to lanes 0 and 1 of `_sincos_fast_f((Vec4f){ a, b, … })` |
| `_sincos2_fast_f` on 0.5, 2.0, 3.0, −2.0 (the kernel test's quadrant case) | within the kernel test's fast tolerance, as the sibling plan sets it, of `sin` and `cos`: sine 0.4794, 0.9093, 0.1411, −0.9093; cosine 0.8776, −0.4161, −0.9900, −0.4161 |
| `_sincos2_fast_f`, random angles in [-4π, 4π] and [-6400, 6400] | within that tolerance; at most the `float` fast forms' documented bound (about 1.5e-7, step 5) |
| `v2.sincos_fast()` with `v2 = v4.zw` | equal to `v4.sincos_fast()`'s lanes 2 and 3, and to `v2.sin_fast()` and `v2.cos_fast()` |
| `_sincos2_f` and the accurate forms | unchanged: the existing cases pass |
| Generated code (manual, step 6) | `_sincos2_fast_f` fewer instructions than `_sincos2_f` at `-O2`, `x86-64-v3` and AArch64; no stack; one `vblendvps` at `x86-64-v3` |
| Timing (manual, step 7) | `_sincos2_fast_f` at least about 5 % faster than `_sincos2_f` in a loop of independent calls at the default flags or at `x86-64-v3`; below that at both, the implementer stops and asks the user |

---

## Verification

1. **Size:** with `<base>` the commit step 1 records, `grep -cvE '^\s*($|//|/\*\*|\*)' lib/std/math.cove` gives at most the recorded base plus 25 (1,310 or a few fewer expected, so at most about 1,335); `wc -l < lib/std/math.cove` gives at most the recorded base plus 40; `git diff -U0 <base> -- lib/std | grep '^+[^+]' | grep -vE '^\+\s*($|//|/\*\*|\*)' | wc -l` gives at most 30; `git diff --stat <base> -- src` is empty.
2. **Success criteria:** the size limits above; the kernel equal bit for bit to `_sincos_fast_f`'s lanes (step 5); and a gain over `_sincos2_f` of about 5 % or more at the default flags or `x86-64-v3` (step 7), or the user's answer to go on below it.
3. **Style and docs:** `python3 tools/style_check.py` finds nothing in `lib/`; `make PROFILE=release api-docs` leaves `docs/api/` as `python3 tools/docs/gen_api.py --check` expects; no public doc comment names `_sincos2_fast_f`.
4. **Tests:** step 4's targeted runs, then `make test` through the guard. It runs the math tests in every std configuration, the AArch64 and RISC-V 64 QEMU runs included, which check the bit equality of the two fast kernels where `float<8>` is two registers.
5. **Generated code and timing:** steps 6 and 7.
6. **Site:** `make docs` builds with `--strict`.

---

## Documentation Impact

- **`lib/std/math.cove` doc comments:** `_sincos2_fast_f`'s new one; `FloatVector`'s `sin` and `sin_fast` cost texts (step 8); `Vec2f`'s three fast-form doc comments deleted (step 3).
- **`docs/std/math.md`:**
    - The sine and cosine table, the `float` fast row (line 168 at 3090840b): drop "; `Vec2f`'s are its accurate forms" from its polynomial cell, keeping the polynomial and error the sibling plan writes there.
    - The paragraph under the table, lines 176–177: delete the last sentence, "`Vec2f`'s fast forms are its accurate ones, whose two-lane evaluation costs less than the fast kernel's eight lanes."
    - How it works, line 186: "one or two angles take a two-lane form in one register" stays true for both forms and does not change.
- **`docs/api/std/math.md`** by `make api-docs`; no page is edited by hand.
- **`.agents/ssot/std-math.md`:**
    - Decision 26 (lines 76–78) becomes: "26. `Vec2f`'s `sin_fast`, `cos_fast` and `sincos_fast` returned its accurate forms, whose two-lane kernel costs less than the eight-lane fast one, until plan `vec2f-fast-sincos` (2026-12-19) gave them a two-lane fast kernel, `_sincos2_fast_f`, which makes them faster than the accurate forms."
    - Add, under the decisions of 2026-12-19, at the next free number: "`FloatVector`'s `sin` and `sin_fast` state their times per angle of a `Vec4f` call, four angles a call, and the cost of a `Vec3f` and a `Vec2f` call against it (plan `vec2f-fast-sincos`)."
    - The plan choices line of `std-math-slow-rows` (line 108 at 3090840b): replace "`Vec2f`'s fast forms are its accurate ones (decision 26)" with "`_sincos2_fast_f` serves `Vec2f`'s fast forms, as `_sincos2_f` its accurate ones (plan `vec2f-fast-sincos`)".
- `docs/performance/results.md` and `bench/compare` do not change: no row measures `Vec2f`. The spec, the tour, `docs/from-c.md`, the README and `docs/rationale/` do not describe the kernels.

---

## Potential Challenges

- **Bit equality at `x86-64-v3`.** clang contracts each multiply and add into a multiply-add in the same places at four lanes and at eight, since the expressions match. If step 5 finds a difference, the two kernels' expressions differ; make them match rather than loosen the test.
- **A latency-bound caller sees no gain.** A chain of calls each waiting on the last runs at the same speed; the cost texts state times for independent calls, as `make bench-compare` measures, so they stay true.
- **Noise.** WSL2 timings vary by a few percent; judge by the best of 41 rounds, as the probe does, over three runs.

---

## Critical Files

- [lib/std/math.cove:165](lib/std/math.cove#L165), `_sincos2_f`: the kernel the new one copies.
- [lib/std/math.cove:199](lib/std/math.cove#L199), `_sincos_fast_f`: the polynomial the new one narrows, and the precedent pair with `_sincos_f`.
- [lib/std/math.cove:505](lib/std/math.cove#L505), `impl FloatVector for Vec2f`, its trigonometry at lines 568–612.
- [lib/std/math.cove:431](lib/std/math.cove#L431), `FloatVector`'s `sin` to `sincos_fast` doc comments.
- [tests/std/source/math_test.cove:636](tests/std/source/math_test.cove#L636), the kernel test.
- [plans/sincos-fast-double-fit.md](plans/sincos-fast-double-fit.md), the sibling plan this one follows: `_sincos_fast_f`'s updated polynomial and the `float` fast forms' new bound.
- [plans/implemented/std-math-slow-rows.md](plans/implemented/std-math-slow-rows.md), its Implementation Notes: how the kernels were measured, and the audit note that led to decision 26.
- [docs/conventions.md](docs/conventions.md), the doc comment layouts and the rule for a trait impl's function (line 452).

---

## Non-Goals

- **A `make bench-compare` row for `Vec2f`.** No contender has a two-lane fast sine, and the comparison this plan needs is between two of std's own forms.[^no-row]
- **A shared helper for the reduction and the select** of the two-lane, or of all four, `float` kernels. The kernels keep the eight-lane pair's shape.[^copy]
- **A two-lane `double` fast kernel for `Vec2d`.** `Vec2d`'s fast forms run `_sincos_fast_d` on a `Vec4d`, already far cheaper than its accurate fdlibm forms, so decision 10 holds there; the brief names only `Vec2f`.
- **AArch64 timing.** Decision 16: instruction counts (step 6) and the QEMU runs of `make test`.
- **The fast polynomial itself.** Plan `sincos-fast-double-fit` chooses it, for the `float` and `double` fast kernels; this plan copies it to two lanes.

---

## Addendum: Measurements

The probe is a C translation of the kernels as `lib/std/math.cove` writes them at 3090840b, before the sibling plan; its fast polynomial has the degree-5 sine, a zero where Cephes' `SIN3_F` will go, with the same expressions, compiled with clang 20 `-O2 -std=c2x` and with `-march=x86-64-v3` added. Its instruction counts match the slow-rows plan's for `_sincos2_f` (41, 30, 48), so it compiles to the code `cove` emits. It ran on the Ryzen 9 7900 under WSL2 on 2026-12-19, alone under the shared lock. Each figure is the best of 41 rounds of 200 passes over 512 `Vec2f`, 1,024 angles, in ns a call (two angles), the same in each of three runs within 4 %.

- **Independent calls:** each call reads `angles[k]` and stores its sine and cosine, as the `make bench-compare` loops do.
- **Dependent calls:** each call's angle is `s + 2c` of the last call's results, so each waits on the last.
- **Eight-lane fast:** `_sincos_fast_f((Vec4f){ a, a })`, the form `Vec2f`'s fast forms had before decision 26.
- **`Vec4f` per two angles:** `_sincos_f` and `_sincos_fast_f` on four angles a call, the time divided by two, for step 8's ratios.

| Kernel | Independent, `-O2` | Independent, AVX2 | Dependent, `-O2` | Dependent, AVX2 |
| --- | --- | --- | --- | --- |
| `_sincos2_f` (today's `Vec2f` fast forms) | 2.92 – 3.03 | 1.72 | 10.3 – 10.7 | 8.36 |
| `_sincos2_fast_f` | 2.76 | 1.49 | 10.7 – 10.8 | 8.14 |
| `_sincos_fast_f` on two lanes | 3.55 | 1.55 – 1.57 | 10.5 – 10.7 | 9.19 |
| `_sincos_f`, a `Vec4f` call per two angles | 1.86 | 0.96 | – | – |
| `_sincos_fast_f`, a `Vec4f` call per two angles | 1.70 | 0.78 – 0.79 | – | – |

Instructions per function, clang 20, `-O2` / `-O2 -march=x86-64-v3` / `-O2 --target=aarch64-linux-gnu`; llvm-mca's block reciprocal throughput for Zen 4 at the two x86-64 flag sets:

| Kernel | Instructions | Reciprocal throughput, cycles |
| --- | --- | --- |
| `_sincos2_f` | 41 / 30 / 48 | 6.7 / 6.0 |
| `_sincos2_fast_f` | 36 / 27 / 44 | 5.8 / 5.5 |

Accuracy, with today's polynomial: over 20,000,000 random pairs, one angle in [-6400, 6400] and one in [-4π, 4π], `_sincos2_fast_f` equalled `_sincos_fast_f`'s lanes bit for bit at both flag sets, and its largest error against `sin` and `cos` in `double` was 1.01e-6 at `-O2` and 1.0e-6 with AVX2.

Ratios of a call for step 8: a `Vec2f` call against a `Vec4f` call is 2.92 – 3.03 / 3.72 = 0.79 – 0.81 accurate and 2.76 / 3.41 = 0.81 fast at `-O2`; 1.72 / 1.93 = 0.89 accurate and 1.49 / 1.58 = 0.94 fast with AVX2.

---

## Notes

[^copy]: The two-lane pair copies the eight-lane pair's shape, so the four `float` kernels read alike and a reader who knows one knows the rest. Two smaller forms were rejected. A `bool fast` parameter (or a default argument) on `_sincos2_f` would add about 7 code lines instead of 18, but selects an algorithm by a flag and leans on inlining to fold it away, unlike the eight-lane pair. A helper holding the reduction and the select, shared by the two two-lane kernels, saves about 4 lines and splits each kernel in two, unlike any other kernel in the file. Sharing one helper across all four `float` kernels would be a restructuring of code this plan does not otherwise touch.

[^depth]: Both polynomials end in two dependent multiply-adds after `z`: the accurate one evaluates `high` and `z · z` side by side, then `high · z² + low`; the fast one evaluates `c2 z + c1`, then `(…) z + s1`. The fast kernel drops the `z · z` multiply, one multiply-add and one constant load. A loop of independent calls is limited by how many operations each call issues, so it gains; a chain of calls is limited by the longest path, which is the same, so it does not (10.3 – 10.7 against 10.7 – 10.8 ns at `-O2`, within the runs' spread; 8.36 against 8.14 with AVX2).

[^trait-cost]: The trait states what holds for every impl; a figure that holds only for `Vec4f` reads as a promise for `Vec2f` too, which hover shows on `Vec2f`'s `sin` and, after this plan, `sin_fast`. A `Vec2f` call costs 0.79 – 0.81 of a `Vec4f` call at `-O2` and 0.89 – 0.94 with AVX2 (`## Addendum: Measurements`), so a `Vec2f` lane costs 1.6 to 1.9 times the trait's per-lane figure. A `Vec3f` call runs the `Vec4f` kernel on a widened vector, so its call costs what a `Vec4f` call does. One sentence in the trait states this for all three; a `Cost:` in each of `Vec2f`'s six functions would say the same in six places.

[^no-row]: `make bench-compare` rows measure std against contenders. No contender has a two-lane fast sine: DirectXMath's `XMVectorSinCosEst` is the four-lane estimate the `Vec4 sincos_fast` row already measures, and glm's `vec2` `sin` calls libm once a lane. The comparison this plan needs is between two of std's own forms, which the probe of step 7 makes. std's own callers of the two-lane kernel, rotation, perspective, `Quatf::from_axis_angle` and slerp, use the accurate forms (`docs/std/math.md`, Fast forms), so no existing row changes.

## Implementation Notes

Branch `feature/vec2f-fast-sincos` from 07bde4ad, the tip of `feature/generic-copy-pointer-shapes`, which follows
`feature/sincos-fast-double-fit` and changes nothing in `lib/`. The plan's line numbers are stale there; every place was
found by its quoted text. The times plan `sincos-fast-double-fit` left in `sin_fast`'s cost are 0.83 and 0.43 ns, which
step 8 keeps. No other drift.

### Size

`lib/std/math.cove`: 1,307 to 1,327 code lines (+20, budget +25), 3,485 to 3,510 in all (+25, budget +40), 23 code lines
added in its diff (budget 30); nothing in `src/`.

### Deviations and choices

- **`sincos_is_sin_and_cos` checks `Vec2f`'s fast forms on 1,000 random vectors, not on its one.** With the plan's check
  alone and the old forms, the test passed: on its one input the accurate and the fast kernels round to the same values.
  The loop compares `sin_fast`, `cos_fast` and `sincos_fast`, and fails when any one of them takes the accurate kernel.
- **The kernel has blank lines around `p`,** as `_sincos_fast_f` does since `cove fmt` laid the file out: a statement of
  two lines takes them.
- **Step 7 took more readings than the plan asks.** One of the first 18 pairs read the fast kernel slower, so 400 more
  pairs were taken at each flag set (below).

### Timing (step 7)

A scratch project with the Addendum's probe, calling `math::_sincos2_f` and `math::_sincos2_fast_f` themselves, through
`cove run --release`, alone under the lock on the Ryzen 9 7900 under WSL2. ns a call of two angles, each figure the best
of 41 rounds of 200 passes over 512 vectors. First, three runs of three readings, the median with the lowest and the
highest:

| Kernel | Independent, `-O2` | Independent, AVX2 | Dependent, `-O2` | Dependent, AVX2 |
| --- | --- | --- | --- | --- |
| `_sincos2_f` | 3.030 (2.919 – 3.030) | 1.722 (1.721 – 1.723) | 10.68 | 8.36 (8.05 – 10.06) |
| `_sincos2_fast_f` | 2.751 (2.751 – 3.308) | 1.497 (1.489 – 1.498) | 10.74 (10.64 – 10.75) | 8.14 |
| `_sincos_fast_f` on two lanes | 3.552 (3.550 – 3.557) | 1.572 (1.556 – 1.576) | 10.48 (10.48 – 10.49) | 9.19 |
| `_sincos_f`, a `Vec4f` call per two angles | 1.859 (1.858 – 1.862) | 0.971 (0.952 – 0.978) | – | – |
| `_sincos_fast_f`, a `Vec4f` call per two angles | 1.702 (1.702 – 1.703) | 0.790 (0.786 – 0.797) | – | – |

Then 400 pairs of readings of the two two-lane kernels at each flag set, 40 in each of ten runs:

| Flags | `_sincos2_f`, median | `_sincos2_fast_f`, median | Gain, median | Gain, 5th to 95th percentile | Medians of the ten runs | Pairs below 5 % |
| --- | --- | --- | --- | --- | --- | --- |
| default | 3.03 | 2.75 | 9.2 % | 8.9 to 9.5 % | 9.1 to 9.2 % | 4 of 400 |
| `x86-64-v3` | 1.72 | 1.50 | 13.1 % | 12.9 to 13.5 % | 13.1 to 13.2 % | 9 of 400 |

The extremes, -14 to 24 % and -8 to 30 %, are pairs whose two readings look taken at different clocks: both kernels show
the same steps, 1.20 times and 0.96 times their median (3.65 and 3.31, 2.92 and 2.65 at the default flags). The gain is
above 5 % at both flag sets, so the user's condition to stop does not hold.

A `Vec2f` call against a `Vec4f` call: 0.81 accurate and 0.81 fast at `-O2`, 0.89 and 0.95 with AVX2, stated as 0.8,
0.8, 0.9 and 0.95.

### Accuracy (step 5)

Over 20,000,000 random pairs, one angle in [-6400, 6400] and one in [-4π, 4π], no result differed from
`_sincos_fast_f`'s lanes at either flag set. Largest error against `sin` and `cos` in `double`, sine and cosine:

| Range | `-O2` | `-O2 -march=x86-64-v3` |
| --- | --- | --- |
| [-6400, 6400] | 1.42e-7, 1.46e-7 | 1.33e-7, 1.35e-7 |
| [-4π, 4π] | 1.41e-7, 1.50e-7 (1.497e-7) | 1.29e-7, 1.35e-7 |

### Generated code (step 6)

Instructions per function, clang 20, as the plan expected. None touches the stack or calls; at `x86-64-v3` each has one
`vblendvps`.

| Kernel | `-O2` | `-O2 -march=x86-64-v3` | `-O2 --target=aarch64-linux-gnu` |
| --- | --- | --- | --- |
| `_sincos2_f` | 41 | 30 | 48 |
| `_sincos2_fast_f` | 36 | 27 | 44 |

### Tests

`make test` through the guard, before the audit: 702 passed, 0 failed, 0 skipped. `make docs` builds. The audit's fix
changed one condition of one test, after which the math tests passed again in debug, `--release`, under UBSan, with
`-march=x86-64-v2`, `-v3` and `-v4`, and under QEMU for AArch64 and RISC-V 64.

### Audit

Round 1 had one blocking finding, now fixed: the loop in `sincos_is_sin_and_cos` covered `sincos_fast` only, so
`sin_fast` and `cos_fast` could return the accurate forms unseen. The rule restored is that each of `Vec2f`'s three fast
forms gives the fast kernel's lanes; only that test reads it, and `lib/` did not change.

The auditor also compared `_sincos2_fast_f` with `_sincos_fast_f` over all 2^32 `float` patterns, with no difference at
either flag set, and over every `float` from 1e-3 to 6,433 found one angle in 189 million above 1.5e-7, at 1.503e-7,
which the fast kernels share since plan `sincos-fast-double-fit`.

Round 2, a follow-up on the fix, found nothing blocking and confirmed that the test fails for each form on its own.

- **Answered by the user on 2026-12-20: the cost texts of `sin` and `sin_fast` name what was measured.** The times and
  the `Vec2f` ratios were those of `sincos` and `sincos_fast`, and the texts said that `sin`, `cos` and `sincos` cost the
  same. A probe of the public functions over arrays of `Vec2f` and of `Vec4f`, the medians of 18 readings, each the
  best of 41 rounds, gave a `Vec2f` call's share of a `Vec4f` call, at `-O2` and `x86-64-v3`: `sin` 0.86 and 0.94,
  `cos` 0.93 and 0.89, `sincos` 0.81 and 0.88, `sin_fast` 0.90 and 0.97, `cos_fast` 0.96 and 0.92, `sincos_fast` 0.81
  and 0.95. The auditor had measured `sin` at 0.96 to 0.97 with AVX2. On a `Vec4f`, `sin` and `cos` alone took 0.83 to
  0.97 of `sincos`, and `sin_fast` and `cos_fast` 0.80 to 1.0 of `sincos_fast`. The texts add three lines to
  `lib/std/math.cove`, 28 in all against the budget of 40.
