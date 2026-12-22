# Watch mode

`--watch` on a project's `build`, `run`, `test` and `check`; contents polled every 250 ms; each run a new cove, one at a time; `run` restarts the program.

## Decisions

- 2026-11-29, the user's request: "I would also like to have a sort of watch-feature in Cove, that automatically recompiles whenever project files change". The request decided nothing about its form.
- 2026-11-29, accepted the recommendation: `--watch` works on projects only; a single file is rejected.
- 2026-11-29, accepted the recommendation: `cove run --watch` stops the running program before the rebuild, not after a build succeeds.
- 2026-11-29, accepted the recommendation: on a terminal, the screen is cleared before each run except the first, keeping the scrollback.
- 2026-11-30, user decision: only the argument taken as the `--watch` flag leaves the runs' command line, so a `--watch` that is an option's value (`--cflag --watch`, `--filter --watch`) or a program argument after `--` passes through.
- 2026-11-30, user decision: `--watch` with `--unsaved` is an error, as `--extract` with `--index` is, since each run reads the saved files.

## Plan choices

Plan choices, not the user's and open to change: an option, `--watch`, on a project's `build`, `run`, `test` and `check`, not a `cove watch` command; the watched files read every 250 ms and compared by their contents' digests, not inotify, and a run once the state differs from the last run's and two looks in a row agree; the watched set, `cove.project` and the `.cove` and `.h` files under `source/` and the library directories, dot-names skipped (replaced, below); each run a new cove through `/proc/self/exe` with the command line minus the argument taken as the `--watch` flag, `run` becoming `build` and the watcher starting the program itself; one run at a time, a change during a run starting the next one after it, never restarting a build or a test run; the program stopped with `SIGTERM`, then `SIGKILL` after 1 s; every test re-run on each change; the line `waiting for changes (exit status N)` on stderr after each run.

From the driver-process-facts plan (2026-12-02): the watched set is `cove.project`, the `.cove` and `.h` files under `source/`, so that a new file there starts a run, and the files the last run read or looked for, which it writes to `build/watch-files` when `COVE_WATCH_LIST` names it: every module's file, each path the import pre-pass looked at, each file a C header parse read, each file the `#if` decision's `-E` run included and the files the test build scanned for marks; the variable is removed by `main`, so neither the program of `cove run --watch` nor a test sees it, and a run that writes no list leaves the last one in force; the state after a run keeps the state before it for each file both lists hold, so an edit during a run starts the next one; a file that cannot be read has a state of its own, so one created where a run looked for it starts a run; the library directories are no longer walked.

From the repo-fixes plan (2026-12-05), plan choices: the state after a run is read before the run's `waiting for changes` line and before `cove run`'s program starts, so a change made once either shows starts the next run (test_watch.sh lost runs that way under load); each run but the first is preceded by `changed: ` and the files whose state differs, sorted, joined by `, `, named as the watcher holds them, so the test checks what started each run instead of waiting to see that nothing does.

From the recheck-watch-files plan (2026-12-22): the files that a question kept for the run only read, as the header note's recheck (`CReader::name_question` with a header), join `Program::preprocessed_files`, named by the question's `#include` directives, as `clang_getInclusions` leaves out every file included after a precompiled preamble; so an edit of a header only that recheck read, as one in an `-I` directory outside `source/`, starts a run.

## Known gaps

- A header that no run read, outside `source/`, such as one added to an `-I` directory, is not seen until a run reads it: that would need the compiler's include search list on every run.
- A file read for the first time in a run and edited during it, before its `waiting for changes` line, is seen only at its next change, as its state before the run is unknown.
- A new file in a directory reached through a symbolic link under `source/` is not seen, as the walk of `source/` does not follow links.
- A process the program starts is not stopped with it; a program that catches `SIGINT` outlives Ctrl+C; a `SIGTERM` sent to cove alone, not to the terminal's process group, leaves the program running.
- Outside Linux, where `/proc/self/exe` does not exist, a run cannot start.
