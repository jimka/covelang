# std::io

[The standard library](README.md)

`std::io` is files and the standard streams, as an API of its own over `stdio.h`. It passes on the listed names:
`import std::io;` gives `stdio.h`'s `FILE`, `stdin`, `stdout`, `stderr`, `EOF` and `size_t`, unqualified and as
`io::name`, with `export import std::libc::io { FILE, stdin, stdout, stderr, EOF, size_t };` (spec 2.2), and
`std::io`'s own names below as `io::name`. The rest of `stdio.h` stays in `std::libc::io` and `std::libc`.

```cove
// notes.cove
import std::io;
import std::error;

int main() {
    io::File *file, io::Error e = io::open_file("notes.txt", io::WRITE);

    if (e.failed()) {
        stderr.printf("notes.txt: %s\n", error::message(e));
        return 1;
    }

    file.printf("%d\n", 42);
    stdout.write_line("written");

    return file.close().failed();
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
  reason the topics import no other module ([std::libc](libc.md#topics)).
