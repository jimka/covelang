# std::os

[The standard library](README.md)

`std::os` is processes and the environment: starting programs and waiting for them, sending them signals, replacing
or copying this process, environment variables and the processor count. Programs start through `posix_spawn`, whose
cost does not grow with this process's memory. Every function returns its values, then an `Error` from
[std::error](error.md), which the caller must use.

`import std::os;` gives the functions and types as `os::name`, and passes on `Error`, `Str` and `String`, the types
they return, as `os::Error`, `os::Str` and `os::String`. It also passes on C's `exit`, as `os::exit`, and the
four signals a program most often sends or tests for: `os::SIGABRT`, `os::SIGINT`, `os::SIGKILL` and `os::SIGTERM`.

[The `std::os` reference](../api/std/os.md) gives each function with the C function it calls and its cost.

```cove
// parallel.cove
import std::os;
import std::io;
import std::error;
import std::string { Str };
import std::types { size_t };

/** The shell commands to run; the last one fails. */
static const Str COMMANDS[] = { "echo one", "echo two", "exit 3" };

/** How many commands run at once. */
static constexpr size_t MOST_RUNNING = 2;

/**
 * Runs `COMMANDS` through `/bin/sh`, at most `MOST_RUNNING` at a time, and counts those that did not succeed.
 *
 * Parameters:
 * - `failed`: the counter to add to.
 *
 * Returns:
 * - `os::Error`: the first failure to start or wait for a command, or success.
 */
os::Error run_all(size_t *failed) {
    size_t count = sizeof(COMMANDS) / sizeof(COMMANDS[0]);
    size_t next = 0;
    size_t running = 0;

    while (next < count || running > 0) {
        if (next < count && running < MOST_RUNNING) {
            Str args[] = { "/bin/sh", "-c", COMMANDS[next] };
            os::Child child, os::Error e = os::spawn(args);

            if (e.failed()) {
                return e;
            }

            io::printf("command %zu is process %d\n", next, child.id());
            next++;
            running++;

            continue;
        }

        os::Child child, os::Status status, os::Error e = os::wait_any();

        if (e.failed()) {
            return e;
        }

        running--;

        if (!status.success()) {
            io::printf("process %d ended with %d\n", child.id(), status.code());
            *failed += 1;
        }
    }

    return (os::Error){};
}

int main() {
    size_t failed = 0;
    os::Error e = run_all(&failed);

    if (e.failed()) {
        stderr.printf("parallel: %s\n", error::message(e));

        return 1;
    }

    io::printf("%zu failed\n", failed);

    return failed == 0 ? 0 : 1;
}
```

## Starting programs

`os::spawn(args)` starts a program as a child of this process and returns its `Child`, which the caller waits for.
`args` is the program's name, then its arguments, as a `Slice<const Str>`, so an array of `Str` passes as it is.
`os::run(args)` starts it and waits, returning its `Status`. The child gets this process's environment and its
current directory, so a program that needs another for one child changes its own around the call, with `os::set_env`
or `fs::set_current_dir`.

A `Redirects`, the second parameter, says where the child's descriptors 0, 1 and 2 come from. Each of its three
`io::Fd`s that is not `{}` replaces this process's descriptor, in the order input, output, errors, as a shell's
redirections act. So `.errors = io::Fd::from_raw(1)` after an `.output` sends errors where output goes, as `>log 2>&1`
does:

| `Redirects` | The child's 0, 1, 2 |
| --- | --- |
| `{}` or a null pointer | this process's 0, 1, 2 |
| `{ .output = log }` | 0; `log`; 2 |
| `{ .output = log, .errors = log }` | 0; `log`; `log` |
| `{ .input = null, .output = log, .errors = io::Fd::from_raw(1) }` | `null`; `log`; `log` |

Only those three descriptors reach the child: every other one is closed in it, whether this process opened it
close-on-exec or not. Before starting the child, `spawn` flushes C's output streams, so that what this process printed
comes before the child's output.

A name with a `/` is the file itself, which `spawn` passes to `posix_spawn` as it is, so that the C library reports a
file it cannot run. Any other name is looked for in each `PATH` entry in turn, by `execvp`'s rules, and
`os::find_program(name)` gives the file `spawn` would run, checking a name with a `/` too. A candidate is found when it
is a regular file that this process may execute; a directory counts as `EACCES`, as `execve` gives for one. The search
goes on past a candidate that is missing, and past one it may not run, which it reports only when nothing else is
found; any other failure, such as `ELOOP`, ends it:

| Name | `PATH` | Result |
| --- | --- | --- |
| `"sh"` | `"/usr/local/bin:/usr/bin"`, only `/usr/bin/sh` exists | `"/usr/bin/sh"` |
| `"prog"` | `"d1:d2"`, `d1/prog` not executable, `d2/prog` executable | `"d2/prog"` |
| `"prog"` | `"d1"`, `d1/prog` not executable | `EACCES` |
| `"prog"` | `"d1"`, no `d1/prog` | `ENOENT` |
| `"prog"` | not set | looked for in `"/bin:/usr/bin"`, `execvp`'s default |
| `"prog"` | `""` or `":d"` | `"./prog"` first: an empty entry is the current directory |
| `"./tool"`, `"/x/tool"` | any | that file when it is an executable regular file, else the failure, `EACCES` for a directory |
| `""` | any | `ENOENT` |
| `"a\0b"` | any | `error::INVALID_PATH`, since the program's name is a path |

An argument that holds a null byte, which C would read cut short, is `error::NULL_BYTE`; the arguments are copied with
null bytes into one block from the allocator `spawn` takes last, null meaning the heap. A file that is not a program
and has no `#!` line fails with `ENOEXEC`: unlike `execvp`, `spawn` does not run it through `/bin/sh`.

Under QEMU's user mode, which runs a program built for another architecture, `posix_spawn` returns success for an
`exec` that fails, and the child exits with 127. So there a file named with a `/` that is missing or cannot be run, or
a failure inside `execve` itself, such as a missing dynamic loader, reads as an exit with 127. A name without a `/` is
still `ENOENT` or `EACCES` when the search finds nothing to run, since the search runs in this process, and
`find_program` reports the same for a name with a `/`.

## Taking what a program prints

`os::output(args)` runs a program as `os::run` does, and also gives what the program wrote to its standard output, as
a `String` that the caller frees. A shell's `$(…)` does the same, but drops the last newlines, where `output` keeps
every byte, null bytes too:

```cove
// revision.cove
import std::os;
import std::io;
import std::error;
import std::string { Str, String };

int main() {
    Str args[] = { "git", "rev-parse", "--short", "HEAD" };
    String text, os::Status status, os::Error e = os::output(args);
    defer text.free();

    if (e.failed()) {
        stderr.printf("Cannot run git: %s\n", error::message(e));

        return 1;
    }

    if (!status.success()) {
        return status.code();    // git has said why
    }

    io::write("Built from ");
    io::write(text);

    return 0;
}
```

The `Error` tells whether the program ran, and the `Status` how it ended: one that fails has a text too. Its input and
its errors stay this process's, so its messages reach the terminal. A `Redirects` changes the two, and
`.errors = io::Fd::from_raw(1)` puts the errors into the text. One with an `.output` is `EINVAL`, as the output cannot go
to two places. `output` reads until every process that holds the pipe has closed it. So it also waits for a program that
the child left running in the background, unless that one's output goes elsewhere, as in `sh -c 'server >log &'`.

## Waiting

Four calls wait for children. The ones with `try_` return at once, with `false` when none has ended yet:

| Call | Returns | When none has ended |
| --- | --- | --- |
| `child.wait()` | `(Status, Error)` | waits |
| `child.try_wait()` | `(Status, bool, Error)` | `false` |
| `os::wait_any()` | `(Child, Status, Error)` | waits |
| `os::try_wait_any()` | `(Child, Status, bool, Error)` | `false` |

A wait that reports that a child ended frees its process id for the kernel to give to another process: `wait`, a
`try_wait` that returns `true`, or `wait_any` or `try_wait_any` returning that child. A `try_wait` that returns `false`
frees nothing. Once a wait has reported the end, set the `Child` to `{}`, and every other copy of it, such as the one
`spawn` or `fork` gave when `wait_any` or `try_wait_any` returned it, since a later wait or signal through the old id
could reach the other process. A wait for `{}` is `ECHILD`, and so
is one for a `Child` whose end a wait has already reported, unless a later child has its id, and `wait_any` and
`try_wait_any` when this process has no child left. A wait that a signal interrupts waits again.

A `Status` tells how a child ended, by the shell's rules:

| How the child ended | `success()` | `code()` | `signal()` |
| --- | --- | --- | --- |
| `exit(0)`, and the zero `Status` | true | 0 | 0 |
| `exit(3)` | false | 3 | 0 |
| killed by `SIGKILL` (9) | false | 137 | 9 |
| aborted, `SIGABRT` (6) | false | 134 | 6 |

`code()` is the shell's `$?`: 128 plus the signal's number for a child a signal killed. A program can exit with 137
itself, so `signal()` tells the two apart. `os::signal_text(signal)` is the C library's text for a signal, `"Killed"`
for 9.

## Signals

`child.send_signal(signal)` sends a child a signal, as C's `kill` does. `{}` gets none: `ESRCH`, so that no call
reaches the whole process group, as `kill` with an id of 0 would. A child that ended takes a signal with no effect
until a wait reports its end, after which its `Child` is set to `{}`, as [Waiting](#waiting) says. `std::os` passes
on the four signals above; a program that needs another number, or a handler, imports
[`std::posix::signal`](posix.md). `std::os` installs no handler.

## Stopping a child

A child that is asked to end with `SIGTERM` gets time to clean up before `SIGKILL`. How long, and how often to look,
is the caller's choice, so `std::os` has no function for it; `try_wait` and [std::time](time.md) make the loop:

```cove
// stop.cove
import std::os;
import std::time;
import std::io;
import std::error;
import std::string { Str };

/** How long a child gets to end after `SIGTERM`, before `SIGKILL`. */
static constexpr time::Duration GRACE = 1 * time::SECOND;

/** How often `stop` looks whether the child has ended. */
static constexpr time::Duration POLL = 10 * time::MILLISECOND;

/**
 * Stops a child: `SIGTERM`, then `SIGKILL` once `GRACE` has passed, and waits for it.
 *
 * Parameters:
 * - `child`: a child whose end no wait has reported yet; once `stop` succeeds, the caller sets its own copy to `{}`.
 *
 * Returns:
 * - `os::Status`: how it ended.
 * - `os::Error`: the failure to signal or wait for it, or success.
 */
(os::Status, os::Error) stop(os::Child child) {
    os::Error e = child.send_signal(os::SIGTERM);

    if (e.failed()) {
        return (os::Status){}, e;
    }

    time::Instant asked = time::Instant::now();

    while (asked.elapsed() < GRACE) {
        os::Status status, bool ended, os::Error waited = child.try_wait();

        if (waited.failed() || ended) {
            return status, waited;
        }

        time::sleep(POLL, time::NANOSECOND);
    }

    // A child that ended since the last look stays a zombie until waited for, so no other process gets the signal.
    (void)child.send_signal(os::SIGKILL);

    return child.wait();
}

int main() {
    Str args[] = { "sleep", "60" };
    os::Child child, os::Error e = os::spawn(args);

    if (e.failed()) {
        stderr.printf("stop: %s\n", error::message(e));

        return 1;
    }

    os::Status status, os::Error stopped = stop(child);

    if (stopped.failed()) {
        stderr.printf("stop: %s\n", error::message(stopped));

        return 1;
    }

    io::printf("ended by signal %d\n", status.signal());

    return 0;
}
```

## Replacing and forking

`os::exec(program, args)` replaces this process with a program opened as an `io::Fd`, such as `fs::open` gives, with
this process's environment; it returns only on failure. A program started through an interpreter, by a `#!` line or
QEMU's binfmt_misc, has the interpreter open the descriptor by its `/proc/self/fd` path, which a close-on-exec
descriptor has lost by then. So when the kernel says `ENOENT`, `exec` clears the descriptor's close-on-exec flag and
tries once more, and sets the flag again if that fails too.

`os::fork()` copies this process, as C's `fork` does, for work a child does in its copy without starting a program.
In the new process the returned `Child` is `{}`; it ends with `os::exit` or replaces itself with `exec`. A fork copies
the page tables, so it costs more the more memory this process has in use: about 8 ms at 512 MiB, where a `spawn`
takes under half a millisecond.

`exec` and `fork` flush C's output streams first, as `spawn` does: an `exec` would lose the bytes, and a `fork` would
copy them into the child, which would write them a second time.

## The environment

`os::env(name)` reads a variable in place: it returns a view of the value and `true`, or `""` and `false`. A name
that is empty or holds `=` or a null byte is never set:

| Environment | Call | Result |
| --- | --- | --- |
| `HOME=/home/a` | `env("HOME")` | `("/home/a", true)` |
| `X=` | `env("X")` | `("", true)` |
| no `Y` | `env("Y")` | `("", false)` |
| any | `env("")`, `env("A=B")`, `env("A\0B")` | `("", false)` |

The view is valid until the environment changes; a caller that keeps the value longer copies it with
`String::from`. `os::set_env(name, value)` and `os::unset_env(name)` change a variable. They copy their texts with
null bytes into one block from the allocator they take last, and fail with `error::NULL_BYTE` for a text that holds
one; an empty name or one holding `=` is `EINVAL`. As in C, none of the three is safe while another thread changes
the environment.

## Processors

`os::cpu_count()` returns the number of processors online, at least 1, as C++'s
`std::thread::hardware_concurrency()` does. It counts every processor online, not only those the process's CPU
affinity allows: under `taskset -c 0,1` on a machine of 24 it gives 24.
