# Watch Mode — Implementation Plan

## Overview

`--watch` makes `cove build`, `cove run`, `cove test` and `cove check` keep running on a project: cove runs the command once, then again each time a watched file changes, until Ctrl+C. `cove run --watch` also stops the running program and starts the new build of it.

The watcher is a small loop in a new file, [src/project/watch.cpp](src/project/watch.cpp), beside the test runner. Each run is a new cove process with the same command line minus `--watch`, so every run behaves as the command does alone. The incremental compile of [src/backend/cc.cpp](src/backend/cc.cpp) (one object per module, compiled only when out of date) and the C header cache then make a run after one edit cost the Cove frontend plus one object compile. The watcher finds changes by reading the watched files every 250 ms and comparing digests of their contents. [src/main.cpp](src/main.cpp) gets the option, its checks and the hand-over; [src/backend/cc.h](src/backend/cc.h) exposes one existing helper.

**Budget: at most 150 lines of code added net in `src/`, about 230 with comments and blank lines.** The estimate per file is in [Addendum: Size](#addendum-size). Tests and documents are outside the budget.

---

## Decisions Made by the User

- 2026-11-29: a watch feature that recompiles automatically when project files change ("I would also like to have a sort of watch-feature in Cove, that automatically recompiles whenever project files change"). The request decided nothing about its form; the three decisions below came later the same day.
- 2026-11-29, accepted the recommendation: `--watch` works on projects only; a single file is rejected.
- 2026-11-29, accepted the recommendation: `cove run --watch` stops the running program before the rebuild, not after a build succeeds.
- 2026-11-29, accepted the recommendation: on a terminal, the screen is cleared before each run except the first, keeping the scrollback.

Everything below that is not in this list is this plan's choice and open to change. The brief's proposals were followed where they were simplest; the plan replaced inotify with polling and "restart a run on a change mid-build" with "queue the next run".

---

## Architecture Decisions

### An option, `--watch`, on a project's `build`, `run`, `test` and `check`

`--watch` is a flag that `parse_options` reads like `--release` ([src/main.cpp:239](src/main.cpp#L239)). `check_mode_options` ([src/main.cpp:279](src/main.cpp#L279)) rejects it on any other command and on a single file.[^option-form]

| Command line | Result |
|---|---|
| `cove run --watch -- input.txt` | watches; builds, then runs the program with `input.txt` |
| `cove test --watch --filter vec` | watches; each run is `cove test --filter vec` |
| `cove check --watch --tests` | watches; each run is `cove check --tests` |
| `cove emit --watch` | error: `'--watch' belongs to 'build', 'run', 'test' and 'check'`, status 2 |
| `cove run --watch tool.cove` | error: `'--watch' needs a project; a single file is not watched`, status 2 |

Single files are left out, as the user decided: a single file's source root can be any directory, such as a home directory with a script in it, and `cove run FILE` replaces cove with the program.[^projects-only]

### Each run is a new cove process

The watcher runs `/proc/self/exe` with the command line minus `--watch`, from the project directory, and waits for it with `run_process` ([src/backend/cc.cpp:267](src/backend/cc.cpp#L267)). For `run`, the command becomes `build` and the program arguments after `--` are dropped; the watcher starts the program itself. The precedent is the test runner, which runs the test executable as child processes and polls them ([src/project/test_runner.cpp:194](src/project/test_runner.cpp#L194)); `/proc/self/exe` is the path cove already uses to find itself ([src/modules/module_graph.cpp:33](src/modules/module_graph.cpp#L33), [src/sema/c_headers.cpp:32](src/sema/c_headers.cpp#L32)).[^child-process]

| Command line | What each run executes |
|---|---|
| `cove build --watch --release -j 4` | `cove build --release -j 4` |
| `cove test --watch --filter vec` | `cove test --filter vec` |
| `cove run --watch --cflag -O2 -- a b` | `cove build --cflag -O2`, then `build/debug/<name> a b` |

### What is watched

The watched files are `cove.project` and every `.cove` and `.h` file under `source/` and under each library directory (each `COVE_PATH` entry and the system directory, `Options::library_dirs`), at any depth. A file or directory whose name starts with `.` is skipped, as `find_test_files` skips them ([src/project/test_runner.cpp:131](src/project/test_runner.cpp#L131)).[^watch-set]

| Path | Watched | Why |
|---|---|---|
| `source/net/greet.cove` | yes | `.cove` under `source/` |
| `source/ffi/glue.h` | yes | `.h` under `source/`, where `import c "ffi/glue.h"` finds it |
| `cove.project` | yes | named |
| `<system dir>/std/io.cove` | yes | under a library directory |
| `source/.cache/x.cove` | no | in a directory whose name starts with `.` |
| `source/.#main.cove`, `source/main.cove~`, `source/notes.txt` | no | dot-file, or not `.cove` or `.h` |
| `/usr/include/stdio.h`, `build/debug/c/cove_types.h` | no | not under `source/` or a library directory |

### Polling the contents every 250 ms

Every 250 ms the watcher lists the watched files and reads each one; the state is the sorted list of paths, each with a digest of its contents (`text_digest`, [src/support/source.h:67](src/support/source.h#L67)). A run starts when the state differs from the one the last run started with and two looks in a row agree, so a burst of saves gives one run.[^polling] Touching a file without changing it runs nothing, as the incremental build compiles nothing for it.

| Time | Event | State seen | Result |
|---|---|---|---|
| 0.00 s | run starts with state A | A | |
| 0.10 s | editor saves `main.cove` | | |
| 0.25 s | look | B | differs from A, not yet stable |
| 0.50 s | look | B | same as the last look: run with B |

Three saves at 0.10, 0.20 and 0.30 s give states B, C and D: the looks at 0.25 and 0.50 s see B and D, the look at 0.75 s sees D again, and one run starts with D.

### One run at a time; a change during a run waits for it

The watcher waits for each run to end. A change made during a build, check or test run starts the next run once that one has ended and the state is stable.[^queue] Only the program of `cove run --watch`, which may never end, is stopped on a change, before the rebuild, as the user decided: the watcher sends it `SIGTERM`, waits up to 1 s for it to exit, then sends `SIGKILL`, and only then builds again.[^stop-first]

### The program of `cove run --watch` is the watcher's own child

After a successful build, the watcher reads `cove.project` again for the project's name, so a renamed project runs its new executable. It starts `build/<profile>/<name>` with the program arguments, in the directory cove was started from, as `build_project` does ([src/main.cpp:608](src/main.cpp#L608)). The program shares the terminal and its foreground process group with the watcher, so it reads standard input as it would under `cove run`, and Ctrl+C ends the watcher, the run and the program together, with no signal handling code.[^ctrl-c]

### Output between runs

Before each run but the first, when standard output is a terminal, the watcher clears the screen (`ESC [H ESC [2J`, which keeps the scrollback), as the user decided. After each run, and in `run` mode after the build fails or the program exits, it prints `waiting for changes (exit status N)` on stderr. N is the run's exit status, or the program's in `run` mode (128 + the signal number if a signal ended it, as `run_process` reports it).

---

## Public API

The command line, `cove help` and docs/build.md gain `--watch`. Inside the compiler:

```cpp
// src/project/watch.h
namespace cove {

/** What `--watch` runs on each change (docs/build.md, Watching). */
struct WatchCommand {
    /** The arguments of the cove each run starts: the command line without `--watch`; for `run`, `build` and nothing from `--` on. */
    std::vector<std::string> args;

    /** The directories whose `.cove` and `.h` files are watched, with `cove.project`: `source`, then each library directory. */
    std::vector<std::string> roots;

    /** `cove run --watch` only: the profile's output directory, `build/debug` or `build/release`; empty for other commands. */
    std::string program_dir;

    /** `cove run --watch` only: the program's arguments, and the directory it runs in, where cove was started. */
    std::vector<std::string> program_args;
    std::string start_dir;
};

/**
 * Run `command` now and again after each change of the watched files, one run at a time, from the project directory,
 * which must be the current one. Ends only when cove is killed, as by Ctrl+C.
 *
 * @returns false after reporting that a run could not be started.
 */
bool watch_project(const WatchCommand &command);

} // namespace cove
```

```cpp
// src/backend/cc.h — moved out of cc.cpp's anonymous namespace, unchanged
/** Convert a status from waitpid into an exit status as `run_process` returns it. */
int exit_status(int wait_status);
```

---

## Internal Structure

`watched_state` — the state the watcher compares:

```cpp
std::string watched_state(const std::vector<std::string> &roots) {
    std::vector<std::string> files = {PROJECT_FILE};

    for (const std::string &root : roots) {
        std::error_code ec;
        fs::recursive_directory_iterator entry(root, fs::directory_options::skip_permission_denied, ec);

        for (; !ec && entry != fs::recursive_directory_iterator(); entry.increment(ec)) {
            std::string name = entry->path().filename().string();

            if (name.starts_with('.')) {
                entry.disable_recursion_pending();   // a dot-directory's files are skipped too
            } else if (name.ends_with(".cove") || name.ends_with(".h")) {
                files.push_back(entry->path().string());
            }
        }
    }

    std::ranges::sort(files);
    std::string state;

    // A file that cannot be read counts as empty, so one unreadable header does not hide the changes of the others.
    for (const std::string &file : files) {
        std::string text;
        read_file(file, text);
        state += file + "\n" + text_digest(text) + "\n";
    }

    return state;
}
```

`watch_project` — the loop (helpers named in the comments):

```cpp
std::vector<std::string> argv = {SELF_EXE};          // then command.args
std::string built = watched_state(command.roots);
pid_t program = -1;

for (bool first = true;; first = false) {
    // clear_screen(first): only when !first && isatty(STDOUT_FILENO)
    int status = run_process(argv);

    if (status < 0) { error_general("cannot start cove for the next run"); return false; }

    if (status == 0 && !command.program_dir.empty()) {
        program = start_program(command);             // reads cove.project, cd start_dir, start_process, cd back
    }

    if (program < 0) { report_waiting(status); }

    for (std::string seen = built;;) {
        std::this_thread::sleep_for(POLL_INTERVAL);
        int wait_status = 0;

        if (program > 0 && waitpid(program, &wait_status, WNOHANG) == program) {
            report_waiting(exit_status(wait_status));
            program = -1;
        }

        std::string now = watched_state(command.roots);

        if (now != built && now == seen) { built = now; break; }

        seen = now;
    }

    stop_program(program);                            // SIGTERM, up to STOP_GRACE polling WNOHANG, SIGKILL, waitpid
    program = -1;
}
```

`start_program` returns -1 after `load_project` reports a broken `cove.project` (only possible if it changed after the build read it) or after reporting `cannot run '<exe>'` when `start_process` fails; the waiting line then shows the build's status. It changes directory with the `std::error_code` overload of `fs::current_path`, as `build_project` does, and makes the executable's path absolute first.

---

## Ordered Implementation Steps

1. **Expose `exit_status`.** In [src/backend/cc.cpp:51](src/backend/cc.cpp#L51) move `exit_status` out of the anonymous namespace (after its closing `} // namespace`, before `start_process`) and declare it in [src/backend/cc.h](src/backend/cc.h) after `run_process`, with its existing doc comment. Check: `grep -n 'int exit_status' src/backend/cc.h` — one match.

2. **Create `src/project/watch.h`** with the license header, `#pragma once`, `<string>`, `<vector>`, and `WatchCommand` and `watch_project` exactly as in Public API.

3. **Create `src/project/watch.cpp`** with the license header and these file-scope constants in an anonymous namespace, each with a doc comment:
    - `SELF_EXE = "/proc/self/exe"`: the running cove, as in `module_graph.cpp`.
    - `POLL_INTERVAL{250}` (`std::chrono::milliseconds`): how often the files are read. 250 ms keeps the delay after a save under half a second, and reading a project with std (about 45 files, 300 kB) takes well under a millisecond.
    - `STOP_GRACE{1000}`: how long a program gets to exit after `SIGTERM` before `SIGKILL`.
    - `STOP_POLL{10}`: how often `stop_program` checks whether the program has exited.
    - `CLEAR_SCREEN = "\x1b[H\x1b[2J"`: cursor home and erase the screen, keeping the scrollback.

    Then the helpers `watched_state`, `report_waiting(int status)` (writes `waiting for changes (exit status N)\n` to `std::cerr`), `start_program`, `stop_program(pid_t)` (does nothing for a pid below 1), and `watch_project`, following Internal Structure. Includes: `<algorithm>`, `<chrono>`, `<csignal>`, `<filesystem>`, `<iostream>`, `<sys/wait.h>`, `<thread>`, `<unistd.h>`, and `backend/cc.h`, `project/project.h`, `project/watch.h`, `support/diag.h`, `support/source.h`. The Makefile finds the new file by itself (`find src -name "*.cpp"`). Check: `grep -c 'inotify' src/project/watch.cpp` — 0.

4. **Add the option to [src/main.cpp](src/main.cpp).**
    - `Options` ([src/main.cpp:132](src/main.cpp#L132)): add `bool watch = false;` with the doc comment "`--watch`: run the command again whenever a watched file changes (docs/build.md, Watching)", and `std::vector<std::string> command_line;` with "The arguments after `cove`, which `--watch` runs again without itself."
    - `parse_options` ([src/main.cpp:216](src/main.cpp#L216)): set `opts.command_line = args;` after `opts.command = args[0];`, and add `else if (arg == "--watch") { opts.watch = true; }` beside `--index`.
    - `check_mode_options` ([src/main.cpp:279](src/main.cpp#L279)): before the `clean` branch add
      `opts.watch && command not one of build, run, test, check` → `"'--watch' belongs to 'build', 'run', 'test' and 'check'"`, then
      `opts.watch && !project_mode` → `"'--watch' needs a project; a single file is not watched"`.
    - Add `std::string profile_dir(const Options &opts)` returning `opts.release ? "build/release" : "build/debug"`, with a doc comment, and use it in `build_project` ([src/main.cpp:586](src/main.cpp#L586)).
    - Add `cove::WatchCommand watch_command(const Options &opts, const fs::path &start_dir)`: copies `opts.command_line` without each `"--watch"`; for `run` it stops at the first `"--"`, replaces `args[0]` with `"build"` and sets `program_dir = profile_dir(opts)`; `roots` is `"source"` then `opts.library_dirs`; `program_args = opts.program_args`, `start_dir = start_dir.string()`. Name every field in the designated initializer, as `run_tests` does for `RunningTest`.
    - `run_project` ([src/main.cpp:773](src/main.cpp#L773)): after the `clean` branch and before `load_project`, add `if (opts.watch) { return cove::watch_project(watch_command(opts, start_dir)) ? 0 : EXIT_COMPILE_ERROR; }`. The watcher does not read `cove.project` itself before the first run: a broken one is reported by each run and fixed while watching.
    - `#include "project/watch.h"`.

    Check: `grep -n '"--watch"' src/main.cpp` — the parse branch and `watch_command`.

5. **`cove help`.** In `USAGE` ([src/main.cpp:36](src/main.cpp#L36)) add `[--watch]` to the `cove test` synopsis line, and under options, after `--index`:
   `  --watch           build, run, test, check in a project: run again whenever a source, std or cove.project file changes`.

6. **Build** with `make` (alone: no other build or test run at the same time) and try it by hand in a scratch project: `cove run --watch`, edit `source/main.cove`, see the program restart; Ctrl+C ends it.

7. **Add `tests/project/test_watch.sh`** as in [Addendum: Test sketch](#addendum-test-sketch). Check: `bash -n tests/project/test_watch.sh`.

8. **Documentation**, as Documentation Impact lists: docs/build.md, README.md, ARCHITECTURE.md stage 7, CLAUDE.md, the new `.agents/ssot/watch.md` and its index line.

9. **Run `make test`** only through the guarded wrapper (Verification).

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Create | `src/project/watch.h` |
| Create | `src/project/watch.cpp` |
| Modify | `src/main.cpp` |
| Modify | `src/backend/cc.h` |
| Modify | `src/backend/cc.cpp` |
| Create | `tests/project/test_watch.sh` |
| Modify | `docs/build.md` |
| Modify | `README.md` |
| Modify | `ARCHITECTURE.md` |
| Modify | `CLAUDE.md` |
| Create | `.agents/ssot/watch.md` |
| Modify | `.agents/ssot/README.md` |

---

## Expected Behaviour

Automated (tests/project/test_watch.sh) unless marked manual.

1. `cove emit --watch` fails with `'--watch' belongs to 'build', 'run', 'test' and 'check'`, status 2; `cove build --watch source/main.cove` fails with `'--watch' needs a project; a single file is not watched`, status 2.
2. `cove build --watch` builds at once, prints `waiting for changes (exit status 0)`, and the executable works.
3. A changed `.cove` file under `source/` starts one run; the new executable has the change.
4. `touch source/main.cove`, a new `source/notes.txt`, a new `source/.cache/x.cove` and a new `source/main.cove~` start no run.
5. A syntax error in `source/main.cove` gives the run's diagnostics and `waiting for changes (exit status 1)`; removing it gives a run with status 0.
6. A change to a `.cove` file in a `COVE_PATH` directory starts a run, even one no module imports.
7. A change to `cove.project` starts a run.
8. `cove run --watch -- a`, started in `source/net`, runs the program with `a` in `source/net`; a change stops it (its process is gone) and runs the new build; the new program's exit prints `waiting for changes (exit status 0)`.
9. A burst of saves within 250 ms gives one run (manual: save-all in an editor with several files modified; count the runs).
10. A change during a long build or test run starts exactly one further run after it ends (manual: `cove test --watch` with a test that sleeps 3 s; save twice during it).
11. A program that ignores `SIGTERM` is killed 1 s later (manual).
12. On a terminal, the screen is cleared before the second and later runs; with output to a file, no escape sequence is written (manual for the terminal; the automated log must not contain `\x1b`).
13. Ctrl+C on a terminal ends the watcher, a run in progress and the program, and returns to the shell (manual).
14. `cove test --watch` and `cove check --watch` re-run the whole command on each change, `--filter` and `--tests` included (manual; the same code path as case 2).

---

## Verification

- `make` builds with clang-tidy as an error gate; run it alone.
- `make test` only through the guarded wrapper of the memory file `guarded-test-runs.md`: recreate `guarded-test.sh` in the scratchpad from that file, then run it with `run_in_background`, as `guarded-test.sh <worktree> <log>`; never two heavy runs at once. `project/test_watch` must pass, and every other test as before.
- `grep -n 'Watching' docs/build.md` — the new section and the option row's link.
- Manual: cases 9 to 13 in a scratch project, with the release build if a debug build is too slow to judge timing.

---

## Documentation Impact

- **docs/build.md**:
    - A row in the options table after `--index`: `| \`--watch\` | \`build\`, \`run\`, \`test\` and \`check\` in a project: run again whenever a watched file changes, until Ctrl+C ([Watching](#watching)) |`.
    - A new section `## Watching` after `## Scripts`, before `## Checking`: what `--watch` does and on which commands (the first table of the first decision, shortened); a `console` example (`cove run --watch -- input.txt`); what is watched (the path table); that a change is a change of contents, a file added or a file removed, seen within 250 ms and acted on once two looks agree, so a run starts 250–500 ms after the last save; that each run is the command alone in a new cove, so the incremental build and the header cache keep it cheap; one run at a time, a change during a run starting the next one after it; `cove run --watch` stopping the program (`SIGTERM`, `SIGKILL` 1 s later) before building, running it from the starting directory with the arguments after `--`; the `waiting for changes (exit status N)` line; the screen cleared on a terminal; Ctrl+C ending all of it; then the Limits of `.agents/ssot/watch.md`'s known gaps, in user words.
- **README.md**: after the Scripts bullet ([README.md:76](README.md#L76)), `- Watching: \`cove run --watch\` builds and restarts the program, and \`cove test --watch\` runs the tests, each time a source file changes ([how](docs/build.md#watching)).` It links to build.md, not rationale.md: watching is tooling with no lowering, so it gets no rationale section.
- **ARCHITECTURE.md**, stage 7 ([ARCHITECTURE.md:11](ARCHITECTURE.md#L11)), after the sentence on `library_dirs()`: "`--watch` (`Options::watch`, a project's `build`, `run`, `test` and `check`) hands `watch_command`'s `WatchCommand` to `watch_project` (`src/project/watch.cpp`) after changing to the project directory and before reading `cove.project`: it runs `/proc/self/exe` with `Options::command_line` minus `--watch` (for `run`, `build` without the program arguments) through `run_process`, one run at a time, then every 250 ms reads `cove.project` and the `.cove` and `.h` files under `source/` and the library directories, dot-names skipped (`watched_state`), and runs again once the state differs from the last run's and two looks agree; for `run` it starts `build/<profile>/<name>` in the starting directory after a successful build, reaps it with `waitpid(WNOHANG)`, and stops it with `SIGTERM`, then `SIGKILL` after 1 s, before the next build."
- **CLAUDE.md**: item 7 of Architecture ([CLAUDE.md:31](CLAUDE.md#L31)) ends "…`cove check` and its `--index`, `--watch`."; the CLI bullet ([CLAUDE.md:19](CLAUDE.md#L19)) becomes `cove init|build|run|clean|emit|check|deps|test [-j N] [--watch]`.
- **.agents/ssot/watch.md** (new): title `# Watch mode`, a one-line summary, then
    - Decisions: the user's request of 2026-11-29 quoted; then, dated 2026-11-29 and marked "accepted the recommendation": projects only, single files rejected; `cove run --watch` stops the program before the rebuild; on a terminal, the screen cleared before each run but the first, keeping the scrollback.
    - Plan choices, not the user's and open to change: the option `--watch` on a project's `build`, `run`, `test` and `check`; polling of contents every 250 ms, a run once two looks agree; the watched set; each run a new cove through `/proc/self/exe`; one run at a time, a change during a run queued; the program stopped with `SIGTERM`, then `SIGKILL` after 1 s; all tests re-run; the waiting line.
    - Known gaps: C headers outside `source/` and the library directories (system headers, a `-I` directory of the project's own) are not watched; directories reached through a symbolic link under a root are not searched; a process the program starts is not stopped with it, a program that catches `SIGINT` outlives Ctrl+C, and a `SIGTERM` sent to cove alone leaves the program running; a `COVE_PATH` entry that holds the project's `build/` directory sees the generated headers change, which gives one extra run after a change; every watched file is read every 250 ms, so a large `COVE_PATH` tree costs that much reading; outside Linux, where `/proc/self/exe` does not exist, a run cannot start.
- **.agents/ssot/README.md**: after the Scripts line ([.agents/ssot/README.md:57](.agents/ssot/README.md#L57)), `- [Watch mode](watch.md): \`--watch\` on a project's build, run, test and check; contents polled every 250 ms; each run a new cove, one at a time; \`run\` restarts the program.`
- No spec change: the language is untouched.

---

## Potential Challenges

- **The program and stdin**: the program must stay in cove's process group; do not call `setpgid` in `start_program`, or a program that reads the terminal is stopped by `SIGTTIN`.
- **Zombies and `waitpid`**: the watcher has at most one child at a time (the run, or the program), so each `waitpid` names its pid; never `waitpid(-1)` here.
- **Test timing under ASan**: a debug build of cove is slow, so the test's waits allow 60 s each and the whole watcher is bounded by `timeout 300`.
- **`timeout` and the test's cleanup**: `timeout` puts the watcher in a process group of its own and passes a `SIGTERM` on to it; a background job of a non-interactive bash ignores `SIGINT`, so the test ends the watcher with `kill`, not Ctrl+C.
- **`--watch` as a value**: `--cflag --watch` makes `--watch` a C flag, so `opts.watch` stays false and nothing is watched; nothing to handle.

---

## Critical Files

- [src/main.cpp](src/main.cpp): `Options`, `parse_options`, `check_mode_options`, `build_project` (the start directory and `run_executable`), `run_project`.
- [src/project/test_runner.cpp](src/project/test_runner.cpp): the precedent for child processes, the poll loop of `run_tests` and the `SIGKILL` of `kill_overdue` ([src/project/test_runner.cpp:111](src/project/test_runner.cpp#L111)).
- [src/backend/cc.cpp](src/backend/cc.cpp) and [src/backend/cc.h](src/backend/cc.h): `start_process`, `run_process`, `exit_status`.
- [src/support/source.h](src/support/source.h): `read_file`, `text_digest`.
- [src/project/project.h](src/project/project.h): `PROJECT_FILE`, `load_project`.
- [src/modules/module_graph.h:48](src/modules/module_graph.h#L48): `library_dirs()`, already absolute.
- [tests/project/lib.sh](tests/project/lib.sh) and [tests/project/test_build.sh](tests/project/test_build.sh): the test helpers and fixture use.

---

## Non-Goals

- **Single files** (`cove run --watch tool.cove`): rejected with an error, as the user decided; possible later, watching only the files the last run loaded.
- **inotify, FSEvents or another notification API**: polling serves every system and file system.
- **Running only the affected tests**: every run re-runs the whole command.
- **Restarting a build or a test run on a change**: the next run waits.
- **An option for the interval, for clearing or for the signal**: none until asked.
- **Bare `cove --watch`**: the command must be named.
- **Keeping an index file fresh**: there is none to keep. The `agent-queries` plan stores no index (each `cove query` checks again), and the extension reads `cove check --index` from its output.

---

## Addendum: Size

| File | Code lines | With comments and blanks |
|---|---|---|
| `src/project/watch.cpp` (constants, `watched_state`, `report_waiting`, `start_program`, `stop_program`, `watch_project`, includes) | 95 | 145 |
| `src/project/watch.h` | 15 | 30 |
| `src/main.cpp` (two fields, parse, two checks, `profile_dir`, `watch_command`, dispatch, usage) | 35 | 50 |
| `src/backend/cc.h`, `src/backend/cc.cpp` (`exit_status` moved and declared) | 3 | 5 |
| **Total** | **~148** | **~230** |

---

## Addendum: Test sketch

`tests/project/test_watch.sh`, with the license header, run in a fresh copy of the fixture (`source/main.cove` imports `net::greet`, project name `app`):

```sh
source "$(dirname "$0")/lib.sh"

# --watch (docs/build.md, Watching): a run at once and after each change of contents, the watched set, and cove run's
# program stopped and started again. Each watcher runs under timeout, which ends it after 300 s at the latest.

# waits N: wait up to 60 s until log holds N "waiting for changes" lines.
waits() {
    for _ in $(seq 600); do
        [ "$(grep -c 'waiting for changes' log)" -ge "$1" ] && return 0
        sleep 0.1
    done

    echo "no run $1 within 60 s:" >&2
    cat log >&2
    return 1
}

fails "'--watch' belongs to 'build', 'run', 'test' and 'check'" "$COVE" emit --watch
fails "'--watch' needs a project; a single file is not watched" "$COVE" build --watch source/main.cove

export COVE_PATH=$PWD/path
timeout 300 "$COVE" build --watch </dev/null >log 2>&1 &
watcher=$!
trap 'kill $watcher 2>/dev/null || true' EXIT

waits 1
grep -q 'waiting for changes (exit status 0)' log
prints "hello from greet" build/debug/app

# A change of contents runs again.
sed -i 's/arg %s/argument %s/' source/main.cove
waits 2
prints "$(printf 'hello from greet\nargument x')" build/debug/app x

# Same contents, other suffixes, dot-names: no run.
touch source/main.cove
echo notes >source/notes.txt
mkdir source/.cache
echo 'int x;' >source/.cache/x.cove
cp source/main.cove source/main.cove~
sleep 1.5
[ "$(grep -c 'waiting for changes' log)" -eq 2 ]

# An error, then its fix.
echo 'int oops(' >>source/main.cove
waits 3
grep -q 'waiting for changes (exit status 1)' log
sed -i '$d' source/main.cove
waits 4
[ "$(grep -c 'waiting for changes (exit status 0)' log)" -eq 3 ]

# A COVE_PATH module, imported or not, and cove.project.
echo '// edited' >>path/ab.cove
waits 5
echo '# edited' >>cove.project
waits 6
[ "$(grep -c $'\x1b' log)" -eq 0 ]

kill $watcher
wait $watcher || true

# cove run --watch: the program runs from where cove started, with the arguments after --, and a change stops it.
cat >source/main.cove <<'COVE'
import c "stdio.h";
import c "unistd.h";

int main(int argc, char **argv) {
    char dir[4096];
    printf("v1 %d %s %s\n", (int)getpid(), getcwd(dir, sizeof dir), argc > 1 ? argv[1] : "-");
    fflush(stdout);
    sleep(60);

    return 0;
}
COVE
: >log
(cd source/net && exec timeout 300 "$COVE" run --watch -- a </dev/null >../../log 2>&1) &
watcher=$!

for _ in $(seq 600); do grep -q '^v1 ' log && break; sleep 0.1; done
first=$(awk '/^v1 /{print $2}' log)
grep -qx "v1 $first $(pwd -P)/source/net a" log

sed -i 's/v1/v2/; s/sleep(60)/sleep(0)/' source/main.cove
waits 1
grep -q "^v2 [0-9]* $(pwd -P)/source/net a\$" log
if kill -0 "$first" 2>/dev/null; then echo "the first program still runs" >&2; exit 1; fi
grep -q 'waiting for changes (exit status 0)' log
```

Negative checks use `[ … ]` or `if`, never `! cmd`: bash's `-e` ignores the status of a negated command, so `! cmd` could never fail the test. The implementer may tighten the sketch (for example a helper for the `v1` wait) but keeps every check.

---

## Notes

[^option-form]: An option fits the existing parser in two lines and keeps every other option where it is. `cove watch <command>` was considered and rejected: it needs a second command parse, a rule for which commands may follow it, and a usage line of its own, for the same behaviour.

[^projects-only]: A project names its sources: `source/` and the library directories. A single file's root is the file's directory, which may be a home directory, and walking it every 250 ms would be slow; `cove run FILE` also replaces cove with the program through `fexecve`, so a watched single file would need a second run path.

[^child-process]: Running the stages again inside the watcher would carry state from run to run: the error count and the repeated-error filter of `support/diag.cpp`, `-Werror`'s global setting, the `Program` and its arenas, the build lock `lock_build` holds until cove exits, and `build_project`'s change of directory before it runs the program. A new process starts clean every time and needs no reset code. Its cost is cove's start-up, a few milliseconds beside the frontend's own run. `/proc/self/exe` is Linux-only, as the system directory's default and the header cache already are; a port to another system replaces all three together. Polling itself works on any system.

[^watch-set]: These are the directories a project's modules can come from (spec 2.6), so a new module file, a deleted one or an edited std module is seen without knowing what the last run loaded; the watcher never runs the import pre-pass itself, which would print its diagnostics a second time. `.h` covers the headers a project keeps in `source/`, which the C compiler finds through `-I source`, and the headers beside a binding module in `COVE_PATH`. Other files are left out so that a program writing data files into `source/` (with `cove run --watch` started there) does not restart itself in a loop. System headers change only with a package upgrade. In the most common case, a project using std with no `COVE_PATH`, the watcher reads `cove.project`, the project's own files and std's 31 modules (about 210 kB), well under a millisecond from the page cache.

[^polling]: Polling was chosen over inotify. inotify is Linux-only and not recursive: it needs a watch per directory, new watches when a directory appears, handling of queue overflow, and care for editors that save by writing a temporary file and renaming it. It also misses edits made from Windows to files under `/mnt/c` in WSL, and changes on network file systems. Polling handles all of these with the same twenty lines, on macOS too. Comparing contents rather than modification times matches the incremental build, which also compares contents (docs/build.md, Incremental builds), and reuses `text_digest`. Waiting for two equal looks is the debounce: editors finish a save, a rename or a save-all in well under 250 ms.

[^queue]: Killing a run mid-way would cost more than it saves. The `cove test` child starts the tests as its own children, which would keep running until their alarm (the timeout plus 5 s) after the child died; a killed build loses the compiles in progress, while a finished one leaves its objects for the next run to reuse. Builds after one edit are short, so the wait is short.

[^stop-first]: Stopping the program before the build frees the ports, files and terminal it holds before the new program needs them, and the build never runs beside an old program reading the same files. `SIGTERM` first lets a program clean up; `SIGKILL` after 1 s bounds the wait for one that does not exit. Keeping the old program until a build succeeds would leave a server or a game running through a typo, at the cost of a few lines and two programs' worth of ports and files for a moment; the user chose stopping first.

[^ctrl-c]: A terminal sends `SIGINT` for Ctrl+C to its whole foreground process group. The watcher, its run and the program are all in it, and each ends by default, so no handler is needed. A run killed in the middle leaves the build as an interrupted build does: `compile_incrementally` removes the records of objects being compiled first, so the next build compiles them again.

---

## Implementation Notes

- **Line numbers and neighbours.** The editor series moved the code the plan cites (`parse_options`, `check_mode_options`, `build_project`, `run_project`) and added `--extract` and `--unsaved`; nothing in the plan's design conflicted. The options row of docs/build.md went after `--unsaved`, the last of the check-only rows that now follow `--index`, rather than directly after `--index`.
- **`wait_for_change`.** The inner loop of the Internal Structure sketch became a helper of its own, `wait_for_change(roots, built, program)`, so that `watch_project` reads as one run, the program's start, the wait and the stop, as the conventions' decomposition rule asks. Its behaviour is the sketch's.
- **Size, over: accepted by the user (2026-11-30).** The branch adds to `src/` about 183 lines of code net when brace-only lines and includes count (149 without the 34 brace-only lines, which the plan's estimate left out), against the plan's 150, and 325 lines with comments and blanks, against about 230: `watch.cpp` 207 (plan 145), `watch.h` 47 (plan 30), `main.cpp` +69 (plan 50), `cc.h`/`cc.cpp` +2; the two fixes the user asked for on 2026-11-30 (below) added 6 code lines and 12 in all to `main.cpp`. The overrun is the brace-only lines, the conventions' doc comments and blank lines, the `wait_for_change` split and the audit's `start_in` (below); I kept the code as it is rather than trimming comments or merging helpers. The alternative is to fold `wait_for_change` back into `watch_project` and shorten the doc comments, saving about 15 lines.
- **`--watch` as a value or program argument: user decision 2026-11-30, fixed.** `watch_command` removed every `--watch` from the command line, as the plan says, so in `cove check --watch --cflag --watch` the runs got a `--cflag` without its value, a gap the plan did not list. The user ruled that only the flag leaves: `parse_options` records the index of each argument it takes as the flag (`Options::watch_flags`, so a repeated `--watch` leaves no run watching too) and where the program arguments start (`Options::program_at`, past the `--` or, for `cove run FILE`, after the file), and `watch_command` copies the command line up to the program arguments for `run`, else whole, without those indexes, so a `--` that is an option's value no longer cuts the command line short either. Invariant: a run's command line is the command alone. test_watch.sh watches `cove check --watch --watch --cflag --watch`, whose runs failed with status 2 before the fix, and checks that no run watches, which a first draft recording only the last flag's index let one do, and its `cove run --watch` section passes `--watch` as the program's argument; the gap is gone from `.agents/ssot/watch.md`.
- **`--watch` with `--unsaved`: user decision 2026-11-30, an error.** `check_mode_options` rejects the pair with `'--watch' checks the saved files on each change; it takes no '--unsaved'`, after `--watch`'s command check, as it rejects `--extract` with `--index`; the test row failed before (the watcher ran, under the row's `timeout`), and docs/build.md says so.
- **Test.** `tests/project/test_watch.sh` follows the sketch, adds the status 2 checks of case 1, a header in a subdirectory of `source/`, a new and a removed file (audit rounds 1 and 2), a `shows` helper for the `v1` wait, and a `stop_watcher` function that the `EXIT` trap and each section call, so that no watcher outlives the script. It failed before the code existed (unknown option `--watch`) and passes in about 6 s with the debug build.
- **Manual checks (cases 9 to 13), done with the debug build in a scratch project.** Three saves 0.1 s apart gave one run (9). `cove test --watch` with a 3 s test and two saves during it gave exactly one further run (10). A program ignoring `SIGTERM` was gone 1.5 s after the save, 1 s of grace after the 0.25 to 0.5 s detection (11). Under `script`, a pty, the second run began with `ESC [H ESC [2J` and the first did not (12); a Ctrl+C written to the pty ended the watcher with status 130 and its program, and `ps` showed no `cove` or program left (13). Case 14 runs the same code path as 2, with `--filter` passed through, as case 10 showed.
- **Audit round 1: each run starts where cove was started (`start_in`).** The plan ran each child cove from the project directory, so a relative `COVE_PATH` or `COVE_HOME` entry, which spec 2.6 takes from the directory cove starts in, named another directory in the runs than for the command alone and than the watcher watched. Invariant restored: a run is the command alone, so its working directory is the one cove was started in. Readers: the child's `library_dirs()` (now the same directories the watcher computed and watches), its `find_project_dir()` (it finds, from the same directory, the project the watcher found), its diagnostics (relative to the project directory, as the child changes there itself), and the watcher's own relative paths (`source`, `cove.project`, `program_dir`, `load_project`), which stay right because the watcher changes directory only around the `fork` and back. `start_in` holds that change for the run and for the program, replacing `start_program`'s own; the run's `run_process` became `start_in` plus `waitpid`. The run section of the test now imports a `COVE_PATH` module through `COVE_PATH=../../path` from `source/net`; it failed before the fix ("cannot find module 'extra'") and passes after.
- **Audit, past the round cap: accepted by the user (2026-11-30).** Round 1 found the two blocking items above, round 2 closed the first and left the second partial (no change at depth), and its fix moved the test's header to `source/ffi/glue.h`. To stay within the audit's cap of three rounds, the third round was the final full review, which also ruled on that partial finding: closed, with nothing blocking. Its advisory findings are left for the user, unfixed. The alternative was a third follow-up round and a fourth, final one past the cap.
