# std::math sine kernels in FMA at run time — Implementation Plan

## Overview

glibc's `sinf`, `cosf`, `sin` and `cos` run an FMA form on a processor that has FMA, so glam and cglm get FMA in a
default-flag build ([docs/performance/limits.md:87](docs/performance/limits.md#L87)). std's sine kernels are inline
SSE2 code there. This plan gives std's kernels the same choice: on x86-64, a call runs a copy compiled for AVX2 and FMA
where the processor has both, unless the build's flags already enable them or the build defines
`COVE_STD_NO_RUNTIME_SIMD`. FMA is the fused multiply-add instruction, which computes `a * b + c` with one rounding.

What it affects, measured at the default flags on a Ryzen 9 7900:

| Reached through | Kernel | Time before → after, 1,024 items |
| --- | --- | --- |
| `Vec4f`, `Vec3f` `sin`, `cos`, `sincos` | `_sincos_f` | 861 → 566 ns (−34 %) for `Vec4f` |
| their `_fast` forms | `_sincos_fast_f` | 787 → 546 ns (−31 %) |
| `Vec2f` forms, `Mat4f::rotation`, `Quatf::from_axis_angle`, `Quatf::slerp` | `_sincos2_f`, `_sincos2_fast_f` | rotation 7,124 → 5,678 ns (−20 %), slerp −7 % |
| `Vec4d`, `Vec3d` forms, `Quatd::slerp` | `_sincos_d`, `_sincos_fast_d` | `Vec4d` −40 %, `Quatd` slerp −14 % |
| `Vec2d` forms, `Mat4d::rotation`, `Quatd::from_axis_angle` | none: they stay inline | unchanged |

With `-march=x86-64-v3` and with `COVE_STD_NO_RUNTIME_SIMD`, the hot loops compile to the same instructions as before,
and the times stay within ±3 %. The whole-array functions call no sine and are not touched.[^which]
[Addendum: Measurements](#addendum-measurements) has every figure.

The kernels stay in [lib/std/math.cove](lib/std/math.cove) and get the language's own attribute, `[[cpu("avx2,fma")]]`
([spec 7.18](docs/spec/7-18-copies-per-instruction-set.md)). One compiler change goes with it: a release build no longer
keeps the standard library's `[[cpu]]` copies for the gain warning. Kept, they added 6.5 KB to every release program
that imports `std::math`, even one that calls no sine.

**Budget (hard).** Counted by `## Verification`'s formulas. A trial of every change below measured +35 code lines and
+165 lines in all in `math.cove`, and +4 and +10 in `emit_c.cpp`.

| File | Code lines | All lines |
| --- | --- | --- |
| `lib/std/math.cove` | at most +38 (1,038 → 1,076) | at most +180 (2,797 → 2,977) |
| `src/backend/emit_c.cpp` | at most +4 (1,066 → 1,070) | at most +10 (1,664 → 1,674) |
| any other file under `lib/` or `src/` | 0 | 0 |

Tests and documents are outside the budget. The base is `main` at 375ba134; line numbers are those of that commit.

---

## Architecture Decisions

### One `[[cpu]]` copy per kernel, chosen per call

Each kernel gets `[[cpu("avx2,fma")]]`. The precedent is spec 7.18, which exists to replace hand-written copies, and
the whole-array functions' run-time choice ([lib/std/math/arrays.x86_64.cove:33](lib/std/math/arrays.x86_64.cove#L33)),
which `[[cpu]]`'s lowering reproduces: the same `#if` on `COVE_STD_NO_RUNTIME_SIMD` and the flags' macros, then
`__builtin_cpu_supports`.

The choice is made at every call, not once per array. A call of the copy cannot be inlined, and it still measured
20 to 40 % faster than the inline SSE2 code, since a kernel is 30 to 60 instructions and the test is one load and a
predicted branch.[^per-call]

Two departures from std's other run-time choices ([.agents/ssot/simd-in-std.md](.agents/ssot/simd-in-std.md)):

- No leaf module and no target file. `[[cpu]]` compiles the copy only on x86-64, so the kernels stay where they are.[^no-leaf]
- No `FLAGS_…` constant and no asking function. The attribute's lowering already holds that rule.

### Every kernel is a body and a chooser

Each kernel's arithmetic moves, unchanged, into a plain `inline` function named `<kernel>_body`. The kernel's old name
becomes the `[[cpu]]` function, whose only statement calls the body. The C compiler inlines the body into each copy,
compiled for that copy's instructions.

The old names keep every caller and test working. The body gives the test something to compare the chosen copy with
(_The test of the choice_, below), and gives `Vec2d` the kernel without the choice.

### `double` kernels take two halves

A `[[cpu]]` function may not take a 32-byte vector, since the AVX copy would get it in a register and the chooser would
pass it in memory (spec 7.18). So for `double`:

| Function | Signature | Is |
| --- | --- | --- |
| `_sincos_d` | `inline (Vec4d, Vec4d) _sincos_d(Vec4d angles)` | unchanged for callers; returns `_sincos_d_halves(angles.xy, angles.zw)` |
| `_sincos_d_halves` | `[[cpu("avx2,fma")]] inline (Vec4d, Vec4d) _sincos_d_halves(Vec2d low, Vec2d high)` | returns `_sincos_d_body(low, high)` |
| `_sincos_d_body` | `inline (Vec4d, Vec4d) _sincos_d_body(Vec2d low, Vec2d high)` | today's body, its first line `Vec4d angles = __builtin_shufflevector(low, high, 0, 1, 2, 3);` |

`_sincos_fast_d` gets the same three. The results stay `(Vec4d, Vec4d)`: a pair is returned in memory by every copy
alike, and returning four halves made the x86-64-v3 build 5 % slower.[^halves]

`_sincos_libm`, which the body calls for angles of 2^20 or more, takes `(Vec2d low, Vec2d high)` too. Called from the
AVX copy with a `Vec4d` argument, it is a C compiler error ("AVX vector argument … changes the ABI").

### `Vec2d` keeps the inline kernel

`Vec2d`'s `sincos` and `sincos_fast` call `_sincos_d_body(*self, (Vec2d){})` and `_sincos_fast_d_body(…)` directly, as
methods of its own impl. Through the copy, `Mat4d::rotation`, which reaches the kernel through `Vec2d`, took 8 % longer.
`Mat4d::rotation` and `Quatd::from_axis_angle` therefore stay in the flags' instructions.[^vec2d]

### The set is `"avx2,fma"`, and the copy gives the bits of an x86-64-v3 build

The set names what the kernels use: FMA, and 256-bit registers for eight `float` lanes and their integer selects. On
200,000 random angles per kernel, a default build's copy gave bit for bit what a `-march=x86-64-v3` build gives.

### A kernel's last bits depend on the processor

In an optimized x86-64 build whose flags leave AVX2 and FMA open, a kernel's last bits are the x86-64-v3 bits on a
processor with both and today's bits on one without. Every result stays within its documented error.[^bits]
`COVE_STD_NO_RUNTIME_SIMD` gives the same bits on every processor. This is the plan's recommendation; the report puts it
to the user, since the whole-array functions chose the opposite for their AVX2 copies.

### std's `[[cpu]]` copies are not kept for the gain warning

The rule that changes is "a release build for x86-64 keeps each `[[cpu]]` copy of every module as a function, with
`[[gnu::used]] [[gnu::retain]]`, and records each set's copy for the gain warning". It becomes "of every module outside
the standard library". The warning at an attribute in `lib/std` is no warning the user can act on, and keeping the
copies costs every importer.[^retain]

Two places read the rule, both in [src/backend/emit_c.cpp](src/backend/emit_c.cpp): `cpu_copy_head`'s `kept`
([:1002](src/backend/emit_c.cpp#L1002)) and `emit_cpu_function`'s record ([:1061](src/backend/emit_c.cpp#L1061)). Both
ask one new function, `keeps_cpu_copies(function, header_copy)`, and neither tests `cpu_copies != nullptr` itself any
more. `check_cpu_gains` reads only what was recorded, so it needs no change. A module is the standard library's when its
name is `std` or starts with `std::`, the name the system directory reserves; the compiler already tells modules apart by
name, as `std::slice` in [src/backend/c_printer.cpp:99](src/backend/c_printer.cpp#L99).

### The test of the choice

A new test compares each of the six kernels with its body over 1,000 random angles. They must differ on at least one
angle exactly where the copy should run, and be equal everywhere otherwise:

```cove
#if defined(__x86_64__) && defined(__OPTIMIZE__) && !defined(COVE_STD_NO_RUNTIME_SIMD) && !(defined(__AVX2__) && defined(__FMA__))
    return __builtin_cpu_supports("avx2") && __builtin_cpu_supports("fma");
#else
    return false;
#endif
```

`__OPTIMIZE__` is in the condition because a debug build at `-O0` fuses no multiply and add, so its FMA copy gives the
flags' bits.[^optimize] This follows the rule that each wider path has a test that fails when the path does not run
([.agents/ssot/simd-in-std.md](.agents/ssot/simd-in-std.md), plan `constant-placement-and-simd-checks`).

One existing check fails with the copy, on this machine: `the_cheap_inverses_match_the_general_one` compares
`inverse_rigid` with `inverse` within 1e-6 ([tests/std/source/math_test.cove:506](tests/std/source/math_test.cove#L506)).
The translation column holds elements of 4 to 6, where a `float`'s unit in the last place (ulp) is 4.8e-7. Today the two
differ by 9.5e-7, 2 ulp; with the copy's sine, by 1.43e-6, 3 ulp. The limit becomes 2e-6, in a commit of its own, as
decision 37 of [.agents/ssot/std-math.md](.agents/ssot/std-math.md) did for `rsqrtf`.

---

## Public API

No public declaration changes. The internal declarations after the change, each with a doc comment:

```cove
[[cpu("avx2,fma")]] inline (Vec4f, Vec4f) _sincos_f(Vec4f angles);
inline (Vec4f, Vec4f) _sincos_f_body(Vec4f angles);
[[cpu("avx2,fma")]] inline (Vec2f, Vec2f) _sincos2_f(Vec2f angles);
inline (Vec2f, Vec2f) _sincos2_f_body(Vec2f angles);
[[cpu("avx2,fma")]] inline (Vec4f, Vec4f) _sincos_fast_f(Vec4f angles);
inline (Vec4f, Vec4f) _sincos_fast_f_body(Vec4f angles);
[[cpu("avx2,fma")]] inline (Vec2f, Vec2f) _sincos2_fast_f(Vec2f angles);
inline (Vec2f, Vec2f) _sincos2_fast_f_body(Vec2f angles);

(Vec4d, Vec4d) _sincos_libm(Vec2d low, Vec2d high);
inline (Vec4d, Vec4d) _sincos_d(Vec4d angles);
[[cpu("avx2,fma")]] inline (Vec4d, Vec4d) _sincos_d_halves(Vec2d low, Vec2d high);
inline (Vec4d, Vec4d) _sincos_d_body(Vec2d low, Vec2d high);
inline (Vec4d, Vec4d) _sincos_fast_d(Vec4d angles);
[[cpu("avx2,fma")]] inline (Vec4d, Vec4d) _sincos_fast_d_halves(Vec2d low, Vec2d high);
inline (Vec4d, Vec4d) _sincos_fast_d_body(Vec2d low, Vec2d high);
```

In C++, a file-local function of `emit_c.cpp`'s anonymous namespace, placed before `cpu_copy_head`:

```cpp
bool keeps_cpu_copies(const Decl &function, bool header_copy);
```

---

## Ordered Implementation Steps

1. **Compiler.** In [src/backend/emit_c.cpp](src/backend/emit_c.cpp), add `keeps_cpu_copies` before `cpu_copy_head`
   (line 992):

    ```cpp
    /**
     * Whether `function`'s copies are kept for the gain warning: in a build that keeps them (Instances::cpu_copies), in the
     * module's own file, and outside the standard library, whose markings are not the program's to change (spec 7.18).
     */
    bool keeps_cpu_copies(const Decl &function, bool header_copy) {
        const std::string &module = function.sym->module->name;

        return active_instances().cpu_copies != nullptr && !header_copy && module != "std" && !module.starts_with("std::");
    }
    ```

    Line 1002 becomes `std::string kept = keeps_cpu_copies(function, header_copy) ? "[[gnu::used]] [[gnu::retain]] " : "";`
    and line 1061 `if (listed && keeps_cpu_copies(function, header_copy)) {`. Check:
    `grep -n 'cpu_copies != nullptr' src/backend/emit_c.cpp` prints only the line inside `keeps_cpu_copies`.
    `function.sym` is set for every `[[cpu]]` function: both callers pass a module-level function definition
    ([:1243](src/backend/emit_c.cpp#L1243), [:1386](src/backend/emit_c.cpp#L1386)), and the parser rejects the
    attribute anywhere else.

2. **Its test.** Append case 12 to [tests/project/test_cpu_gain.sh](tests/project/test_cpu_gain.sh): replace
   `source/main.cove` with a program that imports `std::math { Vec3f }` and prints a `dot`, after saving the fixture's
   (as case 7 does). Build `--release`, then check that `gains` prints nothing, that
   `grep -c 'gnu::used' build/release/c/std__math.c` prints 0, and that `nm build/release/app | grep -c '__cpu_avx2_fma__'`
   prints 0. This case passes before step 4 too, and it is what keeps the 6.5 KB out once step 4 adds the copies.

3. **The inverse check.** In [tests/std/source/math_test.cove:506](tests/std/source/math_test.cove#L506), change
   `1e-6f` to `2e-6f` in the `inverse_rigid` check only, with the comment
   `// 4 ulp of the translation column's elements, up to 6 in size; the sine's last bits move the two inverses apart.`
   A commit of its own.

4. **The kernels**, in [lib/std/math.cove](lib/std/math.cove):

    1. For each of `_sincos_f` (line 125), `_sincos2_f` (168), `_sincos_fast_f` (202) and `_sincos2_fast_f` (240):
       rename the definition to `<name>_body`. Above it, under the existing doc comment, add the chooser:

        ```cove
        [[cpu("avx2,fma")]] inline (Vec4f, Vec4f) _sincos_f(Vec4f angles) {
            return _sincos_f_body(angles);
        }
        ```

       and give the body a doc comment of its own: "`_sincos_f`'s arithmetic, compiled for the instructions of the
       function it is inlined into: each copy of `_sincos_f`.", with `Parameters:` (`angles`: as for `_sincos_f`),
       `Returns:` (the sine and the cosine of each lane) and `Cost:` ("`_sincos_f`'s, in its caller's instructions.").
    2. `_sincos_libm` (line 319): parameters `Vec2d low, Vec2d high`; first line
       `Vec4d angles = __builtin_shufflevector(low, high, 0, 1, 2, 3);`; its doc comment's `angles` entry becomes
       `low` (angles 0 and 1, in radians) and `high` (angles 2 and 3).
    3. `_sincos_d` (line 350) and `_sincos_fast_d` (line 409): split each into the three functions of the table in
       _`double` kernels take two halves_. The existing doc comment stays on `_sincos_d` and `_sincos_fast_d`. The body's
       `return _sincos_libm(angles);` becomes `return _sincos_libm(low, high);`. `_sincos_d_halves`'s doc comment says
       which copy a call runs and why the lanes come in halves; `_sincos_d_body`'s names its two callers.
    4. `impl Vector<double> for Vec2d` (line 859): add

        ```cove
        inline (Vec2d, Vec2d) sincos() const {
            Vec4d s, Vec4d c = _sincos_d_body(*self, (Vec2d){});

            return s.xy, c.xy;
        }
        ```

       and the same `sincos_fast` over `_sincos_fast_d_body`. Its doc comment adds: its sine kernels inline, in the build's
       flags' instructions, since a call of the FMA copy costs `Mat4d::rotation` more than FMA saves it.
    5. The `Vector` trait's doc comment (line 433): after "as with FMA", say that an optimized x86-64 build also fuses
       them in the sine and cosine where the processor has AVX2 and FMA, `Vec2d`'s aside, so their last bits depend on
       the processor; `COVE_STD_NO_RUNTIME_SIMD` keeps them the same on every processor.

   Check: `grep -c 'cpu("avx2,fma")' lib/std/math.cove` prints 6. `make PROFILE=release`, then in `tests/std`
   `cove test --release --filter math` passes.

5. **The test of the choice.** In [tests/std/source/math_test.cove](tests/std/source/math_test.cove), before
   `the_float_kernels_match_libm` (line 910), add `runs_the_fma_copy()`, whose body is the `#if` of
   _The test of the choice_, and `[[test]] void the_sine_kernels_run_their_fma_copy_where_the_processor_has_it()`. Over
   `RANDOM_CASES` angles `random4d() * 10`, the test counts per kernel the calls whose results differ from the body's
   (the float kernels on `to4f` of the angles, the two-lane ones on `.xy`, the `double` ones on the halves). Then, for
   each kernel, `test::checkf((count > 0) == runs_the_fma_copy(), …)` naming the kernel, the count and what was
   expected. The test is declared on every target, as `arrays_test.cove`'s are.

6. **Documents and decisions**, as `## Documentation Impact` lists. Then `make PROFILE=release api-docs`.

7. **Speed and the figures.** Run the script of [Addendum: The benchmark script](#addendum-the-benchmark-script) on a
   worktree of `main` and on the branch, alternately, on an idle machine. Write the branch's math rows of the default
   and x86-64-v3 tables into [docs/performance/results.md](docs/performance/results.md), with a bullet naming the run's
   date. Put the new figures in the doc comments' `Cost:` lines and in [docs/std/math.md](docs/std/math.md)'s sine table.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `src/backend/emit_c.cpp` |
| Modify | `tests/project/test_cpu_gain.sh` |
| Modify | `lib/std/math.cove` |
| Modify | `tests/std/source/math_test.cove` |
| Modify | `docs/spec/7-18-copies-per-instruction-set.md` |
| Modify | `docs/rationale/copies-per-instruction-set.md` |
| Modify | `docs/rationale/the-standard-library.md` |
| Modify | `docs/build/compiling.md` |
| Modify | `docs/std/math.md` |
| Modify | `docs/std/README.md` |
| Modify | `docs/performance/limits.md` |
| Modify | `docs/performance/results.md` |
| Modify | `docs/api/std/math.md` (generated) |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/README.md` |
| Modify | `.agents/ssot/cpu-copies.md` |
| Modify | `.agents/ssot/simd-in-std.md` |
| Modify | `.agents/ssot/std-math.md` |

---

## Expected Behaviour

Which form of the kernel a call runs, per build. "Copy" is the AVX2 and FMA copy, whose bits are an x86-64-v3 build's;
"flags" is the body in the build's own instructions, today's bits.

| Reached through | default flags, optimized, processor with AVX2 and FMA | the same, processor without | `-march=x86-64-v3` | `COVE_STD_NO_RUNTIME_SIMD` | debug build (`-O0`) | AArch64, RISC-V 64 |
| --- | --- | --- | --- | --- | --- | --- |
| `Vec4f`, `Vec3f`, `Vec2f`: `sin`, `cos`, `sincos` and `_fast` forms | copy | flags | flags (FMA inline) | flags | copy, flags' bits | flags |
| `Mat4f::rotation`, `Quatf::from_axis_angle`, `Quatf::slerp` | copy | flags | flags (FMA inline) | flags | copy, flags' bits | flags |
| `Vec4d`, `Vec3d`: all six forms; `Quatd::slerp` | copy | flags | flags (FMA inline) | flags | copy, flags' bits | flags |
| `Vec2d`: all six forms; `Mat4d::rotation`, `Quatd::from_axis_angle` | flags | flags | flags (FMA inline) | flags | flags | flags |

Cases the tests pin (all unit-testable, in `tests/std`):

- The new test: the chooser differs from its body on some of 1,000 angles in the first column's build, and equals it in
  every other column. Measured over 200,000 angles in the first column: `_sincos_f` differed on 35 % of calls,
  `_sincos2_f` on 20 %, `_sincos_d` on 4 %, `_sincos_fast_d` on 66 %.
- Unchanged and still passing in every column: the float kernels within 1e-7 and 1.6e-7 of libm, and the two-lane
  kernels equal to the four-lane ones bit for bit; the `double` kernel within 1 ulp of `sinl`; a lane of 2^20 or more
  taking glibc's `sin` and `cos`, now through the copy; a NaN kept in its lane; a `Vec3d` equal to the `Vec4d` lanes.
- With the copy, the largest float error found over 200,000 angles fell from 8.72e-8 to 7.38e-8, and the fast one from
  1.44e-7 to 1.30e-7. The `double` kernel's largest found over 16 million angles was 0.7988 ulp in both forms.

Manual: `nm` of a release program that imports `std::math` and calls no sine lists no `__cpu_avx2_fma__` symbol
(step 2's case automates it).

---

## Verification

1. **Size:**
    - code lines: `grep -cvE '^\s*($|//|/\*\*|\*)' lib/std/math.cove src/backend/emit_c.cpp`, 1,038 and 1,066 before;
    - all lines: `wc -l lib/std/math.cove src/backend/emit_c.cpp`, 2,797 and 1,664 before;
    - `git diff --stat 375ba134 -- src lib` lists only those two files and `docs/api` is not under them.
2. **Tests on the host,** in `tests/std`, with the branch's release cove: `cove test --filter math` in debug,
   `--release`, and `--release --cflag -UNDEBUG` with each of `-march=x86-64-v2`, `-march=x86-64-v3`,
   `-march=x86-64-v4`, `-DCOVE_STD_NO_RUNTIME_SIMD`, and `-march=x86-64-v2 -DCOVE_STD_NO_RUNTIME_SIMD`. The trial passed
   all of them, 135 tests each, 133 and 2 skipped in plain `--release`.
3. **Target runs:** `make test ONLY='std*'`, which adds AArch64 and RISC-V 64 under QEMU and the UBSan and TSan runs
   ([tests/CLAUDE.md](tests/CLAUDE.md), Targeted checks). The trial's AArch64 run passed.
4. **The compiler change:** `make test ONLY='project/test_cpu_gain project/test_cpu_copies'`.
5. **Speed:** step 7's runs. At the default flags, std's own time falls by at least 25 % on `Vec4 sincos`,
   `Vec4 sincos_fast`, `Vec4d sincos` and `Vec4d sincos_fast`, 15 % on `Rotation from axis and angle`, 5 % on
   `Quat slerp` and `Quatd slerp`, and moves less than 5 % on `Rotation in double from axis and angle`. With x86-64-v3
   and in the no-runtime-simd table, no math row moves more than 5 %. A row outside these goes to the user.
6. **Documents:** `python3 tools/docs/gen_api.py --check` with the release compiler;
   `python3 tools/docs/prose_check.py docs/std/math.md docs/build/compiling.md docs/performance/limits.md`; `make docs`.
7. **Everything:** `make test`, then `make test-checked` on the tip, since `src/` changes.

---

## Documentation Impact

- **Spec 7.18,** Gain warning ([docs/spec/7-18-copies-per-instruction-set.md:23](docs/spec/7-18-copies-per-instruction-set.md#L23)
  and :29): the build reads and keeps the copies of the program's modules outside the standard library; std's are
  neither kept nor checked.
- **Rationale of `[[cpu]]`** ([docs/rationale/copies-per-instruction-set.md:69](docs/rationale/copies-per-instruction-set.md#L69)):
  the same sentence, with the 6.5 KB that keeping std's copies would cost each importer of `std::math`.
- **[docs/build/compiling.md](docs/build/compiling.md):** line 5's list of what asks the processor adds the sine and
  cosine of `std::math`'s vectors, `Vec2d`'s aside; a table row "x86-64, any flags: AVX2 and FMA for `std::math`'s sine
  and cosine when the processor has both", with the measured gain; the `COVE_STD_NO_RUNTIME_SIMD` paragraph (line 55)
  adds them; the gain-warning paragraph (line 73) says std's copies are not kept. The "SIMD code is in small leaf
  modules" sentence (line 8) adds that the sine kernels use `[[cpu]]` in `math.cove` instead.
- **[docs/std/math.md](docs/std/math.md):** the sine table (line 255) gets three time columns: the default flags on a
  processor without AVX2 and FMA, the same with them, and x86-64-v3. A bullet below it says which forms ask the
  processor, that `Vec2d`'s, `Mat4d::rotation`'s and `Quatd::from_axis_angle`'s do not, and that the last bits then
  depend on the processor within the stated errors, with `COVE_STD_NO_RUNTIME_SIMD` for the same bits everywhere.
  "How it works" (line 278) gets one sentence on the copy.
- **[docs/std/README.md:139](docs/std/README.md#L139)** and
  **[docs/rationale/the-standard-library.md:61](docs/rationale/the-standard-library.md#L61):** add the sine kernels to
  the run-time choices, with the processor-dependent last bits.
- **[docs/performance/limits.md:87](docs/performance/limits.md#L87):** the bullet becomes: glibc and std both pick an
  FMA form at run time; `Vec2d` and the `double` functions of one angle stay in SSE2 at the default flags, where a call
  of the copy cost `Mat4d::rotation` 8 %.
- **[docs/performance/results.md](docs/performance/results.md):** step 7.
- **[ARCHITECTURE.md](ARCHITECTURE.md),** the backend paragraph (line 9): `cpu_copy_head` and `emit_cpu_function` ask
  `keeps_cpu_copies`, which leaves out the standard library's modules.
- **`.agents/ssot/`:** in `cpu-copies.md`, a plan choice that std's copies are neither kept nor checked, and that std
  uses `[[cpu]]` for the sine kernels while its hand-written choices stay; in `simd-in-std.md`, the summary line and a
  plan-choices paragraph (the six kernels, the set, the halves, `Vec2d`, the test with `__OPTIMIZE__`) and a known gap
  (a debug build's copy cannot be told from the flags' form by its bits); in `std-math.md`, plan choices (bodies and
  choosers, `Vec2d`'s own `sincos`) and a known gap (`Vec2d`, `Mat4d::rotation` and `Quatd::from_axis_angle` stay
  SSE2 at the default flags); the index lines of both SIMD areas in `README.md`. The user's answer to the bits question
  goes into `simd-in-std.md`'s decisions.
- **API reference:** `make PROFILE=release api-docs`; the internal functions do not appear, but every line link moves.

---

## Potential Challenges

- **A body called from the AVX copy with a 32-byte vector by value is a C compiler error.** Every function the copies
  call takes halves, pointers or 16-byte vectors; the trial compiled with clang 20 at every flag set of Verification 2.
- **Results that equal by chance.** The test's 1,000 angles make a miss on an FMA processor about 10^-18 likely for
  the `double` kernel, the rarest at 4 % of calls.
- **The bench run is noisy.** Two builds of the same source differed by up to 6 % on `Rotation` in the trial; compare
  minimums over several alternating runs before reporting a row.

---

## Critical Files

- [docs/spec/7-18-copies-per-instruction-set.md](docs/spec/7-18-copies-per-instruction-set.md): the attribute, its
  lowering and its limits.
- [lib/std/math/arrays.x86_64.cove](lib/std/math/arrays.x86_64.cove): std's existing run-time choice in `std::math`.
- [lib/std/math.cove:104-430](lib/std/math.cove#L104): the six kernels and `_sincos_libm`.
- [src/backend/emit_c.cpp:992-1080](src/backend/emit_c.cpp#L992): how copies are printed and kept.
- [tests/std/source/math/arrays_test.cove:157](tests/std/source/math/arrays_test.cove#L157): the shape of a test of a
  run-time choice.
- [tests/project/test_cpu_gain.sh](tests/project/test_cpu_gain.sh).

---

## Non-Goals

- **`Vec2d` through the copy.** It measured −10 % for `Vec2d`'s `sincos` and −7 % for `Quatd::from_axis_angle`, but
  +8 % for `Mat4d::rotation`. The report asks the user.
- **FMA in the whole-array functions' AVX2 copies.** They call no sine, and they promise the bits of the single calls.
- **One copy per whole function, such as `Mat4f::rotation`.** `[[cpu]]` rejects functions of generic impls, and
  the kernel's copy already gains.
- **Keeping the copies of `COVE_PATH` libraries out.** They may be the developer's own, whom the warning serves.
- **AArch64.** Its kernels always fuse where the flags allow; nothing is asked there.

---

## Addendum: Measurements

Ryzen 9 7900, WSL2, clang 20, release profile (`-O2`, LTO), core 7, minimum of 21 samples over five alternating runs,
2026-12-24. Loops shaped as `bench/compare`'s, 1,024 items each; "base" is 375ba134, "plan" the trial of this plan.

| Work | base | plan | base v3 | plan v3 | base no-rt | plan no-rt | default | v3 | no-rt |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| Vec4 sincos | 861 | 566 | 452 | 454 | 871 | 858 | −34.2 % | +0.4 % | −1.4 % |
| Vec4 sincos_fast | 787 | 546 | 371 | 370 | 797 | 797 | −30.7 % | −0.2 % | 0.0 % |
| Vec4d sincos | 2,872 | 1,728 | 1,485 | 1,491 | 2,791 | 2,855 | −39.8 % | +0.4 % | +2.3 % |
| Vec4d sincos_fast | 1,326 | 802 | 503 | 509 | 1,322 | 1,286 | −39.5 % | +1.1 % | −2.7 % |
| Rotation (`Mat4f::rotation`) | 7,124 | 5,678 | 4,756 | 4,849 | 7,106 | 7,118 | −20.3 % | +1.9 % | +0.2 % |
| Rotation double | 9,900 | 9,836 | 8,899 | 8,934 | 9,768 | 9,908 | −0.6 % | +0.4 % | +1.4 % |
| Quat slerp | 10,429 | 9,718 | 8,204 | 8,206 | 10,415 | 10,443 | −6.8 % | 0.0 % | +0.3 % |
| Quatd slerp | 22,721 | 19,534 | 16,774 | 16,782 | 22,426 | 22,243 | −14.0 % | 0.0 % | −0.8 % |
| Quat from_axis_angle | 3,636 | 2,925 | 2,211 | 2,199 | 3,594 | 3,607 | −19.6 % | −0.5 % | +0.4 % |
| Vec2 sincos (512 calls) | 1,410 | 981 | 820 | 812 | 1,399 | 1,418 | −30.4 % | −0.9 % | +1.4 % |
| Vec3 sincos (256 calls) | 1,110 | 793 | 590 | 597 | 1,101 | 1,104 | −28.6 % | +1.2 % | +0.3 % |
| Vec2d sincos (512 calls) | 3,690 | 3,634 | 2,969 | 2,972 | 3,682 | 3,613 | −1.5 % | +0.1 % | −1.9 % |
| Vec3d sincos (256 calls) | 3,028 | 1,855 | 1,694 | 1,697 | 3,019 | 3,011 | −38.7 % | +0.2 % | −0.2 % |
| Quatd from_axis_angle | 8,386 | 8,371 | 7,054 | 7,044 | 8,360 | 8,398 | −0.2 % | −0.1 % | +0.4 % |

In the v3 and no-rt builds, `objdump` showed the loops of `Vec4 sincos`, `Vec4 sincos_fast`, `Rotation`,
`Quat from_axis_angle`, `Vec4d sincos` and `Rotation double` instruction for instruction the same before and after,
stack offsets aside; their differences are noise.

The forms tried for the `double` kernel and for `Vec2d`, in ns per 1,024, minimum of four runs (other rows as above):

| Form | Vec4d sincos | Rotation double | Vec2d sincos | Quatd from_axis_angle | Vec4d sincos, v3 |
| --- | --- | --- | --- | --- | --- |
| base | 2,821 | 9,806 | 3,667 | 8,298 | 1,483 |
| `Vec4d` by pointer to the copy (C trial) | about 5,300 | – | – | – | – |
| halves in, four halves out; `Vec2d` inline | 1,743 | 9,836 | – | – | 1,550 |
| halves in, `(Vec4d, Vec4d)` out; `Vec2d` inline (the plan) | 1,726 | 9,804 | 3,616 | 8,282 | 1,482 |
| the same; `Vec2d` through the four-lane copy | 1,737 | 10,868 | 3,375 | 7,745 | – |
| the same; `Vec2d` through a two-lane copy | 1,711 | 10,605 | 3,310 | 7,710 | – |

On a processor without AVX2 and FMA the chooser's test is all that is added. A C trial forcing the test false measured
the SSE2 path within ±2 % of the inline kernel: 918 against 909 ns for `Vec4f`, 6,584 against 6,798 for a rotation.

## Addendum: The benchmark script

`run.py` has no filter. This script, the precedent's of plan `std-math-array-functions` with another filter, adds one,
and the table `default-no-runtime-simd`. Give it the tree's absolute path, and run it with the Makefile's `BENCH_ENV`,
after `make PROFILE=release` and the clang 22 build that `make bench-compare` makes.

```text
import importlib.util, sys
ROOT = sys.argv[1]
spec = importlib.util.spec_from_file_location("run", ROOT + "/bench/compare/run.py")
run = importlib.util.module_from_spec(spec); sys.modules["run"] = run; spec.loader.exec_module(run)
original = run.run_cove
run.run_cove = lambda cove, args, project=run.HERE, env=None: original(cove, [args[0], "--filter", "math_test::math_", *args[1:]], project, env)
sets = run.flag_sets
no_choice = run.FlagSet("default-no-runtime-simd", ["-DCOVE_STD_NO_RUNTIME_SIMD"], "", "baseline")
run.flag_sets = lambda: (sets()[0] + [no_choice], sets()[1])
sys.argv = ["run.py", ROOT + "/build/release/cove", "/usr/lib/llvm-20/bin/clang++", ROOT + "/build/compare-clang22/release/cove"]
run.main()
```

---

## Notes

[^which]: std's trigonometry is all in the six kernels of `math.cove`: every `sin`, `cos` and `sincos` of a vector,
    `Mat4f::rotation` and `Mat4d::rotation` (through `T<2>`'s `sincos`), `Quat<T>::from_axis_angle` and both `slerp`s.
    std calls glibc only for a `double` angle of 2^20 or more, and `Quatd::slerp` calls glibc's `acos`, which glibc
    already runs in FMA. `perspective` takes its cotangent from a polynomial of its own. The whole-array functions call
    none of them: `rotate_all` goes through `to_mat3` and `transform_all`. In the 2026-12-20 rows std already led glam
    and cglm on every affected row at the default flags (`Rotation` 1.05 against glam, `Quat slerp` 1.15 against cglm);
    the trial widens those leads to about 1.3 and 1.2.

[^per-call]: The rationale of `[[cpu]]` says a test before each small call costs about what wider instructions save.
    That holds for a helper of a few instructions; the sine kernels are 30 (`_sincos2_f`) to 60 (`_sincos_d`)
    instructions, and their FMA form saves a third to a half of them. The call adds about 1 ns and the spills of
    registers live across it. A dispatch once per array would need new whole-array sine functions and would not speed
    up the calls the rows time.

[^no-leaf]: Std's other kernels sit in leaf modules because each target file is compiled only for its architecture,
    and `[[gnu::target("avx2,fma")]]` would not compile for AArch64. `[[cpu]]` puts each copy under
    `#if defined(__x86_64__)` itself. Moving the kernels into `std::math::simd` would also work, but moves 300 lines
    and changes the tests' names for no gain over the attribute.

[^halves]: In the trial, a `Vec4d` passed by pointer cost 9 ns more per call than inline SSE2 code: the caller stores
    two 16-byte halves and the copy loads one 32-byte vector, which the processor cannot forward from the two stores.
    Two `Vec2d` arguments arrive in registers. Four `Vec2d` results made the x86-64-v3 build, where no copy exists,
    store each result as four 16-byte halves where it stored two 32-byte vectors, 5 % slower on `Vec4d sincos`. A
    `(Vec4d, Vec4d)` result is a 64-byte struct, which the C calling convention returns in memory with or without AVX,
    so the copies may return it; Cove accepts it, since only a direct vector of 32 bytes is rejected.

[^vec2d]: `Mat4d::rotation` holds the axis in registers across the call and builds 16 doubles from its result, so the
    spills and the 32-byte result in memory cost more than FMA saves on two lanes in one SSE2 register. `Vec2d`'s
    `sincos` alone gained 8 to 10 % through the copy, and `Quatd::from_axis_angle` 7 %. `std::math`'s decision 32 kept
    `Mat3d`'s inverse in its old form over a 4 % loss at the default flags, so the plan avoids the 8 % one. The cost of
    the choice: on a processor with AVX2 and FMA, `Vec2d`'s last bits may differ from `Vec4d`'s for the same angle,
    within the stated error; no test compares them.

[^bits]: Measured over 200,000 random angles per kernel and 16 million for the `double` kernel's ulp search, the error
    did not grow: see `## Expected Behaviour`. An `-march=x86-64-v3` build already gives the copy's bits, and the
    x86-64-v3 runs of `make test` check the stated errors there. glibc's `sin` and `cos`, which the contenders call,
    also give results that depend on the processor. `normalize_fast` already differs between x86-64 and AArch64
    ([docs/std/math.md:174](docs/std/math.md#L174)). The whole-array functions' AVX2 copies leave FMA out "so a build
    gives the same bits on every processor", a plan choice, not the user's; there FMA would also break their promise of
    the single calls' bits.

[^retain]: A release program that imports `std::math` and calls only `dot` measured 6,859 bytes of text before,
    13,383 with the copies kept, and 6,859 again with this change. The gain warning keeps copies so it can read both
    even where the C compiler inlines them. A warning at `lib/std/math.cove` would name a line the user cannot change,
    and std's tests check its copies by their results.

[^optimize]: In the trial's debug build, every chooser gave its body's bits on all 1,000 angles while the copy ran.
    clang marks `a * b + c` as fusable whatever the optimization level, and only fuses it when it optimizes.

## Implementation Notes

Implemented on `feature/math-runtime-fma`, started from `feature/finished-trait-answers` (cd2e84eb). The two branches
under it change neither `lib/std/math.cove` nor the lines of `src/backend/emit_c.cpp` this plan touches; the line
counts at the start point were the plan's base, 1,038 and 1,066 code lines, 2,797 and 1,664 in all.

**User decisions (2026-12-24),** on the plan's two questions:

1. Accepted: in an optimized x86-64 build whose flags leave AVX2 or FMA out, a sine kernel's last bits depend on the
   processor, within the documented errors.
2. The middle option, as the fastest: `Vec2d`'s own `sincos` and `sincos_fast` and `Quatd::from_axis_angle` go through
   the FMA copy, and `Mat4d::rotation` calls `_sincos_d_body` inline. On a processor with AVX2 and FMA,
   `Mat4d::rotation`'s last bits may then differ from `Vec2d`'s `sincos` for the same angle, within the stated error.

Accepted by the user (2026-12-24), with the 14-line overrun of the all-lines budget: spec 7.18's change, std's `[[cpu]]` copies neither kept nor checked by the gain
warning, and the rigid inverse's test limit raised from 1e-6 to 2e-6.

**Size.** `lib/std/math.cove`: +35 code lines (1,073, budget +38), +193 in all (2,990, budget +180, 13 over: the doc
comments of decision 2's two `_rotation_sincos` functions, which the conventions require, less the `Vec2d` impl's
removed forms). `src/backend/emit_c.cpp`: +4 code lines (1,070, budget +4), +10 in all (1,674, budget +10). No other
file under `src/` or `lib/` changes.

**Deviations.**

- Decision 2 replaces step 4.4. `Vec2d`'s impl keeps only `normalize_fast`, so its `sincos` and `sincos_fast` are
  `T<2>`'s, which widen to `T<4>` and call `_sincos_d` and `_sincos_fast_d`, the choosers; `Quatd::from_axis_angle`
  reaches them the same way. `T<4,4>`'s `rotation` takes its sine and cosine from a new static
  `_rotation_sincos(T angle)` beside `_cot_half`, `T<2>`'s `sincos`, which `Mat4d` hides with
  `_sincos_d_body((Vec2d){ angle }, (Vec2d){})`, as it hides `_cot_half`: the precedent of a form measured for one
  element type hiding the generic function. `Mat4f::rotation` keeps `Vec2f`'s chooser.
- Step 2: case 12 of `test_cpu_gain.sh` moves the fixture's `source/geo.cove` aside while it runs and puts it back
  after. A project build compiles every module of `source/`, so `geo`'s own `[[cpu]]` functions would print their
  three warnings, and the case is about std's copies alone.
- Step 5: `runs_the_fma_copy` writes the plan's condition as `#if defined(__AVX2__) && defined(__FMA__)`, `false`,
  then `#elif` on x86-64, `__OPTIMIZE__` and no `COVE_STD_NO_RUNTIME_SIMD`: the same truth table, in lines of at most
  120 characters. The counts compare inline with `!=`, since a vector type does not satisfy `ops::Eq` for a generic
  helper.
- Step 7: `bench/compare/run.py` could not run on this machine: Zig, the `make bench-deps` builds of cglm and glm and
  the clang 22 cove are missing. So `docs/performance/results.md` is unchanged, and its math rows stay those of
  2026-12-20. The figures come from a scratch Cove project instead. It times the fourteen rows of the plan's addendum
  in loops shaped as `bench/compare`'s, 1,024 items, with `std::bench` (median of 21 samples), release profile, core
  7, under the exclusive bench lock. There were five alternating runs on the final code. "Base" is the start point's
  `lib/` through `COVE_HOME` with the branch's compiler, whose one change keeps nothing std compiled before. Each
  figure is the minimum of the five medians, in ns per 1,024 items (2026-12-24, Ryzen 9 7900, clang 20):

    | Work | base | branch | base v3 | branch v3 | base no-rt | branch no-rt | default | v3 | no-rt |
    | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
    | Vec4 sincos | 963 | 667 | 504 | 491 | 950 | 940 | −30.7 % | −2.7 % | −1.0 % |
    | Vec4 sincos_fast | 872 | 577 | 399 | 403 | 860 | 861 | −33.9 % | +1.1 % | +0.1 % |
    | Vec4d sincos | 3,054 | 1,873 | 1,581 | 1,547 | 3,074 | 2,989 | −38.7 % | −2.1 % | −2.8 % |
    | Vec4d sincos_fast | 1,441 | 838 | 528 | 523 | 1,432 | 1,385 | −41.9 % | −1.0 % | −3.3 % |
    | Rotation | 7,601 | 5,866 | 5,036 | 4,956 | 7,414 | 7,361 | −22.8 % | −1.6 % | −0.7 % |
    | Rotation double | 10,426 | 10,263 | 9,364 | 9,457 | 10,227 | 10,320 | −1.6 % | +1.0 % | +0.9 % |
    | Quat slerp | 10,722 | 10,009 | 8,808 | 8,804 | 10,797 | 11,009 | −6.7 % | −0.0 % | +2.0 % |
    | Quatd slerp | 22,940 | 20,106 | 17,605 | 17,246 | 22,631 | 22,590 | −12.4 % | −2.0 % | −0.2 % |
    | Quat from_axis_angle | 3,773 | 3,074 | 2,312 | 2,397 | 3,767 | 3,870 | −18.5 % | +3.7 % | +2.7 % |
    | Quatd from_axis_angle | 8,685 | 8,160 | 7,270 | 7,481 | 8,656 | 8,861 | −6.0 % | +2.9 % | +2.4 % |
    | Vec2 sincos (512 calls) | 1,503 | 1,065 | 855 | 872 | 1,500 | 1,523 | −29.2 % | +2.0 % | +1.5 % |
    | Vec3 sincos (256 calls) | 1,215 | 865 | 615 | 626 | 1,229 | 1,228 | −28.8 % | +1.8 % | −0.1 % |
    | Vec2d sincos (512 calls) | 3,873 | 3,623 | 3,129 | 3,127 | 3,820 | 3,864 | −6.4 % | −0.0 % | +1.1 % |
    | Vec3d sincos (256 calls) | 3,027 | 1,945 | 1,677 | 1,701 | 3,019 | 3,115 | −35.8 % | +1.4 % | +3.2 % |

    Every threshold of Verification 5 holds: at the default flags −31 to −42 % on the four `Vec4` rows (25 % asked),
    −22.8 % on `Rotation` (15 %), −6.7 % and −12.4 % on the slerps (5 %), −1.6 % on `Rotation double` (under 5 %);
    no x86-64-v3 or no-runtime-simd row moves more than 3.7 %. Decision 2's rows: `Vec2d sincos` −6.4 % and
    `Quatd from_axis_angle` −6.0 % through the copy, `Rotation double` −1.6 %, inline as before. An earlier run of the
    plan as written, with `Vec2d` inline, had `Vec2d sincos` at −0.2 % and `Quatd from_axis_angle` at −0.7 %.
- The doc comments' `Cost:` lines keep their `make bench-compare` figures for `-O2` and AVX2 and add the copy's time
  from this run; `docs/std/math.md`'s table takes all three columns from it, the first measured with
  `COVE_STD_NO_RUNTIME_SIMD`, which runs the SSE2 code without the test.

**Audit.** Round 1 found no BLOCKING finding. Its advisories fixed at the coordinator's request, before round 2:

- A1: decision 2's routes had no test. `mat4d_rotation_inlines_the_kernel_and_vec2d_runs_the_chooser` compares, on
  1,000 angles, column 0 of a rotation about z, exactly (cos, sin, 0, 0), with `_sincos_d_body`, and `Vec2d`'s
  `sincos` with the chooser `_sincos_d`. Invariant: `Mat4d::rotation` reads only `Mat4d`'s `_rotation_sincos`, and
  `Vec2d`'s `sincos` only `T<2>`'s, which widens to `_sincos_d`. The test failed with `Mat4d`'s form removed.
- A2: the 8 % that `Mat4d::rotation` lost through the copy was the plan's two-lane copy; under decision 2 the route
  would have been the four-lane chooser, which the plan measured at +10.8 % (9,806 → 10,868) and a run on this branch
  with `Mat4d`'s form removed at +12.6 % (10,270 → 11,567, minimum of five, noisy). The documents and the ssot now say
  about 11 %.
- A6 and A7: `docs/build/compiling.md`'s two changed paragraphs are wrapped to 120 columns, and spec 7.18's sentence
  on the standard library's copies ends the Gain warning item, so "It warns" keeps its subject.
- A5, a shared is-std helper beside `module_graph.cpp`'s `STD_SEGMENT`, stays an advisory: it would change another
  file under `src/`, whose budget is 0.

Round 2, the final round, found one BLOCKING finding, present since round 1: `docs/std/math.md`'s overview and
`math.cove`'s opening comment said every function is inline vector code, the whole-array loops apart, which the sine
kernels' calls of their copy now contradict. Both now name the sine kernels' call on x86-64. Invariant: what the guide
and the comment say about calls matches what the choosers lower to. With it, at the coordinator's request, three of
its advisories: `docs/std/README.md` says the sine kernels use `[[cpu]]` in `math.cove`, not a leaf module; the ssot
drops "`Vec2d`'s own `sincos`", which is `T<2>`'s, and wraps decision 41; and `Mat4d`'s `_rotation_sincos` costs the
four-lane body, its high half zeros. `math.cove` is now 2,991 lines, 14 over the budget, the comment's added line
included; its code lines stay 1,073.

