# std::posix

[The standard library](README.md)

`std::posix::<name>` modules each import one POSIX header and nothing else, for the raw C names that no facade wraps,
as the [`std::libc`](libc.md) topics do for the C standard library. `std::posix` has no module of its own, only these
submodules (spec 2.6). They are POSIX only, and tested on Linux.

`std::posix::io` is the exception: it declares, with POSIX's signatures, what POSIX adds to `stdio.h` and `-std=c2x`
hides, `fileno`, `flockfile` and `funlockfile`, so it needs no feature-test macro, which a `stdio.h` included earlier by
another module would defeat. It imports `std::libc::io` for `FILE`; import that module too for the streams.

| Module | Header |
| --- | --- |
| `std::posix::io` | `stdio.h`'s POSIX additions, declared in Cove |
| `std::posix::mman` | `sys/mman.h` |
| `std::posix::signal` | `signal.h` |
| `std::posix::stat` | `sys/stat.h` |
| `std::posix::unistd` | `unistd.h` |

- A module gives every name its header brings, and its last segment qualifies them: `mman::mmap`,
  `mman::PROT_NONE`. `std::posix::io` ends in `io`, as `std::libc::io` does, so beside it one takes a name of its own:
  `posix_io::fileno(stderr)` with `import std::posix::io as posix_io;`. Under `-std=c2x`, glibc declares only POSIX's
  names, so `madvise` needs `--cflag -D_DEFAULT_SOURCE`.
