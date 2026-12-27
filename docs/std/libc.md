# std::libc

[The standard library](README.md)

`std::libc` is the C standard library: it imports `assert.h`, `ctype.h`, `errno.h`, `float.h`, `inttypes.h`,
`limits.h`, `math.h`, `stdarg.h`, `stddef.h`, `stdint.h`, `stdio.h`, `stdlib.h`, `string.h` and `time.h`, and links
`libm`. Write `import std::libc;` in each module that calls libc (the rules every module follows are on the
[index](README.md#rules-for-every-module)). `libc::name` reaches a libc name that a declaration of the importing
module hides, such as `libc::remove` (spec 2.5).

- Other C headers: `import c "h";` as before.
- The type names and their limits alone, with names for vector types: [`std::types`](types.md).
- `assert` follows `NDEBUG` on the C compiler's command line: a project's release build defines it there by default
  (`asserts`, [building programs](../build/projects.md#coveproject)), and `--cflag -DNDEBUG` does for any build. A failed
  `assert` in Cove code prints its place, the Cove function and the condition as written, then aborts: `v.at(0)` on an
  empty `SmallList` prints `.../std/list.cove:247: at: assertion failed: i < self._len` ([spec 7.4](../spec/7-4-lowering.md)).
- Cove compiles with `-D_DEFAULT_SOURCE`, so with glibc these headers also declare POSIX's additions, such as
  `stdio.h`'s `fileno` and `time.h`'s `clock_gettime`
  ([the compile commands](../build/compiling.md#the-compile-commands)). GNU's own, such as `memrchr`, need
  `--cflag -D_GNU_SOURCE`.

## Topics

`std::libc::<topic>` are the same headers by topic, for a module that needs only a few of them:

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

A topic gives every name its headers bring, also those they take from other headers: `std::libc::io` gives `size_t` and
`NULL` as well as `printf`. Its last segment qualifies them: `io::printf`, `string::strlen`, `errno::ENOENT`. Module
names live apart from C's names, so `errno = 0;`, `assert(x)`, `time(NULL)` and a local named `string` work as before.
Topics and `std::libc` may be imported together. When the importing file already binds a module of the topic's name,
import the topic under another: `import std::libc::io as cio;`.

- Cost: each topic is one more module. When the header cache misses, libclang reads each topic's headers
  on its own. `std::libc` reads its twelve topics' headers and then all of them together, so it costs more than the
  twelve topics imported directly: about 50 ms for `std::libc::io`, 260 ms for all twelve and 320 ms for `std::libc`
  (2026-12-26, libclang 20, WSL2 on 24 threads). A topic has no C file, so it adds no compile. `cove run` keeps the
  cache across runs, so only the first run pays. A few topics are lighter than `std::libc`.
- A topic imports no other module. `std::libc` imports the twelve topics and passes each on.

Hover, completion and the [API reference](../api/std/libc.md) show Cove's own text for every name these headers bring
under Cove's flags: C23's, POSIX's and glibc's additions, and the `E…` codes, each ending with what it follows: a C23
clause, a POSIX page, or the glibc or Linux header for their own names. The definition above the text shows the target's
values. A name that several headers declare, such as `size_t` or `INFINITY`, has its text in one topic, its home:
`stddef`, `stdint`, `stdlib`, `time`, `ctype`, `varargs` or `math`. A program that imports a topic but not that name's
home sees the header's comment for it instead; `std::libc` imports every home.

`std::libc` stays portable C: only C23's names are documented by plain doc statements, which fail where a header lacks a
name. Every other name, such as `fileno`, `clock_gettime` or `M_PI`, is documented in an `optional` one ([spec
2.8](../spec/2-modules.md#28-documenting-c-names)), so `std::libc` compiles on a C library that declares only C23's
names, as glibc does under `--cflag -U_DEFAULT_SOURCE`. So are the names that C23 itself makes optional: `FP_FAST_FMA`
and its kin, Annex H's `_FloatN` types and the `PRIB…` macros. The POSIX types that a [`std::posix`](posix.md) header
declares too, such as `pid_t`, `off_t`, `ssize_t`, `mode_t`, `sigset_t` and the `pthread_` types, have their text there.
So do the status macros and flags of `sys/wait.h`, such as `WIFEXITED` and `WNOHANG`. A program that imports `std::libc`
without the `std::posix` module that holds their text sees glibc's comment for them.
