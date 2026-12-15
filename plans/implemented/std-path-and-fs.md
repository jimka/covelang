---
depends-on: [default-source, doc-cost-section]
---

# std::path and the rest of std::fs — Implementation Plan

## Overview

Two tier 2 modules, written before the compiler port so that the port is written with them ([ROADMAP.md](ROADMAP.md), Tier 2 and "After tier 1"). A new module `std::path` (`lib/std/path.cove`) splits, joins and normalizes paths as text over `Str`, with no system call. `std::fs` (`lib/std/fs.cove`, today `remove` and `rename` only, [lib/std/fs.cove:44](lib/std/fs.cove#L44)) gains metadata, a directory walk, descriptors opened by path, whole-file reads and writes, directory creation and tree removal, the current directory, absolute and canonical paths, symbolic links, and temporary files and directories. `std::io` gains `io::Fd`, the descriptor type that plan std-os will reuse.

`std::fs` calls POSIX through its headers. Plan default-source, which lands first, makes Cove pass `-D_DEFAULT_SOURCE`, under which glibc's headers declare POSIX.1-2008's names (`openat`, `fstatat`, `fdopendir`, `O_CLOEXEC`, `AT_FDCWD`, `DT_DIR` and the rest). Two new raw-header modules, `std::posix::fcntl` and `std::posix::dirent`, pass on `fcntl.h` and `dirent.h`, as `std::posix::stat` passes on `sys/stat.h`. The one name `fs` declares in Cove is `mkostemp`, a GNU extension that `-D_DEFAULT_SOURCE` leaves hidden.

The API covers what the C++ compiler does with `std::filesystem`, `ifstream`, `ofstream` and `open` today, and little more. [Addendum: The compiler's uses](#addendum-the-compilers-uses) lists each use and the function that replaces it. Every function that allocates takes a `const Allocator *` last, defaulting to `nullptr` (the heap), so that the port can pass its arena. Every result follows the error convention: values, then an `Error`.

**Budget: at most 680 lines of code in `lib/std/`** (lines that are neither blank nor only a comment, closing braces included), **and at most 1,800 lines in all**, by the formulas in Verification. The estimate is 648 code lines: `path.cove` about 170, `fs.cove` additions about 424, `io.cove`'s `Fd` about 50, the two `std::posix` modules 4. Doc comments, one per declaration in the sectioned layout with each function's `Cost:` section (plan doc-cost-section), and the blank lines the conventions ask for bring the total to about 1,650. Tests, `bench/compare` and documents are outside the budget. There is no compiler change.

---

## Decisions Made by the User

Not open:

1. Tier 2 modules the port needs are written before the port, designed against the C++ compiler's uses; this plan is the first of them (2026-12-15). `std::os` (processes, environment, pipes, signals) is a later plan that builds on this one, so `io::Fd` is defined here.
2. For the port (2026-12-15): memory is one arena per process, never freed; destructor functions plus `defer` replace C++ destructors; an optional value is a `(T, bool)` result or a nullable pointer. So every function that allocates takes an allocator from the caller, `const Allocator *`, null and left out meaning the heap.
3. Paths are `Str`, copied with a null byte into a 4 KiB `io::PathBuffer` by `io::to_c_path`; `ENAMETOOLONG` at 4,096 bytes, `error::INVALID_PATH` for a null byte; `File` stays C's stream; `io::Fd` comes with tier 2; every descriptor std opens is close-on-exec; `std::fs` holds operations by path, with no aliases (2026-12-06, [.agents/ssot/paths-and-files.md](.agents/ssot/paths-and-files.md)).
4. ROADMAP principles 1 to 6: performance first, measured against common implementations; explicit allocation; one error convention; readable facades over libc and POSIX.
5. Cove passes `-D_DEFAULT_SOURCE` with `-std=c2x` to every clang compile and libclang parse (plan default-source), and this plan uses the real POSIX headers instead of declaring hidden functions in Cove or hardcoding Linux's constant values; GNU-only names stay hidden, since `_GNU_SOURCE` is not defined (2026-12-15).
6. `std::path` and `std::fs` stay one plan (2026-12-15).

The ten "Rules for tier 2's plans" in [.agents/ssot/paths-and-files.md:13](.agents/ssot/paths-and-files.md#L13) are plan choices this plan follows; where it departs from one, the decision below says so. Everything else is a plan choice, open to change.

---

## Architecture Decisions

### Shape: functions by path over `to_c_path`, as `fs::remove` is

Every function of `std::fs` that takes a path follows `fs::remove` ([lib/std/fs.cove:44](lib/std/fs.cove#L44)): a `Str` copied into an `io::PathBuffer` in its own frame by `io::to_c_path` ([lib/std/io.cove:104](lib/std/io.cove#L104)), one system call, and `error::from_errno()` when it fails. It is not `inline` (rule 1). A function that opens something by mode uses a `static const` table indexed by `io::Mode`, as `io::open_file` does ([lib/std/io.cove:404](lib/std/io.cove#L404)). This is the precedent for the whole module.

A function that edits the copy in place (`create_dir_all`, `canonical`, the temporary-name builder) writes into the `PathBuffer`'s `_bytes` after `to_c_path` filled it. `_bytes` is std's own field, which another std module may use by the internal-names rule.[^bytes]

### POSIX names come from the headers, through `std::posix` modules

`fs` imports each POSIX header through its `std::posix` module, as `std::io` imports `unistd.h` through `std::posix::unistd`. Every name `fs` uses is the header's own, so each system's values hold:[^headers]

| Names | Header | Module |
| --- | --- | --- |
| `open`, `openat`, `O_RDONLY` and the other access and creation flags, `O_CLOEXEC`, `O_DIRECTORY`, `O_NOFOLLOW`, `AT_FDCWD`, `AT_SYMLINK_NOFOLLOW`, `AT_REMOVEDIR` | `fcntl.h` | `std::posix::fcntl` (new) |
| `DIR`, `struct dirent`, `opendir`, `fdopendir`, `readdir`, `closedir`, `dirfd`, `DT_*`, `IFTODT` | `dirent.h` | `std::posix::dirent` (new) |
| `struct stat`, `fstatat`, `fstat`, `mkdir` | `sys/stat.h` | `std::posix::stat` |
| `read`, `write`, `close`, `unlink`, `unlinkat`, `rmdir`, `getcwd`, `chdir`, `readlink` | `unistd.h` | `std::posix::unistd` |
| `realpath`, `mkdtemp`, `getenv` | `stdlib.h` | `std::libc::stdlib` |

The two new modules are plain `import c` and `export c` modules of [lib/std/posix/stat.cove](lib/std/posix/stat.cove)'s shape.

### One GNU name, `mkostemp`, is declared in Cove

`make_temp_file` needs `mkostemp`, which opens the new file close-on-exec in the same call. glibc 2.39 declares it only under `_GNU_SOURCE`, which Cove does not define. `fs.cove` declares it, as `std::string::search::portable` declares `memrchr` ([lib/std/string/search/portable.cove:244](lib/std/string/search/portable.cove#L244)), with a `_` name, since programs are not meant to call it through `fs`:

```cove
[[export("mkostemp")]] int _mkostemp(char *pattern, int flags);
```

POSIX's `mkstemp` followed by `fcntl(fd, F_SETFD, FD_CLOEXEC)` was not chosen: between the two calls, a `fork` and `exec` in another thread passes the descriptor to a child, which rule 6 forbids.[^mkostemp]

### `std::path` is text only: free functions over `Str`

`std::path` makes no system call and imports only `std::string`, `std::error` and `std::mem` (rule 3). Splitting returns views into the argument. `join` appends to a `String` the caller passes. `normalize` returns a new `String` from the caller's allocator (rule 2). The functions are module functions, `path::parent(p)`, not `Str` methods.[^free-functions] Rule 3 also names a `Builder` as a join target; this plan has only the `String` form.[^no-builder]

Splitting follows one rule for the file name, the last component after trailing `/` are trimmed. Its extension is the bytes after its last `.`, when that `.` is neither its first byte nor its last.[^extension-rule]

| `p` | `file_name(p)` | `parent(p)` | `stem(p)` | `extension(p)` | `without_extension(p)` |
| --- | --- | --- | --- | --- | --- |
| `"src/main.cove"` | `"main.cove"` | `"src"` | `"main"` | `"cove"` | `"src/main"` |
| `"lib/x.x86_64.cove"` | `"x.x86_64.cove"` | `"lib"` | `"x.x86_64"` | `"cove"` | `"lib/x.x86_64"` |
| `"a/b/"` | `"b"` | `"a"` | `"b"` | `""` | `"a/b/"` |
| `"a//b"` | `"b"` | `"a"` | `"b"` | `""` | `"a//b"` |
| `"/a"` | `"a"` | `"/"` | `"a"` | `""` | `"/a"` |
| `"/"` | `""` | `""` | `""` | `""` | `"/"` |
| `".bashrc"` | `".bashrc"` | `""` | `".bashrc"` | `""` | `".bashrc"` |
| `"a."`, `".."` | `"a."`, `".."` | `""` | `"a."`, `".."` | `""` | unchanged |
| `"name"`, `""` | the same | `""` | the same | `""` | unchanged |

`parent` gives `""` when there is no parent part, for `"a"` and for `"/"` alike, so a loop that climbs to the root ends at `""`.

### `normalize` is Go's `path.Clean`

`normalize` applies Go's `path.Clean` rules, lexically: one `/` between components, no `.` component, a `..` removes the component before it, a `..` at the root is dropped, no trailing `/`, and an empty result is `"."`.[^clean] The result is never longer than the input, except `""` becoming `"."`, so it reserves the input's length once.

| `normalize(p)` | Result |
| --- | --- |
| `"a/./b//c/"` | `"a/b/c"` |
| `"a/../.."` | `".."` |
| `"../a/../b"` | `"../b"` |
| `"/../a"` | `"/a"` |
| `"//a"` | `"/a"` |
| `""`, `"./"`, `"a/.."` | `"."` |

The work is in an internal `path::_normalize_onto(String *out, Str path)`, which appends `path`'s components onto `out`, already normalized, with `..` removing `out`'s last component. `normalize` calls it on an empty `String`, and `fs::absolute` and `fs::canonical` call it on a directory they got from the system. One routine serves all three.

### `join` and `strip_prefix`

`join(out, part)` appends a `/` when `out` is non-empty and does not end in one, then `part`. An absolute `part` replaces `out`, as in Rust, C++ and Python. An empty `part` changes nothing. It does not normalize.

| `out` before | `part` | `out` after |
| --- | --- | --- |
| `"a"` | `"b"` | `"a/b"` |
| `"a/"` | `"b"` | `"a/b"` |
| `""` | `"b"` | `"b"` |
| `"a"` | `"/b"` | `"/b"` |
| `"a"` | `""` | `"a"` |

`strip_prefix(path, base)` compares the two component by component, ignoring empty and `.` components. It returns the rest of `path` after `base`, as a view, and true, or `""` and false when `base` is not a leading part of `path`. It does not resolve `..`: callers normalize or canonicalize both first. It replaces every use of C++'s `lexically_relative` in the compiler, all of which ask "is it under, and what is the rest".

| `path` | `base` | Result |
| --- | --- | --- |
| `"/a/b/c"` | `"/a/b"` | `("c", true)` |
| `"/a/b"` | `"/a/b/"` | `("", true)` |
| `"a/./b/c"` | `"a/b"` | `("c", true)` |
| `"/a/bc"` | `"/a/b"` | `("", false)` |
| `"a/b"` | `"/a"` | `("", false)`: one is absolute, the other is not |

### `io::Fd`: the descriptor plus one, with close, read and write

`io::Fd` is `struct Fd { int _plus_one; }`, so `{}` is no descriptor, as `Handle<T>`'s `_id` is its index plus one ([lib/std/pool.cove:43](lib/std/pool.cove#L43)), by rule 4. It has `from_raw`, `raw`, `close`, `read_bytes` and `write_bytes`, with the names and result rules of `File`'s methods of the same names (rule 7). Every method is `const`, since none changes the struct. `read_bytes` loops until `size` bytes or the end, and `write_bytes` until every byte, both retrying `EINTR`. `fs::read_file` and `fs::write_file` are built on them, and `std::os` will add what pipes need (`read_some`, `into_file`).[^fd-scope]

`Fd` lives in `std::io`, which holds descriptors' reads and writes; `fs::open` and `fs::make_temp_file` make one (rule 10). `std::fs` passes `Fd` on, as the type its API returns.

### One directory level: `fs::Dir`, its own walk

`fs::open_dir(path)` returns a `Dir`, a walk over one directory's entries, built on `opendir` and `readdir`. Its `bool next(Entry *out)` writes the next entry and returns true, then false after the last, the form [.agents/ssot/iteration.md](.agents/ssot/iteration.md) gives a walk whose elements have no address, as `BitSet`'s walk. A `Dir` is its own walk, as a `Slice` is, so it has no `iter()`. An `Entry` is a name, a `Str` valid until the next `next()` or `close()`, and a `Kind`. `next()` skips `.` and `..`. glibc's and musl's `opendir` open the directory with `O_CLOEXEC`, so the walk's descriptor keeps rule 6.[^opendir]

The kind comes from `readdir`'s `d_type`, with no `stat`. A file system that leaves `d_type` at `DT_UNKNOWN` gets one `fstatat` of that entry, relative to `dirfd(dir)`, not following links. An entry that is gone by then is skipped, since a moment later `readdir` would not list it.

`readdir`'s failure ends the walk: `next()` returns false and keeps the `Error`. `dir.close()` returns it, else `closedir`'s failure, else success. One check after the loop then covers the whole walk, as a `Builder` keeps its first failure.

There is no recursive walk in std. A caller recurses itself, with `path::join` on a `String` it truncates after each subdirectory. The guide shows the pattern.[^no-recursive-walk]

### Metadata: kind, size, device and inode

`fs::metadata(path)` returns a `Metadata`: `size`, `device`, `inode` and `kind`, from `fstatat` following links. `is_same_file` compares device and inode, as C++'s `equivalent` does. There is no `exists`: a caller tests the `Error` of `metadata`, `ENOENT` meaning absent, and the kind. There is no modification time.[^no-mtime]

`Kind`'s enumerators are `dirent.h`'s `DT_*` constants, so a `Dir` entry's kind is `d_type` as it is, and a `stat`'s is `IFTODT(info.st_mode)`, `dirent.h`'s own mapping from `st_mode` to `d_type`. The values in the table are glibc's on Linux, for the reader; the code names only the constants:

| `Kind` | Written as | Value on Linux |
| --- | --- | --- |
| `FIFO` | `DT_FIFO` | 1 |
| `CHAR_DEVICE` | `DT_CHR` | 2 |
| `DIRECTORY` | `DT_DIR` | 4 |
| `BLOCK_DEVICE` | `DT_BLK` | 6 |
| `REGULAR` | `DT_REG` | 8 |
| `SYMLINK` | `DT_LNK` | 10 |
| `SOCKET` | `DT_SOCK` | 12 |

### Whole files: `read_file` probes before it grows

`fs::read_file(path, alloc)` opens the file with `fs::open`, takes its size from `fstat`, reserves exactly that in a `String`, and fills it with `fd.read_bytes`. When the bytes fill the reservation exactly, one read of up to 32 bytes into a stack array tells whether the file ended. Only when it did not, the text grows. A regular file costs `open`, `fstat`, two `read`s and `close`, with one exact allocation. A file whose size `fstat` reports as 0, such as a pipe behind `/dev/fd/N`, starts in the `String`'s 22 inline bytes and grows by doubling.[^probe] A failure frees the block and returns an empty `String` (rule 8).

`fs::write_file(path, bytes)` opens with `io::WRITE`, writes every byte, and closes. It returns the write's failure, else the close's. It does not compare with the old contents: the compiler does that itself before writing.

### Directories: Rust's `create_dir_all`, and `remove_all` through descriptors

`create_dir_all(path)` tries `mkdir` on the whole path first, which succeeds in one call when the parent exists. On `ENOENT` it walks back one component at a time to the deepest one it can create or that exists, then forward, creating each. `EEXIST` counts as success only where the path is a directory. This is Rust's `create_dir_all`, as an iterative loop over the `PathBuffer`.[^create-dir-all]

| Call | Result |
| --- | --- |
| `create_dir_all("a/b/c")`, nothing exists | `a`, `a/b`, `a/b/c` made, success |
| the same again | success, one `mkdir` call |
| `create_dir_all("f/x")`, `f` a regular file | `ENOTDIR` |
| `create_dir_all("f")`, `f` a regular file | `EEXIST` |

`remove_all(path)` removes a file, a link or a whole tree, never following a link. It takes the top path's kind with `fstatat` and `AT_SYMLINK_NOFOLLOW`, then removes it by the internal `remove_at(dir, name, kind)`, which works relative to a directory's descriptor, as Rust's `remove_dir_all` does:[^remove-all]

- A `DIRECTORY` is opened with `openat(dir, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC)` and walked with `fdopendir` and `Dir::next`. Each entry is removed by `remove_at` relative to the open directory's descriptor, by its name alone. The directory is then closed and removed with `unlinkat(dir, name, AT_REMOVEDIR)`.
- Any other kind is removed with `unlinkat(dir, name, 0)`.
- When the `openat` fails with `ELOOP` or `ENOTDIR`, the entry was swapped for a link or a file after its kind was read. It is removed with `unlinkat(dir, name, 0)`, so a link is removed and what it points to is never entered.
- `ENOENT` from any of these calls, an entry already gone, is not a failure. The first other failure stops the removal and is returned.

| Tree under `t` | `remove_all("t")` |
| --- | --- |
| `t/a/b/file`, `t/c` | removes all of `t` |
| `t/link` → `o`, a directory outside `t` | removes `t/link` and `t`; `o` and its files stay |
| `t` swapped for a link to `o` after the top `fstatat` | `openat` fails with `ELOOP`; `unlinkat` removes the link `t`; `o` stays |

A level holds one open directory and a frame of a few words, and no path is built.

### Resolving paths: `current_dir`, `absolute`, `canonical`, `read_link`

- `current_dir(alloc)` is `getcwd` into a stack array of `io::PATH_BUFFER_SIZE` bytes, copied into a `String`. `set_current_dir(path)` is `chdir`.
- `absolute(path, alloc)` normalizes an absolute `path`. A relative one is appended onto the current directory by `path::_normalize_onto`, in one `String` reserved for both. It is lexical: `link/..` becomes the current directory, whatever `link` points to. The doc comment says so and points to `canonical` for the exact answer.
- `canonical(path, alloc)` is `realpath` when the whole path exists. When `realpath` reports `ENOENT`, it cuts the last component off and retries, until a leading part resolves. Then it appends the rest by `_normalize_onto`. Any other failure is returned. This is C++'s `weakly_canonical`, one function for both of the compiler's needs.[^weak]
- `read_link(path, alloc)` is `readlink` into a stack array; a target of 4,096 bytes or more, which `readlink` would cut short, is `ENAMETOOLONG`.

| `canonical(p)`, with `/w` the current directory, `/w/b` a link to `/x` | Result |
| --- | --- |
| `"b/f"`, `/x/f` exists | `"/x/f"` |
| `"b/new/../g"`, `/x/new` missing | `"/x/g"` |
| `"missing/a"`, nothing under `/w/missing` | `"/w/missing/a"` |

### Temporary files and directories

`make_temp_dir(prefix, alloc)` makes `<root>/<prefix>XXXXXX` with `mkdtemp` and returns its path. `make_temp_file(prefix, alloc)` makes one with `_mkostemp(…, O_CLOEXEC)` and returns the open `Fd` and its path. `<root>` is `TMPDIR` when it is set and not empty, else `/tmp`, as Go's `os.TempDir` does. A static helper builds the name in a `PathBuffer`, refusing a `prefix` with a null byte (`INVALID_PATH`) and a name of 4,096 bytes or more (`ENAMETOOLONG`). When the `String` cannot be allocated, the directory is removed, or the file closed and removed, and the `Error` is `OUT_OF_MEMORY`.[^tmpdir]

### Opening a descriptor: `fs::open(path, io::Mode)`

`fs::open(path, mode)` returns an `io::Fd`. It takes `io::Mode`, so a mode means what it means for `io::open_file`: the open flags of the `fopen` mode, as POSIX maps them, plus `O_CLOEXEC`, and files created with `0666` less the umask.

| `io::Mode` (and its `_BINARY` twin) | `open` flags, each with `O_CLOEXEC` |
| --- | --- |
| `READ` | `O_RDONLY` |
| `WRITE` | `O_WRONLY \| O_CREAT \| O_TRUNC` |
| `APPEND` | `O_WRONLY \| O_CREAT \| O_APPEND` |
| `READ_UPDATE` | `O_RDWR` |
| `WRITE_UPDATE` | `O_RDWR \| O_CREAT \| O_TRUNC` |
| `APPEND_UPDATE` | `O_RDWR \| O_CREAT \| O_APPEND` |

### Doc comments carry a `Cost:` section

Every function's doc comment, internal ones and `_mkostemp`'s included, has the sections of `docs/conventions.md` in order: the description, `Parameters:`, `Returns:`, then `Cost:`, a label line with one paragraph directly below it, then the notes and `See:`. Plan doc-cost-section makes the section required and `gen_api.py --doc-format` checks it. A cost that depends on the C library or the kernel names the call and says that they decide, as `fs::remove`'s does after that plan. `metadata`'s, in full:

```cove
/**
 * Reads a file's metadata, following symbolic links.
 *
 * Parameters:
 * - `path`: the file's path.
 *
 * Returns:
 * - `Metadata`: the file's size, device, inode and kind; zero on failure.
 * - `Error`: `to_c_path`'s failures, or errno's `Error` when `fstatat` fails, `ENOENT` for a path that does not
 *   exist; or success.
 *
 * Cost:
 * O(n) in `path`'s bytes, for `to_c_path`'s `memchr` and `memcpy`; then one `fstatat` system call, whose cost the
 * kernel decides.
 */
(Metadata, Error) metadata(Str path) {
```

`std::path`'s paragraphs state the passes over the text, such as "An `rfind_byte` over `path`, after the trailing `/` are trimmed." for `file_name`. `Dir::next`'s states one `readdir` call per entry, which reads many entries per `getdents64` system call, and one `fstatat` more for an entry whose `d_type` is `DT_UNKNOWN`.

### Benchmarks: three rows in `bench/compare`

Following principle 1, `make bench-compare` gets three rows, with `bench/compare/source/io_test.cove` as the precedent:

| Work | std | Contenders | Parity target |
| --- | --- | --- | --- |
| Read a 64 KiB file whole | `fs::read_file` | `std::fs::read` (Rust), `ifstream` and `rdbuf` (C++, the compiler's way today), `open`, `fstat`, `read` (C), `readFileAlloc` (Zig) | at or below Rust's time |
| List a directory of 1,000 files with their kinds | `fs::open_dir` and `next` | `read_dir` and `file_type` (Rust), `directory_iterator` (C++), `readdir` (C), `Dir.iterate` (Zig) | at C's `readdir` loop |
| Normalize 8 paths of the compiler's shapes | `path::normalize` | `lexically_normal` (C++), `fs.path.resolvePosix` (Zig) | at or below both |

Rust's and C's standard libraries have no lexical normalization, so the third row has no Rust or C contender.

---

## Public API

```cove
// lib/std/path.cove — module std::path
export { Error, Str, String };

inline bool is_absolute(Str path);
inline Str file_name(Str path);
Str parent(Str path);
inline Str stem(Str path);
inline Str extension(Str path);
inline Str without_extension(Str path);
(Str, bool) strip_prefix(Str path, Str base);
Error join(String *out, Str part);
(String, Error) normalize(Str path, const Allocator *alloc = nullptr);
Error _normalize_onto(String *out, Str path);    // internal: std::fs calls it
```

```cove
// lib/std/io.cove — added to module std::io
struct Fd {
    int _plus_one;    // the descriptor plus one; 0 for none
}

impl Fd {
    static inline Self from_raw(int raw);
    inline int raw() const;
    inline Error close() const;
    (size_t, Error) read_bytes(void *buffer, size_t size) const;
    [[discardable]] Error write_bytes(const void *data, size_t size) const;
}
```

```cove
// lib/std/fs.cove — module std::fs; remove and rename stay as they are
export { Error, Str, String, io::Fd };

enum Kind {
    FIFO = DT_FIFO,
    CHAR_DEVICE = DT_CHR,
    DIRECTORY = DT_DIR,
    BLOCK_DEVICE = DT_BLK,
    REGULAR = DT_REG,
    SYMLINK = DT_LNK,
    SOCKET = DT_SOCK,
}

struct Metadata {
    uint64_t size;
    uint64_t device;
    uint64_t inode;
    Kind kind;
}

impl Metadata {
    inline bool is_same_file(const Metadata *other) const;
}

struct Entry {
    Str name;
    Kind kind;
}

struct Dir {
    DIR *_dir;
    Error _error;
}

impl Dir {
    bool next(Entry *out);
    Error close() const;
}

(Metadata, Error) metadata(Str path);
(Dir, Error) open_dir(Str path);
(io::Fd, Error) open(Str path, io::Mode mode);
(String, Error) read_file(Str path, const Allocator *alloc = nullptr);
Error write_file(Str path, Str bytes);
Error create_dir(Str path);
Error create_dir_all(Str path);
Error remove_all(Str path);
(String, Error) current_dir(const Allocator *alloc = nullptr);
Error set_current_dir(Str path);
(String, Error) absolute(Str path, const Allocator *alloc = nullptr);
(String, Error) canonical(Str path, const Allocator *alloc = nullptr);
(String, Error) read_link(Str path, const Allocator *alloc = nullptr);
(String, Error) make_temp_dir(Str prefix, const Allocator *alloc = nullptr);
(io::Fd, String, Error) make_temp_file(Str prefix, const Allocator *alloc = nullptr);
```

Every function returning an `Error` is must-use, except `Fd::write_bytes`, which is `[[discardable]]` as `File::write_bytes` is (rule 7). Every `String` a failed function returns is empty and holds no block.

---

## Internal Structure

`fs.cove`'s private parts, in file order after the imports and exports:

```cove
// mkostemp, a GNU extension that _DEFAULT_SOURCE leaves hidden (see the plan's decision); it has a doc comment.
[[export("mkostemp")]] int _mkostemp(char *pattern, int flags);

static constexpr size_t PROBE_SIZE = 32;    // read_file's end-of-file probe, Rust's PROBE_SIZE

static (Metadata, Error) metadata_at(int dir, const char *name, int flags);    // metadata, Dir::next, remove_all
static Error remove_at(int dir, const char *name, Kind kind);                 // remove_all, recursive
static Str temp_root();                                                       // TMPDIR or "/tmp"
static (const char *, Error) temp_pattern(Str prefix, io::PathBuffer *name);   // "<root>/<prefix>XXXXXX"
```

`metadata_at` maps `fstatat`'s result to `(Kind)IFTODT(info.st_mode)`. `open_dir` calls `dirent::opendir` and wraps the `DIR *` in a `Dir`. `Dir::next`'s loop:

```cove
bool next(Entry *out) {
    while (!self._error.failed()) {
        errno = 0;
        struct dirent *entry = readdir(self._dir);

        if (entry == nullptr) {
            self._error = errno != 0 ? error::from_errno() : (Error){};

            return false;
        }

        // skip "." and ".."; take d_type; on DT_UNKNOWN, metadata_at(dirfd(self._dir), entry.d_name, AT_SYMLINK_NOFOLLOW),
        // skipping an entry gone (ENOENT) and keeping any other failure in _error
        // *out = (Entry){ name, kind }; return true;
    }

    return false;
}
```

The end, `errno` still 0, leaves `_error` a success, so the loop condition only stops a walk that failed.

`remove_at`, which tests `errno` directly after each call, before any other call can change it:

```cove
static Error remove_at(int dir, const char *name, Kind kind) {
    if (kind == DIRECTORY) {
        // O_NOFOLLOW: a directory swapped for a link since its kind was read is not entered (ELOOP or ENOTDIR),
        // and the unlinkat at the end removes the link instead.
        int fd = fcntl::openat(dir, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);

        if (fd >= 0) {
            // fdopendir; on failure keep from_errno(), close fd, return it.
            // Walk with a Dir over it; each entry: e = remove_at(fd, entry.name.data, entry.kind), the name being
            // d_name, which ends in a null byte; stop at the first failure.
            // Close the Dir (which closes fd); return the walk's failure, else the close's, else
            // unlinkat(dir, name, AT_REMOVEDIR), with ENOENT a success.
        }

        if (errno != ELOOP && errno != ENOTDIR) {
            return errno == ENOENT ? (Error){} : error::from_errno();
        }
    }

    return unistd::unlinkat(dir, name, 0) != 0 && errno != ENOENT ? error::from_errno() : (Error){};
}
```

`remove_all` calls `to_c_path`, then `metadata_at(AT_FDCWD, name, AT_SYMLINK_NOFOLLOW)`, returns success for `ENOENT` and the `Error` for any other failure, then returns `remove_at(AT_FDCWD, name, info.kind)`.

`path.cove`'s private helper is `static Str next_component(Str *rest)`: it drops leading `/`, takes the bytes up to the next `/`, skips a `.` component, and returns `""` at the end. `strip_prefix` and `_normalize_onto` walk with it. `file_name`, `parent` and the extension functions use a `static Str trim_end(Str path)` that drops trailing `/` but keeps a lone `"/"`.

`_normalize_onto(out, path)`: an absolute `path` first sets `out` to `"/"`. Then for each component `c`:

- `c` is `..`, and `out` is `""`, `".."` or ends in `"/.."`, and `out` is not absolute: append `..`;
- `c` is `..` and `out` is `"/"`: nothing;
- `c` is `..` otherwise: cut `out` before its last `/`, keeping `"/"` when that `/` is the first byte, and `""` when there is none;
- else: append `/` unless `out` is `""` or ends in `/`, then `c`.

`normalize` reserves `path.len` in a `String::make(alloc)`, calls `_normalize_onto`, and turns an empty result into `"."`.

---

## Ordered Implementation Steps

The worktree starts from a `main` that holds plans default-source and doc-cost-section. Build `make PROFILE=release` there first. Check: `grep -n DEFAULT_SOURCE_FLAG src/main.cpp` prints two lines, and `grep -n 'COST' tools/docs/gen_api.py` finds the constant.

1. **Raw headers.** Create `lib/std/posix/fcntl.cove` and `lib/std/posix/dirent.cove`, each a copy of [lib/std/posix/stat.cove](lib/std/posix/stat.cove)'s shape: license header, module doc comment with an `Example:` that compiles (an `open` with `O_RDONLY | O_CLOEXEC`; an `opendir` loop counting entries), `import c "fcntl.h";` and `export c "fcntl.h";` (likewise `dirent.h`), with the `// Importers get …` comment. Neither module declares a function, so neither has a `Cost:` section. Check: `cove check` of a file importing each, which uses `fcntl::O_CLOEXEC`, `fcntl::AT_FDCWD` and `dirent::DT_DIR`.

2. **`io::Fd`.** In [lib/std/io.cove](lib/std/io.cove), after `FileWriter`'s impl and before `open_file`, add `Fd` and its impl as Public API gives them. `close` calls `unistd::close(self.raw())`; `read_bytes` and `write_bytes` loop over `unistd::read` and `unistd::write`, retrying `EINTR`; `write_bytes` treats a `write` that returns 0 as a failure (`from_errno()` gives `UNKNOWN` when `errno` is 0); a `size` of 0 makes no call. Qualify the C calls with `unistd::`, since `Fd::close` and `std::io`'s own `write` hide C's. Each method's doc comment has its `Cost:`: `from_raw` and `raw` an add or a subtract; `close` one `close` system call; the two loops one system call per short read or write. Update the module doc comment's first sentence to name `Fd`. Check: `grep -n 'struct Fd' lib/std/io.cove` gives one line.

3. **`std::path`.** Create `lib/std/path.cove`: license header, module doc comment (description, a 12-line `Example:` that joins and normalizes, `See:` links to `https://covelang.org/std/path/` and `https://covelang.org/api/std/path/`), imports `std::error { Error }`, `std::string { Str, String }`, `std::mem { Allocator }`, `std::libc::stddef { size_t }`, a blank line, `export { Error, Str, String };` with its comment. Then `next_component`, `trim_end`, and the Public API functions in the order helpers-first. Every function's doc comment, the two static helpers' included, uses the sectioned layout with its `Cost:` section, such as "An `rfind_byte` over `path`, after the trailing `/` are trimmed." or "A pass over `path`, and one exact allocation past 22 bytes." `_normalize_onto`'s doc comment says that `out` must not view `path`'s bytes. Check: `python3 tools/docs/gen_api.py --doc-format build/release/cove std::path` reports nothing.

4. **Tests of `std::path` and `Fd`.** Create `tests/std/source/path_test.cove` with the Expected Behaviour rows for `std::path`, each table one `[[test]]` over an array of cases. Add the `Fd` cases to `tests/std/source/io_test.cove`. Check: `cove test --filter path_test` and `--filter io_test` in `tests/std` pass.

5. **`std::fs`: imports, metadata, `Dir`, `open`.** In [lib/std/fs.cove](lib/std/fs.cove): extend the imports (`std::string { Str, String }`, `std::mem { Allocator }`, `std::path`, `std::libc::errno`, `std::libc::stdlib`, `std::libc::string as cstring`, `std::posix::stat`, `std::posix::unistd`, `std::posix::fcntl`, `std::posix::dirent`, each renamed one with its comment), and the export line to `export { Error, Str, String, io::Fd };`. Add `Kind` with the enumerators of Public API (each enumerator's `//` comment says what the kind is), `Metadata`, `is_same_file`, `metadata_at`, `metadata`, `Entry`, `Dir`, `open_dir`, `Dir::next`, `Dir::close`, and `open` with its `static const int` table of 12 entries, each with `O_CLOEXEC`. C's `open` is `fcntl::open`, since `fs::open` hides it. Rewrite the module doc comment: what `std::fs` holds now, an example of `read_file` within 12 lines, the same `See:` links. Check: `grep -nE '02000000|-100\b|0x100' lib/std/fs.cove` finds nothing.

6. **`std::fs`: files, directories, resolution, temporaries.** Add, in this order: `read_file` (with `PROBE_SIZE`), `write_file`, `create_dir` (`mkdir` with mode `0777`, commented as "read, write and search for all, less the umask, as `mkdir(1)`"), `create_dir_all`, `remove_at`, `remove_all`, `current_dir`, `set_current_dir`, `absolute`, `canonical`, `read_link`, `_mkostemp` with its doc comment, `temp_root`, `temp_pattern`, `make_temp_dir`, `make_temp_file`. `_mkostemp`'s doc comment follows `memrchr`'s: "The C library's `mkostemp`: …", its parameters and result, `Cost:` "C's `mkostemp`, whose cost the C library and the kernel decide.", and the note "A GNU extension, which glibc and musl have and which `_DEFAULT_SOURCE` leaves hidden, so it is declared here, as `std::string::search::portable` declares `memrchr`." In `read_file`, the read-only descriptor's `close` is `(void)fd.close();` with the comment "a descriptor only read from loses nothing at close". Check: `gen_api.py --doc-format build/release/cove std::fs std::io` reports nothing; `grep -c '^\[\[export' lib/std/fs.cove` gives 1.

7. **Tests of `std::fs`.** Extend `tests/std/source/fs_test.cove` with the Expected Behaviour cases. Each test that touches the file system works in a directory from `fs::make_temp_dir("cove-fs-test-")`, removed with `defer (void)fs::remove_all(dir.as_str());` and a comment; a test that changes the current directory restores it with `defer`. Links are made with `unistd::symlink` and hard links with `unistd::link`, through `import std::posix::unistd;`. The test file may `import std::posix::fcntl;` for `fcntl::fcntl`, `F_GETFD` and `FD_CLOEXEC`. Check: `cove test --filter fs_test` in `tests/std`, then with `--release`.

8. **Documents.** As Documentation Impact lists, in one commit. Run `make api-docs` (with `PROFILE=release` for speed) after the last change under `lib/`. Create the empty files `docs/api/std/path.md`, `docs/api/std/posix/fcntl.md` and `docs/api/std/posix/dirent.md` before it: the generator refuses a `See:` link to a page that does not exist yet. Check: `python3 tools/docs/gen_api.py --check build/release/cove` and `make docs` pass.

9. **Records.** Update [.agents/ssot/paths-and-files.md](.agents/ssot/paths-and-files.md), [.agents/ssot/iteration.md](.agents/ssot/iteration.md), the index line in [.agents/ssot/README.md:36](.agents/ssot/README.md#L36), and `ROADMAP.md`, as Documentation Impact lists.

10. **Benchmarks.** Add `bench/compare/source/fs_test.cove` with three `[[bench]]` functions, the rows of the Benchmarks decision, shaped as [bench/compare/source/io_test.cove](bench/compare/source/io_test.cove). The std side makes the fixtures once per run in a directory from `fs::make_temp_dir("cove-bench-fs-")`: `file`, 65,536 bytes, and `list/` with 1,000 empty files named `f0000` to `f0999`. It passes the directory to the contenders through a new `const char *fs_dir;` field of `Inputs` (`bench/compare/source/foreign.h` and each language's mirror of it), and removes the directory at the end. The 8 paths of the third row are the same constant list on each side, of the compiler's shapes (`source/net/../lib/./x.cove`, `/usr/lib/cove/std/../std/io.cove`, …). Each contender is a function in `cxx/compare.cpp`, `rust/src/lib.rs` and `zig/compare.zig`, the C ones in the Cove file, as io_test's are. A same-answer test compares the byte, entry and length totals of every side. Run it alone, as Verification says.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Create | `lib/std/path.cove` |
| Create | `lib/std/posix/fcntl.cove` |
| Create | `lib/std/posix/dirent.cove` |
| Modify | `lib/std/fs.cove` |
| Modify | `lib/std/io.cove` |
| Create | `tests/std/source/path_test.cove` |
| Modify | `tests/std/source/fs_test.cove` |
| Modify | `tests/std/source/io_test.cove` |
| Create | `docs/std/path.md` |
| Modify | `docs/std/fs.md` |
| Modify | `docs/std/io.md` |
| Modify | `docs/std/posix.md` |
| Modify | `docs/std/README.md` |
| Modify | `mkdocs.yml` |
| Modify | `README.md` |
| Modify | `docs/rationale/the-standard-library.md` |
| Modify | `docs/rationale/files-and-paths.md` |
| Modify | `docs/from-c.md` |
| Modify | `docs/tour.md` |
| Modify | `docs/performance/results.md` |
| Create | `docs/api/std/path.md`, `docs/api/std/posix/fcntl.md`, `docs/api/std/posix/dirent.md` (by `make api-docs`) |
| Modify | `docs/api/std/fs.md`, `docs/api/std/io.md`, `docs/api/README.md` and any other page `make api-docs` rewrites |
| Modify | `.agents/ssot/paths-and-files.md` |
| Modify | `.agents/ssot/iteration.md` |
| Modify | `.agents/ssot/README.md` |
| Modify | `ROADMAP.md` |
| Create | `bench/compare/source/fs_test.cove` |
| Modify | `bench/compare/source/foreign.h`, `bench/compare/source/foreign.cove`, `bench/compare/cxx/compare.cpp`, `bench/compare/rust/src/lib.rs`, `bench/compare/zig/compare.zig` |

---

## Expected Behaviour

All are unit-testable in `tests/std`, on every target `make test` runs.

**`std::path`:** each row of the splitting, `normalize`, `join` and `strip_prefix` tables in Architecture Decisions, plus:

- `is_absolute("/a")` is true; `is_absolute("a")` and `is_absolute("")` are false.
- `normalize` of a 40-byte path with `mem::failing` returns an empty `String` and `OUT_OF_MEMORY`; `join` past 22 bytes onto a `String` over `mem::failing` returns `OUT_OF_MEMORY` and leaves it unchanged.

**`io::Fd`:**

- `(io::Fd){}.raw()` is -1; `io::Fd::from_raw(5).raw()` is 5; `from_raw(-1).raw()` is -1.
- Through a pipe (`unistd::pipe`, both ends wrapped by `from_raw`): `write_bytes` of `"abc"`, then `close()` of the write end, then `read_bytes` of 10 bytes gives 3, `"abc"` and success; `read_bytes` again gives 0 and success. Large reads and writes are `fs_test`'s, through `write_file` and `read_file`.
- `close()` of `{}` is `EBADF` in `error::ERRNO`.

**`std::fs`, each in a fresh temporary directory `d`:**

- `metadata` of a file written with 5 bytes: `REGULAR`, size 5. Of `d`: `DIRECTORY`. Of `d/missing`: `ENOENT`. Of a link to `d`: `DIRECTORY` (it follows).
- `is_same_file`: true for a file and a hard link to it (`unistd::link`), false for two files.
- `fs::open(p, io::WRITE)` gives a descriptor with `FD_CLOEXEC` set (`fcntl::fcntl(fd.raw(), F_GETFD)`); so does `make_temp_file`'s, and so does an open `Dir`'s (`dirent::dirfd(entries._dir)`), which checks the `opendir` decision on each target's C library. `fs::open` of a missing file with `io::READ` is `ENOENT`; `io::APPEND` adds after the old bytes; `io::WRITE` truncates.
- `write_file` then `read_file`: an empty file gives an empty `String`; 100,000 bytes come back equal. `read_file` of `d/missing` gives `ENOENT` and an empty `String`. `read_file` of a 100-byte file with `mem::failing` gives `OUT_OF_MEMORY`.
- `read_file("/dev/fd/<r>")` of a pipe's read end, after 3 bytes `"abc"` were written and the write end closed, gives `"abc"`: the path where `fstat`'s size is 0.
- `open_dir` of a directory holding `f` (file), `s/` (directory) and `l` (link to `s`): three entries, `.` and `..` absent, kinds `REGULAR`, `DIRECTORY`, `SYMLINK` (sorted by name for the check); `close()` succeeds. `open_dir` of `d/missing` is `ENOENT`; of `f` is `ENOTDIR`.
- `create_dir`: makes `d/x`; again is `EEXIST`. `create_dir_all`: the four rows of its table.
- `remove_all` of a tree `t/a/b/file`, `t/c`, and `t/link` pointing to an outside directory `o` holding `o/keep`: `t` is gone, `o/keep` remains. `remove_all` of a link to `o` removes the link only. `remove_all(d/missing)` succeeds. `remove_all` of a regular file removes it.
- `current_dir` after `set_current_dir(d)` equals `canonical(d)`. `set_current_dir(d/missing)` is `ENOENT`.
- `absolute("x/../y")`, with the current directory `d`, is `canonical(d)` + `"/y"`; `absolute("/a/./b")` is `"/a/b"`.
- `canonical`: the three rows of its table, built under `d`.
- `read_link` of a link made with `"target/x"` gives `"target/x"`; of a regular file, `EINVAL`.
- `make_temp_dir("cove-t-")`: the path starts with `temp_root()`'s text (`TMPDIR` or `/tmp`, read the same way in the test), then `/cove-t-`, and is a directory; `make_temp_file` likewise, a `REGULAR` file, its `Fd` open.
- A path holding a null byte is `INVALID_PATH` for `metadata`, `open_dir`, `open`, `read_file`, `create_dir_all`, `remove_all` and `canonical`; a `prefix` holding one is `INVALID_PATH` for `make_temp_dir`.

Manual only, by reading the code against the table of the `remove_all` decision: `Dir::next`'s `fstatat` fallback, which runs only on a file system that leaves `d_type` unknown, and `remove_at`'s `ELOOP` and `ENOTDIR` branch, which runs only when a directory is swapped for a link during the removal (Potential Challenges).

---

## Verification

1. **Size:** `git diff --numstat main -- lib/std` gives at most 1,800 added lines in all. `git diff -U0 main -- lib/std | grep '^+[^+]' | grep -v '^+\s*$' | grep -v '^+\s*//' | grep -v '^+\s*/\?\*' | wc -l` gives at most 680.
2. **Tests:** `cove test` in `tests/std` for `path_test`, `fs_test` and `io_test`, in debug and `--release`. Then `make test`, only through the guard, as the user's guarded-test-runs rule says, never beside another heavy run. It runs std's tests under UBSan and for AArch64 and RISC-V 64 under QEMU, where each header's own values are used. It compiles `docs/std/path.md`'s and `docs/std/fs.md`'s whole-file examples with the strict flags, every new `Example:` block, checks `docs/api/` with `gen_api.py --check`, and runs `tests/project/test_vscode.sh`, which finds a doc comment on every new declaration.
3. **Layouts:** `python3 tools/docs/gen_api.py --doc-format build/release/cove std::path std::fs std::io` prints nothing: every function has its `Cost:` section.
4. **Style:** `python3 tools/style_check.py` finds nothing in `lib/`.
5. **No hardcoded values:** `grep -c '^\[\[export' lib/std/fs.cove` gives 1 (`mkostemp`); `grep -nE '02000000|-100\b|0x100|>> 12' lib/std/fs.cove` finds nothing.
6. **Comparisons:** `flock … make bench-compare`, alone on a quiet machine. Its same-answer tests and `inputs_have_one_layout` pass. Only the three new rows of each flag set go into `docs/performance/results.md`, as printed; the rest of the page stays. Report any row that misses its parity target with the run's figures in the plan's Implementation Notes.
7. **Greps:** `grep -n 'std/path.md' mkdocs.yml docs/std/README.md` gives one line each. `grep -rn 'std::path' README.md docs/rationale/the-standard-library.md` gives one line each.

---

## Documentation Impact

- **`docs/std/path.md`** (new), shaped as [docs/std/fs.md](docs/std/fs.md): the back link, an intro (text only, no system call; `Str` in, views out; `join` and `normalize` write `String`s; what `import std::path;` passes on), a whole-file example `// object_path.cove` that turns `source/net/../lib/x.cove` into `build/obj/lib/x.o` with `normalize`, `strip_prefix`, `without_extension` and `join`, then the splitting table, the `normalize`, `join` and `strip_prefix` tables of this plan, and a line pointing to `fs::absolute` and `fs::canonical` for paths the system resolves.
- **`docs/std/fs.md`**: rewrite. Intro and passed-on names; the example `// count_sources.cove` below; sections "Whole files", "Descriptors" (`fs::open`, the mode table, `io::Fd`), "Metadata" (the `Kind` table; no `exists`, test `ENOENT`), "Directories" (`Dir`, the entry name's lifetime, `close()`'s `Error`; the `create_dir_all` table; `remove_all` never follows links, works through descriptors, and fails with `EMFILE` past the process's limit of open descriptors in depth), "Resolving paths" (`absolute` is lexical, the `canonical` table), "Temporary files and directories". Drop the last paragraph's "still to come".
- **`docs/std/io.md`**: a section "## Descriptors: Fd" before "## Paths": the zero value, `from_raw` and `raw`, who closes, the two methods' rules beside `File`'s, and that `fs::open` makes one.
- **`docs/std/posix.md`**: table rows `` | `std::posix::dirent` | `dirent.h` | `` and `` | `std::posix::fcntl` | `fcntl.h` | ``, in the table's alphabetical order. Nothing else: plan default-source already says that the headers declare POSIX.1-2008's names.
- **`docs/std/README.md`**: a module line after `std::fs`'s, "[`std::path`](path.md), paths as text: splitting, joining and normalizing, with no system call"; `std::fs`'s line becomes "the file system by path: metadata, directories, whole files, descriptors, temporary files, and removing and renaming"; the Walks bullet gets "`fs::Dir` is its own walk: `next(&entry)` writes each entry and returns true, then false, and `close()` gives a failure that ended it"; the Paths bullet gets rule 2's sentence on paths given back.
- **`mkdocs.yml`**: `- std/path.md` after `- std/fs.md` (line 165).
- **`README.md:97`**: `std::path` after `std::fs`.
- **`docs/rationale/the-standard-library.md:8`**: a `std::path` line.
- **`docs/rationale/files-and-paths.md`**: in **Why.**, a paragraph on `std::path` as text over `Str` and on whole files and the walk; in **Cost.**, `read_file`'s system calls and allocation, a `Dir` entry's cost (no `stat`), and `remove_all`'s `openat` and `fdopendir` per directory; in **Not chosen.**, the rejected options of this plan's footnotes `no-recursive-walk`, `free-functions`, `no-mtime`, `remove-all` and `mkostemp`.
- **`docs/from-c.md`**: rows after line 198 for an `opendir`/`readdir` loop (`fs::open_dir` and `next`), `stat` (`fs::metadata`), a `mkdir -p` loop (`fs::create_dir_all`), `realpath` (`fs::canonical`), and `fopen`, `fseek`, `ftell`, `fread` of a whole file (`fs::read_file`).
- **`docs/tour.md:575`**: after the `fs::remove` sentence, one sentence: "`fs::read_file(path)` reads a whole file into a `String`, and `std::path` splits and joins paths."
- **`docs/api/`**: by `make api-docs` only.
- **`.agents/ssot/paths-and-files.md`**: under Decisions, the user's decisions 5 and 6 above, with their date. Under Plan choices, a paragraph for this plan's choices (the decisions above, by name), with `remove_all` through descriptors and `mkostemp` declared in Cove as `_mkostemp` named. Under Known gaps, only the untested `d_type` fallback; the existing `io::temp_file` gap stays. Rule 3's "or a `Builder`" gets "(not built; plan std-path-and-fs)".
- **`.agents/ssot/iteration.md`**: a table row "directory | `fs::Dir`, its own walk, `bool next(Entry *out)` | none | names valid until the next step; built: plan std-path-and-fs".
- **`.agents/ssot/README.md:36`**: add "`std::path` text only; `fs::Dir` one level, `io::Fd`, whole files; POSIX names from the headers, `mkostemp` declared" to the Paths and files line.
- **`ROADMAP.md`**: the "Today std holds" list gets `std::path` and `std::fs`'s new contents, and `std::posix::fcntl` and `std::posix::dirent` beside the other `std::posix` modules; the tier 2 row for `std::fs`, `std::path` says what is built, with this plan's name; the ordered list's item on the operating system layer marks `std::path` and `std::fs` done.

`docs/std/fs.md`'s example, which step 8 checks with `make test`. It is a program, so its doc comment has no `Cost:` section:

```cove
// count_sources.cove
import std::fs;
import std::path;
import std::io;
import std::error;
import std::string { Str, String };
import std::types { size_t };

/**
 * Counts the `.cove` files under a directory, entering subdirectories but not links to them.
 *
 * Parameters:
 * - `dir`: the directory's path; entries are joined onto it, and it is restored before returning.
 * - `count`: the counter to add to.
 *
 * Returns:
 * - `fs::Error`: the first failure, or success.
 */
fs::Error count_sources(String *dir, size_t *count) {
    fs::Dir entries, fs::Error e = fs::open_dir(dir.as_str());

    if (e.failed()) {
        return e;
    }

    size_t len = dir.len();
    fs::Entry entry = {};

    while (!e.failed() && entries.next(&entry)) {
        if (entry.kind == fs::DIRECTORY && !entry.name.starts_with(".")) {
            e = path::join(dir, entry.name);

            if (!e.failed()) {
                e = count_sources(dir, count);
            }

            dir.set_len(len);
        } else if (entry.kind == fs::REGULAR && path::extension(entry.name).equals("cove")) {
            *count += 1;
        }
    }

    fs::Error closed = entries.close();

    return e.failed() ? e : closed;
}

int main(int argc, char **argv) {
    Str start = "source";

    if (argc > 1) {
        start = argv[1].to_str();
    }

    String dir, fs::Error e = String::from(start);
    defer dir.free();
    size_t count = 0;

    if (!e.failed()) {
        e = count_sources(&dir, &count);
    }

    if (e.failed()) {
        stderr.printf("count_sources: %s\n", error::message(e));

        return 1;
    }

    io::printf("%zu\n", count);

    return 0;
}
```

The implementer fixes any compile error in it with the smallest change (an import, a cast) and keeps its shape.

---

## Potential Challenges

- **The `d_type` fallback cannot run on tmpfs or ext4,** which always fill `d_type`. Keep the fallback in `metadata_at`, which `metadata` and `remove_all` also call, so only the `dirfd` argument is untested; record it as a known gap.
- **`remove_at`'s swap branch cannot run in a test** without a hook that swaps a directory for a link between `readdir` and `openat`. The branch is three lines, `O_NOFOLLOW` is the kernel's, and the `remove_all` decision's table gives each outcome; review it against that table.
- **`-Wcast-qual` and `const`:** `to_c_path` returns `const char *`. Functions that edit the copy use `name._bytes`, never a cast of the returned pointer.
- **`fs::open` hides C's `open`, and `Fd::close` hides C's `close`:** call `fcntl::open`, `fcntl::openat`, `unistd::close`, `unistd::read`, `unistd::write`, `unistd::unlink`, `unistd::unlinkat`, `unistd::rmdir` and `stat::mkdir` qualified.
- **Deep trees in `remove_all`:** each level holds one open directory, so a tree deeper than the process's limit of open descriptors (`RLIMIT_NOFILE`, 1,024 by default) fails with `EMFILE`, which `remove_all` returns. Say so in the doc comment.
- **QEMU runs:** `/dev/fd/N`, `fstatat` and `openat` go to the host kernel under QEMU's user mode, so the pipe, metadata and removal tests run there as natively. A test that fails only under QEMU is a finding to report, not to skip.
- **`readdir` while removing:** `remove_at` unlinks entries the walk has already returned, which POSIX allows; Rust's `remove_dir_all` does the same.
- **Line numbers after the earlier plans.** Plans default-source and doc-cost-section change `lib/std/io.cove`, `lib/std/fs.cove`'s doc comments and `docs/std/posix.md` before this plan runs. Find each place by its text, not by its line number.

---

## Critical Files

- [lib/std/fs.cove](lib/std/fs.cove): the precedent for every function by path, and for a `Cost:` paragraph that names the C library and the kernel once plan doc-cost-section has landed.
- [lib/std/io.cove](lib/std/io.cove): `to_c_path` (line 104), `Mode` (line 58), `open_file`'s table (line 404), `File::read_bytes` and `close` (lines 609 and 684), whose rules `Fd` follows.
- [lib/std/posix/stat.cove](lib/std/posix/stat.cove): the shape of the two new raw modules.
- [lib/std/string/search/portable.cove:230](lib/std/string/search/portable.cove#L230): `memrchr`'s Cove declaration of a GNU name, the precedent for `_mkostemp`.
- [lib/std/string.cove](lib/std/string.cove): `String::from` (line 469), `reserve` (line 556), `set_len` (line 594), `Str::rfind_byte` (line 224), `Str::slice` (line 160).
- [lib/std/pool.cove:43](lib/std/pool.cove#L43): the "plus one" field.
- [.agents/ssot/paths-and-files.md](.agents/ssot/paths-and-files.md): rules 1 to 10.
- [.agents/ssot/iteration.md](.agents/ssot/iteration.md), [.agents/ssot/std-internal-names.md](.agents/ssot/std-internal-names.md), [docs/conventions.md](docs/conventions.md) (Doc comments, with `Cost:`), [WRITING.md](WRITING.md).
- `plans/implemented/doc-cost-section.md` (or `plans/doc-cost-section.md` until it lands): what a `Cost:` paragraph says.
- [tests/std/source/fs_test.cove](tests/std/source/fs_test.cove), [tests/std/source/io_test.cove](tests/std/source/io_test.cove): the test shapes.
- [bench/compare/source/io_test.cove](bench/compare/source/io_test.cove): the benchmark precedent.

---

## Non-Goals

- **Processes, the environment, pipes, signals, `access(X_OK)` searches of `PATH`, `fexecve`:** plan std-os. `fs::open(path, io::READ)` covers the compiler's open before `fexecve`.
- **File locks (`flock`)** and **`statvfs`'s `noexec` test:** one use each in the compiler (`lock_build`, `run_build_dir`). The port calls them through `import c` with `fd.raw()` until a second user appears.
- **Modification times:** see the footnote `no-mtime`.
- **Copying files, permissions, hard and symbolic link creation:** the compiler does none of them. A program makes links with `unistd::symlink` and `unistd::link`, as the tests do.
- **A recursive walk, `exists`, `is_file`, `is_dir`:** see the footnote `no-recursive-walk` and the Metadata decision.
- **Atomic writes (a temporary file and `rename`):** the compiler writes in place today; `write_file` keeps that meaning.
- **`Builder` as a join target,** and a `components()` walk: the footnote `no-builder`.
- **Hover text for `fcntl.h`'s and `dirent.h`'s names:** plan posix-hover-docs writes Cove's text for four other `std::posix` modules; the two new ones show glibc's header comments until a plan of that kind covers them.
- **Systems other than Linux:** every name is now the header's, so the code builds wherever the headers declare them; `io::PATH_BUFFER_SIZE` stays Linux's 4,096, as [.agents/ssot/paths-and-files.md](.agents/ssot/paths-and-files.md) says.

---

## Addendum: The compiler's uses

`grep -rn 'std::filesystem\|fs::' src/` gives 144 lines. Grouped, with the counts of the C++ calls and what replaces them:

| C++ use | Count | Where | Replaced by |
| --- | --- | --- | --- |
| `path / x` joins | most of 88 `fs::path` | everywhere | `path::join` |
| `parent_path`, `filename`, `stem`, `extension`, `replace_extension` | 9, 8, 3, 3, 4 | main, module_graph, cc, init, project, extract | `path::parent`, `file_name`, `stem`, `extension`, `without_extension` (and `join` for a new suffix) |
| `lexically_normal` | 13 | main, module_graph, init | `path::normalize`, or `fs::absolute`, which normalizes |
| `lexically_relative`, then a test for `..` | 8 | test_runner, module_graph, c_headers, extract | `path::strip_prefix` |
| iterating a path's components | 2 | module_graph `add_candidate`, `*rel.begin()` | `strip_prefix`, or `Str::cut` on a relative path |
| `is_absolute` | 1 | main | `path::is_absolute` |
| `absolute` | 7 | main, init, module_graph, watch | `fs::absolute` |
| `weakly_canonical`, `canonical` | 8, 3 | source, query, tests, extract, c_headers, module_graph, test_runner | `fs::canonical` |
| `current_path()`, `current_path(p)` | 5, 3 | main, project, watch | `fs::current_dir`, `fs::set_current_dir` |
| `read_symlink("/proc/self/exe")` | 1 | module_graph `library_dirs` | `fs::read_link` |
| `exists`, `is_regular_file`, `is_directory` | 4, 3, 1 | cc, init, project, source, main | `fs::metadata`'s `Error` and `kind` |
| `file_size` | 3 | source `too_large`, test_runner `kill_overdue` | `Metadata::size` |
| `equivalent`, `stat`'s `st_dev` and `st_ino` | 2, 1 | main, extract, test_runner | `Metadata::is_same_file`, `device`, `inode` |
| `directory_iterator` | 1 | module_graph `unknown_target_file` | `fs::open_dir` |
| `recursive_directory_iterator`, with link following, permission skipping, `disable_recursion_pending`, `depth` | 4 | watch, test_runner, module_graph | `fs::Dir` and the caller's recursion; entries' `kind`, `metadata` on a `SYMLINK` entry to follow it |
| `create_directories`, `create_directory` | 8, 1 | main, cc, c_probe, test_runner, init, emit_c, c_headers | `fs::create_dir_all`, `fs::create_dir` |
| `remove`, `unlink` | 8, 1 | cc, emit_c, test_runner | `fs::remove` |
| `remove_all` | 3 | main, cc | `fs::remove_all` |
| `temp_directory_path` with `mkdtemp`, with `mkostemp` | 1, 1 | main `make_temp_build_dir`, cc `make_temp_file` | `fs::make_temp_dir`, `fs::make_temp_file` |
| `ifstream` and `rdbuf`, `ofstream` | 1, 1 | source `read_file`, `write_file`, which every source, cache, record and list read goes through | `fs::read_file`, `fs::write_file` |
| `open` with `O_CLOEXEC` | 3 | cc `open_output`, test_runner `lock_build`, cc `exec_program` | `fs::open` with `io::WRITE`, `io::APPEND_UPDATE`, `io::READ` |
| `flock`, `statvfs`, `access`, `fexecve` | 1, 1, 2, 1 | test_runner, main, cc | not here (Non-Goals) |

No code compares modification times. `--watch` compares each file's content digest ([src/project/watch.cpp:48](src/project/watch.cpp#L48)), and incremental builds compare the digests in `.sum` records ([src/backend/cc.cpp:221](src/backend/cc.cpp#L221)). `write_file` leaves an unchanged file alone only so that other tools see no new time.

---

## Notes

[^bytes]: The alternative, a second 4 KiB `char` array and a `memcpy` from the pointer `to_c_path` returns, costs another page of stack and a copy, and a cast to drop `const` fails `-Wcast-qual`. The internal-names rule lets one std module use another's `_` names ([.agents/ssot/std-internal-names.md](.agents/ssot/std-internal-names.md)), as `std::string` calls `list::_grow`.

[^headers]: Checked while revising the plan: `clang-20 -std=c2x -D_DEFAULT_SOURCE -pedantic-errors -Wall -Wextra` against glibc 2.39 declares every name of the table, `st_mtim` and `lstat` too, and the main tree's `cove` with `--cflag -D_DEFAULT_SOURCE` built and ran a Cove file that uses `fstatat` with `AT_FDCWD` and `AT_SYMLINK_NOFOLLOW`, an enum whose enumerators are `DT_FIFO`, `DT_DIR` and `DT_REG`, `(Kind)IFTODT(info.st_mode)`, `openat` with `O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC`, `fdopendir`, `dirfd` and `unlinkat`. The plan's first design declared `fstatat`, `dirfd`, `realpath`, `readlink` and `mkdtemp` in Cove and hardcoded `O_CLOEXEC`, `AT_FDCWD`, `AT_SYMLINK_NOFOLLOW` and the `DT_*` values as Linux's; the user's decision to pass `-D_DEFAULT_SOURCE` and use the real headers replaced it. `fs` reaches each header through its `std::posix` module, not its own `import c`, so a program finds the same names under the same module, and the raw C names stay out of the facade, by ROADMAP.md's principle 3.

[^mkostemp]: Under `-D_DEFAULT_SOURCE`, glibc 2.39's `stdlib.h` declares `mkostemp` only inside `#ifdef __USE_GNU`; clang 20 reports it undeclared, and accepts the Cove declaration beside `stdlib.h`'s own under `-D_GNU_SOURCE` too, as a compatible redeclaration. glibc and musl have the function. The race of `mkstemp` then `fcntl(F_SETFD)`: a thread that calls `fork` and `exec` between the two calls gives its child the open temporary file. The C++ compiler starts no threads today, so it would not meet the race, but std is a library for any program, and rule 6 promises every descriptor close-on-exec from the moment it exists. The second call would also cost a system call. A loop of `open(O_CREAT | O_EXCL | O_CLOEXEC)` over random names was also not chosen: it needs a source of random names and a retry loop, about 15 more lines, to replace one C library call.

[^opendir]: glibc 2.39's `opendir` opens with `O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_DIRECTORY` (seen with `strace`), and musl's with `O_RDONLY | O_DIRECTORY | O_CLOEXEC`. POSIX does not require it. `openat` with `O_CLOEXEC` and `fdopendir` would keep rule 6 by POSIX alone, but glibc's `fdopendir` adds two system calls to `opendir`'s, `fcntl(F_GETFL)` and `fcntl(F_SETFD)`, to every listing, the second only to set what the `openat` already set. `remove_all` pays them, since it needs `O_NOFOLLOW`; `open_dir` does not.

[^free-functions]: The conventions say a function whose first parameter is the type it works on is a method of that type. As `Str` methods, `parent` and `extension` would appear on every string in completion wherever `std::path` is imported, and a path is only one use of a `Str`. Rust and C++ have path types; rule 3 rejected one for Cove, so the module prefix carries the meaning: `path::parent(p)`.

[^no-builder]: The compiler always joins into an owned path; a `Builder` form would double `join`'s API for no use. A caller with a fixed buffer can build with a `Builder` and `append` directly. A public `components()` walk was also left out: `strip_prefix` and `normalize` walk internally, and the compiler's one other component loop runs on a relative path a walk gave it, which `Str::cut` splits.

[^extension-rule]: Python's `PurePath.suffix` gives the same answers: `".bashrc"` and `"a."` have none, so `"a."`'s stem keeps its dot. Rust gives `"a."` an empty extension and the stem `"a"`, which makes `extension` empty for two different names. One rule also covers `"."` and `".."`, whose dot is first or last.

[^clean]: Go's `path.Clean`, after Rob Pike's "Lexical File Names in Plan 9": the four rules are applied iteratively in one pass. C++'s `lexically_normal` differs only in keeping a trailing `/` (`"a/b/"` stays) and giving `""` for `""`; Zig's `resolvePosix` also makes the path absolute. Go's is the simplest set, and its output is what the compiler's uses compare against.

[^fd-scope]: The compiler reads and writes through descriptors only inside `read_file` and `write_file`; its other descriptors go to child processes, std-os's work. Rule 7 fixes these two methods' meaning. `const` follows the conventions' rule for methods that only read their receiver; closing changes the process, not the struct.

[^no-recursive-walk]: A recursive walk, as C++'s `recursive_directory_iterator`, needs options for the compiler's four walks: following links in two, skipping unreadable directories in two, pruning dot-directories in three, pruning names that cannot be module segments in one, loop detection by canonical path in two, and the depth in one. With one level in std, each policy is an `if` in the caller's recursion, where the compiler's code already states it, and std holds no options. `remove_all` is the one walk std needs, and it recurses over `Dir` the same way.

[^no-mtime]: The compiler compares content digests, never times (Addendum). Under `-D_DEFAULT_SOURCE`, `struct stat`'s `st_mtim` is visible, so a modification time in nanoseconds would cost one field and a conversion. It is left out because nothing in the port reads it, and because `std::time` has no wall-clock type yet to give it a meaning; a later plan, with calendar time, can add a field to `Metadata`.

[^probe]: Rust's `std::fs::read` does the same: an exact reservation from the size, then a 32-byte probe into a stack buffer before growing, so a regular file is read with one allocation and no doubling. Reserving `size + 1` instead would make every `String` one byte larger than its text and still needs the extra `read`.

[^create-dir-all]: The compiler's calls create `build/obj` and the like, whose parents nearly always exist, so trying the whole path first saves a `mkdir` per component. A forward loop from the first component is shorter by a few lines but costs every call one system call per component.

[^remove-all]: Rust's `remove_dir_all` removes through descriptors (`openat`, `unlinkat`, `O_NOFOLLOW`), since CVE-2022-21658: a removal by path, which builds each child's path and calls `unlink` and `rmdir` on it, follows a link that replaces a directory between the check of its kind and the removal of its contents, and so removes files outside the tree. The compiler removes only directories it made itself, under `mkdtemp`'s mode `0700` or in its own build directory, but std is a library for any program. The descriptor form costs, per directory, an `openat` and glibc's `fdopendir`'s `fstat` and two `fcntl` calls, against `opendir`'s `openat` and `fstat`. It builds no path, so it needs no `PathBuffer` per level and has no path-length limit on depth.

[^weak]: The compiler canonicalizes paths that may not exist yet, an editor's unsaved file or an output path, with `weakly_canonical` (8 uses), and paths a walk just returned with `canonical` (3 uses), which exist, so the weak form gives the same answer there. A caller that must know the file exists asks `metadata`. Only `ENOENT` makes it cut and retry; `ENOTDIR`, `EACCES` and `ELOOP` are returned, so the result never hides a resolution failure.

[^tmpdir]: Reading `TMPDIR` is a read of the environment, std-os's area, but `fs` needs it only here, through C's `getenv`, and the temporary functions are `fs`'s. C++'s `temp_directory_path` also reads `TMP`, `TEMP` and `TEMPDIR`; POSIX names only `TMPDIR`.

---

## Implementation Notes

- **Stale Non-Goals line dropped** (the orchestrator's instruction): the line saying std-os adds `fd.into_file(mode)`, `file.fd()`, `read_some` and `read_exact` on `Fd` "when pipes need them" was removed, since plan std-os has no pipes. Rule 5's and 7's names stay unbuilt with no plan that builds them. The sentence in the `io::Fd` decision that "`std::os` will add what pipes need" is stale for the same reason and is left as history.
- **`trim_end` is `_trim_end`, exported and `inline`**, not `static`: `file_name`, `stem`, `extension` and `without_extension` are exported `inline` functions, whose copies in the header may not call a `static` function (spec 7.5). It follows `FileWriter::_flush_and_write`, an `_` name that inline methods call. `next_component` stays `static`, as only `parent`, `strip_prefix` and `_normalize_onto`, none inline, call it.
- **Helpers the plan did not list,** each a `static` sub-function by the conventions' size rule: `read_rest` (the reading loop of `read_file`), `ensure_dir` (a `mkdir` that accepts an existing directory, for `create_dir_all`), `parent_end` (cutting a path's last component, shared by `create_dir_all` and `canonical`), and `normalized_under` (one exact `String` of a system's directory and a relative rest, shared by `absolute` and `canonical`).
- **`temp_pattern` returns `(char *, Error)`,** not `(const char *, Error)`: `mkdtemp` and `mkostemp` rewrite the pattern, and a `const` result would need a cast that `-Wcast-qual` rejects.
- **`Fd::write_bytes` returns `error::UNKNOWN` in `error::STD` directly** for a `write` that returns 0, rather than `from_errno()`, which would read a stale `errno` left by an earlier call, since no call sets it to 0. The result is the one the plan meant, without changing `errno`.
- **`canonical`'s buffer is `PATH_MAX` bytes,** from `limits.h` through `std::libc::limits`, `realpath`'s own contract. `io::PATH_BUFFER_SIZE` stays 4,096, as the plan's Non-Goals say; the default-source audit's suggestion to define it as `PATH_MAX` was not taken, since the documents state 4,096 as Linux's limit and macOS's would differ anyway (paths-and-files.md). `canonical` strips the leading `/` of the unresolved rest before appending it, so the rest stays relative to what `realpath` resolved; `canonical("")` is `ENOENT`, as `realpath("")` is and nothing is left to cut.
- **`Dir::close` on a zero `Dir`** passes null to `closedir`: glibc's checks for null and fails with `EINVAL`, while musl's would read through it. The doc comment says the walk is `open_dir`'s and its owner closes it once, as for a `File`.
- **`foreign.cove` needed no change,** though the plan lists it: it imports `foreign.h` whole, so the new `fs_dir` field and contenders reach the benchmarks through the header alone.
- **`read_file` costs two `read`s for every non-empty regular file,** as the documents say, also one of under 22 bytes: `Fd::read_bytes` reads until its buffer is full or a `read` returns 0, so a short file's first `read` is followed by the one that sees the end. Only an empty file costs one. The audit's advisory that a small file costs one was checked against the code and not taken.
- **`remove_all` trims the path's trailing `/`** (audit round 1) before `fstatat` and `openat`: Linux resolves a link named with a trailing `/` despite `AT_SYMLINK_NOFOLLOW` and `O_NOFOLLOW`, so `remove_all("l/")` would empty the link's target. The invariant is that the top path names the entry itself; the children are named by `d_name`, which has no `/`. Every trailing `/` was at first dropped, so `remove_all("f/")` of a regular file removed it, as Go's `os.RemoveAll` does (audit round 2). User decision 2026-12-15: a path ending in `/` gives `ENOTDIR` unless it names a directory, as C's calls and Rust's `remove_dir_all` do. `remove_all` still drops the `/`s before `fstatat` and `openat`, keeps the fact that there were some, and requires `fstatat`'s kind, which does not follow a link, to be a directory; a missing path ending in `/` still succeeds. The decision's comparison holds for a file; for a link to a directory C's calls and Rust's `remove_dir_all` follow the link, Rust's emptying the target before its last `unlinkat` fails, which the doc comment, the guide and the ssot say. A directory swapped for a file or a link between the `fstatat` and `remove_at`'s `openat` is still unlinked by `remove_at`'s fallback; no link is followed, so it is recorded as a known gap rather than given a parameter. The removal test checks that a link to a directory, a regular file, a link to that file and a dangling link, each given with a trailing `/`, fail with `ENOTDIR` and stay, with the link's target's file, that a directory given so is removed, and that a missing path given so succeeds.
- **`remove_all` refuses a last component `.` or `..` with `EINVAL`** (audit round 3, FOUND LATER): the kernel resolves every component before it, links included, so `remove_all("l/.")` emptied the link's target before its last `unlinkat` failed, and `remove_all("p/q/..")` emptied `p` and reported success. The check comes before any system call, through `path::file_name`. Go's `os.RemoveAll` refuses a last `.` and GNU `rm` refuses both; refusing `..` goes past Go, which removes the tree. User decision 2026-12-15: `remove_all` refuses a last `..` as it refuses a last `.`, with `EINVAL`, since removing through `..` removes the path's parent, which the caller did not name, and GNU `rm` refuses it; it does not refuse `/`. The removal test checks both and that the link's target keeps its file.
- **A temporary name gets one `/` between the root and the prefix** (audit round 1): `TMPDIR=/tmp/` gave `/tmp//cove-t-…`, which is the same file but not what `path::join` makes. `temp_pattern` writes the `/` only when the root does not end in one, as `path::join` and Go's `os.MkdirTemp` do. A new test sets `TMPDIR` to a directory ending in `/`, which it need not restore since each test runs in a process of its own, and checks the name's length, and checks that `make_temp_dir` and `make_temp_file` with `mem::failing` return `OUT_OF_MEMORY` and leave the directory empty, and that a prefix of 4,096 bytes gives `ENAMETOOLONG`.
- **Benchmarks against Zig 0.17.1:** `fs.path.resolvePosix` is `std.fs.path.resolveAllocPosix` there, and it no longer makes a relative path absolute (the footnote `clean` says it did), so its results equal std's and C++'s for the eight paths, none of which ends in `/` or is empty, where `lexically_normal` differs. `readFileAlloc` is `std.Io.Dir.readFileAlloc` with an `Io`, as the io contenders take theirs. The Rust contender keeps `&entry` rather than the name, since `file_name()` allocates. Zig is not on `PATH` here; `ZIG=/opt/zig/build/stage3/bin/zig` gives 0.17.1.
- **Benchmark results** (one `make bench-compare` run, ns per iteration, std against the contender): `read_file` meets its target, at or below Rust's `std::fs::read` (ratios 1.04, 1.02 and 1.01 at the default flags; 1.02 at `x86-64-v3`). `fs::Dir` is at C's `readdir` loop within the run's spread (0.978, 1.00 and 0.978; 0.98, 0.995 and 0.98 at `x86-64-v3`, each ±0.5 to 3.7 %). **`path::normalize` misses its target against Zig's `resolveAllocPosix`** at the default flags: 392.57 ns against 293.40 (ratio 0.747; 0.765 at `-O3`, 0.738 with clang 22), and at `x86-64-v3` 388.36 against 366.68 (0.944; 1.05 at `-O3`, 1.02 with clang 22). It is 6 to 6.5 times faster than C++'s `lexically_normal`. Both sides allocate each result with `malloc`, so the gap is in the scan; not investigated here, a candidate for a later look at `next_component`'s byte search.
- **Test-first:** each test was written from the plan's tables and Expected Behaviour before the code it checks was compiled, then run; all passed at their first run. To see that they fail for their own reason, two mutations were run once and reverted: `extension` without its first-byte rule failed the splitting table at `.bashrc`, and `read_file` that stops after a probe that found bytes failed the pipe test, which gained a 100-byte case for it, past the inline bytes and the probe. `remove_at`'s swap branch and `Dir::next`'s `DT_UNKNOWN` fallback are verified by reading only, as Expected Behaviour says, and recorded as a known gap.
- **User decision 2026-12-16: `docs/performance.md`'s opening sentence lists every work `make bench-compare` measures,** so it gains this plan's three: reading a file whole, listing a directory and normalizing paths, after writing lines to a file. Only that sentence changes, so a later branch that adds works to it conflicts only there, resolved to that branch's text.
- **User decision 2026-12-16, "Make it exact too": `normalized_under` reserves `dir`'s length, `rest`'s length and a `/` only when `rest` is not empty and `dir` is not `"/"`,** where it reserved the `/` always, one byte more than is written for an empty `rest` (`fs::absolute` of `""`, `fs::canonical` of a path that exists) and after the root's own `/`; the rule is the one the user chose for `path::_normalize_onto` on a later branch. `dir` comes from `getcwd` or `realpath`, absolute and with no trailing `/` except as `"/"`, so `dir.equals("/")` is the whole test. The reserve itself stays: `_normalize_onto` does not reserve on this branch, so without it `append(dir)` and the joins after it would allocate more than once, against the Cost line's one allocation. That line now states the count exactly. A new test, `normalized_under_reserves_no_slash_it_does_not_write`, through `mem::failing`, normalizes `""` under the 22-byte `"/abcdefghijklmnopqrstu"`, its inline bytes full, and the 21 bytes `"abcdefghijklmnopqrstu"` under `"/"`: both succeed with the 22-byte path; the old reserve fails the first with `OUT_OF_MEMORY`, and a reserve that counts the `/` for any non-empty `rest` fails the second (each mutation run once and reverted). `cove test --filter fs_test` passes 18 of 18 and `--filter path_test` 7 of 7 in `tests/std`, debug and `--release --cflag -UNDEBUG`; `make PROFILE=release api-docs` moved `fs.md`'s links, and `gen_api.py --check`, `--doc-format std::fs std::path` and `style_check.py` find nothing. The audit round found the Cost lines of `absolute` and `canonical`, "one exact allocation past 22 bytes", inexact on the same point, since the block is sized to the most the result can take, not to the result (`absolute(".")` reserves 2 bytes it does not write): both now name that bound and when it allocates, and `normalized_under`'s names `_normalize_onto`'s cost over `rest` rather than a pass.
