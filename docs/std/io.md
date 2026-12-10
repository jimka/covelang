# std::io

[The standard library](README.md)

`std::io` is files and the standard streams, as an API of its own over `stdio.h`. Its text is a [`Str`](string.md),
written with `fwrite` and its length (a `FileWriter` drains its buffer with `write(2)`,
[below](#buffered-writes-filewriter)), and so is a path ([Paths](#paths)); formats stay C strings. It passes on the
listed names: `import std::io;` gives `stdio.h`'s `FILE`, `stdin`, `stdout`, `stderr`, `EOF` and `size_t`, unqualified
and as `io::name`, `std::error`'s `Error` as `io::Error`, with its methods, `std::string`'s `Writer` as `io::Writer`,
the type `FileWriter`'s `writer()` returns, its `Str` as `io::Str`, the type `read_line` returns, and `std::io`'s own
names below as `io::name`: it imports `std::libc::io { FILE, stdin, stdout, stderr, EOF, size_t }`,
`std::error { Error }`, `std::string { Str, Writer, WriterFunctions }`, `std::slice { Slice }` and, for
`FileWriter`'s drains, `std::posix::io` and `std::posix::unistd`, passing on none of their names, and passes nine on
with `export { FILE, stdin, stdout, stderr, EOF, size_t, Error, Writer, Str };` (spec 2.2). The rest of `stdio.h`
stays in `std::libc::io` and `std::libc`.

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
| `io::FileWriter` | a stream behind a buffer of the caller's and the `Writer` interface, which keeps the first failure of its writes ([below](#buffered-writes-filewriter)) |
| `io::Writer` | [std::string](string.md#writer)'s `Writer`, passed on: the type `FileWriter`'s `writer()` returns |
| `io::Str` | [std::string](string.md)'s `Str`, passed on: the text the writes take and `read_line` returns |
| `io::PathBuffer` | room for a path and its null byte on the caller's stack, which `to_c_path` fills ([Paths](#paths)) |
| `io::PATH_BUFFER_SIZE` | 4,096, the bytes in a `PathBuffer`: the longest path Linux takes, 4,095 bytes, and a null byte |

| Function | Calls | Returns | Result |
| --- | --- | --- | --- |
| `open_file(path, mode)` | `to_c_path` of the `Str` `path`, then `fopen`, close-on-exec | the stream and an `Error`; `NULL` on failure | must use |
| `temp_file()` | `tmpfile` | the stream and an `Error`; `NULL` on failure | must use |
| `to_c_path(path, buffer)` | `memchr` and `memcpy`: copies `path` and a null byte into `buffer` | the C string in `buffer` and an `Error`; `NULL` on failure | must use |
| `printf(format, ...)` | `vprintf` | an `Error` | discardable |
| `write(text)` | `stdout.write(text)`: `fwrite` of the `Str`'s bytes | an `Error` | discardable |
| `write_line(text)` | `stdout.write_line(text)`: `fwrite`, then `fputc('\n')` | an `Error` | discardable |

Removing and renaming files by path are [std::fs](fs.md)'s `fs::remove` and `fs::rename`.

| Mode | `fopen` | Mode | `fopen` |
| --- | --- | --- | --- |
| `READ` | `"re"` | `READ_BINARY` | `"rbe"` |
| `WRITE` | `"we"` | `WRITE_BINARY` | `"wbe"` |
| `APPEND` | `"ae"` | `APPEND_BINARY` | `"abe"` |
| `READ_UPDATE` | `"r+e"` | `READ_UPDATE_BINARY` | `"r+be"` |
| `WRITE_UPDATE` | `"w+e"` | `WRITE_UPDATE_BINARY` | `"w+be"` |
| `APPEND_UPDATE` | `"a+e"` | `APPEND_UPDATE_BINARY` | `"a+be"` |

Every mode ends in `e`, POSIX.1-2024's close-on-exec, which glibc and musl take: the stream's descriptor is closed
when the process runs another program, so a program it starts does not get the file. `temp_file()`'s stream is the
exception, since `tmpfile` cannot be asked for it.

Methods of `io::File`:

| Method | Calls | Returns | Result |
| --- | --- | --- | --- |
| `printf(format, ...)` | `vfprintf` | an `Error` | discardable |
| `write(text)` | `fwrite(text.data, 1, text.len, file)`, nothing for an empty text | an `Error` unless every byte is written | discardable |
| `write_line(text)` | `fwrite`, then `fputc('\n')` | an `Error` | discardable |
| `write_byte(c)` | `fputc` | an `Error` | discardable |
| `write_bytes(data, size)` | `fwrite(data, 1, size, file)` | an `Error` unless all `size` bytes are written | discardable |
| `read_byte()` | `fgetc`, and `ferror` after `EOF` | the next byte, or `EOF` at end of file or on an error, and an `Error` for the error | must use |
| `read_line(buffer, size)` | `fgets`, then `strlen`, or `ferror` after `NULL` | the line as a `Str` into `buffer`, empty at end of file or on an error, and an `Error` for the error | must use |
| `read_line_slice(buffer)` | as `read_line`, with the length of the caller's array, a `Slice<char>`: `f.read_line_slice(line)` | as `read_line` | must use |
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
import std::string;

/** The number of newline characters in the file at path. */
(long, io::Error) count_lines(io::Str path) {
    io::File *file, io::Error e = io::open_file(path, io::READ);

    if (e.failed()) {
        return 0, e;
    }

    long lines = 0;

    while (true) {
        int c, io::Error read = file.read_byte();    // end of file is EOF, not an error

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
        long lines, io::Error e = count_lines(argv[i].to_str());

        if (e.failed()) {
            stderr.printf("%s: %s\n", argv[i], error::message(e));
            continue;
        }

        io::printf("%ld %s\n", lines, argv[i]);
    }

    return 0;
}
```

Text is a `Str`. A string literal converts to one where a `Str` is expected (spec 7.7), so `io::write_line("done")`
writes 4 bytes with `fwrite` and the newline with `fputc`; a `String` is written as `file.write(name.as_str())`, its
length known. A C string does not convert by itself: write `io::write_line(string::view(argv[i]))`, with
`import std::string;`, whose `strlen` is the one `fputs` paid inside. A `char *` passed where a `Str` is expected is an
error at the argument, `cannot convert 'char *' to 'struct Str'`, with a note naming `to_str()`. A `Str` holds its
length, so `io::write("a\0b")` writes all 3 bytes.

`read_line(buffer, size)` reads a line, as `fgets` does, into `buffer`, an array of `size` bytes, and returns it as a
`Str` that views `buffer`: at most `size - 1` bytes, up to and including a newline. A line read is never empty, so an
empty `Str` is the end of the file, or an error, which the `Error` tells apart. A line longer than the buffer comes
in pieces, the last ending in the newline:

| File holds | `buffer` | Results of successive calls |
| --- | --- | --- |
| `"first\nsecond"` | 16 bytes | `"first\n"`; `"second"`; `""` and success |
| `"0123456789\n"` | 8 bytes | `"0123456"`; `"789\n"`; `""` |
| `"a\0b\n"` | 16 bytes | `"a"`: the `Str` ends at the null byte; `""` |

`fgets` does not say how many bytes it read, so a null byte inside a line ends the `Str`; data that may hold one is
read with `read_bytes`. `size` must be at least 2, which debug builds assert, since `fgets` reads nothing with a
smaller one and that would look like the end. `fgets` takes an `int`, so with a buffer larger than `INT_MAX` a call
reads at most `INT_MAX - 1` bytes.

```cove
// echo_lines.cove
import std::io;

int main() {
    char line[256];

    while (true) {
        io::Str got, io::Error e = stdin.read_line(line, sizeof line);

        if (got.len == 0) {
            return e.failed();
        }

        io::write(got);
    }
}
```

- Errors follow [std::error](error.md): every function that can fail returns its values, then an `io::Error`,
  `(Error){}` on success and on failure `errno`'s code in `error::ERRNO`, read only after the C call failed. A value
  beside a failed `Error` is what the C call returned (`NULL`, `EOF`, -1 or a short count). `import std::error;`
  gives `error::message(e)` and the codes, and `import std::libc::errno;` gives `ENOENT` and the others for
  `e.is(ENOENT, error::ERRNO)`. A destructuring with `_`, `io::File *f, _ = …;`, drops the `Error` with no warning
  (spec 6.4).
- End of file is not an error: `read_byte`, `read_line` and `read_bytes` give `EOF`, an empty `Str` or a short count
  with a success `Error`. They call `ferror` only after the C call reported end of file or an error, so a normal read
  costs its C call and one compare. `read_exact` is the one read for which an early end of file is an error,
  `error::END_OF_FILE` in `error::STD`; the bytes read so far are in `buffer`, but their number is not returned.
- A stream's error indicator stays set until `clear_error()` or `rewind()`, so once a read or write on a stream has
  failed, end of file on it is reported as an error, with whatever `errno` then holds. Call `clear_error()` after
  handling an error to go on reading.
- A failed call always gives a failed `Error`: when the C call left `errno` at 0, which POSIX does not allow but C23
  does, the code is `error::UNKNOWN` in `error::STD` ([std::error](error.md)).
- Every function but the `printf`s and `open_file` is `inline` (spec 7.5), so a call costs its C call and one test of
  its result, plus `ferror` only after an end of file or a failure and a read of `errno` only after a failure, and
  `[[inline]]` forces it. `write` and `write_line` add a test of the text's length, which the C compiler drops for a
  literal, since `fwrite` does not take the null pointer an empty `Str` may hold (C23 7.1.4); `read_line` adds a
  `strlen` for the `Str`'s length. `write_line` is two calls, `fwrite` and `fputc`, so a line written by two threads at
  once may interleave between them, where `puts` wrote it in one. A caller that tests `e.failed()` right after a call
  gets the code it would write in C: at `-O1` and above, clang 20 compiles `file.flush()` followed by that test to
  `fflush(file)` and a compare with `EOF`. A `Mode` that is not one of the enumerators is undefined behaviour, as a bad
  mode string is for `fopen`. The `printf`s are variadic, so they stay ordinary functions and `[[inline]]` rejects them,
  as are `FileWriter`'s `flush`, `writer` and the slow path of its writes, and `open_file`, which keeps its path's
  buffer in its own frame ([Paths](#paths)). Each module that includes `std::io`'s header compiles 22 small
  `static inline` functions and `std::error`'s three, and at `-O0` emits a copy of each one it calls.
- `stdout.printf("%d\n", n)` lowers to `std__io__File__printf(stdout, "%d\n", n)`. The writes are `[[discardable]]`,
  so `io::printf(…);` drops its `Error` without a warning; keep it, `io::Error e = file.write(s);`, or check the
  `Error` of `flush()` or `close()`, where buffered output is written.
- The `printf`s return only an `Error`. `std::libc::io`'s `printf` and `fprintf` give the number of characters
  written, and its `feof` and `ferror` read the stream's indicators. A `Str` goes into a format as `%.*s` with
  `(int)s.len, s.data ?? ""`. Formatting many lines is faster through
  [`Builder::printf`](fmt.md#builders-and-writers) and a `FileWriter`'s `write(b.as_str())`, which in
  [How std compares](../performance.md#results) takes about half of `fprintf`'s time a line.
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
  more libc topics (`std::libc::stdint`, `errno` and `string`). It imports `std::string` for `Str` and `Writer`, so
  such a program also holds `std::string`'s C file.

## Paths

A path is a `Str` of bytes, as the file system takes it: std never requires a path to be UTF-8 and never checks that it
is. A literal converts, as in `io::open_file("notes.txt", io::READ)`; a `String` is passed as `name.as_str()`, and a C
string such as `argv[1]` as `argv[1].to_str()`, whose `strlen` is the one `fopen` paid inside. A `char *` passed as a
path is an error at the argument, `cannot convert 'char *' to 'struct Str'`, with a note naming `to_str()`.

C needs a null byte after a path, which a `Str` does not hold, so a function that takes a path copies it with
`io::to_c_path` into an `io::PathBuffer`, 4,096 bytes on its own stack, and allocates nothing. Two paths fail before
any C call, the length tested first:

| Path | `Error` |
| --- | --- |
| `PATH_BUFFER_SIZE` (4,096) bytes or more | `ENAMETOOLONG` in `error::ERRNO`, which Linux itself gives such a path |
| one that holds a null byte, such as `"a\0b"` | `error::INVALID_PATH` in `error::STD`: C would read only `"a"` and name another file |

An empty path becomes `""`, which the system refuses with `ENOENT`. Only the view's bytes are copied, so
`(io::Str){ "notes.txt.bak", 9 }` opens `notes.txt`.

The copy is a `memchr` and a `memcpy` of the path's bytes: 5.6 to 6.4 ns on paths of 15 to 235 bytes, where the
cheapest system call that takes a path, a `stat` of a missing file, took 1,068 ns, and `fopen` with `fclose` 3,121,
in plan `std-path-conventions`'s measurements (2026-12-06, Ryzen 9 7900, WSL2). `open_file` is not `inline`, so the
buffer is in its frame rather than in every caller's.

Code that calls C with a path of its own does the same:

```cove
// exists.cove
import std::io;
import std::posix::unistd;

/** Whether a file exists at `path`; false too for a path that to_c_path refuses. */
bool exists(io::Str path) {
    io::PathBuffer buffer;
    const char *c_path, io::Error e = io::to_c_path(path, &buffer);

    return !e.failed() && access(c_path, F_OK) == 0;
}

int main() {
    return exists("/") ? 0 : 1;
}
```

## Buffered writes: FileWriter

`io::FileWriter` is a stream behind a buffer of the caller's: a write is copied into the buffer when it fits, one
compare and a `memcpy`, and the stream is written only when the buffer must drain, so a write that fits calls nothing in
stdio. A drain flushes the stream, so bytes written to it before come first, then writes the buffer to the stream's
descriptor with one `write(2)`, again only after a short write or `EINTR`, under the stream's lock, so another thread's
stdio call on the stream comes before or after it. One system call per buffer: `fwrite` through a buffered stream fills
the stream's own buffer first, and glibc's 4 KiB one made each drain of 64 KiB two calls and a copy. A stream with no
descriptor, such as `fmemopen`'s, takes the bytes by `fwrite`, then `fflush`. It also puts the stream behind
[`string::Writer`](string.md#writer), so code that writes to any `Writer` can write to a file, and keeps the first
failure of its writes, which a stream cannot: stdio keeps only an error indicator, not `errno`'s value, and tries later
writes again.

| Method | Does | Cost | Result |
| --- | --- | --- | --- |
| `io::FileWriter::make(file, buffer, size)` | a writer of `file` behind the `size` bytes at `buffer`, both of which must outlive it, with no failure yet; `make(file, nullptr, 0)` writes each text at once | inline; a 40-byte store | must use |
| `io::FileWriter::over(file, buffer)` | as `make`, with the length of the caller's array, a `Slice<char>`: `io::FileWriter::over(stdout, buffer)` | as `make` | must use |
| `w.write(text)` | copies `text` into the buffer when it fits; else writes the waiting bytes, then copies `text` into the emptied buffer, or writes it to the stream's descriptor when it is as long as the buffer or longer | inline; a compare and a `memcpy`, else a call of its out-of-line slow path | discardable |
| `w.write_byte(c)` | the byte `c`, as `write` | inline; a compare and a store | discardable |
| `w.flush()` | flushes the stream, then writes the waiting bytes to its descriptor | a call: `fflush` and `write` | must use |
| `w.writer()` | this writer behind the `Writer` interface: each write goes into the buffer, as `write` does | a call; returns two words; each write an indirect call | must use |
| `w.error()` | the first failure, `errno`'s `Error` from the C call that failed, or success | inline; a read | must use |

| Calls on `io::FileWriter w = io::FileWriter::make(file, buffer, 16);` | In `buffer` | Written to `file` |
| --- | --- | --- |
| `w.write("abc")` | `abc` | nothing |
| then `w.write("0123456789ABCDEFGH")`, 18 bytes | nothing | `abc`, then the 18 bytes, each by one `write` |
| then `w.write_byte('\n')` | `\n` | nothing more |
| then `w.flush()` | nothing | `fflush`, then `\n` |

Nothing flushes by itself: call `flush()` before closing the stream, before writing to it by other means, and before
its bytes must be seen. Bytes left in the buffer are lost, and bytes written to the stream directly while others wait
in the buffer come before them. A `FileWriter` over `stdout`, line-buffered on a terminal, shows nothing until it
flushes.

After a drain, the stream's own calls see the file as the descriptor left it: `ftell` counts the drained bytes, and
the next `fwrite` or `fseek` starts after them, as POSIX's rules for a stream and its descriptor give (POSIX.1-2024,
2.5.1).

```cove
// report.cove
import std::io;

int main() {
    char buffer[4096];
    io::FileWriter out = io::FileWriter::make(stdout, buffer, sizeof(buffer));

    for (int i = 0; i < 3; i++) {
        out.write("line ");
        out.write_byte((char)('0' + i));
        out.write_byte('\n');
    }

    return out.flush().failed();
}
```

It prints `line 0`, `line 1` and `line 2`. A failure is kept: once a write of the stream has failed, the writer keeps
its `Error`, and every later write, or `flush()`, writes nothing and returns it. A write that only fills the buffer
succeeds, so a failure of the stream shows at the write that drains the buffer, or at `flush()`, as with any buffered
stream; the bytes in the buffer then are dropped. The stream's own `close` still reports its errors. A failed `write(2)`
is kept by the writer only and leaves the stream's error indicator, which `ferror` reads, clear; a failed `fflush` of
the stream, or `fwrite` to a stream with no descriptor, sets it, as stdio does.

| Calls on a writer over a stream opened with `io::READ`, buffer of 16 | Result | `w.error()` |
| --- | --- | --- |
| `w.write("abc")` | success: the bytes wait in the buffer | success |
| then `w.flush()` | errno's `Error` (`EBADF`, from `write` on a descriptor opened for reading) | the same |
| then `w.write("d")` | the same `Error`; nothing written | the same |
| with buffer size 0, `w.write("abc")` | errno's `Error` at once | the same |

Through its `Writer`, numbers are written as text with `std::fmt`'s methods:

```cove
// sum.cove
import std::io;
import std::fmt;

int main() {
    char buffer[256];
    io::FileWriter fw = io::FileWriter::make(stdout, buffer, sizeof(buffer));
    io::Writer w = fw.writer();
    w.write("sum: ");
    w.write_int(40 + 2);
    w.write_byte('\n');

    return fw.flush().failed();
}
```

It prints `sum: 42`. `write_int` comes from [std::fmt](fmt.md#builders-and-writers). In
[How std compares](../performance.md#results), a diagnostic line written as eight pieces through a `FileWriter` over
64 KiB takes about a quarter of the time of an `fwrite` per piece, and 0.99 to 1.02 times the time of Rust's
`BufWriter` in the release profile.
