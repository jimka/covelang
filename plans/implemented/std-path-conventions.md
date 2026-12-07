---
depends-on: [std-io-str]
---

# Tier 2's Path and File Conventions — Implementation Plan

## Overview

This plan settles how std passes paths and what its file types are, so that the compiler port and tier 2 (`std::fs`, `std::path`, `std::os`, `std::net`) do not change them later ([ROADMAP.md:54](ROADMAP.md#L54)). It implements only what fixes those conventions in code. Every other point becomes a rule for tier 2's plans, recorded in a new area file, `.agents/ssot/paths-and-files.md`.

What it implements:

- **Paths are `Str`.** `io::open_file` takes a `Str` path. A new `io::to_c_path(path, &buffer)` copies a path and a terminating null byte into an `io::PathBuffer` of 4,096 bytes on the caller's stack. A path of 4,096 bytes or more fails with `ENAMETOOLONG`, which is what Linux itself says. A path that holds a null byte fails with a new std code, `error::INVALID_PATH`. Nothing allocates. The copy took 5.6 ns on a 46-byte path, against 1,068 to 1,471 ns for a `stat` of a path of similar length ([Addendum: Measurements](#addendum-measurements)).
- **`io::File` stays `typedef FILE File`**, C's buffered stream. `io::open_file` now opens it close-on-exec.
- **`io::remove` and `io::rename` move to a new module, `std::fs`**, as `fs::remove(Str)` and `fs::rename(Str, Str)`. `std::io` keeps no aliases.

**Budget (hard):** 80 lines of code in `lib/std` (lines `git diff --numstat` adds that are not blank and not only a comment, brace-only lines included), 160 with comments and blank lines. The estimate is 66 and about 135 ([Addendum: Size estimate](#addendum-size-estimate)). Tests and documents are outside the budget.

---

## Decisions Made by the User (2026-12-06)

The user answered this plan's questions on 2026-12-06 ("go with the recommendations"); where a section below still asks, this section decides.

- Paths are passed as `Str` only, copied into the stack buffer, with no `const char *` form or path type; the docs' zero-cost rule names that copy.
- `io::File` stays C's `FILE`; `io::Fd` comes in tier 2.
- `remove` and `rename` move to `std::fs` now, with no aliases.
- Every descriptor std opens is close-on-exec, starting with `e` in `open_file`'s modes.
- **Benchmark figures:** each plan adds only its own rows to `docs/performance.md` and checks the figures it quotes against them; one full refresh of `docs/performance.md` runs at the end of the implementation stack, so no plan pastes a whole run.
- **Zig rows:** plan bench-compare-zig lands first; a plan that adds a `bench/compare` work also adds the Zig row where Zig's standard library has a counterpart, the fastest one by that plan's rule.

## Architecture Decisions

### User decisions this plan carries out

- This item gets a plan, before the compiler port (2026-12-06, [ROADMAP.md:54](ROADMAP.md#L54)).
- A `Str` is a view whose `data` may be null when it is empty, and it is never assumed null-terminated. A `String` is always null-terminated. A `char *` never converts to `Str` by itself. `as_` costs O(1) and `to_` scans ([.agents/ssot/strings.md](.agents/ssot/strings.md)).
- Every std module returns its values, then an `Error`, and passes on the types its API returns ([.agents/ssot/errors.md](.agents/ssot/errors.md), [.agents/ssot/memory.md](.agents/ssot/memory.md)).
- std aims at maximum performance, and a program pays only for what it opts into.
- Information given to the developer is exact, or says plainly that it cannot tell (CLAUDE.md).
- 64-bit targets only, Linux first.

Every other choice below is a plan choice, open to change. The questions at the end ask the user to confirm the four with the widest effect.

### A path is a `Str`, copied with a terminator into a buffer on the stack

Every std function that takes a path takes a `Str`. To call C, it copies the path into an `io::PathBuffer` and adds the null byte C needs, with `io::to_c_path`. This is the shape of Zig's `pathToPosix(path, &buffer)` ([/opt/zig/lib/std/Io/Threaded.zig:14752](/opt/zig/lib/std/Io/Threaded.zig#L14752), Zig 0.17.1).[^path-precedent] No std function takes a path as `const char *`, and std has no path type of its own.[^no-path-type]

`to_c_path` checks the length first, then the bytes:

| `path` | Result | `Error` |
| --- | --- | --- |
| `"lib/std/io.cove"` | `buffer`'s bytes, `"lib/std/io.cove"` and a null byte | success |
| `(Str){ "notes.txt.bak", 9 }` | `"notes.txt"` and a null byte: only `len` bytes are read | success |
| `(Str){}`, `data` null | `""` | success; the system call then fails with `ENOENT`, as it does for `""` |
| 4,095 bytes | the 4,095 bytes and a null byte | success |
| 4,096 bytes or more | null | `ENAMETOOLONG` in `error::ERRNO` |
| `"a\0b"`, 3 bytes | null | `INVALID_PATH` in `error::STD` |
| 5,000 bytes with a null byte at 10 | null | `ENAMETOOLONG`: the length is tested first |

The limit is exact on Linux. The kernel refuses a path of 4,096 bytes or more with `ENAMETOOLONG`, so a buffer of 4,096 bytes holds every path it accepts, and no fallback that allocates is needed.[^kernel-limit] A path with a null byte inside would reach C cut short, naming another file, so it is refused before any call.[^null-byte]

A C string costs a `strlen` more: `io::open_file(string::view(argv[1]), io::READ)`, later `argv[1].to_str()` (plan std-string-additions). The copy costs 5.6 to 6.4 ns on paths of 15 to 235 bytes. A `strlen` alone took 2.6 to 3.5 ns. The cheapest system call that takes a path took 1,068 ns on the same machine ([Addendum: Measurements](#addendum-measurements)).

### Functions that take a path are out of line

`open_file`, `fs::remove` and `fs::rename` are ordinary functions, not `inline`. `to_c_path` stays `inline`. The 4 KiB buffer then lives in the wrapper's frame, not in the frame of every function that calls it, and the system call outweighs the call by a factor of 1,000 or more.[^out-of-line]

### `io::File` stays C's stream; descriptors get their own type later

`io::File` stays `typedef FILE File`: buffered by the C library, shared with C code in the same process, and the type of `stdin`, `stdout` and `stderr`. `File::write`, `read_line` and `FileWriter` stay as plan std-io-str writes them, over `fwrite` and `fgets`.[^file-stays]

Tier 2 adds a descriptor type, `io::Fd`, with the first plan that needs one, by the rules below. A descriptor is unbuffered: each read or write is one system call. `std::fs` reads and writes whole files through descriptors, which took 19 to 26% less time than stdio for a whole file ([Addendum: Measurements](#addendum-measurements)).

### `io::open_file` opens close-on-exec

Each mode string gains `e`: `"re"`, `"we"`, …, `"a+be"`. glibc and musl then open the descriptor with `O_CLOEXEC`, so a process that std's future `std::os` starts does not inherit it. This is the first instance of the rule that every descriptor std opens is close-on-exec, as Rust, Go and Zig open theirs.[^cloexec] The prototype checked that `"re"` sets `FD_CLOEXEC` and `"r"` does not.

### `io::remove` and `io::rename` move to `std::fs`

They name files by path and touch no stream, so they belong with tier 2's other operations on the file system. `std::fs` ([lib/std/fs.cove](lib/std/fs.cove), new) holds `fs::remove(Str)` and `fs::rename(Str, Str)`, which call C's `remove` and `rename` as `std::io`'s did. `std::io` keeps no aliases. An old call gets the compiler's error `module 'io' has no declaration named 'remove'` at its line.[^no-alias]

The module layering this sets, which tier 2 keeps:

| Module | Holds | Imports |
| --- | --- | --- |
| `std::io` | streams (`File`), later descriptors (`Fd`), `PathBuffer` and `to_c_path` | `std::string`, `std::error` |
| `std::fs` | operations on the file system by path | `std::io` |
| `std::path` (tier 2) | operations on a path's text only: no system call | `std::string` |
| `std::os` (tier 2) | processes, the environment, pipes | `std::io` |

`to_c_path` lives in `std::io`, the lowest module that every module calling the system imports. In `std::fs` it would make `std::io` import `std::fs` for `open_file`, a cycle once `std::fs` imports `std::io` for descriptors.

### A null byte in a path is `INVALID_PATH`, std's code 9

`std::error` gains `INVALID_PATH = 9` in `STD`, with the text `"null byte in path"`. A null byte is the only way a path is invalid before the system sees it on POSIX, so the name is general and the text exact.[^null-byte]

### Answers to plan std-io-str's four questions

| Plan std-io-str asks | Answer |
| --- | --- |
| How a path in a `Str` reaches a C call that needs `const char *`, and whether a path type carries it | `io::to_c_path(path, &buffer)` into an `io::PathBuffer` on the stack; no path type. A fixed `Builder` over `mem::failing`, which plan std-string-builder suggested, would report a long path as `OUT_OF_MEMORY` and pass a null byte through.[^builder-route] |
| Whether `File` stays `typedef FILE File` beside a type over descriptors | It stays. `io::Fd` comes with the first tier 2 plan that needs a descriptor. `File::write`, `read_line` and `FileWriter` stay on stdio. |
| Whether `io::remove` and `io::rename` move to `std::fs` | Yes, in this plan, as `fs::remove` and `fs::rename`, with no aliases in `std::io`. |
| Where reading a whole file into a `String` lives | `fs::read_file(Str path, const Allocator *alloc)`, returning `(String, Error)`, over a descriptor, in tier 2's `std::fs` plan (rule 8 below). |

### Rules this plan sets for tier 2's plans

Tier 2's plans follow these rules. Step 9 copies them into `.agents/ssot/paths-and-files.md`, where a plan that departs from one must say so.

1. **Paths in.** A function that takes a path takes a `Str` and calls C through `io::to_c_path` and an `io::PathBuffer` in its own frame. It is not `inline`. A function with two paths has two buffers.
2. **Paths out.** A path std gives back is a `String` the caller owns, from the allocator passed in (null meaning `mem::heap`), or a `Str` view whose lifetime the doc comment states, such as a directory entry's name until the walk's next step. A path is bytes. std never requires a path to be UTF-8 and never checks that it is. A `Utf8` is passed as `u.as_str()`, and code that wants text from a path checks it with `utf8::validate`.
3. **No path type.** `std::path` works on `Str`: splitting returns views into its argument, and joining appends to a `String` or a `Builder` the caller passes. It makes no system call.
4. **Descriptors.** `io::Fd` is a struct holding the descriptor plus one, so a zero-initialized `Fd`, `{}`, is no descriptor rather than standard input, as `Handle<T>`'s `_id` is its index plus one ([lib/std/pool.cove:21-22](lib/std/pool.cove#L21)). `fd.raw()` gives C's descriptor, -1 for none, and `io::Fd::from_raw(int)` makes one.[^fd-zero]
5. **Who closes.** The code that opened a descriptor, or received one as a result, owns it and closes it once with `close()`, which returns a must-use `Error`; the descriptor is closed either way, as on Linux. A function that takes an `Fd` borrows it. The one that takes ownership says so in its name: `fd.into_file(mode)` (`fdopen`) returns a `File *`, which then owns the descriptor. `file.fd()` (`fileno`) returns a borrowed `Fd` and an `Error`.
6. **Close-on-exec.** Every descriptor std opens is close-on-exec (`O_CLOEXEC`, `pipe2`, `SOCK_CLOEXEC`, the `e` mode of `fopen`). `std::os`'s spawn passes a child only the descriptors it is given.
7. **Same name, same meaning.** An `Fd` method that does what a `File` method does has its name, signature and result rules: end of file is not an error, `read_exact` reports `END_OF_FILE`, writes are discardable. A method whose meaning differs gets another name: one `read` system call, which may return fewer bytes than asked before the end, is `read_some`. Loops over short reads and writes retry `EINTR`, and `write`/`write_bytes` write every byte or fail.
8. **Whole files.** `fs::read_file(Str path, const Allocator *alloc)` returns `(String, Error)`: one `open`, one `fstat` for the size, reads until a read returns 0, one `close`. A failure frees the block and returns an empty `String`. `fs::write_file(Str path, Str bytes)` returns an `Error`.
9. **Buffered I/O.** `FileWriter` over a `File *` is std's one buffered writer. A descriptor that needs buffered writes becomes a stream through `fd.into_file(mode)`. A plan that needs more measures it first.
10. **Placement.** Operations on the file system by path (metadata, directories, links, permissions, opening a descriptor by path, `remove`, `rename`) live in `std::fs`, and streams and descriptors' reads and writes in `std::io`. Each operation has one name in one module, with no alias.

What Windows and macOS would change is in a note.[^other-systems]

---

## Public API

`std::io` ([lib/std/io.cove](lib/std/io.cove)), as plan std-io-str leaves it, changes:

```cove
enum : size_t {
    PATH_BUFFER_SIZE = 4096,    // bytes in a PathBuffer: the longest path Linux takes, 4,095 bytes, and a null byte
};

/** Room for a path and the null byte a C call needs after it, on the caller's stack; see `to_c_path`. */
struct PathBuffer {
    char _bytes[PATH_BUFFER_SIZE];    // the path's bytes, then a null byte
}

inline (const char *, Error) to_c_path(Str path, PathBuffer *buffer);    // new
(File *, Error) open_file(Str path, Mode mode);                         // was inline, took const char *
// removed: Error remove(const char *path); Error rename(const char *old_path, const char *new_path);
```

`std::fs` ([lib/std/fs.cove](lib/std/fs.cove), new):

```cove
import std::error { Error };
import std::string { Str };
import std::io;                   // to_c_path and PathBuffer
import std::libc::io as stdio;    // C's remove and rename, which fs's own names hide
export { Error };

Error remove(Str path);                        // must use: C's remove, a file or an empty directory
Error rename(Str old_path, Str new_path);      // must use: C's rename
```

`std::error` ([lib/std/error.cove](lib/std/error.cove)):

```cove
INVALID_PATH = 9,    // a path the system cannot take: it holds a null byte
```

---

## Internal Structure

### `to_c_path`

```cove
inline (const char *, Error) to_c_path(Str path, PathBuffer *buffer) {
    if (path.len >= PATH_BUFFER_SIZE) {
        return nullptr, (Error){ ENAMETOOLONG, error::ERRNO };
    }

    if (path.len != 0) {    // an empty Str's data may be null, which memchr and memcpy do not take (C23 7.1.4)
        if (memchr(path.data, '\0', path.len) != nullptr) {
            return nullptr, (Error){ error::INVALID_PATH, error::STD };
        }

        memcpy(buffer._bytes, path.data, path.len);
    }

    buffer._bytes[path.len] = '\0';

    return buffer._bytes, (Error){};
}
```

### `open_file` and `std::fs`'s functions

Each starts with the same three statements, then makes its C call as before:

```cove
(File *, Error) open_file(Str path, Mode mode) {
    static const char *const modes[] = { [READ] = "re", /* … each string with `e` added … */ };
    PathBuffer name;
    const char *c_name, Error e = to_c_path(path, &name);

    if (e.failed()) {
        return nullptr, e;
    }

    File *file = fopen(c_name, modes[mode]);

    return file, file == nullptr ? error::from_errno() : (Error){};
}
```

`fs::remove` is the same with `io::PathBuffer`, `io::to_c_path`, `return e;` and `return stdio::remove(c_name) != 0 ? error::from_errno() : (Error){};`. `fs::rename` declares `io::PathBuffer old_name;` and `io::PathBuffer new_name;`, converts `old_path` into `const char *c_old, Error e`, returns `e` if it failed, converts `new_path` into `const char *c_new, Error new_e`, returns `new_e` if it failed, then calls `stdio::rename(c_old, c_new)`.

The prototype checked that a parameter named `path` and a module qualifier coexist, that `import std::libc::errno { ENAMETOOLONG };` and `stdio::remove` through `import std::libc::io as stdio;` resolve, and that `e` reaches glibc's `fopen`.

---

## Ordered Implementation Steps

Plan std-io-str (and with it std-string-builder) is implemented first, so `std::io` already imports `std::string { Str, … }` and `std::libc::string as cstring`, and exports `Str`. Line numbers below are main's at 6b455c06; plan std-io-str moves some, so find each place by the text quoted. Every `cove test` and `cove build` runs under `flock /tmp/claude-1000/s/900594461387/scratchpad/heavy.lock`.

1. **`INVALID_PATH`** in [lib/std/error.cove](lib/std/error.cove): after `INVALID_RADIX = 8,` (line 38) add `INVALID_PATH = 9,    // a path the system cannot take: it holds a null byte`; after `[INVALID_RADIX] = "invalid radix",` (line 64) add `[INVALID_PATH] = "null byte in path",`. In [tests/std/source/error_test.cove](tests/std/source/error_test.cove), add `INVALID_PATH` to the import list (lines 9-12), a line `test::equal_c_text(error::message((Error){ INVALID_PATH, STD }), "null byte in path");` at the end of `messages_of_std_codes`, and change "just past the end" at line 97 from `9` to `10` in both places. Check: `cove test --filter error_test` in `tests/std`.
2. **`to_c_path`** in [lib/std/io.cove](lib/std/io.cove): add `import std::libc::errno { ENAMETOOLONG };` after the `std::error` import, and `import std::libc::string as cstring;` too if plan std-io-str did not. After `enum Origin` (line 35), add the `PATH_BUFFER_SIZE` enum, `PathBuffer` and `to_c_path` of [Public API](#public-api) and [Internal Structure](#to_c_path). `to_c_path`'s doc comment states the table of [the first decision](#a-path-is-a-str-copied-with-a-terminator-into-a-buffer-on-the-stack) in prose: the C string in `buffer`, valid while `buffer` is; null with `ENAMETOOLONG` in `error::ERRNO` for `PATH_BUFFER_SIZE` bytes or more, as Linux reports; null with `INVALID_PATH` in `error::STD` for a null byte; an empty path gives `""`. Check: `grep -n "to_c_path\|PathBuffer" lib/std/io.cove`.
3. **`open_file`** in [lib/std/io.cove](lib/std/io.cove) (lines 37-60): drop `inline`, take `Str path`, add `e` at the end of each of the twelve mode strings (`"r"` → `"re"`, `"r+b"` → `"r+be"`), and add the three statements of [Internal Structure](#open_file-and-stdfss-functions). Its doc comment: the path is a `Str` passed through `to_c_path`, whose failures it returns with a null stream; the stream is close-on-exec; the sentence about inlining folding the table goes. The doc comment of `enum Mode` (line 18) adds that each mode opens close-on-exec (`e`, POSIX.1-2024). Delete `remove` and `rename` (lines 72-78). In the module comment (lines 5-9), "all but the variadic printfs" becomes "all but the printfs and `open_file`", and a sentence says that paths are `Str`, passed to C through `to_c_path`. Check: `grep -nE "inline .*(open_file|remove|rename)" lib/std/io.cove` finds nothing.
4. **`std::fs`**: create [lib/std/fs.cove](lib/std/fs.cove) with the three-line license header, a blank line, the module comment `// std::fs: the file system by path; see the standard library reference, docs/std/fs.md in the Cove repository. Paths are Str, passed to C through io::to_c_path; every function returns an Error.`, the imports and export of [Public API](#public-api) with a comment on the export (`// Importers get fs::Error, the result of every function, with its methods.`), then `remove` and `rename` as [Internal Structure](#open_file-and-stdfss-functions) gives. Doc comments: `remove` "Removes the file or empty directory at `path`, as C's `remove` does: `to_c_path`'s failures, or errno's `Error` when it fails."; `rename` "Renames the file at `old_path` to `new_path`, as C's `rename` does: `to_c_path`'s failure for either path, or errno's `Error` when it fails." Check: `cove check` of a scratch file that calls both.
5. **Callers** of the changed and moved functions:
    - [tests/std/source/io_test.cove](tests/std/source/io_test.cove): delete `files_by_path` (lines 142-145), whose checks move to `fs_test.cove`.
    - [tests/diagnostics/std_io_must_use/main.cove](tests/diagnostics/std_io_must_use/main.cove): add `import std::fs;` after `import std::io;`; `io::remove("none");` and `io::rename("none", "other");` become `fs::remove("none");` and `fs::rename("none", "other");`. In `expected.txt`, the two lines naming `'io::remove()'` and `'io::rename()'` name `'fs::remove()'` and `'fs::rename()'`, and every line number in `expected.txt` is one higher, since the import adds a line above them all.
    - [tests/project/test_std_io.sh](tests/project/test_std_io.sh): `show_in`, `show`, `put` and `update` take `Str path` (the literal arguments convert); `import std::fs;` after `import std::io;`; `io::rename` and `io::remove` (lines 86-90) become `fs::rename` and `fs::remove`; the comment at line 7 says "then std::fs's rename and remove".
    - [tests/project/test_mocks.sh:413](tests/project/test_mocks.sh#L413): `no_file` takes `[[maybe_unused]] io::Str path`.
    - [tests/project/test_scripts.sh:124](tests/project/test_scripts.sh#L124): in the `waiter` script, `io::open_file(string::view(argv[1]), io::READ)`, with `import std::string;` after `import std::io;`.

    Check: `grep -rn "io::remove\|io::rename" lib tests docs README.md` finds nothing.
6. **Tests** of [Expected Behaviour](#expected-behaviour): in `io_test.cove`, `paths_reach_c_with_a_terminator` and `open_file_takes_a_str`, with `import c "fcntl.h";` and `import std::posix::io as posix_io;` for the close-on-exec check and `import std::fs;` to remove its file under `/tmp`; create `tests/std/source/fs_test.cove` (a test program: no license header) with `remove_and_rename_report_errno` and `paths_with_a_null_byte_reach_no_call`. Check: `cove test`, `cove test --release` and `cove test --release --cflag -UNDEBUG` in `tests/std`.
7. **Documents**, per [Documentation Impact](#documentation-impact). Check: `make docs` and the document blocks, through `tests/run.sh`'s documents check or `make test` under the memory guard.
8. **ROADMAP.md**: the bullet at line 54 says it is settled, naming `plans/implemented/std-path-conventions.md` and `.agents/ssot/paths-and-files.md`; the `std::fs`, `std::path` row (line 106) adds that `std::fs` has `remove` and `rename`.
9. **Decisions** in `.agents/ssot/`, per [Documentation Impact](#documentation-impact).

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `lib/std/io.cove` |
| Create | `lib/std/fs.cove` |
| Modify | `lib/std/error.cove` |
| Modify | `tests/std/source/io_test.cove` |
| Create | `tests/std/source/fs_test.cove` |
| Modify | `tests/std/source/error_test.cove` |
| Modify | `tests/diagnostics/std_io_must_use/main.cove` |
| Modify | `tests/diagnostics/std_io_must_use/expected.txt` |
| Modify | `tests/project/test_std_io.sh` |
| Modify | `tests/project/test_mocks.sh` |
| Modify | `tests/project/test_scripts.sh` |
| Modify | `docs/std/io.md` |
| Create | `docs/std/fs.md` |
| Modify | `docs/std/README.md` |
| Modify | `docs/std/error.md` |
| Modify | `docs/tour.md` |
| Modify | `docs/from-c.md` |
| Modify | `docs/rationale.md` |
| Modify | `README.md` |
| Modify | `mkdocs.yml` |
| Modify | `ROADMAP.md` |
| Create | `.agents/ssot/paths-and-files.md` |
| Modify | `.agents/ssot/std-io.md` |
| Modify | `.agents/ssot/errors.md` |
| Modify | `.agents/ssot/README.md` |

---

## Expected Behaviour

Unit tests in `tests/std`, except where marked.

*`to_c_path`* (`paths_reach_c_with_a_terminator`), with `io::PathBuffer buffer;`:

- The seven rows of the table in [the first decision](#a-path-is-a-str-copied-with-a-terminator-into-a-buffer-on-the-stack), checked through the public API only: on success the result is not null, its `strlen` is `path.len`, and its bytes equal the path's; on failure it is null with the row's `Error`. The 4,095- and 4,096-byte paths are `'a'` bytes in a `static char` array, viewed with `(Str){ long_path, n }`.
- A buffer that held a longer path before: converting `"ab"` after `"abcdef"` gives `"ab"`, so the terminator is always written.

*`open_file`* (`open_file_takes_a_str`):

- `open_file((Str){ "/dev/nullX", 9 }, io::READ)` opens `/dev/null`: success, and `read_byte` gives `EOF`.
- `open_file("/dev/\0null", io::READ)`: a null stream and `INVALID_PATH` in `error::STD`.
- `open_file` of a 4,096-byte path: a null stream and `ENAMETOOLONG` in `error::ERRNO`, the error a 4,096-byte C string gets from `fopen`.
- The descriptor of `open_file("/dev/null", io::READ)` has `FD_CLOEXEC`: `fcntl(posix_io::fileno(file), F_GETFD) & FD_CLOEXEC` is not 0; the same for `io::WRITE_UPDATE_BINARY` on a path under `/tmp` that the test removes with `fs::remove`.
- `open_file("/nonexistent-cove-test/notes.txt", io::READ)`: `ENOENT`, as before (the existing test).

*`std::fs`* (`fs_test.cove`):

- `fs::remove("/nonexistent-cove-test/notes.txt")` and `fs::rename("/nonexistent-cove-test/a", "/nonexistent-cove-test/b")` give `ENOENT` in `error::ERRNO` (moved from `io_test`).
- `fs::remove("a\0b")`, `fs::rename("a\0b", "c")` and `fs::rename("c", "a\0b")` give `INVALID_PATH` in `error::STD`.
- *tests/project/test_std_io.sh*: the same output as today, `0`, `missing`, `wb`, `0`, `1` at its end, with `fs::rename` and `fs::remove`.
- *tests/diagnostics/std_io_must_use*: `fs::remove("none");` and `fs::rename("none", "other");` warn as `io::remove` and `io::rename` did.

*`std::error`*: `error::message((Error){ INVALID_PATH, STD })` is `"null byte in path"`; code 10 in `STD` gets the generic text.

---

## Verification

- `cd tests/std && cove test`, then `--release`, then `--release --cflag -UNDEBUG`, under `flock`.
- `make test`, through the memory guard: `tests/diagnostics/std_io_must_use`, the `tests/project` scripts (`test_std_io.sh`, `test_mocks.sh`, `test_scripts.sh`, and `test_vscode.sh`'s check that every new declaration has a doc comment), the document blocks, and the UBSan run of `tests/std`, which a `memchr` or `memcpy` of an empty view's null `data` would fail.
- `make docs` builds with `--strict`.
- `grep -rn "io::remove\|io::rename" lib tests docs README.md` finds nothing; `grep -n '"r"' lib/std/io.cove` finds nothing.
- Size, after committing:

    ```sh
    git diff --numstat main -- lib/std | awk '{ s += $1 } END { print s " lines added (budget 160)" }'
    git diff main -- lib/std | grep '^+[^+]' | sed 's/^+//' | grep -cvE '^\s*($|//|/\*|\*)'   # budget 80
    ```

---

## Documentation Impact

- **[docs/std/io.md](docs/std/io.md)**: in the names table, rows for `io::PathBuffer` and `io::PATH_BUFFER_SIZE`; in the function table, `open_file(path, mode)` says the path is a `Str`, a row for `to_c_path(path, buffer)` (copies the path and a null byte into `buffer`; the C string and an `Error`; `memchr` and `memcpy`; must use), and the `remove` and `rename` rows go, with a sentence pointing to [std::fs](fs.md). The mode table's `fopen` column gains `e` in every row, with a sentence that streams are close-on-exec. A new section **Paths** after the mode table: a path is a `Str` of bytes, not checked as UTF-8; a C string is passed as `string::view(p)`; the two failures and their codes; the copy's cost beside a system call's, with the figures and source of [Addendum: Measurements](#addendum-measurements); `to_c_path` for code that calls C itself. The `lines.cove` example (lines 82-121): `count_lines(Str path)`, `count_lines(string::view(argv[i]))` and `import std::string;`. The notes' "Every function but the two `printf`s is `inline`" (line 141) becomes "but the `printf`s and `open_file`", and the count of `static inline` functions is recounted.
- **docs/std/fs.md**, new: title, the back link, an intro (operations on the file system by path, paths as in [std::io's Paths](io.md#paths), every function returns an `Error`, `std::fs` passes on `Error`), the table of `remove` and `rename` (calls, returns, must use), a whole-file example `// tidy.cove` that writes `draft.txt` with `io::open_file`, renames it to `notes.txt` and removes it, testing each `Error`, and a sentence that tier 2 adds directories, metadata and whole-file reads here.
- **[docs/std/README.md](docs/std/README.md)**: after the `std::io` line (13-14), `- [`std::fs`](fs.md), the file system by path: removing and renaming files.`; in Rules for every module, after Empty views (line 58), a **Paths** rule: a function that takes a path takes a `Str`, copies it with a null byte into a `PathBuffer` on its stack, and fails with `ENAMETOOLONG` at 4,096 bytes or more and with `INVALID_PATH` for a null byte; and the Zero cost rule (line 44) adds that this copy is the one thing a wrapper does beyond its C call.
- **[docs/std/error.md](docs/std/error.md)**: after the `INVALID_RADIX` row (line 98), `| `INVALID_PATH` | std's code 9: a path that holds a null byte ([std::io](io.md#paths)) |`.
- **[mkdocs.yml](mkdocs.yml)**: `- std/fs.md` after `- std/io.md` in nav.
- **[docs/tour.md](docs/tour.md)**: the `lines.cove` example (lines 397-431) takes `Str path`, with `import std::string { Str };`; the Cove-shaped I/O bullet (line 449) adds that paths are `Str` and that `std::fs` removes and renames files.
- **[docs/from-c.md](docs/from-c.md)**: the `fopen` row (line 184) adds "`path` a `Str`; `string::view(p)` for a C string"; after it, rows `remove(path)` → `Error e = fs::remove(path);` and `rename(a, b)` → `fs::rename(a, b)`, with `import std::fs;`, each linking [The standard library](rationale.md#the-standard-library).
- **[docs/rationale.md](docs/rationale.md)**, The standard library: in **Why** (line 1408), after the `std::io` sentences, paths as `Str` copied into a 4,096-byte buffer on the stack, Linux's own limit, with the copy's figure beside a `stat`'s, naming plan `std-path-conventions`'s measurements (2026-12-06, Ryzen 9 7900, WSL2); `File` as C's stream, shared with C code, and descriptors for whole files. In **Cost** (line 1410): a path costs a copy of its bytes and a `memchr`, about 6 ns, and 4 KiB of stack in the wrapper's frame. In **Not chosen**: a path type; `const char *` paths; a copy on the heap above a small stack buffer, as Rust's 384 bytes; a `File` over descriptors in place of C's stream; aliases for moved names. Each with the reason of its footnote here.
- **[README.md:84](README.md#L84)**: `std::fs` after `std::io` in the feature list.
- **`.agents/ssot/paths-and-files.md`**, new area file: a summary line; Decisions: the user decisions above with their dates; Plan choices: `Str` paths through `to_c_path` and a 4,096-byte `PathBuffer`, the length tested first, `INVALID_PATH`, path functions out of line, `File` kept as `FILE`, `e` in `open_file`'s modes, `remove` and `rename` in `std::fs` without aliases; a heading **Rules for tier 2's plans** with rules 1 to 10 of [the rules decision](#rules-this-plan-sets-for-tier-2s-plans) as written; Known gaps: `io::temp_file`'s descriptor is not close-on-exec (glibc's `tmpfile` opens it without `O_CLOEXEC`), which `std::os`'s spawn plan handles by rule 6.
- **[.agents/ssot/README.md](.agents/ssot/README.md)**: after the `std::io` line, `- [Paths and files](paths-and-files.md): paths are `Str`, copied with a null byte into a 4 KiB `io::PathBuffer` for C; `ENAMETOOLONG` at 4,096 bytes, `INVALID_PATH` for a null byte; `File` stays C's stream, `io::Fd` for descriptors in tier 2; every descriptor close-on-exec; `std::fs` holds operations by path, no aliases.`
- **[.agents/ssot/std-io.md](.agents/ssot/std-io.md)**: the exports drop `remove` and `rename` and add `PathBuffer`, `PATH_BUFFER_SIZE` and `to_c_path`; `open_file` takes a `Str`, is out of line and opens close-on-exec; "every wrapper is its one C call" gains "and a path's copy", linking `paths-and-files.md`. The summary line and its index line follow.
- **[.agents/ssot/errors.md](.agents/ssot/errors.md)**, Plan choices: `INVALID_PATH` (9) in `STD`, from this plan, with its text.

---

## Potential Challenges

- **Plan std-io-str moves lines in `io.cove` and the tests.** Find each edit by the quoted text, not the line number.
- **A `const char *` passed as a path is reported by the C compiler**, as `passing 'const char *' to parameter of incompatible type 'struct std__string__Str'`, at the Cove line. The reference and the tour show `string::view(p)`.
- **A hidden C name in `std::fs`**: `remove(c_name)` inside `fs::remove` would call itself. Write `stdio::remove` and `stdio::rename`, as `std::io` wrote `io::remove`.
- **`test_mocks.sh`'s `std_results` mocks `io::open_file`.** Its fake must take `io::Str`; mocking an ordinary std function works as mocking an `inline` one did.
- **The UBSan run** fails if `to_c_path` passes an empty view's null `data` to `memchr` or `memcpy`; the `len != 0` test prevents it, and `(Str){}` is in the tests.

---

## Critical Files

- [lib/std/io.cove](lib/std/io.cove), as plan std-io-str leaves it: `open_file`, `remove`, `rename` and the `io::remove` call of a hidden C name.
- [plans/std-io-str.md](plans/std-io-str.md): its section "What std-path-conventions needs to decide for `std::io`", answered above, and the edits it makes first.
- [lib/std/error.cove](lib/std/error.cove): std's codes and `message`'s table.
- [lib/std/pool.cove:21-22](lib/std/pool.cove#L21): `Handle<T>`'s index plus one, the precedent of rule 4.
- [/opt/zig/lib/std/Io/Threaded.zig:14752](/opt/zig/lib/std/Io/Threaded.zig#L14752): Zig's `pathToPosix`, the precedent of `to_c_path`.
- [docs/std/README.md](docs/std/README.md): the rules every std module follows.

---

## Non-Goals

- **`io::Fd` and its methods, `fs::read_file`, `fs::write_file`, directories and metadata**: tier 2's plans, by the rules above. No program in the repository needs them before the port.
- **`std::path`'s joining and splitting**: tier 2's `std::path` plan, by rule 3.
- **A `const char *` form of each path function**: one name per operation, as plan std-io-str decided for writes; code that has a terminated string and must not copy it calls C itself through `std::libc::io` or `std::posix`.
- **Close-on-exec for `io::temp_file`**: glibc's `tmpfile` gives no way to ask; setting it would add an `fcntl` call. It is recorded as a known gap, and rule 6 makes `std::os`'s spawn pass a child only the descriptors it is given.
- **A comparison in `make bench-compare`**: the copy is under 1% of the cheapest system call that takes a path, and Rust, Zig and Go make the same copy; the figures are in the addendum.
- **Windows and macOS**: Linux first; the note gives what each would change.

---

## Questions for the user

1. **Paths as `Str` only, copied with a terminator into a 4 KiB stack buffer**, with no `const char *` form and no path type? The copy is about 6 ns against at least 1 µs for the system call here (2% on a machine where `stat` takes 300 ns, which this plan did not measure), and it is the one thing a wrapper does beyond its C call, which the Zero cost rule then names. **Recommendation: yes.** It matches the user's rule that std's text is `Str`, it is what Zig and Go do, and the limit is Linux's own, so no path the system accepts is refused.
2. **`io::File` stays C's `FILE`**, with descriptors as a separate `io::Fd` in tier 2? **Recommendation: yes.** `stdout` and C libraries share stdio's buffers, so a `File` over descriptors would reorder output mixed with `printf`, and `FileWriter` over stdio already measured level with Rust's `BufWriter`; whole files go through descriptors, where they are 19 to 26% faster.
3. **`io::remove` and `io::rename` move to `std::fs` now, with no aliases?** **Recommendation: yes.** The port's code then never names them in `std::io`, and an old call gets a clear compile error.
4. **Every descriptor std opens is close-on-exec**, starting with `e` in `open_file`'s modes (POSIX.1-2024; glibc and musl)? **Recommendation: yes.** The compiler port starts clang while it holds files open; without it, every child inherits them.

---

## Addendum: Measurements

A C program, `clang -O2` (clang 20), on 2026-12-06 at commit 6b455c06, on a Ryzen 9 7900 under WSL2 (Linux 6.18), best of 7 runs of 20 million iterations for the copies and 300,000 for the system calls, the paths in the page cache. The copies wrote into a buffer passed to a function the compiler cannot see through.

| Work | 15 bytes | 46 bytes | 235 bytes |
| --- | --- | --- | --- |
| `to_c_path`'s steps into a 4,096-byte buffer | 5.66 ns | 5.61 | 6.43 |
| the same into a 384-byte buffer (Rust's stack path) | 5.53 | 5.53 | 6.32 |
| `memccpy` in place of `memchr` and `memcpy` | 6.45 | 6.56 | 7.24 |
| `malloc`, copy, `free` (Go's way, and Rust's above 384 bytes) | 10.77 | 10.78 | 11.64 |
| `strlen` of a C string | 2.58 | 2.80 | 3.46 |

| System call, 39-byte absolute path | ns |
| --- | --- |
| `stat`, a missing file | 1,068 |
| `stat`, a relative path of 15 bytes | 1,152 |
| `access` | 1,291 |
| `stat`, an existing file | 1,471 |
| `open` and `close` | 2,969 |
| `fopen` and `fclose` | 3,121 |

`stat` of a path of 4,094 or 4,095 bytes failed with `ENOENT`, and of 4,096 or 4,097 bytes with `ENAMETOOLONG`.

A whole file read into a buffer:

| File | `open`, `fstat`, `read`, `close` | `fopen`, `fstat`, `fread`, `fclose` | `fopen`, `fseek`, `ftell`, `rewind`, `fread`, `fclose` |
| --- | --- | --- | --- |
| 1,796 bytes | 4,146 ns | 5,091 | 5,836 |
| 9,465 bytes | 4,319 | 5,857 | 7,468 |
| 46,930 bytes | 5,404 | 6,976 | 8,598 |

What they settled:

- **The copy does not matter beside the call**: 0.4% of the cheapest call here. System calls on WSL2 may be slower than on bare metal, which was not measured; where `stat` takes 300 ns, the copy would be 2%.
- **A 4 KiB buffer costs what a 384-byte one does in C**: clang adds no stack probes by default, which is why Rust keeps its stack path under 4,096 bytes and C need not.
- **`memchr` and `memcpy` beat `memccpy`**, which glibc writes as the same two calls.
- **Descriptors read whole files 19 to 26% faster** than stdio, which is why rule 8 reads through them.

---

## Addendum: Size estimate

Lines the budget counts, added in `lib/std`:

| Part | Lines |
| --- | --- |
| `io.cove`: the `errno` import | 1 |
| `io.cove`: `PATH_BUFFER_SIZE` and `PathBuffer` | 6 |
| `io.cove`: `to_c_path` | 13 |
| `io.cove`: `open_file`'s signature, twelve mode strings, five new lines | 18 |
| `error.cove`: the code and its text | 2 |
| `fs.cove`: imports and export | 5 |
| `fs.cove`: `remove` | 8 |
| `fs.cove`: `rename` | 13 |
| Total | 66 |

The license header, module comments, doc comments and blank lines bring it to about 135, hence 160 in all.

---

## Notes

[^path-precedent]: std has no function that takes a path as anything but `const char *` today, so there is no precedent in the codebase; Zig 0.17.1 is the nearest. Its `pathToPosix(file_path, buffer: *[PATH_MAX]u8)` refuses a path containing a null byte (`error.BadPathName`), then one of `PATH_MAX` bytes or more (`error.NameTooLong`), copies, and stores the terminator; every POSIX call in `std.Io.Threaded` declares `var path_buffer: [posix.PATH_MAX]u8` and calls it. Rust copies into 384 bytes on the stack and allocates a `CString` above that, refusing a null byte with `InvalidInput` (`library/std/src/sys/helpers/small_c_string.rs` in the installed toolchain's source). Go's `syscall.ByteSliceFromString` refuses a null byte with `EINVAL` and allocates. C++'s `std::filesystem::path` owns a `std::string`, so its `c_str()` costs nothing on POSIX but every path is an allocation.

[^no-path-type]: A path type that is always terminated, as `String` is, would make the C call free, but every path built from a `Str` (a configuration value, a slice of another path, a join) would pay the same copy to become one, and every API would convert between the two. Rust's `Path` exists for Windows' encodings, which Linux-first std does not need. Zig and Go take plain strings. A `String` passed as `s.as_str()` pays the copy although it is terminated, about 6 ns.

[^kernel-limit]: Linux copies a path from the caller with a limit of `PATH_MAX`, 4,096, its terminator included, and returns `ENAMETOOLONG` when the path fills it; the measurement shows 4,095 bytes reaching the lookup (`ENOENT`) and 4,096 refused. `PATH_MAX` is not visible under `-std=c2x`, since glibc's `limits.h` defines it only with `__USE_POSIX`, so std names its own constant, as `std::posix::io` declares `fileno` itself. Testing the length before the bytes means a 1 MB path is refused without a scan; both checks are true of such a path, so either error is accurate.

[^null-byte]: `fopen("a\0b")` would open `a`: C reads up to the first null byte. Refusing it is what Rust (`InvalidInput`, "file name contained an unexpected NUL byte"), Go (`EINVAL`) and Zig (`BadPathName`) do. `EINVAL` in `error::ERRNO` was not chosen: its text, "Invalid argument", does not say which argument or why, and the developer is owed the exact cause.

[^out-of-line]: Inlined, `open_file` would put 4 KiB and the copy into every caller's frame; out of line, a call costs about 1 ns beside a system call of 1 µs here. `open_file`'s mode table no longer folds to a constant, so the mode is one load from a `static const` array.

[^file-stays]: A `File` over descriptors, as Rust's and Zig's are, would leave `stdout.printf` and C code's `printf` writing through stdio's buffer while std's writes went straight to the descriptor, so output mixed from both would come out of order, and every C library that takes a `FILE *` would need a second type. Plan std-io-str measured `FileWriter` over `fwrite` at 11.75 ns for 8 writes a line against 12.00 for Rust's `BufWriter`, so stdio costs nothing there; where it does cost, whole files, `std::fs` uses descriptors.

[^cloexec]: The `e` mode was a glibc and BSD extension, which musl also accepts, and POSIX.1-2024 made it standard. C23 leaves mode strings beyond its list undefined, which std accepts as it accepts POSIX elsewhere (`std::posix`, `mmap` in the arena). Rust's `File::open`, Go's `os.Open` and Zig's `openFile` all open with `O_CLOEXEC`. A spawn that closed every other descriptor in the child would also work, but it costs a call per spawn and does not cover `fork` and `exec` done by C code in the same process.

[^no-alias]: An alias would give one operation two names in two modules, and the compiler port, which this item exists for, would then have a name to change later. The rename of `putc` and `getc` in plan std-io-str kept no aliases either. The error text was checked on a scratch module without a `remove`.

[^builder-route]: Plan std-string-builder suggested building a path with `Builder::over(buffer, sizeof(buffer), &mem::failing)` and passing `b.data()`. It stays a fine way to build a path; std's functions then take it as `b.as_str()`. As the way to pass one, its overflow is `OUT_OF_MEMORY`, whose text "out of memory" is wrong for a long path, and it does not refuse a null byte.

[^fd-zero]: A plain `int` field would make `io::Fd fd = {};` descriptor 0, standard input, and an accidental `fd.close()` would close it. std's other types are usable, or empty, when zero-initialized (`String`, `List`, `Map`, `Builder`, `Handle<T>`), and `Handle<T>` already stores its index plus one for this reason. The cost is an add or a subtract per system call. A plain `typedef int Fd` was not chosen: a typedef is the same type as `int`, so its methods would apply to every `int`.

[^other-systems]: macOS limits a path to 1,024 bytes (`MAXPATHLEN`), so `PATH_BUFFER_SIZE` would be 1,024 there, chosen by operating system, which target files, chosen by architecture, cannot do today. Windows takes paths as UTF-16: `to_c_path` would convert from UTF-8 into a buffer of 32,767 `uint16_t`, as Zig's `PATH_MAX_WIDE`, and invalid UTF-8 would become a failure; `io::Fd` would hold a `HANDLE`, and `fopen`'s close-on-exec mode is `N`. The `Str` API and the rules stay.

---

## Implementation Notes

- **`to_str()` for C strings.** Plan std-string-additions landed before this one, so the C strings the plan passes as `string::view(p)` are passed as `p.to_str()`, the method the strings decision gives C strings ("later `argv[1].to_str()`", as the plan foresaw): in `test_scripts.sh`'s `waiter`, in `docs/std/io.md`'s `lines.cove` and Paths section, in the tour and in `docs/from-c.md`.
- **A caller the plan did not list.** `bench/compare/source/io_test.cove` opened `in.sink` and a `const char *` path with `open_file`; both pass `.to_str()` now. `cove check --tests` of `bench/compare` passes.
- **`fs_test.cove` has the license header.** The plan called it a test program without one, but CLAUDE.md lists `tests/std/source/` among the sources that carry it, as `io_test.cove` does.
- **The Paths section of `docs/std/io.md`** is placed before "Buffered writes: FileWriter" rather than right after the mode table, so that the `File` methods table and the notes stay under the page's opening part; its anchor, `io.md#paths`, is the one the plan links.
- **The inlining example in `docs/std/io.md`'s notes** named `io::open_file` folding to `fopen(path, "r")`, which is no longer `inline`; it now names `file.flush()` and a test compiling to `fflush(file)` and a compare with `EOF`, checked with clang 20 at `-O1` on 2026-12-07. The header holds 22 `static inline` functions, counted in the emitted `std__io.cove.h`.
- **The error of an old call** is `module 'std::io' has no declaration named 'remove'`, as the compiler prints it, where the plan's footnote quoted `module 'io'`; `docs/std/fs.md` quotes the compiler.
- **The tour's `lines.cove`** takes `io::Str path`, since `std::io` passes `Str` on and the body already writes `io::Str`, rather than adding `import std::string { Str };`.
- **`std::io`'s module comment** drops "Here, `io::name` reaches a stdio.h name a declaration of std::io hides": `io::remove` and `io::rename` were its only uses.
- **Audit round 1, std::test's results file.** Invariant restored: every descriptor std opens is close-on-exec (`.agents/ssot/paths-and-files.md`), `io::temp_file` the one recorded exception. `std::test::run` opened cove's results file with `fopen(argv[3], "a")`, which the plan's survey of `std::io` missed; it now opens it with `"ae"`. The only reader is the test process and the children it forks, which inherit the stream through `fork` whatever the flag; nothing in std::test runs another program that needs it, so the flag closes it only across an `exec`.
- **Audit round 1, `.agents/ssot/std-io.md`** still said `Mode`'s table folds to the string when inlined; it now says the table costs one load per call, since `open_file` is out of line, as `docs/rationale.md`'s Cost says.
- **Size**: 69 lines of code and 118 in all added in `lib/std` against `da0d0006`, the round-1 fix to `test.cove` included, within the budget of 80 and 160.
