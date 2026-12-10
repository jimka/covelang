---
depends-on: [std-string-builder]
---

# std::io Takes Str — Implementation Plan

## Overview

`std::io`'s text moves from C strings to `Str`. `io::write`, `io::write_line`, `File::write` and `File::write_line` take a `Str` and call `fwrite` with its length, where today they take `const char *` and call `fputs` and `puts` ([lib/std/io.cove:88-123](lib/std/io.cove#L88)). `File::read_line` returns the line as a `Str` and takes a `size_t` size. `putc` and `getc` are renamed `write_byte` and `read_byte`. `printf` keeps C's format and `vfprintf`. File names stay `const char *` for plan std-path-conventions.

Many small writes get a fast path. `io::FileWriter`, which plan std-string-builder adds as `{ File *, Error }` behind `string::Writer`, gains a buffer in an array the caller gives, as Rust's `BufWriter` and Zig's `File.Writer` keep one. Its `write(Str)` is a compare and a `memcpy`. In the prototype, a diagnostic line written as 8 pieces took 11.75 ns through it, against 12.00 for Rust's `BufWriter::write_all`, 46.28 for `File::write(Str)` and 48.98 for today's `fputs`. `make bench-compare` gets four comparisons that hold these figures ([Addendum: Prototype](#addendum-prototype)).

**Budget (hard):** 90 lines of code in `lib/std` (lines `git diff --numstat` adds that are not blank and not only a comment, brace-only lines included), 200 with comments and blank lines. The estimate is 82, all in `io.cove` ([Addendum: Size estimate](#addendum-size-estimate)). Tests, `bench/compare/` (about 300 lines across Cove, C++ and Rust) and the documents are outside the budget.

---

## Decisions Made by the User (2026-12-06)

The user answered this plan's questions on 2026-12-06 ("go with the recommendations"); where a section below still asks, this section decides.

- `io::printf` and `File::printf` keep `vfprintf`; formatting moves to compile time instead (ROADMAP, format strings at compile time).
- **Benchmark figures:** each plan adds only its own rows to `docs/performance.md` and checks the figures it quotes against them; one full refresh of `docs/performance.md` runs at the end of the implementation stack, so no plan pastes a whole run.
- **Zig rows:** plan bench-compare-zig lands first; a plan that adds a `bench/compare` work also adds the Zig row where Zig's standard library has a counterpart, the fastest one by that plan's rule.

## Architecture Decisions

### User decisions this plan carries out (2026-12-06)

- Plan `std::io` taking `Str` before the compiler port ([ROADMAP.md:49](ROADMAP.md#L49)).
- `std::io` and the string builder share one writer interface written by hand, as `Allocator` is: a context and a table of functions (plan std-string-builder's `string::Writer`).
- The performance standard, in the user's words: "When doing new modules. We should always take a look at what's the fastest possible strategy out there, and try to hit parity or better. We compare performance against common implementations like we did when working on the simd pass. Modules should have a standard implementation as well as performance enhanced with (for example) simd instructions through arch specific files."
- Earlier choices are not fixed, `.agents/ssot/std-io.md`'s included: "Don't treat those as 'fixed'. As long as we have good and performant results for the operations, it's fine."

Every other choice below is a plan choice, open to change.

### Earlier choices this plan replaces

These choices of [.agents/ssot/std-io.md](.agents/ssot/std-io.md) and [docs/std/io.md](docs/std/io.md) are replaced:

| Today | After this plan |
| --- | --- |
| `io::write(const char *)` calls `fputs`; `io::write_line(const char *)` calls `puts` | `io::write(Str)` and `io::write_line(Str)` call `stdout.write(text)` and `stdout.write_line(text)` |
| `File::write(const char *)` calls `fputs`; `File::write_line(const char *)` calls `fputs` and `fputc` | `File::write(Str)` calls `fwrite`; `File::write_line(Str)` calls `fwrite` and `fputc` |
| `File::putc(int c)` | `File::write_byte(char c)` |
| `File::getc()` | `File::read_byte()`, the same results |
| `File::read_line(char *buffer, int size)` returns `buffer` or null | `File::read_line(char *buffer, size_t size)` returns the line as a `Str`, empty at end of file |
| "every wrapper is its one C call and a test of the result" | still true, except that `write_line` makes two calls for `stdout` as it already did for a `File`, and `read_line` adds `strlen` for the `Str`'s length |
| `std::io` passes on six `stdio.h` names and `Error` (plus `Writer`, from plan std-string-builder) | it passes on `Str` too, since `read_line` returns one |
| `FileWriter` (plan std-string-builder): `make(file)`, every write a call of `fwrite` | `make(file, buffer, size)`, writes copied into the buffer; `flush()`; size 0 keeps the unbuffered behaviour |

The text surface of `std::io` afterwards:

| Kind | Takes or gives | Functions |
| --- | --- | --- |
| Text written | `Str` | `io::write`, `io::write_line`, `File::write`, `File::write_line`, `FileWriter::write` |
| Text read | `Str`, a view into the caller's buffer | `File::read_line` |
| One byte | `char`, or `int` with `EOF` for reads | `write_byte`, `read_byte` |
| Bytes, not text | `void *` and a size | `write_bytes`, `read_bytes`, `read_exact` |
| Formats | C's `const char *` format, checked by `gnu::format` | `io::printf`, `File::printf` |
| File names | `const char *`, null-terminated | `open_file`, `remove`, `rename`; plan std-path-conventions decides |

### Writes take `Str` and call `fwrite`

`File::write(Str text)` returns success at once when `text.len` is 0, else calls `fwrite(text.data, 1, text.len, self)` and returns `error::from_errno()` when fewer bytes are written.[^empty-text] `File::write_line(Str)` does the same, then `fputc('\n', self)`. `io::write` and `io::write_line` call the `stdout` methods, so each write has one body. A literal argument keeps working, since it converts to `Str` (spec 7.7).

This follows `std::string`, whose every text operation takes a `Str` ([lib/std/string.cove](lib/std/string.cove)), and its rule that a `char *` never converts to `Str` by itself ([.agents/ssot/strings.md](.agents/ssot/strings.md)). A C string is written as `io::write(string::view(p))`, later `p.to_str()` (plan std-string-additions), which costs the `strlen` that `fputs` paid inside.

| Call | Before | After |
| --- | --- | --- |
| `io::write_line("done")` | `puts("done")` | `fwrite("done", 1, 4, stdout)`, then `fputc('\n', stdout)` |
| `file.write(s)`, `s` a `Str` | `file.write_bytes(s.data, s.len)` | `fwrite(s.data, 1, s.len, file)` |
| `file.write(name.as_str())`, `name` a `String` | `file.write(name.data())`, a `strlen` | `fwrite` of `name.len()` bytes |
| `io::write_line(argv[i])` | `puts(argv[i])` | a C compiler error at the line; write `io::write_line(string::view(argv[i]))` |
| `io::write("a\0b")` | writes `a` | writes the 3 bytes |

In the prototype, 8 writes per line took 46.28 ns with `fwrite` against 48.98 with `fputs`, and a line and its newline 14.46 ns against 15.48.

### `read_line` returns a `Str`

`read_line(char *buffer, size_t size)` reads with `fgets`, passing `size`, clamped to `INT_MAX`, as `fgets`'s `int`. It returns `(Str){ buffer, strlen(buffer) }` and success, or an empty `Str` at end of file, with errno's `Error` when `ferror` reports a read error. A line `fgets` reads always holds at least one byte, so an empty `Str` means the end. `size` must be at least 2, a debug `assert`, since `fgets` with a size of 1 or 0 reads nothing and would look like the end.

| File holds | `buffer` | Results of successive calls |
| --- | --- | --- |
| `"first\nsecond"` | 16 bytes | `"first\n"`; `"second"`; `""` and success |
| `"0123456789\n"` | 8 bytes | `"0123456"`; `"789\n"`; `""` |
| `"a\0b\n"` | 16 bytes | `"a"`: the `Str` ends at the null byte; `""` |

A null byte inside a line ends the `Str`, since `fgets` does not report how many bytes it read. The reference says so and points to `read_bytes` for such data.

### `putc` and `getc` become `write_byte` and `read_byte`

std's naming rule names a wrapper for what it does, not for the C call it makes ([docs/std/README.md](docs/std/README.md), Names). `write_byte(char c)` matches `Writer::write_byte` and `FileWriter::write_byte`. `read_byte()` keeps `getc`'s results: the byte as an `int`, or `EOF` at end of file or on an error, with the `Error` set only for the error.

### `printf` keeps C's format and `vfprintf`

`io::printf` and `File::printf` stay as they are. A format of C's, checked at every call by `gnu::format`, is the way a program formats into a stream, and `%.*s` with `(int)s.len, s.data ?? ""` writes a `Str`. The fast way to format is plan std-string-builder's `Builder::printf`, then `write(b.as_str())`: in the prototype, a diagnostic line took 27.37 ns that way through a `FileWriter`, against 73.54 for `fprintf`, 43.65 for Rust's `write!` on a `BufWriter` and 55.64 for {fmt}'s `fmt::print`.[^printf-stays] Whether `File::printf` itself should take that path is question 1. The way to remove the format's run-time cost altogether is the compile-time reading of literal formats that [ROADMAP.md](ROADMAP.md) records (2026-12-06, not planned), which would lower a `printf` call to direct writes.

### `FileWriter` gets a buffer in the caller's array

`FileWriter` becomes `{ char *_buffer; size_t _len; size_t _cap; File *_file; Error _error; }`. `FileWriter::make(file, buffer, size)` takes an array of the caller's, as `Builder::over(buffer, size, alloc)` does in plan std-string-builder, so the writer allocates nothing. `write(Str)` copies into the array when the text fits. When it does not, `flush_and_write` writes the waiting bytes with `fwrite`, then copies the text into the emptied array, or writes it with `fwrite` when it is as long as the array or longer. `write_byte(char)` is a compare and a store. `flush()` writes the waiting bytes, then calls `fflush`. `make(file, nullptr, 0)` is unbuffered: every write goes to the slow path, which writes it at once.[^buffer-precedent]

Nothing flushes by itself, as with Zig's `File.Writer`: a program calls `flush()` before closing the stream, before writing to it by other means, and before it expects the bytes to be seen. The reference says so, and its example ends with `return out.flush().failed();`.[^no-drop]

| Calls on `FileWriter w = FileWriter::make(file, buffer, 16);` | In `buffer` | Written to `file` |
| --- | --- | --- |
| `w.write("abc")` | `abc` | nothing |
| then `w.write("0123456789ABCDEFGH")`, 18 bytes | nothing | `abc`, then the 18 bytes, each by one `fwrite` |
| then `w.write_byte('\n')` | `\n` | nothing more |
| then `w.flush()` | nothing | `\n`, then `fflush` |

### `FileWriter` keeps its first failure, found at a later write or at `flush`

The sticky rule of plan std-string-builder's sinks holds: once a write has failed, the writer keeps the `Error`, and each later write writes nothing and returns it. A failure sets `_cap` and `_len` to 0, so every later write takes the slow path, which returns the kept `Error`; the fast paths need no test of their own and return success. A write that only fills the buffer succeeds; a failure of the stream shows at the write that drains the buffer, or at `flush`.[^sticky-cap]

| Calls on a writer over a stream opened with `io::READ`, buffer of 16 | Result | `w.error()` |
| --- | --- | --- |
| `w.write("abc")` | success: the bytes wait in the buffer | success |
| then `w.flush()` | errno's `Error` (`EBADF` on glibc) | the same |
| then `w.write("d")` | the same `Error`; nothing written | the same |
| with buffer size 0, `w.write("abc")` | errno's `Error` at once | the same |

### One compare in `write`'s fast path

`write` tests `text.len - 1 < _cap - _len`. An empty text wraps to `SIZE_MAX` and goes to the slow path, which returns at once, so `memcpy` never gets a null pointer from an empty `Str` and an unbuffered writer's null array is never touched. `_len` is read once into a local and stored after the copy, since a `char` copy may alias the writer's fields.[^fast-path]

### No target files

The fast path is a `memcpy` of a few bytes, glibc's vector code; there is nothing to scan. Writing straight into glibc's `FILE` buffer, as {fmt} 11 and later do, was rejected: it reads a C library's private fields, and target files go by architecture, not by C library.[^no-file-internals]

### Comparisons in `make bench-compare`, with parity targets

`bench/compare/source/io_test.cove` adds four works to `make bench-compare` ([plans/implemented/std-benchmark-comparisons.md](plans/implemented/std-benchmark-comparisons.md)), each pair timed by `harness::measure`. Every loop writes to the file named by `in.sink` (`/dev/null` when timed), opened at its start and flushed and closed at its end, through a 64 KiB buffer.

| Work (std side) | Contenders | Target: contender's time ÷ std's | Prototype ratio |
| --- | --- | --- | --- |
| `FileWriter, 8 writes a line` | `BufWriter::write_all` (Rust), `std::ofstream <<` (C++), `fwrite` per piece (C) | at least 1 against each | 1.02, 5.05, 3.94 |
| `FileWriter, a line and a newline` | `BufWriter::write_all` twice (Rust), `std::ofstream <<` (C++), `fputs` and `fputc` (C) | at least 0.9 against Rust, at least 1 against the others | 0.91, 4.01, 4.40 |
| `File::write_line, a line` | `fputs` and `fputc` (C), today's `write_line` | at least 1 | 1.07 |
| `Builder printf, FileWriter write` | `write!` on a `BufWriter` (Rust), `fmt::print` to a `FILE *` (C++, the origin of `std::print`), `fprintf` (C) | at least 1 against each | 1.59, 2.03, 2.69 |

The second row's target is below parity: both sides run the same compare and `memcpy` call, and the 0.3 ns left per line did not move with three variants of the fast path.[^lines-gap] `std::print` itself is not measured: libstdc++ 13, which the comparison uses, has no `<print>`.

### What std-path-conventions needs to decide for `std::io`

`open_file`, `remove` and `rename` keep `const char *` until that plan decides:

- how a path held in a `Str` reaches a C call that needs a null-terminated `const char *` (plan std-string-builder suggests `Builder::over(buffer, sizeof(buffer), &mem::failing)` and `b.data()`), and whether a path type of its own carries it;
- whether `File` stays `typedef FILE File` beside a type over descriptors; `File::write`, `read_line` and `FileWriter` are written against `fwrite` and `fgets`, and follow `File`;
- whether `io::remove` and `io::rename` move to `std::fs`;
- where reading a whole file into a `String` lives, which the compiler port needs for source files.

---

## Public API

`std::io` ([lib/std/io.cove](lib/std/io.cove)), the changed and new declarations. The import of `std::string` that plan std-string-builder adds lists `Str` too; the export list becomes:

```cove
export { FILE, stdin, stdout, stderr, EOF, size_t, Error, Writer, Str };
```

```cove
[[discardable]] inline Error write(Str text);         // stdout.write(text)
[[discardable]] inline Error write_line(Str text);    // stdout.write_line(text)

impl File {
    [[discardable]] inline Error write(Str text);         // fwrite; success at once for an empty text
    [[discardable]] inline Error write_line(Str text);    // fwrite, then fputc('\n')
    [[discardable]] inline Error write_byte(char c);      // was putc(int c)
    inline (int, Error) read_byte();                      // was getc()
    inline (Str, Error) read_line(char *buffer, size_t size);    // was (char *, Error) read_line(char *, int)
}

/** A stream behind a buffer of the caller's, keeping the first failure of its writes. */
struct FileWriter {
    char *_buffer;    // the caller's array, null when size is 0
    size_t _len;      // bytes waiting in _buffer
    size_t _cap;      // the array's size; 0 once a write has failed, so every later write takes the slow path
    File *_file;      // where the bytes go
    Error _error;     // the first failure, or success
}

impl FileWriter {
    static inline Self make(File *file, char *buffer, size_t size);    // size 0: unbuffered
    [[discardable]] inline Error write(Str text);
    [[discardable]] inline Error write_byte(char c);
    [[gnu::noinline]] Error flush_and_write(Str text);    // the slow path; exported only for the inline methods (spec 7.5)
    Error flush();                                        // must use: the waiting bytes, then fflush
    Writer writer();                                      // unchanged from plan std-string-builder
    inline Error error() const;                           // unchanged
}
```

---

## Internal Structure

### `File`'s text methods

```cove
[[discardable]] inline Error write(Str text) {
    // An empty Str's data may be null, which fwrite does not take (C23 7.1.4).
    return text.len != 0 && fwrite(text.data, 1, text.len, self) < text.len ? error::from_errno() : (Error){};
}

[[discardable]] inline Error write_line(Str text) {
    return (text.len != 0 && fwrite(text.data, 1, text.len, self) < text.len) || fputc('\n', self) == EOF
        ? error::from_errno() : (Error){};
}

inline (Str, Error) read_line(char *buffer, size_t size) {
    assert(size >= 2);    // fgets reads nothing with 1 or 0, which would look like the end

    // fgets takes an int; a larger buffer reads at most INT_MAX - 1 bytes a line.
    char *line = fgets(buffer, size > INT_MAX ? INT_MAX : (int)size, self);

    if (line == nullptr) {
        return (Str){}, ferror(self) ? error::from_errno() : (Error){};
    }

    return (Str){ line, strlen(line) }, (Error){};
}
```

`std::io` imports `std::libc::assert`, `std::libc::limits { INT_MAX }` and `std::libc::string as cstring` (`as`, since `std::string` binds `string`, as in [lib/std/fmt.cove:43](lib/std/fmt.cove#L43)) for these.

### `FileWriter`

```cove
static inline Self make(File *file, char *buffer, size_t size) {
    assert(buffer != nullptr || size == 0);

    return (FileWriter){ buffer, 0, size, file, {} };
}

[[discardable]] inline Error write(Str text) {
    size_t len = self._len;    // read once and stored after the copy, which may alias the fields

    // One compare: an empty text wraps to SIZE_MAX and takes the slow path, so memcpy never gets a null pointer,
    // and a failed writer has _cap 0, so it always takes the slow path.
    if (__builtin_expect(text.len - 1 < self._cap - len, 1)) {
        memcpy(self._buffer + len, text.data, text.len);
        self._len = len + text.len;

        return (Error){};
    }

    return self.flush_and_write(text);
}
```

- `write_byte(c)`: `len < _cap`, then `_buffer[len] = c`, `_len = len + 1` and success; else `flush_and_write((Str){ &c, 1 })`.
- `flush_and_write(text)`: returns `_error` when it is a failure or `text.len` is 0. Otherwise `drain(self)`, returning its failure; then, when `text.len >= _cap`, one `fwrite` of the text, `fail(self)` when it is short; else `memcpy` into the emptied array and `_len = text.len`. Returns success.
- `flush()`: returns `_error` when it is a failure; then `drain(self)`, returning its failure; then `fflush(_file) == EOF ? fail(self) : success`.
- `static Error drain(FileWriter *w)`: `size_t len = w._len; w._len = 0;` then `fwrite` of the `len` waiting bytes when `len` is not 0, `fail(w)` when it is short.
- `static Error fail(FileWriter *w)`: `w._error = error::from_errno(); w._cap = 0; w._len = 0;` returns `w._error`. It is called right after the C call that failed, so `errno` is that call's.
- `file_write`, the `Writer` function of plan std-string-builder: `return ((FileWriter *)context).write((Str){ data, len });`.

`drain` and `fail` are `static`: only the out-of-line `flush_and_write` and `flush` call them, and an exported `inline` function may not use a `static` name (spec 7.5).

---

## Ordered Implementation Steps

Plan std-string-builder is implemented first. Every `cove test` and `cove build` below runs under `flock /tmp/claude-1000/s/900594461387/scratchpad/heavy.lock`.

1. **`File`'s text methods** in [lib/std/io.cove](lib/std/io.cove): add `Str` to the `std::string` import list, `Str` to the export list, and the three `std::libc` imports of [Internal Structure](#files-text-methods). Rewrite `File::write` and `File::write_line` (lines 112-123) as shown, then `io::write` and `io::write_line` (lines 88-98) as one-line calls of `stdout.write(text)` and `stdout.write_line(text)`. Rename `putc` (line 126) to `write_byte(char c)`, `getc` (line 140) to `read_byte`, and rewrite `read_line` (lines 146-155). Update each doc comment to name `fwrite`, the `Str` and the empty-text rule, and the module comment at lines 5-9 to say that text is `Str`. Check: `grep -n "const char \*text\|putc\|getc()" lib/std/io.cove` finds nothing.
2. **Call sites** of the renamed and changed methods:
    - [tests/std/source/io_test.cove](tests/std/source/io_test.cove): `read_line` at lines 34, 63, 87, 107 becomes `Str line, io::Error … = file.read_line(buffer, sizeof buffer);` (the declarations `char *line;` at lines 86 and 106 become `Str line;`), the `test::equal_c_text(line, …)` checks at lines 36 and 65 become `test::equal_text(line, …)`, and `test::check(line == nullptr)` at lines 88 and 108 becomes `test::check(line.len == 0)`; `getc` at lines 35, 83, 103, 132, 136 becomes `read_byte`; `putc` at line 126 becomes `write_byte`.
    - [tests/run/std_io/main.cove](tests/run/std_io/main.cove): `putc` at lines 15-16 becomes `write_byte`.
    - [tests/diagnostics/std_io_must_use/main.cove](tests/diagnostics/std_io_must_use/main.cove): `putc` (line 13) and `getc` (line 17) renamed; in `expected.txt`, `'getc()'` becomes `'read_byte()'`.
    - [tests/project/test_cove_test.sh:210](tests/project/test_cove_test.sh#L210): `getc` becomes `read_byte`.
    - [tests/project/test_std_io.sh](tests/project/test_std_io.sh): both read loops become `Str got, _ = file.read_line(line, sizeof line); if (got.len == 0) { break; } io::write(got);`; `put` and `update` take `Str text`.
    - [tests/project/test_scripts.sh:22](tests/project/test_scripts.sh#L22): `io::write_line(string::view(argv[i]));`, and `import std::string;` in that script.
    - The tests plan std-string-builder added for `FileWriter` in `io_test.cove`: `FileWriter::make(file)` becomes `FileWriter::make(file, nullptr, 0)`.

    Check: `grep -rn "\.putc(\|\.getc()\|read_line(.*(int)" tests docs lib` finds nothing.
3. **`FileWriter`'s buffer** in [lib/std/io.cove](lib/std/io.cove): the struct's fields, `make`, `write`, `write_byte`, `flush_and_write`, `flush`, `drain`, `fail` and the new `file_write` body, as [Internal Structure](#filewriter) gives, each with a doc comment that states the flush rule and the sticky rule. The module comment at lines 5-9 says that `FileWriter`'s `flush`, `flush_and_write` and `writer` are ordinary functions too. Check: `cd tests/std && cove test --filter io_test`.
4. **Tests** in [tests/std/source/io_test.cove](tests/std/source/io_test.cove) and [tests/run/std_io/main.cove](tests/run/std_io/main.cove): the cases of [Expected Behaviour](#expected-behaviour). In `tests/diagnostics/std_io_must_use/main.cove`, insert after line 28: `io::FileWriter fw = io::FileWriter::make(file, nullptr, 0);`, `fw.write("text");`, `fw.write_byte('c');`, `fw.flush();`; `expected.txt` gains `main.cove:32:8: warning: result of 'flush()' is unused; cast it to (void) to discard it (spec 6)`. Check: `cd tests/std && cove test`, `cove test --release`, `cove test --release --cflag -UNDEBUG`.
5. **The comparison** in `bench/compare/`:
    - [bench/compare/source/foreign.h](bench/compare/source/foreign.h): add to `Inputs`, after the fields plan std-string-builder adds: `const char *line_texts; const size_t *line_text_lengths; const char *column_texts; const size_t *column_text_lengths;` (the decimal text of `lines[k]` and `columns[k]`, null-terminated, at `k * 8`), `const char *diagnostics; const size_t *diagnostic_lengths;` (`path:line:column: error: unknown name 'keys[k]'` without its newline, at `k * 96`), and `const char *sink;` (the file every write loop opens); declare the foreign loops of the table below.
    - [bench/compare/source/harness.cove](bench/compare/source/harness.cove): fill the texts in `prepare`, and `sink = "/dev/null"`.
    - `bench/compare/source/io_test.cove`, new, with the three-line license header: the std loops and the C loops of the table, each opening `in.sink` with `io::open_file(in.sink, io::WRITE)` and a 64 KiB `setvbuf` (std's `FileWriter` gets a 64 KiB array of its own), writing `n` lines with `k = i % number_count`, then flushing and closing, with `in.result` set to the bytes written; the four `[[bench]]` functions; and a same-answer test `writes_alike`, which for counts 1, 2 and 1,024 points `in.sink` at a file per loop under `build/writes/` and checks that every loop's file has the bytes of std's.
    - [bench/compare/cxx/compare.cpp](bench/compare/cxx/compare.cpp): the C++ loops, an `std::ofstream` with a 64 KiB `pubsetbuf` opened on `in.sink` and closed at the end, and `fmt::print` to a `FILE *` with a 64 KiB `setvbuf`.
    - [bench/compare/rust/src/lib.rs](bench/compare/rust/src/lib.rs): the seven fields in `Inputs`, in the same order, and the Rust loops, `BufWriter::with_capacity(65536, File::create(sink))`, flushed at the end; no new crate.

    | Work | C (in `io_test.cove`) | C++ | Rust |
    | --- | --- | --- | --- |
    | `FileWriter, 8 writes a line` | `c_pieces_fwrite` | `cxx_pieces_ofstream` | `rust_pieces_bufwriter` |
    | `FileWriter, a line and a newline` | `c_lines_fputs` | `cxx_lines_ofstream` | `rust_lines_bufwriter` |
    | `File::write_line, a line` | `c_lines_fputs` | | |
    | `Builder printf, FileWriter write` | `c_format_fprintf` | `cxx_format_fmt_print` | `rust_format_bufwriter` |

    Check: `cd bench/compare && cove test --release --filter io_test` passes `writes_alike`, after building the archives as `run.py`'s `build_foreign` does.
6. **Documents**, per [Documentation Impact](#documentation-impact). Check: `make docs` (`mkdocs build --strict`) and the document blocks of `make test`.
7. **Decisions** in `.agents/ssot/`, per [Documentation Impact](#documentation-impact).
8. **Results**: `make PROFILE=release bench-compare > results.md`, then replace the results block of [docs/performance.md](docs/performance.md) with it whole. Check each new row against the targets of [the comparison decision](#comparisons-in-make-bench-compare-with-parity-targets); a row below its target goes in the plan's Implementation Notes, not hidden.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `lib/std/io.cove` |
| Modify | `tests/std/source/io_test.cove` |
| Modify | `tests/run/std_io/main.cove` |
| Modify | `tests/run/std_io/expected.txt` |
| Modify | `tests/diagnostics/std_io_must_use/main.cove` |
| Modify | `tests/diagnostics/std_io_must_use/expected.txt` |
| Modify | `tests/project/test_cove_test.sh` |
| Modify | `tests/project/test_std_io.sh` |
| Modify | `tests/project/test_scripts.sh` |
| Create | `bench/compare/source/io_test.cove` |
| Modify | `bench/compare/source/foreign.h` |
| Modify | `bench/compare/source/harness.cove` |
| Modify | `bench/compare/cxx/compare.cpp` |
| Modify | `bench/compare/rust/src/lib.rs` |
| Modify | `docs/std/io.md` |
| Modify | `docs/std/fmt.md` |
| Modify | `docs/std/string.md` |
| Modify | `docs/std/README.md` |
| Modify | `docs/tour.md` |
| Modify | `docs/from-c.md` |
| Modify | `docs/rationale.md` |
| Modify | `docs/performance.md` |
| Modify | `ROADMAP.md` |
| Modify | `.agents/ssot/std-io.md` |
| Modify | `.agents/ssot/writers.md` |
| Modify | `.agents/ssot/README.md` |

---

## Expected Behaviour

All are unit tests in `tests/std/source/io_test.cove`, except where marked.

*`File`'s writes and reads*, on `io::temp_file()`, read back after `rewind` with `read_bytes`:

- `write("abc")`, `write_line("de")`, `write((Str){})`, `write("")`: the file holds `abc` `de\n`, 6 bytes; each result is success.
- `write("a\0b")` writes 3 bytes.
- A `String` of 40 bytes written with `write(s.as_str())` reads back the same 40 bytes.
- On a stream opened with `io::READ`: `write("x")`, `write_line("x")` and `write_byte('x')` return `EBADF` in `error::ERRNO`; `write("")` returns success.
- `read_line` on `"first\nsecond"` with a 16-byte buffer: `"first\n"`, then `"second"`, then an empty `Str` and success. With an 8-byte buffer on `"0123456789\n"`: `"0123456"`, `"789\n"`, empty.
- `read_line` on a stream opened with `io::WRITE`: an empty `Str` and `EBADF`.
- `read_byte` gives `getc`'s results: the bytes, then `EOF` and success at the end.
- *tests/run/std_io* (expected output): `io::write_line(s)` with a `Str` variable and `stdout.write(name.as_str())` with a `String` print their text; `stdout.write_byte('c')` prints `c`.

*`FileWriter`*, over `io::temp_file()`, with `file.tell()` showing what reached the stream:

- Buffer of 16: `write("abc")` succeeds and `tell()` is 0; after `flush()`, `tell()` is 3 and the file reads `abc`.
- Buffer of 16 holding `abc`: `write` of 18 bytes leaves the buffer empty, and the file reads `abc` and the 18 bytes in order, before any `flush`.
- Buffer of 16: 16 calls of `write_byte` fill it with nothing written; the 17th writes the 16 and keeps 1.
- Size 0 (`make(file, nullptr, 0)`): `write("abc")` reaches the stream at once (`tell()` is 3); `write("")` succeeds.
- `fw.writer().write("x")` and `write_byte` through the `Writer` go into the buffer like the methods.
- The four rows of the failure table in [the sticky decision](#filewriter-keeps-its-first-failure-found-at-a-later-write-or-at-flush), over `/dev/null` opened with `io::READ`; `write("")` on the failed writer returns the kept `Error`.
- *tests/diagnostics/std_io_must_use*: only `flush()` of the four `FileWriter` calls warns.

*Comparison* (`make bench-compare`): `writes_alike` passes for every loop and count; each new row meets its target, or the miss is reported.

---

## Verification

- std's tests: `cd tests/std && cove test`, then `--release`, then `--release --cflag -UNDEBUG`, under `flock`.
- `make test`, through the memory guard as usual: `tests/run/std_io`, `tests/diagnostics/std_io_must_use`, the `tests/project` scripts, the document blocks, `test_vscode.sh`'s doc-comment check on every new declaration, and the UBSan run of `tests/std`, which an empty `Str` written or a `memcpy` from a null pointer would fail.
- `make docs` builds with `--strict`.
- `grep -rn "\.putc(\|\.getc()\|read_line(.*(int)" lib tests docs README.md` finds nothing.
- Size, against the budget, after committing:

    ```sh
    git diff --numstat main -- lib/std | awk '{ s += $1 } END { print s " lines added (budget 200)" }'
    git diff main -- lib/std | grep '^+[^+]' | sed 's/^+//' | grep -cvE '^\s*($|//|/\*|\*)'   # budget 90
    ```

- `make PROFILE=release bench-compare` (step 8), with the targets of the comparison decision.

---

## Documentation Impact

- [docs/std/io.md](docs/std/io.md): the intro says that text is `Str` and that `Str` is passed on (export list); the function table's `write` and `write_line` rows (`fwrite`, `fputc`); the method table's `write`, `write_line`, `write_byte`, `read_byte` and `read_line` rows; the `lines.cove` example's `getc` becomes `read_byte`. A paragraph on C strings: `string::view(p)`, and that a `char *` passed where a `Str` is expected is reported by the C compiler. The `printf` notes add `%.*s` with `(int)s.len, s.data ?? ""`, and point to `Builder::printf` with `write` as the fast way. A new section **Buffered writes: FileWriter**, after plan std-string-builder's `FileWriter` table, replacing it: the methods table with costs, the buffer table and the failure table of the decisions above, the flush rule, that a `FileWriter` over a line-buffered `stdout` shows nothing until it flushes, and a whole-file example:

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

    The cost notes: `write_line` is `fwrite` and `fputc`, and a line from two threads may interleave between the two, where `puts` wrote it at once; `read_line` adds a `strlen`; the count of `static inline` functions at line 149 is updated.
- [docs/std/fmt.md:43-44](docs/std/fmt.md#L43): a number goes to a stream as `stdout.write((Str){ text, len })`, or through a `Builder`.
- [docs/std/string.md](docs/std/string.md): one sentence in the intro, that `std::io`'s writes take a `Str`.
- [docs/std/README.md](docs/std/README.md): the `std::io` line names `FileWriter`.
- [docs/tour.md](docs/tour.md): the `lines.cove` loop at line 414 becomes `Str got, io::Error error = file.read_line(line, sizeof line);` and `if (got.len == 0)`; the comments at lines 463-464 name `fwrite`; the paragraph after the example says that writes take a `Str`, and that `io::FileWriter` buffers many small writes.
- [docs/from-c.md](docs/from-c.md), after the row at line 184: `fputs(s, f)`, or `fwrite(s, 1, n, f)` → `f.write(s)` with a `Str`; `fgets(buf, n, f)` and `strlen` → `Str line, io::Error e = f.read_line(buf, sizeof buf);`; `setvbuf` and many small `fwrite`s → `io::FileWriter` over a buffer, flushed once.
- [docs/rationale.md](docs/rationale.md), The standard library: the generated C at line 1403 becomes `std__io__File__write_line__inline__(stdout, (struct std__string__Str){ "hi", sizeof("hi") - 1 });`. In **Why**, text as `Str`, written by `fwrite` with its length, and `FileWriter`'s buffer with the comparison's figures, each naming its source as main's documents do (a row of [docs/performance.md](docs/performance.md), else "plan `std-io-str`'s measurements (2026-12-06, Ryzen 9 7900)"). In **Cost**, `FileWriter` is 40 bytes and its write a compare and a `memcpy`. In **Not chosen**: `const char *` text writes; a buffer that flushes by itself; writing into the C library's `FILE` buffer; and, while question 1 is open, `printf` through `std::fmt`. The bullet "A runtime with buffering…" gains: `FileWriter`'s buffer is the caller's, used only by a program that asks for it.
- [docs/performance.md](docs/performance.md): the intro's list of works adds writing to files; the Contenders table adds Rust's `BufWriter`, C++'s `std::ofstream` and {fmt}'s `fmt::print` (standing in for `std::print`, which libstdc++ 13 lacks), and C's `fwrite`, `fputs` and `fprintf`; the results block is replaced by step 8's run.
- [ROADMAP.md:49](ROADMAP.md#L49): the bullet says it is in place, with this plan's path once implemented.
- [.agents/ssot/std-io.md](.agents/ssot/std-io.md): the user decisions of 2026-12-06 above, under Decisions with their date; the replaced choices of [the table](#earlier-choices-this-plan-replaces) rewritten in the Decisions paragraph, with a sentence that they replace the 2026-11-19 and 2026-11-22 forms; under Plan choices: `fwrite` with an empty-text test, `read_line`'s `Str` and clamp, the renames, `printf` kept, `FileWriter`'s caller array, flush rule and `_cap` of 0 after a failure; under a new Known gaps heading: a null byte inside a line ends `read_line`'s `Str`. Its summary line and the index line in `.agents/ssot/README.md`: "…; text is `Str`, written by `fwrite`; `FileWriter` buffers in the caller's array; values then an `Error`; …".
- `.agents/ssot/writers.md` (plan std-string-builder's): `FileWriter`'s line says it buffers in a caller's array, with a link to `std-io.md`.

---

## Potential Challenges

- **A `char *` passed to `write` is reported by the C compiler,** as `passing 'char *' to parameter of incompatible type 'struct std__string__Str'`, at the Cove line, since Cove's checker leaves argument types to it. The reference shows `string::view(p)`; the test scripts' call sites are fixed in step 2.
- **A `FileWriter` that is never flushed loses its last bytes,** silently, as Zig's does. The reference, the doc comment of `make` and the example all say to flush; `flush` is must-use.
- **Bytes in a `FileWriter` come after direct writes to the same stream** made while they wait. The reference says to flush before writing to the stream by other means.
- **`fail` must run right after the failing call:** a call between them could change `errno`. `drain` and `flush_and_write` call it in the same expression as the `fwrite` or `fflush`.
- **`read_line` with a buffer larger than `INT_MAX`** reads at most `INT_MAX - 1` bytes of a line; the doc comment says so.
- **Noise:** the stdio rows moved by up to 40% between runs on WSL2 (48.98 and 68.69 ns for the same loop); the targets compare rows measured as a pair, and a row near its target is run twice.

---

## Critical Files

- [lib/std/io.cove](lib/std/io.cove): the wrappers changed here, as plan std-string-builder leaves them.
- [plans/std-string-builder.md](plans/std-string-builder.md): `Writer`, `Builder::over`, `Builder::printf` and the first `FileWriter`, which this plan extends.
- [lib/std/string.cove](lib/std/string.cove): `Str`, `string::view`, and `String::append`'s fast path, the shape of `FileWriter::write`.
- [docs/spec.md](docs/spec.md) sections 7.5 (inline copies and `static` names) and 7.7 (literals as `Str`).
- [bench/compare/source/fmt_test.cove](bench/compare/source/fmt_test.cove) and [plans/implemented/std-benchmark-comparisons.md](plans/implemented/std-benchmark-comparisons.md): how a comparison and its same-answer test are written.
- The prototype: `/tmp/claude-1000/s/900594461387/scratchpad/plan-std-io-str-work/proto/source/nio.cove` (`BufFile` is `FileWriter`) and `io_test.cove` beside it, for as long as the scratchpad lasts.

---

## Non-Goals

- **File names as `Str`**: plan std-path-conventions, with the questions [listed above](#what-std-path-conventions-needs-to-decide-for-stdio).
- **A `const char *` form of each write** beside the `Str` one: Cove has no overloading, and a second name per write is what the user's decision removes; `string::view(p)` costs what `fputs` cost.
- **`printf` taking a `Str` format, or a `printf` of std's own:** C's format keeps `gnu::format`'s checks; question 1 covers the engine, and formats read at compile time are a compiler feature [ROADMAP.md](ROADMAP.md) records apart.
- **Reading a whole stream into a `String`**, or lines of any length into a `String` with POSIX's `getline`: the first belongs with std-path-conventions' `std::fs`, the second waits for a program that needs lines longer than a buffer.
- **A buffer that flushes when the writer goes out of scope**, as Rust's `BufWriter` does on `Drop`: Cove has no destructors.
- **Locking around `write_line`'s two calls**: `flockfile` is POSIX, not C23, and std has no threads yet.

---

## Questions for the user

1. **Should `File::printf` and `io::printf` format through `std::fmt`'s `Builder::printf`** over a 256-byte array on the stack, then one `fwrite`, with `vfprintf` on a `va_copy` of the arguments for a text that does not fit? In the prototype that took 37.67 ns a diagnostic line against 73.54 for today's `vfprintf`, beside Rust's `write!` at 39.57 to 43.65. The cost: `std::io` would import `std::fmt`, so every program that imports `std::io` compiles it, which added 0.11 s to a cold build of a one-line program (0.33 to 0.44 s) and 32 KB of code to its debug build. **Recommendation: keep `vfprintf`.** The fast path already exists for code that formats a lot (`Builder::printf` and `write`, 27.37 ns), and a program that prints one line should not compile std's float formatting for it. This plan is written that way.

---

## Addendum: Prototype

A Cove project in the scratchpad held the proposed writes as `impl FILE` methods under other names, `FileWriter` as `BufFile`, and plan std-string-builder's prototype `Builder` with its `printf`, timed by `std::bench` in the release profile (`-O2`, LTO) with clang 20, against loops in C++ (clang++ 20, `-O2`, libstdc++ 13, {fmt} 12.2.1 header-only) and Rust (rustc 1.97.1, opt-level 3, fat LTO), on 2026-12-06 at commit d48e797a on a Ryzen 9 7900 under WSL2. Every loop wrote to `/dev/null` through a 64 KiB buffer (`setvbuf`, `BufWriter::with_capacity`, `pubsetbuf`), reading the same 1,024 records. Figures are ns per line, std::bench's median of 21 samples, spread within ±3% unless given; the last run of each work, with earlier runs where they differ.

**A diagnostic line written as 8 pieces**, numbers already text (`path`, `:`, line, `:`, column, `: error: unknown name '`, name, `'\n`):

| Variant | ns |
| --- | --- |
| `fputs` per piece (today's `write`) | 48.98 (68.69 in one run) |
| `File::write(Str)`, `fwrite` per piece | 46.28 |
| `fwrite_unlocked` per piece | 48.96 |
| `FileWriter` over 64 KiB | 11.75 |
| `Builder`, `fwrite` of every 32 KiB | 12.63 |
| `BufWriter::write_all` (Rust) | 12.00 |
| `std::ofstream <<` (C++) | 59.34 |
| `fmt::print`, one call a line (C++) | 54.30 |

**A line and its newline**:

| Variant | ns |
| --- | --- |
| `fputs` and `fputc` (today's `File::write_line`) | 15.48 |
| `File::write_line(Str)`, `fwrite` and `fputc` | 14.46 |
| `FileWriter`: `write`, `write_byte` | 3.52 (3.57, 3.56) |
| `FileWriter`: two `write`s | 3.44 |
| `Builder`, `fwrite` of every 32 KiB | 4.49 |
| `BufWriter::write_all` twice (Rust) | 3.22 (2.97, 3.05) |
| `writeln!` (Rust) | 11.35 |
| `std::ofstream <<` (C++) | 14.12 |
| `fmt::print` (C++) | 26.42 |

**A formatted line** (`%.*s:%d:%d: error: unknown name '%.*s'\n`):

| Variant | ns |
| --- | --- |
| `fprintf` (today's `File::printf`) | 73.54 |
| `Builder::printf` over `char[256]`, then `fwrite` (question 1) | 37.67 |
| `Builder::printf`, then `FileWriter::write` | 27.37 |
| `Builder::printf`, `fwrite` of every 32 KiB | 25.50 |
| `Builder` appends, `fwrite` of every 32 KiB | 11.38 |
| `write!` on a `BufWriter` (Rust) | 43.65 (39.57) |
| `std::ofstream <<` with the integers (C++) | 74.31 |
| `fmt::print` (C++) | 55.64 |

What the prototype settled:

- **`fwrite` over `fputs`**: 5% faster on pieces and 7% on lines, and a `Str` needs no terminator.
- **Locking is not the cost**: `fwrite_unlocked` was no faster than `fwrite`, since glibc skips the lock in a process with one thread. The cost is the call and stdio's checks, about 6 ns a write; only a buffer of std's own removes it.
- **`FileWriter` at parity with `BufWriter` on pieces** (11.75 against 12.00) and 9% behind on lines (3.52 against 3.22). Testing the empty text apart, then one compare, then storing the length after the copy did not change the lines row.
- **`Builder` with a drain test per line** came within 8% of `BufWriter` on pieces and 40% behind on lines: the test per line costs what a `FileWriter`'s own flush check saves.

---

## Addendum: Size estimate

Lines the budget counts, added in `lib/std/io.cove`:

| Part | Lines |
| --- | --- |
| Imports of `assert`, `limits` and `string`; the `std::string` list; the export list | 5 |
| `io::write`, `io::write_line` | 2 |
| `File::write`, `File::write_line` | 6 |
| `write_byte`, `read_byte` (renamed lines) | 2 |
| `read_line` | 9 |
| `FileWriter`'s three new fields and `make` | 7 |
| `write`, `write_byte` | 16 |
| `flush_and_write` | 16 |
| `flush`, `drain`, `fail` | 18 |
| `file_write`'s body | 1 |
| Total | 82 |

Doc comments on every declaration and the blank lines the conventions ask for bring it to about 190, hence 200 in all.

## Implementation Notes

- **Size.** `lib/std` gains 160 lines against the budget of 200, and 82 lines of code against 90, all in `io.cove`, as the estimate had them.
- **Commits.** `File`'s text as `Str` (step 1, with its call sites, step 2) and `FileWriter`'s buffer (step 3, with the tests of step 4) are two code commits: each stands on its own.
- **`flush`.** It folds its two first tests into one condition, `self._error.failed() || drain(self).failed()`, returning the kept failure for either, as `flush_and_write` does with `drain`; `drain` keeps its failure through `fail`, so the result is the same.
- **`write_byte` on `File`.** It passes `c` to `fputc` as it is: `fputc` converts its `int` to `unsigned char`, so a negative `char` is written as its byte, and its result is never `EOF` on success.
- **The static inline count.** The reference said 20 before this plan, while `std::io`'s header held 22; it says 24 now, counted in the generated header.
- **Documents.** The tour's and the reference's read loops write `io::Str`, since those files import only `std::io`, which passes `Str` on. The reference gains a whole-file example of `read_line`, `echo_lines.cove`, beside `report.cove`, and its `sum.cove` example now gives `FileWriter` a buffer and checks `flush()`.
- **The comparison.** `foreign.h` names the strides of the new texts, `LINE_TEXT_STRIDE` (8) and `DIAGNOSTIC_STRIDE` (96), as an enum that the Cove and C++ sides read and Rust and Zig repeat, rather than literal `k * 8` and `k * 96` in each loop. `writes_alike` makes `build/writes/` with `std::posix::stat`'s `mkdir`, and also checks that each loop's result, the bytes it counted, is its file's size. Each std and C loop reads a line's inputs before writing it: C's `memcpy` into a buffer may alias `Inputs` for the C compiler, which then loaded every field again after each write, where Rust's and Zig's compilers know a write leaves the inputs alone; reading them first took the eight-piece row from 0.94 to 0.98 of Rust's time. Zig's rows use `Io.File.Writer` in streaming mode over a 64 KiB buffer with `writeAll`, `writeByte` and `print`, on `Io.Threaded.global_single_threaded`'s `Io`, Zig 0.17.1's file writer and the fastest of its standard library for these works.
- **Results.** `make PROFILE=release bench-compare` (2026-12-07, commit 13a2fcd8, Ryzen 9 7900, WSL2); only this plan's 26 rows went into `docs/performance.md`, as the user decided. At default flags: eight writes a line 0.987 against Rust's `BufWriter` (11.40 against 11.26 ns), 5.33 against `std::ofstream`, 4.01 against `fwrite` per piece and 1.43 against Zig's `File.Writer`; a line and a newline 0.982 against `BufWriter` (3.81 against 3.74 ns), 3.62, 4.61 against `fputs` and `fputc`, and 1.10 against Zig; `File::write_line` 1.08 against `fputs` and `fputc`; `Builder::printf` with a `FileWriter` 1.27 against `write!`, 2.05 against `fmt::print` and 2.23 against `fprintf`. At x86-64-v3 the same rows give 0.991, 5.34, 3.93, 1.44; 0.983, 3.75, 4.79, 1.14; 1.11; 1.41, 2.24, 2.47. **Below target:** the eight-piece row against Rust, whose target is at least 1, at 0.987 and 0.991, within both figures' spreads (±1.5 to 2.6%) and against the prototype's 1.02; the line row meets its 0.9 at -O2 in both sets, and falls below it in other columns: 0.833 with clang 22 and 0.891 against Rust LLVM 20 at default flags, 0.89 at -O3 and 0.826 against Rust LLVM 20 at x86-64-v3. The disassembly of the line loop is the plan's: a load of `_cap`, a compare, a call of `memcpy` through the PLT, a store of `_len`, then the newline's compare and store; `-fno-plt` (0.873) and a static writer (0.864) did not move it in a scratch run. Zig's `print` takes 0.593 and 0.642 of std's time with `Builder::printf`; its format is parsed at compile time, so the row is not a target.
- **Audit round 1.** Three fixes. (1) The rule restored: a file writer's owner reads its failure from `flush()`, which writes the waiting bytes and reports the stream's failure, since `error()` says success while bytes wait; `string.md`'s contract sentence and sink table and `error.md`'s sink bullet now say `fw.flush()`, as `io.md` does, and `fmt.md` no longer sends a `char` buffer to `io::write`, which takes a `Str`; nothing else names `fw.error()` as the owner's read. (2) `.agents/ssot/std-io.md` keeps only the user's decisions under its 2026-12-06 heading, `Str` text before the compiler port and the shared writer; `read_line`'s `Str`, `write_byte` and `read_byte`, and the caller's buffer move to the plan choices, where future work may change them. (3) Two tests pin documented behaviour that had none: a stream's failure reported at the write that drains the buffer, and `read_line`'s `Str` ending at a null byte, the reference table's third row; the test of a failure at `flush()` is renamed for what it checks. No code changed. The drain test does not tell `drain`'s early return from writing on after it: over a read-only stream the text's own `fwrite` fails with the same `EBADF`, and only a stream whose failure passes would show the difference, which `/dev/null` cannot give, so that return stays untested.
- **Audit round 2.** The rule restored: `.agents/ssot/std-io.md`'s dated user-decision paragraphs hold only what the user decided; `Str` in the export list and the two exceptions to one C call per wrapper, `write_line`'s `fputc` and `read_line`'s `strlen`, move to the plan choices, beside `Writer` in the export list, which plan std-string-builder chose. The summary line and the index line name `Writer` too, which they had left out since plan std-string-builder.
- **Audit round 3.** It closed round 2's finding and found nothing new; with three rounds the cap, no final round ran. The bench figures were measured at 3a4debdb; the audit's folds rewrote it as 13a2fcd8, whose `lib` and `bench` are the same, so `docs/performance.md` and these notes cite 13a2fcd8. Advisories left as they are, for the user to choose: `io.md`'s paragraph on what is `inline`, which calls `FileWriter`'s three out-of-line methods inline in the same sentence; "an empty line" for an empty `Str` in `tour.md` and two comments of `io_test.cove`; no `static_assert` of `FileWriter`'s 40 bytes, as `Builder` has; the aliasing precondition of `FileWriter::write`, recorded as a known gap in `.agents/ssot/std-io.md` rather than in its doc comment; `io.md`'s import-cost bullet, which does not name `assert` and `limits`; no test of a `write` that exactly fills the buffer, or of `write_line` with an empty `Str`; the plan's rerun of a row near its target, since the eight-piece figures come from the one full run; the C compiler's report, with the generated C's column, for a `char *` passed where a `Str` is expected, which comes before this plan; and `fmt.md`'s sentence on where a formatted number goes, which could say the length makes it a `Str`.

---

## Notes

[^empty-text]: An empty `Str` may have a null `data` ([.agents/ssot/strings.md](.agents/ssot/strings.md)), and C23 7.1.4 makes a null pointer an invalid argument unless a function says otherwise, which `fwrite` does not. glibc returns 0 for an empty `fwrite` without reading the pointer, but the UBSan run of `tests/std` and other C libraries are not bound by that. The test costs one compare, which the C compiler drops for a literal.

[^printf-stays]: `vfprintf` is C's own call, which std's zero-cost rule asks a wrapper to be ([docs/std/README.md](docs/std/README.md)). Formatting through `Builder::printf` needs `std::fmt`, which `std::io` does not import today; question 1 gives the figures. Rust's `write!` was 39.57 ns in the first run and 43.65 in the last.

[^buffer-precedent]: Rust's `BufWriter` and Zig's `File.Writer` are the fastest common designs for many small writes: a buffer of the writer's own, a compare and a copy per write, and a system call only when it fills. Zig takes the buffer from the caller, as here; Rust allocates it, which would give `FileWriter` an allocator and an allocation failure for no gain. In this codebase the shape is plan std-string-builder's `Builder`: fields of its own, a fast path of one compare and `memcpy`, a slow path out of line, and `Builder::over`'s caller array. A buffer in `std::io`'s plain `File` writes was not chosen: they keep stdio's order with other stdio calls, which a second buffer would break.

[^no-drop]: Rust flushes a `BufWriter` in `Drop` and ignores the error there. Cove has no destructors, so the choice was between Zig's rule and flushing on every newline, which costs a system call a line and is what makes Rust's `writeln!` to standard output slow.

[^sticky-cap]: Setting `_cap` to 0 folds the failure test into the capacity compare: a failed writer has no room, so each write reaches `flush_and_write`, which returns the kept `Error`. A separate test of `_error` in the fast path would cost a load and a branch per write. Reporting a stream failure only when the buffer drains is how every buffered writer behaves, stdio included; the bytes in the buffer when it fails are dropped, as `_len` is set to 0.

[^fast-path]: Three forms were measured on the lines row: `text.len <= _cap - _len` with a separate empty-text test (3.57 ns), one compare (3.48), and one compare with the length stored after the copy (3.52); all are within the noise of each other. One compare was kept because it is the simplest correct form: it needs no second test for the null pointer. The local `len` keeps the C compiler from loading `_len` again after `memcpy`, which may alias it.

[^no-file-internals]: {fmt} 11 and later write into glibc's `FILE` buffer through its `_IO_write_ptr` fields under `flockfile`, which would give `File::write` a buffer fast path with no second buffer and no flush rule. glibc's own `putc_unlocked` macro reads the same fields, but they are private to glibc, musl's differ, and std's target files are chosen by architecture ([.agents/ssot/target-files.md](.agents/ssot/target-files.md)), so a C library cannot be told apart. `fmt::print` measured 54.30 and 26.42 ns on the first two rows, behind `FileWriter`, since it formats too.

[^lines-gap]: The disassembly of the `FileWriter` loop is a load of `_cap`, a subtract, a compare, a call of `memcpy`, a store of `_len`, then the newline's compare and store: the same steps as Rust's `write_all`. The remaining difference is about one cycle a line, likely in `memcpy`'s call, which Rust makes too. Setting the target at 0.9 records the gap instead of hiding it; closing it would need an inline copy for short texts, which plan string-update found made the C compiler stop inlining the caller.
