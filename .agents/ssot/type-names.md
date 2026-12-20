# Type names

`std::types` re-exports `integer`, `floating`, `vector` and `matrix`; SIMD typedefs named `Vec16u8`, `Vec4f32`, matrices `Mat4f`, `Mat3x4f`; no short aliases such as `i32`.

## Decisions

Type names (user decisions, 2026-11-27): `std::types` (`lib/std/types.cove`) holds the basic type names and their limits, in std rather than `std::simd` or `std::vector`; it re-exports `std::types::integer`, `std::types::floating` and `std::types::vector` whole, so `import std::types;` brings every name; `integer` passes on the integer types of `stdint.h` and `stddef.h` (with `max_align_t` and `nullptr_t`) and the limits of `stdint.h` and `limits.h` by list from `std::libc::stdint`, `stddef` and `limits`, `floating` passes on `float.h`'s limits, and `vector` declares vector typedefs, the SIMD ones named `Vec<lanes><u|i|f><bits>` (`Vec16u8`, `Vec4f32`), in the scheme of the game names `Vec3f`, rather than `U8x16` or Neon's `Uint8x16`; no short aliases such as `i32` (NOTES.md's "Fixed-width type names and a warning on C's integer types" stays deferred).

Matrix names (user decisions, 2026-12-18): `std::types::matrix` names the 18 shapes of spec 7.17 in the style of the vector names: `Mat<C>x<R>f` and `Mat<C>x<R>d`, columns first as GLSL and `float<C,R>` (matrix-types, 2026-12-17), `Mat<N>f` for a square shape, the element suffix on every name (`Mat4f`, `Mat3x4f`, `Mat4d`). The vector names keep their short spelling (`Vec4f`, `Vec16u8`); spelled-out `Vector4f` and `Matrix4f` were considered and not taken, since Cove follows GLSL, glm and cglm, whose words are `vec`, `mat` and `quat`, and the short names keep SIMD-heavy std lines short.

## Plan choices

Plan choices, not the user's and open to change (`plans/implemented/std-types.md`): the module layout; no least or fast types, `*_WIDTH` or `INT64_C` macros; `LDBL_` limits included, `INFINITY` and `NAN` left to `math.h`; the 32 vector names, `Vec2f`…`Vec4u` (`float`, `double`, `int32_t`, `uint32_t`, 2 to 4 lanes) and the 16- and 32-byte SIMD sets `Vec16u8`…`Vec2f64` and `Vec32u8`…`Vec4f64`, with `stdint.h` lane types through a plain import of `std::libc::stdint`; existing std modules keep their libc topic imports.

Plan choices of `plans/implemented/matrix-type-names.md`, not the user's: the names in `std::types::matrix`, passed on by `std::types`, not in `std::math`; one name per shape, no `Mat2x2f`; `float` names before `double`, square shapes first.

Plan choice of `plans/implemented/vector-typedef-hover.md`, not the user's: each vector name's doc comment is a `/** … */` block above it, saying what the name is for, its bytes, its storage, its role as a lane mask, its register and the other name of the same type; the group comments stay as maintainers' notes.
