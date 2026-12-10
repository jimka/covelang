# C standard library

`std::libc` imports the fourteen common headers, `std::libc::<topic>` one topic each; neither imports the other.

## Decisions

The C standard library: `std::libc` imports the fourteen common headers; `std::libc::<topic>` modules in `lib/std/libc/` import them by topic (`io` = `stdio.h`, `string`, `stdlib`, `math` with `libm`, `time`, `ctype`, `errno`, `assert`, `varargs` = `stdarg.h`, `stddef`, `stdint` = `stdint.h` + `inttypes.h`, `limits` = `limits.h` + `float.h`) and import no other module, and `std::libc` does not import them (user decision, 2026-11-18).

`std::posix::io`, mirroring `std::libc::io`, is the module for POSIX's additions to `stdio.h` that `-std=c2x` hides, `fileno`, then `flockfile` and `funlockfile` (the name: user decision, 2026-12-02; the two lock functions: plan `std-filewriter-drain`, 2026-12-09). Plan choices of `plans/implemented/exactness-fixes.md`, not the user's and open to change: each addition is declared in Cove with POSIX's signature, the coordinator's choice, rather than reached through a feature-test macro, which a `stdio.h` included earlier by another module would defeat; each declaration takes its C name by `[[export("<name>")]]`; and the module passes nothing on, so its importers import `std::libc::io` for the streams.
