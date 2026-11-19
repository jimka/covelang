# The Cove standard library

Each `.cove` file here is a module named `std::<path>`: `lib/std/io.cove` is `std::io`, and `lib/std/libc/io.cove` is
`std::libc::io`, a module of its own beside `std::libc` (spec 2.6). `lib/` is the system directory, installed as
`<prefix>/lib/cove/`. `make` links `build/lib/cove` to it, so the compiler built in this repo finds these modules
without `COVE_HOME`. `std::io` adds Cove-shaped methods on top of libc, and containers wait for generics.

## Modules

- **`std::libc`**, the C standard library: imports `assert.h`, `ctype.h`, `errno.h`, `float.h`, `inttypes.h`,
  `limits.h`, `math.h`, `stdarg.h`, `stddef.h`, `stdint.h`, `stdio.h`, `stdlib.h`, `string.h` and `time.h`, and links
  `libm`. Write `import std::libc;` in each module that calls libc: C headers reach only direct importers (spec 2.2).
  `libc::name` reaches a libc name that a declaration of the importing module hides, such as `libc::remove` (spec
  2.5).
  - Other C headers: `import c "h";` as before.
  - `assert` follows `NDEBUG` as defined on the C compiler's command line (`--cflag -DNDEBUG`), not a `#define` in a
    `.cove` file, because the header is included through `cove_types.h` before the module's own lines.

- **`std::libc::<topic>`**, the same headers by topic, for a module that needs only a few of them:

  | Module | Headers |
  | --- | --- |
  | `std::libc::assert` | `assert.h` |
  | `std::libc::ctype` | `ctype.h` |
  | `std::libc::errno` | `errno.h` |
  | `std::libc::io` | `stdio.h` |
  | `std::libc::limits` | `limits.h`, `float.h` |
  | `std::libc::math` | `math.h`, and links `libm` |
  | `std::libc::stddef` | `stddef.h` |
  | `std::libc::stdint` | `stdint.h`, `inttypes.h` |
  | `std::libc::stdlib` | `stdlib.h` |
  | `std::libc::string` | `string.h` |
  | `std::libc::time` | `time.h` |
  | `std::libc::varargs` | `stdarg.h` |

  A topic gives every name its headers bring, also those they take from other headers: `std::libc::io` gives
  `size_t` and `NULL` as well as `printf`. Its last segment qualifies them: `io::printf`, `string::strlen`,
  `errno::ENOENT`. Module names live apart from C's names (spec 2.5), so `errno = 0;`, `assert(x)`,
  `time(NULL)` and a local named `string` work as before; a `time::name` inside the scope of a local named
  `time` prints as `name` and reaches the local (a known gap). Topics and `std::libc` may be imported
  together. When the importing file already binds a module of the topic's name, import the topic under
  another: `import std::libc::io as cio;`.
  - Cost: each topic is one more module. When the header cache misses, libclang reads each topic's headers
    on its own (about 14 ms for `std::libc::io`, 87 ms for all twelve, against 35 ms for `std::libc`), and a
    single-file build compiles one more, empty, C file per topic (all twelve: 0.31 s against 0.09 s). A few
    topics are lighter than `std::libc`; for most of libc, import `std::libc`.
  - A topic imports no other module. A header that a module below already included gives its names to that
    module, so a topic importing another would stop exporting them (`std::libc::io` importing
    `std::libc::stddef` would lose `size_t` and `NULL`).

- **`std::io`**, `stdio.h` with methods on `FILE`. It re-exports `std::libc::io` (spec 2.2), so `import std::io;`
  gives every name `stdio.h` brings, unqualified and as `io::name` (`io::printf`, `io::stdout`), and adds these
  methods to `FILE`:

  | Method | Calls | Returns | Result |
  | --- | --- | --- | --- |
  | `printf(format, ...)` | `vfprintf` | the number of characters written, or a negative value | discardable |
  | `write(text)` | `fputs` | non-negative, or `EOF` | discardable |
  | `write_line(text)` | `fputs`, then `fputc('\n')` | non-negative, or `EOF` | discardable |
  | `putc(c)` | `fputc` | `c`, or `EOF` | discardable |
  | `getc()` | `fgetc` | the next character, or `EOF` | must use |
  | `read_line(buffer, size)` | `fgets` | `buffer`, or `NULL` at end of file or on error | must use |
  | `flush()` | `fflush` | 0, or `EOF` | must use |
  | `close()` | `fclose` | 0, or `EOF` | must use |
  | `eof()` | `feof` | `true` at end of file | must use |
  | `error()` | `ferror` | `true` after an error | must use |

  Every method but `printf` is `inline` (spec 7.5), so `stdout.write(s)` can cost what `fputs(s, stdout)` costs, and
  `[[inline]] stdout.write(s);` forces it. `printf` is variadic, so it stays an ordinary function and `[[inline]]`
  rejects it. Each module that includes `std::io`'s header compiles nine small `static inline` functions, and at `-O0`
  emits a copy of each one it calls.

  `stdout.printf("%d\n", n)` lowers to `std__io__FILE__printf(stdout, "%d\n", n)`. The writes are
  `[[discardable]]` because a stream remembers its errors: check `error()`, or the result of `flush()` or
  `close()`, where buffered output is written.
  - The methods can be called in each module that imports `std::io` directly or through a re-export (spec 3.5).
  - Their names are taken on `FILE` in every program that contains `std::io`: another `impl FILE` there may not
    define a method of the same name (spec 3.2).
  - `std::io` and `std::libc::io` both bind `io`, so a file that needs both imports one under another name
    (`import std::libc::io as cio;`). It rarely needs to: `std::io` passes on all of `std::libc::io`.
  - A module that uses `va_list` imports `std::libc::varargs` or `std::libc`; `std::io` passes on only
    `stdio.h`.
  - `printf` names its variable arguments and passes them to `vfprintf` (spec 7.6), so a function that names
    its own forwards them with `stdout.printf(format, ...args)`. In `gnu::format` its indexes count the hidden
    `self` as parameter 1: `[[gnu::format(printf, 2, 3)]] int printf(const char *format, ...args)`.
  - `std::io` has no `import c` line. A header it needs comes through a `std::libc::<topic>` module, for the
    reason the topics import no other module (above).
