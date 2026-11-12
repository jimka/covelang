---
depends-on: [project-mode]
touches-shared: [src/main.cpp, src/backend/cc.h, src/backend/cc.cpp, src/support/source.cpp, docs/build.md, CLAUDE.md]
---

# Incremental Builds — Implementation Plan

## Overview

A project build (`cove`, `cove build`, `cove run` in project mode) compiles each module's generated `.c` into its own object, `build/<profile>/obj/<module>.o`, with up to `-j N` compiler processes at once (default: the number of cores), then links. An object is compiled only when it is missing or older than a file it was built from, as listed in the C compiler's `-MD` dependency file. A stamp file holding the compile and link commands makes a change of compiler or flags rebuild every object. The Cove frontend still processes the whole program every time; only the C step is incremental.

The new code is `compile_incrementally` in [src/backend/cc.cpp](src/backend/cc.cpp), next to `run_process` and project-mode's `compile_and_link`. `run_project` in [src/main.cpp](src/main.cpp) calls it instead of `compile_and_link`. `write_file` ([src/support/source.cpp](src/support/source.cpp), moved there by project-mode) skips writing when the content is unchanged, so generated files keep their timestamps. Single-file mode keeps its one compiler call.

**Budget: about 270 lines of `src`** (counted with `wc -l`, comments included). If the implementation passes ~330, stop and re-think.

| File | Lines |
|---|---|
| `src/backend/cc.cpp` (process split, parallel runner, staleness, stamp, link) | +~210 |
| `src/backend/cc.h` (`compile_incrementally`) | +~15 |
| `src/support/source.cpp` (skip unchanged content) | +~5 |
| `src/main.cpp` (`-j N`, call site, usage line) | +~25 |

---

## Architecture Decisions

### Generated files are written only when their content changes

`write_file` reads the existing file with `load_source` and returns true without writing when the text is identical. Before this change every emit rewrote every file ([src/backend/emit_c.cpp:556](src/backend/emit_c.cpp#L556)), which would make every object look stale.[^write-unchanged]

### An object is stale by timestamps

`obj/<m>.o` is compiled when any row below holds; otherwise it is kept.[^timestamps]

| State | Compile `main.o`? |
|---|---|
| `obj/main.o` missing | yes |
| `obj/main.d` missing or unreadable | yes |
| a file listed in `obj/main.d` is missing | yes |
| a file listed in `obj/main.d` is newer than `obj/main.o` | yes |
| `obj/command` differs from the current commands | yes, every object |
| none of these | no |

The `.d` file is read by taking the text after the first `:` and splitting it on whitespace, dropping lone `\` tokens:

```
obj/main.o: c/main.c /usr/include/stdc-predef.h c/a.h \
 /usr/include/stdio.h
```

gives `c/main.c`, `/usr/include/stdc-predef.h`, `c/a.h`, `/usr/include/stdio.h`. Paths with spaces are not supported.

### One stamp file per profile holds the commands

`build/<profile>/obj/command` holds two lines: the compiler words plus `CcCommand::cflags`, and the compiler words plus `CcCommand::ldflags`, each joined with single spaces. When the file's text differs from the current text, every object is compiled. The stamp is written after every compile succeeds, before the link.[^stamp]

```
cc -std=c2x -I build/debug/c -I source -Wall -g -O0
cc -lm
```

### The executable is linked when it is missing or older than an object

The link runs when `exe` is missing or any object is newer than it, so a failed link is retried on the next build even when nothing recompiles.[^link-rule]

Commands, with `cmd` the project's `CcCommand` from project-mode:

```
compile: <cmd.cc> <cmd.cflags> -c build/debug/c/net__greet.c -o build/debug/obj/net__greet.o -MD -MF build/debug/obj/net__greet.d
link:    <cmd.cc> build/debug/obj/main.o build/debug/obj/net__greet.o -o build/debug/app <cmd.ldflags>
```

The object name is the `.c` file's stem, so `net::greet` gives `net__greet.o`.

### Compiles run in parallel through a fork/waitpid loop

`run_process` ([src/backend/cc.cpp:39](src/backend/cc.cpp#L39)) is split into a private `start_process(argv, output)` (fork and exec, returns the pid or -1) and `exit_status(wait_status)`; `run_process` becomes start, `waitpid`, convert. A private `run_parallel(jobs, max_running)` starts compiles until `max_running` are running, then `waitpid(-1, …)` for any one to finish. Each compile's stdout and stderr go to `obj/<m>.log`. When a compile finishes, its log is printed to stderr if not empty and deleted, so warnings and errors from parallel compiles never interleave. After the first failure no new compile starts; the running ones are waited for, and then `compile_incrementally` reports `C compiler '<cc>' failed` and returns false without linking.[^parallel]

### `-j N` sets the number of compiles

`-j N` takes a separate value (`-j 4`, not `-j4`) and is parsed in `take_option_value` ([src/main.cpp:59](src/main.cpp#L59)) with `std::from_chars`. A value that is not a whole number of at least 1 fails with `'-j' needs a positive number, not '<value>'`, then usage, exit 2. Without `-j`, the count is `std::thread::hardware_concurrency()`, or 1 when that returns 0. Single-file mode accepts and ignores `-j`.

---

## Public API

```cpp
// src/backend/cc.h (addition)
/**
 * Compile each of `c_files` into `obj_dir/<stem>.o` when it is out of date, at most `jobs` at once (0: one per core),
 * then link `exe` if it is missing or older than an object. Reports "C compiler '<cc>' failed" on failure.
 *
 * @returns false if a compile or the link failed, or a file could not be written.
 */
bool compile_incrementally(const CcCommand &cmd, const std::vector<std::string> &c_files, const std::string &obj_dir,
                           const std::string &exe, int jobs);
```

`Options` in main.cpp gains `int jobs = 0;`.

---

## Internal Structure

```cpp
// cc.cpp, anonymous namespace; outline only
struct CompileJob { std::vector<std::string> argv; std::string log; };

std::vector<std::string> depfile_inputs(const std::string &text);         // the .d rule above
bool object_is_stale(const fs::path &object, const fs::path &depfile);    // the staleness table, rows 1–4
bool needs_link(const std::string &exe, const std::vector<fs::path> &objects);
bool run_parallel(const std::vector<CompileJob> &jobs, int max_running);  // prints logs; false if any failed
std::string command_stamp(const CcCommand &cmd);

bool compile_incrementally(cmd, c_files, obj_dir, exe, jobs) {
    create_directories(obj_dir)                       // "cannot create '<dir>': <msg>" on failure
    stamp = command_stamp(cmd); changed = load_source(obj_dir/"command") text != stamp
    for each c file: object = obj_dir/(stem + ".o"); collect it;
        if (changed || object_is_stale(object, obj_dir/(stem + ".d"))) add CompileJob {compile argv, obj_dir/(stem + ".log")}
    if (!run_parallel(jobs_to_run, jobs or cores)) report, return false
    if (changed && !write_file(obj_dir/"command", stamp)) return false
    if (!needs_link(exe, objects)) return true
    link with run_process; report on failure
}
```

Timestamps come from `fs::last_write_time` with an `error_code`; an error counts as missing.

---

## Ordered Implementation Steps

1. **Tests first.** Add `tests/project/test_incremental.sh` with the cases in [Expected Behaviour](#expected-behaviour). It fails until step 5.
2. **`write_file`.** In `src/support/source.cpp`, return true early when `load_source(path)` succeeds and its `text` equals `text`. Check: `make test` passes.
3. **Process split.** In `cc.cpp`, extract `start_process` and `exit_status` from `run_process`; behaviour unchanged. Check: `make test` passes.
4. **Incremental compile.** Add `depfile_inputs`, `object_is_stale`, `needs_link`, `run_parallel`, `command_stamp`, and `compile_incrementally` to `cc.cpp`, and declare `compile_incrementally` in `cc.h`.
5. **Driver.** In `src/main.cpp`: add `-j` to the options that take a value and to `USAGE` (`-j N  compile N C files at once in a project (default: one per core)`); in `run_project`, call `compile_incrementally(cmd, c_files, out + "/obj", exe, opts.jobs)` instead of `compile_and_link`. Check: `make test` passes, including `test_incremental`.
6. **Docs.** See [Documentation Impact](#documentation-impact).

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/backend/cc.h`, `src/backend/cc.cpp`, `src/support/source.cpp`, `src/main.cpp` |
| Create | `tests/project/test_incremental.sh` |
| Modify | `docs/build.md`, `CLAUDE.md` |

---

## Expected Behaviour

T = automated in `tests/project/test_incremental.sh` (fixture from project-mode), M = manual. "Rebuilt" means `find build/debug/obj -name '*.o' -newer marker` lists it, where `touch marker` ran right before the command under test.

1. T After `cove build`, `build/debug/obj/` holds `main.o`, `main.d`, `net__greet.o`, `net__greet.d` and `command`, and no `.log` files.
2. T A second `cove build` rebuilds nothing; `build/debug/app` and `build/debug/c/main.c` are not newer than `marker`.
3. T Changing the message in `source/net/greet.cove` rebuilds only `net__greet.o`; `cove run` prints the new message.
4. T `cove build --cflag -DX` rebuilds both objects; a following plain `cove build` rebuilds both again.
5. T Adding `libs = ["m"]` under `[build]` rebuilds both objects.
6. T Deleting `build/debug/app` relinks it and rebuilds nothing.
7. T Deleting `build/debug/obj/main.d` rebuilds only `main.o`.
8. T `cove build --release` creates `build/release/obj/`; `build/debug/obj/` is not touched.
9. T A line `#error broken` in `source/net/greet.cove`, with `build/debug/app` deleted first: `cove build` fails, stderr contains `broken` and `C compiler 'cc' failed`, and `build/debug/app` does not exist. Removing the line makes `cove build` succeed.
10. T With `[build] cflags = ["-Wall"]` and an unused local variable in `hello`, `cove build` succeeds and stderr contains `unused`.
11. T `cove build -j 1` succeeds; `cove build -j 0` and `cove build -j x` fail with `'-j' needs a positive number`, exit 2.
12. T Single-file mode is unchanged: every existing category passes, and `cove build x.cove` creates no `obj/`.
13. M On a program with many modules (copy `tests/run/tour` into a project's `source/`), a clean build runs several `cc` processes at once (`ps` or `time`), and editing one module recompiles one object.

---

## Verification

- `make` (clang-tidy gate) and `make test`.
- `git diff --stat <project-mode merge> -- src`: within the budget.
- Manual case 13.

---

## Documentation Impact

- **`docs/build.md`:** add "Incremental builds": the `obj/` layout, the staleness rule (timestamps and `.d` files), the `command` stamp, `-j N`, and the limits (paths with spaces in dependencies; a filesystem with coarse timestamps may miss an edit made in the same second as the previous build; `cove clean` forces a full build).
- **`CLAUDE.md`:** in architecture item 5, after "then invoke a C compiler": "(in a project, one object per module, compiled in parallel and only when out of date, `src/backend/cc.cpp`)". The CLI line under "Building and testing" gains `[-j N]`.

---

## Potential Challenges

- `waitpid(-1, …)` reaps any child: `run_parallel` is the only code with children running at that point, so this is safe; keep it that way.
- Tests rely on sub-second file timestamps, which ext4 and tmpfs provide; `touch marker` must run after the previous build has fully finished.
- `cove_types.h` is included by every `.c`, so changing any type rebuilds every object. This is correct and expected.

---

## Critical Files

- [src/backend/cc.cpp](src/backend/cc.cpp): `run_process`, and project-mode's `compile_and_link` and output redirect.
- [src/support/source.cpp](src/support/source.cpp): `load_source`, and project-mode's `write_file`.
- [src/main.cpp](src/main.cpp): `take_option_value`, `parse_options`, project-mode's `run_project`.
- `plans/project-mode.md`: `CcCommand` and the test harness.

---

## Non-Goals

- Content hashing, per-object build records, a compiler-version probe, `--explain`: timestamps and one stamp file are enough.
- Removing objects and generated files of deleted modules: they are never linked; `cove clean` removes them.
- Incremental frontend work: the frontend is fast enough to run in full.
- Incremental single-file builds: `cove run x.cove` builds in a temporary directory.
- Progress output (`compiling …` lines).

---

## Notes

[^write-unchanged]: Without this, every `.c` and `.h` gets a fresh timestamp on every build, so every object is older than its inputs and nothing is ever skipped. Comparing with the existing file costs one read per generated file, far less than one C compile.

[^timestamps]: This is make's rule, with the dependency list taken from the compiler (`-MD`), so headers from `import c` and the generated headers are covered without cove knowing what each `.c` includes. The discarded implementation used content hashes of every input stored in per-object records, which made it ~1,100 lines; the user chose timestamps.

[^stamp]: The `.d` files cannot notice a changed flag or compiler, because flags are not files. One file per profile with the full command lines catches both. A link-flag change also rebuilds every object; that is rarer than a compile-flag change and keeps the stamp to one comparison. Writing the stamp only after all compiles succeed means an interrupted build with new flags rebuilds everything again next time instead of keeping objects built with the old flags.

[^link-rule]: Linking only when an object was compiled in this run would leave a stale executable after a failed link, because the next build compiles nothing. Comparing timestamps covers that case and the case of a deleted executable with no extra state.

[^parallel]: Redirecting to a log file needs no polling loop, unlike a pipe, which could fill up and block the compiler while cove waits for another child. Project-mode already added the output-file parameter to `run_process` for `cove init`'s git probe, so `start_process` reuses it.

---

## Implementation Notes

- **Budget restated.** The plan's "~270 lines, comments included" was mis-estimated, because this repo's conventions (a doc comment on every function, blank lines around multi-line statements and before returns) add about 50%. By the user's decision the budget is about 270 lines of actual code, about 400 lines total by `git diff --shortstat feature/project-mode -- src`, with a stop-and-report point at about 470. The result is +242/−24 lines of `src`, 157 of the added lines code, so there was no overrun.
- **`depfile_inputs` is folded into `object_is_stale`.** Reading the `.d` file is three lines with `split_command`, so it lives in the one function that uses it. A `.d` file with no `:` counts as unreadable, so the object is compiled.
- **The link reuses `compile_and_link`** with a `CcCommand` whose `cflags` are empty, which gives exactly the link command in the plan and its failure report without a second copy.
- **The call site is `build_project`**, not `run_project`: project-mode split the project command into `run_project` (find the project, `clean`) and `build_project` (the stages), and the compile call lives in the latter.
- **Manual case 13** was run on `tests/run/tour` copied into a project: `strace` showed the three compiles started before the first `wait4` returned, and editing one function body in `geo.cove` recompiled only `geo.o`. Adding a function to `geo.cove` recompiles every module that includes `geo.h`, as expected.
- **Advisories fixed after the audit.** The `.d` reader stops at the first `header:` rule, so `-MP` in the user's flags no longer forces full rebuilds. `run_parallel` prints identical output from consecutive compiles once (a missing compiler no longer prints its error N times), retries an interrupted `waitpid`, and returns a status so a failed fork is reported as "failed to start". `join_words` gave way to the existing `join_path`, and the job collection moved out of `compile_incrementally` into `stale_compiles`.
- **The stamp is removed before compiling with changed commands**, not only written after they succeed. The plan's `[^stamp]` footnote assumed the next build repeats the new flags; when it goes back to the old ones, an object compiled with the new flags before a failure matched the old stamp and was kept. With no stamp, any next build compiles everything. The audit found this; `test_incremental.sh` covers it.
