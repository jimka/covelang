# Debug Information — Implementation Plan

## Overview

Every build includes debug information by default, so gdb, perf and addr2line can name the `.cove` file and line of any address, in a release build too. Debug information is the DWARF data in the executable that maps machine code back to source lines; the generated C's `#line` directives already make those lines Cove's. It sits in sections the program does not load, so it costs disk space, not run time.[^user-measured]

Cove adds `-g -gdwarf-4 -gno-column-info` to the compile command and to the link command, before the package and user flags, and `-Wl,--compress-debug-sections=zlib` to the link command. A new boolean key in each profile, `debug_info`, defaults to `true`. A new option, `--no-debug-info`, turns it off for one build whatever the key says. A single file has no profiles and gets debug information unless `--no-debug-info` is given. The debug profile's default `cflags` lose their `-g`, so that `debug_info = false` really turns debug information off. libclang, which reads the C headers, never gets a `-g…` flag, so turning debug information on or off does not read the headers again.

The change touches the project settings ([src/project/project.h:27](../src/project/project.h#L27), [src/project/project.cpp:175](../src/project/project.cpp#L175)), the command line and `make_cc_command` in [src/main.cpp:310](../src/main.cpp#L310), the flag loop of `HeaderReader`'s constructor in [src/sema/c_headers.cpp:79](../src/sema/c_headers.cpp#L79), four project tests and the documents that describe the build commands.

**Budget: at most 25 net lines of code in `src/`**, not counting blank lines and comments, and about 40 lines in total with them. The prototype needed 17 net (21 added, 4 removed), 37 lines with comments and blank lines.[^prototype]

Line numbers are those of `main` at `8cd0038`. `feature/vector-types` edits some of the same passages; see `## Potential Challenges`.

---

## Architecture Decisions

### Flags, compression and switches are the user's (2026-11-22 and 2026-11-26)

Debug information is on by default. The flags are `-g -gdwarf-4 -gno-column-info`, before the user's flags. The link compresses the debug sections with zlib. `debug_info = false` in a profile or `--no-debug-info` on the command line turns it off, and the command line wins. DWARF 4 avoids a binutils 2.42 bug that makes perf and addr2line name the wrong files, and columns are left out because they would be columns of the generated C, not of the Cove source.[^dwarf4]

### The key copies `lto` and `asserts`

`lto` and `asserts` are the precedent at every point: a field of `Profile` ([src/project/project.h:25-28](../src/project/project.h#L25-L28)), an entry per profile in `apply_key`'s `bools` map ([src/project/project.cpp:175-178](../src/project/project.cpp#L175-L178)), and one `if` in `make_cc_command` ([src/main.cpp:327-335](../src/main.cpp#L327-L335)). The option copies `--release`: a field of `Options` and one `else if` in `parse_options` ([src/main.cpp:206](../src/main.cpp#L206)). The reader already accepts and checks bare `true` and `false`.

### The flags go into both commands, and nothing goes in when off

When debug information is on, the compile command and the link command both get `-g -gdwarf-4 -gno-column-info`. The link command also gets `-Wl,--compress-debug-sections=zlib`. When it is off, Cove adds nothing to either command, and in particular no `-g0`.

The link needs the flags because gcc's link-time optimization writes the debug information at link: without them it writes DWARF 5, and with `-gdwarf-4` at link it writes debug information even for objects compiled with `-g0`. So adding `-g0` at compile while keeping the link flags would not turn debug information off.[^lto-link]

### The debug block comes first among Cove's own flags

The new `if` goes directly after the loop over `program.module_dirs` ([src/main.cpp:322-324](../src/main.cpp#L322-L324)), before the `lto` block. The compile command appends with `insert(end)`, and the link command inserts at its front, as the `lto` block does. The two commands therefore read:

```text
compile: <cc> -std=c2x -I <c dir> -I source [-I <dir>…] [-g -gdwarf-4 -gno-column-info] [-flto=auto] [-DNDEBUG] <package cflags> <[build] cflags> <profile cflags> <--cflag…>
link:    <cc> <objects> -o <exe> [-flto=auto] [-g -gdwarf-4 -gno-column-info -Wl,--compress-debug-sections=zlib] <[build] ldflags> <profile ldflags> <libraries> -lm
```

The order among Cove's own flags does not matter to the compilers. This one leaves `test_asserts.sh` unchanged.[^order]

### The user's flags win

The user's flags come later, and gcc and clang obey the last `-g…` flag of each kind, so a flag of the user's wins. Each row below is a case `## Expected Behaviour` and the new test reuse.

| # | Build | Setting | Compile flags after the `-I` options | Cove's link flags | Debug information |
|---|---|---|---|---|---|
| 1 | debug | none | `-g -gdwarf-4 -gno-column-info -O0` | `-g -gdwarf-4 -gno-column-info -Wl,--compress-debug-sections=zlib` | DWARF 4, compressed |
| 2 | release | none | `-g -gdwarf-4 -gno-column-info -flto=auto -DNDEBUG -O2` | `-flto=auto -g -gdwarf-4 -gno-column-info -Wl,--compress-debug-sections=zlib` | DWARF 4, compressed |
| 3 | debug | `--no-debug-info` | `-O0` | none | none |
| 4 | release | `debug_info = false` | `-flto=auto -DNDEBUG -O2` | `-flto=auto` | none, with gcc too |
| 5 | debug | `--cflag -gdwarf-5` | `-g -gdwarf-4 -gno-column-info -O0 -gdwarf-5` | as row 1 | DWARF 5 |
| 6 | debug | `debug_info = false` and `cflags = ["-g", "-O0"]` | `-g -O0` | none | the user's: the compiler's default DWARF 5, uncompressed |
| 7 | release | `--cflag -g0` | `-g -gdwarf-4 -gno-column-info -flto=auto -DNDEBUG -O2 -g0` | as row 2 | gcc: written by the link anyway; clang: none |
| 8 | single file | none | `-g -gdwarf-4 -gno-column-info` | `-g -gdwarf-4 -gno-column-info -Wl,--compress-debug-sections=zlib` | DWARF 4, compressed |
| 9 | single file | `--no-debug-info` | none | none | none |

Row 7 is a documented limit: `-g0` in `cflags` does not reach the link, so the way to turn debug information off is the key or the option.[^user-flags]

### libclang never gets a `-g…` flag

`HeaderReader`'s constructor skips every flag that starts with `-g` when it copies the C compiler's flags into libclang's arguments. These flags change only the debug information in the object code, never what a header declares. Since the cache key is built from the same arguments, turning debug information on or off keeps the header cache.[^libclang]

### The debug profile's default `cflags` become `["-O0"]`

`Project::debug` drops its `-g`. With it, `debug_info = false` in the debug profile would still compile with the profile's own `-g`, so the key would do nothing there. Row 1 gives the debug profile debug information by default anyway.[^debug-default]

### A single file and `cove test` follow the same rule

A single file passes `cove::Profile{}` ([src/main.cpp:399](../src/main.cpp#L399)), whose new field defaults to `true`. So `cove build` and `cove run` on a file get debug information unless `--no-debug-info` is given. `cove test` uses the selected profile through the same `make_cc_command` ([src/main.cpp:508](../src/main.cpp#L508)), so it follows the key and the option with no code of its own.[^single-file]

### Any C compiler gets the same flags

Cove does not look at which compiler `--cc`, `[build] cc` or `$CC` names. A compiler or linker that rejects one of the flags needs `debug_info = false` or `--no-debug-info`, which `docs/build.md` says.[^other-cc]

### The language specification stays unchanged

This is tooling, like `lto` and `asserts`. `docs/spec.md` says nothing about profiles or compiler flags, and `docs/rationale.md`, the tour and the README have no section on build flags. The edits are `docs/build.md`, one sentence of `docs/from-c.md` and `CLAUDE.md`.

---

## Public API

```cpp
// src/project/project.h, in struct Profile, after `asserts`
    /** Include debug information; `--no-debug-info` on the command line turns it off whatever this says. */
    bool debug_info = true;

// in struct Project
    Profile debug{.cflags = {"-O0"}, .ldflags = {}, .lto = false, .asserts = true, .debug_info = true};
    Profile release{.cflags = {"-O2"}, .ldflags = {}, .lto = true, .asserts = false, .debug_info = true};
```

Both initializers name every field, `.debug_info` included: the build compiles with `-Wextra`, whose `-Wmissing-field-initializers` rejects a designated initializer that leaves a field out, and clang-tidy turns it into an error.[^tidy]

`cove.project` gains the key `debug_info`, `true` or `false`, in `[profile.debug]` and `[profile.release]`. The command line gains `--no-debug-info`, which takes no value and is accepted by every command.

---

## Implementation

[src/main.cpp](../src/main.cpp): add `#include <array>` before `#include <charconv>` (line 5). After `LTO_FLAG` (line 80), add:

```cpp
/**
 * Debug information, in both commands, since gcc's link-time optimization writes it at link: DWARF 4, whose file table
 * binutils 2.42 reads correctly (sourceware PR 30783), and no columns, which would be the generated C's.
 */
constexpr std::array<const char *, 3> DEBUG_FLAGS = {"-g", "-gdwarf-4", "-gno-column-info"};

/** Compresses the debug sections at link, to about a third of their size; gdb, perf and addr2line read them. */
constexpr const char *COMPRESS_DEBUG_FLAG = "-Wl,--compress-debug-sections=zlib";
```

In `Options`, after `bool release = false;` (line 116):

```cpp
    bool debug_info = true;
```

In `parse_options`, after the `--release` branch (lines 206–207):

```cpp
        } else if (arg == "--no-debug-info") {
            opts.debug_info = false;
```

In `USAGE`, after the `--release` line (line 48):

```text
  --no-debug-info   leave out debug information, whatever the profile's debug_info says
```

In `make_cc_command`, between the `module_dirs` loop (line 324) and the `lto` comment (line 326), with a blank line on each side:

```cpp
    // Before the package and user flags too, so that a later -g… of the user's wins; libclang never sees them.
    if (opts.debug_info && profile.debug_info) {
        cmd.cflags.insert(cmd.cflags.end(), DEBUG_FLAGS.begin(), DEBUG_FLAGS.end());
        cmd.ldflags.insert(cmd.ldflags.begin(), COMPRESS_DEBUG_FLAG);
        cmd.ldflags.insert(cmd.ldflags.begin(), DEBUG_FLAGS.begin(), DEBUG_FLAGS.end());
    }
```

`make_cc_command`'s doc comment: replace the `@param opts` line (line 301) and the two `@param profile` lines (302–303) with:

```cpp
 * @param opts - the command line; its --cc wins over the project's cc, which wins over $CC, and --no-debug-info over
 * the profile's `debug_info`.
 * @param profile - the selected profile's settings, debug or release; with `debug_info`, `-g -gdwarf-4
 * -gno-column-info` goes before the package and user flags of both commands, and the link also compresses the debug
 * sections; with `lto`, `-flto=auto` goes there too; without `asserts`, `-DNDEBUG` as well, in the compile command only.
```

[src/sema/c_headers.cpp](../src/sema/c_headers.cpp), the loop in `HeaderReader`'s constructor (lines 79–81) becomes:

```cpp
        // A debug information flag changes only the object code, so it is left out, of the cache key too.
        for (const std::string &flag : cflags) {
            if (!flag.starts_with("-g")) {
                _args.push_back(flag.c_str());
            }
        }
```

The constructor's doc comment (line 74) becomes:

```cpp
    /**
     * Pass libclang the C compiler's flags but its `-g…` ones, with `-w` appended, and read the in-memory file in
     * `c_dir`.
     */
``` In [src/sema/c_headers.h:62](../src/sema/c_headers.h#L62), `@param cflags` becomes:

```cpp
 * @param cflags - the C compiler's flags, so libclang sees the same include directories and macros; flags starting with
 * `-g`, which change only the debug information, are left out, also of the cache key.
```

`tests/project/test_debug_info.sh`, the whole file. `tests/run.sh` runs it in a fresh copy of `tests/project/fixture/`, whose `source/main.cove` defines `main` on line 4 and whose `net::greet` prints `hello from greet` and imports `stdio.h`, so the build writes a header cache.

```sh
# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

debug='-g -gdwarf-4 -gno-column-info'
cache=build/debug/c/cove-c-headers.cache

# g_lines PROFILE: how many of the profile's two stored commands hold a -g flag.
g_lines() {
    grep -c -- ' -g' "build/$1/obj/command" || true
}

# sections FILE: how many debug sections the executable FILE has; compressed FILE: how many are compressed.
sections() {
    readelf -S -W "$1" | grep -c ' \.debug_' || true
}
compressed() {
    readelf -S -W "$1" | grep -cE ' \.debug_[a-z_]+ .* C ' || true
}

# dwarf FILE: the DWARF version of FILE's first compilation unit.
dwarf() {
    readelf --debug-dump=info "$1" | sed -n 's/^ *Version: *//p' | head -n 1
}

# Both profiles include debug information by default: DWARF 4 without columns, in both commands, before the user's
# flags, with the sections compressed at link.
prints "hello from greet" "$COVE" run
grep -q -- " -I source $debug -O0\$" build/debug/obj/command
grep -q -- " $debug -Wl,--compress-debug-sections=zlib -lm\$" build/debug/obj/command
[ "$(compressed build/debug/app)" -gt 0 ]
[ "$(dwarf build/debug/app)" = 4 ]
[[ $(addr2line -e build/debug/app "$(nm build/debug/app | sed -n 's/ T main$//p')") == *source/main.cove:4 ]]
"$COVE" build --release
grep -q -- " -I source $debug -flto=auto -DNDEBUG -O2\$" build/release/obj/command
grep -q -- " -flto=auto $debug -Wl,--compress-debug-sections=zlib -lm\$" build/release/obj/command
[ "$(dwarf build/release/app)" = 4 ]

# --no-debug-info leaves the flags out of both commands, compiles each object again and keeps the header cache.
before=$(find "$cache" -printf '%T@\n')
test "$(rebuilt "$COVE" build --no-debug-info)" = "$(find build/debug/obj -name '*.o' -printf '%f\n' | sort)"
[ "$(g_lines debug)" -eq 0 ]
[ "$(sections build/debug/app)" -eq 0 ]
test "$(find "$cache" -printf '%T@\n')" = "$before"

# A flag of the user's comes after and wins.
"$COVE" build --cflag -gdwarf-5
[ "$(dwarf build/debug/app)" = 5 ]

# debug_info = false does the same in a profile, also under link-time optimization, whose link would otherwise write
# debug information for objects compiled without it.
printf '[profile.release]\ndebug_info = false\n' >>cove.project
"$COVE" build --release
[ "$(g_lines release)" -eq 0 ]
[ "$(sections build/release/app)" -eq 0 ]

# A single file has no profile: debug information unless --no-debug-info.
"$COVE" build source/main.cove -o one
[ "$(compressed one)" -gt 0 ]
"$COVE" build source/main.cove -o one --no-debug-info
[ "$(sections one)" -eq 0 ]
```

Every negative check is a count compared with 0, never `! grep`, because `bash -e` does not stop at a failing command that `!` inverts.

---

## Ordered Implementation Steps

1. **Create `tests/project/test_debug_info.sh`** with the script in `## Implementation`. Check: `make test` fails `project/test_debug_info` at the first `grep -q` (line 31), because today's debug command has `-g -O0` and no DWARF 4 flags.
2. **[src/project/project.h](../src/project/project.h)**: add the field with its doc comment after `asserts` (line 28), and replace the two initializers (lines 48–49) as `## Public API` shows. Check: `grep -c 'debug_info' src/project/project.h` prints 4.
3. **[src/project/project.cpp](../src/project/project.cpp)**: in the `bools` map (lines 175–178), add `{"profile.debug.debug_info", &project.debug.debug_info}` after the debug `asserts` entry and `{"profile.release.debug_info", &project.release.debug_info}` after the release `asserts` entry. Change nothing else in the reader. Check: `grep -c '\.debug_info"' src/project/project.cpp` prints 2.
4. **[src/main.cpp](../src/main.cpp)**: add the include, the two constants, the `Options` field, the `parse_options` branch, the `USAGE` line, the `if` in `make_cc_command` and its doc comment, all as `## Implementation` shows. Check: `grep -c 'DEBUG_FLAGS' src/main.cpp` prints 4, and `grep -c 'debug_info' src/main.cpp` prints at least 4.
5. **[src/sema/c_headers.cpp](../src/sema/c_headers.cpp) and [src/sema/c_headers.h](../src/sema/c_headers.h)**: replace the flag loop and the two doc comments. Check: `grep -n 'starts_with("-g")' src/sema/c_headers.cpp` finds one line.
6. **[tests/project/test_lto.sh](../tests/project/test_lto.sh)**: the release commands gain the flags, so change three patterns and nothing else.
   - Line 17: `' -I source -flto=auto -DNDEBUG -O2$'` becomes `' -I source -g -gdwarf-4 -gno-column-info -flto=auto -DNDEBUG -O2$'`.
   - Line 18: `' -flto=auto -lm$'` becomes `' -flto=auto -g -gdwarf-4 -gno-column-info -Wl,--compress-debug-sections=zlib -lm$'`.
   - Line 33: `' -flto=auto -L\. -Lsource -lm$'` becomes `' -flto=auto -g -gdwarf-4 -gno-column-info -Wl,--compress-debug-sections=zlib -L\. -Lsource -lm$'`.
7. **[tests/project/test_pkg_config.sh](../tests/project/test_pkg_config.sh)**: line 92 relies on the debug profile's old `-g`. `" -I$here/inc -DOTHER -g "` becomes `" -I$here/inc -DOTHER -O0\$"`.
8. **[tests/project/test_project_file.sh](../tests/project/test_project_file.sh)**: after the line `bad build 'asserts = false' …` (line 34), add the two lines below. In the "Every key" file, add `debug_info = false` after the debug profile's `asserts = false` (line 75) and `debug_info = true` after the release profile's `asserts = true` (line 81).
   ```sh
   bad profile.release 'debug_info = "no"' "'debug_info' must be true or false"
   bad build 'debug_info = false' "unknown key 'debug_info' in [build]"
   ```
9. **Build and test**: `make && make test`. Check: all tests pass, `project/test_debug_info` among them (348 in the prototype).
10. **Documents and `CLAUDE.md`**: make every edit in `## Documentation Impact`. Check: `grep -n '"-g", "-O0"' docs/build.md` finds nothing, and `make test` still passes.
11. **Run `## Verification`.**

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Create | `tests/project/test_debug_info.sh` |
| Modify | `src/project/project.h` |
| Modify | `src/project/project.cpp` |
| Modify | `src/main.cpp` |
| Modify | `src/sema/c_headers.cpp` |
| Modify | `src/sema/c_headers.h` |
| Modify | `tests/project/test_lto.sh` |
| Modify | `tests/project/test_pkg_config.sh` |
| Modify | `tests/project/test_project_file.sh` |
| Modify | `docs/build.md` |
| Modify | `docs/from-c.md` |
| Modify | `CLAUDE.md` |

---

## Expected Behaviour

The numbers are the rows of the table in `## Architecture Decisions`. `make test` covers everything here except where a case says otherwise.

| Case | Expected | Covered by |
|---|---|---|
| rows 1, 2 and 8 | the flags in the stated places; DWARF 4; compressed debug sections | `test_debug_info.sh` |
| row 1, the address of `main` | addr2line names `source/main.cove:4` | `test_debug_info.sh` |
| rows 3, 4 and 9 | no `-g` in either command; no `.debug_` section, also under gcc LTO in row 4 | `test_debug_info.sh` |
| row 5 | DWARF 5 | `test_debug_info.sh` |
| rows 6 and 7 | as the table says | by hand, `## Verification` |
| `--no-debug-info` after a build with debug information | every object compiles again, the program relinks, the header cache file is not rewritten | `test_debug_info.sh` |
| `--no-debug-info` with `deps`, `emit`, `clean` or `init` | accepted; the output is the same as without it | no new test |
| `debug_info = "no"` in a profile | `'debug_info' must be true or false` | `test_project_file.sh` |
| `debug_info = false` in `[build]` | `unknown key 'debug_info' in [build]` | `test_project_file.sh` |
| `cove init` | `cove.project` is unchanged, so it gets the defaults | no new test |
| tests/run programs and document blocks with the strict C flags | still compile without a diagnostic, now with debug information | `tests/run.sh`, unchanged |
| `cove test` on `tests/std` in debug, `--release` and `--release --cflag -UNDEBUG` | passes as before | `tests/run.sh`, unchanged |
| the same flags with clang | rows 1–5, 8 and 9 hold | by hand, `## Verification` |

---

## Verification

- `make` (clang-tidy is an error gate) and `make test`.
- Budget: `git diff <branch start> -- src` adds at most 25 net lines of code, not counting blank lines and comments.
- With clang, run the project tests that read the commands: for each of `test_debug_info.sh`, `test_lto.sh`, `test_pkg_config.sh`, `test_asserts.sh` and `test_project_file.sh`, copy `tests/project/fixture` to a new temporary directory and run there `CC=clang COVE=<repo>/build/debug_checked/cove bash -e <repo>/tests/project/<script>`. Each exits 0.
- Rows 6 and 7 by hand, in a copy of `tests/project/fixture` with gcc:
  - `printf '[profile.debug]\ndebug_info = false\ncflags = ["-g", "-O0"]\n' >>cove.project && cove build`, then `readelf --debug-dump=info build/debug/app | grep -m1 Version:` prints 5.
  - `cove build --release --cflag -g0`, then `readelf -S -W build/release/app | grep -c ' \.debug_'` prints more than 0 with gcc and 0 with `CC=clang`, as `docs/build.md` says.
- Tools, on a release build of the fixture with gcc (`cove build --release`): `gdb -batch -ex 'info line main' build/release/app` names `source/main.cove`, and `/usr/lib/linux-tools/6.8.0-149-generic/perf record -o /tmp/p.data build/release/app` followed by `perf report -i /tmp/p.data --stdio --sort srcline` runs without an error about the sections (the fixture is too short for useful samples; the footnote gives the check on a hot loop made for this plan).[^tools] Use that perf, not `/usr/bin/perf`, which is broken on this machine. If `lldb` is installed, `lldb -b -o 'image lookup -n main' build/release/app` names `main.cove`; if not, record in the implementation notes that LLDB was not checked.
- `make docs` builds with `--strict`. The new links use `build.md#coveproject`.

---

## Documentation Impact

[docs/build.md](../docs/build.md) is the reference for the key and the option. `docs/from-c.md` gets one sentence where it already speaks of debuggers, and `CLAUDE.md` describes the driver and the header reader. The spec, rationale, tour, README, NOTES.md and ROADMAP.md say nothing about compiler flags or debug information and stay unchanged.[^docs-scope]

### `docs/build.md`

1. **Finding modules** (line 44): "`cove` reads the headers named by `import c` through libclang, with the same flags it gives the C compiler, so" becomes "`cove` reads the headers named by `import c` through libclang, with the same flags it gives the C compiler but its `-g…` ones, so".
2. **Example `cove.project`**: after the `asserts = false` line of `[profile.release]` (line 64), add:

   ```toml
   debug_info = true             # debug information, the default; false leaves it out
   ```

3. **Key table**: the debug profile's default `cflags` (line 80) become `` `["-O0"]`, `[]` ``. After the `asserts` row (line 83), add:

   ```text
   | `[profile.debug]`, `[profile.release]` | `debug_info` (compile and link with debug information) | `true` or `false` | `true`, `true` |
   ```

4. **A new paragraph** after the one that starts "`asserts` is separate from `cflags` too" (line 90):

   ```text
   `debug_info` includes debug information, in both profiles and for a single file, so gdb, perf and addr2line name the `.cove` file and line of an address, in a release build too. Cove adds `-g -gdwarf-4 -gno-column-info` to the compile and link commands and `-Wl,--compress-debug-sections=zlib` to the link. DWARF 4 is used because binutils 2.42, Ubuntu 24.04's, misreads the file table of DWARF 5, so perf and addr2line would name the wrong files; columns are left out because they would be the generated C's. The program does not load its debug information, so it costs disk space, not speed: on the 5,600 lines of C that std's tests generate, gcc 13 at `-O2` writes an executable of 168 kB without it and 418 kB with it, compressed (1,082 kB uncompressed), and compiling takes about a quarter longer at `-O2` and 5% longer at `-O0`. `debug_info = false` in a profile, or `--no-debug-info` for one build, leaves all of these flags out; the option wins over the key. A flag of your own comes after Cove's and wins, so `--cflag -gdwarf-5` gives DWARF 5. To turn debug information off, use the key or the option, not `-g0` in `cflags`: with `lto` and gcc, the link writes the debug information, and `cflags` do not reach the link. A C compiler other than gcc and clang gets the same flags; one that rejects them needs `debug_info = false`. Changing `debug_info` compiles every object again but does not read the C headers again, since libclang gets no `-g…` flag.
   ```

5. **Options table**: after the `--release` row (line 128), add:

   ```text
   | `--no-debug-info` | leave out debug information, whatever the profile's `debug_info` says |
   ```

6. **The compile commands** (line 221): "`<cflags>` are `-flto=auto` when the profile's `lto` is on, then" becomes "`<cflags>` are `-g -gdwarf-4 -gno-column-info` when debug information is on, then `-flto=auto` when the profile's `lto` is on, then", and "`<ldflags>` are `-flto=auto` when the profile's `lto` is on, then `[build] ldflags`" becomes "`<ldflags>` are `-flto=auto` when the profile's `lto` is on, then `-g -gdwarf-4 -gno-column-info -Wl,--compress-debug-sections=zlib` when debug information is on, then `[build] ldflags`".
7. **A single file** (line 225): replace the whole sentence with:

   ```text
   A single file is compiled and linked in one compiler call, `cc -std=c2x -I <c dir> -I <root> [-I <dir>…] <cflags> <c files> -o <exe> <ldflags> -lm`, with the debug flags (unless `--no-debug-info` is given), the packages' compile flags and then the `--cflag`s as `<cflags>`, and as `<ldflags>` the debug and compression flags, then `-l<name>` for each `link` library and each package's link flags, ordered as in a project.
   ```

8. **Incremental builds** (line 233): "as when `lto`, `asserts` or a flag changes" becomes "as when `lto`, `asserts`, `debug_info` or a flag changes".
9. **The C header cache** (line 248): "the flags given to libclang, which are the C compiler's: every `-I`" becomes "the flags given to libclang, which are the C compiler's except any that starts with `-g`, so `debug_info` does not count: every `-I`".

### `docs/from-c.md`

In "Reading and debugging the generated C" (line 254), after the first sentence, add: "Every build includes the debug information they need, also a release build ([building programs](build.md#coveproject))."

### `CLAUDE.md`

1. **Architecture 6, C headers** (line 26): "reads the headers named by `import c` through libclang, with the C compiler's flags." becomes "reads the headers named by `import c` through libclang, with the C compiler's flags but those starting with `-g` (`HeaderReader`'s constructor), which change only debug information and so stay out of the cache key too."
2. **Architecture 7, Driver** (line 27): after "after `-flto=auto` and before the package and user flags" add ", and `debug_info`, which with no `--no-debug-info` (`Options::debug_info`) gives both commands `-g -gdwarf-4 -gno-column-info` (`DEBUG_FLAGS`) before `-flto=auto` and the link `-Wl,--compress-debug-sections=zlib`, and adds nothing when off; the debug profile's default `cflags` are `-O0`".
3. **Known gaps**: at the end of the paragraph (line 31), add: "Debug information: `-g0` among the user's C flags reaches the compile command only, so a gcc link with `lto` still writes debug information (`debug_info = false` or `--no-debug-info` removes it from both commands); a C compiler other than gcc and clang gets the same flags, and one that rejects them needs `debug_info = false`."
4. **Decisions already made**: add this bullet directly after "Asserts" (line 70):

   ```text
   - Debug information (user decisions, 2026-11-22 and 2026-11-26): on by default, since the program never loads it (loaded bytes measured identical with and without `-g`); `-g -gdwarf-4 -gno-column-info` before the user's flags in both commands, DWARF 4 because binutils 2.42 misreads DWARF 5's file table (sourceware PR 30783) and no columns because they are the generated C's; the debug sections compressed with zlib at link (`-Wl,--compress-debug-sections=zlib`); off by `--no-debug-info` or a profile's `debug_info = false`, the command line winning (`docs/build.md`). Plan choices, not the user's: nothing added when off (no `-g0`), the debug profile's `-g` dropped from its default `cflags`, a single file and `cove test` following the same rule, libclang never given a `-g…` flag.
   ```

---

## Potential Challenges

- **`test_lto.sh` and `test_pkg_config.sh` fail right after step 4.** Their patterns expect the old commands; steps 6 and 7 update them.
- **Every existing build compiles everything once.** The commands change, and so do libclang's flags, since the debug profile's `-g` used to reach them. The first build after the change compiles every object and reads every header again, once.
- **The gcc warnings `-Wstringop-overflow` in `std::string` at `-O2`** appear in release builds of std's tests with and without debug information. They are not caused by this change; leave them alone.
- **ld does not compress a section that would not shrink.** A tiny program may show debug sections without the `C` flag, as clang's small `.debug_line` did in the research. The test only asks that at least one section is compressed, which held with gcc and clang on the fixture.
- **Overlap with `feature/vector-types`.** It edits the same passages: `make_cc_command`'s doc comment and the `cmd = {…}` line just above the new `if` in [src/main.cpp](../src/main.cpp), the compile-command, single-file and cache paragraphs of `docs/build.md` (each gains `-Wno-psabi`), and the Driver item of `CLAUDE.md`. Whichever branch lands second keeps both changes by hand. Its `-Wno-psabi` sits right after `-std=c2x`, so the test patterns here, which start at `-I source`, are unaffected. Its changes to `src/sema/c_headers.cpp` are in other functions.

---

## Critical Files

- [src/main.cpp:298-358](../src/main.cpp#L298-L358): `make_cc_command`, with the `lto` and `asserts` blocks this copies.
- [src/main.cpp:181-222](../src/main.cpp#L181-L222): `parse_options`, with the `--release` branch the option copies.
- [src/project/project.cpp:159-228](../src/project/project.cpp#L159-L228): `apply_key` and its `bools` map.
- [src/sema/c_headers.cpp:74-86](../src/sema/c_headers.cpp#L74-L86) and [src/sema/c_headers.cpp:758-790](../src/sema/c_headers.cpp#L758-L790): the constructor that copies the flags, and `cache_key`, which reads the copied flags.
- [src/backend/cc.cpp:209-214](../src/backend/cc.cpp#L209-L214): `command_stamp`, why a changed setting rebuilds.
- [tests/project/test_lto.sh](../tests/project/test_lto.sh) and [tests/project/test_c_header_cache.sh](../tests/project/test_c_header_cache.sh): the sibling tests whose shapes `test_debug_info.sh` follows.
- [tests/project/lib.sh](../tests/project/lib.sh): `prints` and `rebuilt`.
- [plans/implemented/release-asserts.md](implemented/release-asserts.md) and [plans/implemented/release-lto.md](implemented/release-lto.md): the sibling plans.

---

## Non-Goals

- **Better line mapping.** Which line an address maps to after inlining, LTO and copies of generics is a separate plan.
- **VS Code, LLDB setup and profiling workflows.** Separate plans; this one only makes the information present.
- **A `--debug-info` option to turn it on.** The default is on, and a profile's `debug_info = false` is undone by deleting the line or with `--cflag -g`.
- **Separate debug files (`-gsplit-dwarf`, `objcopy --only-keep-debug`) or stripping on install.** Not asked for; a user's own flags can do it.
- **zstd compression.** The user chose zlib for compatibility, although zstd is smaller.
- **Detecting the C compiler** to choose or drop flags. Every compiler gets the same flags.
- **A Cove error for `-g0` under LTO.** Documented in `docs/build.md` and the known gaps instead.

---

## Implementation Notes

- **Start point.** The branch starts at `feature/line-mapping-fixes` (`7e207db`), not `main` at `8cd0038`; none of the passages this plan edits changed in between, so every edit applied as written, only at shifted line numbers.
- **Step checks.** Steps 2 and 4 expect `grep -c 'debug_info' src/project/project.h` and `grep -c 'DEBUG_FLAGS' src/main.cpp` to print 4; both print 3, since `grep -c` counts lines and the edits are exactly the plan's text: in `project.h` the field and the two initializers, in `main.cpp` the definition and the two lines of the `if` that insert it (the doc comments name neither identifier).
- **Tests.** `make test` passes 354 tests, 355 once `make docs` has installed MkDocs and the site build counts too, the prototype's 348 plus those the start point added, `project/test_debug_info` among them; the new test failed on the unchanged compiler at its first `grep -q` (line 31), as step 1 predicted.
- **Verification.** With `CC=clang`, `test_debug_info.sh`, `test_lto.sh`, `test_pkg_config.sh`, `test_asserts.sh` and `test_project_file.sh` each exit 0. Row 6 gives DWARF 5 and no compression flag in the link; row 7 leaves 6 debug sections with gcc and none with clang. On a gcc release build of the fixture, `gdb -batch -ex 'info line main'` prints `Line 4 of "source/main.cove"`, and perf records and reports with `--sort srcline` without an error about the sections; on a 400-million-step loop built as a single file at `-O2`, perf attributes 86% of the samples to `hot.cove:6` and 14% to `hot.cove:5`, read from a compressed `.debug_line`. The perf of the plan's path, `/usr/lib/linux-tools/6.8.0-149-generic/perf`, no longer exists on this machine; `/usr/lib/linux-tools-6.8.0-151/perf` was used. LLDB is not installed, so it was not checked. `make docs` builds with `--strict`.
- **Audit round 1: the flag order in `CLAUDE.md`.** The plan's wording for the Driver item said that `debug_info` puts its flags "before `-flto=auto`" in both commands; that holds for the compile command only, since the `lto` block inserts at the front of the link flags after the debug block has, so the link reads `-flto=auto -g -gdwarf-4 -gno-column-info -Wl,--compress-debug-sections=zlib`. The item now says so. Invariant: the debug flags follow the `-I` options and precede `-flto=auto` in the compile command, and follow `-flto=auto` at the front of the link flags; `make_cc_command` alone builds that order, `test_lto.sh` and `test_debug_info.sh` assert it, and `docs/build.md`'s compile-command paragraph already stated it. Only the description changed.
- **Size.** Against the start point (`git diff 7e207db -- src`): 21 code lines added and 4 removed, 17 of net growth, within the budget of 25.

---

## Notes

[^user-measured]: The user measured on 2026-11-22 that the bytes a program loads are identical with and without `-g`: the debug sections are not part of any loaded segment.

[^prototype]: Built from `8cd0038` in a scratch copy with every edit to `src/` and the tests in this plan, except the two doc-comment rewrites, which add comment lines only. `src/` gained 33 lines and lost 4, of which 21 and 4 are code. `make` passed clang-tidy in 36 s, and `tests/run.sh` passed 348 tests, against 347 before, in 1 m 44 s against 1 m 42 s without the change. `test_debug_info.sh` passes with gcc 13 and clang 18 and fails on the unchanged compiler at its first `grep`. With the libclang filter removed, it fails at the header-cache check, so that check catches a regression. `test_lto.sh`, `test_pkg_config.sh`, `test_asserts.sh` and `test_project_file.sh` pass with gcc and clang.

[^dwarf4]: Binutils 2.42 (Ubuntu 24.04's) misreads the DWARF 5 file table that gcc writes (sourceware PR 30783, fixed in 2.43), so perf and addr2line report wrong files. The column numbers that compilers write come from the generated C, where a Cove line's code may sit at any column, so they would mislead. Checked: with these flags gcc and clang write DWARF version 4 and no `DW_AT_decl_column`.

[^lto-link]: Checked with gcc 13 and clang 18 on a Cove program's generated C, at `-O2 -flto=auto`. gcc: objects compiled with the three flags and linked without them get DWARF 5 debug information, written at link with gcc's default version; objects compiled with `-g0` and linked with `-gdwarf-4` get DWARF 4 debug information anyway; with nothing at either step there is none. clang: objects compiled with the flags keep DWARF 4 whatever the link says, and `-g0` objects get none even with `-g` at link. So the flags must be in both commands when on, and in neither when off. The research's prototype appended `-g0` when off, which fails the second gcc case.

[^order]: Placing the block after the `asserts` block would make the compile command `-flto=auto -DNDEBUG -g …`, which changes the patterns of `test_asserts.sh` as well as `test_lto.sh`. Placing it first changes only three lines of `test_lto.sh`. Making both commands use the same relative order would need the link insertion to skip the LTO flag, more code for no effect.

[^user-flags]: Checked with gcc 13 and clang 18, compile only, Cove's three flags followed by the user's: `-g` and `-g3` keep DWARF 4, `-gdwarf-5` gives DWARF 5, `-g0` gives none. A plain `-g` alone gives DWARF 5, the compilers' default, which is row 6. Row 7 follows from the LTO cases in the footnote on the link command.

[^libclang]: The cache key is built from libclang's arguments ([src/sema/c_headers.cpp:775-779](../src/sema/c_headers.cpp#L775-L779)), so a `-g` flag there would make every toggle of `debug_info` read every header again, about 1.9 s on the research's program. Filtering by the prefix `-g` rather than by Cove's three flags also keeps a user's own `--cflag -g3` from changing the key. No `-g…` option of gcc or clang changes preprocessing or parsing; all of them choose what debug information to write. The filter sits in `HeaderReader`, which already adapts the flags for libclang: it appends `-w`, and `cache_key` drops the generated C's directory. Passing a second flag list from `make_cc_command` to `generate_c` was rejected as more code in three callers for the same effect.

[^debug-default]: Keeping `-g` in the debug profile's `cflags` would make `debug_info = false` ineffective in the debug profile unless the user also replaced `cflags`. A user who has written `cflags = ["-g", "-O0"]` in `[profile.debug]` keeps getting debug information from that `-g`, as row 6 shows; that is their own flag winning.

[^single-file]: A single file could have been left without debug information, as it is left without LTO. It gets it because the user's decision is "builds include debug information by default", the program loads none of it, and sanitizer reports and crashes under `cove run` then name Cove lines. The cost in the test suite, which builds every `tests/run` program and document block as a single file, was 2 s of 1 m 42 s.

[^other-cc]: No compiler other than gcc 13 and clang 18 was available to check. A compiler with its own linker, such as tcc, may reject `-Wl,--compress-debug-sections=zlib` or the DWARF options. GNU ld, gold, lld and mold all accept `--compress-debug-sections=zlib`, so `-fuse-ld=…` with gcc or clang keeps working. Detecting the compiler was rejected as code for a case no user has reported.

[^tidy]: The research's combined prototype failed the clang-tidy gate with `missing-field-initializers` because an initializer left the new field out. The prototype for this plan names `.debug_info` in both initializers and passes `make`.

[^tools]: Checked on the generated C of std's tests and on a small Cove loop, with the zlib-compressed link. gdb reads the compressed sections (`info line`, `break string.cove:161`). addr2line and llvm-symbolizer 18 name `lib/std/string.cove:161` for `String::reserve`, with gcc and clang, at `-O0` and `-O2`, and with LTO for `main`. `perf report --sort srcline` (perf 6.8, the path above) on a hot loop built with gcc showed `hot.cove:15` and `hot.cove:4` from a compressed `.debug_line`. clang 18 links with the flag through GNU ld 2.42. LLDB is not installed on this machine and was not checked. Sizes, gcc 13, in kB, no debug information, then the three flags, then the flags and zlib: `-O2` 168, 1,082, 418; `-O2` LTO 147, 938, 368; `-O0` 207, not measured, 250. clang 18: `-O2` 148, 714, 297; LTO 142, 708, 282; `-O0` 194, not measured, 236. Link time grew from 0.02 to 0.05 s at `-O2` and from 0.57 to 0.80 s with LTO, where compression itself cost nothing measurable (0.80 s without it too). Compiling and linking every file in one process took 0.62 against 0.65 s at `-O0` and 1.55 against 2.00 s at `-O2` with gcc, 0.72 against 0.76 s and 1.29 against 1.56 s with clang.

[^docs-scope]: Found by searching every tracked file outside `plans/` and `research/` for `-g`, "debug info", "debug information", DWARF, gdb and perf. `docs/rationale.md` mentions gdb only for the test runner, `docs/build.md`'s gdb example for tests becomes more useful without an edit, and the lto and asserts plans set the precedent of changing no rationale section for a build setting.
