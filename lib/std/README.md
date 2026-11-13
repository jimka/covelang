# The Cove standard library

Each `.cove` file here is a module named `std::<path>`: `lib/std/io.cove` is `std::io` (spec 2.6). `lib/` is the
system directory, installed as `<prefix>/lib/cove/`. `make` links `build/lib/cove` to it, so the compiler built in
this repo finds these modules without `COVE_HOME`. Later modules add Cove-shaped APIs on top of libc under their own
names (`std::io`), and containers wait for generics.

## Modules

- **`std::libc`**, the C standard library: imports `assert.h`, `ctype.h`, `errno.h`, `float.h`, `inttypes.h`,
  `limits.h`, `math.h`, `stdarg.h`, `stddef.h`, `stdint.h`, `stdio.h`, `stdlib.h`, `string.h` and `time.h`, and links
  `libm`. Write `import std::libc;` in each module that calls libc: C headers reach only direct importers (spec 2.2).
  - Other C headers: `import c "h";` as before.
  - Not parsed yet: macros that take a type (`va_arg`, `offsetof`) and macros between string literals (`PRId64`).
    Meanwhile use the `vprintf`-style functions instead of `va_arg`, and casts to `long long` printed with `%lld`
    instead of `PRId64`. `offsetof` has no workaround yet.
  - `assert` follows `NDEBUG` as defined on the C compiler's command line (`--cflag -DNDEBUG`), not a `#define` in a
    `.cove` file, because the header is included through `cove_types.h` before the module's own lines.
