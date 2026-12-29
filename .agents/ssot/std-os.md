# Processes and the environment

`std::os`: programs start through `posix_spawn` after std's own `PATH` search, a name with a `/` unchecked as Rust's, with only 0, 1 and 2 open in the child; `Child` and `Status`, four waits; `exec` by descriptor with a retry; `fork`; `env` reads `environ` in place; `cpu_count` as `hardware_concurrency`; `output` reads a program's output through one pipe, and no pipe is public.

## Decisions

The user's decisions of 2026-12-15, recorded in `plans/implemented/std-os.md` (Decisions Made by the User): the tier 2 modules the compiler port needs, `std::os` among them, are written before the port and designed against the C++ compiler's uses, and `std::thread` is not needed; one arena per process, allocating APIs take `const Allocator *alloc = nullptr`, destructor functions plus `defer`, and an optional value is a `(T, bool)` result or a nullable pointer; std uses the real POSIX headers under `-D_DEFAULT_SOURCE` ([Paths and files](paths-and-files.md)), a GNU-only name declared in Cove only where needed, by the `memrchr` precedent; every descriptor std opens is close-on-exec, and `std::os`'s spawn passes a child only the descriptors it is given (rule 6 of [Paths and files](paths-and-files.md)). The plan's questions were decided as recommended (2026-12-15): the test runner's `alarm` and core-file limit, which `posix_spawn` cannot set in the child, belong to the port, which can use `os::fork` and `os::exec`; `std::os` has no pipes (changed on 2026-12-29, below). `Child::wait` stays `const` and the caller resets the `Child` (user decision 2026-12-15): once a wait reports that a child ended, by `wait`, a `try_wait` that returns true, or `wait_any` or `try_wait_any` returning it, its process id is freed and the kernel may reuse it, so the caller sets the `Child` to `{}`, and every other copy of it, such as the one `spawn` or `fork` gave when one of the `_any` waits returned it, as `Child`'s doc comment and the guide say; `wait` does not take a non-const receiver to clear the id, as `io::Fd::close` does not (recorded in the plan's Implementation Notes, audit round 3).

`spawn` passes a name with a `/` to `posix_spawn` unchecked, as Rust's `Command` does (user decision 2026-12-16, option 2 of `plans/implemented/std-os-run-speed.md`): the `stat` and `access` before the spawn cost about 4 to 8 µs of a 470 µs spawn of `/bin/true` and left `os::run` behind Rust's `Command::status`, and glibc's `posix_spawn` reports a missing or forbidden file itself; under QEMU's user mode such a file reads as an exit with 127 (Known gaps). A name without a `/` keeps std's search in the parent, and `find_program` still checks a name with a `/`.

`os::output` runs a program and gives what it printed, with its `Status` and an `Error` (user decision, 2026-12-29). It changes the answer of 2026-12-15 that `std::os` has no pipes: that was decided for the compiler port, which reads a child's output through temporary files, while The Book of Cove's Part 5 showed that an ordinary program then needs 15 lines and a file on disk for it.

## Plan choices

Plan choices of `plans/implemented/std-os.md` (2026-12-15), not the user's and open to change:

- `std::os` is free functions and two 4-byte handle types, as `std::fs` and `io::Fd`: `Child` holds the process id and `Status` the wait status, each with `{}` meaning no child and an exit with 0; the C names come from two raw modules, `std::posix::wait` (`sys/wait.h`) and `std::posix::spawn` (`spawn.h`), shaped as `std::posix::stat`.
- Programs start through `posix_spawn`, whose cost does not grow with the parent's memory, where `fork` and `exec` cost 8 ms at 512 MiB; glibc reports the exec's own failure as its result, so no report pipe.
- std searches `PATH` itself, in the parent, before the spawn of a name without a `/`, by glibc 2.39's `execvp` rules (`/bin:/usr/bin` when unset, an empty entry the current directory, past `ENOENT`, `ENOTDIR`, `ESTALE`, `ENODEV` and `ETIMEDOUT`, `EACCES` remembered); a candidate is a regular file that `access(X_OK)` allows, a directory `EACCES`; `find_program` gives the same answer, and checks a name with a `/` the same way, which `spawn` does not (Decisions); no `/bin/sh` fallback for `ENOEXEC`.
- Each spawn: `adddup2` for each of `Redirects`' three descriptors that is not `{}`, in the order input, output, errors, as a shell's redirections; then `addclosefrom_np(3)`, glibc 2.34's, so that only 0, 1 and 2 reach the child; the arguments copied with null bytes into one block from the caller's allocator; the closing costs up to about 2 µs.
- Four waits on one internal `waitpid` loop that retries `EINTR`: `child.wait()`, `child.try_wait()`, `os::wait_any()`, `os::try_wait_any()`; `wait`, `try_wait` and `send_signal` on `{}` make no call (`ECHILD`, `ESRCH`), since 0 would name the process group.
- `Status::code()` is the shell's `$?`, 128 plus the signal for a signal; `signal()` tells the two apart; `signal_text` is `strsignal`'s.
- `std::os` passes on four signals, `SIGABRT`, `SIGINT`, `SIGKILL` and `SIGTERM`, and C's `exit`; it installs no handler.
- `exec` is `fexecve` on an `io::Fd`; on `ENOENT` of a close-on-exec descriptor it clears the flag and tries once more, for a program started through an interpreter, and sets the flag again when the second try fails too.
- `spawn`, `exec` and `fork` flush C's output streams first.
- `env` walks `environ` in place, declared in Cove as `[[export("environ")]] extern char **_environ;`, since glibc's `unistd.h` declares it only with `_GNU_SOURCE`; a name that is empty or holds `=` or a null byte is never set; `set_env` and `unset_env` copy their texts through the same block as spawn's arguments.
- `error::NULL_BYTE` (10) for a text other than a path that holds a null byte ([Errors](errors.md)).
- `cpu_count` is `sysconf(_SC_NPROCESSORS_ONLN)`, as libstdc++'s `hardware_concurrency`, not the affinity mask.
- No public pipe, no grace-period helper (the guide's `stop.cove` shows the loop), no per-child working directory or environment.

Plan choices of `plans/implemented/std-lines-output-format.md` (2026-12-29), not the user's and open to change:

- `output` takes `run`'s parameters. The child's input and errors stay this process's, as in a shell's `$(…)`; Rust's `Command::output` gives an empty input and takes the errors apart, which needs `poll` over two pipes. `.errors = io::Fd::from_raw(1)` joins the errors to the text. A `Redirects` with an `output` is `EINVAL`, before anything starts.
- One pipe, and the order write end closed, read to the end, read end closed, wait: no deadlock, and a program that still writes after a failed read ends by `SIGPIPE`. One that ignores `SIGPIPE`, as a child inherits from this process, and never ends is waited for; `output` sends no signal. The pipe's descriptors are moved to 3 or more, since a process that closed 0, 1 or 2 would get those numbers: its own buffered output then went into the text, and the child could hold the read end (found in review).
- `output` ends when every holder of the pipe has closed it, so also after a program that the child left in the background, as `$(…)` does.
- On failure the text is empty, holding no block, and the `Status` is `{}`; the read's failure comes before the wait's. An exit code or a signal is no failure.
- `pipe2` is declared as `_pipe2`, as `std::io` declares `mkostemp`. `fs::read_file`'s loop reads the pipe, shared as `fs::_read_rest`, so `std::os` imports `std::fs`.

## Known gaps

- Under QEMU's user mode, which turns `CLONE_VM | CLONE_VFORK` into a `fork`, `posix_spawn` returns success for an `exec` that fails, so a file named with a `/` that is missing or cannot be run, or a failure inside `execve` itself, such as a missing dynamic loader or `ENOEXEC`, reads as the child exiting with 127. The search runs in the parent, so a name without a `/` that finds nothing to run is still `ENOENT` or `EACCES`, and `find_program` still checks a name with a `/`. `os_test`'s `spawn_reports_missing_and_forbidden_programs` asks `posix_spawn` whether it reports a failed `exec` or returns success, and expects the error natively and the 127 under QEMU.
- The search and `find_program` use `access`, which checks the real user and group ids, where `execve` uses the effective ones; they differ only in a set-user-ID or set-group-ID program.
- The environment is not thread-safe, as in C: `env`'s view, `set_env` and `unset_env` race another thread's change.
