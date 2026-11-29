# C standard library

`std::libc` imports the fourteen common headers, `std::libc::<topic>` one topic each; neither imports the other.

## Decisions

The C standard library: `std::libc` imports the fourteen common headers; `std::libc::<topic>` modules in `lib/std/libc/` import them by topic (`io` = `stdio.h`, `string`, `stdlib`, `math` with `libm`, `time`, `ctype`, `errno`, `assert`, `varargs` = `stdarg.h`, `stddef`, `stdint` = `stdint.h` + `inttypes.h`, `limits` = `limits.h` + `float.h`) and import no other module, and `std::libc` does not import them (user decision, 2026-11-18).
