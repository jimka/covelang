# `fs::exists` and number methods on `String` — Implementation Plan

## Overview

Two small additions to std:

- `fs::exists(path)` in [lib/std/fs.cove](../lib/std/fs.cove#L203) returns a `bool`.
- `s.append_int(7)`, `append_uint`, `append_double` and `append_float` become methods of `String`, in [lib/std/fmt.cove](../lib/std/fmt.cove#L1034). They replace the free functions `fmt::append_int(&s, 7)` and its three siblings.

Nothing under `src/` changes.

**Budget:** `lib/` grows by at most 10 lines of code net, and by at most 45 with comments and blank lines. A prototype of both parts passed the tests below.[^prototype]

---

## Architecture Decisions

### What the user decided (2026-12-29)

- std gets `fs::exists`. It returns a `bool`: true if the path exists, false if not, and also false when it cannot find out. `fs::metadata` gives the reason.
- `String` gets the number appends as methods, as `Builder` has them.
- The old form `fmt::append_int(&s, 7)` is removed, and with it `append_uint`, `append_double` and `append_float`.

Every other decision below is this plan's.

### `exists` follows symbolic links

A link to nothing is false, because `fs::metadata` and `fs::open` follow links too, and both fail there. The precedent for the function's shape is [`metadata`](../lib/std/fs.cove#L203): `to_c_path` into a `PathBuffer` in its own frame, then one system call. Like `metadata`, `exists` is not `inline`, so the 4 KiB buffer stays out of its callers' frames.

| Path | `fs::exists` |
| --- | --- |
| a file, a directory, or a link to one | true |
| nothing there | false |
| a link to nothing | false |
| `f/x` or `f/`, where `f` is a file | false |
| `""` | false |
| one with a null byte, such as `"/dev/null\0x"` | false: no file has such a name |
| one of 4,096 bytes or more | false: `to_c_path` refuses it |
| one inside a directory that the process may not enter | false: it cannot find out |
| a file that the process may not read, in a directory that it may enter | true |

### `exists` asks by `faccessat` with `AT_EACCESS`

The call is `unistd::faccessat(AT_FDCWD, c_name, F_OK, AT_EACCESS)`. It checks with the effective user, as opening the file and `metadata` do.[^syscall]

### The rest of std does not use `exists`

std has no place that needs only a yes or no. `ensure_dir` and `remove_all` read the kind or the `Error`. The tests and examples that check `is_not_found()` stay, since they check the reason.

### The number methods live in `std::fmt`

A new `impl String` stands where the free functions stood. `std::fmt` imports `std::string`, which cannot import it back, so `impl Builder` ([fmt.cove:1380](../lib/std/fmt.cove#L1380)) already lives there for the same reason, and it is the precedent. The bodies stay as they are, with `self` for `s`, and stay `inline`. No method of `String` in `std::string` has one of the four names.

Unlike `Builder`'s, these methods return an `Error` that must be used, as `String::append` does. `s.append_int(7);` alone gives the unused-result warning.

The generated machine code does not change.[^same-code] The reason that `Builder::append_int` avoids `commit` (`.agents/ssot/asserts.md`) does not apply here: these methods call `String::append`, as the free functions did.

### Callers must import `std::fmt`

| The file | What the reader sees |
| --- | --- |
| imports `std::fmt`, in any form | `s.append_int(7)` compiles, and completion after `s.` offers it |
| does not, but another module of the program does | `'struct String' has no member named 'append_int'; 'append_int' is defined in an impl in module 'std::fmt', which this file does not import (spec 3.5)` |
| does not, and no module of the program does | `'struct String' has no member named 'append_int'`, and completion does not offer it |

The last row is the known gap `gap:no-note-for-method-not-loaded` (`.agents/ssot/diagnostics.md`). `Builder::append_int` has it today. This plan does not close it, and names the import wherever the documents show the methods.

---

## Public API

```cove
// std::fs
bool exists(Str path);

// std::fmt
impl String {
    inline Error append_int(int64_t value);
    inline Error append_uint(uint64_t value);
    inline Error append_double(double value);
    inline Error append_float(float value);
}
```

Removed from `std::fmt`: `append_int(String *, int64_t)`, `append_uint(String *, uint64_t)`, `append_double(String *, double)` and `append_float(String *, float)`.

---

## Implementation

`exists`, placed after `metadata` in `lib/std/fs.cove`:

````cove
/**
 * Whether there is something at a path, following symbolic links: a link to nothing is false.
 *
 * Parameters:
 * - `path`: the path to look at.
 *
 * Returns:
 * - `bool`: true when the path exists; false when it does not, and also when that cannot be found out, as in a
 *   directory that the process may not enter. `metadata` tells the two apart: its `Error` has `is_not_found()`.
 *
 * Cost:
 * O(n) in `path`'s bytes, for `to_c_path`'s `memchr` and `memcpy`; then one `faccessat` system call, whose cost the
 * kernel decides.
 *
 * Example:
 * ```cove
 * import std::fs;
 * import std::libc::assert;
 *
 * assert(fs::exists("/dev/null"));
 * assert(!fs::exists("no-such-file"));
 * ```
 *
 * The answer can be out of date at once: another program can make or remove the file before you use it. To use a file,
 * open it and handle the `Error`; to make a new one, open it with `io::WRITE_NEW`.
 */
bool exists(Str path) {
    io::PathBuffer name;
    const char *c_name, Error e = io::to_c_path(path, &name);

    return !e.failed() && unistd::faccessat(AT_FDCWD, c_name, F_OK, AT_EACCESS) == 0;
}
````

One of the four methods:

```cove
inline Error append_int(int64_t value) {
    char text[BUFFER_SIZE];
    size_t len = format_int(text, value);

    return self.append((Str){ text, len });
}
```

---

## Ordered Implementation Steps

1. **`tests/std/source/fs_test.cove`:** after `metadata_reads_kind_and_size_following_links`, add the test `exists_follows_links_and_is_false_where_it_cannot_tell`. In a `test_dir()`, make a file `f`, a directory `s`, a link `l` to `f` and a link `dangling` to `missing`, with the file's own helpers. Check a table of a name and the expected answer: `f`, `s` and `l` true; `missing`, `dangling`, `f/x` and `f/` false. After the table, check that `""` and `"/dev/null\0x"` are false.
2. **`tests/std/source/fmt_test.cove`:** in `appends_to_a_string` (lines 442 to 462), rewrite each `fmt::append_X(&s, v)` as `s.append_X(v)`, and `&t` likewise. Expected values stay. Check: `grep -rnE 'fmt::append_(int|uint|double|float)' tests/std/source` finds nothing.
3. **`lib/std/fs.cove`:**
    - Add `exists` as above.
    - Line 177: drop "There is no `exists`: a missing file is the `Error` `ENOENT`." and write "`exists` answers only whether the path is there."
    - Line 199: replace the comment `// how to ask whether a path exists` with `// a missing file, and no other failure`.
    - Lines 6 to 9, the module's doc comment: name `exists` after `metadata`, and write "every function but `exists` returns an `Error` last".
    - Line 45: "the result of every function" becomes "the last result of every function but `exists`".
    - Line 41: the import comment of `std::posix::unistd` lists the functions used; add `faccessat`.
4. **`lib/std/fmt.cove`, lines 1034 to 1174:** put the four functions into one `impl String { … }`, indented by four spaces.
    - Each loses its parameter `String *s` and that parameter's line in the doc comment, and calls `self.append`.
    - In the doc comments, "of a number to a string" becomes "of a number", and "with `s` unchanged on failure" becomes "with the string unchanged on failure". Rewrap to 120 columns.
    - In the examples, write `reading.append_int(-12)`, `flags.append_uint(top_bit)`, `row.append_double(prices[i])` and `setting.append_float(gain)`.
    - Check: `grep -n 'String \*s' lib/std/fmt.cove` finds nothing.
5. **Run the tests of both modules:** `make PROFILE=release`, then `make test ONLY='std*'`. Check that `MemAvailable` is above 6 GB first.
6. **The guides, `docs/std/`:**
    - `fmt.md:26`: `if (s.append_int(-42).failed() || s.append_float(0.5f).failed()) {`.
    - `fmt.md:121`, section "Builders and writers": it now holds impls of `string::String`, `string::Builder` and `string::Writer`. Say that the `String` methods return `String::append`'s `Error`, one per call, where a `Builder` is checked once.
    - `string.md`, section on `String`, before "## Builder": one sentence, that `import std::fmt;` adds `append_int`, `append_uint`, `append_double` and `append_float`, with a link to `fmt.md#builders-and-writers`.
    - `fs.md:9`: "Every function but `exists` returns its values, then an `Error`".
    - `fs.md:127`: replace the sentence on the missing `exists` with: `fs::exists(path)` answers only whether something is there, following links, and is also false when it cannot find out; `fs::metadata` then gives the `Error`, tested with `e.is_not_found()`. Say that the file can come or go right after the answer. Keep "the kind tells a file from a directory".
    - `io.md:381` to `404`: the example of C code with a path of its own writes an `exists`. Make it `readable.cove`, with a function `readable`, `access(c_path, R_OK)` and a doc comment to match, since std now has the other.
7. **Other documents:**
    - `docs/tour/input-output-and-text.md:30`: `fmt::append_double(&s, x)` becomes `s.append_double(x)`.
    - `docs/from-c/files-processes-and-networking.md`, after line 15 (`stat`): a row `access(path, F_OK) == 0` | `fs::exists(path)`, with `import std::fs;` | a link to the rationale page "Files and paths", written as in the row for `fstatat`.
    - `docs/from-c/text-memory-and-containers.md`, beside line 21: a row for `snprintf` of one number and an append to a string | `s.append_int(n)` on a `String`, with `import std::fmt;`.
    - `docs/rationale/files-and-paths.md:58`, "Not chosen": the bullet refuses "a function of its own for new files, or an `exists` to call first". Keep the refusal for making files, and say that `fs::exists` is for asking, not for guarding a creation.
    - The same page, near its paragraph on `std::fs`: why `exists` returns a `bool` and no `Error` (the caller wants yes or no, and `metadata` has the reason), and in **Cost** its one `faccessat`, with the times of the note on system calls below.
    - `docs/rationale/builders-and-writers.md`: one "Not chosen" bullet, free functions such as `fmt::append_int(&s, n)` beside `Builder`'s methods: one operation would have two forms.
8. **The book:**
    - `docs/book/measuring-time.md:18` to `33`: use the loop below. Delete the line `import std::error { Error };`, which nothing uses any more.

        ```cove
        while (!fs::exists(path)) {
            if (start.elapsed() >= LIMIT) {
                return false;
            }

            time::sleep(10 * time::MILLISECOND);
        }

        return true;
        ```

    - `docs/book/measuring-time.md:66`: "`fs::exists` tells whether there is a file with that name. It also says no when your program isn't allowed to look. And it can't tell whether the other program is done writing."
    - Leave the rest of that page alone: the plan `duration-needs-a-unit` edits its section on sleeping.
    - `docs/book/a-key-value-server.md:456`: "With `import std::fmt;`, `answer.append_uint(count)` adds a number to a `String`."
9. **`.agents/ssot/`:** keep the user's decisions apart from the plan's choices.
    - `paths-and-files.md`, Decisions: the user's decision on `exists`, as worded above, dated 2026-12-29. Plan choices: it follows links, and uses `faccessat` with `AT_EACCESS`. Line 31: after "no `exists`" add "(until 2026-12-29)".
    - `std-fmt.md`, Decisions: the methods on `String` replace the four free functions (user decision, 2026-12-29). Line 11: "free functions rather than methods on another module's type" gets "until 2026-12-29". Plan choice: the methods live in `std::fmt`.
    - `diagnostics.md:82`: name `s.append_int(7)` as a second example of `gap:no-note-for-method-not-loaded`, leaving the gap's name and case as they are.
    - `README.md:66`: name the appends on `String` beside those on `string::Builder`; line 42: add `fs::exists`.
10. **`make PROFILE=release api-docs`,** then `grep -rnE 'fmt::append_(int|uint|double|float)' lib docs tests/std/source bench/compare/source README.md` finds only the "Not chosen" bullet of step 7.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `lib/std/fs.cove`, `lib/std/fmt.cove` |
| Modify | `tests/std/source/fs_test.cove`, `tests/std/source/fmt_test.cove` |
| Modify | `docs/std/fs.md`, `docs/std/fmt.md`, `docs/std/string.md`, `docs/std/io.md` |
| Modify | `docs/tour/input-output-and-text.md` |
| Modify | `docs/from-c/files-processes-and-networking.md`, `docs/from-c/text-memory-and-containers.md` |
| Modify | `docs/rationale/files-and-paths.md`, `docs/rationale/builders-and-writers.md` |
| Modify | `docs/book/measuring-time.md`, `docs/book/a-key-value-server.md` |
| Modify | `.agents/ssot/paths-and-files.md`, `.agents/ssot/std-fmt.md`, `.agents/ssot/diagnostics.md`, `.agents/ssot/README.md` |
| Generated | `docs/api/`, by `make api-docs` |

---

## Expected Behaviour

`exists`, by the unit test of step 1: the table under _`exists` follows symbolic links_, except its last two rows and the row on length. The tests may run as root, which may enter every directory, so check the rows on a forbidden directory and an unreadable file by hand: `fs::exists("/root/.bashrc")` is false for an ordinary user.

The number methods, by the existing test `appends_to_a_string`:

| Calls on an empty `String` | Text |
| --- | --- |
| `append_int(-42)`, `append_uint(7)`, `append_double(0.5)`, `append_float(0.25f)` | `-4270.50.25` |
| then `append_uint(UINT64_MAX)`, past the 22 bytes kept inline | `-4270.50.2518446744073709551615` |
| each of the four on a full string whose allocator refuses to grow | `OUT_OF_MEMORY`, and the text unchanged |

---

## Verification

- `make test ONLY='std*'` passes.
- `make test ONLY='api*'` runs the new and changed examples and finds the API reference up to date.
- `make test` once, at the end. It compiles the documents' programs, runs the transcript of `measuring-time.md`, builds the site and checks the doc comments. `make test-checked` is not needed, as `src/` does not change.
- `python3 tools/docs/prose_check.py` on the changed pages of the book.
- Machine code: only if a method body differs from the one shown above, compile a `[[gnu::noinline]]` caller of each method, and of each old function on `main`, in a `--release` project, and compare `objdump -d`. They must be equal but for addresses.

---

## Documentation Impact

Steps 6 to 10 list every page. No module is added, so `mkdocs.yml` and the index pages stay. The README's feature list names modules, not functions, and stays.

---

## Potential Challenges

- **Existing code breaks.** A call of `fmt::append_int(&s, 7)` gives `module 'std::fmt' has no declaration named 'append_int'`. The fix is mechanical: `s.append_int(7)`, with the same import and the same `Error`.
- **`duration-needs-a-unit` edits the same page of the book.** The edits are in different sections; whichever lands second rebases, and runs `make api-docs` again.
- **An old sandbox may refuse the system call `faccessat2`,** which glibc uses for `AT_EACCESS`. `exists` then answers false, which is its documented answer when it cannot find out.

---

## Critical Files

- [lib/std/fs.cove:203](../lib/std/fs.cove#L203), `metadata`: the precedent for `exists`.
- [lib/std/fmt.cove:1380](../lib/std/fmt.cove#L1380), `impl Builder`: the precedent for `impl String`.
- [docs/conventions.md](../docs/conventions.md), Doc comments, and [WRITING.md](../WRITING.md).

---

## Non-Goals

- **Other free functions that could be methods.** They are being surveyed separately.
- **A note that names the import of a method in a module that is not loaded.** It needs `src/`: the list of names that are not imported holds no impls.
- **An `exists` that returns an `Error`.** `fs::metadata` is that function.
- **Number appends that write straight into a `String`'s room,** as `Builder`'s do. A `Builder` is the fast way to build text.

---

## Notes

[^prototype]: Built from `main` at `3c46e6fc2` on 2026-12-29. `fmt_test` passed whole (36 tests), and so did the `exists` test of step 1. `await.cove` of the book, with the new loop, printed the page's transcript. `fmt.cove` came out 2 lines shorter in all, and `exists` adds 5 lines of code and about 30 with its doc comment.

[^syscall]: Measured on 2026-12-29 (Ryzen 9 7900, WSL2, kernel 6.18, glibc 2.39), the best of 15 runs of 100,000 calls:

    | Path | `access` | `faccessat`, `AT_EACCESS` | `fstatat` |
    | --- | --- | --- | --- |
    | `/etc/passwd` | 908 ns | 899 ns | 1,103 ns |
    | `/usr/share/doc` | 936 ns | 939 ns | 1,126 ns |
    | `/no-such-file` | 696 ns | 673 ns | 661 ns |

    So `faccessat` saves about 200 ns where the file exists, and costs the same as `fstatat` where it does not. `access` is as fast, but checks with the real user, so in a set-user-ID program it could deny a file that the program can open. Calling `metadata` and dropping its result would be the shortest code, but slower. On the 13 paths tried, all three gave the same answers.

[^same-code]: Compiled on 2026-12-29 with a `[[gnu::noinline]]` caller of each of the four, once with the methods and once with the free functions. The disassembly of the callers was the same line for line, both for a single file with default flags and for a project with `--release`.

---

## Implementation Notes

- **Size:** `lib/` grew by 7 lines of code and 31 lines in all.
- **The module doc comment of `std::fmt`** says "`append_` and `write_` methods" where it said "functions", since no such free function is left. The plan did not list that line.
- **`docs/std/fs.md`:** the text on `fs::exists` is a paragraph of its own after the table of kinds, rather than a sentence before it, so that the table still follows the sentence that introduces it.
- **`docs/std/fmt.md`:** the link to the reference now names the impls of `String`, `Builder` and `Writer`, where it named only `Builder`'s.
- **Checked by hand,** as an ordinary user: `fs::exists` is false for `/root/.bashrc`, true for `/root` and for `/etc/shadow`, which that user may not read. A path of 4,095 slashes is true, and one of 4,096 is false.
- **What a false answer means:** the plan's doc comment said that `is_not_found()` of `metadata`'s `Error` tells "does not exist" from "cannot find out". It does not: a path through a file, `f/x`, does not exist either, but fails with `ENOTDIR`, and one with a null byte with `INVALID_PATH`. The doc comment and `docs/std/fs.md` now say that `metadata` gives the reason, and the guide names the codes. The review found it.
