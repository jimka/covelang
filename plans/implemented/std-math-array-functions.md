---
depends-on: [std-math-faster-forms]
---

# std::math whole-array functions — Implementation Plan

## Overview

`std::math` gets eleven functions that work on whole arrays, and one single call, `Mat4f::affine`, each in `float` and in `double`. A game calls them to normalize every normal of a mesh, to move every point by one matrix, or to build the matrix of every object in a scene.

Eight of the eleven compute several items at once, which a loop over today's functions cannot do.[^why-now] The other three, `translate_all`, `scale_all` and `rotate_all`, are there to save the caller from writing the loop.

| Function | Does |
| --- | --- |
| `Vec3f::normalize_all(vectors, out)` | `normalize` of every vector |
| `Vec3f::normalize_all_fast(vectors, out)` | the same with one division per vector, a little less exact |
| `Vec3f::length_all(vectors, out)` | the length of every vector, into an array of `float` |
| `m.transform_points(points, out)` on `Mat4f` | every point times an affine matrix (one whose last row is 0, 0, 0, 1) |
| `m.transform_all(vectors, out)` on `Mat3f` | every vector times a 3×3 matrix, for directions and normals |
| `m.transform_all(vectors, out)` on `Mat4f` | every `Vec4f` times a 4×4 matrix, for points on their way into clip space |
| `m.transform_matrices(matrices, out)` on `Mat4f` | one matrix times every matrix, such as `view_projection * model[i]` |
| `Mat4f::affine(translation, rotation, factors)` | one matrix that scales, then rotates by a quaternion, then translates |
| `Mat4f::affine_all(translations, rotations, factors, out)` | `affine` of every element of three arrays |
| `Vec3f::translate_all(points, offset, out)` | `p + offset` of every point |
| `Vec3f::scale_all(points, factors, out)` | `p * factors` of every point, one factor per axis |
| `q.rotate_all(points, out)` on `Quatf` | every point turned by one quaternion |

On x86-64, a default build uses AVX2, the 32-byte vector instructions, when the processor it runs on has them. That makes most of the functions 1.5 to 2 times as fast there as in SSE2, the 16-byte instructions a default build is otherwise limited to. `translate_all` and `scale_all` are plain loops and gain nothing.

The functions are in [lib/std/math.cove](lib/std/math.cove). Their loops are in a new small module, `std::math::arrays`, written once and compiled twice on x86-64. Nothing in `src/` changes, and no existing function's body changes.

The plan also fixes one test of `std::math::simd` whose limit is tighter than the documented error. That is a step and a commit of its own.

**Budget (hard).** A trial of all the code and doc comments below measured +430 code lines and +1,288 lines in all.

| File | Code lines | All lines |
| --- | --- | --- |
| `lib/std/math.cove` | at most +104 (1,361 → 1,465) | at most +468 (3,595 → 4,063) |
| `lib/std/math/arrays.cove` | 2 | at most 26 |
| `lib/std/math/arrays/portable.cove` | at most 235 | at most 477 |
| `lib/std/math/arrays.x86_64.cove` | at most 97 | at most 344 |
| Together | at most +438 | at most +1,315 |
| `lib/std/math/simd*`, `src/` | 0 | 0 |

What each part adds, in the trial, with both element types counted:

| Part | Code lines |
| --- | --- |
| `normalize_all` and `normalize_all_fast`, with the step that `length_all` shares | 116 |
| `length_all` | 51 |
| `transform_points`, `transform_all` on `Mat3f` and `Mat4f`, and `transform_matrices`, which share one loop | 103 |
| `affine` | 8 |
| `affine_all` | 101 |
| `translate_all` and `scale_all` | 24 |
| `rotate_all` | 6 |
| imports, exports and the question to the processor | 21 |

`## Verification` has the commands that count. Tests, benchmarks and documents are outside the budget. What was shared to keep the size down is in the note.[^budget]

The base is `main` at b929c2aa, and line numbers are those of that commit. Where a number has moved, go by the function's name.

---

## Decisions Made by the User

Answers of 2026-12-20, carried out here:

1. The functions hang on the types: `Vec3f::normalize_all(v, v)` and `m.transform_points(points, out)`.
2. `normalize_all_fast` is included.
3. The functions check for AVX2 while the program runs, so ordinary builds use it on processors that have it.
4. `out` may be longer than the input. An `out` that is too short always aborts.
5. The limit of the test `the_float_estimate_is_within_four_ulp` is brought in line with the documented error.
6. Three more functions: a single call that builds a matrix from a translation, a unit quaternion and scale factors; its whole-array form; and one matrix times many.
7. Array functions that only translate, only rotate or only scale points, for convenience.
8. Two more functions that gain from decision 3: `length_all`, and `transform_all` on `Mat4f` over `Vec4f`.

How the third is done, the names in the sixth, and everything else below are this plan's choice.

---

## Architecture Decisions

### What is included, and what is not

`normalize_all`, `normalize_all_fast`, `transform_points` and `transform_all` on `Mat3f` are in because a real per-frame loop uses them and the whole-array form beats that loop, in a default build and in one with `-march=x86-64-v3`. The others are in by decisions 6 to 8. Measured and left out: `cross`, `dot`, and a quaternion of its own for each vector. [Addendum: What was left out](#addendum-what-was-left-out) has the numbers.

### The functions hang on the types, beside today's functions

`normalize_all`, `normalize_all_fast` and `length_all` are static functions of `Vec3f`, as [`Mat3f::load_packed`](lib/std/math.cove#L1083) is of `Mat3f`. The transforms are methods of the matrix, as [`store_packed`](lib/std/math.cove#L1097) is. The input comes first, then `out`. `double` is a twin written out, as everywhere in the module ([.agents/ssot/std-math.md](.agents/ssot/std-math.md), plan choices).[^shape]

`transform_all` means the same on both matrix types: `m * v` for every vector of the matrix's own size, `Vec3f` for `Mat3f` and `Vec4f` for `Mat4f`. `transform_points` is another operation. It takes `Vec3f` points, counts their missing fourth lane as 1, and so adds the translation.

The two cannot be mixed up by accident on `Mat4f`: an array of `Vec3f` given to `transform_all` is a compile error.

`translate_all` and `scale_all` are named after the existing `m.translate(v)` and `m.scale(v)`, and `rotate_all` after `q.rotate(v)`.

### The matrix of three parts is called `affine`

`compose`, the name other libraries use, is a keyword of Cove: struct composition ([src/lex/words.h:313](src/lex/words.h#L313)). `affine` is a noun like its neighbours `translation`, `rotation` and `scaling`. The module already uses the word in `inverse_affine`, and DirectXMath's function is `XMMatrixAffineTransformation`.

`affine` takes `to_mat4`'s columns, multiplies each by its factor, and puts the translation in column 3. Nothing is multiplied by a known 0 or 1. It takes 2.1 ns, where `Mat4f::translation(t) * q.to_mat4() * Mat4f::scaling(s)` takes 5.0, and gives an equal matrix. Only the sign of a zero may differ.

### `affine_all` builds two matrices a step in `float`

The step is `to_mat4`, operation for operation, on two quaternions side by side in `Vec8f32`. An odd last one goes through the same step with a quaternion of zeros beside it. Without AVX2 the step costs what `affine` in a loop costs, 2.0 ns against 2.1, and with it 1.13. So one source serves both copies, and no simpler portable loop is needed.

In `double` a quaternion already fills 32 bytes, so the loop builds one at a time, and its gain is smaller: 2.0 ns against 2.7.[^affine-forms]

### Translate and scale are plain loops, and rotate goes through the matrix

| Function | Body |
| --- | --- |
| `translate_all`, `scale_all` | a loop of one operation, inline in `math.cove`, with no AVX2 copy |
| `rotate_all` | `self.to_mat3().transform_all(points, out)` |

`translate_all` and `scale_all` take the same time as the caller's own loop at every length. An AVX2 copy would take 0.12 ns a vector in place of 0.21 in `float`, for about 70 more lines in the leaf.

`rotate_all` is three and a half times as fast as a loop over `rotate` for long arrays. For fewer than six vectors in `float`, or eight in `double`, the loop is as fast or faster. The doc comment says so.

Over long arrays, `transform_points` does all three for 1.0 to 1.4 times the cost of `translate_all` alone where AVX2 runs, and 2.3 to 2.8 times elsewhere. The documents therefore send a caller who does two or three of them to `affine` and `transform_points`.

### Arrays are ordinary `Vec3f` arrays

Input and output are `Slice<const Vec3f>` and `Slice<Vec3f>`. Arrays and slices convert to them in the call. There is no form for packed 12-byte vectors or for separate arrays of x, y and z.[^layout]

### The loops are a leaf module with an x86-64 file

std keeps code that differs by processor in small modules of its own, each with a `portable` submodule and a file per processor of the same names ([.agents/ssot/simd-in-std.md](.agents/ssot/simd-in-std.md)). `std::math::arrays` follows `std::bitset::popcount`:

| File | Holds |
| --- | --- |
| `lib/std/math/arrays/portable.cove` | the eight loops, four in `float` and four in `double`, the only place they are written |
| `lib/std/math/arrays.cove` | passes `portable` on; AArch64, RISC-V and every other target use this |
| `lib/std/math/arrays.x86_64.cove` | compiles the same eight loops a second time for AVX2, and chooses between the two |

The functions in `math.cove` check the lengths and call the leaf in one statement each, apart from the three for convenience.

### Four loops per element type serve eight functions

| Loop | Functions |
| --- | --- |
| `normalize_f` | `normalize_all`, `normalize_all_fast` |
| `length_f` | `length_all` |
| `transform_f` | `transform_points`, `transform_all` on both matrices, `transform_matrices` |
| `affine_f` | `affine_all` |

`normalize_f` and `length_f` share the first half of their step, `_lengths_f`, which turns a block sideways and computes its lengths. `transform_f` takes two arguments that say what the fourth column is multiplied by. Every shared form was timed against separate loops and is as fast over 1,024 items. Only `transform_matrices` pays a little: one or two matrices take 0.3 to 0.9 ns longer each, still less than the plain loop.

### One source gives both copies

The x86-64 file has no loop of its own. Each AVX2 function is marked `[[gnu::target("avx2")]]` and contains one `[[inline]]` call of the portable loop. The C compiler then compiles that loop's body with the caller's instructions. `count_avx2` in [lib/std/bitset/popcount.x86_64.cove:246](lib/std/bitset/popcount.x86_64.cove#L246) does the same with a shared body.

This has two consequences for how the loops are written:

- **No 32-byte vector is a parameter or a result.** Without AVX that changes how C passes the value, and clang warns (`-Wpsabi`). The loops take pointers.
- **The `float` transform is written out over `Vec8f32`,** not as the language's matrix product `m * four`. The product picks its AVX form by the build's flags ([spec 7.17](docs/spec/7-17-matrix-types.md)). Inside an AVX2 function of a default build it would still be the SSE2 form.

### The processor is asked only where the flags leave it open

`asks_avx2()` in the x86-64 file decides. It is the counterpart of `has_sse42()` in [lib/std/string/search.x86_64.cove:606](lib/std/string/search.x86_64.cove#L606).

| Build | `asks_avx2()` | What runs |
| --- | --- | --- |
| x86-64, flags without AVX2 (the default) | asks the processor | the AVX2 copy if it has AVX2, else the plain one |
| x86-64, flags with AVX2 (`-march=x86-64-v3`) | constant `false` | the plain copy, which then is AVX2 code; clang drops the other |
| `-DCOVE_STD_NO_RUNTIME_SIMD` | constant `false` | the plain copy, in what the flags allow; clang drops the other |
| AArch64, RISC-V and others | does not exist | the portable loop |

std's other x86-64 files also have a constant such as `FLAGS_SSE42`, which names what the flags enable. There is none here, because the code for the flags is the portable loop itself. The test still catches a misspelt macro, since it expects `false` from `asks_avx2()` in a build with AVX2 in its flags.

`__builtin_cpu_supports("avx2")` is a load and a test. The C runtime library reads the processor's features once, at startup, and says no when the operating system has not turned AVX on.

### Every loop of the leaf gets the AVX2 copy

Each is at least 1.5 times as fast with it over 1,024 items, except `affine_all` in `double` at 1.35 times. Each is at least level from the count at which the check is made ([Addendum: Speed](#addendum-speed)).

### The check is made from a fixed count up

| Function | Asked from | Why |
| --- | --- | --- |
| `normalize_all`, `normalize_all_fast`, `length_all` in `float` | 8 vectors | one step of the loop; below it both copies run the same one-at-a-time code |
| the same in `double` | 4 | the same |
| the transforms, `float` and `double` | 2 | the AVX2 copy wins from here in `double`, and from 3 in `float`; for one vector it gains nothing clear. A matrix is four vectors, so `transform_matrices` always asks |
| `affine_all`, `float` and `double` | 1 | the AVX2 copy is level or ahead from the first matrix |

A check from 4 vectors was also timed for the transforms. It made `double` arrays of two and three up to 1.5 times as slow, and gained nothing elsewhere.

### The AVX2 copy does not use FMA, so the bits are the same everywhere

FMA instructions multiply and add with one rounding instead of two, so they give other last bits. Nearly every processor with AVX2 also has FMA, but the copy is compiled for AVX2 alone. A default build then gives the same bits on every x86-64 processor, whichever copy runs.

The cost was measured in a run of its own, over 1,024 vectors and over 8, in ns per vector, before `length_all` and the matrix functions were added:

| Function | AVX2 | AVX2 with FMA |
| --- | --- | --- |
| all four normalize functions | – | no difference |
| `Mat4f` `transform_points` | 0.36, 0.46 at 8 | 0.31, 0.44 at 8 |
| `Mat3f` `transform_all` | 0.26, 0.44 at 8 | 0.20, 0.39 at 8 |
| `Mat4d` `transform_points` | 0.45, 0.63 at 8 | 0.44, 0.48 at 8 |
| `Mat3d` `transform_all` | 0.43, 0.55 at 8 | 0.42, 0.45 at 8 |

A build with `-march=x86-64-v3` has FMA in its flags and uses it, as all of `std::math` does. Its transforms and matrix products therefore differ in the last bits from a default build's. `affine` and `affine_all` do not: each of their multiplies is a statement of its own, as in `to_mat4`, so nothing fuses.

In such a build, the plain loop over `m * matrices[i]` is as fast as `transform_matrices`, and in `double` the one over `m * v` is as fast as `transform_all` on `Mat4d`. The flags give the single calls AVX2 and FMA too.

### `normalize_all` turns a block sideways, computes, and turns it back

One step loads eight `Vec3f` (four `Vec3d`), shuffles them into one vector of all x, one of all y and one of all z, does the arithmetic on those, and shuffles back. The C compiler splits each operation into the registers it has. So the same source serves SSE2, AVX2, AArch64 and RISC-V.[^portable] The loop's shape, blocks and then a tail, is that of std's other loops over a block at a time, such as [lib/std/fmt.cove:2032](lib/std/fmt.cove#L2032).

`normalize_all` and `normalize_all_fast` share one loop per element type, with a `bool fast` tested once per step. Testing it there costs nothing measurable, and it halves the number of AVX2 functions.

`length_all` stops after the square root. In `float` one shuffle puts the lengths in the order of the vectors; in `double` they are in order already. Its tail, for the vectors left over, repeats `length`'s arithmetic, so every result has the bits of `v.length()`.

### One loop adds up columns for all four transforms

Each result is `a * x + b * y + c * z + d * w`, where `a` to `d` are the matrix's columns. The `float` loop takes two vectors a step in one `Vec8f32`. The `double` loop takes one, since a `Vec4d` already fills 32 bytes.[^double-transform] The functions differ in the last term:

| Function | `offset`, the fourth column | `lane` | Last term |
| --- | --- | --- | --- |
| `Mat3f` `transform_all` | null | false | none: the loop gets a constant −0 for `d` |
| `Mat4f` `transform_points` | column 3 | false | `d`: the loop gets 1 for `w` |
| `Mat4f` `transform_all` | column 3 | true | `d * w` |
| `transform_matrices` | column 3 | true | `d * w`; the matrices are passed as four times as many `Vec4f` |

`transform_f` calls the loop in one of three places, each with constants, so clang removes the multiply by 1 and the addition of −0, which change no number. Without the third place, for a matrix with no fourth column, `transform_all` took 0.22 ns instead of 0.19 with `-march=x86-64-v3`.

### Each element's result does not depend on its place

A vector gives the same bits in the block loop, in the tail, and in an array of any length, whichever copy runs.

| Function | Equal bits to | Error |
| --- | --- | --- |
| `normalize_all` | `v.normalize()` | `normalize`'s: within 3 ulp of each lane |
| `normalize_all_fast` | itself only, not `normalize_fast` | within 4 ulp, on every processor[^fast-error] |
| `length_all` | `v.length()` | `length`'s |
| `transform_points` | itself only | may differ from `(m * (Vec4f){ p, 1 }).xyz` in the last bits (spec 7.17) |
| `transform_all`, on both matrices | itself only | may differ from `m * v` in the last bits (spec 7.17) |
| `transform_matrices` | itself only | may differ from `m * matrices[i]` in the last bits (spec 7.17) |
| `affine_all` | `Mat4f::affine(t, q, s)` | `affine`'s[^affine-error] |
| `translate_all`, `scale_all` | `p + offset`, `p * factors` | half an ulp |
| `rotate_all` | `q.to_mat3().transform_all(…)`, not `q.rotate(p)` | each lane within 5e-7 in `float` and 9e-16 in `double`, times the vector's length[^rotate-error] |

An ulp is the step between neighbouring floating-point numbers. No form of `transform_matrices` could have the bits of `m * matrices[i]` everywhere, since the compiler picks the order of that sum by the build's flags. Four rules in the code keep the table true:

- The squares `xx`, `yy` and `zz` are statements of their own. Clang fuses a multiply and an add into one rounding only inside one expression, so separate statements round the same everywhere. `dot` does the same.
- The tails of the normalize and length loops square the vector in a statement of its own too. They repeat the arithmetic of `normalize` and `length` and do not call them, since the leaf importing `std::math` would make an import cycle.
- The tail of the `float` transform is the block's sum, term for term, over `Vec4f`, with the multiply by 1 where the block has it.
- The steps of `affine_f` and `affine_d` repeat `to_mat4`'s operations one for one, for the same reason as the normalize tail: an import of `std::math` would be a cycle.

### The output may be the input, and may not be shorter

| Call | Result |
| --- | --- |
| `out` is the same elements as the input | works in place |
| `out` overlaps the input in any other way | not supported, as documented; not checked |
| `out` is longer | works; the elements past the input's length keep their values |
| `out` is shorter | aborts in every build: `range 0:9 is not within a slice of length 4` |
| the input is empty | does nothing; null data is fine |
| a zero vector, in either normalize | NaN in that element only |
| `length_all`, whose `out` is an array of another type | may not overlap the vectors at all, as documented; not checked |
| `transform_matrices` with its own matrix among the elements of `out` | works, since the loop copies the columns first |

`affine_all` has three inputs. `translations` gives the count:

| Call | Result |
| --- | --- |
| `rotations`, `factors` or `out` is shorter than `translations` | aborts in every build, as a short `out` does |
| any of them is longer | works; the rest is not read or written |
| `out` overlaps an input | not supported, as documented; not checked |
| a quaternion that is not of length 1 | a matrix that is no rotation, as `to_mat4` gives; nothing is checked, as there |
| a quaternion of zeros | no rotation: the scaling and the translation alone |
| a factor of 0 | flattens that axis, so the matrix has no inverse |
| a negative factor | mirrors that axis |

The length check is one sub-slice, `out[0:vectors.len]`, which already checks in every build. The message names the line in `lib/std/math.cove`, not the caller's line; the documents say so.[^line]

### `std::math` passes on `Slice`

`Slice` joins the module's export line, as `std::list` passes it on ([lib/std/list.cove:41](lib/std/list.cove#L41)). A caller with a pointer and a count can then write `(Slice<Vec3f>){ p, n }` with no second import.

### The estimate's test checks the documented bound

[tests/std/source/math/simd_test.cove:110](tests/std/source/math/simd_test.cove#L110) fails `simd::rsqrtf` above 4 ulp. The documented bound is 6 on any x86-64 processor, for `x` from 2^-125 up. The processor's own estimate differs between makers, so the test could fail on another processor although the library keeps its promise.

| Target | Documented bound | Limit in the test |
| --- | --- | --- |
| x86-64 | 6 ulp | 6 |
| AArch64 | 2 ulp | 2 |
| others, the portable form | exact `1 / sqrt` | 6; the test `the_portable_estimates_are_exact` already compares its bits |

The test draws `x` from 2^-20 to 2^20 today, all inside the documented range. It is widened to 2^-125 to 2^125.

Its `double` sibling ([line 124](tests/std/source/math/simd_test.cove#L124)) stays as it is. Its limit of 2 ulp cannot fail wrongly. The documented 1.1 holds for x86-64 and AArch64 only: the portable form rounds twice, which is proven within 1.5, so RISC-V would need a limit of its own.

---

## Public API

The same twelve exist for `Vec3d`, `Mat3d`, `Mat4d` and `Quatd`.

```cove
impl Vec3f {
    static inline void normalize_all(Slice<const Vec3f> vectors, Slice<Vec3f> out);
    static inline void normalize_all_fast(Slice<const Vec3f> vectors, Slice<Vec3f> out);
    static inline void length_all(Slice<const Vec3f> vectors, Slice<float> out);
    static inline void translate_all(Slice<const Vec3f> points, Vec3f offset, Slice<Vec3f> out);
    static inline void scale_all(Slice<const Vec3f> points, Vec3f factors, Slice<Vec3f> out);
}

impl Mat3f {
    inline void transform_all(Slice<const Vec3f> vectors, Slice<Vec3f> out) const;
}

impl Mat4f {
    static inline Mat4f affine(Vec3f translation, Quatf rotation, Vec3f factors);
    static inline void affine_all(Slice<const Vec3f> translations, Slice<const Quatf> rotations,
                                  Slice<const Vec3f> factors, Slice<Mat4f> out);
    inline void transform_points(Slice<const Vec3f> points, Slice<Vec3f> out) const;
    inline void transform_all(Slice<const Vec4f> vectors, Slice<Vec4f> out) const;
    inline void transform_matrices(Slice<const Mat4f> matrices, Slice<Mat4f> out) const;
}

impl Quatf {
    inline void rotate_all(Slice<const Vec3f> points, Slice<Vec3f> out) const;
}

export { Vec2f, Vec3f, Vec4f, Vec2d, Vec3d, Vec4d, Mat2f, Mat3f, Mat4f, Mat2d, Mat3d, Mat4d, Slice };
```

In use. The `[a:b]` form needs `import std::slice;` in the caller, as everywhere (spec 7.14):

```cove
Vec3f::normalize_all(normals, normals);                                  // an array, in place
world.transform_points(mesh.as_slice(), moved[0:mesh.len()]);            // a List<Vec3f> into an array
Vec3f::length_all(offsets, distances);                                   // an array of float
view_projection.transform_all(corners, clip);                            // arrays of Vec4f
Mat4f::affine_all(positions, turns, sizes, models);                      // the matrix of every object
view_projection.transform_matrices(models, models);                      // and of every object on the screen
spin.rotate_all(normals, normals);                                       // one quaternion over many vectors
```

The leaf, `std::math::arrays` and `std::math::arrays::portable`, has the same names on every target. The portable ones are `inline`. The `_d` ones have the same signatures over `Vec3d`, `Vec4d` and `Mat4d`.

```cove
void normalize_f(const Vec3f *in, Vec3f *out, size_t n, bool fast);
void length_f(const Vec3f *in, float *out, size_t n);
void transform_f(const Vec4f *columns, const Vec4f *offset, bool lane, const Vec4f *in, Vec4f *out, size_t n);
void affine_f(const Vec4f *translations, const Vec4f *rotations, const Vec4f *factors, Mat4f *out, size_t n);

export { Vec3f, Vec4f, Vec3d, Vec4d, Mat4f, Mat4d, size_t };
```

`n` counts vectors in the first three and matrices in `affine_f`. `transform_f` and `affine_f` take `Vec3f` arrays and quaternions as `Vec4f`: a `Quatf` holds one, and a `Vec3f` has the size and alignment of one. The fourth lane of a `Vec3f` input is loaded and not used, and that of a `Vec3f` result holds anything. `Quatf` itself is declared in `std::math`, which the leaf cannot import.

---

## Internal Structure

### `lib/std/math/arrays/portable.cove`

It imports the vector types it uses, `std::types::matrix { Mat4f, Mat4d }`, `std::libc::stddef { size_t }` and `std::libc::string { memcpy }`. Lanes marked `-1` are never read, so the compiler may leave anything there.

```cove
inline void _lengths_f(const Vec3f *in, Vec8f32 *lanes) {
    Vec8f32 v[4];
    memcpy(v, in, sizeof(v));
    // Each half of v[k] holds one vector.
    Vec8f32 low = __builtin_shufflevector(v[0], v[1], 0, 8, 1, 9, 4, 12, 5, 13);
    Vec8f32 high = __builtin_shufflevector(v[2], v[3], 0, 8, 1, 9, 4, 12, 5, 13);
    Vec8f32 z_low = __builtin_shufflevector(v[0], v[1], 2, 10, -1, -1, 6, 14, -1, -1);
    Vec8f32 z_high = __builtin_shufflevector(v[2], v[3], 2, 10, -1, -1, 6, 14, -1, -1);
    Vec8f32 x = __builtin_shufflevector(low, high, 0, 1, 8, 9, 4, 5, 12, 13);
    Vec8f32 y = __builtin_shufflevector(low, high, 2, 3, 10, 11, 6, 7, 14, 15);
    Vec8f32 z = __builtin_shufflevector(z_low, z_high, 0, 1, 8, 9, 4, 5, 12, 13);
    Vec8f32 xx = x * x;    // a statement each, so no multiply and add fuse, as in std::math's dot
    Vec8f32 yy = y * y;
    Vec8f32 zz = z * z;
    lanes[0] = x;
    lanes[1] = y;
    lanes[2] = z;
    lanes[3] = __builtin_elementwise_sqrt(xx + yy + zz);
}

inline void normalize_f(const Vec3f *in, Vec3f *out, size_t n, bool fast) {
    size_t i = 0;

    for (; n - i >= 8; i += 8) {    // 8: the vectors whose x fill a Vec8f32
        Vec8f32 v[4];
        [[inline]] _lengths_f(in + i, v);
        Vec8f32 scale = fast ? 1 / v[3] : v[3];

        for (int k = 0; k < 3; k++) {    // every x, every y and every z
            v[k] = fast ? v[k] * scale : v[k] / scale;
        }

        Vec8f32 z = v[2];    // a copy, as the last shuffles overwrite v
        Vec8f32 low = __builtin_shufflevector(v[0], v[1], 0, 8, 1, 9, 4, 12, 5, 13);
        Vec8f32 high = __builtin_shufflevector(v[0], v[1], 2, 10, 3, 11, 6, 14, 7, 15);
        v[0] = __builtin_shufflevector(low, z, 0, 1, 8, -1, 4, 5, 12, -1);
        v[1] = __builtin_shufflevector(low, z, 2, 3, 9, -1, 6, 7, 13, -1);
        v[2] = __builtin_shufflevector(high, z, 0, 1, 10, -1, 4, 5, 14, -1);
        v[3] = __builtin_shufflevector(high, z, 2, 3, 11, -1, 6, 7, 15, -1);
        memcpy(out + i, v, sizeof(v));
    }

    for (; i < n; i++) {
        Vec3f squares = in[i] * in[i];
        float length = __builtin_sqrtf(squares.x + squares.y + squares.z);
        out[i] = fast ? in[i] * (1 / length) : in[i] / length;
    }
}

inline void length_f(const Vec3f *in, float *out, size_t n) {
    size_t i = 0;

    for (; n - i >= 8; i += 8) {    // 8: the vectors whose x fill a Vec8f32
        Vec8f32 v[4];
        [[inline]] _lengths_f(in + i, v);
        Vec8f32 length = __builtin_shufflevector(v[3], v[3], 0, 4, 1, 5, 2, 6, 3, 7);    // the vectors in order
        memcpy(out + i, &length, sizeof(length));
    }

    for (; i < n; i++) {
        Vec3f squares = in[i] * in[i];
        out[i] = __builtin_sqrtf(squares.x + squares.y + squares.z);
    }
}
```

The `double` versions are the same over `Vec3d` and `Vec4d`, with `double length = __builtin_sqrt(…)` in the tails and a step of 4 vectors, in `Vec4d v[4]`. The shuffles of `_lengths_d` and the last ones of `normalize_d` differ:

```cove
    // _lengths_d
    Vec4d even = __builtin_shufflevector(v[0], v[2], 0, 1, 4, 5);
    Vec4d odd = __builtin_shufflevector(v[1], v[3], 0, 1, 4, 5);
    Vec4d z_even = __builtin_shufflevector(v[0], v[2], 2, -1, 6, -1);
    Vec4d z_odd = __builtin_shufflevector(v[1], v[3], 2, -1, 6, -1);
    Vec4d x = __builtin_shufflevector(even, odd, 0, 4, 2, 6);
    Vec4d y = __builtin_shufflevector(even, odd, 1, 5, 3, 7);
    Vec4d z = __builtin_shufflevector(z_even, z_odd, 0, 4, 2, 6);

        // normalize_d
        Vec4d even = __builtin_shufflevector(v[0], v[1], 0, 4, 2, 6);
        Vec4d odd = __builtin_shufflevector(v[0], v[1], 1, 5, 3, 7);
        v[0] = __builtin_shufflevector(even, z, 0, 1, 4, -1);
        v[1] = __builtin_shufflevector(odd, z, 0, 1, 5, -1);
        v[2] = __builtin_shufflevector(even, z, 2, 3, 6, -1);
        v[3] = __builtin_shufflevector(odd, z, 2, 3, 7, -1);
```

`length_d` needs no last shuffle: it copies `v[3]` out as it is.

The transforms:

```cove
inline void _transform_f(const Vec4f *columns, Vec4f d, bool lane, const Vec4f *in, Vec4f *out, size_t n) {
    Vec4f a = columns[0];    // copies, as out may hold the columns
    Vec4f b = columns[1];
    Vec4f c = columns[2];
    Vec8f32 x = __builtin_shufflevector(a, a, 0, 1, 2, 3, 0, 1, 2, 3);
    Vec8f32 y = __builtin_shufflevector(b, b, 0, 1, 2, 3, 0, 1, 2, 3);
    Vec8f32 z = __builtin_shufflevector(c, c, 0, 1, 2, 3, 0, 1, 2, 3);
    Vec8f32 w = __builtin_shufflevector(d, d, 0, 1, 2, 3, 0, 1, 2, 3);
    size_t i = 0;

    for (; n - i >= 2; i += 2) {    // 2: the vectors a Vec8f32 holds
        Vec8f32 v;
        memcpy(&v, in + i, sizeof(v));
        Vec8f32 xs = __builtin_shufflevector(v, v, 0, 0, 0, 0, 4, 4, 4, 4);
        Vec8f32 ys = __builtin_shufflevector(v, v, 1, 1, 1, 1, 5, 5, 5, 5);
        Vec8f32 zs = __builtin_shufflevector(v, v, 2, 2, 2, 2, 6, 6, 6, 6);
        Vec8f32 ws = lane ? __builtin_shufflevector(v, v, 3, 3, 3, 3, 7, 7, 7, 7) : 1 - (Vec8f32){};
        v = x * xs + y * ys + z * zs + w * ws;
        memcpy(out + i, &v, sizeof(v));
    }

    if (i < n) {    // the sum above, so the same bits
        out[i] = a * in[i].x + b * in[i].y + c * in[i].z + d * (lane ? in[i].w : 1);
    }
}

inline void transform_f(const Vec4f *columns, const Vec4f *offset, bool lane, const Vec4f *in, Vec4f *out, size_t n) {
    if (!offset) {
        [[inline]] _transform_f(columns, -(Vec4f){}, false, in, out, n);    // -0 changes no sum: no addition is left
    } else if (lane) {
        [[inline]] _transform_f(columns, *offset, true, in, out, n);
    } else {
        [[inline]] _transform_f(columns, *offset, false, in, out, n);
    }
}
```

`_transform_d` takes the same copies `a`, `b` and `c`, and its whole loop is the tail's statement, `out[i] = a * in[i].x + b * in[i].y + c * in[i].z + d * (lane ? in[i].w : 1);`. `transform_d` is `transform_f` with `_d` and `Vec4d`.

The matrices of three parts. The names are those of `Quatf::to_mat4` ([lib/std/math.cove:1806](lib/std/math.cove#L1806)):

```cove
inline void _affine_pair_f(const Vec4f *translations, const Vec4f *rotations, const Vec4f *factors, Mat4f *out) {
    Vec8f32 t;
    Vec8f32 q;
    Vec8f32 s;
    memcpy(&t, translations, sizeof(t));
    memcpy(&q, rotations, sizeof(q));
    memcpy(&s, factors, sizeof(s));

    // Quatf::to_mat4, operation for operation, in each half. Every multiply is a statement of its own, so none fuses.
    Vec8f32 q2 = q * (Vec8f32){ 2, 2, 2, 0, 2, 2, 2, 0 };
    Vec8f32 sq = q * q2;
    Vec8f32 yxxw = __builtin_shufflevector(sq, sq, 1, 0, 0, 3, 5, 4, 4, 7);
    Vec8f32 zzyw = __builtin_shufflevector(sq, sq, 2, 2, 1, 3, 6, 6, 5, 7);
    Vec8f32 diag = (Vec8f32){ 1, 1, 1, 0, 1, 1, 1, 0 } - yxxw - zzyw;
    Vec8f32 v0 = __builtin_shufflevector(q, q, 0, 0, 1, 3, 4, 4, 5, 7);
    Vec8f32 v1 = __builtin_shufflevector(q, q, 3, 3, 3, 3, 7, 7, 7, 7);
    v0 *= __builtin_shufflevector(q2, q2, 2, 1, 2, 3, 6, 5, 6, 7);
    v1 *= __builtin_shufflevector(q2, q2, 1, 2, 0, 3, 5, 6, 4, 7);
    Vec8f32 sum = v0 + v1;
    Vec8f32 diff = v0 - v1;
    Vec8f32 p = __builtin_shufflevector(sum, diff, 1, 2, 8, 9, 5, 6, 12, 13);
    Vec8f32 u = __builtin_shufflevector(sum, diff, 0, 10, 0, 10, 4, 14, 4, 14);
    Vec8f32 c0 = __builtin_shufflevector(diag, p, 0, 8, 10, 3, 4, 12, 14, 7);
    Vec8f32 c1 = __builtin_shufflevector(diag, p, 11, 1, 9, 3, 15, 5, 13, 7);
    Vec8f32 c2 = __builtin_shufflevector(u, diag, 0, 1, 10, 11, 4, 5, 14, 15);
    Vec8f32 c3 = __builtin_shufflevector(t, (Vec8f32){ 1 }, 0, 1, 2, 8, 4, 5, 6, 8);
    c0 *= __builtin_shufflevector(s, s, 0, 0, 0, 0, 4, 4, 4, 4);
    c1 *= __builtin_shufflevector(s, s, 1, 1, 1, 1, 5, 5, 5, 5);
    c2 *= __builtin_shufflevector(s, s, 2, 2, 2, 2, 6, 6, 6, 6);
    Vec8f32 m[4];    // columns 0 and 1 of the first matrix, its 2 and 3, then the second's
    m[0] = __builtin_shufflevector(c0, c1, 0, 1, 2, 3, 8, 9, 10, 11);
    m[1] = __builtin_shufflevector(c2, c3, 0, 1, 2, 3, 8, 9, 10, 11);
    m[2] = __builtin_shufflevector(c0, c1, 4, 5, 6, 7, 12, 13, 14, 15);
    m[3] = __builtin_shufflevector(c2, c3, 4, 5, 6, 7, 12, 13, 14, 15);
    memcpy(out, m, sizeof(m));
}

inline void affine_f(const Vec4f *translations, const Vec4f *rotations, const Vec4f *factors, Mat4f *out, size_t n) {
    size_t i = 0;

    for (; n - i >= 2; i += 2) {    // 2: the quaternions a Vec8f32 holds
        [[inline]] _affine_pair_f(translations + i, rotations + i, factors + i, out + i);
    }

    if (i < n) {    // the same step with a second quaternion of zeros, whose matrix is dropped
        Vec4f t[2] = { translations[i] };
        Vec4f q[2] = { rotations[i] };
        Vec4f s[2] = { factors[i] };
        Mat4f m[2];
        [[inline]] _affine_pair_f(t, q, s, m);
        out[i] = m[0];
    }
}
```

`affine_d` is one loop over `i`. Its body is that of `Quatd::to_mat4` ([lib/std/math.cove:3555](lib/std/math.cove#L3555)) on `Vec4d q = rotations[i]`, up to `c2`, and then:

```cove
        Vec4d s = factors[i];
        out[i] = (Mat4d){ c0 * s.x, c1 * s.y, c2 * s.z, { translations[i].xyz, 1 } };
```

### `lib/std/math/arrays.cove`

```cove
import std::math::arrays::portable;

export std::math::arrays::portable;
```

### `lib/std/math/arrays.x86_64.cove`

```cove
static inline bool asks_avx2() {
#if defined(__AVX2__) || defined(COVE_STD_NO_RUNTIME_SIMD)
    return false;
#else
    return __builtin_cpu_supports("avx2");
#endif
}

[[gnu::target("avx2")]] static void normalize_f_avx2(const Vec3f *in, Vec3f *out, size_t n, bool fast) {
    [[inline]] portable::normalize_f(in, out, n, fast);
}

void normalize_f(const Vec3f *in, Vec3f *out, size_t n, bool fast) {
    if (n >= 8 && asks_avx2()) {
        normalize_f_avx2(in, out, n, fast);
    } else {
        [[inline]] portable::normalize_f(in, out, n, fast);
    }
}
```

The other seven loops have the same pair each. `length_f` asks from 8 vectors too, `normalize_d` and `length_d` from 4, and `transform_f` and `transform_d` from 2. `affine_f` and `affine_d` ask `asks_avx2()` alone, with no count.

### `lib/std/math.cove`

It adds `import std::slice { Slice, size_t };` and `import std::math::arrays;`. The bodies in `float`:

```cove
// normalize_all, then normalize_all_fast
arrays::normalize_f(vectors.data, out[0:vectors.len].data, vectors.len, false);
arrays::normalize_f(vectors.data, out[0:vectors.len].data, vectors.len, true);
// length_all
arrays::length_f(vectors.data, out[0:vectors.len].data, vectors.len);
// Mat3f::transform_all
arrays::transform_f((const Vec4f *)self, nullptr, false, (const Vec4f *)vectors.data,
                    (Vec4f *)out[0:vectors.len].data, vectors.len);
// Mat4f::transform_points
arrays::transform_f(&(*self)[0], &(*self)[3], false, (const Vec4f *)points.data,
                    (Vec4f *)out[0:points.len].data, points.len);
// Mat4f::transform_all
arrays::transform_f(&(*self)[0], &(*self)[3], true, vectors.data, out[0:vectors.len].data, vectors.len);
// Mat4f::transform_matrices, after size_t n = 4 * matrices.len;    // 4: the columns of each
arrays::transform_f(&(*self)[0], &(*self)[3], true, (const Vec4f *)matrices.data,
                    (Vec4f *)out[0:matrices.len].data, n);
// Mat4f::affine_all, after size_t n = translations.len;
arrays::affine_f((const Vec4f *)translations.data, (const Vec4f *)rotations[0:n].data,
                 (const Vec4f *)factors[0:n].data, out[0:n].data, n);
// Quatf::rotate_all
self.to_mat3().transform_all(points, out);
```

The functions without the leaf:

```cove
static inline Mat4f affine(Vec3f translation, Quatf rotation, Vec3f factors) {
    Mat4f m = rotation.to_mat4();

    return (Mat4f){ m[0] * factors.x, m[1] * factors.y, m[2] * factors.z, { translation, 1 } };
}

static inline void translate_all(Slice<const Vec3f> points, Vec3f offset, Slice<Vec3f> out) {
    Vec3f *to = out[0:points.len].data;

    for (size_t i = 0; i < points.len; i++) {
        to[i] = points.data[i] + offset;
    }
}
```

`scale_all` is `translate_all` with `* factors`. The loops index pointers and not slices, since a slice's `[i]` is checked in every build.

A `Mat3f` stores its three columns with four lanes each, so they are read as `Vec4f`. Their fourth lanes reach only the fourth lanes of the results, which hold anything.

### `tests/std/source/math/simd_test.cove`

```cove
#ifdef __aarch64__
/** The bound std::math::simd documents for `rsqrtf`, in ulp, for `x` from 2^-125 up: this target file's. */
static constexpr double FLOAT_BOUND = 2;
#else
/** The bound std::math::simd documents for `rsqrtf`, in ulp, for `x` from 2^-125 up: x86-64's, on any processor. */
static constexpr double FLOAT_BOUND = 6;
#endif
```

The test is renamed `the_float_estimate_is_within_its_documented_bound`. It draws `random_positive(125)`, with the comment `// 125: from 2^-125, the least x with a bound, to 2^125`, and compares with `FLOAT_BOUND * ulp`.

---

## Ordered Implementation Steps

1. **Move the plan** to `plans/in-progress/` and commit it. That commit is `<base>` below.
2. **The estimate's test,** a commit of its own, since it has nothing to do with the array functions. Change `tests/std/source/math/simd_test.cove` as `## Internal Structure` shows. *Check:* `cove test --filter simd_test` in `tests/std` passes 6 tests, and again under QEMU for AArch64 (`## Verification` point 4).
3. **Tests first.** In [tests/std/source/math_test.cove](tests/std/source/math_test.cove), write cases 1 to 9 of `## Expected Behaviour`, each in `float` and in `double` but the aborts, 19 tests in all. Add `ARRAY_MAX = 27` to the constants (three steps of 8 and every count left over), and the imports of `std::slice { Slice }` and `std::libc::string { memcmp }`. Compare bits with `memcmp` on each of the three lanes, since the fourth holds anything. Create `tests/std/source/math/arrays_test.cove` with case 10, three tests, modelled on [tests/std/source/bitset/popcount_test.cove](tests/std/source/bitset/popcount_test.cove). *Check:* `cove test --filter math` fails to compile, naming `std::math::arrays`.
4. **The leaf:** `lib/std/math/arrays/portable.cove`, `lib/std/math/arrays.cove`, then `lib/std/math/arrays.x86_64.cove`. Each has a module doc comment and each function a full one, as [docs/conventions.md](docs/conventions.md) asks. The header and module comments follow the three files of `std::bitset::popcount`.
5. **Imports and export** of `lib/std/math.cove` ([line 59](lib/std/math.cove#L59)), as `## Internal Structure` says, and `Slice` at the end of the export line. At the end of the comment that starts "Every function is inline" ([line 28](lib/std/math.cove#L28)), add a line of its own: `// The whole-array functions' loops are in std::math::arrays.`
6. **The array functions,** each at the end of its type's plain `impl` block: `impl Vec3f` ([line 839](lib/std/math.cove#L839)), `impl Mat3f` ([line 1057](lib/std/math.cove#L1057)), `impl Mat4f` ([line 1145](lib/std/math.cove#L1145)), `impl Vec3d` ([line 2597](lib/std/math.cove#L2597)), `impl Mat3d` ([line 2820](lib/std/math.cove#L2820)), `impl Mat4d` ([line 2908](lib/std/math.cove#L2908)), `impl Quatf` ([line 1547](lib/std/math.cove#L1547)) and `impl Quatd` ([line 3309](lib/std/math.cove#L3309)). `affine` and `affine_all` instead go right after `scaling`, on [line 1212](lib/std/math.cove#L1212) and [line 2975](lib/std/math.cove#L2975). Doc comments say what `## Documentation Impact` lists. *Check:* `cove test --filter math` passes 130 tests; `python3 tools/style_check.py` over the four files is silent; the size commands are within budget.
7. **Benchmark inputs.** Add `const float *packed_points` after `angles` and `const double *packed_points_d` after `angles_d`, the points as three lanes each with no padding, to `Inputs` in [bench/compare/source/foreign.h](bench/compare/source/foreign.h#L86), and at the same places to the copies in [bench/compare/rust/src/lib.rs](bench/compare/rust/src/lib.rs#L107) and [bench/compare/zig/compare.zig](bench/compare/zig/compare.zig#L75). Fill them in `make_math` of [bench/compare/source/harness.cove](bench/compare/source/harness.cove#L304), 32-byte aligned. Add both to each language's list of kept inputs: `keep_math`, glm's `each`, DirectXMath's `each_float` and Rust's `each_math`.
8. **Benchmark loops,** as [Addendum: The benchmark rows](#addendum-the-benchmark-rows) lists them: std's and cglm's in [bench/compare/source/math_test.cove](bench/compare/source/math_test.cove), the others in [math_glm.cpp](bench/compare/cxx/math_glm.cpp), [math_dxm.cpp](bench/compare/cxx/math_dxm.cpp) and `lib.rs`, declared in `foreign.h`. Give `Contender` a field `size_t stride`, the lanes from one output item to the next, 0 meaning the work's, and have `math_alike` read a contender's outputs by it. Put the 16 works last in `works`, and add the constant `ARRAY_WORKS`, the index of the first. `math_double` then ends at `ARRAY_WORKS`, and a new `[[bench]] void math_arrays()` covers the rest. *Check:* `cove test --filter math_alike` in `bench/compare` passes with every contender.
9. **Measure,** per `## Verification` point 5, and put the rows of all three tables into [docs/performance/results.md](docs/performance/results.md).
10. **Documents,** per `## Documentation Impact`, then `make PROFILE=release api-docs`.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Create | `lib/std/math/arrays.cove`, `lib/std/math/arrays/portable.cove`, `lib/std/math/arrays.x86_64.cove` |
| Create | `tests/std/source/math/arrays_test.cove` |
| Modify | `lib/std/math.cove` |
| Modify | `tests/std/source/math_test.cove`, `tests/std/source/math/simd_test.cove` |
| Modify | `bench/compare/source/foreign.h`, `bench/compare/source/harness.cove`, `bench/compare/source/math_test.cove` |
| Modify | `bench/compare/cxx/math_glm.cpp`, `bench/compare/cxx/math_dxm.cpp` |
| Modify | `bench/compare/rust/src/lib.rs`, `bench/compare/zig/compare.zig` |
| Modify | `docs/std/math.md`, `docs/std/README.md`, `docs/build/compiling.md`, `docs/rationale/the-standard-library.md` |
| Modify | `docs/performance/results.md`, `contenders.md`, `how-it-measures.md` and `limits.md` in the same directory |
| Create | `docs/api/std/math/arrays.md`, `docs/api/std/math/arrays/portable.md`, written by `make api-docs` |
| Modify | `docs/api/std/math.md` and the other pages `make api-docs` rewrites |
| Modify | `.agents/ssot/std-math.md`, `.agents/ssot/simd-in-std.md`, `.agents/ssot/README.md` |

---

## Expected Behaviour

All unit-testable. Cases 1 to 9 are in `tests/std/source/math_test.cove`, each in `float` and in `double` but the aborts. Cases 1 to 4 are about `normalize_all`, `normalize_all_fast`, `transform_points` and `Mat3f`'s `transform_all`:

1. **Every length from 0 to 27,** with random vectors, for those four and `length_all`:
    - `normalize_all`'s element `i` has the bits of `in[i].normalize()`;
    - `length_all`'s element `i` has the bits of `in[i].length()`;
    - each other function's element `i` has the bits of its own result over the one-element array `in[i:i + 1]`;
    - `transform_points`' element is close to `(m * (Vec4f){ in[i], 1 }).xyz` and `transform_all`'s to `r * in[i]`, within 3e-6 in `float` and 5e-15 in `double`;
    - `out` is one element longer than the input, and that element keeps its zero.
2. **In place:** `m.transform_points(v, v)` and `Vec3f::normalize_all(v, v)` give the bits the call into another array gives.
3. **Error of `normalize_all_fast`:** 10,000 arrays of eight random vectors, every lane within 4 ulp, by the file's `normalized_f` and `normalized_d`.
4. **A zero vector:** nine vectors `(0, 2, 0)` with number 3 replaced by zeros. Element 3 is NaN in all three lanes; every other `y` is exactly 1.
5. **A short output** (once, in `float`): two vectors into an array of one aborts with `range 0:2 is not within a slice of length 1`, in release builds too. Use `test::expect_abort`.
6. **`affine` is the product of its parts:** 1,000 random sets, each element equal (tolerance 0) to `Mat4f::translation(t) * q.to_mat4() * Mat4f::scaling(s)`. Then a quaternion of zeros, the factors 4, 0 and −5 and the translation 1, 2, 3 give a diagonal of 4, 0, −5, 1 with the translation in column 3.
7. **The matrix functions at every length from 0 to 27:**
    - `affine_all`'s element `i` has the bits of `affine`, with `rotations` and `factors` longer than `translations`;
    - `transform_matrices`' element `i` has the bits of its own result over an array of one, and is close to `m * matrices[i]`, within 1e-5 in `float` and 1e-14 in `double`;
    - `transform_all` over `Vec4f` is held to the same two checks, against `m * v[i]`;
    - `out` is one longer, and its last matrix or vector keeps its zeros;
    - a test of its own: `in[2].transform_matrices(in, in)` gives the bits that the call into another array gives.
8. **Two aborts of `affine_all`** (in `float`): one quaternion for two translations, and one `Vec3f` of factors for two, with the message of case 5.
9. **`translate_all`, `scale_all` and `rotate_all` at every length from 0 to 27:**
    - the first two have the bits of `p + offset` and `p * factors`;
    - `rotate_all` has the bits of its own result over an array of one, and is close to `q.rotate(p)`, within 2e-6 in `float` and 4e-15 in `double`;
    - `out` is one longer and its last element keeps its zero;
    - `Vec3f::translate_all(v, v[0], v)` after `Vec3f::scale_all(v, f, v)` gives the bits of the same operations one by one.

In a default build on a processor with AVX2, case 1 already crosses the two copies: an array of one runs the plain copy and longer ones the AVX2 copy, and their bits must agree.

Case 10 is `tests/std/source/math/arrays_test.cove`, three tests. All three are declared on every target, so that each build runs as many tests as `tests/run.sh` expects:

| Test | Checks |
| --- | --- |
| `the_loops_match_the_portable_ones` | `arrays::normalize_f` and the other seven against `portable`'s, bit for bit, lengths 0 to 27, with and without `fast`, and with each of the three kinds of fourth column |
| `the_avx2_copy_gives_the_same_bits` | `arrays::normalize_f_avx2` and the other seven, called directly, in the same comparison; on x86-64 where the processor has AVX2 |
| `the_flags_and_the_processor_choose_the_copy` | `arrays::asks_avx2()` is `false` under `__AVX2__` or `COVE_STD_NO_RUNTIME_SIMD`, else what the test itself asks the processor; on x86-64 |

The comparison is two helpers per element type, one for the normalize and length loops and one for the other two, which take the functions as pointers. `portable`'s loops, which the test compiles for the build's flags, are what a processor without AVX2 runs. So one run on an AVX2 machine tests both copies.

Both parts of the x86-64 file were broken on purpose to see the tests fail. With FMA added to the target, the first two fail in a default build. With `__AVX2__` misspelt, the third fails in a build with `-march=x86-64-v3`.

---

## Verification

1. **Size:** for `lib/std/math.cove` and the three files of the leaf,
    - code lines: `grep -cvE '^\s*($|//|/\*\*|\*)' <file>`, 1,361 before in `math.cove`;
    - all lines: `wc -l < <file>`, 3,595 before in `math.cove`;
    - `git diff --stat <base> -- src 'lib/std/math/simd*'` is empty.
2. **The single calls did not change:** `git diff <base> -- lib/std/math.cove | grep '^-[^-]'` prints one line, the old export line.
3. **Tests on the host,** in `tests/std`: `cove test --filter math`, which runs `math_test`, `simd_test` and `arrays_test`.

    | Flags | Passes |
    | --- | --- |
    | none | 130 |
    | `--release` | 128, and skips 2, which need asserts |
    | `--release --cflag -UNDEBUG`, with each of `--cflag -march=x86-64-v2`, `--cflag -march=x86-64-v3`, `--cflag -march=x86-64-v4`, `--cflag -DCOVE_STD_NO_RUNTIME_SIMD`, and the first and last together | 130 |

    Also in a copy of `tests/std` whose `cove.project` has `["-fsanitize=undefined"]` in `cflags` and `ldflags` under `[build]`: 130.
4. **AArch64 and RISC-V under QEMU.** Copy `tests/std` outside the tree and append a `[build]` section to the copy's `cove.project`, with `["--target=aarch64-linux-gnu"]` in both `cflags` and `ldflags`. Run `cove test --filter math --timeout 60` with `QEMU_LD_PREFIX=/usr/aarch64-linux-gnu QEMU_CPU=max`, debug and `--release`. Repeat with `riscv64-linux-gnu`. `make test` runs the same configurations as points 3 and 4 ([tests/run.sh:211](tests/run.sh#L211)); these runs find a failure sooner. The trial code passed every one of them.
5. **Speed.** On an idle machine, through the script in [Addendum: The benchmark rows](#addendum-the-benchmark-rows). Compare each row's `Ratio` with [Addendum: Speed](#addendum-speed). A ratio more than 10 % below that table's is run again, and if it stays, goes to the user.
6. **Documents:** `python3 tools/docs/gen_api.py --check` with the release compiler, `python3 tools/docs/prose_check.py docs/std/math.md docs/performance/limits.md docs/build/compiling.md`, `make docs`.
7. **Everything:** `make test` through the guarded wrapper.

Arm's speed cannot be measured here, since no Arm hardware is at hand (`.agents/ssot/std-math.md`, decision 16). No document claims one.

---

## Documentation Impact

**Doc comments.** Each function has the layout of `docs/conventions.md`: description, `Parameters:`, `Cost:`. Between them they say:

- `normalize_all`: the same bits as `normalize`, and the count from which it is faster than a loop, 8 in `float` and 4 in `double`. A zero vector spoils only its own result.
- `normalize_all_fast`: one division per vector; within 4 ulp on every processor; not `normalize_fast`'s bits.
- `length_all`: the same bits as `length`, and the same counts as `normalize_all`. `out` may not overlap the vectors.
- `transform_all`: on `Mat3f` for directions and normals, on `Mat4f` for points on their way into clip space, where the comment points to `transform_points` for points of three lanes; may differ from `m * v` in the last bits, but not with the element's place.
- `transform_points`: the matrix must be affine, since the last row is never read. A projection takes `project`, which divides by `w`.
- `transform_matrices`: may differ from `m * matrices[i]` in the last bits, but not with the element's place; this matrix may be one of `out`'s elements.
- `affine`: the order is scale, rotate, translate, at less than half the cost of the product of three. The quaternion must be of length 1. A negative factor mirrors, and a zero one leaves no inverse.
- `affine_all`: `translations` gives the count, and the other arrays are at least as long or the call aborts. `out` may not overlap them.
- `translate_all`, `scale_all`: they save writing the loop and are no faster than one. To do more than one of the three, `Mat4f::affine` and `transform_points` do all in one pass.
- `rotate_all`: it goes through `to_mat3`, so its last bits differ from `rotate`'s, with the error figure of "Each element's result does not depend on its place". For fewer than six vectors in `float`, or eight in `double`, a loop over `rotate` is as fast or faster.
- Every `out`: at least as long as the input, or the call aborts in every build; but for `affine_all` and `length_all`, either the same elements as the input or none of them; elements past the input's length keep their values.
- `Cost:` starts with O(n) in `vectors.len` or `points.len` and counts one step, for `normalize_all` 13 shuffles, a square root and three divisions. It adds that the loop is a call, and that on x86-64 it runs in AVX2 where the processor has it.

**`docs/std/math.md`.**

- The introduction says the module also passes on `Slice`. Its "Every function is `inline` vector code" ([line 8](docs/std/math.md#L8)) gets the exception: the loops of the whole-array functions are calls.
- A new section `## Whole arrays`, after `## Fast forms`: the table of `## Overview` without `affine`, the calls of `## Public API`, the rules for `out`, and this guide:

| Situation | Use |
| --- | --- |
| eight or more vectors in an array, the same work on each | the whole-array function |
| four to seven, `float` | the transforms; for normalizing and lengths, a plain loop costs the same |
| fewer | the single call |
| a loop that does more to each vector | the single calls; two passes over the data can cost more than they save |
| one quaternion over many vectors | `q.rotate_all(…)` from six in `float` and eight in `double`; a loop over `q.rotate(v)` below that |
| only an offset, or only factors | `translate_all` and `scale_all`, for convenience: about as fast as your own loop |
| two or three of scale, rotate and translate | one matrix from `Mat4f::affine`, then `transform_points`: one pass, for little more than the cost of one of them with AVX2 |
| the matrices of many objects | `Mat4f::affine_all`, then `view_projection.transform_matrices(…)` |
| `Vec3d` where 4 ulp of error is as good as 3 | `normalize_all_fast`, 0.75 of `normalize_all`'s time with AVX2 and 0.6 without |

- The same section says four more things:
    - On x86-64 the functions ask the processor for AVX2. They take about half the time with it, but `Vec3d`'s `normalize_all_fast` two thirds and `Mat4d`'s `affine_all` three quarters. `translate_all` and `scale_all` do not ask. It links to the flag and the macro in [Compiling](docs/build/compiling.md#instruction-sets).
    - A build gives the same bits whether or not the processor has AVX2. Flags with FMA, such as `-march=x86-64-v3`, change the last bits of the transforms and of `transform_matrices`, as they change `m * v`'s.
    - Over more data than the processor's cache holds, reading memory takes most of the time and the gain mostly goes.
    - The message of a short `out` names a line of `std::math`; a debugger's backtrace names the call.
- `## Matrices` gets a row for `Mat4f::affine` and the sentence that it is the way to build a matrix from a translation, a quaternion and scale factors: 2.1 ns against 5.0 for the product of the three. `## Quaternions` gets a row for `rotate_all`.
- `## How it works` gets one bullet on the block that is turned sideways, and one on the two copies.

**`docs/build/compiling.md`, Instruction sets.** The functions join the list of those that ask the processor ([line 6](docs/build/compiling.md#L6)) and the paragraph on what `COVE_STD_NO_RUNTIME_SIMD` turns off ([line 52](docs/build/compiling.md#L52)), where they run in SSE2 at the default flags. The table gets a row: x86-64, any flags, AVX2 for the whole-array functions of `std::math`, `translate_all` and `scale_all` aside, when the processor has it, 1.35 to 2 times as fast as in SSE2. `std::math::arrays::portable` joins the list of portable modules a program may import.

**`docs/std/README.md`.** The bullet on SIMD ([line 125](docs/std/README.md#L125)) names the functions.

**`docs/rationale/the-standard-library.md`.** The sentence on `std::math` ([line 58](docs/rationale/the-standard-library.md#L58)) says that the whole-array functions ask the processor for AVX2, since a default build would otherwise take up to twice the time, and that they leave FMA out so that the bits stay the same.

**`docs/performance/`.** The contenders choose their instructions when compiled. At the default flags the array rows therefore compare std's AVX2 code with their SSE2 code, and every page that shows the rows says so in plain words.

- `results.md`: the rows in `default` and `x86-64-v3`, and a third table of the 16 array works alone, built with `-DCOVE_STD_NO_RUNTIME_SIMD`, where both sides run SSE2. The header says when they were measured. It also says that the third table is the one that compares like with like at the default flags.
- `contenders.md`: the new loops and their array layouts. The paragraph on what chooses at run time ([line 37](docs/performance/contenders.md#L37)) names the whole-array functions, with their AVX2 copy in the default table.
- `how-it-measures.md`: the bullet "Two flag sets" names them among the functions that ask the processor, and tells how the third table is made.
- `limits.md`: the bullet on calls combined by the compiler ([line 57](docs/performance/limits.md#L57)) ends by pointing at the whole-array rows. A new bullet says what stays behind and why: `Vec3d` `normalize_all` with `x86-64-v3` and wherever AVX2 does not run, `Mat4d` `transform_points`, `Mat3d` `transform_all`, `Mat4d` `affine_all` and `Mat4f` `transform_matrices` where AVX2 does not run, and data past the cache. It also says that the contenders' loops lose their combining when they work in place, which the rows do not show.

**`.agents/ssot/std-math.md`.** The user's requests of 2026-12-20 and answers 1 to 8 as decisions. As plan choices:

- the layout, the rules for `out` besides its length, and the tail that keeps bits equal;
- the leaf and the loops its functions share;
- the name `affine` and why not `compose`, and the contract of its three arrays;
- the plain loops of `translate_all` and `scale_all`, and `rotate_all`'s way through the matrix;
- what was left out.

As known gaps: the line the abort names, and the rows that stay behind without AVX2.

**`.agents/ssot/simd-in-std.md`.** Answer 3 as a user decision. As plan choices: one source for both copies, the counts from which the processor is asked, no `FLAGS_…` constant, and AVX2 without FMA with its cost. `std::math::arrays` joins the line in the known gaps on kernels that go untested on a processor without their instructions. In `.agents/ssot/README.md`, the lines of both areas name the functions.

No change: the language spec, the tour, `docs/from-c.md` and `README.md`, since no language feature changes and those pages name only a few example functions.

---

## Potential Challenges

- **A tidier shuffle can be much slower.** Use the shuffles as written. `Mat4f::transpose` in their place took 0.70 ns a vector against 0.40 with AVX.
- **The matrix must reach the leaf as pointers to its own columns.** A `Mat4f` built on the stack for `Mat3f::transform_all` made small arrays slower: the AVX2 copy reads whole columns that were just written in halves, and the processor waits. Four `Vec3d` took 2.26 ns each against 0.70.
- **`Quatd::rotate_all` meets the same wait** for up to seven vectors, since its matrix is new. Reading the columns in another way would need a second loop. The doc comment's limit of eight covers it.
- **The pair of `affine_f` must be loaded with one 32-byte `memcpy` per array.** Built from two separate `Vec4f`, the AVX2 copy took 1.38 ns in place of 1.13.
- **`m * four` inside the AVX2 copy stays SSE2 code.** See "One source gives both copies".
- **Cove itself decides the `#if` lines** when it writes the C. To read the C of another build, run `cove emit` with that build's `--cflag`; compiling the default C with other flags does not change the choice.
- **`cove fmt --check` refuses `arrays.x86_64.cove` as a single file,** since its name is no module name. `make test` formats std as a project.
- **`Vec3f::normalize_fast` in the tail would break the equal bits** on x86-64 and AArch64. Case 1 catches it.
- **`--filter` in the benchmark script** must match `math_alike` as well as `math_arrays`, so it is `math_a`.

---

## Critical Files

- [lib/std/bitset/popcount.x86_64.cove](lib/std/bitset/popcount.x86_64.cove), [popcount.cove](lib/std/bitset/popcount.cove) and [popcount/portable.cove](lib/std/bitset/popcount/portable.cove): the precedent for the leaf's three files; [popcount_test.cove](tests/std/source/bitset/popcount_test.cove) for its test.
- [lib/std/string/search.x86_64.cove:606](lib/std/string/search.x86_64.cove#L606): `has_sse42`, the precedent for a yes-or-no choice, and its use from a fixed length on line 716.
- [lib/std/math.cove](lib/std/math.cove): `impl FloatVector for Vec3f` with `dot`, `length` and `normalize`, whose arithmetic the tail repeats; `impl Mat3f` with `load_packed` and `store_packed`, the precedent for the functions' shape.
- [lib/std/fmt.cove:2032](lib/std/fmt.cove#L2032): the precedent for a portable block loop with a tail (`has_nonzero_digit`).
- [.agents/ssot/simd-in-std.md](.agents/ssot/simd-in-std.md): the rules for SIMD in std.
- [docs/spec/7-17-matrix-types.md](docs/spec/7-17-matrix-types.md): the matrix product, and why its last bits may differ.
- [docs/spec/7-14-arrays-as-slices.md](docs/spec/7-14-arrays-as-slices.md): arrays and slices as arguments, and `x[a:b]`.
- [docs/conventions.md](docs/conventions.md) and [bench/CLAUDE.md](bench/CLAUDE.md).

---

## Non-Goals

- **An FMA copy.** It would save up to a quarter of the transforms' time and cost the equal bits. A build that wants it has `-march=x86-64-v3`.
- **An AVX-512 copy.** It was not measured. A third copy would help only the processors that have it.
- **Run-time choice for the single calls.** `v.normalize()` is a few inline instructions, and asking the processor would cost more than it saves.
- **Packed 12-byte vectors and separate x, y, z arrays.** A caller converts, or writes the loop over `Vec8f32`.
- **Projections over an array.** Perspective needs a division by `w` per point, and the work usually runs on the GPU.
- **A faster `double` transform without AVX2.** It would need a second loop to win 5 to 7 % on processors without AVX2.
- **Non-temporal stores,** which write past the cache. DirectXMath uses them, and over 128 MB it takes 0.5 to 0.7 of the time. They slow down the common case, where the next step reads the result.
- **A wide form of `translate_all` and `scale_all`.** They are for convenience, and the processor is not asked for them.
- **Threads.** The caller splits the slice.
- **A better abort message.** Naming the caller's line needs a compiler change.

---

## Addendum: Speed

AMD Ryzen 9 7900 under WSL2, clang 20 at `-O2`, 2026-12-20, ns per item over 1,024 items. "Contender" is the fastest of cglm, glm, glam and DirectXMath, each over its own usual array type, writing to a separate array. The ratio is contender to whole-array form; above 1, std is faster. Every figure is the median of runs in which the loops took turns.

The rows "no AVX2" are default builds with `COVE_STD_NO_RUNTIME_SIMD`, where both sides run SSE2. In the rows "default" std runs AVX2 and the contenders SSE2.

| Function | Build | Plain loop today | Whole array | Contender | Ratio | Ratio, in place |
| --- | --- | --- | --- | --- | --- | --- |
| `Vec3f` `normalize_all` | default | 1.71 | 0.39 | 0.82 (glam) | 2.1 | 4.4 |
| | no AVX2 | 1.71 | 0.79 | 0.82 | 1.04 | 2.2 |
| | `x86-64-v3` | 1.72 | 0.39 | 0.57 (glam) | 1.45 | 4.4 |
| `Vec3f` `normalize_all_fast` | default | 1.04 | 0.32 | 0.82 (glam) | 2.6 | 5.5 |
| | no AVX2 | 1.04 | 0.61 | 0.82 | 1.35 | 2.9 |
| | `x86-64-v3` | 0.95 | 0.32 | 0.57 (glam) | 1.8 | 5.4 |
| `Mat4f` `transform_points` | default | 0.75 | 0.30 | 0.59 (glam) | 2.0 | 2.0 |
| | no AVX2 | 0.75 | 0.58 | 0.59 | 1.01 | 1.02 |
| | `x86-64-v3` | 0.58 | 0.22 | 0.41 (glm) | 1.9 | 2.0 |
| `Mat3f` `transform_all` | default | 0.49 | 0.26 | 0.49 (glam) | 1.9 | 2.1 |
| | no AVX2 | 0.49 | 0.49 | 0.49 | 1.01 | 1.09 |
| | `x86-64-v3` | 0.43 | 0.19 | 0.36 (glam) | 1.9 | 2.0 |
| `Vec3d` `normalize_all` | default | 3.84 | 1.26 | 1.44 (glam) | 1.15 | 2.3 |
| | no AVX2 | 3.84 | 2.44 | 1.44 | **0.59** | 1.16 |
| | `x86-64-v3` | 2.82 | 1.25 | 1.08 (glm) | **0.86** | 2.3 |
| `Vec3d` `normalize_all_fast` | default | 2.66 | 0.94 | 1.44 (glam) | 1.54 | 3.0 |
| | no AVX2 | 2.66 | 1.45 | 1.44 | 1.00 | 2.0 |
| | `x86-64-v3` | 1.85 | 0.94 | 1.07 (glm) | 1.14 | 3.0 |
| `Mat4d` `transform_points` | default | 1.09 | 0.45 | 0.90 (glm) | 2.0 | 2.2 |
| | no AVX2 | 1.09 | 0.94 | 0.90 | **0.95** | 0.99 |
| | `x86-64-v3` | 0.79 | 0.45 | 0.68 (glm) | 1.5 | 2.0 |
| `Mat3d` `transform_all` | default | 0.91 | 0.42 | 0.73 (glm) | 1.7 | 1.9 |
| | no AVX2 | 0.91 | 0.79 | 0.73 | **0.93** | 1.00 |
| | `x86-64-v3` | 0.67 | 0.41 | 0.60 (glm) | 1.5 | 1.8 |
| `Vec3f` `length_all` | default | 1.05 | 0.16 | 0.41 (glam) | 2.6 | – |
| | no AVX2 | 1.05 | 0.31 | 0.41 | 1.3 | – |
| | `x86-64-v3` | 1.05 | 0.16 | 0.16 (glam) | 1.03 | – |
| `Vec3d` `length_all` | default | 1.89 | 0.48 | 0.95 (glm) | 2.0 | – |
| | no AVX2 | 1.89 | 0.95 | 0.95 | 1.00 | – |
| | `x86-64-v3` | 1.89 | 0.48 | 0.48 (glm) | 1.00 | – |
| `Mat4f` `transform_all` | default | 0.69 | 0.32 | 0.69 (glam) | 2.1 | 2.2 |
| | no AVX2 | 0.69 | 0.68 | 0.69 | 1.01 | 1.03 |
| | `x86-64-v3` | 0.46 | 0.25 | 0.48 (cglm) | 1.9 | 2.0 |
| `Mat4d` `transform_all` | default | 1.04 | 0.53 | 1.39 (glam) | 2.6 | 2.1 |
| | no AVX2 | 1.04 | 1.06 | 1.39 | 1.3 | 0.98 |
| | `x86-64-v3` | 0.48 | 0.48 | 0.79 (glam) | 1.7 | 1.05 |
| `Mat4f` `transform_matrices` | default | 2.76 | 1.38 | 2.67 (DirectXMath) | 1.9 | 1.8 |
| | no AVX2 | 2.76 | 2.75 | 2.67 | **0.97** | 0.92 |
| | `x86-64-v3` | 0.97 | 0.95 | 1.40 (cglm) | 1.46 | – |
| `Mat4d` `transform_matrices` | default | 4.48 | 2.05 | 5.99 (glam) | 2.9 | 2.0 |
| | no AVX2 | 4.48 | 4.13 | 5.99 | 1.45 | 0.98 |
| | `x86-64-v3` | 1.84 | 1.86 | 4.26 (glm) | 2.3 | – |
| `Mat4f` `affine_all` | default | 2.07 | 1.13 | 3.38 (glam) | 3.0 | – |
| | no AVX2 | 2.07 | 2.01 | 3.38 | 1.7 | – |
| | `x86-64-v3` | 1.77 | 1.14 | 2.60 (glam) | 2.3 | – |
| `Mat4d` `affine_all` | default | 2.71 | 1.99 | 2.18 (glm) | 1.10 | – |
| | no AVX2 | 2.71 | 2.68 | 2.18 | **0.81** | – |
| | `x86-64-v3` | 2.02 | 2.04 | 2.34 (glm) | 1.15 | – |

"Plain loop" is today's function in a loop: `normalize`, `normalize_fast`, `length`, `(m * (Vec4f){ p, 1 }).xyz`, `m * v` and `m * matrices[i]`. For `affine_all` it is a loop over the new `affine`. The product of three that a caller writes today takes 4.96 ns in `float` and 8.40 in `double`, and 5.05 and 4.58 with `x86-64-v3`.

glam's `Affine3A`, a type that leaves the last row out, is built in 2.81 ns in a default build. cglm takes 6.6 and DirectXMath 4.8.

The functions for convenience, in ns per vector. They have no contender column, since `rotate_all` is `transform_all` after one `to_mat3`:

| Function | Build | The caller's loop | Whole array |
| --- | --- | --- | --- |
| `Quatf` `rotate_all` | default | 0.90 | 0.26 |
| | no AVX2 | 0.90 | 0.49 |
| | `x86-64-v3` | 0.69 | 0.19 |
| `Quatd` `rotate_all` | default | 1.65 | 0.43 |
| | no AVX2 | 1.65 | 0.79 |
| | `x86-64-v3` | 1.00 | 0.52 |
| `Vec3f` `translate_all`, `scale_all` | all three | 0.21 | 0.21 |
| `Vec3d` `translate_all`, `scale_all` | all three | 0.42 | 0.42 |

**By count, in a default build.** Each pair is the time without the check, with the loop inline in the caller, and with the check as this plan has it:

| Vectors | `normalize_all` `float` | `transform_points` `float` | `transform_all` `float` | `normalize_all` `double` | `transform_points` `double` | `transform_all` `double` |
| --- | --- | --- | --- | --- | --- | --- |
| 1 | 1.79, 2.19 | 1.86, 2.07 | 1.79, 2.19 | 3.82, 3.85 | 2.20, 2.45 | 2.00, 2.59 |
| 2 | 1.69, 1.73 | 1.08, 1.14 | 1.00, 1.19 | 3.83, 3.86 | 1.50, 1.10 | 1.30, 1.20 |
| 3 | 1.71, 1.73 | 0.97, 0.83 | 0.80, 0.86 | 3.85, 3.86 | 1.27, 0.87 | 1.13, 0.87 |
| 4 | 1.71, 1.72 | 0.78, 0.67 | 0.72, 0.67 | 2.44, 1.28 | 1.15, 0.80 | 1.05, 0.70 |
| 8 | 0.79, 0.41 | 0.65, 0.47 | 0.59, 0.44 | 2.45, 1.26 | 1.00, 0.60 | 0.90, 0.55 |
| 16 | 0.79, 0.40 | 0.61, 0.38 | 0.51, 0.34 | 2.51, 1.25 | 0.95, 0.50 | 0.84, 0.48 |
| 64 | 0.79, 0.39 | 0.57, 0.30 | 0.50, 0.28 | 2.44, 1.25 | 0.94, 0.49 | 0.79, 0.42 |
| 1,024 | 0.79, 0.39 | 0.58, 0.30 | 0.48, 0.26 | 2.44, 1.26 | 0.94, 0.45 | 0.79, 0.42 |

The matrix functions, and the rotation against a loop over `q.rotate`. Each pair is the caller's loop and the function of this plan:

| Items | `affine_all` `float` | `affine_all` `double` | `transform_matrices` `float` | `transform_matrices` `double` | `rotate_all` `float` | `rotate_all` `double` |
| --- | --- | --- | --- | --- | --- | --- |
| 1 | 2.89, 2.89 | 3.45, 2.63 | 3.49, 3.25 | 6.08, 3.92 | 1.68, 3.39 | 2.26, 4.41 |
| 2 | 2.29, 1.65 | 3.03, 2.23 | 2.73, 2.25 | 5.63, 2.78 | 1.11, 1.81 | 1.80, 4.44 |
| 3 | 2.17, 1.45 | 2.88, 2.16 | 2.81, 2.18 | 5.12, 2.40 | 1.02, 1.28 | 1.76, 2.98 |
| 4 | 2.12, 1.16 | 2.85, 2.11 | 2.76, 1.79 | 4.99, 2.32 | 0.97, 1.01 | 1.71, 2.38 |
| 6 | – | – | – | – | 0.95, 0.74 | 1.70, 1.68 |
| 8 | 2.08, 1.14 | 2.73, 2.06 | 2.76, 1.52 | 4.72, 2.15 | 0.91, 0.48 | 1.65, 0.83 |
| 1,024 | 2.07, 1.13 | 2.71, 1.99 | 2.76, 1.38 | 4.48, 2.05 | 0.90, 0.26 | 1.65, 0.43 |

The lengths and the four-lane vectors, in the same pairs:

| Vectors | `length_all` `float` | `length_all` `double` | `Mat4f` `transform_all` | `Mat4d` `transform_all` |
| --- | --- | --- | --- | --- |
| 1 | 1.82, 2.23 | 2.02, 2.02 | 2.10, 2.31 | 2.23, 2.64 |
| 2 | 1.01, 1.11 | 1.82, 1.82 | 1.16, 1.37 | 1.68, 1.32 |
| 3 | 1.02, 1.05 | 1.89, 1.89 | 0.98, 0.98 | 1.42, 1.02 |
| 4 | 1.01, 1.02 | 1.89, 0.56 | 0.89, 0.89 | 1.32, 0.92 |
| 8 | 1.01, 0.28 | 2.28, 0.57 | 0.76, 0.61 | 1.18, 0.66 |
| 16 | 1.01, 0.17 | 2.28, 0.57 | 0.70, 0.46 | 1.12, 0.57 |
| 1,024 | 1.05, 0.16 | 1.89, 0.48 | 0.69, 0.32 | 1.04, 0.53 |

- With `-march=x86-64-v3`, `rotate_all` in `float` draws level with the loop at five vectors, and in `double` at about eight.
- One to three vectors: a call takes up to 0.6 ns longer than with the loop inline. That is the price of the call, since a build without the check pays the same. An array this short gains nothing over single calls in any form.
- Four to seven: in `float`, normalizing and lengths cost what the plain loop costs, 1.7 and 1.0 ns, and `Mat4f`'s `transform_all` gains up to 0.1 ns. `rotate_all` gains only from six. The others already gain.
- `normalize_all_fast` follows `normalize_all`: in `float` 1.76, 0.35 and 0.32 ns at 4, 8 and 1,024, against 1.74, 0.63 and 0.61 without the check; in `double` 0.90, 0.93 and 0.94 against 1.40, 1.45 and 1.45. Below 8 in `float` it takes up to 4 ns a call more than a loop over `normalize_fast`.
- 16,384: as at 1,024.
- 500,000, past the second-level cache: `float` keeps most of its gain. The first four functions of the table take 0.54, 0.32, 0.32 and 0.27 ns, `length_all` 0.19 and `Mat4f`'s `transform_all` 0.40. `double` gains less, about 1.2 to 1.7 times.
- 8,000,000, past the third-level cache: memory decides, and every form takes about the same time, with and without AVX2. `Vec3f` is 16 bytes where the contenders' packed vectors are 12, so without AVX2 the ratio was about 0.8 to 0.9, and 0.5 to 0.8 against DirectXMath's stores that skip the cache.

**With `-march=x86-64-v3`** there is no check and no second copy. From 8 vectors up the loops take at most 0.08 ns a vector longer than inline in the caller, and at 1,024 nearly the same time: 0.19 against 0.18 ns for `Mat3f`'s `transform_all`, the widest gap.

**Where a contender stays ahead.**

- `Vec3d` `normalize_all`: the contenders divide once and multiply three times, with more rounding. std keeps three divisions by the user's decision (`.agents/ssot/std-math.md`, decision 31). `normalize_all_fast` does what they do and is level or ahead.
- `Mat4d` `affine_all` without AVX2: glm's scalar code takes 2.18 ns and std's 2.68. Four quaternions turned sideways would not help there either, at 2.85.
- `Mat4f` `transform_matrices` without AVX2: 3 % behind DirectXMath. Both run the same SSE2 instructions, four products and three sums a column.
- `Mat4d` `transform_points` and `Mat3d` `transform_all` without AVX2: an SSE2 register holds two doubles, so there is little to combine, and glm's packed vectors are 24 bytes to read where `Vec3d` is 32.
- In place the contenders lose their advantage. Clang combines their calls only when a check finds that input and output do not overlap.

**Other compilers.** This was measured for the normalize functions, `transform_points` and `Mat3f`'s `transform_all`. At `-O3`, and with clang 22 at `-O2`, the check gains the same 1.5 to 2 times from 16 vectors up. At 8 the `float` transforms gain 1.2 to 1.4 times with every compiler.

**What a program pays.** A program that uses `std::math` and none of these functions has the same size as before in a release build, 6,931 bytes in the trial, because the link drops what is unused. Such a build without link-time optimization keeps the whole module and grows by 17.5 KB. One that calls `normalize_all` is 367 bytes larger than without the AVX2 copy.

| Code bytes in a default build | Function with its plain copy | AVX2 copy |
| --- | --- | --- |
| `normalize_f` | 591 | 321 |
| `normalize_d` | 593 | 355 |
| `length_f` | 402 | 178 |
| `length_d` | 388 | 180 |
| `transform_f` | 728 | 490 |
| `transform_d` | 583 | 267 |
| `affine_f` | 746 | 495 |
| `affine_d` | 397 | 245 |

**Error found.** Over 10^8 random `float` vectors and 2.5 · 10^7 `double` ones, the largest errors were 2.62 and 2.49 ulp for `normalize_all`, and 3.10 and 3.05 for `normalize_all_fast`.

---

## Addendum: What was left out

Same conditions, over 1,024 items, ns each. "AVX2" is what a default build would run if the form asked the processor, as the functions of this plan do; `x86-64-v3` is in the last column.

| Work | Plain loop, default build | Best array form, no AVX2 | Best array form, AVX2 | Best contender, default build | Plain loop, best form, contender in `x86-64-v3` |
| --- | --- | --- | --- | --- | --- |
| `dot` of pairs, `float` | 0.38 | 0.38 | 0.24 | 0.61 | 0.37, 0.25, 0.19 |
| `dot` of pairs, `double` | 0.48 | 0.47 | 0.46 | 0.62 | 0.46, 0.46, 0.39 |
| `cross` of pairs, `float` | 0.42 | 0.42 | 0.31 | 0.43 | 0.35, 0.31, 0.34 |
| `cross` of pairs, `double` | 0.66 | 0.63 | 0.64 | 0.69 | 0.63, 0.63, 0.66 |

Why each is out:

- **`dot`** gains 1.5 times in `float` and nothing in `double`. A `dot` loop is rare on its own: it nearly always goes on to use each value.
- **`cross`** gains a quarter in `float` and nothing in `double`. A real loop also does more with each result.
- **A quaternion of its own for each vector,** `q[i].rotate(v[i])`, takes 1.08 ns in a plain loop, and 0.84 with `x86-64-v3`. No array form was tried. It is rarer than one quaternion over many vectors.

A wide form of `translate_all` and `scale_all` is out too. Their plain loop takes 0.21 ns in `float`, the best form 0.20 without AVX2 and 0.12 with it. Decision 7 put them in for convenience.

---

## Addendum: The benchmark rows

Eight rows, each with a `double` twin, make 16 works of 1,024 items. The matrix of `transform_points` and of `transform_all` over `Vec3` is matrix 0 of `affine` or its upper left 3×3:

| Row, and its `double` twin | std | cglm | glm, glm SIMD | DirectXMath | glam `Vec3` | glam `Vec3A` |
| --- | --- | --- | --- | --- | --- | --- |
| `Vec3 normalize_all 1,024`, `Vec3d …` | `normalize_all` | `glm_vec3_normalize_to` | `normalize` | today's `cxx_math_dxm_vec3_normalize` | `normalize` | `normalize` |
| `Vec3 normalize_all_fast 1,024`, `Vec3d …` | `normalize_all_fast` | same loops as the row above | | | | |
| `Vec3 length_all 1,024`, `Vec3d …` | `length_all` | `glm_vec3_norm` | `length` | `XMVector3Length` | `length` | `length` |
| `Mat4 transform_points 1,024`, `Mat4d …` | `transform_points` | `glm_mat4_mulv3(m, p, 1, out)` | `vec3(m * vec4(p, 1))` | `XMVector3TransformStream` | `transform_point3` | `transform_point3a` |
| `Mat3 transform_all 1,024`, `Mat3d …` | `transform_all` | `glm_mat3_mulv` | `m * v` | `XMVector3TransformNormalStream` | `Mat3 * Vec3` | `Mat3A * Vec3A` |
| `Mat4 transform_all 1,024`, `Mat4d …` | `transform_all` | the loops of today's row `Mat4 transform 1,024 points`, `cglm_mat4_transform` and its kind | | | glam, one loop | – |
| `Mat4 transform_matrices 1,024`, `Mat4d …` | `transform_matrices` | `glm_mat4_mul` | `m * k` | `XMMatrixMultiply` | `Mat4 * Mat4` | – |
| `Mat4 affine_all 1,024`, `Mat4d …` | `affine_all` | `glm_quat_mat4`, `glm_scale`, then column 3 | `mat4_cast`, `scale`, then column 3 | `XMMatrixAffineTransformation` | `Mat4::from_scale_rotation_translation` | – |

- `Mat4 transform_all` reads `points` as `Vec4f` and the matrix that today's `std_mat4_transform` reads. Its contenders need no new loop, since that row times the same work with a plain loop of `m * v` for std.
- `length_all` has stride 1 and compares one number per item.
- `transform_matrices` multiplies matrix 0 of `matrices` with every matrix of `affine`, into `math_out`.
- `affine_all` reads `quats`, and `points` both as translations and as factors, so it needs no new input. The contenders read the same values from `packed_points`.
- There is no row for `translate_all`, `scale_all` and `rotate_all`. The first two are one operation a vector in every library, and the third is `transform_all`.
- The `double` rows have glm, glm SIMD and glam `DVec3` only.
- In the rows over 3-vectors, each contender reads an array of its own 3-vector type, and writes one except for lengths. It copies the matrix to a local first. These read `packed_points` and have output stride 3: cglm's `vec3`, glm's `vec<3, T>`, glam's `Vec3` and `DVec3`, and DirectXMath's `XMFLOAT3`.
- glm SIMD's `vec3` has four lanes and reads `points`, with the work's stride of 4. In `math_glm.cpp` one template serves both: it picks the input by `sizeof(Vec3<S>) == 3 * sizeof(typename S::T)`.
- glam's `Vec3A` also reads `points` with stride 4. `XMVector3TransformStream` writes four lanes, so its output stride is 4 too.
- In `lib.rs` a second macro, beside `math_loops!`, defines the four loops for one vector type (normalize, length and the two transforms), and is used for `Vec3`, `Vec3A` and `DVec3`.
- The contenders' names in the tables are `glam Vec3 (Rust)` and `glam Vec3A (Rust)`. `run.py` finds the Rust rows by the ending `(Rust)`.
- Six contenders fill `Work`'s array, whose loops already stop at 6 without a null name.
- Tolerances are `FLOAT_TOLERANCE` and `DOUBLE_TOLERANCE`.

`run.py` has no filter, so this script outside the tree adds one. It also adds the third table, the default flags with `COVE_STD_NO_RUNTIME_SIMD`, under the name `default-no-runtime-simd`. It prints the three tables' rows on standard output. Give it the tree's absolute path. Run it with the environment of the Makefile's `BENCH_ENV`, after `make PROFILE=release` and the clang 22 build that the `bench-compare` target makes.

```text
import importlib.util, sys
ROOT = sys.argv[1]
spec = importlib.util.spec_from_file_location("run", ROOT + "/bench/compare/run.py")
run = importlib.util.module_from_spec(spec); sys.modules["run"] = run; spec.loader.exec_module(run)
original = run.run_cove
run.run_cove = lambda cove, args, project=run.HERE, env=None: original(cove, [args[0], "--filter", "math_a", *args[1:]], project, env)
sets = run.flag_sets
no_choice = run.FlagSet("default-no-runtime-simd", ["-DCOVE_STD_NO_RUNTIME_SIMD"], "", "baseline")
run.flag_sets = lambda: (sets()[0] + [no_choice], sets()[1])
sys.argv = ["run.py", ROOT + "/build/release/cove", "/usr/lib/llvm-20/bin/clang++", ROOT + "/build/compare-clang22/release/cove"]
run.main()
```

---

## Implementation Notes

### Budget

The library takes 434 code lines and 1,306 lines in all, against 438 and 1,315. `lib/std/math.cove` grows by 102 code lines and 467 in all, and the leaf's files have 2 and 24, 234 and 476, and 96 and 339. `src/` and `std::math::simd` are unchanged.

### Fixes of the first audit round

- **The bound of `normalize_all_fast` has a range.** The plan's footnote on the error derives 4 ulp from roundings relative to each result, which fails where a lane's square underflows or overflows. The rule is the one of `normalize`: an error given as "within" names the squared lengths it holds for, 1e-30 to 3.4e38 in `float` and 1e-290 to 1.7e308 in `double`. The doc comments in `lib/std/math.cove` and the leaf say it, and the guide page links to it. The test now scales a third of its arrays toward each end of the range. No other function of the plan states a bound in ulp.
- **No 32-byte vector is a parameter.** The plan's `_transform_d` took the fourth column by value, against its own rule. `_transform_f` and `_transform_d` now take a pointer, as they do for the other three columns, and copy the column before the loop, since it may lie in `out`. The only callers are `transform_f` and `transform_d`. The loops compile to the same multiplies and additions, so an absent column still costs none.

### Fix of the final audit round

The `Cost:` of `_affine_pair_f` and `affine_f` named 24 shuffles where the source has 19. A count in this file is the number of shuffles in the source, as for the other loops. Only the comments and the generated page changed.

### Corrections after the audit

- **`rotate_all` pays off earlier than the plan says.** The plan has a loop over `rotate` as fast or faster below six vectors in `float` and eight in `double`. Timed with a separate `out` (2026-12-20), it is faster only in a default build, below three and five. Without the run-time choice and with `x86-64-v3`, `rotate_all` is as fast or faster from one vector on.
- **`rotate_all`'s error bound has a range.** A product that underflows loses up to 2^-150 in `float` and 2^-1075 in `double`, which the bound has room for from a length of 1e-37 and 1e-306.
- **The guide page** recommends `normalize_all_fast` for `Vec3f` too, and says that a NaN's sign and payload may differ.
- **`an_empty_input_may_be_null`** covers `double` too.

### Two tests more

`tests/std/source/math_test.cove` has two tests that `## Expected Behaviour` does not list, so `cove test --filter math` passes 132, not 130:

- `an_empty_input_may_be_null` calls every function with empty slices.
- `every_array_that_is_too_short_aborts` runs each of the 13 calls with a short array in a child process, in `float` and in `double`. Cases 5 and 8 cover two functions.

The in-place test covers every function that allows it, where case 2 names two.

### A program that calls none of the functions

The plan says such a program keeps its size. That holds when it has the question to the processor already, as the trial's program had. `__builtin_cpu_supports` refers to the compiler's runtime library, whose detection code has a constructor, so the link keeps it although the functions are dropped. Text bytes in a release build:

| Program | Before | After |
| --- | --- | --- |
| imports `std::math` and `std::io` | 6,875 | 6,875 |
| imports `std::math` and only `std::libc::io` | 1,354 | 6,626 |
| the same with `COVE_STD_NO_RUNTIME_SIMD` | 1,354 | 1,354 |
| the same without link-time optimization | 59,008 | 82,304 |

The last row grows by 23.3 KB where the plan says 17.5, again by the detection code. Every module of std that asks the processor costs this. Only detection code of std's own would avoid it. The guide page and `.agents/ssot/simd-in-std.md` state it.

### The benchmark's loops

The plan's [rows](#addendum-the-benchmark-rows) were first written in the style of the single-call works, whose loops read pointers and matrices from memory for every item. There clang and rustc could not combine the calls, and the contenders took up to twice the trial's time: glam 1.75 ns to normalize, not 0.82. So each contender's loop now copies its matrix to a local and goes through plain arrays, as the trial's did. For the same reason `Mat4 transform_all` has loops of its own, where the plan reuses those of `Mat4 transform 1,024 points`.

### Measured ratios

These ratios are more than 10 % below [Addendum: Speed](#addendum-speed), in both of two runs:

| Row | Build | Plan: std, contender, ratio | Measured |
| --- | --- | --- | --- |
| `Mat3 transform_all` | `x86-64-v3` | 0.19, 0.36, 1.9 | 0.20, 0.33, 1.63 |
| `Mat4d transform_points` | default | 0.45, 0.90, 2.0 | 0.54, 0.92, 1.71 |
| `Mat3d transform_all` | default | 0.42, 0.73, 1.7 | 0.50, 0.75, 1.51 |
| `Mat3d transform_all` | `x86-64-v3` | 0.41, 0.60, 1.5 | 0.44, 0.56, 1.26 |
| `Mat4d transform_all` | `x86-64-v3` | 0.48, 0.79, 1.7 | 0.55, 0.58, 1.07 |
| `Mat4d transform_matrices` | `x86-64-v3` | 1.86, 4.26, 2.3 | 2.14, 2.17, 1.01 |

- In the last three rows the fastest contender is glm in its SIMD configuration, which the trial did not time.
- std's own time in `double` is higher in the benchmark than in the trial. The trial's program gives 0.48 and 0.44 ns for the second and third rows on the same day. It has its arrays in 2 MiB pages and at chosen offsets from each other, and the benchmark has static arrays in 4 KiB pages. Which of the two matters was not measured.
- Every other ratio is within 10 %. `normalize_all` in `float` takes 0.48 ns and not 0.39, but so does the trial's program now, and the contenders are slower by the same share.

The existing functions are as fast as before: the 41 loops of std in the single-call works compile to the same instructions with the old and the new `lib/`, by default and with `x86-64-v3`.

---

## Notes

[^why-now]: Clang can compute several calls of a scalar library's function at once when they stand in a loop. std's functions are vector code within one call, which clang does not widen further. `docs/performance/limits.md` records the rows this costs, such as `Vec3d` normalize with `x86-64-v3`, where glm takes 0.384 of std's time.

[^budget]: Separate loops for all functions would take about 70 code lines more, 500 in all. What is shared: the transforms of vectors and of matrices are one loop, the normalize and length loops have their first half in common, and one loop divides or multiplies x, y and z. The run-time choice of AVX2 costs the x86-64 file, 96 lines. All lines grow three times as much as code, because the conventions ask for a full doc comment on every function in `lib/`.

[^shape]: Two other shapes were considered. Methods on the slice, `normals.normalize(out)`, would need `impl Slice<Vec3f>` blocks, and the call no longer shows the type. Free functions, `math::normalize_all(normals, out)`, would need a suffix for `double`, as Cove has no overloading. In other libraries: Unity has `Transform.TransformPoints(positions, transformedPositions)` with the input first and in-place use allowed, MonoGame `Vector3.Transform(source, ref matrix, destination)`, and DirectXMath its `Stream` functions with a stride and a count. glm, glam and cglm have none.

[^layout]: A packed vertex buffer is 12 bytes a vector. Reading it costs one more load form per step, and over 1,024 vectors it would win nothing: a loop over packed vectors took 0.83 and 0.53 ns to normalize, against 0.79 and 0.39 here. Only past the cache do fewer bytes win. Cove also cannot pass an array type such as `float[3]` as a type argument, so a packed form would need a vector type of its own first. Separate arrays of x, y and z are the fastest layout, but a program that has them already writes its loop over `Vec8f32`, with no shuffles to hide.

[^portable]: Two other forms were tried. A scalar loop that clang is meant to combine took 1.05 to 1.35 ns in SSE2 and 0.66 with AVX, and 1.36 at 16 vectors, so it misses the goal and depends on the compiler. The processor's reciprocal square root estimate took 0.54 and 0.31, no real gain over `1 / sqrt`'s 0.60 and 0.31, and its results differ between processors.

[^double-transform]: A form that turns four `Vec3d` sideways reached 0.82 ns in SSE2, ahead of glm's 0.88, but took 0.52 to 0.56 with AVX against 0.42. Having both would cost about 20 lines for each function. In `float`, four vectors a step instead of two was no faster over 1,024 and slower at 4 to 8.

[^fast-error]: With u half an ulp at 1: the three squares and two additions err by at most 3u, the square root halves that and adds 1u, the reciprocal adds 1u and the last multiply half an ulp. Together that is at most 4 ulp of a lane. `normalize_fast` instead starts from the processor's estimate, so its bound is 9 ulp on x86-64 in `float`, and in `double` it needs a squared length within `float`'s range. The array form has no such limit.

[^line]: std::slice's own methods report the caller's line through a mechanism in the compiler that serves that module only (`placed_twin`, [src/backend/c_printer.cpp:92](src/backend/c_printer.cpp#L92)). A default argument cannot be `__FILE__` or `__LINE__` either. The same holds today for every std function that checks a slice it was given.

[^affine-forms]: In `float`, eight quaternions a step, turned sideways, took 1.98 ns in SSE2 and 0.92 to 0.99 with AVX2, against 2.01 and 1.13 for the pair. That gains at most 0.2 ns, needs a tail of its own for up to seven, and is about twice the code. In `double`, four a step took 2.85 and 1.49 against 2.68 and 1.99, for about 40 more lines. The portable copy could be `affine` in a plain loop, but both copies come from one source here, and a second loop would be more code.

[^affine-error]: Counting the quaternion's lanes as exact, an element of `to_mat4` errs by at most 4 · 2^-24 on the diagonal and 2 · 2^-24 off it, and the multiply adds 2^-24. So each element of column k is within 3e-7 times factor k in `float`, and 5.6e-16 in `double`. The largest found in 3 · 10^7 random `float` matrices was 1.6e-7. Column 3 is exact.

[^rotate-error]: The matrix's error over a row, √(4² + 2² + 2²) ≈ 4.9, and three for the products and sums make at most 8 · 2^-24 times the vector's length, 4.8e-7, and 8.9e-16 in `double`. The quaternion's lanes count as exact. The largest found over 2.4 · 10^7 random `float` vectors was 2.2e-7. By the same measure `q.rotate` reached 3.9e-7, so `rotate_all` is not the less exact one.
