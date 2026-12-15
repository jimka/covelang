# std::path

[The standard library](README.md)

`std::path` works on a path's text and makes no system call. A path is a `Str` of bytes, split at `/`. The splitting
functions return views into the path they are given, so they allocate nothing and their results live as long as the
path does. `join` appends to a `String` the caller passes, and `normalize` returns a new `String` from the caller's
allocator. `import std::path;` gives the functions as `path::name`, and passes on `Error`, `Str` and `String`, the
types they take and return, as `path::Error`, `path::Str` and `path::String`.

[The `std::path` reference](../api/std/path.md) gives each function with its cost.

```cove
// object_path.cove
import std::io;
import std::error;
import std::path { Str, String };

/**
 * The object file a source file builds into: its path under `source/`, normalized, under `build/obj/` and with the
 * extension `o`. A source outside `source/` keeps its whole normalized path.
 *
 * Parameters:
 * - `source`: the source file's path.
 * - `out`: where the object file's path is appended.
 *
 * Returns:
 * - `path::Error`: `OUT_OF_MEMORY` when a string cannot grow, or success.
 */
path::Error object_path(Str source, String *out) {
    String clean, path::Error e = path::normalize(source);
    defer clean.free();
    Str rest, bool under = path::strip_prefix(clean.as_str(), "source");

    if (!under) {
        rest = clean.as_str();
    }

    if (!e.failed()) {
        e = path::join(out, "build/obj");
    }

    if (!e.failed()) {
        e = path::join(out, path::without_extension(rest));
    }

    return e.failed() ? e : out.append(".o");
}

int main() {
    String object = {};
    defer object.free();
    path::Error e = object_path("source/net/../lib/x.cove", &object);

    if (e.failed()) {
        stderr.printf("object_path: %s\n", error::message(e));

        return 1;
    }

    io::printf("%s\n", object.data());    // build/obj/lib/x.o

    return 0;
}
```

## Splitting

Every splitting function takes the file name as the last component, after any trailing `/` are trimmed. Its extension
is the bytes after its last `.`, when that `.` is neither its first byte nor its last, as Python's `PurePath.suffix`
has it:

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

`parent` gives `""` when there is no parent part, for `"a"` and for `"/"` alike, so a loop that climbs to the root ends
at `""`. `is_absolute(p)` is true when `p` starts with `/`.

## Normalizing

`normalize` applies the rules of Go's `path.Clean`: one `/` between components, no `.` component, a `..` removes the
component before it, a `..` at the root is dropped, no trailing `/`, and an empty result is `"."`. It is lexical, so
`link/..` gives `"."` whatever `link` points to. The result is never longer than the path, so `normalize` allocates
once, and not at all for a result of up to 22 bytes, which a `String` keeps inline.

| `normalize(p)` | Result |
| --- | --- |
| `"a/./b//c/"` | `"a/b/c"` |
| `"a/../.."` | `".."` |
| `"../a/../b"` | `"../b"` |
| `"/../a"` | `"/a"` |
| `"//a"` | `"/a"` |
| `""`, `"./"`, `"a/.."` | `"."` |

## Joining

`join(&out, part)` appends a `/` when `out` is not empty and does not end in one, then `part`. An absolute `part`
replaces `out`, as in Rust, C++ and Python, and an empty one changes nothing. It does not normalize. When `out` cannot
grow, `join` returns `OUT_OF_MEMORY` and leaves `out` as it was.

| `out` before | `part` | `out` after |
| --- | --- | --- |
| `"a"` | `"b"` | `"a/b"` |
| `"a/"` | `"b"` | `"a/b"` |
| `""` | `"b"` | `"b"` |
| `"a"` | `"/b"` | `"/b"` |
| `"a"` | `""` | `"a"` |

A walk over a tree joins each entry's name onto one `String` and cuts it back with `set_len` afterwards, as
[std::fs's example](fs.md) does.

## Leading directories

`strip_prefix(path, base)` compares the two component by component, ignoring repeated `/` and `.` components. It
returns the rest of `path` after `base`, as a view, and true, or `""` and false when `base` does not lead `path`. It
does not resolve `..`, so normalize both paths first, or make them canonical with [`fs::canonical`](fs.md).

| `path` | `base` | Result |
| --- | --- | --- |
| `"/a/b/c"` | `"/a/b"` | `("c", true)` |
| `"/a/b"` | `"/a/b/"` | `("", true)` |
| `"a/./b/c"` | `"a/b"` | `("c", true)` |
| `"/a/bc"` | `"/a/b"` | `("", false)` |
| `"a/b"` | `"/a"` | `("", false)`: one is absolute, the other is not |

A path the system must resolve, with the current directory or through links, is [`fs::absolute`](fs.md)'s or
[`fs::canonical`](fs.md)'s work.
