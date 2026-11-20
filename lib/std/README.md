# The Cove standard library

Each `.cove` file here is a module named `std::<path>`: `lib/std/io.cove` is `std::io`, and `lib/std/libc/io.cove` is
`std::libc::io`, a module of its own beside `std::libc` (spec 2.6). `lib/` is the system directory, installed as
`<prefix>/lib/cove/`. `make` links `build/lib/cove` to it, so the compiler built in this repo finds these modules
without `COVE_HOME`. `std::io` is a readable API of its own over `stdio.h`, and containers wait for generics.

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
    on its own (about 13 ms for `std::libc::io`, 78 ms for all twelve, against 37 ms for `std::libc`). A topic
    has no C file, so it adds no compile. `cove run` keeps the cache across runs. A few topics are lighter
    than `std::libc`; for most of libc, import `std::libc`.
  - A topic imports no other module. A header that a module below already included gives its names to that
    module, so a topic importing another would stop exporting them (`std::libc::io` importing
    `std::libc::stddef` would lose `size_t` and `NULL`).

- **`std::io`**, files and the standard streams, as an API of its own over `stdio.h`. It passes on the listed names:
  `import std::io;` gives `stdio.h`'s `FILE`, `stdin`, `stdout`, `stderr`, `EOF` and `size_t`, unqualified and as
  `io::name`, with `export import std::libc::io { FILE, stdin, stdout, stderr, EOF, size_t };` (spec 2.2), and
  `std::io`'s own names below as `io::name`. The rest of `stdio.h` stays in `std::libc::io` and `std::libc`.

  ```
  import std::io;

  int main() {
      io::File *file = io::open_file("notes.txt", io::WRITE);

      if (file == nullptr) {
          return 1;
      }

      file.printf("%d\n", 42);
      stdout.write_line("written");

      return file.close() == EOF;
  }
  ```

  | Name | What it is |
  | --- | --- |
  | `io::File` | a stream: `typedef FILE File;`, the same type as `FILE` |
  | `FILE`, `stdin`, `stdout`, `stderr`, `EOF`, `size_t` | `stdio.h`'s own, passed on |
  | `io::Mode` | how `open_file` opens a file (below) |
  | `io::Origin` | where `seek` counts from: `io::FROM_START`, `io::FROM_CURRENT` or `io::FROM_END` |

  | Function | Calls | Returns | Result |
  | --- | --- | --- | --- |
  | `open_file(path, mode)` | `fopen` | the stream, or `NULL` | must use |
  | `temp_file()` | `tmpfile` | the stream, or `NULL` | must use |
  | `remove(path)` | `remove` | 0, or nonzero | must use |
  | `rename(old_path, new_path)` | `rename` | 0, or nonzero | must use |
  | `printf(format, ...)` | `vprintf` | the number of characters written, or a negative value | discardable |
  | `write(text)` | `fputs(text, stdout)` | non-negative, or `EOF` | discardable |
  | `write_line(text)` | `puts` | non-negative, or `EOF` | discardable |

  | Mode | `fopen` | Mode | `fopen` |
  | --- | --- | --- | --- |
  | `READ` | `"r"` | `READ_BINARY` | `"rb"` |
  | `WRITE` | `"w"` | `WRITE_BINARY` | `"wb"` |
  | `APPEND` | `"a"` | `APPEND_BINARY` | `"ab"` |
  | `READ_UPDATE` | `"r+"` | `READ_UPDATE_BINARY` | `"r+b"` |
  | `WRITE_UPDATE` | `"w+"` | `WRITE_UPDATE_BINARY` | `"w+b"` |
  | `APPEND_UPDATE` | `"a+"` | `APPEND_UPDATE_BINARY` | `"a+b"` |

  Methods of `io::File`:

  | Method | Calls | Returns | Result |
  | --- | --- | --- | --- |
  | `printf(format, ...)` | `vfprintf` | the number of characters written, or a negative value | discardable |
  | `write(text)` | `fputs` | non-negative, or `EOF` | discardable |
  | `write_line(text)` | `fputs`, then `fputc('\n')` | non-negative, or `EOF` | discardable |
  | `putc(c)` | `fputc` | `c`, or `EOF` | discardable |
  | `write_bytes(data, size)` | `fwrite(data, 1, size, file)` | the bytes written, fewer on error | discardable |
  | `getc()` | `fgetc` | the next character, or `EOF` | must use |
  | `read_line(buffer, size)` | `fgets` | `buffer`, or `NULL` at end of file or on error | must use |
  | `read_bytes(buffer, size)` | `fread(buffer, 1, size, file)` | bytes read, fewer at end of file or error | must use |
  | `seek(offset, origin)` | `fseek`, with `SEEK_SET`, `SEEK_CUR` or `SEEK_END` | 0, or nonzero | must use |
  | `tell()` | `ftell` | the position, or -1 | must use |
  | `rewind()` | `rewind` | nothing | |
  | `flush()` | `fflush` | 0, or `EOF` | must use |
  | `close()` | `fclose` | 0, or `EOF` | must use |
  | `eof()` | `feof` | `true` at end of file | must use |
  | `error()` | `ferror` | `true` after an error | must use |
  | `clear_error()` | `clearerr` | nothing | |

  - Errors are C's: a function returns what its C call returns, and `errno` says why (`import std::libc::errno;`).
    No wrapper checks, locks or allocates anything its C call does not.
  - Every function but the two `printf`s is `inline` (spec 7.5), so `stdout.write(s)` can cost what
    `fputs(s, stdout)` costs, and `[[inline]]` forces it. A constant mode costs nothing: at `-O1` and above, gcc 13 and
    clang 18 compile `io::open_file(path, io::READ)` to `fopen(path, "r")`. A `Mode` that is not one of the
    enumerators is undefined behaviour, as a bad mode string is for `fopen`. The `printf`s are variadic, so they stay
    ordinary functions and `[[inline]]` rejects them. Each module that includes `std::io`'s header compiles 21 small
    `static inline` functions, and at `-O0` emits a copy of each one it calls.
  - `stdout.printf("%d\n", n)` lowers to `std__io__File__printf(stdout, "%d\n", n)`. The writes are `[[discardable]]`
    because a stream remembers its errors: check `error()`, or the result of `flush()` or `close()`, where buffered
    output is written.
  - `std::io` passes on no other `stdio.h` name: `io::fopen` is an error, and Cove does not know a bare `printf`. It
    still compiles, as an unknown C name, because every header reaches the generated C (a known gap of the
    scaffold). Write `nullptr` for `NULL`.
  - The methods work on any `FILE *` in a module that imports `std::io` directly or through a re-export (spec 3.5),
    `stdout` and `stderr` included.
  - `std::io` and `std::libc::io` both bind `io`, so a file that needs more of `stdio.h` imports the topic under
    another name: `import std::libc::io as stdio;` gives `stdio::printf`, and `printf` unqualified.
  - The methods' names are taken on `FILE` in every program that contains `std::io`: another `impl FILE` there may
    not define a method of the same name (spec 3.2).
  - The `printf`s name their variable arguments and pass them to `vprintf` and `vfprintf` (spec 7.6), so a function
    that names its own forwards them with `io::printf(format, ...args)` or `file.printf(format, ...args)`. In the
    method's `gnu::format` the indexes count the hidden `self` as parameter 1:
    `[[gnu::format(printf, 2, 3)]] int printf(const char *format, ...args)`.
  - `std::io` has no `import c` line. A header it needs comes through a `std::libc::<topic>` module, for the
    reason the topics import no other module (above).
