# C standard library

`std::libc` imports the fourteen common headers, `std::libc::<topic>` one topic each; neither imports the other.

## Decisions

The C standard library: `std::libc` imports the fourteen common headers; `std::libc::<topic>` modules in `lib/std/libc/` import them by topic (`io` = `stdio.h`, `string`, `stdlib`, `math` with `libm`, `time`, `ctype`, `errno`, `assert`, `varargs` = `stdarg.h`, `stddef`, `stdint` = `stdint.h` + `inttypes.h`, `limits` = `limits.h` + `float.h`) and import no other module, and `std::libc` does not import them (user decision, 2026-11-18).

`std::posix::io` (the user's name, 2026-12-02) declared `fileno`, `flockfile` and `funlockfile` in Cove while `-std=c2x` hid them; it was removed when Cove began passing `-D_DEFAULT_SOURCE` (plan `default-source`, 2026-12-15), and `std::libc::io` gives them from `stdio.h`.
