---
touches-shared: [src/main.cpp, src/backend/cc.h, src/backend/cc.cpp, src/backend/emit_c.cpp, src/support/source.h, src/support/source.cpp, src/support/diag.h, src/support/diag.cpp, tests/run.sh, CLAUDE.md, README.md, docs/tour.md]
---

# Project Mode for the `cove` CLI — Implementation Plan

## Overview

Today `cove deps|emit|build|run [options] <file.cove>` ([src/main.cpp:240](src/main.cpp#L240)) works on one entry file: the module root is the file's directory or `--root`, `load_program` follows the imports ([src/modules/module_graph.cpp:284](src/modules/module_graph.cpp#L284)), `emit_program` writes one `.c` and one header per module plus `cove_types.h` ([src/backend/emit_c.cpp:556](src/backend/emit_c.cpp#L556)), and `compile_c` runs one C compiler call with a hard-coded `-lm` ([src/main.cpp:146](src/main.cpp#L146)). There is no project concept.

This plan adds projects. A project is a directory holding a `cove.project` file (a small TOML subset), sources under `source/` (the module root) and build output under `build/<profile>/`. `cove init [DIR]` creates one. In a project or any directory below it, `cove` with no arguments builds, and `cove build`, `cove run`, `cove emit`, `cove deps` and `cove clean` work on the project, with `--release` selecting the release profile. Everything needed to compile and run comes from `cove.project`, never from a Makefile. Single-file mode (`cove run hello.cove`) keeps working unchanged.

New code lives in `src/project/` (the TOML-subset parser, the project file reader, `cove init`) and `src/options.cpp` (command-line parsing, moved out of `main.cpp`). The process helpers move from `src/backend/cc.cpp` to `src/support/process.cpp`, and `src/backend/cc.cpp` becomes the one place C compilation happens, which is where the follow-up plan `incremental-builds.md` will slot in. Tests get a new `tests/project/` category in `tests/run.sh`. A new `docs/build.md` documents the tooling; the spec does not change.

---

## Architecture Decisions

### The driver stays in `main.cpp`; option parsing moves to `src/options.cpp`

`main.cpp` stays the driver, as today: it runs the pipeline for both modes. Option parsing (`Options`, `take_option_value`, `parse_options`, the usage text) moves to `src/options.{h,cpp}` and gains the new commands and their validation.[^options-split] Both modes fill one `BuildRequest` struct (in `main.cpp`) and call the same `build` function, so single-file and project builds share every step after the request is made.

### Process helpers move to `src/support/`; `src/backend/cc.cpp` owns C compilation

`run_process` and `split_command` move unchanged from `src/backend/cc.{h,cpp}` to `src/support/process.{h,cpp}`. `run_process` gains a `ProcessOutput` parameter so `cove init` can probe git quietly. The freed `src/backend/cc.{h,cpp}` then holds `CcOptions` and `compile_and_link`, which is today's `compile_c` from [src/main.cpp:146](src/main.cpp#L146) moved and generalized to take flag and library lists.[^process-move] C compilation happens nowhere else.[^cc-seam]

### `cove.project` is parsed by a small hand-written TOML-subset parser

`src/project/toml.{h,cpp}` parses the file into tables of keys and values, each with a `Loc`. It does not reuse Cove's lexer. It does reuse `SourceFile`/`load_source` ([src/support/source.h:43](src/support/source.h#L43)) and the diagnostics in [src/support/diag.h](src/support/diag.h), so errors print as `cove.project:LINE:COL: error: …` with a source excerpt, like every other diagnostic.[^toml-own-parser] The parser mirrors `ImportScanner` ([src/modules/imports.cpp:17](src/modules/imports.cpp#L17)): a class in an anonymous namespace that reports with `fatal()` and a public function that catches `FatalError` and returns false ([src/modules/imports.cpp:153](src/modules/imports.cpp#L153)). Its cursor mirrors the lexer's `peek`/`advance`/`here` ([src/lex/lexer.cpp:118](src/lex/lexer.cpp#L118)).

A syntax error stops parsing at the first one. Checking the parsed values (unknown keys, wrong types, bad names) reports every problem before failing.[^fatal-parse]

The accepted syntax:

| Input | Result |
|---|---|
| `name = "demo"` | key `name`, string `demo` |
| `cflags = ["-O2", '-DP="release"']` | list of two strings; `'…'` is a literal string with no escapes |
| `werror = true` | boolean |
| `[profile.release]` | table `profile.release` |
| `name = "a" # note` | `#` starts a comment anywhere outside a string |
| `cflags = [` / `  "-g", # info` / `  "-O0",` / `]` | a list may span lines, hold comments, and end with a comma |
| `name = "a\tb"` | escapes `\"`, `\\`, `\n`, `\t`, `\r` in `"…"` strings |

| Input | Error (at the column shown) |
|---|---|
| `name = "app` | `unterminated string` (at the opening quote) |
| `name = 4` | `expected a string, a list of strings, or true or false` (at `4`) |
| `a.b = "x"` | `dotted keys are not supported; use a [section] header` (at `.`) |
| `"x" = 1` | `expected a key` (at `"`) |
| `name = "a" "b"` | `expected the end of the line after the value` (at the second `"`) |
| `name = "é"` | `unsupported escape '\u'; cove.project supports \" \\ \n \t \r` (at `\`) |
| `name = "a"` twice in one table | `'name' is defined twice in [project]` (at the second key) |
| `[build]` twice | `section [build] is defined twice` (at the second `[`) |

Keys are bare: letters, digits, `_` and `-`. A `[a.b]` header is a dotted path of bare keys. Inline tables, multi-line strings, numbers, dates and arrays of tables are not supported and produce the "expected a …" errors above.

### The project file's keys

`src/project/project.cpp` reads the parsed document into a `Project`. Unknown sections and keys are errors.[^unknown-keys] There are no `entry` or `root` keys: the entry is always `source/main.cove` and the module root is always `source/`.[^fixed-layout]

| Section | Key | Type | Required | Default when absent | Meaning |
|---|---|---|---|---|---|
| `[project]` | `name` | string | yes | — | Project name; the executable is `build/<profile>/<name>` |
| `[project]` | `version` | string | no | none | Recorded for people; the build does not use it yet |
| `[build]` | `cc` | string | no | `$CC`, else `cc` | C compiler command, split on whitespace like `--cc` |
| `[build]` | `cflags` | list of strings | no | `[]` | Compiler flags for every profile |
| `[build]` | `ldflags` | list of strings | no | `[]` | Linker flags for every profile |
| `[build]` | `libs` | list of strings | no | `["m"]` | Libraries to link, written without `-l`[^libs-default] |
| `[build]` | `werror` | boolean | no | `false` | Make cove's warnings errors, like `-Werror` |
| `[profile.debug]` | `cflags` | list of strings | no | `["-g"]` | Replaces the default for this profile |
| `[profile.debug]` | `ldflags` | list of strings | no | `[]` | Replaces the default for this profile |
| `[profile.release]` | `cflags` | list of strings | no | `["-O2", "-DNDEBUG"]` | Replaces the default for this profile |
| `[profile.release]` | `ldflags` | list of strings | no | `[]` | Replaces the default for this profile |

The profile defaults are documented in footnotes.[^profile-defaults][^profile-replaces] `ldflags` exists now even though one C compiler call both compiles and links.[^ldflags-now]

Checking errors, each at the value's location unless stated:

| Problem | Message |
|---|---|
| a key before any section header | `'<key>' must be inside a section such as [project] or [build]` (at the key) |
| unknown section | `unknown section [<name>]; the sections are [project], [build], [profile.debug] and [profile.release]` (at the header's `[`) |
| unknown profile | `unknown section [profile.<p>]; the profiles are [profile.debug] and [profile.release]` (at the header's `[`) |
| unknown key | `unknown key '<key>' in [<section>]` (at the key) |
| not a string | `'<key>' must be a string` |
| not a list of strings | `'<key>' must be a list of strings` (at the list, or at the first item that is not a string) |
| not a boolean | `'<key>' must be true or false` |
| an empty string in a list, or `cc = ""` | `'<key>' must not contain empty strings` / `'cc' must not be empty` |
| a `libs` item starting with `-l` | `write library names without '-l': 'm', not '-lm'` (at the item) |
| bad `name` | the `project_name_problem` message below |
| no `name` | `cove.project has no 'name' in [project]` (reported with `error_general`, since there is no location) |

### Project names are restricted, and `c` and `obj` are reserved

A project name must match `[A-Za-z0-9_][A-Za-z0-9_-]*` and must not be `c` or `obj` in any letter case.[^reserved-names] `project_name_problem` returns the message, or an empty string for a valid name. `load_project` and `cove init` both use it.

| Name | Result |
|---|---|
| `demo`, `my-app_2`, `2d` | valid |
| `my.app`, `-x`, `my app`, an empty name | `'my.app' is not a valid project name; use letters, digits, '_' and '-', not starting with '-'` |
| `c`, `C`, `obj` | `'c' cannot be a project name: build/<profile>/c is reserved for build output` |

### A command without a file works on the enclosing project

The mode is chosen from the command line alone. A `.cove` file argument means single-file mode, exactly as today, even inside a project. Without one, `deps`, `emit`, `build`, `run` and `clean` work on the project found by walking up from the current directory to the nearest directory holding a regular file named `cove.project`, stopping at the filesystem root.

| Command line | Where | Result |
|---|---|---|
| `cove` | in a project or below it | same as `cove build` |
| `cove` | no `cove.project` above | usage on stderr, exit 2[^bare-usage] |
| `cove build` (or `run`, `emit`, `deps`, `clean`) | no `cove.project` above | `cove: error: no cove.project found in '<cwd>' or any parent directory; run 'cove init' to create a project, or name a .cove file`, exit 2 |
| `cove run tools/x.cove` | anywhere, even in a project | single-file mode; the project is ignored |
| `cove run --release -- a b` | in a project | builds `build/release/<name>`, runs it with `a b` |
| `cove init demo` | anywhere | creates the project `demo/` |

Option rules, all checked in `parse_options` and reported with `error_general`, exit 2:

| Command line | Message |
|---|---|
| `cove build -o app` (project mode) | `'-o' cannot be used with a project; the executable is build/<profile>/<name>` |
| `cove emit -d out` (project mode) | `'-d' cannot be used with a project; the generated C goes to build/<profile>/c` |
| `cove build --root src` (project mode) | `'--root' cannot be used with a project; the source root is source/` |
| `cove build --release hello.cove` | `'--release' only applies to a project; a single file has no profiles` |
| `cove clean --release`, `cove init --cc gcc` | `'clean' does not take the option '--release'` / `'init' does not take the option '--cc'` |
| `cove clean x`, `cove init a b` | `unexpected argument 'x'` / `unexpected argument 'b'` |

`-o`, `-d` and `--root` are rejected rather than honoured in project mode.[^reject-paths] `--cc`, `--cflag` and `-Werror` work in both modes.

### Command-line options override the project file

| Setting | Wins first | Then | Then | Last |
|---|---|---|---|---|
| C compiler | `--cc` | `[build] cc` | `$CC` (if set and not empty) | `cc` |
| cove warnings as errors | `-Werror` or `werror = true` (either one turns it on) | | | |

The project's `cc` beats `$CC`.[^cc-precedence] Flags are concatenated in a fixed order, so a later flag wins where the C compiler lets later flags override:

```
<cc words> -std=c2x -I <c dir> -I <source root>
           <[build] cflags> <profile cflags> <--cflag …>
           <generated .c files>
           -o <exe> <[build] ldflags> <profile ldflags> -l<lib> …
```

With `[build] cflags = ["-Wall"]`, no `[profile.debug]` section, `libs` absent and `cove build --cflag -DX` in project `app` with modules `main` and `net::greet`:

```
cc -std=c2x -I build/debug/c -I source -Wall -g -DX build/debug/c/main.c build/debug/c/net__greet.c -o build/debug/app -lm
```

Single-file mode builds the same command with no ldflags and `libs = {MATH_LIBRARY}`, which is exactly today's command.

### A project command runs with the project directory as the current directory

After finding the project, `main.cpp` changes the process's current directory to the project directory. Every path cove handles is then relative to it: `cove.project`, `source/net/greet.cove`, `build/debug/c`. Diagnostics, `#line` directives and `cove deps` print the same paths whichever subdirectory `cove` was started from.[^chdir] `cove run` changes back to the original directory before starting the program, so the program sees the directory the user ran `cove` in.[^program-cwd]

### Build output goes to `build/<profile>/`, with room for object files

```
build/
  debug/
    c/            cove_types.h, <module>.h, <module>.c   (cleared and rewritten by every emit, build and run)
    <name>        the executable
  release/
    c/
    <name>
```

`build_paths(project, profile)` is the only place these paths are formed. Before emitting, a project build removes `build/<profile>/c/` so no generated file from a deleted or renamed module survives.[^clear-c-dir] `cove clean` removes `build/` (both profiles) and does not read `cove.project`, so it works even when the file is broken. The follow-up `incremental-builds.md` adds `build/<profile>/obj/` for one `.o` per module, replaces the directory clearing with writing only changed files, and replaces the body of `compile_and_link` with parallel per-module compilation plus a link step; it needs no change to the project file, `BuildPaths`'s existing fields or the command line other than adding `-j N`.

### `cove init` creates files but never overwrites one

`init_project(dir)` (`src/project/init.cpp`) works in `dir`, or in the current directory when `dir` is empty. The project name is the directory's last path component (`demo/` → `demo`, `.` → the current directory's name). Steps, in order:

1. If `<dir>/cove.project` exists, report `cove.project already exists in '<dir as given, or .>'; not overwriting it` and fail.
2. If `project_name_problem(name)` is not empty, report it and fail. Nothing has been created yet.
3. If `<dir>` exists and is not a directory, report `'<dir>' exists and is not a directory` and fail.
4. Create `<dir>/source/` (and `<dir>` itself) with `create_directories`.
5. Write the files below. An existing file is never replaced.[^init-no-overwrite]
6. Set up git, as described next.
7. Print `created project '<name>'` to stdout.

| Path in `<dir>` | When absent | When present |
|---|---|---|
| `cove.project` | written from the template | step 1 already refused |
| `source/main.cove` | written from the template | kept unchanged |
| `.gitignore` | written as `/build/` plus a newline | kept; `/build/` appended unless a line already ignores `build` |

A `.gitignore` line already ignores `build` when, with surrounding whitespace removed, it is `build`, `build/`, `/build` or `/build/`:

| Existing `.gitignore` | After `cove init` |
|---|---|
| `*.o` + newline | `*.o` + newline + `/build/` + newline |
| `*.o` (no final newline) | `*.o` + newline + `/build/` + newline |
| `build/` + newline | unchanged |

Git setup: run `git -C <dir> rev-parse --is-inside-work-tree` with its output discarded. Exit status 0 means `<dir>` is already inside a work tree, and `EXEC_FAILED_STATUS` (127) means git could not be started: in both cases skip git silently. Otherwise run `git -C <dir> init --quiet`; if that fails, report the warning `'git init' failed; the project was created without a git repository` and still succeed.[^git-probe]

### Exit statuses

| Status | When |
|---|---|
| 0 | success |
| 1 | errors in Cove sources or `cove.project`, `cove init` refused or failed, C compiler failed, `cove clean` could not remove `build/` |
| 2 | command-line misuse, including no `cove.project` found for a project command |
| program's status | `cove run`, when the build succeeded |

### Tests are a new data-driven category in `tests/run.sh`

Each `tests/project/<name>/` directory is one case, in the style of the existing categories ([tests/run.sh:51](tests/run.sh#L51)): small files that name the input and the expected result.[^data-driven-tests]

| File | Meaning |
|---|---|
| `before/` | optional; copied to a fresh work directory `$TMP/project/<name>/` before the commands run (the work directory starts empty without it) |
| `commands` | one cove invocation per line, words split like `flags`; a line `@sub args` runs from `<work>/sub`, otherwise from `<work>`; an empty line or `@sub` alone runs `cove` with no arguments |
| `expected.txt` | optional; the combined stdout of all commands must equal it |
| `expect` | optional; the last command must fail with stderr containing this text. Without `expect`, every command must succeed. Commands before the last must always succeed. |
| `after/` | optional; every file under it must exist at the same path in the work directory with identical content |
| `exists` | optional; each line is a path in the work directory that must exist, or `!path` for one that must not |

---

## Public API

### `src/support/process.h` (moved from `src/backend/cc.h`)

```cpp
namespace cove {

/** Exit status of a child whose program could not be started, matching the shell's "command not found". */
inline constexpr int EXEC_FAILED_STATUS = 127;

/** Where a child process's standard output and standard error go. */
enum class ProcessOutput : uint8_t {
    /** Shared with cove's own. */
    Inherit,
    /** Both sent to /dev/null; used to probe for git quietly. */
    Discard,
};

/** Unchanged contract; `output` is new. */
int run_process(const std::vector<std::string> &argv, ProcessOutput output = ProcessOutput::Inherit);

/** Unchanged. */
std::vector<std::string> split_command(const std::string &command);

} // namespace cove
```

`SIGNAL_EXIT_BASE` stays in the `.cpp`'s anonymous namespace.

### `src/backend/cc.h` (new content)

```cpp
namespace cove {

/** The library holding the C math functions: part of the C standard library, but glibc ships it as a separate libm. */
inline constexpr const char *MATH_LIBRARY = "m";

/** How to invoke the C compiler for one build. */
struct CcOptions {
    /** The command, possibly several words such as "ccache gcc"; split with split_command. */
    std::string command;
    std::vector<std::string> cflags;
    std::vector<std::string> ldflags;
    /** Library names without "-l". */
    std::vector<std::string> libs;
};

/** The C compiler when nothing else names one: $CC if it is set and not empty, else "cc". */
std::string default_c_compiler();

/**
 * Compile the generated C files and link them into one executable with a single C compiler call (backend v0).
 *
 * The argument order is fixed: see docs/build.md. The follow-up incremental-builds plan replaces this body.
 *
 * @param c_dir - directory holding the generated headers; passed as -I.
 * @param source_root - the module root; passed as -I so `import c "x.h"` finds headers next to the sources.
 * @returns false if the compiler failed or could not be started; the error is already reported.
 */
bool compile_and_link(const CcOptions &options, const std::vector<std::string> &c_files, const std::string &c_dir,
                      const std::string &source_root, const std::string &exe);

} // namespace cove
```

`C_STANDARD_FLAG` moves from `main.cpp` into `cc.cpp`'s anonymous namespace.

### `src/support/source.h` (addition, moved from `emit_c.cpp`)

```cpp
/** Write `text` to `path`, replacing any existing file. Reports an error and returns false if it cannot be written. */
bool write_file(const std::string &path, const std::string &text);
```

### `src/support/diag.h` (addition)

```cpp
/** Report a warning that has no source location. Like warning(), it becomes an error under -Werror. */
void warning_general(const std::string &message);
```

### `src/options.h` (new; moved from `main.cpp` and extended)

```cpp
namespace cove {

/** Exit status for command-line misuse, the convention of getopt-based tools. */
inline constexpr int EXIT_USAGE = 2;

/** The parsed command line. */
struct Options {
    /** deps, emit, build, run, init or clean. */
    std::string command;
    /** The .cove file; empty selects project mode (except for init). */
    std::string entry;
    /** The directory argument of `cove init`; empty means the current directory. */
    std::string init_dir;
    /** --root; empty when not given. */
    std::string root;
    /** -d; empty when not given (single-file mode then uses "cove-out"). */
    std::string out_dir;
    /** -o; empty when not given. */
    std::string output;
    /** --cc; empty when not given. */
    std::string cc;
    std::vector<std::string> cflags;
    bool warnings_as_errors = false;
    bool release = false;
    std::vector<std::string> program_args;

    /** True when the command works on the enclosing project rather than on a file. */
    bool project_mode() const;
};

/** True if `word` is one of the commands Options::command accepts. */
bool is_command(const std::string &word);

/**
 * Parse the arguments after the program name, starting with the command, and apply the rules of docs/build.md.
 *
 * @returns false on misuse; the error is already reported, and the caller prints the usage text.
 */
bool parse_options(const std::vector<std::string> &args, Options &opts);

/** Print the usage text of `cove help`. */
void print_usage(std::ostream &out);

} // namespace cove
```

`project_mode()` is `entry.empty() && command != "init"`.

### `src/project/toml.h` (new)

```cpp
namespace cove {

enum class TomlKind : uint8_t {
    String,
    Boolean,
    List,
};

/** One value with its location. Only the member that matches `kind` is meaningful. */
struct TomlValue {
    TomlKind kind = TomlKind::String;
    Loc loc;
    std::string text;
    bool boolean = false;
    std::vector<TomlValue> items;
};

struct TomlEntry {
    std::string key;
    Loc key_loc;
    TomlValue value;
};

/** A [section]; `name` is the dotted path ("profile.debug"), empty for the keys before the first header. */
struct TomlTable {
    std::string name;
    Loc loc;
    std::vector<TomlEntry> entries;
};

/** Tables in file order; tables[0] is always the unnamed table of keys before the first header. */
struct TomlDocument {
    std::vector<TomlTable> tables;
};

/**
 * Parse the TOML subset of docs/build.md.
 *
 * @returns false at the first syntax error, which is already reported at its location.
 */
bool parse_toml(const SourceFile &file, TomlDocument &out);

} // namespace cove
```

### `src/project/project.h` (new)

```cpp
namespace cove {

inline constexpr const char *PROJECT_FILE = "cove.project";
/** The module root, relative to the project directory. */
inline constexpr const char *SOURCE_DIR = "source";
/** The entry module's file, relative to the project directory. */
inline constexpr const char *ENTRY_FILE = "source/main.cove";
inline constexpr const char *BUILD_DIR = "build";
/** Subdirectory of build/<profile>/ holding the generated C. */
inline constexpr const char *GENERATED_C_DIR = "c";
/** Subdirectory of build/<profile>/ reserved for object files (used by the incremental-builds plan). */
inline constexpr const char *OBJECT_DIR = "obj";

enum class Profile : uint8_t {
    Debug,
    Release,
};

/** "debug" or "release": the directory name under build/ and the [profile.*] section name. */
const char *profile_name(Profile profile);

struct ProfileSettings {
    std::vector<std::string> cflags;
    std::vector<std::string> ldflags;
};

/** A checked cove.project. Defaults are those of the key table in docs/build.md. */
struct Project {
    /** The parsed file; kept so locations stay valid. */
    std::unique_ptr<SourceFile> file;
    std::string name;
    std::string version;
    /** [build] cc; empty when not given. */
    std::string cc;
    std::vector<std::string> cflags;
    std::vector<std::string> ldflags;
    std::vector<std::string> libs{MATH_LIBRARY};
    bool warnings_as_errors = false;
    ProfileSettings debug{{"-g"}, {}};
    ProfileSettings release{{"-O2", "-DNDEBUG"}, {}};

    const ProfileSettings &profile(Profile which) const;
};

/** Paths of one profile's build output, relative to the project directory. */
struct BuildPaths {
    /** build/<profile> */
    std::string profile_dir;
    /** build/<profile>/c */
    std::string c_dir;
    /** build/<profile>/<name> */
    std::string exe;
};

/** Why `name` cannot name a project, or an empty string if it can. */
std::string project_name_problem(const std::string &name);

/** The nearest directory at or above `start` (an absolute path) that holds cove.project; empty if none. */
std::filesystem::path find_project_dir(const std::filesystem::path &start);

/**
 * Read and check a project file.
 *
 * @param path - the file to read; also its name in diagnostics.
 * @returns false if it cannot be read or has errors; every error is already reported.
 */
bool load_project(const std::string &path, Project &project);

/** The C compiler settings of one profile, before command-line options are applied. */
CcOptions project_cc_options(const Project &project, Profile profile);

BuildPaths build_paths(const Project &project, Profile profile);

} // namespace cove
```

The default member initializers of `Project::debug` and `Project::release` carry comments with the reasons in the footnote on profile defaults.

### `src/project/init.h` (new)

```cpp
namespace cove {

/**
 * Create a project, for `cove init` (docs/build.md).
 *
 * @param dir - directory to create the project in; empty means the current directory.
 * @returns false if it refused or failed; the error is already reported.
 */
bool init_project(const std::string &dir);

} // namespace cove
```

---

## Internal Structure

### Templates written by `cove init`

`cove.project`, with `<name>` replaced:

```toml
# Cove project file. See docs/build.md for every key.

[project]
name = "<name>"
version = "0.1.0"

[build]
libs = ["m"]
```

`source/main.cove`:

```
import c "stdio.h";

int main() {
    printf("hello cove\n");
    return 0;
}
```

`.gitignore`:

```
/build/
```

Each file ends with a single newline. Keep the templates as raw-string constants in `init.cpp`'s anonymous namespace.

### `main.cpp` after the change

```cpp
/** What one build does, filled from the command line (single-file mode) or from cove.project (project mode). */
struct BuildRequest {
    std::string entry;
    /** Empty means the entry file's directory. */
    std::string root;
    std::string c_dir;
    /** Empty means generate C only (`emit`). */
    std::string exe;
    CcOptions cc;
};

bool run_frontend(Program &program);                                 // unchanged
bool build(const BuildRequest &request, Program &program);           // frontend, emit to c_dir, compile_and_link if exe set
int build_and_run(BuildRequest request, Program &program,
                  const std::vector<std::string> &program_args);     // single-file: temp dir, as today
int run_file_command(const Options &opts);                           // today's run_command, via BuildRequest
int run_project_command(const Options &opts);                        // new
```

`run_file_command` fills the request exactly as today: `c_dir = opts.out_dir` or `"cove-out"` when empty, `exe = opts.output` or the entry's stem, `cc = {opts.cc or default_c_compiler(), opts.cflags, {}, {MATH_LIBRARY}}`.

`run_project_command` reads as a summary; each step is its own function in the anonymous namespace:

```cpp
int run_project_command(const Options &opts) {
    fs::path start = fs::current_path();
    fs::path dir = find_project_dir(start);

    if (dir.empty()) {
        error_general("no cove.project found in '" + start.string() + "' or any parent directory; "
                      "run 'cove init' to create a project, or name a .cove file");

        return EXIT_USAGE;
    }

    if (!enter_directory(dir)) {          // fs::current_path(dir, ec); error_general on failure
        return EXIT_COMPILE_ERROR;
    }

    if (opts.command == "clean") {
        return clean_project() ? 0 : EXIT_COMPILE_ERROR;   // fs::remove_all(BUILD_DIR, ec)
    }

    Project project;

    if (!load_project(PROJECT_FILE, project)) {
        return EXIT_COMPILE_ERROR;
    }

    Profile profile = opts.release ? Profile::Release : Profile::Debug;
    BuildPaths paths = build_paths(project, profile);
    BuildRequest request = project_build_request(project, profile, paths, opts);
    set_warnings_as_errors(opts.warnings_as_errors || project.warnings_as_errors);
    // load_program(request.entry, request.root, program), then:
    //   deps  -> print_module_graph
    //   emit  -> clear paths.c_dir, build with request.exe cleared
    //   build -> clear paths.c_dir, build
    //   run   -> clear paths.c_dir, build, then run_built_program(paths.exe, start, opts.program_args)
}
```

- `project_build_request` sets `entry = ENTRY_FILE`, `root = SOURCE_DIR`, `c_dir = paths.c_dir`, `exe = paths.exe`, `cc = project_cc_options(project, profile)`, then applies the command line: `opts.cc` replaces `cc.command` when not empty, and `opts.cflags` are appended to `cc.cflags`.
- `clear_generated_c(paths)` is `fs::remove_all(paths.c_dir, ec)`; on error, `error_general("cannot remove '<c_dir>': <message>")` and exit 1. `emit_program` recreates it.
- `run_built_program` makes `exe` absolute with `fs::absolute` while still in the project directory, changes back to `start` (ignoring a failure, for example if `start` was deleted), and returns `run_process({exe, args…})`.
- `main` handles `help` as today. With no arguments it calls `find_project_dir(fs::current_path())`: none found prints the usage to stderr and returns `EXIT_USAGE`; otherwise the arguments become `{"build"}`. Then `is_command(args[0])` and `parse_options` (usage on failure, exit 2), then `init` → `init_project(opts.init_dir) ? 0 : 1`, project mode → `run_project_command`, else `run_file_command`.

### `parse_options`

The loop at [src/main.cpp:85](src/main.cpp#L85) stays, with three changes: `--release` sets `opts.release`; each option seen is pushed to a local `std::vector<std::string> seen` (`--` included, as `"--"`); and the positional goes to `entry`, or to `init_dir` for `init`. After the loop, `check_command_rules(opts, seen)` applies the option-rule table in this order: `init` and `clean` reject any entry in `seen`; `clean` rejects a positional; project mode rejects `-o`, `-d` and `--root`; single-file mode rejects `--release`. A second positional stays `unexpected argument '<arg>'`. `parse_options` no longer fails when `entry` is empty.

The usage text (`print_usage`):

```
usage: cove [command] [options] [file.cove] [-- program arguments]

In a project (a directory with a cove.project file, or any directory below it):
  cove            build the project (same as cove build)
  init [DIR]      create a project in DIR, or in the current directory
  build           build build/<profile>/<name>
  run             build, then run; arguments after -- go to the program
  emit            write the generated C to build/<profile>/c
  deps            print the module graph and build order
  clean           delete build/

On a single file and the modules it imports:
  deps|emit|build|run <file.cove>

options:
  --release       use the release profile instead of debug (projects only)
  --root DIR      source root (single file; default: the file's directory)
  -d DIR          directory for generated C (single file; default: cove-out)
  -o FILE         executable to write (single file; default: the file's name without .cove)
  --cc CMD        C compiler (default: the project's cc, else $CC, else cc)
  --cflag FLAG    extra C compiler flag; repeatable
  -Werror         make cove's warnings errors (for the C compiler's, use --cflag -Werror)
```

### `toml.cpp`

`class TomlParser` in the anonymous namespace holds `_file`, `_text`, `_pos`, `_line`, `_col` and the same `peek(ahead)`, `advance(count)` and `here()` as `Lexer`. `parse(TomlDocument &out)` loops over lines: skip spaces and tabs; then a comment, a newline (`\n` or `\r\n`), a `[` header, or a key. Split it into `parse_header`, `parse_entry`, `parse_value`, `parse_basic_string`, `parse_literal_string`, `parse_list` and `expect_line_end`. Inside a list, newlines and comments count as whitespace. Every error calls `fatal(loc, message)`; `parse_toml` catches `FatalError` and returns false. Duplicate keys and headers are found while parsing, by searching the current table's entries and `out.tables`.

### `project.cpp`

`class ProjectReader` in the anonymous namespace walks `TomlDocument::tables` and dispatches on the table name to `read_project`, `read_build` and `read_profile(table, ProfileSettings &)`. Value readers `read_string`, `read_string_list` and `read_bool` report with `error(loc, …)` and continue, so every problem is reported. `load_project` calls `load_source` (on failure, `error_general("cannot read '<path>'")`), `parse_toml`, then the reader, and returns `error_count()` unchanged from before the reader ran. `find_project_dir` checks `fs::is_regular_file(dir / PROJECT_FILE)` from `start` upward until `dir == dir.parent_path()`.

### `tests/run.sh` addition

Add after the `tests/deps` loop:

```bash
# Run one tests/project case in $2, a fresh copy of its before/ directory.
run_project_case() {
    local dir=$1 work=$2 line sub args status=0 count=0 total
    total=$(wc -l <"$dir/commands")
    : >"$TMP/stdout"
    : >"$TMP/stderr"

    while IFS= read -r line || [ -n "$line" ]; do
        count=$((count + 1))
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

        if [ $status -ne 0 ] && [ $count -lt "$total" ]; then
            echo "command $count failed: $line" >>"$TMP/stderr"
            return 1
        fi
    done <"$dir/commands"

    if [ -f "$dir/expect" ]; then
        [ $status -ne 0 ] && grep -qF -- "$(cat "$dir/expect")" "$TMP/stderr" ||
            { echo "expected failure containing: $(cat "$dir/expect")" >>"$TMP/stderr"; return 1; }
    elif [ $status -ne 0 ]; then
        return 1
    fi

    if [ -f "$dir/expected.txt" ] && [ "$(cat "$TMP/stdout")" != "$(cat "$dir/expected.txt")" ]; then
        diff "$TMP/stdout" "$dir/expected.txt" >>"$TMP/stderr"
        return 1
    fi

    if [ -d "$dir/after" ]; then
        while IFS= read -r file; do
            cmp -s "$dir/after/$file" "$work/$file" || { echo "differs or missing: $file" >>"$TMP/stderr"; return 1; }
        done < <(cd "$dir/after" && find . -type f)
    fi

    if [ -f "$dir/exists" ]; then
        while IFS= read -r path; do
            if [ "${path:0:1}" == "!" ]; then
                [ ! -e "$work/${path:1}" ] || { echo "should not exist: ${path:1}" >>"$TMP/stderr"; return 1; }
            else
                [ -e "$work/$path" ] || { echo "missing: $path" >>"$TMP/stderr"; return 1; }
            fi
        done <"$dir/exists"
    fi
}

for dir in tests/project/*/; do
    [ -d "$dir" ] || continue
    work="$TMP/project/$(basename "$dir")"
    mkdir -p "$work"
    [ -d "$dir/before" ] && cp -R "$dir/before/." "$work"

    if run_project_case "$dir" "$work"; then
        pass=$((pass + 1))
    else
        report_failure "project/$(basename "$dir")"
    fi
done
```

`wc -l` counts newline-terminated lines, so every `commands` file must end with a newline. Add the category to the header comment at [tests/run.sh:3](tests/run.sh#L3):

```
#   tests/project/<name>/  cove commands (one per line, `@dir` to run from a subdirectory) in a copy of before/; see docs/build.md and the plan's harness table
```

---

## Ordered Implementation Steps

1. **Move the process helpers.** `git mv src/backend/cc.h src/support/process.h` and `git mv src/backend/cc.cpp src/support/process.cpp`. Fix the `#include` in `process.cpp` to `"support/process.h"`. Move `EXEC_FAILED_STATUS` from the anonymous namespace into the header as an `inline constexpr`. Add `ProcessOutput` and the `output` parameter: in the child, before `execvp`, when `output == ProcessOutput::Discard`, open `/dev/null` write-only (`<fcntl.h>`) and `dup2` it onto descriptors 1 and 2. In `main.cpp`, include `"support/process.h"`. Check: `make && make test` passes; `grep -rn 'backend/cc.h' src` finds nothing.
2. **Create the C compilation step.** Create `src/backend/cc.{h,cpp}` with `MATH_LIBRARY`, `CcOptions`, `default_c_compiler` and `compile_and_link` as in Public API, moving the body of `compile_c` and `C_STANDARD_FLAG` from `main.cpp`. Build the argv in the order shown in "Command-line options override the project file". Keep the failure message `C compiler '<command>' failed` (plus ` to start` for a negative status). Delete `compile_c` from `main.cpp` and call `compile_and_link` from `build` with `CcOptions{cc, opts.cflags, {}, {MATH_LIBRARY}}`, where `cc` is `opts.cc` or `default_c_compiler()`. Check: `make test` passes; `grep -rn '"-lm"' src` finds nothing.
3. **Move `write_file` and add `warning_general`.** Move `write_file` from [src/backend/emit_c.cpp:541](src/backend/emit_c.cpp#L541) into `src/support/source.{h,cpp}` with a `std::string` path; `emit_program` calls `write_file((dir / name).string(), …)`. Add `warning_general` to `src/support/diag.{h,cpp}`, implemented as `warning(Loc{}, message)`. Check: `make test` passes.
4. **Split option parsing out of `main.cpp`, with no behaviour change.** Create `src/options.{h,cpp}` holding `Options` (with the new fields, unused so far), `EXIT_USAGE`, `is_command`, `take_option_value`, `parse_options` and `print_usage` (today's text for now). `out_dir` now defaults to empty. In `main.cpp`, add `BuildRequest`, change `build` and `build_and_run` to take it, and rename `run_command` to `run_file_command`, which fills the request as described in Internal Structure. Check: `make test` passes, and `cove emit tests/run/hello/main.cove` still writes `cove-out/`.
5. **Add the project test harness and cases.** Add `run_project_case` and its loop to `tests/run.sh`, plus the header comment line. Create every case in [Addendum: Test cases](#addendum-test-cases). Check: `make test` shows all old cases passing and the new ones failing, except `bare_cove_without_project` and `single_file_in_project`, which already pass.
6. **Write the TOML-subset parser.** Create `src/project/toml.{h,cpp}` per Public API and Internal Structure, with the messages of the syntax tables. Check: `make` passes the clang-tidy gate.
7. **Write the project reader.** Create `src/project/project.{h,cpp}` per Public API, with the key table, the checking-error table and the project-name rule. `project_cc_options` returns `command = cc` or `default_c_compiler()`, `cflags = [build] cflags + profile cflags`, `ldflags = [build] ldflags + profile ldflags`, `libs`. `build_paths` returns `build/<profile>`, `build/<profile>/c` and `build/<profile>/<name>`, formed from `BUILD_DIR`, `profile_name` and `GENERATED_C_DIR`. `project_name_problem` compares the name, ignoring letter case, with `GENERATED_C_DIR` and `OBJECT_DIR`. Check: `make` passes.
8. **Write `cove init`.** Create `src/project/init.{h,cpp}` with the steps, templates, `.gitignore` rule and git setup of "`cove init` creates files but never overwrites one". Use `load_source` to read an existing `.gitignore` and `write_file` for every write. Check: `make` passes.
9. **Extend option parsing.** In `src/options.cpp`: accept `init` and `clean` in `is_command`, parse `--release`, record `seen`, route the positional, add `check_command_rules`, and replace the usage text with the one in Internal Structure. Check: `cove clean --release` prints `'clean' does not take the option '--release'` and exits 2.
10. **Add project mode to `main.cpp`.** Implement `run_project_command` and its helpers (`enter_directory`, `clean_project`, `project_build_request`, `clear_generated_c`, `run_built_program`) and the new dispatch in `main`, as in Internal Structure. Check: `make test` passes every case, old and new.
11. **Check by hand** the behaviours marked manual in Expected Behaviour.
12. **Write the documentation** listed in Documentation Impact. Check: every command shown in `docs/build.md`, `README.md` and the tour's new subsection runs as written against `build/debug_checked/cove`.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Move (from `src/backend/cc.h`) and modify | `src/support/process.h` |
| Move (from `src/backend/cc.cpp`) and modify | `src/support/process.cpp` |
| Create (new content at the freed path) | `src/backend/cc.h` |
| Create (new content at the freed path) | `src/backend/cc.cpp` |
| Modify | `src/backend/emit_c.cpp` |
| Modify | `src/support/source.h` |
| Modify | `src/support/source.cpp` |
| Modify | `src/support/diag.h` |
| Modify | `src/support/diag.cpp` |
| Create | `src/options.h` |
| Create | `src/options.cpp` |
| Modify | `src/main.cpp` |
| Create | `src/project/toml.h` |
| Create | `src/project/toml.cpp` |
| Create | `src/project/project.h` |
| Create | `src/project/project.cpp` |
| Create | `src/project/init.h` |
| Create | `src/project/init.cpp` |
| Modify | `tests/run.sh` |
| Create | `tests/project/*/` (every case in the addendum) |
| Create | `docs/build.md` |
| Modify | `docs/tour.md` |
| Modify | `README.md` |
| Modify | `CLAUDE.md` |

The Makefile needs no change: it finds every `src/**/*.cpp` ([Makefile:23](Makefile#L23)).

---

## Expected Behaviour

Unless marked manual, each behaviour is a `tests/project/` case in the addendum (case name in brackets).

**`cove init`**
- `cove init demo` creates `demo/cove.project`, `demo/source/main.cove` and `demo/.gitignore` from the templates, prints `created project 'demo'`, and `cove run` inside `demo` prints `hello cove`, writing `build/debug/demo` and `build/debug/c/main.c`. [init_new_directory]
- `cove init` in an existing directory `hello` names the project `hello` and leaves other files alone. [init_current_directory]
- `cove init` where `cove.project` exists fails with `cove.project already exists` and leaves it unchanged. [init_existing_project]
- An existing `source/main.cove` is kept, and an existing `.gitignore` gets `/build/` appended. [init_keeps_files]
- `cove init inner` inside a project created by `cove init outer` creates no `outer/inner/.git`. [init_nested_git]
- `cove init my.app` fails with `'my.app' is not a valid project name` and creates nothing; `cove init c` fails with `'c' cannot be a project name`. [init_bad_name, init_reserved_name]
- Manual: with git installed, `cove init x` in a directory outside any work tree creates `x/.git`.
- Manual: `PATH=/nonexistent /abs/path/to/cove init x` succeeds, prints nothing about git, and creates no `x/.git`.
- Manual: if `git init` fails (for example, `x/.git` exists as a plain file), cove prints `cove: warning: 'git init' failed; the project was created without a git repository` and exits 0.

**Building and running**
- `cove build` and `cove run` from `source/net/` build the project at the top; generated C lands in `build/debug/c/` and nothing is written under `source/`. [build_from_subdirectory]
- `cove` with no arguments from `source/` builds `build/debug/app`. [bare_cove_builds]
- `cove run -- one two` passes the arguments, and the program's current directory is the one `cove` was started in. [run_arguments]
- Debug and release use their profile flags on top of `[build] cflags`; both executables exist side by side. [profiles]
- `--cc` beats `[build] cc`, and `--cflag` is added after the project's flags. [command_line_overrides]
- `[build] cc` is used when no `--cc` is given. [project_cc_used]
- Manual: in a project without `cc`, `CC=no-such-cc cove build` fails with `C compiler 'no-such-cc' failed`; with `cc = "cc"` in `[build]`, the same command succeeds.
- `cove emit` writes `build/debug/c/main.c` and no executable. [emit_only]
- `cove deps` from `source/net/` prints paths relative to the project directory. [deps_from_subdirectory]
- `werror = true` makes an ignored result an error, reported as `source/main.cove:4:5: …` from a subdirectory. [werror_and_paths]
- `cove clean` with no `build/` succeeds; after a build, it removes `build/` and keeps everything else. [clean]
- `cove run tools/hello.cove` inside a project uses single-file mode and writes no `build/`. [single_file_in_project]
- Manual: after renaming `source/net/greet.cove` to `source/net/hi.cove` (and fixing the import), `cove build` leaves no `build/debug/c/net__greet.c`.

**Errors**
- `cove build` with no project above fails with `no cove.project found`, exit 2; `cove` with no arguments and no project prints the usage, exit 2. [no_project, bare_cove_without_project]
- `-o` in project mode, `--release` with a file and `clean --release` are rejected. [project_rejects_output, release_needs_project, clean_takes_no_options]
- Each project-file error in the addendum's error table prints the exact `cove.project:LINE:COL: error: …` text. [file_* cases]

---

## Verification

- `make` (clang-tidy is an error gate) and `make PROFILE=release`.
- `make test`: every old case and every `tests/project/` case passes.
- `grep -rn 'backend/cc.h' src` lists only `backend/cc.cpp`, `main.cpp` and `project/project.h` (for `CcOptions`), and `grep -rn 'run_process\|split_command' src` lists only `support/process.*`, `backend/cc.cpp`, `main.cpp` and `project/init.cpp`.
- The manual checks in Expected Behaviour, using `build/debug_checked/cove`.
- A manual run of `cove init demo && cd demo && cove && ./build/debug/demo && cove run --release && cove clean`, from a directory outside the repository.

---

## Documentation Impact

- **`docs/build.md` (new).** Sections: *Projects* (what a project is, the layout tree, how `cove` finds `cove.project` by walking up); *Creating a project* (`cove init [DIR]`, the three templates, the never-overwrite table, the git rule); *Commands* (the mode table and the option-rule table); *The project file* (the TOML subset with the accepted-syntax table, the key table, a full example with both profiles); *Profiles* (defaults, replacement rule); *How the C compiler is called* (the argument order and the worked command line, the precedence table, `$CC`); *Build output* (the `build/` tree; note that the follow-up adds `obj/`); *Single-file mode* (today's behaviour, `cove-out`, `-o`, `--root`, the temporary directory of `cove run`); *Exit statuses*. Use the tables from this plan as they are.
- **`README.md`.** Add a quick start below the build commands: `build/debug_checked/cove init hello`, `cd hello`, `…/cove run`; add `- [Building programs](docs/build.md)` to the link list.
- **`docs/tour.md`.** Add a subsection `### Projects` at the end of section 2, after "Under the hood…" ([docs/tour.md:92](docs/tour.md#L92)): `cove init shapes` creates `shapes/cove.project` and `shapes/source/main.cove`; the shapes files go under `source/`, which is the source root; `cove run` builds and runs from anywhere inside; link to `build.md`. Section 1's and section 8's `cove run <file>.cove` stay, since single-file mode stays.
- **`CLAUDE.md`.** Replace the CLI line in "Building and testing" with `` CLI: `cove [init|build|run|emit|deps|clean] [--release] [-Werror]` in a project, `cove deps|emit|build|run <file.cove>` for a single file; see `cove help` and `docs/build.md`. `` Add to the `make test` sentence: `` each `tests/project/<name>/` runs the cove commands in `commands` in a copy of `before/` and checks `expected.txt`, `expect`, `after/` and `exists`. `` Add an architecture item before item 1: `` 0. **Driver** (`src/main.cpp`, `src/options.cpp`, `src/project/`): in single-file mode the entry file is given; in project mode `cove.project` (a TOML subset parsed by `src/project/toml.cpp`) gives the name, compiler, flags and libraries, the entry is `source/main.cove`, the module root `source/`, and the output `build/<profile>/`. C compilation happens only in `src/backend/cc.cpp`; processes run through `src/support/process.cpp`. `` Add to item 5 that the driver hands the generated `.c` files to `compile_and_link`.
- **`docs/spec.md`.** No change: the spec covers the language, and the module root rule in section 2 already holds.
- `NOTES.md` is an untracked file in the main tree and is not touched by this plan.

---

## Potential Challenges

- **Changing the current directory is process-wide.** Do it once, right after `find_project_dir`, before any path is formed; project mode rejects `-o`, `-d` and `--root`, so no command-line path needs rebasing.
- **`cove run` must restore the directory before starting the program,** and must make the executable path absolute first, or `build/debug/app` will not be found from the user's directory.
- **Fixture `.gitignore` files are real `.gitignore` files** inside the repository (`tests/project/init_keeps_files/before/old/.gitignore` ignores `*.o` there); keep their patterns harmless and stage them by name.
- **The `commands` files are word-split without quoting,** like `flags`; no test argument may contain a space. Literal quotes go in `cove.project` instead, as the `profiles` case does.
- **`wc -l` in the harness** undercounts a `commands` file without a final newline, which would treat the last command as an early one; every `commands` file ends with a newline.
- **`git init` may print a hint about the default branch name** on stderr on some git versions. No test checks init's stderr, so the hint is harmless.
- **clang-tidy and `-Werror=missing-prototypes`:** every helper that is not in a header goes in an anonymous namespace, as in the existing files.

---

## Critical Files

- [src/main.cpp](src/main.cpp) — the driver being extended; `parse_options` and `compile_c` move out of it.
- [src/backend/cc.cpp](src/backend/cc.cpp) — `run_process`, moving to `src/support/process.cpp`.
- [src/modules/imports.cpp](src/modules/imports.cpp) — `ImportScanner` and `scan_import_section`, the precedent for a small hand-written parser that reports with `fatal()` and catches `FatalError`.
- [src/lex/lexer.cpp](src/lex/lexer.cpp) — `peek`, `advance` and `here`, the cursor the TOML parser copies.
- [src/support/diag.h](src/support/diag.h), [src/support/diag.cpp](src/support/diag.cpp) — `error`, `error_general`, `fatal`, and how locations print.
- [src/support/source.h](src/support/source.h) — `SourceFile`, `Loc`, `load_source`.
- [src/backend/emit_c.cpp](src/backend/emit_c.cpp) — `write_file` and `emit_program`.
- [src/modules/module_graph.cpp](src/modules/module_graph.cpp) — `load_program`, which takes the entry and root unchanged.
- [tests/run.sh](tests/run.sh) — the categories the new one mirrors.
- [CLAUDE.md](CLAUDE.md) and `~/.claude/CODE_CONVENTIONS.md` — doc comments on every function, blank-line rules, braces, documented constants.

---

## Non-Goals

- Incremental and parallel C compilation, object files and `-j N`: the follow-up plan `incremental-builds.md`.
- Libraries, several executables per project, workspaces, dependencies between projects, `cove install`, `cove test`: no requirement yet, and each would need more of TOML than this subset.
- Custom profiles beyond debug and release, and per-profile `cc`, `libs` or `werror`.
- Configurable `entry` and `root` keys, and `-o`, `-d` or `--root` in project mode.
- Quoting inside `cc` or `--cc` commands: `split_command` stays whitespace-only.
- Converting `tests/run/` cases to projects; they keep using single-file mode.
- Windows support; `run_process` is POSIX.

---

## Decisions

Made with the user before drafting; not to be reopened during implementation.

1. **Format.** `cove.project` is a small TOML subset (`key = value`, `[sections]`, strings, lists of strings, booleans, `#` comments) parsed by our own code with no third-party dependency. If more is needed later, switch formats. There is no build file written in Cove.
2. **Layout.** Sources live in `source/`, which is the module root, so `source/net/http.cove` is module `net::http`. Build output goes to `build/<profile>/`.
3. **Profiles and libraries.** There are debug and release profiles. The hard-coded `-lm` becomes the `libs` list. The plan's call: `libs` defaults to `["m"]` when absent, and `cove init` writes `libs = ["m"]` explicitly.[^libs-default]
4. **Single-file mode stays,** including `cove emit` and `cove run hello.cove`; `tests/run.sh` relies on it.
5. **Documentation** goes in a new `docs/build.md`, not in `docs/spec.md`. CLAUDE.md, README and the tour are updated where they describe the CLI.
6. **No Makefile.** Compiling and running a Cove project depends on nothing but `cove.project` and a C compiler.
7. **Incremental and parallel builds** are a separate follow-up plan, `incremental-builds.md`, which builds on this layout and on `compile_and_link`.

## Open Questions

Each has a default that this plan implements; the user may change any before implementation starts.

1. **`[build] cc` beats `$CC`.** Recommended for reproducible builds; the alternative lets the environment override the file.[^cc-precedence]
2. **`-o`, `-d` and `--root` are errors in project mode.** Recommended to keep one layout; the alternative honours `-o` as a copy destination.[^reject-paths]
3. **Release adds `-DNDEBUG`,** disabling `assert`. Recommended to match CMake's Release; the alternative is `-O2` alone.[^profile-defaults]
4. **`cove` with no arguments outside a project prints the usage** and exits 2, as today.[^bare-usage]
5. **Diagnostics in project mode show paths relative to the project directory** (`source/main.cove:4:5`), as cargo does, rather than relative to the current directory.[^chdir]
6. **Unknown keys are errors,** not warnings.[^unknown-keys]
7. **`c` and `obj` cannot be project names.**[^reserved-names]

---

## Addendum: Test cases

Every case lives in `tests/project/<name>/`. "App fixture" means a `before/` with these three files:

`before/cove.project`:

```toml
[project]
name = "app"
```

`before/source/main.cove`:

```
import net::greet;

int main() {
    greet::hello();
    return 0;
}
```

`before/source/net/greet.cove`:

```
import c "stdio.h";

void hello() { printf("hello from net::greet\n"); }
```

Every file ends with a newline. In the tables, `⏎` separates lines of one file.

### Init and build cases

| Case | `before/` | `commands` | Checks |
|---|---|---|---|
| `init_new_directory` | none | `init demo` ⏎ `@demo run` | `expected.txt`: `created project 'demo'` ⏎ `hello cove`. `after/demo/cove.project`, `after/demo/source/main.cove`, `after/demo/.gitignore`: the three templates with `<name>` = `demo`. `exists`: `demo/build/debug/demo` ⏎ `demo/build/debug/c/main.c` |
| `init_current_directory` | `hello/notes.txt` = `keep me` | `@hello init` | `expected.txt`: `created project 'hello'`. `after/hello/notes.txt` = `keep me`; `after/hello/cove.project` = template with `hello` |
| `init_existing_project` | `cove.project` = `# mine` | `init` | `expect`: `cove.project already exists`. `after/cove.project` = `# mine`. `exists`: `!source` |
| `init_keeps_files` | `old/.gitignore` = `*.o`; `old/source/main.cove` = hello program printing `old main` | `@old init` ⏎ `@old run` | `expected.txt`: `created project 'old'` ⏎ `old main`. `after/old/.gitignore` = `*.o` ⏎ `/build/`; `after/old/source/main.cove` = the `before/` copy |
| `init_nested_git` | none | `init outer` ⏎ `@outer init inner` | `expected.txt`: `created project 'outer'` ⏎ `created project 'inner'`. `exists`: `outer/inner/cove.project` ⏎ `!outer/inner/.git` |
| `init_bad_name` | none | `init my.app` | `expect`: `'my.app' is not a valid project name`. `exists`: `!my.app` |
| `init_reserved_name` | none | `init c` | `expect`: `'c' cannot be a project name`. `exists`: `!c` |
| `build_from_subdirectory` | app fixture | `@source/net build` ⏎ `@source/net run` | `expected.txt`: `hello from net::greet`. `exists`: `build/debug/app` ⏎ `build/debug/c/net__greet.c` ⏎ `build/debug/c/cove_types.h` ⏎ `!source/net/cove-out` |
| `bare_cove_builds` | app fixture | `@source` | `exists`: `build/debug/app` |
| `run_arguments` | `cove.project` as in the app fixture; `source/main.cove` = the program below | `@source run -- one two` | `expected.txt`: `in source` ⏎ `one` ⏎ `two` |
| `profiles` | `cove.project` and `source/main.cove` below | `run` ⏎ `run --release` | `expected.txt`: `debug 1` ⏎ `release 1`. `exists`: `build/debug/app` ⏎ `build/release/app` |
| `command_line_overrides` | `cove.project` = app's plus `[build]` ⏎ `cc = "no-such-compiler"`; `source/main.cove` = the `profiles` program with the `printf` line replaced by `printf("%d\n", EXTRA);` | `run --cc cc --cflag -DEXTRA=7` | `expected.txt`: `7` |
| `project_cc_used` | same `cove.project` as `command_line_overrides`; app's `source/` | `build` | `expect`: `C compiler 'no-such-compiler' failed` |
| `emit_only` | app fixture | `emit` | `exists`: `build/debug/c/main.c` ⏎ `!build/debug/app` |
| `deps_from_subdirectory` | app fixture | `@source/net deps` | `expected.txt`: the `deps` output below |
| `werror_and_paths` | `cove.project` = app's plus `[build]` ⏎ `werror = true`; `source/main.cove` below | `@source build` | `expect`: `source/main.cove:4:5: error: result of 'parse()' is unused; cast it to (void) to discard it (spec 6) [-Werror]` |
| `clean` | app fixture | `clean` ⏎ `build` ⏎ `clean` | `exists`: `!build` ⏎ `cove.project` ⏎ `source/main.cove` |
| `single_file_in_project` | app fixture plus `tools/hello.cove` printing `single file` | `run tools/hello.cove` | `expected.txt`: `single file`. `exists`: `!build` |
| `no_project` | none | `build` | `expect`: `no cove.project found` |
| `bare_cove_without_project` | none | an empty line | `expect`: `usage: cove` |
| `project_rejects_output` | app fixture | `build -o x` | `expect`: `'-o' cannot be used with a project` |
| `release_needs_project` | `main.cove` = the hello program | `build --release main.cove` | `expect`: `'--release' only applies to a project` |
| `clean_takes_no_options` | app fixture | `clean --release` | `expect`: `'clean' does not take the option '--release'` |

`run_arguments` `source/main.cove`:

```
import c "stdio.h";

int main(int argc, char **argv) {
    FILE *f = fopen("main.cove", "r");

    if (f != nullptr) {
        printf("in source\n");
        fclose(f);
    }

    for (int i = 1; i < argc; i++) {
        printf("%s\n", argv[i]);
    }

    return 0;
}
```

`profiles` `cove.project` (it also exercises a multi-line list, a comment, a trailing comma and both string kinds):

```toml
[project]
name = "app"

[build]
cflags = [
    "-DBASE=1",  # every profile
]

[profile.debug]
cflags = ["-DPROFILE=\"debug\""]

[profile.release]
cflags = ['-DPROFILE="release"']
```

`profiles` `source/main.cove` (`PROFILE` and `BASE` are C macros, so the frontend leaves them to the C compiler):

```
import c "stdio.h";

int main() {
    printf("%s %d\n", PROFILE, BASE);
    return 0;
}
```

`deps_from_subdirectory` `expected.txt`:

```
modules:
  main (source/main.cove)
    import net::greet
  net::greet (source/net/greet.cove)
    import c "stdio.h"
build order:
  1. net::greet
  2. main
```

`werror_and_paths` `source/main.cove`:

```
int parse() { return 1; }

int main() {
    parse();
    return 0;
}
```

### Project-file error cases

Each has `before/cove.project` as shown (lines separated by `⏎`), app's `source/`, `commands` = `build`, and `expect` as shown.

| Case | `cove.project` | `expect` |
|---|---|---|
| `file_unterminated_string` | `[project]` ⏎ `name = "app` | `cove.project:2:8: error: unterminated string` |
| `file_number_value` | `[project]` ⏎ `name = 4` | `cove.project:2:8: error: expected a string, a list of strings, or true or false` |
| `file_duplicate_key` | `[project]` ⏎ `name = "a"` ⏎ `name = "b"` | `cove.project:3:1: error: 'name' is defined twice in [project]` |
| `file_unknown_key` | `[project]` ⏎ `name = "app"` ⏎ (empty) ⏎ `[build]` ⏎ `cflag = ["-g"]` | `cove.project:5:1: error: unknown key 'cflag' in [build]` |
| `file_wrong_type` | `[project]` ⏎ `name = "app"` ⏎ (empty) ⏎ `[build]` ⏎ `werror = "yes"` | `cove.project:5:10: error: 'werror' must be true or false` |
| `file_link_flag_in_libs` | `[project]` ⏎ `name = "app"` ⏎ (empty) ⏎ `[build]` ⏎ `libs = ["-lm"]` | `cove.project:5:9: error: write library names without '-l': 'm', not '-lm'` |
| `file_unknown_profile` | `[project]` ⏎ `name = "app"` ⏎ (empty) ⏎ `[profile.fast]` | `cove.project:4:1: error: unknown section [profile.fast]; the profiles are [profile.debug] and [profile.release]` |
| `file_missing_name` | `[project]` ⏎ `version = "1.0"` | `cove: error: cove.project has no 'name' in [project]` |
| `file_bad_name` | `[project]` ⏎ `name = "my app"` | `cove.project:2:8: error: 'my app' is not a valid project name` |

---

## Notes

[^options-split]: `main.cpp` would grow from 259 to roughly 450 lines with project mode added, and option parsing is the part that changes most (new commands, mode-dependent rules) and that the follow-up extends again with `-j N`. A separate `src/driver/` directory was considered and rejected as more structure than two files need. The pipeline functions stay in `main.cpp` because that is where the codebase already keeps the driver.

[^process-move]: After this change `run_process` has three users (the C compiler call, `cove run`, and git in `cove init`), and only one of them is about C compilation, so it belongs in `src/support/` next to the other shared helpers. Moving it frees `backend/cc.{h,cpp}`, whose name already describes the C compiler step, to hold that step. Keeping both in `backend/cc.cpp` would make `src/project/init.cpp` include a backend header to run git.

[^cc-seam]: The follow-up `incremental-builds.md` must change how C is compiled (one `.o` per module, in parallel, skipped when unchanged, then a link). With every compiler call behind `compile_and_link(CcOptions, c_files, c_dir, source_root, exe)`, the follow-up changes one function body and adds an object directory, and neither mode's driver code changes.

[^toml-own-parser]: Cove's lexer does not fit: it lexes `#` at the start of a line as a preprocessor directive, splits `my-app` into three tokens, uses C escape and number rules, and ignores newlines, which TOML needs to end a key-value pair. Adapting it would add modes to a lexer that every Cove file goes through. The parser is about 250 lines. A third-party TOML library was ruled out by the user (Decision 1). What does get reused is everything around parsing: `SourceFile`, `Loc`, `load_source`, and `error`/`fatal`, so the file's diagnostics look like all others, with excerpt and caret.

[^fatal-parse]: After a syntax error, the parser's position in the file is unreliable, so later errors would mostly be noise; `ImportScanner` stops at the first error for the same reason. The checking pass works on a complete document, so it can report every unknown key and wrong type at once, which saves edit-run cycles, the way the type checker reports all its errors.

[^unknown-keys]: A typo such as `cflag` for `cflags` would otherwise be silently ignored and the build would quietly use the wrong flags. TOML tools differ here: cargo warns about unknown keys. An error is stricter and can be relaxed later without breaking any project file, whereas the reverse would break files that rely on being ignored.

[^fixed-layout]: Every project then looks the same, `cove init` and the docs have one layout to describe, and the follow-up can rely on fixed paths. An `entry` key would raise questions the user has not decided, such as several executables, and can be added later without breaking existing files. The user's layout decision (Decision 2) already fixes `source/` as the module root.

[^libs-default]: Making `m` the default when `libs` is absent keeps project builds and single-file builds linking the same way, so a program that uses `sqrtf` works in both without anyone knowing about glibc's separate libm. `cove init` still writes `libs = ["m"]` so people see where to add libraries. A project that wants no libm writes `libs = []`. On macOS, `-lm` links a stub of libSystem, so the default is harmless there.

[^profile-defaults]: Debug is `-g` with no `-O` flag: the C compiler's default is no optimization, and `-g` plus the generated `#line` directives lets gdb step through `.cove` lines. Release is `-O2`, the same level as the compiler's own `make PROFILE=release` ([Makefile:46](Makefile#L46)) and the usual choice for optimized C, plus `-DNDEBUG`, the convention of CMake's Release type, which turns `assert` off. Warning flags such as `-Wall` are left out of the defaults because generated C can trigger warnings that the user cannot fix in their `.cove` source.

[^profile-replaces]: A profile's `cflags` replaces the built-in default rather than adding to it, so a project can turn off `-DNDEBUG` or choose `-O3` without fighting the default. Flags shared by both profiles go in `[build] cflags`, which always applies. Cargo profile settings behave the same way: a key set in a profile overrides that key's default.

[^ldflags-now]: Today one C compiler call compiles and links, so `cflags` and `ldflags` end up in the same command. The follow-up splits compiling from linking, and then `-L` or `-Wl,…` flags belong only to the link and `-fsanitize=…` to both. Having `ldflags` from the start means no project file has to change when that happens.

[^cc-precedence]: The user's hard requirement is that the project file holds everything needed to build. If `$CC`, an ambient setting, overrode `[build] cc`, the same project could build differently on two machines without anyone editing the file. `$CC` still applies when the file names no compiler, and `--cc` gives an explicit per-invocation override. Make and CMake let the environment win only because they have no other place to put the compiler; cargo's `CC` is read only by build scripts.

[^reject-paths]: `--root` and `-d` would contradict the fixed layout, and `-o` would put the executable outside `build/<profile>/`, where `cove run`, `cove clean` and the follow-up's up-to-date checks expect it. Rejecting them also means no command-line path has to be rebased after cove changes into the project directory. A user who wants a copy elsewhere runs `cp build/release/app …`. Silently ignoring the options was rejected because it hides mistakes.

[^reserved-names]: The executable `build/<profile>/<name>` shares its directory with `build/<profile>/c/` and, after the follow-up, `build/<profile>/obj/`, so a project named `c` or `obj` would collide with a directory. Cargo reserves its build-directory names (`deps`, `build`, `examples`, `incremental`) for the same reason. The comparison ignores letter case because macOS file systems usually do. The name rule itself keeps the executable name a plain file name that needs no quoting in a shell or in `.gitignore`.

[^clear-c-dir]: `emit_program` writes only the current modules' files and never deletes old ones. A leftover `net__greet.h` from a renamed module is harmless for `.c` files, since `compile_and_link` gets an explicit list, but `-I build/debug/c` comes before `-I source`, so a leftover generated header could shadow a C header of the same name in `source/`. Removing the directory before every emit is the simplest correct rule now. The follow-up replaces it with writing only changed files and deleting files no module produces, because removing the directory would defeat its timestamps.

[^chdir]: Without changing directory, paths would be relative to wherever `cove` was started, so the same error would read `../../source/main.cove:4:5` from `source/net/` and `source/main.cove:4:5` from the top. The `#line` directives and banners in the generated C would then differ between runs from different directories, so the follow-up would recompile everything whenever the user built from another directory. Cargo prints paths relative to the workspace root for the same reason. Absolute paths were rejected as noisy in every diagnostic.

[^program-cwd]: A program run with `cove run` usually opens files named relative to where the user is, as with any command. Cargo does the same: `cargo run` keeps the caller's working directory. The `run_arguments` test checks this by having the program open `main.cove` relative to its working directory.

[^bare-usage]: `cove` with no arguments outside a project prints the usage today, and keeping that preserves the most helpful thing a bare command can do for someone who has never used the tool, since the usage lists `cove init`. An error about the missing `cove.project` alone would be less helpful there. `cove build` with no project gets the specific error, because the user clearly meant a project.

[^init-no-overwrite]: Running `cove init` in a directory that already holds code, for example to turn an existing set of `.cove` files into a project, must not destroy anything. Cargo's `cargo init` follows the same rule: it keeps an existing `src/main.rs` and appends to an existing `.gitignore`. Only `cove.project` makes the command refuse, because its presence means a project already exists there (the user's requirement).

[^git-probe]: `git rev-parse --is-inside-work-tree` is git's own answer to "is this directory in a work tree", and it also handles `GIT_DIR`, worktrees and submodules, which a hand-written search for a `.git` entry would get wrong. Running it with output discarded also detects a missing git: `run_process` returns `EXEC_FAILED_STATUS` when `execvp` fails, and the child's `perror` message goes to `/dev/null`. That avoids writing a PATH search. A failing `git init` is a warning, not an error, because the user said git is optional and the project itself was created.

[^data-driven-tests]: The existing categories describe each case with small data files (`expected.txt`, `expect`, `flags`) rather than scripts, so a case can be read at a glance and the harness owns all the shell logic. Project cases need more than one invocation, a working directory and file checks, so the new category adds `commands` with `@dir` prefixes, `after/` and `exists`, while keeping the meaning of `expected.txt` and `expect`. A shell script per case was rejected because it moves logic into every case and drifts from the harness's conventions. There are no C++ unit tests in this repository, so the TOML parser is tested through `cove` like everything else.
