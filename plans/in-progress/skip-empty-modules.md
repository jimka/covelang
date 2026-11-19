# Skip Empty Modules — Implementation Plan

## Overview

Every module gets a `.c` file today, even one with nothing to compile, such as a `std::libc::<topic>` module that only has `import c` lines (NOTES.md item 7). That `.c` holds only `#include` lines, but it includes `cove_types.h`, which includes every C header of the program. Each such file therefore costs one full C compile of all the program's headers, about 16 ms. Importing the twelve topic modules takes 0.25 s to build a single file with a warm header cache, against 0.07 s for `import std::libc;`. About 0.2 s of the gap is the twelve empty compiles.[^measured] The rest is cold header reads, which the header cache already removes after the first build ([Addendum: Measurements](#addendum-measurements)).

After this change, a module whose `.c` would hold nothing but its `#include` lines gets no `.c` file and no object, in a project and for a single file. Its header `<prefix>.cove.h` is still written. The decision is made in `emit_module_source` ([src/backend/emit_c.cpp:553](src/backend/emit_c.cpp#L553)) and acted on in `emit_program` ([src/backend/emit_c.cpp:596-602](src/backend/emit_c.cpp#L596-L602)). A project build also records the objects it linked in `obj/objects`, so that a module losing its last definition relinks the executable without the old object ([src/backend/cc.cpp:293](src/backend/cc.cpp#L293)).

**Size budget (hard): at most 35 insertions in `src/`, comments and blank lines included, and `src/` grows by at most 30 lines net**, measured with `git diff --shortstat main -- src`. The estimate is about 12 lines in `src/backend/emit_c.cpp`, 15 in `src/backend/cc.cpp`, and 4 lines of doc comments in `src/backend/cc.h` and `src/backend/emit_c.h`. Tests and docs are not counted.

---

## Decisions Made by the User

1. A module whose `.c` would hold only preprocessor lines keeps its `.c`, so `#error`, `#warning` and `#pragma` are not dropped (2026-11-19).
2. Stale objects in `obj/` are not pruned by this plan; pruning gets a plan of its own (`prune-stale-objects`, 2026-11-19).
3. The cold header-read cost is not addressed here; it gets a plan of its own (`cold-header-reads`, 2026-11-19).

## Architecture Decisions

### A module needs a `.c` exactly when the emitter writes something past its includes

`emit_module_source` records the length of its output after the `#include` lines and the static forward declarations. If the output is still that long after every top-level group has been emitted, the function returns `""`, which means "no `.c`". No list of definition kinds is kept anywhere: what the emitter writes decides.[^output-criterion]

| Module content | `.c`? | Why |
|---|---|---|
| `import c "stdio.h";` only (`std::libc::io`) | no | imports emit nothing into the body |
| `export import base;` only | no | same |
| `struct`, `enum` and `typedef` definitions, function prototypes, `extern int n;` | no | types go to `cove_types.h`, declarations to the header |
| a trait declaration | no | a trait emits only its preprocessor lines |
| a function definition (also `inline`, also in an `impl`), `int n;`, `int n = 1;`, `static int n;` | yes | definitions |
| `static_assert(sizeof(int) >= 2);` | yes | the check runs only when the `.c` is compiled |
| any preprocessor line, such as `#define X 1` or `#error stop` | yes | see the next decision |

The static forward declarations count as "includes", because `emit_declarations(out, module, true)` writes one only for a symbol that has a definition, and that definition is written to the body too.

### A preprocessor line keeps the `.c`

Cove passes preprocessor lines through without interpreting them (CLAUDE.md, known gaps), so it cannot tell `#define X 1` from `#error "Linux only"` inside an `#if`. A module with any preprocessor line at file scope, in an impl or in a trait, keeps its `.c`.[^directives]

### The header is always written

Every module still gets `<prefix>.cove.h`, and `import_includes` ([src/backend/emit_c.cpp:440](src/backend/emit_c.cpp#L440)) is unchanged, so importers include it as before.[^header]

### A stale `.c` is removed

When a module needs no `.c`, `emit_program` removes `<out_dir>/<prefix>.c` if an earlier run wrote one. This keeps `cove emit`'s output directory exactly the current C, so `cc cove-out/*.c` and the project's `build/<profile>/c/` never show a module's old definitions. It reuses the `std::error_code ec` already declared in `emit_program` and ignores a failure, as `take_log` does for its `fs::remove`.

### No special case for the entry module

The entry module follows the same rule. A program whose only `.c`-less module is the entry, with `main` coming from a linked library, still links: `cc -o exe -lm` with no input files runs the linker, which reports a missing `main` exactly as today.[^entry]

### A project relinks when the list of objects changes

The precedent is the `command` stamp in `compile_incrementally` ([src/backend/cc.cpp:304-306](src/backend/cc.cpp#L304-L306), [:333-335](src/backend/cc.cpp#L333-L335)): a record of the last successful build that is compared with the current one. A second record, `obj/objects`, holds the object paths of the last successful link, one per line. The executable is linked again when an object was compiled, the executable is missing, or `obj/objects` is missing or differs from the current list. When it will be linked, it is removed first, as today for compiles. `obj/objects` is written after the link succeeds.[^link-record]

| State before `cove build` | Compiled | Linked |
|---|---|---|
| `empty.cove` gains `[[gnu::constructor]] static void init(void) { … }` | `empty.o` | yes |
| `empty.cove` loses that function again; its header does not change | nothing | yes, without `empty.o` |
| nothing changed | nothing | no |
| first build after this change: `obj/objects` missing, everything else up to date | nothing | yes, once |

The second row is the case that needs the record: a `static` definition is not in the header, so no importer compiles again, and without the record the old executable, which still runs `init`, would be kept.

The old `empty.o`, `empty.d` and `empty.sum` stay in `obj/` and are not linked, as objects of deleted modules already do (`docs/build.md`, Limits).

### Single files and `cove clean` need no code

A single-file build passes `c_files` to `compile_and_link` ([src/backend/cc.cpp:281](src/backend/cc.cpp#L281)), so it compiles fewer files without any change there. It has no objects, so no record. `cove clean` removes `build/`, which holds `obj/objects` too.

---

## Internal Structure

`emit_module_source`, after the change (unchanged lines elided):

```cpp
/** The module's .c file, or "" when it would hold only its includes: no definition, `static_assert` or preprocessor line. */
std::string emit_module_source(const Module &module) {
    CWriter out;
    // … banner, own header, import_includes, "\n" as today …
    emit_declarations(out, module, true);
    size_t includes_end = out.text().size();

    for (const DeclGroup *group : module.ast.items) {
        // … as today …
    }

    return out.text().size() == includes_end ? "" : out.text();
}
```

The loop in `emit_program`:

```cpp
    for (const auto &module : program.modules) {
        fs::path c_file = dir / (module->mangle_prefix + ".c");
        fs::path header = dir / (module->mangle_prefix + MODULE_HEADER_SUFFIX);
        std::string source = emit_module_source(*module);
        ok = write_file(header.string(), emit_module_header(*module)) && ok;

        // A module with nothing to compile gets no .c; one that an earlier run wrote is removed (spec 7.4).
        if (source.empty()) {
            fs::remove(c_file, ec);

            continue;
        }

        ok = write_file(c_file.string(), source) && ok;
        c_files.push_back(c_file.string());
    }
```

A new helper in `src/backend/cc.cpp`, beside `object_is_stale` and shaped like it:

```cpp
/** True if `exe` is missing, or the record of the objects it was linked from is missing or differs from `linked`. */
bool executable_is_stale(const std::string &exe, const std::string &record, const std::string &linked) {
    std::error_code ec;
    std::unique_ptr<SourceFile> recorded = load_source(record);

    return recorded == nullptr || recorded->text != linked || !fs::exists(exe, ec);
}
```

`compile_incrementally`, the changed lines only:

```cpp
    std::vector<CompileJob> compiles = stale_compiles(cmd, c_files, obj_dir, commands_changed, objects);
    std::string linked = join_path(objects, "\n") + "\n";
    bool relink = !compiles.empty() || executable_is_stale(exe, obj_dir + "/objects", linked);
    // …
    if (relink) {                 // was: if (!compiles.empty())
        fs::remove(exe, ec);
    }
    // … compiles, command stamp, .sum records as today …
    if (!relink) {
        return true;
    }

    CcCommand link{.cc = cmd.cc, .cflags = {}, .ldflags = cmd.ldflags};

    return compile_and_link(link, objects, exe) && write_file(obj_dir + "/objects", linked);
```

The final `return (compiles.empty() && fs::exists(exe, ec)) || compile_and_link(link, objects, exe);` ([src/backend/cc.cpp:345](src/backend/cc.cpp#L345)) is replaced by the last three statements above.

---

## Ordered Implementation Steps

1. **Tests first.** Add `tests/run/empty_modules/` and `tests/project/test_empty_modules.sh` as given in [Expected Behaviour](#expected-behaviour). Update `tests/project/test_reexports.sh:10` to `test "$(rebuilt "$COVE" build)" = "$(printf 'base.o\nmain.o')"`, because `mid` and `other` only re-export and get no `.c`. Update `tests/project/test_incremental.sh:6` to expect `objects` as the last entry of `ls build/debug/obj`: `printf 'command\nmain.d\nmain.o\nmain.sum\nnet__greet.d\nnet__greet.o\nnet__greet.sum\nobjects'`. Check: `make test` fails in exactly `project/test_empty_modules`, `project/test_reexports` and `project/test_incremental`. `run/empty_modules` passes already, since it checks only that the generated C compiles and runs; from step 2 on it guards that the headers of modules without a `.c` still compile.
2. **`src/backend/emit_c.cpp`**: change `emit_module_source` ([:553-572](src/backend/emit_c.cpp#L553-L572)) and the loop of `emit_program` ([:596-602](src/backend/emit_c.cpp#L596-L602)) as in [Internal Structure](#internal-structure). Update the doc comment of `emit_program` in `src/backend/emit_c.h:18` to: `` `<module>.c` per module that has a definition, a `static_assert` or a preprocessor line: its function and variable definitions, with `#line` directives. `` Check: `build/debug_checked/cove emit tests/run/std_libc_topics/main.cove -d <scratch dir>`, then `ls <scratch dir>/*.c` lists only `main.c`, and `ls <scratch dir>/*.cove.h` lists thirteen headers.
3. **`src/backend/cc.cpp`**: add `executable_is_stale` after `object_is_stale` ([:124-132](src/backend/cc.cpp#L124-L132)) and change `compile_incrementally` ([:293-346](src/backend/cc.cpp#L293-L346)) as in [Internal Structure](#internal-structure). Update the doc comment of `compile_incrementally` in `src/backend/cc.h:53-59`: line 54 becomes `* then link `exe` if an object was compiled, `exe` is missing, or the objects differ from those listed in `obj_dir/objects`.`, and line 58 says "`exe` is removed before it is linked again" instead of "before anything is compiled", and that `obj_dir/objects` is written after the link succeeds. Check: `grep -n 'objects"' src/backend/cc.cpp` shows the two uses of the record path.
4. **Docs**, as listed in [Documentation Impact](#documentation-impact).
5. **Budget and suite.** Check: `git diff --shortstat main -- src` shows at most 35 insertions and a net growth of at most 30; `make` passes clang-tidy; `make test` passes; re-run the timings of [Verification](#verification).

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/backend/emit_c.cpp` |
| Modify | `src/backend/emit_c.h` |
| Modify | `src/backend/cc.cpp` |
| Modify | `src/backend/cc.h` |
| Create | `tests/run/empty_modules/main.cove` |
| Create | `tests/run/empty_modules/types.cove` |
| Create | `tests/run/empty_modules/mid.cove` |
| Create | `tests/run/empty_modules/checks.cove` |
| Create | `tests/run/empty_modules/guard.cove` |
| Create | `tests/run/empty_modules/expected.txt` |
| Create | `tests/project/test_empty_modules.sh` |
| Modify | `tests/project/test_reexports.sh` |
| Modify | `tests/project/test_incremental.sh` |
| Modify | `docs/spec.md` |
| Modify | `docs/build.md` |
| Modify | `docs/tour.md` |
| Modify | `CLAUDE.md` |
| Modify | `NOTES.md` |

---

## Expected Behaviour

### Generated output compiles without diagnostics (`tests/run/empty_modules/`)

`tests/run.sh` runs this with `--cflag -pedantic-errors --cflag -Werror`. After the change, `types`, `mid` and `std::libc::io` have no `.c`, while `checks` and `guard` keep theirs; `main.c` includes all five headers, so each header must still compile. This program compiles and prints `3` with the current compiler, so the test pins that nothing breaks.

`types.cove`:

```c
struct Point { int x; int y; }
typedef struct Point P;
enum Color { RED, GREEN }
int twice(int x);
extern int counter;
```

`mid.cove`: `export import types;`

`checks.cove`: `static_assert(sizeof(int) >= 2);`

`guard.cove`:

```c
#ifndef __STDC__
#error "needs a C compiler"
#endif
```

`main.cove`:

```c
// Modules with nothing to compile get a header but no .c: types, mid and std::libc::io; checks and guard keep theirs.
import types;
import mid;
import checks;
import guard;
import std::libc::io;

int main(void) {
    types::P p = { .x = 1, .y = 2 };
    io::printf("%d\n", p.x + p.y);

    return 0;
}
```

`expected.txt`: `3`.

### Projects, staleness and single files (`tests/project/test_empty_modules.sh`)

```bash
source "$(dirname "$0")/lib.sh"

# A module with nothing to compile gets a header, but no C file and no object.
printf 'import c "stdio.h";\n' >source/empty.cove
sed -i '1i import empty;' source/main.cove
test "$(rebuilt "$COVE" build)" = "$(printf 'main.o\nnet__greet.o')"
test -f build/debug/c/empty.cove.h
test ! -e build/debug/c/empty.c
prints "hello from greet" "$COVE" run

# Its first definition gives it a C file and an object, which the executable links.
printf '[[gnu::constructor]] static void init(void) {\n    printf("init\\n");\n}\n' >>source/empty.cove
test "$(rebuilt "$COVE" build)" = empty.o
prints "$(printf 'init\nhello from greet')" "$COVE" run

# Losing it compiles nothing, since the header is unchanged, but links again without the old object.
printf 'import c "stdio.h";\n' >source/empty.cove
test -z "$(rebuilt "$COVE" build)"
test ! -e build/debug/c/empty.c
prints "hello from greet" "$COVE" run
before=$(stamps build/debug)
"$COVE" build
test "$(stamps build/debug)" = "$before"

# A static_assert or a preprocessor line keeps the C file, so the C compiler still sees it.
printf 'static_assert(sizeof(int) == 0);\n' >source/empty.cove
fails "static assertion failed" "$COVE" build
printf '#error stop\n' >source/empty.cove
fails "#error stop" "$COVE" build

# A single file follows the same rule, and a C file an earlier run wrote is removed.
printf '[[gnu::constructor]] static void init(void) {\n    printf("init\\n");\n}\n' >source/empty.cove
"$COVE" emit source/main.cove -d out
test -f out/empty.c
printf 'import c "stdio.h";\n' >source/empty.cove
"$COVE" build source/main.cove -d out -o single
test ! -e out/empty.c
test -f out/empty.cove.h
prints "hello from greet" ./single
```

The constructor needs `import c "stdio.h";` in `empty.cove` for `printf`; the `>>` in the second block keeps that line. `rebuilt` (`tests/project/lib.sh`) prints the compiled objects sorted, so the first block expects `main.o` then `net__greet.o`.

### Manual

- `cove emit tests/run/std_libc_topics/main.cove -d <dir>`: `<dir>` holds `main.c`, `cove_types.h` and thirteen `.cove.h` headers, and no other `.c`.

---

## Verification

- `make` (clang-tidy gate) and `make test`: all tests pass, including the new and changed ones of step 1.
- `git diff --shortstat main -- src`: at most 35 insertions, net growth at most 30.
- Timings, with `make PROFILE=release` and the two programs of [Addendum: Measurements](#addendum-measurements): a warm single-file `cove build` of the twelve-topic program takes about as long as the `std::libc` one, both near 0.06 s (was 0.25 s and 0.07 s). Record the numbers in NOTES.md (see Documentation Impact).

---

## Documentation Impact

- `docs/spec.md:505` (7.4): "Each module becomes a generated header `<prefix>.cove.h`, holding its exported declarations and the copies of 7.5, and one `.c` file when it has a definition, a `static_assert` or a preprocessor line. A module with none of these, such as one that only imports C headers or declares types, has no `.c` file." The rest of the bullet (the shared types header) stays.
- `docs/build.md`:
  - Layout, line 28: `obj/` holds "one object per module that has a C file, with its .d and .sum files, the command stamp, and the list of linked objects".
  - The compile commands (after line 135): "A module that has no definition, `static_assert` or preprocessor line, such as `std::libc::io`, gets its header but no C file and no object; `cove emit` removes a C file of it that an earlier run wrote."
  - Incremental builds, line 149: the executable is removed and linked again "when an object was compiled, it is missing, or the list of objects differs from `obj/objects`, the list of its last link, as when a module gains its first definition or loses its last".
  - Limits, line 151: "objects of deleted modules, and of modules that no longer have a C file, stay in `obj/` but are not linked."
- `docs/tour.md:364`: "each module produces a generated header, and a `.c` file when it defines anything."
- `CLAUDE.md:21` (Backend v0): "one `.c` (none for a module with nothing to compile: no definition, `static_assert` or preprocessor line, `emit_module_source`) plus a generated header `<prefix>.cove.h` per module", and in the parenthesis on projects, "relinked when an object was compiled or the list of objects in `obj/objects` changed".
- `NOTES.md`: delete item 7 of the open list and renumber the items after it; add a line to the feature table for this plan; add a lesson: "An empty C file is not free: each one includes `cove_types.h` and so every C header of the program, about 16 ms per file. Twelve `std::libc::<topic>` imports cost 0.2 s until modules with nothing to compile stopped getting a `.c`." with the timings measured in step 5.

---

## Potential Challenges

- **`test_incremental.sh` lists `obj/`.** The new record appears in `ls build/debug/obj`; step 1 updates the one listing that checks it.
- **Blank lines.** `~/.claude/CODE_CONVENTIONS.md` wants a blank line around each multi-line statement and before each `return`; the snippets already follow it, so copy their spacing.
- **`join_path` of an empty list.** With no objects (a program with no `.c` at all), `linked` is `"\n"`, which still compares correctly with the record.

---

## Critical Files

- [src/backend/emit_c.cpp](src/backend/emit_c.cpp): `emit_module_source`, `emit_top_level_group` (what is written to a `.c`), `emit_program`.
- [src/backend/cc.cpp](src/backend/cc.cpp): `object_is_stale` (shape of the new helper), `compile_incrementally` and its `command` stamp (the precedent for the record).
- [plans/implemented/incremental-staleness.md](plans/implemented/incremental-staleness.md): why records hold contents and how their lifecycle works.
- [tests/project/lib.sh](tests/project/lib.sh) and [tests/project/test_incremental.sh](tests/project/test_incremental.sh): helpers and style for the project test.

---

## Non-Goals

- **Pruning `obj/`.** Objects of modules that lost their C file stay there unlinked, like objects of deleted modules. Removing them needs a directory listing, which nothing in `src/` does yet.
- **Skipping the header of an empty module.** Importers would need a second rule in `import_includes`, for a header that costs nothing measurable.
- **Cold header reads.** With no header cache, the twelve topic modules take 0.10 s to read against 0.04 s for `std::libc`, because each module with headers of its own is a separate libclang context, parsed twice. The cache removes this after the first build, but `cove run` on a file always builds in a fresh temporary directory, so it pays it every time. Sharing parses between modules, or giving `cove run` a lasting cache, needs a plan of its own.
- **Reading directives.** Cove still does not interpret preprocessor lines, so a module with only `#define`s keeps a `.c`.

---

## Addendum: Measurements

Taken with `make PROFILE=release`, gcc 13.3, 10 cores, WSL2, averaged over 10 runs. `t1` imports the twelve `std::libc::<topic>` modules and calls `io::printf`; `t2` imports `std::libc` and calls `libc::printf`.

| What | t1 (12 topics) | t2 (`std::libc`) |
|---|---|---|
| `cove build main.cove`, warm header cache | 0.256 s | 0.073 s |
| `cove emit main.cove`, warm header cache (frontend only) | 0.019 s | 0.017 s |
| `cove emit main.cove`, cache deleted each run | 0.115 s | 0.056 s |
| `cove run main.cove` (always cold, temporary directory) | 0.355 s | 0.113 s |
| the build's single `cc` call on all its `.c` files | 0.231 s (13 files) | 0.051 s (2 files) |
| the same `cc` call on `main.c` alone | 0.034 s | — |
| project, full compile `-j 10` / `-j 1`, warm cache | 0.085 s / 0.289 s | 0.061 s / 0.079 s |
| project, no-op build | 0.025 s | 0.019 s |

Compiling one empty topic `.c` to an object takes 0.019 s, of which preprocessing `cove_types.h` is 0.014 s. In a single-file build, gcc compiles each input file in turn, so the twelve empty files add about 0.2 s, almost the whole warm gap. `t2` also compiles an empty `std__libc.c` and gains about 0.016 s from the change.

---

## Notes

[^measured]: A warm single-file build of the twelve-topic program spends 0.02 s in the frontend and 0.23 s in its one `cc` call on 13 `.c` files; the same call on `main.c` alone takes 0.034 s. The full table is in [Addendum: Measurements](#addendum-measurements).

[^output-criterion]: Deciding from the emitter's output means the rule cannot drift from what the `.c` actually holds. A list of "definition kinds" would repeat the rules of `emit_top_level_group` ([src/backend/emit_c.cpp:510-551](src/backend/emit_c.cpp#L510-L551)): a tentative definition `int n;` is written, `extern int n;` is not, `extern int n = 1;` is, prototypes are not, `static_assert` is. Each of those would be a second place to keep in step. `CWriter::sync` writes a `#line` directive only just before text, so an empty body leaves no `#line` either.

[^directives]: A directive-only module is rare, and the common one is a guard such as `#if !defined(__linux__)` / `#error` / `#endif`, which must keep failing the build. File-scope `#include` lines are also hoisted into `cove_types.h`, but the line stays in the module's `.c` too, and keeping the `.c` costs one compile, never a wrong program. Ignoring directives was rejected because it would silently drop `#error`, `#warning` and `#pragma` lines.

[^header]: A module with no `.c` can still declare things only its header holds: prototypes of functions a C library defines, `extern` variables, the results struct of a prototype with a return type list. Leaving the header out would need `import_includes` to know which imports have one, for a guarded header of a few lines whose preprocessing time does not show in the measurements.

[^entry]: Checked with gcc 13.3: `cc -o nothing -lm` prints "undefined reference to `main'" from `ld`, as a link of an empty `main.o` does today. With a library that defines `main`, it links.

[^link-record]: Two other designs were rejected. Adding the object list to the `command` stamp would compile every object again whenever a module is added, since a changed stamp means changed compile flags. Removing the objects in `obj/` that are not in the current list would also keep `obj/` clean, but needs a directory listing (no precedent in `src/`) and more code. Always linking would cost about 12 ms on every no-op build. The record is removed nowhere: if a build fails after removing the executable, the next build links because the executable is missing; if it is interrupted between the link and writing the record, the next build links once more, which is harmless.

## Implementation Notes

- **Audit round 1, `lib/std/README.md`.** The plan's Documentation Impact did not list the library README, whose cost bullet for the topic modules still said that a single-file build compiles one empty C file per topic. Invariant restored: every document that states what a topic import costs describes the build as it is after this change, where a topic has no C file. The only reader is the README's advice to import `std::libc` for most of libc, which still follows from the header-read cost the bullet keeps. The sentence on libclang's read times, whose figures `plans/cold-header-reads.md` step 11 replaces, keeps its wording up to those figures and now ends after them, where it went on to the empty C files.
- **Audit round 2, `lib/std/README.md`.** The round-1 fix had added "as on every `cove run` of a single file" to that sentence, which `plans/cold-header-reads.md` step 11 would contradict when it makes `cove run` keep the cache. Invariant restored: the fix states only what this change made true (a topic has no C file) and adds nothing about the header cache, which another plan owns. The clause was dropped; nothing reads it.
- **Measured timings** (step 5, `make PROFILE=release`, 10 runs each): a warm single-file `cove build` of the twelve-topic program takes 0.070 s (was 0.256 s), of the `std::libc` one 0.067 s (was 0.073 s); `cove run` takes 0.180 s and 0.108 s (was 0.355 s and 0.113 s). The plan expected both builds near 0.06 s; the remaining 0.01 s is within this machine's run-to-run noise.
- **Test count.** NOTES.md's Status now says 227 cases, the two new tests added to the 225 it listed; the plan did not mention this line.
- **Advisories fixed at the user's request (2026-11-19).** A project also links again when the commands changed (`commands_changed ||` in `relink`). Invariant restored: the executable is always linked with the current link command. Before, only a compiled object relinked, and a changed command compiles every object, so a project with no C file at all kept an executable linked with its old link flags. The old condition predates this branch, but the bug became reachable only here, since on main every module, `main` included, has a `.c`. `relink` is read only by the removal of the executable and by the link. With C files, a changed command already compiles every object, so nothing changes there. The stamp is written before the link, so a failed link leaves no executable and the next build links again. `test_empty_modules.sh` now checks this, and checks that a missing `obj/objects` links once and then no more. The doc comment of `emit_module_source` was shortened, not wrapped, so `src/` stays at 35 insertions. The `emit_program` comment now mentions the removal of a stale `.c`. `docs/build.md` says every command that generates C removes it. `CLAUDE.md` says a module has an object only when it has a `.c`.
