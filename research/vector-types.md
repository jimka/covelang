# Vector and matrix types: prior art and C lowerings

Date: 2026-11-26. Scope: research for two plans, built-in vector types first and matrix types second, which replace
the roadmap's `ext::cglm` binding (user decisions, 2026-11-26). The types serve two uses: SIMD over many lanes, and
game math over vectors of 2, 3 and 4 lanes and small matrices. Section 1 surveys how ten languages and extensions
design these types. Section 2 reports probes of gcc 13.3 and clang 18.1 on the C that Cove would emit. Section 3
describes what Cove does with vector types today. Section 4 lists the design questions for the plans, with a
recommendation for each. The probe files were in the session's scratchpad and were not kept; the code they ran is
quoted in section 2.

## Summary

- **Lowering.** gcc's and clang's `vector_size` extension is the target. Both compilers lower it to SSE, AVX or NEON
  as the flags allow, or to scalar code. It defines element-wise operators, scalar broadcast, subscripts and
  comparisons that give lane masks. It does not allow 3 lanes in gcc, `?:` on vectors in C, or `&v[i]` in clang.
- **Swizzles.** They need no compiler builtin. A compound literal of element reads, `(V4){ v[2], v[1], v[0], v[3] }`,
  compiles to the same single `shufps` as `__builtin_shufflevector` in both compilers. A masked write `v.xy = w`
  becomes one `movlps` when written as element stores. Neither form is limited to power-of-two results.
- **vec3.** It must be a 4-lane vector in a register. Storing points packed (12 bytes) and computing on padded vectors
  measured the same as padded storage: 0.45–0.81 ns per point transform in every configuration.
- **Matrices.** Columns as vectors, `struct { V4 c[4]; }`, multiply about twice as fast as plain `float[4][4]` at
  `-O2`: 2.2–3.2 ns against 3.7–7.1 ns per mat4 product. gcc's `-O3` closes most of the gap.
- **Today in Cove.** A header's vector type, such as `__m256`, has unknown type. A Cove typedef with
  `[[gnu::vector_size(n)]]` is seen as its element type, so generics and impls on it produce wrong C (section 3).
- **Where the languages disagree.** How vec3 is laid out, what `==` and `<` return, whether a scalar broadcasts, the
  swizzle letter sets, what `*` means on matrices, and the matrix storage order. Section 4 recommends an answer to
  each for Cove, and these are the decisions the plans need from the user.

## 1. Prior art

From primary documentation unless marked unverified. Sources are listed at the end.

### 1.1 Per language

**C3** has `float[<4>]`, a separate type from arrays.

- Element types and lengths: numeric, bool, pointer and enum elements, any length, 3 included.
- Operators: element-wise, with implicit scalar broadcast.
- Comparisons: the methods `.comp_lt` and `.comp_eq` give bool vectors.
- Swizzles: `xyzw` and `rgba`, repeats allowed when reading, writable (`b.xy = b.zw`, `color.rg += {1,2}`), plus a
  swizzle initializer `{ .xy = 1.2, .z = 3.3 }`.
- Methods: `.sum()`, `.dot()`, `.length()`, `.normalize()`, `.lerp()`.
- Layout: C3 0.7.7 changed vectors to be stored and passed as arrays, because that makes them simple to use in
  structs and to pass to C. SIMD layout became opt-in with `@simd`. Later release notes fix bugs from the split, in
  non-power-of-two vector loads and `float[<3>]` in aligned structs.

**Odin** gives plain arrays `[N]T` element-wise arithmetic.

- Swizzles: arrays of length up to 4 get `xyzw` and `rgba` swizzle fields.
- Comparisons: `==` on arrays gives one bool.
- `#simd[N]T`: needs a power of two and has no `.x` and no subscript. Lanes go through `simd.extract` and
  `simd.select`.
- `matrix[R,C]T`: column-major by default (`#row_major` switches it), indexed `m[r,c]`. `*` is the matrix product,
  an array times a matrix is a row vector, and a matrix times an array a column vector. A scalar acts as a scaled
  identity matrix, and `hadamard_product` is the element-wise product. Also `transpose` and `outer_product`. Casts
  between square sizes take the top-left part or pad with the identity.

**Zig** has `@Vector(n, T)`.

- Element types and lengths: bool, integer, float or pointer elements, any length.
- Operators: element-wise. Scalar broadcast is forbidden: a scalar must be written `@splat(x)`.
- Comparisons: give a bool vector, used with `@select`.
- Other operations: `@reduce`, `@shuffle`.
- Conversion: vectors convert to and from arrays, with an undefined byte layout.
- Swizzles: no syntax.

**GCC `vector_size`.**

- Lanes: the size must be a power-of-two multiple of the element size.
- Operators: element-wise without integer promotion. A scalar broadcasts only when it converts without loss.
- Comparisons: give a signed integer vector of the lane width, -1 or 0 per lane.
- Builtins: `__builtin_shuffle`, `__builtin_shufflevector` (gcc 12 and later) and `__builtin_convertvector`.
- `?:` on vectors works in C++ only.

**Clang** accepts `vector_size` and adds two extensions.

- `ext_vector_type(N)`, in OpenCL style:
    - Swizzles: `xyzw`, `rgba`, `s0`–`sF`, and `.lo`, `.hi`, `.even`, `.odd`. The sets may not be mixed, and a write
      swizzle may not repeat a component.
    - Size of 3 lanes: 16 bytes.
    - Also `__builtin_reduce_add` and the other reductions, and the `__builtin_elementwise_*` functions.
- `matrix_type(R,C)`: column-major without padding, indexed `m[r][c]`. `*` is the matrix product. There is no
  matrix-times-vector operator.

**HLSL** has `float3`, `float4x4` and `vector<T,N>`.

- Swizzles: `xyzw` and `rgba`, with write masks that may splat a scalar (`f.xzyw = pos.w`).
- Operators: `*` is element-wise even on matrices, and `mul()` is the product.
- Packing: uniforms are column-major by default, but constructors are row-major.
- HLSL 2021 limited `&&`, `||` and `?:` to scalars and added `and()`, `or()` and `select()` for vectors.

**GLSL** has `vec3`, `mat4` (written `matCxR`), and `bvec` for booleans.

- Matrices: column-major, indexed `m[col][row]`.
- Operators: `*` is the linear-algebra product whenever a matrix is involved, and `matrixCompMult` is element-wise.
- Construction: `vec4(v.xyz, 1.0)`. A single scalar fills every lane, or a matrix's diagonal.
- Swizzles: `xyzw`, `rgba`, `stpq`.
- Comparisons: `==` on vectors gives one bool, while `<` is scalar only. Vectors use `lessThan` and `equal`, which give
  `bvecN`, with `any` and `all`.

**Metal** has `float3` of 16 bytes and `packed_float3` of 12 (unverified against the MSL specification).

**ISPC** has `float<N>` of any length.

- Operators: component-wise, with broadcast.
- Comparisons: give `bool<N>`.
- Swizzles: read-only.

**Rust `std::simd`** (nightly) has `Simd<T, N>` with N from 1 to 64.

- Broadcast: `Simd::splat`.
- Comparisons: `simd_eq` and `simd_lt` give a `Mask` with `any()` and `all()`.
- Swizzles: `simd_swizzle!` by index.
- Arrays: `from_array` and `to_array`.

**glam** (Rust game math) has two vec3 types.

- vec3: `Vec3` of 12 bytes, the default, beside `Vec3A` of 16 bytes for SIMD, with conversions both ways.
- Matrices: `Mat4` is column-major with the matrix on the left, and `*` is the product.
- Points and directions: `transform_point3` (w = 1) and `transform_vector3` (w = 0) tell them apart.
- Comparisons: `cmplt` gives `BVec3`.
- Swizzles: methods (`v.xzy()`).

**GLM** follows GLSL, with swizzles off by default because they "massively increase" binary size and compile time.

**Mojo** has `SIMD[dtype, n]`, a power of two.

- Comparisons: `==` and `<` give one `Bool`. `==` means every lane is equal, and `!=` that any lane differs.
  `.eq()` and `.lt()` give lane vectors.

### 1.2 Comparison

| | 3 lanes and layout | `==` and `<` | Scalar broadcast | Swizzle | Matrix `*` | Matrix storage |
|---|---|---|---|---|---|---|
| C3 | yes, as an array (`@simd` opt-in) | bool vector (methods) | implicit | `xyzw` `rgba`, writable | none | none |
| Odin | arrays yes; `#simd` power of two | one bool | implicit | `xyzw` `rgba` up to 4 | product | column-major |
| Zig | any, layout undefined | bool vector | no, `@splat` | `@shuffle` only | none | none |
| GCC `vector_size` | no | integer mask -1/0 | when lossless | none | none | none |
| Clang `ext_vector_type` | yes, padded to 16 | integer mask | yes | `xyzw` `rgba` `sN` `hi` `lo` | product (`matrix_type`) | column-major |
| HLSL | yes | bool vector | yes | `xyzw` `rgba`, write masks | element-wise; `mul()` | column-major uniforms |
| GLSL | yes, padded in std140 | one bool; `lessThan` gives `bvec` | yes | `xyzw` `rgba` `stpq` | product | column-major |
| Metal | `float3` 16 bytes; `packed_float3` 12 | bool vector (unverified) | yes | `xyzw` `rgba` | product (unverified) | column-major (unverified) |
| ISPC | any | `bool<N>` | yes | read-only | none | none |
| Rust `Simd` | any up to 64 | `Mask` (methods) | `splat` | by index | none | none |
| glam | `Vec3` 12 bytes, `Vec3A` 16 | `BVec` (methods) | yes | methods | product | column-major |
| Mojo | power of two | one bool; `.lt()` gives a vector | yes | `shuffle` | none | none |

### 1.3 Where they disagree

1. **vec3's layout.**
    - Padded to 16 bytes: clang's `ext_vector_type`, OpenCL, Metal's `float3`, glam's `Vec3A`.
    - Packed to 12: glam's default `Vec3`, C3 since 0.7.7, GLM's default.
    - Not allowed: gcc, Odin's `#simd`, Mojo.
    
    Where both layouts exist they are two types, one for storage and one for computing.
2. **What `==` and `<` return.**
    - A lane mask or bool vector: C3, Zig, HLSL, ISPC, gcc, clang.
    - One bool, with named functions for lanes: GLSL, Mojo, Odin's arrays.
    - Methods only: Rust, glam.
3. **What represents a lane mask.** Integers of the lane width (gcc, OpenCL), bool vectors (Zig, ISPC, HLSL), or an
   opaque type (Rust, glam).
4. **Scalar broadcast.** Almost everyone has it. Zig and Rust forbid it, and gcc allows it only without loss.
5. **Swizzles.**
    - `xyzw` and `rgba` everywhere, never mixed. GLSL adds `stpq` and OpenCL adds index forms.
    - Writable in HLSL, GLSL, OpenCL and C3. Read-only in ISPC. None in Zig, Rust and gcc.
6. **`*` on matrices.** The product in GLSL, Odin, clang and glam. Element-wise in HLSL.
7. **Matrix order.** Storage is column-major almost everywhere. Indexing and constructor order differ: `m[col][row]` in
   GLSL, `m[r,c]` in Odin, `m[r][c]` in clang, and row-major constructors in HLSL.
8. **Vector `&&` and `||`.** HLSL 2021 removed them and Zig forbids them, because short-circuiting a vector has no
   clear meaning.

## 2. Probes of the C lowering

The compilers were gcc 13.3 and clang 18.1 with `-std=c2x`, which is Cove's `C_STANDARD_FLAG`. The strict probes added
`-pedantic-errors -Werror -Wall -Wextra`, as `tests/run.sh` does for generated C.

### 2.1 What the extension accepts

| C | gcc 13 | clang 18 |
|---|---|---|
| `typedef float V3 [[gnu::vector_size(12)]];` | error: 3 components, not a power of two | accepted, size and alignment 16 |
| `__builtin_shufflevector(v, v, 0, 1, 2)` | error: result must have a power-of-two length | a 3-lane vector |
| `v * 2.0f`, `v * 2`, `v * 2.0` on a float vector | accepted | accepted |
| `a < b` | `int` vector, -1 or 0 per lane | same |
| `if (a == b)` | error: vector where a scalar is required | error |
| `m ? a : b` on vectors | error in C | error in C |
| `&v[1]` | accepted | error: address of vector element |
| `v[i]` read and `v[1] = x` write | accepted | accepted |
| `__builtin_convertvector(i, V4)` | accepted | accepted |
| `bool` elements | rejected | rejected |
| pointer elements | accepted | rejected |
| `long double`, `_Float16`, `char`, `unsigned long` elements | accepted | accepted |

`[[gnu::vector_size(n)]]` and the code above pass `-pedantic-errors` in both compilers.

**ABI warnings.** A 32-byte vector passed or returned by value without AVX triggers gcc's warning "AVX vector argument
without AVX enabled changes the ABI" (`-Wpsabi`, on by default). This also happens for a `static inline` function at
`-O0`. Under the test suite's `-Werror` the build then fails. clang does not warn. 16-byte vectors are SSE2, part of
the x86-64 baseline, and are passed in `xmm` registers.

### 2.2 Code generated

The functions were compiled with `-O2`, and with `-O2 -mavx2 -mfma`. The table counts instructions, including `ret`
and gcc's `endbr64`.

```c
typedef float V4 [[gnu::vector_size(16)]];
typedef float V2 [[gnu::vector_size(8)]];
typedef struct { float x, y, z; } P3;
typedef struct { V4 c[4]; } M4;

V4 sw_shuf(V4 v) { return __builtin_shufflevector(v, v, 2, 1, 0, 3); }
V4 sw_lit(V4 v)  { return (V4){ v[2], v[1], v[0], v[3] }; }
void wmask(V4 *v, V2 w) { (*v)[0] = w[0]; (*v)[1] = w[1]; }          /* v.xy = w */
float dot3(V4 a, V4 b) { V4 m = a * b; return m[0] + m[1] + m[2]; }
V4 load3(const P3 *p) { return (V4){ p->x, p->y, p->z, 0 }; }
V4 mulv(const M4 *m, V4 v) {
    return m->c[0] * v[0] + m->c[1] * v[1] + m->c[2] * v[2] + m->c[3] * v[3];
}
V4 select_lt(V4 a, V4 b) {                                            /* a < b ? a : b per lane */
    typedef int I4 [[gnu::vector_size(16)]];
    I4 m = a < b;
    return (V4)((m & (I4)a) | (~m & (I4)b));
}
```

| Function | gcc `-O2` | clang `-O2` | gcc AVX2 | clang AVX2 |
|---|---|---|---|---|
| `sw_shuf` (builtin) | 4 | 3 | 4 | 3 |
| `sw_lit` (compound literal) | 4 | 3 | 4 | 3 |
| `wmask` | 4 (`movlps`) | 4 | 4 | 4 |
| `dot3` | 10 | 8 | 8 | 7 |
| `load3` | 8 | 6 | 7 | 6 |
| `mulv` | 17 | 16 | 14 | 10 |
| `select_lt` | 7 | 2 | 4 | 2 |

The compound literal and the builtin give the same instruction (`shufps $0xc6` in gcc), so a swizzle can lower to
element reads at no cost and without the power-of-two limit. clang recognises the bit select as `blendvps` or
`minps`; gcc keeps the `and`, `andn` and `or`.

### 2.3 Throughput

The benchmark multiplied 1,024 independent pairs of mat4s 20,000 times, and separately transformed 1,024 points by
one mat4 20,000 times. Each figure is one of three runs, which agreed within 10%.

```c
static inline V4 mulv(const M4 *m, V4 v) { return m->c[0]*v[0] + m->c[1]*v[1] + m->c[2]*v[2] + m->c[3]*v[3]; }
void batch_v(void) { for (int n = 0; n < K; n++) for (int i = 0; i < 4; i++) vr[n].c[i] = mulv(&va[n], vb[n].c[i]); }
void batch_a(void) {   /* float m[4][4], column-major, the obvious triple loop */
    for (int n = 0; n < K; n++) for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) {
        float s = 0;
        for (int k = 0; k < 4; k++) s += aa[n].m[k][j] * ab[n].m[i][k];
        ar[n].m[i][j] = s;
    }
}
void pts_p(const M4 *m) {   /* packed xyz storage, 4-lane compute */
    for (int n = 0; n < K; n++) {
        V4 v = mulv(m, (V4){ pp[n].x, pp[n].y, pp[n].z, 1 });
        pp[n] = (P3){ v[0], v[1], v[2] };
    }
}
```

| Configuration | mat4 × mat4, vector columns | mat4 × mat4, `float[4][4]` | point, padded `V4` | point, packed `{x, y, z}` |
|---|---|---|---|---|
| gcc `-O2` | 3.0 ns | 7.1 ns | 0.73 ns | 0.75 ns |
| gcc `-O3` | 3.2 ns | 3.5 ns | 0.76 ns | 0.76 ns |
| clang `-O2` | 3.1 ns | 6.1 ns | 0.75 ns | 0.75 ns |
| gcc `-O2 -march=x86-64-v3` | 2.3 ns | 4.5 ns | 0.49 ns | 0.48 ns |
| clang `-O2 -march=x86-64-v3` | 2.3 ns | 3.8 ns | 0.47 ns | 0.46 ns |

A release build of Cove uses `-O2`. At that level, vector columns are 1.6 to 2.4 times as fast as arrays. Packed vec3
storage costs nothing measurable when the math runs on 4-lane vectors.

A first benchmark chained each product into the next and passed the 64-byte structs by value. It ran at about 20 ns
per product in every configuration, bound by latency and stack traffic, and was dropped.

## 3. Cove today

The checks used the debug compiler at `bb3c2f7`.

- **Intrinsics work.** `import c "immintrin.h";` then `__m256 va = _mm256_loadu_ps(a);` compiles and runs, with
  `[[gnu::target("avx2")]]` on the function or `--cflag -mavx2`. `__m256` has unknown type, because
  `HeaderReader::convert` in `src/sema/c_headers.cpp` has no case for `CXType_Vector`. As a result,
  `twice<__m256>(a)` is rejected ("cannot be a type argument: Cove cannot see its type"), and `.` and must-use stop
  at such values.
- **A Cove `vector_size` typedef is half understood.** `typedef float V8f [[gnu::vector_size(32)]];` passes the
  attribute to C, but the frontend sees a `float`:
    - What works, because C sees the vector: plain calls, operators, subscripts, struct fields and multiple results.
    - What breaks: `twice<V8f>` prints a copy `main__twice__float` taking a `float`, and `impl V8f` becomes
      `impl float` (`main__float__first`). gcc rejects both. `float s = v + 1;` passes Cove and fails in gcc.
    - `__attribute__((vector_size(32)))` is not Cove syntax.
    
  `CLAUDE.md` lists this among the known gaps.
- **No kind exists for it.** `SemKind` in `src/sema/types.h` has `Unknown`, `Builtin`, `Nullptr`, `Pointer`, `Array`,
  `Function`, `Tag`, `Results` and `Param`.

## 4. Design questions for the plans

Each question has a recommendation, but the decisions are the user's.

### 4.1 Vectors (first plan)

1. **How a vector type is written.**
    - (a) Keep C's `[[gnu::vector_size(bytes)]]` typedef and make the frontend understand it.
    - (b) A Cove attribute counting lanes, `typedef float Vec3 [[vector(3)]];`, printed as `vector_size` with 3
      lanes rounded up to 4.
    - (c) A type syntax such as C3's `float[<3>]`.
    - (d) Built-in names such as HLSL's `float3`.
    
    Recommended: (a) for compatibility, since C code and headers use it, plus (b) as the Cove form. (b) allows 3
    lanes, reads as a lane count, needs no grammar change, and lets `std::math` define `Vec2`, `Vec3`, `Vec4`,
    `IVec4` and others as plain typedefs. (c) and (d) need new grammar, and (d) does not scale to SIMD widths
    (`uint8_t` × 32).
2. **vec3.**
    - Recommended: a 3-lane vector is a 4-lane vector in C. It is 16 bytes with alignment 16, as in clang, Metal and
      OpenCL, and the fourth lane is not observable in Cove (no swizzle, subscript or reduction reaches it).
    - Packed storage stays an ordinary `float[3]` or struct, converted by `std::math` functions, since section 2.3
      shows the conversion is free. This is glam's split with packed as the non-default.
3. **Comparisons.** C makes `a == b` a mask, so `if (a == b)` fails to compile.
    - (a) Keep C: every comparison gives the integer mask, with `any`, `all` and `select` in `std::math`.
    - (b) Like GLSL and Mojo: `==` and `!=` give one `bool` (all lanes equal, any lane different), and `<`, `<=`, `>`,
      `>=` give C's mask.
    - (c) Every comparison gives one bool, with lane comparisons as functions.
    
    Recommended: (b). It makes `if (pos == target)` work as game code expects, keeps SIMD's masks for the ordering
    operators, and lowers to a mask and a reduction. It is a departure from C's meaning in an extension C does not
    standardise. A mask's type is the integer vector of the same lane width and count, as in gcc.
4. **Scalar broadcast.** Recommended: C's rule as gcc applies it, where a scalar broadcasts when it converts without
   loss. The checker gives the result the vector type.
5. **Swizzles.** Recommended: `xyzw` and `rgba`, not mixed, 1 to 4 letters, on vectors of up to 4 lanes.
    - A read may repeat letters, and gives a scalar for one letter or a vector of that many lanes and the same element
      type (3 lanes padded).
    - A write may not repeat letters.
    - Lowering: a compound literal of element reads, and element stores for a write (section 2.2).
    - Lookup: a swizzle counts as a field in spec 3.4's lookup, so it comes before impl methods named alike.
    - Wider SIMD vectors use subscripts and `std::math` shuffles.
6. **Construction.** C's brace list already works: `(Vec4){ 1, 2, 3, 4 }`, with missing lanes zero. Recommended
   addition: a vector item inside a vector's brace list spreads its lanes, `(Vec4){ v.xyz, 1 }`, lowered to element
   reads. This is the GLSL constructor in C's syntax.
7. **Conversions.** In gcc and clang a cast between vectors of the same size reinterprets the bits; it does not
   convert the values. Recommended: keep C's cast meaning and add a `std::math` conversion for values, lowered to
   `__builtin_convertvector`. Generic over the target, it needs only the vector kind in generics (question 9).
8. **Methods and impls.** Recommended: spec 3.8's impls on built-in types extend to vector types, so that `std::math`
   writes `impl Vec3 { float length() const; Vec3 normalized() const; }` and a user calls `v.length()`.
    - Mangled form: `float_x4`, and `float_x3` for a 3-lane vector.
    - `std::ops` traits stay excluded, as for built-ins, since C defines the operators.
9. **Generics.** Recommended: a vector type is a valid type argument with its own mangled form, which fixes the copy
   named `…__float`. A bounded `T` meets `Add`, `Sub`, `Mul` and `Div` through C's operators for float and integer
   vectors. It does not meet `Eq` and `Ord` under question 3 (b), since a vector `==` would then mean something else
   than a struct's.
10. **Header vector types.** Recommended: libclang's `CXType_Vector` and `CXType_ExtVector` map to the same kind, so
    `__m256` and `__m128i` become known types that intrinsics use and type arguments accept.
11. **Element types and lane counts.**
    - Recommended elements: the integer types, `float`, `double`, and `_Float16` if wanted. `bool`, pointers and
      `long double` are excluded (section 2.1).
    - Lane counts: a power of two up to 64 bytes in total (AVX-512), plus 3. Each limit is a check in the attribute
      or the libclang mapping.
12. **The ABI warning.** Recommended: Cove adds `-Wno-psabi` for gcc. The warning concerns linking objects built
    with different flags, which one Cove build does not do, and without it any 32-byte vector by value breaks a
    `-Werror` build without AVX. The alternative is to document it and leave it to `cflags`.

### 4.2 Matrices (second plan)

The measurements favour lowering a matrix to a struct of column vectors, `struct { Vec4 c[4]; }`, emitted by Cove
with the product written out as `mulv` in section 2.3. The questions, for that plan:

1. Storage order. Column-major is the near-universal choice (GLSL, clang, Odin, glam, Vulkan and OpenGL conventions).
2. `*` between matrices and between a matrix and a vector: the product, as in GLSL, Odin and glam, or element-wise,
   as in HLSL.
3. Indexing: `m[col][row]` as in GLSL, which also gives `m[c]` as a column vector, or `m[r][c]` as written in math.
4. Sizes: 2×2 to 4×4 square only, or also non-square such as 3×4 for affine transforms.
5. Construction and identity: a scalar filling the diagonal, as in GLSL and Odin, or a `std::math` function.
6. Quaternions: a built-in type, or a `std::math` struct over `Vec4` with methods. The second needs no compiler
   support.

### 4.3 Out of scope

- Run-time dispatch by CPU feature (`target_clones`) and per-architecture source selection, which is the roadmap's
  open question on target files.
- Masked loads, gathers and scatters, which are intrinsics territory.
- Scalable vectors (SVE, RISC-V V), which `vector_size` does not express.

## Sources

- C3 vectors: https://c3-lang.org/language-common/vectors/; release notes:
  https://raw.githubusercontent.com/c3lang/c3c/master/releasenotes.md; issues
  https://github.com/c3lang/c3c/issues/2542 and https://github.com/c3lang/c3c/issues/2543
- Odin: https://odin-lang.org/docs/overview/
- Zig: https://ziglang.org/documentation/master/
- GCC vector extensions: https://gcc.gnu.org/onlinedocs/gcc/Vector-Extensions.html
- Clang language extensions: https://clang.llvm.org/docs/LanguageExtensions.html; matrix types:
  https://clang.llvm.org/docs/MatrixTypes.html
- OpenCL C 3.0: https://registry.khronos.org/OpenCL/specs/3.0-unified/html/OpenCL_C.html
- HLSL per-component math:
  https://learn.microsoft.com/en-us/windows/win32/direct3dhlsl/dx-graphics-hlsl-per-component-math; packing rules:
  https://learn.microsoft.com/en-us/windows/win32/direct3dhlsl/dx-graphics-hlsl-packing-rules; HLSL 2021:
  https://github.com/microsoft/DirectXShaderCompiler/wiki/HLSL-2021
- GLSL 4.60: https://registry.khronos.org/OpenGL/specs/gl/GLSLangSpec.4.60.html
- Metal `float3` and `packed_float3` (forum, unverified): https://developer.apple.com/forums/thread/64057
- ISPC short vectors: https://ispc.github.io/ispc.html
- Rust `std::simd`: https://doc.rust-lang.org/std/simd/struct.Simd.html and
  https://doc.rust-lang.org/std/simd/struct.Mask.html
- glam: https://docs.rs/glam/latest/glam/ and https://docs.rs/glam/latest/glam/f32/struct.Mat4.html
- GLM manual: https://github.com/g-truc/glm/blob/master/manual.md
- Mojo SIMD: https://mojolang.org/docs/stdlib/builtin/simd/SIMD
