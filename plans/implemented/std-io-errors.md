---
depends-on: [std-error, const-self]
---

# std::io Errors as Values — Implementation Plan

## Overview

`std::io` ([lib/std/io.cove](lib/std/io.cove)) stops reporting errors as C does (`NULL`, `EOF`, -1 or a short count, plus `errno`) and follows the `std::error` convention of [plans/std-error.md](plans/std-error.md): a function that can fail returns its values first and an `Error` last, through Cove's multiple return values (spec 6.2–6.4). `io::File *f, io::Error e = io::open_file(path, io::READ);` then `e.failed()`. The `Error` is `(Error){}` on success. On failure it is `error::from_errno()`, read only after the C call has failed. End of file stays C's `EOF`, null line or short count with a success `Error`, and the new method `read_exact` is the one read that reports an early end of file, as `error::END_OF_FILE`. `std::io` passes on `std::error`'s `Error`, so importers write `io::Error`.

The change is the library file, the three existing `std::io` tests rewritten (a run test, a must-use diagnostics test and a project test), one line of `tests/run/named_varargs/main.cove`, and documentation: [docs/std/io.md](docs/std/io.md), [docs/std/README.md](docs/std/README.md), the tour, the rationale, From C to Cove, [CLAUDE.md](CLAUDE.md) and [NOTES.md](NOTES.md). Neither the compiler nor the spec changes. A prototype of the whole design, built on `main` (5cd69ca) against a prototype of `std::error`, passed every test and example given here.[^prototype]

**Budget (hard): 0 lines of `src/`.** `lib/std/io.cove`: at most **100 code lines** (lines that are neither blank nor comments, braces included) and **190 lines in all**; today it has 67 and 140, and the prototype has 97 and 183 (104 lines added, 61 removed). Tests are about 240 lines and docs about 170.

---

## Decisions Made by the User

Made on 2026-11-22; not open, except what is marked as a plan choice (relabelled 2026-11-22).

1. `std::io` moves to the `std::error` convention. This reverses the decision that `std::io` reports errors as C does (CLAUDE.md, "Decisions already made", the `std::io` bullet), which this plan rewrites.
2. Writes stay `[[discardable]]`: `io::printf(…);` keeps working with no handling, and its `Error` is dropped without a warning.
3. End of file is not an error. `getc`, `read_line` and `read_bytes` report it as C does (`io::EOF`, a null line, a short count) with a success `Error`. The `Error` is set only for a real read error, and `ferror` is called only on the path where C reported `EOF`, a null line or a short count, never on the normal path.
4. `read_exact(buffer, size)` is added, as Rust splits `read` and `read_exact`. It returns `error::END_OF_FILE` in `error::STD` when the file ends before `size` bytes, and the read error otherwise.
5. `errno` is read only on the failure path, through `error::from_errno()`, so a successful call costs what its C call costs.
6. A failure never reads as success: `std::error`'s `from_errno()` returns a std-domain code (working name `error::UNKNOWN`) when `errno` is 0 after a failure. The amended `std-error` plan adds that guard; `std::io` relies on it and adds no code of its own for it.
7. The `printf`s return only an `Error`, without the number of characters written.

Plan choices, not the user's and open to change (relabelled 2026-11-22): `write_bytes` returns only an `Error`, and `eof()` and `error()` are removed.

---

## Architecture Decisions

### Keep `std::io`'s shape; change only results and bodies

The precedent is `std::io` itself ([lib/std/io.cove](lib/std/io.cove)) and the plan that designed it ([plans/implemented/std-io-api.md](plans/implemented/std-io-api.md)): one `inline` wrapper per C call, `[[discardable]]` writes, a listed re-export of what the API's results need. Names, parameters, `Mode`, `Origin`, the mode table, the named-variadic `printf`s (spec 7.6) and the `io::remove`/`io::rename` calls of the hidden C names all stay. Only result types and bodies change, plus one method added and two removed. The value-then-`Error` results follow the convention of [plans/std-error.md](plans/std-error.md), whose `parse_port` example is the pattern for each body.

### Every result shape, and what stays C's

| Function | Today | After |
| --- | --- | --- |
| `open_file(path, mode)`, `temp_file()` | `File *` | `(File *, Error)` |
| `remove(path)`, `rename(old, new)` | `int` | `Error` |
| free `printf`, `write`, `write_line` | `int` (discardable) | `Error` (discardable) |
| method `printf`, `write`, `write_line`, `putc` | `int` (discardable) | `Error` (discardable) |
| `write_bytes(data, size)` | `size_t` (discardable) | `Error` (discardable)[^write-bytes] |
| `getc()` | `int` | `(int, Error)` |
| `read_line(buffer, size)` | `char *` | `(char *, Error)` |
| `read_bytes(buffer, size)` | `size_t` | `(size_t, Error)` |
| `read_exact(buffer, size)` | (new) | `Error` |
| `seek(offset, origin)`, `flush()`, `close()` | `int` | `Error` |
| `tell()` | `long` | `(long, Error)` |
| `rewind()`, `clear_error()` | `void` | `void` |
| `eof()`, `error()` | `bool` | removed[^drop-eof-error] |

A value beside a failed `Error` is what the C call returned: `NULL`, `EOF`, -1 or the short count. The convention allows this ("zero or null, unless the function's documentation says otherwise"), and every doc comment says it.[^c-value] The `printf`s no longer return the number of characters written.[^printf-count]

### Each body is the C call, then one test of its result

The C result is tested once, as C callers test it. The `Error` is `error::from_errno()` when the test says the call failed, else `(Error){}`:

| Function | C call | Failed when |
| --- | --- | --- |
| `open_file`, `temp_file` | `fopen`, `tmpfile` | the stream is `nullptr` |
| `remove`, `rename`, `seek` | `io::remove`, `io::rename`, `fseek` | the result is not 0 |
| free `printf`, method `printf` | `vprintf`, `vfprintf` | the result is negative |
| free `write`, `write_line`; method `write`, `putc`, `flush`, `close` | `fputs(…, stdout)`, `puts`, `fputs`, `fputc`, `fflush`, `fclose` | the result is `EOF` |
| method `write_line` | `fputs`, then `fputc('\n')` | either result is `EOF` (the second call is skipped when the first fails) |
| `write_bytes` | `fwrite(data, 1, size, self)` | fewer than `size` written |
| `tell` | `ftell` | the result is -1 |
| `getc` | `fgetc` | the result is `EOF` **and** `ferror(self)` |
| `read_line` | `fgets` | the result is `nullptr` **and** `ferror(self)` |
| `read_bytes` | `fread(buffer, 1, size, self)` | fewer than `size` read **and** `ferror(self)` |
| `read_exact` | `fread(buffer, 1, size, self)` | fewer than `size` read: `ferror(self)` picks errno's `Error`, else `END_OF_FILE` |

`&&` and `||` short-circuit, so `ferror` runs only after C reported end of file or an error (user decision 3), and `errno` is read only on the failure branch (user decision 5). A body with a value stores the C result in a local and returns it with a conditional: `return c, c == EOF && ferror(self) ? error::from_errno() : (Error){};`.[^one-expression]

### `std::io` passes on `Error`, as it passes on `size_t`

`export import std::error { Error };` follows the existing listed re-export. Importers reach it as `io::Error`, with its methods `failed()` and `is(code, domain)`, because an importer of a re-exporting module reaches its Cove declarations as `m::name` and its impls pass on whole (spec 2.2, 2.5, 3.5). A file that only opens, reads and tests `e.failed()` needs no other import. `error::message(e)` and the codes (`error::ERRNO`, `error::END_OF_FILE`) need `import std::error;`, and `ENOENT` needs `import std::libc::errno;`.[^reexport-error] Inside `lib/std/io.cove`, the listed import binds `Error` unqualified and the module name `error`, so bodies write `Error` and `error::from_errno()`.

### End of file and the stream's error indicator

C's error indicator, which `ferror` reads, stays set until `clearerr` or `rewind`. So after any failed read or write on a stream, `getc`, `read_line` and `read_bytes` report end of file as an error, with whatever `errno` then holds. `std::io` documents this and keeps `clear_error()` to reset it; it adds no code for it.[^sticky]

### `std::io` relies on `from_errno()`'s guard, not on POSIX alone

POSIX requires every C call `std::io` makes to set `errno` when it fails; C23 does not. Where `errno` is still 0 after a failure, `error::from_errno()` returns the std-domain code `error::UNKNOWN` instead of a zero code (user decision 6), so a failed call never reads as success. `std::io` calls `from_errno()` on every failure path and adds no check of its own.[^posix-errno]

---

## Public API

`lib/std/io.cove`, module `std::io`:

```cove
export import std::libc::io { FILE, stdin, stdout, stderr, EOF, size_t };
export import std::error { Error };

typedef FILE File;
enum Mode { … }      // unchanged: twelve enumerators
enum Origin { … }    // unchanged

inline (File *, Error) open_file(const char *path, Mode mode);
inline (File *, Error) temp_file();
inline Error remove(const char *path);
inline Error rename(const char *old_path, const char *new_path);
[[discardable, gnu::format(printf, 1, 2)]] Error printf(const char *format, ...args);
[[discardable]] inline Error write(const char *text);
[[discardable]] inline Error write_line(const char *text);

impl File {
    [[discardable, gnu::format(printf, 2, 3)]] Error printf(const char *format, ...args);
    [[discardable]] inline Error write(const char *text);
    [[discardable]] inline Error write_line(const char *text);
    [[discardable]] inline Error putc(int c);
    [[discardable]] inline Error write_bytes(const void *data, size_t size);
    inline (int, Error) getc();
    inline (char *, Error) read_line(char *buffer, int size);
    inline (size_t, Error) read_bytes(void *buffer, size_t size);
    inline Error read_exact(void *buffer, size_t size);
    inline Error seek(long offset, Origin origin);
    inline (long, Error) tell();
    inline void rewind();
    inline Error flush();
    inline Error close();
    inline void clear_error();
}
```

### What each wrapper costs

Every function but the two `printf`s is `inline`. Once the C compiler inlines a call, each costs:

| Function | Success path | Failure path, added |
| --- | --- | --- |
| `open_file`, `temp_file` | the C call and a null test | one read of `errno` |
| `remove`, `rename`, `seek`, `flush`, `close`, `tell`, all writes | the C call and one compare | one read of `errno` |
| method `write_line` | `fputs`, a compare, `fputc`, a compare (as today) | one read of `errno` |
| `getc`, `read_line`, `read_bytes` | the C call and one compare | `ferror` after `EOF`, a null line or a short count, even at a clean end of file; `errno` on an error |
| `read_exact` | `fread` and one compare | `ferror`, then `errno` on an error |
| `printf`s | one more call than C's, as today (a variadic body is not inlined) | one read of `errno` |
| `rewind`, `clear_error` | the C call | — |

A caller that tests `e.failed()` right after the call compiles to the test C code would make: at `-O2`, gcc 13 and clang 18 compile `io::File *f, io::Error e = io::open_file(path, io::READ); if (e.failed()) { return nullptr; } return f;` to a bare tail call of `fopen(path, "r")`, and a `getc` loop to `fgetc` and one compare per character, with `ferror` after the loop.[^prototype] A program that imports `std::io` now also contains `std::error`'s C file, and a cold header-cache read covers `std::error`'s three extra libc topics.[^extra-cost]

---

## Internal Structure

### The file's start

```cove
// std::io: files and the standard streams over stdio.h, as an API of its own that passes on only the stdio.h names it
// lists; see the standard library reference, docs/std/io.md in the Cove repository. Every function that can fail
// returns its values, then an Error (std::error), read from errno only when the C call failed. Its functions are
// `inline`, all but the variadic printfs, so their calls can be inlined (spec 7.5).
// Importers get these six stdio.h names; here, `io::name` reaches a stdio.h name a declaration of std::io hides.
export import std::libc::io { FILE, stdin, stdout, stderr, EOF, size_t };
// Importers get io::Error, the type of every function's last result, with its methods.
export import std::error { Error };
```

The first sentence keeps the wording `feature/generics-cleanup` gave it (merged in 8e643f7); only the sentence on errors is new.

### Bodies

Declarations keep today's order, with `read_exact` after `read_bytes` and `eof` and `error` deleted. A body that fits one line within 120 columns stays on the signature's line, as `remove` does; otherwise the `return` goes on its own line. Bodies follow the table "Each body is the C call, then one test of its result". The ones with a value or more than one test:

```cove
inline (File *, Error) open_file(const char *path, Mode mode) {
    static const char *const modes[] = { … };    // unchanged
    File *file = fopen(path, modes[mode]);

    return file, file == nullptr ? error::from_errno() : (Error){};
}

    [[discardable]] inline Error write_line(const char *text) {
        return fputs(text, self) == EOF || fputc('\n', self) == EOF ? error::from_errno() : (Error){};
    }

    inline (int, Error) getc() {
        int c = fgetc(self);

        return c, c == EOF && ferror(self) ? error::from_errno() : (Error){};
    }

    inline Error read_exact(void *buffer, size_t size) {
        if (fread(buffer, 1, size, self) == size) {
            return (Error){};
        }

        return ferror(self) ? error::from_errno() : (Error){ error::END_OF_FILE, error::STD };
    }
```

`temp_file`, `read_line`, `read_bytes` and `tell` are shaped like `open_file` and `getc`, with the local named `file`, `line`, `count` and `position`.

### Doc comments

Each declaration keeps a `/** … */` comment naming its C call and saying what it returns, now in these words:

- a status-only function: "`<C call>`…: errno's Error when it fails." `close` adds "The stream is closed either way."
- `open_file`: "the stream, or NULL and errno's Error", then today's sentence on the constant mode. `temp_file` and `tell` alike ("or -1 and errno's Error").
- `getc`, `read_line`, `read_bytes`: today's text, then "…at end of file or on a read error, with the Error set only for the read error."
- `read_exact`: "fread of exactly size bytes into buffer: error::END_OF_FILE in error::STD when the file ends first, errno's Error on a read error. Either way, buffer holds the bytes read so far."
- `write_bytes`: "fwrite of the size bytes at data, as items of 1 byte: errno's Error when not all of them are written."
- `rewind`: "rewind: seek to the start and clear the end-of-file and error indicators."
- `clear_error`: "clearerr: clear the end-of-file and error indicators, so a later end of file is not reported as an error."
- The `printf`s keep their text on `gnu::format` and forwarding, with "errno's Error when it fails" in place of the character count.

---

## Ordered Implementation Steps

1. **Check the dependencies.** `lib/std/error.cove` exists and declares `from_errno`, `END_OF_FILE`, `STD` and `ERRNO` (`grep -nE 'from_errno|END_OF_FILE|UNKNOWN|STD = |ERRNO = ' lib/std/error.cove`, and `from_errno` returns `UNKNOWN` in `STD` when `errno` is 0), and `const-self` has landed (spec 9 no longer lists "Const self" as open: `grep -n 'Const self' docs/spec.md`). If either is missing, stop.

2. **Rewrite `lib/std/io.cove`** per Public API and Internal Structure. Checks:
   - `grep -c 'error::from_errno()' lib/std/io.cove` prints 20, one per function that can fail.
   - `grep -nE 'bool (eof|error)\(' lib/std/io.cove` prints nothing.
   - `grep -nE '\b(remove|rename)\(' lib/std/io.cove` shows only the two declarations and the `io::remove` and `io::rename` calls.
   - `grep -cvE '^\s*$|^\s*(//|/\*\*|\*)' lib/std/io.cove` is at most 100, `wc -l < lib/std/io.cove` at most 190, and `awk 'length > 120' lib/std/io.cove` prints nothing.

3. **`tests/run/std_io/`.** Replace `main.cove` and `expected.txt` with the files in Expected Behaviour. Check: `build/debug_checked/cove run tests/run/std_io/main.cove --cflag -pedantic-errors --cflag -Werror` prints `expected.txt`.

4. **`tests/diagnostics/std_io_must_use/`.** Edit `main.cove` and replace `expected.txt` as Expected Behaviour gives them.

5. **`tests/project/test_std_io.sh`.** Make the edits of Expected Behaviour.

6. **`tests/run/named_varargs/main.cove`.** Line 10: `int tagged(` becomes `io::Error tagged(`. Its two callers already discard the result with `(void)`, and `expected.txt` stays. Without this, gcc reports "incompatible types when returning type 'struct std__error__Error' but 'int' was expected" (Potential Challenges).

7. **`docs/std/io.md`.** Make the edits of Documentation Impact.

8. **The other documents**: `docs/std/README.md`, `docs/tour.md`, `docs/rationale.md`, `docs/from-c.md`, `CLAUDE.md`, `NOTES.md`, per Documentation Impact.

9. **Build and test.** `make`, `make test`, then Verification. `git diff --stat main -- src docs/spec.md` prints nothing.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `lib/std/io.cove` |
| Modify | `tests/run/std_io/main.cove` |
| Modify | `tests/run/std_io/expected.txt` |
| Modify | `tests/diagnostics/std_io_must_use/main.cove` |
| Modify | `tests/diagnostics/std_io_must_use/expected.txt` |
| Modify | `tests/project/test_std_io.sh` |
| Modify | `tests/run/named_varargs/main.cove` |
| Modify | `docs/std/io.md` |
| Modify | `docs/std/README.md` |
| Modify | `docs/tour.md` |
| Modify | `docs/rationale.md` |
| Modify | `docs/from-c.md` |
| Modify | `CLAUDE.md` |
| Modify | `NOTES.md` |

---

## Expected Behaviour

All of it is tested by `make test`. The rows below pin the rules; the run test checks each one.

| Call | Values | `Error` |
| --- | --- | --- |
| `io::open_file("/nonexistent-cove-test/notes.txt", io::READ)` | `nullptr` | `ENOENT` in `error::ERRNO` |
| `file.getc()` at end of file | `EOF` | success |
| `file.read_line(buffer, 16)` at end of file | `nullptr` | success |
| `file.read_bytes(buffer, 16)` at end of file | `0` | success |
| `file.read_exact(buffer, 4)` with 3 bytes left | (none) | `error::END_OF_FILE` in `error::STD`, message "end of file" |
| `out.getc()` on `/dev/null` opened `io::WRITE` | `EOF` | `EBADF` in `error::ERRNO` |
| `in.write_line("x")` on `/dev/null` opened `io::READ` | (none) | `EBADF`; then `in.getc()` gives `EOF` and a failed `Error` until `in.clear_error()`, after which it gives `EOF` and success |
| `file.seek(-1, io::FROM_START)` | (none) | `EINVAL` |
| `stdout.write_bytes("bytes\n", 6);` as a statement | (none) | dropped, no warning |

The `EBADF` rows rely on glibc, which sets `errno` when a stream's mode forbids the operation.[^glibc-ebadf]

### Run test: `tests/run/std_io/main.cove`

```cove
// std::io's API (docs/std/io.md): its own names as io::name, the six stdio.h names it passes on (FILE, stdin, stdout,
// stderr, EOF, size_t) unqualified and as io::name, and its errors: values first, then an io::Error, which is
// std::error's Error, set from errno only when the C call failed. End of file is not an error, except for read_exact.
import std::io;
import std::error;
import std::libc::errno;

int main() {
    // The standard output, through the shortcuts and the stream's methods: discardable writes, whose Error a plain
    // call drops without a warning.
    io::printf("%s %d\n", "printf", 1);
    io::write("write ");
    io::write_line("line");
    stdout.printf("%s %d\n", "method", 2);
    stdout.write("method ");
    io::stdout.write_line("line");
    stdout.putc('c');
    stdout.putc('\n');
    stdout.write_bytes("bytes\n", 6);
    io::Error written = stdout.write_line("kept");
    io::printf("%d %d %d\n", written.failed(), io::stdin != nullptr, stderr != nullptr);

    // Opening a file that does not exist: a null stream and errno's ENOENT.
    io::File *missing, io::Error e = io::open_file("/nonexistent-cove-test/notes.txt", io::READ);
    io::printf("%d %d\n", missing == nullptr, e.is(ENOENT, error::ERRNO));

    // Reading back what was written to a temporary file, which holds "first\nsecond", 12 bytes.
    io::File *file, io::Error opened = io::temp_file();

    if (opened.failed()) {
        return 1;
    }

    file.write_line("first");
    file.write("second");
    file.rewind();

    char buffer[16];
    char *line, io::Error first = file.read_line(buffer, (int)sizeof buffer);
    int c, io::Error got = file.getc();
    io::printf("%s%c %d %d\n", line, c, first.failed(), got.failed());

    // Bytes, seek and tell.
    e = file.seek(-6, io::FROM_END);
    size_t count, io::Error read = file.read_bytes(buffer, 3);
    long position, io::Error told = file.tell();
    io::printf("%d %zu %.3s %d %ld %d\n", e.failed(), count, buffer, read.failed(), position, told.failed());
    e = file.seek(-1, io::FROM_START);
    io::printf("%d\n", e.is(EINVAL, error::ERRNO));
    e = file.seek(0, io::FROM_START);
    file.write_bytes("FIRST", 5);
    e = file.seek(-5, io::FROM_CURRENT);
    line, e = file.read_line(buffer, (int)sizeof buffer);
    io::printf("%s", line);

    // read_exact: all the bytes asked for, or END_OF_FILE when the file ends first.
    e = file.read_exact(buffer, 3);
    io::printf("%d %.3s\n", e.failed(), buffer);
    e = file.read_exact(buffer, 4);
    io::printf("%d %s\n", e.is(error::END_OF_FILE, error::STD), error::message(e));

    // End of file is not an error: C's EOF, null line or short count, with a success Error.
    c, e = file.getc();
    io::printf("%d %d\n", c == EOF, e.failed());
    line, e = file.read_line(buffer, (int)sizeof buffer);
    io::printf("%d %d\n", line == nullptr, e.failed());
    count, e = file.read_bytes(buffer, sizeof buffer);
    io::printf("%zu %d\n", count, e.failed());
    io::printf("%d\n", file.close().failed());

    // A read error: reading a stream opened only for writing fails with EBADF, with C's EOF or null line too.
    io::File *out, _ = io::open_file("/dev/null", io::WRITE);
    c, e = out.getc();
    io::printf("%d %d\n", c == EOF, e.is(EBADF, error::ERRNO));
    line, e = out.read_line(buffer, (int)sizeof buffer);
    io::printf("%d %d\n", line == nullptr, e.is(EBADF, error::ERRNO));
    e = out.read_exact(buffer, 4);
    io::printf("%d\n", e.is(EBADF, error::ERRNO));
    io::printf("%d\n", out.close().failed());

    // A write error: writing to a stream opened only for reading. The error indicator it sets stays until clear_error
    // or rewind, so until then end of file is reported as an error, with whatever errno holds.
    io::File *in, _ = io::open_file("/dev/null", io::READ);
    e = in.write_line("x");
    io::printf("%d\n", e.is(EBADF, error::ERRNO));
    c, e = in.getc();
    io::printf("%d %d\n", c == EOF, e.failed());
    in.clear_error();
    c, e = in.getc();
    io::printf("%d %d\n", c == EOF, e.failed());
    io::printf("%d\n", in.close().failed());

    // Files by path.
    e = io::remove("/nonexistent-cove-test/notes.txt");
    io::printf("%d\n", e.is(ENOENT, error::ERRNO));
    e = io::rename("/nonexistent-cove-test/a", "/nonexistent-cove-test/b");
    io::printf("%d\n", e.is(ENOENT, error::ERRNO));
    io::printf("%d\n", stdout.flush().failed());

    return 0;
}
```

`expected.txt`:

```text
printf 1
write line
method 2
method line
c
bytes
kept
0 1 1
1 1
first
s 0 0
0 3 sec 0 9 0
1
FIRST
0 sec
1 end of file
1 0
1 0
0 0
0
1 1
1 1
1
0
1
1 1
1 0
0
1
1
0
```

Each `seek` sits between a write and a read on the update stream, as C requires (C23 7.23.5.3); do not reorder those lines.

### Diagnostics test: `tests/diagnostics/std_io_must_use/`

In `main.cove`: line 5 becomes `io::File *file, _ = io::temp_file();`; delete lines 22 and 23 (`file.eof();`, `file.error();`); after line 19 (`file.read_bytes(buffer, 8);`) add `file.read_exact(buffer, 8);`. Lines 7–16 still give nothing. `expected.txt` becomes:

```text
main.cove:17:10: warning: result of 'getc()' is unused; cast it to (void) to discard it (spec 6)
main.cove:18:10: warning: result of 'read_line()' is unused; cast it to (void) to discard it (spec 6)
main.cove:19:10: warning: result of 'read_bytes()' is unused; cast it to (void) to discard it (spec 6)
main.cove:20:10: warning: result of 'read_exact()' is unused; cast it to (void) to discard it (spec 6)
main.cove:21:10: warning: result of 'seek()' is unused; cast it to (void) to discard it (spec 6)
main.cove:22:10: warning: result of 'tell()' is unused; cast it to (void) to discard it (spec 6)
main.cove:23:10: warning: result of 'flush()' is unused; cast it to (void) to discard it (spec 6)
main.cove:24:10: warning: result of 'close()' is unused; cast it to (void) to discard it (spec 6)
main.cove:25:5: warning: result of 'io::open_file()' is unused; cast it to (void) to discard it (spec 6)
main.cove:26:5: warning: result of 'io::temp_file()' is unused; cast it to (void) to discard it (spec 6)
main.cove:27:5: warning: result of 'io::remove()' is unused; cast it to (void) to discard it (spec 6)
main.cove:28:5: warning: result of 'io::rename()' is unused; cast it to (void) to discard it (spec 6)
```

### Project test: `tests/project/test_std_io.sh`

The expected output (line 79) and the three `test ! -e` lines stay. In the embedded program:

- The comment's last words, "with C's results." (lines 3–4), become "each reporting an io::Error.", rewrapped within 120 columns.
- `show_in`: `io::File *file = io::open_file(path, mode);` becomes `io::File *file, io::Error e = io::open_file(path, mode);`, and `if (file == nullptr) {` becomes `if (e.failed()) {`.
- `put` and `update`: `io::File *file = io::open_file(path, mode);` becomes `io::File *file, _ = io::open_file(path, mode);`.
- Both read loops (in `show_in` and `update`), `while (file.read_line(line, (int)sizeof line) != nullptr) { io::write(line); }`, become:

  ```cove
  while (true) {
      char *got, _ = file.read_line(line, (int)sizeof line);

      if (got == nullptr) {
          break;
      }

      io::write(line);
  }
  ```

- The last three `io::printf` lines of `main` become `io::printf("%d\n", io::rename("notes.txt", "moved.txt").failed());`, `io::printf("%d\n", io::remove("moved.txt").failed());` and `io::printf("%d\n", io::remove("moved.txt").failed());`, which still print `0`, `0` and `1`.

### Unchanged

`tests/run/inlining` (its `[[inline]] stdout.write("write\n");` now also copies the call of `error::from_errno` inside the copy), `run/std_string`, `run/std_text`, `run/str_literals`, `errors/std_io_hides_stdio` and the `cove` blocks of `README.md`, `docs/std/string.md` and `docs/std/text.md` pass unchanged: they only discard writes or use `io::printf`.

---

## Verification

- `make`, then `make test`: every test passes, including the three rewritten ones, `run/named_varargs`, `project/test_named_varargs` and the new whole-file block `lines.cove` of `docs/std/io.md`.
- With clang: `build/debug_checked/cove run tests/run/std_io/main.cove --cc clang-18 --cflag -pedantic-errors --cflag -Werror` prints the same `expected.txt`.
- The zero-cost claim: put this in a scratch `main.cove`, run `build/debug_checked/cove emit main.cove -d "$tmp"`, and for `cc` in `gcc` and `clang-18` run `$cc -std=c2x -O2 -S -o - -I "$tmp" "$tmp/main.c"`. `main__open_or_null` must be only a jump to `fopen` with the `"r"` string loaded, and the loop of `main__count_bytes` must call `fgetc` and compare with -1, with `ferror` and `__errno_location` only after the loop.

  ```cove
  // main.cove
  import std::io;

  io::File *open_or_null(const char *path);
  io::File *open_or_null(const char *path) {
      io::File *file, io::Error e = io::open_file(path, io::READ);

      if (e.failed()) {
          return nullptr;
      }

      return file;
  }

  long count_bytes(io::File *file);
  long count_bytes(io::File *file) {
      long n = 0;

      while (true) {
          int c, io::Error e = file.getc();

          if (e.failed()) {
              return -1;
          }

          if (c == EOF) {
              return n;
          }

          n++;
      }
  }

  int main() {
      io::File *f = open_or_null("/dev/null");
      return f == nullptr ? 1 : (int)count_bytes(f);
  }
  ```

- Budget: step 2's counts. `git diff --stat main -- src docs/spec.md` prints nothing.
- `grep -rnE '\.eof\(\)|\.error\(\)|Errors are C.s|keeps C.s errors|Errors work as in C' docs README.md CLAUDE.md NOTES.md tests lib` prints nothing.

---

## Documentation Impact

The spec does not change: `std::io` is library code. Line numbers are at `main` 5cd69ca; `std-error` lands first and edits some of the same passages (the rationale's "The standard library", `docs/std/README.md`'s index, CLAUDE.md), so find each passage by its words.

### `docs/std/io.md`

- **Intro (lines 5–8):** after "…`EOF` and `size_t`, unqualified and as `io::name`, with `export import std::libc::io { … };` (spec 2.2)," add "`std::error`'s `Error` as `io::Error`, with its methods, through `export import std::error { Error };`," and keep the rest.
- **The example (lines 10–26)** becomes:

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

- **Name table (lines 28–33):** add the row `| `io::Error` | `std::error`'s `Error` ([std::error](error.md)), passed on: the last result of every function that can fail |`.
- **Function table (lines 35–43):** the Returns column becomes: `open_file` and `temp_file` "the stream and an `Error`; `NULL` on failure"; `remove`, `rename`, the `printf`, `write` and `write_line` "an `Error`". Calls and Result stay.
- **Method table (lines 56–73):** rows become (the `eof()` and `error()` rows are deleted):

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

- **After the method table**, before the bullets, add this whole-file example, introduced by "A multi-value call cannot be a condition (spec 6.4), so a read loop takes the results apart inside the loop:"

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

- **Bullets.** Replace the first three bullets (lines 75–85) with:
  - "Errors follow [std::error](error.md): every function that can fail returns its values, then an `io::Error`, `(Error){}` on success and on failure `errno`'s code in `error::ERRNO`, read only after the C call failed. A value beside a failed `Error` is what the C call returned (`NULL`, `EOF`, -1 or a short count). `import std::error;` gives `error::message(e)` and the codes, and `import std::libc::errno;` gives `ENOENT` and the others for `e.is(ENOENT, error::ERRNO)`. A destructuring with `_`, `io::File *f, _ = …;`, drops the `Error` with no warning (spec 6.4)."
  - "End of file is not an error: `getc`, `read_line` and `read_bytes` give `EOF`, `NULL` or a short count with a success `Error`. They call `ferror` only after the C call reported end of file or an error, so a normal read costs its C call and one compare. `read_exact` is the one read for which an early end of file is an error, `error::END_OF_FILE` in `error::STD`; the bytes read so far are in `buffer`, but their number is not returned."
  - "A stream's error indicator stays set until `clear_error()` or `rewind()`, so once a read or write on a stream has failed, end of file on it is reported as an error, with whatever `errno` then holds. Call `clear_error()` after handling an error to go on reading."
  - "A failed call always gives a failed `Error`: when the C call left `errno` at 0, which POSIX does not allow but C23 does, the code is `error::UNKNOWN` in `error::STD` ([std::error](error.md))."
  - "Every function but the two `printf`s is `inline` (spec 7.5), so a call costs its C call and one test of its result, plus `ferror` and a read of `errno` only on the failure path, and `[[inline]]` forces it. A caller that tests `e.failed()` right after a call gets the code it would write in C: at `-O1` and above, gcc 13 and clang 18 compile `io::open_file(path, io::READ)` followed by that test to `fopen(path, "r")` and a null test. A `Mode` that is not one of the enumerators is undefined behaviour, as a bad mode string is for `fopen`. The `printf`s are variadic, so they stay ordinary functions and `[[inline]]` rejects them. Each module that includes `std::io`'s header compiles 20 small `static inline` functions and `std::error`'s three, and at `-O0` emits a copy of each one it calls."
  - "`stdout.printf("%d\n", n)` lowers to `std__io__File__printf(stdout, "%d\n", n)`. The writes are `[[discardable]]`, so `io::printf(…);` drops its `Error` without a warning; keep it, `io::Error e = file.write(s);`, or check the `Error` of `flush()` or `close()`, where buffered output is written."
  - "The `printf`s return only an `Error`. `std::libc::io`'s `printf` and `fprintf` give the number of characters written, and its `feof` and `ferror` read the stream's indicators."
- **Last bullet (line 99):** "`std::io` has no `import c` line." stays; add "It imports `std::error` for `Error`."

### `docs/std/README.md`

- Line 12: "files and the standard streams, a readable API of its own over `stdio.h`." becomes "files and the standard streams, a readable API of its own over `stdio.h` that returns `std::error`'s `Error`."
- Line 19, the zero-cost rule, becomes: "Zero cost: a wrapper is its C call and a test of the C result, which turns a failure into an `Error`; it checks, locks or allocates nothing more, and you import only what you use."
- After line 19, add the rule: "- Errors: a function that can fail returns its values, then `std::error`'s `Error` ([std::error](error.md)), which its module passes on, as `io::Error`; end of file is not an error."

### `docs/tour.md`

- The "Cove-shaped I/O" example (lines 400–416): `io::File *file = io::open_file("notes.txt", io::WRITE);` becomes `io::File *file, io::Error e = io::open_file("notes.txt", io::WRITE);`, `if (file == nullptr) {` becomes `if (e.failed()) {`, and `return file.close() == EOF;` becomes `return file.close().failed();`.
- After that example's closing fence, add the bullet continuation: "  Each function that can fail returns its values, then an `io::Error` ([std::error](std/error.md)'s `Error`), tested with `e.failed()`. End of file stays C's `EOF` or `NULL` and is not an error. The writes may be called as statements, dropping their `Error`."
- The "Variadic functions" example (line 428): `[[gnu::format(printf, 2, 3)]] int tagged(` becomes `[[gnu::format(printf, 2, 3)]] io::Error tagged(`.

### `docs/rationale.md`, "The standard library" (line 529)

- The example's last statement (line 539) becomes `return stdout.flush().failed();`, and the generated C (lines 542–550) becomes:

  ```c
  // generated C, abridged
  [[maybe_unused]] static inline struct std__error__Error std__io__File__flush__inline__(std__io__File *self) {
      return fflush(self) == EOF ? std__error__from_errno__inline__() : (struct std__error__Error){};
  }
  int main(void) {
      std__io__File__write_line__inline__(stdout, "hi");
      return std__error__Error__failed__inline__((struct std__error__Error[1]){ std__io__File__flush__inline__(stdout) });
  }
  ```

- **Why** (line 553): "a wrapper is its C call, and checks, locks or allocates nothing more" becomes "a wrapper is its C call and a test of its result, and checks, locks or allocates nothing more"; "and keeps C's errors, `NULL` or `EOF` and `errno`. The functions are `inline`, so `stdout.flush()` costs what `fflush(stdout)` costs." becomes "and returns errors as values, an `Error` after the results, made from `errno` only when the C call failed; end of file stays C's `EOF`, `NULL` or short count. The functions are `inline`, so `stdout.flush()` costs what `fflush(stdout)` and a test of its result cost."
- **Cost** (line 555): "None beyond the C call, from `-O1` up:" becomes "None beyond the C call and the test of its result that C code makes anyway, from `-O1` up: `errno` is read only after a failure, `ferror` only after a read reports end of file or an error, and".
- **Not chosen** (after line 562), add:
  - "C's errors in `std::io`, `NULL` or `EOF` and `errno`: they were its first version. Every std module now fails one way, and an `Error` comes back from the call that failed, so a later call cannot overwrite it."
  - "End of file as an error for every read: every loop would handle an error at the end of every file. Only `read_exact`, which asks for a fixed number of bytes, treats an early end as one, as Rust's `read_exact` does."

### `docs/from-c.md`

Line 138 becomes `| `fopen(path, "r")` and a `NULL` test | `io::File *f, io::Error e = io::open_file(path, io::READ);` and `e.failed()`, with `import std::io;` | [The standard library](rationale.md#the-standard-library) |`.

### `CLAUDE.md`

Replace the `std::io` bullet of "Decisions already made" (line 45) with:

"- `std::io` (`lib/std/io.cove`) is a readable API of its own over `stdio.h` and passes on the listed names (user decisions, 2026-11-19 and 2026-11-22): `export import std::libc::io { FILE, stdin, stdout, stderr, EOF, size_t };` passes on those six `stdio.h` names and no other (spec 2.2), and `export import std::error { Error };` gives importers `io::Error`; it has no `import c` line, and it exports `typedef FILE File;`, `enum Mode` for `open_file` (twelve `fopen` modes, mapped by a `static const` table that folds to the string when inlined), `enum Origin` (`SEEK_*` values), `open_file`, `temp_file`, `remove`, `rename`, and the standard-output shortcuts `printf`, `write`, `write_line`, plus fifteen methods in `impl File`. Errors follow `std::error` (2026-11-22, replacing C's `NULL` or `EOF` and `errno`): each function that can fail returns its values, then an `Error`, `(Error){}` on success and `error::from_errno()`, read only after the C call failed, beside C's own failure value; end of file is not an error for `getc`, `read_line` and `read_bytes` (C's `EOF`, null line or short count with a success `Error`, `ferror` called only on that path), and `read_exact` reports it as `error::END_OF_FILE`; every wrapper is its one C call and a test of the result, `inline` except the two `printf`s, which name their variable arguments (spec 7.6); writes are `[[discardable]]` and return only an `Error`." (Relabelled 2026-11-22: `write_bytes` returning only an `Error` and the removal of `eof()` and `error()` are plan choices, not user decisions.)

### `NOTES.md`

- Status (line 7): "`io::File` with sixteen methods, `io::open_file` with an enum for the mode, and shortcuts to the standard output, passing on only `FILE`, `stdin`, `stdout`, `stderr`, `EOF` and `size_t` of `stdio.h`" becomes "`io::File` with fifteen methods, `io::open_file` with an enum for the mode, and shortcuts to the standard output, returning `std::error`'s `Error` after their values and passing on only `FILE`, `stdin`, `stdout`, `stderr`, `EOF` and `size_t` of `stdio.h`, and `io::Error`". Add one to the test count there (the `lines.cove` block).
- Add a row to the plan table for this plan when it is merged.

---

## Potential Challenges

- **A destructuring declaration only declares.** `io::File *in, e = io::open_file(…);` with an existing `e` is an error ("declares only one name"); use a new name, or declare first and assign with `in, e = …;` (spec 6.3).
- **An unused destructured name fails the strict C flags** (`-Wunused-variable` under `-Wall`); write `_` for an `Error` the code does not test.
- **A multi-value call cannot be a condition** (spec 6.4), so `while (file.read_line(…) != nullptr)` becomes the `while (true)` loop of the project test.
- **Cove does not check a `return` of an `Error` from a function declared `int`**; the C compiler reports it, as step 6's `tagged` shows. Change the return type of every function that returns a write's result.
- **`feature/generics-cleanup` (merged in 8e643f7) reworded lines 1–3 of `lib/std/io.cove`**, the header comment this plan extends. The comment under "The file's start" already keeps that wording; nothing else in `lib/std` or `docs/std` overlaps.
- **`std-error` edits the same documentation passages** (the rationale's standard library section, the std index, CLAUDE.md, NOTES.md). Apply these edits to the text as `std-error` leaves it, by words, not line numbers.
- **`errno` may be read after an unrelated call.** Each body calls `error::from_errno()` directly after the failing C call, or after `ferror`, which does not set `errno`; never put another call between them.

---

## Critical Files

- [lib/std/io.cove](lib/std/io.cove): the precedent and the file rewritten.
- [plans/std-error.md](plans/std-error.md): `Error`, `from_errno`, `END_OF_FILE`, `STD`, the convention, and the `parse_port` example each body follows.
- [plans/implemented/std-io-api.md](plans/implemented/std-io-api.md): the design of today's API and its cost rules.
- [docs/std/io.md](docs/std/io.md) and [docs/std/README.md](docs/std/README.md): the page and index edited.
- `docs/spec.md` 6.1–6.4 (must-use, multiple return values, destructuring, where a multi-value call may appear) and 7.6 (named variadic parameters).
- [tests/run/std_io/main.cove](tests/run/std_io/main.cove), [tests/diagnostics/std_io_must_use/main.cove](tests/diagnostics/std_io_must_use/main.cove), [tests/project/test_std_io.sh](tests/project/test_std_io.sh): the tests rewritten.
- [tests/run.sh](tests/run.sh): the strict C flags and how document blocks are compiled.

---

## Non-Goals

- **Changing `std::libc::io`:** the raw `stdio.h` names (`fopen`, `feof`, `ferror`, `fread` with an item size) stay reachable there (roadmap principle 3).
- **More of `stdio.h` in `std::io`** (formatted input, `ungetc`, buffering control): unchanged from today's scope.
- **A count from `read_exact` or `write_bytes`**, or the character count from the `printf`s: see the footnotes on those functions.
- **Context in errors** (the path that failed to open): an `Error` stays 8 bytes ([plans/std-error.md](plans/std-error.md)).
- **Spec or compiler changes.**

---

## Notes

[^prototype]: The prototype was `std::error` as [plans/std-error.md](plans/std-error.md) describes it, without `const` on its methods, and `std::io` as this plan describes it, in a copy of `lib/` used through `COVE_HOME`, with the compiler built from `main` (5cd69ca). It had 97 code lines and 183 in all. The run test, the diagnostics test and the project test of Expected Behaviour, `tests/run/inlining`, `run/named_varargs` (with step 6), `run/std_string`, `run/std_text`, `run/str_literals`, `errors/std_io_hides_stdio`, and the documents' new `notes.cove`, `lines.cove`, tour and rationale blocks all built and gave the outputs shown, with gcc and clang-18, under every strict flag of `tests/run.sh` and `-Werror`. Verification's assembly check gave a bare `fopen` tail call with the `"r"` string for `open_or_null` at `-O2` (and `fopen` with the folded string at `-O1`), and a loop of `fgetc` and one compare for `count_bytes`, with `ferror` and `__errno_location` after it, with both compilers. `import std::io;` alone was enough to declare `io::Error` and call `e.failed()`, and `import std::error { Error };` beside it made `Error` and `io::Error` the same type.

[^write-bytes]: `fwrite` returns fewer items than asked only on a write error (C23 7.23.8.2), so on success the count always equals `size` and tells the caller nothing; on an error, the bytes stdio took before failing rarely help, since the stream is in an error state. An `Error` alone matches the other writes and Rust's `write_all`. `std::libc::io`'s `fwrite` still gives the count.

[^drop-eof-error]: Each read now tells end of file from an error by its results, so `eof()` repeats what the caller already knows, and `error()` is replaced by the `Error` of each call. `error()` would also have read as a second meaning of "error" beside `io::Error` and the module `error`. `clear_error()` stays because the error indicator decides what the reads report (decision "End of file and the stream's error indicator"). `feof` and `ferror` stay in `std::libc::io`.

[^c-value]: Returning C's own value on failure costs nothing (the value is already in a register) and keeps loops that test for end of file correct when a read fails: `getc` gives `EOF` and `read_line` a null pointer in both cases, so a loop that stops at `EOF` also stops at an error, and the `Error` tells which. Zeroing the value would add a store on the failure path and make `getc` return 0, a valid character.

[^printf-count]: Programs rarely use `printf`'s count, and returning it would make every `printf` a multi-value call, which a caller could not pass to a function or test in a condition. A caller who needs it uses `std::libc::io`'s `printf`, or `snprintf` to measure.

[^one-expression]: A conditional of two `Error` values is one expression, so most bodies stay one or two lines and the file fits its budget. The values of a `return` are evaluated left to right (spec 6.2), so the stored C result is returned before the test runs, and the test cannot change it. `std::io` cannot share a private helper for the pattern, because an exported `inline` function may not use a `static` function of its module (spec 7.5), and an exported helper would widen `std::io`'s API.

[^reexport-error]: [plans/implemented/std-io-api.md](plans/implemented/std-io-api.md), user decision 10, put `size_t` in `std::io`'s list "so an importer declares `size_t n = file.read_bytes(…);` with only `import std::io;`". `Error` is the same case: every function that can fail now returns one. The codes are not passed on, because a caller who tests a specific code also wants `error::message` and imports `std::error` anyway, and passing on four more names would make `io::END_OF_FILE` a second name for `error::END_OF_FILE`.

[^sticky]: C23 7.23.10 makes the error indicator persist until `clearerr` or `rewind` (or `fseek` and similar for the end-of-file indicator). glibc's `fgetc` still reads and returns `EOF` from an empty file while the indicator is set, so `ferror` is true at that end of file although that read did not fail. Checking `feof` instead would only move the problem, since the end-of-file indicator is sticky too. Clearing the indicator before each read would cost a call on the normal path, which user decision 3 rules out.

[^posix-errno]: POSIX.1-2017 specifies `errno` on failure for `fopen`, `tmpfile`, `remove`, `rename`, `fputs`, `puts`, `fputc`, `fwrite`, `fprintf` and `vfprintf`, `fgetc`, `fgets`, `fread`, `fseek`, `ftell`, `fflush` and `fclose`. C23 7.5 promises only that no library function sets `errno` to 0, so a stale nonzero value at worst names the wrong cause, and a zero one becomes `error::UNKNOWN` through `from_errno()`'s guard. If the amended `std-error` plan names that code differently, use its name in the docs bullet and in this plan's step 1 check.

[^extra-cost]: `std::error`'s C file holds `message` and a 39-byte thread-local buffer (plans/std-error.md); a program that imports `std::io` links it even if it never calls `message`. `std::error` imports `std::libc::stdint`, `std::libc::errno` and `std::libc::string`, so a cold read of `std::io`'s header context reads three more topics; the header cache serves them afterwards.

[^glibc-ebadf]: glibc checks a stream's mode before calling the system and sets `errno` to `EBADF` when the mode forbids the operation. musl sets the error indicator without setting `errno` there. The test suite already assumes glibc elsewhere (CLAUDE.md's known gaps cite glibc headers), so the run test checks `EBADF` directly.

---

## Implementation Notes

- **Step 1 found no drift.** `lib/std/error.cove` declares `ERRNO`, `STD`, `END_OF_FILE`, `OUT_OF_MEMORY`, `UNKNOWN`, `from_errno()` (with the `UNKNOWN` guard), `message(e)` and the const methods `failed()` and `is(code, domain)`; spec 9 no longer lists "Const self" as open.
- **Compiled document examples go with the code.** The plan puts every document edit in step 7 and 8, but the whole-file blocks `make test` compiles (`notes.cove` of `docs/std/io.md` and of the tour, the tour's `tagged.cove`, the rationale's `fileio.cove` with its generated C beside it) stop compiling, or stop being right, with the new results. Their code changed in the code commit, so every commit passes `make test`; the prose, the new `lines.cove` block and the other documents are in the documentation commit.
- **`docs/std/README.md` already had an errors rule.** `std-error` added "A function that can fail returns its values, then an `Error` …; `std::io` and `String` keep C's errors and a `bool` until they move to it." Instead of adding the plan's rule beside it, that rule took the plan's wording, keeping `String`'s pending move.
- **`std-error`'s "later" wording.** `docs/std/error.md`'s intro and the rationale's "The standard library" said `std::io` moves to the convention later; both now say it follows it, with `String` still to move. `docs/std/error.md` is not in the plan's file table.
- **A stale signature in `docs/std/io.md`.** The bullet on the `printf`s' `gnu::format` indexes showed `int printf(…)`; it now shows `Error printf(…)`.
- **The plan-table row in NOTES.md** is added on the branch, as `std-error` did, rather than at merge.
- **Size.** `lib/std/io.cove` has 97 code lines and 184 in all (budget 100 and 190); 0 lines of `src/`.
- **Verification's assembly check** gave what the plan asks with gcc 13 and clang 18 at `-O2`: `main__open_or_null` is a load of `"r"` and a jump to `fopen`, and the loop of `main__count_bytes` is `fgetc` and a compare with -1, with `ferror` after it. `__errno_location` does not appear at all: since `from_errno()` never returns success, the compilers see that `e.failed()` is true on that path and drop the read of `errno`.
- **Audit round 1: the run test pins every failure comparison.** The plan's run test left untested the read-error branch of `read_bytes` and the failure tests of method `write`, `putc`, `write_bytes` (`< size`) and `printf` (`< 0`), the last two compares no other function uses; the earlier test had checked `in.write("x") == io::EOF`. The rule restored: each distinct failure test of `lib/std/io.cove` that a deterministic call can reach fails `make test` when its comparison is wrong. The run test now reads bytes from the write-only `/dev/null` and writes through each method to the read-only one, both giving glibc's `EBADF` like the plan's other rows; flipping any of those five comparisons now fails it. Only the test changed, so nothing that reads the library can break; the failures of `flush`, `close`, `temp_file` and the standard-output shortcuts stay untested, as no call provokes them deterministically.
- **Audit advisories, fixed at convergence (documentation only).** Rule each fix restores: no document contradicts another or the code. The std index's errors rule now says end of file is not an error "for a plain read", since `read_exact` reports one; the rationale's new "Not chosen" bullet says std modules "move to one way of failing", since `String` still returns a `bool`; `docs/std/io.md`'s last bullet adds that importing `std::io` brings `std::error`'s C file and three more libc topics on a cold header read (the plan's footnote `extra-cost`). Nothing reads these sentences but readers, and `make test` still compiles every block. Left as they are: the doc examples' `return` right after a statement, which follows the existing documents (`docs/std/string.md`, the tour) and the plan's verbatim blocks; the run test's comment "with whatever errno holds", which is accurate for the `getc` rows it introduces; NOTES.md's link to `plans/implemented/std-io-errors.md`, which resolves with the implemented move.
- **Final-round advisories (wording only).** `docs/std/io.md`'s cost bullet said `ferror` runs "only on the failure path", but the plain reads call it at a clean end of file too; it now says `ferror` runs only after an end of file or a failure, and `errno` is read only after a failure, as the bullet before it says. NOTES.md's status sentence chained "and" so that `std::ops` read as something `std::io` passes on; a semicolon now separates them. Left: `read_exact`'s doc comment does not repeat that a set error indicator turns end of file into errno's `Error`, as no read's comment does; `docs/std/io.md`'s bullet on the indicator covers every read.
