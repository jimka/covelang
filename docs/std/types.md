# std::types

[The standard library](README.md)

`std::types` is the basic type names and their limits. `std::types::integer` passes on the integer types of `stdint.h`
and `stddef.h` with their limits and those of `limits.h`, `std::types::floating` passes on `float.h`'s limits,
`std::types::vector` declares names for the common vector types ([spec 7.11](../spec/7-11-vector-types.md)), and
`std::types::matrix` one for each matrix shape ([spec 7.17](../spec/7-17-matrix-types.md)). `import std::types;` brings
all four, and each submodule may be imported alone. The C names are visible unqualified and as `types::INT32_MAX`; the
vector and matrix names are `types::Vec4f` and `types::Mat4f`, or unqualified through a list,
`import std::types { Vec4f, Mat4f };`. `int128_t` and `uint128_t` need no import
([spec 7.10](../spec/7-10-128-bit-integers.md)); for `inttypes.h`'s `PRId64` and its functions, import
`std::libc::stdint`. When the importing file already binds a module named `types`, import this one under another name:
`import std::types as basic;`.

```cove
// vectors.cove
import std::io;
import std::types;

int main() {
    types::Vec4f a = { 1, 2, 3, 4 };
    types::Vec4f b = a * 2 - 1;
    types::Vec4i below = b < 4;

    io::printf("b is %g %g %g %g, and %d of its lanes are below 4\n", (double)b.x, (double)b.y, (double)b.z,
               (double)b.w, -(below.x + below.y + below.z + below.w));

    io::printf("a Vec3f takes %zu bytes, a Vec32u8 %zu and a Mat3f %zu\n", sizeof(types::Vec3f),
               sizeof(types::Vec32u8), sizeof(types::Mat3f));

    io::printf("int32_t reaches %d, size_t %zu, and floats near 1 are %g apart\n", INT32_MAX, SIZE_MAX,
               (double)FLT_EPSILON);

    return 0;
}
```

It prints:

```console
b is 1 3 5 7, and 2 of its lanes are below 4
a Vec3f takes 16 bytes, a Vec32u8 32 and a Mat3f 48
int32_t reaches 2147483647, size_t 18446744073709551615, and floats near 1 are 1.19209e-07 apart
```

## std::types::integer

| Names | From |
| --- | --- |
| `int8_t`, `int16_t`, `int32_t`, `int64_t`, `uint8_t`, `uint16_t`, `uint32_t`, `uint64_t`, `intptr_t`, `uintptr_t`, `intmax_t`, `uintmax_t`; `size_t`, `ptrdiff_t`, `max_align_t`, `nullptr_t` | `stdint.h`; `stddef.h` |
| `INT8_MIN`, `INT16_MIN`, `INT32_MIN`, `INT64_MIN`, `INT8_MAX`, `INT16_MAX`, `INT32_MAX`, `INT64_MAX`, `UINT8_MAX`, `UINT16_MAX`, `UINT32_MAX`, `UINT64_MAX`, `INTPTR_MIN`, `INTPTR_MAX`, `UINTPTR_MAX`, `INTMAX_MIN`, `INTMAX_MAX`, `UINTMAX_MAX`, `PTRDIFF_MIN`, `PTRDIFF_MAX`, `SIZE_MAX` | `stdint.h` |
| `CHAR_BIT`, `CHAR_MIN`, `CHAR_MAX`, `SCHAR_MIN`, `SCHAR_MAX`, `UCHAR_MAX`, `SHRT_MIN`, `SHRT_MAX`, `USHRT_MAX`, `INT_MIN`, `INT_MAX`, `UINT_MAX`, `LONG_MIN`, `LONG_MAX`, `ULONG_MAX`, `LLONG_MIN`, `LLONG_MAX`, `ULLONG_MAX` | `limits.h` |

The least and fast types, the `*_WIDTH` and `INT64_C` macros and `inttypes.h` stay in
[`std::libc::stdint`](libc.md#topics).

## std::types::floating

`FLT_RADIX`, and for each of the prefixes `FLT_`, `DBL_` and `LDBL_` the limits `MANT_DIG`, `DIG`, `DECIMAL_DIG`,
`EPSILON`, `MIN`, `TRUE_MIN`, `MAX`, `MIN_EXP`, `MAX_EXP`, `MIN_10_EXP` and `MAX_10_EXP`, as in `FLT_EPSILON` and
`LDBL_MAX`. `long double` differs between targets (80-bit x87 on x86-64, 128-bit on aarch64 Linux), so the `LDBL_`
values do too. `INFINITY` and `NAN` come with `std::libc::math`.

## std::types::vector

| Family | Names | Lane type and count | Size |
| --- | --- | --- | --- |
| geometry, `float` | `Vec2f`, `Vec3f`, `Vec4f` | `float` × 2, 3, 4 | 8, 16, 16 |
| geometry, `double` | `Vec2d`, `Vec3d`, `Vec4d` | `double` × 2, 3, 4 | 16, 32, 32 |
| geometry, `int32_t` | `Vec2i`, `Vec3i`, `Vec4i` | `int32_t` × 2, 3, 4 | 8, 16, 16 |
| geometry, `uint32_t` | `Vec2u`, `Vec3u`, `Vec4u` | `uint32_t` × 2, 3, 4 | 8, 16, 16 |
| 16-byte SIMD | `Vec16u8`, `Vec16i8`, `Vec8u16`, `Vec8i16`, `Vec4u32`, `Vec4i32`, `Vec2u64`, `Vec2i64`, `Vec4f32`, `Vec2f64` | `uint8_t` × 16 … `double` × 2 | 16 |
| 32-byte SIMD | `Vec32u8`, `Vec32i8`, `Vec16u16`, `Vec16i16`, `Vec8u32`, `Vec8i32`, `Vec4u64`, `Vec4i64`, `Vec8f32`, `Vec4f64` | `uint8_t` × 32 … `double` × 4 | 32 |

A SIMD name is `Vec`, the lane count, then `u` unsigned, `i` signed or `f` floating and the lane width in bits, so
`Vec16u8` is 16 lanes of `uint8_t` and `Vec4f32` 4 of `float`. The geometry names are the short form for 2 to 4 lanes
of `float`, `double`, `int32_t` and `uint32_t`, and the lane types are `stdint.h`'s, so `int64_t` lanes are the same
type as a user's `int64_t` lanes on every target.

Typedefs are transparent ([spec 7.11](../spec/7-11-vector-types.md)), so a name is the same type as every vector of its
lane type and count: `Vec4f` is `Vec4f32`, `immintrin.h`'s `__m128` and a user's own `float<4>`, and `Vec2d` is
`Vec2f64`. They share impls and generic copies. `Vec3f` and `Vec4f` are two types, 3 lanes against 4.

`Vec2i`, `Vec3i` and `Vec4i` are the lane masks of `Vec2f`, `Vec3f` and `Vec4f` comparisons, and each signed SIMD name
the mask of its lane width and count: `types::Vec2i64 m = d < 2;` for a `Vec2f64 d`. A comparison of unsigned lanes gives
a signed mask too, so it takes a cast beside them: `(types::Vec4u32)(a < b) & a`. With clang, a mask of 8-byte or
1-byte lanes is a `long long` or `char` vector: it converts to `Vec2i64` or `Vec16i8` by value, but a pointer to one is
not a pointer to the other.

A 3-lane vector is stored as 4 lanes (`Vec3f` takes 16 bytes, `Vec3d` 32), so keep packed points in `float[3]` or a
struct ([spec 7.11](../spec/7-11-vector-types.md), Three lanes).

Without AVX in the C flags, the C compiler splits a 32-byte vector into two 16-byte registers.

The names have no methods of their own. Operators, swizzles and comparisons are the language's, and
[std::math](math.md) gives the types `dot`, `cross`, `normalize`, `length` and the rest.

## std::types::matrix

| Columns × rows | `float` | Size | `double` | Size |
| --- | --- | --- | --- | --- |
| 2 × 2 | `Mat2f` | 16 | `Mat2d` | 32 |
| 3 × 3 | `Mat3f` | 48 | `Mat3d` | 96 |
| 4 × 4 | `Mat4f` | 64 | `Mat4d` | 128 |
| 2 × 3 | `Mat2x3f` | 32 | `Mat2x3d` | 64 |
| 2 × 4 | `Mat2x4f` | 32 | `Mat2x4d` | 64 |
| 3 × 2 | `Mat3x2f` | 24 | `Mat3x2d` | 48 |
| 3 × 4 | `Mat3x4f` | 48 | `Mat3x4d` | 96 |
| 4 × 2 | `Mat4x2f` | 32 | `Mat4x2d` | 64 |
| 4 × 3 | `Mat4x3f` | 64 | `Mat4x3d` | 128 |

A name is `Mat`, the columns, then `x` and the rows when they differ, then `f` for `float` or `d` for `double`, so
`Mat3x4f` is `float<3,4>`: 3 columns of `float<4>`, as GLSL's `mat3x4`. A square matrix has the short form only,
`Mat2f`, not `Mat2x2f`.

Typedefs are transparent ([spec 7.17](../spec/7-17-matrix-types.md)), so a name is the same type as every matrix of its
shape: `Mat4f` is a user's own `float<4,4>`. They share impls and generic copies.

A 3-row column is stored as 4 lanes, so `Mat3f` takes 48 bytes where glm's and cglm's `mat3` take 36; keep packed
matrices in `float[3][3]` ([spec 7.17](../spec/7-17-matrix-types.md), Layout).

The names have no methods of their own. Products, columns and elements are the language's, and
[std::math](math.md) gives the square shapes `transpose`, `determinant`, `inverse`, the identity and the camera
matrices.

- Cost: the modules hold no code and add no C file. The four submodules have no header of their own. When the
  header cache misses, libclang reads the topics they import (`std::libc::stdint`, `stddef` and `limits`) once each, as
  [`std::libc`](libc.md) describes.
