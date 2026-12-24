---
depends-on: [doc-examples-required]
---

# Create a File Only If It Is New — Implementation Plan

## Overview

`std::io` gets four opening modes that make a new file and fail with `EEXIST` when the path already exists: `io::WRITE_NEW` and its `_UPDATE`, `_BINARY` and `_UPDATE_BINARY` forms. They are C23's `fopen` modes with `x`, and POSIX's `O_CREAT | O_EXCL`. `io::open_file` and `fs::open` take them like any other mode. `fs::write_file` gets a last parameter `mode`, `io::WRITE` by default, so `fs::write_file(path, bytes, io::WRITE_NEW)` writes a whole file only if it is new. No function is added.

The change is in [lib/std/io.cove:89](../lib/std/io.cove#L89) (`Mode`), [lib/std/io.cove:1288](../lib/std/io.cove#L1288) (`open_file`), [lib/std/fs.cove:507](../lib/std/fs.cove#L507) (`open`) and [lib/std/fs.cove:674](../lib/std/fs.cove#L674) (`write_file`). The examples that could overwrite a reader's file then use the new mode. Nothing under `src/`, `tools/` or `editors/` changes.

**Branch.** Start from `feature/doc-examples-required` (`dc9c401e`), or from `main` once that chain is merged. Line numbers in this plan are of `dc9c401e`.

**Budget,** each a hard limit:

| Part | Lines |
| --- | --- |
| Code in `lib/std` | 12 added, 2 changed |
| Doc comments in `lib/std` | 20 added, and the comments of `Mode`'s twelve enumerators realigned |
| `tests/` | 80 added |
| Documents written by hand, `.agents/ssot/` included | 35 added |
| `docs/api/` | generated, not counted |

---

## Architecture Decisions

### Decided by the user (2026-12-24)

std gets a way to create a file only if it does not exist, as a plan of its own. Every decision below is a plan choice, open to change.

### New modes, not a new function

The four modes go into `enum Mode`, whose doc comment already promises "one enumerator per `fopen` mode (C23 7.23.5.3)" and lacks exactly these four of C23's sixteen. The precedent is the pair of tables that map `io::Mode`, in [`open_file`](../lib/std/io.cove#L1288) and [`fs::open`](../lib/std/fs.cove#L507): each new mode is one line in each.[^modes]

| `io::Mode` | `fopen` | `open` flags, each with `O_CLOEXEC` |
| --- | --- | --- |
| `WRITE_NEW` | `"wxe"` | `O_WRONLY \| O_CREAT \| O_EXCL \| O_TRUNC` |
| `WRITE_NEW_UPDATE` | `"w+xe"` | `O_RDWR \| O_CREAT \| O_EXCL \| O_TRUNC` |
| `WRITE_NEW_BINARY` | `"wbxe"` | as `WRITE_NEW` |
| `WRITE_NEW_UPDATE_BINARY` | `"w+bxe"` | as `WRITE_NEW_UPDATE` |

The names follow the enum's pattern: a base name, then `_UPDATE`, then `_BINARY`. `WRITE_NEW` is `WRITE` for a new file.[^name] All four are added, so that the enum's rule has no exception.[^four]

### The kernel decides, in one step

The check and the creation are one `open` system call with `O_EXCL`, so there is no moment between them in which another process can make the file. std looks at nothing beforehand.[^checked] A symbolic link at the path counts as existing, even one that leads nowhere.

### The error is errno's `EEXIST`

A path that exists gives `EEXIST` in `error::ERRNO`, as `fs::create_dir` does. The caller tests `e.is(EEXIST, error::ERRNO)`. `std::error` gets no code of its own.

### `write_file` takes the mode

`mode` is the last parameter and defaults to `io::WRITE`, so every existing call keeps its meaning. `write_file` passes it to `open` and has no other new code.[^whole-file]

`write_file` does not check the mode. The doc comment states what follows: `io::APPEND` adds at the end, and with `io::READ` the write fails with `EBADF`, unless `bytes` is empty, when there is nothing to write and the call succeeds.

## Public API

```cove
// std::io, enum Mode: four new enumerators
WRITE_NEW, WRITE_NEW_UPDATE, WRITE_NEW_BINARY, WRITE_NEW_UPDATE_BINARY

// std::fs
Error write_file(Str path, Str bytes, io::Mode mode = io::WRITE)
```

`(File *, Error) open_file(Str path, Mode mode)` and `(io::Fd, Error) open(Str path, io::Mode mode)` keep their signatures.

## Ordered Implementation Steps

1. **`lib/std/io.cove`, `enum Mode`.** Add each new enumerator after its `WRITE` form: `WRITE_NEW` after `WRITE`, `WRITE_NEW_UPDATE` after `WRITE_UPDATE`, `WRITE_NEW_BINARY` after `WRITE_BINARY`, `WRITE_NEW_UPDATE_BINARY` after `WRITE_UPDATE_BINARY`. Their comments:

    ```cove
    WRITE_NEW,                  // `"wx"`: create, then write; fails with `EEXIST` if the path exists
    WRITE_NEW_UPDATE,           // `"w+x"`: create, then read and write; fails with `EEXIST` if the path exists
    WRITE_NEW_BINARY,           // `"wbx"`: `WRITE_NEW` in binary mode
    WRITE_NEW_UPDATE_BINARY,    // `"w+bx"`: `WRITE_NEW_UPDATE` in binary mode
    ```

    Add a paragraph to the enum's doc comment, before `Example:`:

    > A `WRITE_NEW` mode makes the file or fails, in one step of the system, so of two programs that open the same path only one succeeds. A symbolic link at the path counts as existing, even one that leads nowhere.

    Run `cove fmt lib/std/io.cove`, which realigns the other comments.

2. **`lib/std/io.cove`, `open_file`.** Add the four strings of the table above to `modes`, in the enum's order.

3. **`lib/std/fs.cove`, `open`.** Add the four flag lines of the table above to `flags`, in the enum's order, each with `| O_CLOEXEC`. Check: `grep -c 'O_EXCL' lib/std/fs.cove` prints 4.

4. **`lib/std/fs.cove`, `write_file`.** Add the parameter and pass `mode` to `open`. In the doc comment:
    - The description becomes: "Writes a whole file: it opens the file, writes every byte and closes it. By default it creates the file, or replaces everything the file held."
    - Add the item: "`mode`: how to open it, as for `io::open_file`; `io::WRITE`, its default, replaces the file, `io::WRITE_NEW` fails with `EEXIST` if the path exists, and `io::APPEND` adds at the end. With `io::READ`, a write fails with `EBADF`, and an empty `bytes` writes nothing and succeeds."
    - Add to `Returns:`: "When a write fails, the file stays, with the bytes written so far."
    - Replace the example:

    ```cove
    import std::fs;
    import std::io;
    import std::libc::assert;

    fs::Error e = fs::write_file("count.txt", "one hundred", io::WRITE_NEW);    // fails if the path exists
    assert(!e.failed());

    if (!e.failed()) {
        e = fs::write_file("count.txt", "two");    // replaces everything the file held
        fs::Metadata info, fs::Error found = fs::metadata("count.txt");
        fs::Error removed = fs::remove("count.txt");
        assert(!e.failed() && !found.failed() && !removed.failed());
        assert(info.size == 3);
    }
    ```

    The `if` is needed: a release build drops the `assert`, and the second write would then replace a file of the reader's.

5. **`tests/std/source/fs_test.cove`.** Add the test of [Internal Structure](#internal-structure) at the end of the file. Run it with `cove test --filter new_modes` in `tests/std`.

6. **`tests/project/test_std_io.sh`.** Its comment on line 7 says that it runs each of `open_file`'s modes. Change it to say that the `WRITE_NEW` modes are tested in `tests/std/source/fs_test.cove`.

7. **Documents.** Make the changes that [Documentation Impact](#documentation-impact) lists.

8. **API pages.** Run `make PROFILE=release api-docs`. Then `git diff --stat docs/api` must list `std/io.md` and `std/fs.md`; any other page may differ only in the line numbers of its source links.

## Internal Structure

One table-driven test covers every way of opening, in every new mode. It was run against a prototype of steps 1 to 4 and passes; without `O_EXCL` in `fs::open` it fails.

```cove
/** The modes that make a new file only, with whether each also reads. */
static const struct {
    io::Mode mode;
    bool reads;
} new_modes[] = {
    { io::WRITE_NEW, false },
    { io::WRITE_NEW_UPDATE, true },
    { io::WRITE_NEW_BINARY, false },
    { io::WRITE_NEW_UPDATE_BINARY, true },
};

/**
 * Checks that every way of opening a path in a mode refuses it with `EEXIST`.
 *
 * Parameters:
 * - `path`: a path that exists.
 * - `mode`: one of `new_modes`.
 */
static void refuses_a_taken_name(Str path, io::Mode mode) {
    _, fs::Error open_e = fs::open(path, mode);
    test::check(open_e.is(EEXIST, error::ERRNO));
    _, fs::Error stream_e = io::open_file(path, mode);
    test::check(stream_e.is(EEXIST, error::ERRNO));
    test::check(fs::write_file(path, "new", mode).is(EEXIST, error::ERRNO));
}

[[test]] void new_modes_make_a_file_and_refuse_a_taken_name() {
    String d = test_dir();
    defer d.free();
    defer (void)fs::remove_all(d);    // a test directory left behind fails no test
    String f = under(d, "f");
    defer f.free();
    String link = under(d, "link");
    defer link.free();
    String target = under(d, "target");
    defer target.free();
    test::equal<int>(unistd::symlink("target", link.data()), 0);

    for (size_t i = 0; i < sizeof new_modes / sizeof new_modes[0]; i++) {
        io::Mode mode = new_modes[i].mode;

        io::Fd fd, fs::Error fd_e = fs::open(f, mode);
        test::succeeded(fd_e);
        test::check(closes_on_exec(fd.raw()));
        int access = fcntl(fd.raw(), F_GETFL) & O_ACCMODE;
        test::equal<int>(access, new_modes[i].reads ? O_RDWR : O_WRONLY);
        test::succeeded(fd.close());
        test::succeeded(fs::remove(f));

        io::File *file, fs::Error file_e = io::open_file(f, mode);
        test::succeeded(file_e);
        test::check(closes_on_exec(cio::fileno(file)));
        access = fcntl(cio::fileno(file), F_GETFL) & O_ACCMODE;
        test::equal<int>(access, new_modes[i].reads ? O_RDWR : O_WRONLY);
        test::succeeded(file.close());
        test::succeeded(fs::remove(f));

        test::succeeded(fs::write_file(f, "old", mode));
        refuses_a_taken_name(f, mode);
        String text, fs::Error read_e = fs::read_file(f);
        defer text.free();
        test::succeeded(read_e);
        test::equal_text(text, "old");
        test::succeeded(fs::remove(f));

        refuses_a_taken_name(d, mode);
        refuses_a_taken_name(link, mode);    // a check that followed the link would find nothing there
        _, fs::Error target_e = fs::metadata(target);
        test::check(target_e.is(ENOENT, error::ERRNO));
    }
}
```

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `lib/std/io.cove` |
| Modify | `lib/std/fs.cove` |
| Modify | `tests/std/source/fs_test.cove` |
| Modify | `tests/project/test_std_io.sh` |
| Modify | `docs/std/io.md` |
| Modify | `docs/std/fs.md` |
| Modify | `docs/tour.md` |
| Modify | `docs/from-c.md` |
| Modify | `docs/conventions.md` |
| Modify | `docs/rationale/files-and-paths.md` |
| Modify | `.agents/ssot/std-io.md` |
| Modify | `.agents/ssot/paths-and-files.md` |
| Generate | `docs/api/` |

## Expected Behaviour

Every cell holds for each of the four new modes, and the test of step 5 checks each one.

| At the path | `fs::open` | `io::open_file` | `fs::write_file` |
| --- | --- | --- | --- |
| nothing | makes the file, close-on-exec | makes the file, close-on-exec | makes the file with the bytes |
| a file | `EEXIST`, the file unchanged | `EEXIST`, unchanged | `EEXIST`, unchanged |
| a directory | `EEXIST` | `EEXIST` | `EEXIST` |
| a symbolic link to nothing | `EEXIST`, its target not made | `EEXIST`, not made | `EEXIST`, not made |

- An `_UPDATE` mode opens for reading and writing, the others for writing only.
- `fs::write_file(path, bytes)` with no mode replaces the file as before: the existing test `read_file_gives_back_what_write_file_wrote` covers it.
- The example of `write_file` runs in `api/examples`. In a directory that holds a `count.txt`, it leaves that file as it was, with `--release` too (manual check).

## Verification

- While working: `make test ONLY='std* fmt/std tools site api-docs api/examples docs/* project/test_std_io'`.
- Manual: write the example of `write_file` into a program in a scratch directory with a `count.txt` holding `mine`. Run it with `cove run` and with `cove run --release`. `count.txt` still holds `mine` after each.
- `grep -rn 'count.txt' docs/conventions.md` prints nothing.
- `make docs` builds the website.
- At the end: one full `make test`. `make test-checked` is not needed, as nothing under `src/` changes.

## Documentation Impact

- **`docs/std/io.md`:** two rows in the mode table (line 47), `WRITE_NEW` with `WRITE_NEW_BINARY` and `WRITE_NEW_UPDATE` with `WRITE_NEW_UPDATE_BINARY`. Below the table, one paragraph: a `WRITE_NEW` mode fails with `EEXIST` if the path exists, and why a caller uses it instead of testing first. In `notes.cove` (line 26), `io::WRITE` becomes `io::WRITE_NEW`, with the comment `// fails if notes.txt exists`.
- **`docs/tour.md`:** the same change in its `notes.cove` (line 587).
- **`docs/std/fs.md`:** two rows in the flag table (line 110), and one sentence on `mode` in Whole files (line 95).
- **`docs/from-c.md`:** one row after the `fopen` row (line 201): ``fopen(path, "wx")``, or `open` with `O_CREAT | O_EXCL` → `io::open_file(path, io::WRITE_NEW)`, `fs::open` for a descriptor, or `fs::write_file(path, bytes, io::WRITE_NEW)` for a whole file.
- **`docs/conventions.md`:** in the rule on examples that are safe to copy (line 600), add `io::WRITE_NEW` to the calls that refuse a taken name, and delete the last sentence, which exempts `fs::write_file`'s example.
- **`docs/rationale/files-and-paths.md`:** one sentence in Why, and one bullet in Not chosen: a function of its own for new files, and an `exists` to call first.
- **`.agents/ssot/std-io.md`:** "twelve `fopen` modes" becomes "sixteen" (line 7).
- **`.agents/ssot/paths-and-files.md`:** the user's decision under Decisions, this plan's choices under Plan choices, and `write_file`'s new signature in rule 8.

The README's feature list and `docs/spec/` do not change: neither lists std's modes.

## Potential Challenges

- **An enumerator's number changes** for the modes after `WRITE`. Nothing depends on the numbers: both tables name their entries. The API page shows the new ones.
- **A second run of `notes.cove` fails,** since `notes.txt` is then there. That is the point of the mode, and the comment in the program says so.

## Critical Files

- [lib/std/io.cove](../lib/std/io.cove): `Mode` and `open_file`, the precedent.
- [lib/std/fs.cove](../lib/std/fs.cove): `open`, `write_file`, and `create_dir`, whose example shows the `if` after a call that refuses a taken name.
- [docs/conventions.md](../docs/conventions.md), Doc comments and Examples and Markdown.
- [.agents/ssot/paths-and-files.md](../.agents/ssot/paths-and-files.md), the rules for paths and descriptors.

## Non-Goals

- An `exists` function. A test before the creation is the race that this plan avoids.
- Writing a whole file so that readers see the old or the new contents and never a part: that is `make_temp_file` and `rename`.
- Removing the file when `write_file` fails half way. The caller knows from `WRITE_NEW` that the file is its own, and decides.
- The permission bits of a new file, which stay `0666` less the umask.
- The other examples of `std::fs` and `std::io`. They were read for this plan: each uses a temporary file, a directory made by `create_dir` behind an `if`, a device, or a path that the caller names.

## Notes

[^modes]: A function such as `fs::create_new(path)` was rejected. It would need a twin for `io::File`, and another for reading and writing, where the modes give all of them through functions that exist. The cost at run time is none: a mode is one load from a table, as before.

[^name]: `CREATE` was rejected: `WRITE` and `APPEND` create files too, and `create` empties an existing file in C (`creat`), Go and Rust. Rust calls this operation `create_new`. `WRITE_EXCLUSIVE`, after `O_EXCL`, was rejected because it reads as if the file were locked against other programs.

[^four]: `WRITE_NEW` alone would save three lines in each of three places. It would also leave a new file that is written and then read back with no mode, and the enum would still not hold one enumerator per `fopen` mode, as its doc comment says.

[^checked]: Seen with `strace` and glibc: `fopen` with each of the four strings calls `openat` once, with exactly the flags in the table. musl reads `x` and `e` too.

[^whole-file]: The whole-file form is worth having because it costs no line of code beyond the parameter, and without it a program that writes a default configuration file unless there is one needs an open, a write, a close and the choice between their two errors. A separate `fs::create_file(path, bytes)` was rejected: it would repeat `write_file`'s body and doc comment for one flag. An enum of only the writing modes was rejected as a second list of the same modes.

## Implementation Notes

- **The manual check of `write_file`'s example with `--release` ran in a project.** The plan called for `cove run --release` on the program itself, but `cove` refuses `--release` for a single file, as only a project has profiles. In a project whose directory held a `count.txt` with `mine`, the release build exited 0 and left the file as it was. The debug build stops at the first `assert`, with the file as it was too.
- **One more word changed in `.agents/ssot/paths-and-files.md`.** The note on `open_file` said that `e` is added to "each of its twelve mode strings". It now says "each of its mode strings", since there are sixteen.
- **Audit round 1.** `write_file`'s behaviour with `io::APPEND` and `io::READ`, which its doc comment states, had no test, as the plan's Expected Behaviour left it out. `read_file_gives_back_what_write_file_wrote` now covers it. The item of `bytes` said "the file's new contents", which is untrue of `io::APPEND`; it now says "the bytes to write". The invariant is unchanged: `write_file` passes `mode` to `open` and checks nothing.
- **Left as it is, found in the audit.** On Linux, the path of a directory that exists, spelled with a `/` at its end, gives `EISDIR` with a `WRITE_NEW` mode, not `EEXIST`. The call still fails and changes nothing.
