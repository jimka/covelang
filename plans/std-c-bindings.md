---
depends-on: [std-lib-install]
---

# C Standard Library Bindings — Implementation Plan

## Overview

Add the first standard-library module, `std::libc`: a binding module (a `.cove` file that holds only `import c` lines) at `lib/std/libc.cove`. It imports the 14 common C23 headers at once, so `import std::libc;` stands in for the usual block of `#include <std….h>` lines. `math.h` says `link "m"`. std stays a thin layer on libc; Cove-shaped modules such as `std::io` come later under their own names.

The change is a library file, one run test and docs. **It builds on the unmerged branch `feature/std-lib-install`**, which adds `lib/std/`, `make install` and the `build/lib/cove -> ../../lib` link that lets the repo's compiler find `std` without `COVE_HOME`. That branch has no plan file. It must be merged into `main` before this plan is implemented, or this branch must start from it.

**Budget: 0 lines of compiler source** (`src/` is not touched). Outside `src/`: `lib/std/libc.cove` about 16 lines, the run test about 50 lines plus 9 lines of expected output, docs about 15 lines.

---

## Architecture Decisions

### One umbrella module, `std::libc`

`lib/std/libc.cove` imports all chosen headers. There are no per-header modules. It follows the binding-module pattern of spec 2.4 ([docs/spec.md:57](docs/spec.md#L57)) and [docs/build.md:41](docs/build.md#L41) (`zlib.cove` holding one `import c … link …` line), and the std-module fixture [tests/project/fixture/home/std/text.cove](tests/project/fixture/home/std/text.cove).

A module's last path segment becomes a name in every importing file, and that name blocks the C name of the same spelling.[^name-clash] So the module's name must be one that C code never uses: `libc`.[^why-umbrella] A user who wants a single header keeps writing `import c "stdio.h";`, which already works.

| In the importing file | `import std::libc;` | Per-header `import std::c::time;` (rejected) |
|---|---|---|
| `time_t t = time(NULL);` | works | error: `'time' is a module; name one of its declarations as 'time::name'` |
| `const char *stdio = "x";` (with `import std::c::stdio;`) | works | error: `'stdio' shadows the module name 'stdio' (spec 2.5)` |
| `int libc = 0;` | error: `'libc' shadows the module name 'libc' (spec 2.5)` | — |

### The header list

`std::libc` imports these headers, in alphabetical order: `assert.h`, `ctype.h`, `errno.h`, `float.h`, `inttypes.h`, `limits.h`, `math.h` (with `link "m"`), `stdarg.h`, `stddef.h`, `stdint.h`, `stdio.h`, `stdlib.h`, `string.h`, `time.h`.

Every other C23 header is left out. Each still works through `import c "h";`. The reasons:

| Header | Why it is left out |
|---|---|
| `complex.h`, `tgmath.h` | define the macro `I` (and `complex`), which would break any importer's variable named `I` |
| `iso646.h` | defines `and`, `or`, `not` … as macros |
| `stdbool.h`, `stdalign.h`, `stdnoreturn.h` | add nothing in C23 (`bool`, `alignas` are keywords; `cove_types.h` already includes the first two for older compilers); `noreturn` as a macro breaks `[[noreturn]]` |
| `threads.h` | needs `-lpthread` on glibc before 2.34 |
| `stdbit.h`, `stdckdint.h` | `stdckdint.h` is missing in gcc 13 and clang 18; `stdbit.h` needs glibc 2.39 |
| `stdatomic.h`, `signal.h`, `setjmp.h`, `locale.h`, `fenv.h`, `wchar.h`, `wctype.h`, `uchar.h` | not common enough to put their names into every importer |

### Math links `libm` in the binding, and the driver keeps `-lm`

`lib/std/libc.cove` writes `import c "math.h" link "m";`, so the binding states its own library as spec 2.4 asks. The driver's hardcoded `-lm` at [src/main.cpp:216](src/main.cpp#L216) stays, because programs that write `import c "math.h";` directly rely on it. The command line then ends `-lm -lm`, which the linker accepts.

### No compiler change; the macros the parser cannot read become a documented gap

Three kinds of macro use do not parse in Cove today, with or without `std::libc`: a macro that takes a type (`va_arg(args, int)`, `offsetof(struct Pair, b)`) and a macro pasted between string literals (`"%" PRId64`).[^macro-gaps] The plan documents them in `lib/std/README.md` and in the known gaps in `CLAUDE.md`. It does not fix them.

### The test uses the default system directory

The run test does `import std::libc;` with no `COVE_HOME`. `tests/run.sh` unsets `COVE_HOME` and `COVE_PATH` ([tests/run.sh:13](tests/run.sh#L13)). The compiler then finds `lib/` through `build/lib/cove`, which `make` creates before linking `cove` (the `$(TARGET)` rule in the `Makefile` on `feature/std-lib-install`). `make test` depends on `$(TARGET)`, so the link always exists when the test suite runs that way.

---

## Internal Structure

`lib/std/libc.cove`, in full:

```
// The common C standard library headers, see README.md. Other headers: import c "h"; directly.
import c "assert.h";
import c "ctype.h";
import c "errno.h";
import c "float.h";
import c "inttypes.h";
import c "limits.h";
import c "math.h" link "m";
import c "stdarg.h";
import c "stddef.h";
import c "stdint.h";
import c "stdio.h";
import c "stdlib.h";
import c "string.h";
import c "time.h";
```

A comment is allowed before the imports (spec 2.1).

---

## Ordered Implementation Steps

1. **Check the base.** `git log --oneline -3` must show `Add lib/std and a make install target` (from `feature/std-lib-install`) in the history. Run `make`; check `readlink build/lib/cove` prints `../../lib`.

2. **Create `lib/std/libc.cove`** with the content in `## Internal Structure`. Check: `grep -c '^import c' lib/std/libc.cove` prints `14`.

3. **Create the run test `tests/run/std_libc/`.** `main.cove` and `expected.txt` exactly as in `## Expected Behaviour`. Check: `build/debug_checked/cove run tests/run/std_libc/main.cove --cflag -pedantic-errors --cflag -Werror` prints the expected text, with `env -u COVE_HOME -u COVE_PATH` in front if either is set in your shell. `build/debug_checked/cove deps tests/run/std_libc/main.cove` lists `std::libc (…/lib/std/libc.cove)` with the 14 `import c` lines.

4. **Rewrite `lib/std/README.md`.** Keep its first paragraph. Add a `## Modules` section with one entry:
   - `std::libc` — the 14 headers (list them), with `libm` linked. Write `import std::libc;` in each module that calls libc: C headers reach only direct importers (spec 2.2).
   - Other C headers: `import c "h";` as before.
   - What does not parse yet: macros that take a type (`va_arg`, `offsetof`) and macros between string literals (`PRId64`). Use `vprintf`-style functions, `sizeof`, and casts to `long long` / `%lld` meanwhile.
   - `assert` follows `NDEBUG` as defined on the C compiler's command line (`--cflag -DNDEBUG`), not a `#define` in a `.cove` file, because the header is included through `cove_types.h` before the module's own lines.

   Add one sentence to the first paragraph: later modules add Cove-shaped APIs on top of libc under their own names (`std::io`), and containers wait for generics.

5. **Update `docs/tour.md`.**
   - Section 7, after the "Calling C from Cove" bullet ([docs/tour.md:317](docs/tour.md#L317)), add this bullet:

     ```
     - **The C standard library:** `import std::libc;` imports the common headers (`stdio.h`, `stdlib.h`, `string.h`, `math.h` and the rest listed in `lib/std/README.md`) and links `libm`. Write it in each module that calls libc.
     ```

   - Cheat sheet ([docs/tour.md:379](docs/tour.md#L379)), after the `#include <stdio.h>` row, add this row:

     ```
     | `#include <stdio.h>`, `<stdlib.h>`, `<string.h>` … | `import std::libc;` |
     ```

   - Leave the tour's existing `import c "stdio.h";` examples unchanged.

6. **Update `docs/build.md`.** In "Finding modules", extend the sentence "The standard library's `std` modules are in the repository's `lib/std/`." with "; `lib/std/README.md` lists them, starting with `std::libc`, the C standard library." Check: `grep -n 'std::libc' docs/build.md` shows one line.

7. **Update `CLAUDE.md` known gaps** ([CLAUDE.md:25](CLAUDE.md#L25)). After the sentence ending "and `#if` around declarations is ignored by the frontend.", add: "A macro whose argument is a type (`va_arg`, `offsetof`) or that sits between string literals (`\"%\" PRId64`) does not parse."

8. **Run `make test`.** All tests pass, including `run/std_libc`. Run `git diff --stat main -- src` (with `feature/std-lib-install` merged into `main`) — expect no output.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Create | `lib/std/libc.cove` |
| Create | `tests/run/std_libc/main.cove` |
| Create | `tests/run/std_libc/expected.txt` |
| Modify | `lib/std/README.md` |
| Modify | `docs/tour.md` |
| Modify | `docs/build.md` |
| Modify | `CLAUDE.md` |

---

## Expected Behaviour

The run test covers one call or macro from each header, a variadic function, and a Cove function that shares a libc name. It was checked with gcc 13 and clang 18 under `-pedantic-errors -Werror`, using a scratch system directory.

`tests/run/std_libc/main.cove`:

```
// The C standard library through std::libc: one call or macro from each of its headers.
import std::libc;

// A Cove function may share a libc name: it is mangled (main__remove), and this module's own name wins.
int remove(int x) { return x - 1; }

int compare_ints(const void *a, const void *b) {
    int l = *(const int *)a;
    int r = *(const int *)b;

    return (l > r) - (l < r);
}

void say(const char *format, ...) {
    va_list args;
    va_start(args, format);
    vprintf(format, args);
    va_end(args);
}

int main() {
    int values[] = { 3, 1, 2 };
    qsort(values, 3, sizeof values[0], compare_ints);
    printf("sorted %d %d %d\n", values[0], values[1], values[2]);

    char buffer[32];
    snprintf(buffer, sizeof buffer, "%s has %zu letters", "cove", strlen("cove"));
    puts(buffer);

    printf("%c %d\n", toupper('q'), isdigit('7') != 0);
    printf("%.1f %.1f\n", sqrt(16.0), floor(2.7));

    int64_t big = INT64_C(1) << 40;
    printf("%lld %jd\n", (long long)big, imaxabs(-5));
    printf("%d %d\n", INT_MAX > 0, DBL_MAX > 1.0);

    errno = 0;
    long parsed = strtol("42", NULL, 10);
    printf("%ld %d\n", parsed, errno);

    struct tm when = { .tm_year = 100, .tm_mday = 1 };
    time_t now = time(NULL);
    assert(now > 0);
    printf("year %d\n", when.tm_year + 1900);

    size_t size = sizeof(ptrdiff_t);
    say("%s %d %d\n", "say", remove(8), size > 0);

    return EXIT_SUCCESS;
}
```

`tests/run/std_libc/expected.txt`:

```
sorted 1 2 3
cove has 4 letters
Q 1
4.0 2.0
1099511627776 5
1 1
42 0
year 2000
say 7 1
```

Further cases, checked by hand with the scratch system directory (not added as tests):

| Program | Result |
|---|---|
| `import std::libc;` then `int libc = 0;` in a function | error: `'libc' shadows the module name 'libc' (spec 2.5)` (existing rule) |
| `import std::libc;` and `import c "stdio.h";` in one file | builds; the header is included twice under its include guard |
| `COVE_HOME=/nonexistent cove run` on the test | error: `cannot find module 'std::libc'` (existing rule, spec 2.6) |

---

## Verification

- `make test` passes; `run/std_libc` is among the passed tests.
- `make PROFILE=release test` passes (the release `cove` finds the same `build/lib/cove`).
- `git diff --stat <base> -- src` prints nothing, where `<base>` is `feature/std-lib-install` or `main` after its merge.
- `make PROFILE=release install PREFIX=<scratch dir>`, then `<scratch dir>/bin/cove run tests/run/std_libc/main.cove` prints the expected text (manual; checks that the installed `lib/cove/std/libc.cove` is found).

---

## Potential Challenges

- **`tests/run.sh` run directly with a compiler that has no `../lib/cove` beside it** fails on `run/std_libc` with "cannot find module". Run it through `make test`, which creates the link.
- **A project header with a libc header's name** (a `source/time.h`) shadows the system one, because `import c` emits `#include "time.h"` with the source root on the include path. This is existing `import c` behaviour; leave it.
- **A `#define NDEBUG` in a `.cove` file does not turn off `assert`**, because `assert.h` comes in through `cove_types.h` first. The README documents `--cflag -DNDEBUG`.

---

## Critical Files

- [docs/spec.md:43](docs/spec.md#L43) (2.2), [:54](docs/spec.md#L54) (2.4), [:62](docs/spec.md#L62) (2.5), [:86](docs/spec.md#L86) (2.6) — visibility, binding modules, the shared per-file namespace, finding `std`.
- [docs/build.md:41](docs/build.md#L41) — the binding-module precedent.
- [lib/std/README.md](lib/std/README.md) — from `feature/std-lib-install`.
- [tests/run.sh](tests/run.sh) — how run tests are executed.
- [tests/run/c_core/main.cove](tests/run/c_core/main.cove) — an existing run test that imports C headers directly.

---

## Non-Goals

- **Per-header modules** (`std::c::stdio`, …): they duplicate `import c "h";` and their names clash (see the first decision).
- **Cove-shaped APIs** (`std::io`, `std::str`) and **containers**: later work; containers wait for generics.
- **Parsing type-taking macros and macro string pasting**: a frontend change, out of this zero-`src` budget.
- **Removing the hardcoded `-lm`**: it would break programs that import `math.h` directly.
- **Enforcing C header visibility**: waits for libclang (known gap).
- **A `tests/deps/` case**: `cove deps` prints the system directory's absolute path, which differs per checkout.
- **Changing the spec**: the spec defines the language and module lookup; the library's contents live in `lib/std/README.md`.

---

## Notes

[^name-clash]: Checked with the compiler built on `feature/std-lib-install`. `import a::b;` puts `b` into the file's `module_bindings` ([src/sema/collect.cpp:387](src/sema/collect.cpp#L387)). An unqualified name that is not declared in Cove but matches a module binding is rejected in `lookup_file_scope` ([src/sema/resolve.cpp:292](src/sema/resolve.cpp#L292)), so with `import std::c::time;` the call `time(NULL)` fails with "'time' is a module". A local of that name is rejected by `declare_local` ([src/sema/resolve.cpp:557](src/sema/resolve.cpp#L557)), so `import std::c::stdio;` forbids `const char *stdio`. Header names that are also C identifiers users call or declare: `time`, `assert`, `errno`, `signal`, `setjmp`, `complex`, and common variable names `string`, `math`, `limits`, `locale`. `float` and `bool` are keywords and cannot be module segments at all (`is_valid_module_segment`, [src/modules/module_graph.cpp:29](src/modules/module_graph.cpp#L29)). `c` itself is a valid segment: `import std::c::stdio;` parses and resolves.

[^why-umbrella]: Per-header modules would add nothing over `import c "stdio.h";`, which already works and is one line, and they would need either clash-free spellings such as `std::c::time_h` or a compiler change that stops binding a module with no declarations. Once libclang enforces header visibility, a per-header module would only limit which names a file sees; an umbrella exposes all 14 headers, which is what a C file with the usual includes sees, and C names cannot collide with a module's own functions because those are mangled (`main__remove`). `std::c` as the umbrella's name was rejected because it binds `c`, and `int c = getchar();` would then be an error.

[^macro-gaps]: Found while writing the test. `va_arg(args, int)` fails with "expected an expression, found 'int'", `offsetof(struct Pair, b)` with "expected an expression, found 'struct'", `offsetof(Pair, b)` with "'Pair' is a type, not a value", and `"%" PRId64` with "expected ')' to close the argument list". The parser handles a call's arguments as expressions and does not know macros. Spec 5 ([docs/spec.md:264](docs/spec.md#L264)) already tells users to write `offsetof(Circle, base.x)`, which hits the same gap; that line is left for a frontend change.
