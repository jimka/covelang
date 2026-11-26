# Target Files — Implementation Plan

## Overview

A module gets per-architecture versions, chosen by file name as Go does: when the build targets x86-64, `import group;` takes `group.x86_64.cove` in place of `group.cove` from the same directory. This lets std's coming hash map add an SSE2 or Neon group match in Cove, with `import c "emmintrin.h"` in the x86-64 file only, and still build on other architectures. Today a module that imports `emmintrin.h` cannot build on Arm, because Cove has no conditional imports and the frontend ignores `#if` around declarations (`research/tier1-performance.md` sections 1.4 and 7.1, ROADMAP.md's open question "SIMD per architecture").

Three places change. The import pre-pass looks for the target file first, in `ModuleLoader::find_or_add` ([src/modules/module_graph.cpp:213](src/modules/module_graph.cpp#L213)). The driver works out the architecture before loading, from the `--target=<triple>` flag the C flags may hold, else from the architecture `cove` was built for, and stores it in a new `Program::target_arch` ([src/program.h:137](src/program.h#L137)), as it already sets `strict_c_visibility` ([src/main.cpp:530](src/main.cpp#L530)). Nothing else in `src/` changes: incremental builds, stale-file removal and the C header cache already follow a change of target.[^caches]

**Size budget (hard).** About 38 code lines and 66 lines in all, comments and blank lines included (per-file estimate in [Addendum: Size estimate](#addendum-size-estimate)). Limits for `git diff --shortstat main -- src/`: **at most 85 insertions and at most 75 lines of net growth, of which at most 45 are code lines.** Tests and documents are not counted.

---

## Decisions Made by the User

1. Go-style target files: `group.x86_64.cove` is used instead of `group.cove` when the build targets x86-64 (2026-11-26).
2. Cove and std target 64-bit platforms only for now (2026-11-26).
3. No C code in std (2026-11-26): per-architecture code is Cove plus `import c` of intrinsic headers.
4. The simplest design, with a hard `src/` line budget; problems are fixed by simplifying, not by adding code (standing preference).

---

## Architecture Decisions

### The target file is one more candidate in the existing module search

The precedent is the search itself: `find_or_add` tries each search directory in order and takes the first `a/b.cove` that exists ([src/modules/module_graph.cpp:234-248](src/modules/module_graph.cpp#L234-L248)). In each directory it now tries `a/b.<arch>.cove` first, then `a/b.cove`. The first directory holding either file wins, so the search order of spec 2.6 is unchanged and a target file never comes from a different directory than the one that would supply `a/b.cove`.

| Files | Target | Module `group` is |
|---|---|---|
| `source/group.cove`, `source/group.x86_64.cove` | `x86_64` | `source/group.x86_64.cove` |
| `source/group.cove`, `source/group.x86_64.cove` | `aarch64` | `source/group.cove` |
| `source/group.x86_64.cove` only | `aarch64` | error: cannot find module `group` |
| `source/group.cove`, `$COVE_PATH/group.x86_64.cove` | `x86_64` | `source/group.cove`: the source root comes first |

### The module keeps its name; the file is only the source

A target file is the module's whole source: the module's name, mangled names, generated file names (`group.c`, `group.cove.h`) and `cove-generated` entries are the same whichever file supplied it. `#line` directives, diagnostics and `cove deps` name the file that was read, since they already print `Module::file->path`. Nothing of `group.cove` is read when `group.x86_64.cove` is used, and the compiler does not compare the two files' declarations.[^no-api-check]

### A target file cannot be named on its own

`group.x86_64` is not a valid module name segment (`is_valid_module_segment` rejects the `.`), so an import cannot name a target file, and `cove emit group.x86_64.cove` already fails with "is not a valid module name segment". Entry files are used as named, with no target file: the project's `source/main.cove`, a file named on the command line, and the test files `cove test` finds. Code that differs per architecture goes in a module the entry imports.[^entries]

### A module may have target files only

`simd.x86_64.cove` with no `simd.cove` is module `simd` when the target is x86-64, and on any other target `import simd;` fails with the existing "cannot find module 'simd' (looked for …)" error. The "looked for" list keeps naming only the `.cove` paths.[^looked-for]

### Only the architecture selects, spelled as in the target triple

The architecture name is the first part of a GNU target triple: `x86_64` for `x86_64-linux-gnu`, `aarch64` for `aarch64-linux-gnu`. There are no operating-system names, no combinations and no aliases (`amd64`, `arm64`).[^names] Only one target file name is tried per module, so two matching target files cannot happen.

### The target comes from the C flags, else from cove's own architecture

`target_arch` in `src/main.cpp` reads the last `--target=<triple>` or `-target <triple>` among the C flags, in the order `make_cc_command` passes them: `[build] cflags`, the selected profile's `cflags`, then each `--cflag`. The architecture is the triple's text before its first `-`. With no such flag, it is `HOST_ARCH`, the architecture `cove` was compiled for (`__x86_64__` gives `x86_64`, `__aarch64__` gives `aarch64`, any other host gives an empty name, which picks no target files). No process runs: libclang, which reads the headers in the same `cove` process, gets exactly these flags, so the files `cove` picks and the headers it reads agree on the target.[^target-source]

| C flags | Architecture |
|---|---|
| none (on an x86-64 build of `cove`) | `x86_64` |
| `--cflag --target=aarch64-linux-gnu` | `aarch64` |
| `--cflag -target --cflag aarch64-linux-gnu` | `aarch64` |
| `[build] cflags = ["--target=aarch64-linux-gnu"]` and `--cflag --target=x86_64-linux-gnu` | `x86_64`: the command line's comes last |

A package's compile flags are not read: a `pkg` package that sets the target is not supported.

---

## Public API

No C++ interface outside `src/main.cpp` and `ModuleLoader` changes, apart from one field:

```cpp
// src/program.h, struct Program
/** The architecture whose target files the import pre-pass picks (spec 2.7), set by the driver; empty picks none. */
std::string target_arch;
```

For users, the change is the file naming rule (spec 2.7, [Addendum: Spec 2.7](#addendum-spec-27)) and the meaning a `--target` flag gains. No command-line option is added.

---

## Internal Structure

`src/main.cpp`, beside the other flag constants after `NDEBUG_FLAG` ([line 82](src/main.cpp#L82)):

```cpp
/**
 * The architecture cove was built for, which libclang and a native C compiler target by default: what picks target
 * files without a `--target` flag (spec 2.7). Empty on any other host, so no target file is picked there.
 */
#if defined(__x86_64__)
constexpr std::string_view HOST_ARCH = "x86_64";
#elif defined(__aarch64__)
constexpr std::string_view HOST_ARCH = "aarch64";
#else
constexpr std::string_view HOST_ARCH;
#endif

/** clang's flag that names the target triple, `--target=aarch64-linux-gnu`, as libclang reads it too. */
constexpr std::string_view TARGET_FLAG = "--target=";

/** The older spelling of TARGET_FLAG, with the triple as the next flag: `-target aarch64-linux-gnu`. */
constexpr std::string_view LEGACY_TARGET_FLAG = "-target";
```

`src/main.cpp`, a new function placed immediately before the doc comment of `load` ([line 500](src/main.cpp#L500)):

```cpp
/**
 * The architecture the build targets, which picks target files (spec 2.7): the first part of the triple
 * (`aarch64` for `aarch64-linux-gnu`) that the last `--target=<triple>` or `-target <triple>` among the C flags
 * names, else HOST_ARCH.
 *
 * @param opts - the command line, whose `--cflag`s come last, as in make_cc_command.
 * @param project - the project, whose `[build] cflags` and selected profile's `cflags` come first; null for a single
 * file, which has only the command line's.
 * @returns the architecture's name, or "" on a host HOST_ARCH does not name when no flag gives one.
 */
std::string target_arch(const Options &opts, const cove::Project *project) {
    std::vector<std::string> flags;

    if (project != nullptr) {
        const cove::Profile &profile = opts.release ? project->release : project->debug;
        flags = project->cflags;
        flags.insert(flags.end(), profile.cflags.begin(), profile.cflags.end());
    }

    flags.insert(flags.end(), opts.cflags.begin(), opts.cflags.end());
    std::string triple;

    for (size_t i = 0; i < flags.size(); i++) {
        if (flags[i].starts_with(TARGET_FLAG)) {
            triple = flags[i].substr(TARGET_FLAG.size());
        } else if (flags[i] == LEGACY_TARGET_FLAG && i + 1 < flags.size()) {
            triple = flags[++i];
        }
    }

    return triple.empty() ? std::string(HOST_ARCH) : triple.substr(0, triple.find('-'));
}
```

`src/modules/module_graph.cpp`, a new private method of `ModuleLoader` placed immediately before `find_or_add`:

```cpp
    /**
     * The file of the module at `stem` (`net/http`) in `dir`: its target file for the build's architecture
     * (`net/http.x86_64.cove`) if that exists, else `net/http.cove`, which may not exist either (spec 2.7).
     */
    fs::path module_file(const fs::path &dir, const std::string &stem) const {
        const std::string &arch = _program.target_arch;

        if (!arch.empty()) {
            fs::path target_file = (dir / (stem + "." + arch + std::string(SOURCE_EXTENSION))).lexically_normal();

            if (fs::is_regular_file(target_file)) {
                return target_file;
            }
        }

        return (dir / (stem + std::string(SOURCE_EXTENSION))).lexically_normal();
    }
```

---

## Ordered Implementation Steps

1. **Program field.** In [src/program.h](src/program.h), after the `c_header_cache` field ([line 137](src/program.h#L137)), add the `target_arch` field exactly as [Public API](#public-api) shows. Check: `grep -n 'std::string target_arch;' src/program.h` gives one line.

2. **Module search.** In [src/modules/module_graph.cpp](src/modules/module_graph.cpp):
    - Add `ModuleLoader::module_file` as [Internal Structure](#internal-structure) shows, immediately before `find_or_add` ([line 213](src/modules/module_graph.cpp#L213)).
    - In `find_or_add`, replace line 228, `std::string relative = join_path(import.path, "/") + std::string(SOURCE_EXTENSION);`, with `std::string stem = join_path(import.path, "/");`.
    - Replace line 235, `fs::path file = (_dirs[i] / relative).lexically_normal();`, with `fs::path file = module_file(_dirs[i], stem);`. The rest of the loop, the `looked` list included, stays as it is.
    - Do not change `add_entry` or `module_path_of`: entry files get no target file.
    - Check: `grep -n 'relative' src/modules/module_graph.cpp` shows only the `lexically_relative` lines of `module_path_of`.

3. **Driver.** In [src/main.cpp](src/main.cpp):
    - Add `#include <string_view>` after `#include <string>`.
    - Add the three constants after `NDEBUG_FLAG` ([line 82](src/main.cpp#L82)) and the function `target_arch` before `load`'s doc comment ([line 500](src/main.cpp#L500)), as [Internal Structure](#internal-structure) shows.
    - In `run_program`, after `program.strict_c_visibility = visibility != "transitive";` ([line 530](src/main.cpp#L530)), add `program.target_arch = target_arch(opts, project);`. It must come before `load`, which runs the pre-pass.
    - In `USAGE`, change the `--cflag` line ([line 52](src/main.cpp#L52)) to `  --cflag FLAG      extra C compiler flag; repeatable; --target=<triple> also picks target files (spec 2.7)`.
    - Check: `make` builds with clang-tidy clean. Then in a scratch project holding `source/main.cove` (`import group; int main() { return group::width(); }`), `source/group.cove` (`int width() { return 8; }`) and `source/group.x86_64.cove` (`int width() { return 16; }`), on an x86-64 host, `build/debug_checked/cove deps` prints `group (source/group.x86_64.cove)` and `build/debug_checked/cove deps --cflag --target=aarch64-linux-gnu` prints `group (source/group.cove)`.

4. **Size check.** `git diff --shortstat main -- src/` shows at most 85 insertions and at most 75 lines of net growth. If it shows more, stop and report instead of trimming comments.

5. **Project test.** Create `tests/project/test_target_files.sh` with the content of [Addendum: Test script](#addendum-test-script). Check: `make test` passes, and `tests/project/test_target_files` is among the passing names (temporarily add an `exit 1` at the script's end to see it fail, then remove it).

6. **Spec.** In [docs/spec.md](docs/spec.md):
    - Section 2's first sentence ([line 24](docs/spec.md#L24)) becomes "Each `.cove` file is one module, named by its path relative to the directory it is found in (2.6), and a target file stands in for it on its architecture (2.7)."
    - Section 2.6's first sentence ([line 152](docs/spec.md#L152)) becomes "`import a::b;` looks for `a/b.cove`, or its target file `a/b.<arch>.cove` (2.7), in these places, in order, and the first match wins:".
    - Add section `### 2.7 Target files` after 2.6's table ([line 167](docs/spec.md#L167), its last row) and before `## 3. Impl blocks and traits`, with the content of [Addendum: Spec 2.7](#addendum-spec-27).

7. **Build reference.** In [docs/build.md](docs/build.md), section "Finding modules", add after its first paragraph ([line 40](docs/build.md#L40)):

    > A module may have a target file per architecture beside its file: when the build targets x86-64, `import group;` takes `group.x86_64.cove` instead of `group.cove` from the directory where it finds either (spec 2.7). The target is the architecture of the last `--target=<triple>` or `-target <triple>` in the C flags (`[build] cflags`, the profile's `cflags`, then each `--cflag`), the first part of the triple, as clang reads it; without one it is the architecture `cove` was built for. `cove deps` shows the file each module comes from. A change of target changes the commands or the generated C, so incremental builds and the header cache follow it, and the C file names stay the same. Limits: a cross compiler that is not clang, such as `aarch64-linux-gnu-gcc` given by `--cc`, takes no `--target` flag, so `cove` picks the target files of its own architecture, as libclang reads the headers for it too.

8. **Tour.** In [docs/tour.md](docs/tour.md), section 2, add a bullet after "**Macros stay in their file.**" ([line 95](docs/tour.md#L95)):

    > - **A module can have a version per architecture.** Beside `geo.cove`, a `geo.x86_64.cove` replaces it when the build targets x86-64, so it can use that architecture's intrinsics while other targets keep `geo.cove` ([spec 2.7](spec.md#27-target-files)).

9. **Rationale.** In [docs/rationale.md](docs/rationale.md), add a section `## Target files` after `## C headers` and before `## Inlining` ([line 353](docs/rationale.md#L353)), with the content of [Addendum: Rationale section](#addendum-rationale-section). Neither of its code blocks is a whole file, so `make test` does not compile them.

10. **From C.** In [docs/from-c.md](docs/from-c.md), table "C patterns and their Cove form", add a row after the `` `#include <string.h>` alone `` row ([line 137](docs/from-c.md#L137)):

    `` | `#if defined(__x86_64__)` around SSE2 code, `#else` a portable version | `group.x86_64.cove` beside `group.cove` | [Target files](rationale.md#target-files) | ``

11. **README.** In the feature list, after the `C headers` bullet ([README.md:65](README.md#L65)):

    > - Target files: `group.x86_64.cove` replaces `group.cove` when the build targets x86-64, so a module can use one architecture's intrinsics and still build elsewhere ([why](docs/rationale.md#target-files)).

12. **CLAUDE.md and ROADMAP.md.** Make the edits [Documentation Impact](#documentation-impact) lists. Check: `make test` (its document checks) and, when `make docs` has been run once, the `site` check pass.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/program.h` |
| Modify | `src/modules/module_graph.cpp` |
| Modify | `src/main.cpp` |
| Create | `tests/project/test_target_files.sh` |
| Modify | `docs/spec.md` |
| Modify | `docs/build.md` |
| Modify | `docs/tour.md` |
| Modify | `docs/rationale.md` |
| Modify | `docs/from-c.md` |
| Modify | `README.md` |
| Modify | `CLAUDE.md` |
| Modify | `ROADMAP.md` |

**Shared with [plans/int128-types.md](plans/int128-types.md):** no file in `src/` (that plan changes `src/sema/c_headers.cpp`'s `BUILTIN_KINDS` only, not the cache key, and this plan does not touch `c_headers.cpp`). Both change `docs/spec.md` (different sections: 2 here, 3.8, 7.1 and 7.10 there), `docs/rationale.md` (a new section after `## C headers` here, after `## String literals as Str` there), `docs/from-c.md` (different rows), `README.md` (bullets three lines apart), `ROADMAP.md` (line 193 here, line 41 there) and `CLAUDE.md`. In `CLAUDE.md` both edit the single-line "Known gaps in the scaffold" paragraph and add a bullet under "Decisions already made", so that file conflicts unless one branch is rebased on the other.

---

## Expected Behaviour

All of these run in `tests/project/test_target_files.sh` ([Addendum: Test script](#addendum-test-script)), with `host` the machine's architecture (`uname -m`) and `other` the other of `x86_64` and `aarch64`. Every case is automated.

1. With `source/group.cove` (returns 8) and `source/group.<host>.cove` (returns 16), `cove run` exits with 16, and `cove deps` prints `group (source/group.<host>.cove)`.
2. `source/main.<host>.cove` beside `source/main.cove` changes nothing: `cove deps` prints `main (source/main.cove)`.
3. `cove deps --cflag --target=<other>-linux-gnu` and `cove deps --cflag -target --cflag <other>-linux-gnu` print `group (source/group.cove)`.
4. The last flag wins: `--cflag --target=<other>-linux-gnu --cflag --target=<host>-linux-gnu` picks `group.<host>.cove`. With `[build] cflags = ["--target=<other>-linux-gnu"]` in `cove.project`, `cove deps` picks `group.cove`, and adding `--cflag --target=<host>-linux-gnu` picks `group.<host>.cove`.
5. A single file reads only its `--cflag`s: `cove deps source/main.cove --cflag --target=<other>-linux-gnu` picks `group.cove`.
6. A change of target writes other C under the same names: after `cove emit --cflag --target=<other>-linux-gnu`, `build/debug/c/group.c` has `#line` directives naming `"source/group.cove"`, and `build/debug/c/cove-generated` lists the same files as before. A following `cove build` compiles no object (its C is again what the objects were compiled from), and `cove run` exits with 16.
7. Target files only: with `source/group.<other>.cove` and `source/group.<host>.cove`, the foreign target picks `group.<other>.cove`; after removing `group.<host>.cove`, `cove build` fails with "cannot find module 'group'".
8. A target file named as an entry fails: `cove emit source/group.<other>.cove --root source` fails with "is not a valid module name segment".
9. The system directory has target files too: with `COVE_HOME=home` and `home/std/text.<host>.cove` beside `home/std/text.cove`, `cove deps` of a program importing `std::text` names `home/std/text.<host>.cove`.
10. The header cache follows the target: `group.<host>.cove` imports `must.h` (`[[nodiscard]] int hint(void);`) and `group.cove` imports `plain.h` (`int hint(void);`), each calling `hint()` without using the result. `cove emit` warns that the result of `hint()` is unused, `cove emit --cflag --target=<other>-linux-gnu` does not, and `cove emit` warns again; `build/debug/c/cove-c-headers.cache` exists.

---

## Verification

- `make` (clang-tidy is an error gate) and `make test`, which runs the new project test and the document checks.
- `grep -rn 'target_arch' src/` shows the field, the function, its call in `run_program`, and its use in `module_file`, and nothing else.
- `git diff --shortstat main -- src/`: within the budget in [Overview](#overview).
- When `make docs` has been run once, `make test` also builds the site with `mkdocs build --strict`, which checks the new `#27-target-files` and `#target-files` anchors.
- Manual, on an x86-64 machine: the scratch project of step 3 builds with `build/debug_checked/cove run` and exits with 16; renaming `group.x86_64.cove` to `group.aarch64.cove` makes it exit with 8.

---

## Documentation Impact

- **`docs/spec.md`:** section 2's first sentence, 2.6's first sentence, new section 2.7 (step 6).
- **`docs/build.md`:** one paragraph in "Finding modules" (step 7).
- **`docs/tour.md`:** one bullet in section 2 (step 8).
- **`docs/rationale.md`:** new section `## Target files` (step 9).
- **`docs/from-c.md`:** one row in "C patterns and their Cove form" (step 10).
- **`README.md`:** one feature bullet (step 11).
- **Not changed:** `docs/std/`, since no std module gets a target file here; `mkdocs.yml`, since no page is added; `research/`, kept as written; `NOTES.md`, updated when the plan is merged.
- **`CLAUDE.md`:**
    - Architecture item 1, after "The pre-pass rejects a file containing a carriage return (spec 7.1).": "In each search directory a module's file is its target file `<path>.<arch>.cove` when that exists, else `<path>.cove` (`ModuleLoader::module_file`, spec 2.7), `<arch>` being `Program::target_arch`; an entry file is taken as named."
    - Item 7, after "`main()` computes `library_dirs()` before a project command changes to the project directory.": "`run_program` sets `Program::target_arch` before loading, from `target_arch`: the first part of the triple of the last `--target=<triple>` or `-target <triple>` among `[build] cflags`, the profile's `cflags` and the `--cflag`s, else `HOST_ARCH`, the architecture cove was compiled for (spec 2.7)."
    - Known gaps, at the end of the paragraph: "Target files (spec 2.7): a cross compiler other than clang, given by `--cc` or `CC` with no `--target` flag, gets the target files of cove's own architecture, and libclang reads the headers for that architecture too; a package's compile flags do not set the target; `--target=arm64-…` looks for `arm64` files, not `aarch64` ones; nothing checks that a module's target files declare what its other files do, and `make test` compiles only the host's target files, so one for another architecture is checked only when built for it."
    - Decisions already made, a bullet after the "Module search:" bullet: "Target files (spec 2.7, user decisions, 2026-11-26): Go-style files per architecture, `group.x86_64.cove` used instead of `group.cove` when the build targets x86-64; Cove and std target 64-bit platforms only for now; no C code in std, so per-architecture code is Cove with `import c` of intrinsic headers. Plan choices, not the user's and open to change: architecture names only, the target triple's first part (`x86_64`, `aarch64`), with no operating-system names or aliases; the target from the C flags' `--target=`/`-target`, else the architecture cove was compiled for, with no process asked; the target file only from the directory that holds the module's file, the first directory holding either winning; a module may have target files only; entry files (`main.cove`, test files, a file named on the command line) have none; the files' declarations are not compared."
- **`ROADMAP.md` line 193:** replace "if SIMD measures worth it, the smallest addition found is Go-style target files (`group.x86_64.cove` preferred over `group.cove` when the target matches), with accelerator modules of the same API as the alternative." with "if SIMD measures worth it, std adds target files, `group.x86_64.cove` used instead of `group.cove` when the build targets x86-64 (decided 2026-11-26, spec 2.7, `plans/implemented/target-files.md`), written in Cove with `import c` of the intrinsic headers."

---

## Potential Challenges

- **gcc rejects `--target=`.** The test passes a foreign `--target` only to `cove deps` and `cove emit`, which run no C compiler; never add it to a `build` or `run` call.
- **libclang with a foreign target.** Case 10 makes libclang parse `must.h` and `plain.h` for the other architecture. They include nothing, so no system header for that architecture is needed (checked with libclang 18 and `--target=aarch64-linux-gnu` on x86-64). If it ever fails, add `--cflag -nostdinc` to the foreign flags of that case only.
- **Other hosts.** On a host that is neither x86-64 nor aarch64, `HOST_ARCH` is empty and the test's host cases fail; Cove's CI and container images are x86-64.
- **Order in `run_program`.** `target_arch` must be set before `load`, or the pre-pass sees an empty name and picks no target file.
- **`cove deps` output.** `print_module_graph` prints `<name> (<path>)`, so the test matches `group (source/group.<arch>.cove)` as a substring of the whole output.

---

## Critical Files

- [src/modules/module_graph.cpp:213](src/modules/module_graph.cpp#L213) — `find_or_add`, the module search this plan extends (the precedent); `module_path_of` (line 96), which keeps rejecting a target file named as an entry.
- [src/main.cpp:280](src/main.cpp#L280) — `make_cc_command`, whose flag order `target_arch` follows; [src/main.cpp:522](src/main.cpp#L522) — `run_program`, where the driver sets `Program` fields before `load`.
- [src/program.h:134](src/program.h#L134) — `strict_c_visibility` and `c_header_cache`, the driver-set fields the new one sits beside.
- [src/project/project.h:17](src/project/project.h#L17) — `Profile` and `Project`, whose `cflags` `target_arch` reads.
- [tests/project/test_module_search_path.sh](tests/project/test_module_search_path.sh) and [tests/project/lib.sh](tests/project/lib.sh) — the sibling test and its helpers (`fails`, `rebuilt`).
- [docs/spec.md:150](docs/spec.md#L150) — section 2.6, which 2.7 follows.

---

## Non-Goals

- **Operating-system names, combined names and build tags** (Go's `_linux`, `//go:build`): std is POSIX only, and 64-bit only; add them when a second operating system needs different code.
- **Aliases** such as `amd64` and `arm64`: the name is the triple's first part as written.
- **Target files for entry files:** put the code that differs in a module the entry imports.
- **Checking that a module's files agree**, or building another architecture's files in `make test`: each is checked when built for its target, and `cove deps --cflag --target=…` shows which file a target picks.
- **Asking the C compiler for its target** (`cc -dumpmachine`), and cross compiling with gcc: see [^target-source].
- **A `cove` option of its own for the target:** `--cflag --target=…` is the one way, so the C compiler, libclang and the file choice cannot disagree.
- **`#if` around declarations and conditional imports:** target files replace both for the per-architecture case.
- **A std module with target files:** the hash map's plan adds the first, if SIMD measures worth it.

---

## Addendum: Spec 2.7

```markdown
### 2.7 Target files

A module may have a version for one architecture in a target file beside its file: `group.x86_64.cove` is module `group` when the build targets x86-64, in place of `group.cove`. In each directory that 2.6 searches, `import group;` takes `group.<arch>.cove` if it exists, else `group.cove`, where `<arch>` is the build's architecture, and the first directory holding either file wins.

- The architecture is the first part of the target triple that the last `--target=<triple>` or `-target <triple>` among the C flags names, as clang reads them: `--target=aarch64-linux-gnu` targets `aarch64`. Without such a flag it is the architecture `cove` was built for, `x86_64` or `aarch64`. The names are the triple's: x86-64 is `x86_64` and 64-bit Arm is `aarch64`. There are no names for operating systems.
- A target file is the whole module: it has its own imports, and nothing of `group.cove` is read when it is used. Both files should declare the same names with the same types, which the compiler does not check. Generated C, diagnostics and `cove deps` name the file that was read.
- A target file is never a module of its own: `group.x86_64` is not a valid module name, so no import names it, and naming it as an entry file is an error. An entry file, such as a project's `source/main.cove`, a file named on the command line or a test file (7.8), is used as named, with no target file.
- A module may have target files only: `simd.x86_64.cove` alone is module `simd` on x86-64, and on any other target `import simd;` cannot find the module.

| Files | Target | Module `group` is |
|---|---|---|
| `source/group.cove`, `source/group.x86_64.cove` | `x86_64` | `source/group.x86_64.cove` |
| `source/group.cove`, `source/group.x86_64.cove` | `aarch64` | `source/group.cove` |
| `source/group.x86_64.cove` only | `aarch64` | error: cannot find module |
| `source/group.cove`, `lib/group.x86_64.cove` with `lib` on `COVE_PATH` | `x86_64` | `source/group.cove`: the source root comes first |
```

---

## Addendum: Rationale section

````markdown
## Target files

A module can have a version per architecture: `group.x86_64.cove` replaces `group.cove` when the build targets x86-64. Rules: [spec 2.7](spec.md#27-target-files).

```cove
// group.x86_64.cove, used instead of group.cove when the target is x86-64
import c "emmintrin.h";
import c "stdint.h";

int match(const uint8_t *ctrl, uint8_t h2) {
    __m128i group = _mm_loadu_si128((const __m128i *)ctrl);
    return _mm_movemask_epi8(_mm_cmpeq_epi8(group, _mm_set1_epi8((char)h2)));
}
```
```c
// generated C, abridged: group.c, from group.x86_64.cove on x86-64
int group__match(const uint8_t *ctrl, uint8_t h2) {
    __m128i group = _mm_loadu_si128((const __m128i *)ctrl);
    return _mm_movemask_epi8(_mm_cmpeq_epi8(group, _mm_set1_epi8((char)h2)));
}
```

**Why.** Code that uses one architecture's instructions, such as SSE2 intrinsics, must not reach the compiler on another. C hides it with `#if defined(__x86_64__)`, but Cove reads declarations before the preprocessor runs, so `#if` cannot hide them from Cove, and an `import c` line cannot be conditional. A file per architecture keeps each version plain Cove with its own imports, and the choice happens where Cove already chooses files: when it looks a module up. Go chooses files the same way (`match_amd64.go`). The target is the one the C flags give with `--target`, which the C compiler and the header reader see too, so all three agree.

**Cost.** None at run time: the other files are not read. In the build, one more file test per module and search directory, and no process.

**Not chosen.**

- `#if` around declarations: Cove would have to run the preprocessor before it parses, and a file would hold several versions of a function.
- Conditional imports: the code that uses the header would still need hiding.
- Asking the C compiler for its target (`cc -dumpmachine`): a process on every build, and the header reader would still follow only the flags.
- Names for operating systems: std supports POSIX systems only for now.
````

---

## Addendum: Test script

`tests/project/test_target_files.sh`:

```sh
# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# Target files (spec 2.7). The host's architecture picks its files by default. Another one is reached only through a
# --target flag, and only by commands that run no C compiler (deps, emit), since gcc rejects the flag.
host=$(uname -m)
other=$([ "$host" = x86_64 ] && echo aarch64 || echo x86_64)
foreign=(--cflag "--target=$other-linux-gnu")

# exits CODE CMD...: CMD must exit with status CODE.
exits() {
    local code=$1 status=0
    shift
    "$@" >/dev/null || status=$?

    if [ "$status" -ne "$code" ]; then
        echo "expected $* to exit with $code, got $status" >&2
        return 1
    fi
}

printf 'int width() { return 8; }\n' >source/group.cove
printf 'int width() { return 16; }\n' >"source/group.$host.cove"
printf 'import group;\n\nint main() { return group::width(); }\n' >source/main.cove
printf 'int main() { return 3; }\n' >"source/main.$host.cove"

# The host's target file replaces group.cove; an entry file has no target file.
exits 16 "$COVE" run
deps=$("$COVE" deps)
[[ $deps == *"group (source/group.$host.cove)"* && $deps == *"main (source/main.cove)"* ]]

# A --target flag picks another architecture, in either spelling; the last flag wins, the command line's after the
# project's.
[[ $("$COVE" deps "${foreign[@]}") == *"group (source/group.cove)"* ]]
[[ $("$COVE" deps --cflag -target --cflag "$other-linux-gnu") == *"group (source/group.cove)"* ]]
[[ $("$COVE" deps "${foreign[@]}" --cflag "--target=$host-linux-gnu") == *"group (source/group.$host.cove)"* ]]
cp cove.project cove.project.saved
printf '[build]\ncflags = ["--target=%s-linux-gnu"]\n' "$other" >>cove.project
[[ $("$COVE" deps) == *"group (source/group.cove)"* ]]
[[ $("$COVE" deps --cflag "--target=$host-linux-gnu") == *"group (source/group.$host.cove)"* ]]
mv cove.project.saved cove.project

# A single file has only its --cflags.
[[ $("$COVE" deps source/main.cove "${foreign[@]}") == *"group (source/group.cove)"* ]]

# A change of target writes other C under the same names, and changing back compiles nothing.
generated=$(cat build/debug/c/cove-generated)
"$COVE" emit "${foreign[@]}"
grep -q '"source/group.cove"' build/debug/c/group.c
test "$(cat build/debug/c/cove-generated)" = "$generated"
test -z "$(rebuilt "$COVE" build)"
exits 16 "$COVE" run

# A module may have target files only, and is then missing on other targets.
mv source/group.cove "source/group.$other.cove"
[[ $("$COVE" deps "${foreign[@]}") == *"group (source/group.$other.cove)"* ]]
rm "source/group.$host.cove"
fails "cannot find module 'group'" "$COVE" build
fails "is not a valid module name segment" "$COVE" emit "source/group.$other.cove" --root source

# The system directory's modules have target files too.
printf 'import std::text;\n\nint main() {\n    text::hello();\n\n    return 0;\n}\n' >source/main.cove
cp home/std/text.cove "home/std/text.$host.cove"
[[ $(COVE_HOME=home "$COVE" deps) == *"home/std/text.$host.cove"* ]]

# The header cache follows the target: each file reads its own header, and only must.h's hint must be used.
rm "source/group.$other.cove"
printf '[[nodiscard]] int hint(void);\n' >source/must.h
printf 'int hint(void);\n' >source/plain.h
printf 'import c "plain.h";\n\nint width() { hint(); return 8; }\n' >source/group.cove
printf 'import c "must.h";\n\nint width() { hint(); return 16; }\n' >"source/group.$host.cove"
printf 'import group;\n\nint main() { return group::width(); }\n' >source/main.cove

# warns CMD...: CMD must succeed; print yes if it warns that the result of hint() is unused, else no.
warns() {
    local err
    err=$("$@" 2>&1 >/dev/null) || return 1
    [[ $err == *"result of 'hint()' is unused"* ]] && echo yes || echo no
}

test "$(warns "$COVE" emit)" = yes
test "$(warns "$COVE" emit "${foreign[@]}")" = no
test "$(warns "$COVE" emit)" = yes
test -s build/debug/c/cove-c-headers.cache
```

---

## Addendum: Size estimate

| File | Lines in all | Code lines | What |
|---|---|---|---|
| `src/main.cpp` | 46 | 26 | `#include <string_view>`; `HOST_ARCH` with its `#if` (10 with the doc comment); `TARGET_FLAG` and `LEGACY_TARGET_FLAG` (5); `target_arch` (29, of which 10 are its doc comment and 6 blank); the call in `run_program` (1); the `USAGE` line changes in place |
| `src/modules/module_graph.cpp` | 17 | 11 | `module_file` (16 with its doc comment); `find_or_add` changes two lines in place and adds none |
| `src/program.h` | 3 | 1 | the field, its doc comment and a blank line |
| **Total** | **66** | **38** | |

---

## Implementation Notes

- **CLAUDE.md's decision bullet.** The plan's text called the six plan choices "Plan choices, not the user's and open to change". The user approved them as written on 2026-11-26, before implementation, so the bullet says "The plan's choices, which the user approved as written (2026-11-26)" instead; the list of choices is the plan's.
- **Shared user flags (audit advisory, fixed at the user's request).** The plan's `target_arch` repeated `make_cc_command`'s order of the user's C flags and was the third copy of the profile choice `opts.release ? … : …`. Now `selected_profile` is the one profile choice (used by `build_project`, `test_project` and `run_program`) and `user_cflags` the one order (`[build] cflags`, the profile's, then each `--cflag`), used by `make_cc_command` for the compile command and by `run_program` for `target_arch`, which takes the flag list instead of `opts` and the project. Invariant: the flags that pick the target file are exactly the user flags the C compiler and libclang get, in their order; the readers are `make_cc_command` (compile command, and through `generate_c` libclang's flags) and `target_arch`. A single file still passes only its `--cflag`s, as `build` passes an empty project and profile to `make_cc_command`. To pay for the helpers within the budget, `HOST_ARCH`'s doc comment became one line.
- **Other advisories fixed.** `docs/build.md`'s `--cflag` row mentions `--target` as `cove help` does; CLAUDE.md's gap names a target given inside `--cc` or `CC`, which neither `target_arch` nor libclang sees; the test also covers `-target` in `[build] cflags`, a profile's `cflags` coming after `[build] cflags`, `--release` selecting the release profile's, and spec 2.7's row where a target file on `COVE_PATH` loses to the source root's file (the release and order checks were seen to fail with the profile choice or the order broken); `warns NAME CMD…` moved to `tests/project/lib.sh`, shared with `test_c_header_cache.sh`.
- **Size.** Against the start point `feature/int128-types` (`git diff --shortstat d242498 -- src/`): 82 insertions and 9 deletions, 73 lines of net growth; 50 code lines added and 9 removed, 41 of net growth; within the budget of 85, 75 and 45. Measured against `main`, the diff also holds the int128-types branch's `src/` changes.

---

## Notes

[^caches]: What already follows a change of target. Incremental builds compare the content of each object's inputs and the commands ([src/backend/cc.cpp:104](src/backend/cc.cpp#L104), [src/backend/cc.cpp:210](src/backend/cc.cpp#L210)): another target file gives other C, and a `--target` flag changes the commands, so the right objects are compiled again. `remove_stale_files` works on generated file names, which come from the module's name and not from its file, so a change of target removes nothing and leaves nothing behind. The C header cache's key holds libclang's flags (a `--target` flag among them) and each module's list of headers ([src/sema/c_headers.cpp:763](src/sema/c_headers.cpp#L763)), and what it caches is the result of parsing those headers with those flags, which does not depend on which `.cove` file named them. So `src/sema/c_headers.cpp` needs no change.

[^no-api-check]: Comparing the files would mean parsing and collecting every target file of every module, including files for architectures the build does not target, whose `import c` headers may not parse for this target at all (`arm_neon.h` stops with `#error` on x86-64). The C compiler reports a mismatch when a module that uses the module is built for the target whose file differs.

[^entries]: An entry is found by path, not by import, in `add_entry` ([src/modules/module_graph.cpp:80](src/modules/module_graph.cpp#L80)), so giving entries target files would need a second lookup there, and for test files a rule on how `map_test.x86_64.cove` relates to `map_test.cove` and to `find_test_files`, which matches names ending in `_test.cove` ([src/project/test_runner.cpp:32](src/project/test_runner.cpp#L32)) and so finds no target file today. An imported module covers every case.

[^looked-for]: Listing the target file paths too would double the length of every "cannot find module" message, including the ones for a mistyped import, and would change the exact text `tests/project/test_module_search_path.sh` checks. The spec states that a module with target files only is missing on other targets.

[^names]: Go has both architecture and operating-system names because it builds for many systems. Std is POSIX only and Cove targets 64-bit platforms only (user decision, 2026-11-26), so the hash map's SSE2 and Neon files, the use that motivates the feature, need only `x86_64` and `aarch64`. The triple's own spelling is what `--target` takes and what `gcc -dumpmachine` prints on Linux, so the name in the file is the name in the flag. Aliases would need a table, and `arm64` is the spelling only on macOS, which Cove does not support yet (the default system directory needs `/proc/self/exe`).

[^target-source]: The brief proposed asking the C compiler, by `$CC -dumpmachine` or by the predefined macros libclang sees. `cc -dumpmachine` takes about 1 ms, but it is a process on every build, `cove deps` included, and with a cross gcc it would pick `aarch64` files while libclang, which runs inside `cove` and follows only the flags, still reads every header for the host: an `arm_neon.h` import would then fail in libclang. Reading the predefined macros through libclang needs a parse before the import pre-pass, which the header cache exists to avoid, and the cflags of packages are not known until the pre-pass has run. Reading `--target` from the flags costs nothing, agrees with libclang by construction, and agrees with the C compiler whenever that compiler is clang, the one C compiler that cross-compiles by a flag. A cross gcc is a gap the build reference states; making it work would also need `--target=<its triple>` passed to libclang, which is a cross-compiling feature of its own.
