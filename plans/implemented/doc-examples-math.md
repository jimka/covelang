---
depends-on: [doc-examples-groundwork]
---

# Examples for Mathematics — Implementation Plan

## Overview

Vectors, matrices, quaternions and the C mathematics functions get their examples: 211 of them. They share one question, how a rounded result is tested, so they form one plan.

This is a group plan of phase 2. It is carried out as [How a group plan is carried out](implemented/doc-examples-groundwork.md#how-a-group-plan-is-carried-out) says; that section moves with its plan to `plans/implemented/` and is required reading. This plan adds the worklist, the hazards and the budget.

**Budget:** 3,600 lines added under `lib/std`, a hard limit, for 211 examples. The pilot's examples took 17.4 lines each, the three lines around the code included. No line of code changes, and `docs/api/` is generated and not counted.

---

## Architecture Decisions

The precedent is the pilot, [implemented/doc-example-section.md](implemented/doc-example-section.md).

### How a result is tested

| Result | Test |
| --- | --- |
| Exact by definition: `sqrt(9.0)`, `floor(2.7)`, `fma` on small integers, a product of small integers | `==` |
| Rounded, `double` | `fabs(got - want) < 1e-9` |
| Rounded, `float` | `fabsf(got - want) < 1e-5f` |
| A `_fast` function | the error bound its doc comment states |

The values stay near 1, so that an absolute bound means something. For large values the bound is relative.

### A `portable` module is used by its own path

The example of `std::math::arrays::portable` or `std::math::simd::portable` imports that module, so it is the same on every processor.

### What sets near-identical functions apart

| Family | What each example shows |
| --- | --- |
| `f`, `f`-suffixed and `l`-suffixed forms in one doc statement, such as `sin, sinf, sinl` | one example; it uses the `double` form, or the `float` form where the text is about speed or graphics |
| `Vec3f::normalize_all`, `Vec3d::normalize_all` and the other `float` and `double` twins | `float`: normals of a mesh; `double`: a component that `float` would round away, such as 1e-9 beside 1, which the example asserts is kept |
| `rint`, `nearbyint`, `round`, `roundeven`, `trunc`, `floor`, `ceil` | the same 2.5 and -2.5, so that the results can be compared from one hover to the next |
| `fmax`, `fmaximum`, `fmaximum_num`, `fmaximum_mag` and the `fmin` twins | a NaN argument, two zeros of different sign, or -3 against 2, whichever sets it apart |
| `remainder`, `fmod`, `remquo` | an angle: the sign of the rest, and the quarter turn that `remquo` also gives |
| `Quat::nlerp`, `slerp`, `slerp_fast` | the halfway turn between two directions, where all agree; for `slerp`, a quarter of the way |
| `inverse`, `inverse_affine`, `inverse_rigid` | a matrix that only the general one, or already the cheaper one, can invert |

### Examples that do not run

None. Every example of this group runs.

---

## Worklist

Counted from the index on 2026-12-24. `--doc-format` prints the names of a module once it is in `EXAMPLE_MODULES`.

| Module | Functions | Types and variables | Doc statements | Examples |
| --- | --- | --- | --- | --- |
| `std::math` | 86 | 1 | 0 | 87 |
| `std::math::arrays::portable` | 8 | 0 | 0 | 8 |
| `std::math::simd::portable` | 4 | 0 | 0 | 4 |
| `std::libc::math` | 0 | 0 | 112 | 112 |
| **Total** | 98 | 1 | 112 | **211** |

## Ordered Implementation Steps

1. Take the modules in the order of the worklist. For each: add it to `EXAMPLE_MODULES`, write its examples, and run `make test ONLY='api/examples'`. Check: `python3 -B tools/docs/gen_api.py --doc-format build/release/cove <module>` prints nothing.
2. Do the comment review over all of them.
3. Run `make PROFILE=release api-docs` and commit `docs/api/` alone.
4. Write the Implementation Notes: the comments read and changed, names added to the list above, findings in std.

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `lib/std/libc/math.cove` |
| Modify | `lib/std/math.cove` |
| Modify | `lib/std/math/arrays/portable.cove` |
| Modify | `lib/std/math/simd/portable.cove` |
| Modify | `tools/docs/gen_api.py`: lines of `EXAMPLE_MODULES`, and of `NO_EXAMPLE` if one is needed |
| Modify | `docs/api/`, by `make api-docs` |

## Verification

- `make test ONLY='api* tools project/test_vscode'` passes.
- `git diff -U0 <start> -- lib | grep '^[-+][^-+]' | grep -v '^+ *\*'` prints nothing but the opening and closing lines of one-line comments that became blocks, so no code changed.
- `git diff --numstat <start> -- lib` against the budget.
- `grep -c 'Example (not run):'` over the files gives 0.

## Potential Challenges

- **Processors.** Results of `[[cpu]]` functions and target files may differ in the last bits, so never compare two of them with `==`.
- **`long double`** has 64, 113 or 53 bits of precision. Do not assert digits that only one of them has.
- **A NaN** is tested with `isnan`, never by `==`. `issignaling` takes `SNAN`, stored in a variable first.
- **UBSan** stops a conversion of a value that the integer type cannot hold. Show `lrint` and `fromfp` within range.
- **Conventions of a matrix function:** columns, the direction of a rotation, and the depth range of `perspective` against `perspective_gl`. Take them from the doc comment and the guide, `docs/std/math.md`, and transform one point whose result can be worked out by hand.
- **Obsolete C functions,** `drem`, `finite`, `gamma`, `isinff`, `isnanf`, `scalb` and `significand`: a comment names the standard function only where the doc comment does.

## Critical Files

- [doc-examples-groundwork.md](implemented/doc-examples-groundwork.md): the common part.
- [docs/conventions.md](../docs/conventions.md#examples-and-markdown).
- The pilot: [lib/std/pool.cove](../lib/std/pool.cove), [lib/std/os.cove](../lib/std/os.cove), [lib/std/posix/wait.cove](../lib/std/posix/wait.cove).

## Non-Goals

- Changes to std's behaviour, and changes to other sections of a doc comment.
- Changes to documents other than this plan: `doc-examples-required` updates them once.
- Examples for the modules' C types, constants and trait impls, which need none.

## Implementation Notes

- **All 211 examples are written and run,** in 2,761 lines under `lib/std` against 3,600. Without its `Example:` sections each file equals its old self, so no code and no other section changed. There is no `Example (not run):` and no new entry of `NO_EXAMPLE`.
- **`fmaximum_num` and `fminimum_num` are shown with a missing value only, because of a fault in clang 20.** On x86-64 it compiles a direct call to code that gives the wrong one of two numbers: `fmaximum_num(4.5, 3.0)` is 3. The `f` forms do the same. A call of the `l` forms, such as `fmaximum_numl`, crashes the compiler, for AArch64 too. The `double` and `float` forms are right for AArch64 and RISC-V 64, and so are glibc's own functions. The doc comments are left as they are and true of the C library, not of what an x86-64 build gives. The flags `-fno-builtin-fmaximum_num` and its five kin, passed to the C compiler, give the right results; passing them would be a change of the compiler (pending the user's review).

    ```cove
    import std::io;
    import std::libc::math;

    int main() {
        double a = 4.5;
        double b = 3;

        io::printf("%g\n", fmaximum_num(a, b));    // prints 3 on x86-64
    }
    ```

- **`Vec3d::normalize_all` shows a squared length past `float`'s range,** the offset to a star, not 1e-9 beside 1 as the plan has it. A `float` vector keeps 1e-9 in a lane of its own. A micrometre in a kilometre stands in `Vec3d::length_all`, where one lane holds both.
- **`issignaling` takes `__builtin_nans("")`,** as neither `math.h` nor clang 20 gives `SNAN` here.
- **No example asserts a floating-point exception flag.** `rint`, `fromfpx` and the comparison macros name the exception in a comment, as their doc comments do. A test of the flags needs `fenv.h`, which std does not import, and `#pragma STDC FENV_ACCESS`.
- **`std::math` and `std::libc::math` both bind `math`,** so an example that needs both writes `import std::libc::math as cmath { … };`, as the guide says.
- **The comment review** read the 380 comments of the 211 examples. The writer's own reading changed 2. The independent review found 8 false or misleading ones, all in the situations told around the code: three took a hanging cable's height above the ground for the constant of its curve, and the others were on orthographic projections, a working week, a charged wire, the kinds of Bessel functions and the widest integer type. They are corrected, with five remarks on wording and one on the example of `rsqrtd`. The second round had no blocking finding.
- **Other processors.** Beyond the plan, the project that `gen_api.py --examples` writes, without `std::text::simdutf`'s, was built and run for AArch64 and RISC-V 64 under QEMU, in debug and in `--release` with asserts on, and natively in `--release` with and without `-march=x86-64-v3`: 528 passed, 0 failed in each.
