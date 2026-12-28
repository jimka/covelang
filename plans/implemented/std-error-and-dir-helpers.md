# Error and Directory Helpers for std — Implementation Plan

## Overview

std gets three small functions, which the user asked for before Part 3 of The Book of Cove is written: `error::from_std(code)` and `Error::is_not_found()` in [lib/std/error.cove](lib/std/error.cove), and `Dir::metadata(&entry)` in [lib/std/fs.cove](lib/std/fs.cove). Each names something that programs write by hand today.

| Today | After |
| --- | --- |
| `(Error){ .code = error::INVALID_TIME, .domain = error::STD }` | `error::from_std(error::INVALID_TIME)` |
| `e.is(ENOENT, error::ERRNO)`, with two more imports | `e.is_not_found()` |
| copy the directory's path, `path::join`, `fs::metadata`, free | `entries.metadata(&entry)` |

**Budget.** `src/`: 0 lines. `lib/`: 9 lines of code, at most 12, and with doc comments a net growth of at most 115 lines. A trial of this plan's code came to 103. Tests are at most 50 lines, and the documents at most 25.

---

## Architecture Decisions

### Each function stands beside the one it resembles

The precedents are `from_code` ([lib/std/error.cove:172](lib/std/error.cove#L172)), `Error::is` ([lib/std/error.cove:305](lib/std/error.cove#L305)) and `fs::metadata` over the static `metadata_at` ([lib/std/fs.cove:159](lib/std/fs.cove#L159) and [205](lib/std/fs.cove#L205)). The new functions copy their form: two `inline` functions of one line, and one call of `metadata_at`. No existing rule changes, and nothing new is stored.

### `from_std(0)` is success

`from_std` gives `{}` for 0, as `from_code` does, so that success is always the zero value and domain 0 stays its domain.[^zero] The caller may then choose between a code and success in one call:

| Call | Result |
| --- | --- |
| `error::from_std(error::OUT_OF_RANGE)` | `{ OUT_OF_RANGE, STD }` |
| `error::from_std(0)` | `{}` |
| `error::from_std(99)`, no code of std's | `{ 99, STD }`, whose `message` is `error 99 in domain 2` |

A code std does not have is not checked: `message` already reports it as it is.

### `is_not_found` is `ENOENT` in `ERRNO` and nothing else

It means "no file has that path". `ENOTDIR`, which the system gives for `notes.txt/a` when `notes.txt` is a file, is not included.[^enotdir] No code of `STD` or `RESOLVE` means a missing file, so none is included either.

| Error | `is_not_found()` |
| --- | --- |
| a missing file, a missing directory on the way to it, a link to a missing file, a program `os::run` does not find: `ENOENT` in `ERRNO` | true |
| `ENOTDIR`, `EACCES` in `ERRNO` | false |
| `OUT_OF_MEMORY` in `STD`, whose number, 2, is `ENOENT`'s too | false |
| success | false |

### `Dir::metadata` follows a symbolic link

It gives what `fs::metadata` gives for the entry's path, so the same name means the same thing in both places.[^follow] `Dir::next` does not follow links, and the two answers complete each other:

| Entry | `entry.kind`, from `next` | `entries.metadata(&entry)` |
| --- | --- | --- |
| `f`, a file of 5 bytes | `REGULAR` | `REGULAR`, 5 bytes |
| `l`, a link to `f` | `SYMLINK` | `REGULAR`, 5 bytes |
| `m`, a link to a missing file | `SYMLINK` | `{}` and `ENOENT` |
| an entry removed since `next` | its kind then | `{}` and `ENOENT` |

A failure belongs to the call alone. It is not kept in `_error`, so the walk goes on and `close()` does not report it.

### The entry's name goes to the system as it is

`entry.name` is a view of `readdir`'s `d_name`, which a null byte ends and which stays valid until the next `next()` or `close()`. So `Dir::metadata` passes `entry.name.data` on without a copy, as `remove_at` does ([lib/std/fs.cove:889](lib/std/fs.cove#L889)). The parameter's doc comment says that the entry must be the one the last `next` wrote.[^lifetime]

### Only replacements that shorten code are made

`is_not_found` replaces 9 places: three in `fs.cove`'s own code, and six in examples, each of which also loses two imports. The other uses stay:

- **36 literals `(Error){ …, error::STD }` in 13 modules of `lib/`** stay. Each is one line before and after, and 6 characters shorter.[^literals]
- **The tests' `e.is(ENOENT, error::ERRNO)`** stays, since a test states the exact code.
- **`os::exec`'s test for `ENOENT`** ([lib/std/os.cove:1167](lib/std/os.cove#L1167)) stays: there the code means a missing interpreter, and the comment above speaks of `ENOENT`.
- **`from_errno`'s example** stays, as it shows a code and its domain.
- **`Dir::metadata`** replaces nothing. No code in std, its tests, its examples or the documents joins a path only to ask for an entry's metadata. `next` and `remove_all` need the kind without following a link, and call `metadata_at` themselves.

---

## Public API

```cove
// std::error
inline Error from_std(int32_t code);

impl Error {
    inline bool is_not_found() const;
}

// std::fs
impl Dir {
    (Metadata, Error) metadata(const Entry *entry) const;
}
```

---

## Implementation

The code and doc comments below were compiled, run and formatted in a copy of `lib/`, with their examples and the tests of [Expected Behaviour](#expected-behaviour), in debug, with `--release`, and under ASan and UBSan.

After `from_code`:

```cove
/**
 * The `Error` of one of std's codes, as `from_code` makes one of an error number, for a function that fails for a
 * reason std has a code for.
 *
 * Parameters:
 * - `code`: one of std's codes, such as `INVALID_NUMBER`, or 0 for success.
 *
 * Returns:
 * - `Error`: `{}` for 0, else `STD` and `code`.
 *
 * Cost:
 * One compare, which the C compiler drops for a constant.
 *
 * Example:
 * ```cove
 * import std::error { Error };
 * import std::libc::assert;
 *
 * Error check_percent(int percent) {
 *     return error::from_std(percent < 0 || percent > 100 ? error::OUT_OF_RANGE : 0);
 * }
 *
 * int main() {
 *     Error good = check_percent(40);
 *     Error bad = check_percent(140);
 *
 *     assert(!good.failed());
 *     assert(bad.is(error::OUT_OF_RANGE, error::STD));
 * }
 * ```
 */
inline Error from_std(int32_t code) {
    return code != 0 ? (Error){ code, STD } : (Error){};
}
```

In `impl Error`, after `is`:

```cove
    /**
     * Whether the system found no file at a path: `ENOENT` in `ERRNO`. A symbolic link to a missing file gives it too,
     * and so does a path whose directory is missing. `ENOTDIR`, for a path that goes through a file as if it were a
     * directory, is another failure.
     *
     * Returns:
     * - `bool`: true for `ENOENT` in `ERRNO`, false for success and any other failure.
     *
     * Cost:
     * Two compares, which the C compiler may merge into one.
     *
     * Example:
     * ```cove
     * import std::fs;
     * import std::libc::assert;
     *
     * fs::String settings, fs::Error e = fs::read_file("settings.txt");
     * defer settings.free();
     *
     * if (e.is_not_found()) {
     *     e = settings.append("theme=dark");    // the first run, so the defaults
     * }
     *
     * assert(!e.failed());
     * assert(settings == "theme=dark");
     * ```
     */
    inline bool is_not_found() const {
        return self.is(ENOENT, ERRNO);
    }
```

In `impl Dir`, between `next` and `close`:

```cove
    /**
     * Reads the metadata of an entry this walk gave, following a symbolic link, as `metadata` does for the entry's
     * path, but by its name in the open directory, so no path is built. For a link, `entry.kind` is `SYMLINK` and the
     * metadata are those of the file it leads to. A failure is this call's alone: the walk goes on, and `close` does
     * not report it.
     *
     * Parameters:
     * - `entry`: the entry the last `next` wrote, before the next step or `close`, which end its name.
     *
     * Returns:
     * - `Metadata`: the file's size, device, inode and kind; zero on failure.
     * - `Error`: errno's `Error` when `fstatat` fails, `ENOENT` for an entry removed since `next` wrote it or a link
     *   to a missing file; or success.
     *
     * Cost:
     * One `fstatat` system call, whose cost the kernel decides.
     *
     * Example:
     * ```cove
     * import std::types { uint64_t };
     * import std::fs;
     * import std::libc::assert;
     *
     * fs::Error made = fs::create_dir("notes");    // fails when something has the name already
     *
     * if (!made.failed()) {
     *     fs::Error written = fs::write_file("notes/milk.txt", "Buy milk\n");
     *     fs::Dir walk, fs::Error e = fs::open_dir("notes");
     *     assert(!written.failed() && !e.failed());
     *     fs::Entry entry = {};
     *     uint64_t bytes = 0;
     *
     *     while (walk.next(&entry)) {
     *         fs::Metadata info, fs::Error found = walk.metadata(&entry);    // fs::metadata takes notes/milk.txt
     *         assert(!found.failed());
     *         bytes += info.size;
     *     }
     *
     *     assert(bytes == 9);
     *     e = walk.close();
     *     fs::Error removed = fs::remove_all("notes");
     *     assert(!e.failed() && !removed.failed());
     * }
     * ```
     */
    (Metadata, Error) metadata(const Entry *entry) const {
        return metadata_at(dirent::dirfd(self._dir), entry.name.data, 0);    // d_name, which a null byte ends
    }
```

---

## Ordered Implementation Steps

Before a build, check that `free -m` shows more than 6,000 MB available. Line numbers are those of `303369280`.

1. **Build the compiler:** `make PROFILE=release` in the worktree. An older `cove` rejects some of std's tests.
2. **`from_std`:** the first two tests' cases for it in [tests/std/source/error_test.cove](tests/std/source/error_test.cove), the function in `lib/std/error.cove`, and its name in the module doc comment's list (`` `from_errno`, `from_code` and `from_std` ``) and in the first comment of `error_test.cove`. Then `make PROFILE=release api-docs`. Check: `make test ONLY='std?debug fmt/std api-docs'` passes.
3. **`is_not_found`,** with its tests in the same file, then the replacements:
    - `lib/std/fs.cove:346`, `829` and `982`, in code: `e.is_not_found()` and `found.is_not_found()`. The comment at 346 stays.
    - The examples at `lib/std/fs.cove:202` (`metadata`), `953` (`remove_all`) and `1502` (`remove`), at `lib/std/os.cove:903` (`find_program`) and `1058` (`run`), and at `lib/std/io.cove:1289` (`open_file`), which becomes `assert(opened.is_not_found());` with its comment kept. In each, drop the lines `import std::error;` and `import std::libc::errno;`.

    Then `make PROFILE=release api-docs`. Checks: `grep -n 'is(ENOENT' lib/std/*.cove` shows only `error.cove`'s example and `os.cove`'s `exec`, besides `is_not_found` itself, and the checks of step 2 pass.
4. **`Dir::metadata`,** with its test in [tests/std/source/fs_test.cove](tests/std/source/fs_test.cove) after `a_directory_walk_gives_each_entry_with_its_kind`, then `make PROFILE=release api-docs`. Check: `make test ONLY='std?debug std?--release fmt/std api-docs api/examples'` passes.
5. **The documents,** as [Documentation Impact](#documentation-impact) lists them. Check: `make test ONLY='docs/std/error.md docs/std/fs.md docs/std/io.md docs/from-c/files* docs/rationale/files* docs/rationale/errors* site'` passes.
6. **The notes** in `.agents/ssot/`.

Steps 2, 3 and 4 are a commit each, with their tests and `docs/api/`. Step 5 is a commit, and so is step 6. Commit messages carry no AI co-author line. The full test run comes once, at the end of the stack; nothing changes under `src/`, so the stack needs no `make test-checked` for this plan.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `lib/std/error.cove`, `lib/std/fs.cove` |
| Modify | `lib/std/os.cove`, `lib/std/io.cove` (examples only) |
| Modify | `tests/std/source/error_test.cove`, `tests/std/source/fs_test.cove` |
| Modify | `docs/std/error.md`, `docs/std/fs.md`, `docs/std/io.md` |
| Modify | `docs/from-c/files-processes-and-networking.md`, `docs/rationale/files-and-paths.md`, `docs/rationale/errors.md` |
| Modify | `docs/api/std/error.md`, `docs/api/std/fs.md`, `docs/api/std/os.md`, `docs/api/std/io.md`, by `make api-docs` only |
| Modify | `.agents/ssot/errors.md`, `.agents/ssot/paths-and-files.md` |

---

## Expected Behaviour

All cases are unit tests.

In `error_test.cove`:

- `from_std_takes_one_of_stds_codes`: `from_std(0).is(0, 0)`, and `from_std(INVALID_TIME).is(INVALID_TIME, STD)`.
- `is_not_found_is_enoent_in_errno_alone`: true for `{ ENOENT, ERRNO }`; false for `{}`, `{ ENOTDIR, ERRNO }` and `{ ENOENT, STD }`, which has `OUT_OF_MEMORY`'s number.

In `fs_test.cove`, `a_walk_reads_its_entries_metadata_following_links`: a directory holds `f` with `hello`, `l`, a link to `f`, and `m`, a link to `missing`. The test's process does not work in that directory, so the test fails if the names are looked up in the current one.

- For `f` and `l`, success, `REGULAR` and 5 bytes.
- For `m`, `ENOENT` in `ERRNO`, with `kind` and `size` 0.
- The walk gives all three, and `close()` succeeds after the failure at `m`.

---

## Verification

- The checks of steps 2 to 5.
- `git diff --stat <base> -- src` prints nothing, and `git diff --numstat <base> -- lib` adds up to at most 115 lines net.
- The three functions cost nothing beyond the code they replace. In the trial, clang 20 at `-O2` compiled `from_std(OUT_OF_MEMORY)` and the literal to the same single constant, and `is_not_found()` to one 8-byte compare.

---

## Documentation Impact

- **`docs/std/error.md`:** after the bullet on `from_code` (line 141), one for `from_std(code)`: it makes the `Error` of one of std's codes, and gives `{}` for 0. Another for `is_not_found()`: `ENOENT` in `ERRNO`, not `ENOTDIR`.
- **`docs/std/fs.md`,** Metadata (lines 127 to 129): a caller tests a missing file with `e.is_not_found()`. Directories: `entries.metadata(&entry)` reads an entry's metadata without a path, following a link where `entry.kind` does not.
- **`docs/std/io.md`** (lines 172 to 175): `e.is_not_found()` tests for a missing file, and `std::libc::errno` gives the codes for other tests, with `e.is(EACCES, error::ERRNO)` as the example.
- **`docs/from-c/files-processes-and-networking.md`:** after the row for `stat`, one for `fstatat(dirfd(d), entry->d_name, &info, 0)` in a `readdir` loop: `entries.metadata(&entry)`. After it, one for `errno == ENOENT`: `e.is_not_found()`.
- **`docs/rationale/files-and-paths.md`:** under Cost, a `Dir` entry's metadata cost one `fstatat` and no path. Under Not chosen, metadata of the link itself, with the reason in the note on [following links](#dirmetadata-follows-a-symbolic-link).
- **`docs/rationale/errors.md`,** Not chosen: counting `ENOTDIR` as not found, with its reason.
- **`.agents/ssot/errors.md`** and **`paths-and-files.md`:** that std has the three functions is a user decision (2026-12-28). What they do with 0, with `ENOTDIR` and with links, and which places keep their literals, are plan choices of this plan. The known gap on `Dir::next`'s `DT_UNKNOWN` branch stays, as no test reaches that branch.

The Tour, the spec, the conventions and the README name none of this and stay as they are.

---

## Potential Challenges

- **`metadata` is now a method's name and a function's in one module.** A bare `metadata(path)` still means the function, as a method is only found after a `.`; the trial compiled both.
- **A destructuring cannot mix a new name with an existing one.** `fs::Metadata info, e = walk.metadata(&entry);` is an error (spec 7.3), so give the error a declaration of its own, as the example does.
- **Moved lines make `docs/api/` stale.** Run `make PROFILE=release api-docs` in every commit that touches `lib/`.

## Critical Files

- [lib/std/error.cove](lib/std/error.cove): `from_code` and `Error::is`.
- [lib/std/fs.cove](lib/std/fs.cove): `metadata_at`, `metadata`, `Dir` and `remove_at`.
- [docs/conventions/doc-comments.md](docs/conventions/doc-comments.md).
- [.agents/ssot/errors.md](.agents/ssot/errors.md) and [.agents/ssot/paths-and-files.md](.agents/ssot/paths-and-files.md).

## Non-Goals

- **Metadata of a link itself,** such as its own inode. Nothing in std or the book needs it, and `fs` has no such function by path either.
- **`is_exists`, `is_permission_denied` and the like.** `e.is(code, domain)` serves them.
- **An `exists` function.** The docs already explain why there is none.
- **The Book of Cove.** `plans/book-larger-programs.md` is revised separately.

## Notes

[^zero]: Without the compare, `from_std(0)` would be `{ 0, STD }`: `failed()` is false, but the value differs from `{}`, and std's documents say that success uses domain 0. The compare costs nothing in practice, since the code is nearly always a constant. `from_errno` differs, giving `UNKNOWN` for 0, as it is called only when a call has already failed.

[^enotdir]: Rust's `ErrorKind::NotFound`, Go's `fs.ErrNotExist` and Python's `FileNotFoundError` cover `ENOENT` alone too. A program that finds no settings file goes on with its defaults and creates the file later. With `ENOTDIR` a file stands where a directory should be, so the creation would fail as well, and the user needs to hear of it. `os::find_program`'s search goes on past `ENOTDIR` and three more codes; that is `execvp`'s list for a `PATH` search, and stays its own rule (`search_goes_on` in `lib/std/os.cove`).

[^follow]: Rust's `DirEntry::metadata` and Go's `DirEntry.Info` do not follow links. Go names the difference, with `Stat` and `Lstat`; Rust has `metadata` following by path and not following on an entry, two meanings for one name. Not following would tell little here: `entry.kind` already says `SYMLINK`, and the size would be the length of the link's text. What the link leads to would again need a path built by hand. For the common case, a file that is no link, the two are the same. A program that must not count a linked file tests `entry.kind` first, as a walk that enters subdirectories does anyway.

[^lifetime]: The function cannot check this. A stale entry's name lies in the C library's buffer, which the next `readdir` may have filled again. Copying the name through `io::to_c_path` would end it with a null byte but could not tell a stale one, and would cost a copy per entry. An `Entry` that a program fills in itself is outside the contract, as its field's comment says that `next` writes the name with a null byte after it.

[^literals]: `(Error){ error::OUT_OF_MEMORY, error::STD }` and `error::from_std(error::OUT_OF_MEMORY)` compile to the same constant at `-O2`. Changing all 36 would touch 13 modules and save no line. Both forms are right, and a module may use either.

## Implementation Notes

- **The module doc comment of `std::error`** names `from_std` in a clause of its own, "`from_std`, for one of std's codes". The plan put it in the list before "for a C call that failed", which does not hold for `from_std`.
