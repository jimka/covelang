# std::posix

[The standard library](README.md)

`std::posix::<name>` modules each import one POSIX header and nothing else, for the raw C names that no facade wraps,
as the [`std::libc`](libc.md) topics do for the C standard library. `std::posix` has no module of its own, only these
submodules (spec 2.6). They are POSIX only, and tested on Linux.

| Module | Header |
| --- | --- |
| `std::posix::mman` | `sys/mman.h` |
| `std::posix::signal` | `signal.h` |
| `std::posix::stat` | `sys/stat.h` |
| `std::posix::unistd` | `unistd.h` |

- A module gives every name its header brings, and its last segment qualifies them: `mman::mmap`,
  `mman::PROT_NONE`. Cove compiles with `-D_DEFAULT_SOURCE`
  ([the compile commands](../build/compiling.md#the-compile-commands)), so the headers declare POSIX.1-2008's names
  and glibc's defaults, such as `mman::madvise`; GNU's own need `--cflag -D_GNU_SOURCE`. `stdio.h`'s POSIX names, such as `fileno`, come with [`std::libc::io`](libc.md).
- The POSIX types that a module's header shares with the [`std::libc`](libc.md) topics have their Cove text here, in
  the module whose header declares them under most builds: `pid_t`, `uid_t`, `gid_t`, `off_t` and `ssize_t` in
  `unistd`, `dev_t`, `ino_t`, `mode_t` and `nlink_t` in `stat`, and `sigset_t`, the `pthread_` types and
  `struct sigevent` in `signal`.
