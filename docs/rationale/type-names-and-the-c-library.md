# Type names and the C library

**Why.** `std::libc` is the C headers in one import, or in twelve topic modules by header. `std::libc` imports the twelve topics and passes each on, so each C name's documentation is written once, in its topic. A few topics cost less to read than `std::libc`, and so do all twelve imported directly, since `std::libc` reads their headers once more together. These are the reads when the header cache misses, measured on 2026-12-15 with libclang 20 on WSL2 with 24 threads, cold `cove emit` minus warm:

| Import | Time to read |
| --- | --- |
| `std::libc::io` | about 33 ms |
| `std::libc` | about 350 ms |
| all twelve topic modules | about 270 ms |

`std::types` gathers the type names, their limits, the common vector types and the matrix shapes in one import. Typedefs are transparent, so its `Vec4f` is the same type as a user's own or a header's `__m128`, and its `Mat4f` the same type as a user's `float<4,4>`.

**Not chosen.**

- Short names such as `i32` and `u8`: they change no semantics, and they differ between targets: `i64` is `long` on Linux and `long long` on macOS. So they stay deferred (NOTES.md, "Fixed-width type names and a warning on C's integer types").
- The vector names in `std::simd` or `std::vector`: the module also holds the scalar types and limits, and `std::types` says what it holds.
- Spelled-out names, `Vector4f` and `Matrix4f`: Cove's vector and matrix notation is GLSL's, and GLSL, glm and cglm say `vec` and `mat`; the short names also keep std's SIMD lines short.
- The matrix names in `std::math`: they are type names, as the vector names are, and `std::math` imports them.
- `Mat4` without the element suffix for `float`: every name says its element type, as `Vec4f` does.
