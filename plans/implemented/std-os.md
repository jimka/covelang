---
depends-on: [default-source, doc-cost-section, std-path-and-fs, std-time-clock]
---

# std::os, processes and the environment — Implementation Plan

## Overview

A new tier 2 module, `std::os` (`lib/std/os.cove`), gives the compiler port what the C++ compiler takes from the operating system beyond files. It starts programs and waits for them, sends them signals, replaces the process with a program, forks it, and reads and changes environment variables. It also tells how a child ended, finds a program on `PATH`, and counts the processors. Two raw-header modules, `std::posix::wait` (`sys/wait.h`) and `std::posix::spawn` (`spawn.h`), give `os` the C names, as `std::posix::stat` gives `sys/stat.h`'s. `std::error` gains one code, `NULL_BYTE`.

The API covers what [Addendum: The compiler's uses](#addendum-the-compilers-uses) lists and little more. Programs start through `posix_spawn`, not `fork` and `exec`. Every function that allocates takes `const Allocator *alloc = nullptr` last. Every result is values, then an `Error`. The module builds on `io::Fd` and `fs::open` from plan `std-path-and-fs`, and on the real POSIX headers that plan `default-source` makes visible.

**Budget: at most 300 lines of code in `lib/std/`** (lines that are neither blank nor only a comment, closing braces included), **and at most 1,000 lines in all**, by the formulas in Verification. The estimate is 274 code lines: `os.cove` about 268, `error.cove` 2, the two `std::posix` modules 4. A prototype of `os.cove` with one-line doc comments was 270 code lines. It compiled under the strict C flags of `tests/run.sh`, with `-D_DEFAULT_SOURCE` and with `-D_GNU_SOURCE`, and its spawn, search, environment and wait paths ran as Expected Behaviour says. The sectioned doc comments with `Cost:` and the blank lines bring the total to about 900. Tests, `bench/compare` and documents are outside the budget. There is no compiler change.

---

## Decisions Made by the User

Not open:

1. The tier 2 modules the port needs, `std::os` among them, are written before the port and designed against the C++ compiler's uses; `std::thread` is not needed (2026-12-15).
2. For the port (2026-12-15): one arena per process, never freed; allocating APIs take `const Allocator *alloc = nullptr`; destructor functions plus `defer` replace C++ destructors; an optional value is a `(T, bool)` result or a nullable pointer, with no optional type.
3. Cove passes `-D_DEFAULT_SOURCE` with `-std=c2x` (plan `default-source`, which lands first): std uses the real POSIX headers' names. A GNU-only name is declared in Cove only where needed, by the `memrchr` precedent, else a POSIX way is preferred. No files chosen by operating system.
4. Plans `doc-cost-section`, `std-path-and-fs` and `std-time-clock` land before this one: every function's doc comment has a `Cost:` section; `io::Fd` is the descriptor type and paths are `Str` through `io::to_c_path`; `time::Duration` is an `int64_t` of nanoseconds.
5. Every descriptor std opens is close-on-exec, and `std::os`'s spawn passes a child only the descriptors it is given ([.agents/ssot/paths-and-files.md](.agents/ssot/paths-and-files.md), rule 6). Values, then an `Error` ([errors.md](.agents/ssot/errors.md)). ROADMAP principles: performance first, explicit allocation, facades with readable names.

Everything else below is a plan choice, open to change.

---

## Architecture Decisions

### Shape: free functions and two small handle types, as `std::fs` and `std::io`

`std::os` follows `std::fs` ([lib/std/fs.cove:44](lib/std/fs.cove#L44)): a function per operation, its C call through a raw `std::posix` or `std::libc` module, and `error::from_errno()` when it fails. A child is a `Child`, a struct holding the process id, as `io::Fd` holds a descriptor. A wait result is a `Status`, a struct holding the wait status. Each type's zero value, `{}`, means "no child" and "exited with 0". This is the precedent for the whole module.

The two raw modules copy [lib/std/posix/stat.cove](lib/std/posix/stat.cove)'s shape. `fcntl.h` comes from `std::posix::fcntl`, which plan `std-path-and-fs` adds.

### Programs start through `posix_spawn`

`os::spawn` calls `posix_spawn` with file actions, not `fork` and `exec`. glibc's `posix_spawn` makes the child with `clone(CLONE_VM | CLONE_VFORK)`, which copies no page tables, so its cost does not grow with the parent's memory. A `fork` copies them. On this machine, with glibc 2.39, starting `/bin/true` and waiting took:[^spawn-measure]

| Parent's touched memory | `posix_spawn` | `fork`, `execv` |
| --- | --- | --- |
| none | 447 µs | 502 µs |
| 512 MiB | 434 µs | 8,064 µs |
| 2 GiB | 433 µs | 28,361 µs |

The port keeps one arena per process and never frees it, so its memory only grows. glibc's `posix_spawn` also reports the exec's own failure as its result, so the C++ compiler's report pipe (`pipe2`, `exec_failure`) has no counterpart.[^fork-exec]

`posix_spawn` runs no code of the caller's in the child. Of the C++ child's setup, the redirections and `/dev/null` as input become file actions. The test runner's `alarm` and core-file limit cannot: question 1 of the report.

### Each spawn: search, arguments, three redirections, nothing else open

`spawn(args, redirects, alloc)` does, in order:

1. `args.len == 0` is `EINVAL`.
2. It finds the file for `args[0]` by the search below, into an `io::PathBuffer` on its stack.
3. It copies `args` into one block from `alloc`: the pointers, then each argument's bytes and a null byte. An argument holding a null byte is `NULL_BYTE`.
4. It makes the file actions: `adddup2` for each of `redirects`' three descriptors that is not `{}`, in the order input, output, errors, to descriptors 0, 1 and 2. Then `addclosefrom_np(3)` closes every other descriptor in the child.[^closefrom]
5. It flushes C's output streams (`fflush(nullptr)`), then calls `posix_spawn` with the found file, the block and `environ`.
6. It frees the block and the file actions on every path, with `defer`.

The redirections act in order, as a shell's do. So `.errors = io::Fd::from_raw(1)` after an `output` sends errors where output goes, as `>log 2>&1` does.[^redirect-order]

| `Redirects` | Child's 0, 1, 2 |
| --- | --- |
| `{}` or a null pointer | this process's 0, 1, 2 |
| `{ .output = log }` | 0; `log`; 2 |
| `{ .output = log, .errors = log }` | 0; `log`; `log` |
| `{ .input = null, .output = log, .errors = io::Fd::from_raw(1) }` | `null`; `log`; `log` |

### std searches `PATH` itself, before every spawn

A name with a `/` is the file itself. Any other name is looked for in each `PATH` entry in turn, by `execvp`'s rules. A candidate is found when it is a regular file and `access(X_OK)` allows it. The search goes on past `ENOENT`, `ENOTDIR`, `ESTALE`, `ENODEV` and `ETIMEDOUT`, notes `EACCES` and goes on, and stops at any other error. A directory counts as `EACCES`, as `execve` gives for one. The same test checks a name with a `/`.[^search]

| `args[0]`, or `find_program`'s `name` | `PATH` | Result |
| --- | --- | --- |
| `"sh"` | `"/usr/local/bin:/usr/bin"`, only `/usr/bin/sh` exists | `"/usr/bin/sh"` |
| `"prog"` | `"d1:d2"`, `d1/prog` not executable, `d2/prog` executable | `"d2/prog"` |
| `"prog"` | `"d1"`, `d1/prog` not executable | `EACCES` |
| `"prog"` | `"d1"`, no `d1/prog` | `ENOENT` |
| `"prog"` | unset | looked for in `"/bin:/usr/bin"`, `execvp`'s default |
| `"prog"` | `""` or `":d"` | `"./prog"` first: an empty entry is the current directory |
| `"./tool"`, `"/x/tool"` | any | that file when it is an executable regular file; else `stat`'s or `access`'s error, `EACCES` for a directory |
| `""` | any | `ENOENT` |
| `"a\0b"` | any | `INVALID_PATH`: the program's name is a path |

`find_program(name, alloc)` gives the same answer as a `String`. The compiler digests that file to tell compilers apart (`compiler_identity`), so the file it digests is the file `spawn` runs.

Under QEMU's user mode, which `make test` uses for AArch64 and RISC-V 64, `posix_spawn` returns success for an exec that fails, and the child exits with 127. The search runs in the parent, so a missing or non-executable program gives `ENOENT` or `EACCES` on every target. Only a failure inside `execve` itself, such as a missing dynamic loader or `ENOEXEC`, reads as exit 127 under QEMU, a known gap.[^qemu]

### Waiting: `wait`, `try_wait`, `wait_any`, `try_wait_any`

One internal `wait_for(pid, flags)` calls `waitpid`, again while it fails with `EINTR`, and returns `(Child, Status, bool, Error)`: the child that ended, its status, whether one ended, and the error. The four public forms are:

| Call | `waitpid` | Returns | When none has ended |
| --- | --- | --- | --- |
| `child.wait()` | `(pid, 0)` | `(Status, Error)` | waits |
| `child.try_wait()` | `(pid, WNOHANG)` | `(Status, bool, Error)` | `false` |
| `os::wait_any()` | `(-1, 0)` | `(Child, Status, Error)` | waits |
| `os::try_wait_any()` | `(-1, WNOHANG)` | `(Child, Status, bool, Error)` | `false` |

The `bool` is the optional result's flag, by the user's rule. A process with no child left gets `ECHILD` from the two `_any` forms. `wait`, `try_wait` and `send_signal` on `{}` make no call: `ECHILD` for the waits and `ESRCH` for the signal. The guard matters: `waitpid(0, …)` would wait for any child in the process group, and `kill(0, …)` would signal the whole group.

### `Status`: three answers, by the shell's rules

`Status` holds the raw wait status. A program only ever sees a child that exited or was killed by a signal, since no wait asks for stopped children (`WUNTRACED`).

| How the child ended | `success()` | `code()` | `signal()` |
| --- | --- | --- | --- |
| `exit(0)`, and the zero `Status` | true | 0 | 0 |
| `exit(3)` | false | 3 | 0 |
| killed by `SIGKILL` (9) | false | 137 | 9 |
| aborted, `SIGABRT` (6) | false | 134 | 6 |

`code()` is the shell's `$?`, and the C++ compiler's `exit_status`: 128 plus the signal's number for a signal.[^status] `os::signal_text(signal)` is `strsignal`'s text, `"Killed"` for 9, which the compiler prints in `ending_text`.

### Signals: `send_signal`, and four names passed on

`child.send_signal(signal)` is `kill(pid, signal)`. `std::os` passes on the four signal numbers the compiler sends or tests for: `SIGABRT`, `SIGINT`, `SIGKILL` and `SIGTERM`, through `export { … }` from `std::posix::signal`.[^signals] `std::os` installs no handler; the compiler installs none.

### Replacing and forking: `exec` by descriptor, `fork`

`os::exec(program, args, alloc)` is `fexecve` on an `io::Fd`, with `environ`. The compiler opens the program first, removes its directory, then runs it. When the kernel says `ENOENT`, `exec` clears the descriptor's close-on-exec flag and calls `fexecve` once more. A `#!` line, or QEMU's binfmt_misc entry, starts the program through an interpreter that opens the descriptor by its `/proc/self/fd` path, which a close-on-exec descriptor no longer has.[^fexecve] It returns only on failure.

`os::fork()` is `fork`, for the compiler's `cove query`, whose child runs a check in its copy of the process without an exec. In the new process the returned `Child` is `{}`. The child ends with `os::exit`, which `std::os` passes on from `stdlib.h`, or replaces itself with `exec`.

`spawn`, `exec` and `fork` each flush C's output streams first. A `fork` would otherwise copy unwritten bytes into the child, which writes them twice. An `exec` would lose them. A spawned child's output could come before text this process printed earlier.

### The environment: read in place, changed through a copy

`os::env(name)` walks `environ`, the array `getenv` walks, comparing each entry's start with `name` and an `=`. It returns a view of the value and `true`, or `""` and `false`. It needs no copy of `name`, so any length works.[^env] A name that is empty or holds `=` or a null byte is never set:

| Environment | Call | Result |
| --- | --- | --- |
| `HOME=/home/a` | `env("HOME")` | `("/home/a", true)` |
| `X=` | `env("X")` | `("", true)` |
| no `Y` | `env("Y")` | `("", false)` |
| any | `env("")`, `env("A=B")`, `env("A\0B")` | `("", false)` |

`environ` is declared in `os.cove` as `[[export("environ")]] extern char **_environ;`. POSIX has programs declare it themselves, and glibc's `unistd.h` declares it only with `_GNU_SOURCE`.[^environ]

`set_env(name, value, alloc)` and `unset_env(name, alloc)` copy their texts with null bytes into one block from `alloc`, with the same helper as `spawn`'s arguments, call `setenv` or `unsetenv`, and free the block. A null byte in either text is `NULL_BYTE`; an empty name or one holding `=` is `setenv`'s own `EINVAL`. A view from `env` is valid until the environment changes. None of the three is safe while another thread changes the environment, as in C; the compiler starts no threads.

### `NULL_BYTE`, std's tenth code

`error::NULL_BYTE` (10) in `error::STD`, text `"text holds a null byte"`, is the failure of a text C would read cut short: a program's argument, or an environment variable's name or value. A program's name is a path, so it keeps `INVALID_PATH`.[^null-byte]

### The processor count is `sysconf(_SC_NPROCESSORS_ONLN)`

`os::cpu_count()` returns the processors online, at least 1. It is the C++ compiler's `std::thread::hardware_concurrency()`, which libstdc++ answers with glibc's `get_nprocs`, the function `sysconf(_SC_NPROCESSORS_ONLN)` calls. Neither looks at the process's CPU affinity: under `taskset -c 0,1` on a 24-thread machine, both gave 24 and `sched_getaffinity` gave 2. The doc comment says so.[^cpu]

### No pipes

`std::os` has no `pipe`. The compiler's only pipe reports a failed exec to the parent, and `posix_spawn` reports that itself. `run_captured` reads a child's output through two temporary files, which `fs::make_temp_file` makes.[^no-pipe]

### Benchmark: one row in `bench/compare`

Following principle 1, `make bench-compare` gets one row, with [bench/compare/source/io_test.cove](bench/compare/source/io_test.cove) as the precedent:

| Work | std | Contenders | Parity target |
| --- | --- | --- | --- |
| Start `/bin/true` and wait for it | `os::run` | `posix_spawn` and `waitpid` (C); `fork`, `execv`, `waitpid` (C++, the compiler's way today); `Command::status` (Rust); `std.process.Child.spawnAndWait` (Zig) | within 5% of C's `posix_spawn`, at or below Rust's |

C++'s standard library has no process API, so its contender is the compiler's own `fork` and `exec`.

---

## Public API

```cove
// lib/std/os.cove — module std::os
export { Error, Str, String, exit, SIGABRT, SIGINT, SIGKILL, SIGTERM };

struct Redirects {
    io::Fd input;     // the child's descriptor 0; {} keeps this process's
    io::Fd output;    // the child's descriptor 1; {} keeps this process's
    io::Fd errors;    // the child's descriptor 2; {} keeps this process's
}

struct Status {
    int _raw;    // the wait status waitpid wrote; 0 for exited with 0
}

impl Status {
    bool success() const;
    int code() const;
    int signal() const;
}

struct Child {
    int _pid;    // the process id; 0 for no child
}

impl Child {
    int id() const;
    (Status, Error) wait() const;
    (Status, bool, Error) try_wait() const;
    Error send_signal(int signal) const;
}

(Child, Error) spawn(Slice<const Str> args, const Redirects *redirects = nullptr, const Allocator *alloc = nullptr);
(Status, Error) run(Slice<const Str> args, const Redirects *redirects = nullptr, const Allocator *alloc = nullptr);
(Child, Status, Error) wait_any();
(Child, Status, bool, Error) try_wait_any();
(String, Error) find_program(Str name, const Allocator *alloc = nullptr);
Error exec(io::Fd program, Slice<const Str> args, const Allocator *alloc = nullptr);
(Child, Error) fork();
(Str, bool) env(Str name);
Error set_env(Str name, Str value, const Allocator *alloc = nullptr);
Error unset_env(Str name, const Allocator *alloc = nullptr);
size_t cpu_count();
Str signal_text(int signal);
```

```cove
// lib/std/error.cove — one enumerator added
NULL_BYTE = 10,    // a text for C that holds a null byte, which C would read cut short; std::os gives it
```

```cove
// lib/std/posix/wait.cove — module std::posix::wait
import c "sys/wait.h";
export c "sys/wait.h";

// lib/std/posix/spawn.cove — module std::posix::spawn
import c "spawn.h";
export c "spawn.h";
```

Every function returning an `Error` is must-use. A failed `spawn` and `fork` return `{}` as the `Child`. A failed `find_program` returns an empty `String` holding no block. `Child`'s methods are `const`, as `io::Fd`'s are: they change the process, not the struct. `Status` and `Child` are 4 bytes; `int` is `pid_t` on every glibc target.

---

## Internal Structure

`os.cove`'s parts, in file order after the imports and export line, each with a doc comment:

```cove
[[export("environ")]] extern char **_environ;    // the environment, which POSIX has programs declare

// types: Redirects, Status and its impl, Child

static (Child, Status, bool, Error) wait_for(int pid, int flags);    // waitpid, again on EINTR; got 0 → ended false

// impl Child: id, wait, try_wait, send_signal; then wait_any, try_wait_any, env, cpu_count, signal_text

static (char **, size_t, Error) c_strings(Slice<const Str> texts, const Allocator *from);
    // one block: texts.len + 1 pointers, then each text and a null byte; NULL_BYTE for a null byte in a text;
    // returns the pointers and the block's size, which the caller frees with alignof(char *)

static Error check_program(const char *path);       // stat: not regular → EACCES; then access(X_OK)
static bool search_goes_on(int code);               // ENOENT, ENOTDIR, ESTALE, ENODEV, ETIMEDOUT
static (const char *, Error) program_path(Str name, io::PathBuffer *buffer);
    // the search; candidates "dir/name" built in buffer._bytes, ENAMETOOLONG at PATH_BUFFER_SIZE

// set_env, unset_env (after c_strings); find_program, spawn, run, fork, exec
```

The bodies that need care, as the prototype wrote them:

```cove
static (const char *, Error) program_path(Str name, io::PathBuffer *buffer) {
    // "" → ENOENT; a name with '/' → io::to_c_path, then check_program
    Str rest, bool set = env("PATH");
    rest = set ? rest : "/bin:/usr/bin";    // execvp's default, confstr(_CS_PATH)
    bool denied = false;

    for (bool more = true; more;) {
        Str dir, Str after, bool found = rest.cut(":");
        rest = after;
        more = found;
        dir = dir.len == 0 ? "." : dir;    // an empty entry is the current directory
        // dir.len + 1 + name.len >= io::PATH_BUFFER_SIZE → ENAMETOOLONG; else copy "dir/name\0" into buffer._bytes
        Error e = check_program(buffer._bytes);

        if (!e.failed()) {
            return buffer._bytes, e;
        }

        if (e.code == EACCES) {
            denied = true;
        } else if (!search_goes_on(e.code)) {
            return nullptr, e;
        }
    }

    return nullptr, (Error){ denied ? EACCES : ENOENT, error::ERRNO };
}
```

`spawn`'s file actions, after `posix_spawn_file_actions_init` succeeded and its `destroy` is deferred:

```cove
Redirects to = redirects != nullptr ? *redirects : (Redirects){};
io::Fd streams[] = { to.input, to.output, to.errors };    // to descriptors 0, 1, 2, in this order

for (int i = 0; i < 3 && failed == 0; i++) {
    if (streams[i].raw() >= 0) {
        failed = spawn::posix_spawn_file_actions_adddup2(&actions, streams[i].raw(), i);
    }
}

failed = failed != 0 ? failed : spawn::posix_spawn_file_actions_addclosefrom_np(&actions, 3);
```

`posix_spawn`'s result is an error number, not `errno`: the `Error` is `{ failed, error::ERRNO }`. `exec`'s retry is:

```cove
(void)unistd::fexecve(program.raw(), argv, _environ);    // returns only on failure

if (errno == ENOENT && fcntl::fcntl(program.raw(), fcntl::F_SETFD, 0) == 0) {
    (void)unistd::fexecve(program.raw(), argv, _environ);
}

return error::from_errno();
```

`os.cove`'s own `fork`, `exec`, `wait` and `spawn` hide or sit beside C's names, so every C call is qualified: `unistd::fork`, `unistd::fexecve`, `wait::waitpid`, `signal::kill`, `spawn::posix_spawn`, `stdlib::setenv`, `stdio::fflush`, `cstring::strsignal`. The module name `spawn` and the function `spawn` live apart (spec 2.5); the prototype used both.

---

## Ordered Implementation Steps

1. **Raw headers.** Create `lib/std/posix/wait.cove` and `lib/std/posix/spawn.cove`, each a copy of [lib/std/posix/stat.cove](lib/std/posix/stat.cove)'s shape: license header, a module doc comment with an `Example:` that compiles (a `waitpid(-1, &status, wait::WNOHANG)` reap; a `posix_spawn_file_actions_init` test), `import c "<header>";`, then `export c "<header>";` with the `// Importers get …` comment. Check: a scratch file importing each passes `cove check`.

2. **`NULL_BYTE`.** In [lib/std/error.cove](lib/std/error.cove), add `NULL_BYTE = 10` after `INVALID_PATH` (line 62), `[NULL_BYTE] = "text holds a null byte",` to `std_messages` (line 103), and the text to `message`'s doc comment (line 82). Add a `message` check to [tests/std/source/error_test.cove](tests/std/source/error_test.cove) beside `INVALID_PATH`'s (line 93), and `NULL_BYTE` to its import list (line 11). Check: `cove test --filter error_test` in `tests/std`.

3. **`std::os`: types, waits, signals, environment, processors.** Create `lib/std/os.cove`: license header; module doc comment (description; the `Example:` below; `See:` links to `https://covelang.org/std/os/` and `https://covelang.org/api/std/os/`); imports, each renamed one with its comment:

    ```cove
    import std::error { Error };
    import std::string { Str, String };
    import std::slice { Slice };
    import std::mem { Allocator };
    import std::io;                            // Fd, PathBuffer and to_c_path
    import std::libc::io as stdio;             // fflush; `as`, since std::io binds `io`
    import std::libc::stdlib { exit };         // setenv and unsetenv too, as stdlib::
    import std::libc::string as cstring;       // memcpy, strncmp, strsignal; `as`, since std::string binds `string`
    import std::libc::errno;
    import std::posix::unistd;                 // fork, fexecve, access, sysconf
    import std::posix::signal { SIGABRT, SIGINT, SIGKILL, SIGTERM };    // kill too, as signal::
    import std::posix::stat;                   // stat and S_ISREG, for the search
    import std::posix::fcntl;                  // fcntl and F_SETFD, for exec's retry
    import std::posix::wait;                   // waitpid and the W* macros
    import std::posix::spawn;                  // posix_spawn and its file actions
    ```

    then `export { Error, Str, String, exit, SIGABRT, SIGINT, SIGKILL, SIGTERM };` with the comment "Importers get os::Error with its methods, the text types of the API, C's exit for ending the process, and the signals a program sends or tests for." Then `_environ`, `Redirects`, `Status` and its impl, `Child`, `wait_for`, `Child`'s impl, `wait_any`, `try_wait_any`, `env`, `cpu_count`, `signal_text`, as Public API and Internal Structure give them. Each doc comment follows the function layout with `Cost:` (plan `doc-cost-section`); the costs are in Documentation Impact's notes. Check: `python3 tools/docs/gen_api.py --doc-format build/release/cove std::os` reports nothing.

    The module's `Example:`, 9 lines:

    ```cove
    import std::os;
    import std::string { Str };

    int init_repository(Str dir) {
        Str args[] = { "git", "-C", dir, "init", "--quiet" };
        os::Status status, os::Error e = os::run(args);

        return e.failed() ? -1 : status.code();
    }
    ```

4. **`std::os`: search, spawn, exec, fork, environment changes.** Add `c_strings`, `set_env`, `unset_env`, `check_program`, `search_goes_on`, `program_path`, `find_program`, `spawn`, `run`, `fork` and `exec`, in that order. In `spawn`, run the search before `c_strings`, so a missing program allocates nothing. Each `(void)` of a destroy or a flush has a comment: "destroy fails only for actions init did not make"; "a stream that cannot be flushed loses its bytes either way". Check: `gen_api.py --doc-format build/release/cove std::os std::error std::posix::wait std::posix::spawn` reports nothing; the size formulas of Verification give at most 300 and 1,000.

5. **Tests.** Create `tests/std/source/os_test.cove` with the Expected Behaviour cases, one `[[test]]` per bullet group. Programs are `/bin/sh -c '…'` and `sleep`, which run natively under QEMU too; never the test binary itself, which needs binfmt_misc under QEMU. Files come from `fs::make_temp_dir("cove-os-test-")`, removed with `defer (void)fs::remove_all(dir.as_str());` and a comment. A test that starts `sleep 60` kills and waits for it on every path with `defer`. A forked child that must not return into the test ends with `unistd::_exit`, imported from `std::posix::unistd`. Check: `cove test --filter os_test` in `tests/std`, in debug and `--release`.

6. **Documents.** As Documentation Impact lists, in one commit. Run `make PROFILE=release api-docs` after the last change under `lib/`. Check: `python3 tools/docs/gen_api.py --check build/release/cove` and `make docs` pass.

7. **Records.** Create `.agents/ssot/std-os.md`, add its index line, and update `.agents/ssot/paths-and-files.md`, `.agents/ssot/errors.md` and `ROADMAP.md`, as Documentation Impact lists.

8. **Benchmark.** Add `bench/compare/source/os_test.cove` with one `[[bench]]` function, `starts_and_waits`, shaped as `io_test.cove`'s: each loop starts `/bin/true` `n` times and waits for each, counting the children that exited with 0 into `in.result`. The C loops are in the Cove file, as `io_test`'s are; the others go in `cxx/compare.cpp`, `rust/src/lib.rs` and `zig/compare.zig`, declared in `foreign.h` and `foreign.cove`. A same-answer test checks that every side counts `n`. Run it alone, as Verification says.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Create | `lib/std/os.cove` |
| Create | `lib/std/posix/wait.cove` |
| Create | `lib/std/posix/spawn.cove` |
| Modify | `lib/std/error.cove` |
| Create | `tests/std/source/os_test.cove` |
| Modify | `tests/std/source/error_test.cove` |
| Create | `docs/std/os.md` |
| Modify | `docs/std/README.md` |
| Modify | `docs/std/posix.md` |
| Create | `docs/rationale/processes.md` |
| Modify | `docs/rationale.md` |
| Modify | `docs/rationale/the-standard-library.md` |
| Modify | `mkdocs.yml` |
| Modify | `README.md` |
| Modify | `docs/from-c.md` |
| Modify | `docs/tour.md` |
| Modify | `docs/performance/results.md` |
| Create | `docs/api/std/os.md`, `docs/api/std/posix/wait.md`, `docs/api/std/posix/spawn.md` (by `make api-docs`) |
| Modify | `docs/api/std/error.md`, `docs/api/README.md` and any other page `make api-docs` rewrites |
| Create | `.agents/ssot/std-os.md` |
| Modify | `.agents/ssot/README.md` |
| Modify | `.agents/ssot/paths-and-files.md` |
| Modify | `.agents/ssot/errors.md` |
| Modify | `ROADMAP.md` |
| Create | `bench/compare/source/os_test.cove` |
| Modify | `bench/compare/source/foreign.h`, `bench/compare/source/foreign.cove`, `bench/compare/cxx/compare.cpp`, `bench/compare/rust/src/lib.rs`, `bench/compare/zig/compare.zig` |

---

## Expected Behaviour

All are unit-testable in `tests/std`, natively and under QEMU, unless marked.

**`Status` and `Child` zero values:**

- `(os::Status){}`: `success()` true, `code()` 0, `signal()` 0.
- `(os::Child){}`: `id()` 0; `wait()` is `ECHILD` in `error::ERRNO`; `try_wait()` is `false` and `ECHILD`; `send_signal(os::SIGTERM)` is `ESRCH`.

**`run` and `spawn`:**

- `run({"sh", "-c", "exit 3"})`: success, `code()` 3, `success()` false, `signal()` 0. `{"sh", "-c", "exit 0"}`: `success()` true.
- `run({"sh", "-c", "kill -KILL $$"})`: `signal()` is `os::SIGKILL`, `code()` 137. `"kill -ABRT $$"`: `signal()` is `os::SIGABRT`, `code()` 134.
- Redirection rows of the spawn table, each into a file from `fs::make_temp_file`, read back with `fs::read_file`: `{"sh", "-c", "echo out; echo err >&2"}` with `.output = f, .errors = f` gives `"out\nerr\n"`; with `.output = f` alone the file holds `"out\n"`; with `.output = f, .errors = io::Fd::from_raw(1)` it holds both lines. `.input` = a file holding `"abc\n"` and `{"sh", "-c", "read x; [ \"$x\" = abc ]"}` gives `code()` 0.
- Only 0, 1 and 2 reach the child: with a descriptor `n` opened without close-on-exec (`fcntl::open("/dev/null", fcntl::O_RDONLY)`), `{"sh", "-c", "[ ! -e /dev/fd/<n> ]"}` gives `code()` 0.
- `spawn({})` is `EINVAL`; an argument `"a\0b"` after the first is `NULL_BYTE` in `error::STD`; `args[0]` `"a\0b"` is `INVALID_PATH`; `spawn({"sh"}, .alloc = &mem::failing)` is `OUT_OF_MEMORY`. Each returns `{}`.
- `spawn({"cove-no-such-program"})` and `spawn({"/nonexistent/x"})` are `ENOENT`; a regular file without execute permission, by path, is `EACCES`; `spawn({"/"})` is `EACCES`.
- A `#!/bin/sh` script in the temporary directory, `exit 6`, run by its path: `code()` 6.

**Search (`find_program`), with `PATH` set by `set_env` in the test's own process:**

- `find_program("sh")` succeeds, and the result ends with `"/sh"`.
- Directories `d1` and `d2`, `d1/prog` not executable, `d2/prog` an executable script: `PATH="<d1>:<d2>"` gives `"<d2>/prog"`, and `run({"prog"})` runs it; `PATH="<d1>"` gives `EACCES`; `PATH="<d2>/missing"` gives `ENOENT`.
- `PATH=""` with the current directory set to `d2` (restored with `defer`) gives `"./prog"`.
- `unset_env("PATH")`, then `find_program("sh")` gives `"/bin/sh"`.
- A failed `find_program` returns an empty `String`; with `mem::failing` and a found program, `OUT_OF_MEMORY`.

**Waiting and signals:**

- `try_wait_any()` in a process with no child: `false` and `ECHILD`.
- Two children, `exit 4` and `exit 5`: two `wait_any()` calls give both statuses, each with the `id()` its `spawn` returned; a third gives `ECHILD`.
- A child `{"sleep", "60"}`: `try_wait()` gives `false` and success; `try_wait_any()` gives `false`; `send_signal(os::SIGTERM)`, then `wait()`: `signal()` is `os::SIGTERM`. Then `wait()` again is `ECHILD`.
- `os::signal_text(os::SIGKILL)` equals `"Killed"`.

**`exec` and `fork`:**

- `fork()`, the child calling `unistd::_exit(3)`: the parent's `wait()` gives `code()` 3; in the child, `id()` was 0.
- `fork()`, the child calling `os::exit(4)`: `code()` 4.
- `fork()`, the child running `os::exec(fd, {"sh", "-c", "exit 7"})` with `fd` from `fs::open("/bin/sh", io::READ)`: `code()` 7.
- The same with the `#!/bin/sh` script opened by `fs::open`, close-on-exec, `exit 9`: `code()` 9, which needs the retry.
- `exec` of a descriptor of a regular file without execute permission, in the test's own process: `EACCES`, and the process goes on. `exec(fd, {})` is `EINVAL`.

**Environment and processors:**

- The rows of the environment table, after `set_env("COVE_OS_TEST", "/home/a")`, `set_env("COVE_OS_EMPTY", "")`. `set_env("COVE_OS_TEST", "a=b")`, then `env` gives `"a=b"`; `unset_env("COVE_OS_TEST")`, then `false`.
- `set_env("", "x")` and `set_env("A=B", "x")` are `EINVAL`; a null byte in the name or the value is `NULL_BYTE`; `unset_env("A=B")` is `EINVAL`.
- `set_env("COVE_OS_TEST", "x", &mem::failing)` is `OUT_OF_MEMORY`, and the variable keeps its value.
- `cpu_count()` is at least 1 and equals `sysconf(_SC_NPROCESSORS_ONLN)` read in the test.

Manual only: the known gap under QEMU (an exec that fails inside `execve`, such as a missing dynamic loader, reads as exit 127), which no test covers.

---

## Verification

1. **Size:** `git diff --numstat main -- lib/std` gives at most 1,000 added lines in all. `git diff -U0 main -- lib/std | grep '^+[^+]' | grep -v '^+\s*$' | grep -v '^+\s*//' | grep -v '^+\s*/\?\*' | wc -l` gives at most 300.
2. **Tests:** `cove test --filter os_test` and `--filter error_test` in `tests/std`, in debug and `--release`. Then `make test`, only through the guard, as the user's guarded-test-runs rule says, never beside another heavy run. It runs std's tests under UBSan and for AArch64 and RISC-V 64 under QEMU, compiles `docs/std/os.md`'s whole-file examples with the strict flags and every new `Example:` block, checks `docs/api/` with `gen_api.py --check`, and runs `tests/project/test_vscode.sh`, which finds a doc comment on every new declaration.
3. **Style:** `python3 tools/style_check.py` finds nothing in `lib/`.
4. **Greps:** `grep -n 'std/os.md' mkdocs.yml docs/std/README.md` gives one line each. `grep -rn 'std::os' README.md docs/rationale/the-standard-library.md` gives one line each. `grep -c '^\[\[export' lib/std/os.cove` gives 1, the `environ` declaration.
5. **Comparison:** `make bench-compare`, alone on a quiet machine. Its same-answer test passes. Only the new row of each flag set goes into `docs/performance/results.md`, as printed. Report a row that misses its parity target with its figures in the plan's Implementation Notes.

---

## Documentation Impact

- **`docs/std/os.md`** (new), shaped as [docs/std/fs.md](docs/std/fs.md): the back link; an intro (programs start through `posix_spawn`, values then an `Error`, what `import std::os;` passes on); the whole-file example `// parallel.cove` below; sections "Starting programs" (`spawn`, `run`, the `Redirects` table, the search table, only 0, 1 and 2 reach the child, C's streams flushed first), "Waiting" (the waits table, the `Status` table, `signal_text`), "Signals" (`send_signal`, the four names, no handlers), "Stopping a child" with the whole-file example `// stop.cove` below, "Replacing and forking" (`exec` by descriptor and its retry, `fork`, `os::exit`), "The environment" (the environment table, a view's lifetime, threads), "Processors" (`cpu_count` and affinity). Link [the `std::os` reference](../api/std/os.md).
- **`docs/std/README.md`**: a module line after `std::fs`'s (and `std::path`'s): "[`std::os`](os.md), processes and the environment: starting programs and waiting for them, signals, environment variables and the processor count." In the Paths rule, a sentence: "A function that passes other text to C, `std::os`'s arguments and environment variables, copies it with null bytes into one block from the caller's allocator, and fails with `error::NULL_BYTE` for a text that holds one."
- **`docs/std/posix.md`**: table rows `std::posix::spawn` (`spawn.h`) and `std::posix::wait` (`sys/wait.h`), in alphabetical order.
- **`docs/rationale/processes.md`** (new), in the rationale's sections: **Why.** `posix_spawn` and its measurements table; the search in the parent, one answer for `find_program` and `spawn`; only 0, 1, 2 in the child. **Cost.** A spawn: the search's `stat` and `access` per candidate, one allocation of the arguments, `posix_spawn`; `env`: a walk of `environ`, no copy; `set_env`: one allocation and `setenv`'s own. **Not chosen.** The footnotes `fork-exec`, `no-pipe`, `env`, `signals` and `no-stop`, by their rejected options. An index line in `docs/rationale.md` after Files and paths, and `- rationale/processes.md` in `mkdocs.yml` after `rationale/files-and-paths.md`.
- **`mkdocs.yml`**: `- std/os.md` after `- std/fs.md` (and any `- std/path.md`).
- **`README.md:97`**: `std::os` after `std::fs` and any `std::path`.
- **`docs/rationale/the-standard-library.md:8`**: after the `std::fs` line (and any `std::path` one), "- `std::os`: processes and the environment."
- **`docs/from-c.md`**: rows after the `rename` row ([:198](docs/from-c.md#L198)): `fork`, `execvp` and `waitpid` → `os::Child c, os::Error e = os::spawn(args);` then `c.wait()`, with `import std::os;`; `getenv(name)` and a `NULL` test → `Str value, bool set = os::env(name);`; `waitpid(-1, &status, 0)` and `WIFEXITED` → `os::wait_any()` and `status.code()`. Each links [Processes](rationale/processes.md).
- **`docs/tour.md:575`**: after the `fs::remove` sentence: "`import std::os;` starts programs and waits for them, as `os::run(args)` does, and reads the environment with `os::env(name)`."
- **`docs/api/`**: by `make api-docs` only.
- **`.agents/ssot/std-os.md`** (new), titled "Processes and the environment", with the layout of the other area files: a one-line summary; Decisions (the user's of 2026-12-15 above, by reference); Plan choices (this plan's decisions, by name: `posix_spawn`, the search before every spawn, `closefrom`, the waits, `Status`, four signals, `exec`'s retry, flushing, `env` over `environ`, `NULL_BYTE`, `cpu_count`, no pipes, no grace-period helper); Known gaps (under QEMU an exec failure inside `execve` reads as exit 127; the search uses `access`, the real ids, where exec uses the effective ids, which differ only in a set-user-ID program; the environment is not thread-safe, as in C).
- **`.agents/ssot/README.md`**: after the Paths and files line, "- [Processes and the environment](std-os.md): `std::os`; programs start through `posix_spawn` after std's own `PATH` search, with only 0, 1 and 2 open in the child; `Child`, `Status`, four waits; `exec` by descriptor; `env` reads `environ` in place; `cpu_count` as `hardware_concurrency`; no pipes."
- **`.agents/ssot/paths-and-files.md`**: rule 6 gets "(built: `std::os`'s spawn closes every other descriptor in the child, plan std-os)". The known gap on `io::temp_file` becomes: "its descriptor reaches a child of `os::exec` or `os::fork`; `os::spawn` closes it in the child (plan std-os)". In Plan choices, after the layering sentence: "`std::os` has no pipes and no `Fd` methods; rules 5 and 7's `into_file` and `read_some` wait for a user."
- **`.agents/ssot/errors.md`**, Plan choices: "`NULL_BYTE` (10) in `STD`, from plan `std-os` (2026-12-15), a plan choice: a text other than a path that C would read cut short, a program's argument or an environment variable's name or value, with the text `"text holds a null byte"`."
- **`ROADMAP.md`**: the "Today std holds" sentence gets `std::os (processes and the environment)`; the tier 2 row `| std::os |` gets "built: plan std-os" in its second column; the ordered list's operating-system item marks `std::os` done.

Costs for the doc comments' `Cost:` sections: `spawn`, "the search, a `stat` and an `access` per candidate; one allocation of the arguments' bytes; an `fflush` of C's streams; `posix_spawn`, whose cost does not grow with this process's memory"; `run`, "`spawn`'s, and a `waitpid`"; the waits, "a `waitpid`"; `send_signal`, "a `kill`"; `fork`, "an `fflush` and a `fork`, which copies this process's page tables: about 8 ms with 512 MiB in use"; `exec`, "one allocation of the arguments, an `fflush`, and `fexecve`, twice for a program started through an interpreter"; `env`, "a walk of the environment with a `strncmp` per entry, and a `strlen` of the value found"; `set_env` and `unset_env`, "one allocation of the texts, and `setenv`'s or `unsetenv`'s own"; `find_program`, "the search, and one allocation past 22 bytes"; `cpu_count`, "a `sysconf`, which reads `/sys/devices/system/cpu/online`"; `signal_text`, "a `strsignal` and a `strlen`"; `Status`'s methods and `id`, "a few instructions".

`docs/std/os.md`'s first example, which `make test` builds with the strict flags:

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

Its second example, stopping a child with a grace period, as `cove run --watch` does:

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
 * - `child`: the child, not yet waited for.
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

        time::sleep(POLL);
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

The implementer fixes any compile error in them with the smallest change (an import, a cast) and keeps their shape. `parallel.cove` built and ran against the prototype.

---

## Potential Challenges

- **Plan `std-path-and-fs` is being revised.** Use `io::Fd`'s `raw()`, `from_raw()` and `close()`, `fs::open`, `fs::make_temp_file`, `fs::make_temp_dir`, `fs::read_file` and `fs::remove_all` as that plan finally lands them; a renamed one is renamed here too, with no other change.
- **`make test` under QEMU:** the test binary is emulated, and the programs it spawns (`/bin/sh`, `sleep`) are the host's, run natively. Spawning the test binary would need binfmt_misc, so no test does. A test that fails only under QEMU is a finding to report, not to skip.
- **Leftover children:** a test that starts `sleep 60` must kill and wait for it on every path, or the runner's process keeps a child after the test. Use `defer` with a comment.
- **Name clashes in `os.cove`:** its `fork`, `exec` and `spawn` and `Child::wait` sit beside C's `fork`, `wait` and the module `spawn`. Qualify every C call, as Internal Structure lists.
- **`WIFEXITED` and the other `W*` names are function-like macros.** The prototype called them unqualified on `self._raw` after `import std::posix::wait;`; keep that form.
- **`-Wredundant-decls` with `_GNU_SOURCE`:** `unistd.h` then declares `environ` too. The prototype's `[[export("environ")]] extern char **_environ;` built with `-D_GNU_SOURCE` and the strict flags; keep the declaration's type exactly `char **`.

---

## Critical Files

- [lib/std/fs.cove](lib/std/fs.cove): the precedent for a function, its C call and `from_errno`.
- [lib/std/io.cove](lib/std/io.cove): `PathBuffer` (line 85), `to_c_path` (line 104), and `Fd` once plan `std-path-and-fs` lands.
- [lib/std/posix/stat.cove](lib/std/posix/stat.cove): the shape of the two raw modules.
- [lib/std/string/search/portable.cove:244](lib/std/string/search/portable.cove#L244): `memrchr`, the precedent for a C declaration in Cove with a doc comment saying why.
- [lib/std/error.cove](lib/std/error.cove): codes (line 53), `message` (line 93).
- [lib/std/string.cove](lib/std/string.cove): `Str::cut` (line 414), `find_byte` (line 207), `String::from` (line 469), `NOT_FOUND` (line 52).
- [lib/std/mem.cove](lib/std/mem.cove): `Allocator::allocate` (line 229) and `free` (line 276); `alloc ?? &mem::heap`, as [lib/std/list.cove:96](lib/std/list.cove#L96).
- [lib/std/test.cove:682](lib/std/test.cove#L682): `run`, which records nothing from a forked child (`main_process`).
- [src/backend/cc.cpp](src/backend/cc.cpp), [src/main.cpp](src/main.cpp), [src/project/watch.cpp](src/project/watch.cpp), [src/project/test_runner.cpp](src/project/test_runner.cpp): the uses the Addendum maps.
- [.agents/ssot/paths-and-files.md](.agents/ssot/paths-and-files.md), [.agents/ssot/std-internal-names.md](.agents/ssot/std-internal-names.md), [docs/conventions.md](docs/conventions.md) (Doc comments), [WRITING.md](WRITING.md), plan `doc-cost-section` for `Cost:`.
- [tests/std/source/fs_test.cove](tests/std/source/fs_test.cove): the test shape. [bench/compare/source/io_test.cove](bench/compare/source/io_test.cove): the benchmark precedent.

---

## Non-Goals

- **The test runner's child setup, `alarm` and the core-file limit:** `posix_spawn` runs no code in the child. Question 1 of the report.
- **Pipes, `fd.into_file`, `read_some`:** the compiler needs none (the decision "No pipes").
- **Signal handlers:** the compiler installs none; `std::posix::signal` has `sigaction` for a program that does.
- **A stop-with-grace helper:** a policy of the caller's (grace, poll interval), shown in the guide's `stop.cove`.[^no-stop]
- **A working directory or environment per child:** the compiler changes its own around a spawn (`start_in`, the watch list's variable), which `fs::set_current_dir` and `os::set_env` do. glibc's `addchdir_np` and an `envp` argument would add parameters for two calls.
- **`prctl(PR_SET_PDEATHSIG)`, `getppid`, `dup2` in the query's child, `isatty`, `flock`, `statvfs`:** one use each, Linux-specific or raw descriptor work; the port calls them through `std::posix::unistd` or `import c`, as plan `std-path-and-fs` leaves `flock` and `statvfs`.
- **A walk of the environment, `exec` by path, process groups, resource limits:** the compiler uses none.
- **macOS and other systems:** `addclosefrom_np` is glibc's (2.34 and later), and the search's default `PATH` is glibc's.

---

## Addendum: The compiler's uses

Each use of the operating system's process and environment calls under `src/`, beyond files, and what replaces it:

| C++ use | Where | Replaced by |
| --- | --- | --- |
| `fork`, `execvp`, `_exit`, the `pipe2` report of a failed exec, `waitpid` of a failed child | `start_process` ([cc.cpp:457](src/backend/cc.cpp#L457)), `execute` ([:347](src/backend/cc.cpp#L347)), `exec_failure` ([:367](src/backend/cc.cpp#L367)) | `os::spawn`; `posix_spawn` reports the exec's failure |
| `dup2` of output files onto 1 and 2; `/dev/null` onto 0 for a test | `redirect_output` ([:67](src/backend/cc.cpp#L67)), `execute` | `Redirects`, with `fs::open` |
| `alarm(time_limit)`, `setrlimit(RLIMIT_CORE)` in a test's child | `execute` | question 1 |
| `PATH` search with `access(X_OK)`; its digest; the missing-loader message | `find_on_path` ([:90](src/backend/cc.cpp#L90)), `compiler_identity` ([:447](src/backend/cc.cpp#L447)), `start_process` | `os::find_program` |
| run and wait, with output to files | `run_and_wait` ([:115](src/backend/cc.cpp#L115)), `run_process` ([:518](src/backend/cc.cpp#L518)), `run_captured` ([:524](src/backend/cc.cpp#L524)); callers `run_executable` ([main.cpp:802](src/main.cpp#L802)), `init.cpp:55`, `:59`, `link_objects`, `pkg_config` | `os::run` |
| `waitpid(-1, &status, 0)`, again on `EINTR`, for `-j` | `run_parallel` ([cc.cpp:258](src/backend/cc.cpp#L258)) | `os::wait_any` |
| `waitpid(-1, &status, WNOHANG)` with a poll | `run_tests` ([test_runner.cpp:441](src/project/test_runner.cpp#L441)) | `os::try_wait_any`, `time::sleep` |
| `waitpid(pid, WNOHANG)` | `stop_program` ([watch.cpp:148](src/project/watch.cpp#L148)), `wait_for_change` ([:207](src/project/watch.cpp#L207)) | `child.try_wait()` |
| `waitpid(pid, 0)` | `take_results` ([main.cpp:1374](src/main.cpp#L1374)), `watch_project` ([watch.cpp:229](src/project/watch.cpp#L229)) | `child.wait()` |
| `kill(pid, SIGTERM)`, then `SIGKILL` after a grace | `stop_program` | `child.send_signal(os::SIGTERM)`, the guide's `stop` |
| `kill(pid, SIGKILL)` of an overdue test | `kill_overdue` ([test_runner.cpp:294](src/project/test_runner.cpp#L294)) | `child.send_signal(os::SIGKILL)` |
| `WIFEXITED`, `WEXITSTATUS`, `WIFSIGNALED`, `WTERMSIG`, `SIGABRT`, `SIGKILL`; 128 plus the signal; `strsignal` | `exit_status` ([cc.cpp:435](src/backend/cc.cpp#L435)), `ending_text` ([:443](src/backend/cc.cpp#L443)), `judge_abort` ([test_runner.cpp:193](src/project/test_runner.cpp#L193)), `judge` | `Status::success`, `code`, `signal`; `os::signal_text`; `os::SIGABRT`, `os::SIGKILL` |
| `open` of the program, `fexecve` with `environ`, the `F_SETFD` retry, `fflush(nullptr)` | `exec_program` ([cc.cpp:540](src/backend/cc.cpp#L540)), from `build_and_run` ([main.cpp:864](src/main.cpp#L864)) | `fs::open`, `os::exec` |
| `fflush(nullptr)`, `fork` without exec, `std::exit` in the child | `run_query` ([main.cpp:1403](src/main.cpp#L1403)), `send_check` ([:1340](src/main.cpp#L1340)), `check_failed` ([:1327](src/main.cpp#L1327)) | `os::fork`, `os::exit` |
| `prctl(PR_SET_PDEATHSIG)`, `getppid`, `getpid`, `dup2` onto 2 in the query's child | `send_check`, `run_query` | not here (Non-Goals) |
| `getenv`: `PATH`, `PKG_CONFIG`, `XDG_CACHE_HOME`, `HOME`, the watch list, `UBSAN_OPTIONS`, `COVE_PATH`, `COVE_HOME` (7 call sites) | `find_on_path`, `pkg_config` ([cc.cpp:612](src/backend/cc.cpp#L612)), `cache_home` ([main.cpp:544](src/main.cpp#L544)), `main`, `run_tests`, `module_graph.cpp:712`, `:721` | `os::env` |
| `setenv`, `unsetenv`: the watch list, `UBSAN_OPTIONS` | `main`, `watch_project`, `run_tests` | `os::set_env`, `os::unset_env` |
| `std::thread::hardware_concurrency()` (2) | `compile_incrementally` ([cc.cpp:639](src/backend/cc.cpp#L639)), `run_tests` | `os::cpu_count()` |
| changing the current directory around a spawn | `start_in` ([watch.cpp:107](src/project/watch.cpp#L107)) | `fs::set_current_dir`, `os::spawn` |
| `isatty(STDOUT_FILENO)` | `watch_project` | not here (Non-Goals) |

No code under `src/` installs a signal handler, makes a pipe other than the exec report, or starts a thread.

---

## Implementation Notes

- **Questions decided as recommended** (by the coordinator, before implementation): the test runner's `alarm` and `RLIMIT_CORE` setting in a test's child belongs to the port, which can use `os::fork` and `os::exec` for it, not to this plan; `std::os` has no pipes.
- **`exec` restores close-on-exec, and retries only when it was set.** The plan clears the flag on `ENOENT` and calls `fexecve` once more. When the second try fails too, as for a `#!` line naming a missing interpreter, the descriptor was left inheritable, against rule 6 of paths-and-files.md for a descriptor std opened. `exec` now reads the flags with `F_GETFD` after the first failure, retries only when `FD_CLOEXEC` was set (the retry cannot help otherwise), and sets the flags back after a failed retry. Three code lines more than the plan's form. `exec_failures_return_and_keep_close_on_exec` checks it with a script whose interpreter is missing.
- **`add_file_actions`,** a `static` helper the plan did not list, holds the plan's file-action loop and `addclosefrom_np`, so that `spawn` stays under the conventions' 30 lines.
- **`search_goes_on` takes the `Error`,** not its code, and checks the domain too, so that `UNKNOWN` (3 in `STD`) from a `from_errno` that found `errno` at 0 is never read as `ESRCH` or another errno value. `program_path` passes every name through `io::to_c_path` first, so a name without a `/` that holds a null byte is `INVALID_PATH` and one of 4,096 bytes or more `ENAMETOOLONG`, as for a name with a `/`.
- **`error_test`'s past-the-end check** moved from code 10 to 11, since 10 is now `NULL_BYTE`; the plan did not mention it.
- **Zig 0.17.1's process API:** `std.process.Child.spawnAndWait`, which the plan names, does not exist there; the contender is `std.process.spawn(io, .{ .argv = … })` and `Child.wait(io)`, with `Term.success()`, the same work.
- **`foreign.cove` needed no change,** though the plan lists it: it imports `foreign.h` whole, as plan std-path-and-fs found. The C loop passes `os::_environ`, the environment std's spawn passes, rather than declaring `environ` a second time.
- **Raw modules and doc statements.** `std::posix::wait` and `std::posix::spawn` follow `std::posix::stat`'s shape with no `[[doc(…)]];` statements, as `std::posix::fcntl` and `std::posix::dirent` from plan std-path-and-fs have none. Plan posix-hover-docs, implemented in parallel and rebased under this branch before its last checks, documents `unistd`, `stat`, `mman` and `signal` and extends the coverage check of `test_vscode.sh` and `api/posix-gnu` to those four only, so no check asks for these names, and their names have no Cove doc text yet; the gap is recorded in `.agents/ssot/std-os.md`, and `docs/std/posix.md`, whose paragraph on Cove's text read as if it held for every module, now names the four that have it. `kill`, `fork`, `_exit` and the signal names that `std::os` calls or passes on already have their text in `unistd` and `signal`. Pending user review: whether `wait` and `spawn` (and `fcntl` and `dirent`) should get doc statements in a later plan — chose none here, since the plan's budget has no room for them and posix-hover-docs owns the house style for POSIX names.
- **Test-first.** The tests were written from Expected Behaviour before the module was first compiled, then run; all passed at their first run. To see that each rule's test fails for its own reason, mutants of `os.cove` were run once each and reverted: without `addclosefrom_np`, `only_descriptors_0_1_and_2_reach_the_child` failed; without the retry, `exec_runs_a_close_on_exec_script_through_its_interpreter`; without restoring the flag, `exec_failures_return_and_keep_close_on_exec`; with the first `EACCES` ending the search, `find_program_searches_path`; without the 128, `run_reports_signals_as_the_shell_does`; without the `=` after the name, and without refusing a name holding `=`, `env_reads_variables_in_place`; with another default `PATH`, `an_unset_path_searches_bin_and_usr_bin`; without the empty entry's `.`, `an_empty_path_entry_is_the_current_directory`. Each mutant failed only its own test.
- **Expected Behaviour's extra cases.** The tests also check that `spawn({""})` is `ENOENT`, that `unset_env("A\0B")` is `NULL_BYTE`, that `unset_env` with `mem::failing` is `OUT_OF_MEMORY`, that `PATH=":/nonexistent"` finds `./prog` like `PATH=""`, and that `/dev/fd/2` is seen by the shell, so that the descriptor test's `[ ! -e /dev/fd/<n> ]` cannot pass on a system without `/dev/fd`.
- **Audit round 1, fix 1: the flush and the search's rules pinned by tests.** Two contracts the doc comments state had no test, so a mutant of either passed: the `fflush` of C's streams before `spawn`, `fork` and `exec`, and the search's going on past `ENOTDIR` and stopping at any error but the five it goes past. The invariants are unchanged; the tests now hold them. `spawn_fork_and_exec_flush_c_streams_first` writes through a buffered `io::File` before each call and checks the file: a spawned `sh` appends after the parent's byte, a forked child that ends with `os::exit` does not write it twice, and a child's byte written before `exec` is not lost. `the_search_goes_on_past_enotdir_and_stops_at_eloop` puts a regular file first on `PATH` (`ENOTDIR`, passed) and then a link to itself (`ELOOP`, which ends the search though a later entry holds the program). Removing each of the three `fflush` calls, `search_goes_on` returning true, and `ENOTDIR` left out of it, each fails its test and no other. The plan's Expected Behaviour, which left both out, caused the gap.
- **Audit round 1, fix 2:** `.agents/ssot/paths-and-files.md`'s layering sentence no longer says `std::os` holds pipes, which the sentence after it denies.
- **Audit round 1, advisories fixed.** The `Cost:` paragraphs of `spawn`, `fork`, `exec`, `set_env`, `unset_env`, `cpu_count`, `signal_text` and `find_program` now say that the C library or the kernel decides the cost of their calls, as `docs/conventions.md` asks for code Cove does not see. `spawn`'s `Returns:` names the file actions' failures beside `posix_spawn`'s. The sleeper test checks with `test::check` after the spawn, since `succeeded` and `require` end the test's process before its defers run, and its comment says so; `wait_any_gives_each_child_once` checks that the two waits gave the two children. The guide's intro says `std::os` passes on the types its functions return, not those they take. Advisories not taken: the clamp of `cpu_count` to 1 stays, as the doc comment promises at least 1; the benchmark keeps `os::_environ`; the guide's `ENOEXEC` sentence stays untested, since under QEMU it reads as exit 127, a known gap.
- **Audit round 2, advisories fixed.** The `Cost:` paragraphs of `run`, `program_path` and `add_file_actions` also say who decides the cost of their calls, so every function of `os.cove` that calls code Cove does not see now says so; `exec`'s counts its `fcntl` calls exactly: one after a failure, two more and a second `fexecve` for a retry. Not taken: the flush test reports each case's failure at the shared helper `holds`, where the actual text tells the three apart; the sleeper test's `check(!e.failed())` does not print the `Error`, which `std::test` has no non-fatal check for.
- **The Zig contender needs an Io that can spawn.** `std.Io.Threaded.global_single_threaded`, which the other Zig loops use, has the failing allocator and no environment, so `std.process.spawn` returned `error.OutOfMemory` and the same-answer test aborted. The loop makes a `std.Io.Threaded` over `c_allocator` and C's `environ`, as a Zig program's `main` is given one, once per call of `zig_spawn_wait`, so its cost is spread over the call's starts and changes nothing measurable.
- **Benchmark results** (`bench/compare/run.py` on a scratch copy of `bench/compare` holding only `os_test.cove`, under the shared lock while other worktrees' agents were idle or reading; ns per start and wait of `/bin/true`, std against the contender). Against C's `posix_spawn` and `waitpid` the target, within 5 %, is met: ratios 0.977, 0.983 and 0.973 at the default flags (467,411 against 456,503 ns), 0.971 to 0.977 at `x86-64-v3`. Against C++'s `fork` and `execv` std is 2.3 times faster, and against Zig's `process.spawn` 2.3 to 2.4 times. **Against Rust's `Command::status` the target, at or below Rust's, is missed by 2 to 3 %**: ratios 0.982, 0.978 and 0.972 at the default flags (472,744 against 464,062 ns, each ±1.3 to 1.9 %), 0.970 to 0.991 at `x86-64-v3`. The C loop passes no file actions; `os::run` adds the `stat` and `access` of the path, the argument block, an `fflush`, and the file actions with `addclosefrom_np`, whose `close_range` runs in the child while the parent waits. Which of these makes the 2 to 3 % was not measured. Pending user review: whether to measure the parts and trim `spawn`'s, for example by skipping `addclosefrom_np` when the process has no descriptor above 2, which would need a check of its own — chose to keep the plan's design, since rule 6 of paths-and-files.md asks for the closing and the gap is about the size of the spread.
- **Audit round 3 (final), fixed after it.** Its one BLOCKING finding, present since round 1: `Child`'s doc said that after its wait the `Child` "names no process", and `wait`'s and `try_wait`'s Returns that waiting again gives `ECHILD`, but the kernel reuses process ids, so a later wait could reach a later child and a signal an unrelated process. The doc comments and the guide now say so and tell the caller to set the `Child` to `{}` after its wait, as the tests do; `wait` stays `const`, like `io::Fd::close`. User decision 2026-12-15: `wait` stays `const` and the caller resets the `Child`, as the doc comment says, rather than `wait` taking a non-const receiver and clearing the id. An independent audit then found the wording inexact, and the doc comments of `Child`, `wait`, `try_wait`, `wait_any` and `try_wait_any` and the guide now say that the id is freed once a wait reports that the child ended, so a `try_wait` that returns false frees nothing; that `wait_any` and `try_wait_any` free the id of the child they return, whose copy from `spawn` or `fork`, like every other copy, then needs `{}` as well; that `send_signal`'s `ESRCH` is for `{}`, and a child that ended takes a signal with no effect until a wait reports its end; that `try_wait`'s `Status` is `{}` until the child ends, a stopped child included; and the guide names `try_wait_any` beside `wait_any` for `ECHILD` when no child is left. The guide's `stop` example says its `child` is one whose end no wait has reported, which the caller sets to `{}` once `stop` succeeds. Advisories fixed with it: `docs/std/posix.md` names `wait`'s status macros and flags, which `std::libc::stdlib` documents; the guide's search paragraph says any other failure, such as `ELOOP`, ends the search; the Zig note's wording. Not taken: a test of `env`'s refusal of a null byte, which needs a crafted environment array, and of `ENAMETOOLONG` for a long `PATH` entry, whose bound the reading confirms; the stale date in `docs/performance/results.md`'s header, which `std-path-and-fs` left the same way for its rows. These fixes ran no further audit round.
- **User decision 2026-12-16: `docs/performance.md`'s opening sentence lists every work `make bench-compare` measures,** so it gains `os::run`'s, running a program, at its end. Only that sentence changes. On this branch's base the sentence lacked std-path-and-fs's three works, whose rows its results already hold, so the sentence is written as it reads once that branch adds them: rebased onto std-path-and-fs's new tip, the conflict in that sentence resolves to this branch's text, which adds only running a program.

## Notes

[^spawn-measure]: Measured with a C program (`clang-20 -O2`, glibc 2.39, WSL2 on this machine, 24 hardware threads): 200 starts of `/bin/true` each way, after `malloc` and `memset` of the given size. Rust's `Command` uses `posix_spawn` on glibc where it can, and Go uses `clone(CLONE_VM | CLONE_VFORK)`, for the same reason. Not chosen: `fork` and `exec` as the C++ compiler does, rejected for the cost above and because it needs the report pipe and `_exit`; `vfork` written by hand, which `posix_spawn` already is, without its rules on what the child may touch.

[^closefrom]: `posix_spawn_file_actions_addclosefrom_np` (glibc 2.34) is visible under `_DEFAULT_SOURCE` and needs no Cove declaration. It meets rule 6 of paths-and-files.md, and closes the known gap of `io::temp_file`'s descriptor, which glibc opens without close-on-exec, for spawned children. The prototype checked that a descriptor left open without close-on-exec does not reach the child, natively and under QEMU 8.2.2 for AArch64 and RISC-V 64. Rust and Go rely on close-on-exec alone and pass on a descriptor C code opened without it.

[^redirect-order]: A swap, output to descriptor 2 and errors to descriptor 1, would need a temporary descriptor; no caller does it, and the shell's order is what a reader expects. The doc comment of `Redirects` states the order.

[^search]: glibc's `posix_spawnp` and `execvp` search in the child, so the parent cannot tell which file ran, and under QEMU their failures are lost (footnote `qemu`). One search in the parent gives `find_program` and `spawn` the same answer, and costs a `stat` and an `access` per candidate, about a microsecond against a spawn's 440. The error rules are `execvp`'s in glibc 2.39 (`posix/execvpe.c`): it skips `ENOENT`, `ESTALE`, `ENOTDIR`, `ENODEV` and `ETIMEDOUT`, remembers `EACCES`, and stops at any other error. `execvp`'s fallback of running a file without a `#!` line through `/bin/sh` (`ENOEXEC`) is not kept: `posix_spawn` has none, so such a file fails with `ENOEXEC`, an exact answer. The C++ compiler's `find_on_path` took a directory with execute permission for a program, and an unset `PATH` for `"./name"`; std's search does as `execvp` does in both.

[^qemu]: A C program run under `qemu-aarch64` and `qemu-riscv64` 8.2.2 with `QEMU_LD_PREFIX`: `posix_spawn` of `/nonexistent/prog` and of a file without execute permission returned 0, and `waitpid` gave exit 127. Natively it returned `ENOENT` and `EACCES`. QEMU's user mode turns `CLONE_VM | CLONE_VFORK` into a `fork`, so the child's error never reaches the parent's memory. `fexecve`, `fork` and the `F_SETFD` retry behaved as natively.

[^status]: A process can exit with 137 itself, so `code()` alone does not tell an exit from a signal; `signal()` does. The shell and the C++ compiler give the same number, so the port keeps its exit statuses.

[^signals]: The compiler sends `SIGTERM` and `SIGKILL` and tests a status for `SIGABRT` and `SIGKILL`; `SIGINT` is the signal of Ctrl-C, which a program forwards to a child. Passing on all of `signal.h` would bring several hundred names into `os::`; a program that needs another number imports `std::posix::signal`.

[^fexecve]: The comment of `exec_program` ([src/backend/cc.cpp:561](src/backend/cc.cpp#L561)) explains it, and the prototype confirmed it under QEMU: a `#!/bin/sh` script opened close-on-exec ran on the second `fexecve`.

[^env]: glibc's `getenv` walks the same array with the same comparison, so the answers agree. `getenv` itself would need `name` copied with a null byte, which a stack buffer limits and an allocation makes costly; the walk needs neither. Not chosen: an `env` that copies the value into a `String`; the view costs nothing, and a caller that keeps it past a change copies it with `String::from`.

[^environ]: POSIX's `exec` page: "the following variable, which must be declared by the user if it is to be used directly: `extern char **environ;`". glibc 2.39 declares it in `unistd.h` only under `__USE_GNU`. Its alias `__environ` is a reserved name. The declaration follows `memrchr`'s precedent: a `[[export]]` C name, an `_` Cove name, and a doc comment saying why.

[^null-byte]: `INVALID_PATH`'s text, "null byte in path", would misname an argument or a variable. `EINVAL`'s text, "Invalid argument", names no cause, which is why plan `std-path-conventions` chose a std code for paths.

[^cpu]: The C++ program printed `hc=24 onln=24 conf=24 affinity=24`, and under `taskset -c 0,1` `hc=24 onln=24 conf=24 affinity=2`. `nm -D` of libstdc++ shows `get_nprocs` as its only such import. Go's `runtime.NumCPU` and Rust's `available_parallelism` count the affinity mask; following them would change the compiler's default `-j` under `taskset` or a container's CPU set, so the plan keeps the C++ answer, as asked.

[^no-pipe]: A pipe needs `pipe2`, which glibc declares only with `_GNU_SOURCE`, or `pipe` and `fcntl(F_SETFD)`, a second call. Reading a child's output and errors through two pipes at once also needs `poll`, to avoid a deadlock when one fills. Temporary files need neither. A `pipe` can be added when a program needs one.

[^no-stop]: A helper would fix the grace period's polling, which the compiler sets to 10 ms and another program might set otherwise, or wait on `SIGCHLD` or a `pidfd`, each with process-wide effects. The loop is ten lines with `try_wait`, `time::Instant` and `time::sleep`.

[^fork-exec]: Rejected: `spawn` by `fork` and `exec`, which would let `spawn` take `alarm` and a core-file limit for the test runner. It costs 8 ms a start at 512 MiB (footnote `spawn-measure`) and the report pipe; question 1 offers the port `os::fork` and `os::exec` for that case instead.
