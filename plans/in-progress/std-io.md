---
depends-on: [libc-submodules, reexports]
---

# std::io — Implementation Plan

## Overview

Add the standard-library module `std::io`, the file `lib/std/io.cove`. It re-exports `std::libc::io` (`stdio.h`) with `export import`, and adds methods to C's `FILE` in an `impl FILE` block. A user writes `import std::io;` and gets `stdio.h`'s names unqualified (`printf`) and as `io::name` (`io::printf`, `io::stdout`), plus methods such as `stdout.printf("x %d\n", 1)` and `file.write_line("text")`. A method call lowers to a direct call of a mangled C function, `std__io__FILE__printf(stdout, "x %d\n", 1)` (spec 3.6, 3.7).

The change is one library file, two tests, a `std::io` entry in [lib/std/README.md](lib/std/README.md), a short example and a cheat-sheet row in [docs/tour.md](docs/tour.md), and one decision bullet in [CLAUDE.md](CLAUDE.md). The compiler does not change. **It needs both plans it depends on implemented first:** `libc-submodules` supplies `lib/std/libc/io.cove` and `lib/std/libc/varargs.cove`, and `reexports` supplies `export import`. Start the branch from the branch that holds both, or from `main` once they are merged.

**Budget: 0 lines of `src/`.** `lib/std/io.cove` is at most 75 lines, about 35 without comments and blank lines. Tests are about 55 lines, docs and `CLAUDE.md` about 35.

---

## Architecture Decisions

### `std::io` is a library module of `export import` and one `impl FILE`

`lib/std/io.cove` holds an import section and one `impl FILE` block. It has no other declarations. Its precedents are the binding module `std::libc` ([lib/std/libc.cove:1](lib/std/libc.cove#L1)) and the `impl FILE` example of spec 3.7 ([docs/spec.md:205](docs/spec.md#L205)). The shape is the motivating use that the reexports plan names. The user chose it.[^precedent]

### Its imports: re-export `std::libc::io`, plain import `std::libc::varargs`, no `import c`

The import section is exactly:

```
export import std::libc::io;
import std::libc::varargs;
```

- `export import std::libc::io;` passes on all of `stdio.h`: importers see its C names unqualified and as `io::name`, and `FILE` is a type name for them.
- `import std::libc::varargs;` gives `std::io` the `va_list`, `va_start` and `va_end` its `printf` needs, and puts `stdarg.h` into the program's C. It is not re-exported, so importers of `std::io` do not get `io::va_list`.[^varargs]
- `std::io` has no `import c` line of its own. A header of its own would read the whole header context through libclang again, and names it shares with `stdio.h` would belong to `std::libc::io` (the transitive-visibility gap in CLAUDE.md's known gaps). A header `std::io` needs later comes through a topic module instead.[^no-own-header]

`export import std::libc::io;` binds the module name `io` inside `lib/std/io.cove`. That is allowed: the file's own module is not a binding of that file.

### Writes are `[[discardable]]`; reads, queries, `flush` and `close` are must-use

`printf`, `write`, `write_line` and `putc` carry `[[discardable]]`. The other six methods keep Cove's default, so ignoring their result warns (spec 6.1). A stream remembers a write error in its error flag, and buffered output reaches the file at `flush()` or `close()`. So a program checks `error()`, `flush()` or `close()` instead of each write.[^discardable] The user chose this split; see Decisions Made by the User, 2.

### Method names follow C's, without the `f` and the stream argument

A method is named after the C function it calls, with the leading `f` dropped and the stream moved to the receiver: `printf` (`vfprintf`), `putc` (`fputc`), `getc` (`fgetc`), `flush`, `close`, `eof`, `error`. Two names differ from C, because C's own name would mislead. `write` calls `fputs`, since C's `puts` appends a newline and `fputs` does not. `write_line` writes the text and then a newline, as `puts` does. `read_line` calls `fgets`, since C's `gets` was removed in C11 for being unsafe.[^names]

| Call | Lowers to |
|---|---|
| `stdout.printf("%d\n", n)` | `std__io__FILE__printf(stdout, "%d\n", n)`, which calls `vfprintf(self, format, args)` |
| `file.write("x")` | `std__io__FILE__write(file, "x")`, which calls `fputs("x", self)` |
| `file.read_line(buffer, 16)` | `std__io__FILE__read_line(file, buffer, 16)`, which calls `fgets(buffer, 16, self)` |

### `printf` forwards its arguments by hand, and `gnu::format` counts `self`

Named variadic parameters were deferred by the user, so `printf` uses `va_list`, `va_start`, `vfprintf` and `va_end` itself. `[[gnu::format(printf, 2, 3)]]` makes the C compiler check the format against the arguments. Cove passes the attribute through unchanged to the C prototype `std__io__FILE__printf(FILE *self, const char *format, ...)`, so its indexes count the hidden `self` as parameter 1: the format is parameter 2 and the arguments start at 3, not 1 and 2.[^format-index] A comment in `io.cove` and a bullet in the README say so.

### No spec change

The library's contents are documented in `lib/std/README.md`, as for `std::libc` and its topics. Spec 3.7 already covers `impl FILE`, and the reexports plan covers `export import`.

---

## Decisions Made by the User

The user answered both questions on 2026-11-18 with the recommended default, so the plan stands as written.

1. **Which methods does `impl FILE` get?** Decided: the ten in `## Public API`: `printf`, `write`, `write_line`, `putc`, `getc`, `read_line`, `flush`, `close`, `eof`, `error`, with `eof` and `error` returning `bool` rather than C's `int`. Left out: `puts` (C's `puts` adds a newline, so `write` and `write_line` make the difference visible), `vprintf(format, va_list)` for user-written wrappers (`vfprintf(file, format, args)` is already one call), and byte I/O through `fread` and `fwrite` (C's functions serve, and a byte `write` would clash with the string `write`).
2. **Which methods are `[[discardable]]`?** Decided: the four writes (`printf`, `write`, `write_line`, `putc`), and must-use for `getc`, `read_line`, `eof`, `error`, `flush` and `close`. The alternative also makes `flush` and `close` discardable, as they are in C, at the cost of a silent ignored write error. Under the recommendation, `stdout.flush();` warns and is written `(void)stdout.flush();`.

---

## Public API

`lib/std/io.cove`, module `std::io`. Each method's C function is `std__io__FILE__<name>` with a first parameter `FILE *self`.

```
impl FILE {
    [[discardable, gnu::format(printf, 2, 3)]]
    int printf(const char *format, ...);            // vfprintf(self, format, args): characters written, or negative
    [[discardable]]
    int write(const char *text);                     // fputs(text, self): non-negative, or EOF
    [[discardable]]
    int write_line(const char *text);                // fputs(text, self), then fputc('\n', self): non-negative, or EOF
    [[discardable]]
    int putc(int c);                                 // fputc(c, self): c, or EOF
    int getc();                                      // fgetc(self): the next character, or EOF
    char *read_line(char *buffer, int size);         // fgets(buffer, size, self): buffer, or NULL
    int flush();                                     // fflush(self): 0, or EOF
    int close();                                     // fclose(self): 0, or EOF
    bool eof();                                      // feof(self) != 0
    bool error();                                    // ferror(self) != 0
}
```

---

## Internal Structure

`lib/std/io.cove` starts with a comment and the import section:

```
// std::io: stdio.h through std::libc::io, which it re-exports, and methods on FILE; see README.md.
export import std::libc::io;
import std::libc::varargs;    // va_list for printf; not re-exported
```

Each method has a one-line `/** … */` comment before its attribute line, saying which C function it calls and what it returns. Attributes go on their own line before the method. Every method except `printf` and `write_line` has a one-statement body, `return <call from the Public API comment>;`, on the same line as its signature: `int getc() { return fgetc(self); }`.

`printf` and `write_line` are the only bodies with more than one statement:

```
    /**
     * fprintf on this stream: the number of characters written, or a negative value on error. The indexes in
     * gnu::format count the hidden self as parameter 1, so the format is 2 and its arguments start at 3.
     */
    [[discardable, gnu::format(printf, 2, 3)]]
    int printf(const char *format, ...) {
        va_list args;
        va_start(args, format);
        int written = vfprintf(self, format, args);
        va_end(args);

        return written;
    }

    /** fputs of text, then a newline: non-negative on success, EOF on error. */
    [[discardable]]
    int write_line(const char *text) {
        if (fputs(text, self) == EOF) {
            return EOF;
        }

        return fputc('\n', self);
    }
```

---

## Ordered Implementation Steps

1. **Check the base.** Both dependencies must be in `HEAD`: `ls lib/std/libc/io.cove lib/std/libc/varargs.cove` lists both files, and `grep -n 'is_export' src/modules/imports.h` prints a line. Run `make`; `readlink build/lib/cove` prints `../../lib`.

2. **Create `lib/std/io.cove`** as `## Internal Structure` and `## Public API` describe, methods in the Public API order. Check: `grep -c '^import c' lib/std/io.cove` prints `0`; `grep -c '^ *\[\[discardable' lib/std/io.cove` prints `4`; `wc -l lib/std/io.cove` prints at most `75`.

3. **Create `tests/run/std_io/`** with `main.cove` and `expected.txt` exactly as in `## Expected Behaviour`. Check: `build/debug_checked/cove run tests/run/std_io/main.cove --cflag -pedantic-errors --cflag -Werror` prints the expected text, with `--cc gcc` and with `--cc clang` (prefix `env -u COVE_HOME -u COVE_PATH` if either is set in your shell).

4. **Create `tests/diagnostics/std_io_must_use/`** with `main.cove` and `expected.txt` exactly as in `## Expected Behaviour`. Check: `build/debug_checked/cove emit tests/diagnostics/std_io_must_use/main.cove -d /tmp/x` prints the six warnings and exits 0.

5. **Update `lib/std/README.md`.**
   - First paragraph: replace "Later modules add Cove-shaped APIs on top of libc under their own names (`std::io`), and containers wait for generics." with "`std::io` adds Cove-shaped methods on top of libc, and containers wait for generics."
   - Under `## Modules`, after the `std::libc::<topic>` entry the libc-submodules plan adds, add the entry below. Check: `grep -c 'std__io__FILE__printf' lib/std/README.md` prints `1`.

     ```
     - **`std::io`**, `stdio.h` with methods on `FILE`. It re-exports `std::libc::io` (spec 2.2), so `import std::io;`
       gives every name `stdio.h` brings, unqualified and as `io::name` (`io::printf`, `io::stdout`), and adds these
       methods to `FILE`:

       | Method | Calls | Returns | Result |
       | --- | --- | --- | --- |
       | `printf(format, ...)` | `vfprintf` | the number of characters written, or a negative value | discardable |
       | `write(text)` | `fputs` | non-negative, or `EOF` | discardable |
       | `write_line(text)` | `fputs`, then `fputc('\n')` | non-negative, or `EOF` | discardable |
       | `putc(c)` | `fputc` | `c`, or `EOF` | discardable |
       | `getc()` | `fgetc` | the next character, or `EOF` | must use |
       | `read_line(buffer, size)` | `fgets` | `buffer`, or `NULL` at end of file or on error | must use |
       | `flush()` | `fflush` | 0, or `EOF` | must use |
       | `close()` | `fclose` | 0, or `EOF` | must use |
       | `eof()` | `feof` | `true` at end of file | must use |
       | `error()` | `ferror` | `true` after an error | must use |

       `stdout.printf("%d\n", n)` lowers to `std__io__FILE__printf(stdout, "%d\n", n)`. The writes are
       `[[discardable]]` because a stream remembers its errors: check `error()`, or the result of `flush()` or
       `close()`, where buffered output is written.
       - The methods can be called in each module that imports `std::io` directly or through a re-export (spec 3.5).
       - Their names are taken on `FILE` in every program that contains `std::io`: another `impl FILE` there may not
         define a method of the same name (spec 3.2).
       - `std::io` and `std::libc::io` both bind `io`, so a file that needs both imports one under another name
         (`import std::libc::io as cio;`). It rarely needs to: `std::io` passes on all of `std::libc::io`.
       - `std::io` imports `std::libc::varargs` for its own `printf` and does not pass it on. A module that uses
         `va_list` imports `std::libc::varargs` or `std::libc` itself.
       - A method that forwards a format, like `printf`, writes its arguments out by hand with `va_list` and
         `vfprintf`. In `gnu::format` its indexes count the hidden `self` as parameter 1:
         `[[gnu::format(printf, 2, 3)]] int printf(const char *format, ...)`.
       - `std::io` has no `import c` line. A header it needs comes through a `std::libc::<topic>` module, for the
         reason the topics import no other module (above).
     ```

6. **Update `docs/tour.md`.**
   - Section 7, after the bullet "**The C standard library:**" ([docs/tour.md:332](docs/tour.md#L332), as the libc-submodules plan extends it), add this bullet, code block and continuation line, in the layout of the "**Methods on C structs:**" bullet above it:

     ````
     - **Cove-shaped I/O:** `import std::io;` gives everything `stdio.h` declares, unqualified and as `io::name`, and methods on `FILE`:

     ```
     import std::io;

     int main() {
         printf("%s\n", "C's printf");
         stdout.printf("%d %d\n", 1, 2);    // FILE's method, which calls vfprintf
         stdout.write_line("done");         // fputs, then a newline
         return 0;
     }
     ```

       `lib/std/README.md` lists the methods. The writes are `[[discardable]]`; check `stdout.error()` or the result of `close()` instead.
     ````

   - Cheat sheet ([docs/tour.md:395](docs/tour.md#L395)): after the `import std::libc;` row and the row the libc-submodules plan adds, add `` | `fprintf(stdout, "%d\n", n)` | `stdout.printf("%d\n", n)` with `import std::io;` | ``.
   - Check: `grep -c 'std::io' docs/tour.md` prints at least `3`.

7. **Add a decision to `CLAUDE.md`**, a bullet after the C standard library bullet that the libc-submodules plan adds after "C header visibility" ([CLAUDE.md:42](CLAUDE.md#L42)): "- `std::io` (`lib/std/io.cove`) re-exports `std::libc::io` with `export import` and adds methods to `FILE` in an `impl FILE` (user decision, 2026-11-18): `printf`, `write`, `write_line`, `putc` (`[[discardable]]`), `getc`, `read_line`, `flush`, `close`, `eof`, `error`. Named variadic parameters were deferred, so `printf` forwards with `va_list` and `vfprintf`; `std::io` imports `std::libc::varargs` without re-exporting it, and has no `import c` line."

8. **Run `make test`.** All tests pass, including `run/std_io` and `diagnostics/std_io_must_use`. `git diff --stat <base> -- src` prints nothing, where `<base>` is the start point from step 1.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Create | `lib/std/io.cove` |
| Create | `tests/run/std_io/main.cove` |
| Create | `tests/run/std_io/expected.txt` |
| Create | `tests/diagnostics/std_io_must_use/main.cove` |
| Create | `tests/diagnostics/std_io_must_use/expected.txt` |
| Modify | `lib/std/README.md` |
| Modify | `docs/tour.md` |
| Modify | `CLAUDE.md` |

---

## Expected Behaviour

Both tests were run against a prototype: the compiler from `feature/c-header-cache`, with a scratch system directory holding `std/libc/io.cove`, `std/libc/varargs.cove` and the planned `std/io.cove`. Because `export import` does not exist there, the prototype's `std/io.cove` used a plain `import std::libc::io;` and the test files added `import std::libc::io as cio;`, writing `cio::` for `io::`. The output was identical with gcc 13 and clang 18 under `-pedantic-errors -Werror`.[^checked]

### Names and methods through `import std::io;`

`tests/run/std_io/main.cove`:

```
// std::io: stdio.h's names through std::io's re-export of std::libc::io, and the methods of its impl FILE.
import std::io;

int main() {
    // stdio.h's names, unqualified and as io::name (std::io re-exports std::libc::io, spec 2.2).
    printf("%s\n", "plain");
    io::printf("%d\n", io::EOF < 0);

    // Writing to stdout, a macro of type FILE * (spec 2.4).
    stdout.printf("%s %d\n", "printf", 1);
    stdout.write("write ");
    stdout.write_line("line");
    io::stdout.putc('c');
    stdout.putc('\n');

    // Reading back what was written to a temporary file.
    FILE *file = tmpfile();
    file.write_line("first");
    file.write("second");
    rewind(file);

    char buffer[16];
    printf("%s", file.read_line(buffer, (int)sizeof buffer));
    int c = file.getc();
    printf("%c %d\n", c, file.eof());

    while (file.getc() != EOF) {}

    printf("%d %d\n", file.eof(), file.error());
    printf("%d\n", file.close());
    printf("%d\n", stdout.flush());

    return 0;
}
```

`tests/run/std_io/expected.txt`:

```
plain
1
printf 1
write line
c
first
s 0
1 0
0
0
```

| Output | Checks |
|---|---|
| `plain`, `1` | unqualified and `io::` C names through the re-export, `io::EOF` a macro |
| `printf 1` to `c` | `printf`, `write`, `write_line`, `putc` on `stdout` and `io::stdout` |
| `first`, `s 0` | `read_line` keeps the newline; `getc` reads the next character; not yet at end of file |
| `1 0` | `eof()` after reading everything, `error()` false |
| `0`, `0` | `close()` and `flush()` succeed |

### Which results must be used

`tests/diagnostics/std_io_must_use/main.cove`:

```
// Must-use results of std::io's FILE methods (spec 6): the writes are [[discardable]], the rest are not.
import std::io;

int main() {
    FILE *file = tmpfile();
    char buffer[8];
    file.printf("%d\n", 1);
    file.write("text");
    file.write_line("line");
    file.putc('c');
    file.getc();
    file.read_line(buffer, 8);
    file.eof();
    file.error();
    file.flush();
    file.close();

    return 0;
}
```

`tests/diagnostics/std_io_must_use/expected.txt`:

```
main.cove:11:10: warning: result of 'getc()' is unused; cast it to (void) to discard it (spec 6)
main.cove:12:10: warning: result of 'read_line()' is unused; cast it to (void) to discard it (spec 6)
main.cove:13:10: warning: result of 'eof()' is unused; cast it to (void) to discard it (spec 6)
main.cove:14:10: warning: result of 'error()' is unused; cast it to (void) to discard it (spec 6)
main.cove:15:10: warning: result of 'flush()' is unused; cast it to (void) to discard it (spec 6)
main.cove:16:10: warning: result of 'close()' is unused; cast it to (void) to discard it (spec 6)
```

### Further cases, checked by hand on the prototype (not added as tests)

| Program | Result |
|---|---|
| `stdout.printf("%d\n", "text");`, run with `--cflag -Werror` | the C compiler reports, at that Cove line, "format '%d' expects argument of type 'int', but argument 3 has type 'char *'" (argument 3 counts `self`) |
| `tests/run/std_io` with `--cflag -O2 --cflag -D_FORTIFY_SOURCE=2 --cflag -pedantic-errors --cflag -Werror` | prints `expected.txt` |
| `import std::io;` then `import std::libc::io;` | error: `'io' is already bound by another import in this file` (existing rule) |
| a module of the program with `impl FILE { int write(const char *s) { … } }` | error at `std::io`'s `write`: `'struct _IO_FILE' already has a function named 'write' (spec 3.2)` |
| a module that imports `std::libc::io` but not `std::io` calls `stdout.write_line("hi")` | error: `'struct _IO_FILE' has no member named 'write_line'; 'write_line' is defined in an impl in module 'std::io', which this file does not import (spec 3.5)` |
| `std/io.cove` without `import std::libc::varargs;` | the C compiler reports "unknown type name 'va_list'" in `std__io__FILE__printf` |

---

## Verification

- `make test` passes, with the two new cases among the passed tests.
- `make PROFILE=release test` passes.
- `git diff --stat <base> -- src` prints nothing.
- Manual: the hand-checked rows of `## Expected Behaviour`, at least the `gnu::format` and `_FORTIFY_SOURCE` rows.
- Manual: `make PROFILE=release install PREFIX=<scratch dir>`, then `<scratch dir>/bin/cove run tests/run/std_io/main.cove` prints the expected text, which checks that the `install` rule copies `lib/std/io.cove`.

---

## Documentation Impact

- `lib/std/README.md`: the `std::io` entry with its method table and rules (step 5).
- `docs/tour.md` section 7 and the cheat sheet (step 6).
- `CLAUDE.md` decisions (step 7).
- `docs/spec.md` and `docs/build.md` do not change.

---

## Potential Challenges

- **`gnu::format` indexes count `self`.** Writing `gnu::format(printf, 1, 2)` makes the C compiler check `self` as the format; keep `2, 3` and the comment.
- **Argument evaluation order.** C leaves the order of a call's arguments unspecified, so the run test keeps each read (`getc`, `read_line`) out of an argument list that also queries the stream.
- **`std::io` and `std::libc::io` both bind `io`.** A test or example that needs both must rename one; the run test imports only `std::io`.
- **`va_list` in a user module compiles without importing `std::libc::varargs`** whenever `std::io` is in the program, because every header goes into `cove_types.h` (CLAUDE.md's known gaps). The README tells users to import it anyway.
- **`tmpfile()` needs a writable temporary directory.** The test machine has `/tmp`; nothing to do.

---

## Critical Files

- [lib/std/libc.cove](lib/std/libc.cove) — the precedent library module.
- [lib/std/README.md](lib/std/README.md) — where the library is documented.
- [plans/libc-submodules.md](plans/libc-submodules.md) — `std::libc::io`, `std::libc::varargs`, and the rule that a library module holds no header it shares with a module below.
- [plans/reexports.md](plans/reexports.md) — what `export import` passes on.
- [docs/spec.md:205](docs/spec.md#L205) (3.7) — impls on C structs and their symbol names; [:184](docs/spec.md#L184) (3.5) the scope rule; [:339](docs/spec.md#L339) (6.1) must-use and `[[discardable]]`.
- [tests/run/std_libc/main.cove](tests/run/std_libc/main.cove) — the existing library test the new run test follows.
- [tests/diagnostics/must_use_methods/main.cove](tests/diagnostics/must_use_methods/main.cove) — the must-use diagnostics test the new one follows.
- [tests/run.sh](tests/run.sh) — how run and diagnostics tests are executed.

---

## Non-Goals

- **Named variadic parameters (`...args`)**: deferred by the user, so `printf` forwards by hand.
- **Re-exporting `std::libc::varargs` or other topics**: the user chose to re-export `std::libc::io` only.
- **Opening files through a method or static function** (`FILE::open`): `fopen` already comes through the re-export, and a static function would only rename it.
- **Byte I/O, `scanf`-style input, `vprintf`, and methods on other C structs**: C's functions serve; see Decisions Made by the User, 1.
- **Generic or trait-based printing**: waits for generics.
- **Any change in `src/`**: everything above works with the compiler as the two dependency plans leave it.

---

## Notes

[^precedent]: The user decided that `std::io` re-exports `std::libc::io` with `export import` and adds constructs such as an `impl FILE` block. Searched for other library modules with declarations: `lib/std/` holds only `libc.cove`, a binding module, so `std::io` is the first library module with an impl. Its `impl FILE` follows the spec 3.7 example and the prototype the user ran on `feature/c-header-cache`, where an `impl FILE` method `printf` lowered to `main__FILE__printf(stdout, …)` and printed correctly, also with `-D_FORTIFY_SOURCE=2`.

[^varargs]: With only `import std::libc::io;`, the prototype failed in the C compiler with "unknown type name 'va_list'" in `std__io__FILE__printf`: glibc's `stdio.h` includes `stdarg.h` only for `__gnuc_va_list` and, under `-std=c2x`, does not declare `va_list` (`io::va_list` is "module 'std::libc::io' has no declaration named 'va_list'"). `va_start` and `va_end` come only from `stdarg.h`. So `stdarg.h` must be in the program, and `std::libc::varargs` is the topic that brings it. An `export import` of it would hand users `io::va_list` and `io::va_start`, which they did not ask for.

[^no-own-header]: With transitive visibility, which every library module has, each C declaration belongs to the `#include` line that first brought its file. `std::io`'s own headers would be read after `std::libc::io`'s `stdio.h`, so whatever they share through a guarded sub-header would belong to `std::libc::io`. The libc-submodules plan records the same gap for topic modules and says `std::io` must not add `import c "stdio.h"`. A module with no header of its own is also never read by libclang, so `std::io` adds nothing to header reading time.

[^discardable]: C marks none of these functions `[[nodiscard]]`. Cove makes every result must-use by default and keeps `[[discardable]]` for results that are routinely ignored. A write's result only repeats the stream's error flag, which `ferror` reports later, so ignoring it loses nothing. `getc`, `read_line`, `eof` and `error` return data, and ignoring a query is always a mistake. `flush` and `close` are where buffered output is actually written, so their result is the one place a write error may first show.

[^names]: The user listed "puts/write of a string" as options. `puts` with `fputs`'s meaning would surprise a C programmer, who expects a newline. `write` with no newline and `write_line` with one say which is which. A method may share a name with a C function or a POSIX one (`write` in `unistd.h`): it is found only through `.` on a `FILE` and its C name is mangled.

[^format-index]: GCC and Clang count a function's parameters from 1, and the generated prototype's first parameter is `self`. The prototype confirmed it: a mismatched argument was reported as "argument 3".

[^checked]: The prototype's `std/libc/io.cove` and `std/libc/varargs.cove` held the lines the libc-submodules plan specifies. The six warnings of `std_io_must_use` were produced with lines 12 to 17, one more than in the planned file, because of the extra `import std::libc::io as cio;` line; the planned file has lines 11 to 16. The unqualified `printf` and the type name `FILE` came from the extra plain import there; through `export import`, the reexports plan's C-name fold provides them.

---

## Implementation Notes

- `src/` is unchanged, and `lib/std/io.cove` is 55 lines.
- One deviation: step 3 asked for `tests/run/std_io/` exactly as in `## Expected Behaviour`, which tests only results on success. The audit found that the README's results on failure (`EOF` from `write` and `write_line`, `NULL` from `read_line` at end of file, `error()` true after an error) and `write_line`'s early `return EOF;` were never run. The test now also opens `/dev/null` for reading, reads past its end and writes to it, printing five more lines (`1`, `1`, `1`, `1`, `0`, before the final `flush()` line). Each read, write and query stays in an argument list of its own, as `## Potential Challenges` asks.
- `## Internal Structure` put each method's attributes on a line of their own. After the audit they sit on the method's line, as in `tests/diagnostics/must_use_methods/main.cove`, since every line stays under 120 columns; the method comments also name their parameters (`~/.claude/CODE_CONVENTIONS.md`, Documentation). The tour's line on checking results names `flush()` beside `close()`, as the README does. The file stays 55 lines.
- The parts the prototype could not test, because `export import` did not exist there (`[^checked]`), work through the reexports plan's C-name fold with no change to the planned files: the unqualified `printf`, `io::printf`, `io::EOF` and `io::stdout`, and `FILE` as a type name in `tests/run/std_io/main.cove`; the six warnings of `tests/diagnostics/std_io_must_use` fall on lines 11 to 16, as planned.
- The hand-checked rows of `## Expected Behaviour` were re-run on this branch and give the planned results, including the `gnu::format` row ("argument 3 has type 'char *'"), the `_FORTIFY_SOURCE=2` row, and the row without `import std::libc::varargs;` ("unknown type name 'va_list'"). The tour's new example compiles and runs with `-pedantic-errors -Werror`, and `make PROFILE=release install` into a scratch prefix copies `lib/std/io.cove`, whose installed compiler prints the run test's expected text.
