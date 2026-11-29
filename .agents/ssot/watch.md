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

Plan choices, not the user's and open to change: an option, `--watch`, on a project's `build`, `run`, `test` and `check`, not a `cove watch` command; the watched files read every 250 ms and compared by their contents' digests, not inotify, and a run once the state differs from the last run's and two looks in a row agree; the watched set, `cove.project` and the `.cove` and `.h` files under `source/` and the library directories, dot-names skipped; each run a new cove through `/proc/self/exe` with the command line minus the argument taken as the `--watch` flag, `run` becoming `build` and the watcher starting the program itself; one run at a time, a change during a run starting the next one after it, never restarting a build or a test run; the program stopped with `SIGTERM`, then `SIGKILL` after 1 s; every test re-run on each change; the line `waiting for changes (exit status N)` on stderr after each run.

## Known gaps

- C headers outside `source/` and the library directories, system headers and a `-I` directory of the project's own, are not watched.
- Directories reached through a symbolic link under a watched directory are not searched.
- A process the program starts is not stopped with it; a program that catches `SIGINT` outlives Ctrl+C; a `SIGTERM` sent to cove alone, not to the terminal's process group, leaves the program running.
- A `COVE_PATH` entry that holds the project's `build/` directory sees the generated headers change, which gives one extra run after each change.
- Every watched file is read every 250 ms, so a large `COVE_PATH` tree costs that much reading.
- Outside Linux, where `/proc/self/exe` does not exist, a run cannot start.
