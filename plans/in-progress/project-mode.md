---
touches-shared: [src/main.cpp, src/backend/cc.h, src/backend/cc.cpp, src/backend/emit_c.cpp, src/support/source.h, src/support/source.cpp, tests/run.sh, CLAUDE.md, README.md, docs/tour.md]
---

# Project Mode — Implementation Plan

## Overview

`cove init [DIR]` creates a project, and `cove`, `cove build`, `cove run`, `cove clean`, `cove emit` and `cove deps` without a file argument work on the project found at or above the current directory. Settings come from `cove.project`, a small line-based TOML subset. Sources live in `source/` (entry `source/main.cove`); output goes to `build/<profile>/` (C in `c/`, executable `<name>`). Single-file mode (`cove build file.cove`) keeps working exactly as on main.

The driver stays in [src/main.cpp](src/main.cpp). The project file reader and `cove init` are new files in `src/project/`. C compilation moves from `compile_c` in main.cpp into [src/backend/cc.cpp](src/backend/cc.cpp) next to `run_process`, so the follow-up plan `incremental-builds.md` can replace the project build's compile step there.

**Budget: about 420 lines of `src`** (counted with `wc -l`, comments included). If the implementation passes ~500, stop and re-think rather than fix forward.

| File | Lines |
|---|---|
| `src/project/project.h` + `project.cpp` (reader, `find_project_dir`, name check) | ~190 |
| `src/project/init.h` + `init.cpp` | ~90 |
| `src/main.cpp` (options, routing, project commands, usage text) | +~110 |
| `src/backend/cc.h` + `cc.cpp` (`CcCommand`, `compile_and_link` moved in, output redirect) | +~50 |
| `src/support/source.h` + `source.cpp`, `src/backend/emit_c.cpp` (`write_file` moved) | ~0 net |

---

## Architecture Decisions

### The driver stays in `main.cpp`, reusing its option parser

`parse_options` ([src/main.cpp:85](src/main.cpp#L85)) gains `--release` and stops requiring a file. Project mode is chosen from the command line alone: a command among `build`, `run`, `emit`, `deps` with no file argument, or `clean`. `init` reads its optional `DIR` from the existing `entry` slot.[^driver]

| Command line | Mode |
|---|---|
| `cove` (no arguments) | `cove build` if a project is found, else usage on stderr, exit 2 |
| `cove build`, `cove run -- a b`, `cove clean` | project |
| `cove run tools/x.cove` (even inside a project) | single file, as on main |
| `cove init`, `cove init demo` | init |

### Options that do not fit the mode are rejected, one message each

All reported with `cove::error_general`, exit 2. `clean` counts as project mode here. No other combinations are checked; `init` ignores options.

| Mode | Option | Message |
|---|---|---|
| project | `-o` | `'-o' cannot be used in a project; the executable is build/<profile>/<name>` |
| project | `-d` | `'-d' cannot be used in a project; the generated C goes to build/<profile>/c` |
| project | `--root` | `'--root' cannot be used in a project; the sources are in source/` |
| single file | `--release` | `'--release' needs a project; a single file has no profiles` |

To tell whether `-d` was given, `Options::out_dir` defaults to empty and single-file mode uses `cove-out` when it is empty.

### `cove.project` is read line by line, first error wins

`load_project` reads the file with `load_source` and walks it with `SourceFile::line_text` ([src/support/source.h:26](src/support/source.h#L26)). After trimming spaces and tabs, a line is blank, a `# comment`, a `[section]`, or `key = value`. A `# comment` may follow a section header or a value. A value is a `"string"` (escapes `\"` and `\\` only) or a single-line list of strings. The first problem is reported as `cove: error: cove.project:LINE: <message>` and loading stops.[^reader]

| Line | Result |
|---|---|
| `cflags = ["-Wall", "-DMSG=\"hi\""]  # c` | list `-Wall`, `-DMSG="hi"` |
| `ldflags = []` | empty list |
| `[profile.fast]` | `unknown section [profile.fast]; the sections are [project], [build], [profile.debug] and [profile.release]` |
| `cflag = []` in `[build]` | `unknown key 'cflag' in [build]` |
| `name = "x"` before any section | `'name' must come after a section header such as [project]` |
| `cflags = "-Wall"` | `'cflags' must be a list of strings, like ["-Wall"]` |
| `name = ["x"]` | `'name' must be a string, like "text"` |
| `name = demo` | `expected a "string" or a [list] after '='` |
| `name = "demo` | `missing closing '"'` |
| `name = "a\tb"` (a backslash and `t`) | `unknown escape '\t'; only \" and \\ are allowed` |
| `name = "x" y` | `unexpected text after the value` |
| `cflags = ["a" "b"]` | `expected ',' or ']' in the list` |
| `hello` | `expected '[section]' or 'key = value'` |
| `name = "my app"` | `'my app' cannot be a project name; use letters, digits, '_' and '-', and not 'c' or 'obj'` |
| no `name` anywhere | `cove: error: cove.project: missing 'name' in [project]` (no line number) |

A repeated key or section is not an error; the later value wins.

### The project file's keys

| Section | Key | Type | Default |
|---|---|---|---|
| `[project]` | `name` | string, required | — |
| `[build]` | `cc` | string | `$CC`, else `cc` |
| `[build]` | `cflags`, `ldflags` | list | `[]` |
| `[build]` | `libs` | list of library names, linked as `-l<name>` | `[]` |
| `[profile.debug]` | `cflags` / `ldflags` | list | `["-g", "-O0"]` / `[]` |
| `[profile.release]` | `cflags` / `ldflags` | list | `["-O2"]` / `[]` |

A profile key, when present, replaces that profile's default. A valid name matches `[A-Za-z0-9_-]+` and is not `c` or `obj`.[^reserved] The C compiler is `--cc`, else `[build] cc`, else `$CC` (if set and not empty), else `cc`; an empty string counts as unset. `-lm` is always linked last, as single-file mode does today.

### Compile commands are built once, as a `CcCommand`

`main.cpp` builds a `cove::CcCommand` (compiler words, compile flags, link flags) and `compile_and_link` in `cc.cpp` runs it, mirroring today's `compile_c` ([src/main.cpp:146](src/main.cpp#L146)). The command for project `app` with `[build] cflags = ["-Wall"]` and `cove build --cflag -DX`:

```
cc -std=c2x -I build/debug/c -I source -Wall -g -O0 -DX build/debug/c/main.c build/debug/c/net__greet.c -o build/debug/app -lm
   └──────────── CcCommand::cflags ──────────────┘  └──────────── c_files ───────────────────────┘ └─ exe ─┘  └ ldflags ┘
```

`cflags` = `-std=c2x -I <c dir> -I <root>`, then `[build] cflags`, profile `cflags`, `--cflag`s. `ldflags` = `[build] ldflags`, profile `ldflags`, `-l<lib>` per `libs` item, `-lm`. Single-file mode builds the same struct with only `--cflag`s and `-lm`, giving exactly today's command.

### A project command runs from the project directory

After finding the project, the driver changes the current directory to it, so every path is relative to it (`source/net/greet.cove:4:5` in diagnostics, `build/debug/c` on the command line).[^chdir] `cove run` makes the executable path absolute, changes back to the starting directory, then runs it, so the program sees the user's directory and relative arguments work.

### `cove init` never overwrites `cove.project`

`init_project(dir)` (empty `dir` = current directory) takes the name from the directory's last component (`demo` and `demo/` → `demo`; `.` in `/x/hello` → `hello`). In order: fail with `cove.project already exists in '<dir or .>'` if it exists; fail with the name message above if the name is invalid; create `<dir>/source/`; write `cove.project` and `source/main.cove` (the latter only if absent); create `.gitignore` as `/build/\n`, or append `/build/\n` to an existing one that has no line exactly `/build/`; set up git; print `created project '<name>'`.

Templates:

```
[project]
name = "<name>"
```

```
import c "stdio.h";

int main() {
    printf("hello cove\n");
    return 0;
}
```

Git: `run_process({"git", "-C", dir, "rev-parse", "--is-inside-work-tree"}, "/dev/null")`. Status 0 (already in a repo) or `EXEC_FAILED_STATUS` (git missing) skips git. Otherwise run `git -C <dir> init --quiet` and ignore its status; git prints its own error.[^git]

### Tests are bash scripts sharing one fixture

`tests/run.sh` runs each `tests/project/test_*.sh` with `bash -e` in a fresh copy of `tests/project/fixture/`, with `$COVE` set, mirroring the existing per-directory loops ([tests/run.sh:26](tests/run.sh#L26)). `tests/project/lib.sh` defines two helpers. Scripts rewrite `cove.project` with heredocs when a case needs other settings.[^tests]

---

## Public API

```cpp
// src/project/project.h
namespace cove {
inline constexpr const char *PROJECT_FILE = "cove.project";
struct Profile { std::vector<std::string> cflags, ldflags; };
struct Project {
    std::string name;
    std::string cc;                                        // empty: not set
    std::vector<std::string> cflags, ldflags, libs;        // [build]
    Profile debug{{"-g", "-O0"}, {}};
    Profile release{{"-O2"}, {}};
};
/** Nearest directory at or above the current one that holds cove.project; empty if none. */
std::string find_project_dir();
/** Read cove.project in the current directory. Reports the first problem; returns false then. */
bool load_project(Project &project);
/** The error message for an invalid project name, or "" if `name` is valid. */
std::string project_name_error(const std::string &name);
}

// src/project/init.h
/** `cove init`: create a project in `dir` (empty: the current directory). Returns false after reporting an error. */
bool init_project(const std::string &dir);

// src/backend/cc.h (additions)
inline constexpr int EXEC_FAILED_STATUS = 127;             // moved from cc.cpp's anonymous namespace
/** @param output - if not empty, the file that receives the program's stdout and stderr. */
int run_process(const std::vector<std::string> &argv, const std::string &output = "");
struct CcCommand {
    std::vector<std::string> cc;       // compiler command words, e.g. {"ccache", "gcc"}
    std::vector<std::string> cflags;   // -std=c2x -I <c dir> -I <root>, then user compile flags
    std::vector<std::string> ldflags;  // user link flags, -l<lib>..., -lm
};
/** Compile and link `c_files` into `exe` in one compiler call; reports "C compiler '<cc>' failed". */
bool compile_and_link(const CcCommand &cmd, const std::vector<std::string> &c_files, const std::string &exe);

// src/support/source.h (moved from emit_c.cpp's anonymous namespace)
/** Write `text` to `path`; reports "cannot write '<path>'" and returns false on failure. */
bool write_file(const std::string &path, const std::string &text);
```

`Options` in main.cpp gains `bool release = false;`; `out_dir` defaults to `""`.

---

## Internal Structure

```cpp
// main.cpp, outline only; split into helpers to keep each under ~30 lines
int run_project(const Options &opts) {
    std::string dir = cove::find_project_dir();          // none: error "no cove.project found in this directory or any
                                                         // parent; run 'cove init' to create one, or name a .cove file", exit 1
    fs::path start = fs::current_path();
    fs::current_path(dir);                               // error_code overload
    if (clean) remove_all("build"), return 0 (1 with "cannot remove 'build': <msg>" on failure)
    load_project; profile = opts.release ? release : debug; out = "build/debug" or "build/release"
    load_program("source/main.cove", "source", program)
    deps: print_module_graph; return
    generate_c(program, out + "/c", c_files); emit stops here
    compile_and_link(make_cc_command(...), c_files, out + "/" + name)
    run: exe = fs::absolute(exe); fs::current_path(start); return run_process({exe, program_args...})
}
```

```bash
# tests/run.sh, after the deps loop
for script in tests/project/test_*.sh; do
    name="project/$(basename "$script" .sh)"
    path="$PWD/$script"
    rm -rf "$TMP/project"
    cp -r tests/project/fixture "$TMP/project"

    if (cd "$TMP/project" && COVE="$COVE" bash -e "$path") >"$TMP/stderr" 2>&1; then
        pass=$((pass + 1))
    else
        report_failure "$name"
    fi
done
```

`tests/project/lib.sh`, sourced first by every script with `source "$(dirname "$0")/lib.sh"`:

- `fails TEXT CMD...` — `CMD` must exit non-zero and print `TEXT` on stderr.
- `prints TEXT CMD...` — `CMD` must succeed and print exactly `TEXT` on stdout.

Fixture: `cove.project` is `[project]` / `name = "app"`. `source/net/greet.cove` imports `c "stdio.h"`, defines `GREETING` as `"hello"` between `#ifndef GREETING` and `#endif` (preprocessor lines pass through to the C), and has `void hello() { printf("%s from greet\n", GREETING); }`. `source/main.cove` imports `net::greet`, calls `greet::hello()`, then prints `arg <x>` for each argument.

---

## Ordered Implementation Steps

1. **`write_file` moves.** Move it from [src/backend/emit_c.cpp:541](src/backend/emit_c.cpp#L541) to `src/support/source.{h,cpp}` (include `support/diag.h` there); callers in `emit_program` pass `.string()`. Check: `make && make test` passes.
2. **Process output and `CcCommand`.** In `cc.cpp`, add the `output` parameter: in the child, before `execvp`, `open` the file (`O_WRONLY|O_CREAT|O_TRUNC`, a named mode constant `0644`) and `dup2` it onto stdout and stderr. Move `EXEC_FAILED_STATUS` to `cc.h`. Add `CcCommand` and `compile_and_link`, moving the body of `compile_c` from main.cpp. In main.cpp, `choose_cc(opts.cc, project_cc)` applies the compiler precedence, and `make_cc_command(cc, c_dir, root, user_cflags, user_ldflags)` builds the struct: it splits `cc` with `split_command`, puts `-std=c2x -I <c_dir> -I <root>` before the user cflags, and appends `-lm` to the user ldflags. Single-file mode calls it with `choose_cc(opts.cc, "")`, `opts.cflags` and `{}`. Check: `make test` passes unchanged.
3. **Test harness.** Add the `tests/project/` loop to `tests/run.sh` (see [Internal Structure](#internal-structure)), `tests/project/lib.sh`, the fixture, and the test scripts from [Expected Behaviour](#expected-behaviour). They fail until step 7.
4. **Reader.** Write `src/project/project.{h,cpp}` per the decisions above. Functions: `read_string`, `read_value`, `apply_key`, `read_line`, `load_project`, `find_project_dir`, `project_name_error`.
5. **Init.** Write `src/project/init.{h,cpp}`.
6. **Options.** In main.cpp: `--release` flag; `parse_options` returns true without a file; `init` and `clean` are known commands; bare `cove` becomes `{"build"}` when `find_project_dir()` is not empty; the mode checks table above in a `check_mode_options(opts, project_mode)`; update `USAGE`.
7. **Project commands.** In main.cpp, split today's `build` ([src/main.cpp:171](src/main.cpp#L171)) into `generate_c(program, c_dir, c_files)` (frontend plus emit) and its compile call, then add `run_project(opts)` as sketched in [Internal Structure](#internal-structure). Check: `make test` passes all categories.
8. **Docs.** See [Documentation Impact](#documentation-impact).

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Create | `src/project/project.h`, `src/project/project.cpp`, `src/project/init.h`, `src/project/init.cpp` |
| Modify | `src/main.cpp`, `src/backend/cc.h`, `src/backend/cc.cpp`, `src/backend/emit_c.cpp`, `src/support/source.h`, `src/support/source.cpp` |
| Modify | `tests/run.sh` |
| Create | `tests/project/lib.sh`, `tests/project/fixture/` (3 files), `tests/project/test_init.sh`, `test_build.sh`, `test_settings.sh`, `test_project_file.sh`, `test_options.sh` |
| Create | `docs/build.md` |
| Modify | `CLAUDE.md`, `README.md`, `docs/tour.md` |

---

## Expected Behaviour

T = automated in `tests/project/`, M = manual. Run in a copy of the fixture unless stated.

1. T (init) `cove init demo` prints `created project 'demo'` and creates `demo/cove.project`, `demo/source/main.cove`, `demo/.gitignore` containing `/build/`, and `demo/.git` when git is installed.
2. T (init) `cd demo && $COVE run` prints `hello cove`.
3. T (init) A second `cove init demo` fails with `cove.project already exists in 'demo'`.
4. T (init, if git) `git init -q outer && cove init outer/inner` creates no `outer/inner/.git`.
5. T (init) `cove init "my app"` fails with `'my app' cannot be a project name`.
6. T (build) Bare `cove` creates `build/debug/app`, which prints `hello from greet`.
7. T (build) Bare `cove` from `source/net` builds the same `build/debug/app` at the project root.
8. T (build) `cove run -- a b` prints `hello from greet`, `arg a`, `arg b`.
9. T (build) `cove emit` creates `build/debug/c/main.c` and `net__greet.c` but no `build/debug/app`; `cove deps` output contains `source/net/greet.cove`.
10. T (build) `cove clean` removes `build/`; a second `cove clean` succeeds.
11. T (settings) With `[profile.release] cflags = ["-O2", "-DGREETING=\"release\""]`: `cove run` prints `hello from greet`, `cove run --release` prints `release from greet` and creates `build/release/app`.
12. T (settings) `cove run --cflag '-DGREETING="cli"'` prints `cli from greet`; with `[build] cflags = ["-DGREETING=\"file\""]` instead, `cove run` prints `file from greet`.
13. T (settings) `[build] cc = "nosuchcc"`: `cove build` fails with `C compiler 'nosuchcc' failed`; `cove build --cc cc` succeeds.
14. T (settings) `libs = ["nosuchlib"]`: `cove build` fails and stderr contains `nosuchlib`.
15. T (project_file) Each failing row of the reader table yields its message with the right line, exit 1.
16. T (project_file) A file using every key, comments, blank lines, a trailing comment, `\"`, `\\` and `[]` builds.
17. T (options) In the fixture, `cove build -o x`, `-d x`, `--root x` each fail with their message, exit 2; `cove build --release x.cove` fails with the `--release` message.
18. T (options) In a `mktemp -d` directory (outside the fixture, whose `cove.project` would be found), `cove build` fails with `no cove.project found`, exit 1; bare `cove` prints usage, exit 2.
19. T Single-file mode is unchanged: every existing `tests/run`, `errors`, `diagnostics`, `deps` case passes.
20. M `cd source && cove run` in a program that prints its working directory shows `source/`'s path.

---

## Verification

- `make` (clang-tidy gate) and `make test`: all categories pass.
- `grep -n "compile_c" src/main.cpp` finds nothing; `git diff --stat main -- src` is within the budget.
- Manual: `cove init /tmp/x && cd /tmp/x && cove run` prints `hello cove`; `git -C /tmp/x status` works.

---

## Documentation Impact

- **`docs/build.md` (new, short):** creating a project, the layout, the key table, the commands and options, the compile command order, and where output goes. No message catalogue.
- **`CLAUDE.md`:** the CLI line under "Building and testing" becomes `cove init|build|run|clean|emit|deps`, project or single file, see `docs/build.md`; add the `tests/project/test_*.sh` category to the `make test` description; add architecture item 7, **Driver** (`src/main.cpp`, `src/project/`): reads `cove.project` and runs the stages.
- **`README.md`:** add `cove init hello && cd hello && cove run` to the quick start.
- **`docs/tour.md`:** after the first `cove run hello.cove` block, one sentence: a program with several files is easier as a project, `cove init`, see `docs/build.md`.

---

## Potential Challenges

- `fs::current_path(dir)` changes state for the rest of the process: do it only in `run_project`, after option checks.
- `bash -e` does not stop on a failing command inside `if` or `&&`: the helpers return non-zero explicitly.
- `find_project_dir` walks up past the test's directory: a "no project" case must run in a `mktemp -d` directory, not inside the fixture copy.
- `git` may be missing on a test machine: guard case 4 and the `.git` check of case 1 with `command -v git`.

---

## Critical Files

- [src/main.cpp](src/main.cpp) (`parse_options`, `take_option_value`, `compile_c`, `build`, `run_command`, `main`) and [src/backend/cc.cpp](src/backend/cc.cpp) (`run_process`, `split_command`).
- [src/support/source.h](src/support/source.h) (`load_source`, `SourceFile::line_text`), [src/backend/emit_c.cpp:541](src/backend/emit_c.cpp#L541) (`write_file`, `emit_program`), [src/modules/module_graph.h:21](src/modules/module_graph.h#L21) (`load_program`).
- [tests/run.sh](tests/run.sh): the category loops.

---

## Non-Goals

- Incremental and parallel compilation, `obj/`, `-j`: `incremental-builds.md`.
- Booleans, multi-line lists, literal strings, dotted keys, inline tables, duplicate-key errors: not needed by the keys above.
- Configurable entry or source directory, extra profiles, per-profile `cc`/`libs`, `-o`/`-d`/`--root` in a project.
- Removing generated files of deleted modules from `build/<profile>/c/`: they are never compiled, and `cove clean` removes them.
- A warning when `git init` fails, or `.gitignore` matching beyond the exact line `/build/`.

---

## Notes

[^driver]: main.cpp already owns option parsing and the command dispatch (`run_command`, [src/main.cpp:215](src/main.cpp#L215)). A separate options module was the old plan's choice and added files without adding behaviour. Choosing the mode from the command line alone, before any file is read, keeps `cove run x.cove` inside a project working as on main.

[^reader]: The user asked for a TOML subset, not TOML. A line-based reader with first-error-wins fits in ~150 lines; the discarded implementation's full parser with every-problem reporting was ~900. Unknown sections and keys are errors so that a typo such as `cflag` does not silently do nothing.

[^reserved]: `build/<profile>/c/` holds generated C and `incremental-builds.md` adds `build/<profile>/obj/`, so an executable named `c` or `obj` would collide with a directory. Restricting names to `[A-Za-z0-9_-]` keeps the executable a plain file name in `build/<profile>/`.

[^chdir]: With the project directory as the working directory, `load_program`, the emitter's `#line` paths and the compile command need no project-specific path handling, and their output is the same from any subdirectory.

[^git]: The probe's output goes to `/dev/null`, which also hides the child's `perror` when git is missing (`run_process` returns 127 then). `rev-parse` outside a repository exits 128, so 127 is unambiguous. Ignoring a failed `git init` avoids adding a warning without a source location, which `diag.h` does not have.

[^tests]: The existing categories use one directory per case with copied inputs. The discarded implementation did the same for 135 project cases. One fixture plus a few scripts with several checks each keeps the harness addition to ~15 lines in `run.sh` and the cases readable in one place.

## Implementation Notes

- **Budget.** The plan budgeted about 420 lines of `src`; the change came out at about 640 net. Roughly 400 of those are code, the rest the doc comments and blank lines the code conventions require. The user reviewed this and accepted it rather than having the code trimmed to the number.
- **Compiler choice.** Step 2 named a separate `choose_cc(opts.cc, project_cc)` and a `make_cc_command(cc, c_dir, root, user_cflags, user_ldflags)`. The implementation has one `make_cc_command(opts, project, profile, c_dir, root)` that applies the compiler precedence and the flag order itself; single-file mode passes a default `Project` and `Profile`, which gives exactly the command on main.
- **Project commands.** `run_project` finds the project, enters it and handles `clean`; the rest of the outline is `build_project`, to keep each function short.
- **Manual check (case 20).** In a project whose `main` prints `getcwd`, `cd source && cove run` printed the `source/` directory.
- **Advisories fixed after the audit.** The `-o`, `-d` and `--root` messages now read `'<option>' needs a .cove file; a project's …`, which is also right when the file was forgotten outside any project; `cove clean <file>` is rejected with `'clean' takes no file`. A list may end with a comma, as TOML allows. The usage text no longer points to `docs/build.md`, which an installed binary's user would not have.
