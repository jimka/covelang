# std::fs

[The standard library](README.md)

`std::fs` is operations on the file system by path: metadata, directories, whole files, descriptors, temporary files,
and removing and renaming. A path is a `Str`, passed to C as [std::io's Paths](io.md#paths) describes: copied with a
null byte into a buffer on the function's stack, refused with `ENAMETOOLONG` at 4,096 bytes or more and with
`error::INVALID_PATH` when it holds a null byte. A path `std::fs` gives back is a `String` from the allocator the caller
passes, null meaning the heap, or a view whose lifetime the function states. Every function but `exists` returns its
values, then an `Error` from [std::error](error.md), which the caller must use.

`import std::fs;` gives the functions and types as `fs::name`, and passes on `Error`, `Str`, `String` and `io::Fd`, the
types they take and return, as `fs::Error`, `fs::Str`, `fs::String` and `fs::Fd`. [std::path](path.md) splits and joins
the paths themselves, with no system call.

[The `std::fs` reference](../api/std/fs.md) gives each function with the C function it calls and its cost.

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
        } else if (entry.kind == fs::REGULAR && path::extension(entry.name) == "cove") {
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

## Whole files

`fs::read_file(path)` reads a whole file into a new `String`, and `fs::write_file(path, bytes)` creates or truncates a
file, writes every byte and closes it, returning the write's failure, else the close's. `read_file` takes the size
from `fstat`, reserves exactly that, and fills it; one more read of up to 32 bytes into a stack array then tells
whether the file ended, as Rust's `std::fs::read` does. A regular file so costs `open`, `fstat`, two `read`s and
`close`, with one allocation of its exact size, and none for a file of up to 22 bytes. A file whose size the system
does not report, such as a pipe behind `/dev/fd/N`, grows its `String` by doubling. A failure frees the block and
returns an empty `String`.

`write_file` takes an `io::Mode` last, `io::WRITE` by default: `fs::write_file(path, bytes, io::WRITE_NEW)` fails with
`EEXIST` if the path exists.

## Descriptors

`fs::open(path, mode)` opens a file as an [`io::Fd`](io.md#descriptors-fd), which the caller closes with `close()`.
It takes the same `io::Mode` as `io::open_file`, so a mode means the same thing: the `open` flags of its `fopen` mode,
as POSIX maps them, each with `O_CLOEXEC`, and a file it creates gets `0666` less the umask. A `_BINARY` mode is its
twin.

| `io::Mode` | `open` flags, each with `O_CLOEXEC` |
| --- | --- |
| `READ` | `O_RDONLY` |
| `WRITE` | `O_WRONLY \| O_CREAT \| O_TRUNC` |
| `WRITE_NEW` | `O_WRONLY \| O_CREAT \| O_EXCL \| O_TRUNC` |
| `APPEND` | `O_WRONLY \| O_CREAT \| O_APPEND` |
| `READ_UPDATE` | `O_RDWR` |
| `WRITE_UPDATE` | `O_RDWR \| O_CREAT \| O_TRUNC` |
| `WRITE_NEW_UPDATE` | `O_RDWR \| O_CREAT \| O_EXCL \| O_TRUNC` |
| `APPEND_UPDATE` | `O_RDWR \| O_CREAT \| O_APPEND` |

## Metadata

`fs::metadata(path)` reads a file's `size`, `device`, `inode` and `kind`, following symbolic links. `a.is_same_file(&b)`
compares the device and the inode, so a hard link and its file are the same file. The kind tells a file from a
directory. A `Kind`'s values are `dirent.h`'s, so a directory entry's kind is the system's own:

| `Kind` | `dirent.h` | The file |
| --- | --- | --- |
| `fs::REGULAR` | `DT_REG` | a regular file |
| `fs::DIRECTORY` | `DT_DIR` | a directory |
| `fs::SYMLINK` | `DT_LNK` | a symbolic link, from a walk or `remove_all`, which do not follow it |
| `fs::FIFO` | `DT_FIFO` | a named pipe |
| `fs::CHAR_DEVICE` | `DT_CHR` | a character device, such as a terminal |
| `fs::BLOCK_DEVICE` | `DT_BLK` | a block device, such as a disk |
| `fs::SOCKET` | `DT_SOCK` | a socket |

`fs::exists(path)` answers only whether something is there, as a `bool`, following links too. It is also false when it
cannot find out, as in a directory that the process may not enter. `fs::metadata` gives the reason, as its `Error`.
A missing file is `ENOENT`, which `e.is_not_found()` tests. A path that goes through a file is `ENOTDIR`, and a
directory that the process may not enter gives `EACCES`. The file can come or go right after the answer, so open a file
and handle the `Error` rather than ask first.

## Directories

`fs::open_dir(path)` returns a `Dir`, a walk over one directory's entries, which is its own walk: `entries.next(&entry)`
writes each entry and returns true, then false after the last. `.` and `..` are left out, and the order is the
system's. An `Entry` holds the entry's `name`, a view valid until the next `next()` or `close()`, and its `kind`, which
the system's listing gives, with no `stat`; a link is `SYMLINK`, not followed. A failure of the walk ends it, and
`close()` returns it, else the close's failure, so one check after the loop covers the whole walk. There is no
recursive walk: a program recurses itself, with `path::join` on a `String` it cuts back after each subdirectory, as
the example above does.

`entries.metadata(&entry)` reads the metadata of the entry that `next` wrote last, such as its size, without building
its path. It follows a symbolic link, as `fs::metadata` does, where `entry.kind` does not. Its failure is its own: the
walk goes on, and `close()` does not return it.

`fs::create_dir(path)` makes one directory, `EEXIST` when the path exists. `fs::create_dir_all(path)` makes every
missing part, as `mkdir -p` and Rust's `create_dir_all` do: it tries the whole path first, which succeeds in one call
when the parent exists.

| Call | Result |
| --- | --- |
| `create_dir_all("a/b/c")`, nothing exists | `a`, `a/b`, `a/b/c` made, success |
| the same again | success |
| `create_dir_all("f/x")`, `f` a regular file | `ENOTDIR` |
| `create_dir_all("f")`, `f` a regular file | `EEXIST` |

`fs::remove_all(path)` removes a file, a link or a whole tree, and succeeds when the path does not exist. It never
follows a link: a link in the tree is removed, and what it points to stays. It works through each directory's
descriptor, as Rust's `remove_dir_all` does, so a directory swapped for a link during the removal is not entered. Each
level of the tree holds one open descriptor, so a tree deeper than the process's limit of open descriptors fails with
`EMFILE`. A path ending in `/` must name a directory itself: `f/` for a regular file `f` fails with `ENOTDIR`, as in C
and Rust, and so does `l/` for any link `l`, where C and Rust would follow a link to a directory; neither removes
anything. A path whose last component is `.` or `..` is
refused with `EINVAL`, as GNU `rm` refuses it: the system would follow a link before a `.`, and `..` names the parent.

`fs::remove(path)` removes one file or empty directory, and `fs::rename(old_path, new_path)` renames, as C's `remove`
and `rename` do.

## Resolving paths

`fs::current_dir()` gives the current directory and `fs::set_current_dir(path)` changes it. `fs::read_link(path)`
gives the text a symbolic link holds.

`fs::absolute(path)` makes a relative path absolute by appending it to the current directory, then normalizes it as
[`path::normalize`](path.md#normalizing) does. It is lexical, so `link/..` gives the current directory whatever `link`
points to. `fs::canonical(path)` asks the system: it resolves every link, `.` and `..` with `realpath`. A path that
does not exist yet keeps its missing part, as C++'s `weakly_canonical` does: the longest leading part that exists is
resolved, and the rest is appended and normalized. A failure other than a missing part, such as `ENOTDIR`, `EACCES`
or `ELOOP`, is returned. With `/w` the current directory and `/w/b` a link to `/x`:

| `canonical(p)` | Result |
| --- | --- |
| `"b/f"`, `/x/f` exists | `"/x/f"` |
| `"b/new/../g"`, `/x/new` missing | `"/x/g"` |
| `"missing/a"`, nothing under `/w/missing` | `"/w/missing/a"` |

## Temporary files and directories

`fs::make_temp_dir(prefix)` makes a new directory `<root>/<prefix>XXXXXX`, with the `X` replaced so that no other has
the name, and returns its path; the caller removes it, as with `remove_all`. `fs::make_temp_file(prefix)` makes and
opens a new file the same way, close-on-exec, and returns its `Fd` and its path. The root is `TMPDIR` when it is set
and not empty, else `/tmp`, as Go's `os.TempDir` has it. Both are readable and writable by their owner only.
