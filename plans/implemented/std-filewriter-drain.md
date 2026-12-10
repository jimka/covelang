---
depends-on: [std-licence-notes]
---

# FileWriter Drains by write(2) — Implementation Plan

## Overview

`io::FileWriter` stops writing its buffer through `fwrite`. A drain flushes the stream with `fflush`, so bytes written to the stream earlier come first, then writes the buffer to the stream's descriptor with `write(2)`, again after a short write or `EINTR`, all under the stream's lock. The change is in [lib/std/io.cove:141-191](lib/std/io.cove#L141) (`_flush_and_write`, `flush`, `drain`) and a new static `write_out` beside `drain`, with `flockfile` and `funlockfile` added to [lib/std/posix/io.cove](lib/std/posix/io.cove) and `write` taken from `std::posix::unistd`.

The plan is written against branch `feature/std-licence-notes` at `e25d0d90`, the tip of the unmerged stack, whose `lib/std/io.cove` and `bench/compare/` it cites; its line numbers are that commit's.

Today glibc's `fwrite` through a buffered stream fills the stream's 4 KiB buffer first, so each 64 KiB drain is two `write` calls and a 4 KiB copy.[^two-writes] With one `write` per drain, FileWriter's line-and-newline loop took 3.51 to 3.56 ns a line where it took 4.06 to 4.19, 13 to 16% less, and moved from 0.898 to 1.12 against Rust's `BufWriter`, in one run of each in this plan's measurements ([Addendum: Measurements](#addendum-measurements)). The plan also gives `bench/compare`'s stdio rows the real 64 KiB buffer that [docs/performance.md:511](docs/performance.md#L511) and [:524](docs/performance.md#L524) say they have. It adds no rows to `docs/performance.md`: one full refresh runs at the end of the stack.

**Budget (hard):** 32 lines of code in `lib/std` (lines `git diff --numstat` adds that are not blank and not only a comment, brace-only lines included), 55 with comments and blank lines. The estimate is 28: 26 in `io.cove`, 2 in `posix/io.cove` ([Addendum: Size estimate](#addendum-size-estimate)). Tests (about 45 lines in `tests/std/source/`), `bench/compare/` (6 lines) and the documents are outside the budget.

---

## Architecture Decisions

### The user's decision this plan carries out (2026-12-09)

The user chose, changing [.agents/ssot/std-io.md](.agents/ssot/std-io.md)'s rule that text is written by `fwrite`: "write(2) on drain (Recommended): every FileWriter gets the speed with no setup … about 10 lines, POSIX". FileWriter drains with one `write(2)` on the stream's descriptor: on drain it calls `fflush` on the stream first, so anything written there earlier comes first, then `write(2)` on `fileno`, retrying partial writes and `EINTR`. Every other choice below is a plan choice, open to change.

### One function writes bytes for FileWriter: `write_out`

Every place FileWriter's bytes reach the stream calls one static function, `write_out(w, data, len)`: `drain` (the buffer), the long-text path of `_flush_and_write` (a text as long as the buffer or longer, and every text of a writer of size 0) and `flush()` (through `drain`). `write_out` does, in this order:

1. `posix_io::flockfile(file)`, and `defer posix_io::funlockfile(file);`.[^lock]
2. `int fd = posix_io::fileno(file);`, -1 for a stream with no descriptor.
3. `fflush(file)`; `EOF` → `return fail(w);`.
4. While bytes remain: `errno = 0;`, then `unistd::write(fd, data, len)`, or `fwrite(data, 1, len, file)` when `fd < 0`. A positive count advances `data` and `len`. Otherwise, `EINTR` in `errno` loops again, and anything else is `return fail(w);`.
5. `return (Error){};`.

`drain` always calls `write_out`, also with nothing waiting, which is then a locked `fflush` alone. So `flush()` is `return self._error.failed() ? self._error : drain(self);`, and `fflush` comes first rather than last.[^flush-order] The precedent for the write loop is rule 7 of [.agents/ssot/paths-and-files.md:23](.agents/ssot/paths-and-files.md#L23) ("Loops over short reads and writes retry `EINTR`, and `write`/`write_bytes` write every byte or fail"), planned for `io::Fd`; std holds no such loop yet, so `write_out` is the first.

### Errors: errno's `Error`, as today

Each failure goes through the existing `fail(w)` ([lib/std/io.cove:197](lib/std/io.cove#L197)), called right after the C call that failed, so `w.error()` is `error::from_errno()` of that call, as it is today:

| What fails | `Error` |
| --- | --- |
| `fflush` of the stream | its `errno`, such as `ENOSPC` |
| `write` returns -1 | its `errno`, such as `EBADF` for a stream opened with `io::READ`, `EPIPE`, `ENOSPC` |
| `write` returns -1 with `EINTR` | none: the loop writes the rest again |
| `write` returns 0 for a nonzero length | `error::UNKNOWN` in `error::STD`: `errno` was set to 0 before the call, and `from_errno()` gives `UNKNOWN` for 0 |
| `fwrite` (a stream with no descriptor) writes nothing | its `errno`, or `UNKNOWN` when it set none |

A write that returns 0 is a failure rather than a reason to loop, since it would loop for ever.[^zero-write] `fileno`'s -1 is no failure: it selects `fwrite`.

### The stream's position and error state afterwards

The `fflush` before `write` is POSIX's rule for moving from one handle of an open file to another (POSIX.1-2024, XSH 2.5.1): the stream, the handle in use, is flushed, then the descriptor writes. Moving back needs nothing, since the descriptor changed the offset only by writing. glibc follows it: `fflush` drops the file position the stream keeps (`_offset` set to `_IO_pos_BAD` in `_IO_new_file_sync`), so a later `ftell`, `fseek` or `fwrite` on the stream asks the descriptor and lands after the drained bytes. A C probe checked it in `w`, `w+`, `a`, `r+` and `a+` modes, with and without a seek before the drain: after `fflush` and a `write` of 3 bytes on `fileno`, `ftell` counted them, and a later `fwrite`, `fseek(…, 0, SEEK_CUR)` and `fwrite` landed after them every time ([Addendum: Measurements](#addendum-measurements)).

The stream's error indicator is left alone. A failed `write(2)` is kept by the writer, `w.error()`, and does not set the stream's indicator, which `ferror` reads; there is no call that sets it.[^error-indicator] A failed `fflush` sets it, as before.

### Where `write`, `fileno`, `flockfile` and `funlockfile` come from

- `fileno` is in `std::posix::io` already ([lib/std/posix/io.cove:10](lib/std/posix/io.cove#L10)).
- `flockfile` and `funlockfile` are added there, in the same form as `fileno`: declared in Cove with POSIX's signatures and `[[export("<name>")]]`. They are POSIX additions to `stdio.h` that `-std=c2x` hides, which is that module's purpose ([.agents/ssot/c-standard-library.md:9](.agents/ssot/c-standard-library.md#L9)).
- `write` and `ssize_t` come from `std::posix::unistd`, which imports and passes on `unistd.h`. `std::io`'s own function `write` hides C's `write` in `io.cove` (spec 2.5), so `write_out` calls `unistd::write(...)`, as spec 2.5's example calls `libc::remove(path)` beside a Cove `remove`.
- `io.cove` imports `std::posix::io as posix_io`, since `std::libc::io` binds `io` there already, as [lib/std/test.cove:14](lib/std/test.cove#L14) does, and calls `posix_io::fileno(...)` as [lib/std/test.cove:378](lib/std/test.cove#L378) does. `std::io` passes on neither module, so its importers see no new name.
- `EINTR` joins `ENAMETOOLONG` in the `std::libc::errno` list at [lib/std/io.cove:17](lib/std/io.cove#L17).

POSIX defines all four functions, and glibc on x86-64, AArch64 and RISC-V 64 implements them with the same generic `libio` code, so the QEMU runs of `tests/std` check the same behaviour; `write_out` has no target file and no `#ifdef`.

### A stream with no descriptor writes through `fwrite`

A stream from `fmemopen`, `open_memstream` or `fopencookie` has no descriptor: `fileno` returns -1. `write_out` gives its bytes to `fwrite` in the same loop, under the same lock and after the same `fflush`, so a FileWriter over such a stream keeps working as it does today. `fileno`'s answer decides exactly which path a stream takes.

### Bench: the stdio rows get a real 64 KiB buffer

`open_sink` in [bench/compare/source/io_test.cove:42-48](bench/compare/source/io_test.cove#L42) calls `setvbuf(file, nullptr, _IOFBF, WRITE_BUFFER)`, and glibc ignores the size when the buffer is null, so its streams keep a 4 KiB buffer.[^setvbuf] `open_sink` gets a static array of `WRITE_BUFFER` bytes, `stream_buffer`, shared by the loops one at a time as `writer_buffer` is, and passes it to `setvbuf`. `cxx_format_fmt_print` in [bench/compare/cxx/compare.cpp:1124-1144](bench/compare/cxx/compare.cpp#L1124) has the same call and gets a static array of its own, as `cxx_pieces_ofstream`'s `buffer` is. That makes [docs/performance.md:511](docs/performance.md#L511) and [:524](docs/performance.md#L524) true of the code; their text needs no change. The FileWriter rows go through `open_sink` too, and their drains no longer use the stream's buffer.

---

## Public API

No signature changes. Two declarations are added to `std::posix::io`:

```cove
[[export("flockfile")]] void flockfile(FILE *stream);
[[export("funlockfile")]] void funlockfile(FILE *stream);
```

Behaviour changes, all in `io::FileWriter`: a drain, `flush()` and a long text reach the file by `write(2)` after an `fflush`, under the stream's lock; `flush()` flushes the stream before writing the waiting bytes; a failed `write(2)` does not set the stream's error indicator.

---

## Implementation

`write_out`, placed after `drain` in `lib/std/io.cove`, with its doc comment:

```cove
/**
 * Writes the `len` bytes at `data` to `w`'s stream, as a drain does, under the stream's lock: `fflush` first, so bytes
 * written to the stream earlier come first and the stream asks its descriptor for its position afterwards (POSIX.1-2024
 * 2.5.1), then `write(2)` on its descriptor until every byte is written, again after a short write or `EINTR`. A stream
 * with no descriptor, such as `fmemopen`'s, takes them by `fwrite`. The failure, kept, or success.
 */
static Error write_out(FileWriter *w, const char *data, size_t len) {
    File *file = w._file;
    posix_io::flockfile(file);
    defer posix_io::funlockfile(file);
    int fd = posix_io::fileno(file);    // -1 for a stream with no descriptor

    if (fflush(file) == EOF) {
        return fail(w);
    }

    while (len != 0) {
        errno = 0;    // so a write that makes no progress and sets no errno gives UNKNOWN
        ssize_t n = fd >= 0 ? unistd::write(fd, data, len) : (ssize_t)fwrite(data, 1, len, file);

        if (n > 0) {
            data += n;
            len -= (size_t)n;
        } else if (errno != EINTR) {
            return fail(w);
        }
    }

    return (Error){};
}
```

`return fail(w);` reads `errno` before the deferred `funlockfile` runs (spec 7.12: the value is computed, then the deferred statements run), and `funlockfile` sets no `errno`. This is std's first `defer`.

`drain` becomes:

```cove
/** Writes the bytes waiting in `w`'s buffer by `write_out`, after a flush of the stream, and empties the buffer. */
static Error drain(FileWriter *w) {
    size_t len = w._len;
    w._len = 0;

    return write_out(w, w._buffer, len);
}
```

---

## Ordered Implementation Steps

1. **`lib/std/posix/io.cove`.** After `fileno`, add `flockfile` and `funlockfile`, each after a blank line, with these doc comments:

    ```cove
    /** Takes `stream`'s lock for the calling thread, which may hold it already; each call needs a `funlockfile` (POSIX). */
    [[export("flockfile")]] void flockfile(FILE *stream);

    /** Gives back one `flockfile` of `stream` by the calling thread (POSIX). */
    [[export("funlockfile")]] void funlockfile(FILE *stream);
    ```

    The module comment stays. Check: `grep -c 'export(' lib/std/posix/io.cove` prints 3.

2. **`lib/std/io.cove`, imports (lines 16-18).** Replace line 17 with `import std::libc::errno { ENAMETOOLONG, EINTR };` and add after it:

    ```cove
    import std::posix::io as posix_io;    // fileno, flockfile and funlockfile, for FileWriter's drains
    import std::posix::unistd;            // write(2) and ssize_t; std::io's own write hides C's, so unistd::write
    ```

    In the module comment (lines 5-11), after "and FileWriter, a stream behind string::Writer", add ", which drains its buffer with write(2) on the stream's descriptor". Do not add the modules to the export list on line 21.

3. **`lib/std/io.cove`, `write_out` and `drain`.** Replace `drain` (lines 185-191) with the `drain` of Implementation, and add `write_out` with its doc comment after it, a blank line between.

4. **`lib/std/io.cove`, `_flush_and_write` (lines 141-164).** Replace line 157 with `return write_out(self, text.data, text.len);`. In its doc comment, replace "or written with `fwrite` when it is as long as the buffer or longer" with "or written by `write_out`, as the waiting bytes are, when it is as long as the buffer or longer".

5. **`lib/std/io.cove`, `flush()` (lines 166-176).** Replace the body with `return self._error.failed() ? self._error : drain(self);` and the doc comment with:

    ```cove
    /**
     * Flushes the stream, then writes the waiting bytes to its descriptor, as a drain does: the first failure, kept, or
     * success. The stream's own `close` still reports its errors.
     */
    ```

6. **`lib/std/io.cove`, `FileWriter`'s doc comment (lines 81-86).** Replace "and the stream is written only when the buffer must drain." with "and the stream is written only when the buffer must drain: the stream is flushed, so its own bytes come first, then the buffer goes to its descriptor by one `write(2)`, under the stream's lock." Keep the rest. Check: `grep -n 'fwrite' lib/std/io.cove` shows no line inside `impl FileWriter`, `drain` or the struct's comment, only `write_out`'s `fwrite` for a stream with no descriptor and `File`'s own methods.

7. **`tests/std/source/memory_stream.cove` and `io_test.cove`.** Create `memory_stream.cove`, and add `import memory_stream;` and the two new tests of Expected Behaviour to `io_test.cove` after `a_file_writer_keeps_its_first_failure` (line 450), all as [Addendum: Tests](#addendum-tests) gives them. `io_test.cove` imports `std::posix::io as posix_io` already (line 14). Check: `cove test --filter io_test` in `tests/std` passes, and the new tests' names appear in its output.

8. **`bench/compare/source/io_test.cove`, `open_sink` (lines 41-48).** Before `open_sink`'s doc comment add:

    ```cove
    /** The stdio buffer of open_sink's streams, which the loops share, one at a time. */
    static char stream_buffer[WRITE_BUFFER];
    ```

    and replace line 45 with these two lines:

    ```cove
        // An array of ours: with a null buffer glibc ignores the size and keeps its own of st_blksize bytes, 4 KiB here.
        (void)setvbuf(file, stream_buffer, _IOFBF, WRITE_BUFFER);    // fails only for a mode C does not define
    ```

9. **`bench/compare/cxx/compare.cpp`, `cxx_format_fmt_print` (line 1132).** Add `static char buffer[WRITE_BUFFER];` as the function's first line, as `cxx_pieces_ofstream` has (line 1088), and pass `buffer` instead of `nullptr` to `std::setvbuf`. Check: `grep -n 'setvbuf' bench/compare/` shows no `nullptr`.

10. **Documents**, as Documentation Impact lists, then `.agents/ssot/std-io.md`, `.agents/ssot/README.md` and `.agents/ssot/c-standard-library.md`.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `lib/std/io.cove` |
| Modify | `lib/std/posix/io.cove` |
| Create | `tests/std/source/memory_stream.cove` |
| Modify | `tests/std/source/io_test.cove` |
| Modify | `bench/compare/source/io_test.cove` |
| Modify | `bench/compare/cxx/compare.cpp` |
| Modify | `docs/std/io.md` |
| Modify | `docs/std/posix.md` |
| Modify | `docs/rationale.md` |
| Modify | `.agents/ssot/std-io.md` |
| Modify | `.agents/ssot/README.md` |
| Modify | `.agents/ssot/c-standard-library.md` |

---

## Expected Behaviour

All are `tests/std` tests, run in every `make test` configuration of `tests/std` (debug, release, UBSan, the wider flags and the QEMU targets).

**New: a drain comes between the stream's own writes** (`a_file_writer_drain_comes_between_the_streams_own_writes`). A `temp_file` stream and a FileWriter over it with a 4-byte buffer:

| Step | After the step |
| --- | --- |
| `file.write("ab")`, `file.seek(0, io::FROM_CURRENT)` (glibc now keeps the position), `file.write("c")` | `ab` in the file, `c` in the stream's buffer |
| `fw.write("defg")` | the writer's buffer is full; the file unchanged |
| `fw.write("h")` | drains: `c`, then `defg`; `reached` is 7 |
| `file.write("ij")`, `file.seek(0, io::FROM_CURRENT)` | 9: the stream writes after the drained bytes, and its seek does not go back to its old position |
| `fw.flush()` | 10: the stream flushed (nothing waits), then `h` |

The file reads back `abcdefgijh`. Without the `fflush` first it would read `abdefgcijh`. If the stream kept its position from before the drain (3), `reached` would read 3 instead of 7, and the seek after `ij` would move the file's offset back.

**New: a stream with no descriptor** (`a_file_writer_over_a_stream_with_no_descriptor_writes_through_the_stream`). `memory_stream::fmemopen` over 16 zeroed bytes in `"w"`; `posix_io::fileno(file)` is -1; a FileWriter with a 4-byte buffer writes `"abc"`, then `"defgh"` (drains `abc`, then writes the 5 bytes as one long text), then flushes: every call succeeds, and the memory holds the C string `"abcdefgh"`.

**Kept, unchanged:** the eight FileWriter tests at lines 328-462 pass as they are. Over a `/dev/null` stream opened with `io::READ`, `flush()` and the draining write still fail with `EBADF` in `error::ERRNO`, now from `write(2)` on a read-only descriptor, and every later call returns the same `Error`. A writer of size 0 still writes each text at once (`reached` 3, then 4).

**Not unit-tested:** `EINTR` and a short `write` need a signal or a full pipe at the right moment; the loop's two branches are read in review. A zero-byte `write` cannot be produced on Linux.

---

## Verification

1. `make PROFILE=release` in the worktree, under the heavy lock.
2. In `tests/std`, under the lock: `cove test --filter io_test`, then `cove test --release --filter io_test`, both passing with the new tests; no full `make test` on this machine.
3. Size: `git diff --numstat` for `lib/std/` and a count of the added lines that are not blank and not only a comment: at most 32, and at most 55 lines in all.
4. `grep -n 'setvbuf' bench/compare/source/io_test.cove bench/compare/cxx/compare.cpp`: both pass an array.
5. Gain, one run under the lock in a copy of `bench/compare` (release profile): `cove test --bench --filter io_test::writes_lines`. `FileWriter, a line and a newline` reads about 3.5 ns and its ratio against `BufWriter::write_all twice (Rust)` 1.0 or above (0.849 at cf99b5bf, 1.12 in this plan's run). This is a check, not a row to paste.
6. Doc examples: `report.cove` and `sum.cove` in `docs/std/io.md` still compile through `make test`'s document check where `make test` runs; locally `cove build` each into a scratch directory.
7. `tests/project/test_vscode.sh`'s doc-comment check covers `write_out`, `flockfile` and `funlockfile`: each has a doc comment (step 1, Implementation).

---

## Documentation Impact

- **`docs/std/io.md`.**
    - Intro (lines 5-13): after "written with `fwrite` and its length", add "(a `FileWriter` drains its buffer with `write(2)`, [below](#buffered-writes-filewriter))"; in the list of imports add "and, for `FileWriter`'s drains, `std::posix::io` and `std::posix::unistd`, passing on none of their names".
    - FileWriter, first paragraph (lines 284-289): after "the stream is written only when the buffer must drain", add: "A drain flushes the stream, so bytes written to it before come first, then writes the buffer to the stream's descriptor with one `write(2)`, again only after a short write or `EINTR`, under the stream's lock, so another thread's stdio call on the stream comes before or after it. One system call per buffer: `fwrite` through a buffered stream fills the stream's own buffer first, and glibc's 4 KiB one made each drain of 64 KiB two calls and a copy. A stream with no descriptor, such as `fmemopen`'s, takes the bytes by `fwrite`."
    - Method table (lines 294-295): `w.write(text)`'s "or writes it to the stream" → "or writes it to the stream's descriptor"; `w.flush()`: Does "flushes the stream, then writes the waiting bytes to its descriptor", Cost "a call: `fflush` and `write`".
    - Example table (lines 302, 304): "each by one `fwrite`" → "each by one `write`"; the flush row's Written column → "`fflush`, then `\n`".
    - After the paragraph at lines 306-309, add: "After a drain, the stream's own calls see the file as the descriptor left it: `ftell` counts the drained bytes, and the next `fwrite` or `fseek` starts after them, as POSIX's rules for a stream and its descriptor give (POSIX.1-2024, 2.5.1)."
    - Failure paragraph (lines 328-332): after "The stream's own `close` still reports its errors.", add "A failed `write` is kept by the writer and does not set the stream's error indicator, which `ferror` reads." In the table at lines 334-339 change "(`EBADF` on glibc)" to "(`EBADF`, from `write` on a descriptor opened for reading)".
    - The quoted figures at lines 360-363 stay: they match rows 140, 142, 377 and 379 of `docs/performance.md` (ratios 0.983 and 0.945 give 1.02 and 1.06; 3.99 and 3.89 give "a quarter"). The refresh at the end of the stack measures them again.
- **`docs/std/posix.md` (lines 9-11).** "starting with `fileno`" → "`fileno`, `flockfile` and `funlockfile`".
- **`docs/rationale.md`, The standard library.**
    - Cost (line 1446): after "with a call of an out-of-line function when the buffer must drain", add "; a drain is one `write(2)` per buffer, after an `fflush` and a lock of the stream, which cost no system call when nothing else wrote to it. `std::io` reads `unistd.h` for it, about 30 to 40 ms of a cold build's first header read, nothing once the header cache holds it (plan `std-filewriter-drain`'s measurements)".
    - Not chosen, after the `FileWriter` that flushes by itself (line 1458), two bullets:
        - "Draining a `FileWriter` with `fwrite`, its first form: glibc's `fwrite` through a buffered stream fills the stream's buffer first, so a drain of 64 KiB through the default 4 KiB buffer was two `write` calls and a 4 KiB copy, and writing a line and its newline took 4.06 to 4.19 ns against 3.51 to 3.56 with one `write`, where Rust's `BufWriter` took 3.65 to 3.94 (plan `std-filewriter-drain`'s measurements, 2026-12-09, Ryzen 9 7900, WSL2)."
        - "Telling programs to give a `FileWriter` an unbuffered stream with `setvbuf`: as fast, but every program would need the step, and `stdout`'s buffer is shared with the rest of the program."
    - The bullet on a `File` over descriptors (line 1455) stays true: a FileWriter flushes the stream before writing its descriptor, so mixed output stays in order.
- **`docs/performance.md`.** No change. Lines 511 and 524 become true of the code; the tables, measured at cf99b5bf, keep the 4 KiB figures until the refresh at the end of the stack.
- **For the refresh at the end of the stack**, not this plan: three quotes may stop holding once the tables change. [docs/std/io.md:217-218](docs/std/io.md#L217) says `Builder::printf` with a `FileWriter` takes "less than half of `fprintf`'s time a line": 0.42 at cf99b5bf, 0.535 in this plan's run, where `fprintf` gained 6% from the 64 KiB buffer. [docs/std/io.md:361-363](docs/std/io.md#L361) gives "a quarter of the time of an `fwrite` per piece" (0.29 in this plan's run) and "1.02 to 1.06 times the time of Rust's `BufWriter`" (1.02 in this plan's run). The refresh rewrites each from its own tables.
- **`.agents/ssot/std-io.md`.**
    - Summary line: "text written by `fwrite`" → "text written by `fwrite`, a `FileWriter`'s drains by `write(2)` after an `fflush`".
    - Decisions: a new paragraph, "FileWriter drains by `write(2)` (user decision, 2026-12-09, replacing 'text written by `fwrite`' for FileWriter): on drain it calls `fflush` on the stream first, so anything written there earlier comes first, then `write(2)` on `fileno`, retrying partial writes and `EINTR`; one system call per buffer, where `fwrite` through a buffered stream made two and a 4 KiB copy."
    - Plan choices: "From plan `std-filewriter-drain` (2026-12-09): one static `write_out` writes every byte FileWriter sends, under `flockfile`, `fflush` first; `flush()` is a drain, so `fflush` comes before the waiting bytes; `errno` is set to 0 before each `write`, so one that writes nothing is `UNKNOWN` rather than a loop; a stream with no descriptor (`fileno` -1) takes the bytes by `fwrite` in the same loop; a failed `write` does not set the stream's error indicator; `std::io` imports `std::posix::io as posix_io` and `std::posix::unistd`, passing neither on; std's first `defer`; reading `unistd.h` costs a cold check of a one-line program about 30 to 40 ms, nothing once cached." In the `std-io-str` sentence, replace "and `flush()` writing it" with "and `flush()` writing it (by `write(2)` since plan `std-filewriter-drain`)".
- **`.agents/ssot/README.md` (line 34).** The std::io line gets the same summary change as `std-io.md`'s first line.
- **`.agents/ssot/c-standard-library.md` (line 9).** "starting with `fileno`" → "`fileno`, then `flockfile` and `funlockfile` (plan `std-filewriter-drain`, 2026-12-09)".

---

## Potential Challenges

- **Name clash with `io::write`.** A bare `write` in `io.cove` names `std::io`'s own function; call `unistd::write`. The variant used for the measurements compiled this way with no warning.
- **`defer` with `return fail(w)`.** The return value is computed before `funlockfile` runs, so `errno` is the failed call's; keep `fail` in the `return` statement rather than after a separate unlock.
- **A test that counts on `fwrite`'s `EBADF`.** The `/dev/null` tests now get `EBADF` from the kernel; the code is the same, `EBADF` in `error::ERRNO`.

---

## Critical Files

- [lib/std/io.cove:81-202](lib/std/io.cove#L81): FileWriter, `drain`, `fail`.
- [lib/std/posix/io.cove](lib/std/posix/io.cove): the form of `fileno`'s declaration, which `flockfile` and `funlockfile` copy.
- [lib/std/test.cove:12-14](lib/std/test.cove#L12) and [:378](lib/std/test.cove#L378): the precedent for importing `std::posix::unistd` and `std::posix::io as posix_io` in a std module and calling `posix_io::fileno`.
- [.agents/ssot/paths-and-files.md:23](.agents/ssot/paths-and-files.md#L23): rule 7, the `EINTR` and short-write rule `write_out` follows.
- [tests/std/source/io_test.cove:233-462](tests/std/source/io_test.cove#L233): `contents`, `reached` and the FileWriter tests.
- [bench/compare/source/io_test.cove:25-48](bench/compare/source/io_test.cove#L25): `WRITE_BUFFER`, `writer_buffer`, `open_sink`.

---

## Non-Goals

- **`File`'s own writes** (`write`, `write_line`, `write_bytes`, `printf`) stay on stdio: they keep stdio's order with every other call on the stream ([docs/rationale.md:1457](docs/rationale.md#L1457)).
- **Rows and tables in `docs/performance.md`.** None added and none pasted; the refresh at the end of the stack measures the stdio rows over 64 KiB and the FileWriter rows over `write(2)`, and rechecks the figures `docs/std/io.md` quotes.
- **`writev` of the waiting bytes and a long text in one call.** A text as long as the buffer is rare in FileWriter's use, and one `write` each keeps one loop.
- **Avoiding `unistd.h`** by declaring `write` in Cove: the 30 to 40 ms fall only on a cold header cache, and `std::posix::io` holds `stdio.h`'s additions, not `unistd.h`'s.
- **Setting the stream's error indicator** after a failed `write`: C and POSIX have no call for it.
- **Descriptors as a type (`io::Fd`)**: tier 2's plan ([.agents/ssot/paths-and-files.md](.agents/ssot/paths-and-files.md), rule 4).

---

## Addendum: Tests

`tests/std/source/memory_stream.cove`, new, since a test file takes no `[[export]]` (spec 7.8); `heap_only.cove` is the precedent for a helper module in `tests/std/source`:

```cove
// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// A stream with no descriptor for io_test, through fmemopen, which -std=c2x hides; a test file takes no [[export]].
import std::libc::io;

/** fmemopen (POSIX): a stream with no descriptor over the `size` bytes at `buffer`; null, with errno, on failure. */
[[export("fmemopen")]] FILE *fmemopen(void *buffer, size_t size, const char *mode);
```

The two tests, appended to `tests/std/source/io_test.cove` after `a_file_writer_keeps_its_first_failure`, with `import memory_stream;` added after `import std::test;` (line 18). Both passed against the measured variant in debug and `--release`, and also against today's `fwrite` drain, so they pin behaviour that holds before and after:

```cove
[[test]] void a_file_writer_drain_comes_between_the_streams_own_writes() {
    io::File *file, io::Error opened = io::temp_file();
    test::succeeded(opened);
    char buffer[4];
    io::FileWriter fw = io::FileWriter::make(file, buffer, sizeof buffer);

    // "ab" and "c" reach the stream's buffer, around a seek, after which glibc keeps the stream's position.
    test::succeeded(file.write("ab"));
    test::succeeded(file.seek(0, io::FROM_CURRENT));
    test::succeeded(file.write("c"));

    // "defg" fills the writer's buffer; "h" drains it: the stream's "c" first, then "defg".
    test::succeeded(fw.write("defg"));
    test::succeeded(fw.write("h"));
    test::equal<long>(reached(file), 7);

    // The stream's next write and seek follow the drained bytes; flush adds "h" after them.
    test::succeeded(file.write("ij"));
    test::succeeded(file.seek(0, io::FROM_CURRENT));
    test::equal<long>(reached(file), 9);
    test::succeeded(fw.flush());
    test::equal<long>(reached(file), 10);

    char got[16];
    test::equal_text(contents(file, got, sizeof got), "abcdefgijh");
    test::succeeded(file.close());
}

[[test]] void a_file_writer_over_a_stream_with_no_descriptor_writes_through_the_stream() {
    char memory[16] = {};
    io::File *file = memory_stream::fmemopen(memory, sizeof memory, "w");
    test::require(file != nullptr);
    test::equal<int>(posix_io::fileno(file), -1);
    char buffer[4];
    io::FileWriter fw = io::FileWriter::make(file, buffer, sizeof buffer);
    test::succeeded(fw.write("abc"));
    test::succeeded(fw.write("defgh"));
    test::succeeded(fw.flush());
    test::equal_c_text(memory, "abcdefgh");
    test::succeeded(file.close());
}
```

---

## Addendum: Measurements

One run of each, 2026-12-09, Ryzen 9 7900, WSL2, under the heavy lock, by `cove test --bench --filter io_test::writes_` in copies of `bench/compare` at `e25d0d90` (release profile, default flags, clang 20, the study's prebuilt Rust, C++ and Zig archives). "Before" is today's `lib/std` and `open_sink`; "after" is the variant of this plan's Implementation (`write_out`, `flockfile`, `defer`) with `open_sink`'s static `stream_buffer`. The C++ archive was not rebuilt, so `fmt::print` still had the 4 KiB buffer in both.

| Row | Before (ns) | After (ns) |
| --- | --- | --- |
| FileWriter, a line and a newline (its four pairs) | 4.06 to 4.19 | 3.51 to 3.56 |
| BufWriter::write_all twice (Rust), and its ratio | 3.65, 0.898 | 3.94, 1.12 |
| File.Writer writeAll (Zig), lines, ratio | 1.03 | 1.22 |
| fputs and fputc (C), lines | 19.54 | 11.42 |
| File::write_line, a line | 17.61 | 9.54 |
| FileWriter, 8 writes a line (its four pairs) | 12.47 to 13.39 | 12.39 to 12.66 |
| BufWriter::write_all (Rust), pieces, ratio | 0.931 | 0.982 |
| fwrite per piece (C) | 50.16 | 43.81 |
| Builder printf, FileWriter write (its four pairs) | 33.78 to 36.30 | 36.69 to 37.15 |
| fprintf (C), and its ratio | 73.62, 2.16 | 69.25, 1.87 |

The lines row gains 13 to 16%. `File::write_line` and the C rows gain from the 64 KiB stream buffer alone. The formatted rows' std side read 1 to 9% slower, near the "before" run's spread of ±5.2%; its writes and drains are the lines row's, which gained, so this is likely layout or noise, and the refresh at the end of the stack should confirm it.

A cold `cove check` of a one-line program importing `std::io` (header cache emptied each time, two sets of 3 and 4 runs): 0.97 to 1.01 s before, median 1.00, and 0.97 to 1.06 s after, median 1.04; importing `std::posix::unistd` beside `std::io` with today's `lib/std` gave 1.03 to 1.04. So reading `unistd.h` for `std::io`'s C file costs about 30 to 40 ms on a cold header cache, and nothing once cached (a warm check took 0.08 to 0.09 s).

The C probe (`fflush`, then `write(fileno(f), "XYZ", 3)` between stream writes, glibc 2.39):

```text
w   seek=0 read=0 ftell=9 file=abcdefXYZghijkl
w   seek=1 read=0 ftell=9 file=abcdefXYZghijkl
w+  seek=1 read=0 ftell=9 file=abcdefXYZghijkl
a   seek=1 read=0 ftell=9 file=abcdefXYZghijkl
r+  seek=1 read=1 ftell=11 file=01abcdefXYZghijkl
a+  seek=1 read=1 ftell=19 file=0123456789abcdefXYZghijkl
```

`seek=1` puts an `fseek(f, 0, SEEK_CUR)` between the stream's writes before the drain, so glibc holds a position; `read=1` reads two bytes of a 10-byte file first.

---

## Addendum: Size estimate

Lines of code `git diff --numstat` adds in `lib/std`, not blank and not only a comment:

| Change | Lines |
| --- | --- |
| `posix/io.cove`: `flockfile`, `funlockfile` | 2 |
| `io.cove`: the `errno` list line, two imports | 3 |
| `io.cove`: `write_out` | 20 |
| `io.cove`: `drain`'s return, `_flush_and_write`'s long-text return, `flush()`'s body | 3 |
| **Total** | **28** |

Comments and blank lines add about 17: `write_out`'s doc comment (6), the two declarations' (2), the changed doc comments of `FileWriter`, `_flush_and_write`, `flush` and `drain` (net about 3), and blank lines (6). `flush()` loses four lines, which `git diff --numstat` counts as removed.

---

## Notes

[^two-writes]: From the study of the rows where std is behind (bench-gaps, 2026-12-09, section 3). `open_sink`'s streams keep glibc's 4 KiB buffer, and glibc's `fwrite` through a buffered stream fills it first, so strace showed each 64 KiB drain as a `write` of 4,096 bytes and one of 61,440, 1,471 such pairs. Filling FileWriter's buffer to exactly 64 KiB before draining did not help, since glibc splits whole buffers too. With the stream unbuffered, std read 3.33 to 3.46 ns a line against `BufWriter`'s 3.28 to 3.45 (ratio 0.949 to 1.04), where it was 3.83 to 3.99 against 3.17 to 3.52: about 0.5 ns a line, 13%. `-fno-plt` changed nothing measurable.

[^lock]: `fwrite` holds the stream's lock for the whole drain, so another thread's stdio call on the same stream lands before or after it. `fflush` then `write` without the lock would let such a call put bytes into the stream between them, or, for a pipe written in parts, between the parts. The stream's lock is recursive (POSIX `flockfile`), so `fflush` and the no-descriptor `fwrite` take it again inside. Uncontended, and in a process with one thread, where glibc skips the lock, it costs a few nanoseconds per drain of 64 KiB.

[^flush-order]: Today `flush()` writes the waiting bytes with `fwrite`, then calls `fflush`. With the descriptor, the waiting bytes never enter the stream's buffer, so the stream must be flushed first for its own earlier bytes to come first; after the `write` there is nothing left to flush. `drain` calling `write_out` also when nothing waits keeps `flush()` one line; on the slow path of a writer of size 0 it means two `fflush` calls per write, of an empty stream buffer, which cost no system call.

[^zero-write]: POSIX allows `write` to return 0 for a nonzero length only on some special files; Linux does not for regular files, pipes or sockets. glibc's own write loop would spin on it; Rust's `write_all` reports `WriteZero`. Setting `errno` to 0 before the call lets the existing `from_errno()` rule, `UNKNOWN` when `errno` is 0, give it an honest code with no new error constant.

[^error-indicator]: Today a failed `fwrite` sets the stream's indicator, and glibc may keep the unwritten bytes in the stream's buffer for `fclose` to try again. Neither was documented, and std's rule is that the writer's `error()` holds the failure ([.agents/ssot/std-io.md](.agents/ssot/std-io.md)). C and POSIX have no call that sets the indicator (glibc's `__fseterr` is internal).

[^setvbuf]: Checked in the study: 200,000 `fputc`s after that `setvbuf` came out as 48 writes of 4,096 bytes. glibc allocates the buffer itself only when it is first needed, with the size `st_blksize` gives, and drops the size passed with a null buffer. A static array is needed because the buffer must outlive the stream, and one array serves every loop since each closes its stream before the next opens one.

---

## Implementation Notes

- **A stream with no descriptor is flushed after its `fwrite` (deviation).** The plan's `write_out` gives such a
  stream's bytes to `fwrite` after the `fflush`, so `flush()` left them in the stream's own buffer: a `FileWriter` over
  `fmemopen` that wrote `"ij"` and flushed showed nothing in the memory until the stream closed, where today's
  `fwrite`-then-`fflush` showed it. The plan's test missed it because its last `flush()` had nothing waiting. The
  invariant restored: after `flush()` succeeds, every byte the writer took has left the stream's buffer, for every
  stream. `write_out`'s last line is `return fd < 0 && fflush(file) == EOF ? fail(w) : (Error){};`, no line more than
  the plan's `return (Error){};`; it reads only `fd`, which the plan's loop already reads, and a stream with a
  descriptor takes the same path as before. The no-descriptor test gained a third step, `"ij"` then `flush()`, checked
  before `close`, which failed against the plan's code and passes now. The doc comment, `docs/std/io.md` and the ssot's
  plan choices say "by `fwrite`, then `fflush`".
- **Tests first.** As the plan says, its two tests pass against the old `fwrite` drain too, so they guard the change
  rather than fail first. A mutant of the new `write_out` without its first `fflush` failed both (`abdefgcijh`, and an
  empty memory), so they pin the order and the no-descriptor path.
- **Comments edited in place.** Reflowing the changed doc comments whole made `git diff --numstat` count 59 added lines
  in `lib/std`, past the 55 of the budget; each insertion now rewraps only the lines it touches, leaving two short lines
  (the module comment's and `FileWriter`'s). Size: 53 added, 17 removed; 28 lines of code (budget 32, total 55), before the `errno` fix below.
- **Audit rounds 1 and 2 (B1): the failure paths through `fflush` are tested.** The invariant: a failure of the
  stream's own `fflush` in a drain, before the `write` or, for a stream with no descriptor, after the `fwrite`, is kept
  as errno's `Error` and returned by every later call, and a failed `write(2)` leaves the stream's error indicator
  clear. No code changed. Round 1 added a `/dev/full` test with the stream's own `"xy"` waiting (the draining write and
  `flush()` return `ENOSPC`), a 4-byte `fmemopen` that `"defgh"` overflows (the same), and a check of `ferror(in) == 0`
  after the read-only test's `EBADF`; all three fail against the old `fwrite` drain, and the `fmemopen` one against a
  `write_out` without its last `fflush`. The `/dev/full` test does not isolate the first `fflush`, since a `write(2)`
  there fails with the same `ENOSPC`, so round 2 added a pipe with room for one byte: the stream's `"xy"` cannot be
  flushed (`EAGAIN`, a write of 2 bytes being atomic) while the writer's `"a"` could be written; it fails against a
  `write_out` that ignores its first `fflush`. That test needs `fdopen`, which `-std=c2x` hides, so the plan's helper
  `memory_stream.cove` became `posix_streams.cove`, holding `fmemopen` and `fdopen` (deviation in the file table).
- **Docs on the error indicator (audit round 2, F1).** `docs/std/io.md` and the ssot said a failed `write` leaves the
  indicator clear, which reads as `w.write` and is false when the drain fails in the stream's `fflush` or `fwrite`; they
  now say `write(2)`, and that a failed `fflush`, or `fwrite` without a descriptor, sets it as stdio does.
- **`errno` given back after a write that succeeds (after the audit, at the coordinator's request).** The plan's
  `errno = 0` before each write left `errno` at 0 after a drain that succeeded, which C23 7.5 forbids a library
  function. The invariant: a `write_out` that succeeds leaves `errno` as its caller had it, or as `fileno` set it when a
  stream with no descriptor took no write; a failure leaves the failed call's `errno`, which `fail` keeps. `write_out`
  saves `errno` first, before `fileno` can set it, and stores it back after each write that makes progress; the
  `EINTR` and failure branches read `errno` before any restore, so they see the call's own value. Two lines, bringing
  `lib/std` to 55 added lines, 30 of them code, the budget's total exactly. The test
  `a_file_writer_that_succeeds_leaves_errno_as_it_was` sets `EDOM` before a drain and a flush over a file and before a
  drain over `fmemopen`, and fails both without the change and with `errno` saved after `fileno` (it reads `EBADF`).
- **Measurements (2026-12-10, Ryzen 9 7900, WSL2).** `cove test --bench --filter io_test::writes_` in copies of
  `bench/compare` (release profile, default flags, clang 20), each run alone under the heavy lock, two rounds of three
  variants run in turn: "before" is `cf7c4273`'s `lib/std` and bench (4 KiB stdio buffer), "middle" the old `fwrite`
  drain with this branch's bench (64 KiB stdio buffer), "after" this branch. The Rust, Zig and C++ archives were built
  fresh at default flags, the C++ one from each variant's `compare.cpp`. A third round was stopped, waiting on the lock,
  since the first two did not overlap. Figures are std's four pairs over both rounds, in ns:

    | Row | Before | Middle | After |
    | --- | --- | --- | --- |
    | FileWriter, a line and a newline | 3.63 to 3.84 | 4.13 to 4.24 | 3.14 to 3.30 |
    | its ratio, BufWriter::write_all twice (Rust) | 0.934 to 0.937 | 0.841 to 0.880 | 0.973 to 0.997 |
    | FileWriter, 8 writes a line | 12.03 to 12.61 | 12.42 to 12.71 | 10.98 to 11.89 |
    | its ratio, BufWriter::write_all (Rust) | 0.972 to 0.980 | 0.924 to 0.949 | 0.995 to 1.010 |
    | fwrite per piece (C) | 49.88 to 50.51 | 42.65 to 43.53 | 42.80 to 43.81 |
    | fputs and fputc (C), lines | 18.85 to 19.46 | 10.62 to 10.91 | 9.80 to 11.07 |
    | File::write_line, a line | 16.64 to 17.52 | 9.16 to 9.17 | 9.14 to 9.40 |
    | Builder printf, FileWriter write | 34.80 to 36.24 | 34.89 to 36.60 | 36.32 to 36.84 |
    | its ratio, fprintf (C) | 2.08 to 2.12 | 1.78 to 1.84 | 1.79 to 1.82 |

    The lines row takes 13% less (median 3.73 to 3.22) and reaches parity with Rust's `BufWriter` (0.973 to 0.997,
    the plan's check asked for 1.0 or above, which its own run reached once at 1.12); the eight-piece row takes 4% less.
    The middle column shows the 64 KiB stdio buffer alone makes the old drain slower (a 64 KiB `memcpy` into the
    stream's buffer per drain), so the gain is the `write(2)`. The formatted row's std side reads 1 to 2% slower, as in
    the plan's run, within the runs' spread. `fprintf` gains 13% from the 64 KiB buffer, so `Builder::printf` with a
    `FileWriter` now takes 0.55 of its time: `docs/std/io.md`'s "less than half of `fprintf`'s time a line" became
    false and now reads "about half" (still true of `docs/performance.md`'s table, 0.42 to 0.46, until the refresh).
- **Commits.** The bench's 64 KiB stdio buffer is its own code commit, since it stands without the drain change.
