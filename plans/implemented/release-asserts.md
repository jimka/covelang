---
depends-on: [release-lto, generic-results, const-self, std-error, std-io-errors, std-mem, std-vec, std-pool, string-update, generic-inline, mkdocs-site]
---

# Release Asserts — Implementation Plan

## Overview

A project's release build compiles without asserts by default. C's `assert(x)` stops the program when `x` is false, and compiles to nothing when the macro `NDEBUG` is defined. Cove's release profile never defines `NDEBUG`, so a release build keeps std's checks that are documented as debug-only: the bounds checks of `Vec`, `SmallVec` and `Pool`, and the misuse checks and `_last` field of `Arena`.[^bug]

A new boolean key in each profile, `asserts`, fixes this, as `lto` does for link-time optimization. When it is false, Cove adds `-DNDEBUG` to the compile flags, which both the C compiler and libclang (Cove's reader of C headers) get. Release defaults to `false`, debug to `true`. A single file has no profiles and keeps its asserts.

The change touches the project settings ([src/project/project.h:13](../src/project/project.h#L13), [src/project/project.cpp:171](../src/project/project.cpp#L171)), the function that assembles the C compiler's command ([src/main.cpp:245](../src/main.cpp#L245)), three tests and the documents that describe `NDEBUG`.

**Budget: at most 15 net lines of code in `src/`**, not counting blank lines and comments. The prototype needed 7, which is 13 lines in total with comments and blank lines.[^prototype]

**Where this runs.** It is a small branch on top of the eleven-branch series in the frontmatter, and before the `cove-test` and `test-mocks` plans. Paths and line numbers are those of `feature/string-update` at `46c1edd`, so some of the linked files are not on `main` until the series is merged. `generic-inline` and `mkdocs-site` land in between and move lines in the documents and `CLAUDE.md`, so find each passage by its quoted words.

---

## Architecture Decisions

### `asserts` is a profile key of its own (user decision, 2026-11-22)

`[profile.release]` defaults to `asserts = false`, which defines `NDEBUG`, and `[profile.debug]` to `asserts = true`. A profile's own `cflags` replace its default `cflags` and do not change `asserts`. The user accepted that this also removes a program's own asserts in release, including ones with side effects.[^own-key]

### The key copies `lto`

`lto` is the precedent at every point: a field of `Profile` ([src/project/project.h:21](../src/project/project.h#L21)), an entry per profile in `apply_key`'s `bools` map ([src/project/project.cpp:171](../src/project/project.cpp#L171)), and one `if` in `make_cc_command` ([src/main.cpp:262](../src/main.cpp#L262)). The reader already accepts and checks bare `true` and `false`, so it needs no new logic.

### `-DNDEBUG` goes after `-flto=auto`, before every package and user flag

The flag goes into the compile command only, since the link has nothing to preprocess. The order of the two commands becomes:

```text
compile: <cc> -std=c2x -I <c dir> -I source [-I <dir>…] [-flto=auto] [-DNDEBUG] <package cflags> <[build] cflags> <profile cflags> <--cflag…>
link:    <cc> <objects> -o <exe> [-flto=auto] <[build] ldflags> <profile ldflags> <libraries> -lm
```

The compile command then adds each file's `-c`, `-o` and dependency options, as today. With `lto = false`, `-DNDEBUG` stands directly after the last `-I <dir>`.

gcc and clang obey the last `-DNDEBUG` or `-UNDEBUG` they read, so a later flag of the user's wins:

| # | Profile | Setting in `cove.project` or on the command line | Flags after the `-I` options, in order | Asserts |
|---|---|---|---|---|
| 1 | debug | none | `-g -O0` | on |
| 2 | release | none | `-flto=auto -DNDEBUG -O2` | off |
| 3 | release | `cflags = ["-O1"]` in the profile | `-flto=auto -DNDEBUG -O1` | off |
| 4 | release | `asserts = true` | `-flto=auto -O2` | on |
| 5 | release | `--cflag -UNDEBUG` | `-flto=auto -DNDEBUG -O2 -UNDEBUG` | on |
| 6 | release | `[build] cflags = ["-UNDEBUG"]` | `-flto=auto -DNDEBUG -UNDEBUG -O2` | on |
| 7 | release | `asserts = true` and `cflags = ["-O2", "-DNDEBUG"]` | `-flto=auto -O2 -DNDEBUG` | off |
| 8 | debug | `asserts = false` | `-DNDEBUG -g -O0` | off |
| 9 | debug | `--cflag -DNDEBUG` | `-g -O0 -DNDEBUG` | off |
| 10 | single file | none | none | on |

As row 7 shows, `asserts = true` means that Cove adds nothing. It never adds `-UNDEBUG`.[^no-undef]

### libclang gets the same flag

This needs no code. `make_cc_command`'s flags already go to libclang through `generate_c` ([src/main.cpp:403](../src/main.cpp#L403)), so a declaration that a header makes only under `#ifdef NDEBUG` is seen by Cove exactly when the C compiler sees it.

The same flags are part of the header cache's key ([src/sema/c_headers.cpp:759](../src/sema/c_headers.cpp#L759)) and of `obj/command`, the stored commands that decide whether objects are out of date ([src/backend/cc.cpp:240](../src/backend/cc.cpp#L240)). Changing the key therefore reads the headers again, compiles every object of that profile and relinks.

### A single file stays as it is

A single file passes `cove::Profile{}` ([src/main.cpp:330](../src/main.cpp#L330)), so the new field defaults to `true` in `Profile` itself. `--cflag -DNDEBUG` remains the way to build a single file without asserts.

---

## Public API

```cpp
// src/project/project.h
struct Profile {
    std::vector<std::string> cflags;
    std::vector<std::string> ldflags;
    bool lto = false;     // existing, with its doc comment

    /** Keep C's `assert`s; when false, `-DNDEBUG` removes them, added before the package and user compile flags. */
    bool asserts = true;
};

// in struct Project
    Profile debug{.cflags = {"-g", "-O0"}, .ldflags = {}, .lto = false, .asserts = true};
    Profile release{.cflags = {"-O2"}, .ldflags = {}, .lto = true, .asserts = false};
```

`cove.project` gains the key `asserts`, `true` or `false`, in `[profile.debug]` and `[profile.release]`. There is no new command-line option.

---

## Implementation

`apply_key` in [src/project/project.cpp:171](../src/project/project.cpp#L171):

```cpp
    std::map<std::string, bool *> bools = {{"profile.debug.lto", &project.debug.lto},
                                           {"profile.debug.asserts", &project.debug.asserts},
                                           {"profile.release.lto", &project.release.lto},
                                           {"profile.release.asserts", &project.release.asserts}};
```

[src/main.cpp](../src/main.cpp), after `LTO_FLAG` (line 69):

```cpp
/** Removes C's `assert`s, std's debug checks among them, for a profile without `asserts`. */
constexpr const char *NDEBUG_FLAG = "-DNDEBUG";
```

`make_cc_command`, between the `if (profile.lto)` block (line 262) and the loop over `program.link_items()` (line 267), with a blank line on each side:

```cpp
    // Before the package and user flags as well, so that a later -UNDEBUG or -DNDEBUG of the user's wins.
    if (!profile.asserts) {
        cmd.cflags.emplace_back(NDEBUG_FLAG);
    }
```

`tests/project/test_asserts.sh`, the whole file. `tests/run.sh` runs it in a fresh copy of `tests/project/fixture/`, whose `net::greet` prints `hello from greet`.

```sh
source "$(dirname "$0")/lib.sh"

# at(0) of an empty Vec with room is past its length: only std's assert stops it.
cat >source/main.cove <<'COVE'
import net::greet;
import std::vec { Vec };
import c "stdio.h" pkg "fake";

int main() {
    Vec<int> v = {};

    if (v.reserve(8).failed()) {
        return 1;
    }

    (void)v.at(0);
    greet::hello();
    v.free();

    return 0;
}
COVE
cat >>cove.project <<'TOML'
[pkg.fake]
cflags = ["-DFAKE"]
[build]
cflags = ["-Wall"]
TOML

# Release has no asserts; debug keeps them.
prints "hello from greet" "$COVE" run --release
fails "Assertion" "$COVE" run

# -DNDEBUG follows -flto=auto, precedes every package and user cflag, and is not given to the link.
grep -q -- ' -flto=auto -DNDEBUG -DFAKE -Wall -O2$' build/release/obj/command
[ "$(grep -c -- -DNDEBUG build/release/obj/command)" -eq 1 ]

# So a later flag of the user's wins in both profiles.
fails "Assertion" "$COVE" run --release --cflag -UNDEBUG
prints "hello from greet" "$COVE" run --cflag -DNDEBUG

# Release cflags of one's own do not bring the asserts back.
printf '[profile.release]\ncflags = ["-O1"]\n' >>cove.project
prints "hello from greet" "$COVE" run --release
grep -q -- ' -flto=auto -DNDEBUG -DFAKE -Wall -O1$' build/release/obj/command

# asserts = true brings them back, and the changed command replaces the program just built without them.
echo 'asserts = true' >>cove.project
fails "Assertion" "$COVE" run --release

# The debug profile may drop them, which compiles each of its objects again.
"$COVE" build
printf '[profile.debug]\nasserts = false\n' >>cove.project
test "$(rebuilt "$COVE" build)" = "$(find build/debug/obj -name '*.o' -printf '%f\n' | sort)"
prints "hello from greet" "$COVE" run

# libclang gets the flag too: it finds a listed name that the header declares only under NDEBUG.
printf '#ifdef NDEBUG\nextern int __release_only;\n#endif\n' >source/build.h
printf 'import c "build.h" { __release_only };\n\nint main() {\n    return 0;\n}\n' >source/main.cove
printf '[project]\nname = "app"\n' >cove.project
"$COVE" build --release
fails "__release_only" "$COVE" build
```

---

## Ordered Implementation Steps

1. **Create `tests/project/test_asserts.sh`** with the script in `## Implementation`. Check: `make test` fails `project/test_asserts` at its first `prints`, because today's release build still has the assert.
2. **[src/project/project.h](../src/project/project.h)**: add the field with its doc comment after `lto` (line 21), and replace the two initializers (lines 41–42) as `## Public API` shows. Check: `grep -c 'asserts =' src/project/project.h` prints 3.
3. **[src/project/project.cpp](../src/project/project.cpp)**: replace the `bools` map (lines 171–172) with the one in `## Implementation`. Change nothing else in the reader. Check: `grep -c '\.asserts"' src/project/project.cpp` prints 2.
4. **[src/main.cpp](../src/main.cpp)**: add the constant and the `if`. In `make_cc_command`'s doc comment, replace the second line of `@param profile` (line 238) with the line below. Check: `grep -c NDEBUG_FLAG src/main.cpp` prints 2.
   ```cpp
    * and user flags of both commands, and without `asserts`, `-DNDEBUG` follows it in the compile command.
   ```
5. **[tests/project/test_lto.sh](../tests/project/test_lto.sh)**: the release compile command gains the flag, so change two patterns and nothing else.
   - Line 13: `' -I source -flto=auto -O2$'` becomes `' -I source -flto=auto -DNDEBUG -O2$'`.
   - Line 28: `' -flto=auto -O1$'` becomes `' -flto=auto -DNDEBUG -O1$'`.
6. **[tests/project/test_project_file.sh](../tests/project/test_project_file.sh)**: after the `lto = truex` line (line 28), add the two lines below. In the "Every key" file, add `asserts = false` after the debug profile's `lto = true` (line 68) and `asserts = true` after the release profile's `lto = false` (line 73).
   ```sh
   bad profile.release 'asserts = "no"' "'asserts' must be true or false"
   bad build 'asserts = false' "unknown key 'asserts' in [build]"
   ```
7. **Build and test**: `make && make test`. Check: all tests pass, `project/test_asserts` among them.
8. **Documents and `CLAUDE.md`**: make every edit in `## Documentation Impact`. Check: `grep -rn '"-DNDEBUG"' docs` finds nothing, and `make test` still passes.
9. **Run `## Verification`.**

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Create | `tests/project/test_asserts.sh` |
| Modify | `src/project/project.h` |
| Modify | `src/project/project.cpp` |
| Modify | `src/main.cpp` |
| Modify | `tests/project/test_lto.sh` |
| Modify | `tests/project/test_project_file.sh` |
| Modify | `docs/build.md` |
| Modify | `docs/rationale.md` |
| Modify | `docs/std/libc.md` |
| Modify | `docs/std/mem.md` |
| Modify | `docs/std/pool.md` |
| Modify | `docs/std/vec.md` |
| Modify | `CLAUDE.md` |

---

## Expected Behaviour

The numbers are the rows of the precedence table in `## Architecture Decisions`. `make test` covers everything here except where a case says otherwise.

| Case | Expected | Covered by |
|---|---|---|
| `Vec::at` past the length, rows 1 and 4 | stops with `Assertion` on stderr | `test_asserts.sh` |
| the same, rows 2, 3 and 8 | runs to its end | `test_asserts.sh` |
| the same, rows 5 and 9 | the user's flag decides | `test_asserts.sh` |
| rows 6 and 7 | the user's flag decides | the flag order that `test_asserts.sh` greps |
| row 10 | asserts on | `test_std_vec.sh`, unchanged |
| a release build's `obj/command` | `-DNDEBUG` once, in the compile line only | `test_asserts.sh` |
| `asserts` changed between two builds | every object of the profile compiles again and the program relinks | `test_asserts.sh` |
| a listed name a header declares only under `NDEBUG` | found in release, a Cove error in debug | `test_asserts.sh` |
| `asserts = "no"` in a profile | `'asserts' must be true or false` | `test_project_file.sh` |
| `asserts = false` in `[build]` | `unknown key 'asserts' in [build]` | `test_project_file.sh` |
| `cove init` | `cove.project` is unchanged: `[project]` and the name, so it gets both defaults | no new test |
| std's programs in release with strict warnings | expected output and no warning, gcc and clang | by hand, `## Verification` |

---

## Verification

- `make` (clang-tidy is an error gate) and `make test`.
- Budget: `git diff <branch start> -- src` adds at most 15 net lines, not counting blank lines and comments.
- std's test programs as release projects, with warnings as errors, from the repository root. The loop prints nothing when all is well:

  ```sh
  cove=$PWD/build/debug_checked/cove
  for test in std_mem std_pool std_string std_vec; do
      project=$(mktemp -d)
      cp -r "tests/run/$test" "$project/source"
      printf '[project]\nname = "app"\n[build]\ncflags = ["-pedantic-errors", "-Werror", "-Wall", "-Wextra"]\n' >"$project/cove.project"
      for cc in gcc clang; do
          (cd "$project" && "$cove" run --release --cc "$cc") | diff - "tests/run/$test/expected.txt"
      done
      rm -rf "$project"
  done
  ```

- With clang, run the project tests that read the release command: copy `tests/project/fixture` to a temporary directory for each of `test_asserts.sh` and `test_lto.sh`, then run the script there with `CC=clang COVE=<repo>/build/debug_checked/cove bash -e <repo>/tests/project/<script>`. Each exits 0.
- No contradiction is left: read each line of `git grep -n 'NDEBUG\|[Dd]ebug build' -- docs lib CLAUDE.md` and check that none says a project must add `-DNDEBUG` for release.
- `make docs`, which `mkdocs-site` adds, still builds. The new links use `build.md#coveproject`, which its strict build checks.

---

## Documentation Impact

[docs/build.md](../docs/build.md) is the reference for the key. The other edits are passages that name `NDEBUG` or describe release builds. The spec, tour, From C to Cove, README, NOTES.md and ROADMAP.md say nothing about release profiles or `NDEBUG` and stay unchanged.[^docs-scope] The comments in `lib/` already say "debug builds only" and become true without an edit.

### `docs/build.md`

1. **Example `cove.project`** (lines 59–60). Replace the `cflags` and `lto` lines of `[profile.release]` with:

   ```toml
   cflags = ["-O2"]
   lto = true                    # link-time optimization, the default; false turns it off
   asserts = false               # -DNDEBUG removes asserts, the default; true keeps them
   ```

2. **Key table**: add this row after the `lto` row (line 78):

   ```text
   | `[profile.debug]`, `[profile.release]` | `asserts` (`false` compiles with `-DNDEBUG`) | `true` or `false` | `true`, `false` |
   ```

3. **A new paragraph** after the one that starts "`lto` is separate from `cflags`" (line 83):

   ```text
   `asserts` is separate from `cflags` too, so release `cflags` of your own do not bring asserts back. `asserts = false` defines `NDEBUG`, for the C compiler and for reading the C headers. That removes every `assert` of C's `assert.h`: std's debug checks, such as the one in `Vec`'s `at` ([std::vec](std/vec.md)), and your own. As in C, a removed assert's expression is not evaluated, so keep side effects out of it, and a variable or function that only an assert uses is then unused, which `-Wall` warns about. `asserts = true` keeps them, unless other flags define `NDEBUG`. A flag of your own comes after and wins, so `--cflag -UNDEBUG` keeps the asserts for one build and `--cflag -DNDEBUG` removes them. A single file keeps them unless it is given `--cflag -DNDEBUG`.
   ```

4. **The compile commands** (line 141): "`<cflags>` are `-flto=auto` when the profile's `lto` is on, then each package's" becomes "`<cflags>` are `-flto=auto` when the profile's `lto` is on, then `-DNDEBUG` when its `asserts` is off, then each package's".
5. **Incremental builds** (line 153): "as when `lto` or a flag changes" becomes "as when `lto`, `asserts` or a flag changes".
6. **The C header cache** (line 168): "`-flto=auto` when the profile's `lto` is on, the `cflags` of" becomes "`-flto=auto` when the profile's `lto` is on, `-DNDEBUG` when its `asserts` is off, the `cflags` of".

### `docs/std/libc.md`

Replace the bullet that starts "`assert` follows `NDEBUG`" (lines 12–13):

```text
- `assert` follows `NDEBUG` on the C compiler's command line: a project's release build defines it there by default
  (`asserts`, [building programs](../build.md#coveproject)), and `--cflag -DNDEBUG` does for any build. A `#define` in
  a `.cove` file has no effect on it, because the header is included through `cove_types.h` before the module's own
  lines.
```

### `docs/std/mem.md`

Replace the paragraph before the misuse table, which starts "A release build checks nothing" (lines 115–117):

```text
A release build checks nothing on the fast path. A debug build checks misuse with `assert`, which `NDEBUG` removes: a
project's release build defines it by default (`asserts`, [building programs](../build.md#coveproject)), and a single
file only with `--cflag -DNDEBUG`. `NDEBUG` also removes one field, so an `Arena` is three words instead of four, and
C code that includes the generated headers must agree on it: compile that code with `-DNDEBUG` when the Cove build
has no asserts.
```

### `docs/std/vec.md`

Replace the bullet that starts "`at(i)` checks" (line 139):

```text
- `at(i)` checks `i < len()` with `assert` in debug builds only: `NDEBUG`, which a project's release build defines by
  default ([building programs](../build.md#coveproject)), removes it. `v.data()[i]` checks nothing.
```

### `docs/std/pool.md`

In the bullet that starts "`at(h)` and `remove(h)` check", replace its last two lines (134–135):

```text
  `std::vec`); `NDEBUG`, which a project's release build defines by default
  ([building programs](../build.md#coveproject)), removes it. In a release build the null handle, and any handle out of
  range (one from another pool or from before `free()` can be), reads or writes outside the slots, as an index out of
  range does.
```

### `docs/rationale.md`

In the standard library's **Why** (line 592), "Debug builds check misuse with `assert`. A release build does not:" becomes:

```text
Debug builds check misuse with `assert`. A release build, which defines `NDEBUG` by default ([building programs](build.md#coveproject)), does not:
```

### `CLAUDE.md`

1. **Architecture 7, Driver** (line 24): "and each profile's boolean `lto`, which `make_cc_command` turns into `-flto=auto` before the user's flags of both commands" becomes:

   ```text
   and each profile's booleans: `lto`, which `make_cc_command` turns into `-flto=auto` before the user's flags of both commands, and `asserts`, whose `false` it turns into `-DNDEBUG` in the compile command and libclang's flags, after `-flto=auto` and before the package and user flags
   ```

2. **Decisions already made**: add this bullet directly before "Null-safe access" (line 63):

   ```text
   - Asserts (user decisions, 2026-11-22): each profile's key `asserts`, true by default in debug and false in release, where it defines `NDEBUG` (`docs/build.md`); a key of its own, so that a profile's `cflags` do not bring the asserts back; it removes the user's own `assert`s too, side effects included. Plan choices, not the user's: the flag's place, before every package and user cflag, and a single file, which has no profiles, keeping its asserts.
   ```

---

## Potential Challenges

- **`test_lto.sh` fails right after step 4.** Its patterns expect `-O2` directly after `-flto=auto`; step 5 updates them.
- **A program's release build gets new warnings.** A variable or `static` function used only by an assert is then unused under `-Wall`, and an error under `-Werror`, as in C. build.md's new paragraph says so, and `asserts = true` is the way out.
- **`tests/run/std_libc` and `std_libc_topics` would not pass strict flags with `NDEBUG`**, because their variable `now` is read only by an assert. `make test` builds them as single files, which keep asserts, so leave both unchanged and out of the verification loop.[^release-sweep]
- **A second definition of `NDEBUG` with another value warns.** `-DNDEBUG` and `-DNDEBUG=1` repeat the flag silently. `-DNDEBUG=` in the user's flags, or `#define NDEBUG` in a header or `.cove` file, gets the C compiler's "redefined" warning in release; leave it to the C compiler.
- **A header may declare less under `NDEBUG`.** A listed name such as glibc's `__assert_fail` is then Cove's "has no declaration named" error in release, which is correct because C has no such declaration there either. No std module lists one.
- **C code compiled by the user beside Cove's generated headers** must define `NDEBUG` as the Cove build does, or `Arena` has two layouts. The edit of `docs/std/mem.md` says so.

---

## Critical Files

- [src/main.cpp:245-289](../src/main.cpp#L245-L289): `make_cc_command`, with the `lto` block this copies.
- [src/project/project.cpp:161-194](../src/project/project.cpp#L161-L194): `apply_key` and its `bools` map.
- [src/backend/cc.cpp:240-244](../src/backend/cc.cpp#L240-L244): `command_stamp`, why a changed key rebuilds.
- [tests/project/test_lto.sh](../tests/project/test_lto.sh): the sibling test, whose shape `test_asserts.sh` follows.
- [tests/project/lib.sh](../tests/project/lib.sh): `prints`, `fails` and `rebuilt`.
- [plans/implemented/release-lto.md](implemented/release-lto.md): the sibling plan.

---

## Non-Goals

- **A command-line option for asserts.** The key and `--cflag -UNDEBUG` or `--cflag -DNDEBUG` cover it.
- **Asserts off for single files.** They have no profiles, and `--release` is rejected for them.
- **`-UNDEBUG` for `asserts = true`.** It would add a flag to every debug build.
- **A separate switch for std's checks and the program's own asserts.** Both are C's `assert`, and the user accepted that one key controls both.
- **Cove warnings for side effects or unused names in asserts.** The C compiler reports the unused names, and `assert` is a C macro that Cove does not look into.
- **Removing `--cflag -DNDEBUG` from `test_std_mem.sh` and `test_std_vec.sh`.** Both build single files, so they still need it.
- **Changes to std's checks or to other plans' files.** The checks are already written for `NDEBUG`.

---

## Notes

[^bug]: Reported on the series at `ea3b6c1` and reproduced at `46c1edd` with gcc 13 and clang 18: a project whose `main` calls `Vec::at` past the length exits 134 under `cove run --release`, and 0 when `NDEBUG` is defined. The report measured the check at 1.95x in an increment loop with gcc and 4x in a sum loop with clang, with other loops unaffected. Those timings were not measured again for this plan.

[^prototype]: Built from `46c1edd` with every edit in this plan: `src/` gained 10 lines of code and lost 3, and gained 17 lines and lost 4 counting all of them. `make` passed clang-tidy and `make test` passed all 335 tests. `test_asserts.sh` fails on the unchanged compiler and passes on the prototype, with gcc and with clang.

[^own-key]: Putting `-DNDEBUG` into release's default `cflags` would need no new key. It was rejected because a profile's `cflags` replace the default, so setting `cflags = ["-O3"]` would silently bring every assert back. The user chose the key after being shown this, and the same reasoning made `lto` a key.

[^no-undef]: `lto = false` likewise adds no `-fno-lto`. A `-UNDEBUG` from Cove would sit before the user's flags, so it could only undo a compiler's built-in definition, and neither gcc nor clang defines `NDEBUG` by itself.

[^release-sweep]: All of `tests/run` was built as release projects with the prototype, with the strict flags of `tests/run.sh`, gcc and clang. The unused `now` in those two programs was the only new failure. The test suite was also run with `-DNDEBUG` added to its strict flags, which covers the programs in the documents, with the same result. No assert in `lib/` has a side effect, and none is the only use of a variable or parameter.

[^docs-scope]: Found by searching every tracked file outside `plans/` for `assert`, `NDEBUG`, `release` and "debug build". The statements in `CLAUDE.md`'s Memory, Containers and Pools bullets, the other rationale lines ("Debug builds check", "`at(i)` checks in debug builds only") and the tables of the std pages say what becomes true with this change. `--release`'s help line and `cove init`'s template name no profile setting.

## Implementation Notes

- **Base without `generic-inline` and `mkdocs-site`.** The branch starts at `5bfb0b2`, the tip of `feature/string-update` with this plan added; the two later dependencies did not exist yet, and the branch will be rebased onto them. Every passage the plan quotes was found by its words at that base, so no edit was skipped. `make docs` does not exist there, so the last check of `## Verification` (the strict mkdocs build of the new `build.md#coveproject` links) could not run there. After the rebase onto `main` with the whole series merged, `make docs` passed, and `make test` passed 340 with the site built. The anchor matches the heading `## cove.project`, which the slug rule turns into `coveproject`.
- **`make_cc_command`'s doc comment.** Step 4's line says `-DNDEBUG` "follows" `-flto=auto`, which is wrong when `lto` is off, where it follows the last `-I`. The comment says instead that `-DNDEBUG` "goes there too, in the compile command only": before the package and user flags, as `-flto=auto` does.
- **Size.** `src/` gains 10 lines of code and loses 3, 7 net against the budget of 15; 17 and 4 counting comments and blank lines, as the prototype measured.
- **Verification.** `make` and `make test` (335 tests) pass; `test_asserts.sh`, `test_lto.sh` and `test_project_file.sh` pass with `CC=gcc` and `CC=clang`; the std release loop prints nothing with gcc and clang; no line found by the `NDEBUG` and "debug build" search tells a project to add `-DNDEBUG` for release.
