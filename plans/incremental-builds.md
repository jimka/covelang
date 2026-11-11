---
depends-on: [project-mode]
touches-shared: [src/main.cpp, src/options.h, src/options.cpp, src/backend/cc.h, src/backend/cc.cpp, src/backend/emit_c.h, src/backend/emit_c.cpp, src/support/process.h, src/support/process.cpp, src/support/source.h, src/support/source.cpp, src/project/project.h, src/project/project.cpp, tests/run.sh, docs/build.md, CLAUDE.md]
---

# Incremental, Parallel C Compilation — Implementation Plan

## Overview

After `plans/project-mode.md` is implemented, every build ends in one call, `compile_and_link` in `src/backend/cc.cpp`, which runs the C compiler once over all generated `.c` files. On a 51-module, 15k-line program that call takes 2.3 s (7.1 s at `-O2`), while the Cove frontend takes 0.15 s. One compiler process per file with 8 running at once takes 0.36 s, and recompiling one changed module and relinking takes 0.07 s.

This plan replaces the body of `compile_and_link`. Each module's `.c` compiles to its own object, `build/<profile>/obj/<module>.o`, with up to `-j N` compiler processes at once, then one link step makes the executable. An object is compiled again only when something it was built from changed: its `.c`, every header the C compiler read for it (found through `-MD` dependency files), the compile command, or the compiler itself. A small *build record* next to each object stores the content hashes of those inputs. The link runs only when an object, the link command or the compiler changed. Generated C files are written only when their content changed, and in project mode files of deleted modules are removed from `build/<profile>/c/` and `build/<profile>/obj/`. A new `--explain` option prints one line per object and for the executable saying why it is rebuilt or kept, which is what the tests check.

New code: `run_parallel` in `src/support/process.cpp` (the process runner), `src/backend/build_record.{h,cpp}` (records, hashes, dependency-file parsing, the up-to-date check), and three file helpers in `src/support/source.cpp`. The `tests/project/` harness from project-mode gains two line forms, `$ shell command` and `!cove command`. `docs/build.md` gains a section on incremental builds.

Line numbers below refer to `main` at commit 550afa8. Symbols that project-mode moves are named by their new home, for example `run_process` in `src/support/process.cpp` (today [src/backend/cc.cpp:20](src/backend/cc.cpp#L20)) and `write_file` in `src/support/source.cpp` (today [src/backend/emit_c.cpp:541](src/backend/emit_c.cpp#L541)).

---

## Architecture Decisions

### The work happens inside project-mode's `compile_and_link`

Both modes keep calling `compile_and_link` from `build` in `src/main.cpp`. The function's arguments are bundled into a new struct `CcBuild`, and its body becomes: make the object directory, remove stale objects (project mode only), ask the compiler for its version, decide which objects are out of date, compile those in parallel, then link if needed.[^seam] Processes start only through `src/support/process.cpp`, following `run_process`. Errors are reported with `error_general`, and the C compiler failure message keeps today's form `C compiler '<command>' failed…` from [src/main.cpp:162](src/main.cpp#L162).

### Compile and link command lines

Each object gets its own compile command. The link gets the profile's `cflags` too, so flags such as `-fsanitize=address` or `-pthread` reach both steps.[^link-cflags] Only the compile gets `-std=c2x` and the `-I` flags.

```
compile: <cc words> -std=c2x -I <c dir> -I <source root> <cflags…> -MD -MF <obj dir>/<m>.d -c <c dir>/<m>.c -o <obj dir>/<m>.o
link:    <cc words> <cflags…> <obj dir>/<m1>.o <obj dir>/<m2>.o … -o <exe> <ldflags…> -l<lib> …
```

`<cflags…>` is the full list project-mode builds: `[build] cflags`, then the profile's `cflags`, then each `--cflag`. Objects are listed in emit order (the order of `program.modules`, which is the `modules:` order `cove deps` prints). For project-mode's worked example (`[build] cflags = ["-Wall"]`, debug profile, `--cflag -DX`, modules `main` and `net::greet`, project `app`):

```
cc -std=c2x -I build/debug/c -I source -Wall -g -DX -MD -MF build/debug/obj/main.d -c build/debug/c/main.c -o build/debug/obj/main.o
cc -std=c2x -I build/debug/c -I source -Wall -g -DX -MD -MF build/debug/obj/net__greet.d -c build/debug/c/net__greet.c -o build/debug/obj/net__greet.o
cc -Wall -g -DX build/debug/obj/main.o build/debug/obj/net__greet.o -o build/debug/app -lm
```

The C compiler must accept `-c`, `-o`, `-MD` and `-MF`. gcc, clang and tcc do.

### An object is up to date when its build record still matches

A build record is a text file written after a successful compile or link. It holds a *toolchain hash* (see the next decision), the exact command, and the content hash of every input. For an object the inputs are the files listed in the compiler's `-MD` dependency file, system headers included. For the executable the inputs are the objects.[^hash-not-mtime][^md-not-mmd] Hashes are 64-bit FNV-1a over the file's bytes, and each file is hashed at most once per build.[^fnv]

The check runs in this order, and the first check that fails gives the reason:

| # | Check | Reason printed by `--explain` |
|---|---|---|
| 1 | the output (object or executable) does not exist | `output missing` |
| 2 | the record does not exist, cannot be read, or its first line is not `cove build record 1` | `no build record` |
| 3 | the recorded toolchain hash differs from this build's | `C compiler changed` |
| 4 | the recorded command differs from this build's, argument by argument | `command changed` |
| 5 | an input's current hash differs from the recorded one, or the input cannot be read | `'<path>' changed`, for the first such input in record order |
| — | none of the above | up to date |

| Situation | Reason |
|---|---|
| object deleted and flags changed | `output missing` (check 1 comes first) |
| compiler upgraded and `--cflag` added | `C compiler changed` |
| `--cflag` added and `main.cove` edited | `command changed` |
| `main.c` and `cove_types.h` both changed | `'build/debug/c/main.c' changed` (the `.c` is the first input in the record) |
| `touch source/main.cove`, nothing else | up to date (the regenerated C is identical) |

Step 5 hashes every recorded input, not only those up to the first difference, so their hashes are taken before the compile starts.[^race]

### The toolchain hash comes from `<cc> --version`

Once per build, before any compile, `compile_and_link` runs `<cc words> --version` with its output captured. The toolchain hash is `content_hash` of the exit status in decimal, a newline, and the captured output. A compiler upgrade therefore rebuilds everything, even when the command text is unchanged.[^toolchain] If the probe's status is `EXEC_FAILED_STATUS` (127) or negative, cove prints the captured output to stderr, reports `C compiler '<command>' failed to start`, and the build fails before any compile. Any other status, including a non-zero one from a compiler that does not know `--version`, is just part of the hash.

### One record file per output, in a line format

The object `build/debug/obj/net__greet.o` has the record `build/debug/obj/net__greet.rec`. The executable's record is `<obj dir>/cove-link.rec`, a name no module can produce because module file names never contain `-`.[^record-files] The format, one item per line:

```
cove build record 1
toolchain 5c1d0e7f3a9b2c44
arg cc
arg -std=c2x
arg -I
arg build/debug/c
arg -I
arg source
arg -g
arg -MD
arg -MF
arg build/debug/obj/main.d
arg -c
arg build/debug/c/main.c
arg -o
arg build/debug/obj/main.o
input 9a0f3b2c1d4e5f60 build/debug/c/main.c
input 0b1c2d3e4f5a6b7c /usr/include/stdc-predef.h
input 77e1a0c9d2b3f415 build/debug/c/main.h
input 2f4e6a8c0b1d3e5f build/debug/c/cove_types.h
```

- `toolchain` and `input` hashes are exactly 16 lowercase hexadecimal digits.
- `arg` is followed by one space and the argument, to the end of the line; `input` by the hash, one space, and the path to the end of the line. Arguments and paths may contain spaces.
- A line with any other tag, a missing `toolchain` line, or a malformed hash makes the whole record unreadable (check 2).
- If any argument or path contains a newline, no record is written, so that output is rebuilt every time.

### Compiler processes run through `run_parallel`, with output captured whole

`run_parallel(commands, max_running, on_finished)` in `src/support/process.cpp` starts commands in order, keeps at most `max_running` alive, and calls `on_finished(index, result)` in the parent each time one ends. Each child's stdout and stderr go to its own temporary file from `std::tmpfile()`. When the child ends, the file is read back and handed to `on_finished` in one piece, which prints it to stderr with a single `fwrite`. Output of parallel compiles therefore never interleaves.[^capture-file] Outputs appear in the order the jobs finish, as in ninja.[^completion-order] The callback is a `std::function`, which is new to this codebase.[^callback] `run_process` stays as it is and shares its exec and status-decoding code with `run_parallel`.

### On the first failed compile, no new compiles start

When a compile fails, the callback prints the job's output, deletes its object and dependency file, reports `C compiler '<command>' failed on '<c file>'` (or `failed to start on` for a negative status), and returns false. `run_parallel` then starts nothing new but waits for every running job and still reports each one. Jobs that succeed write their records, so the next build does not redo them. The link does not run, and the build exits 1.[^stop-first]

Before each compile starts, its old record is deleted. If cove is interrupted mid-build, that object therefore reads as `no build record` or `output missing` next time.

### Generated files are written only when their content changed

`emit_program` writes through a new `write_file_if_changed`, which reads the existing file and skips the write when the bytes are equal. This applies in both modes.[^write-if-changed]

### Stale files are removed only in project mode

Project-mode's `clear_generated_c` (which deletes `build/<profile>/c/` before every emit) is removed. Instead, after a successful emit, `build` deletes every regular file in `c_dir` whose name `generated_file_names(program)` does not list. `compile_and_link`, when `CcBuild::remove_stale_objects` is set, deletes every regular file in `obj_dir` other than `<m>.o` and `<m>.rec` for the current modules and `cove-link.rec`. That also removes leftover `.d` files. Both sweeps run only in project mode, where cove owns `build/<profile>/`. In single-file mode the `-d` directory may be the user's, so nothing is deleted there, as today.[^sweep-project-only]

### Single-file mode uses the same code path

`cove build file.cove` keeps objects in `<c dir>/obj/` (by default `cove-out/obj/`) and is incremental like a project build. `cove run file.cove` still builds in a fresh temporary directory, so every run compiles all modules, but in parallel, and the directory is removed afterwards.[^single-file]

### `--explain` prints build decisions on stdout

With `--explain`, `compile_and_link` prints one line per object, in emit order, before any compile starts, and one line for the executable after the compiles finish. Each line is `<verb> <output>: <reason>`. The verb is `compile` or `link` when the output is rebuilt and `keep` when it is up to date. The lines go to stdout, like ninja's status lines, so `expected.txt` in the project tests can check them.[^explain-stdout]

| Situation | Line |
|---|---|
| first build | `compile build/debug/obj/main.o: output missing` |
| nothing changed | `keep build/debug/obj/main.o: up to date` |
| `source/net/greet.cove` edited | `compile build/debug/obj/net__greet.o: 'build/debug/c/net__greet.c' changed` |
| the link after that edit | `link build/debug/app: 'build/debug/obj/net__greet.o' changed` |
| nothing to relink | `keep build/debug/app: up to date` |

### `-j N` sets the number of compiler processes

`-j N` and `-jN` are accepted by `build`, `run`, `emit` and `deps`, like `--cc`; in `emit` and `deps` they have no effect. `init` and `clean` reject them through project-mode's `seen` rule, with the option recorded as `-j` in both spellings. `--explain` follows the same rule and is recorded as `--explain`. `N` must be a whole number of at least 1. The default is `std::thread::hardware_concurrency()`, or 1 when that returns 0 (unknown).[^jobs]

| Command line | Result |
|---|---|
| `cove build -j 4` | up to 4 compiles at once |
| `cove build -j4` | same |
| `cove build` on a 10-core machine | up to 10 at once |
| `cove build -j 0` | `cove: error: '-j' needs a positive whole number, not '0'`, exit 2 |
| `cove build -j x` | `cove: error: '-j' needs a positive whole number, not 'x'`, exit 2 |
| `cove build -j` | `cove: error: option '-j' needs a value`, exit 2 (the existing message) |
| `cove clean -j 2` | `cove: error: 'clean' does not take the option '-j'`, exit 2 |

### `cove clean` does not change

`cove clean` already removes all of `build/`, which now includes `obj/`. `cove-out/` from single-file mode is not touched, as before.

### The project test harness gains `$` and `!` lines

Two line forms are added to `commands` in project-mode's `tests/project/` harness, because incremental tests must change files between builds and must continue after a failing build:[^harness-ext]

| Line | Meaning |
|---|---|
| `$ cp "$CASE/edits/greet.cove" source/net/greet.cove` | runs the text after `$ ` with `bash -c` in the work directory; `CASE` is the absolute path of the case directory; its stdout is added to the combined stdout |
| `!build -j 1` | a cove command, like any other line, that must fail; it then counts as a success. `!` comes before any `@dir` prefix: `!@source build` |

Edited file versions live in the case's `edits/` directory, which the harness does not copy.

---

## Public API

### `src/support/process.h` (additions)

```cpp
#include <functional>

namespace cove {

/** How one process run by run_parallel ended. */
struct ProcessResult {
    /** As run_process returns: the exit status, 128 + signal number, or -1 if it could not be started. */
    int status = -1;
    /** Everything it wrote to standard output and standard error, in the order written. */
    std::string output;
};

/**
 * Run commands, at most `max_running` at a time, each with standard output and standard error captured.
 *
 * Commands start in the order given. Each one's output is collected in its own temporary file and handed over whole
 * when it ends, so the outputs of processes running at the same time never interleave.
 *
 * @param commands - argv vectors, as for run_process.
 * @param max_running - the most processes alive at once; at least 1.
 * @param on_finished - called in this process, one call at a time, as each command ends, with its index in
 *     `commands`. Returning false starts no further commands; those already running are still waited for and
 *     reported. Commands that never start get no call.
 */
void run_parallel(const std::vector<std::vector<std::string>> &commands, int max_running,
                  const std::function<bool(size_t index, const ProcessResult &result)> &on_finished);

} // namespace cove
```

### `src/support/source.h` (additions, next to project-mode's `write_file`)

```cpp
/** Read a whole file into `text`. Returns false, reporting nothing, if it cannot be read. */
bool read_file(const std::string &path, std::string &text);

/**
 * Write `text` to `path` unless the file already holds exactly `text`, so an unchanged file keeps its timestamp.
 * Reports an error and returns false if it cannot be written.
 */
bool write_file_if_changed(const std::string &path, const std::string &text);

/**
 * Delete every regular file directly inside `dir` whose name is not in `keep`. Subdirectories are left alone, and a
 * missing `dir` is not an error. Reports an error and returns false if a file cannot be removed.
 */
bool remove_other_files(const std::string &dir, const std::vector<std::string> &keep);
```

`load_source` calls `read_file` instead of reading the stream itself.

### `src/backend/emit_c.h` (addition)

```cpp
/** Names, without directory, of the files emit_program writes: cove_types.h, then <module>.h and <module>.c per module. */
std::vector<std::string> generated_file_names(const Program &program);
```

### `src/backend/build_record.h` (new)

```cpp
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace cove {

/** 64-bit FNV-1a hash of `text`. */
uint64_t content_hash(std::string_view text);

/** Content hashes of files, each file read at most once per build. */
class FileHashes {
public:
    /** The hash of the file's content, or nullopt if it cannot be read. */
    std::optional<uint64_t> hash(const std::string &path);

private:
    std::unordered_map<std::string, std::optional<uint64_t>> _hashes;
};

/** One input file of a build record. */
struct RecordedInput {
    std::string path;
    uint64_t hash = 0;
};

/** What one object or executable was last built from (docs/build.md, "Incremental builds"). */
struct BuildRecord {
    uint64_t toolchain = 0;
    std::vector<std::string> command;
    std::vector<RecordedInput> inputs;
};

/** Read a record. Returns false, reporting nothing, if it is missing or not in format 1. */
bool read_build_record(const std::string &path, BuildRecord &record);

/**
 * Write a record. If an argument or path contains a newline, writes nothing and returns true, so the output is rebuilt
 * next time. Reports an error and returns false if the file cannot be written.
 */
bool write_build_record(const std::string &path, const BuildRecord &record);

/**
 * The prerequisites of the first rule in a make-style dependency file, as written by `-MD -MF`, in file order.
 *
 * @returns false if the text has no rule.
 */
bool parse_depfile(const std::string &text, std::vector<std::string> &prerequisites);

/**
 * Why `output` must be rebuilt, or an empty string if it is up to date. Applies the checks of docs/build.md in order.
 *
 * @param record_path - the output's build record.
 * @param toolchain - this build's toolchain hash.
 * @param command - the command that would build `output` now.
 */
std::string stale_reason(const std::string &output, const std::string &record_path, uint64_t toolchain,
                         const std::vector<std::string> &command, FileHashes &hashes);

} // namespace cove
```

### `src/backend/cc.h` (changed from project-mode's version)

`MATH_LIBRARY`, `CcOptions` and `default_c_compiler` stay. `compile_and_link` takes a `CcBuild`:

```cpp
/** What compile_and_link builds, and where. */
struct CcBuild {
    /** The generated .c files, in emit order; each compiles to one object. */
    std::vector<std::string> c_files;
    /** Directory of the generated headers; passed as -I. */
    std::string c_dir;
    /** The module root; passed as -I so `import c "x.h"` finds headers next to the sources. */
    std::string source_root;
    /** Directory for objects and build records; created if missing. */
    std::string obj_dir;
    std::string exe;
    /** The most compiler processes to run at once; at least 1. */
    int jobs = 1;
    /** Print the --explain lines on stdout. */
    bool explain = false;
    /** Delete files in obj_dir that belong to no current module. Only for directories cove owns (project mode). */
    bool remove_stale_objects = false;
};

/** The default for -j: the number of cores, or 1 if it is unknown. */
int default_job_count();

/**
 * Compile each generated .c file that is out of date into its own object, in parallel, then link the objects into
 * `build.exe` if it is out of date (docs/build.md, "Incremental builds").
 *
 * @returns false if a compile or the link failed, or the compiler could not be started; the error is already reported.
 */
bool compile_and_link(const CcOptions &options, const CcBuild &build);
```

### `src/project/project.h` (addition)

```cpp
struct BuildPaths {
    // profile_dir, c_dir, exe: unchanged
    /** build/<profile>/obj */
    std::string obj_dir;
};
```

`build_paths` sets `obj_dir` from `BUILD_DIR`, `profile_name` and the existing `OBJECT_DIR`.

### `src/options.h` (additions to project-mode's `Options`)

```cpp
    /** -j; 0 when not given, meaning default_job_count(). */
    int jobs = 0;
    /** --explain. */
    bool explain = false;
```

---

## Internal Structure

### `compile_and_link`

The body reads as a summary. Every helper sits in `cc.cpp`'s anonymous namespace.

```cpp
/** One generated .c file, its object, and the files that track the object. */
struct ObjectPlan {
    std::string c_file;
    std::string object;   // <obj_dir>/<stem>.o, where <stem> is fs::path(c_file).stem()
    std::string record;   // <obj_dir>/<stem>.rec
    std::string depfile;  // <obj_dir>/<stem>.d
    std::vector<std::string> command;
    /** Why it must be compiled; empty when it is up to date. */
    std::string reason;
};

bool compile_and_link(const CcOptions &options, const CcBuild &build) {
    if (!create_object_dir(build.obj_dir)) {                       // fs::create_directories; error_general on failure
        return false;
    }

    if (build.remove_stale_objects && !remove_other_files(build.obj_dir, object_dir_names(build))) {
        return false;
    }

    uint64_t toolchain = 0;

    if (!probe_toolchain(options, toolchain)) {
        return false;
    }

    FileHashes hashes;
    std::vector<ObjectPlan> objects = plan_objects(options, build, toolchain, hashes);  // prints explain lines

    return compile_objects(options, build, objects, toolchain, hashes) && link_if_needed(options, build, objects, toolchain);
}
```

- `object_dir_names(build)`: `<stem>.o` and `<stem>.rec` for each `c_file`, plus `LINK_RECORD` (`"cove-link.rec"`, a constant in the anonymous namespace).
- `probe_toolchain`: `run_parallel` with the one command `split_command(options.command) + "--version"` and `max_running` 1. The callback stores the result. Then the rules of "The toolchain hash comes from `<cc> --version`".
- `compile_command` and `link_command` build the argument lists of "Compile and link command lines".
- `plan_objects`: for each `c_file`, fill an `ObjectPlan`, set `reason = stale_reason(object, record, toolchain, command, hashes)`, and call `print_explanation(build.explain, reason.empty() ? "keep" : "compile", object, reason)`.
- `print_explanation(enabled, verb, output, reason)`: when enabled, writes `<verb> <output>: <reason>` to `std::cout`, with `up to date` as the reason when `reason` is empty.
- `compile_objects`: for each plan with a reason, delete its record (`fs::remove` with an `error_code`, ignored), collect its command, and call `run_parallel(commands, build.jobs, …)`. The callback writes `result.output` to stderr in one `std::fwrite` and calls `std::fflush(stderr)`. On a non-zero status it removes the object and depfile, reports the failure message, and returns false. On success it returns `record_object(plan, toolchain, hashes)`. `compile_objects` returns false if any callback returned false.
- `record_object`: `read_file(depfile)` and `parse_depfile`. If either fails, report `C compiler '<command>' wrote no dependency file '<depfile>'; it must support -MD and -MF` and return false. Otherwise hash every prerequisite through `hashes`. If one cannot be read, write no record. Otherwise `write_build_record(record, {toolchain, command, inputs})`. Finally remove the depfile.
- `link_if_needed`: build the link command and compute the reason with `stale_reason(build.exe, obj_dir/LINK_RECORD, toolchain, command, link_hashes)`, where `link_hashes` is a new `FileHashes` (objects changed during this build, so the compile phase's cache must not be used for them). Print the explanation with verb `link` or `keep`. If up to date, return true. Otherwise delete the link record and call `run_process(command)` (output is not captured; only one process runs). On a non-zero status report `C compiler '<command>' failed to link '<exe>'` (`failed to start` for a negative status) and return false. On success write the link record with each object as an input, hashed through `link_hashes`.

`<command>` in every message is `options.command` as written, as today.

### `run_parallel`

```cpp
struct RunningProcess {
    pid_t pid;
    size_t index;
    std::FILE *output;   // from std::tmpfile(); closed after the child is reaped
};
```

1. `std::fflush(nullptr)`, as `run_process` does, so buffered `--explain` lines are not duplicated into children.
2. Loop. While no callback has returned false, `next < commands.size()` and `running.size() < max_running`, start `commands[next++]`:
   - `std::tmpfile()`, then `fcntl(fd, F_SETFD, FD_CLOEXEC)` so other children do not inherit it. `dup2` clears the flag on descriptors 1 and 2.
   - `fork`. In the child: `dup2(fd, 1)`, `dup2(fd, 2)`, then the shared exec helper (`execvp`, `perror`, `_exit(EXEC_FAILED_STATUS)`).
   - If `tmpfile` or `fork` fails, call `on_finished` at once with status -1 and no output.
3. If nothing is running, return.
4. `waitpid(-1, &status, 0)`, retrying on `EINTR`. If it returns -1 for any other reason, give every remaining running process status -1, report it through `on_finished`, and return. A pid not in `running` is ignored.
5. Rewind the process's file, read it whole, `fclose` it, decode the status with the helper shared with `run_process` (`WIFSIGNALED` → `SIGNAL_EXIT_BASE + WTERMSIG`, `WIFEXITED` → `WEXITSTATUS`, else -1), remove it from `running`, and call `on_finished`. Go to 2.

### `parse_depfile`

Join each backslash-newline into a space. The target ends at the first `:` followed by a space, a tab, a newline or the end of the text. The prerequisites follow it, up to the first newline that is not escaped, which is the end of the first rule.[^depfile-first-rule] Split them on unescaped spaces and tabs, and unescape `\ ` to a space, `\#` to `#` and `$$` to `$`. No `:` at all means no rule.

| Dependency file text | Prerequisites |
|---|---|
| `obj/main.o: c/main.c c/main.h` | `c/main.c`, `c/main.h` |
| `obj/main.o: c/main.c \` ⏎ ` /usr/include/stdio.h` | `c/main.c`, `/usr/include/stdio.h` |
| `obj/a.o: source/my\ dir/x.h` | `source/my dir/x.h` |
| `obj/a.o: source/a\#b.h source/$$x.h` | `source/a#b.h`, `source/$x.h` |
| `obj/a.o: c/a.c c/a.h` ⏎ (empty) ⏎ `c/a.h:` | `c/a.c`, `c/a.h` (the `-MP` rule after it is ignored) |
| `garbage` | no rule: returns false |

### `content_hash`

FNV-1a, 64 bits: start from 14695981039346656037; for each byte, XOR it in, then multiply by 1099511628211 (wrapping). Both constants are the published FNV-1a parameters for 64 bits and go in named constants with that comment. Hashes are formatted with `"%016" PRIx64` and parsed with `std::from_chars` in base 16. The 16 is the number of hexadecimal digits in 64 bits, as a named constant.

### `stale_reason`

Checks 1 to 4 in order, returning at the first that fails. For check 5, hash every recorded input through `hashes` and return the reason for the first input whose hash is missing or different. Paths in reasons are quoted with `'`.

### `main.cpp` changes on top of project-mode

`BuildRequest` gains:

```cpp
    std::string obj_dir;
    /** 0 means default_job_count(). */
    int jobs = 0;
    bool explain = false;
    /** Delete generated C and objects of modules that no longer exist; only for build/<profile>/ (project mode). */
    bool remove_stale_files = false;
```

`build(request, program)`:

```cpp
bool build(const BuildRequest &request, cove::Program &program) {
    if (!run_frontend(program)) {
        return false;
    }

    std::vector<std::string> c_files;

    if (!cove::emit_program(program, request.c_dir, c_files)) {
        return false;
    }

    if (request.remove_stale_files && !cove::remove_other_files(request.c_dir, cove::generated_file_names(program))) {
        return false;
    }

    if (request.exe.empty()) {
        return true;
    }

    int jobs = request.jobs > 0 ? request.jobs : cove::default_job_count();
    cove::CcBuild cc_build{c_files, request.c_dir, program.root, request.obj_dir, request.exe,
                           jobs, request.explain, request.remove_stale_files};

    return cove::compile_and_link(request.cc, cc_build);
}
```

| Filled by | `obj_dir` | `remove_stale_files` |
|---|---|---|
| `project_build_request` | `paths.obj_dir` | true |
| `run_file_command` (`build`, `emit`) | `(fs::path(c_dir) / OBJECT_DIR).string()` | false |
| `build_and_run` (single-file `run`, temporary directory) | `(dir / OBJECT_DIR).string()` | false |

All three set `jobs = opts.jobs` and `explain = opts.explain`. `clear_generated_c` and its calls in `run_project_command` are deleted.

### `parse_options` additions

- Add `-j` to the options that take a value. In `take_option_value`, add an `option == "-j"` branch before the final `--cflag` branch that returns `parse_job_count(value, opts)`.
- Before the `unknown option` branch, an argument longer than 2 that starts with `-j` records `-j` in `seen` and calls `parse_job_count(arg.substr(2), opts)`.
- `--explain` sets `opts.explain`, like `-Werror`.
- `parse_job_count(text, opts)` uses `std::from_chars` into an `int`. It must consume all of `text` and give a value of at least 1. Otherwise it reports `'-j' needs a positive whole number, not '<text>'` with `error_general` and returns false.

Usage text: add these two lines after `--cflag` in the options block of project-mode's `print_usage`:

```
  -j N            run up to N C compiler processes at once (default: the number of cores)
  --explain       print why each object file and the executable is rebuilt or kept
```

### `tests/run.sh` changes to `run_project_case`

```bash
run_project_case() {
    local dir=$1 work=$2 line sub args status=0 count=0 total must_fail case_dir
    case_dir=$(realpath "$dir")
    total=$(wc -l <"$dir/commands")
    : >"$TMP/stdout"
    : >"$TMP/stderr"

    while IFS= read -r line || [ -n "$line" ]; do
        count=$((count + 1))

        if [ "${line:0:2}" == '$ ' ]; then
            (cd "$work" && CASE="$case_dir" bash -c "${line:2}") </dev/null >>"$TMP/stdout" 2>>"$TMP/stderr"
            status=$?
        else
            must_fail=0

            if [ "${line:0:1}" == "!" ]; then
                must_fail=1
                line=${line:1}
            fi

            sub=.
            args=$line

            if [ "${line:0:1}" == "@" ]; then
                sub=${line%% *}
                sub=${sub#@}
                args=${line#@"$sub"}
            fi

            # $args is unquoted on purpose: it holds zero or more separate arguments.
            (cd "$work/$sub" && "$COVE" $args) </dev/null >>"$TMP/stdout" 2>>"$TMP/stderr"
            status=$?

            if [ $must_fail -eq 1 ]; then
                [ $status -ne 0 ] || { echo "command $count should have failed: $line" >>"$TMP/stderr"; return 1; }
                status=0
            fi
        fi

        # ... the rest of project-mode's loop and checks, unchanged
```

Header comment line for the category becomes:

```
#   tests/project/<name>/  cove commands in a copy of before/ (`@dir` runs in a subdirectory, `!` must fail, `$ ` runs a shell command with $CASE set); see docs/build.md
```

---

## Ordered Implementation Steps

1. **Extend the project test harness and add the cases.** In `tests/run.sh`, change `run_project_case` as in Internal Structure and update the header comment. Create every case in [Addendum: Test cases](#addendum-test-cases). Check: `make test` runs; the old cases pass and every new case fails.
2. **Add the file helpers.** In `src/support/source.{h,cpp}` add `read_file`, `write_file_if_changed` and `remove_other_files` per Public API, and make `load_source` use `read_file`. `remove_other_files` uses `fs::directory_iterator` with an `error_code`, deletes with `fs::remove`, and reports `cannot remove '<path>': <message>`. Check: `make test` shows no new failures.
3. **Write generated files only when changed.** In `src/backend/emit_c.cpp`, add `header_file_name(const Module &)` and `source_file_name(const Module &)` (`mangle_prefix + ".h"` / `".c"`) to the anonymous namespace. Use them in `emit_program` and in the new `generated_file_names`. Replace the three `write_file` calls in `emit_program` with `write_file_if_changed`. Declare `generated_file_names` in `emit_c.h`. Check: `make test` shows no new failures; in single-file mode, `cove emit tests/run/hello/main.cove -d D`, then `touch -t 200001010000 D/main.c`, then the same `emit` again leaves `D/main.c` with its year-2000 timestamp. (`emit_writes_only_changes` passes only after step 9, because project-mode's `clear_generated_c` still deletes the directory until then.)
4. **Add `run_parallel`.** In `src/support/process.{h,cpp}`, add `ProcessResult` and `run_parallel` per Public API and Internal Structure. Move the child's exec-and-exit code and the status decoding out of `run_process` into two anonymous-namespace helpers used by both functions. Check: `make` passes the clang-tidy gate; `make test` shows no new failures.
5. **Add build records.** Create `src/backend/build_record.{h,cpp}` per Public API, with `content_hash`, `FileHashes`, `read_build_record`, `write_build_record`, `parse_depfile` and `stale_reason` as specified in Internal Structure and in "One record file per output, in a line format". The record header line `cove build record 1` and the reason texts go in named constants in the `.cpp`. Check: `make` passes.
6. **Parse `-j` and `--explain`.** In `src/options.{h,cpp}`, add `Options::jobs` and `Options::explain`, `parse_job_count`, the two parsing rules and the usage lines. Check: `jobs_zero` and `clean_rejects_jobs` pass.
7. **Add `BuildPaths::obj_dir`.** In `src/project/project.{h,cpp}`, add the field and set it in `build_paths`. Check: `make` passes.
8. **Replace `compile_and_link`.** In `src/backend/cc.{h,cpp}`, add `CcBuild` and `default_job_count` (include `<thread>`), and replace the body of `compile_and_link` with the structure in Internal Structure. Delete the single-call code. Check: `make` passes.
9. **Wire the driver.** In `src/main.cpp`, add the `BuildRequest` fields, rewrite `build` as shown, fill the new fields in `project_build_request`, `run_file_command` and `build_and_run` as in the table, and delete `clear_generated_c` and its calls. Check: `make test` passes every case, old and new. `grep -rn 'clear_generated_c\|remove_all' src/main.cpp` finds only `clean_project` and `build_and_run`'s temporary directory removal.
10. **Check by hand** the behaviours marked manual in Expected Behaviour.
11. **Write the documentation** listed in Documentation Impact. Check: every command shown in the new `docs/build.md` text runs as written against `build/debug_checked/cove`.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/support/process.h` |
| Modify | `src/support/process.cpp` |
| Modify | `src/support/source.h` |
| Modify | `src/support/source.cpp` |
| Modify | `src/backend/emit_c.h` |
| Modify | `src/backend/emit_c.cpp` |
| Create | `src/backend/build_record.h` |
| Create | `src/backend/build_record.cpp` |
| Modify | `src/backend/cc.h` |
| Modify | `src/backend/cc.cpp` |
| Modify | `src/project/project.h` |
| Modify | `src/project/project.cpp` |
| Modify | `src/options.h` |
| Modify | `src/options.cpp` |
| Modify | `src/main.cpp` |
| Modify | `tests/run.sh` |
| Create | `tests/project/*/` (every case in the addendum) |
| Modify | `docs/build.md` |
| Modify | `CLAUDE.md` |

The Makefile needs no change: it finds every `src/**/*.cpp` ([Makefile:23](Makefile#L23)).

---

## Expected Behaviour

Unless marked manual, each behaviour is a `tests/project/` case in the addendum (case name in brackets). "App fixture" is project-mode's: `main` imports `net::greet`, which prints `hello from net::greet`.

**Up-to-date checks**
- A first build compiles every object and links (`output missing`); a second build keeps everything. [incremental_first_and_noop]
- Editing one module recompiles only its object and relinks. [incremental_one_module]
- Touching every `.cove` file without changing it rebuilds nothing. [incremental_touch]
- Changing a struct in one module recompiles every module, each because `cove_types.h` changed. [incremental_struct_change]
- Adding a `--cflag` recompiles everything and relinks (`command changed`). [incremental_flags]
- Editing a C header in `source/` that a module imports with `import c` recompiles the modules that include it (all of them, through `cove_types.h`). [incremental_c_header]
- A changed `--version` output recompiles everything and relinks (`C compiler changed`). [incremental_compiler_changed]
- Deleting a module removes its generated C, object and record and relinks (`command changed`). [incremental_deleted_module]
- Single-file `cove build` is incremental, with objects in `cove-out/obj/`. [single_file_incremental]

**Failures**
- A failing compile reports `C compiler '<cc>' failed on '<c file>'`, removes that object, and does not link. With `-j 1`, modules after it in emit order are not started. [compile_failure_message]
- After fixing the failure, objects built before it are kept, and the failed one and those never started are compiled. [incremental_failure_resume]
- A compiler that cannot be started fails with `C compiler '<cc>' failed to start` before any compile. Project-mode's `project_cc_used` case (`cc = "no-such-compiler"`), which expects `C compiler 'no-such-compiler' failed`, still passes.

**Options and files**
- `-jN` and `-j N` both work; `-j 0` and `clean -j 2` are rejected. [jobs_option, jobs_zero, clean_rejects_jobs]
- `cove emit` does not rewrite an unchanged generated file. [emit_writes_only_changes]

**Manual**
- With a generated program of about 50 modules: `cove build` with nothing changed finishes in well under 0.1 s, and after editing one module `--explain` shows one `compile` line and the build takes about as long as one compile plus the link.
- With `-j 2` and two modules that each contain `#error`, each module's compiler output appears as one unbroken block on stderr.
- Interrupting a build with Ctrl-C during compiles, then building again, compiles the interrupted objects and gives a working executable.
- `cove run hello.cove` (single file) leaves no files behind in the source directory or in `/tmp`.

---

## Verification

- `make` (clang-tidy is an error gate) and `make PROFILE=release`.
- `make test`: every old case and every new case passes.
- `grep -rn 'fork\|execvp\|waitpid' src` lists only `src/support/process.cpp`.
- `grep -rn 'compile_and_link' src` lists only `backend/cc.{h,cpp}` and `main.cpp`.
- The manual checks in Expected Behaviour, using `build/debug_checked/cove`.

---

## Documentation Impact

- **`docs/build.md`** (created by project-mode):
  - *How the C compiler is called*: replace the single command with the two command forms and the worked example from "Compile and link command lines". State that `cflags` reach both steps, `ldflags` and `libs` only the link, and that the compiler must accept `-c`, `-o`, `-MD` and `-MF`.
  - *Build output*: add `obj/` to the tree (`<module>.o`, `<module>.rec`, `cove-link.rec`). Replace "cleared and rewritten by every emit" with "files are rewritten only when their content changes; files of deleted modules are removed".
  - New section *Incremental builds* after *Build output*: what an object depends on, the check table and its precedence examples, the toolchain probe, the `--explain` line format and table, `-j N` and its default, failure behaviour, and these limits: any type change recompiles every module because every module includes `cove_types.h`; a newly created header that would shadow one found earlier in the include path is not noticed; libraries and environment variables that affect the compiler (`CPATH`, for example) are not tracked; files edited during a build may be missed until the next edit.
  - *Commands*: add `-j N` and `--explain` to the option table.
  - *Single-file mode*: `cove build file.cove` keeps objects in `<c dir>/obj/` and is incremental; `cove run file.cove` compiles everything, in parallel, in a temporary directory.
- **`CLAUDE.md`**: in "Building and testing", extend the `tests/project/` sentence: `` a `commands` line starting with `!` must fail, and one starting with `$ ` runs a shell command in the work directory with `$CASE` set to the case directory. `` In architecture item 5 (backend), add: `` `src/backend/cc.cpp` compiles each module's `.c` to `obj/<module>.o`, in parallel through `run_parallel` (`src/support/process.cpp`), skipping objects whose build record (`src/backend/build_record.cpp`) still matches, then links if an object, the command or the compiler changed. Generated files are written only when their content changes. `` Update the CLI line to mention `-j N` and `--explain`.
- **`README.md`, `docs/tour.md`, `docs/spec.md`**: no change; the language and the quick start are unaffected.
- `NOTES.md` is untracked in the main tree and is not touched.

---

## Potential Challenges

- **`waitpid(-1, …)` reaps any child.** Cove has no other children while `run_parallel` runs (`run_process` waits for its own), and an unknown pid is ignored.
- **Descriptors leak into children.** Mark each temporary file `FD_CLOEXEC`, or every compiler inherits every other job's output file.
- **`std::cout` and the children.** `--explain` lines must be flushed before forking; `run_parallel`'s `std::fflush(nullptr)` does it, since `std::cout` is synchronized with C stdio by default.
- **Object hashes after a compile.** The compile phase's `FileHashes` never hashes objects, but the link check must use a fresh `FileHashes` anyway, as specified, so a later change cannot read a stale cached object hash.
- **gcc's `-MD` lists `/usr/include/stdc-predef.h` and clang's does not.** No expected output names a system header, so the tests pass with either compiler.
- **Module order in expected outputs.** The `--explain` object lines follow `program.modules`, which `ModuleLoader::load` fills breadth-first in import order ([src/modules/module_graph.cpp:37](src/modules/module_graph.cpp#L37)). Run `cove deps` in a case's work directory if an expected order looks wrong.
- **The `$` lines use GNU-free tools only** (`cp`, `rm`, `touch -t`, `find -mtime`, `echo`), so the tests also run on macOS.
- **clang-tidy and `-Werror=missing-prototypes`**: every helper not in a header goes in an anonymous namespace.
- **Compiler colours are lost** because compiler stderr is a file, not a terminal. This is accepted; see Non-Goals.

---

## Critical Files

- `plans/project-mode.md` — the base this plan builds on: `CcOptions`, `compile_and_link`, `BuildRequest`, `BuildPaths`, `parse_options`, the `tests/project/` harness, `docs/build.md`.
- [src/backend/cc.cpp](src/backend/cc.cpp) (`run_process`, moving to `src/support/process.cpp`) — the process precedent `run_parallel` extends and shares code with.
- [src/main.cpp:146](src/main.cpp#L146) (`compile_c`, becoming `compile_and_link` in project-mode) — the failure message form kept here.
- [src/backend/emit_c.cpp:541](src/backend/emit_c.cpp#L541) (`write_file`) and [src/backend/emit_c.cpp:556](src/backend/emit_c.cpp#L556) (`emit_program`) — how generated files are named and written.
- [src/support/source.cpp:28](src/support/source.cpp#L28) (`load_source`) — the file-reading precedent for `read_file`.
- [src/support/diag.h](src/support/diag.h) — `error_general`.
- [src/modules/module_graph.cpp:37](src/modules/module_graph.cpp#L37) — module order, which is emit order.
- [tests/run.sh](tests/run.sh) — the harness being extended.
- [CLAUDE.md](CLAUDE.md) and `~/.claude/CODE_CONVENTIONS.md` — doc comments, blank-line rules, braces, documented constants.

---

## Non-Goals

- **Caching or skipping the Cove frontend.** It always processes the whole program (decided).
- **Splitting `cove_types.h`** so a struct change recompiles only the modules that use it. Future work; every module recompiles, in parallel.
- **A `-k` (keep going) option** and a `[build] jobs` key in `cove.project`. No requirement yet.
- **Tracking libraries, the linker, and environment variables** such as `CPATH` or `SOURCE_DATE_EPOCH`.
- **A persistent cache for `cove run file.cove`.** It stays a full build in a temporary directory.
- **Forcing compiler colours** with `-fdiagnostics-color`, which not every C compiler accepts.
- **Make, ninja or any external build tool.** Cove runs the compiler itself (decided).
- **Windows.** The process code stays POSIX.

---

## Decisions

Made with the user before drafting; not to be reopened during implementation.

1. The Cove frontend always processes the whole program; there is no frontend caching.
2. Generated files are written only when their content changed.
3. Each module's `.c` compiles to its own `.o`, in parallel, with `-j N` defaulting to the number of cores, then one link step.
4. An object is rebuilt only when something it depends on changed: its `.c`, the headers it includes (its own, imported modules', `cove_types.h`, and C headers as far as practical), the compile flags, and the compiler. The mechanism was left to this plan: content hashes of the compiler's `-MD` dependency list, plus the command and a `--version` probe.
5. Every module includes `cove_types.h`, so any struct change recompiles everything. Accepted; splitting the header is out of scope.
6. Compiling and running a Cove project does not depend on Make or anything similar.
7. Single-file mode keeps working.

## Open Questions

Each has a default that this plan implements; the user may change any before implementation starts.

1. **`--explain` lines go to stdout.** Recommended, like ninja's status lines, and because the project harness checks stdout. The alternative is stderr, which would need a new harness file.[^explain-stdout]
2. **A failed compile stops new compiles; there is no `-k`.** Recommended, because one broken shared header would otherwise print the same errors once per module.[^stop-first]
3. **The compiler is identified by `<cc> --version` output.** Recommended; it costs one process per build. The alternative tracks only the command text, which misses compiler upgrades.[^toolchain]
4. **`cflags` are passed to the link too.** Recommended, as CMake does. The alternative makes users repeat `-fsanitize=…` in `ldflags`.[^link-cflags]
5. **`cove run file.cove` rebuilds everything every time,** in parallel, in a temporary directory. Recommended; a persistent per-file cache is a later feature.[^single-file]
6. **Where this plan departs from what `project-mode.md` expected.** Project-mode said this follow-up would need "no change to the project file, `BuildPaths`'s existing fields or the command line other than adding `-j N`". This plan also:
   - adds `--explain`, as the observable the tests check;
   - changes `compile_and_link`'s parameters to a `CcBuild` struct, because it gains four values;
   - adds `BuildPaths::obj_dir` (existing fields are unchanged);
   - deletes `clear_generated_c` and replaces it with removing only stale files;
   - adds `$` and `!` lines to project-mode's harness, whose rule "commands before the last must always succeed" cannot express a failed build followed by a fix.

   Recommended as written. None of them changes behaviour project-mode's tests check, apart from timestamps of unchanged generated files.

---

## Addendum: Test cases

Every case lives in `tests/project/<name>/`. "App fixture" is project-mode's (`cove.project` with `name = "app"`, `source/main.cove` importing `net::greet`, and `source/net/greet.cove` printing `hello from net::greet`). Edited files live in `edits/`. Every file ends with a newline, including `commands`. In the tables, `⏎` separates lines of one file.

| Case | `before/` | `edits/` | `commands` | Checks |
|---|---|---|---|---|
| `incremental_first_and_noop` | app fixture | — | `build --explain` ⏎ `build --explain` | `expected.txt` below |
| `incremental_one_module` | app fixture | `greet.cove`: the fixture's with `hello again` printed | `build` ⏎ `$ cp "$CASE/edits/greet.cove" source/net/greet.cove` ⏎ `run --explain` | `expected.txt` below |
| `incremental_touch` | app fixture | — | `build` ⏎ `$ touch source/main.cove source/net/greet.cove` ⏎ `build --explain` | `expected.txt`: `keep build/debug/obj/main.o: up to date` ⏎ `keep build/debug/obj/net__greet.o: up to date` ⏎ `keep build/debug/app: up to date` |
| `incremental_struct_change` | `cove.project` as app's; `source/main.cove` and `source/net/greet.cove` below | `greet.cove`: the same with `struct Pair { int a; int b; }` | `build` ⏎ `$ cp "$CASE/edits/greet.cove" source/net/greet.cove` ⏎ `run --explain` | `expected.txt` below |
| `incremental_flags` | app fixture | — | `build` ⏎ `build --explain --cflag -DX=1` | `expected.txt`: `compile build/debug/obj/main.o: command changed` ⏎ `compile build/debug/obj/net__greet.o: command changed` ⏎ `link build/debug/app: command changed` |
| `incremental_c_header` | `cove.project` as app's; `source/main.cove` below; `source/config.h` = `#define LEVEL 1` | `config.h` = `#define LEVEL 2` | `run` ⏎ `$ cp "$CASE/edits/config.h" source/config.h` ⏎ `run --explain` | `expected.txt`: `1` ⏎ `compile build/debug/obj/main.o: 'source/config.h' changed` ⏎ `link build/debug/app: 'build/debug/obj/main.o' changed` ⏎ `2` |
| `incremental_compiler_changed` | app fixture with `[build]` ⏎ `cc = "sh fakecc.sh"` added to `cove.project`; `fakecc.sh` below; `version.txt` = `1` | — | `build` ⏎ `$ echo 2 >version.txt` ⏎ `build --explain` | `expected.txt`: `compile build/debug/obj/main.o: C compiler changed` ⏎ `compile build/debug/obj/net__greet.o: C compiler changed` ⏎ `link build/debug/app: C compiler changed` |
| `incremental_deleted_module` | app fixture | `main.cove`: `import c "stdio.h";` ⏎ (empty) ⏎ `int main() {` ⏎ `    printf("alone\n");` ⏎ `    return 0;` ⏎ `}` | `build` ⏎ `$ cp "$CASE/edits/main.cove" source/main.cove` ⏎ `$ rm source/net/greet.cove` ⏎ `run --explain` | `expected.txt`: `compile build/debug/obj/main.o: 'build/debug/c/main.c' changed` ⏎ `link build/debug/app: command changed` ⏎ `alone`. `exists`: `!build/debug/obj/net__greet.o` ⏎ `!build/debug/obj/net__greet.rec` ⏎ `!build/debug/c/net__greet.c` ⏎ `!build/debug/c/net__greet.h` ⏎ `!build/debug/obj/main.d` ⏎ `build/debug/obj/main.rec` ⏎ `build/debug/obj/cove-link.rec` |
| `compile_failure_message` | the `failure` sources below | — | `build -j 1` | `expect`: `failed on 'build/debug/c/bad.c'`. `exists`: `build/debug/obj/main.o` ⏎ `build/debug/obj/main.rec` ⏎ `!build/debug/obj/bad.o` ⏎ `!build/debug/obj/later.o` ⏎ `!build/debug/app` |
| `incremental_failure_resume` | the `failure` sources below | `bad.cove` = `int one() { return 1; }` | `!build -j 1` ⏎ `$ cp "$CASE/edits/bad.cove" source/bad.cove` ⏎ `run --explain -j 1` | `expected.txt`: `keep build/debug/obj/main.o: up to date` ⏎ `compile build/debug/obj/bad.o: output missing` ⏎ `compile build/debug/obj/later.o: output missing` ⏎ `link build/debug/app: output missing` ⏎ `3` |
| `single_file_incremental` | `main.cove` = project-mode's hello program printing `hi` | — | `build --explain main.cove` ⏎ `build --explain main.cove` | `expected.txt`: `compile cove-out/obj/main.o: output missing` ⏎ `link main: output missing` ⏎ `keep cove-out/obj/main.o: up to date` ⏎ `keep main: up to date`. `exists`: `cove-out/obj/main.rec` ⏎ `cove-out/obj/cove-link.rec` ⏎ `main` |
| `jobs_option` | app fixture | — | `run -j8` ⏎ `run -j 2` | `expected.txt`: `hello from net::greet` ⏎ `hello from net::greet` |
| `jobs_zero` | app fixture | — | `build -j 0` | `expect`: `'-j' needs a positive whole number, not '0'` |
| `clean_rejects_jobs` | app fixture | — | `clean -j 2` | `expect`: `'clean' does not take the option '-j'` |
| `emit_writes_only_changes` | app fixture | — | `emit` ⏎ `$ touch -t 200001010000 build/debug/c/main.c` ⏎ `emit` ⏎ `$ find build/debug/c/main.c -mtime +1000` | `expected.txt`: `build/debug/c/main.c` |

`incremental_first_and_noop` `expected.txt`:

```
compile build/debug/obj/main.o: output missing
compile build/debug/obj/net__greet.o: output missing
link build/debug/app: output missing
keep build/debug/obj/main.o: up to date
keep build/debug/obj/net__greet.o: up to date
keep build/debug/app: up to date
```

`incremental_one_module` `expected.txt`:

```
keep build/debug/obj/main.o: up to date
compile build/debug/obj/net__greet.o: 'build/debug/c/net__greet.c' changed
link build/debug/app: 'build/debug/obj/net__greet.o' changed
hello again
```

`incremental_struct_change` `source/main.cove`:

```
import c "stdio.h";
import net::greet;

int main() {
    printf("%zu %d\n", sizeof(greet::Pair), greet::pair_size());
    return 0;
}
```

`incremental_struct_change` `source/net/greet.cove` (the edit keeps the line count, so neither `.c` file changes, only `cove_types.h`):

```
import c "stdio.h";

struct Pair { int a; }

int pair_size() { return (int)sizeof(Pair); }
```

`incremental_struct_change` `expected.txt` (both objects change because both use `sizeof`, and `main.o` is the first input of the link record):

```
compile build/debug/obj/main.o: 'build/debug/c/cove_types.h' changed
compile build/debug/obj/net__greet.o: 'build/debug/c/cove_types.h' changed
link build/debug/app: 'build/debug/obj/main.o' changed
8 8
```

`incremental_c_header` `source/main.cove` (`LEVEL` is a C macro, so the frontend leaves it to the C compiler):

```
import c "stdio.h";
import c "config.h";

int main() {
    printf("%d\n", LEVEL);
    return 0;
}
```

`incremental_compiler_changed` `fakecc.sh`:

```sh
# Stands in for a C compiler whose version can change: prints version.txt for --version, else runs cc.
if [ "$1" = --version ]; then
    cat version.txt
else
    exec cc "$@"
fi
```

The `failure` sources, for `compile_failure_message` and `incremental_failure_resume`: `cove.project` as app's, and in `source/` (emit order `main`, `bad`, `later`):

`main.cove`:

```
import c "stdio.h";
import bad;
import later;

int main() {
    printf("%d\n", bad::one() + later::two());
    return 0;
}
```

`bad.cove` (the preprocessor line passes through to `bad.c`, where the C compiler stops on it):

```
#error broken

int one() { return 1; }
```

`later.cove`:

```
int two() { return 2; }
```

---

## Notes

[^seam]: Project-mode put every C compiler call behind `compile_and_link(CcOptions, c_files, c_dir, source_root, exe)` so that this plan could change one function body and leave both modes' driver code alone. The parameter list grows from five values to nine, so it becomes a struct, `CcBuild`, which `build` fills. `CcOptions` stays the "how to call the compiler" half, unchanged.

[^link-cflags]: In today's single compiler call, `cflags` are present while linking, so flags that both steps need (`-fsanitize=…`, `-pthread`, `-flto`, `--coverage`, `-m32`) just work. Splitting compile from link would silently break them if `cflags` stopped reaching the link. CMake passes `CMAKE_C_FLAGS` to the link line of C executables for the same reason. Flags that only make sense for compiling, such as `-D` and `-g`, are harmless at link time. `-std=c2x` and the `-I` flags are cove's own compile flags and are left out of the link.

[^hash-not-mtime]: Three mechanisms were compared. (1) Timestamps against a dependency list, as make and ninja do, miss changes when a file gets an older timestamp than the object: restoring a backup, `cp -p`, some `git` operations, editors that preserve timestamps, and file systems with coarse timestamps (one or two seconds on FAT and some network file systems, where a quick edit after a build can share the object's timestamp). (2) A hand-computed dependency list (the module's `.c`, its header, imported headers, `cove_types.h`) cannot see C headers, because finding them needs the preprocessor's search rules, `#if` evaluation and system include paths. (3) The compiler's own `-MD` list gives every header it actually read, resolved through the same search path. This plan uses (3) for *which* files to check and content hashes for *whether* they changed. Hashing costs almost nothing here: with one stdio include, a module has about 30 inputs, mostly the same system headers shared by every module, and each file is hashed once per build. Timestamp independence also makes the tests deterministic without sleeping. The user's decision to write generated files only when changed still matters, for editors and other tools watching `build/`, even though correctness no longer depends on it.

[^md-not-mmd]: `-MD` lists system headers; `-MMD` leaves them out. The user asked for C headers to be tracked "as far as is practical". With `-MD`, a libc upgrade that changes `/usr/include/stdio.h` rebuilds the affected objects, and the extra cost is hashing a few dozen system headers once per build. Headers in the project's `source/` that `import c` names are found through `-I source`, so they appear in the list either way.

[^fnv]: The hash only has to detect change, not resist attack, so a fast, simple, fully specified 64-bit hash is enough. FNV-1a is ten lines and gives the same value on every platform and standard library, unlike `std::hash`, whose results are unspecified. The chance that an edited file keeps the same 64-bit hash is about 1 in 1.8 × 10^19 per edit. If cove ever changes the hash function, old records simply mismatch and everything rebuilds once, which is safe.

[^race]: A record should describe the files as they were when the compile read them. Inputs already in the old record are hashed during the up-to-date check, before the compile starts, and the cached hash is the one written to the new record. Only headers that a compile includes for the first time are hashed after it finishes. If such a header is edited while the build runs, the new record may hold the edited file's hash for an object compiled from the old one, and the object is not rebuilt until the header changes again. Make and ninja have the same window.

[^toolchain]: A compiler upgrade can change generated code and the compiler's own headers while the command (`cc …`) stays the same, so the command alone does not identify the compiler. `--version` is understood by gcc, clang and tcc, and through wrappers such as `ccache gcc`. Its output includes the exact release, for example `cc (Ubuntu 13.3.0-6ubuntu2~24.04.1) 13.3.0`. The probe took about 1 ms on the development machine. Hashing the compiler binary instead would need a `PATH` search, which project-mode deliberately avoided, and it misses upgrades to the internal programs (`cc1`) that a driver runs. The probe doubles as a check that the compiler can be started at all, so a misspelled `cc` gives one clear error instead of one per parallel job.

[^record-files]: One record per output means a finished compile writes only its own file, so parallel jobs never share state, and an interrupted build loses at most the records of jobs that were running, which were deleted before those jobs started. A single build-wide state file, like ninja's `.ninja_log`, would have to be rewritten as a whole, and a crash part-way through could lose every record at once. Module file names come from mangled Cove identifiers (letters, digits and `_`), so `cove-link.rec` can never collide with `<module>.rec`. The `.d` files are deleted once converted, so the record is the only dependency list on disk.

[^capture-file]: Pipes would need a `poll` loop that drains every running child's pipe, or a child writing more than the pipe buffer (64 KiB on Linux, easily reached by a screenful of C errors) would block until cove reads it. A temporary file per job needs no reading until the child ends and cannot block. `std::tmpfile` deletes the file automatically when it is closed or when cove exits. Ninja captures output the same way, per command, and prints it whole.

[^completion-order]: Printing each job's output as soon as it ends shows the first error as early as possible, which matters in a long build. Buffering everything until all jobs end to print in module order would delay the first error. Tests that depend on order use `-j 1`.

[^callback]: The codebase has no callback precedent; every existing helper returns its result. `run_parallel` must hand results back while it is still running, so that cc.cpp can print output as it arrives, write records, and stop scheduling after a failure. The alternatives are a callback or a pull API (`start`, `wait_any`) that would move the scheduling loop into cc.cpp. A `std::function` callback keeps all `fork`/`waitpid` code in `src/support/process.cpp`, and all build policy (what to print, when to stop) in `cc.cpp`.

[^stop-first]: Make without `-k` and ninja's default (`-k 1`) both stop starting work after the first failure. Generated C usually fails for a shared reason, such as a broken C header that `cove_types.h` includes, and then every module would print the same errors. Jobs already running are not killed. Killing them would only save a little time, and it could leave partly written objects. Their output is still shown, so a few extra errors may appear with high `-j`. Successful jobs keep their records, so fixing the error and rebuilding redoes only what is left.

[^write-if-changed]: The user decided this. The frontend regenerates every file on each build, so without this rule every generated file would get a new timestamp on every build. Editors, file watchers and the user's own tools watching `build/` would then see changes that are not real.

[^sweep-project-only]: In project mode `build/<profile>/` belongs to cove, so files there that no module produces are leftovers. Deleting them stops a leftover generated header from shadowing a C header of the same name, which is why project-mode cleared the directory. Clearing the directory would now throw away the stable files this plan relies on, so only the leftovers are removed. In single-file mode `-d` can name any directory, even `.`, and deleting "files no module produces" there could destroy the user's files. Leftover objects there are harmless, because the link lists its objects explicitly.

[^single-file]: One code path for every build means single-file mode gets the parallel speedup too. A program of 50 modules run with `cove run main.cove` drops from about 2.3 s to about 0.4 s of compile time. `cove run file.cove` keeps its temporary directory because it must not leave files next to the user's script, and the test suite runs `cove run` on files inside the repository. A persistent cache directory (for example under `$XDG_CACHE_HOME`, keyed by the entry file's path) would make reruns incremental. It also raises questions about cleanup and sharing that nobody has asked to answer yet.

[^explain-stdout]: Ninja prints its status lines on stdout and make prints the commands it runs on stdout, so build progress on stdout has precedent. The project harness compares stdout with `expected.txt`, so `--explain` lines can be checked there with no new harness file. Other observables were considered and rejected. Object timestamps would need sleeps and timestamp comparisons in shell, and they show only that a file was written, not why. Always printing progress lines would change the output of every `cove build` and `cove run`, which is silent today. In `cove run --explain`, cove's lines come first and are flushed before the program starts, so they never mix with the program's output.

[^jobs]: The user decided that `-j` defaults to the number of cores. `std::thread::hardware_concurrency()` is the standard way to ask, and it may return 0 when the number is unknown. Make, ninja and cargo all accept both `-j8` and `-j 8`, so people type both. Like `--cc`, `-j` is accepted and ignored by `emit` and `deps`, because project-mode rejects options only for `init` and `clean`.

[^depfile-first-rule]: Without `-MP`, gcc and clang write exactly one rule. If a user adds `-MP` to `cflags`, the compiler appends one empty rule per header (`c/main.h:`), which would otherwise be read as more prerequisites ending in `:`. Stopping at the end of the first rule ignores them.

[^harness-ext]: An incremental test has to change a file between two builds, and a resume-after-failure test has to keep going after a build fails. Project-mode's harness can do neither: its lines are cove invocations only, and every command before the last must succeed. A `$ ` line runs a short shell command such as `cp`, `rm`, `touch` or `find`. That is the least the harness can offer for the edits these cases need. A whole script per case would put each case's logic outside the harness, which project-mode rejected. `!` keeps a failing build visible as one line, where the alternative would be shell `|| true` tricks in `$` lines. The cases use `$` only to edit or inspect files, never to run cove.
