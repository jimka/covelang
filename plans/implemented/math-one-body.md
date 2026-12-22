---
depends-on: [family-impls]
---

# One Body for float and double in std::math — Implementation Plan

## Overview

[lib/std/math.cove](../lib/std/math.cove) holds a `float` half and a `double` half that repeat each other function by function: the `double` half starts at the constant `ROUNDER_D` ([lib/std/math.cove:2114](../lib/std/math.cove#L2114)). [lib/std/math/simd/portable.cove](../lib/std/math/simd/portable.cove) holds two 4×4 inverses that are text twins (lines 33 and 147). This plan writes each function once for both element types, with the features of plans 0 to 3 of the lane-type generics redo ([research/lane-type-generics.md](../research/lane-type-generics.md)):

- the traits `Vector<T>` and `Matrix<T>` (plan 1) take the bound `ops::Float` (plan 2), and each shape gets one family impl, `impl<T: ops::Float> Vector<T> for T<3>`, `impl<T: ops::Float> T<4,4>` (plan 3);
- a form measured for one element type stays, in an impl on that type that hides the one family function it replaces (plan 3's per-function hiding);
- the quaternions become `struct Quat<T: ops::Float> { T<4> v; }` with `typedef Quat<float> Quatf;` and `typedef Quat<double> Quatd;`;
- `std::math::simd::portable`'s inverses become one generic `inverse4<T>`.

Callers keep every spelling: `Vec3f`, `Mat4d::perspective(…)`, `v.dot(w)`, `q.rotate(p)`, `Quatf::identity()`, `(Quatf){ v }`, and a user's `impl … for math::Quatf`. The C each public function compiles to stays the same, which the plan checks by comparing the assembly of every public function before and after ([Verification](#verification)).

The work starts from the first attempt's change to `lib/` (branch `feature/std-math-one-body`, `git diff 110515c5 8bc40722 -- lib/`). `math.cove` and the `simd` files are the same at 110515c5 and at this plan's start point 1d5cedf3, so that diff applies cleanly, and with this branch's compiler it passes `math_test` and gives the same assembly. Three changes on top of it fit it to the redo: impls on one quaternion type name its typedef, `T<4>`'s reference `sincos` calls C's `sin` and `cos`, and the VS Code extension reads an `alias` line with no target. Line numbers are at 1d5cedf3, the tip of `feature/family-impls`.

**Budget.**

- `src/`: 0 lines. `tools/`: 0 lines.
- `lib/std/math.cove`: from 3,754 lines to at most 2,850, about 2,800 expected.
- `lib/std/math/simd/portable.cove`: from 290 lines to at most 205, about 197 expected. `simd.cove`, `simd.x86_64.cove` and `simd.aarch64.cove`: at most 4 changed lines each.
- `editors/vscode/index.js`: 1 changed line, unless plan 3's branch already has it (step 1).
- `tests/`: at most 100 added lines, about 78 expected.

---

## Architecture Decisions

### One rule picks each function's generic body

Each function is written once as a generic body, chosen the same way for every function:[^one-rule]

1. **The `float` form, re-typed,** when it checks as generic code. The `double` type hides it where its form computes something else: another algorithm, other constants or another order of operations.
2. **Else the `double` form, re-typed,** when it checks. The `float` type hides it.
3. **Else a reference body:** the plainest correct body in generic code. Both types hide it, so no copy of it is ever made. Its first line is the comment "No copy of this body is made: `float` and `double` each hide it with their own form below. It states what the function computes."

*Re-typed* means: `float` becomes `T`, `Vec3f` becomes `T<3>` or `Self`, `Mat4f` becomes `T<4,4>` or `Self`, `Quatf` becomes `Quat<T>` or `Self`; floating literals lose their `f`; a named `float` constant beside a `T` is written `(T)NAME`; a call of a sine kernel becomes a call of the `Vector` function that wraps it, as `_sincos_f(x)` becomes `x.sincos()`.

| Function | `float` form | `double` form | Generic body | Hidden by |
| --- | --- | --- | --- | --- |
| `Vec3`'s `dot` | `p.x + p.y + p.z` | same | rule 1 | nobody |
| `Mat3`'s `inverse` | through `inverse_affine` | three cross products | rule 1: `float`'s | `Mat3d` |
| `Vec2`'s `sincos` | `_sincos2_f(*self)` | spread into a `Vec4d` | rule 2: `double`'s | `Vec2f` |
| `Vec4`'s `sincos` | `_sincos_f(*self)` | `_sincos_d(*self)` | rule 3 | `Vec4f` and `Vec4d` |

The first attempt's lib diff already applies this rule. The table under [Addendum: Per-type forms](#addendum-per-type-forms) lists every function that keeps a form per type.

### Start from the first attempt's lib diff

The plan's precedents are plan 3's family impls with one hiding impl ([plans/implemented/family-impls.md](implemented/family-impls.md), `### The grid`, columns C12 to C14) and spec 8.6's hiding on an instance of a generic struct, which `Quat<T>` uses. The first attempt's change to `lib/` already follows both. Step 2 applies it whole, and the later steps change only what the redo's compiler and checks require.[^reuse]

### Impls on one quaternion type name its typedef

The first attempt wrote `impl Quat<float>`, `impl Quat<double>`, `impl ops::Mul for Quat<float>` and `impl ops::Mul for Quat<double>`, because its compiler rejected a typedef of an instance as an impl head. Plan 0 made `impl Quatf` the same as `impl Quat<float>` (user decision 2026-12-21). The four heads become `impl Quatf`, `impl Quatd`, `impl ops::Mul for Quatf` and `impl ops::Mul for Quatd`. The API reference then heads their functions `Quatf::conjugate`, as before this plan, where the first attempt had `Quat<float>::conjugate`.

### `T<4>`'s reference `sincos` calls C's `sin` and `cos` lane by lane

The first attempt's reference body is `return __builtin_elementwise_sin(*self), __builtin_elementwise_cos(*self);`. Neither builtin has a text in the compiler's table of words (`WORDS`, [src/lex/words.h](../src/lex/words.h)), and `test_vscode.sh` requires one for every clang builtin a std file calls ([tests/project/test_vscode.sh:1801](../tests/project/test_vscode.sh#L1801)). Adding the texts would change `src/`. The body becomes a loop over C's `sin` and `cos`, which `math.cove` already imports (line 64):[^libm-body]

```cove
    inline (Self, Self) sincos() const {
        // No copy of this body is made: `float` and `double` each hide it with their own form below. It states
        // what the function computes.
        Self s = *self;
        Self c = *self;

        for (int i = 0; i < 4; i++) {
            s[i] = (T)sin((double)s[i]);
            c[i] = (T)cos((double)c[i]);
        }

        return s, c;
    }
```

### The VS Code extension skips an `alias` line with no target

Plan 3 made the index write an `alias` line for each family function under each member's own spelling, `double<3>::Vector`, with an empty target, since a built-in spelling has no declaration ([src/sema/index.cpp:1126](../src/sema/index.cpp#L1126)). The extension's parser keys its alias map by the target's place and fails on the empty one with "Cannot read properties of null (reading 'file')" ([editors/vscode/index.js:571](../editors/vscode/index.js#L571)). `test_vscode.sh`'s doc-comment check indexes every std module, so it fails as soon as std has a family impl. The handler skips such a line, as the `value` handler three lines below skips a line without a place:

```js
        alias: f => f[4] && add(aliases, placeKey(placeAt(f, 4)), placeAt(f, 1)),
```

The map answers only "which functions are reachable through this typedef" for hover on a typedef, and a line with no target names no typedef, so the skipped lines lose nothing.[^alias]

### The API reference needs no change to its generator

Plan 0 made `gen_api.py` list an impl under each typedef that has an `alias` line at the impl's head, and plan 3 added those lines for family impls. With the lib diff, `make PROFILE=release api-docs` lists `impl<T: ops::Float> T<4,4>`, `impl Matrix<double> for Mat4d` and `impl Mat4d` under `Mat4d`, and the generic `Quat<T>` impl, `impl Quatf` and `impl ops::Mul for Quatf` under `Quatf`, and a doc comment's `Mat4f::perspective` links the family's function. The first attempt's changes to `tools/docs/gen_api.py`, `tests/project/test_api_docs.sh` and `.agents/ssot/api-reference.md` are not made.[^gen-api]

### Doc comments

- **A generic function** keeps one doc comment, merged from its twins by plan 1's rule: shared text once; where they differ, both, the `float` text first, each introduced by "In `float`, …" and "In `double`, …".
- **A hiding trait function** has no doc comment (`docs/conventions.md`, "A function of a trait impl"). Its trait function's `Cost:` already states each type's cost.
- **A hiding impl** has a one-line doc comment naming the forms it keeps, as `/** `Vec4f`'s own forms: Cephes' sine kernels over eight lanes, and `simd::rsqrtf`'s estimate. */`.
- **A hiding inherent function** has a full doc comment whose description names what it changes, "The `double` form of `slerp`: …", and whose items read "as in the generic `slerp`", as [lib/std/math/arrays.x86_64.cove:45](../lib/std/math/arrays.x86_64.cove#L45) reads "as in `portable`".[^hide-docs]
- **A per-type function** keeps its doc comment.

### `Quat<T>` replaces `Quatf` and `Quatd`, and the traits take `ops::Float`

`struct Quat<T: ops::Float> { T<4> v; }` and its typedefs keep every caller's spelling: `Quatf::identity()` passes `float` through the typedef, and `(Quatf){ v }` is a compound literal of the instance. `trait Vector<T: ops::Float>` and `trait Matrix<T: ops::Float>` take the bound, so a generic that names `math::Matrix<T>` must bound its `T` by `ops::Float` too, as `math_test`'s `determinant_of` and `Matrix`'s doc example then do.[^trait-bound]

### `std::math::simd` has one generic 4×4 inverse

`_mul2f`, `_adj_mul2f`, `_mul_adj2f`, `inverse4f` and their `d` twins become `_mul2<T>`, `_adj_mul2<T>`, `_mul_adj2<T>` and `inverse4<T>`, all `<T: ops::Float>`. `inverse4f` stays as `return inverse4(m);`, because the AArch64 file replaces it with cglm's NEON form. `inverse4d` goes; the target files import and export `inverse4` in its place. `Mat4d`'s `inverse` is the family's, `return simd::inverse4(self);`, and `Mat4f` hides it with `simd::inverse4f(self)`. `rsqrtf` and `rsqrtd` stay as they are.[^simd]

---

## Public API

```cove
// lib/std/math.cove
trait Vector<T: ops::Float> { … }                       // was trait Vector<T>
trait Matrix<T: ops::Float> { … }                       // was trait Matrix<T>

impl<T: ops::Float> Vector<T> for T<2> { … }            // likewise T<3>, T<4>
impl Vector<float> for Vec2f { … }                      // partial: the float forms, hiding the family's
impl<T: ops::Float> T<3> { … }                          // cross, translate_all, scale_all
impl Vec3f { … }                                        // normalize_all, normalize_all_fast, length_all; Vec3d likewise
impl<T: ops::Float> Matrix<T> for T<2,2> { … }          // likewise T<3,3>, T<4,4>
impl<T: ops::Float> T<4,4> { … }                        // likewise T<2,2>, T<3,3>
struct Quat<T: ops::Float> { T<4> v; }
typedef Quat<float> Quatf;
typedef Quat<double> Quatd;
impl<T: ops::Float> Quat<T> { … }
impl Quatf { … }                                        // conjugate, rotate_all
impl Quatd { … }                                        // conjugate, slerp, slerp_fast, rotate_all
impl<T: ops::Float> ops::Mul for Quat<T> { … }          // reference body
impl ops::Mul for Quatf { … }                           // likewise Quatd

// lib/std/math/simd/portable.cove, passed on by simd.cove's target files
inline T<4,4> inverse4<T: ops::Float>(const T<4,4> *m);
inline Mat4f inverse4f(const Mat4f *m);                 // return inverse4(m); AArch64 replaces it
// removed: inline Mat4d inverse4d(const Mat4d *m);
```

A generic program can take either precision and call the methods: `T<3> turned<T: ops::Float>(math::Quat<T> q, T<3> p) { return q.rotate(p); }`. The whole-array functions stay functions of the concrete types.

---

## Ordered Implementation Steps

1. **Branch, build, and the extension.**
    - Create `feature/math-one-body` from 1d5cedf3 (or from the tip of `feature/family-impls` if it has moved) and run `flock <heavy lock> make PROFILE=release` in it.
    - Check that the first attempt's commits exist: `git cat-file -e 8bc40722 && git cat-file -e 110515c5`.
    - Run `grep -n 'alias: f => f\[4\] &&' editors/vscode/index.js`. If it prints nothing, change [editors/vscode/index.js:571](../editors/vscode/index.js#L571) to the line in the decision above.

2. **The "before" assembly**, before any edit of `lib/` ([Addendum: Equivalence probe](#addendum-equivalence-probe), steps a to c). Keep the three `before.*.s` files outside the worktree.

3. **Apply the first attempt's lib and guide changes:** `git diff 110515c5 8bc40722 -- lib/ docs/std/math.md | git apply`. It must apply with no conflict. Check: `grep -rn "inverse4d" lib/` finds nothing, and `wc -l lib/std/math.cove` prints 2789.

4. **Quaternion impl heads** ([lib/std/math.cove](../lib/std/math.cove), after step 3): `impl Quat<float> {` becomes `impl Quatf {`, `impl Quat<double> {` becomes `impl Quatd {`, `impl ops::Mul for Quat<float> {` becomes `impl ops::Mul for Quatf {`, and `impl ops::Mul for Quat<double> {` becomes `impl ops::Mul for Quatd {`. Check: `grep -n "^impl.*Quat<\(float\|double\)>" lib/std/math.cove` finds nothing.

5. **`T<4>`'s reference `sincos`**: in `impl<T: ops::Float> Vector<T> for T<4>`, replace the line `return __builtin_elementwise_sin(*self), __builtin_elementwise_cos(*self);` with the loop of the decision, keeping the two comment lines above it. Check: `grep -n "__builtin_elementwise_\(sin\|cos\)" lib/` finds nothing.

6. **Tests.**
    - [tests/std/source/math/simd_test.cove:105](../tests/std/source/math/simd_test.cove#L105): `simd::inverse4d(&m)` becomes `simd::inverse4(&m)`, and line 106's `portable::inverse4d(&m)` becomes `portable::inverse4(&m)`.
    - [tests/std/source/math_test.cove](../tests/std/source/math_test.cove): add `import std::ops;` after line 10's `import std::libc::string { memcmp };`. Line 148's `determinant_of<X: math::Matrix<T>, T>` becomes `determinant_of<X: math::Matrix<T>, T: ops::Float>`. After `determinant_of`, add the six helpers of [Addendum: Test helpers](#addendum-test-helpers). Before `[[test]] void the_4x4_inverse_undoes_the_matrix()` (line 338), add the test `a_generic_copy_runs_each_types_own_form` of the same addendum.
    - Create `tests/diagnostics/math_trait_bound/main.cove` and `expected.txt` (case 8 of `## Expected Behaviour`).

7. **Format and style:** `cove fmt` on every changed `.cove` file, then `cove fmt --check --libraries` in a copy of `tests/std` prints nothing, and `python3 tools/style_check.py` finds nothing.

8. **The "after" assembly** (addendum, step d) and the comparison (step e). Record the result in the plan's Implementation Notes.

9. **Documents** (`## Documentation Impact`): rewrap the two paragraphs step 3 changed in `docs/std/math.md` to 120 columns, add the sentence to `docs/conventions.md`, and update the ssot files.

10. **API reference:** `make PROFILE=release api-docs` (with simdutf's `pkgconfig` on `PKG_CONFIG_PATH`, as `make test` sets it), then `python3 tools/docs/gen_api.py --check build/release/cove` passes.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `lib/std/math.cove` |
| Modify | `lib/std/math/simd/portable.cove`, `lib/std/math/simd.cove`, `lib/std/math/simd.x86_64.cove`, `lib/std/math/simd.aarch64.cove` |
| Modify | `editors/vscode/index.js` (step 1, only if plan 3's branch lacks the line) |
| Modify | `tests/std/source/math_test.cove`, `tests/std/source/math/simd_test.cove` |
| Create | `tests/diagnostics/math_trait_bound/main.cove`, `tests/diagnostics/math_trait_bound/expected.txt` |
| Modify | `docs/std/math.md`, `docs/conventions.md` |
| Modify | `docs/api/std/math.md`, `docs/api/std/math/simd.md`, `docs/api/std/math/simd/portable.md`, `docs/api/std/math/arrays/portable.md`, `docs/api/std/ops.md`, `docs/api/std/types/vector.md`, `docs/api/std/types/matrix.md` (written by `make api-docs`) |
| Modify | `.agents/ssot/std-math.md`, `.agents/ssot/simd-in-std.md`, `.agents/ssot/README.md` |

---

## Expected Behaviour

| # | Input | Result |
| --- | --- | --- |
| 1 | `cove test --filter math` in a copy of `tests/std`, debug and `--release` | all pass: 134 in debug; in `--release` 132 pass and 2 skip, as at 1d5cedf3 plus this plan's one test |
| 2 | the probe's assembly before and after, at the default flags, at `-march=x86-64-v3` and for `--target=aarch64-linux-gnu` | 242 wrappers; 22 whole-array wrappers differ only in the line number their abort call passes; at `x86-64-v3` also `probe_Mat4d_rotation`, the same instruction count with one `vblendpd` replaced by a `vmovq` (accepted, user decision 2026-12-21); no other difference |
| 3 | `spun(v)`, `T<4> spun<T: ops::Float>(T<4> v) { return v.sin(); }`, on 1,000 `Vec4f` and `Vec4d` angles from -10 to 10 | each lane equal to `v.sin()`: the copy runs `_sincos_f` or `_sincos_d`, not the reference body |
| 4 | `unit_of(v)` (`v.normalize_fast()` in a copy) on the same vectors' `xyz` | equal to `v.normalize_fast()`: the copy runs `rsqrtf` or `rsqrtd` |
| 5 | `undo(&m)` (`m.inverse()` in a copy) on 100 random `Mat4f` and `Mat4d` | equal to `m.inverse()`; on AArch64 the `float` copy runs the NEON form |
| 6 | `slerped(a, b, t)` (`a.slerp(b, t)` in a copy) on 100 pairs at `t` = 0.3, `Quatf` and `Quatd` | equal to `a.slerp(b, t)`: the `double` copy runs `Quatd`'s own `slerp` |
| 7 | `turned(q, p)` and `product(a, b)` (`a * b` in a copy) on `Quatf` and `Quatd` | equal to `q.rotate(p)` and `a * b`: the copy runs each type's own `ops::Mul` |
| 8 | `tests/diagnostics/math_trait_bound/main.cove`: `T total<X: math::Matrix<T>, T>(const X *m) { return m.determinant(); }` and a `main` calling it on a `math::Mat2f` | exactly `main.cove:5:12: error: 'T' does not satisfy the bound 'Float' of type parameter 'T' of 'Matrix': only 'float' and 'double', unqualified, satisfy it (spec 8.7)` |
| 9 | a file with `Mat4d::perspective(1, 1.5, 0.1, 100)`, `Quatf::identity()`, `((Quatd){ (Vec4d){ 0, 0, 0, 1 } }).to_mat4()`, `(Quatf){ v }` and a cast to `const Quatf *` | compiles with no diagnostic, as before |
| 10 | `cove query def` on `normalize_fast` in `v.normalize_fast()` with `Vec3d v`, and on `slerp` in `q.slerp(q, 0.5)` with `Quatd q` | `double<3>::Vector::normalize_fast` in `impl Vector<double> for Vec3d`, and `struct Quat<double>::slerp` in `impl Quatd` |

"Equal" in cases 3 to 7 is every lane equal: `close4f(a, b, 0)`, `close3f`, `close_m4f(a, b, 0)` and their `d` forms, a quaternion through its `v`. Cases 1 and 3 to 7 run in `math_test`; case 8 in `tests/diagnostics`; cases 2, 9 and 10 are one-time checks of step 8 and `## Verification`.

The main.cove of case 8:

```cove
// std::math's traits take only `float` and `double` (spec 8.7, 8.8): a bound that names `Matrix<T>` needs `T` bounded
// by `ops::Float`.
import std::math;

T total<X: math::Matrix<T>, T>(const X *m) {
    return m.determinant();
}

int main(void) {
    math::Mat2f m = { { 1, 2 }, { 3, 4 } };

    return (int)total(&m);
}
```

---

## Verification

- **Size:** `wc -l lib/std/math.cove` at most 2,850; `wc -l lib/std/math/simd/portable.cove` at most 205. `git diff 1d5cedf3 --stat -- src/ tools/` prints nothing. `git diff 1d5cedf3 --numstat -- tests/ | awk '{a += $1} END {print a}'` at most 100.
- **No twin left:** `grep -n "^impl Vector<double>\|^impl Matrix<double>" lib/std/math.cove` finds only the hiding impls of [Addendum: Per-type forms](#addendum-per-type-forms); `grep -n "^struct Quat" lib/std/math.cove` finds only `struct Quat<T: ops::Float> {`.
- **Equivalence:** case 2, by [Addendum: Equivalence probe](#addendum-equivalence-probe). Any other difference is a defect of the generic body: change the body until the instructions match. Only if they cannot match, run `make bench-compare` for that function's rows alone on a quiet machine and report the figures before going on.
- **Targeted tests,** each under the heavy-job lock, one at a time (no `make test`):
    - `cove test --filter math` in a copy of `tests/std`, debug and `--release` (`math_test`, `math/arrays_test`, `math/simd_test`);
    - `tests/diagnostics/math_trait_bound` alone: `cove emit main.cove -d <tmp>` prints exactly `expected.txt`;
    - `tests/project/test_vscode.sh` and `tests/project/test_api_docs.sh`, each with `bash -e` in a fresh copy of `tests/project/fixture`, `COVE` set to the release build and simdutf's `pkgconfig` on `PKG_CONFIG_PATH`;
    - the `api/examples` check: `python3 tools/docs/gen_api.py --examples build/release/cove <dir>`, then `cove build -Werror` with `tests/run.sh`'s `STRICT_C` flags in `<dir>`;
    - the whole-file block `// orbit.cove` of `docs/std/math.md`, built with `cove build -Werror` and `STRICT_C`, the one documents' whole-file block that imports `std::math`;
    - `make docs`'s strict build, since `docs/std/math.md` and `docs/api/` change.
- **Manual:** case 9 as a scratch file with `cove check`; case 10 with `cove query def <file>:<line>:<col> <file>`.

---

## Documentation Impact

- **`docs/std/math.md`:** step 3 applies the first attempt's four changes: a paragraph after line 68 on one source serving both types and a generic function taking either precision; the Quaternions section's first sentence (line 122) naming `Quat<T>`; a sentence after line 176 saying the whole-array functions are functions of the concrete types; the `std::math::simd` item (line 284) naming "the 4×4 inverse of either element type". Rewrap the two paragraphs whose lines pass 120 columns.
- **`docs/conventions.md`:** after the bullet "Write one family impl, `impl<T: ops::Float> T<3>`, …" ([docs/conventions.md:589](../docs/conventions.md#L589)), add to that bullet: "Where neither element type's form can be generic code, the family function's body is the plainest correct form, commented as one no copy uses, and both types hide it."
- **API reference:** `make PROFILE=release api-docs` rewrites the pages of the Files table.
- **`.agents/ssot/std-math.md`:**
    - The opening lines (1–5): "implemented once for both element types by family impls, constructors as static functions of the matrix types, and the quaternions `Quat<T>`, `Quatf` and `Quatd` (plans `std-math` and `math-one-body`)."
    - Line 133's "`cross` in plain impls on `Vec3f` and `Vec3d`" becomes "`cross` in the family impl on `T<3>`".
    - The bullet "`double` is a per-type twin of every `float` declaration…" (line 134) becomes a bullet of this plan's choices, open to change: the one rule and its re-typing; the per-type forms of [Addendum: Per-type forms](#addendum-per-type-forms); reference bodies where both types hide; whole-array functions and `rotate_all` per type; `Quat<T>` with typedefs and impls on the typedefs; `_cot_half` as a static of `T<4,4>`; the generic `inverse4`; `T<4>`'s reference `sincos` through C's `sin` and `cos`.
    - Known gaps: the whole-array functions and `rotate_all` are not available in generic code, and `translate_all` and `scale_all` take their lane type from a typedef or `Self`; seven reference bodies are checked but never compiled to C; the equivalence result of step 8, with the user's decision on `Mat4d::rotation` of 2026-12-21 and its figures as the first attempt recorded them.
- **`.agents/ssot/simd-in-std.md`**, the `std-math` plan-choices line (line 39): "`inverse4f` and `inverse4d`, the 4×4 inverses by 2×2 blocks" becomes "`inverse4`, the 4×4 inverse by 2×2 blocks, generic over the element type, and `inverse4f`, its `float` form, which AArch64's file replaces".
- **`.agents/ssot/README.md`**, the std::math line (line 36): "`Quatf` and `Quatd`" becomes "`Quat<T>` with `Quatf` and `Quatd`, one body for both element types".
- **Not changed:** the spec, the tour (its `math::Quatf` holds), the rationale, `docs/from-c.md`, the README, `ARCHITECTURE.md` and `docs/performance/`, since no language rule, compiler stage or measured figure changes.

---

## Potential Challenges

- **The first attempt's commits must exist** until step 3 runs: if `git cat-file -e 8bc40722` fails in step 1, stop and report; do not rewrite the change by hand.
- **The start point moves:** if `feature/family-impls` gains commits that touch `lib/std/math*`, step 3's diff may not apply; redo step 2 from the new tip and resolve by keeping the first attempt's text.
- **Hiding inside a copy:** `Self::_cot_half` in `perspective`'s `double` copy must call `Mat4d`'s static; `math_test`'s `double` perspective tests fail at about 1e-7 if it does not.
- **Reference bodies are never compiled to C,** so a mistake in one shows only in Cove's check; keep each as short as the first attempt's.
- **Doc-comment checks:** `test_vscode.sh` requires a doc comment on every hiding inherent function and impl, and `gen_api.py` the function layout; a public doc comment may not name `_cot_half` or `_quat_of_rotation`.
- **simdutf:** `make api-docs` and `test_vscode.sh` need simdutf's flags; run `make simdutf` once, or point `PKG_CONFIG_PATH` at the main tree's `build/simdutf/lib/pkgconfig`.

---

## Critical Files

- [plans/implemented/family-impls.md](implemented/family-impls.md) — family heads, partial trait impls, per-function hiding, the `alias` lines with no target; the precedent.
- [plans/implemented/float-bound.md](implemented/float-bound.md) — what a body over `T: ops::Float` may do; clang builtins stay untyped.
- [plans/implemented/impl-resolution-one-source.md](implemented/impl-resolution-one-source.md) — `impl Quatf` as an impl head; the API reference's typedef listing.
- The first attempt: `git show 8bc40722:plans/implemented/std-math-one-body.md` (its rule, placement table and Implementation Notes) and `git diff 110515c5 8bc40722 -- lib/`.
- [lib/std/math.cove](../lib/std/math.cove), [lib/std/math/simd/portable.cove](../lib/std/math/simd/portable.cove), [simd.x86_64.cove](../lib/std/math/simd.x86_64.cove), [simd.aarch64.cove](../lib/std/math/simd.aarch64.cove).
- [editors/vscode/index.js:519–575](../editors/vscode/index.js#L519) — `placeAt` and the record handlers.
- [tests/project/test_vscode.sh:1774–1808](../tests/project/test_vscode.sh#L1774) — the doc-comment and builtin-text checks of std.
- [docs/conventions.md](../docs/conventions.md), "Doc comments" and "Functions".
- [.agents/ssot/std-math.md](../.agents/ssot/std-math.md) — decisions 29 to 32, the measured per-type forms.

---

## Non-Goals

- **Whole-array functions in generic code** and **`std::math::arrays`' twins:** they stay per type (user decision 2026-12-21).
- **A family function with no body,** which both types must define: it would replace the reference bodies but needs compiler work (user decision 2026-12-21: keep reference bodies).
- **Texts for `__builtin_elementwise_sin` and `_cos` in `WORDS`:** a `src/` change no std function needs once the reference body uses C's functions.
- **`simd::rsqrtf` and `rsqrtd` as one generic:** each target needs both names.
- **New measurements:** none unless step 8 finds a difference beyond case 2's.
- **Removing the first attempt's plan** (`plans/std-math-one-body.md` on `main`) or its branch: the coordinator's call.

---

## Addendum: Per-type forms

Every function that keeps a form per type after this plan, and why. Each hides the generic function of its name for its type, except the per-type-only functions in the last rows.

| Type | Functions | Why |
| --- | --- | --- |
| each of the six vector types, in its partial `Vector` impl | `normalize_fast` | calls `simd::rsqrtf` or `rsqrtd`, per target; generic body is a reference (rule 3) |
| `Vec2f` | `sincos`, `sincos_fast` | the two-lane kernels `_sincos2_f` and `_sincos2_fast_f` |
| `Vec3d` | `sincos` | `_sincos_d` with lane 3 set to 0 |
| `Vec4f`, `Vec4d` | `sincos`, `sincos_fast` | each type's kernels; generic bodies are references |
| `Mat3d` | `inverse` | three cross products (decision 32) |
| `Mat4f` | `inverse` | `simd::inverse4f`, NEON on AArch64 |
| `Mat4d` | `determinant`, `_cot_half`, `inverse_rigid` | 2×2 minors; the `double` fit; the 3×3 transpose |
| `Quatf`, `Quatd` | `conjugate`, `ops::Mul`'s `mul` | the sign-bit `xor` through an integer mask; generic bodies are references |
| `Quatd` | `slerp`, `slerp_fast` | C's `acos` and `SLERP_NEAR_D`; the `double` Eberly constants |
| per type only | `Vec3f`/`Vec3d`: `normalize_all`, `normalize_all_fast`, `length_all`; `Mat3f`/`Mat3d`: `transform_all`; `Mat4f`/`Mat4d`: `affine_all`, `transform_points`, `transform_all`, `transform_matrices`; `Quatf`/`Quatd`: `rotate_all` | call per-type loops of `std::math::arrays` |
| per type only | `_sincos_f`, `_sincos2_f`, `_sincos_fast_f`, `_sincos2_fast_f`, `_sincos_d`, `_sincos_fast_d`, `_sincos_libm` | different algorithms and constants |

---

## Addendum: Equivalence probe

The probe is one Cove file of plain functions, one per public function of `std::math` and per type that has it, 242 in all, generated from the start point's `math.cove`. Save the script below outside the worktree as `probe.py`. `<cove>` is the worktree's `build/release/cove`, `<clang>` is `$(llvm-config-20 --bindir)/clang`, and `CFLAGS` is `-std=c2x -D_DEFAULT_SOURCE -O2 -DNDEBUG -Wno-psabi`.

a. `git show 1d5cedf3:lib/std/math.cove > math_before.cove`, `python3 probe.py gen math_before.cove probe.cove`, and `mkdir before_lib && git -C <worktree> archive 1d5cedf3 lib | tar -x -C before_lib`.

b. `COVE_HOME=$PWD/before_lib/lib <cove> emit probe.cove -d before`, and the same with `-d before_arm --cflag --target=aarch64-linux-gnu`.

c. `<clang> $CFLAGS -S -I before before/probe.c -o before.default.s`; the same with `-march=x86-64-v3` into `before.v3.s`; and `<clang> $CFLAGS --target=aarch64-linux-gnu -S -I before_arm before_arm/probe.c -o before.arm.s`.

d. After step 7: steps b and c without `COVE_HOME`, into `after`, `after_arm` and `after.*.s`.

e. `python3 probe.py cmp before.$t.s after.$t.s` for `t` in `default`, `v3`, `arm`. The result must be case 2's.

```python
"""The equivalence probe of plan math-one-body: `gen MATH_COVE PROBE` writes one wrapper per public function of the
start point's math.cove; `cmp BEFORE.s AFTER.s` lists the wrappers whose assembly differs other than in the line
number an abort call passes."""
import difflib, re, sys

def gen(source, probe):
    lines = open(source).read().split('\n')
    out = ['import std::math { * };', 'import std::slice { Slice };', '']
    impl_re = re.compile(r'^impl (?:(\w+(?:::\w+)?)(?:<\w+>)? for )?(\w+) \{$')
    fn_re = re.compile(r'^    (static )?inline (.+?) (\w+)\((.*)\)( const)? \{$')
    owner = trait = None
    i = 0
    while i < len(lines):
        line = lines[i]
        if m := impl_re.match(line):
            trait, owner = m.groups()
        elif line == '}':
            owner = None
        elif owner and line.startswith('    ') and 'inline' in line and line.endswith(','):
            i += 1
            line += ' ' + lines[i].strip()
        f = fn_re.match(line) if owner else None
        if f and not f.group(3).startswith('_'):
            static, ret, name, params, _ = f.groups()
            plist = [p.strip() for p in params.split(',')] if params.strip() not in ('', 'void') else []
            names = [re.findall(r'(\w+)(?:\[\d+\])*$', p)[0] for p in plist]
            head, call = f'probe_{owner}_{name}', f'{name}({", ".join(names)})'
            if trait == 'ops::Mul':
                out.append(f'{owner} {head}({owner} a, {owner} b) {{ return a * b; }}')
                i += 1
                continue
            if not static:
                plist, call = [f'const {owner} *s'] + plist, 's.' + call
            else:
                call = f'{owner}::{call}'
            ret_kw = '' if ret == 'void' else 'return '
            out.append(f'{ret} {head}({", ".join(plist) or "void"}) {{ {ret_kw}{call}; }}')
        i += 1
    open(probe, 'w').write('\n'.join(out + ['', 'int main(void) {', '    return 0;', '}', '']))

def functions(path):
    found, body = {}, None
    for line in open(path):
        line = line.rstrip('\n')
        if m := re.match(r'^(\w*probe_\w+):', line):
            body = found.setdefault(m.group(1), [])
        elif body is not None and (line.startswith('.Lfunc_end') or line.startswith('\t.size\t')):
            body = None
        elif body is not None and not re.match(r'\t\.(file|loc)\b', line):
            body.append(line)
    for name, body in found.items():
        labels = {}
        found[name] = [re.sub(r'\.L\w+', lambda m: labels.setdefault(m.group(0), f'.L{len(labels)}'), l) for l in body]
    return found

def cmp(before, after):
    shape = lambda l: re.sub(r'[$#]\d+', 'N', re.sub(r'\s*(//|#) (imm )?=.*$', '', l))
    a, b = functions(before), functions(after)
    lines, differ = 0, []
    for name, x in a.items():
        y = b.get(name, [])
        if x == y:
            continue
        pairs = [(p, q) for p, q in zip(x, y) if p != q]
        values = [int(v) for p, q in pairs for v in re.findall(r'[$#](\d+)', p + ' ' + q)]
        if len(x) == len(y) and all(shape(p) == shape(q) for p, q in pairs) and all(500 <= v <= 4000 for v in values):
            lines += 1
        else:
            differ.append(name)
    print(f'{len(a)} wrappers; {lines} differ only in an abort line; {len(differ)} differ: {" ".join(differ)}')
    for name in differ:
        print('\n'.join(difflib.unified_diff(a[name], b.get(name, []), name, name, lineterm='', n=1)))

{'gen': gen, 'cmp': cmp}[sys.argv[1]](*sys.argv[2:])
```

---

## Addendum: Test helpers

After `determinant_of` in `tests/std/source/math_test.cove`:

```cove
// Generic copies of std::math's functions, each of which must run its type's own form.

/** The sine of each lane, in a generic copy. */
static T<4> spun<T: ops::Float>(T<4> v) {
    return v.sin();
}

/** `normalize_fast`, in a generic copy. */
static T<3> unit_of<T: ops::Float>(T<3> v) {
    return v.normalize_fast();
}

/** The 4×4 inverse, in a generic copy. */
static T<4,4> undo<T: ops::Float>(const T<4,4> *m) {
    return m.inverse();
}

/** `slerp`, in a generic copy. */
static math::Quat<T> slerped<T: ops::Float>(math::Quat<T> a, math::Quat<T> b, T t) {
    return a.slerp(b, t);
}

/** A point rotated, in a generic copy. */
static T<3> turned<T: ops::Float>(math::Quat<T> q, T<3> p) {
    return q.rotate(p);
}

/** The Hamilton product, in a generic copy. */
static math::Quat<T> product<T: ops::Float>(math::Quat<T> a, math::Quat<T> b) {
    return a * b;
}
```

Before `the_4x4_inverse_undoes_the_matrix`:

```cove
[[test]] void a_generic_copy_runs_each_types_own_form() {
    for (int i = 0; i < 1000; i++) {    // 1,000 angles from -10 to 10, and as many random vectors
        Vec4d a = { between(-10, 10), between(-10, 10), between(-10, 10), between(-10, 10) };
        Vec4f f = to4f(a);

        test::check(close4f(spun(f), f.sin(), 0) && close4d(spun(a), a.sin(), 0));
        test::check(close3f(unit_of(f.xyz), f.xyz.normalize_fast(), 0));
        test::check(close3d(unit_of(a.xyz), a.xyz.normalize_fast(), 0));
    }

    for (int i = 0; i < 100; i++) {    // 100 matrices and pairs of quaternions
        Mat4d m = random_mat4d();
        Mat4f mf = to_mat4f(m);
        Quatd a = { random_unit4d() };
        Quatd b = { random_unit4d() };
        Quatf af = { to4f(a.v) };
        Quatf bf = { to4f(b.v) };
        Vec3d p = random4d().xyz;

        test::check(close_m4f(undo(&mf), mf.inverse(), 0) && close_m4d(undo(&m), m.inverse(), 0));
        test::check(close4f(slerped(af, bf, 0.3f).v, af.slerp(bf, 0.3f).v, 0));
        test::check(close4d(slerped(a, b, 0.3).v, a.slerp(b, 0.3).v, 0));
        test::check(close3f(turned(af, to4f((Vec4d){ p, 0 }).xyz), af.rotate(to4f((Vec4d){ p, 0 }).xyz), 0));
        test::check(close3d(turned(a, p), a.rotate(p), 0));
        test::check(close4f(product(af, bf).v, (af * bf).v, 0) && close4d(product(a, b).v, (a * b).v, 0));
    }
}
```

---

## Addendum: First-attempt choices

| First-attempt choice | Here |
| --- | --- |
| the one rule, its re-typing and the placement table | kept |
| reference bodies where both types hide (user decision 2026-12-21) | kept; `T<4>`'s `sincos` now calls C's `sin` and `cos` |
| the generic `Mat4d::rotation` (user decision 2026-12-21) | kept; the assembly difference is the same |
| whole-array functions and `rotate_all` per type (user decision) | kept |
| `Quat<T>` with typedefs; `impl Quat<float>` heads | struct kept; heads changed to `impl Quatf` |
| `trait Vector<T: ops::Float>`, `trait Matrix<T: ops::Float>` and the diagnostics test | kept; the expected text is this compiler's |
| generic `inverse4`, `inverse4f` as its wrapper | kept |
| doc-comment rules for generic, hiding and per-type functions | kept |
| `gen_api.py`'s typedef listing (user decision: kept) | the behaviour is kept, now from plans 0 and 3; the generator's 75 lines, `test_api_docs.sh`'s 64 and the `api-reference.md` lines are dropped |
| equivalence by assembly diff, benchmarks only on a difference | kept, with the probe script written out |

---

## Notes

[^one-rule]: Plan 3 lets one type hide a family function, but the family impl must still define every function of the trait. Where both types call kernels of their own, neither form is generic code, so some body is needed that no copy uses. The rule takes a real measured form wherever one checks, so a reference body appears only where nothing else can. A `float` form made generic through pointer casts or `(float)` casts of vectors was rejected in the first attempt: plan 2 forbids casts of `T<4>` to `float<4>`, and a pointer pun would compute wrongly for `double` if a hiding function were ever deleted.

[^reuse]: Checked while drafting, with this branch's release compiler: the first attempt's lib diff applies to 1d5cedf3 with no conflict; `cove test --filter math` in a copy of `tests/std` passes 134 in debug and 132 with 2 skipped in `--release`; the API reference, `test_api_docs.sh`, the `api/examples` build, `cove fmt --check --libraries`, `tools/style_check.py` and the `orbit.cove` block pass; and the probe gives case 2's result. `test_vscode.sh` passes once the extension line and the reference body of the next two decisions are in. The first attempt's other workarounds stay, because this compiler still needs them: `cross` puts each `__builtin_shufflevector` into a `T<4>` local (clang builtins are untyped in a generic body, plan 2's recorded gap), and `T<2>`'s `sincos` binds `{ *self, 0, 0 }` to a local before calling `sincos` (the recorded vector-types gap on compound literals that spread a temporary).

[^libm-body]: The body is checked but never compiled to C, since `Vec4f` and `Vec4d` both hide it, so its speed does not matter. Checked while drafting: writing `s[i] = sin((double)s[i]);` without the cast to `T` gives plan 2's "cannot convert 'double' to 'T'" error, so the body is checked even though no copy is made. A body that calls `T<2>`'s `sincos` would be circular, since `T<2>`'s generic body calls `T<4>`'s.

[^alias]: Plan 3's notes list the checks its implementer ran, and `test_vscode.sh` is not among them; its grid fixture is not indexed by the extension's tests. So any user program with a family impl stops the extension's index parser today, independent of std. The fix belongs to plan 3; step 1 applies it here only if plan 3's branch does not have it yet, and `test_vscode.sh`'s std check then covers it, since std has family impls after this plan. Hover on a typedef reads the map by the typedef's place (`index.aliases.get(placeKey(place))`, editors/vscode/index.js:857), and the index keeps the typedefs' own `alias` lines, so hover on `Vec3d` still lists the family impls.

[^gen-api]: The first attempt's generator change listed under each typedef the impls of the type it names, and headed an instance's functions by the instance. Plan 0 moved that question to the compiler's `alias` lines, and plan 3 added the lines for family members and kept `functions_of` as the one answer. Checked while drafting: the regenerated `docs/api/std/types/matrix.md` lists the family impls and the hiding impls under each matrix typedef, `docs/api/std/math.md` lists `impl<T: ops::Float> Quat<T>`, `impl Quatf` and `impl ops::Mul for Quatf` under `Quatf` and heads `Quatf::conjugate`, and `test_api_docs.sh` passes unchanged.

[^hide-docs]: `test_vscode.sh` exempts only functions of trait impls from the doc-comment rule, since hover shows the trait function's doc for them. Showing a hidden generic function's doc comment for its hiding inherent function would need compiler work. The "as in" items keep the duplicate short, and the `Cost:` a hiding function states is its own.

[^trait-bound]: The traits' declarations do not need the bound: no trait function names `T<N>`. The bound states the traits' contract in the type system, and was the first attempt's choice, which the user accepted for now (2026-12-21). Its cost is one bound more in a generic that names `math::Matrix<T>` and uses `T` (one line of `math_test` and `Matrix`'s doc example).

[^simd]: Without the generic inverse, `Matrix`'s `inverse` on `T<4,4>` would need a reference body that is a whole 4×4 inverse, never compiled or run. The portable twins differ only in their types and doc comments, so one generic body serves both, and `Mat4d`'s inverse runs the generic copy, which is today's `inverse4d` code. Keeping `inverse4f` as a wrapper lets `math.cove` name one function on every target while AArch64 keeps its NEON form.

---

## Implementation Notes

### Start point and drift

- The branch starts at aff6b7bf, `feature/family-impls`' tip 422f6225 plus this plan's commit. 422f6225 differs from
  the plan's 1d5cedf3 only in `editors/vscode/index.js`'s `alias` line, which plan 3's code commit now holds, so step
  1's grep found it and nothing changed there; `lib/` is the same at both, so step 2's "before" used 1d5cedf3 as the
  plan says. No other drift: the first attempt's lib and guide diff applied with no conflict, `math.cove` 2,789 lines.
- `cove fmt` takes no target file by name (`simd.x86_64.cove` "is not a valid module name segment"), so step 7 ran it
  on the other changed files, and `cove fmt --check --libraries` in a copy of `tests/std`, which reads every target
  file of the host, printed nothing.

### Test first

- The plan's order applies the lib diff (step 3) before the tests (step 6). The tests' expectations come from the
  plan's cases, not from output: the generic helpers name `math::Quat<T>`, which the start point's `lib/` lacks, and
  `tests/diagnostics/math_trait_bound` gives no diagnostic at all against the start point's `lib/` (`COVE_HOME`), so
  both fail there and pass here.

### Equivalence (step 8)

The probe gives 242 wrappers. At the default flags and for AArch64, 22 whole-array wrappers differ only in the line
number of their abort call, and nothing else differs. At `-march=x86-64-v3` the same 22, and `probe_Mat4d_rotation`,
with the same line count, one `vblendpd` replaced by a `vmovq` and registers renamed: case 2's accepted difference
(user decision 2026-12-21). No benchmark was needed.

### Size

`lib/std/math.cove` from 3,754 to 2,797 lines (budget at most 2,850; the 8 lines over the first attempt's 2,789 are
the loop of `T<4>`'s reference `sincos`); `simd/portable.cove` from 290 to 197 (at most 205); `simd.cove` 3,
`simd.x86_64.cove` 2 and `simd.aarch64.cove` 4 changed lines (at most 4 each); `src/` and `tools/` unchanged;
`editors/vscode/index.js` unchanged on this branch; `tests/` adds 78 lines (at most 100). `math.cove` has 31 impl
heads; the `double` trait impls left are the hiding impls of `Vec2d`, `Vec3d`, `Vec4d`, `Mat3d` and `Mat4d`.

### Checks run

Each heavy one under the shared lock, no `make test`: `cove test --filter math` in a copy of `tests/std`, 134 passed in
debug, 132 passed and 2 skipped in `--release` (case 1); `tests/diagnostics/math_trait_bound` alone prints exactly
`expected.txt` (case 8); `test_vscode.sh` and `test_api_docs.sh`, each with `bash -e` in a fresh fixture copy, release
`COVE` and simdutf's `pkgconfig`, pass; `gen_api.py --check` passes after `make PROFILE=release api-docs`; the
`api/examples` build with `-Werror` and `STRICT_C` passes; the `orbit.cove` block builds with `-Werror` and `STRICT_C`
and runs; `make docs` builds strict; `tools/style_check.py` finds nothing. Manual: case 9's file passes `cove check`
with no diagnostic; case 10's `cove query def` answers `double<3>::Vector::normalize_fast` in
`impl Vector<double> for Vec3d` and `struct Quat<double>::slerp` in `impl Quatd`.

### Questions decided as recommended

- Pending user review: keep the first attempt's branch `feature/std-math-one-body` until this plan is done, or remove
  it now — chose to keep it, because this plan applies its lib diff and its notes hold the `Mat4d::rotation` figures;
  removing it is the coordinator's call (Non-Goals).
- Pending user review: keep the bound `ops::Float` on `trait Vector<T>` and `trait Matrix<T>`, or leave the traits
  unbounded — chose to keep it, because it states the traits' contract in the type system and the user accepted it for
  now (2026-12-21); its cost is one bound more in a generic that names `math::Matrix<T>` and uses `T`.

### Audit

- Round 1 found one blocking item: `docs/std/math.md` still taught `<V: math::Vector<T>, T>` and
  `<M: math::Matrix<T>, T>`, which the bound `ops::Float` on both traits now rejects (the plan's Documentation Impact
  did not list those lines). Invariant restored: every generic form the documents give for std's traits bounds a `T`
  the traits name by `ops::Float`. The places that write it are the guide's two sentences, now
  `T: ops::Float` with one sentence saying why, `Matrix`'s doc example (`lib/std/math.cove`) and `math_test`'s
  `determinant_of`, which already had it; the spec's and the rationale's unbounded forms name the spec's own
  `trait Matrix<T>`, not std's, so they stay.
