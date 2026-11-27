# Shebang Scripts — Implementation Plan

## Overview

`cove run` becomes usable as the interpreter of an executable script. A file whose first line is `#!/usr/bin/env -S cove run` (or `#!/usr/local/bin/cove run`), with no `.cove` extension and made executable, runs as `./tool a -v`. The kernel then starts `cove run ./tool a -v`, and the program sees `./tool a -v` as its `argv`, with its own exit status, signals and standard input.

Four small changes make that work, each where the matching job is done today:

- The lexer skips a first line that starts with `#!` ([src/lex/lexer.cpp:60](src/lex/lexer.cpp#L60)).
- An entry file that does not end in `.cove` is the module `main` ([src/modules/module_graph.cpp:104](src/modules/module_graph.cpp#L104)).
- In `cove run FILE`, every argument after the file goes to the program ([src/main.cpp:218](src/main.cpp#L218)).
- `cove run FILE` builds in a kept directory under `$XDG_CACHE_HOME/cove/run/`, with the project's incremental build, so an unchanged script compiles nothing. cove then replaces itself with the program by `exec` ([src/main.cpp:447](src/main.cpp#L447), [src/backend/cc.cpp](src/backend/cc.cpp)).

**Budget: at most 110 lines added net in `src/`** (lines added minus lines deleted, comments and blank lines included; about 60 lines of code). The estimate per file is in [Addendum: Size](#addendum-size). Tests and documents are outside the budget. Nothing is split into a second plan: the build cache reuses `compile_incrementally` and fits here.[^no-split]

---

## Decisions Made by the User

- Make scripts possible with `cove run`, as a plan.
- In this iteration there is **no** second executable name (a `cove-script` link checked through `argv[0]`) and **no** detection of how cove was started (`AT_EXECFN` and the like). Either may come later "if things get annoying"; see Non-Goals.

Everything below that is not in this list is this plan's choice and open to change.

---

## Architecture Decisions

### The lexer skips the interpreter line, in every file

In `Lexer::Lexer`, when lexing starts at offset 0 and the text starts with `#!`, the lexer advances up to the first newline and leaves the newline itself as whitespace. The line count stays correct, so diagnostics and `#line` directives keep their line numbers. This applies to every `.cove` file, not only to entry files.[^every-file]

The import pre-pass needs no change of its own: it reads tokens through the same lexer ([src/modules/imports.cpp:28](src/modules/imports.cpp#L28)), so `body_offset` already points past the skipped line.

### An entry file without `.cove` is the module `main`

`ModuleLoader::module_path_of` names an entry file whose name does not end in `.cove` as if it were `main.cove` in its directory. A `.cove` file keeps today's rules, so `my-tool.cove` is still rejected as an invalid module name. This holds for every single-file command (`run`, `build`, `emit`, `deps`), so `cove emit tool` shows a script's C.[^main-name]

| Entry | Source root | Module |
|---|---|---|
| `hello.cove` | `.` (default) | `hello` |
| `tool`, `my-tool`, `backup.sh`, `.tool` | `.` (default) | `main` |
| `sub/tool` with `--root .` | `.` | `sub::main` |
| `my-tool.cove` | `.` | error: `'my-tool' is not a valid module name segment` (unchanged) |

The source root stays the file's directory, so a script imports its sibling modules (`import helper;` finds `helper.cove` beside it). Because the script is `main`, an `import main;` in a sibling names the script, and a `main.cove` beside it is never loaded, as in a project.

`cove build tool` would write its executable to `tool`, the file's name without an extension, which is the script itself when run in its directory. `run_program` therefore rejects any executable path that is the same file as the source (`fs::equivalent`) with `the executable 'tool' would replace the source file; name it with -o`.

### `cove run FILE` passes everything after the file to the program

In `parse_options`, the first positional argument of `run` is the file, and every argument after it, `--` included, goes to `program_args` without being read as an option. cove's own options go before the file. This is how `python script.py` and `go run main.go` pass arguments.[^dash-dash]

| Command line | File | cove's options | Program's `argv` |
|---|---|---|---|
| `cove run ./tool a -v` | `./tool` | none | `./tool a -v` |
| `cove run --cflag -O2 ./tool --cflag x` | `./tool` | `--cflag -O2` | `./tool --cflag x` |
| `cove run ./tool -- a` | `./tool` | none | `./tool -- a` |
| `cove run -- a b` (no file: the project) | none | none | `<exe> a b` (unchanged) |
| `cove build tool extra` | `tool` | | error: `unexpected argument 'extra'` (unchanged) |

Project mode is unchanged: `--` still starts the program's arguments there, and the project's program still runs as a child process in the directory cove started from ([src/main.cpp:496](src/main.cpp#L496)).

`cove run FILE` used to accept cove options after the file (`cove run x.cove --cflag -DX`). Three test lines do that today and move their options before the file (step 7).

### The build is kept in a cache directory and reuses the project's incremental build

`cove run FILE` builds in `<cache home>/cove/run/<digest of the file's absolute path>/`, beside the C header cache files `cove run` keeps there today and named by the same digest ([src/main.cpp:432](src/main.cpp#L432)). The cache home is `$XDG_CACHE_HOME`, else `$HOME/.cache`, each only if absolute. The directory is laid out like a project's `build/debug/`:

```text
~/.cache/cove/run/
  3f9c…e1.lock      the lock two runs of the same file take turns on
  3f9c…e1/
    c/              generated C, cove-generated and cove-c-headers.cache
    obj/            objects, .d and .sum files, command and objects, as in a project
    bin/tool        the executable, named like the file without .cove
```

The build calls `compile_incrementally`, the function a project build calls ([src/backend/cc.cpp:325](src/backend/cc.cpp#L325)). Its rules are unchanged: an object is compiled again only when a file its `.d` lists changed in content or the commands changed, and the executable is linked again only when an object was compiled or the list of objects changed. A second run of an unchanged script therefore runs the Cove frontend and starts no C compiler.[^why-incremental] This is the precedent the decision follows: a single file's run becomes a project build in a directory of its own, with nothing new to decide staleness.

The executable goes in `bin/` so that a script named `c` or `obj` does not collide with those directories.[^bin-dir]

The C header cache moves into `c/` with the rest, its default place beside the generated C. `Program::c_header_cache` and `run_cache_path`, which existed only to keep that file outside a temporary directory, are removed; `run_build_dir` replaces `run_cache_path`.

When neither variable is absolute, or the directory cannot be created (a `HOME` of `/dev/null`, a container user without a home), `cove run` builds in a new temporary directory with the same layout, as it does today, and compiles everything each time.

### Two runs of one script take turns building

Before it writes anything in the cache directory, `cove run` takes an exclusive `flock` on `<dir>.lock`, using the function `cove test` uses for its build directory, renamed from `lock_test_build` to `lock_build` ([src/project/test_runner.cpp:152](src/project/test_runner.cpp#L152)). The lock file is opened with `O_CLOEXEC` and never closed, so the lock is released when the program replaces cove. Two runs of one script therefore wait for each other only while building, never while the programs run.[^lock-exec] The temporary directory needs no lock, as `mkdtemp` makes a new one for each run.

### cove replaces itself with the program

After a successful build, cove calls a new `exec_program` in `src/backend/cc.cpp`, beside `start_process` and `run_process`. It opens the executable, removes the temporary build directory if there is one, and calls `fexecve`. The program then has cove's process: its exit status, a signal that kills it, its standard input and its process ID are what the caller sees, with nothing in between.[^exec]

The program's `argv[0]` is the file's path as cove received it: `./tool` when typed so, or the full path when the shell found the script through `PATH`. The arguments after it are `program_args`.

Opening before removing lets the temporary directory be removed although cove does not come back after the exec. The same call serves both cases, so a cached and an uncached run behave alike.[^fexecve]

---

## Public API

The command line changes as the decisions describe. New and renamed C++ functions:

```cpp
// src/backend/cc.h
/**
 * Replace cove's process with the executable `exe`, without a shell. `exe` is opened first, then `remove_dir`, if not
 * empty, is removed, so a program may run from a directory that is gone by the time it starts.
 *
 * @param argv - the program's arguments, argv[0] being the name the program sees.
 * @param remove_dir - a directory to remove once `exe` is open, or "".
 * Returns only on failure, after reporting "cannot run '<exe>': <reason>".
 */
void exec_program(const std::string &exe, const std::vector<std::string> &argv, const std::string &remove_dir);

// src/project/test_runner.h — renamed from lock_test_build, unchanged otherwise
/**
 * Take an exclusive lock on `<out>.lock`, waiting for another run that holds it, and keep it until cove exits or
 * replaces itself with a program, as the lock file is not inherited.
 *
 * @param out - the build's directory: `build/<profile>-test`, or the directory where `cove run` builds a file.
 * @returns false after reporting that the lock file cannot be opened or locked.
 */
bool lock_build(const std::string &out);
```

Removed: the field `Program::c_header_cache` ([src/program.h:136](src/program.h#L136)) and `run_cache_path` in `src/main.cpp`.

---

## Internal Structure

### The lexer ([src/lex/lexer.cpp:60](src/lex/lexer.cpp#L60))

```cpp
Lexer::Lexer(const SourceFile &file, uint32_t start_offset) : _file(file), _text(file.text) {
    advance(start_offset);

    // An interpreter line, `#!/usr/bin/env -S cove run`, is skipped to its newline, which keeps the line count
    // (spec 2.1).
    if (_pos == 0 && _text.starts_with("#!")) {
        advance(std::min(_text.find('\n'), _text.size()));
    }

    // … the existing line_begin / _at_line_start computation, unchanged
}
```

After the skip, `_pos` is at the newline, so `_at_line_start` comes out false, and `skip_trivia` sets it again when it steps over the newline. A file that is only `#!…` with no newline ends at end of file.

### Naming the entry ([src/modules/module_graph.cpp:104](src/modules/module_graph.cpp#L104))

Replace the `is not a .cove file` error and the `rel.replace_extension();` after it with:

```cpp
// An entry file without the extension, such as a script, is named as if it were main.cove beside it (spec 2).
if (rel.extension() == SOURCE_EXTENSION) {
    rel.replace_extension();
} else {
    rel.replace_filename(SCRIPT_MODULE);
}
```

with a constant beside `SOURCE_EXTENSION`:

```cpp
/** The module name of an entry file that does not end in `.cove`, such as a script: a project's entry module's. */
constexpr std::string_view SCRIPT_MODULE = "main";
```

Update `module_path_of`'s comment to say so. The loop that checks each segment and the `std` check after it are unchanged.

### `parse_options` ([src/main.cpp:218](src/main.cpp#L218))

```cpp
} else if (opts.entry.empty()) {
    opts.entry = arg;

    // `cove run FILE`: the rest is the program's, `--` included, as an interpreter passes a script's arguments.
    if (opts.command == "run") {
        opts.program_args.assign(args.begin() + static_cast<long>(i) + 1, args.end());

        break;
    }
} else {
```

### The run ([src/main.cpp:432](src/main.cpp#L432) to [469](src/main.cpp#L469))

`run_cache_path` becomes `run_build_dir`. Same loop over the two variables, but it returns the directory, without `.cache`, and creates its `bin/`:

```cpp
/**
 * The directory where `cove run` builds `entry`, kept so that the next run compiles only what changed:
 * `<cache home>/cove/run/<digest of entry's absolute path>`, with its `bin` directory created, the cache home being
 * `$XDG_CACHE_HOME`, else `$HOME/.cache`, each only if absolute, as the XDG base directory rules say.
 *
 * @param entry - the source file, as the command line names it.
 * @returns the directory, or "" when neither variable is absolute or the directory cannot be created.
 */
std::string run_build_dir(const std::string &entry);
```

Inside the loop, for the first variable that is absolute: build the path, `fs::create_directories(path / "bin", ec)`, and return `ec ? "" : path.string()`. Like today, it does not go on to `HOME` when `XDG_CACHE_HOME` is absolute but unusable.

A new helper for the fallback, using the `mkdtemp` call that `build_and_run` has today:

```cpp
/** Create a new temporary directory with a `bin` directory, where `cove run` builds; "" after reporting it cannot. */
std::string make_temp_build_dir();
```

It reports `cannot create a temporary directory` when `mkdtemp` fails or `fs::create_directory(dir / "bin", ec)` does not create the directory.

`build_and_run` becomes:

```cpp
/**
 * `cove run` on a file: build it in run_build_dir, compiling only what changed, or else in a temporary directory, then
 * replace cove with the program, which gets the file's path as argv[0] and the program arguments after it.
 *
 * @returns EXIT_COMPILE_ERROR when the build or the exec fails; otherwise it does not return.
 */
int build_and_run(const Options &opts, cove::Program &program) {
    std::string dir = run_build_dir(opts.entry);
    std::string temp_dir;

    if (dir.empty()) {
        temp_dir = make_temp_build_dir();
        dir = temp_dir;
    } else if (!cove::lock_build(dir)) {
        return EXIT_COMPILE_ERROR;
    }

    if (dir.empty()) {
        return EXIT_COMPILE_ERROR;
    }

    std::string exe = dir + "/bin/" + fs::path(opts.entry).stem().string();
    std::vector<std::string> c_files;
    cove::CcCommand cmd;

    if (make_cc_command(opts, cove::Project{}, cove::Profile{}, dir + "/c", program, cmd) &&
        generate_c(program, cmd.cflags, dir + "/c", c_files) &&
        cove::compile_incrementally(cmd, c_files, dir + "/obj", exe, opts.jobs)) {
        std::vector<std::string> argv = {opts.entry};
        argv.insert(argv.end(), opts.program_args.begin(), opts.program_args.end());
        cove::exec_program(exe, argv, temp_dir);
    }

    std::error_code ignored;

    if (!temp_dir.empty()) {
        fs::remove_all(temp_dir, ignored);
    }

    return EXIT_COMPILE_ERROR;
}
```

`run_executable` stays, now used only by `build_project`. `build` stays for single-file `emit` and `build`.

### Refusing to overwrite the source ([src/main.cpp:621](src/main.cpp#L621))

After the existing check that the executable is not a directory, in `run_program`:

```cpp
// A file without .cove, such as a script, is its own default executable name.
std::error_code ec;

if (!exe.empty() && fs::equivalent(exe, opts.entry, ec)) {
    cove::error_general("the executable '" + exe + "' would replace the source file; name it with -o");

    return EXIT_COMPILE_ERROR;
}
```

`fs::equivalent` with an error code returns false when `exe` does not exist yet.

### `exec_program` ([src/backend/cc.cpp](src/backend/cc.cpp))

First move the loop at the top of `start_process` ([src/backend/cc.cpp:219](src/backend/cc.cpp#L219)) into a helper in the anonymous namespace, so both functions use it:

```cpp
/** The pointers execvp and fexecve take: each argument's text, then a null pointer. */
std::vector<char *> c_argv(const std::vector<std::string> &argv);
```

Then, after `run_process`:

```cpp
void exec_program(const std::string &exe, const std::vector<std::string> &argv, const std::string &remove_dir) {
    // Opened first, so the program still runs once its directory is removed. Not inherited by the program.
    int fd = open(exe.c_str(), O_RDONLY | O_CLOEXEC);

    if (fd < 0) {
        error_general("cannot run '" + exe + "': " + std::strerror(errno));

        return;
    }

    std::error_code ignored;

    if (!remove_dir.empty()) {
        fs::remove_all(remove_dir, ignored);
    }

    std::vector<char *> args = c_argv(argv);
    std::fflush(nullptr);
    fexecve(fd, args.data(), environ);
    error_general("cannot run '" + exe + "': " + std::strerror(errno));
}
```

`environ` comes from `<unistd.h>`, which cc.cpp already includes (g++ defines `_GNU_SOURCE`). Add `#include <cstring>` for `strerror`. `std::fflush(nullptr)` writes out anything cove buffered on `stdout`, as `start_process` does before `fork`.

---

## Ordered Implementation Steps

1. **Lexer.** In [src/lex/lexer.cpp:60](src/lex/lexer.cpp#L60), add the interpreter-line skip shown in Internal Structure. Update the `Lexer` class comment in [src/lex/lexer.h](src/lex/lexer.h) with one sentence: "A first line starting with `#!` is skipped (spec 2.1)." Check: `make`, then `printf '#!/x\nint main() { return 3; }\n' > /tmp/s.cove && build/debug_checked/cove run /tmp/s.cove; echo $?` prints `3`.

2. **Entry naming.** In [src/modules/module_graph.cpp](src/modules/module_graph.cpp), add `SCRIPT_MODULE` after `SOURCE_EXTENSION` (line 24) and replace the extension check in `module_path_of` (lines 104 to 110) as shown. Check: `grep -rn "is not a .cove file" src/` finds nothing; after `printf 'int main() { return 0; }\n' >/tmp/tool`, `build/debug_checked/cove deps /tmp/tool` lists `main (/tmp/tool)`.

3. **Arguments.** In `parse_options` ([src/main.cpp:218](src/main.cpp#L218)), add the `run` branch shown. Update `USAGE` ([src/main.cpp:32](src/main.cpp#L32)):
    - first line: `usage: cove [<command> [options] [<file>] [-- program arguments]]`
    - new second line: `       cove run [options] <file> [program arguments]`
    - the `run` command line: `run         build and run; with a file, every argument after it goes to the program (a script's #! line)`
    - `-j N`: `compile N C files at once in a project or for 'run' on a file (default: one per core)`
    - `XDG_CACHE_HOME`: `where 'cove run' on a file keeps its build (default: ~/.cache)`

    Check: `cove run x.cove --cflag y` passes `--cflag y` to the program.

4. **Lock.** Rename `lock_test_build` to `lock_build` in [src/project/test_runner.h:34](src/project/test_runner.h#L34) and [src/project/test_runner.cpp:152](src/project/test_runner.cpp#L152), with the doc comment from Public API, and change its caller at [src/main.cpp:517](src/main.cpp#L517). Check: `grep -rn lock_test_build src/` finds nothing.

5. **Exec.** In [src/backend/cc.cpp](src/backend/cc.cpp), extract `c_argv` from `start_process` and add `exec_program` after `run_process`. Declare it in [src/backend/cc.h](src/backend/cc.h) after `run_process`, with the doc comment from Public API. Check: `make` passes clang-tidy.

6. **Run build.** In [src/main.cpp](src/main.cpp), replace `run_cache_path` with `run_build_dir`, add `make_temp_build_dir`, rewrite `build_and_run` as shown, and add the `fs::equivalent` check in `run_program`. Remove `Program::c_header_cache` ([src/program.h:136](src/program.h#L136) to 137). In [src/sema/c_headers.cpp:77](src/sema/c_headers.cpp#L77), set `_cache_path(c_dir + "/" + CACHE_FILE)`. In [src/sema/c_headers.h:57](src/sema/c_headers.h#L57), drop "in `program.c_header_cache`, or" from the comment. Check: `grep -rn "c_header_cache\|run_cache_path" src/` finds nothing; `git diff --numstat main -- src` sums to at most 110 added minus deleted.

7. **Existing tests that pass options after the file.** Move them before it:
    - [tests/run.sh:77](tests/run.sh#L77): `actual=$("$COVE" run "${STRICT_C[@]}" "$dir/main.cove" 2>"$TMP/stderr")`, and change the comment at line 29 to `# cove run keeps its builds under XDG_CACHE_HOME; the tests must not read or fill the developer's.`
    - [tests/project/test_std_vec.sh:35](tests/project/test_std_vec.sh#L35): `"$COVE" run --cflag -DNDEBUG past.cove`
    - [tests/project/test_link.sh:33](tests/project/test_link.sh#L33): `prints "a is 3" "$COVE" run --cflag -Lclib source/main.cove`
    - [tests/project/test_c_header_cache.sh:105](tests/project/test_c_header_cache.sh#L105): reword the comment to `` # `cove run` on a file keeps its cache in its build directory under $XDG_CACHE_HOME/cove/run, one per source file: ``, followed by `# the second run reads it and leaves it alone.` The checks below it still hold, since `find -name '*.cache'` finds `<digest>/c/cove-c-headers.cache` and not the `.lock` file.

    Check: `grep -rnE " run [^|]*\.cove\"? +-" tests` finds nothing.

8. **New test** `tests/project/test_scripts.sh`, with the license header, covering every case of Expected Behaviour (sketch in [Addendum: Test sketch](#addendum-test-sketch)). Check: `make test` runs it and passes.

9. **Documents**, as Documentation Impact lists. Check: `make test` (document blocks, fences) and `make docs` (strict build, the new `#scripts` anchors) pass.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/lex/lexer.cpp` |
| Modify | `src/lex/lexer.h` |
| Modify | `src/modules/module_graph.cpp` |
| Modify | `src/main.cpp` |
| Modify | `src/backend/cc.cpp` |
| Modify | `src/backend/cc.h` |
| Modify | `src/project/test_runner.cpp` |
| Modify | `src/project/test_runner.h` |
| Modify | `src/program.h` |
| Modify | `src/sema/c_headers.cpp` |
| Modify | `src/sema/c_headers.h` |
| Modify | `tests/run.sh` |
| Modify | `tests/project/test_std_vec.sh` |
| Modify | `tests/project/test_link.sh` |
| Modify | `tests/project/test_c_header_cache.sh` |
| Create | `tests/project/test_scripts.sh` |
| Modify | `docs/spec.md` |
| Modify | `docs/build.md` |
| Modify | `docs/rationale.md` |
| Modify | `docs/tour.md` |
| Modify | `docs/from-c.md` |
| Modify | `README.md` |
| Modify | `CLAUDE.md` |

---

## Expected Behaviour

All cases are testable in `tests/project/test_scripts.sh` unless marked.

**Interpreter line**

| File starts with | Result |
|---|---|
| `#!/usr/bin/env -S cove run` then a newline | line skipped; an error on line 3 is reported as `<file>:3:` |
| `#!/usr/bin/env -S cove run` in a module the script imports | skipped there too |
| ` #!…` (a space first), or `#!` on line 2 | not an interpreter line: a preprocessor line passed to C, which rejects it (unchanged) |
| `#include <stdio.h>` on line 1 | unchanged: a preprocessor line |

**Running a script**

- `tools/my-tool`, executable, first line `#!/usr/bin/env -S cove run`, importing its sibling `tools/helper.cove`, run as `tools/my-tool a -v -- x`, prints its `argv` one per line: `tools/my-tool`, `a`, `-v`, `--`, `x`.
- A script `seven` whose first line is `#!<absolute path of cove> run` and whose `main` returns 7: `./seven` exits with status 7.
- A script that prints `getpid()`, started in the background: the printed number is the shell's `$!`, which shows that `env` and cove each replaced themselves.
- `cove run --cflag -DUNUSED tools/my-tool --cflag -DX` gives the program `--cflag -DX`.
- A second run of an unchanged script writes no object and no executable: the times of every file under `<cache>/cove/run/*/obj/` and `*/bin/` are unchanged.
- After an edit of `helper.cove`, the next run prints the new behaviour.
- Two runs of the same script started at once, with an empty cache, both succeed with the same output.
- With `HOME=/dev/null`, no `XDG_CACHE_HOME` and `TMPDIR` set to an empty directory, `cove run tools/my-tool a` prints as usual, and the `TMPDIR` directory is empty afterwards.

**Entry naming and `cove build`**

- `cove deps tools/my-tool` lists the module `main`.
- `cove build my-tool` run in `tools/` fails with `would replace the source file`, and the script is unchanged.
- `cove build tools/my-tool -o built` succeeds, and `./built` prints `./built` first.
- `cove run tools/my-tool.cove`, a `.cove` copy, still fails with `not a valid module name segment` (unchanged).

**Unchanged behaviour** (covered by the existing suite)

- `cove run -- a b` in a project passes `a b`, as in [tests/project/test_build.sh:14](tests/project/test_build.sh#L14).
- `cove test -- x` still fails with `nothing may follow --`.

**Manual**

- With the release build (`make PROFILE=release`), a hello world with `std::io` takes about 90 ms on its first `cove run` and about 20 ms on later ones (`time ./hello` twice).
- `strace -f -e trace=execve ./hello` on a second run shows `env`, `cove` and the program, and no `cc`.

---

## Verification

- `make` (clang-tidy gate) and `make PROFILE=release`.
- `grep -rn "c_header_cache\|run_cache_path\|lock_test_build\|is not a .cove file" src/` finds nothing.
- `git diff --numstat main -- src` shows at most 110 lines added net.
- `make test`: the new `project/test_scripts`, the edited `project/test_c_header_cache`, `project/test_link`, `project/test_std_vec`, all `tests/run` cases through the new run path, and the document blocks.
- `make docs`: the strict build finds the new `build.md#scripts` and `rationale.md#scripts` anchors.
- Manual: the two checks under Expected Behaviour, Manual.

---

## Documentation Impact

Per CLAUDE.md, the spec states the rules, `docs/build.md` the tooling, the rationale the reasons, and the others link.

- **`docs/spec.md`**
    - §2, after the first paragraph (line 24): "An entry file named on the command line whose name does not end in `.cove`, such as a script ([Building Cove programs](build.md#scripts)), is the module `main`: it is named as if it were `main.cove` in its directory."
    - §2.1 (line 43): the import section may also hold, as the file's first line, an interpreter line, a line whose first two characters are `#!`, which the compiler ignores so that the file can run as a script; it still counts as a line for line numbers.
    - §7.1 table (after line 590): a row whose first cell is "A first line starting with `#!` is ignored (2.1)" and whose second is "None: `#!` is no C directive, and C compilers reject it".
- **`docs/build.md`**
    - Line 3: a single file is "a file named on the command line, normally a `.cove` file".
    - Commands table, line 118: split the `cove run` row: in a project `cove run [-- args]` as today; with a file `cove run FILE [args]`: "build in the file's cache directory, compiling only what changed, then run the program in cove's place (see Scripts)".
    - Options table: `-j N` (line 131) applies to a project and to `cove run` on a file, and is ignored by `cove build` on a file. Add a sentence under the table: with a file, cove's options go before it, and everything after it is the program's, `--` included.
    - New section `## Scripts` after Commands. It covers:
        - the two first lines: `#!/usr/bin/env -S cove run`, which may add options (`#!/usr/bin/env -S cove run --cflag -O2`), and `#!/usr/local/bin/cove run`, after which Linux passes the rest of the line as one argument, so it takes no further option;
        - `chmod +x tool` and `./tool a -v`, which the kernel runs as `cove run ./tool a -v`;
        - the module `main` and the source root (spec 2), so `import helper;` finds `helper.cove` beside the script;
        - `argv[0]` is the path as cove received it;
        - the cache directory layout from Architecture Decisions, kept under `$XDG_CACHE_HOME/cove/run/` or `$HOME/.cache/cove/run/`, built as a project is (link to Incremental builds), so a second run runs the frontend but no C compiler;
        - the lock: two runs of one script wait for each other only while building;
        - cove replaces itself with the program, so exit status, signals, standard input and the process ID are the program's;
        - the temporary-directory fallback, removed before the program starts;
        - a script is compiled without optimization unless its first line adds `--cflag -O2`; a single file has no profiles;
        - nothing removes a script's directory, and deleting `cove/run` is always safe;
        - limits: running one script by two spellings of its path (`./tool`, `~/bin/tool`) shares its directory, but the `-I` flag and the `#line` paths follow the spelling, so a change of spelling compiles everything again; a script reached through a symbolic link has the link's directory as its source root.
    - The compile commands (line 223): "`cove build` on a single file is compiled and linked in one compiler call …"; add "`cove run` on a file compiles and links as a project does, in its cache directory".
    - Incremental builds (line 229): "Every project build, and every `cove run` on a file, runs the whole Cove frontend …".
    - The C header cache (line 252): replace the sentences from "`cove run file.cove` generates its C in a new temporary directory" to "one file per source file, named by a digest of its absolute path." with: `cove run file.cove` keeps its C, and so the cache, in the file's cache directory (see Scripts). Reword "reads the headers every time" in the next sentence to "builds in a temporary directory and reads the headers every time". In the Limits paragraph (line 254), "names its cache file" becomes "names its cache directory".
    - Container images (line 272): `cove run file.cove` keeps its build, header cache included, in the home directory, which does not outlast the container, so it compiles everything every time.
- **`docs/rationale.md`**: a new `## Scripts` section before `## The standard library` (line 789), in the shape of `## Tests`: what (one paragraph, rules linked to spec 2.1 and `build.md#scripts`); a `cove` fragment (first line `#!/usr/bin/env -S cove run`, so not compiled by `make test`) beside a `console` block with `chmod +x` and the run; **Why** (small tools without a build line, the optimizing C compiler kept, a second run about 20 ms instead of about 90 ms, the program's status and signals unchanged by exec); **Cost** (nothing in the language or the C; the first run compiles everything; each later run parses, checks and writes the C; one cache directory per script); **Not chosen** (a cache that skips the frontend, keeping cove options after the file, dropping a `--` after the file, and a second executable name, deferred; the reasons are in this plan's Notes).
- **`docs/tour.md`**: after the `cove run hello.cove` example (line 22 to 24), one sentence: with `#!/usr/bin/env -S cove run` as its first line and `chmod +x`, the file runs as `./hello` ([Scripts](build.md#scripts)).
- **`docs/from-c.md`**: a row in "C patterns and their Cove form" (after line 141): In C "A C file run with `tcc -run`, or a shell script that compiles and runs one"; In Cove "`#!/usr/bin/env -S cove run` as its first line, and `chmod +x`"; Why `[Scripts](rationale.md#scripts)`.
- **`README.md`**: a feature bullet after Tests (line 74): "Scripts: a file whose first line is `#!/usr/bin/env -S cove run` runs as `./tool`, and runs again without the C compiler until it changes ([why](docs/rationale.md#scripts))."
- **`CLAUDE.md`**:
    - Architecture item 1: an entry file whose name does not end in `.cove` is the module `main` (`ModuleLoader::module_path_of`, spec 2).
    - Item 2: the lexer skips a first line starting with `#!` up to its newline (`Lexer::Lexer`, spec 2.1).
    - Item 6: replace "(for `cove run` on a file, in `$XDG_CACHE_HOME/cove/run/`, named by a digest of the file's path, which `run_cache_path` in `src/main.cpp` puts in `Program::c_header_cache`)" with "(for `cove run` on a file, in its run build directory, item 7)".
    - Item 7: `cove run` on a file gives every argument after the file to the program (`parse_options`), builds in `run_build_dir` (`<cache home>/cove/run/<digest>/`, with `c/`, `obj/` and `bin/`, locked with `lock_build`) with `compile_incrementally`, else in `make_temp_build_dir`, and replaces cove with the program through `exec_program` (`src/backend/cc.cpp`, `fexecve`), `argv[0]` being the file's path; `cove build` refuses an executable that is the source file.
    - Item 8: `lock_test_build` becomes `lock_build`.
    - Known gaps: the sentence on `cove run` naming "its cache file by the source file's absolute path" now names its build directory, and running one file by two spellings compiles it again whenever the spelling changes.
    - Decisions already made: a "Scripts" entry with the two user decisions above, and this plan's choices marked as plan choices open to change.

---

## Potential Challenges

- **`make test` takes a different path for every `tests/run` case**, since each `cove run` now compiles per module in parallel and links, instead of one compiler call. Mitigation: the first project build measured as fast as today's run (about 0.10 s against 0.09 s); if the suite slows noticeably, report it rather than special-casing tests.
- **`fexecve` needs Linux 3.19's `execveat`, or `/proc`**, which glibc falls back to. cove already needs `/proc/self/exe`. Mitigation: none needed; the error path reports `cannot run`.
- **A pending plan, `plans/cove-check.md`, uses `run_cache_path` and `Program::c_header_cache`** for a single file's `cove check`. Whichever plan lands second adapts: with this plan in, `cove check FILE` shares the run's header cache by passing `run_build_dir(entry) + "/c"` as its C directory.
- **The existing header-cache test counts `*.cache` files under `xdg/cove/run`.** The lock file is `<digest>.lock` and the cache file `cove-c-headers.cache`, so the counts stay 1 and 2. Do not name the lock `*.cache`.
- **cove's own stdout is not flushed by `exec`.** Mitigation: `exec_program` calls `std::fflush(nullptr)` first, and `std::cout` is synchronized with C's `stdout` by default.

---

## Critical Files

- [src/main.cpp](src/main.cpp): `parse_options` (187), `run_cache_path` (432), `build_and_run` (447), `build_project` (472), the precedent for a build with `compile_incrementally`, and `run_program` (580).
- [src/backend/cc.cpp](src/backend/cc.cpp) and [src/backend/cc.h](src/backend/cc.h): `compile_incrementally` (325), whose rules the run reuses, and `start_process` (218), whose argument loop `c_argv` takes over.
- [src/project/test_runner.cpp:152](src/project/test_runner.cpp#L152): `lock_test_build`, the lock precedent.
- [src/lex/lexer.cpp:60](src/lex/lexer.cpp#L60) and [src/lex/lexer.h](src/lex/lexer.h): the constructor and the class comment.
- [src/modules/module_graph.cpp:96](src/modules/module_graph.cpp#L96): `module_path_of`.
- [src/sema/c_headers.cpp:77](src/sema/c_headers.cpp#L77): where the header cache path is chosen.
- [tests/project/test_c_header_cache.sh:105](tests/project/test_c_header_cache.sh#L105) and [tests/project/test_incremental.sh](tests/project/test_incremental.sh): the shapes the new test follows, and the `stamps` helper in [tests/project/lib.sh](tests/project/lib.sh).
- [docs/build.md](docs/build.md): Commands, Incremental builds, The C header cache.

---

## Non-Goals

- **A second executable name** (`cove-script` checked through `argv[0]`) **and detecting how cove was started** (`AT_EXECFN`): the user's decision for this iteration; a possible follow-up if the argument rule proves awkward.
- **A cache that skips the Cove frontend** for an unchanged script: it would save under 10 ms of the 20 ms a second run takes.[^why-incremental]
- **Evicting old cache directories**: nothing removes them, as nothing removes the header cache files today; deleting `cove/run` is always safe.
- **Profiles or optimization defaults for scripts**: a single file has no profiles; a script adds `--cflag -O2` to its first line.
- **Resolving a symbolic link** to a script for its source root: the root is the directory of the path cove received.
- **Exec for a project's `cove run`**: it keeps running its program as a child in the start directory.
- **Old `<digest>.cache` files** that earlier versions left in `cove/run/`: they stay, unused, until the directory is deleted.

---

## Addendum: Size

| File | Change | Net lines (estimate) |
|---|---|---|
| `src/lex/lexer.cpp`, `lexer.h` | interpreter-line skip, comment | +6 |
| `src/modules/module_graph.cpp` | `SCRIPT_MODULE`, if/else in place of the error | +5 |
| `src/main.cpp` | `parse_options` branch, `USAGE`, `run_build_dir`, `make_temp_build_dir`, `build_and_run`, `fs::equivalent` check | +50 |
| `src/backend/cc.cpp`, `cc.h` | `c_argv`, `exec_program` and its doc comment | +40 |
| `src/project/test_runner.*` | rename, comment | +2 |
| `src/program.h`, `src/sema/c_headers.*` | field and its use removed | −3 |
| **Total** | | **about +100, budget 110** |

## Addendum: Test sketch

`tests/project/test_scripts.sh` runs in a copy of the fixture with `bash -e`, after `source "$(dirname "$0")/lib.sh"`:

```sh
export XDG_CACHE_HOME=$PWD/xdg
export PATH="$(dirname "$COVE"):$PATH"   # so that `env -S cove run` finds this cove
mkdir tools

printf '#!/usr/bin/env -S cove run\nint twice(int n) { return 2 * n; }\n' >tools/helper.cove
cat >tools/my-tool <<'END'
#!/usr/bin/env -S cove run
import std::libc::io;
import helper;

int main(int argc, char **argv) {
    for (int i = 0; i < argc; i++) {
        printf("%s\n", argv[i]);
    }

    printf("%d\n", helper::twice(argc));

    return 0;
}
END
chmod +x tools/my-tool
prints "$(printf 'tools/my-tool\na\n-v\n--\nx\n10')" tools/my-tool a -v -- x

# A second run compiles and links nothing.
before=$(stamps xdg/cove/run | grep -E '/(obj|bin)/')
tools/my-tool >/dev/null
test "$(stamps xdg/cove/run | grep -E '/(obj|bin)/')" = "$before"
```

Then, each as one or two lines in the same style: the edit of `helper.cove` (`2 * n` to `3 * n`, last line `15`); cove's options before the file and the program's after it; `seven` with `printf '#!%s run\nint main() { return 7; }\n' "$COVE"`, its status caught with `status=0; ./seven || status=$?`; the `getpid()` script (`import c "stdio.h"; import c "unistd.h";`) started with `&` and compared with `$!`; a syntax error on line 3 of a script giving `fails "broken:3:"`; `cove deps tools/my-tool` containing `main (`; `cove build my-tool` in `tools/` failing with `would replace the source file`; `-o built`; two concurrent runs after `rm -rf xdg`, each `wait`ed by its pid, their outputs compared; and the fallback with `TMPDIR=$PWD/tmp env -u XDG_CACHE_HOME HOME=/dev/null`, followed by `test -z "$(ls tmp)"`.

---

## Notes

[^no-split]: The request allowed splitting the build cache into a second plan. It is not needed: keeping the build directory and calling `compile_incrementally` costs about 30 lines in `build_and_run`, against a separate staleness key that would have needed its own plan.

[^every-file]: The lexer does not know which file is the entry, and telling it would cost a flag through `scan_import_section` and the parser. `#!` at the start of a file is no C construct (C compilers reject it as an invalid directive), so skipping it everywhere changes no valid program. Rust and Python accept the line in any file as well.

[^main-name]: Naming the module after the file was considered and rejected: `my-tool` and `backup.sh` are not valid module names, so a second rule would be needed for them, and the C file names would change with the script's name. `main` is the name a project's entry already has, and the only cost is the rule that a sibling `main.cove` is not loaded. Limiting the rule to `run`, or to files starting with `#!`, was rejected: it adds a condition and stops `cove emit tool` from showing a script's C, while the `fs::equivalent` check already covers the one danger, `cove build` overwriting the script.

[^dash-dash]: Keeping cove options after the file, and sending only unknown ones to the program, would let cove take a script's own `--release` or `-j`. Dropping a `--` right after the file, as `cove run x.cove -- a` did, was rejected: `./tool -- -file` would reach the program as `-file`, which its option parser then reads as an option. No test or document passes `--` after a file today; three tests pass cove options after it and are moved (step 7).

[^why-incremental]: Measured on the development machine with the release build and a hello world importing `std::io`: `cove run` takes about 90 ms today, nearly all of it the C compile and link; `cove emit` with a warm header cache about 20 ms; `cove deps`, which runs only the import pre-pass, about 13 ms, most of it starting cove, which links libclang; a project's `cove build` with nothing to compile about 20 ms. A cache keyed by a digest of every module's source, every header, the cove executable and the flags could start the program after roughly the `deps` cost, so it would save under 10 ms per run. It would also need the module files (the import pre-pass gives them) and the headers' inclusions (known only from the header cache) before deciding, a second staleness rule beside the incremental build's. Reusing `compile_incrementally` gets the success criterion, no C compiler on an unchanged run, with rules already tested.

[^bin-dir]: A project avoids the same collision by forbidding the project names `c` and `obj` (`docs/build.md`, Creating a project). A script's name is not chosen for cove, so the executable gets a directory of its own instead. It keeps the script's name, so `ps` and `top`, which show the executed file's name, show `tool` and not a fixed name such as `program`.

[^lock-exec]: The kernel opens the new program before it closes the descriptors marked close-on-exec, so the lock is released only once the executable is open. Another run may then relink the executable: `compile_incrementally` removes it before linking ([src/backend/cc.cpp:355](src/backend/cc.cpp#L355)), so the new file is a new inode, and the running program is not affected. Holding the lock until the program exits would serialize every run of a script, such as a script started many times by `xargs -P`.

[^exec]: Running the program as a child, as today, maps a signal to a status of 128 plus the signal number, keeps a cove process waiting beside the program, and lets Ctrl-C reach both. With exec, a caller such as a shell, `make` or `systemd` sees exactly the program.

[^fexecve]: Keeping today's child process for the temporary fallback, and exec only for the cached run, was considered: it saves the open-then-remove step, but the two runs would differ in `argv[0]`, in signals and in exit status. `fexecve` on an open descriptor keeps them the same at the cost of a few lines.

---

## Implementation Notes

- **The run's link also gets the `--cflag`s.** The plan has `build_and_run` call `compile_incrementally` with the command `make_cc_command` makes, and step 7 expects `cove run --cflag -Lclib source/main.cove` in `tests/project/test_link.sh` to keep passing. It did not: a single file's `--cflag`s used to reach the linker because `compile_and_link` compiles and links in one call, while `compile_incrementally` links with `ldflags` only, and a single file has no option for link flags, so `-la` was not found. `build_and_run` now puts `opts.cflags` first in `cmd.ldflags` (two lines and a comment), so `-L`, `-fsanitize=…` or `-pthread` given to `cove run` reach the link as they did. Compile-only flags such as `-D`, `-I` and warnings are ignored by the compiler driver when it links. `docs/build.md` (The compile commands) and CLAUDE.md item 7 say so.
- **A cache directory that cannot run or lock the program falls back to a temporary directory.** The plan builds in a temporary directory only when no cache home is usable. A review found that a cache home on a file system mounted `noexec` would build and then fail at `fexecve`, and one without `flock` would fail at the lock. `run_build_dir` now also returns "" for a `noexec` mount (`statvfs`), and `lock_build` takes `report = false` from `build_and_run`, which then builds in a temporary directory instead. `tests/project/test_scripts.sh` also checks that the lock is released when cove becomes the program, with a script that blocks on a FIFO while a second run of it builds and runs.
