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
  `mman::PROT_NONE`. Under `-std=c2x`, glibc declares only POSIX's names, so `madvise` needs
  `--cflag -D_DEFAULT_SOURCE`.
