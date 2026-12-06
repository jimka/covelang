# std::io

[The standard library](README.md)

`std::io` is files and the standard streams, as an API of its own over `stdio.h`. It passes on the listed names:
`import std::io;` gives `stdio.h`'s `FILE`, `stdin`, `stdout`, `stderr`, `EOF` and `size_t`, unqualified and as
`io::name`, `std::error`'s `Error` as `io::Error`, with its methods, `std::string`'s `Writer` as `io::Writer`, the
type `FileWriter`'s `writer()` returns, and `std::io`'s own names below as `io::name`: it imports
`std::libc::io { FILE, stdin, stdout, stderr, EOF, size_t }`, `std::error { Error }` and
`std::string { Writer, WriterFunctions }`, and passes eight on with
`export { FILE, stdin, stdout, stderr, EOF, size_t, Error, Writer };` (spec 2.2). The rest of `stdio.h` stays in
`std::libc::io` and `std::libc`.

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
| `io::Error` | `std::error`'s `Error` ([std::error](error.md)), passed on: the last result of every function that can fail |
| `io::FileWriter` | a stream behind the `Writer` interface, which keeps the first failure of its writes ([below](#filewriter)) |
| `io::Writer` | [std::string](string.md#writer)'s `Writer`, passed on: the type `FileWriter`'s `writer()` returns |

| Function | Calls | Returns | Result |
| --- | --- | --- | --- |
| `open_file(path, mode)` | `fopen` | the stream and an `Error`; `NULL` on failure | must use |
| `temp_file()` | `tmpfile` | the stream and an `Error`; `NULL` on failure | must use |
| `remove(path)` | `remove` | an `Error` | must use |
| `rename(old_path, new_path)` | `rename` | an `Error` | must use |
| `printf(format, ...)` | `vprintf` | an `Error` | discardable |
| `write(text)` | `fputs(text, stdout)` | an `Error` | discardable |
| `write_line(text)` | `puts` | an `Error` | discardable |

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
| `printf(format, ...)` | `vfprintf` | an `Error` | discardable |
| `write(text)` | `fputs` | an `Error` | discardable |
| `write_line(text)` | `fputs`, then `fputc('\n')` | an `Error` | discardable |
| `putc(c)` | `fputc` | an `Error` | discardable |
| `write_bytes(data, size)` | `fwrite(data, 1, size, file)` | an `Error` unless all `size` bytes are written | discardable |
| `getc()` | `fgetc`, and `ferror` after `EOF` | the next character, or `EOF` at end of file or on an error, and an `Error` for the error | must use |
| `read_line(buffer, size)` | `fgets`, and `ferror` after `NULL` | `buffer`, or `NULL` at end of file or on an error, and an `Error` for the error | must use |
| `read_bytes(buffer, size)` | `fread(buffer, 1, size, file)`, and `ferror` after a short count | the bytes read, fewer at end of file or on an error, and an `Error` for the error | must use |
| `read_exact(buffer, size)` | `fread(buffer, 1, size, file)`, and `ferror` after a short count | an `Error`: `error::END_OF_FILE` in `error::STD` if the file ends first | must use |
| `seek(offset, origin)` | `fseek`, with `SEEK_SET`, `SEEK_CUR` or `SEEK_END` | an `Error` | must use |
| `tell()` | `ftell` | the position and an `Error`; -1 on failure | must use |
| `rewind()` | `rewind` | nothing | |
| `flush()` | `fflush` | an `Error` | must use |
| `close()` | `fclose` | an `Error`; the stream is closed either way | must use |
| `clear_error()` | `clearerr` | nothing | |

A multi-value call cannot be a condition (spec 6.4), so a read loop takes the results apart inside the loop:

```cove
// lines.cove
import std::io;
import std::error;

/** The number of newline characters in the file at path. */
(long, io::Error) count_lines(const char *path) {
    io::File *file, io::Error e = io::open_file(path, io::READ);

    if (e.failed()) {
        return 0, e;
    }

    long lines = 0;

    while (true) {
        int c, io::Error read = file.getc();    // end of file is EOF, not an error

        if (read.failed()) {
            (void)file.close();
            return 0, read;
        }

        if (c == EOF) {
            return lines, file.close();
        }

        lines += c == '\n';
    }
}

int main(int argc, char **argv) {
    for (int i = 1; i < argc; i++) {
        long lines, io::Error e = count_lines(argv[i]);

        if (e.failed()) {
            stderr.printf("%s: %s\n", argv[i], error::message(e));
            continue;
        }

        io::printf("%ld %s\n", lines, argv[i]);
    }

    return 0;
}
```

- Errors follow [std::error](error.md): every function that can fail returns its values, then an `io::Error`,
  `(Error){}` on success and on failure `errno`'s code in `error::ERRNO`, read only after the C call failed. A value
  beside a failed `Error` is what the C call returned (`NULL`, `EOF`, -1 or a short count). `import std::error;`
  gives `error::message(e)` and the codes, and `import std::libc::errno;` gives `ENOENT` and the others for
  `e.is(ENOENT, error::ERRNO)`. A destructuring with `_`, `io::File *f, _ = …;`, drops the `Error` with no warning
  (spec 6.4).
- End of file is not an error: `getc`, `read_line` and `read_bytes` give `EOF`, `NULL` or a short count with a
  success `Error`. They call `ferror` only after the C call reported end of file or an error, so a normal read costs
  its C call and one compare. `read_exact` is the one read for which an early end of file is an error,
  `error::END_OF_FILE` in `error::STD`; the bytes read so far are in `buffer`, but their number is not returned.
- A stream's error indicator stays set until `clear_error()` or `rewind()`, so once a read or write on a stream has
  failed, end of file on it is reported as an error, with whatever `errno` then holds. Call `clear_error()` after
  handling an error to go on reading.
- A failed call always gives a failed `Error`: when the C call left `errno` at 0, which POSIX does not allow but C23
  does, the code is `error::UNKNOWN` in `error::STD` ([std::error](error.md)).
- Every function but the two `printf`s is `inline` (spec 7.5), so a call costs its C call and one test of its result,
  plus `ferror` only after an end of file or a failure and a read of `errno` only after a failure, and `[[inline]]`
  forces it. A caller that tests `e.failed()` right after a call gets the code it would write in C: at `-O1` and above,
  gcc 13 and clang 18 compile `io::open_file(path, io::READ)` followed by that test to `fopen(path, "r")` and a null
  test. A `Mode` that is not one of the enumerators is undefined behaviour, as a bad mode string is for `fopen`. The
  `printf`s are variadic, so they stay ordinary functions and `[[inline]]` rejects them. Each module that includes
  `std::io`'s header compiles 20 small `static inline` functions and `std::error`'s three, and at `-O0` emits a copy of
  each one it calls.
- `stdout.printf("%d\n", n)` lowers to `std__io__File__printf(stdout, "%d\n", n)`. The writes are `[[discardable]]`,
  so `io::printf(…);` drops its `Error` without a warning; keep it, `io::Error e = file.write(s);`, or check the
  `Error` of `flush()` or `close()`, where buffered output is written.
- The `printf`s return only an `Error`. `std::libc::io`'s `printf` and `fprintf` give the number of characters
  written, and its `feof` and `ferror` read the stream's indicators.
- `std::io` passes on no other `stdio.h` name: `io::fopen` is an error, and a bare `printf`, which the module's C
  holds through `std::io`, works with a warning that names `std::libc::io` to import. Write `nullptr` for `NULL`.
- The methods work on any `FILE *` in a module that imports `std::io` directly or through a module that passes it
  on (spec 3.5), `stdout` and `stderr` included.
- `std::io` and `std::libc::io` both bind `io`, so a file that needs more of `stdio.h` imports the topic under
  another name: `import std::libc::io as stdio;` gives `stdio::printf`, and `printf` unqualified.
- The methods' names are taken on `FILE` in every program that contains `std::io`: another `impl FILE` there may
  not define a method of the same name (spec 3.2).
- The `printf`s name their variable arguments and pass them to `vprintf` and `vfprintf` (spec 7.6), so a function
  that names its own forwards them with `io::printf(format, ...args)` or `file.printf(format, ...args)`. In the
  method's `gnu::format` the indexes count the hidden `self` as parameter 1:
  `[[gnu::format(printf, 2, 3)]] Error printf(const char *format, ...args)`.
- `std::io` has no `import c` line. A header it needs comes through a `std::libc::<topic>` module, for the
  reason the topics import no other module ([std::libc](libc.md#topics)). It imports `std::error` for `Error`, so
  a program that imports `std::io` also holds `std::error`'s C file and, when the header cache misses, reads three
  more libc topics (`std::libc::stdint`, `errno` and `string`). It imports `std::string` for `Writer`, so such a
  program also holds `std::string`'s C file.

## FileWriter

`io::FileWriter` puts a stream behind [`string::Writer`](string.md#writer), so code that writes to any `Writer` can
write to a file. It keeps the first failure of its writes, which a stream cannot: stdio keeps only an error indicator,
not `errno`'s value, and tries later writes again. `FileWriter::make(file)` makes one over a stream that must outlive
it, `fw.writer()` hands out its `Writer`, and `fw.error()` gives the failure.

| Method | Does | Cost | Result |
| --- | --- | --- | --- |
| `io::FileWriter::make(file)` | a writer of `file`, with no failure yet | inline; a 16-byte store | must use |
| `fw.writer()` | this writer behind the `Writer` interface: each write is an `fwrite` of its bytes, unless a failure is kept, and returns the first failure | a call; returns two words; each write an indirect call and `fwrite` | must use |
| `fw.error()` | the first failure, `errno`'s `Error` from the first write the stream took short, or success | inline; a read | must use |

```cove
// sum.cove
import std::io;
import std::fmt;

int main() {
    io::FileWriter fw = io::FileWriter::make(stdout);
    io::Writer w = fw.writer();
    w.write("sum: ");
    w.write_int(40 + 2);
    w.write_byte('\n');

    return fw.error().failed() || stdout.flush().failed();
}
```

It prints `sum: 42`. The writes are buffered by the stream as any `fwrite` is: `flush()` and `close()` stay the
caller's, and report their own errors, as without a `FileWriter`. `write_int` comes from
[std::fmt](fmt.md#builders-and-writers).
