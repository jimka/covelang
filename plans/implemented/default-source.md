# Default Source — Implementation Plan

## Overview

Cove passes `-D_DEFAULT_SOURCE` beside `-std=c2x` in every C compile and every libclang parse. With it, glibc's headers declare POSIX.1-2008's names and glibc's default BSD and System V additions, which strict C23 hides: `clock_gettime`, `CLOCK_MONOTONIC`, `fstatat`, `AT_FDCWD`, `O_CLOEXEC`, `O_NOFOLLOW`, `O_DIRECTORY`, `realpath`, `readlink`, `mkdtemp`, `dirfd`, `DT_*`, `fileno`, `fmemopen`, `madvise`, `MAP_ANONYMOUS`. GNU-only names (`pipe2`, `mkostemp`, `memrchr`, `memmem`, `statx`) stay hidden without `_GNU_SOURCE`, as the user decided.

The flag is one constant in [src/main.cpp](src/main.cpp#L111), added where `make_cc_command` starts every command ([src/main.cpp:575](src/main.cpp#L575)). That one command feeds the build ([src/backend/cc.cpp](src/backend/cc.cpp)) and every libclang parse: the header reader turns its `-D` flags into the first lines of each in-memory C file (`command_line_source`, [src/sema/c_headers.cpp:155](src/sema/c_headers.cpp#L155)), and the probe of `#if` lines passes them as arguments ([src/backend/c_probe.cpp:33](src/backend/c_probe.cpp#L33)). The change then removes what the hidden names forced on std: the module `std::posix::io`, whose Cove declarations of `fileno`, `flockfile` and `funlockfile` `stdio.h` now makes, the test helper `posix_streams.cove`, and the documents that tell users to pass `-D_DEFAULT_SOURCE` themselves.

**Budget (hard):** in `src/`, at most 7 added lines, at most 3 of them code; in `lib/`, at most 9 added lines, at most 5 of them code, against about 55 removed (the 51 lines of `lib/std/posix/io.cove` and the lines it replaces). Code lines are lines that are neither blank nor only a comment, a line holding only a closing brace included. Verification gives the formula.

---

## Architecture Decisions

### The macro is a flag of the C compiler's command

`make_cc_command` starts every command with `-std=c2x -D_DEFAULT_SOURCE -Wno-psabi`, the new flag held in a constant `DEFAULT_SOURCE_FLAG` beside `C_STANDARD_FLAG`. The precedent is `NDEBUG_FLAG` ([src/main.cpp:138](src/main.cpp#L138)): a macro Cove adds to the command, which reaches clang and libclang through the same vector, with no code of its own in either.[^flag-not-file]

The flag goes before every flag of a package, a project, a profile or the command line, so a user's flag that comes later wins in both clang and libclang. Cove's flag is part of the build's flags everywhere they are named: the header cache's key, the `#if` probe's key and `obj/command` all hold the command line already, and the cove executable's digest is in each cache key too, so no cache written without the macro is read with it.[^caches]

### Generated C is compiled with the flag, also by hand

`cove emit` writes no macro into the C. A developer who compiles generated C with their own command adds `-D_DEFAULT_SOURCE` beside the `-std=c2x` that command needs already. `docs/from-c.md` and `docs/build/compiling.md` say so.[^bootstrap]

### A user's feature macros keep glibc's meaning

Cove does nothing special for the user's own feature-test flags: clang and glibc's `<features.h>` decide, and libclang sees what clang sees. These cases were checked with clang 20 and glibc 2.39 on `clock_gettime(CLOCK_MONOTONIC, …)` and `O_CLOEXEC`, under `-pedantic-errors -Werror`:

| The user's `cflags` | What clang does | What the headers declare |
|---|---|---|
| none | — | POSIX.1-2008 and glibc's defaults; no GNU names |
| `-D_DEFAULT_SOURCE` | an identical redefinition, no warning | the same |
| `-D_DEFAULT_SOURCE=0` | `'_DEFAULT_SOURCE' macro redefined`, an error under `-Werror` | the same (glibc tests only `defined`) |
| `-U_DEFAULT_SOURCE` | removes Cove's | strict C23, as before this change |
| `-D_GNU_SOURCE` | — | GNU's names too, `pipe2` and `memrchr` |
| `-D_POSIX_C_SOURCE=199309L` | — | still POSIX.1-2008: `<features.h>` raises it while `_DEFAULT_SOURCE` is defined |
| `-D_XOPEN_SOURCE=700` | — | the X/Open (XSI) names on top |

A program built with `-U_DEFAULT_SOURCE` that imports `std::io` or `std::test` fails at their imports: `module 'std::libc::io' has no declaration named 'fileno'`. std needs the default from now on, and `docs/build/compiling.md` says so.[^std-needs-it]

### `std::posix::io` is removed

`stdio.h` declares `fileno`, `flockfile`, `funlockfile`, `fmemopen` and `fdopen` under `_DEFAULT_SOURCE`, so every Cove declaration of them goes. `lib/std/posix/io.cove` is deleted, and its three callers take the names from `std::libc::io`, the module of `stdio.h`. `tests/std/source/posix_streams.cove` is deleted the same way.[^remove-module]

### GNU-only declarations stay in Cove

`memrchr` in [lib/std/string/search/portable.cove:244](lib/std/string/search/portable.cove#L244) and `memmem` in [bench/compare/source/harness.cove:40](bench/compare/source/harness.cove#L40) keep their `[[export]]` declarations; only their comments change, as they cite `std::posix::io`.

### `std::bench` keeps its clock

`std::bench` keeps `timespec_get(TIME_UTC)`. The plan `std-time-clock` switches it to a monotonic `Instant` later. This plan only corrects the comment and the guide line that say `-std=c2x` hides `clock_gettime`, which stops being true.

### Every module now has a C file

With a `-D` flag on every command, every module has a C file, which the modules without headers share (spec 2.4's last bullet, [docs/rationale/c-headers.md:43](docs/rationale/c-headers.md#L43)). A release build already has one through `-DNDEBUG`. `_DEFAULT_SOURCE` becomes a C name of every module, as `NDEBUG` is in a release build; Cove's note about it says "a '-D' flag defines it", which is true of Cove's command.[^every-module]

One outcome changes with it. With flags libclang cannot parse, as `--target=nonsense`, a program whose modules import no header used to get a warning at each use whose type or declaration needed libclang (`tests/diagnostics/probe_unavailable`). Now its shared C file fails to parse first, and the build stops with `cove: error: libclang cannot parse C with the build's C flags`, as every program with a header, and every release build, does today. The plan replaces that test with this error in `tests/project/test_target.sh`.[^probe-test]

---

## Public API

No C++ API changes. std loses one module:

```cove
// Removed: lib/std/posix/io.cove, module std::posix::io
[[export("fileno")]] int fileno(FILE *stream);
[[export("flockfile")]] void flockfile(FILE *stream);
[[export("funlockfile")]] void funlockfile(FILE *stream);
```

`stdio.h`'s own `fileno`, `flockfile` and `funlockfile`, through `std::libc::io` or `std::libc`, replace them.

---

## Ordered Implementation Steps

1. **`src/main.cpp`: the flag.**
    - After `C_STANDARD_FLAG` ([:111](src/main.cpp#L111)), add, after a blank line:

        ```cpp
        /**
         * Makes glibc's headers declare POSIX.1-2008's names and its default BSD and System V additions, which `-std=c2x`
         * hides, but not GNU's (spec 2.4).
         */
        constexpr const char *DEFAULT_SOURCE_FLAG = "-D_DEFAULT_SOURCE";
        ```

    - In `make_cc_command` ([:575](src/main.cpp#L575)), the `cflags` start `{C_STANDARD_FLAG, DEFAULT_SOURCE_FLAG, PSABI_FLAG, "-I", c_dir}`.
    - Its doc comment ([:557](src/main.cpp#L557)) starts "Build the compiler command for generated C, with CLANG: `-std=c2x`, `-D_DEFAULT_SOURCE` and `-Wno-psabi`, then …".
    - Check: `grep -n 'DEFAULT_SOURCE_FLAG' src/main.cpp` prints two lines. `make PROFILE=release` builds (in this worktree, under heavy.lock).

2. **`lib/std/io.cove`: `stdio.h`'s names.**
    - The import at [:35](lib/std/io.cove#L35) becomes `import std::libc::io { FILE, stdin, stdout, stderr, EOF, size_t, fileno, flockfile, funlockfile };`, wrapped as the formatter of `docs/conventions.md` wraps an import list if it passes 120 columns.
    - Delete [:41](lib/std/io.cove#L41), `import std::posix::io as posix_io;`.
    - In `write_out` ([:173–175](lib/std/io.cove#L173)): `flockfile(file);`, `defer funlockfile(file);`, `int fd = fileno(file);` with its comment kept.
    - The `export` line stays: std::io passes none of the three on.
    - Check: `grep -n posix_io lib/std/io.cove` prints nothing.

3. **`lib/std/test.cove`.** Delete [:34](lib/std/test.cove#L34), `import std::posix::io as posix_io;`. At [:629](lib/std/test.cove#L629), `if (fileno(stderr) != STDERR_FILENO) {`: the module imports `std::libc::io` whole, which passes `stdio.h` on, as `stderr` on that line shows. Check: `grep -n posix_io lib/std/test.cove` prints nothing.

4. **`lib/std/posix/io.cove`: delete.** Check: `grep -rn 'posix::io\|posix_io' lib/ tests/ bench/` prints nothing after step 6.

5. **Comments that cite the removed module or the hidden names.**
    - [lib/std/string/search/portable.cove:241–242](lib/std/string/search/portable.cove#L241): "A GNU and BSD extension, which glibc and musl have and which `_DEFAULT_SOURCE` leaves hidden, so it is declared here."
    - [lib/std/bench.cove:72](lib/std/bench.cove#L72): `// C11's TIME_UTC: the wall clock, as the bench guide's Limits say.`
    - [bench/compare/source/harness.cove:37–38](bench/compare/source/harness.cove#L37): "… glibc's memmem, a GNU extension that `_DEFAULT_SOURCE` leaves hidden, declared with its signature as std declares `memrchr`."
    - Check: `grep -n 'hides' lib/std/string/search/portable.cove lib/std/bench.cove bench/compare/source/harness.cove` prints nothing.

6. **Tests.**
    - `tests/std/source/io_test.cove`: delete `import std::posix::io as posix_io;` ([:14](tests/std/source/io_test.cove#L14)) and `import posix_streams;` ([:19](tests/std/source/io_test.cove#L19)). `posix_io::fileno` becomes `cio::fileno` ([:88](tests/std/source/io_test.cove#L88), [:528](tests/std/source/io_test.cove#L528)), as the file spells `cio::ferror`. `posix_streams::fmemopen` and `posix_streams::fdopen` become `cio::fmemopen` and `cio::fdopen` ([:526](tests/std/source/io_test.cove#L526), [:559](tests/std/source/io_test.cove#L559), [:596](tests/std/source/io_test.cove#L596), [:628](tests/std/source/io_test.cove#L628)).
    - Delete `tests/std/source/posix_streams.cove`.
    - Delete `tests/diagnostics/probe_unavailable/` (Every module now has a C file). In `tests/project/test_target.sh`, after the `deps` check of [:22](tests/project/test_target.sh#L22), add:

        ```sh
        # With flags libclang cannot parse, every module's C file fails to parse, as Cove passes -D_DEFAULT_SOURCE, so
        # the build stops before any name is placed.
        fails "cove: error: libclang cannot parse C with the build's C flags" "$COVE" check --cflag --target=nonsense
        ```

    - `tests/diagnostics/c_header_shared_transitive/flags` becomes `--c-visibility transitive`: its `-D_POSIX_C_SOURCE=200809L` only brought POSIX's `off_t` into view, which the default now does. `expected.txt` stays.
    - Check: `grep -rn 'posix_streams\|posix_io' tests/` prints nothing.

7. **API reference.** Run `make PROFILE=release api-docs`. It removes `docs/api/std/posix/io.md`, its line in `docs/api/README.md`, and rewrites the pages of `std::io`, `std::test`, `std::bench` and `std::string::search::portable` whose lines moved or whose text changed. Check: `ls docs/api/std/posix/` lists no `io.md`; `python3 tools/docs/gen_api.py --check` (as `make test` runs it) passes.

8. **Documents** (Documentation Impact lists the text of each).

9. **Decision files** (Documentation Impact): `.agents/ssot/c-compiler.md`, its line in `.agents/ssot/README.md`, `.agents/ssot/c-standard-library.md` and its README line, `.agents/ssot/tests.md`.

10. **Verification** (below), the full `make test` through the guard last.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/main.cpp` |
| Modify | `lib/std/io.cove` |
| Modify | `lib/std/test.cove` |
| Delete | `lib/std/posix/io.cove` |
| Modify | `lib/std/string/search/portable.cove` |
| Modify | `lib/std/bench.cove` |
| Modify | `bench/compare/source/harness.cove` |
| Modify | `tests/std/source/io_test.cove` |
| Delete | `tests/std/source/posix_streams.cove` |
| Modify | `tests/diagnostics/c_header_shared_transitive/flags` |
| Delete | `tests/diagnostics/probe_unavailable/` (`main.cove`, `flags`, `expected.txt`) |
| Modify | `tests/project/test_target.sh` |
| Delete | `docs/api/std/posix/io.md` (generated) |
| Modify | `docs/api/README.md` and the pages of the changed modules (generated) |
| Modify | `docs/spec/2-modules.md` |
| Modify | `docs/build/compiling.md` |
| Modify | `docs/from-c.md` |
| Modify | `docs/rationale/c-headers.md` |
| Modify | `docs/std/posix.md` |
| Modify | `docs/std/README.md` |
| Modify | `docs/std/io.md` |
| Modify | `docs/std/libc.md` |
| Modify | `docs/std/mem.md` |
| Modify | `docs/std/bench.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `ROADMAP.md` |
| Modify | `.agents/ssot/c-compiler.md` |
| Modify | `.agents/ssot/c-standard-library.md` |
| Modify | `.agents/ssot/tests.md` |
| Modify | `.agents/ssot/README.md` |

---

## Expected Behaviour

1. **POSIX names are visible.** A file with `import c "time.h"; import c "fcntl.h";` whose `main` calls `clock_gettime(CLOCK_MONOTONIC, &t)` and returns `O_CLOEXEC != 0 ? 0 : 1` builds and runs under `tests/run.sh`'s strict flags, with no flag of its own. (Testable: by hand, step 1's check.)
2. **GNU names are not.** `import c "unistd.h";` and a call of `pipe2` is `'pipe2' is not declared`; with `--cflag -D_GNU_SOURCE` it builds. (By hand.)
3. **The user's flags win.** The table of "A user's feature macros keep glibc's meaning" holds for `cove build`: with `--cflag -U_DEFAULT_SOURCE`, case 1 fails at `clock_gettime`, and libclang agrees, so `cove check` reports the same name. With `--cflag -D_DEFAULT_SOURCE=0` and `-Werror`, the compile fails with `'_DEFAULT_SOURCE' macro redefined`. (By hand.)
4. **std without the default.** `cove build --cflag -U_DEFAULT_SOURCE` of a file that imports `std::io` fails with `module 'std::libc::io' has no declaration named 'fileno'`, at `std/io.cove`'s import. (By hand.)
5. **The command.** `build/<profile>/obj/command`'s compile line starts `<clang> -std=c2x -D_DEFAULT_SOURCE -Wno-psabi -I build/…/c`. The existing tail checks of `test_lto.sh`, `test_asserts.sh`, `test_debug_info.sh` and `test_pkg_config.sh` keep passing, since the flag goes before everything they match. (Testable: `tests/project/`.)
6. **std's behaviour is unchanged.** `FileWriter`'s drains, `expect_abort`'s check of descriptor 2 and the `io_test` cases over `fmemopen` and `fdopen` pass as before, now through `stdio.h`'s declarations. (Testable: `tests/std`.)
7. **Flags libclang cannot parse.** `cove check --cflag --target=nonsense` on a program with no `import c` fails with `cove: error: libclang cannot parse C with the build's C flags` and no located diagnostic. (Testable: `test_target.sh`.)
8. **Name clashes.** Every existing test keeps its outcome but `probe_unavailable`, which step 6 replaces: Addendum: Name clashes gives the check run while planning. (Testable: `make test`.)

---

## Verification

1. **Size.** In the worktree, against `main`:

    ```sh
    git diff main --numstat -- src/ | awk '{a+=$1} END {print a}'                      # at most 7
    git diff main -U0 -- src/ | grep '^+[^+]' | grep -vE '^\+\s*(//|/?\*|$)' | wc -l    # at most 3
    git diff main --numstat -- lib/ | awk '{a+=$1; d+=$2} END {print a, d}'  # at most 9 added, about 55 removed
    git diff main -U0 -- lib/ | grep '^+[^+]' | grep -vE '^\+\s*(//|/?\*|$)' | wc -l    # at most 5
    ```

2. **Greps.** `grep -rn 'posix::io\|posix_io\|posix_streams' lib/ tests/ bench/ docs/ --include=*.cove --include=*.md | grep -v '^docs/api/'` prints nothing. `grep -rn 'DEFAULT_SOURCE' docs/std/` prints only the new lines of `libc.md` and `posix.md`.
3. **By hand**, with the release build of this worktree, the cases 1 to 4 of Expected Behaviour, and `cat build/debug/obj/command` in a fresh `cove init` project for case 5.
4. **Layouts.** `python3 tools/docs/gen_api.py --doc-format build/release/cove std::io std::test std::bench` prints nothing, with `PKG_CONFIG_PATH` as `make test` sets it.
5. **Docs.** `make docs` builds with `--strict` (no link to the removed `docs/api/std/posix/io.md` left).
6. **`make test`**, only through the guarded runner of the memory note `guarded-test-runs` (`guarded-test.sh <worktree> <log>`, run in the background, one heavy job at a time). Every check passes, std's runs included (debug, release, UBSan, the wider instruction sets and the QEMU targets), since std now reaches `fileno`, `fmemopen` and `fdopen` through `stdio.h` on each target's glibc. A test whose outcome changes is a name clash: Potential Challenges says what to do.

---

## Documentation Impact

- **`docs/spec/2-modules.md:116`**, the bullet "A macro that a `-D` flag defines …": add at its end: "Cove's own command defines `_DEFAULT_SOURCE` before the build's flags, for the C compiler and for reading the headers. With glibc, the headers then declare POSIX.1-2008's names and glibc's default additions, such as `clock_gettime` and `O_CLOEXEC`, but not GNU's, which need `_GNU_SOURCE`. A `-U_DEFAULT_SOURCE` flag removes it."
- **`docs/build/compiling.md`**: the compile command at [:93](docs/build/compiling.md#L93) becomes `cc -std=c2x -D_DEFAULT_SOURCE -Wno-psabi …`. After the `-Wno-psabi` sentence of [:97](docs/build/compiling.md#L97), add: "`-D_DEFAULT_SOURCE` makes glibc's headers declare POSIX.1-2008's names and glibc's default BSD and System V additions, which `-std=c2x` hides, such as `clock_gettime`, `O_CLOEXEC` and `fileno`. GNU's own names, such as `memrchr` and `pipe2`, still need `-D_GNU_SOURCE` in `cflags`. `-U_DEFAULT_SOURCE` in `cflags` removes it for C that must not see those names; std's modules that use them, such as `std::io`, then fail to compile." The libclang flag list at [:128](docs/build/compiling.md#L128) starts "`-D_DEFAULT_SOURCE`, `-Wno-psabi`, …".
- **`docs/from-c.md`**: at [:46](docs/from-c.md#L46), "compile it with clang 20, `clang -std=c2x -D_DEFAULT_SOURCE`, and `-Wno-psabi` …"; the command at [:50](docs/from-c.md#L50) becomes `clang -std=c2x -D_DEFAULT_SOURCE -I build/cove main.c build/cove/*.c -o prog`. In the C-patterns table, after the `_GNU_SOURCE` row ([:166](docs/from-c.md#L166)), add the row `` | `#define _DEFAULT_SOURCE` or `#define _POSIX_C_SOURCE 200809L` at the top of the file | Nothing: Cove passes `-D_DEFAULT_SOURCE` | [spec 2.4](spec/2-modules.md#24-c-headers-and-the-preprocessor) | ``.
- **`docs/rationale/c-headers.md`**: in **Why.**, after the paragraph at [:31](docs/rationale/c-headers.md#L31), a paragraph: "Cove compiles with `-D_DEFAULT_SOURCE`. Under `-std=c2x`, glibc declares only ISO C's names, so `clock_gettime`, `O_CLOEXEC` and `fileno` were missing and std had to declare them in Cove, with Linux's values for constants. A flag reaches libclang and clang alike and comes before the user's, so `-U_DEFAULT_SOURCE` still removes it." In **Not chosen.**, a bullet: "`#define _DEFAULT_SOURCE` first in the generated C: a `-include` flag, or a C file of the user's that includes `stdio.h` before a Cove header, reads the headers before it, and `-U_DEFAULT_SOURCE` could not remove it. The C needs `-std=c2x` on its command anyway." And a bullet: "`_GNU_SOURCE` by default: GNU's names go beyond POSIX, and std declares the few it uses (`memrchr`)."
- **`docs/std/posix.md`**: delete the paragraph at [:9–11](docs/std/posix.md#L9) and the table row `std::posix::io` ([:15](docs/std/posix.md#L15)). The bullet at [:21–24](docs/std/posix.md#L21) becomes: "A module gives every name its header brings, and its last segment qualifies them: `mman::mmap`, `mman::PROT_NONE`. Cove compiles with `-D_DEFAULT_SOURCE` ([the compile commands](../build/compiling.md#the-compile-commands)), so the headers declare POSIX.1-2008's names and glibc's defaults, such as `mman::madvise`; GNU's own need `--cflag -D_GNU_SOURCE`. `stdio.h`'s POSIX names, such as `fileno`, come with [`std::libc::io`](libc.md)."
- **`docs/std/README.md:24–25`**: "[`std::posix`](posix.md), POSIX headers by name, such as `std::posix::mman` for `sys/mman.h`."
- **`docs/std/io.md:11–13`**: the import list becomes `std::libc::io { FILE, stdin, stdout, stderr, EOF, size_t, fileno, flockfile, funlockfile }`, followed by "(the last three for `FileWriter`'s drains)"; "for `FileWriter`'s drains, `std::posix::io` and `std::posix::unistd`, passing on none of their names" becomes "for `FileWriter`'s drains, `std::posix::unistd`, passing on none of its names". The rest of the paragraph stays.
- **`docs/std/libc.md`**: after the `assert` bullet ([:12–15](docs/std/libc.md#L12)), a bullet: "Cove compiles with `-D_DEFAULT_SOURCE`, so with glibc these headers also declare POSIX's additions, such as `stdio.h`'s `fileno` and `time.h`'s `clock_gettime` ([the compile commands](../build/compiling.md#the-compile-commands)). GNU's own, such as `memrchr`, need `--cflag -D_GNU_SOURCE`."
- **`docs/std/mem.md:133–134`**: delete the bullet about glibc before 2.37: `_DEFAULT_SOURCE` reveals `MAP_ANONYMOUS` there too.
- **`docs/std/bench.md:111–112`**: "**The clock** is C11's `timespec_get` with `TIME_UTC`, which has nanosecond resolution."
- **`ARCHITECTURE.md`**: item 7 ([:11](ARCHITECTURE.md#L11)), "`make_cc_command` passes `-Wno-psabi` after `-std=c2x` (spec 7.11)" becomes "`make_cc_command` passes `-D_DEFAULT_SOURCE` (`DEFAULT_SOURCE_FLAG`, spec 2.4) and `-Wno-psabi` (spec 7.11) after `-std=c2x`, before every other flag". Item 8 ([:13](ARCHITECTURE.md#L13)): "by `fileno` from `std::posix::io`" becomes "by `stdio.h`'s `fileno`".
- **`ROADMAP.md:5`**: "`std::posix` (POSIX headers by name)", without "and `std::posix::io`'s additions to `stdio.h`".
- **`.agents/ssot/c-compiler.md`**, Decisions, a bullet: "Cove passes `-D_DEFAULT_SOURCE` after `-std=c2x`, before every other flag, in one place (`DEFAULT_SOURCE_FLAG` in `make_cc_command`), so clang and libclang read the same headers (user decision, 2026-12-15): glibc then declares POSIX.1-2008's names and its default additions, and std uses the real headers instead of Cove declarations and Linux's constant values. `_GNU_SOURCE` is not defined by default; GNU-only names stay declared in Cove (`memrchr`). Files chosen by operating system, as target files are by architecture, are not planned." Plan choices, a bullet: "The macro is a flag, not a `#define` in the generated C (plan `default-source`): a flag comes before any `-include` and any header, and a later `-U_DEFAULT_SOURCE` removes it; generated C compiled by hand needs `-D_DEFAULT_SOURCE` beside `-std=c2x`. `std::posix::io` was removed, its three names coming from `stdio.h`." Its line in `.agents/ssot/README.md` ([:21](.agents/ssot/README.md#L21)) adds "; `-D_DEFAULT_SOURCE` beside `-std=c2x`, no `_GNU_SOURCE`".
- **`.agents/ssot/c-standard-library.md:9`**: replace the paragraph with: "`std::posix::io` (the user's name, 2026-12-02) declared `fileno`, `flockfile` and `funlockfile` in Cove while `-std=c2x` hid them; it was removed when Cove began passing `-D_DEFAULT_SOURCE` (plan `default-source`, 2026-12-15), and `std::libc::io` gives them from `stdio.h`." Its line in `.agents/ssot/README.md` ([:33](.agents/ssot/README.md#L33)) drops "`std::posix::io` declares POSIX's `stdio.h` additions in Cove".
- **`.agents/ssot/tests.md`**: line [:13](.agents/ssot/tests.md#L13): "through `fileno` from `std::posix::io`" becomes "through `stdio.h`'s `fileno`". Delete the known gap at [:47](.agents/ssot/tests.md#L47): a program's own `[[export("fileno")]]` is now a declaration compatible with `stdio.h`'s, which every build accepts alike.[^fileno-gap]
- **`make api-docs`**: step 7.

No `mkdocs.yml` change: `docs/api/` pages are `not_in_nav`, and `std/posix.md` stays.

---

## Potential Challenges

- **A test changes outcome because a header now declares more names.** It is a name clash, not a regression to hide: if a Cove name and a newly visible C macro collide in generated C, rename the test's name and say why in its comment; if Cove reports a new error or warning on a test's code, check the report is true under the new headers and update `expected.txt` only then. Never add `-U_DEFAULT_SOURCE` to a test to keep it as it was.
- **QEMU runs of `tests/std`.** The cross glibc of `/usr/aarch64-linux-gnu` and `/usr/riscv64-linux-gnu` has the same `<features.h>`, so `fmemopen`, `fdopen` and `fileno` appear there too; a failure there means a header differs, and the report names the name.
- **The wrapped import of `std::io`.** If the list passes 120 columns, wrap it after a comma with four spaces of indentation, as `docs/conventions.md` (Layout) wraps a long line; `tools/style_check.py` checks it in `make test`.
- **`conditionals_unavailable` keeps passing.** Its `#if` error comes from the probe of `#if` lines, which runs before the header parse; the planning run confirmed it (Addendum: Name clashes).
- **A note that says "a '-D' flag defines it" for `_DEFAULT_SOURCE`.** It holds, since Cove's command passes the flag, and `docs/build/compiling.md` lists it; leave the text.

---

## Critical Files

- [src/main.cpp:107–138](src/main.cpp#L107): the flag constants, `NDEBUG_FLAG` the precedent.
- [src/main.cpp:556–631](src/main.cpp#L556): `make_cc_command`, the one place every command starts.
- [src/sema/c_headers.cpp:141–197](src/sema/c_headers.cpp#L141) and [:436–459](src/sema/c_headers.cpp#L436): how `-D` flags reach libclang's in-memory files and the header cache's key.
- [src/backend/c_probe.cpp:29–41](src/backend/c_probe.cpp#L29): the `#if` probe's key over the same flags.
- [lib/std/io.cove:35–45](lib/std/io.cove#L35) and [:170–176](lib/std/io.cove#L170), [lib/std/test.cove:625–632](lib/std/test.cove#L625).
- `/usr/include/features.h:190–300`: how glibc combines `_DEFAULT_SOURCE` with the user's macros.

---

## Non-Goals

- **`_GNU_SOURCE` by default**: the user decided against it; `memrchr` and `memmem` stay declared in Cove.
- **Files chosen by operating system**, as target files are by architecture: "someday", the user's word.
- **Rewriting `std-path-and-fs` and `std-time-clock`**: they are revised after this plan lands, to use the real headers.
- **Switching `std::bench` to a monotonic clock**: `std-time-clock` does it.
- **Removing the branches for a program with no C file** (superseded: user decision 2026-12-15, see Implementation Notes) (`HeaderReader::context`'s empty key, `load_cache`'s `"none"` digest) and the per-use "cannot tell" answers for a question libclang cannot parse: they keep their meaning for a question whose parse fails, and removing them would tie the header reader to the flag in `main.cpp`.
- **A note that names `-U_DEFAULT_SOURCE` when std's import fails without it**: the error says truly that the header lacks the name, and the build guide says why.

---

## Addendum: Name clashes

While planning, the main tree's `build/debug_checked/cove` (built from `main` at `13376ee1`) ran the existing tests with `--cflag -D_DEFAULT_SOURCE` added, which reaches clang and libclang exactly as Cove's own flag will, one test at a time:

| Tests | Run as `tests/run.sh` runs them | Result |
|---|---|---|
| `tests/run/*` (93) | `cove run` with `STRICT_C` | all print their `expected.txt` |
| `tests/errors/*` (213) | `cove emit` | all fail with their `expect` text |
| `tests/diagnostics/*` (135) | `cove emit` with their `flags` | 134 print their `expected.txt`; `probe_unavailable` prints only `cove: error: libclang cannot parse C with the build's C flags` |
| `tests/std` (417 tests) | `cove test -j 4` in debug, in a copy | 417 passed, 0 failed, 0 skipped |

So the newly declared names (`index`, `random`, `select`, `y0`, glibc's BSD macros and the rest) clash with no Cove name of the tests or of std. `probe_unavailable` is not a clash: Architecture Decisions ("Every module now has a C file") explains it, and step 6 replaces it. The run did not cover the release, UBSan, instruction-set and QEMU runs of `tests/std`, `tests/simdutf`, the document blocks, `api/examples` or `tests/project/`; Verification's `make test` does.

---

## Notes

[^flag-not-file]: The other shape, `#define _DEFAULT_SOURCE` first in `cove_types.h`, which every generated file reaches first, was rejected. It needs code of its own in each in-memory file libclang parses: the header reader's `context_source`, the `#if` probe's `kept_probe`, and the question file, none of which reads `cove_types.h`. `cove-assert.c` includes `<stdio.h>` before `cove_types.h` on purpose. Checked with clang 20: a `-include` flag whose header includes `<stdio.h>` reads `<features.h>` before the file's first line, so `clock_gettime` stays hidden; `-U_DEFAULT_SOURCE` cannot remove a `#define` in the file; and a user's `-D_DEFAULT_SOURCE` beside `#define _DEFAULT_SOURCE` warns `macro redefined` unless both spell the value `1`. A user's C file that includes `<stdio.h>` before a Cove module's header would hide the names from that header too. The flag has none of these holes, and `command_line_source` already turns it into the in-memory files' first lines.

[^caches]: `HeaderReader::context` puts the `-D` lines into each C file's key ([src/sema/c_headers.cpp:2700](src/sema/c_headers.cpp#L2700)); `command_key` hashes every flag ([src/backend/c_probe.cpp:33](src/backend/c_probe.cpp#L33)); `command_stamp` writes the compile command into `obj/command`, which recompiles every object when it changes ([src/backend/cc.cpp:335](src/backend/cc.cpp#L335)); and `reader_identity` hashes `/proc/self/exe` into both libclang caches ([src/sema/c_headers.cpp:4315](src/sema/c_headers.cpp#L4315)).

[^bootstrap]: The compiler's port to Cove will ship generated C that builds with only clang and libclang. That C cannot carry its own meaning anyway: it needs `-std=c2x`, which no line of a C file can set, and `-Wno-psabi` where it passes wide vectors. `-D_DEFAULT_SOURCE` joins those flags in the documented command. The user's own wording of the decision was "Cove passes `-D_DEFAULT_SOURCE` with `-std=c2x`".

[^std-needs-it]: Before this change std compiled under strict C23, because it declared every hidden name it used. After it, `std::io` and `std::test` take `fileno`, `flockfile` and `funlockfile` from `stdio.h`, and the plans `std-path-and-fs` and `std-time-clock` will take more. The error was checked with the current compiler on `import std::libc::io { FILE, stderr, fileno };` built without the flag.

[^remove-module]: The user named `std::posix::io` on 2026-12-02, as the place for POSIX's additions to `stdio.h` that `-std=c2x` hides. Once `stdio.h` declares them, the module would either repeat `stdio.h`'s declarations or import `stdio.h` a second time under another name, beside `std::libc::io`, which already gives every name `stdio.h` declares. Its callers spell the names through `std::libc::io`, as they spell `stderr`. The report asks the user to confirm the removal.

[^every-module]: Spec 2.4's last bullet: a macro of a `-D` flag is a C name of every module. The modules with no header share one C file, one more parse per program on a cold header cache. The rationale's measurement of that cost ([docs/rationale/c-headers.md:43](docs/rationale/c-headers.md#L43)) was made with `-D` flags, and every release build pays it already through `-DNDEBUG`.

[^probe-test]: Checked with the current compiler: `cove emit` of `probe_unavailable/main.cove` with `--cflag --target=nonsense --cflag -D_DEFAULT_SOURCE`, or with `-DNDEBUG` in place of the new flag, prints only that error and exits 1. The diagnostics harness keeps only located lines, so the test cannot stay there; `test_target.sh` already holds the other checks of an unknown target.

[^fileno-gap]: The gap said a program's own `[[export("fileno")]]` met `std::posix::io`'s, two Cove declarations of one C name, in every test build. With the module gone, a user's declaration meets only `stdio.h`'s. Plan `c-side-clashes` accepts a compatible one, and reports an incompatible one, as `long fileno(FILE *)`, the same in a test build and an ordinary one.

---

## Implementation Notes

- **Questions decided as recommended** (by the coordinator, before implementation): `std::posix::io` is deleted; the macro is a compiler flag, not a `#define` in the generated C; std needs `_DEFAULT_SOURCE`, so a build with `-U_DEFAULT_SOURCE` that imports `std::io` or `std::test` fails at their import; the probe coverage `probe_unavailable` gave is lost, with the code that gave it kept (Non-Goals).
- **Drift:** none structural. The line numbers in `lib/` moved under plan `doc-cost-section`, which also gave `lib/std/posix/io.cove` `Cost:` sections, so `lib/` loses 75 lines rather than about 55.
- **Size against the budget:** `src/` adds 10 lines, 3 of them code (the flag alone; with the removal of the user decision below, see its Size), against a budget of 7 and 3. The plan's 7 counted the constant with its comment and blank line (6) and the changed command line, but not the two rewrapped lines of `make_cc_command`'s doc comment, which step 1 asks for, and the command line, now 128 columns, wraps to two lines, as the 120-column limit asks. All three extra lines are a comment or a wrapped line; the code stays at 3. `lib/` adds 9 lines, 6 of them code, against a budget of 9 and 5, and removes 75: the sixth code line is audit fix 1's `static pid_t main_process;`, which replaces the line `static typeof(getpid()) main_process;` rather than adding logic (pending user review: whether that one-line overrun of the `lib/` code budget is acceptable — chose to keep it, as the replaced line was a workaround the plan's Overview says this change removes).
- **Decision files beyond the plan's list:** `.agents/ssot/tests.md`'s plan-choices paragraph also named `std::posix::io` for `std::test`'s `fileno`, and `.agents/ssot/std-io.md` recorded that `std::io` imports `std::posix::io as posix_io`; both now say the names come from `stdio.h` through `std::libc::io`, the second as a dated note beside the historical record.
- **API reference:** `make PROFILE=release api-docs` removed `docs/api/std/posix/io.md` and its index line and rewrote `std::io`, `std::test` and `std::string::search::portable`; `std::bench`'s page did not change, as its edited comment is inside a function body.
- **By hand** (release build of this worktree): case 1 runs under the strict flags and exits 0; case 2 reports `'pipe2' is not declared (spec 2.4)` and runs with `--cflag -D_GNU_SOURCE`; case 3 with `-U_DEFAULT_SOURCE` reports `clock_gettime` and `O_CLOEXEC` as not declared in both `cove check` and `cove build`, and with `-D_DEFAULT_SOURCE=0 -Werror` fails with `'_DEFAULT_SOURCE' macro redefined`; case 4 fails at `std/io.cove`'s import with `module 'std::libc::io' has no declaration named 'fileno'` (and `flockfile`, `funlockfile`); case 5's `obj/command` starts `/usr/lib/llvm-20/bin/clang -std=c2x -D_DEFAULT_SOURCE -Wno-psabi -I build/debug/c`. Before the flag, the main tree's compiler failed case 4's way on `std::io`, the test-first check of the `lib/` change.
- **Two project tests the planning run did not cover** (its Addendum ran no `tests/project/` script) changed outcome for the reason of "Every module now has a C file", not a name clash. `test_c_header_cache.sh` began by checking that a program whose modules import no header writes no header cache; that program's modules now share a C file holding the `-D_DEFAULT_SOURCE` line, so it writes one, and the check now says so. `test_index.sh` checked that `cove check --index --cflag --target=nonsense` on a project with no header lists the modules without target files as importable; the shared C file now fails to parse, so the check writes no index and says `no index: libclang cannot parse C with the build's C flags`, as a project with a header did before, and the test now checks that. The code paths for a program with no C file, which these tests reached before, are removed (user decision below); neither test adds `-U_DEFAULT_SOURCE`, as Potential Challenges asks.
- **Audit round 1, fix 1:** `std::test`'s `main_process` was `typeof(getpid())`, as `unistd.h` hid `pid_t` under `-std=c2x`; it is now `pid_t`, which `-D_DEFAULT_SOURCE` reveals. Invariant restored: std uses the real headers' names wherever Cove's flags reveal them, with no workaround for a hidden name. Its readers are `run`'s assignment of `getpid()` and the two comparisons with `getpid()`; `pid_t` is the type `getpid` returns, so none of them converts.
- **Audit round 1, fix 2:** the rationale's new paragraph said std declared `clock_gettime`, `O_CLOEXEC` and constants with Linux's values; it declared only `fileno`, `flockfile` and `funlockfile`, and `std::bench` used `timespec_get`. The sentence (the plan's text, copied) now says that.
- **Audit final round:** its BLOCKING item 1 (the size bullet above, stale after fix 1) is corrected here. Its item 2: Expected Behaviour 2 and 3 were checked only by hand, though `tests/diagnostics` can run them, so nothing pinned the flag's place before the user's flags or the absence of `_GNU_SOURCE`. Two diagnostics tests now do: `gnu_source_hidden` (`clock_gettime`, `CLOCK_MONOTONIC` and `O_CLOEXEC` declared, `pipe2` not) and `default_source_removed` (`--cflag -U_DEFAULT_SOURCE` removes Cove's flag for libclang, so `clock_gettime` and `O_CLOEXEC` are not declared). Both pass with this branch's compiler, and `gnu_source_hidden` fails with the base's, which reports `clock_gettime` and `O_CLOEXEC` too. `default_source_removed` passes with the base's compiler as well, which has no `-D_DEFAULT_SOURCE` to remove, so it pins the flag's place before the user's flags only together with `gnu_source_hidden`. `gnu_source_hidden` relies on glibc declaring `pipe2` only under `__USE_GNU`, as glibc 2.39's `unistd.h` does. These two fixes came after the audit's third and last round, so no round reviewed them.
- **Coordinator's audit of the implemented branch, `gnu_source_hidden` (BLOCKING):** the test used `O_CLOEXEC` only as an argument of `pipe2`, which is undeclared, and Cove reports a call of an undeclared name but not its arguments, so the test passed even with `O_CLOEXEC` hidden. It now reads `int flags = O_CLOEXEC;` and calls `pipe2(fds, flags)`; its `expected.txt`, written from `cove emit` as `tests/run.sh` runs it, still holds only `pipe2`'s line. A misspelt `O_CLOEXECX` now adds `'O_CLOEXECX' is not declared`, and `--cflag -U_DEFAULT_SOURCE` adds `clock_gettime` and `O_CLOEXEC`, so the test fails for each.
- **User decision 2026-12-15: no path for a module without a C file.** Every C compile and parse gets `-D_DEFAULT_SOURCE`, so every module has a C file, and the reader no longer has the branches for one without (the modules with no header share one C file, or two under strict visibility, the source root's and the others'; this settles the plan's question 2 and replaces the Non-Goals' bullet that kept them): `HeaderReader::context` no longer returns an empty key for a module with no header line and no command-line line, `read_exports` no longer skips such a module, `load_cache` no longer gives the digest `none` without calling libclang, and `Module::c_context`, set for every module once `CReader::read` succeeds, is no longer tested for null by `ask`, `find_in_c_file`, `macro_at`, `close_written_names`, the command-line merge of `c_visible`, `unreadable_own_line` and unused imports' `relied_on`. Those branches were in fact unreachable even under `-U_DEFAULT_SOURCE`: `command_line_source` turns that flag into `#undef _DEFAULT_SOURCE`, so the module's C file still has a command-line line and is parsed like any other. Every reader of `c_context` runs after `CReader::read`, whose failure stops the stages, and `cove test`'s scan of unloaded files runs only `decide_conditionals`, which reads no context. `default_source_removed` keeps testing `-U_DEFAULT_SOURCE`, and by hand, a program with no `import c` runs with and without `--cflag -U_DEFAULT_SOURCE`, writes a header cache and an index under it, and with `--cflag --target=nonsense` stops with `libclang cannot parse C with the build's C flags`. Kept: the per-use "cannot tell" answer when a question's own parse fails (`ask`'s `UNPARSED_FLAGS`, `probe_c_names`' `CannotTell`), which handles libclang returning no unit, not a module without a C file. ARCHITECTURE.md's C headers stage, `.agents/ssot/c-headers.md` (which credited `-DNDEBUG` with giving every module a C file) and the rationale's cost paragraph say so. Size: this change adds 18 lines to `src/` and removes 47, of code lines 11 and 31, so against the base, `src/` now adds 28 lines and removes 50, 22 fewer, and of code lines adds 14 and removes 32, 18 fewer.
- **Audit of the fold** (one round): its BLOCKING item, ARCHITECTURE.md saying the modules without a header share one C file, which strict visibility makes two, is fixed there and in the ssot's cost line; its advisories are applied: the user decision moved to the ssot's Decisions, the Non-Goals bullet marked superseded, the size bullet's scope named. It found no reachable null `Module::c_context`.
- **`make test`** (guarded, before the audit's fixes): 616 passed, 2 failed (`project/test_c_header_cache`, `project/test_index`, fixed as noted above), 0 skipped, simdutf, api-docs and api/examples included. After every fix, at the final tip: 620 passed, 0 failed, 0 skipped, simdutf, api-docs and api/examples included. After the user decision and the coordinator's audit fix: 628 passed, 0 failed, 0 skipped, simdutf, api-docs and api/examples included.
