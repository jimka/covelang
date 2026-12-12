# Type names and the C library

**Why.** `std::libc` is the C headers in one import, or in twelve topic modules by header. A few topics cost less to read than `std::libc`, but all twelve cost more, so a module that needs most of libc imports `std::libc`. Plan `cold-header-reads` measured the reads when the header cache misses (2026-11-19, libclang 18, WSL2 on 10 cores):

| Import | Time to read |
| --- | --- |
| `std::libc::io` | about 13 ms |
| `std::libc` | 37 ms |
| all twelve topic modules | 78 ms |

`std::types` gathers the type names, their limits and the common vector types in one import. Typedefs are transparent, so its `Vec4f` is the same type as a user's own or a header's `__m128`.

**Not chosen.**

- Short names such as `i32` and `u8`: they change no semantics, and they differ between targets: `i64` is `long` on Linux and `long long` on macOS. So they stay deferred (NOTES.md, "Fixed-width type names and a warning on C's integer types").
- The vector names in `std::simd` or `std::vector`: the module also holds the scalar types and limits, and `std::types` says what it holds.
