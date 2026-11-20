---
depends-on: [named-varargs, selective-reexports]
---

# std::io's Own API — Implementation Plan

## Overview

`std::io` ([lib/std/io.cove](lib/std/io.cove)) stops re-exporting all of `std::libc::io` and becomes a readable API of its own over `stdio.h`. It passes on six `stdio.h` names with a selective re-export, `export import std::libc::io { FILE, stdin, stdout, stderr, EOF, size_t };`, so `stdout.write("x")`, `FILE *f`, `c == EOF` and `size_t n` work with only `import std::io;`. Everything else is `std::io`'s own and is reached as `io::name`: the stream type `io::File`, `io::open_file(path, io::READ)` with an enum for the mode, `io::temp_file()`, `io::remove`, `io::rename`, the shortcuts `io::printf`, `io::write` and `io::write_line` to the standard output, and sixteen methods on `io::File`. The rest of `stdio.h` stays in `std::libc::io` and `std::libc`. Errors work as in C: a `NULL` or `EOF` result, and `errno` says why. Every wrapper is the one C call it names, `inline` except the two variadic `printf`s, so a call costs what the C call costs once the C compiler inlines it (spec 7.5).

The change is the library file, three rewritten or new tests, one import line in each of two existing tests, and docs: the `std::io` section of [lib/std/README.md](lib/std/README.md), section 7 and the cheat sheet of [docs/tour.md](docs/tour.md), the `std::io` bullet of [CLAUDE.md](CLAUDE.md) and [NOTES.md](NOTES.md). The spec does not change beyond what `selective-reexports` changes.

**Budget: 0 lines of `src/`.** `lib/std/io.cove` is at most 145 lines, at most 70 of them code (lines that are neither blank nor comments, braces included); the estimate is 136 and 67. Tests are about 165 lines, docs about 85.

**Start the branch from `main` once `named-varargs` and `selective-reexports` are merged.** This plan uses `...args` for both `printf`s and edits the test and docs `named-varargs` adds, and its import line is a selective re-export ([plans/selective-reexports.md](plans/selective-reexports.md)). Line numbers below are at `main` 5d2a8d2, before both; where they move a line, find it by the quoted text.

---

## Decisions Made by the User

1. **`std::io` passes on exactly `FILE`, `stdin`, `stdout`, `stderr` and `EOF`**, and `size_t` (item 10), with `export import std::libc::io { FILE, stdin, stdout, stderr, EOF, size_t };` (2026-11-19). There are no `io::stdin()`, `io::stdout()` or `io::stderr()` functions, and with only `import std::io;`, `stdout.write("x")` works. This replaces dropping the re-export entirely.
2. **`io::EOF` is `stdio.h`'s own `EOF`, re-exported** (2026-11-19), not an enumerator of `std::io`. Users write `nullptr` for `NULL`.
3. **`typedef FILE File;` and `impl File` stay** (2026-11-19), so `io::File *f` reads well while `FILE *f` still works.
4. The first version's surface is the planner's recommendation (2026-11-19).
5. Include the stdout shortcuts `io::printf`, `io::write` and `io::write_line`, for now (2026-11-19).
6. Naming: snake_case whole words; methods drop C's `f` and the stream; anything taking a stream is a method, everything else a free function (2026-11-19).
7. `io::Mode` has the twelve plain enumerators (`READ`, `WRITE`, `APPEND`, `_UPDATE`, `_BINARY`), mapped through a `static const` table; no `x` modes yet (2026-11-19).
8. `seek` takes `io::Origin { FROM_START, FROM_CURRENT, FROM_END }` with C's `SEEK_*` values and returns C's `int` (2026-11-19).
9. The `io` name clash gets no compiler change. A user file that needs more of `stdio.h` writes `import std::libc::io as stdio;` (2026-11-19). Inside `std::io` the topic is bound as `io`, since a re-export cannot be renamed.
10. **`size_t` joins the list** (2026-11-19), so an importer declares `size_t n = file.read_bytes(…);` with only `import std::io;`. `std::libc::io` exposes it: a system-directory module reads `stdio.h` with C's meaning, which brings `size_t` (spec 2.4).

---

## Architecture Decisions

### `std::io` re-exports six names of `std::libc::io` and declares the rest

The import section is the one line `export import std::libc::io { FILE, stdin, stdout, stderr, EOF, size_t };`. Under `selective-reexports`, importers of `std::io` see those six C names unqualified and as `io::name`, and no other name of `stdio.h` (spec 2.2 as that plan rewrites it). `std::io` itself sees every `stdio.h` name, unqualified and as `io::name`, because `std::libc::io` is its direct import. `std::io` still has no `import c` line.[^list]

The precedent is today's `std::io` itself: an `impl FILE` of one-call `inline` wrappers over a `std::libc` topic ([lib/std/io.cove:6](lib/std/io.cove#L6)). This plan keeps that shape, narrows the re-export, and adds module-level declarations beside the impl. Mapping an enum to C strings is a new pattern: `lib/std/` and `tests/` have no enum that stands for C values.[^precedent-search]

### The stream type is `io::File`, a Cove typedef of `FILE`

`typedef FILE File;` is exported like any Cove typedef, so importers write `io::File *f`. Its C name is `std__io__File`, a typedef of `FILE` in `cove_types.h`, after the headers. It is the same type as `FILE`, which importers also see, so `FILE *` and `io::File *` mix freely.

The impl is written `impl File`, so the method symbols become `std__io__File__<name>` (spec 3.6, 3.7).[^impl-file]

### Methods work on any `FILE *` in a module that imports `std::io`

Method lookup goes by the receiver's type, and `impl_in_scope` ([src/sema/impls.cpp:10](src/sema/impls.cpp#L10)) only asks whether the caller imports `std::io`.[^impl-in-scope] `stdout` is one of the listed names, so its type `FILE *` is known in every importer.

| File's imports | `stdout.write("x")`, `FILE *f` | `printf("x")` | `io::fopen` |
|---|---|---|---|
| `import std::io;` | works | `printf` is not visible: it reaches the C compiler as written, with no Cove type (spec 2.4) | error: `module 'io' has no declaration named 'fopen'` |
| `import std::io;` and `import std::libc::io as stdio;` | works | C's `printf` | error, as above; `stdio::fopen` works |
| `import std::io;` and `import std::libc;` | works | C's `printf` | error, as above |
| `import std::io;` and `import std::libc::io;` | error: `'io' is already bound by another import in this file` | | |

### `io::EOF` is `stdio.h`'s `EOF`

`EOF` is in the list, so importers write `EOF` or `io::EOF`, and both print as `EOF`. Importers get no other `stdio.h` constant; `size_t` is listed too, for the byte methods' results. They write `nullptr` where C writes `NULL`.

### `open_file` takes an `io::Mode`, mapped to `fopen`'s string by a constant table

`enum Mode` has twelve enumerators, one per `fopen` mode of C23 7.23.5.3 without `x`:

| Mode | `fopen` mode | Mode | `fopen` mode |
|---|---|---|---|
| `READ` | `"r"` | `READ_BINARY` | `"rb"` |
| `WRITE` | `"w"` | `WRITE_BINARY` | `"wb"` |
| `APPEND` | `"a"` | `APPEND_BINARY` | `"ab"` |
| `READ_UPDATE` | `"r+"` | `READ_UPDATE_BINARY` | `"r+b"` |
| `WRITE_UPDATE` | `"w+"` | `WRITE_UPDATE_BINARY` | `"w+b"` |
| `APPEND_UPDATE` | `"a+"` | `APPEND_UPDATE_BINARY` | `"a+b"` |

The names use C's term "update" for `+`. `open_file` reads the string from a `static const` local array with one designated entry per enumerator, `[READ] = "r"`, and calls `fopen`. Once the call is inlined with a constant mode, gcc 13 and clang 18 fold the read to the string literal at `-O1` and above, so `io::open_file(path, io::READ)` compiles to `fopen(path, "r")`.[^mode-table] A mode that is not an enumerator is undefined behaviour, as a bad mode string is for `fopen`. The array is `const`, so the inline copy is allowed (spec 7.5).

### `seek` takes an `io::Origin` whose values are C's `SEEK_*`

`enum Origin { FROM_START = SEEK_SET, FROM_CURRENT = SEEK_CUR, FROM_END = SEEK_END }`. The enumerators print as `SEEK_SET` and so on in `cove_types.h`, after `stdio.h`, so `seek` passes `origin` to `fseek` unchanged.

### Naming: whole words in snake_case, C's name where it already is one

- A method drops C's leading `f` and the stream argument, as today: `fflush` → `flush`, `fputc` → `putc`.
- A name says what the function does where C's does not: `fopen` → `open_file`, `tmpfile` → `temp_file`, `fgets` → `read_line`, `fread` → `read_bytes`, `fwrite` → `write_bytes`, `clearerr` → `clear_error`.
- C's name stays where it already is a plain word or a name every C programmer reads correctly: `remove`, `rename`, `printf`, `rewind`.
- Types are capitalized words (`File`, `Mode`, `Origin`); enumerators are upper case and reached through the module (`io::READ`, `io::FROM_END`), since Cove enumerators are module-level names ([tests/run/import_aliases/geo.cove:6](tests/run/import_aliases/geo.cove#L6)).

Inside `std::io`, a body that needs a C name that a declaration of `std::io` hides writes `io::name`, where `io` is the binding of `std::libc::io` (spec 2.5). That applies to `remove` and `rename`. A method does not hide anything, so the body of `rewind` calls `rewind(self)`.

### Methods act on an open stream; free functions do the rest

A function that takes a stream is a method of `io::File`. Opening a stream, files by path and the shortcuts to the standard output are free functions. The standard streams are the re-exported C names themselves.

The shortcuts `io::printf`, `io::write` and `io::write_line` write to the standard output, as C's `printf`, `fputs(s, stdout)` and `puts` do.[^shortcuts] `io::write_line` calls `puts`, which writes the newline itself.

### What the first version covers

| Area | In `std::io` | Only in `std::libc::io` |
|---|---|---|
| Opening and closing | `open_file`, `temp_file`, `close` | `freopen`, `tmpnam` |
| Reading | `getc`, `read_line`, `read_bytes` | `ungetc`, `getchar`, element-sized `fread` |
| Writing | `putc`, `write`, `write_line`, `write_bytes`; free `write`, `write_line` | `putchar`, element-sized `fwrite` |
| Formatted output | `printf` method and free `printf` | `sprintf`, `snprintf`, `vprintf`, `vfprintf` |
| Formatted input | | the `scanf` family |
| Flush, seek and tell | `flush`, `seek`, `tell`, `rewind` | `fgetpos`, `fsetpos`, `setvbuf`, `setbuf` |
| End of file and errors | `eof`, `error`, `clear_error`, `EOF` | `perror` |
| Files by path | `remove`, `rename` | |

The byte functions read and write items of one byte, so their count is in bytes.[^bytes] A function that forwards its own `...args` to a format calls `file.printf(format, ...args)` or `io::printf(format, ...args)` (spec 7.6), so `std::io` needs no `vprintf`.

### Results and must-use follow today's rule

The writes (`printf`, `write`, `write_line`, `putc`, `write_bytes`, and the three free shortcuts) are `[[discardable]]`, because a stream remembers its errors. Every other function with a result is must-use (spec 6.1). Every result is the C function's own, unchanged. The one conversion is today's: `eof()` and `error()` return `bool`.

---

## Public API

`lib/std/io.cove`, module `std::io`. Each declaration's comment names the C call its body makes, which is its whole body unless noted.

```
export import std::libc::io { FILE, stdin, stdout, stderr, EOF, size_t };

typedef FILE File;
enum Mode { READ, WRITE, APPEND, READ_UPDATE, WRITE_UPDATE, APPEND_UPDATE, READ_BINARY, WRITE_BINARY,
            APPEND_BINARY, READ_UPDATE_BINARY, WRITE_UPDATE_BINARY, APPEND_UPDATE_BINARY }    // one per line
enum Origin { FROM_START = SEEK_SET, FROM_CURRENT = SEEK_CUR, FROM_END = SEEK_END }

inline File *open_file(const char *path, Mode mode);             // fopen(path, modes[mode]): the stream, or NULL
inline File *temp_file();                                        // tmpfile(): the stream, or NULL
inline int remove(const char *path);                             // io::remove(path): 0, or nonzero
inline int rename(const char *old_path, const char *new_path);   // io::rename(old_path, new_path): 0, or nonzero
[[discardable, gnu::format(printf, 1, 2)]]
int printf(const char *format, ...args);                         // vprintf(format, args)
[[discardable]] inline int write(const char *text);              // fputs(text, stdout): non-negative, or EOF
[[discardable]] inline int write_line(const char *text);         // puts(text): non-negative, or EOF

impl File {
    [[discardable, gnu::format(printf, 2, 3)]]
    int printf(const char *format, ...args);                     // vfprintf(self, format, args)
    [[discardable]] inline int write(const char *text);          // fputs(text, self)
    [[discardable]] inline int write_line(const char *text);     // fputs(text, self), then fputc('\n', self)
    [[discardable]] inline int putc(int c);                      // fputc(c, self)
    [[discardable]] inline size_t write_bytes(const void *data, size_t size);   // fwrite(data, 1, size, self)
    inline int getc();                                           // fgetc(self)
    inline char *read_line(char *buffer, int size);              // fgets(buffer, size, self)
    inline size_t read_bytes(void *buffer, size_t size);         // fread(buffer, 1, size, self)
    inline int seek(long offset, Origin origin);                 // fseek(self, offset, origin): 0, or nonzero
    inline long tell();                                          // ftell(self): the position, or -1
    inline void rewind();                                        // rewind(self)
    inline int flush();                                          // fflush(self)
    inline int close();                                          // fclose(self)
    inline bool eof();                                           // feof(self) != 0
    inline bool error();                                         // ferror(self) != 0
    inline void clear_error();                                   // clearerr(self)
}
```

The ten methods that exist today keep their bodies, comments and attributes; `printf` keeps the one-line body `named-varargs` gives it.

---

## Internal Structure

The file opens with a three-line comment and the commented import:

```
// std::io: files and the standard streams over stdio.h, as an API of its own that passes on only the stdio.h names
// it lists; see README.md. Its functions are `inline`, all but the variadic printfs, so their calls can be inlined
// (spec 7.5).
// Importers get these six stdio.h names; here, `io::name` reaches a stdio.h name a declaration of std::io hides.
export import std::libc::io { FILE, stdin, stdout, stderr, EOF, size_t };
```

Then, in this order: `File`, `Mode`, `Origin`, `open_file`, `temp_file`, `remove`, `rename`, the free `printf`, `write`, `write_line`, and `impl File` with the methods in the order of `## Public API`. Each declaration has a one-line `/** … */` comment naming the C call and what it returns, as today's methods do. Each `Mode` enumerator, one per line, has a trailing `//` comment with its `fopen` string and, for the first six, what it does (`// "w": create or truncate, then write`). Every body but those of `open_file`, the two `printf`s and the method `write_line` is one statement on the signature's line.

`open_file`:

```
/**
 * fopen of the file at path in mode: the stream, or NULL on error, with errno saying why. A constant mode costs
 * nothing: once the call is inlined, the C compiler folds the table read to fopen's mode string.
 */
inline File *open_file(const char *path, Mode mode) {
    static const char *const modes[] = {
        [READ] = "r",
        [WRITE] = "w",
        // … one entry per enumerator, in the enum's order
        [APPEND_UPDATE_BINARY] = "a+b",
    };

    return fopen(path, modes[mode]);
}
```

The byte methods' `1` is the item size; their comments say so: `/** fwrite of the size bytes at data, as items of 1 byte: the number written, less than size on error. */`.

---

## Ordered Implementation Steps

1. **Start.** Branch from `main` after `named-varargs` and `selective-reexports` are merged. Check: `grep -n '\.\.\.args' lib/std/io.cove` shows the `printf` method, `grep -n 'varargs' lib/std/io.cove` prints nothing, and `grep -n 're-exports only the listed names' docs/spec.md` shows spec 2.2's new bullet.

2. **`lib/std/io.cove`.** Rewrite it as `## Public API` and `## Internal Structure` describe: replace `export import std::libc::io;` with the listed re-export and its comment, add the module-level declarations, rename `impl FILE` to `impl File`, keep the ten methods, and add `write_bytes`, `read_bytes`, `seek`, `tell`, `rewind` and `clear_error` where `## Public API` puts them. The free `printf` is the method's twin: `[[discardable, gnu::format(printf, 1, 2)]] int printf(const char *format, ...args) {`, then `return vprintf(format, args);` and `}` on lines of their own. Checks:
   - `grep -n '^export import' lib/std/io.cove` prints exactly the one listed re-export.
   - `wc -l lib/std/io.cove` is at most 145, and `grep -cvE '^\s*$|^\s*(//|/\*\*|\*)' lib/std/io.cove` at most 70.
   - `grep -nE '\b(remove|rename)\(' lib/std/io.cove` shows only the two declarations and the `io::remove` and `io::rename` calls, never a bare call of a hidden C name.

3. **`tests/run/std_io/`.** Replace `main.cove` and `expected.txt` with the files in `## Expected Behaviour`. Check: `build/debug_checked/cove run tests/run/std_io/main.cove --cflag -pedantic-errors --cflag -Werror` prints `expected.txt`.

4. **`tests/diagnostics/std_io_must_use/`.** Replace `main.cove` and `expected.txt` with the files in `## Expected Behaviour`.

5. **`tests/project/test_std_io.sh`.** Create it as in `## Expected Behaviour`.

6. **`tests/run/inlining/main.cove`.** After `import std::io;` (line 3), add `import std::libc::io as stdio;    // printf: std::io passes on only the stdio.h names it lists`. Nothing else changes, and `expected.txt` stays.

7. **`tests/run/named_varargs/main.cove`** (added by `named-varargs`). After `import std::io;`, add `import std::libc::io as stdio;    // printf and vprintf: std::io passes on only the stdio.h names it lists`. The test keeps `stdout.printf(…)`, `printf` and `vprintf` as written.

8. **Docs.** Make the edits of `## Documentation Impact`.

9. **Build and test.** `make`, `make test`, then the checks of `## Verification`. `git diff --stat main -- src` prints nothing.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `lib/std/io.cove` |
| Modify | `tests/run/std_io/main.cove` |
| Modify | `tests/run/std_io/expected.txt` |
| Modify | `tests/diagnostics/std_io_must_use/main.cove` |
| Modify | `tests/diagnostics/std_io_must_use/expected.txt` |
| Create | `tests/project/test_std_io.sh` |
| Modify | `tests/run/inlining/main.cove` |
| Modify | `tests/run/named_varargs/main.cove` |
| Modify | `lib/std/README.md` |
| Modify | `docs/tour.md` |
| Modify | `CLAUDE.md` |
| Modify | `NOTES.md` |

---

## Expected Behaviour

### Lowering

| Cove (an importer of `std::io`) | Generated C |
|---|---|
| `io::File *f = …;` | `std__io__File *f = …;`, with `typedef FILE std__io__File;` in `cove_types.h` |
| `FILE *g = …;` | `FILE *g = …;` |
| `stdout.write(s)`, `io::stdout.write(s)` | `std__io__File__write__inline__(stdout, s)` |
| `[[inline]] stdout.write(s);` | `std__io__File__write__always_inline__(stdout, s);` |
| `io::open_file(p, io::READ)` | `std__io__open_file__inline__(p, std__io__READ)`; at `-O1`, gcc 13 and clang 18 emit `fopen(p, "r")` with no table |
| `c != io::EOF`, `c != EOF` | `c != EOF` |
| `f.seek(0, io::FROM_END)` | `std__io__File__seek__inline__(f, 0, std__io__FROM_END)`, `std__io__FROM_END = SEEK_END` |
| `io::printf("%d\n", n)` | `std__io__printf("%d\n", n)`, the wrapper of `std__io__printf__va__` (spec 7.6) |

### Run test: `tests/run/std_io/`

`main.cove`:

```
// std::io's API (lib/std/README.md) with no other import: its own names as io::name, and the six stdio.h names it
// passes on (FILE, stdin, stdout, stderr, EOF, size_t) unqualified and as io::name.
import std::io;

int main() {
    // The standard output, through the shortcuts and through the stream's methods.
    io::printf("%s %d\n", "printf", 1);
    io::write("write ");
    io::write_line("line");
    stdout.printf("%s %d\n", "method", 2);
    stdout.write("method ");
    io::stdout.write_line("line");
    stdout.putc('c');
    stdout.putc('\n');
    io::printf("%d %d\n", io::stdin != nullptr, stderr != nullptr);

    // Reading back what was written to a temporary file.
    io::File *file = io::temp_file();

    if (file == nullptr) {
        return 1;
    }

    file.write_line("first");
    file.write("second");
    file.rewind();

    char buffer[16];
    io::printf("%s", file.read_line(buffer, (int)sizeof buffer));
    int c = file.getc();
    io::printf("%c %d\n", c, file.eof());

    while (file.getc() != EOF) {}

    io::printf("%d %d\n", file.eof(), file.error());

    // Bytes, seek and tell: the file holds "first\nsecond", 12 bytes.
    io::printf("%d\n", file.seek(-6, io::FROM_END));
    size_t count = file.read_bytes(buffer, 3);
    io::printf("%d %.3s %ld\n", (int)count, buffer, file.tell());
    (void)file.seek(0, io::FROM_START);
    file.write_bytes("FIRST", 5);
    (void)file.seek(-5, io::FROM_CURRENT);
    io::printf("%s", file.read_line(buffer, (int)sizeof buffer));
    io::printf("%d\n", file.close());

    // End of file and errors: /dev/null is empty, and writing to a stream opened for reading fails.
    FILE *in = io::open_file("/dev/null", io::READ);

    if (in == nullptr) {
        return 1;
    }

    io::printf("%d\n", in.read_line(buffer, 4) == nullptr);
    io::printf("%d\n", in.write_line("x") == io::EOF);
    io::printf("%d\n", in.write("x") == io::EOF);
    io::printf("%d\n", in.error());
    in.clear_error();
    io::printf("%d %d\n", in.error(), in.eof());
    io::printf("%d\n", in.close());
    io::printf("%d\n", stdout.flush());

    return 0;
}
```

`expected.txt`:

```
printf 1
write line
method 2
method line
c
1 1
first
s 0
1 0
0
3 sec 9
FIRST
0
1
1
1
1
0 0
0
0
```

The test compiles its C under `-pedantic-errors -Werror` (`tests/run.sh`). Each `seek` sits between a read and a write on the update stream, as C requires (C23 7.23.5.3).

### Diagnostics test: `tests/diagnostics/std_io_must_use/`

`main.cove`:

```
// Must-use results of std::io (lib/std/README.md): the writes are [[discardable]], the rest are not.
import std::io;

int main() {
    io::File *file = io::temp_file();
    char buffer[8];
    io::printf("%d\n", 1);
    io::write("text");
    io::write_line("line");
    file.printf("%d\n", 1);
    file.write("text");
    file.write_line("line");
    file.putc('c');
    file.write_bytes("b", 1);
    file.rewind();
    file.clear_error();
    file.getc();
    file.read_line(buffer, 8);
    file.read_bytes(buffer, 8);
    file.seek(0, io::FROM_START);
    file.tell();
    file.eof();
    file.error();
    file.flush();
    file.close();
    io::open_file("/dev/null", io::READ);
    io::temp_file();
    io::remove("none");
    io::rename("none", "other");

    return 0;
}
```

`expected.txt`:

```
main.cove:17:10: warning: result of 'getc()' is unused; cast it to (void) to discard it (spec 6)
main.cove:18:10: warning: result of 'read_line()' is unused; cast it to (void) to discard it (spec 6)
main.cove:19:10: warning: result of 'read_bytes()' is unused; cast it to (void) to discard it (spec 6)
main.cove:20:10: warning: result of 'seek()' is unused; cast it to (void) to discard it (spec 6)
main.cove:21:10: warning: result of 'tell()' is unused; cast it to (void) to discard it (spec 6)
main.cove:22:10: warning: result of 'eof()' is unused; cast it to (void) to discard it (spec 6)
main.cove:23:10: warning: result of 'error()' is unused; cast it to (void) to discard it (spec 6)
main.cove:24:10: warning: result of 'flush()' is unused; cast it to (void) to discard it (spec 6)
main.cove:25:10: warning: result of 'close()' is unused; cast it to (void) to discard it (spec 6)
main.cove:26:5: warning: result of 'io::open_file()' is unused; cast it to (void) to discard it (spec 6)
main.cove:27:5: warning: result of 'io::temp_file()' is unused; cast it to (void) to discard it (spec 6)
main.cove:28:5: warning: result of 'io::remove()' is unused; cast it to (void) to discard it (spec 6)
main.cove:29:5: warning: result of 'io::rename()' is unused; cast it to (void) to discard it (spec 6)
```

Lines 7–16 give nothing: the writes are `[[discardable]]`, and `rewind` and `clear_error` return `void`.

### Project test: `tests/project/test_std_io.sh`

Files by path need a directory the test may write to, which the fresh fixture copy is, so this is a project test, shaped like [tests/project/test_reexports.sh](tests/project/test_reexports.sh):

```bash
source "$(dirname "$0")/lib.sh"

# std::io's files by path (lib/std/README.md): open_file's modes as fopen's, then rename and remove, with C's results.
cat >source/main.cove <<'COVE'
import std::io;

/** Print the lines of the file at path, or "missing" when it cannot be opened for reading. */
void show(const char *path) {
    io::File *file = io::open_file(path, io::READ);

    if (file == nullptr) {
        io::write_line("missing");

        return;
    }

    char line[16];

    while (file.read_line(line, (int)sizeof line) != nullptr) {
        io::write(line);
    }

    (void)file.close();
}

/** Write text to the file at path, opened in mode. */
void put(const char *path, io::Mode mode, const char *text) {
    io::File *file = io::open_file(path, mode);
    file.write(text);
    (void)file.close();
}

int main() {
    show("notes.txt");
    put("notes.txt", io::WRITE, "one\n");
    put("notes.txt", io::APPEND, "two\n");
    show("notes.txt");
    put("notes.txt", io::READ_UPDATE, "ONE\n");
    show("notes.txt");
    put("notes.txt", io::WRITE_BINARY, "three\n");
    show("notes.txt");
    io::printf("%d\n", io::rename("notes.txt", "moved.txt"));
    show("notes.txt");
    show("moved.txt");
    io::printf("%d\n", io::remove("moved.txt"));
    io::printf("%d\n", io::remove("moved.txt") != 0);

    return 0;
}
COVE
prints "$(printf 'missing\none\ntwo\nONE\ntwo\nthree\n0\nmissing\nthree\n0\n1')" "$COVE" run
test ! -e notes.txt
test ! -e moved.txt
```

`READ` fails on a missing file, `WRITE` creates, `APPEND` adds at the end, `READ_UPDATE` overwrites in place without truncating, and `WRITE_BINARY` truncates. `rename` and `remove` return 0, and a second `remove` of the same path returns nonzero.

### Unchanged

- `run/inlining` prints its `expected.txt` with the one added import, which it needs for `printf`; `stdout.write("write\n")` calls `std::io`'s method on the re-exported `stdout`.
- `run/named_varargs` passes with the one added import, which it needs for `printf` and `vprintf`.

---

## Verification

- `make`, `make test` (the three tests above, and every other test unchanged).
- The table fold: `tmp=$(mktemp -d)`, `build/debug_checked/cove emit tests/run/std_io/main.cove -d "$tmp"`, then for `cc` in `gcc` and `clang`: `$cc -std=c2x -O1 -S -o - "$tmp/main.c" | grep -c modes` prints 0, and the assembly holds the string `"r"`.
- The tour's changed snippets compile: copy each `std::io` example of `## Documentation Impact` into its own `main.cove` under `"$tmp"` and `build/debug_checked/cove run` it with `--cflag -pedantic-errors --cflag -Werror`; the inlining one prints `done` and `12`.
- `grep -rn 'io::fopen\|io::stdout()\|passes on no C names\|re-exports .std::libc::io. with' lib/std/README.md docs/tour.md CLAUDE.md NOTES.md` prints nothing.
- `git diff --stat main -- src` prints nothing.

---

## Documentation Impact

No spec change beyond `selective-reexports`: the plan uses spec 2.2 and 2.5 as that plan leaves them, and 3.5, 3.7, 7.5 and 7.6 as they stand.

**`lib/std/README.md`:**

- Line 6: replace "`std::io` adds Cove-shaped methods on top of libc, and containers wait for generics." with "`std::io` is a readable API of its own over `stdio.h`, and containers wait for generics."
- Replace the whole `std::io` bullet (line 51 to the end of the file, as `named-varargs` leaves it) with:

````markdown
- **`std::io`**, files and the standard streams, as an API of its own over `stdio.h`. It passes on the listed names:
  `import std::io;` gives `stdio.h`'s `FILE`, `stdin`, `stdout`, `stderr`, `EOF` and `size_t`, unqualified and as `io::name`,
  with `export import std::libc::io { FILE, stdin, stdout, stderr, EOF, size_t };` (spec 2.2), and `std::io`'s own names
  below as `io::name`. The rest of `stdio.h` stays in `std::libc::io` and `std::libc`.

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
  | `io::Origin` | where `seek` counts from: `io::FROM_START`, `io::FROM_CURRENT`, `io::FROM_END`, whose values are `SEEK_SET`, `SEEK_CUR` and `SEEK_END` |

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
  | `read_bytes(buffer, size)` | `fread(buffer, 1, size, file)` | the bytes read, fewer at end of file or on error | must use |
  | `seek(offset, origin)` | `fseek` | 0, or nonzero | must use |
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
  - `stdout.printf("%d\n", n)` lowers to `std__io__File__printf(stdout, "%d\n", n)`. The
    writes are `[[discardable]]` because a stream remembers its errors: check `error()`, or the result of `flush()` or
    `close()`, where buffered output is written.
  - `std::io` passes on no other `stdio.h` name: `io::fopen` is an error, and a bare `printf` is not visible. Write
    `nullptr` for `NULL`.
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
````

**`docs/tour.md`:**

- The "Cove-shaped I/O" bullet ([docs/tour.md:333](docs/tour.md#L333)) and its example become:

````markdown
- **Cove-shaped I/O:** `import std::io;` gives files and the standard streams with readable names, `io::File` and
  methods on it, and the modes of `io::open_file` as an enum, so a typo in a mode is a compile error. Of `stdio.h`
  it passes on the listed names `FILE`, `stdin`, `stdout`, `stderr`, `EOF` and `size_t`; everything else is `io::name`:

```
import std::io;

int main() {
    io::File *file = io::open_file("notes.txt", io::WRITE);

    if (file == nullptr) {
        return 1;
    }

    file.printf("%d %d\n", 1, 2);        // fprintf, through vfprintf
    io::write_line("done");               // puts
    stdout.write("bye\n");                // fputs to the standard output

    return file.close() == EOF;
}
```

  Errors work as in C: `NULL` or `EOF`, and `errno` says why. `lib/std/README.md` lists the functions. The writes are `[[discardable]]`; check `file.error()` instead, or the result of `flush()` or `close()`, where buffered output is written. For `stdio.h` itself, also `import std::libc::io as stdio;`.
````

- In the "Inlining across modules" example ([docs/tour.md:350](docs/tour.md#L350)), replace `printf("%d\n", n);` with `io::printf("%d\n", n);`, since `printf` is not passed on. `stdout.write_line("done");` stays, and so does the sentence after the example.
- The "Variadic functions" example that `named-varargs` adds stays: its `stdout.printf(…)` calls work through the re-exported `stdout`.
- Cheat sheet ([docs/tour.md:428](docs/tour.md#L428)): the `fprintf(stdout, …)` row stays; add after it `| `fopen(path, "r")` | `io::open_file(path, io::READ)` with `import std::io;` |`.

**`CLAUDE.md`:** replace the `std::io` bullet of `## Decisions already made` ([CLAUDE.md:44](CLAUDE.md#L44), as `named-varargs` leaves it) with:

"- `std::io` (`lib/std/io.cove`) is a readable API of its own over `stdio.h` and passes on the listed names (user decisions, 2026-11-19): `export import std::libc::io { FILE, stdin, stdout, stderr, EOF, size_t };` passes on those six `stdio.h` names and no other (spec 2.2), it has no `import c` line, and it exports `typedef FILE File;`, `enum Mode` for `open_file` (twelve `fopen` modes, mapped by a `static const` table that folds to the string when inlined), `enum Origin` (`SEEK_*` values), `open_file`, `temp_file`, `remove`, `rename`, and the standard-output shortcuts `printf`, `write`, `write_line`, plus sixteen methods in `impl File`. Errors work as in C (`NULL` or `EOF`, and `errno`); every wrapper is its one C call, `inline` except the two `printf`s, which name their variable arguments (spec 7.6); writes are `[[discardable]]`."

**`NOTES.md`:**

- Status ([NOTES.md:7](NOTES.md#L7)): replace "and `std::io`, which re-exports `std::libc::io` with `export import` (spec 2.2) and adds ten methods to `FILE` in an `impl FILE`." with "and `std::io`, a readable API of its own over `stdio.h`: `io::File` with sixteen methods, `io::open_file` with an enum for the mode, and shortcuts to the standard output, passing on only `FILE`, `stdin`, `stdout`, `stderr`, `EOF` and `size_t` of `stdio.h`."
- Feature table: add the row `| `std::io` API of its own: `io::File`, `io::open_file`, a listed re-export | [std-io-api.md](plans/implemented/std-io-api.md) | not yet (`feature/std-io-api`) |`.
- The item "A clash with a `std::io` method is reported at `std::io`'s line" stays as it is.

---

## Potential Challenges

- **A hidden C name in a body.** `return remove(path);` inside `remove` calls the Cove function itself, an endless recursion; write `io::remove(path)`, and likewise `io::rename`.
- **`io` inside `std::io`.** In `lib/std/io.cove`, `io::` names `std::libc::io`, the file's binding, not `std::io` itself; a body never needs `std::io`'s own names qualified.
- **Update streams.** C requires a `seek`, `rewind` or `flush` between a write and a read on one stream; the run test's order keeps that, so do not reorder its lines.

---

## Critical Files

- [lib/std/io.cove](lib/std/io.cove) — the precedent and the file rewritten; read it after `named-varargs` changes `printf`.
- [plans/named-varargs.md](plans/named-varargs.md) — `...args`, forwarding, and the test and docs it adds that this plan edits.
- [plans/selective-reexports.md](plans/selective-reexports.md) — what a listed re-export passes on, binds and rejects.
- [lib/std/README.md](lib/std/README.md) — the `std::libc` topics and the section this plan replaces.
- [src/sema/impls.cpp:10](src/sema/impls.cpp#L10) — `impl_in_scope`, why methods work on any `FILE *` in an importer.
- [src/sema/check_inline.cpp:11](src/sema/check_inline.cpp#L11) — `is_const_object`, why the `static const` table may be copied.
- `docs/spec.md` 2.2 (visibility and re-exports), 2.5 (`m::name` for C names, line 121), 3.5 (scope, line 217), 3.7 (impls on C structs and Cove typedefs of them, line 251), 7.2, 7.5.
- [tests/project/test_reexports.sh](tests/project/test_reexports.sh) and [tests/project/lib.sh](tests/project/lib.sh) — the shape of a project test.

---

## Non-Goals

- **More `stdio.h` names in the list**, such as `NULL`, `BUFSIZ` or `FILENAME_MAX`: the user chose these six, and `nullptr` stands for `NULL`.
- **The rest of `stdio.h`**, listed as "only in `std::libc::io`" above: formatted input, string formatting, `ungetc`, buffering control, `freopen`, `fgetpos`, `fsetpos`, `perror`, `tmpnam`, element-sized `fread` and `fwrite`.
- **C11's exclusive modes** (`"wx"` and the like): another four enumerators and table entries when wanted.
- **Error results other than C's**, such as multiple return values: the user decided errors work as in C.
- **Changes to `std::libc::io`**, or to the spec beyond `selective-reexports`.

---

## Notes


[^list]: The list is what the API's results and receivers need: `FILE` for declarations, the three streams as receivers, `EOF` for comparing results, and `size_t` for declaring the byte methods' results. `std::libc::io` exposes `size_t`: it is a system-directory module, whose `stdio.h` brings what its included headers declare (spec 2.4), and `size_t n` with only `import std::libc::io;` compiles on 5d2a8d2. A bare `EOF` inside `std::io`, as in the `write_line` method, is the same C macro. A re-export cannot be renamed (`selective-reexports`), so the topic is bound as `io` in `std::io`, and the user files that need more of `stdio.h` take it under another name.

[^precedent-search]: Searched `lib/std/` and `tests/` for modules that export a typedef of a C type or map an enum to C values: `tests/run/import_aliases/geo.cove` has an exported enum, and spec 3.7 shows a Cove typedef of a C struct (`typedef struct tm Tm;`), but no enum stands for C strings or constants.

[^impl-file]: `impl FILE` would keep the symbols `std__io__FILE__<name>`, but the module's own name for the type is `File`, and `std::io` writes `File` everywhere else. The spelling changes only the C symbols and what `Self` prints as when this impl is collected first (spec 3.7); diagnostics still name the struct as the header does (`struct _IO_FILE`).


[^impl-in-scope]: Checked with a prototype of this `std::io` on 5d2a8d2, with `printf` written by hand: `io::File *f` with `f.getc()`, `auto g = io::open_file(…)` with `g.getc()`, and a method call on a `FILE *` returned by a `std::io` function all resolve and run in a file whose only import is `std::io`, and the generated C compiles under `-pedantic-errors -Werror -Wall -Wextra` with gcc 13.3 and clang 18.1. With `import std::libc;` added, `stdout.write("x")` works as well, which is what the listed re-export gives without it. The prototype gave every output and diagnostic in `## Expected Behaviour`; the run test then used `io::stdout()` where it now uses `stdout`, and the must-use test had one more line.


[^mode-table]: Checked on the prototype's generated C with gcc 13.3 and clang 18.1 at `-O1` and `-O2`: `main.c` loads the mode string's address directly and contains no `modes` symbol. A `switch` that returns `fopen(path, "r")` per case folds the same way but takes more lines. Bit flags (`io::WRITE | io::BINARY`) would allow combinations `fopen` rejects, such as reading with appending, and would lose the compile-time check the user asked for; `|` of two enumerators is an `int` in C anyway.

[^shortcuts]: They mirror C's `printf`, `fputs(s, stdout)` and `puts`, which `std::io` does not pass on. `io::write` and `io::write_line` are inline and cost what `fputs` and `puts` cost. `io::printf` keeps the meaning `io::printf` has in today's code, now as `std::io`'s own function. Like the `printf` method, it costs one more call than C's `printf`, because a variadic function's body is not inlined.

[^bytes]: `fread` and `fwrite` take an item size and a count. A byte count is what most callers want, and `fread(buffer, 1, size, file)` is the same call, so the wrappers do no extra work. Callers that read whole structs call `fread` from `std::libc::io`. The string method keeps the name `write`, so the byte methods spell out `bytes`.


## Implementation Notes

- **Start point.** The branch starts from `feature/cold-header-reads` (c6e8e03), the tip of the unmerged stack that holds `selective-reexports` and `named-varargs`, not from `main` after they merge. Step 1's checks hold there.
- **The verification grep.** `## Verification` expects `grep -rn 'io::fopen' …` to print nothing, but the README text this plan gives says "`io::fopen` is an error". That line is the plan's wording, kept as given; the grep's other patterns print nothing.
- **NOTES.md's feature row** ends in `` `feature/std-io-api` `` rather than "not yet (`feature/std-io-api`)", as the rows of the other unmerged branches in the stack do. The status line's test count goes from 237 to 238 for the new project test.
- **The tour's I/O bullet** is one line, as the tour's other bullets are, and its example's comments are aligned to one column; the words are the plan's.
- **The `read_bytes` comment** says "up to size bytes" rather than "at most size bytes", to keep the line within 120 columns.
- **The size.** `lib/std/io.cove` is 140 lines, 67 of them code; no line of `src/` changes.
