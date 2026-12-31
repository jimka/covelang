# std::io

[The standard library](README.md)

`std::io` is files and the standard streams, as an API of its own over `stdio.h`. Its text is a [`Str`](string.md),
written with `fwrite` and its length (a `FileWriter` drains its buffer with `write(2)`,
[below](#buffered-writes-filewriter)), and so is a path ([Paths](#paths)); formats stay C strings. It passes on the
listed names: `import std::io;` gives `stdio.h`'s `FILE`, `stdin`, `stdout`, `stderr`, `EOF` and `size_t`, unqualified
and as `io::name`, `std::error`'s `Error` as `io::Error`, with its methods, `std::string`'s `Writer` as `io::Writer`,
the type `FileWriter`'s `writer()` returns, its `Str` as `io::Str`, the type `read_line` returns, and `std::io`'s own
names below as `io::name`: it imports
`std::libc::io { FILE, stdin, stdout, stderr, EOF, size_t, fileno, flockfile, funlockfile }` (the last three for
`FileWriter`'s drains), `std::error { Error }`, `std::string { Str, Writer, WriterFunctions }`, `std::slice { Slice }`
and, for `FileWriter`'s drains, `std::posix::unistd`, passing on none of its names; for [`poll`](#readiness-poll) and
`set_nonblocking`, it also imports `std::posix::fcntl`, `std::posix::poll` (as `cpoll`), `std::libc::stdint`,
`std::libc::stddef` and `std::time`, which pass on nothing either. It passes nine on
with `export { FILE, stdin, stdout, stderr, EOF, size_t, Error, Writer, Str };` (spec 2.2). The rest of `stdio.h`
stays in `std::libc::io` and `std::libc`.

```cove
// notes.cove
import std::io;

int main() {
    io::File *file, io::Error e = io::open_file("notes.txt", io::WRITE_NEW);    // fails if notes.txt exists

    if (e.failed()) {
        stderr.printf("notes.txt: %s\n", e.message());

        return 1;
    }

    file.printf("%d\n", 42);
    stdout.write_line("written");

    return file.close().failed();
}
```

[The `std::io` reference](../api/std/io.md) gives each name. `Error` is the last result of every function that can fail.

[The reference](../api/std/io.md#open_file) gives each function with the C function it calls.

Removing and renaming files by path are [std::fs](fs.md)'s `fs::remove` and `fs::rename`.

| Mode | `fopen` | Mode | `fopen` |
| --- | --- | --- | --- |
| `READ` | `"re"` | `READ_BINARY` | `"rbe"` |
| `WRITE` | `"we"` | `WRITE_BINARY` | `"wbe"` |
| `WRITE_NEW` | `"wxe"` | `WRITE_NEW_BINARY` | `"wbxe"` |
| `APPEND` | `"ae"` | `APPEND_BINARY` | `"abe"` |
| `READ_UPDATE` | `"r+e"` | `READ_UPDATE_BINARY` | `"r+be"` |
| `WRITE_UPDATE` | `"w+e"` | `WRITE_UPDATE_BINARY` | `"w+be"` |
| `WRITE_NEW_UPDATE` | `"w+xe"` | `WRITE_NEW_UPDATE_BINARY` | `"w+bxe"` |
| `APPEND_UPDATE` | `"a+e"` | `APPEND_UPDATE_BINARY` | `"a+be"` |

A `WRITE_NEW` mode makes a new file, and fails with `EEXIST` if the path exists. Use it where a file already there must
not be lost. A test of the path before the call is not enough, since another program can make the file between the two.
The caller tests the failure with `e.is(EEXIST, error::ERRNO)`.

Every mode ends in `e`, POSIX.1-2024's close-on-exec, which glibc and musl take: the stream's descriptor is closed
when the process runs another program, so a program it starts does not get the file. So is the
descriptor of `temp_file()`, which C's `tmpfile` leaves open there.

[The reference](../api/std/io.md#impl-File) gives each method of `io::File` with the C function it calls.

A multi-value call cannot be a condition (spec 6.4), so a read loop takes the results apart inside the loop:

```cove
// lines.cove
import std::io;
import std::string;

/**
 * Counts the newline characters in a file.
 *
 * Parameters:
 * - `path`: the file's path.
 *
 * Returns:
 * - `long`: the number of newline characters, also when the close fails; 0 when the open or a read fails.
 * - `io::Error`: the failure of the open, a read or the close, or success.
 */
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
            stderr.printf("%s: %s\n", argv[i], e.message());
            continue;
        }

        io::printf("%ld %s\n", lines, argv[i]);
    }

    return 0;
}
```

Text is a `Str`. A string literal converts to one where a `Str` is expected (spec 7.7), so `io::write_line("done")`
writes 4 bytes with `fwrite` and the newline with `fputc`; a `String` is written as `file.write(name)`, its view's
length known. A C string does not convert by itself: write `io::write_line(string::view(argv[i]))`, with
`import std::string;`, whose `strlen` is the one `fputs` paid inside. A `char *` passed where a `Str` is expected is an
error at the argument, `cannot convert 'char *' to 'struct Str'`, with a note naming `to_str()`. A `Str` holds its
length, so `io::write("a\0b")` writes all 3 bytes.

`read_line(buffer)` reads a line, as `fgets` does, into `buffer`, a `Slice<char>`, and returns it as a `Str` that views
`buffer`: at most `buffer.len - 1` bytes, up to and including a newline. An array converts to the slice, so
`char line[256];` is passed as `line`; a pointer and a size are `(Slice<char>){ p, n }`. A line read is never empty, so
an empty `Str` is the end of the file, or an error, which the `Error` tells apart. A line longer than the buffer comes
in pieces, the last ending in the newline:

| File holds | `buffer` | Results of successive calls |
| --- | --- | --- |
| `"first\nsecond"` | 16 bytes | `"first\n"`; `"second"`; `""` and success |
| `"0123456789\n"` | 8 bytes | `"0123456"`; `"789\n"`; `""` |
| `"a\0b\n"` | 16 bytes | `"a"`: the `Str` ends at the null byte; `""` |

`fgets` does not say how many bytes it read, so a null byte inside a line ends the `Str`; data that may hold one is
read with `read_bytes`. The length must be at least 2, which debug builds assert, since `fgets` reads nothing with a
smaller one and that would look like the end. `fgets` takes an `int`, so with a buffer larger than `INT_MAX` a call
reads at most `INT_MAX - 1` bytes.

```cove
// echo_lines.cove
import std::io;

int main() {
    char line[256];

    while (true) {
        io::Str got, io::Error e = stdin.read_line(line);

        if (got.len == 0) {
            return e.failed();
        }

        io::write(got);
    }
}
```

- Errors follow [std::error](error.md): every function that can fail returns its values, then an `io::Error`,
  `(Error){}` on success and on failure `errno`'s code in `error::ERRNO`, read only after the C call failed. A value
  beside a failed `Error` is what the C call returned (`NULL`, `EOF`, -1 or a short count). `e.message()`
  gives the text, and `import std::error;` the codes. `e.is_not_found()` tests for a missing file, and
  `import std::libc::errno;` gives the codes for other tests, such as `e.is(EACCES, error::ERRNO)`. A destructuring
  with `_`, `io::File *f, _ = …;`, drops the `Error` with no warning (spec 6.4).
- End of file is not an error: `read_byte`, `read_line` and `read_bytes` give `EOF`, an empty `Str` or a short count
  with a success `Error`. They call `ferror` only after the C call reported end of file or an error, so a normal read
  costs its C call and one compare. `read_exact` is the one read for which an early end of file is an error,
  `error::END_OF_FILE` in `error::STD`; the bytes read so far are in `buffer`, but their number is not returned.
- A stream's error indicator stays set until `clear_error()`, or a `rewind()` that moves. So once a read or write on a
  stream has failed, end of file on it is reported as an error, with whatever `errno` then holds. `flush()`, `close()`
  and `rewind()` give `error::EARLIER_FAILURE` in `error::STD` then, unless C's own call fails, whose `errno` they
  give. `rewind()` gives it once, as it then clears the indicator; when it cannot move, it clears nothing. Call
  `clear_error()` after handling an error to go on with the stream.
- A failed call always gives a failed `Error`: when the C call left `errno` at 0, which POSIX does not allow but C23
  does, the code is `error::UNKNOWN` in `error::STD` ([std::error](error.md)).
- Every function but the `printf`s and `open_file` is `inline` (spec 7.5), so a call costs its C call and one test of
  its result, plus `ferror` after an end of file or a failure, and in every `flush()`, `close()` and `rewind()`, which
  also calls `clearerr`, and a read of `errno` only after a failure. `[[inline]]` forces the inlining. `write` and
  `write_line` add a test of the text's length, which the C compiler drops for a literal, since `fwrite` does not take
  the null pointer an empty `Str` may hold (C23 7.1.4). `read_bytes` and `read_exact` test the slice's length for the
  same reason, which the C compiler drops for an array. `read_line` adds a `strlen` for the `Str`'s length. `write_line`
  is two calls, `fwrite` and `fputc`, so a line written by two threads at once may interleave between them, where `puts`
  wrote it in one. A caller that tests `e.failed()` right after a call gets the code it would write in C: at `-O1` and
  above, clang 20 compiles `file.flush()` followed by that test to `fflush(file)`, a compare with `EOF` and a test of
  `ferror(file)`. A `Mode` that is not one of the enumerators is undefined behaviour, as a bad mode string is for
  `fopen`. The `printf`s are variadic, so they stay ordinary functions and `[[inline]]` rejects them, as are
  `FileWriter`'s `flush`, `writer` and the slow path of its writes, and `open_file`, which keeps its path's buffer in
  its own frame ([Paths](#paths)). Each module that includes `std::io`'s header compiles more than 20 small
  `static inline` functions and `std::error`'s three, and at `-O0` emits a copy of each one it calls.
- `stdout.printf("%d\n", n)` lowers to `std__io__File__printf(stdout, "%d\n", n)`. The writes are `[[discardable]]`,
  so `io::printf(…);` drops its `Error` without a warning; keep it, `io::Error e = file.write(s);`, or check the
  `Error` of `flush()` or `close()`. Either reports a failure of any write since the stream was opened or last
  cleared, though not always the reason.
- The `printf`s return only an `Error`. `std::libc::io`'s `printf` and `fprintf` give the number of characters
  written, and its `feof` and `ferror` read the stream's indicators. `%s` takes a `Str` or a `String` as
  well as a C string, and stops at a zero byte inside it, which `write` writes. Formatting many lines is faster through
  [`Builder::printf`](fmt.md#builders-and-writers) and a `FileWriter`'s `write(b.as_str())`, which in
  [How std compares](../performance/results.md) takes about half of `fprintf`'s time a line.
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
  `[[gnu::format(printf, 2, 3)]] Error printf(const char *format, ...args)`. Cove checks every call against its
  format ([spec 7.6](../spec/7-6-named-variadic-parameters.md#formats)). Under a format in a variable, a `Str` is an
  error.
- `std::io` has no `import c` line. A header it needs comes through a `std::libc::<topic>` module, for the
  reason the topics import no other module ([std::libc](libc.md#topics)). It imports `std::error` for `Error`, so
  a program that imports `std::io` also holds `std::error`'s C file and, when the header cache misses, reads three
  more libc topics (`std::libc::stdint`, `errno` and `string`). It imports `std::string` for `Str` and `Writer`, so
  such a program also holds `std::string`'s C file.

## Descriptors: Fd

`io::Fd` is a file descriptor, which holds the descriptor plus one, so the zero `Fd`, `{}`, is no descriptor rather
than standard input. `io::Fd::from_raw(fd)` makes one of a C descriptor, and `fd.raw()` gives C's descriptor back, -1
for none, for a C call that takes one. [`fs::open`](fs.md#descriptors) and `fs::make_temp_file` make one, close-on-exec.

The code that opened a descriptor, or received one as a result, owns it and closes it once with `close()`, whose
`Error` it must use; the descriptor is closed either way, as on Linux. A function that takes an `Fd` borrows it.
`read_bytes` and `write` keep the rules of `File`'s methods of the same names. `File` has no `read_some` and no
`write_some`, which each make one system call:

| Method | What it does |
| --- | --- |
| `fd.read_bytes(buffer)` | reads until `buffer` is full or the end, and returns the count and an `Error` only for a read error: end of file is not one |
| `fd.read_some(buffer)` | one `read`, which may return fewer bytes than asked before the end, as a pipe or a socket gives what has arrived; 0 at end of file, which is not an error |
| `fd.write_some(text)` | one `write` system call, which may take fewer bytes than given on a pipe, socket or terminal with less room; returns the count it took, which must be used, and an `Error` |
| `fd.write(text)` | writes every byte or fails; its result may be dropped, as `File`'s writes' may |

`read_bytes` and `write` repeat a system call that returns fewer bytes than asked, and one that a signal
interrupts (`EINTR`). So a write to a regular file takes one system call. A read takes one too when the file holds
`buffer.len` bytes more, else a second that finds the end. `read_some` and `write_some` repeat only a call that a signal
interrupts.

The buffer to read into is a `Slice<char>`, on an `Fd` as on a `File`:

- A `char` array is passed as it is, and brings its length: `fd.read_bytes(block)`.
- A `List<char>` passes its `len()` bytes, not its capacity. Give it its length first with `resize`. An empty one reads
  nothing.
- A part of it is a sub-slice, with `import std::slice;`: `block[:n]` is its first `n` bytes, and `block[n:]` the rest.
- [`room_of`](../api/std/string.md#room_of) gives the memory of an array or a slice of any other type:
  `fd.read_bytes(room_of(packet))` for a `uint8_t packet[64]`, with `import std::string { room_of };`. The count
  returned is of bytes, not of elements.
- A `char` pointer and a size make a slice: `fd.read_bytes((Slice<char>){ p, n })`, with
  `import std::slice { Slice };`.

`File::read_exact` fills every element or fails, so it takes a slice of any type: `file.read_exact(numbers)` for an
`int numbers[3]`, and `file.read_exact((Slice<Point>){ &point, 1 })` for one object. It writes the bytes as they come.
Use it, and `room_of`, only for a type for which any bytes are a value, such as an integer or a struct of integers, or
for what `bytes_of` wrote from the same type. A `bool` or a pointer may hold bytes that are no value of its type.

An array of arrays, such as `int grid[2][3]`, converts to none of these slices, as an array is no type argument
([spec 8.3](../spec/8-generics.md#83-type-arguments)). Write the slice of its
innermost elements, `(Slice<int>){ &grid[0][0], 6 }`.

The bytes to write are a `Str`, on an `Fd` as on a `File`, and need not be text:

- A literal, a `Str` or a `String` is written as it is: `fd.write("ping")`.
- [`bytes_of`](../api/std/string.md#bytes_of) gives the bytes of an array or a slice of any type:
  `file.write(bytes_of(numbers))`, with `import std::string { bytes_of };`.
- A `char` pointer and a size make a `Str`: `fd.write((Str){ p, n })`. Do not write `p.to_str()` for bytes that may hold
  a null byte, since it stops at the first one. Cove's error for a `char` pointer where a `Str` is wanted suggests it.

Code written before `write` took all bytes called a method with a pointer and a size, which is gone. Cove's error for
that call on a `File` suggests `write_byte`, which writes one byte. Use `write`.

`fd.set_nonblocking(true)` makes the descriptor non-blocking: a read, write, accept or connect that would wait fails
with `EAGAIN` instead, which [`poll`](#readiness-poll) waits out. `false` makes it blocking again. It keeps the other
status flags, such as `O_APPEND`, at the cost of two `fcntl` calls, `F_GETFL` and `F_SETFL`, or one when the flag is
already as asked. On a non-blocking descriptor, a `write` that wrote part of its bytes and then meets `EAGAIN` says
nothing of how many went, so a non-blocking writer uses `write_some` and keeps the rest for later.

## Lines from a descriptor: LineReader

A connection or a pipe carries bytes and knows nothing of lines: one read may bring half a line, or three. An
`io::LineReader` splits what comes into lines, by the rules of `File::read_line`. It keeps the bytes past the line in an
array of the caller's, and allocates nothing:

```cove
char buffer[4096];
io::LineReader lines = io::LineReader::over(stream.fd, buffer);    // a net::TcpStream's descriptor, or any other
Str line, io::Error e = lines.read_line();
```

The line is a view of `buffer`, valid until the next call. It ends in its newline, so an empty `Str` is the end, or a
failure, which the `Error` tells apart. A line longer than the array comes in pieces:

| What comes | `buffer` | Results of successive calls |
| --- | --- | --- |
| `"milk\nbr"`, then `"ead\n"`, then the end | 4,096 bytes | `"milk\n"`; `"bread\n"`; `""` and success |
| `"eggs"`, then the end | 4,096 bytes | `"eggs"`; `""` |
| `"abcdefgh\n"` | 4 bytes | `"abcd"`; `"efgh"`; `"\n"` |
| `"a\0b\n"` | 4,096 bytes | `"a\0b\n"`: a null byte is a byte like any other, unlike in `File::read_line` |

`read_line` waits until a whole line has come. On a non-blocking descriptor it fails with `EAGAIN` instead, and keeps
what had come of the line for the next call. Read everything on the descriptor through its one reader, as bytes past the
line are in the array already. Writing is not affected: `stream.write("ok\n")` between two lines is as usual.

## Readiness: poll

`io::poll(entries, timeout)` waits until at least one descriptor of an array is ready, as C's `poll` does, and returns
the number of entries that found something, then an `Error`. The array is the caller's, so `poll` allocates nothing:
each `io::PollEntry` holds `fd`, an `io::Fd` it borrows, `asked`, the readiness to wait for, and `found`, which `poll`
writes. An entry is laid out as C's `struct pollfd`, and `poll` passes the array to the kernel as it is, changing each
`fd` to C's descriptor for the call and back after it. The zero entry, `{}`, watches nothing: `poll` skips it, with
`found` 0.

`asked` and `found` hold these constants, joined with `|`:

| Constant | C's flag | In `asked` | In `found` |
| --- | --- | --- | --- |
| `io::READABLE` | `POLLIN` | yes | data to read, a connection to accept, or the end of the stream |
| `io::WRITABLE` | `POLLOUT` | yes | a write would not wait; a non-blocking connect has finished |
| `io::PRIORITY` | `POLLPRI` | yes | urgent data, such as TCP's out-of-band byte |
| `io::ERROR` | `POLLERR` | no, always found | an error is pending, such as a refused connection, with `io::WRITABLE` or alone |
| `io::HANG_UP` | `POLLHUP` | no, always found | the peer closed, or a pipe's writers are gone |
| `io::NOT_OPEN` | `POLLNVAL` | no, always found | `fd` is not an open descriptor |

The timeout is a [`time::Duration`](time.md#durations), rounded up to whole milliseconds, so the wait is never shorter
than asked. Zero or less returns at once, as a deadline that has passed should; `time::FOREVER` waits until an entry is
ready. A timeout longer than C's `poll` takes, 24.8 days, waits again for the rest.

When a signal handler runs during the wait, `poll` returns 0 and `EINTR`, and does not wait again, so a program whose
handler sets a flag sees the flag at once; such a program polls in a loop and checks the flag each time. A signal
without a handler never makes `poll` return `EINTR`.

```cove
import std::io;
import std::time;

// Waits up to a second for either of two pipes' read ends; true when one has bytes or was closed.
bool either_ready(io::Fd a, io::Fd b) {
    io::PollEntry entries[2] = { { .fd = a, .asked = io::READABLE }, { .fd = b, .asked = io::READABLE } };
    io::size_t n, io::Error e = io::poll(entries, time::SECOND);

    return !e.failed() && n != 0;
}
```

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
// readable.cove
import std::io;
import std::posix::unistd;

/**
 * Whether the user who started the program may read a file.
 *
 * Parameters:
 * - `path`: the file's path.
 *
 * Returns:
 * - `bool`: true when the user may; false too for a path that `to_c_path` refuses.
 */
bool readable(io::Str path) {
    io::PathBuffer buffer;
    const char *c_path, io::Error e = io::to_c_path(path, &buffer);

    return !e.failed() && access(c_path, R_OK) == 0;
}

int main() {
    return readable("/") ? 0 : 1;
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

[The reference](../api/std/io.md#impl-FileWriter) gives each method of `io::FileWriter` with what it does and costs.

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
stream; the bytes in the buffer then are dropped. The stream's own `close` reports the stream's failures, not the
writer's. A failed `write(2)` is kept by the writer only and leaves the stream's error indicator, which `ferror` reads,
clear; a failed `fflush` of the stream, or `fwrite` to a stream with no descriptor, sets it, as stdio does.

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
[How std compares](../performance/results.md), a diagnostic line written as eight pieces through a `FileWriter` over
64 KiB takes about a quarter of the time of an `fwrite` per piece, and 0.99 to 1.02 times the time of Rust's
`BufWriter` in the release profile.
