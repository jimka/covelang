# std::posix

[The standard library](README.md)

`std::posix::<name>` modules each import one POSIX header and nothing else, for the raw C names that no facade wraps,
as the [`std::libc`](libc.md) topics do for the C standard library. `std::posix` has no module of its own, only these
submodules (spec 2.6). They are POSIX only, and tested on Linux.

| Module | Header |
| --- | --- |
| `std::posix::dirent` | `dirent.h` |
| `std::posix::fcntl` | `fcntl.h` |
| `std::posix::in` | `netinet/in.h` |
| `std::posix::inet` | `arpa/inet.h` |
| `std::posix::mman` | `sys/mman.h` |
| `std::posix::netdb` | `netdb.h` |
| `std::posix::poll` | `poll.h` |
| `std::posix::signal` | `signal.h` |
| `std::posix::socket` | `sys/socket.h` |
| `std::posix::spawn` | `spawn.h` |
| `std::posix::stat` | `sys/stat.h` |
| `std::posix::unistd` | `unistd.h` |
| `std::posix::wait` | `sys/wait.h` |

Hover, completion and the API reference show Cove's own text for each name that a module's header declares; a name that
several headers share has its text in one module, which a program must load to see it. Names that the header brings from
other headers keep their header's comment, such as `sys/select.h`'s `select` under `-D_GNU_SOURCE` or `sched.h`'s
`struct sched_param` in `spawn`. A name that Cove's default flags leave undeclared has a sentence naming the macro, such
as `-D_GNU_SOURCE`, or the architecture that declares it. C23's names that these headers share with `std::libc`, such as
`time_t` and `struct timespec`, have their text in `std::libc::time`, and `blksize_t` and `blkcnt_t`, which `sys/stat.h`
declares only under `_XOPEN_SOURCE` or `_GNU_SOURCE`, in `std::libc::stdlib`; a program sees that text where it loads
those topics, as `import std::libc;` does.

The socket headers' modules give their shared names one home each:

- `in` holds `struct sockaddr_in`, `struct sockaddr_in6`, `IPPORT_RESERVED`, and `htonl` and its kin, though POSIX
  lists those under `arpa/inet.h`.
- `socket` holds `struct cmsghdr`, `sa_family_t` and `struct iovec` with its members, which `sys/socket.h` declares
  in every build.
- `socklen_t` stays in `unistd`.

`sys/socket.h` brings `SOL_SOCKET` and the `SO_` options from the kernel's `asm/socket.h`, so they keep that header's
text. Under `-D_GNU_SOURCE`, `poll.h`'s `ppoll` brings `struct timespec`, whose text stays in `std::libc::time`.

- A module gives every name its header brings, and its last segment qualifies them: `mman::mmap`,
  `mman::PROT_NONE`. Cove compiles with `-D_DEFAULT_SOURCE`
  ([the compile commands](../build/compiling.md#the-compile-commands)), so the headers declare POSIX.1-2008's names
  and glibc's defaults, such as `mman::madvise`; GNU's own need `--cflag -D_GNU_SOURCE`. `stdio.h`'s POSIX names, such as `fileno`, come with [`std::libc::io`](libc.md).
- The POSIX types that a module's header shares with the [`std::libc`](libc.md) topics have their Cove text here, in
  the module whose header declares them under most builds: `pid_t`, `uid_t`, `gid_t`, `off_t` and `ssize_t` in
  `unistd`, `dev_t`, `ino_t`, `mode_t` and `nlink_t` in `stat`, and `sigset_t`, the `pthread_` types and
  `struct sigevent` in `signal`. So do the status macros and flags of `sys/wait.h`, such as `WIFEXITED` and
  `WNOHANG`, which `stdlib.h` declares too: their text is in `wait`. The `limits.h` names that `dirent.h` brings, such
  as `SSIZE_MAX`, keep theirs in `std::libc::limits`.
