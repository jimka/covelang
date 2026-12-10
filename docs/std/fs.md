# std::fs

[The standard library](README.md)

`std::fs` is operations on the file system by path. A path is a `Str`, passed to C as [std::io's Paths](io.md#paths)
describes: copied with a null byte into a buffer on the function's stack, refused with `ENAMETOOLONG` at 4,096 bytes or
more and with `error::INVALID_PATH` when it holds a null byte. Every function returns an `Error` from
[std::error](error.md), which the caller must use, and `std::fs` passes on `Error`: `import std::fs;` gives these
functions as `fs::name` and `Error` as `fs::Error`, the same type as `io::Error`.

| Function | Calls | Returns | Result |
| --- | --- | --- | --- |
| `remove(path)` | `io::to_c_path`, then `remove`: a file or an empty directory | an `Error` | must use |
| `rename(old_path, new_path)` | `io::to_c_path` of each path, then `rename` | an `Error` | must use |

```cove
// tidy.cove
import std::io;
import std::fs;
import std::error;

/** Whether `e` is a failure, printed on the standard error after `what` when it is. */
bool failed(io::Error e, const char *what) {
    if (e.failed()) {
        stderr.printf("%s: %s\n", what, error::message(e));
    }

    return e.failed();
}

int main() {
    io::File *draft, io::Error e = io::open_file("draft.txt", io::WRITE);

    if (failed(e, "draft.txt")) {
        return 1;
    }

    draft.write_line("notes");

    if (failed(draft.close(), "draft.txt") || failed(fs::rename("draft.txt", "notes.txt"), "notes.txt")) {
        return 1;
    }

    return failed(fs::remove("notes.txt"), "notes.txt");
}
```

`fs::remove` and `fs::rename` were `io::remove` and `io::rename`, which take no stream, and `std::io` keeps no other
name for them: an old call gets the compiler's error `module 'std::io' has no declaration named 'remove'` at its line.
Directories, metadata and reading or writing a whole file are still to come, and will come to `std::fs`.
