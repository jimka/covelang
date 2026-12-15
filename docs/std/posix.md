# std::posix

[The standard library](README.md)

`std::posix::<name>` modules each import one POSIX header and nothing else, for the raw C names that no facade wraps,
as the [`std::libc`](libc.md) topics do for the C standard library. `std::posix` has no module of its own, only these
submodules (spec 2.6). They are POSIX only, and tested on Linux.

| Module | Header |
| --- | --- |
| `std::posix::dirent` | `dirent.h` |
| `std::posix::fcntl` | `fcntl.h` |
| `std::posix::mman` | `sys/mman.h` |
| `std::posix::signal` | `signal.h` |
| `std::posix::spawn` | `spawn.h` |
| `std::posix::stat` | `sys/stat.h` |
| `std::posix::unistd` | `unistd.h` |
| `std::posix::wait` | `sys/wait.h` |

Hover, completion and the API reference show Cove's own text for each name that the header of `mman`, `signal`, `stat`
or `unistd` declares, but not for the names the header brings from other headers, such as `sys/select.h`'s `select`
under `-D_GNU_SOURCE`. The names of `dirent`, `fcntl` and `spawn` have no text of Cove's yet, nor those of `wait`
apart from the status macros and flags it shares with `stdlib.h`, such as `WIFEXITED` and `WNOHANG`. A name
that Cove's default flags leave undeclared has a sentence naming the macro, such as `-D_GNU_SOURCE`, or the
architecture that declares it. C23's names that these headers share with `std::libc`, such as `time_t` and
`struct timespec`, have their text in `std::libc::time`, and `blksize_t` and `blkcnt_t`, which `sys/stat.h` declares
only under `_XOPEN_SOURCE` or `_GNU_SOURCE`, in `std::libc::stdlib`; a program sees that text where it loads those
topics, as `import std::libc;` does.

- A module gives every name its header brings, and its last segment qualifies them: `mman::mmap`,
  `mman::PROT_NONE`. Cove compiles with `-D_DEFAULT_SOURCE`
  ([the compile commands](../build/compiling.md#the-compile-commands)), so the headers declare POSIX.1-2008's names
  and glibc's defaults, such as `mman::madvise`; GNU's own need `--cflag -D_GNU_SOURCE`. `stdio.h`'s POSIX names, such as `fileno`, come with [`std::libc::io`](libc.md).
- The POSIX types that a module's header shares with the [`std::libc`](libc.md) topics have their Cove text here, in
  the module whose header declares them under most builds: `pid_t`, `uid_t`, `gid_t`, `off_t` and `ssize_t` in
  `unistd`, `dev_t`, `ino_t`, `mode_t` and `nlink_t` in `stat`, and `sigset_t`, the `pthread_` types and
  `struct sigevent` in `signal`.
