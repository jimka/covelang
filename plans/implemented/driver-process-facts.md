---
depends-on: [editor-accuracy-debugger]
budget: 270 net code lines in src/ by the Verification formula (about 440 with comments and blank lines); 1 line in tools/
---

# Driver Process Facts — Implementation Plan

## Overview

The driver runs the C compiler, pkg-config and itself, and today it guesses or drops what those processes can tell it. This plan makes the driver ask for those facts and keep them:

- **The target** comes from `<compiler> <user cflags> -dumpmachine`, in place of a `--target` scan of the flags ([src/main.cpp:834](../src/main.cpp#L834)).
- **The incremental build's stamp** names each compiler word's file digest ([src/backend/cc.cpp:203](../src/backend/cc.cpp#L203)).
- **`--watch`** watches the files each run read or looked for, in place of a walk of `source/` and the library directories ([src/project/watch.cpp:46](../src/project/watch.cpp#L46)).
- **A child's ending** is reported as it happened: one that could not start, its exit status, or its signal. A child's stdout and stderr are kept apart.
- **Dependency files and pkg-config output** are split by their own quoting rules ([src/backend/cc.cpp:82](../src/backend/cc.cpp#L82), [:342](../src/backend/cc.cpp#L342)).
- **Diagnostics the driver already holds** are shown: test-mark errors no longer stop a check ([src/main.cpp:551](../src/main.cpp#L551)), a mark's error names the condition it fails, and `cove query` prints each failing build's diagnostics and names that build.
- **A mark in a file the test build does not load** is judged on the lines the C compiler keeps there. That file gets the same `-E` decision a loaded file gets.
- **One option table** replaces `check_mode_options`' chain of 19 rules ([src/main.cpp:333](../src/main.cpp#L333)). An option that does nothing for the command is an error.

The changes touch the driver (`src/main.cpp`, `src/project/`), the process layer (`src/backend/cc.cpp`, `src/backend/c_probe.cpp`), the import pre-pass (`src/modules/module_graph.cpp`) and the test marks (`src/sema/tests.cpp`). Line mapping going backwards (report group 16) has a plan of its own, `line-mapping-backwards`.

**Budget:** 270 net code lines in `src/` by the Verification formula, about 440 with comments and blank lines, plus 1 line in `tools/cove_mcp.py`. The estimate is about 250.[^budget]

---

## Architecture Decisions

### One process layer that reports how a child ended

`cc.cpp` keeps the one place where cove starts processes, and its precedent is `ending_text` in [src/project/test_runner.cpp:193](../src/project/test_runner.cpp#L193). That function names a test's ending as `strsignal`'s text or `exit status N`. It moves to `cc.h`, and every report of a child's failure uses it.

- `start_process` tells an exec that failed apart from a program that ran. It does this with a close-on-exec pipe: the child writes `errno` to the pipe when `execvp` fails. The parent then reaps the child and returns -1 with that `errno`. So "could not be started" no longer stands for exit status 127, which a wrapper script also returns when a command inside it is missing.[^exec-pipe]
- `start_process` and `run_process` gain an `errors` file for stderr. When it is empty, stderr goes with stdout to `output`, as now.
- A new `run_captured(argv, out, err)` runs a child with stdout and stderr in two temporary files and returns both texts and the raw wait status. pkg-config, `-dumpmachine`, the `#if` probe and the names probe use it. The `#if` probe then reads its line markers from stdout and the compiler's diagnostics from stderr, so an `#error` is no longer lost in the preprocessed text.[^no-dash-o]
- `report_cc_failure` takes the wait status. `run_parallel` returns the first failing compile's wait status rather than 1. `compile_and_link` waits for its child itself, so a compile or link killed by a signal is reported with that signal.

### The target is the compiler's own answer

`run_program` asks `<compiler words> <user cflags> -dumpmachine` before the import pre-pass. This uses the same words and flags `make_cc_command` will use (`compiler_words`, `user_cflags`).[^why-dumpmachine]

- `Program::target_triple` holds the answer, and `Program::target_arch` its first part. `arm64` becomes `aarch64`, as LLVM spells it for Apple's triples.
- libclang gets `--target=<triple>` before the build's flags, so it reads the headers for the compiler's target.
- The answer is kept in `<cache home>/cove/target/<command_key>`, in the format of the probes' caches (`read_cache`, `write_cache`). So a second check still runs no compiler. With no cache home, the compiler is asked on every run.[^target-cache]
- **A compiler that cannot answer** leaves the triple empty, and `Program::target_problem` says why. The import pre-pass reports it only where it matters: at an import whose search directory holds a target file of the module. So a check with a missing compiler still runs and gives its "cannot tell" warnings, as `tests/diagnostics/probe_unavailable` expects.
- **A package's compile flags** are known only after the pre-pass. When a package gives compile flags, `make_cc_command` asks `-dumpmachine` again with the whole command. If the triple differs from the one the pre-pass used, that is an error saying so. This closes the recorded gap with an error, in place of target files of the wrong architecture.

### The stamp names the compiler's files

`command_key`'s per-word digest ([src/backend/c_probe.cpp:95](../src/backend/c_probe.cpp#L95)) becomes `compiler_identity(cmd.cc)` in `cc.cpp`, and `find_on_path` moves with it. `command_stamp` adds the identity as a third line. So objects from two compilers are never linked together.

### Command words and dependency files have their own grammars

- `split_command` splits words as a POSIX shell does, without expansions. A backslash escapes the next character, `'…'` is literal, and inside `"…"` a backslash escapes only `"`, `\`, `$` and `` ` ``. It splits `--cc`, `[build] cc`, `$CC`, `$PKG_CONFIG` and pkg-config's output, which escapes a space with a backslash.
- `depfile_inputs` reads a `.d` file as make does. A run of 2n+1 backslashes before a space is n backslashes and a space in the name. A run of 2n backslashes is n backslashes, and the space ends the name. A backslash before a newline is a separator. `\#` is `#` and `$$` is `$`. The list ends at the first name followed by an unescaped `:` after the first rule (`-MP`'s phony rules). A backslash before any other character is kept as it is, as gcc writes it.[^make-escapes]
- After a successful compile, a `.d` file that cannot be read, or one that lists a file that cannot be read, is a warning, `warning(Loc{}, …)`. That object is then compiled again on every build, and the warning says so.

### `--watch` watches what each run read

Each run started by the watcher writes the list of files it read or looked for to `build/watch-files`. The watcher passes the path in the environment variable `COVE_WATCH_LIST`. `main` reads that variable and removes it, so the programs and tests the run starts never see it.[^watch-env] The list holds:

- every module's file;
- every path the import pre-pass looked for, found or not (`Program::looked_files`), so a module created to satisfy a failed import starts a run;
- every file a C header parse read (`Context::files`, which the header cache restores too);
- every file the `#if` probe included (`Program::preprocessed_files`), system headers among them;
- the files the test build scanned for marks (`Program::scanned_files`).

The watched state is these files, `cove.project`, and the `.cove` and `.h` files under `source/` (today's walk, kept so that a new file there starts a run). The library directories are no longer walked.

Before each run the watcher takes the state of the previous list. After the run it takes the state of the new list, but uses the earlier value for each file both lists hold. So an edit made during a run still starts the next run, as now.[^watch-merge] A run that ends without writing the list, as a crash does, leaves the previous list in force.

### Test marks: errors that do not stop the check, and the condition each one fails

- `generate_c` folds `collect_tests` into `ok`, as the `__` errors are, so pass 2, resolution, checking and `--index` still run.
- `check_symbol` gives each mark on a symbol the first condition the symbol fails (`mark_problem`), and `report_marks` appends it to today's message: `…in the source root (spec 7.8): 'f' is static`. A mark on no module-level symbol (a struct member, a statement) keeps today's message. A mark in a file the test build does not load gets `'<path>' is not a test file`.

### A mark in an unloaded file is judged on the lines the compiler keeps

The scan of unloaded files leaves `collect_tests`, which runs inside `generate_c` and has no compiler, and becomes a step of `test_project` ([src/main.cpp:788](../src/main.cpp#L788)), `check_unloaded_files`.

1. `marked_unloaded_files` (tests.cpp) lexes each file of `program.source_files` the build does not load, as written, as today. A file that does not lex is an error, as the user decided on 2026-11-30. It returns the files whose tokens hold a mark.
2. For those files only, the driver loads one more program with them as entries (`load_files`, the multi-entry loader `load_tests` uses, without the test-file marking and `std::test`). It lexes every module and runs `decide_conditionals` on it with the test build's command, in `<c dir>/unloaded/`. So each file's `#if` lines are decided against its own imports' headers, as its own build would decide them.
3. `report_unloaded_marks` (tests.cpp) reports the marks among those files' kept tokens.

If that load fails, its errors are reported at their places. One more error then names the marked files: Cove cannot tell whether their marks are compiled, as their `#if` lines need their imports. A file with no mark costs nothing beyond today's lexing.[^unloaded-design]

### `cove query` shows what each build held and names it

`run_query` keeps, for each build it checks, its command, its held diagnostics, its error count and whether it wrote an index.

- The diagnostics of every build that counted an error go to stderr before the answer.
- After the answer, one note per such build names it and its count. A build that gave no index says that no answer comes from it.
- With no index at all, the held diagnostics are the output, as the user decided on 2026-11-30, and the general line appears only when nothing was held.
- A build's command is the query's own command line with `query <kind> <subject>` replaced by `check`, and `--tests` added for the test build, each word quoted for the shell (`shell_word`). So a single file, a path with spaces, `--root` and `--release` all appear in the command the user would run.
- `query_builds` asks `source_exists`, which sees unsaved text, rather than `fs::exists`. When `find_test_files` fails (an unreadable `source/`, a directory reached twice), the query still runs the test build, which then stops with that error and is reported as above. A failed walk is no longer read as "no tests".
- `find_test_files` no longer reports "no `*_test.cove` files" itself: it returns true with no tests, and `load` reports that.
- `tools/cove_mcp.py` passes stderr on whenever it is not empty, so agents see these diagnostics too.

### One table says where each option applies

`check_mode_options` becomes a table of rows `{option, commands, mode, hint}` and one loop over the options given, in command-line order (`Options::given`, which `parse_options` fills, `--` included). The precedent is `QUERY_KINDS`, a constant table the same function checks against. A few rules are not about where an option applies, and they stay as statements: the query's kind and subject, `test` and `clean` taking no file, `--extract` with `--index`, and `--watch` with `--unsaved`.

`check_mode_options` moves before `init`'s dispatch in `main`, so `cove init --release` is an error too. An option that has no row for the command is an error. One whose row has the command but needs the other mode gets that row's hint. Internal Structure gives the rows and the message forms.

---

## Public API

```cpp
// src/backend/cc.h
/** How a child that ended with wait status `status` ended: `strsignal`'s text, else `exit status N`. */
std::string ending_text(int status);

/** The command words' identities: each word, then the digest of the file execvp runs for it (find_on_path). */
std::string compiler_identity(const std::vector<std::string> &words);

/**
 * Run `argv` with stdout and stderr in two temporary files, read into `out` and `err`.
 * @returns the wait status, or -1 when it could not be started, `err` then saying why.
 */
int run_captured(const std::vector<std::string> &argv, std::string &out, std::string &err);

pid_t start_process(const std::vector<std::string> &argv, const std::string &output, unsigned time_limit = 0,
                    const std::string &errors = "");   // errors: stderr's file; empty: with stdout in `output`
int run_process(const std::vector<std::string> &argv, const std::string &output = "", const std::string &errors = "");
std::vector<std::string> split_command(const std::string &command);  // now POSIX shell words, no expansion

// src/backend/c_probe.h
/**
 * The triple `<cmd.cc> <cmd.cflags> -dumpmachine` prints, kept in `<cache_dir>/<command_key(cmd)>` (no cache for an
 * empty `cache_dir`); "" with `problem` saying why when the compiler cannot be started or fails.
 */
std::string c_target(const CcCommand &cmd, const std::string &cache_dir, std::string &problem);

// src/modules/module_graph.h
/** Load `files`, each an entry under `root`, and what they import: load_tests without the test marking and std::test. */
bool load_files(const std::vector<std::string> &files, const std::string &root,
                const std::vector<std::string> &library_dirs, Program &program);

// src/sema/tests.h
/** In a test build, the files of `program.source_files` it does not load that hold a mark as written; `ok` false after a lexing error. */
std::vector<std::string> marked_unloaded_files(Program &program, bool &ok);
/** Report each mark in the modules of `scan` whose files are among `files`, on the lines the compiler keeps. */
bool report_unloaded_marks(const Program &scan, const std::vector<std::string> &files);

// src/program.h, new fields
std::string target_triple;                     // the compiler's -dumpmachine answer; empty when it gave none
std::string target_problem;                    // why it gave none
std::vector<std::string> looked_files;         // every module path the pre-pass tested
std::set<std::string> preprocessed_files;      // every file decide_conditionals' -E run included
```

`find_test_files` keeps its signature. It returns true with an empty `tests` when the walk succeeds and finds none.

---

## Internal Structure

### The option table

| Option | Commands | Mode | Hint when the mode differs |
|---|---|---|---|
| `--release` | deps emit check build run test query | project | a single file has no profiles |
| `--no-debug-info` | build run test | any | |
| `--root` | deps emit check build run query | file | a project's sources are in source/ |
| `-d` | emit build | file | a project's generated C goes to build/<profile>/c |
| `-o` | build | file | a project's executable is build/<profile>/<name> |
| `--cc`, `--cflag` | deps emit check build run test query | any | |
| `--c-visibility`, `--warn-c-names`, `--warn-unused-imports`, `-Werror` | emit check build run test query | any | |
| `-j` (row 1) | run | any | |
| `-j` (row 2) | build test | project | a single file's 'cove build' is one compiler call |
| `--filter`, `--timeout`, `--bench` | test | any | |
| `--tests` | check | project | a single file has no test files |
| `--index`, `--extract` | check | any | |
| `--unsaved` | check query | any | |
| `--watch` | build run test check | project | a single file is not watched |
| `--` | run | any | |

A row admits an option when it lists the command and its mode is `any` or the current one.

- **No row lists the command:** `'<option>' belongs to <commands>`, where the commands are every row's for that option, in order, each as `'cove <c>'`, joined with `, ` and a final ` and `.
- **A row lists the command but needs the other mode:** `'<option>' needs a project; <hint>` or `'<option>' needs a source file; <hint>`.

| Command line | Message (exit 2) |
|---|---|
| `cove run -o x f.cove` | `'-o' belongs to 'cove build'` |
| `cove build -o x` in a project | `'-o' needs a source file; a project's executable is build/<profile>/<name>` |
| `cove build -j 2 f.cove` | `'-j' needs a project; a single file's 'cove build' is one compiler call` |
| `cove run -j 2 f.cove` | accepted |
| `cove check -d out f.cove` | `'-d' belongs to 'cove emit' and 'cove build'` |
| `cove build -- a` | `'--' belongs to 'cove run'` |
| `cove emit --watch` | `'--watch' belongs to 'cove build', 'cove run', 'cove test' and 'cove check'` |
| `cove init --cc gcc` | `'--cc' belongs to 'cove deps', 'cove emit', 'cove check', 'cove build', 'cove run', 'cove test' and 'cove query'` |

### Mark problems (`mark_problem`, the first that holds)

| Symbol | Appended to the mark's error |
|---|---|
| in `source/util.cove`, not a test file | `'source/util.cove' is not a test file` |
| a module-level variable `x` | `'x' is not a function` |
| a function of an impl | `'f' is in an impl` |
| `static void f(void)` | `'f' is static` |
| a prototype with no definition | `'f' has no body` |
| `void f<T>(void)` | `'f' is generic` |
| `void f(int n)`, variadic, or `...args` | `'f' takes parameters` |
| `int f(void)` | `'f' does not return void` |
| a valid test, `[[test(1)]]` | `the mark takes no arguments` |

`mark_problem` replaces `is_test_shaped` and checks `is_test_module` first. The `Marks` set becomes a map from a mark's place to its problem, with "" for an accepted mark.

### Dependency files and shell words

| Text | Words |
|---|---|
| `.d`: `o.o: a.c my\ dir/b.h` | `a.c`, `my dir/b.h` |
| `.d`: `o.o: a.c \` newline ` b.h` | `a.c`, `b.h` |
| `.d`: `o.o: $$x.h c\#1.h` | `$x.h`, `c#1.h` |
| `.d`: `o.o: a.c` newline `a.h:` (`-MP`) | `a.c` |
| `.d`: `o.o: x\\\ y.h` | `x\ y.h` |
| shell: `"/opt/my cc/gcc" -m64` | `/opt/my cc/gcc`, `-m64` |
| shell: `-I/usr/include/my\ lib -DX=\"y\"` | `-I/usr/include/my lib`, `-DX="y"` |
| shell: `'a b'c` | `a bc` |

### The query's notes

```text
note: 'cove check' found 2 errors, shown on stderr, so answers may be incomplete
note: 'cove check --tests' stopped before name resolution with 1 error, shown on stderr, so no answer comes from it
```

`report_unloaded`'s stopped case reads `no index holds '<file>': '<command>' stopped before name resolution; its errors are shown above`. With no index and nothing held, the one line is `'<command>' stopped before name resolution and reported nothing, so there is nothing to query`, naming the first build.

### The watcher's loop

```cpp
std::vector<std::string> listed = read_watch_list(list);      // empty before the first run
for (bool first = true;; first = false) {
    std::map<std::string, std::string> before = watched_state(listed);
    // … start the run with COVE_WATCH_LIST set, wait for it, start the program …
    listed = read_watch_list(list);
    std::map<std::string, std::string> built = watched_state(listed);
    for (const auto &[file, digest] : before) {
        if (built.contains(file)) built[file] = digest;        // an edit during the run still counts
    }
    wait_for_change(listed, built, program);
    stop_program(program);
}
```

`watched_state` maps each path to its content's digest, or `-` for a file that cannot be read. A file created where the run looked for one therefore changes the state.

---

## Ordered Implementation Steps

1. **`src/backend/cc.h`, `src/backend/cc.cpp`: the process layer.**
    - Move `ending_text` here from `test_runner.cpp:192-195`, and `find_on_path` from `c_probe.cpp:59-77`. Add `compiler_identity`, which is `command_key`'s first loop.
    - `redirect_output(output, errors)`: open `output` and point descriptors 1 and 2 at it, or open `errors` for descriptor 2 when it is not empty.
    - `start_process`: create a pipe with `pipe2(O_CLOEXEC)` before `fork`. When `redirect_output` cannot open its file or `execvp` fails, the child writes `errno` to the pipe and `_exit`s, with no `perror`. The parent closes the write end and reads. On 4 bytes it reaps the child, sets `errno` and returns -1. Add the `errors` parameter. `run_process` passes `errors` on.
    - `run_captured`: make two `mkstemp` files in the temporary directory, as `pkg_config` does now. Run with `start_process(argv, out_file, 0, err_file)` and `waitpid`. Read both with `take_log`, and return the raw wait status. When the child cannot start, return -1 with `err` = `cannot run '<argv[0]>': <strerror>`.
    - `report_cc_failure(cmd, status)`: `-1` gives `could not be started`, else `failed (<ending_text>)`.
    - `run_parallel`: keep the first nonzero wait status and return it, -1 for a start failure. Its callers test `!= 0`.
    - `compile_and_link`: `start_process` plus `waitpid`, then the raw status to `report_cc_failure`.
    - `split_command`: shell words as the decision says, replacing the `istringstream` loop. Update the doc comment: "Quoting is not supported" goes.
    - `pkg_config`: use `run_captured`. Print `err` to stderr whatever the status, return false on a nonzero status, and split `out` with `split_command`.
    - `depfile_inputs(depfile, inputs)` (false when the file cannot be read or has no `:`) replaces the loop in `input_digest` (lines 79-91). `input_digest` becomes `depfile_inputs` then `files_digest`.
    - `compile_incrementally`'s `.sum` loop (lines 406-410): when the digest is empty, `warning(Loc{}, "cannot read '<path>', which '<c file>' depends on, so it is compiled again on every build")`. `<path>` is the `.d` file or the first input `load_source` cannot read.
    - `command_stamp`: append `compiler_identity(cmd.cc) + "\n"`.
    - Check: `grep -rn 'EXEC_FAILED_STATUS' src/` shows only its definition and the child's `_exit` calls in `cc.cpp`, and `grep -n 'istringstream' src/backend/cc.cpp` prints nothing.
2. **`src/project/test_runner.cpp`, `src/project/init.cpp`.** Remove `ending_text`; `cc.h` is already included. In `find_test_files` (lines 385-389), report only `ec`, and return true with empty `tests` when none is found. Update its doc comment in `test_runner.h:20-28`. `init.cpp:58` tests `status != -1` in place of `EXEC_FAILED_STATUS`. Check: `grep -n 'no \*_test.cove' src/` names only `main.cpp`.
3. **`src/backend/c_probe.cpp`, `src/backend/c_probe.h`.**
    - `command_key` uses `compiler_identity`.
    - `run_probe` uses `run_captured`, reading `err` as the log. The problem is `could not be started` for -1, and `failed (<ending_text>)` in place of `failed with status N`.
    - `run_kept_probe` uses `run_captured`. It reads line markers and `KEPT_MARKER` lines from `out`, and the compiler's errors from `err` with `report_located_error`. `why` uses `ending_text`.
    - `decide_conditionals` sets `program.preprocessed_files` from `files` before `warn_unsaved_headers`.
    - Add `c_target`: the key is `command_key(cmd)`. Read `<cache_dir>/<key>` with `read_cache`, whose one line is the triple. Otherwise run `cmd.cc`, `cmd.cflags` and `-dumpmachine` through `run_captured`, take the first line of `out`, and write it with `write_cache`. Failure gives `problem` = `the C compiler '<cc>' could not be started` or `the C compiler '<cc> -dumpmachine' failed (<ending_text>)`.
    - Check: `grep -n 'base + ".log"' src/backend/c_probe.cpp` prints nothing.
4. **`src/program.h`.** Add the four fields of Public API beside `target_arch` (line 329) and `source_files` (line 261). Doc comments name their writers.
5. **`src/modules/module_graph.cpp`, `module_graph.h`.**
    - `module_file` drops `const` and appends each path it tests, the target file's included, to `_program.looked_files`.
    - In `find_or_add`'s loop (lines 258-272), when `_program.target_arch` is empty and `_program.target_problem` is not, report a target file of the module in that directory, if there is one: `error(import.loc, "Cove cannot tell which file is module '<name>': '<dir>/<leaf>.<x>.cove' is a target file, and the target is unknown, as " + target_problem + " (spec 2.7)")`, and return null. A target file here is a `directory_iterator` entry named `<leaf>.<x>.cove` with no `.` in `<x>`.
    - Split `ModuleLoader::load_tests` into `load_entries(files)`, which adds each entry and loads the imports, and the test marking. `load_files` is the public wrapper, like `load_tests` (lines 525-536).
    - Check: a file with `import group;` beside `group.x86_64.cove`, run with `--cc cove-no-such-compiler`, gives that error at the import.
6. **`src/sema/tests.cpp`, `src/sema/tests.h`.**
    - `mark_problem(sym)` replaces `is_test_shaped` (lines 41-51) with the problems table. `Marks` becomes `std::map<std::pair<const SourceFile *, uint32_t>, std::string>`.
    - `accept_marks` records every unprefixed `test`/`bench` mark of the symbol, with `the mark takes no arguments` for one with arguments when the problem is otherwise empty. It returns whether one was accepted.
    - `report_marks(tokens, marks, unplaced)` appends `: <problem>`, or `: <unplaced>` when that is not empty and the mark has no entry.
    - `report_unloaded_marks(Program &)` becomes `marked_unloaded_files` (lexing only, keeping `scanned_files`) and the new `report_unloaded_marks(scan, files)`. That one passes `'<path>' is not a test file` as `unplaced`.
    - `collect_tests` (line 420) returns `ok` without the scan. Update the doc comment in `tests.h:22-32`.
7. **`src/main.cpp`.**
    - **Options and the table.** Add `Options::given`, which `parse_options` fills with each option's spelling (`--` too), and `Options::query_at`, the indexes of the kind and the subject. Write `OPTION_USES` and the loop in place of lines 344-379. Keep the query, `test`/`clean` file, `--extract`/`--index` and `--watch`/`--unsaved` statements. In `main`, call `check_mode_options` before the `init` branch (line 1139): no row lists `init`, so any option given with it is an error.
    - **The compiler and the target.** `compiler_words(opts, project)` holds lines 448-453; `make_cc_command` calls it. `cache_home()` comes out of `run_build_dir` (its loop), and `target_cache_dir()` is `cache_home() + "/cove/target"`, or "". In `run_program` (lines 886-887), build `CcCommand{compiler_words, user_cflags or opts.cflags}`, call `c_target`, and set `target_triple`, `target_problem` and `target_arch`: the triple's first part, with `arm64` mapped to `aarch64` (`ARM64` and `AARCH64` constants). Delete `target_arch(flags)`, `HOST_ARCH`, `TARGET_FLAG` and `LEGACY_TARGET_FLAG` (lines 126-139 and 827-846).
    - **Packages.** In `make_cc_command`, remember `cmd.cflags.size()` before the `link_items` loop. When the loop added flags and `program.target_triple` is not empty, call `c_target(cmd, …)`. If it answers a different triple: `error_general("the compile flags of the program's packages change the C compiler's target from '<a>' to '<b>', but target files were picked for '<a>'; give the target in cflags (spec 2.7)")` and return false. `make_cc_command` keeps its `const Program &` parameter.
    - **libclang's target.** In `generate_c` (line 524), libclang's flags are `--target=<triple>` (when the triple is not empty) followed by `cmd.cflags`.
    - **The test-mark fold.** In `generate_c` (line 551), `ok = cove::collect_tests(program) && ok;` after `collect_declarations`, which alone still returns early.
    - **The unloaded files.** In `test_project`, after `make_cc_command`: `bool generated = generate_c(…); bool marks = check_unloaded_files(opts, program, cmd, out + "/c");` and return `EXIT_COMPILE_ERROR` unless both hold. The new local `check_unloaded_files` follows the decision's three steps. It gives `scan` the build's `target_*` fields and `strict_c_visibility`, and uses `c_dir + "/unloaded"`. A failed `load_files` gives `error_general("cove test cannot tell whether the [[test]] and [[bench]] marks of <files> are compiled: the test build does not load these files, and their '#if' lines need their imports (spec 7.8)")`.
    - **`load`.** After `find_test_files`, an empty list is `error_general("no *_test.cove files in source/")` and false.
    - **The query.** `query_builds`: `bool walked = find_test_files(…)`. The program build runs when `!walked || tests.empty() || cove::source_exists("source/main.cove")`, and the test build when `!walked || !tests.empty()`. `run_query` keeps a `std::vector<QueryBuild>` (`command`, `held`, `errors`, `indexed`), built as the decision says. `check_command(opts, tests)` writes the command from `opts.command_line` without `query` and the `query_at` words, each through `shell_word`. `shell_word(word)` returns the word when every character is in `[A-Za-z0-9_./=:,+@%-]`, else the word in `"…"` with a backslash before each `"`, `\`, `$` and `` ` ``. `report_unloaded` in `src/sema/query.cpp:355-357` takes the new stopped text.
    - **The watch list.** `main` reads `COVE_WATCH_LIST` into `Options::watch_list` and `unsetenv`s it. `run_program` becomes a wrapper: `cove::Program program; int status = run_loaded(opts, project, start_dir, program);`, where `run_loaded` is the old body without its `Program`. Then, when `watch_list` is not empty, it calls `write_watch_list(program, opts.watch_list)`, which creates the parent directory and writes the sorted set of the files the decision lists, one per line. `watch_command` drops `roots`.
    - Update `USAGE` (lines 71 and 75): `--cflag` drops "--target=<triple> also picks target files", and `-j` reads "a project's build, run or test, or 'run' on a file".
8. **`src/project/watch.h`, `src/project/watch.cpp`.** Remove `WatchCommand::roots`. Add `WATCH_LIST = "build/watch-files"` and `WATCH_LIST_VARIABLE = "COVE_WATCH_LIST"`. `watched_state(listed)` returns the map of Internal Structure over `PROJECT_FILE`, the walk of `source` (lines 50-62 with `"source"` for `root`) and `listed`. `read_watch_list(path)` gives its lines, or none when the file cannot be read. `watch_project` follows Internal Structure: `setenv(WATCH_LIST_VARIABLE, fs::absolute(WATCH_LIST), 1)` before `start_in` and `unsetenv` right after it, so `start_program`'s program does not get it. `wait_for_change` takes `listed` and the map.
9. **`tools/cove_mcp.py:143`.** `text = done.stdout + done.stderr + note`. Update the doc comment at line 126.
10. **Tests** (Expected Behaviour lists the cases).
    - `tests/project/test_options.sh`: the table's rows.
    - `tests/project/test_target.sh` (new): a `fake-cc` wrapper that prints a triple for `-dumpmachine` and otherwise `exec cc`, with `cove deps` output and the counted runs; missing compiler cases.
    - `tests/project/test_watch.sh`: an `-I` header, a library module, a looked-for module.
    - `tests/project/test_incremental.sh`: line 82's `half-cc` passes `-dumpmachine` to `cc` too; the stamp after the wrapper's file changes; a project directory with a space; a signal-killed compile.
    - `tests/project/test_pkg_config.sh`: escaped spaces and stderr.
    - `tests/project/test_cove_test.sh`: mark problems, the fold, the unloaded `#if` cases.
    - `tests/project/test_query.sh`: lines 340 and 346, and the new notes.
    - `tests/project/test_c_probe.sh`: `#error` in the probe, and runs counted with `-dumpmachine`.
    - Message updates: `test_bench.sh:147`, `test_cove_test.sh:371`, `test_watch.sh:48`; `test_incremental.sh:97` drops `-j 2`.
11. **Documents and ssot** (Documentation Impact), and `ARCHITECTURE.md` items 1, 5, 7 and 8.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/backend/cc.h` |
| Modify | `src/backend/cc.cpp` |
| Modify | `src/backend/c_probe.h` |
| Modify | `src/backend/c_probe.cpp` |
| Modify | `src/program.h` |
| Modify | `src/modules/module_graph.h` |
| Modify | `src/modules/module_graph.cpp` |
| Modify | `src/sema/tests.h` |
| Modify | `src/sema/tests.cpp` |
| Modify | `src/sema/query.cpp` |
| Modify | `src/main.cpp` |
| Modify | `src/project/test_runner.h` |
| Modify | `src/project/test_runner.cpp` |
| Modify | `src/project/init.cpp` |
| Modify | `src/project/watch.h` |
| Modify | `src/project/watch.cpp` |
| Modify | `tools/cove_mcp.py` |
| Create | `tests/project/test_target.sh` |
| Modify | `tests/project/test_options.sh` |
| Modify | `tests/project/test_watch.sh` |
| Modify | `tests/project/test_incremental.sh` |
| Modify | `tests/project/test_pkg_config.sh` |
| Modify | `tests/project/test_cove_test.sh` |
| Modify | `tests/project/test_query.sh` |
| Modify | `tests/project/test_c_probe.sh` |
| Modify | `tests/project/test_bench.sh` |
| Modify | `docs/spec.md` |
| Modify | `docs/build.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `.agents/ssot/target-files.md` |
| Modify | `.agents/ssot/watch.md` |
| Modify | `.agents/ssot/pkg-config-packages.md` |
| Modify | `.agents/ssot/agent-queries.md` |
| Modify | `.agents/ssot/tests.md` |
| Modify | `.agents/ssot/generated-c.md` |
| Modify | `.agents/ssot/README.md` |

---

## Expected Behaviour

All cases are testable in `tests/project/` unless marked manual.

**Options** (`test_options.sh`): every row of the Internal Structure examples, each with exit status 2. `cove build -j 2 source/main.cove -d out -o single` fails, and the same without `-j 2` builds. `cove run -j 2 f.cove` runs. `cove clean --release` and `cove init --cc gcc` fail and create or remove nothing.

**Target** (`test_target.sh`, with `fake-cc` printing `$TRIPLE` for `-dumpmachine`):

| `fake-cc` prints | Files | `cove deps` shows |
|---|---|---|
| `aarch64-linux-gnu` | `source/group.cove`, `source/group.aarch64.cove` | `source/group.aarch64.cove` |
| `x86_64-pc-linux-gnu` | the same | `source/group.cove` |
| `arm64-apple-macos14` | the same | `source/group.aarch64.cove` |
| (missing compiler) | the same | error at `import group;`: `Cove cannot tell which file is module 'group': 'source/group.aarch64.cove' is a target file, and the target is unknown, as the C compiler '…' could not be started (spec 2.7)` |
| (missing compiler) | `source/group.cove` only | builds the graph; `tests/diagnostics/probe_unavailable` and `conditionals_unavailable` keep their expected lines |

- A second `cove deps` with the same compiler runs `fake-cc` no more times, counted as `test_c_probe.sh` counts. With `XDG_CACHE_HOME` and `HOME` unset, every run asks.
- A package whose `[pkg.x]` `cflags` hold `--target=aarch64-linux-gnu`, under a `fake-cc` that prints the triple of its `--target` flag, fails with the packages' target error.
- Manual: with `--cc aarch64-linux-gnu-gcc` installed, `cove check` of a file that imports `stdio.h` reads the aarch64 headers (`__aarch64__` is defined in an `#ifdef` branch libclang reads).

**Stamp** (`test_incremental.sh`): a build with `--cc "$PWD/wrap-cc"`, then the same after appending a comment line to `wrap-cc`, recompiles every object (`rebuilt` lists all).

**Endings:**

- A compile killed by a signal: a `kill-cc` wrapper that runs `kill -9 $$` for `-c`. The build fails with `C compiler '…/kill-cc' failed (Killed)`.
- A missing compiler: `C compiler 'nosuchcc' could not be started`.
- The `half-cc` case still reports `failed`, now `failed (exit status 127)`, and its one `not found` line.

**Probe output** (`test_c_probe.sh`): a module with `import c "stdio.h"; import c "stdlib.h"; import c "string.h";` and `#if 1` / `#error boom` / `#endif` reports `source/main.cove:<line>:2: error: #error boom` at its place, where today only `failed with status 1` shows.

**Dependency files** (`test_incremental.sh`): the project copied into a directory named `my proj`. A second build there compiles nothing, `rebuilt` being empty, and the `.sum` files are not empty. Removing a header after its object compiled (a `-include` of a file deleted by a wrapper after the compile) gives the `cannot read` warning. The `.d` grammar rows of Internal Structure are covered by builds in directories named `a b`, `c#1` and `$x`.

**pkg-config** (`test_pkg_config.sh`): a fake pkg-config that prints `-I"$PWD/my inc"`, backslash-escaped, and a warning on stderr. The header in `my inc` is found, and the warning shows on stderr. `PKG_CONFIG=/nonexistent/pkg-config` still names that path in its message (line 43).

**Watch** (`test_watch.sh`):

- A module including `inc/extra.h` with `cflags = ["-Iinc"]`: editing `inc/extra.h` starts a run.
- A module in a `COVE_PATH` directory that the program imports: editing it starts a run. Editing a module of that directory no module imports starts none.
- `import later;` with no `later.cove`: the run fails, then creating `source/later.cove` starts a run. With `later` in a `COVE_PATH` directory, creating that file starts a run too.
- `env` printed by the program of `cove run --watch` has no `COVE_WATCH_LIST`.

**Test marks** (`test_cove_test.sh`):

- Each problems row gives its error with the appended text.
- `[[test]] static void f(void) {}` plus `s.y` on an unknown member in another body gives both errors.
- `cove check --tests --index` there still prints the index.

**Unloaded files** (`test_cove_test.sh`, `source/scratch.cove`, which no test imports):

| `scratch.cove` | `cove test` |
|---|---|
| `#if 0` / `[[test]] void t(void) {}` / `#endif` | passes |
| `[[test]] void t(void) {}` | `source/scratch.cove:1:3: error: [[test]] marks … (spec 7.8): 'source/scratch.cove' is not a test file` |
| `#ifdef X` / mark / `#endif`, with `--cflag -DX` | the same error at the mark |
| `import missing;` and the `#if 0` mark | `cannot find module 'missing'`, then the `cannot tell whether the [[test]] and [[bench]] marks of 'source/scratch.cove' are compiled` error |
| `import missing;`, no mark | passes |
| does not lex | fails with the lexer's error, as now |

**Query** (`test_query.sh`):

- A project whose test file has a type error and whose program is clean: the answer prints, stderr holds the test build's error, and stdout ends with `note: 'cove check --tests' found 1 error, shown on stderr, so answers may be incomplete`.
- A test build that stops before resolution while the program indexes: its diagnostics go to stderr, and the note says `stopped before name resolution with 1 error, shown on stderr, so no answer comes from it`.
- A single file `my file.cove` with an error: `note: 'cove check "my file.cove"' found 1 error, shown on stderr, so answers may be incomplete`.
- A project with no `source/main.cove`, only tests, and an error: the note names `'cove check --tests'`.
- `source/` reaching one directory twice through links: the test build stops with that error, and the program build still answers.
- An unsaved `source/main.cove` (`--unsaved`, no saved file) is checked.

---

## Verification

- `make` (clang-tidy gate, ASan/UBSan build).
- `make test` only through the memory-guarded wrapper: recreate `guarded-test.sh` in the scratchpad from `/home/jika/.claude/projects/-home-jika-cpp-covelang/memory/guarded-test-runs.md` if it is missing, run it with `run_in_background`, and never run two heavy runs at once.
- Budget: `git diff feature/editor-accuracy-debugger -- src/ | grep '^+' | grep -v '^+++' | grep -vE '^\+\s*(//|/\*|\*|$)' | wc -l` minus the same count for `^-` lines is at most 270. Past it by more than a few lines, stop and report rather than trim by cleverness.
- `grep -rn 'HOST_ARCH\|LEGACY_TARGET_FLAG\|command.roots\|EXEC_FAILED_STATUS' src/` shows only `EXEC_FAILED_STATUS`'s definition and the child's `_exit` calls in `cc.cpp`.
- `grep -rn "run 'cove check'" src/` prints nothing.
- Manual: `strace -f -e trace=execve cove check` twice in the fixture shows no compiler on the second run.

---

## Documentation Impact

- `docs/spec.md` 2.7, line 213: the architecture is the first part of the triple the configured C compiler gives for `-dumpmachine` with the build's flags, `arm64` read as `aarch64`. Where the compiler cannot answer, an import of a module that has a target file is an error. A package's flags that change the target are an error. Spec 7.8, line 884: a mark in a file the test build does not load is judged on the lines the C compiler keeps there, decided with that file's imports, and a mark's error says which condition fails.
- `docs/build.md`:
    - Finding modules (line 42): the target and the new limits.
    - Options (lines 148-168): `--cflag`; `-j`, no longer "ignored by `cove build` on a file"; and a sentence after the table: an option that does nothing for the command is an error.
    - Line 172: the command's words follow shell quoting.
    - Packages (line 127): stderr shown, escapes honoured.
    - Watching (lines 211-236): the watched set and its limits.
    - Checking (line 240): `-dumpmachine` is asked once and kept in `<cache home>/cove/target/`.
    - Queries (lines 467 and 478): diagnostics and notes per build.
    - Testing (line 663): unloaded files' `#if`, and the problem appended to the error.
    - Incremental builds (lines 711-726): the stamp names the compiler's files; drop "paths with spaces in a dependency file are not supported"; the `cannot read` warning.
- `ARCHITECTURE.md`:
    - Item 1: `looked_files`; the target-file error where the target is unknown; `load_files`.
    - Item 5: `run_captured`, `ending_text`, the exec pipe, `compiler_identity` in the stamp, `depfile_inputs`.
    - Item 7: `check_mode_options`' table, `c_target`, `target_cache_dir`, libclang's `--target`, the query's builds, `write_watch_list` and the watcher's state, `check_unloaded_files` in `test_project`.
    - Item 8: `mark_problem`, and `collect_tests` folded into `ok`.
- `.agents/ssot/`:
    - `target-files.md`: replace the plan choice "with no process asked" and the gap list. Keep only "nothing checks that a module's target files declare what its other files do" and "`make test` compiles only the host's target files". Add the arm64 plan choice.
    - `watch.md`: the new watched set as a plan choice. Gaps: a header the run did not read, outside `source/`, such as one added to a `-I` directory, is not seen; a file read for the first time in a run and edited during it is seen only at its next change. Narrow the symlink gap to a new file in a directory reached through a link under `source/`, which the walk does not follow, and remove the `-I` and `COVE_PATH`-cost gaps.
    - `pkg-config-packages.md`: remove its gap.
    - `agent-queries.md`: the plan choices about held diagnostics; remove the gap "While a check gives an index, its diagnostics show only as the note".
    - `tests.md`: remove the gap about unloaded files' conditionals; add that an unloaded file whose imports do not load fails a run when it holds a mark.
    - `generated-c.md`: `<c dir>/unloaded/cove-c-kept.cache`, `build/watch-files` and `<cache home>/cove/target/`.
    - `README.md`: the Target files and Watch mode lines.

---

## Potential Challenges

- **libclang and a gcc triple.** `--target=x86_64-linux-gnu` replaces libclang's default `x86_64-pc-linux-gnu`. Compare `clang --target=x86_64-linux-gnu -v -E - </dev/null` with plain `clang -v` before relying on it. Both should list the same include directories on Debian and Ubuntu; if they differ, record the difference in the plan's notes.
- **`-dumpmachine` with the user's flags.** gcc accepts compile flags beside `-dumpmachine`. A flag gcc rejects makes `c_target` fail, which matters only where a target file exists. The build itself then fails on the same flag.
- **The exec pipe and `time_limit`.** Set up the pipe before `fork`, and close the read end in the child before `execvp`. The test runner's children keep their alarm and core limit.
- **Unloaded scan errors in shared modules.** A module the scan shares with the test build was lexed and decided by the test build first, so its errors there were already reported. The scan's own reports come from files only it reads.
- **`check_mode_options` before `init`.** `opts.entry` is `init`'s directory, so the `test`/`clean` file rules must not fire for `init`, and they do not, since they name their commands.

---

## Critical Files

- [src/main.cpp](../src/main.cpp): `check_mode_options`, `make_cc_command`, `generate_c`, `test_project`, `run_program`, `query_builds`, `run_query`, `watch_command`, `main`.
- [src/backend/cc.cpp](../src/backend/cc.cpp) and [src/backend/cc.h](../src/backend/cc.h): every process start.
- [src/backend/c_probe.cpp](../src/backend/c_probe.cpp): `command_key`, `read_cache`/`write_cache`, `run_probe`, `run_kept_probe`, `decide_conditionals`.
- [src/project/test_runner.cpp:193](../src/project/test_runner.cpp#L193): `ending_text`, the precedent for endings.
- [src/project/watch.cpp](../src/project/watch.cpp).
- [src/sema/tests.cpp](../src/sema/tests.cpp): marks.
- [src/modules/module_graph.cpp](../src/modules/module_graph.cpp): `module_file`, `find_or_add`, `load_tests`.
- [plans/implemented/trustworthy-test-results.md](implemented/trustworthy-test-results.md), Implementation Notes 7 and 19, and [plans/implemented/editor-accuracy.md](implemented/editor-accuracy.md), Implementation Note 19 (the leftovers).

---

## Non-Goals

- **Line mapping backwards** (report group 16): plan `line-mapping-backwards`.
- **The compiler's own include search for `--watch`.** A header created in an include directory none of whose files the run read is not seen. That would need the compiler's search list (`-v`) on every run; the gap is recorded in watch.md.
- **The final compile's depfiles in the watch list.** libclang's and the `#if` probe's files name the same headers but for a compiler's private ones, such as gcc's own `stddef.h`, which change only with the compiler.
- **Caching `-dumpmachine` by more than the command key.** A `ccache` wrapper's key digests `ccache` only, as `command_key` does today for every probe.

---

## Notes

[^budget]: Estimated net code lines in `src/`: `cc.cpp`/`cc.h` +70 (the exec pipe 10, `errors` redirect 5, `run_captured` 14, `split_command` +8, `depfile_inputs` +12, the warning 5, `compiler_identity` with `find_on_path` moved +16, endings 9, `pkg_config` -6); `c_probe.cpp` +10 (`c_target` 22, `find_on_path` moved -14, the probes 2); `test_runner.cpp` -5; `program.h` +4; `module_graph.cpp` +26 (looked files 2, the target-file error 12, `load_files` 12); `tests.cpp` +30 (`mark_problem` 20, the map and reasons 5, the split 5); `main.cpp` +88 (the table +20 net of the 45 lines it replaces, the target +8 net of the 20 lines removed, packages 6, libclang 2, the unloaded scan 22, the query +20, `shell_word` and `check_command` 10, the watch list 15, `cache_home` 3); `watch.cpp` +20; `query.cpp` 0. About 250.

[^exec-pipe]: Exit status 127 is also what `sh` returns when a command it runs is missing, as the `half-cc` wrapper of `test_incremental.sh` does. Reading 127 as "not started" names the wrong cause for any wrapper. The close-on-exec pipe is the standard way to learn whether `execvp` succeeded: it is closed by a successful exec, so the parent's `read` returns 0, and it holds `errno` otherwise.

[^no-dash-o]: The report proposed `-o <base>.i` for the `#if` probe. gcc refuses `-o` with `-E` and several input files ("cannot specify '-o' with '-c', '-S' or '-E' with multiple files"), and the probe passes one file per module in one run. Separate stdout and stderr give the same split for any number of files.

[^why-dumpmachine]: The C compiler that builds the program decides its target, whatever selects it: `--target` for clang, the driver's name for a cross gcc (`aarch64-linux-gnu-gcc`), or a flag inside `CC`. Only the compiler knows all of these; the flag scan saw the first only, and silently picked the host's target files for the others. Both gcc and clang print the triple for `-dumpmachine`, clang honouring `--target`.

[^target-cache]: The target is needed before the import pre-pass, so before a project's or a single file's C directory is chosen; the cache home is the one place every mode has. A file per key, rather than one file for all, keeps parallel runs with different compilers (as the test suite runs them) from overwriting each other's answer. `read_cache` checks its digest, so a file cut short is asked again. The key is `command_key`, the probes' key, so a compiler upgrade asks again.

[^make-escapes]: gcc's `mkdeps.cc` writes a space as `\ `, doubles the backslashes that precede a space, writes `#` as `\#` and `$` as `$$`, and leaves any other backslash alone; clang's `DependencyFile.cpp` follows it. Splitting on whitespace made a project directory with a space give every object an empty record, so every build compiled every object with no word said.

[^watch-env]: A hidden command-line option would have to pass through `parse_options` and the option table, and could be given by a user. The variable is removed by `main` before anything runs, so neither the program of `cove run --watch` (started by the watcher after it unsets the variable) nor a test's process sees it.

[^watch-merge]: The new list may name files the previous run did not read; for those the pre-run value is unknown, so their post-run value is used, and an edit to such a file during the run is seen only at its next change. For every file the previous run read, an edit during the run differs from the pre-run value and starts the next run, which is what "a change during a run starts the next one after it" (watch.md) needs.

[^unloaded-design]: The decision a loaded file gets is `decide_conditionals` over its own preprocessor lines, after the prelude and the headers of its C file, which come from its imports (`Program::c_headers`). An unloaded file has no such context in the test build, so it gets one from a load of its own; the multi-entry load makes one `-E` run for all marked files, cached in a directory of its own so that it does not replace the test build's `cove-c-kept.cache`. Loading only the files whose raw tokens hold a mark keeps a scratch file with a broken import from failing `cove test`: a file with no mark as written has none on the lines the compiler keeps. Deciding with a raw preprocessor run over the file alone, without its imports, was rejected: a `#if` on a header's macro would be decided wrongly.

---

## Implementation Notes

1. **`test_target_files.sh` changed too**, which the Files table does not list. It reached another architecture through `--cflag --target=…` with gcc as `cc`, and gcc ignores `--target` beside `-dumpmachine` (it prints its own triple, status 0), so those cases no longer pick the other architecture's files. The test now uses `target-cc`, a wrapper that answers `-dumpmachine` with the triple of its last `--target=` flag and compiles with `cc` without those flags; the legacy `-target <triple>` cases went with `LEGACY_TARGET_FLAG`, since the spelling is the compiler's business now. `test_check.sh`, also unlisted, expected a single file's check to leave only its header cache in the cache home, which now also holds the compiler's target under `cove/target/`.
2. **The `.d` file's first rule ends at its unescaped newline**, not at "the first name followed by an unescaped `:`". That is make's rule grammar, it leaves out `-MP`'s phony rules the same way, and it keeps a header whose path holds a `:`, which gcc and clang leave unescaped (checked with gcc 13 and clang 18: `k:l/odd.h` is written as is), from ending the list early. `test_incremental.sh` builds with headers in `a b`, `c#1`, `$x` and `k:l`. clang 18 writes a backslash in a path as `/` (`x\ y` becomes `x/\ y`), so a directory name holding a backslash cannot be read back from clang's file; that row of the grammar table is covered by gcc's output only and is left out of the end-to-end test.
3. **`check_unloaded_files` gives the scan a `CcCommand` of its own** (`make_cc_command` over the scan program, in `<c dir>/unloaded`), not the test build's. The scan's imports may come from other search directories or bring packages, whose `-I` and compile flags the test build's command lacks, so the `-E` run would fail or decide differently from the file's own build; with its own command it decides as that build would, which is what the plan's decision asks. Its packages' flags are asked of pkg-config as in any build.
4. **pkg-config that cannot start** is reported through `error_general` (`cove: error: cannot run '/nonexistent/pkg-config': No such file or directory`), followed by the existing "cannot get the flags" error; a pkg-config that ran has its stderr passed through as it printed it, whatever its status.
5. **`c_target`** reports a compiler that exits 0 but prints nothing as `the C compiler '<cc> -dumpmachine' printed no target`, since `failed (exit status 0)` would misname it.
6. **`find_on_path`** splits `PATH` by hand rather than with `istringstream` (the plan's check greps `cc.cpp` for it), and takes an empty entry, a trailing one included, as the current directory, as `execvp` does; `getline` dropped a trailing empty entry.
7. **`start_process` with no words** (`--cc " "`) returns -1 with `ENOENT` instead of passing a null `argv[0]` to `execvp`.
8. **`cove query` with no index** prints the held diagnostics of every check, not only the first's, so a program and a test build that stop for different reasons both show why; where both stop on the same shared module, its error shows once per check. `test_query.sh` compares the output with `cove check` followed by `cove check --tests`.
9. **Diagnostics are deduplicated by path** (audit round 1): the scan of unloaded files loads its own `SourceFile`s for modules the test build loaded too, and `g_reported` keyed errors by file address, so an error in a shared module would have been printed and counted twice, against the user's decision in `diagnostics.md`. `g_reported` now keys by `SourceFile::path`, and `error(path, line, col, …)`, the `-E` run's errors, joins `g_reported_at_paths`. Invariant: one diagnostic per path, offset (or line and column) and message per check; readers are `error` and `warning` and `cove query`, which still calls `forget_reported_errors` before each check so that each counts its own.
10. **libclang with gcc's triple**: `clang-18 --target=x86_64-linux-gnu -v -E -` lists the same `#include <...>` directories as plain `clang-18 -v -E -` (default `x86_64-pc-linux-gnu`) on Ubuntu 24.04, so passing gcc's triple to libclang changes no header search on the host.
11. **`--watch` and the scan**: `check_unloaded_files` adds the scan's looked-for paths and the files its `-E` run included to the test build's `Program::looked_files` and `preprocessed_files`, so what a marked file imports is watched too, which the plan's list of watched files left out.
12. **Message text**: `report_cc_failure` says `C compiler '…' could not be started: <reason>` for -1, the reason from `start_failure` (Note 14), and `failed (<ending_text>)` otherwise. The probes and `c_target` keep the planned `the C compiler '…' could not be started`, without the reason `run_captured` puts in `err`, as `tests/diagnostics/probe_unavailable` and `conditionals_unavailable` pin that text.
13. **Size** (my choice pending the user's review): by the Verification formula the branch adds 793 and removes 314 counted lines in `src/`, 479 net against the budget of 270 (441 before the audit's fixes, which added the reasons for start failures, the scan's watch files, path-keyed diagnostics, the unwritable cache home and the `-Werror` failure), and 5 changed lines in `tools/cove_mcp.py` (the doc comment and the line). Closing-brace lines account for 91 of the 209 over (111 added, 20 removed); the rest is the plan's steps as written and the fixes above, in the conventions' early returns and blank-line-separated statements, which the estimate counted as statements only. Trimming would mean folding branches into conditional expressions, which the plan rules out ("rather than trim by cleverness"); `join_list` could share `check_expr.cpp`'s file-local `quoted_list` if that moved to a header.
14. **Audit round 1 fixes**, each with the rule it restores:
    - **An unwritable cache home is none** (B1): `target_cache_dir` creates `<cache home>/cove/target` and returns "" when that fails or the directory is not writable, as `run_build_dir` treats an unusable cache home, so `HOME=/dev/null` runs ask the compiler each time and report nothing. Invariant: `c_target` writes only into a directory that exists and is writable; its only reader of the directory is itself.
    - **A start failure says why** (B2, rounds 1 and 2): `start_process` opens a child's output files in the parent, close-on-exec, so the pipe carries only `execvp`'s `errno`, and `start_failure` (cc.h) says why the last start failed: `cannot write '<path>': <reason>` for an output file, else `execvp`'s reason. `report_cc_failure` (`could not be started: <reason>`), `run_captured` (`cannot run '<argv0>': <reason>`), `run_executable` (which no longer passes -1 on as an exit status), the test runner and the watcher's `start_program` append it; none of them reports a file of its own, so an unwritable log reads `C compiler 'cc' could not be started: cannot write 'build/debug/obj/main.log': Permission denied`, naming the file as the cause. Invariant: every -1 from `start_process` comes with a `start_failure`, set before the return, and its callers add only their context. A compile that could not start leaves no log file behind. `test_cove_test.sh` pins the test runner's message through a log path that is a directory; a test executable whose exec fails is checked by reading only, as it would need the built test program to become unexecutable between its link and its run.
    - **The watch list keeps what failing and scanning runs read** (B3): `decide_conditionals` collects into `Program::preprocessed_files` directly, so a run whose `-E` run fails keeps the headers it included, and Note 11.
    - **`-Werror` on the dependency-file warning fails the build** (B5): `compile_incrementally` returns false, before the link, when the `.sum` loop counted an error, so no build reports an error and succeeds.
    - **One lexing error no longer hides the other unloaded files' marks**: `check_unloaded_files` reports the marks of the files that loaded and folds `ok` in last.
