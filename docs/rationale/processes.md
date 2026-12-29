# Processes

**Why.** `std::os` starts programs through `posix_spawn`, not `fork` and `exec`. glibc's `posix_spawn` makes the child
with `clone(CLONE_VM | CLONE_VFORK)`, which copies no page tables, so its cost does not grow with the parent's memory.
A `fork` copies them. Starting `/bin/true` and waiting for it took, with glibc 2.39:

| Parent's touched memory | `posix_spawn` | `fork`, `execv` |
| --- | --- | --- |
| none | 447 µs | 502 µs |
| 512 MiB | 434 µs | 8,064 µs |
| 2 GiB | 433 µs | 28,361 µs |

That matters to a program that keeps one arena and never frees it, as Cove's own compiler will, since its memory only
grows. Rust's `Command` takes `posix_spawn` on glibc where it can, and Go uses `clone(CLONE_VM | CLONE_VFORK)`, for the
same reason. `posix_spawn` also reports the failure of the child's `exec` as its own result, so no pipe has to carry it
back to the parent.

std looks for a program's name on `PATH` itself, in the parent, before the spawn, by `execvp`'s rules. glibc's
`posix_spawnp` and `execvp` search in the child, so the parent cannot tell which file ran. One search gives
`find_program` and `spawn` the same answer, so a program that digests the compiler it runs, as Cove's does to tell
compilers apart, digests the file `spawn` starts. The search also keeps its answers exact under QEMU's user mode,
where `posix_spawn` returns success for an `exec` that fails.

A name with a `/` names the file itself, so it needs no search. `spawn` passes it to `posix_spawn` unchecked, as Rust's
`Command` does, and glibc reports a missing file or one it cannot run as `posix_spawn`'s result. Under QEMU's user
mode such a file reads as the child exiting with 127. `find_program` still checks the file, for a caller that wants
the answer before the spawn.

A spawned child gets descriptors 0, 1 and 2 and no other, by a file action that closes the rest. That holds also for
a descriptor that C code opened without close-on-exec, which Rust's and Go's children inherit.

`std::os` is the facade, and its raw C names come from `std::posix::spawn` and `std::posix::wait`, as every other
`std::posix` module gives one header. A process is a `Child`, a struct holding its id, as `io::Fd` holds a descriptor,
and its zero value is no child, which no call passes to `waitpid` or `kill`, where 0 would mean the whole process
group.

`os::output` reads what a program prints through one pipe. With one there is no deadlock: this process closes its copy
of the write end, reads to the end, and only then waits. When a read fails, or the text's memory runs out, it closes the
read end before the wait, so that a program which goes on writing ends by `SIGPIPE` and no child is left behind. The pipe
is made close-on-exec in one step, by `pipe2`, so no program that another thread starts can hold it open. glibc declares
`pipe2` only under `_GNU_SOURCE`, so `std::os` declares it.

**Cost.** The spawn of a name without a `/` checks each `PATH` candidate with a `stat` and an `access`. For the file
it runs, that takes about 4 to 8 µs of the 470 µs of starting `/bin/true` and waiting for it. A name with a `/` costs
no check. The spawn then makes one allocation, which holds the argument pointers and their bytes with null bytes. It
flushes C's streams with `fflush` and calls `posix_spawn`. The child closes the descriptors from 3 up, which adds at
most about 2 µs. `os::run` of `/bin/true` takes as long as Rust's `Command::status`, within the spread
([Limits](../performance/limits.md)).

`run` adds a `waitpid`. `output` adds a pipe and the reads, and its text's block doubles as it grows. `env` walks the environment with a `strncmp` per entry and copies nothing, so a name of any
length works. `set_env` and `unset_env` cost one allocation of their texts, then `setenv`'s or `unsetenv`'s own.
`cpu_count` is a `sysconf`, which reads `/sys/devices/system/cpu/online`. `Status`'s methods are a few instructions on
the wait status.

**Not chosen.**

- Checking a file named with a `/` before the spawn, as the search checks its candidates: it kept `ENOENT` and
  `EACCES` exact under QEMU's user mode. But it cost about 4 to 8 µs of a 470 µs spawn of `/bin/true`, which left
  `os::run` behind Rust's `Command::status`, and the user chose parity with Rust (2026-12-16). Asking once per process
  whether `posix_spawn` reports a failed `exec` would be exact everywhere, but its probe costs about 135 µs, the
  savings of about 17 to 34 spawns.
- `spawn` by `fork` and `exec`, as the C++ compiler does: a spawn would cost 8 ms at 512 MiB and need a pipe to report
  a failed `exec`. It would let the child run code before the `exec`, such as setting an alarm or a resource limit for
  a test; a program that needs that uses `os::fork` and `os::exec` instead.
- `output` through a temporary file, which programs had to write themselves before: about 15 lines, a file on disk, and
  its removal on every path.
- `output` giving the errors as a second text, as Rust's `Command::output` does: two pipes at once need `poll`, or the
  program and its reader wait for each other when one pipe fills. Most callers want the errors on the terminal, where a
  shell's `$(…)` leaves them, and `.errors = io::Fd::from_raw(1)` puts them into the one text.
- A public function for a pipe: each use beyond `output`, such as giving a child its input while reading its output,
  needs `poll` and care about which end is open where. It can be added when a program needs one.
- An `env` that copies the value into a `String`: the view costs nothing, and a caller that keeps it past a change
  copies it with `String::from`. `getenv` itself would need the name copied with a null byte, which a stack buffer
  limits and an allocation makes costly.
- Passing on all of `signal.h`: several hundred names would come into `os::`. `std::os` passes on the four a program
  sends or tests for most, and a program that needs another imports `std::posix::signal`.
- A `wait` that clears the `Child`: it would need a receiver that is not `const`, and every other copy, such as the
  one `spawn` gave when `wait_any` returns the child, would still hold the freed id. The caller sets each to `{}`, as
  `io::Fd::close`, also `const`, leaves the `Fd` to its caller.
- A function that stops a child with a grace period: its polling interval, or a wait on `SIGCHLD` or a `pidfd` with
  their process-wide effects, is the caller's choice. The loop is ten lines with `try_wait`, `time::Instant` and
  `time::sleep`, as [the guide](../std/os.md#stopping-a-child) shows.
- A `cpu_count` that counts the CPU affinity mask, as Go's `runtime.NumCPU` and Rust's `available_parallelism` do: it
  would change a program's default parallelism under `taskset` or a container's CPU set, where C++'s
  `hardware_concurrency` does not.
